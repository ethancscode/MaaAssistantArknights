#include "GameClock.h"

#include <cmath>

namespace asst::fast
{
void GameClock::start(int64_t now_ms)
{
    *this = GameClock {};
    m_started = true;
    m_changed_at = now_ms;
}

void GameClock::pause(int64_t now_ms)
{
    count(now_ms);
    m_paused = true;
}

void GameClock::resume(int64_t now_ms)
{
    count(now_ms);
    m_paused = false;
}

void GameClock::set_speed(double speed, int64_t now_ms)
{
    count(now_ms);
    m_speed = speed;
}

void GameClock::take_back(int64_t ms)
{
    m_counted -= static_cast<double>(ms) * m_speed;
}

int64_t GameClock::elapsed_ms(int64_t now_ms) const
{
    if (!m_started) {
        return 0;
    }
    return std::llround(m_counted + since_change(now_ms));
}

double GameClock::since_change(int64_t now_ms) const
{
    return m_paused ? 0.0 : static_cast<double>(now_ms - m_changed_at) * m_speed;
}

void GameClock::count(int64_t now_ms)
{
    m_counted += since_change(now_ms);
    m_changed_at = now_ms;
}
} // namespace asst::fast
