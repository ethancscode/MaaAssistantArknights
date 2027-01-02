#pragma once

#include <cstdint>
#include <optional>

// Waits for something to show on the screen. Every wait here ends, however slow the screenshots are.
// Standard library only, so fast_tests can build it without MaaCore.
namespace asst::fast
{
class IRestScreen
{
public:
    virtual ~IRestScreen() = default;

    virtual void keep() = 0;  // remembers the last look for still()
    virtual bool still() = 0; // the last look shows the same view as the one kept
};

// Tells when the camera rests, or has had the time to.
class RestCheck
{
public:
    // Call after every look that shows the same as the one before, and restart() first if it shows something else.
    bool rests(IRestScreen& screen, int64_t now_ms);

    void restart() { m_kept_at.reset(); }

private:
    std::optional<int64_t> m_kept_at;
    int64_t m_began_at = 0;
};

class IWaitScreen : public IRestScreen
{
public:
    struct Look
    {
        bool taken = false;       // false if no screenshot could be had
        bool wanted = false;      // it shows what is waited for
        int64_t reconnect_ms = 0; // spent on getting a lost connection back
    };

    virtual Look look() = 0;      // must take some time, as it is polled
    virtual int64_t now_ms() = 0;
    virtual bool in_battle() = 0; // as of the last look
    virtual bool stop_requested() = 0;
    virtual bool lost_control() = 0;
};

// Waits until the wanted screen shows and the camera rests. Returns when the first look began that showed it, of those
// that went on showing it. nullopt at the end of the battle, when control is lost, on Stop, and if a look later than
// timeout_ms does not show it. The first successful reconnect does not count.
// Takes at most 600 ms and two looks more than that.
std::optional<int64_t> wait_until_still(IWaitScreen& screen, int timeout_ms);
} // namespace asst::fast
