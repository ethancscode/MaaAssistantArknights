#include "../src/MaaCore/FastBattle/ActionCheck.h"
#include "check.h"

using namespace asst::fast;

using Cards = std::vector<CardKind>;

static constexpr auto Wanted = CardKind::Wanted;
static constexpr auto Other = CardKind::Other;
static constexpr auto Unrecognised = CardKind::Unrecognised;

static int test_card_state()
{
    CHECK(card_state(Cards { Other, Wanted, Other }, 3) == CardState::There);
    CHECK(card_state(Cards { Other, Other }, 3) == CardState::Gone);
    CHECK(card_state(Cards { Other, Other, Other }, 3) == CardState::Gone); // a summoner's summons came
    CHECK(card_state(Cards {}, 1) == CardState::Gone);                      // it was the last card
    return 0;
}

static int test_failed_reading_is_unknown()
{
    CHECK(card_state(std::nullopt, 3) == CardState::Unknown);
    CHECK(card_state(std::nullopt, 1) == CardState::Unknown);
    CHECK(card_state(Cards {}, 3) == CardState::Unknown);
    CHECK(card_state(Cards { Other }, 3) == CardState::Unknown);
    CHECK(card_state(Cards { Other, Unrecognised }, 3) == CardState::Unknown);
    CHECK(card_state(Cards { Wanted }, 3) == CardState::There); // seen is seen
    return 0;
}

// The scores are from a recorded battle, where the DP marker lay on the card.
static int test_covered_card()
{
    CHECK(covered_card({ { "Bagpipe", 0.47 }, { "Saileach", 0.76 }, { "Closure", 0.2 } }) == 1);
    CHECK(covered_card({ { "Closure", 0.65 }, { "Saileach", 0.26 } }) == 0);
    CHECK(covered_card({ { "Tragodia", 0.73 } }) == 0);
    CHECK(!covered_card({ { "Bagpipe", 0.47 }, { "Closure", 0.25 } })); // nobody known
    CHECK(!covered_card({}));
    // Two operators who look alike cannot be told apart, but two pictures of one are fine.
    CHECK(!covered_card({ { "SilverAsh", 0.76 }, { "Saileach", 0.3 }, { "SilverAsh2", 0.7 } }));
    CHECK(covered_card({ { "SilverAsh", 0.74 }, { "SilverAsh", 0.76 }, { "Saileach", 0.3 } }) == 1);
    return 0;
}

static int test_dp_shows_placement()
{
    using enum CardState;
    // The card of somebody else could not be recognised, but only a deployment costs DP while the game is paused.
    CHECK(card_after_drag(Unknown, false, 22, 9) == Gone);
    CHECK(card_after_drag(Unknown, false, 4, -2) == Gone);
    CHECK(card_after_drag(Unknown, false, 9, 9) == Unknown);
    CHECK(card_after_drag(Unknown, false, std::nullopt, 9) == Unknown);
    CHECK(card_after_drag(Unknown, false, 22, std::nullopt) == Unknown);
    CHECK(card_after_drag(Gone, false, 22, 22) == Gone);
    // An operator whose card is there was not placed, whatever the DP was read as.
    CHECK(card_after_drag(There, false, 22, 9) == There);

    // The card of summons stays while some are left.
    CHECK(card_after_drag(There, true, 22, 9) == Gone);
    CHECK(card_after_drag(There, true, 0, 0) == There);
    CHECK(card_after_drag(Gone, true, 0, 0) == Gone);
    return 0;
}

static int test_dp_changed()
{
    CHECK(dp_changed(3, 7, 4) && dp_changed(3, 20, 4) && !dp_changed(3, 6, 4));
    CHECK(dp_changed(20, 16, -4) && dp_changed(20, 2, -4) && !dp_changed(20, 17, -4));
    // DP can be below 0.
    CHECK(!dp_changed(-6, -6, 4) && !dp_changed(-6, -3, 4) && dp_changed(-6, -2, 4));
    CHECK(!dp_changed(-2, 3, 10) && dp_changed(-2, 8, 10));
    CHECK(!dp_changed(2, 2, -4) && !dp_changed(2, -1, -4) && dp_changed(2, -2, -4));
    return 0;
}

static int test_button_worked()
{
    CHECK(button_worked(true, PanelEnd::ClosedItself));
    CHECK(button_worked(false, PanelEnd::ClosedItself));
    CHECK(!button_worked(true, PanelEnd::StillOpen));
    CHECK(!button_worked(false, PanelEnd::StillOpen));
    // Doing it twice is worse than not at all: a retreat could hit a neighbour.
    CHECK(button_worked(true, PanelEnd::NotSeen));
    CHECK(!button_worked(false, PanelEnd::NotSeen));
    return 0;
}

static int test_what_to_undo()
{
    CHECK(what_to_undo(std::nullopt) == Undo::Nothing);
    CHECK(what_to_undo(Selection {}) == Undo::Nothing);
    CHECK(what_to_undo(Selection { .wheel = true }) == Undo::CancelDeployment);
    CHECK(what_to_undo(Selection { .selected = true, .card = true }) == Undo::DeselectCard);
    CHECK(what_to_undo(Selection { .selected = true, .retreat_button = true, .card = true }) == Undo::DeselectOperator);
    CHECK(what_to_undo(Selection { .selected = true }) == Undo::DeselectOperator);
    CHECK(what_to_undo(Selection { .card = true }) == Undo::Nothing);
    return 0;
}

int main()
{
    int failed = 0;
    for (auto test : { test_card_state,
                       test_failed_reading_is_unknown,
                       test_covered_card,
                       test_dp_shows_placement,
                       test_dp_changed,
                       test_button_worked,
                       test_what_to_undo }) {
        failed += test() != 0;
    }
    return failed;
}
