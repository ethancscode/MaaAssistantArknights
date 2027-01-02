#pragma once

#include <optional>

#include "ScreenCheck.h"

// Counts the frames that passed from the bar under the DP number, which moves 30 steps a second and starts over
// with each point of DP.
// Standard library only, so fast_tests can build it without MaaCore.
namespace asst::fast
{
inline constexpr int FullDp = 99; // here the bar stands still, so it tells nothing

// The bar on a 1280x720 screenshot, 0 to 29. nullopt if it is not a bar.
std::optional<int> bar_frame(const Picture& picture);

// The number of frames nearest to expected that fits both readings. nullopt if that is more than 8 away, as when DP is
// full or comes at another rate.
std::optional<int> frames_passed(int before, int after, double expected);

// The same for two readings that can be missing. dp is the number above the bar at the second one, if it could be read.
// nullopt at FullDp.
std::optional<int>
    frames_by_bar(std::optional<int> before, std::optional<int> after, std::optional<int> dp, double expected);

// For a timed part of that many frames after which the game had to be paused once more. Then one of its two pause taps
// was missed: after the last one the game ran on, after the first one it stood still and ran only from the second on.
// Returns false for the first one, which the bar cannot tell, as it starts over every 30 frames. The DP numbers from
// before and after can: DP rises by at least one in 30 frames, and skills only add to that. True if they do not tell:
// one is missing, DP is full, or the part was short. Where DP comes slower, a part that ran can be taken for one that
// did not. So the caller has to look for the reason after every part, and not rely on the count alone.
bool timed_part_ran(std::optional<int> dp_before, std::optional<int> dp_after, int frames);
} // namespace asst::fast
