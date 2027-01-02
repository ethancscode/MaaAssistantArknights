#include "TouchSteps.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "Stretch.h"

namespace asst::fast
{
static void append_tap(std::vector<TouchStep>& steps, Pos at, int hold_ms)
{
    steps.push_back({ TouchStep::Type::Down, at, 0 });
    steps.push_back({ TouchStep::Type::Wait, {}, hold_ms });
    steps.push_back({ TouchStep::Type::Up, at, 0 });
}

static void append_wait(std::vector<TouchStep>& steps, int ms)
{
    steps.push_back({ TouchStep::Type::Wait, {}, ms });
}

std::vector<TouchStep> tap(Pos at, int hold_ms)
{
    std::vector<TouchStep> steps;
    append_tap(steps, at, hold_ms);
    return steps;
}

std::vector<TouchStep> drag(Pos from, Pos to, int duration_ms, int hold_ms)
{
    static constexpr int MoveInterval = 5;
    const int moves = std::max(duration_ms / MoveInterval, 1);

    std::vector<TouchStep> steps;
    steps.push_back({ TouchStep::Type::Down, from, 0 });
    int waited = 0;
    for (int i = 1; i <= moves; ++i) {
        const int until = duration_ms * i / moves;
        append_wait(steps, until - waited);
        waited = until;
        const Pos at { from.x + (to.x - from.x) * i / moves, from.y + (to.y - from.y) * i / moves };
        steps.push_back({ TouchStep::Type::Move, at, 0 });
    }
    append_wait(steps, hold_ms);
    steps.push_back({ TouchStep::Type::Up, to, 0 });
    return steps;
}

std::vector<TouchStep> frame_step(Pos pause_button, int gap_ms, int hold_ms)
{
    const int hold = std::min(hold_ms, gap_ms / 2);

    std::vector<TouchStep> steps;
    append_tap(steps, pause_button, hold);
    append_wait(steps, gap_ms - hold);
    append_tap(steps, pause_button, hold);
    return steps;
}

std::vector<TouchStep> select_step(Pos pause_button, Pos target, int gap_ms, int hold_ms)
{
    const int hold = std::min(hold_ms, gap_ms / 3);
    // Two of the three holds fall between the first release and the last.
    const int idle = gap_ms - 2 * hold;

    std::vector<TouchStep> steps;
    append_tap(steps, pause_button, hold);
    append_wait(steps, idle / 2);
    append_tap(steps, target, hold);
    append_wait(steps, idle - idle / 2);
    append_tap(steps, pause_button, hold);
    return steps;
}

int gap_for_frames(int frames, double speed, int base_gap_ms)
{
    if (frames <= 0) {
        return 0;
    }
    // Divided in whole thousandths of the speed: 0.2 has no exact binary form,
    // and rounding up a floating-point quotient could add a millisecond.
    const int64_t speed_milli = std::llround(speed * 1000);
    const int64_t total = int64_t { frames } * base_gap_ms * 1000;
    return static_cast<int>((total + speed_milli - 1) / speed_milli);
}

int frames_within(int max_gap_ms, double speed, int base_gap_ms)
{
    int frames = 1;
    while (gap_for_frames(frames + 1, speed, base_gap_ms) <= max_gap_ms) {
        ++frames;
    }
    return frames;
}

int timed_gap(int frames)
{
    return static_cast<int>(std::lround(frames * 1000.0 / FramesPerSecond));
}
} // namespace asst::fast
