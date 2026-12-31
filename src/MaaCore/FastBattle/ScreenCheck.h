#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "TouchSteps.h"

// Reads the parts of a battle screenshot that MAA has no recognition for.
// Standard library only, so fast_tests can build it without MaaCore.
namespace asst::fast
{
// A 1280x720 screenshot, three bytes per pixel in the order blue, green, red. Does not own the pixels.
struct Picture
{
    const uint8_t* pixels = nullptr;
    int width = 0;
    int height = 0;
    size_t row_bytes = 0;
};

// The pause button shows its triangle, so the game is paused. False while the direction wheel covers the
// screen, because the button is dimmed then.
bool shows_play_icon(const Picture& picture);

// A field operator is selected and can be retreated. at is the centre of the retreat button.
// For a paused game only: the button's colours are measured there.
bool shows_retreat_button(const Picture& picture, Pos at);

// A point on the red button that cancels a deployment while the direction wheel shows.
std::optional<Pos> find_cancel_button(const Picture& picture);

// Nothing on the map moved between two screenshots. Leaves out the operator's portrait and the hotbar.
bool same_view(const Picture& before, const Picture& after);

// The selected hotbar card, given the cards from before it was selected and those recognised now: a selected
// card is raised, so it is the one that is missing. nullopt unless exactly one is.
std::optional<Pos> raised_card(const std::vector<Pos>& before, const std::vector<Pos>& now);
} // namespace asst::fast
