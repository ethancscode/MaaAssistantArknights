#include "ScreenWait.h"

namespace asst::fast
{
bool RestCheck::rests(IRestScreen& screen, int64_t now_ms)
{
    // The camera takes up to about half a second. Views further apart than this are compared to see it rest.
    static constexpr int SettleIntervalMs = 60;
    static constexpr int SettleLimitMs = 600;

    if (!m_kept_at) {
        screen.keep();
        m_kept_at = now_ms;
        m_began_at = now_ms;
        return false;
    }
    if (now_ms - *m_kept_at < SettleIntervalMs) {
        return false;
    }
    // Skill effects can move forever, but the camera does not.
    if (now_ms - m_began_at >= SettleLimitMs || screen.still()) {
        return true;
    }
    screen.keep();
    m_kept_at = now_ms;
    return false;
}

bool wait_until_still(IWaitScreen& screen, int timeout_ms)
{
    int64_t start = screen.now_ms();
    bool reconnected = false;
    RestCheck rest;

    // Stop ends it before the next look: one more could take seconds.
    while (!screen.stop_requested()) {
        const auto look = screen.look();
        if (!screen.in_battle() || screen.lost_control()) {
            return false;
        }
        // Once only: a wait that can start again and again may never end.
        if (look.taken && look.reconnect_ms > 0 && !reconnected) {
            start += look.reconnect_ms;
            reconnected = true;
        }

        const int64_t now = screen.now_ms();
        if (!look.wanted) {
            rest.restart();
            if (now - start >= timeout_ms) {
                return false;
            }
        }
        // While it is wanted, RestCheck ends the wait, so that slow looks get their second one.
        else if (rest.rests(screen, now)) {
            return true;
        }
    }
    return false;
}
} // namespace asst::fast
