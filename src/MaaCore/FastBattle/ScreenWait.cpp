#include "ScreenWait.h"

namespace asst::fast
{
bool wait_until_still(IWaitScreen& screen, int timeout_ms, bool after_stop)
{
    // The camera takes up to about half a second. Views further apart than this are compared to see it rest.
    static constexpr int SettleIntervalMs = 60;
    static constexpr int SettleLimitMs = 600;

    int64_t start = screen.now_ms();
    bool reconnected = false;
    std::optional<int64_t> kept_at;
    int64_t wanted_since = 0;

    while (true) {
        const auto look = screen.look();
        const bool stopped = screen.stop_requested();
        if (!screen.in_battle() || screen.lost_control() || (stopped && !after_stop)) {
            return false;
        }
        // Once only: a wait that can start again and again may never end.
        if (look.taken && look.reconnect_ms > 0 && !reconnected && !stopped) {
            start += look.reconnect_ms;
            reconnected = true;
        }

        const int64_t now = screen.now_ms();
        if (!look.wanted) {
            kept_at.reset();
            if (now - start >= timeout_ms) {
                return false;
            }
        }
        // While it is wanted, SettleLimitMs ends the wait, so that slow looks get their second one.
        else if (!kept_at) {
            screen.keep();
            kept_at = now;
            wanted_since = now;
        }
        else if (now - *kept_at >= SettleIntervalMs) {
            // Skill effects can move forever, but the camera does not.
            if (now - wanted_since >= SettleLimitMs || screen.still()) {
                return true;
            }
            screen.keep();
            kept_at = now;
        }
    }
}

bool StopLimit::over(bool stopped, int64_t now_ms)
{
    if (!stopped) {
        return false;
    }
    if (!m_stopped_at) {
        m_stopped_at = now_ms;
    }
    return now_ms - *m_stopped_at >= m_limit_ms;
}
} // namespace asst::fast
