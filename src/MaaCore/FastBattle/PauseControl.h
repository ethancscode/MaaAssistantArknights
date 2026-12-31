#pragma once

#include <cstdint>
#include <optional>

#include "ScreenWait.h"

// Pauses the game, clears what is selected and resumes the game, judging only by what the screen shows.
// Standard library only, so fast_tests can build it without MaaCore.
namespace asst::fast
{
enum class PauseIcon
{
    Running,
    Paused,
    Hidden, // covered or dimmed, for example by a dialog or the direction wheel
};

struct PauseView
{
    PauseIcon icon = PauseIcon::Hidden;
    bool wheel = false;    // the direction wheel shows, which covers the pause button
    bool selected = false; // a card or an operator is selected

    bool operator==(const PauseView&) const = default;
};

class IPauseScreen : public IRestScreen
{
public:
    // A new screenshot, or nullopt if none could be taken. Must take some time, as it is polled.
    virtual std::optional<PauseView> look() = 0;
    virtual bool tap_pause() = 0; // false if the tap may not have been sent, or only in part
    // Taps once to close the wheel or to deselect what is selected, as seen in the last look.
    virtual void undo() = 0;
    // The last look shows a resting screen with nothing selected.
    virtual void cleared() = 0;
    virtual int64_t now_ms() = 0;
    virtual bool in_battle() = 0;       // as of the last look
    virtual bool stop_requested() = 0;  // stays true
    virtual bool connection_lost() = 0; // no look will work any more, unless Stop is pressed
};

// Every tap here undoes itself when sent twice. So it taps only what a look shows to be wrong, and believes a look
// that contradicts the last touch only if it began retry_ms after it: until then the screen may lag behind.
//
// Looks that work are limited by number, however slow they are. Looks that fail are limited by time.
class PauseControl
{
public:
    PauseControl(IPauseScreen& screen, int retry_ms);

    // True once the screen shows a paused game. Ends on Stop.
    bool pause();

    // True once nothing is selected and the camera rests. Does not touch the pause button. Ends on Stop.
    bool clear();

    // Clears, then resumes. True once the screen shows a running game. Goes on after Stop.
    // Believes the end of the battle only after looking for a while, so call it when in_battle() turns false: false
    // then means that the battle is over, and nothing was pressed.
    // If looks fail, it taps once if the game is known to be paused and the button was not last seen covered.
    bool resume();

    // The last thing to do on every way out, whatever other code did before. Like resume(), but does nothing if
    // resume() has already done its work after Stop, because after that nothing is pressed any more.
    bool leave();

    // Forgets every touch and what was known, for a new chain.
    void forget();

    // Tell it about every other touch sequence that presses the pause button, always an even number of times. Whether
    // the game is paused is then not known until the next look.
    void pressed_in_pairs(bool sent);
    // Tell it when other code may have pressed anything.
    void pressed_elsewhere();
    // Tell it about touches that can select something or open the wheel, and when their result was seen.
    void touched();
    void result_seen();
    // Tell it about looks taken elsewhere.
    void saw(const PauseView& view);

    // resume() has confirmed the end of the battle. Stays true, also if the battle shows again later: whatever was
    // skipped by then is not made up for.
    bool battle_over() const { return m_battle_over; }

    int64_t last_tap_ms() const { return m_tapped_at; }

private:
    enum class Goal
    {
        Paused,
        Clear,
        Running,
    };

    enum class Touch
    {
        CloseWheel,
        Deselect,
        Other,
    };

    bool reach(Goal goal);
    void tap(PauseIcon target);
    bool icon_believed(const PauseView& view, int64_t looked_at) const;
    bool selection_believed(const PauseView& view, int64_t looked_at) const;

    IPauseScreen& m_screen;
    int m_retry_ms = 0;

    PauseIcon m_expected = PauseIcon::Hidden; // Hidden means unknown
    bool m_known_paused = false;              // seen paused, with no tap on the button since
    bool m_covered = false;                   // the last look that worked showed no icon
    std::optional<int64_t> m_pressed_at;      // the pause button
    int64_t m_tapped_at = 0;                  // the same, but only by tap()

    Touch m_touch = Touch::Other;             // the last one on anything else
    std::optional<int64_t> m_touched_at;

    bool m_stopped = false;
    std::optional<bool> m_after_stop; // what resume() returned after Stop
    bool m_battle_over = false;
};
} // namespace asst::fast
