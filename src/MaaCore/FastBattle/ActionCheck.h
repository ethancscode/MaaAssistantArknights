#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Decides from what was seen whether an action took effect, and what is left to undo.
// Standard library only, so fast_tests can build it without MaaCore.
namespace asst::fast
{
// What a card of the hotbar is, for the operator being looked for.
enum class CardKind
{
    Wanted,
    Other,
    Unrecognised, // could be the wanted one
};

enum class CardState
{
    There,
    Gone,
    Unknown,
};

// cards is one reading of the hotbar, or nullopt if it failed. cards_before is the number of cards before the
// wanted one was dragged away. Nothing else can remove a card, so a reading that lacks more is incomplete.
CardState card_state(const std::optional<std::vector<CardKind>>& cards, size_t cards_before);

// How well a known operator's picture fits a card.
struct AvatarScore
{
    std::string name;
    double score = 0.0;
};

// Names cards that did not fit any picture as a whole, for example because the red DP marker lies on them. cards holds
// each one's scores with the marker's place left out. taken are the names of the other cards, which cannot show twice.
// A card gets no name if none fits, if two operators fit alike, or if its name is taken or would go to two cards.
std::vector<std::optional<std::string>>
    name_covered_cards(const std::vector<std::vector<AvatarScore>>& cards, const std::vector<std::string>& taken);

// Adds to a reading of the hotbar what the DP says, read before the drag and after it in the same pause. Nothing else
// can cost DP then, so a loss proves the deployment. can_stay is true for summons, whose card stays while some are
// left.
CardState card_after_drag(CardState card, bool can_stay, std::optional<int> dp_before, std::optional<int> dp_after);

// Whether the DP changed by at least this much: up if change is positive, down if it is negative. Unlike the ordinary
// cost_changes, which takes a rise from below 0 to a target still below 0 for a fall.
bool dp_changed(int before, int now, int change);

enum class TapResult
{
    Worked,
    NotYetKnown,
    Ignored,
};

// Whether a tap opened an operator's panel, by a screenshot taken that long after it. The panel opens with an animation
// of 0.13 s, so only after settle_ms does a screenshot without it show that the tap was ignored.
TapResult tap_result(bool panel_shows, int64_t ms_since_tap, int settle_ms);

// How the operator's panel closed after its skill or retreat button was tapped.
enum class PanelEnd
{
    NotSeen,
    StillOpen, // it had to be closed by deselecting the operator
    ClosedItself,
};

// Whether the button did its work. tapped is false if the tap may not have been sent.
bool button_worked(bool tapped, PanelEnd end);

struct Selection
{
    bool wheel = false;          // the direction wheel shows
    bool selected = false;       // a card or an operator is selected
    bool retreat_button = false; // the operator's panel shows
    bool card = false;           // it is known which card is selected
};

enum class Undo
{
    Nothing,
    CancelDeployment,
    DeselectCard,
    DeselectOperator,
};

// What to undo next so that nothing is selected. Without a screenshot that is nothing: tapping a card that is
// not selected selects it.
Undo what_to_undo(const std::optional<Selection>& seen);
} // namespace asst::fast
