#include "FastFields.h"

namespace asst::fast
{
static constexpr int ScreenWidth = 1280;
static constexpr int ScreenHeight = 720;

// The standard deviation, over all channels, is at least one brightness level. The comparison subtracts each channel's
// mean and divides by what is left: with nothing left it takes the picture to fit everywhere, and with less than this
// it compares only noise and rounding errors. until_block in tools/fast_battle/probe.py has the same rule.
static bool has_contrast(const std::vector<uint8_t>& pixels)
{
    const uint64_t count = pixels.size() / 3;
    uint64_t spread = 0; // count * count times the sum of the three variances
    for (size_t channel = 0; channel < 3; ++channel) {
        uint64_t sum = 0;
        uint64_t squares = 0;
        for (size_t i = channel; i < pixels.size(); i += 3) {
            const uint64_t value = pixels[i];
            sum += value;
            squares += value * value;
        }
        spread += count * squares - sum * sum;
    }
    return spread >= 3 * count * count;
}

static std::optional<std::string> check_until(const UntilSpec& until)
{
    // Compared by subtraction so that huge values cannot overflow.
    if (until.w <= 0 || until.h <= 0 || until.x < 0 || until.y < 0 || until.w > ScreenWidth - until.x ||
        until.h > ScreenHeight - until.y) {
        return "until.rect must be a non-empty area inside 1280x720";
    }
    if (until.pixels.size() != static_cast<size_t>(until.w) * until.h * 3) {
        return "until.image must be exactly as large as until.rect";
    }
    if (!has_contrast(until.pixels)) {
        return "until.image is almost a single colour, which cannot be compared";
    }
    // Written this way round so that NaN is refused too.
    if (!(until.threshold >= 0.0 && until.threshold <= 1.0)) {
        return "until.threshold must be between 0 and 1";
    }
    if (until.max_frames < 1) {
        return "until.max_frames must be at least 1";
    }
    return std::nullopt;
}

static std::optional<std::string>
    check_action(bool fast_input, const std::vector<FastActionView>& actions, size_t index)
{
    const FastActionView& action = actions[index];
    const FastFields& fast = action.fast;
    const bool times_itself = fast.advance != 0 || fast.until;

    if (!fast_input && (fast.chain || times_itself || fast.expect_frames)) {
        return "chain, advance, until and expect_frames need \"fast_input\": true";
    }
    if (fast.expect_frames) {
        if (!fast.chain) {
            return "expect_frames needs \"chain\": true, because it counts from the action before";
        }
        if (*fast.expect_frames < 1 || *fast.expect_frames > MaxExpectFrames) {
            return "expect_frames must be from 1 to " + std::to_string(MaxExpectFrames);
        }
    }
    if (fast.chain) {
        if (index == 0) {
            return "the first action cannot be chained";
        }
        if (action.kind == FastKind::Other) {
            return "only Deploy, Skill and Retreat can be chained";
        }
        if (actions[index - 1].kind == FastKind::Other) {
            return "cannot chain to the action before, which is not a Deploy, Skill or Retreat";
        }
        if (action.has_trigger || action.has_delay) {
            return "a chained action cannot have a delay or a trigger other than cost_changes, put it on the first "
                   "action of the chain";
        }
    }
    if (times_itself && action.kind == FastKind::Other) {
        return "advance and until work only on Deploy, Skill and Retreat";
    }
    if (fast.advance < 0) {
        return "advance cannot be negative";
    }
    if (fast.until) {
        return check_until(*fast.until);
    }
    return std::nullopt;
}

std::optional<std::string> validate_fast(bool fast_input, const std::vector<FastActionView>& actions)
{
    for (size_t index = 0; index < actions.size(); ++index) {
        if (auto error = check_action(fast_input, actions, index)) {
            return "action " + std::to_string(index) + ": " + *error;
        }
    }
    return std::nullopt;
}

std::vector<ChainRange> group_chains(const std::vector<FastActionView>& actions)
{
    std::vector<ChainRange> ranges;
    for (size_t index = 0; index < actions.size(); ++index) {
        if (actions[index].fast.chain && !ranges.empty()) {
            ranges.back().end = index + 1;
        }
        else {
            ranges.push_back({ index, index + 1 });
        }
    }
    return ranges;
}

// The 6-bit value of a base64 character, or -1.
static int base64_value(char c)
{
    if (c >= 'A' && c <= 'Z') {
        return c - 'A';
    }
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 26;
    }
    if (c >= '0' && c <= '9') {
        return c - '0' + 52;
    }
    if (c == '+') {
        return 62;
    }
    if (c == '/') {
        return 63;
    }
    return -1;
}

std::optional<std::vector<uint8_t>> decode_base64(std::string_view text)
{
    if (text.size() % 4 != 0) {
        return std::nullopt;
    }
    // At most two '=' at the very end; any other '=' is refused as a bad character.
    for (int padding = 0; padding < 2 && text.ends_with('='); ++padding) {
        text.remove_suffix(1);
    }

    std::vector<uint8_t> bytes;
    bytes.reserve(text.size() * 3 / 4);
    uint32_t buffer = 0;
    int bits = 0;
    for (char c : text) {
        const int value = base64_value(c);
        if (value < 0) {
            return std::nullopt;
        }
        buffer = (buffer << 6) | static_cast<uint32_t>(value);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            bytes.push_back(static_cast<uint8_t>(buffer >> bits));
        }
    }
    return bytes;
}
} // namespace asst::fast
