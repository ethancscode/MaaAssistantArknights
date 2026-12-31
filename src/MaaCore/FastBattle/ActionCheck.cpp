#include "ActionCheck.h"

#include <algorithm>

namespace asst::fast
{
CardState card_state(const std::optional<std::vector<CardKind>>& cards, size_t cards_before)
{
    if (!cards) {
        return CardState::Unknown;
    }
    if (std::ranges::find(*cards, CardKind::Wanted) != cards->end()) {
        return CardState::There;
    }
    const bool complete = cards->size() + 1 >= cards_before;
    const bool recognised = std::ranges::find(*cards, CardKind::Unrecognised) == cards->end();
    return complete && recognised ? CardState::Gone : CardState::Unknown;
}

bool button_worked(bool tapped, PanelEnd end)
{
    switch (end) {
    case PanelEnd::ClosedItself:
        return true;
    case PanelEnd::StillOpen:
        return false;
    case PanelEnd::NotSeen:
        // The button showed when it was tapped, and doing the action twice is worse than not at all.
        return tapped;
    }
    return tapped;
}

Undo what_to_undo(const std::optional<Selection>& seen)
{
    if (!seen) {
        return Undo::Nothing;
    }
    if (seen->wheel) {
        return Undo::CancelDeployment;
    }
    if (!seen->selected) {
        return Undo::Nothing;
    }
    return seen->card && !seen->retreat_button ? Undo::DeselectCard : Undo::DeselectOperator;
}
} // namespace asst::fast
