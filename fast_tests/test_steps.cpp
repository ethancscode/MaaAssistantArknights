#include <vector>

#include "../src/MaaCore/FastBattle/TouchSteps.h"
#include "check.h"

using namespace asst::fast;

static constexpr Pos Pause { 1200, 50 };
static constexpr Pos Target { 300, 650 };

struct Release
{
    int at = 0; // ms from the start of the sequence
    int held = 0;
    Pos pos {};
};

// Plays the steps back. Empty if a finger is lifted or left down wrongly, or a wait is negative.
static std::vector<Release> releases(const std::vector<TouchStep>& steps)
{
    std::vector<Release> result;
    int now = 0;
    int pressed_at = 0;
    bool down = false;
    Pos pos {};
    for (const auto& step : steps) {
        switch (step.type) {
        case TouchStep::Type::Down:
            if (down) {
                return {};
            }
            down = true;
            pressed_at = now;
            pos = step.pos;
            break;
        case TouchStep::Type::Move:
            if (!down) {
                return {};
            }
            pos = step.pos;
            break;
        case TouchStep::Type::Up:
            if (!down) {
                return {};
            }
            down = false;
            result.push_back({ now, now - pressed_at, pos });
            break;
        case TouchStep::Type::Wait:
            if (step.ms < 0) {
                return {};
            }
            now += step.ms;
            break;
        }
    }
    return down ? std::vector<Release> {} : result;
}

static bool is_at(const Release& release, Pos pos)
{
    return release.pos.x == pos.x && release.pos.y == pos.y;
}

static int test_frames_within()
{
    CHECK(frames_within(1000, 0.2, 34) == 5);
    CHECK(frames_within(1000, 1.0, 34) == 29);
    CHECK(frames_within(1000, 2.0, 34) == 58);
    CHECK(frames_within(100, 0.2, 34) == 1);
    return 0;
}

static int test_drag()
{
    static constexpr Pos From { 983, 655 };
    static constexpr Pos To { 925, 392 };
    const auto steps = drag(From, To, 150, 20);
    const auto result = releases(steps);
    CHECK(result.size() == 1 && result[0].at == 170 && result[0].held == 170 && is_at(result[0], To));

    // Steady: about 5 ms between moves, each closer to the target, resting on it at the end.
    CHECK(steps.front().type == TouchStep::Type::Down && steps.front().pos.y == From.y);
    int moves = 0;
    int last_y = From.y;
    for (const auto& step : steps) {
        if (step.type == TouchStep::Type::Move) {
            ++moves;
            CHECK(step.pos.y < last_y);
            last_y = step.pos.y;
        }
    }
    CHECK(moves == 30 && last_y == To.y);

    const auto odd = releases(drag(From, To, 7, 0));
    CHECK(odd.size() == 1 && odd[0].at == 7 && is_at(odd[0], To));
    const auto instant = releases(drag(From, To, 0, 0));
    CHECK(instant.size() == 1 && instant[0].at == 0 && is_at(instant[0], To));
    return 0;
}

static int test_tap()
{
    const auto taps = releases(tap(Target, 30));
    CHECK(taps.size() == 1);
    CHECK(taps[0].held == 30);
    CHECK(is_at(taps[0], Target));
    return 0;
}

static int test_frame_step()
{
    auto taps = releases(frame_step(Pause, 50, 20));
    CHECK(taps.size() == 2);
    CHECK(is_at(taps[0], Pause) && is_at(taps[1], Pause));
    CHECK(taps[0].held == 20 && taps[1].held == 20);
    CHECK(taps[1].at - taps[0].at == 50);

    // A hold longer than half the gap is cut to half.
    taps = releases(frame_step(Pause, 50, 40));
    CHECK(taps.size() == 2);
    CHECK(taps[0].held == 25 && taps[1].held == 25);
    CHECK(taps[1].at - taps[0].at == 50);
    return 0;
}

static int test_select_step()
{
    // The hotbar timing measured on the live game: hold 30, 20 between taps.
    auto taps = releases(select_step(Pause, Target, 100, 30));
    CHECK(taps.size() == 3);
    CHECK(is_at(taps[0], Pause) && is_at(taps[1], Target) && is_at(taps[2], Pause));
    CHECK(taps[0].held == 30 && taps[1].held == 30 && taps[2].held == 30);
    CHECK(taps[1].at - taps[0].at == 50);
    CHECK(taps[2].at - taps[1].at == 50);

    // A hold longer than a third of the gap is cut.
    taps = releases(select_step(Pause, Target, 50, 30));
    CHECK(taps.size() == 3);
    CHECK(taps[0].held == 16 && taps[1].held == 16 && taps[2].held == 16);
    CHECK(taps[2].at - taps[0].at == 50);
    const int before = taps[1].at - taps[0].at - taps[1].held;
    const int after = taps[2].at - taps[1].at - taps[2].held;
    CHECK(before == 9 && after == 9);

    // An odd remainder: the odd millisecond goes to either side.
    taps = releases(select_step(Pause, Target, 51, 30));
    CHECK(taps.size() == 3);
    CHECK(taps[0].held == 17 && taps[1].held == 17 && taps[2].held == 17);
    CHECK(taps[2].at - taps[0].at == 51);
    const int odd_before = taps[1].at - taps[0].at - taps[1].held;
    const int odd_after = taps[2].at - taps[1].at - taps[2].held;
    CHECK(odd_before + odd_after == 17);
    CHECK(odd_before - odd_after == 1 || odd_after - odd_before == 1);
    return 0;
}

static int test_gap_for_frames()
{
    CHECK(gap_for_frames(2, 2.0, 34) == 34);
    CHECK(gap_for_frames(2, 1.0, 34) == 68);
    CHECK(gap_for_frames(1, 0.2, 34) == 170);
    // Exact results are not pushed up by floating-point error.
    for (int frames = 1; frames <= 1000; ++frames) {
        CHECK(gap_for_frames(frames, 0.2, 34) == frames * 170);
    }
    // Anything else rounds up.
    CHECK(gap_for_frames(1, 2.0, 33) == 17);
    CHECK(gap_for_frames(3, 2.0, 33) == 50);
    CHECK(gap_for_frames(0, 1.0, 34) == 0);
    CHECK(gap_for_frames(-2, 1.0, 34) == 0);
    return 0;
}

static int test_timed_gap()
{
    CHECK(timed_gap(90) == 3000);
    CHECK(timed_gap(100) == 3333);
    CHECK(timed_gap(5) == 167);
    return 0;
}

int main()
{
    for (auto test : { test_tap,
                       test_frames_within,
                       test_drag,
                       test_frame_step,
                       test_select_step,
                       test_gap_for_frames,
                       test_timed_gap }) {
        if (int r = test()) {
            return r;
        }
    }
}
