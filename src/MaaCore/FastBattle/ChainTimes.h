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
// Real times, and one game time, in milliseconds. -1 is unknown or never.
//
// An action tried in the pause keeps its times from there if it turns out to have worked, even when that was only found
// out after the game was resumed. One that is done again the ordinary way has no unpaused_at and resumed_at.
struct ActionTimes
{
    int64_t trigger_at = -1;  // it could start: its conditions were first seen met, or the action before it seen done
    int64_t input_at = -1;    // its touches were sent
    int input_game_ms = -1;   // the game's clock at input_at
    int64_t unpaused_at = -1; // the tap was sent that resumed the game after the chain
    int64_t resumed_at = -1;  // the game was seen running after the chain
    bool slowed = false;      // its operator was selected while a card slowed the game

    bool operator==(const ActionTimes&) const = default;
};

class ChainTimes
{
public:
    // For a new chain. Keeps the last trigger, which is that of the first action.
    void begin(ChainRange range);

    // The next action could start from now on. The last call before its input counts.
    void triggered(int64_t at) { m_trigger_at = at; }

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
};
} // namespace asst::fast
