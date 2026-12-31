#include <iostream>
#include <string>
#include <vector>

#include "../src/MaaCore/FastBattle/ChainRunner.h"
#include "check.h"

using namespace asst::fast;

using Calls = std::vector<std::string>;
using Outcomes = std::vector<ActionOutcome>;

static constexpr auto Chained = ActionOutcome::Chained;
static constexpr auto FellBack = ActionOutcome::FellBack;
static constexpr auto NotRun = ActionOutcome::NotRun;

// Occurrence `nth` of a call, counted from 1. Never matches while `call` is empty.
struct When
{
    std::string call;
    int nth = 1;
};

// Records every call that does something (not in_battle or stop_requested) and tracks the pause.
struct FakeGame : IChainGame
{
    Calls calls;
    std::vector<When> fails; // these calls return false
    When stop_on;            // Stop is pressed during this call
    When end_on;             // the battle ends during this call
    When lose_on;            // the connection is lost for good during this call
    int match_on = 1;        // the first matches() that returns true
    bool paused = false;
    bool stopped = false;
    bool over = false;
    bool lost = false;
    bool misused = false; // a call was made in the wrong pause state

    bool pause() override
    {
        const bool ok = record("pause");
        // A pause that could not be confirmed may still have paused the game.
        paused = true;
        return ok;
    }

    bool resume() override
    {
        const bool ok = record("resume");
        if (ok) {
            paused = false;
        }
        return ok;
    }

    bool step(int frames) override { return in_pause(true, "step " + std::to_string(frames)); }

    bool matches(const UntilSpec&) override
    {
        in_pause(true, "matches");
        return count("matches") >= match_on;
    }

    bool can_run(size_t index) override { return in_pause(true, "can_run " + std::to_string(index)); }

    bool run_paused(size_t index) override { return in_pause(true, "paused " + std::to_string(index)); }

    bool run_normal(size_t index) override { return in_pause(false, "normal " + std::to_string(index)); }

    bool in_battle() override { return !over; }

    bool stop_requested() override { return stopped; }

    bool lost_control() override { return lost; }

    void give_up() override
    {
        calls.push_back("give_up");
        lost = true;
    }

private:
    int count(const std::string& call) const
    {
        int result = 0;
        for (const std::string& made : calls) {
            result += made == call;
        }
        return result;
    }

    bool is_now(const When& when, const std::string& call) const
    {
        return when.call == call && count(call) == when.nth;
    }

    bool record(const std::string& call)
    {
        calls.push_back(call);
        stopped = stopped || is_now(stop_on, call);
        over = over || is_now(end_on, call);
        lost = lost || is_now(lose_on, call);
        for (const When& when : fails) {
            if (is_now(when, call)) {
                return false;
            }
        }
        return true;
    }

    bool in_pause(bool expected, const std::string& call)
    {
        misused = misused || paused != expected;
        return record(call);
    }
};

// The game saw exactly these calls, each in the right pause state.
static bool saw(const FakeGame& game, const Calls& expected)
{
    if (game.calls == expected && !game.misused) {
        return true;
    }
    std::cerr << (game.misused ? "wrong pause state; calls:" : "calls:");
    for (const std::string& call : game.calls) {
        std::cerr << " [" << call << ']';
    }
    std::cerr << '\n';
    return false;
}

static std::vector<FastFields> plain(size_t count)
{
    return std::vector<FastFields>(count);
}

static UntilSpec until_spec(int max_frames = 60)
{
    UntilSpec spec;
    spec.png = { 1 };
    spec.w = 1;
    spec.h = 1;
    spec.max_frames = max_frames;
    return spec;
}

static Outcomes run(FakeGame& game, const std::vector<FastFields>& fields)
{
    return run_chain(game, { 0, fields.size() }, fields);
}

static int test_three_actions_one_pause()
{
    FakeGame game;
    CHECK(run(game, plain(3)) == Outcomes { Chained, Chained, Chained });
    CHECK(saw(game, { "pause", "can_run 0", "paused 0", "can_run 1", "paused 1", "can_run 2", "paused 2", "resume" }));
    CHECK(!game.paused);
    return 0;
}

static int test_advance_then_until()
{
    auto fields = plain(1);
    fields[0].advance = 3;
    fields[0].until = until_spec();
    FakeGame game;
    game.match_on = 3;
    CHECK(run(game, fields) == Outcomes { Chained });
    CHECK(saw(
        game,
        { "pause", "step 3", "matches", "step 1", "matches", "step 1", "matches", "can_run 0", "paused 0", "resume" }));

    // A picture that matches at once needs no step.
    fields[0].advance = 0;
    FakeGame already;
    CHECK(run(already, fields) == Outcomes { Chained });
    CHECK(saw(already, { "pause", "matches", "can_run 0", "paused 0", "resume" }));
    return 0;
}

// The range picks its own fields, and every index is the one in the whole strategy.
static int test_range_inside_strategy()
{
    auto fields = plain(4);
    fields[0].advance = 9;
    fields[1].advance = 2;
    fields[2].advance = 5;
    fields[3].advance = 9;
    FakeGame game;
    CHECK(run_chain(game, { 1, 3 }, fields) == Outcomes { Chained, Chained });
    CHECK(saw(game, { "pause", "step 2", "can_run 1", "paused 1", "step 5", "can_run 2", "paused 2", "resume" }));

    FakeGame fallback;
    fallback.fails = { { "can_run 2" } };
    CHECK(run_chain(fallback, { 1, 3 }, fields) == Outcomes { Chained, FellBack });
    CHECK(saw(fallback, { "pause", "step 2", "can_run 1", "paused 1", "step 5", "can_run 2", "resume", "normal 2" }));
    return 0;
}

static int test_empty_range()
{
    FakeGame game;
    CHECK(run_chain(game, { 1, 1 }, plain(2)).empty());
    CHECK(saw(game, {}));
    return 0;
}

static int test_until_gives_up()
{
    auto fields = plain(3);
    fields[1].until = until_spec(2);
    FakeGame game;
    game.match_on = 100;
    CHECK(run(game, fields) == Outcomes { Chained, FellBack, FellBack });
    CHECK(
        saw(game,
            { "pause",
              "can_run 0",
              "paused 0",
              "matches",
              "step 1",
              "matches",
              "step 1",
              "matches",
              "resume",
              "normal 1",
              "normal 2" }));

    // A match on the very last frame still counts.
    FakeGame last;
    last.match_on = 3;
    CHECK(run(last, fields) == Outcomes { Chained, Chained, Chained });
    return 0;
}

static int test_not_enough_dp()
{
    FakeGame game;
    game.fails = { { "can_run 1" } };
    CHECK(run(game, plain(3)) == Outcomes { Chained, FellBack, FellBack });
    CHECK(saw(game, { "pause", "can_run 0", "paused 0", "can_run 1", "resume", "normal 1", "normal 2" }));
    return 0;
}

static int test_run_paused_fails()
{
    FakeGame game;
    game.fails = { { "paused 1" } };
    CHECK(run(game, plain(3)) == Outcomes { Chained, FellBack, FellBack });
    CHECK(saw(game, { "pause", "can_run 0", "paused 0", "can_run 1", "paused 1", "resume", "normal 1", "normal 2" }));
    return 0;
}

static int test_step_fails()
{
    auto fields = plain(2);
    fields[0].advance = 4;
    fields[0].until = until_spec();
    FakeGame advance;
    advance.fails = { { "step 4" } };
    CHECK(run(advance, fields) == Outcomes { FellBack, FellBack });
    CHECK(saw(advance, { "pause", "step 4", "resume", "normal 0", "normal 1" }));

    FakeGame until;
    until.match_on = 100;
    until.fails = { { "step 1" } };
    CHECK(run(until, fields) == Outcomes { FellBack, FellBack });
    CHECK(saw(until, { "pause", "step 4", "matches", "step 1", "resume", "normal 0", "normal 1" }));
    return 0;
}

static int test_pause_fails()
{
    FakeGame game;
    game.fails = { { "pause" } };
    CHECK(run(game, plain(3)) == Outcomes { FellBack, FellBack, FellBack });
    CHECK(saw(game, { "pause", "resume", "normal 0", "normal 1", "normal 2" }));
    return 0;
}

static int test_failed_normal_action_does_not_stop_the_rest()
{
    FakeGame game;
    game.fails = { { "pause" }, { "normal 0" } };
    CHECK(run(game, plain(2)) == Outcomes { FellBack, FellBack });
    CHECK(saw(game, { "pause", "resume", "normal 0", "normal 1" }));
    return 0;
}

// A game that may still be paused gets no normal actions.
// Nothing may run on a game that may still be paused, so it tries until it is seen running.
static int test_resume_fails()
{
    FakeGame fallback;
    fallback.fails = { { "can_run 1" }, { "resume", 1 }, { "resume", 2 } };
    CHECK(run(fallback, plain(3)) == Outcomes { Chained, FellBack, FellBack });
    CHECK(
        saw(fallback,
            { "pause", "can_run 0", "paused 0", "can_run 1", "resume", "resume", "resume", "normal 1", "normal 2" }));

    FakeGame at_end;
    at_end.fails = { { "resume" } };
    CHECK(run(at_end, plain(1)) == Outcomes { Chained });
    CHECK(saw(at_end, { "pause", "can_run 0", "paused 0", "resume", "resume" }));
    CHECK(!at_end.paused);
    return 0;
}

static int test_resume_gives_up()
{
    // Stop comes while it is trying: one more try, which must not be cut short by a Stop from before it.
    FakeGame stop;
    stop.fails = { { "resume", 1 }, { "resume", 2 }, { "resume", 3 }, { "resume", 4 } };
    stop.stop_on = { "resume", 2 };
    CHECK(run(stop, plain(1)) == Outcomes { Chained });
    CHECK(saw(stop, { "pause", "can_run 0", "paused 0", "resume", "resume", "resume" }));

    FakeGame end;
    end.fails = stop.fails;
    end.end_on = { "resume", 2 };
    CHECK(run(end, plain(1)) == Outcomes { Chained });
    CHECK(saw(end, { "pause", "can_run 0", "paused 0", "resume", "resume" }));
    return 0;
}

// Nobody presses Stop and the battle does not seem to end, but nothing can be seen any more.
static int test_connection_lost()
{
    FakeGame in_resume;
    in_resume.fails = { { "resume", 1 }, { "resume", 2 }, { "resume", 3 }, { "resume", 4 } };
    in_resume.lose_on = { "resume", 2 };
    CHECK(run(in_resume, plain(1)) == Outcomes { Chained });
    CHECK(saw(in_resume, { "pause", "can_run 0", "paused 0", "resume", "resume" }));

    // One try to resume, which may tap without seeing. No normal actions follow, even if it works.
    FakeGame in_action;
    in_action.fails = { { "paused 0" } };
    in_action.lose_on = { "paused 0" };
    CHECK(run(in_action, plain(3)) == Outcomes { NotRun, NotRun, NotRun });
    CHECK(saw(in_action, { "pause", "can_run 0", "paused 0", "resume" }));

    FakeGame in_fallback;
    in_fallback.fails = { { "can_run 0" } };
    in_fallback.lose_on = { "normal 0" };
    CHECK(run(in_fallback, plain(3)) == Outcomes { FellBack, NotRun, NotRun });
    CHECK(saw(in_fallback, { "pause", "can_run 0", "resume", "normal 0" }));
    return 0;
}

// The button stays covered, though screenshots work and nobody presses Stop.
static int test_never_resumes()
{
    FakeGame game;
    for (int nth = 1; nth <= 100; ++nth) {
        game.fails.push_back({ "resume", nth });
    }
    CHECK(run(game, plain(1)) == Outcomes { Chained });
    CHECK(game.calls.back() == "give_up" && game.calls.size() == 3 + 15 + 1);

    // The guard's try after that is a single one.
    CHECK(!resume_surely(game));
    CHECK(game.calls.size() == 3 + 15 + 1 + 1);
    return 0;
}

static int test_stop_before_start()
{
    FakeGame game;
    game.stopped = true;
    CHECK(run(game, plain(2)) == Outcomes { NotRun, NotRun });
    CHECK(saw(game, {}));
    return 0;
}

static int test_stop_mid_chain()
{
    FakeGame game;
    game.stop_on = { "paused 0" };
    CHECK(run(game, plain(3)) == Outcomes { Chained, NotRun, NotRun });
    CHECK(saw(game, { "pause", "can_run 0", "paused 0", "resume" }));
    CHECK(!game.paused);

    FakeGame during_pause;
    during_pause.stop_on = { "pause" };
    CHECK(run(during_pause, plain(2)) == Outcomes { NotRun, NotRun });
    CHECK(saw(during_pause, { "pause", "resume" }));

    FakeGame failed_pause;
    failed_pause.stop_on = { "pause" };
    failed_pause.fails = { { "pause" } };
    CHECK(run(failed_pause, plain(2)) == Outcomes { NotRun, NotRun });
    CHECK(saw(failed_pause, { "pause", "resume" }));
    CHECK(!failed_pause.paused);

    FakeGame failed_resume;
    failed_resume.stop_on = { "paused 0" };
    failed_resume.fails = { { "resume" } };
    CHECK(run(failed_resume, plain(2)) == Outcomes { Chained, NotRun });
    CHECK(saw(failed_resume, { "pause", "can_run 0", "paused 0", "resume" }));

    FakeGame at_last;
    at_last.stop_on = { "paused 1" };
    CHECK(run(at_last, plain(2)) == Outcomes { Chained, Chained });
    CHECK(saw(at_last, { "pause", "can_run 0", "paused 0", "can_run 1", "paused 1", "resume" }));
    return 0;
}

static int test_stop_while_stepping()
{
    auto fields = plain(2);
    fields[0].advance = 2;
    fields[0].until = until_spec();

    FakeGame before_until_step;
    before_until_step.stop_on = { "step 2" };
    before_until_step.match_on = 100;
    CHECK(run(before_until_step, fields) == Outcomes { NotRun, NotRun });
    CHECK(saw(before_until_step, { "pause", "step 2", "matches", "resume" }));

    FakeGame between_steps;
    between_steps.stop_on = { "step 1" };
    between_steps.match_on = 100;
    CHECK(run(between_steps, fields) == Outcomes { NotRun, NotRun });
    CHECK(saw(between_steps, { "pause", "step 2", "matches", "step 1", "matches", "resume" }));

    // Pressed during the step that reaches the picture: the action must not run.
    FakeGame on_match;
    on_match.stop_on = { "step 1" };
    on_match.match_on = 2;
    CHECK(run(on_match, fields) == Outcomes { NotRun, NotRun });
    CHECK(saw(on_match, { "pause", "step 2", "matches", "step 1", "matches", "resume" }));

    FakeGame failed_step;
    failed_step.stop_on = { "step 2" };
    failed_step.fails = { { "step 2" } };
    CHECK(run(failed_step, fields) == Outcomes { NotRun, NotRun });
    CHECK(saw(failed_step, { "pause", "step 2", "resume" }));
    return 0;
}

static int test_stop_during_fallback()
{
    FakeGame game;
    game.fails = { { "can_run 0" } };
    game.stop_on = { "normal 0" };
    CHECK(run(game, plain(3)) == Outcomes { FellBack, NotRun, NotRun });
    CHECK(saw(game, { "pause", "can_run 0", "resume", "normal 0" }));

    FakeGame during_resume;
    during_resume.fails = { { "can_run 0" } };
    during_resume.stop_on = { "resume" };
    CHECK(run(during_resume, plain(2)) == Outcomes { NotRun, NotRun });
    CHECK(saw(during_resume, { "pause", "can_run 0", "resume" }));
    return 0;
}

static int test_battle_ends_while_stepping()
{
    auto fields = plain(3);
    fields[1].until = until_spec();
    FakeGame game;
    game.match_on = 100;
    game.end_on = { "step 1", 2 };
    CHECK(run(game, fields) == Outcomes { Chained, NotRun, NotRun });
    CHECK(saw(game, { "pause", "can_run 0", "paused 0", "matches", "step 1", "matches", "step 1" }));

    fields = plain(2);
    fields[0].advance = 3;
    fields[0].until = until_spec();
    FakeGame advance;
    advance.end_on = { "step 3" };
    CHECK(run(advance, fields) == Outcomes { NotRun, NotRun });
    CHECK(saw(advance, { "pause", "step 3" }));

    FakeGame failed_step;
    failed_step.end_on = { "step 3" };
    failed_step.fails = { { "step 3" } };
    CHECK(run(failed_step, fields) == Outcomes { NotRun, NotRun });
    CHECK(saw(failed_step, { "pause", "step 3" }));
    return 0;
}

static int test_battle_ends_elsewhere()
{
    FakeGame before;
    before.over = true;
    CHECK(run(before, plain(2)) == Outcomes { NotRun, NotRun });
    CHECK(saw(before, {}));

    for (bool pause_works : { true, false }) {
        FakeGame during_pause;
        during_pause.end_on = { "pause" };
        if (!pause_works) {
            during_pause.fails = { { "pause" } };
        }
        CHECK(run(during_pause, plain(2)) == Outcomes { NotRun, NotRun });
        CHECK(saw(during_pause, { "pause" }));
    }

    // The picture matches, but the battle ended while it was being compared.
    auto until = plain(1);
    until[0].until = until_spec();
    FakeGame on_match;
    on_match.end_on = { "matches" };
    CHECK(run(on_match, until) == Outcomes { NotRun });
    CHECK(saw(on_match, { "pause", "matches" }));

    FakeGame after_action;
    after_action.end_on = { "paused 0" };
    CHECK(run(after_action, plain(2)) == Outcomes { Chained, NotRun });
    CHECK(saw(after_action, { "pause", "can_run 0", "paused 0" }));

    FakeGame after_last;
    after_last.end_on = { "paused 0" };
    CHECK(run(after_last, plain(1)) == Outcomes { Chained });
    CHECK(saw(after_last, { "pause", "can_run 0", "paused 0" }));

    FakeGame refused;
    refused.end_on = { "can_run 0" };
    refused.fails = { { "can_run 0" } };
    CHECK(run(refused, plain(2)) == Outcomes { NotRun, NotRun });
    CHECK(saw(refused, { "pause", "can_run 0" }));

    FakeGame failed_action;
    failed_action.end_on = { "paused 0" };
    failed_action.fails = { { "paused 0" } };
    CHECK(run(failed_action, plain(2)) == Outcomes { NotRun, NotRun });
    CHECK(saw(failed_action, { "pause", "can_run 0", "paused 0" }));

    FakeGame during_resume;
    during_resume.fails = { { "can_run 0" } };
    during_resume.end_on = { "resume" };
    CHECK(run(during_resume, plain(2)) == Outcomes { NotRun, NotRun });
    CHECK(saw(during_resume, { "pause", "can_run 0", "resume" }));

    FakeGame during_fallback;
    during_fallback.fails = { { "can_run 0" } };
    during_fallback.end_on = { "normal 0" };
    CHECK(run(during_fallback, plain(3)) == Outcomes { FellBack, NotRun, NotRun });
    CHECK(saw(during_fallback, { "pause", "can_run 0", "resume", "normal 0" }));
    return 0;
}

// Battle end wins over Stop: not even resume is pressed.
static int test_battle_end_and_stop_together()
{
    FakeGame game;
    game.stop_on = { "paused 0" };
    game.end_on = { "paused 0" };
    CHECK(run(game, plain(2)) == Outcomes { Chained, NotRun });
    CHECK(saw(game, { "pause", "can_run 0", "paused 0" }));
    return 0;
}

static int test_always_resumes()
{
    auto fields = plain(3);
    fields[1].advance = 2;
    fields[1].until = until_spec(3);

    std::vector<FakeGame> games(6);
    games[0].fails = { { "pause" } };
    games[1].fails = { { "can_run 1" } };
    games[2].fails = { { "paused 1" } };
    games[3].fails = { { "step 2" } };
    games[4].match_on = 100;
    games[5].stop_on = { "step 2" };
    for (FakeGame& game : games) {
        const Outcomes outcomes = run(game, fields);
        CHECK(outcomes.size() == 3 && outcomes.back() != Chained);
        CHECK(!game.paused);
        CHECK(!game.misused);
    }
    return 0;
}

static int test_outcome_names()
{
    CHECK(std::string(outcome_name(Chained)) == "Chained");
    CHECK(std::string(outcome_name(FellBack)) == "FellBack");
    CHECK(std::string(outcome_name(NotRun)) == "NotRun");
    return 0;
}

int main()
{
    for (auto test : { test_three_actions_one_pause,
                       test_advance_then_until,
                       test_range_inside_strategy,
                       test_empty_range,
                       test_until_gives_up,
                       test_not_enough_dp,
                       test_run_paused_fails,
                       test_step_fails,
                       test_pause_fails,
                       test_failed_normal_action_does_not_stop_the_rest,
                       test_resume_fails,
                       test_resume_gives_up,
                       test_connection_lost,
                       test_never_resumes,
                       test_stop_before_start,
                       test_stop_mid_chain,
                       test_stop_while_stepping,
                       test_stop_during_fallback,
                       test_battle_ends_while_stepping,
                       test_battle_ends_elsewhere,
                       test_battle_end_and_stop_together,
                       test_always_resumes,
                       test_outcome_names }) {
        if (int r = test()) {
            return r;
        }
    }
}
