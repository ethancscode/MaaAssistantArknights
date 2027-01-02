#pragma once

#include <cstdint>

namespace asst::fast
{
// Game time: stands still while the game is paused and runs at the game's speed.
// The caller passes the real time, in milliseconds from any fixed point.
class GameClock
{
public:
    void start(int64_t now_ms); // running, at speed 1, from zero
    void pause(int64_t now_ms);
    void resume(int64_t now_ms);
    void set_speed(double speed, int64_t now_ms);
    void take_back(int64_t ms); // real time that was counted at the speed of now, though the game stood still
    int64_t elapsed_ms(int64_t now_ms) const; // 0 before start

private:
    // Game time from the last change up to now.
    double since_change(int64_t now_ms) const;
    // Adds that time to the total, before the speed or the pause state changes.
    void count(int64_t now_ms);

    bool m_started = false;
    bool m_paused = false;
    double m_speed = 1.0;
    double m_counted = 0.0; // fractions are kept so that short stretches add up
    int64_t m_changed_at = 0;
};
} // namespace asst::fast
