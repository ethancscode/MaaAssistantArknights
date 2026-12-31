#include "../src/MaaCore/FastBattle/ScreenWait.h"
#include "check.h"

using namespace asst::fast;

static constexpr int Timeout = 1500;
static constexpr int64_t Never = 1'000'000'000;

struct FakeScreen : IWaitScreen
{
    int64_t now = 0;
    int look_ms = 20;
    int64_t shows_at = Never;   // the wanted screen
    int64_t rests_at = 0;       // the camera
    int64_t fails_from = Never; // screenshots
    int64_t stop_at = Never;
    int64_t end_at = Never;
    int64_t lost_at = Never;
    int reconnect_on = 0; // the look that reconnects first
    int reconnect_every = 0;
    int reconnect_ms = 60'000;
    int looks = 0;
    int64_t kept_at = 0;

    Look look() override
    {
        ++looks;
        now += look_ms;
        Look result;
        if (looks == reconnect_on || (reconnect_every > 0 && looks % reconnect_every == 0)) {
            now += reconnect_ms;
            result.reconnect_ms = reconnect_ms;
        }
        result.taken = now < fails_from;
        result.wanted = result.taken && now >= shows_at;
        return result;
    }

    void keep() override { kept_at = now; }

    bool still() override { return kept_at >= rests_at; }

    int64_t now_ms() override { return now; }

    // A wait that would not end is ended here, long after any allowed time.
    bool in_battle() override { return now < end_at && looks < 5000; }

    bool stop_requested() override { return now >= stop_at; }

    bool lost_control() override { return now >= lost_at; }
};

static int test_shows()
{
    FakeScreen screen;
    screen.shows_at = 300;
    CHECK(wait_until_still(screen, Timeout, false) && screen.now >= 360 && screen.now <= 400);

    FakeScreen moving;
    moving.shows_at = 300;
    moving.rests_at = 500;
    CHECK(wait_until_still(moving, Timeout, false) && moving.now >= 560 && moving.now <= 660);

    FakeScreen restless; // skill effects can move for ever
    restless.rests_at = Never;
    restless.shows_at = 0;
    CHECK(wait_until_still(restless, Timeout, false) && restless.now >= 600 && restless.now <= 700);

    FakeScreen never;
    CHECK(!wait_until_still(never, Timeout, false) && never.now >= Timeout && never.now <= Timeout + 20);
    return 0;
}

static int test_slow_looks()
{
    for (bool after_stop : { false, true }) {
        for (int look_ms : { 500, 1500, 3000 }) {
            FakeScreen never;
            never.look_ms = look_ms;
            CHECK(!wait_until_still(never, 500, after_stop));
            CHECK(never.now <= 500 + look_ms);

            // Slow is not failed: what shows is still accepted.
            FakeScreen shows;
            shows.look_ms = look_ms;
            shows.shows_at = 0;
            CHECK(wait_until_still(shows, 500, after_stop));
            CHECK(shows.looks == 2);
        }
    }
    return 0;
}

static int test_failing_looks()
{
    for (int look_ms : { 20, 3000 }) {
        FakeScreen failing;
        failing.look_ms = look_ms;
        failing.fails_from = 0;
        CHECK(!wait_until_still(failing, Timeout, false));
        CHECK(failing.now <= Timeout + look_ms);

        FakeScreen stopped = {};
        stopped.look_ms = look_ms;
        stopped.fails_from = 0;
        stopped.stop_at = 0;
        CHECK(!wait_until_still(stopped, Timeout, true));
        CHECK(stopped.now <= Timeout + look_ms);
    }
    return 0;
}

static int test_reconnect()
{
    // After it there is the full wait again.
    FakeScreen screen;
    screen.reconnect_on = 10;
    screen.shows_at = 60'000 + 1000;
    CHECK(wait_until_still(screen, Timeout, false));

    FakeScreen never;
    never.reconnect_on = 10;
    CHECK(!wait_until_still(never, Timeout, false));
    CHECK(never.now >= 60'000 + Timeout && never.now <= 60'000 + Timeout + 20);

    FakeScreen again;
    again.reconnect_every = 1;
    CHECK(!wait_until_still(again, Timeout, false));
    CHECK(again.looks <= 2);

    FakeScreen stopped;
    stopped.reconnect_on = 1;
    stopped.stop_at = 100;
    CHECK(!wait_until_still(stopped, Timeout, true) && stopped.looks == 1);
    return 0;
}

static int test_gives_up()
{
    FakeScreen stopped;
    stopped.stop_at = 100;
    CHECK(!wait_until_still(stopped, Timeout, false) && stopped.now == 100);

    FakeScreen ended;
    ended.end_at = 100;
    CHECK(!wait_until_still(ended, Timeout, true) && ended.now == 100);

    FakeScreen lost;
    lost.lost_at = 100;
    CHECK(!wait_until_still(lost, Timeout, true) && lost.now == 100);
    return 0;
}

static int test_stop_limit()
{
    StopLimit limit(7000);
    CHECK(!limit.over(false, 1000) && !limit.over(false, 100'000));
    CHECK(!limit.over(true, 100'000) && !limit.over(true, 106'999));
    CHECK(limit.over(true, 107'000) && limit.over(true, 200'000));
    return 0;
}

int main()
{
    int failed = 0;
    for (auto test :
         { test_shows, test_slow_looks, test_failing_looks, test_reconnect, test_gives_up, test_stop_limit }) {
        failed += test() != 0;
    }
    return failed;
}
