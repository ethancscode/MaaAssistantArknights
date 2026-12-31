#include "PauseControl.h"

namespace asst::fast
{
PauseControl::PauseControl(IPauseScreen& screen, int retry_ms, int limit_ms) :
    m_screen(screen),
    m_retry_ms(retry_ms),
    m_limit_ms(limit_ms)
{
}

bool PauseControl::pause()
{
    return reach(PauseIcon::Paused);
}

bool PauseControl::resume()
{
    return reach(PauseIcon::Running);
}

void PauseControl::pressed_in_pairs(bool sent)
{
    if (!sent) {
        pressed_elsewhere();
        return;
    }
    m_touched = true;
    m_touched_at = m_screen.now_ms();
}

void PauseControl::pressed_elsewhere()
{
    m_expected = PauseIcon::Hidden;
    m_touched = true;
    m_touched_at = m_screen.now_ms();
}

bool PauseControl::reach(PauseIcon target)
{
    const int64_t start = m_screen.now_ms();
    std::optional<int64_t> blind_since;

    const auto tap = [&]() {
        m_expected = m_screen.tap_pause() ? target : PauseIcon::Hidden;
        m_touched = true;
        m_touched_at = m_screen.now_ms();
    };

    while (true) {
        if (target == PauseIcon::Paused && m_screen.stop_requested()) {
            return false;
        }
        const int64_t asked_at = m_screen.now_ms();
        const std::optional<PauseIcon> icon = m_screen.look();
        const int64_t now = m_screen.now_ms();
        if (!m_screen.in_battle()) {
            return false;
        }
        const bool lost = m_screen.lost_control();

        if (!icon) {
            // From before the look: a hanging screenshot can take longer than all of this may.
            if (!blind_since) {
                blind_since = asked_at;
            }
            if (lost || now - *blind_since >= m_retry_ms) {
                if (target != PauseIcon::Running || m_expected != PauseIcon::Paused || m_covered) {
                    return false;
                }
                tap();
                blind_since = now;
            }
        }
        else {
            blind_since.reset();
            m_covered = *icon == PauseIcon::Hidden;
            const bool believed = *icon == m_expected || !m_touched || now - m_touched_at >= m_retry_ms;
            if (!m_covered && believed) {
                m_expected = *icon;
                if (*icon == target) {
                    return true;
                }
                tap();
            }
        }

        if (lost || now - start >= m_limit_ms) {
            return false;
        }
    }
}
} // namespace asst::fast
