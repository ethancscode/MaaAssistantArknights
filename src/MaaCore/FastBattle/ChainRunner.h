#pragma once

#include <cstddef>
#include <functional>
#include <vector>

#include "FastFields.h"

// Runs a chain of battle actions in one pause. An action that fails there is done the ordinary way, and the rest go on
// in a new pause. If the game cannot be paused, all of the rest are done the ordinary way. Standard library only, so
// fast_tests can build it without MaaCore.
namespace asst::fast
{
// How long an action of a chain is waited for: until its skill is ready, its card can be deployed, its operator can be
// selected, or the DP has changed. At 30 frames a second this is 30 s, as long as most skills need. With expect_frames
// it is waited for that much longer.
//
// While the reason is known to be far away the game runs at normal speed, up to ExactWaitFrames before it, which is 2
// s, or closer if the strategy gives the time. Then it is stepped. One frame at a time costs about 0.22 s of real time,
// or 0.35 s with an operator's panel open, which slows the game. So that is done only for the first 2 s. Two frames at
// a time cost 0.12 s or 0.26 s per frame, and the action is at most one frame late.
inline constexpr int MaxWaitFrames = 900;
inline constexpr int ExactWaitFrames = 60;
// Skill and Retreat wait with the panel open for this long. Closing it is faster, but opening it again takes the game
// another frame or so. All 900 frames take about 2.5 minutes like this, and would take 4 with the panel open.
inline constexpr int PanelWaitFrames = 300;

enum class Ready
{
    Yes,
    NotYet, // worth looking again after a frame
    Never,
};

// The game as the runner sees it. Every index is the action's place in the whole strategy.
class IChainGame
{
public:
    virtual ~IChainGame() = default;

    // True once the screen shows it is paused. Called at the start of the chain and after each run_normal().
    virtual bool pause() = 0;

    // True once the screen shows it is running. Also called after pause() returned false, so it must be safe
    // on a game that is already running: it must never pause it. After false nothing else is run, because actions run
    // on a paused game would wait for ever.
    // Also called when in_battle() is false, which can be a misread screenshot: it looks for a while, and if the
    // battle still shows, resumes the game and makes in_battle() true again. If not, it presses nothing.
    virtual bool resume() = 0;

    // Called only while paused. Lets the game advance and ends paused. False if that could not be done.
    virtual bool step(int frames) = 0;

    // Called only while paused: does the screen look like until's picture now?
    virtual bool matches(const UntilSpec& until) = 0;

    // Called only while paused, right before run_paused(index) or wait_step(). Whether the action can be done now.
    // waited is the number of frames passed by wait_step() and run_on() for this action.
    virtual Ready can_run(size_t index, int waited) = 0;

    // Called only while paused, after can_run() returned NotYet. Like step(), but keeps the view can_run() left, so
    // that the action can follow in the same pause.
    virtual bool wait_step(int frames) = 0;

    // Called only while paused, after can_run() returned NotYet. How many frames can pass at normal speed without
    // missing the moment when the action can be done. 0 to step instead.
    virtual int frames_to_spare(size_t index, int waited) = 0;

    // Called only while paused, instead of wait_step(). Lets the game run at normal speed for that long, or until the
    // action can be done if that is earlier, and ends paused. All the frames count as waited, so that the wait ends
    // even if the game wrongly seems ready again and again. False if that could not be done.
    virtual bool run_on(size_t index, int frames) = 0;

    // Called right after an action, paused or not, if the next one has cost_changes.
    virtual void remember_dp() = 0;

    // Does the action and leaves the game paused. After false the same action goes to run_normal(), so false
    // must mean it did not take effect, or run_normal() must cope with whatever part of it did.
    virtual bool run_paused(size_t index) = 0;

    // Does the action the ordinary way, with the game running. False if it was not done or that cannot be told. The
    // runner carries on either way.
    virtual bool run_normal(size_t index) = 0;

    // False if the last look showed no battle. Then the runner calls nothing but resume().
    // Asked both while paused and while running.
    virtual bool in_battle() = 0;

    virtual bool stop_requested() = 0; // the user pressed Stop

    // True once no more actions can be run: reconnecting failed, the game would not resume, or resume() confirmed the
    // end of the battle. Stays true.
    virtual bool lost_control() = 0;
};

enum class ActionOutcome
{
    Chained,  // done in the pause
    FellBack, // done by run_normal(), as far as it can tell
    NotDone,  // run_normal() did not do it, or cannot tell
    NotRun,   // Stop, the battle ended, or control was lost
};

const char* outcome_name(ActionOutcome outcome);

// Whether to run more actions. If the battle does not show, this looks again, and resumes the game if it does.
bool battle_goes_on(IChainGame& game);

// Calls wait, which waits with the game running and returns false if it was cut short. One misread screenshot does
// that, so it is called again as long as the battle goes on. False if the battle is over, on Stop, when control is
// lost, or if wait failed while the battle showed.
bool wait_despite_misreads(IChainGame& game, const std::function<bool()>& wait);

// Runs the actions [range.begin, range.end) of fields, which holds every action of the strategy. Each is tried at most
// once in a pause and once the ordinary way.
// Returns one outcome per action in the range, in order. An empty range touches nothing.
// The game is left running unless the battle is over, resume() fails, or the game throws. No exception is caught
// here, so the caller needs a scope guard that resumes the game on every exit.
std::vector<ActionOutcome> run_chain(IChainGame& game, ChainRange range, const std::vector<FastFields>& fields);
} // namespace asst::fast
