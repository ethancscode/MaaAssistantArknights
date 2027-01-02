#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

#include "ChainRunner.h"

// Decides how long the game can run at normal speed while the reason for an action is still far away.
// Standard library only, so fast_tests can build it without MaaCore.
namespace asst::fast
{
inline constexpr int FramesPerSecond = 30;

struct SkillPoints
{
    int have = 0;
    int need = 0;
};

// Reads the number below the skill button, such as "21/26". nullopt for anything else, such as "READY".
std::optional<SkillPoints> parse_skill_points(std::string_view text);

// How long until enough skill points or DP are there, from readings of how many are missing. Both rise by 1 a second by
// themselves and can rise faster, but not for long in a way that is known. So the estimate is meant to be too short.
class WaitEstimate
{
public:
    // at_frames is the game time of the reading. Readings must come in order.
    void read(int missing, double at_frames);

    // At least this many game frames are left if the rate stays the same. 0 before the first reading.
    double frames_left() const;

    // Two readings far enough apart have shown the rate.
    bool rate_known() const { return m_rate_known; }

private:
    struct Reading
    {
        int missing = 0;
        double at = 0.0;
    };

    std::optional<Reading> m_last;
    std::optional<Reading> m_measured_from;
    double m_rate = 1.0; // a second
    bool m_rate_known = false;
};

// How many game frames to run at normal speed when frames_left are left: all but the last ExactWaitFrames and what it
// takes to get back to waiting frame by frame. Only half as much if it is not sure that so many are left. 0 if that is
// not worth it.
int stretch_frames(double frames_left, bool sure);

struct SelectReason
{
    bool retreat = false;
    bool skill_shows_ready = false; // on the map
    std::optional<double> since_deployed =
        std::nullopt;               // game frames, if it was deployed in this battle and that is known
};

// Whether to select an operator with a card selected, which costs more real time but only 0 or 1 game frames, or about
// 3 in the normal view.
bool select_is_urgent(const SelectReason& reason);

class IRunningGame
{
public:
    virtual ~IRunningGame() = default;

    virtual bool look() = 0;         // a new screenshot, which takes some time. False if none could be had
    virtual bool reason_shows() = 0; // as of the last look
    virtual int64_t now_ms() = 0;
    virtual bool in_battle() = 0;    // as of the last look
    virtual bool stop_requested() = 0;
    virtual bool lost_control() = 0;
};

enum class StretchEnd
{
    Over,        // it is time to pause
    ReasonShows, // earlier than expected, so pause at once
    Cut,         // no screenshot, Stop, the end of the battle, or control is lost
};

// Watches the running game until until_ms. Ends early enough for a last look and the one that pausing takes.
StretchEnd watch_stretch(IRunningGame& game, int64_t until_ms);
} // namespace asst::fast
