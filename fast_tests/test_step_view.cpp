#include <optional>

#include "../src/MaaCore/FastBattle/StepView.h"
#include "check.h"

using namespace asst::fast;

// A paused game with at most one usable card, which can change its place.
struct FakeCards : ICardScreen
{
    std::optional<int> card;  // where it is
    std::optional<int> known; // where it was last read
    bool selected = false;
    bool clears = true;
    int missed_taps = 0;
    int taps = 0;

    bool card_selected() const override { return selected; }

    bool card_usable() const override { return known.has_value(); }

    bool read_cards() override
    {
        if (clears) {
            selected = false;
            known = card;
        }
        return clears;
    }

    bool select_card() override
    {
        ++taps;
        if (missed_taps > 0) {
            --missed_taps;
            return false;
        }
        selected = card && known == card;
        return selected;
    }
};

// Taps from recorded battles, with a card selected.
static int test_under_card_panel()
{
    for (const Pos ignored : { Pos { 425, 442 }, Pos { 478, 442 }, Pos { 523, 427 }, Pos { 535, 435 } }) {
        CHECK(under_card_panel(ignored));
    }
    for (const Pos worked : { Pos { 539, 439 }, Pos { 546, 419 }, Pos { 358, 268 } }) {
        CHECK(!under_card_panel(worked));
    }
    // Higher up, on an operator on (1,3), and two taps that worked.
    for (const Pos ignored : { Pos { 352, 330 }, Pos { 345, 345 }, Pos { 352, 347 }, Pos { 352, 367 } }) {
        CHECK(under_card_panel(ignored));
    }
    for (const Pos worked : { Pos { 544, 271 }, Pos { 358, 268 } }) {
        CHECK(!under_card_panel(worked));
    }
    return 0;
}

static int test_card_to_tap()
{
    CHECK(card_to_tap({ true, false, false }) == 1);
    CHECK(card_to_tap({ true, true }) == 0);
    CHECK(!card_to_tap({}));
    return 0;
}

// Tiles of 1-7.
static int test_card_view_target()
{
    const auto is_at = [](const std::optional<Pos>& target, int x, int y) {
        return target && target->x == x && target->y == y;
    };
    const Pos at_2_4 { 439, 442 };
    const Pos at_3_4 { 535, 435 };
    const Pos at_4_4 { 633, 427 };

    // Partly under the panel: still on its own tile, and beyond every tap that failed.
    CHECK(is_at(card_view_target(at_3_4, at_2_4, at_4_4), 549, 434));
    // No part is free.
    CHECK(!card_view_target(at_2_4, Pos { 330, 433 }, at_3_4));
    // Clear of the panel.
    CHECK(is_at(card_view_target(at_4_4, at_3_4, Pos { 730, 400 }), 633, 427));
    CHECK(is_at(card_view_target({ 358, 268 }, Pos { 274, 277 }, Pos { 457, 280 }), 358, 268));

    // At the edge of the map, one neighbour tells the size.
    CHECK(is_at(card_view_target(at_3_4, at_2_4, std::nullopt), 549, 434));
    CHECK(is_at(card_view_target(at_3_4, std::nullopt, at_4_4), 549, 434));
    CHECK(!card_view_target(at_3_4, std::nullopt, std::nullopt));

    // Higher up the panel covers the tile of (1,3) too, and no part of it is free.
    CHECK(!card_view_target({ 352, 367 }, Pos { 256, 367 }, Pos { 448, 367 }));

    // Free, but too close to the next tile: that one begins at 560.
    CHECK(is_at(card_view_target({ 520, 435 }, Pos { 440, 435 }, Pos { 600, 435 }), 549, 435));
    CHECK(!card_view_target({ 510, 435 }, Pos { 410, 435 }, Pos { 600, 435 }));
    return 0;
}

static int test_stays_selected()
{
    FakeCards game;
    game.card = 1;
    CHECK(enter_step_view(game) && game.selected);
    CHECK(enter_step_view(game) && game.selected && game.taps == 1);
    return 0;
}

// A cooldown ends while the game is stepped.
static int test_card_becomes_usable()
{
    FakeCards game;
    CHECK(enter_step_view(game) && !game.selected);
    CHECK(enter_step_view(game) && !game.selected && game.taps == 0);
    game.card = 1;
    CHECK(enter_step_view(game) && game.selected);
    return 0;
}

static int test_card_moved()
{
    FakeCards game;
    game.card = 1;
    CHECK(game.read_cards());
    game.card = 2;
    CHECK(enter_step_view(game) && game.selected);
    return 0;
}

static int test_missed_tap()
{
    FakeCards game;
    game.card = 1;
    game.missed_taps = 1;
    CHECK(enter_step_view(game) && !game.selected && game.card_usable());
    game.card = 2;
    CHECK(enter_step_view(game) && game.selected && game.taps == 2);
    return 0;
}

static int test_cannot_clear()
{
    FakeCards game;
    game.card = 1;
    game.clears = false;
    CHECK(!enter_step_view(game) && game.taps == 0);
    return 0;
}

int main()
{
    int failed = 0;
    for (auto test : { test_under_card_panel,
                       test_card_view_target,
                       test_card_to_tap,
                       test_stays_selected,
                       test_card_becomes_usable,
                       test_card_moved,
                       test_missed_tap,
                       test_cannot_clear }) {
        failed += test() != 0;
    }
    return failed;
}
