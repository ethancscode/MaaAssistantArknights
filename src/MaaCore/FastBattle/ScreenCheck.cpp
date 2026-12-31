#include "ScreenCheck.h"

#include <algorithm>
#include <array>
#include <cstdlib>

namespace asst::fast
{
struct Colour
{
    int blue = 0;
    int green = 0;
    int red = 0;

    int brightest() const { return std::max({ blue, green, red }); }

    int darkest() const { return std::min({ blue, green, red }); }
};

static bool contains(const Picture& picture, int left, int top, int right, int bottom)
{
    return picture.pixels && left >= 0 && top >= 0 && right <= picture.width && bottom <= picture.height;
}

static Colour colour_at(const Picture& picture, int x, int y)
{
    const uint8_t* pixel = picture.pixels + static_cast<size_t>(y) * picture.row_bytes + static_cast<size_t>(x) * 3;
    return { pixel[0], pixel[1], pixel[2] };
}

// Inside the triangle with these corners, given clockwise on the screen.
static bool in_triangle(const std::array<Pos, 3>& corners, int x, int y)
{
    for (size_t i = 0; i < corners.size(); ++i) {
        const Pos& from = corners[i];
        const Pos& to = corners[(i + 1) % corners.size()];
        if ((to.x - from.x) * (y - from.y) - (to.y - from.y) * (x - from.x) < 0) {
            return false;
        }
    }
    return true;
}

bool shows_play_icon(const Picture& picture)
{
    // The area of BattleHasStarted, and the triangle as measured in it.
    static constexpr int Left = 1178, Top = 33, Right = 1231, Bottom = 72;
    static constexpr std::array<Pos, 3> Icon { Pos { 1191, 40 }, Pos { 1224, 53 }, Pos { 1196, 66 } };
    static constexpr int White = 200;
    static constexpr double MinOverlap = 0.7; // measured: paused 0.89, running icon at most 0.36

    if (!contains(picture, Left, Top, Right, Bottom)) {
        return false;
    }
    int both = 0;
    int either = 0;
    for (int y = Top; y < Bottom; ++y) {
        for (int x = Left; x < Right; ++x) {
            const bool white = colour_at(picture, x, y).darkest() >= White;
            const bool icon = in_triangle(Icon, x, y);
            both += white && icon;
            either += white || icon;
        }
    }
    return both >= either * MinOverlap;
}

bool shows_retreat_button(const Picture& picture, Pos at)
{
    static constexpr int HalfWidth = 40, HalfHeight = 30;
    static constexpr int Black = 40;
    static constexpr double MinBlack = 0.7; // of the area
    static constexpr double MinFigure = 0.05;

    if (!contains(picture, at.x - HalfWidth, at.y - HalfHeight, at.x + HalfWidth, at.y + HalfHeight)) {
        return false;
    }
    int black = 0;
    int figure = 0;
    for (int y = at.y - HalfHeight; y < at.y + HalfHeight; ++y) {
        for (int x = at.x - HalfWidth; x < at.x + HalfWidth; ++x) {
            const Colour colour = colour_at(picture, x, y);
            black += colour.brightest() < Black;
            figure += colour.red > 120 && colour.green < 130 && colour.red * 2 > colour.green * 3;
        }
    }
    const int area = 4 * HalfWidth * HalfHeight;
    return black >= area * MinBlack && figure >= area * MinFigure;
}

std::optional<Pos> find_cancel_button(const Picture& picture)
{
    static constexpr int Size = 50;    // of the square searched for, which fits inside the button
    static constexpr int Step = 5;     // between the squares tried, and between the pixels read
    static constexpr int Bottom = 570; // the hotbar is below
    static constexpr double MinRed = 0.75;

    if (!contains(picture, 0, 0, Size, Bottom)) {
        return std::nullopt;
    }
    const int columns = picture.width / Step;
    const int rows = Bottom / Step;
    std::vector<char> red(static_cast<size_t>(columns) * rows);
    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < columns; ++column) {
            const Colour colour = colour_at(picture, column * Step, row * Step);
            red[static_cast<size_t>(row) * columns + column] =
                colour.red >= 100 && colour.green <= 35 && colour.blue <= 35;
        }
    }

    static constexpr int Side = Size / Step;
    int best = 0;
    // The button is larger than the square, so average the places that fit equally well.
    int64_t sum_x = 0;
    int64_t sum_y = 0;
    int places = 0;
    for (int row = 0; row + Side <= rows; ++row) {
        for (int column = 0; column + Side <= columns; ++column) {
            int count = 0;
            for (int y = row; y < row + Side; ++y) {
                for (int x = column; x < column + Side; ++x) {
                    count += red[static_cast<size_t>(y) * columns + x];
                }
            }
            if (count > best) {
                best = count;
                sum_x = sum_y = places = 0;
            }
            if (count == best) {
                sum_x += column * Step + Size / 2;
                sum_y += row * Step + Size / 2;
                ++places;
            }
        }
    }
    if (best < Side * Side * MinRed) {
        return std::nullopt;
    }
    return Pos { static_cast<int>(sum_x / places), static_cast<int>(sum_y / places) };
}

bool same_view(const Picture& before, const Picture& after)
{
    static constexpr int Left = 480, Top = 100, Right = 1280, Bottom = 560;
    static constexpr int Step = 8;
    static constexpr double MaxDifference = 1.0; // measured: same view below 0.6, camera moved 30 or more

    if (!contains(before, Left, Top, Right, Bottom) || !contains(after, Left, Top, Right, Bottom)) {
        return false;
    }
    int64_t difference = 0;
    int64_t values = 0;
    for (int y = Top; y < Bottom; y += Step) {
        for (int x = Left; x < Right; x += Step) {
            const Colour a = colour_at(before, x, y);
            const Colour b = colour_at(after, x, y);
            difference += std::abs(a.blue - b.blue) + std::abs(a.green - b.green) + std::abs(a.red - b.red);
            values += 3;
        }
    }
    return static_cast<double>(difference) <= MaxDifference * static_cast<double>(values);
}

std::optional<Pos> raised_card(const std::vector<Pos>& before, const std::vector<Pos>& now)
{
    static constexpr int SameCard = 40; // cards are about 120 apart, less when there are many

    std::optional<Pos> raised;
    for (const Pos& card : before) {
        const bool still_there =
            std::ranges::any_of(now, [&](const Pos& other) { return std::abs(other.x - card.x) < SameCard; });
        if (still_there) {
            continue;
        }
        if (raised) {
            return std::nullopt;
        }
        raised = card;
    }
    return raised;
}
} // namespace asst::fast
