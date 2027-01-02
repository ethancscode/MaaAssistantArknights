#pragma once

// Chooses the view in which the paused game is stepped and compared with a picture.
// Standard library only, so fast_tests can build it without MaaCore.
#include <cstddef>
#include <optional>
#include <vector>

#include "TouchSteps.h"

namespace asst::fast
{
// Whether this place, as seen with a card selected, is covered by the panel about the card's operator, so that a tap
// does not reach the map.
bool under_card_panel(Pos at);

// Where to tap the operator on this tile while a card is selected: the tile's centre, or if the panel covers that, a
// point on the part of the tile to the right of the panel. nullopt if that part is too small. left and right are the
// centres of the neighbouring tiles, all as seen with a card selected; at the edge of the map one is missing.
std::optional<Pos> card_view_target(Pos tile, std::optional<Pos> left, std::optional<Pos> right);

// The card to tap to slow the game: the first that is not on cooldown, else the first, which slows it as well. cooling
// tells for each hotbar card whether it is on cooldown. nullopt if there is no card.
std::optional<size_t> card_to_tap(const std::vector<bool>& cooling);

class ICardScreen
{
public:
    virtual ~ICardScreen() = default;

    virtual bool card_selected() const = 0; // false if that is not known for sure
    virtual bool card_usable() const = 0;   // there is a card to select, as of the last read_cards()
    virtual bool read_cards() = 0;          // deselects everything, then reads the hotbar. False if that failed
    virtual bool select_card() = 0;         // selects the card to tap. False if that was not seen to work
};

// Selects a card, which slows the game and moves the camera, or nothing if there is no card. False if nothing could be
// deselected. If selecting fails, nothing is selected and card_usable() is still true.
bool enter_step_view(ICardScreen& screen);
} // namespace asst::fast
