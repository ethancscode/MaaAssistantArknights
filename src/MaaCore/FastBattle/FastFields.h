#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The strategy fields added by fast battle input, and the rules they must follow.
// Standard library only, so fast_tests can build it without MaaCore.
namespace asst::fast
{
// Wait until the given screen area (1280x720 coordinates) looks like the picture.
struct UntilSpec
{
    std::vector<uint8_t> pixels; // the decoded picture, w * h times blue, green, red
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    double threshold = 0.9;
    int max_frames = 60;

    bool operator==(const UntilSpec&) const = default;
};

// 10 minutes, which is longer than a wait can usefully be.
inline constexpr int MaxExpectFrames = 18'000;

struct FastFields
{
    // Run in the same pause as the action before, or in a new one if that had to be done the ordinary way.
    bool chain = false;
    int advance = 0; // game frames to step before acting
    std::optional<UntilSpec> until;
    // Chained actions only: after advance and until, steps until the DP has changed by at least this much since the
    // action before it in the chain was done: up if positive, down if negative. 0 does not wait. The DP to compare with
    // is read as soon as that action is seen to have worked, before the game goes on, so it already lacks what that
    // action cost, and what it pays back counts as change. DP also rises by itself, usually by 1 a second, and through
    // other skills: a number that only the event reaches in the time it takes, such as half of a refund, is safest.
    // The first action of a chain has the ordinary condition, which MAA waits for before the chain.
    int cost_changes = 0;
    // Chained actions only: about how many game frames (30 a second) after the action before it was done this one's
    // reason comes, that is, its skill is ready, its card can be deployed or cost_changes is reached. Until 10
    // frames before that, or 2 s at 2x speed, the game runs at normal speed, and then frame by frame. Without it that
    // is estimated from the skill points or DP still missing, and a wait for cost_changes goes frame by frame from the
    // start. The number never starts the action: that waits for its reason, whether it comes earlier or later. At most
    // MaxExpectFrames. The report of a run gives waited_frames for this.
    std::optional<int> expect_frames;

    bool operator==(const FastFields&) const = default;
};

enum class FastKind
{
    Deploy,
    Skill,
    Retreat,
    Other,
};

struct FastActionView
{
    FastKind kind = FastKind::Other;
    FastFields fast;
    bool has_trigger = false; // a condition other than cost_changes
    bool has_delay = false;
};

// Actions [begin, end) run in one pause.
struct ChainRange
{
    size_t begin = 0;
    size_t end = 0;

    bool operator==(const ChainRange&) const = default;
};

// Returns the first broken rule, naming the action's index, or nullopt if all are kept.
std::optional<std::string> validate_fast(bool fast_input, const std::vector<FastActionView>& actions);

// Splits the actions into chains; an action on its own is a chain of one.
std::vector<ChainRange> group_chains(const std::vector<FastActionView>& actions);

// Standard base64 with '=' padding. nullopt if the text is not valid.
std::optional<std::vector<uint8_t>> decode_base64(std::string_view text);
} // namespace asst::fast
