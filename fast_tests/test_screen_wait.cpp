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
    int64_t hidden_at = Never;  // one look at this time does not show it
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
        result.wanted = result.taken && now >= shows_at && now != hidden_at;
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
    CHECK(wait_until_still(screen, Timeout) && screen.now >= 360 && screen.now <= 400);

    FakeScreen moving;
    moving.shows_at = 300;
    moving.rests_at = 500;
    CHECK(wait_until_still(moving, Timeout) && moving.now >= 560 && moving.now <= 660);

    FakeScreen restless; // skill effects can move for ever
    restless.rests_at = Never;
    restless.shows_at = 0;
    CHECK(wait_until_still(restless, Timeout) && restless.now >= 600 && restless.now <= 700);

    FakeScreen never;
    CHECK(!wait_until_still(never, Timeout) && never.now >= Timeout && never.now <= Timeout + 20);
    return 0;
}

// What is waited for was there from the first look that shows it, not from the one that confirms it.
static int test_when_it_first_showed()
{
    FakeScreen screen; // each look takes 20 ms
    screen.shows_at = 300;
    CHECK(wait_until_still(screen, Timeout) == 280);

    FakeScreen slow;
    slow.look_ms = 200;
    slow.shows_at = 500;
    CHECK(wait_until_still(slow, Timeout) == 400 && slow.now == 800);

    FakeScreen flickers; // a look in between did not show it
    flickers.look_ms = 50;
    flickers.hidden_at = 100;
    flickers.shows_at = 50;
    CHECK(wait_until_still(flickers, Timeout) == 100);
    return 0;
}

static int test_slow_looks()
{
    for (int look_ms : { 500, 1500, 3000 }) {
        FakeScreen never;
        never.look_ms = look_ms;
        CHECK(!wait_until_still(never, 500));
        CHECK(never.now <= 500 + look_ms);

        // Slow is not failed: what shows is still accepted.
        FakeScreen shows;
        shows.look_ms = look_ms;
        shows.shows_at = 0;
        CHECK(wait_until_still(shows, 500));
        CHECK(shows.looks == 2);
    }
    return 0;
}

static int test_failing_looks()
{
    for (int look_ms : { 20, 3000 }) {
        FakeScreen failing;
        failing.look_ms = look_ms;
        failing.fails_from = 0;
        CHECK(!wait_until_still(failing, Timeout));
        CHECK(failing.now <= Timeout + look_ms);
    }
    return 0;
}

static int test_reconnect()
{
    // After it there is the full wait again.
    FakeScreen screen;
    screen.reconnect_on = 10;
    screen.shows_at = 60'000 + 1000;
    CHECK(wait_until_still(screen, Timeout));

    FakeScreen never;
    never.reconnect_on = 10;
    CHECK(!wait_until_still(never, Timeout));
    CHECK(never.now >= 60'000 + Timeout && never.now <= 60'000 + Timeout + 20);

    FakeScreen again;
    again.reconnect_every = 1;
    CHECK(!wait_until_still(again, Timeout));
    CHECK(again.looks <= 2);

    FakeScreen stopped;
    stopped.reconnect_on = 1;
    stopped.stop_at = 100;
    CHECK(!wait_until_still(stopped, Timeout) && stopped.looks == 1);
    return 0;
}

static int test_gives_up()
{
    FakeScreen stopped;
    stopped.stop_at = 100;
    CHECK(!wait_until_still(stopped, Timeout) && stopped.now == 100);

    // Not one more look, which can take seconds on a broken connection.
    FakeScreen before;
    before.stop_at = 0;
    CHECK(!wait_until_still(before, Timeout) && before.looks == 0);

    FakeScreen ended;
    ended.end_at = 100;
    CHECK(!wait_until_still(ended, Timeout) && ended.now == 100);

    FakeScreen lost;
    lost.lost_at = 100;
    CHECK(!wait_until_still(lost, Timeout) && lost.now == 100);
    return 0;
}

int main()
{
    int failed = 0;
    for (auto test : { test_shows,
                       test_when_it_first_showed,
                       test_slow_looks,
                       test_failing_looks,
                       test_reconnect,
                       test_gives_up }) {
        failed += test() != 0;
    }
    return failed;
}
