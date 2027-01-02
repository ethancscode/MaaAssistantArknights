#include "ChainRunner.h"

#include <algorithm>

namespace asst::fast
{
// How far one action got inside the pause.
enum class InPause
{
    Done,
    Failed, // it is to run normally
    Quit,   // the battle seems to have ended, or Stop was pressed
};

static bool must_quit(IChainGame& game)
{
    return !game.in_battle() || game.stop_requested() || game.lost_control();
}

static InPause step_paused(IChainGame& game, int frames)
{
    if (must_quit(game)) {
        return InPause::Quit;
    }
    const bool stepped = game.step(frames);
    if (!game.in_battle()) {
        return InPause::Quit;
    }
    return stepped ? InPause::Done : InPause::Failed;
}

static InPause wait_until(IChainGame& game, const UntilSpec& until)
{
    bool matched = game.matches(until);
    for (int frame = 0; !matched && frame < until.max_frames; ++frame) {
        if (const InPause result = step_paused(game, 1); result != InPause::Done) {
            return result;
        }
        matched = game.matches(until);
    }
    return matched ? InPause::Done : InPause::Failed;
}

static InPause wait_until_ready(IChainGame& game, size_t index, const FastFields& fields)
{
    const int64_t limit = int64_t { MaxWaitFrames } + fields.expect_frames.value_or(0);
    int stepped = 0; // since the game last ran at normal speed
    for (int waited = 0;;) {
        // Every step and look takes time, so Stop may have been pressed.
        if (must_quit(game)) {
            return InPause::Quit;
        }
        const Ready ready = game.can_run(index, waited);
        if (must_quit(game)) {
            return InPause::Quit;
        }
        if (ready == Ready::Yes) {
            return InPause::Done;
        }
        if (ready == Ready::Never || waited >= limit) {
            return InPause::Failed;
        }
        int frames = static_cast<int>(std::min<int64_t>(game.frames_to_spare(index, waited), limit - waited));
        bool passed = false;
        if (frames > 0) {
            passed = game.run_on(index, frames);
            stepped = 0;
        }
        else {
            frames = stepped < ExactWaitFrames ? 1 : 2;
            passed = game.wait_step(frames);
            stepped += frames;
        }
        if (!passed) {
            return game.in_battle() ? InPause::Failed : InPause::Quit;
        }
        waited += frames;
    }
}

static InPause run_in_pause(IChainGame& game, size_t index, const FastFields& fields)
{
    if (must_quit(game)) {
        return InPause::Quit;
    }
    if (fields.advance > 0) {
        if (const InPause result = step_paused(game, fields.advance); result != InPause::Done) {
            return result;
        }
    }
    if (fields.until) {
        if (const InPause result = wait_until(game, *fields.until); result != InPause::Done) {
            return result;
        }
    }
    if (const InPause result = wait_until_ready(game, index, fields); result != InPause::Done) {
        return result;
    }
    return game.run_paused(index) ? InPause::Done : InPause::Failed;
}

bool battle_goes_on(IChainGame& game)
{
    if (game.stop_requested() || game.lost_control()) {
        return false;
    }
    // Resuming takes time, so Stop may have been pressed since the check above.
    return game.in_battle() || (game.resume() && !must_quit(game));
}

bool wait_despite_misreads(IChainGame& game, const std::function<bool()>& wait)
{
    while (!wait()) {
        if (game.in_battle() || !battle_goes_on(game)) {
            return false;
        }
    }
    return true;
}

const char* outcome_name(ActionOutcome outcome)
{
    switch (outcome) {
    case ActionOutcome::Chained:
        return "Chained";
    case ActionOutcome::FellBack:
        return "FellBack";
    case ActionOutcome::NotDone:
        return "NotDone";
    case ActionOutcome::NotRun:
        return "NotRun";
    }
    return "Unknown";
}

std::vector<ActionOutcome> run_chain(IChainGame& game, ChainRange range, const std::vector<FastFields>& fields)
{
    std::vector<ActionOutcome> outcomes(range.end - range.begin, ActionOutcome::NotRun);
    if (outcomes.empty() || must_quit(game)) {
        return outcomes;
    }

    size_t index = range.begin;
    const auto finish = [&](ActionOutcome outcome) {
        outcomes[index - range.begin] = outcome;
        ++index;
        if (index < range.end && fields[index].cost_changes != 0 && !must_quit(game)) {
            game.remember_dp();
        }
    };

    bool can_pause = true;
    while (index < range.end) {
        if (can_pause) {
            can_pause = game.pause();
            while (can_pause && index < range.end && run_in_pause(game, index, fields[index]) == InPause::Done) {
                finish(ActionOutcome::Chained);
            }
            // Every way out of the pause comes through here. If the end of the battle was misread, the chain goes on.
            if (!game.resume()) {
                return outcomes;
            }
        }
        if (index == range.end || !battle_goes_on(game)) {
            return outcomes;
        }
        // This action has had its try in the pause, if there was one. The next ones get theirs in a new pause.
        finish(game.run_normal(index) ? ActionOutcome::FellBack : ActionOutcome::NotDone);
        if (index < range.end && !battle_goes_on(game)) {
            return outcomes;
        }
    }
    return outcomes;
}
} // namespace asst::fast
