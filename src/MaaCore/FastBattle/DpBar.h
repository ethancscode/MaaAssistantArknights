#pragma once

#include <optional>

#include "ScreenCheck.h"

// Counts the frames that passed from the bar under the DP number, which moves 30 steps a second and starts over
// with each point of DP.
// Standard library only, so fast_tests can build it without MaaCore.
namespace asst::fast
{
// The bar on a 1280x720 screenshot, 0 to 29. nullopt if it is not a bar.
std::optional<int> bar_frame(const Picture& picture);

// The number of frames nearest to expected that fits both readings. nullopt if that is more than 8 away, as when DP is
// full or comes at another rate.
std::optional<int> frames_passed(int before, int after, double expected);

// The same for two readings that can be missing. dp is the number above the bar at the second one, if it could be read:
// at 99 the bar stands still, so it tells nothing.
std::optional<int>
    frames_by_bar(std::optional<int> before, std::optional<int> after, std::optional<int> dp, double expected);
} // namespace asst::fast
