#include <cstdint>
#include <vector>

#include "../src/MaaCore/FastBattle/DpBar.h"
#include "check.h"

using namespace asst::fast;

// A dark 1280x720 screenshot on which the DP bar can be drawn.
struct Screen
{
    static constexpr int Width = 1280, Height = 720;
    std::vector<uint8_t> bytes = std::vector<uint8_t>(static_cast<size_t>(Width) * Height * 3, 40);

    void box(int x, int y, int w, int h, int level)
    {
        for (int row = y; row < y + h; ++row) {
            for (int column = x; column < x + w; ++column) {
                const size_t at = (static_cast<size_t>(row) * Width + column) * 3;
                bytes[at] = bytes[at + 1] = bytes[at + 2] = static_cast<uint8_t>(level);
            }
        }
    }

    Picture picture() const { return { bytes.data(), Width, Height, static_cast<size_t>(Width) * 3 }; }

    std::optional<int> frame() const { return bar_frame(picture()); }
};

// w lit columns from the left end of the bar.
static Screen bar(int w, int level)
{
    Screen screen;
    screen.box(1160, 540, w, 5, level);
    return screen;
}

static Screen bar_with_gap(int w)
{
    Screen screen = bar(w, 255);
    screen.box(1160 + w / 2, 540, 1, 5, 40);
    return screen;
}

static int test_bar_frame()
{
    CHECK(bar(0, 255).frame() == 0);
    CHECK(bar(4, 255).frame() == 1);
    CHECK(bar(62, 255).frame() == 15);
    CHECK(bar(120, 255).frame() == 29);
    CHECK(bar(62, 110).frame() == 15); // dimmed by the pause
    return 0;
}

static int test_not_a_bar()
{
    CHECK(!bar_with_gap(62).frame());

    Screen not_at_the_left;
    not_at_the_left.box(1170, 540, 62, 5, 255);
    CHECK(!not_at_the_left.frame());

    CHECK(!bar_frame(Picture {}));

    const Screen full = bar(62, 255);
    Picture smaller = full.picture();
    smaller.height = 719;
    CHECK(!bar_frame(smaller));
    return 0;
}

static int test_lit_pixels()
{
    // One of the three rows is enough.
    for (int row : { 541, 542, 543 }) {
        Screen thin;
        thin.box(1160, row, 62, 1, 255);
        CHECK(thin.frame() == 15);
    }

    // Far darker than the brightest pixel does not count, even if it is not dark.
    Screen bright_rest = bar(62, 255);
    bright_rest.box(1222, 540, 58, 5, 140);
    CHECK(bright_rest.frame() == 15);

    CHECK(bar(62, 90).frame() == 0);
    return 0;
}

static int test_frames_passed()
{
    CHECK(frames_passed(10, 10, 90) == 90);
    CHECK(frames_passed(10, 12, 90) == 92);
    CHECK(frames_passed(1, 29, 90) == 88);
    CHECK(frames_passed(28, 0, 1) == 2);
    CHECK(frames_passed(5, 5, 0) == 0);
    CHECK(!frames_passed(10, 10, 100)); // DP is full, or comes at another rate
    CHECK(frames_passed(10, 18, 90) == 98);
    CHECK(!frames_passed(10, 19, 90));
    CHECK(!frames_passed(10, 5, 0)); // not 5 frames back
    return 0;
}

static int test_frames_by_bar()
{
    CHECK(frames_by_bar(10, 12, 98, 90) == 92);
    CHECK(frames_by_bar(10, 12, std::nullopt, 90) == 92);
    // At 99 the bar stands still, which looks like 90 frames here.
    CHECK(!frames_by_bar(10, 10, 99, 95));
    CHECK(!frames_by_bar(std::nullopt, 12, 50, 90));
    CHECK(!frames_by_bar(10, std::nullopt, 50, 90));
    CHECK(!frames_by_bar(10, 25, 50, 90));
    return 0;
}

// A timed part after which the game had to be paused once more, so that one of its two pause taps was missed.
static int test_timed_part_ran()
{
    // The first tap was missed: the game only ran until it was paused again, about half a second.
    CHECK(!timed_part_ran(20, 20, 150));
    CHECK(!timed_part_ran(20, 21, 150));
    CHECK(!timed_part_ran(20, 21, 91));
    CHECK(!timed_part_ran(20, 20, 60));

    // The last tap was missed: all of it ran, and more.
    CHECK(timed_part_ran(20, 25, 150));
    CHECK(timed_part_ran(20, 24, 149)); // whole numbers can show one less than passed
    CHECK(timed_part_ran(20, 21, 59));

    // Too short for the DP to tell.
    CHECK(timed_part_ran(20, 20, 30));
    CHECK(timed_part_ran(20, 20, 5));

    // A skill only adds DP.
    CHECK(timed_part_ran(20, 33, 150));

    // Nothing to go by.
    CHECK(timed_part_ran(std::nullopt, 20, 150));
    CHECK(timed_part_ran(20, std::nullopt, 150));
    CHECK(timed_part_ran(99, 99, 150));
    CHECK(timed_part_ran(98, 99, 150));
    return 0;
}

int main()
{
    int failed = 0;
    for (auto test : { test_bar_frame,
                       test_not_a_bar,
                       test_lit_pixels,
                       test_frames_passed,
                       test_frames_by_bar,
                       test_timed_part_ran }) {
        failed += test() != 0;
    }
    return failed;
}
