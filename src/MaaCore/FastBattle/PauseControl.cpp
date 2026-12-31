#include "PauseControl.h"

namespace asst::fast
{
// A try is one look, or as many as fit in retry_ms.
static constexpr int PauseTries = 6;
static constexpr int ClearTries = 12;
static constexpr int ResumeTries = 120;   // actions run on a paused game would wait for ever, so this is a minute
static constexpr int AfterStopTries = 20; // the longest way out with one missed tap takes about 14

// For all failing looks together, after Stop. One can take 3 s.
static constexpr int FailedLimitMs = 5000;

// The battle is over once this many looks in a row, over at least this time, show none.
static constexpr int EndLooks = 3;
static constexpr int EndMs = 1500;

// Operator, card, one that missed, and one to spare. After that the speed button, which shows whether something is
// selected, is taken to be missing on this stage.
static constexpr int MaxDeselects = 4;

PauseControl::PauseControl(IPauseScreen& screen, int retry_ms) :
    m_screen(screen),
    m_retry_ms(retry_ms)
{
}

bool PauseControl::pause()
{
    return reach(Goal::Paused);
}

bool PauseControl::clear()
{
    return reach(Goal::Clear);
}

bool PauseControl::resume()
{
    const bool running = reach(Goal::Running);
    m_battle_over = m_battle_over || (!running && !m_screen.in_battle());
    // The battle can show again even after its end was confirmed, so then leave() is to look once more.
    if (m_stopped && m_screen.in_battle()) {
        m_after_stop = running;
    }
    return running;
}

bool PauseControl::leave()
{
    if (m_after_stop) {
        return *m_after_stop;
    }
    pressed_elsewhere();
    return resume();
}

void PauseControl::forget()
{
    m_expected = PauseIcon::Hidden;
    m_known_paused = false;
    m_covered = false;
    m_pressed_at.reset();
    m_touched_at.reset();
}

void PauseControl::pressed_in_pairs(bool sent)
{
    if (!sent) {
        pressed_elsewhere();
        return;
    }
    m_known_paused = false; // one of the taps can have been missed
    m_pressed_at = m_screen.now_ms();
}

void PauseControl::pressed_elsewhere()
{
    m_expected = PauseIcon::Hidden;
    m_known_paused = false;
    m_pressed_at = m_screen.now_ms();
    touched();
}

void PauseControl::touched()
{
    m_touch = Touch::Other;
    m_touched_at = m_screen.now_ms();
}

void PauseControl::result_seen()
{
    m_touched_at.reset();
}

void PauseControl::saw(const PauseView& view)
{
    m_covered = view.icon == PauseIcon::Hidden;
    if (view.icon == PauseIcon::Running) {
        m_known_paused = false;
    }
}

void PauseControl::tap(PauseIcon target)
{
    m_expected = m_screen.tap_pause() ? target : PauseIcon::Hidden;
    m_known_paused = false;
    m_tapped_at = m_screen.now_ms();
    m_pressed_at = m_tapped_at;
}

bool PauseControl::icon_believed(const PauseView& view, int64_t looked_at) const
{
    return view.icon == m_expected || !m_pressed_at || looked_at - *m_pressed_at >= m_retry_ms;
}

bool PauseControl::selection_believed(const PauseView& view, int64_t looked_at) const
{
    if (!m_touched_at || looked_at - *m_touched_at >= m_retry_ms) {
        return true;
    }
    if (view.icon == PauseIcon::Hidden) {
        return false;
    }
    return m_touch == Touch::CloseWheel || (m_touch == Touch::Deselect && !view.selected);
}

bool PauseControl::reach(Goal goal)
{
    const PauseIcon target = goal == Goal::Paused ? PauseIcon::Paused : PauseIcon::Running;
    int max_tries = goal == Goal::Paused ? PauseTries : goal == Goal::Clear ? ClearTries : ResumeTries;
    if (m_stopped) {
        max_tries = AfterStopTries;
    }

    int tries = 0;
    int64_t try_began = m_screen.now_ms();
    int64_t failed_ms = 0;
    std::optional<int64_t> failing_since;
    int end_looks = 0;
    int64_t end_since = 0;

    RestCheck rest;
    std::optional<PauseView> previous;
    bool is_clear = false;
    int deselects = 0;

    while (true) {
        if (m_screen.stop_requested()) {
            if (goal != Goal::Running) {
                return false;
            }
            if (!m_stopped) {
                m_stopped = true;
                max_tries = AfterStopTries;
                tries = 0;
                try_began = m_screen.now_ms();
                failed_ms = 0;
                failing_since.reset();
                end_looks = 0;
            }
        }

        const int64_t looked_at = m_screen.now_ms();
        const std::optional<PauseView> view = m_screen.look();
        const int64_t now = m_screen.now_ms();
        // Stop makes looks fail that would have worked, and nothing may be given up before a try after it.
        const bool just_stopped = !m_stopped && m_screen.stop_requested();
        if (!view && just_stopped) {
            continue;
        }

        if (!m_screen.in_battle()) {
            if (goal != Goal::Running || (!m_stopped && m_screen.connection_lost())) {
                return false;
            }
            if (end_looks++ == 0) {
                end_since = looked_at;
            }
            if (end_looks >= EndLooks && now - end_since >= EndMs) {
                return false;
            }
        }
        else if (!view) {
            end_looks = 0;
            failed_ms += now - looked_at;
            if (!failing_since) {
                failing_since = looked_at;
            }
            const bool lost = !m_stopped && m_screen.connection_lost();
            if (lost || now - *failing_since >= m_retry_ms) {
                if (goal != Goal::Running) {
                    return false;
                }
                if (m_known_paused && !m_covered) {
                    tap(target);
                }
            }
            if (lost || failed_ms >= FailedLimitMs) {
                return false;
            }
        }
        else {
            end_looks = 0;
            failing_since.reset();
            saw(*view);
            if (view != previous) {
                rest.restart();
                previous = view;
            }
            const bool rests = rest.rests(m_screen, now);
            const bool sure = selection_believed(*view, looked_at);

            bool ready = goal == Goal::Paused;
            if (!ready && (view->wheel || view->selected)) {
                is_clear = false;
                if (!view->wheel && sure && deselects >= MaxDeselects) {
                    if (goal == Goal::Clear) {
                        return false;
                    }
                    ready = true;
                }
                else if (sure && rests) {
                    m_screen.undo();
                    m_touch = view->wheel ? Touch::CloseWheel : Touch::Deselect;
                    m_touched_at = m_screen.now_ms();
                    deselects += view->wheel ? 0 : 1;
                }
            }
            else if (!ready && !m_covered) {
                if (!is_clear && sure && rests) {
                    is_clear = true;
                    m_screen.cleared();
                }
                if (is_clear && goal == Goal::Clear) {
                    return true;
                }
                ready = is_clear;
            }

            if (!m_covered && icon_believed(*view, looked_at)) {
                m_expected = view->icon;
                m_known_paused = view->icon == PauseIcon::Paused;
                if (ready && view->icon == target) {
                    return true;
                }
                if (ready) {
                    tap(target);
                }
            }
        }

        if (now - try_began >= m_retry_ms) {
            try_began = now;
            if (++tries >= max_tries && !just_stopped) {
                return false;
            }
        }
    }
}
} // namespace asst::fast
