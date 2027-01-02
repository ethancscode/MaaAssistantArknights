#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <string>
#include <vector>

#include "../src/MaaCore/FastBattle/FastFields.h"
#include "check.h"

using namespace asst::fast;

static std::vector<FastActionView> views(std::initializer_list<bool> chains)
{
    std::vector<FastActionView> result;
    for (bool chain : chains) {
        FastActionView view { FastKind::Deploy, {}, false, false };
        view.fast.chain = chain;
        result.push_back(view);
    }
    return result;
}

// count pixels, alternately of two greys.
static std::vector<uint8_t> two_greys(size_t count, uint8_t first, uint8_t second)
{
    std::vector<uint8_t> pixels;
    for (size_t i = 0; i < count; ++i) {
        pixels.insert(pixels.end(), 3, i % 2 ? second : first);
    }
    return pixels;
}

static UntilSpec until_spec()
{
    UntilSpec spec;
    spec.x = 10;
    spec.y = 20;
    spec.w = 30;
    spec.h = 40;
    spec.pixels = two_greys(30 * 40, 100, 102);
    return spec;
}

// The error must exist and name this action.
static bool fails_at(const std::optional<std::string>& error, size_t index)
{
    return error && error->find("action " + std::to_string(index) + ":") != std::string::npos;
}

static int test_valid()
{
    auto chain = views({ false, true, true });
    chain[0].has_trigger = true;
    chain[0].has_delay = true;
    chain[1].kind = FastKind::Skill;
    chain[2].kind = FastKind::Retreat;
    chain[0].fast.advance = 3;
    chain[1].fast.advance = 1;
    chain[2].fast.until = until_spec();
    CHECK(!validate_fast(true, chain));

    // Old strategy: none of the new fields, with and without fast_input.
    auto old = views({ false, false });
    old[0].kind = FastKind::Other;
    old[1].has_trigger = true;
    old[1].has_delay = true;
    CHECK(!validate_fast(false, old));
    CHECK(!validate_fast(true, old));
    CHECK(!validate_fast(false, {}));
    return 0;
}

static int test_chain_rules()
{
    CHECK(fails_at(validate_fast(true, views({ true })), 0));

    auto other = views({ false, false, true });
    other[2].kind = FastKind::Other;
    CHECK(fails_at(validate_fast(true, other), 2));

    auto after_other = views({ false, false, true });
    after_other[1].kind = FastKind::Other;
    CHECK(fails_at(validate_fast(true, after_other), 2));

    auto triggered = views({ false, true });
    triggered[1].has_trigger = true;
    CHECK(fails_at(validate_fast(true, triggered), 1));

    // The DP change since the action before is the one thing a chained action can wait for.
    auto waits_for_dp = views({ false, true, true });
    waits_for_dp[1].fast.cost_changes = 4;
    waits_for_dp[2].kind = FastKind::Retreat;
    waits_for_dp[2].fast.cost_changes = -10;
    CHECK(!validate_fast(true, waits_for_dp));

    auto delayed = views({ false, true });
    delayed[1].has_delay = true;
    CHECK(fails_at(validate_fast(true, delayed), 1));
    return 0;
}

static int test_expect_frames()
{
    auto chain = views({ false, true, true });
    chain[1].fast.expect_frames = 1;
    chain[2].fast.expect_frames = 900;
    chain[2].fast.cost_changes = 4;
    CHECK(!validate_fast(true, chain));
    CHECK(fails_at(validate_fast(false, chain), 1));

    chain[2].fast.expect_frames = MaxExpectFrames;
    CHECK(!validate_fast(true, chain));
    for (int frames : { 0, -5, MaxExpectFrames + 1, 2'147'483'647 }) {
        chain[2].fast.expect_frames = frames;
        CHECK(fails_at(validate_fast(true, chain), 2));
    }

    // There is no action before it to count from.
    auto first = views({ false, false });
    first[1].fast.expect_frames = 30;
    CHECK(fails_at(validate_fast(true, first), 1));
    CHECK(fails_at(validate_fast(false, first), 1));
    return 0;
}

static int test_needs_fast_input()
{
    CHECK(fails_at(validate_fast(false, views({ false, true })), 1));

    auto advance = views({ false, false });
    advance[1].fast.advance = 2;
    CHECK(fails_at(validate_fast(false, advance), 1));

    auto until = views({ false });
    until[0].fast.until = until_spec();
    CHECK(fails_at(validate_fast(false, until), 0));
    return 0;
}

static int test_advance_and_until()
{
    auto negative = views({ false });
    negative[0].fast.advance = -1;
    CHECK(fails_at(validate_fast(true, negative), 0));

    auto advance_other = views({ false, false });
    advance_other[1].kind = FastKind::Other;
    advance_other[1].fast.advance = 1;
    CHECK(fails_at(validate_fast(true, advance_other), 1));

    auto until_other = views({ false });
    until_other[0].kind = FastKind::Other;
    until_other[0].fast.until = until_spec();
    CHECK(fails_at(validate_fast(true, until_other), 0));
    return 0;
}

static std::optional<std::string> validate_until(const UntilSpec& spec)
{
    auto actions = views({ false, false });
    actions[1].fast.until = spec;
    return validate_fast(true, actions);
}

static int test_until_values()
{
    auto spec = until_spec();
    spec.max_frames = 0;
    CHECK(fails_at(validate_until(spec), 1));

    for (double threshold : { -0.1, 1.1, std::nan("") }) {
        spec = until_spec();
        spec.threshold = threshold;
        CHECK(fails_at(validate_until(spec), 1));
    }
    for (double threshold : { 0.0, 1.0 }) {
        spec = until_spec();
        spec.threshold = threshold;
        CHECK(!validate_until(spec));
    }

    spec = until_spec();
    spec.pixels.clear();
    CHECK(fails_at(validate_until(spec), 1));
    spec.pixels.resize(30 * 40 * 3 - 1);
    CHECK(fails_at(validate_until(spec), 1));

    struct Area
    {
        int x, y, w, h;
    };

    const Area bad[] = {
        { 0, 0, 0, 10 },     { 0, 0, 10, 0 },   { 0, 0, -5, 10 },           { 0, 0, 10, -5 },
        { -1, 0, 10, 10 },   { 0, -1, 10, 10 }, { 1271, 0, 10, 10 },        { 0, 711, 10, 10 },
        { 2000, 0, 10, 10 }, { 0, 0, 1281, 1 }, { 1, 0, 2'147'483'647, 1 },
    };
    for (const auto& area : bad) {
        spec = until_spec();
        spec.x = area.x;
        spec.y = area.y;
        spec.w = area.w;
        spec.h = area.h;
        const auto error = validate_until(spec);
        CHECK(fails_at(error, 1) && error->find("until.rect must be") != std::string::npos);
    }

    spec = until_spec();
    spec.x = 0;
    spec.y = 0;
    spec.w = 1280;
    spec.h = 720;
    spec.pixels = two_greys(1280 * 720, 0, 255);
    CHECK(!validate_until(spec));
    return 0;
}

// The comparison takes such a picture to fit everywhere, or compares only noise. Keep in step with test_probe.py.
static int test_until_needs_contrast()
{
    const auto refused = [](const UntilSpec& spec) {
        const auto error = validate_until(spec);
        return fails_at(error, 1) && error->find("single colour") != std::string::npos;
    };

    UntilSpec spec = until_spec();
    for (uint8_t grey : { 0, 100, 255 }) {
        spec.pixels = two_greys(30 * 40, grey, grey);
        CHECK(refused(spec));
    }
    spec.pixels = two_greys(30 * 40, 100, 101);
    CHECK(refused(spec));
    spec.pixels = two_greys(30 * 40, 100, 102);
    CHECK(!validate_until(spec));

    // One colour, though the channels differ from each other.
    for (size_t i = 0; i < spec.pixels.size(); ++i) {
        spec.pixels[i] = std::vector<uint8_t> { 10, 200, 60 }[i % 3];
    }
    CHECK(refused(spec));
    spec.pixels[0] = 14;
    CHECK(refused(spec));
    // Contrast in one channel is enough.
    for (size_t i = 0; i < spec.pixels.size(); i += 6) {
        spec.pixels[i] = 14;
    }
    CHECK(!validate_until(spec));

    spec.w = 1;
    spec.h = 1;
    spec.pixels = { 1, 2, 3 };
    CHECK(refused(spec));

    spec = until_spec();
    spec.x = 0;
    spec.y = 0;
    spec.w = 1280;
    spec.h = 720;
    spec.pixels.assign(1280 * 720 * 3, 255);
    CHECK(refused(spec));
    return 0;
}

static int test_group_chains()
{
    CHECK(group_chains(views({ false, true, true, false })) == (std::vector<ChainRange> { { 0, 3 }, { 3, 4 } }));
    CHECK(group_chains(views({ false, false })) == (std::vector<ChainRange> { { 0, 1 }, { 1, 2 } }));
    CHECK(group_chains(views({ false, false, true })) == (std::vector<ChainRange> { { 0, 1 }, { 1, 3 } }));
    CHECK(group_chains({}).empty());
    return 0;
}

static int test_base64()
{
    using Bytes = std::vector<uint8_t>;
    CHECK(decode_base64("TUFB") == (Bytes { 'M', 'A', 'A' }));
    CHECK(decode_base64("TUE=") == (Bytes { 'M', 'A' }));
    CHECK(decode_base64("TQ==") == (Bytes { 'M' }));
    CHECK(decode_base64("+/8A") == (Bytes { 0xFB, 0xFF, 0x00 }));
    CHECK(decode_base64("TUFBTQ==") == (Bytes { 'M', 'A', 'A', 'M' }));
    CHECK(decode_base64("") == Bytes {});

    for (const char* text :
         { "T*FB", "TUF", "TUFBT", "TQ=", "T===", "====", "TQ=A", "TQ==TUFB", "TU-_", "TU B", "TUFB\n" }) {
        CHECK(!decode_base64(text));
    }
    return 0;
}

int main()
{
    for (auto test : { test_valid,
                       test_chain_rules,
                       test_expect_frames,
                       test_needs_fast_input,
                       test_advance_and_until,
                       test_until_values,
                       test_until_needs_contrast,
                       test_group_chains,
                       test_base64 }) {
        if (int r = test()) {
            return r;
        }
    }
}
