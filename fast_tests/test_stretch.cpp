#include <cmath>
#include <cstdint>

#include "../src/MaaCore/FastBattle/Stretch.h"
#include "check.h"

using namespace asst::fast;

static int test_parse_skill_points()
{
    const auto read = parse_skill_points("21/26");
    CHECK(read && read->have == 21 && read->need == 26);
    CHECK(parse_skill_points("0/40")->need == 40);
    for (const char* text : { "",
                              "/",
                              "21",
                              "21/",
                              "/26",
                              "21126",
                              "READY",
                              "21/26x",
                              "x21/26",
                              "21//26",
                              "27/26",
                              "-1/26",
                              "0/0",
                              "99999999999/26" }) {
        CHECK(!parse_skill_points(text));
    }
    return 0;
}

struct Waited
{
    double left = 0; // game frames from the end of the last stretch to the reason
    int stretches = 0;
};

// Waits for need points, of which have are there and which rise at this rate. lag is how much less is shown than there
// is, on top of showing whole numbers only.
static Waited wait_for(double have, int need, double rate, int lag = 0)
{
    static constexpr int SelectFrames = 3;
    WaitEstimate estimate;
    Waited waited;
    double at = 0;
    while (true) {
        const double now = have + rate * at / FramesPerSecond;
        estimate.read(need - (static_cast<int>(now) - lag), at);
        const int frames = stretch_frames(estimate.frames_left(), estimate.rate_known());
        if (frames == 0) {
            waited.left = (need - now) * FramesPerSecond / rate;
            return waited;
        }
        ++waited.stretches;
        at += frames + SelectFrames;
    }
}

// The reason never comes before the game is paused again.
static int test_never_late()
{
    for (double rate : { 0.5, 1.0, 1.2, 1.5, 2.0 }) {
        for (int lag : { 0, 1 }) {
            for (int need : { 3, 4, 5, 8, 26, 55, 120 }) {
                for (double have = lag; have < need; have += 0.05) {
                    const Waited waited = wait_for(have, need, rate, lag);
                    CHECK(waited.stretches == 0 || waited.left >= 15);
                }
            }
        }
    }
    return 0;
}

// And most of the wait goes by at normal speed.
static int test_saves_time()
{
    for (double have = 0; have < 1; have += 0.05) {
        CHECK(wait_for(have, 26, 1.0).left <= 5 * FramesPerSecond);
        CHECK(wait_for(have, 26, 2.0).left <= 5 * FramesPerSecond);
        CHECK(wait_for(have, 26, 1.0).stretches <= 6);
    }
    return 0;
}

static int test_just_above_two_seconds()
{
    // 3 are missing as shown, so a little more than 2 s can be left.
    CHECK(wait_for(23.99, 27, 1.0).stretches == 0 && wait_for(23.0, 26, 2.0).stretches == 0);
    CHECK(stretch_frames(ExactWaitFrames, true) == 0);
    CHECK(stretch_frames(ExactWaitFrames + 1, true) == 0);
    CHECK(stretch_frames(3 * FramesPerSecond - 1, true) == 0);
    CHECK(stretch_frames(0, true) == 0 && stretch_frames(-500, true) == 0);
    return 0;
}

static int test_rate()
{
    WaitEstimate estimate;
    CHECK(estimate.frames_left() == 0 && !estimate.rate_known());
    // 21 missing can be as little as 20.
    estimate.read(21, 0);
    CHECK(estimate.frames_left() == 20 * 30 && !estimate.rate_known());
    const int sure = stretch_frames(estimate.frames_left(), true);
    CHECK(sure > 500 && sure <= 20 * 30 - ExactWaitFrames);
    CHECK(stretch_frames(estimate.frames_left(), false) == sure / 2);

    // 10 in 5 s, which can be up to 11.
    estimate.read(11, 150);
    CHECK(estimate.rate_known() && std::abs(estimate.frames_left() - 10 * 30 / 2.2) < 0.001);

    // Never slower than 1 a second, because whatever stopped the points can end.
    estimate.read(11, 900);
    CHECK(estimate.rate_known() && estimate.frames_left() == 10 * 30);

    // Readings close together say nothing about the rate.
    estimate.read(10, 901);
    CHECK(estimate.frames_left() == 9 * 30);

    // Points were spent, so this is a new wait.
    estimate.read(30, 1000);
    CHECK(!estimate.rate_known() && estimate.frames_left() == 29 * 30);
    estimate.read(0, 1001);
    CHECK(estimate.frames_left() == 0);
    return 0;
}

static int test_select_is_urgent()
{
    CHECK(select_is_urgent({ .retreat = true }));
    CHECK(select_is_urgent({ .skill_shows_ready = true, .since_deployed = 500.0 }));
    CHECK(!select_is_urgent({}));
    CHECK(!select_is_urgent({ .since_deployed = 500.0 }));
    // The map does not show yet whether the skill is ready.
    CHECK(select_is_urgent({ .since_deployed = 0.0 }));
    return 0;
}

struct FakeRun : IRunningGame
{
    int64_t now = 5000;
    int look_ms = 130;
    int looks = 0;
    int shows_at = 0; // these happen at that look, counted from 1
    int fails_at = 0;
    int ends_at = 0;
    int stops_at = 0;
    int loses_at = 0;
    int slow_at = 0;

    bool look() override
    {
        ++looks;
        now += looks == slow_at ? 4000 : look_ms;
        return looks != fails_at;
    }

    bool reason_shows() override { return looks == shows_at; }

    int64_t now_ms() override { return now; }

    bool in_battle() override { return ends_at == 0 || looks < ends_at; }

    bool stop_requested() override { return stops_at != 0 && looks >= stops_at; }

    bool lost_control() override { return loses_at != 0 && looks >= loses_at; }
};

static int test_watch_stretch()
{
    for (int look_ms : { 50, 130, 300 }) {
        FakeRun whole;
        whole.look_ms = look_ms;
        CHECK(watch_stretch(whole, 9000) == StretchEnd::Over);
        // Pausing takes one more look.
        CHECK(whole.now + look_ms <= 9000 && whole.now + 3 * std::max(look_ms, 150) > 9000);
    }

    FakeRun too_short;
    CHECK(watch_stretch(too_short, 5100) == StretchEnd::Over && too_short.looks == 0);

    FakeRun shows;
    shows.shows_at = 3;
    CHECK(watch_stretch(shows, 9000) == StretchEnd::ReasonShows && shows.looks == 3);

    for (int FakeRun::* event : { &FakeRun::fails_at, &FakeRun::ends_at, &FakeRun::stops_at, &FakeRun::loses_at }) {
        FakeRun cut;
        cut.shows_at = 2; // does not count any more
        cut.*event = 2;
        CHECK(watch_stretch(cut, 9000) == StretchEnd::Cut && cut.looks == 2);
    }

    // A slow look, for example while reconnecting, ends it if the time is up.
    FakeRun slow;
    slow.slow_at = 2;
    CHECK(watch_stretch(slow, 9000) == StretchEnd::Over && slow.looks == 2);
    return 0;
}

int main()
{
    int failed = 0;
    for (auto test : { test_parse_skill_points,
                       test_never_late,
                       test_saves_time,
                       test_just_above_two_seconds,
                       test_rate,
                       test_select_is_urgent,
                       test_watch_stretch }) {
        failed += test() != 0;
    }
    return failed;
}
