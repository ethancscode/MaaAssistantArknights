#include "ChainTimes.h"

#include <cmath>

namespace asst::fast
{
void ChainTimes::begin(ChainRange range)
{
    m_range = range;
    m_actions.assign(range.end - range.begin, Action {});
    m_stepped = 0;
    m_ran = 0.0;
    m_follows_action = false;
}

void ChainTimes::done(int64_t at)
{
    triggered(at);
    m_stepped = 0;
    m_ran = 0.0;
    m_follows_action = true;
}

void ChainTimes::input(size_t index, int64_t at, int game_ms)
{
    Action& sent = action(index);
    sent.trigger_at = m_trigger_at;
    sent.input_at = at;
    sent.input_game_ms = game_ms;
    if (m_follows_action && !sent.ordinary) {
        sent.waited_frames = static_cast<int>(std::lround(frames()));
        sent.estimated_frames = static_cast<int>(std::lround(m_ran));
    }
}

void ChainTimes::resumed(std::optional<int64_t> unpaused_at, int64_t at)
{
    for (Action& action : m_actions) {
        if (!action.ordinary && action.input_at >= 0 && action.resumed_at < 0) {
            action.unpaused_at = unpaused_at.value_or(-1);
            action.resumed_at = at;
        }
    }
}

void ChainTimes::fell_back(size_t index)
{
    action(index) = Action {};
    action(index).ordinary = true;
}

ActionTimes ChainTimes::report(size_t index, ActionOutcome outcome) const
{
    ActionTimes times = m_actions.at(index - m_range.begin);
    if (outcome == ActionOutcome::NotRun) {
        times.trigger_at = -1;
    }
    return times;
}
} // namespace asst::fast
