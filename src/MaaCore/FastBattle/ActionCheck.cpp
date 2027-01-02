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

std::optional<size_t> covered_card(const std::vector<AvatarScore>& scores)
{
    static constexpr double MinScore = 0.55;
    static constexpr double MinLead = 0.15; // over every other operator

    const auto best = std::ranges::max_element(scores, {}, &AvatarScore::score);
    if (best == scores.end() || best->score < MinScore) {
        return std::nullopt;
    }
    const bool sure = std::ranges::all_of(scores, [&](const AvatarScore& other) {
        return other.name == best->name || best->score - other.score >= MinLead;
    });
    return sure ? std::make_optional(static_cast<size_t>(best - scores.begin())) : std::nullopt;
}

CardState card_after_drag(CardState card, bool can_stay, std::optional<int> dp_before, std::optional<int> dp_after)
{
    const bool paid = dp_before && dp_after && *dp_after < *dp_before;
    const bool believed = card == CardState::Unknown || (card == CardState::There && can_stay);
    return paid && believed ? CardState::Gone : card;
}

bool dp_changed(int before, int now, int change)
{
    return change < 0 ? now <= before + change : now >= before + change;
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
