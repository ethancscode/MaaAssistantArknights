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

// Places from a recorded battle, seen with a card selected.
static int test_under_card_panel()
{
    CHECK(under_card_panel({ 439, 442 })); // four taps on an operator here did nothing
    CHECK(!under_card_panel({ 358, 268 }));
    CHECK(!under_card_panel({ 535, 435 }));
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
                       test_stays_selected,
                       test_card_becomes_usable,
                       test_card_moved,
                       test_missed_tap,
                       test_cannot_clear }) {
        failed += test() != 0;
    }
    return failed;
}
