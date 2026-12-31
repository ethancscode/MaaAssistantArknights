#pragma once

#include <cstdint>
#include <optional>

// Pauses and resumes the game with one toggle button, judging only by what the screen shows.
// Standard library only, so fast_tests can build it without MaaCore.
namespace asst::fast
{
enum class PauseIcon
{
    Running,
    Paused,
    Hidden, // covered or dimmed, for example by a dialog or the direction wheel
};

class IPauseScreen
{
public:
    virtual ~IPauseScreen() = default;

    // The icon on a new screenshot, or nullopt if none could be taken. Must take some time, as it is polled.
    virtual std::optional<PauseIcon> look() = 0;
    virtual bool tap_pause() = 0; // false if the tap may not have been sent, or only in part
    virtual int64_t now_ms() = 0;
    virtual bool in_battle() = 0; // as of the last look
    virtual bool stop_requested() = 0;
    virtual bool lost_control() = 0; // nothing can be done about the game any more
};

// A second tap undoes the first, so it taps only when the icon shows the wrong state, and believes an icon
// that contradicts the last touch only after retry_ms: until then the screen may simply lag behind.
class PauseControl
{
public:
    PauseControl(IPauseScreen& screen, int retry_ms, int limit_ms);

    // True once the screen shows a paused game. Gives up on Stop, at the end of the battle, when control is lost
    // and after limit_ms.
    bool pause();

    // True once the screen shows a running game. Goes on after Stop. If no screenshot can be taken, it taps once
    // if the game was last known to be paused, and returns false. Otherwise gives up like pause().
    bool resume();

    // Tell it about every other touch sequence that presses the pause button, always an even number of times.
    void pressed_in_pairs(bool sent);

    // Tell it when other code may have pressed the pause button. The state is then unknown, and the screen is
    // believed only after retry_ms.
    void pressed_elsewhere();

    int64_t last_tap_ms() const { return m_touched_at; }

private:
    bool reach(PauseIcon target);

    IPauseScreen& m_screen;
    int m_retry_ms = 0;
    int m_limit_ms = 0;
    PauseIcon m_expected = PauseIcon::Hidden; // Hidden means unknown
    bool m_covered = false;                   // the last look that worked showed no icon
    bool m_touched = false;
    int64_t m_touched_at = 0;
};
} // namespace asst::fast
