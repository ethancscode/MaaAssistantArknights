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
    for (auto test : { test_card_state, test_failed_reading_is_unknown, test_button_worked, test_what_to_undo }) {
        failed += test() != 0;
    }
    return failed;
}
