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

struct FastFields
{
    bool chain = false; // run in the same pause as the action before
    int advance = 0;    // game frames to step before acting
    std::optional<UntilSpec> until;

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
    bool has_trigger = false;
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
