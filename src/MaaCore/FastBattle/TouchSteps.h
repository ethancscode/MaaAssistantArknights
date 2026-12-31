#pragma once

#include <vector>

// Touch sequences with exact timing, sent to the device in one go.
// Standard library only, so fast_tests can build it without MaaCore.
namespace asst::fast
{
struct Pos
{
    int x = 0;
    int y = 0;
};

struct TouchStep
{
    enum class Type
    {
        Down,
        Up,
        Wait,
    };

    Type type = Type::Wait;
    Pos pos;    // Down and Up only
    int ms = 0; // Wait only
};

std::vector<TouchStep> tap(Pos at, int hold_ms);

// Unpause, then pause again. gap_ms runs from the release of the first tap to the release of the second,
// which is how long the game runs. The hold is cut to half the gap.
std::vector<TouchStep> frame_step(Pos pause_button, int gap_ms, int hold_ms);

// Unpause, tap the target, pause again, with gap_ms measured as in frame_step. The hold is cut to a third
// of the gap, and what is left is split evenly before and after the target tap.
std::vector<TouchStep> select_step(Pos pause_button, Pos target, int gap_ms, int hold_ms);

// The gap that lets the game advance the given frames at this speed (1, 2 or 0.2), rounded up to a whole
// millisecond. base_gap_ms is the gap for one frame at speed 1. 0 if frames is not positive.
int gap_for_frames(int frames, double speed, int base_gap_ms);
} // namespace asst::fast
