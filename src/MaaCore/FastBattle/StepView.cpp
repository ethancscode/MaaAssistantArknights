#include "StepView.h"

#include <algorithm>
#include <climits>

namespace asst::fast
{
// The panel on 1280x720. It takes taps further to the right than it is drawn: of the taps on operators below y = 375,
// those at x = 425 to 478, 523 and 535 (30 of 30) did nothing, those at 539 and 546 worked. Higher up, taps at x = 335
// to 352 and y = 330 to 367 did nothing either, and taps at y = 268 and 271 worked. So it is taken to start at the top
// of its blue health bar, y = 328, with the same right edge, which was not measured there. Two taps above that, at
// (345, 312) and (352, 322), did nothing either. Why is not known: they may have been off the operator's tile.
static constexpr int PanelRight = 539;
static constexpr int PanelTop = 328;

bool under_card_panel(Pos at)
{
    return at.x < PanelRight && at.y > PanelTop;
}

std::optional<Pos> card_view_target(Pos tile, std::optional<Pos> left, std::optional<Pos> right)
{
    static constexpr int Margin = 10; // to the panel and to the next tile

    if (!under_card_panel(tile)) {
        return tile;
    }
    if (!left && !right) {
        return std::nullopt; // the size of the tile is not known
    }
    // The nearer neighbour counts, because tiles of another height are moved.
    const int to_left = left ? tile.x - left->x : INT_MAX;
    const int to_right = right ? right->x - tile.x : INT_MAX;
    const int tile_right = tile.x + std::min(to_left, to_right) / 2;
    const int x = PanelRight + Margin;
    if (x > tile_right - Margin) {
        return std::nullopt;
    }
    // Rows are not level on the screen.
    const Pos from = right ? tile : *left;
    const Pos to = right ? *right : tile;
    return Pos { x, tile.y + (to.y - from.y) * (x - tile.x) / (to.x - from.x) };
}

std::optional<size_t> card_to_tap(const std::vector<bool>& cooling)
{
    if (cooling.empty()) {
        return std::nullopt;
    }
    const auto free = std::ranges::find(cooling, false);
    return free == cooling.end() ? 0 : static_cast<size_t>(free - cooling.begin());
}

bool enter_step_view(ICardScreen& screen)
{
    if (screen.card_selected()) {
        return true;
    }
    // Always read again: cooldowns end and actions move the cards.
    if (!screen.read_cards()) {
        return false;
    }
    return !screen.card_usable() || screen.select_card() || screen.read_cards();
}
} // namespace asst::fast
