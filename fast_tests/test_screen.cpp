#include <algorithm>
#include <cstdlib>
#include <vector>

#include "../src/MaaCore/FastBattle/ScreenCheck.h"
#include "check.h"

using namespace asst::fast;

struct Canvas
{
    static constexpr int Width = 1280, Height = 720;
    // Wider rows than needed, as an image library may have.
    static constexpr int RowBytes = Width * 3 + 8;
    std::vector<uint8_t> bytes;

    explicit Canvas(int grey) :
        bytes(static_cast<size_t>(RowBytes) * Height, static_cast<uint8_t>(grey))
    {
    }

    void dot(int x, int y, int red, int green, int blue)
    {
        uint8_t* pixel = &bytes[static_cast<size_t>(y) * RowBytes + static_cast<size_t>(x) * 3];
        pixel[0] = static_cast<uint8_t>(blue);
        pixel[1] = static_cast<uint8_t>(green);
        pixel[2] = static_cast<uint8_t>(red);
    }

    void box(int x, int y, int w, int h, int red, int green, int blue)
    {
        for (int row = y; row < y + h; ++row) {
            for (int column = x; column < x + w; ++column) {
                dot(column, row, red, green, blue);
            }
        }
    }

    // The triangle as in the live screenshots: from (1191, 40) and (1196, 66) to its tip at (1224, 53).
    void play_icon(int grey)
    {
        for (int y = 40; y <= 66; ++y) {
            const int left = 1191 + (y - 40) * 5 / 26;
            const int width = 32 - std::abs(y - 53) * 31 / 13;
            box(left, y, std::max(width, 1), 1, grey, grey, grey);
        }
    }

    Picture picture() const { return { bytes.data(), Width, Height, RowBytes }; }
};

static int test_play_icon()
{
    Canvas paused(60);
    paused.play_icon(245);
    CHECK(shows_play_icon(paused.picture()));

    Canvas dimmed(30); // under the direction wheel
    dimmed.play_icon(85);
    CHECK(!shows_play_icon(dimmed.picture()));

    Canvas running(60); // two bars
    running.box(1188, 38, 11, 30, 255, 255, 255);
    running.box(1208, 38, 11, 30, 255, 255, 255);
    CHECK(!shows_play_icon(running.picture()));

    CHECK(!shows_play_icon(Canvas(255).picture())); // a white flash
    CHECK(!shows_play_icon(Canvas(60).picture()));
    CHECK(!shows_play_icon(Picture {}));
    return 0;
}

static int test_retreat_button()
{
    static constexpr Pos At { 600, 208 };
    Canvas selected(110);
    selected.box(556, 176, 90, 66, 12, 12, 12);
    selected.box(585, 195, 25, 14, 150, 40, 30);
    CHECK(shows_retreat_button(selected.picture(), At));

    Canvas no_figure(110);
    no_figure.box(556, 176, 90, 66, 12, 12, 12);
    CHECK(!shows_retreat_button(no_figure.picture(), At));

    CHECK(!shows_retreat_button(Canvas(110).picture(), At));
    CHECK(!shows_retreat_button(selected.picture(), { 10, 10 }));
    return 0;
}

static int test_cancel_button()
{
    Canvas wheel(40);
    wheel.box(694, 200, 100, 84, 145, 8, 8);
    wheel.box(728, 226, 14, 14, 255, 255, 255);
    const auto button = find_cancel_button(wheel.picture());
    CHECK(button && button->x > 704 && button->x < 784 && button->y > 210 && button->y < 274);

    CHECK(!find_cancel_button(Canvas(40).picture()));

    Canvas hotbar(40); // a red portrait on a card
    hotbar.box(1160, 600, 110, 110, 180, 10, 10);
    CHECK(!find_cancel_button(hotbar.picture()));
    return 0;
}

static int test_same_view()
{
    const Canvas before(80);
    Canvas portrait(80);
    portrait.box(0, 0, 470, 720, 200, 200, 200);
    portrait.box(1040, 590, 240, 130, 200, 200, 200);
    CHECK(same_view(before.picture(), portrait.picture()));

    Canvas moved(80);
    moved.box(600, 200, 200, 200, 160, 160, 160);
    CHECK(!same_view(before.picture(), moved.picture()));
    CHECK(!same_view(before.picture(), Picture {}));
    return 0;
}

static int test_raised_card()
{
    const std::vector<Pos> cards { { 983, 658 }, { 1102, 658 }, { 1220, 658 } };
    const auto raised = raised_card(cards, { { 984, 658 }, { 1220, 658 } });
    CHECK(raised && raised->x == 1102);
    CHECK(!raised_card(cards, cards));
    CHECK(!raised_card(cards, { { 983, 658 } })); // could be either of the two
    CHECK(raised_card({ { 1220, 658 } }, {}));
    CHECK(!raised_card({}, {}));
    return 0;
}

int main()
{
    for (auto test : { test_play_icon, test_retreat_button, test_cancel_button, test_same_view, test_raised_card }) {
        if (int r = test()) {
            return r;
        }
    }
}
