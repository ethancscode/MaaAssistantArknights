#include "DpBar.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace asst::fast
{
static constexpr int BarSteps = 30;
static constexpr int FullDp = 99;

std::optional<int> bar_frame(const Picture& picture)
{
    static constexpr int Left = 1160, Top = 541, Width = 120, Height = 3;
    static constexpr double PixelsPerStep = 4.135;
    static constexpr int MinLit = 90;
    static constexpr double MinOfBrightest = 0.6;

    if (!picture.pixels || picture.width != 1280 || picture.height != 720) {
        return std::nullopt;
    }
    std::array<int, Width> columns {}; // the brightest pixel of each
    for (int y = Top; y < Top + Height; ++y) {
        const uint8_t* row = picture.pixels + static_cast<size_t>(y) * picture.row_bytes;
        for (int x = 0; x < Width; ++x) {
            const uint8_t* pixel = row + static_cast<size_t>(Left + x) * 3;
            // Grey as in the measurements: blue, green and red weighted as the eye sees them.
            const int brightness = (29 * pixel[0] + 150 * pixel[1] + 77 * pixel[2]) >> 8;
            columns[x] = std::max(columns[x], brightness);
        }
    }

    // Relative to the brightest, because the pause dims the screen.
    const double limit = std::max<double>(MinLit, MinOfBrightest * *std::ranges::max_element(columns));
    const auto is_lit = [limit](int brightness) { return brightness > limit; };
    const auto end_of_bar = std::ranges::find_if_not(columns, is_lit);
    if (std::any_of(end_of_bar, columns.end(), is_lit)) {
        return std::nullopt;
    }
    const auto lit = static_cast<double>(end_of_bar - columns.begin());
    return std::min(BarSteps - 1, static_cast<int>(std::lround(lit / PixelsPerStep)));
}

std::optional<int> frames_passed(int before, int after, double expected)
{
    static constexpr double MaxOff = 8;

    // The readings leave open how often the bar started over.
    const int least = ((after - before) % BarSteps + BarSteps) % BarSteps;
    const double rounds = std::max(0.0, std::round((expected - least) / BarSteps));
    const double frames = least + rounds * BarSteps;
    if (std::abs(frames - expected) > MaxOff) {
        return std::nullopt;
    }
    return static_cast<int>(frames);
}

std::optional<int>
    frames_by_bar(std::optional<int> before, std::optional<int> after, std::optional<int> dp, double expected)
{
    if (!before || !after || dp == FullDp) {
        return std::nullopt;
    }
    return frames_passed(*before, *after, expected);
}

bool timed_part_ran(std::optional<int> dp_before, std::optional<int> dp_after, int frames)
{
    if (!dp_before || !dp_after || *dp_before >= FullDp || *dp_after >= FullDp) {
        return true;
    }
    // Whole numbers can show one less than passed.
    return (*dp_after - *dp_before + 1) * BarSteps >= frames;
}
} // namespace asst::fast
