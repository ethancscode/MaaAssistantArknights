#include "ChainRunner.h"

namespace asst::fast
{
// How far one action got inside the pause.
enum class InPause
{
    Done,
    Failed, // it and the rest of the chain are to run normally
    Quit,   // the battle ended or Stop was pressed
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
    // Stepping takes time, so Stop may have been pressed since the check above.
    if (must_quit(game)) {
        return InPause::Quit;
    }
    return game.can_run(index) && game.run_paused(index) ? InPause::Done : InPause::Failed;
}

bool resume_surely(IChainGame& game)
{
    // A try takes up to about 5 s, so this is more than a minute.
    static constexpr int MaxTries = 15;

    for (int tries = 0; tries < MaxTries; ++tries) {
        const bool last_try = game.stop_requested();
        if (game.resume()) {
            return true;
        }
        if (last_try || !game.in_battle() || game.lost_control()) {
            return false;
        }
    }
    game.give_up();
    return false;
}

const char* outcome_name(ActionOutcome outcome)
{
    switch (outcome) {
    case ActionOutcome::Chained:
        return "Chained";
    case ActionOutcome::FellBack:
        return "FellBack";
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
    InPause result = game.pause() ? InPause::Done : InPause::Failed;
    while (result == InPause::Done && index < range.end) {
        result = run_in_pause(game, index, fields[index]);
        if (result == InPause::Done) {
            outcomes[index - range.begin] = ActionOutcome::Chained;
            ++index;
        }
    }

    // Every way out of the pause comes through here. A finished battle gets no more presses.
    if (!game.in_battle()) {
        return outcomes;
    }
    if (!resume_surely(game) || result != InPause::Failed) {
        return outcomes;
    }
    for (; index < range.end && !must_quit(game); ++index) {
        game.run_normal(index);
        outcomes[index - range.begin] = ActionOutcome::FellBack;
    }
    return outcomes;
}
} // namespace asst::fast
