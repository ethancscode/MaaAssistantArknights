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

static std::optional<std::string> best_fit(const std::vector<AvatarScore>& scores)
{
    // In 1689 readings of 7 operators from two recorded battles, the right one scored at least 0.86 and no other one of
    // the same role above 0.50.
    static constexpr double MinScore = 0.7;
    static constexpr double MinLead = 0.15; // over every other operator

    const auto best = std::ranges::max_element(scores, {}, &AvatarScore::score);
    if (best == scores.end() || best->score < MinScore) {
        return std::nullopt;
    }
    const bool sure = std::ranges::all_of(scores, [&](const AvatarScore& other) {
        return other.name == best->name || best->score - other.score >= MinLead;
    });
    return sure ? std::make_optional(best->name) : std::nullopt;
}

std::vector<std::optional<std::string>>
    name_covered_cards(const std::vector<std::vector<AvatarScore>>& cards, const std::vector<std::string>& taken)
{
    std::vector<std::optional<std::string>> found;
    for (const auto& scores : cards) {
        found.emplace_back(best_fit(scores));
    }
    auto names = found;
    for (auto& name : names) {
        if (name && (std::ranges::count(found, name) > 1 || std::ranges::count(taken, *name) > 0)) {
            name.reset();
        }
    }
    return names;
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

TapResult tap_result(bool panel_shows, int64_t ms_since_tap, int settle_ms)
{
    if (panel_shows) {
        return TapResult::Worked;
    }
    return ms_since_tap >= settle_ms ? TapResult::Ignored : TapResult::NotYetKnown;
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
