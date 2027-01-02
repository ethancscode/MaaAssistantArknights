#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "ChainRunner.h"

// Collects when each action of a chain was triggered, sent and followed by a running game.
// Standard library only, so fast_tests can build it without MaaCore.
namespace asst::fast
{
// Real times, and one game time, in milliseconds. Then game frames. -1 is unknown or never.
//
// An action tried in the pause keeps its times from there if it turns out to have worked, even when that was only found
// out after the game was resumed. One that is done again the ordinary way has no unpaused_at and resumed_at.
struct ActionTimes
{
    int64_t trigger_at = -1;   // it could start: its conditions were first seen met, or the action before it seen done
    int64_t input_at = -1;     // its touches were sent
    int input_game_ms = -1;    // the game's clock at input_at
    int64_t unpaused_at = -1;  // the tap was sent that ended the pause in which it was done
    int64_t resumed_at = -1;   // the game was seen running after that
    bool slowed = false;       // its operator was selected while a card slowed the game
    int waited_frames = -1;    // passed between the action before it in the chain and its touches
    int estimated_frames = -1; // those of them that were not stepped, but follow from how long the game ran

    bool operator==(const ActionTimes&) const = default;
};

class ChainTimes
{
public:
    // For a new chain. Keeps the last trigger, which is that of the first action.
    void begin(ChainRange range);

    // The next action could start from now on. The last call before its input counts.
    void triggered(int64_t at) { m_trigger_at = at; }

    // An action was seen to be done, or given up. The next one could start from now on, and its frames count from here.
    void done(int64_t at);

    // The game was stepped, or ran for about that long.
    void stepped(int frames) { m_stepped += frames; }

    void ran(double frames) { m_ran += frames; }

    // Since done(), or since begin() if that came later.
    double frames() const { return m_stepped + m_ran; }

    void input(size_t index, int64_t at, int game_ms);

    void slowed(size_t index, bool slowed) { action(index).slowed = slowed; }

    // unpaused_at is empty if no tap was needed.
    void resumed(std::optional<int64_t> unpaused_at, int64_t at);

    // The action is done again the ordinary way, which pauses and resumes on its own: forgets what was known about it.
    void fell_back(size_t index);

    ActionTimes report(size_t index, ActionOutcome outcome) const;

private:
    struct Action : ActionTimes
    {
        bool ordinary = false;
    };

    Action& action(size_t index) { return m_actions.at(index - m_range.begin); }

    ChainRange m_range;
    std::vector<Action> m_actions;
    int64_t m_trigger_at = -1;
    int m_stepped = 0;
    double m_ran = 0.0;
    bool m_follows_action = false; // in the same chain
};
} // namespace asst::fast
