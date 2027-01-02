#include "StepView.h"

namespace asst::fast
{
bool under_card_panel(Pos at)
{
    // Measured on 1280x720, with some room. Above it, the panel is only a shadow that lets taps through.
    static constexpr int Right = 485;
    static constexpr int Top = 375;
    return at.x < Right && at.y > Top;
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
