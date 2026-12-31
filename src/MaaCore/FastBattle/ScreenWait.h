#pragma once

#include <cstdint>
#include <optional>

// Waits for something to show on the screen. Every wait here ends, however slow the screenshots are.
// Standard library only, so fast_tests can build it without MaaCore.
namespace asst::fast
{
class IWaitScreen
{
public:
    struct Look
    {
        bool taken = false;       // false if no screenshot could be had
        bool wanted = false;      // it shows what is waited for
        int64_t reconnect_ms = 0; // spent on getting a lost connection back
    };

    virtual ~IWaitScreen() = default;

    virtual Look look() = 0;      // must take some time, as it is polled
    virtual void keep() = 0;      // remembers the last look for still()
    virtual bool still() = 0;     // the last look shows the same view as the one kept
    virtual int64_t now_ms() = 0;
    virtual bool in_battle() = 0; // as of the last look
    virtual bool stop_requested() = 0;
    virtual bool lost_control() = 0;
};

// True once the wanted screen shows and the camera rests. Gives up at the end of the battle, when control is lost,
// on Stop unless after_stop is set, and if a look later than timeout_ms does not show it. The first successful
// reconnect does not count. Takes at most 600 ms and two looks more than that.
bool wait_until_still(IWaitScreen& screen, int timeout_ms, bool after_stop);

// Limits everything that is done after Stop, over all waits and tries together.
class StopLimit
{
public:
    explicit StopLimit(int limit_ms) :
        m_limit_ms(limit_ms)
    {
    }

    // True from limit_ms after the first call with stopped set.
    bool over(bool stopped, int64_t now_ms);

private:
    int m_limit_ms = 0;
    std::optional<int64_t> m_stopped_at;
};
} // namespace asst::fast
