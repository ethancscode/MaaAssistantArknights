#pragma once

// Chooses the view in which the paused game is stepped and compared with a picture.
// Standard library only, so fast_tests can build it without MaaCore.
#include "TouchSteps.h"

namespace asst::fast
{
// Whether this place, as seen with a card selected, is covered by the panel about the card's operator, so that a tap
// does not reach the map.
bool under_card_panel(Pos at);

class ICardScreen
{
public:
    virtual ~ICardScreen() = default;

    virtual bool card_selected() const = 0; // false if that is not known for sure
    virtual bool card_usable() const = 0;   // as of the last read_cards()
    virtual bool read_cards() = 0;          // deselects everything, then reads the hotbar. False if that failed
    virtual bool select_card() = 0;         // selects a usable card. False if that was not seen to work
};

// Selects a card, which slows the game and moves the camera, or nothing if no card is usable. False if nothing could be
// deselected. If selecting fails, nothing is selected and card_usable() is still true.
bool enter_step_view(ICardScreen& screen);
} // namespace asst::fast
