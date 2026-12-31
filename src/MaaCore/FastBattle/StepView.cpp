#include "StepView.h"

namespace asst::fast
{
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
