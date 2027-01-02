#include <iostream>
#include <string>
#include <vector>

#include "../src/MaaCore/FastBattle/ChainRunner.h"
#include "../src/MaaCore/FastBattle/Stretch.h"
#include "check.h"

using namespace asst::fast;

using Calls = std::vector<std::string>;
using Outcomes = std::vector<ActionOutcome>;

static constexpr auto Chained = ActionOutcome::Chained;
static constexpr auto FellBack = ActionOutcome::FellBack;
static constexpr auto NotDone = ActionOutcome::NotDone;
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
    std::vector<When> fails;  // these calls return false
    When stop_on;             // Stop is pressed during this call
    When end_on;              // the battle ends during this call
    When lose_on;             // the connection is lost for good during this call
    int match_on = 1;         // the first matches() that returns true
    size_t ready_index = 0;   // this action is ready
    int ready_on = 1;         // only at this can_run()
    std::vector<int> seen_waited;
    std::vector<int> far_off; // what the calls of frames_to_spare() return, 0 after the last
    size_t asked = 0;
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
        // It looks for a battle again, and presses nothing if there is none.
        const bool ok = record("resume") && !over;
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

    Ready can_run(size_t index, int waited) override
    {
        const std::string call = "can_run " + std::to_string(index);
        seen_waited.push_back(waited);
        if (!in_pause(true, call)) {
            return Ready::Never;
        }
        return index == ready_index && count(call) < ready_on ? Ready::NotYet : Ready::Yes;
    }

    bool wait_step(int frames) override { return in_pause(true, "wait " + std::to_string(frames)); }

    int frames_to_spare(size_t, int) override { return asked < far_off.size() ? far_off[asked++] : 0; }

    bool run_on(size_t index, int frames) override
    {
        return in_pause(true, "run on " + std::to_string(index) + " for " + std::to_string(frames));
    }

    void remember_dp() override { record("dp"); }

    bool run_paused(size_t index) override { return in_pause(true, "paused " + std::to_string(index)); }

    bool run_normal(size_t index) override { return in_pause(false, "normal " + std::to_string(index)); }

    bool in_battle() override { return !over; }

    bool stop_requested() override { return stopped; }

    bool lost_control() override { return lost; }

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
    spec.pixels = { 1, 1, 1 };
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

// The game is stepped frame by frame until the action can be done.
static int test_waits_until_ready()
{
    FakeGame game;
    game.ready_index = 1;
    game.ready_on = 3;
    CHECK(run(game, plain(2)) == Outcomes { Chained, Chained });
    CHECK(
        saw(game,
            { "pause",
              "can_run 0",
              "paused 0",
              "can_run 1",
              "wait 1",
              "can_run 1",
              "wait 1",
              "can_run 1",
              "paused 1",
              "resume" }));
    CHECK(game.seen_waited == std::vector<int> { 0, 0, 1, 2 });
    return 0;
}

// A long wait goes on in steps of two frames, and ends.
static int test_wait_has_a_limit()
{
    FakeGame game;
    game.ready_on = 1'000'000;
    CHECK(run(game, plain(2)) == Outcomes { FellBack, Chained });
    CHECK(!game.misused && !game.paused);
    CHECK(game.seen_waited.back() == 0); // of the action after it
    game.seen_waited.pop_back();
    CHECK(game.seen_waited.back() == 900);
    for (size_t i = 1; i < game.seen_waited.size(); ++i) {
        CHECK(game.seen_waited[i] - game.seen_waited[i - 1] == (game.seen_waited[i] <= ExactWaitFrames ? 1 : 2));
    }
    CHECK(
        Calls(game.calls.end() - 7, game.calls.end()) ==
        Calls { "can_run 0", "resume", "normal 0", "pause", "can_run 1", "paused 1", "resume" });
    return 0;
}

// While the reason is far away the game runs at normal speed, and after that frame by frame again.
static int test_runs_on_while_far_off()
{
    FakeGame game;
    game.ready_on = 5;
    game.far_off = { 200, 0, 100 };
    CHECK(run(game, plain(1)) == Outcomes { Chained });
    CHECK(
        saw(game,
            { "pause",
              "can_run 0",
              "run on 0 for 200",
              "can_run 0",
              "wait 1",
              "can_run 0",
              "run on 0 for 100",
              "can_run 0",
              "wait 1",
              "can_run 0",
              "paused 0",
              "resume" }));
    CHECK(game.seen_waited == std::vector<int> { 0, 200, 201, 301, 302 });

    // However late the stretch ends, the first 2 s after it go by one frame at a time.
    FakeGame late;
    late.ready_on = 1'000'000;
    late.far_off.assign(50, 0);
    late.far_off.push_back(700);
    CHECK(run(late, plain(1)) == Outcomes { FellBack });
    CHECK(late.seen_waited[50] == 50 && late.seen_waited[51] == 750);
    CHECK(late.seen_waited[111] == 810 && late.seen_waited[112] == 812);
    CHECK(late.seen_waited.back() == MaxWaitFrames);

    // It never runs past the limit.
    FakeGame endless;
    endless.ready_on = 1'000'000;
    endless.far_off = { 5000 };
    CHECK(run(endless, plain(1)) == Outcomes { FellBack });
    CHECK(saw(endless, { "pause", "can_run 0", "run on 0 for 900", "can_run 0", "resume", "normal 0" }));

    // The strategy may expect a longer wait.
    auto fields = plain(2);
    fields[1].chain = true;
    fields[1].expect_frames = 2000;
    FakeGame expected;
    expected.ready_index = 1;
    expected.ready_on = 1'000'000;
    CHECK(run(expected, fields) == Outcomes { Chained, FellBack });
    CHECK(expected.seen_waited.back() == MaxWaitFrames + 2000);
    return 0;
}

// An action that needs an operator's panel, expected after 100 frames. The frames pass as in the real game: in timed
// parts, while the panel opens, and in steps.
struct TimedGame : FakeGame
{
    static constexpr int Expected = 100;
    static constexpr int Margin = 10;

    int ready_at = Expected;
    int panel_frames = 1; // for each tap on the operator
    int missed_taps = 0;  // the first ones open no panel
    int lost_parts = 0;   // the first timed parts, which run but are not counted
    int lost = 0;         // their frames
    int frame = 0;
    int stepped = 0;
    int taps = 0;
    int acted_at = -1;
    bool panel = false;
    bool tap_missed = false;

    Ready can_run(size_t index, int waited) override
    {
        FakeGame::can_run(index, waited);
        tap_missed = false;
        if (!panel && frame < ready_at && frames_to_spare(index, waited) > 0) {
            return Ready::NotYet; // the map shows that it is too early for the panel
        }
        if (!panel) {
            frame += panel_frames;
            tap_missed = ++taps <= missed_taps;
            panel = !tap_missed;
        }
        return panel && frame >= ready_at ? Ready::Yes : Ready::NotYet;
    }

    int frames_to_spare(size_t, int) override
    {
        return tap_missed ? 0 : timed_frames(Expected - (frame - lost), Margin);
    }

    bool run_on(size_t index, int frames) override
    {
        panel = false;
        frame += frames;
        if (lost_parts > 0) {
            --lost_parts;
            lost += frames;
        }
        return FakeGame::run_on(index, frames);
    }

    bool wait_step(int frames) override
    {
        if (!tap_missed) { // else the next tap lets the game run
            frame += frames;
            stepped += frames;
        }
        return FakeGame::wait_step(frames);
    }

    bool run_paused(size_t index) override
    {
        acted_at = frame;
        return FakeGame::run_paused(index);
    }
};

static Outcomes run_timed(TimedGame& game)
{
    auto fields = plain(1);
    fields[0].expect_frames = TimedGame::Expected;
    return run(game, fields);
}

static const Calls NoStep { "pause", "can_run 0", "run on 0 for 90", "can_run 0", "paused 0", "resume" };

static int test_ready_when_the_timed_part_ends()
{
    TimedGame game;
    game.ready_at = 90;
    game.panel_frames = 0;
    CHECK(run_timed(game) == Outcomes { Chained });
    CHECK(saw(game, NoStep));
    CHECK(game.acted_at == 90);
    return 0;
}

static int test_ready_while_the_panel_opens()
{
    TimedGame game;
    game.ready_at = 91;
    game.panel_frames = 2;
    CHECK(run_timed(game) == Outcomes { Chained });
    CHECK(saw(game, NoStep));
    CHECK(game.acted_at == 92);
    return 0;
}

static int test_ready_after_a_missed_tap()
{
    TimedGame game;
    game.ready_at = 92;
    game.panel_frames = 3;
    game.missed_taps = 1;
    CHECK(run_timed(game) == Outcomes { Chained });
    CHECK(
        saw(game,
            { "pause", "can_run 0", "run on 0 for 90", "can_run 0", "wait 1", "can_run 0", "paused 0", "resume" }));
    CHECK(game.taps == 2);
    CHECK(game.stepped == 0);
    CHECK(game.acted_at == 96);
    return 0;
}

static int test_ready_on_time()
{
    TimedGame game;
    CHECK(run_timed(game) == Outcomes { Chained });
    CHECK(!game.misused);
    CHECK(game.stepped == 9);
    CHECK(game.acted_at == 100);
    return 0;
}

static int test_ready_later_than_expected()
{
    TimedGame game;
    game.ready_at = 120;
    CHECK(run_timed(game) == Outcomes { Chained });
    CHECK(!game.misused);
    CHECK(game.taps == 1);
    CHECK(game.acted_at == 120);
    return 0;
}

// Where DP comes slowly, a timed part that ran can be taken for one that did not. The look after every part still finds
// the reason, so the action is late by less than one part, and the wait still ends.
static int test_timed_part_not_counted()
{
    TimedGame ready_in_it;
    ready_in_it.ready_at = 80;
    ready_in_it.panel_frames = 0;
    ready_in_it.lost_parts = 1;
    CHECK(run_timed(ready_in_it) == Outcomes { Chained });
    CHECK(saw(ready_in_it, NoStep));
    CHECK(ready_in_it.acted_at == 90);

    TimedGame ready_later;
    ready_later.ready_at = 91;
    ready_later.panel_frames = 0;
    ready_later.lost_parts = 1;
    CHECK(run_timed(ready_later) == Outcomes { Chained });
    CHECK(
        saw(ready_later,
            { "pause",
              "can_run 0",
              "run on 0 for 90",
              "can_run 0",
              "run on 0 for 90",
              "can_run 0",
              "paused 0",
              "resume" }));
    CHECK(ready_later.acted_at == 180);

    TimedGame never_ready;
    never_ready.ready_at = 1'000'000;
    never_ready.lost_parts = 1'000'000;
    CHECK(run_timed(never_ready) == Outcomes { FellBack });
    CHECK(!never_ready.misused);
    CHECK(never_ready.seen_waited.back() == MaxWaitFrames + TimedGame::Expected);
    return 0;
}

static int test_stop_in_a_timed_part()
{
    for (bool noticed : { true, false }) {
        TimedGame game;
        game.stop_on = { "run on 0 for 90" };
        if (noticed) {
            game.fails = { { "run on 0 for 90" } };
        }
        CHECK(run_timed(game) == Outcomes { NotRun });
        CHECK(saw(game, { "pause", "can_run 0", "run on 0 for 90", "resume" }));
        CHECK(!game.paused);
    }
    return 0;
}

static int test_run_on_is_cut_short()
{
    const std::string call = "run on 0 for 200";
    for (When FakeGame::* end : { &FakeGame::stop_on, &FakeGame::end_on, &FakeGame::lose_on }) {
        for (bool noticed : { true, false }) {
            FakeGame game;
            game.ready_on = 9;
            game.far_off = { 200 };
            game.*end = { call };
            if (noticed) {
                game.fails = { { call } };
            }
            CHECK(run(game, plain(2)) == Outcomes { NotRun, NotRun });
            CHECK(saw(game, { "pause", "can_run 0", call, "resume" }));
        }
    }

    FakeGame failed;
    failed.ready_on = 9;
    failed.far_off = { 200 };
    failed.fails = { { call } };
    CHECK(run(failed, plain(1)) == Outcomes { FellBack });
    CHECK(saw(failed, { "pause", "can_run 0", call, "resume", "normal 0" }));
    return 0;
}

static int test_wait_is_cut_short()
{
    const auto waiting = [] {
        FakeGame game;
        game.ready_on = 1'000'000;
        return game;
    };
    const Calls until_second_step { "pause", "can_run 0", "wait 1", "can_run 0", "wait 1", "resume" };

    FakeGame stopped = waiting();
    stopped.stop_on = { "wait 1", 2 };
    CHECK(run(stopped, plain(2)) == Outcomes { NotRun, NotRun });
    CHECK(saw(stopped, until_second_step));

    FakeGame ended = waiting();
    ended.end_on = { "wait 1", 2 };
    CHECK(run(ended, plain(2)) == Outcomes { NotRun, NotRun });
    CHECK(saw(ended, until_second_step));

    FakeGame lost = waiting();
    lost.lose_on = { "wait 1", 2 };
    CHECK(run(lost, plain(2)) == Outcomes { NotRun, NotRun });
    CHECK(saw(lost, until_second_step));

    // Stop during the look, which can take a while.
    FakeGame looking = waiting();
    looking.stop_on = { "can_run 0" };
    CHECK(run(looking, plain(2)) == Outcomes { NotRun, NotRun });
    CHECK(saw(looking, { "pause", "can_run 0", "resume" }));

    FakeGame failed = waiting();
    failed.fails = { { "wait 1", 2 } };
    CHECK(run(failed, plain(1)) == Outcomes { FellBack });
    CHECK(saw(failed, { "pause", "can_run 0", "wait 1", "can_run 0", "wait 1", "resume", "normal 0" }));
    return 0;
}

// The DP to compare with is read right after the action before, whichever way that was done, and before any step.
static int test_when_dp_is_read()
{
    auto fields = plain(4);
    fields[1].cost_changes = 4;
    fields[1].advance = 2;
    fields[3].cost_changes = -3;
    FakeGame game;
    CHECK(run(game, fields) == Outcomes { Chained, Chained, Chained, Chained });
    CHECK(
        saw(game,
            { "pause",
              "can_run 0",
              "paused 0",
              "dp",
              "step 2",
              "can_run 1",
              "paused 1",
              "can_run 2",
              "paused 2",
              "dp",
              "can_run 3",
              "paused 3",
              "resume" }));

    // The action that failed is compared with the DP read in the pause.
    FakeGame fallback;
    fallback.fails = { { "can_run 1" } };
    CHECK(run(fallback, fields) == Outcomes { Chained, FellBack, Chained, Chained });
    CHECK(
        saw(fallback,
            { "pause",
              "can_run 0",
              "paused 0",
              "dp",
              "step 2",
              "can_run 1",
              "resume",
              "normal 1",
              "pause",
              "can_run 2",
              "paused 2",
              "dp",
              "can_run 3",
              "paused 3",
              "resume" }));

    // After an action done the ordinary way it is read before the game is paused again.
    FakeGame after;
    after.fails = { { "can_run 0" } };
    CHECK(run_chain(after, { 0, 2 }, fields) == Outcomes { FellBack, Chained });
    CHECK(saw(
        after,
        { "pause", "can_run 0", "resume", "normal 0", "dp", "pause", "step 2", "can_run 1", "paused 1", "resume" }));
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
    CHECK(run(game, fields) == Outcomes { Chained, FellBack, Chained });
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
              "pause",
              "can_run 2",
              "paused 2",
              "resume" }));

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
    CHECK(run(game, plain(3)) == Outcomes { Chained, FellBack, Chained });
    CHECK(
        saw(game,
            { "pause",
              "can_run 0",
              "paused 0",
              "can_run 1",
              "resume",
              "normal 1",
              "pause",
              "can_run 2",
              "paused 2",
              "resume" }));
    return 0;
}

static int test_run_paused_fails()
{
    FakeGame game;
    game.fails = { { "paused 1" } };
    CHECK(run(game, plain(3)) == Outcomes { Chained, FellBack, Chained });
    CHECK(
        saw(game,
            { "pause",
              "can_run 0",
              "paused 0",
              "can_run 1",
              "paused 1",
              "resume",
              "normal 1",
              "pause",
              "can_run 2",
              "paused 2",
              "resume" }));
    return 0;
}

// Every action gets one try in a pause and one the ordinary way, also if none works in the pause.
static int test_every_action_fails_in_the_pause()
{
    FakeGame game;
    game.fails = { { "can_run 0" }, { "paused 1" }, { "normal 1" } };
    CHECK(run(game, plain(2)) == Outcomes { FellBack, NotDone });
    CHECK(
        saw(game,
            { "pause", "can_run 0", "resume", "normal 0", "pause", "can_run 1", "paused 1", "resume", "normal 1" }));
    return 0;
}

// The chain falls back in the middle, and then it ends somewhere in the second pause or on the way there.
static int test_ends_after_fallback()
{
    const auto fallen_back = [] {
        FakeGame game;
        game.fails = { { "can_run 1" } };
        return game;
    };
    Calls calls { "pause", "can_run 0", "paused 0", "can_run 1", "resume", "normal 1" };
    const auto and_then = [&calls](const Calls& more) {
        Calls all = calls;
        all.insert(all.end(), more.begin(), more.end());
        return all;
    };
    const Outcomes cut_short { Chained, FellBack, NotRun, NotRun };

    FakeGame unpausable = fallen_back();
    unpausable.fails.push_back({ "pause", 2 });
    CHECK(run(unpausable, plain(4)) == Outcomes { Chained, FellBack, FellBack, FellBack });
    CHECK(saw(unpausable, and_then({ "pause", "resume", "normal 2", "normal 3" })));

    // Between the pauses.
    FakeGame stopped = fallen_back();
    stopped.stop_on = { "normal 1" };
    CHECK(run(stopped, plain(4)) == cut_short && saw(stopped, calls));
    FakeGame lost = fallen_back();
    lost.lose_on = { "normal 1" };
    CHECK(run(lost, plain(4)) == cut_short && saw(lost, calls));
    FakeGame ended = fallen_back();
    ended.end_on = { "normal 1" };
    CHECK(run(ended, plain(4)) == cut_short && saw(ended, and_then({ "resume" })));

    // In the second pause, from its first touch on.
    for (const std::string call : { "pause", "can_run 2", "paused 2" }) {
        const int nth = call == "pause" ? 2 : 1;
        for (When FakeGame::* end : { &FakeGame::stop_on, &FakeGame::end_on, &FakeGame::lose_on }) {
            FakeGame game = fallen_back();
            game.*end = { call, nth };
            const Outcomes outcomes = run(game, plain(4));
            CHECK(outcomes == (call == "paused 2" ? Outcomes { Chained, FellBack, Chained, NotRun } : cut_short));
            CHECK(!game.misused && game.calls.back() == "resume" && game.paused == game.over);
        }
    }

    FakeGame stuck = fallen_back();
    stuck.fails.push_back({ "resume", 2 });
    stuck.fails.push_back({ "can_run 2" });
    CHECK(run(stuck, plain(4)) == cut_short);
    CHECK(saw(stuck, and_then({ "pause", "can_run 2", "resume" })));
    return 0;
}

static int test_step_fails()
{
    auto fields = plain(2);
    fields[0].advance = 4;
    fields[0].until = until_spec();
    FakeGame advance;
    advance.fails = { { "step 4" } };
    CHECK(run(advance, fields) == Outcomes { FellBack, Chained });
    CHECK(saw(advance, { "pause", "step 4", "resume", "normal 0", "pause", "can_run 1", "paused 1", "resume" }));

    FakeGame until;
    until.match_on = 100;
    until.fails = { { "step 1" } };
    CHECK(run(until, fields) == Outcomes { FellBack, Chained });
    CHECK(saw(
        until,
        { "pause", "step 4", "matches", "step 1", "resume", "normal 0", "pause", "can_run 1", "paused 1", "resume" }));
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
    CHECK(run(game, plain(2)) == Outcomes { NotDone, FellBack });
    CHECK(saw(game, { "pause", "resume", "normal 0", "normal 1" }));
    return 0;
}

// Nothing may run on a game that may still be paused.
static int test_resume_fails()
{
    FakeGame fallback;
    fallback.fails = { { "can_run 1" }, { "resume" } };
    CHECK(run(fallback, plain(3)) == Outcomes { Chained, NotRun, NotRun });
    CHECK(saw(fallback, { "pause", "can_run 0", "paused 0", "can_run 1", "resume" }));

    FakeGame at_end;
    at_end.fails = { { "resume" } };
    CHECK(run(at_end, plain(1)) == Outcomes { Chained });
    CHECK(saw(at_end, { "pause", "can_run 0", "paused 0", "resume" }));
    return 0;
}

// Nobody presses Stop and the battle does not seem to end, but nothing can be seen any more.
static int test_connection_lost()
{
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
    CHECK(saw(game, { "pause", "can_run 0", "paused 0", "matches", "step 1", "matches", "step 1", "resume" }));

    fields = plain(2);
    fields[0].advance = 3;
    fields[0].until = until_spec();
    FakeGame advance;
    advance.end_on = { "step 3" };
    CHECK(run(advance, fields) == Outcomes { NotRun, NotRun });
    CHECK(saw(advance, { "pause", "step 3", "resume" }));

    FakeGame failed_step;
    failed_step.end_on = { "step 3" };
    failed_step.fails = { { "step 3" } };
    CHECK(run(failed_step, fields) == Outcomes { NotRun, NotRun });
    CHECK(saw(failed_step, { "pause", "step 3", "resume" }));
    return 0;
}

// The battle seems to end, but shows again when resume() looks: the chain goes on.
static int test_misread_battle_end()
{
    struct Misread : FakeGame
    {
        bool resume() override
        {
            over = false;
            return FakeGame::resume();
        }
    };

    Misread in_action;
    in_action.end_on = { "paused 1" };
    in_action.fails = { { "paused 1" } };
    CHECK(run(in_action, plain(3)) == Outcomes { Chained, FellBack, Chained });
    CHECK(
        saw(in_action,
            { "pause",
              "can_run 0",
              "paused 0",
              "can_run 1",
              "paused 1",
              "resume",
              "normal 1",
              "pause",
              "can_run 2",
              "paused 2",
              "resume" }));

    Misread in_fallback;
    in_fallback.fails = { { "can_run 0" } };
    in_fallback.end_on = { "normal 0" };
    CHECK(run(in_fallback, plain(2)) == Outcomes { FellBack, Chained });
    CHECK(
        saw(in_fallback,
            { "pause", "can_run 0", "resume", "normal 0", "resume", "pause", "can_run 1", "paused 1", "resume" }));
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
        CHECK(saw(during_pause, { "pause", "resume" }));
    }

    // The picture matches, but the battle ended while it was being compared.
    auto until = plain(1);
    until[0].until = until_spec();
    FakeGame on_match;
    on_match.end_on = { "matches" };
    CHECK(run(on_match, until) == Outcomes { NotRun });
    CHECK(saw(on_match, { "pause", "matches", "resume" }));

    FakeGame after_action;
    after_action.end_on = { "paused 0" };
    CHECK(run(after_action, plain(2)) == Outcomes { Chained, NotRun });
    CHECK(saw(after_action, { "pause", "can_run 0", "paused 0", "resume" }));

    FakeGame after_last;
    after_last.end_on = { "paused 0" };
    CHECK(run(after_last, plain(1)) == Outcomes { Chained });
    CHECK(saw(after_last, { "pause", "can_run 0", "paused 0", "resume" }));

    FakeGame refused;
    refused.end_on = { "can_run 0" };
    refused.fails = { { "can_run 0" } };
    CHECK(run(refused, plain(2)) == Outcomes { NotRun, NotRun });
    CHECK(saw(refused, { "pause", "can_run 0", "resume" }));

    FakeGame failed_action;
    failed_action.end_on = { "paused 0" };
    failed_action.fails = { { "paused 0" } };
    CHECK(run(failed_action, plain(2)) == Outcomes { NotRun, NotRun });
    CHECK(saw(failed_action, { "pause", "can_run 0", "paused 0", "resume" }));

    FakeGame during_resume;
    during_resume.fails = { { "can_run 0" } };
    during_resume.end_on = { "resume" };
    CHECK(run(during_resume, plain(2)) == Outcomes { NotRun, NotRun });
    CHECK(saw(during_resume, { "pause", "can_run 0", "resume" }));

    FakeGame during_fallback;
    during_fallback.fails = { { "can_run 0" } };
    during_fallback.end_on = { "normal 0" };
    CHECK(run(during_fallback, plain(3)) == Outcomes { FellBack, NotRun, NotRun });
    CHECK(saw(during_fallback, { "pause", "can_run 0", "resume", "normal 0", "resume" }));
    return 0;
}

// Once resume() has confirmed the end, nobody looks for the battle again, even if it shows.
static int test_confirmed_end_is_final()
{
    FakeGame game;
    game.end_on = { "paused 0" };
    game.lose_on = { "resume" };
    CHECK(run(game, plain(2)) == Outcomes { Chained, NotRun });
    game.over = false;
    CHECK(!battle_goes_on(game));
    CHECK(run_chain(game, { 1, 2 }, plain(2)) == Outcomes { NotRun });
    CHECK(saw(game, { "pause", "can_run 0", "paused 0", "resume" }));
    return 0;
}

// A wait that ends early `misreads` times because a screenshot shows no battle.
static int test_wait_despite_misreads()
{
    struct Misread : FakeGame
    {
        bool confirmed = false;

        bool resume() override
        {
            over = confirmed;
            return FakeGame::resume();
        }
    };

    const auto cut_short = [](Misread& game, int misreads) {
        return [&game, misreads, waits = 0]() mutable {
            game.calls.push_back("wait");
            game.over = waits++ < misreads;
            return !game.over;
        };
    };

    Misread undisturbed;
    CHECK(wait_despite_misreads(undisturbed, cut_short(undisturbed, 0)));
    CHECK(saw(undisturbed, { "wait" }));

    Misread twice;
    CHECK(wait_despite_misreads(twice, cut_short(twice, 2)));
    CHECK(saw(twice, { "wait", "resume", "wait", "resume", "wait" }));

    Misread ended;
    ended.confirmed = true;
    CHECK(!wait_despite_misreads(ended, cut_short(ended, 9)));
    CHECK(saw(ended, { "wait", "resume" }));

    Misread stopped;
    stopped.stop_on = { "resume" };
    CHECK(!wait_despite_misreads(stopped, cut_short(stopped, 9)));
    CHECK(saw(stopped, { "wait", "resume" }));

    // The battle shows, so waiting again would not help.
    Misread failed;
    CHECK(!wait_despite_misreads(failed, [&] {
        failed.calls.push_back("wait");
        return false;
    }));
    CHECK(saw(failed, { "wait" }));
    return 0;
}

// Battle end wins over Stop: the action after it is not run either.
static int test_battle_end_and_stop_together()
{
    FakeGame game;
    game.stop_on = { "paused 0" };
    game.end_on = { "paused 0" };
    CHECK(run(game, plain(2)) == Outcomes { Chained, NotRun });
    CHECK(saw(game, { "pause", "can_run 0", "paused 0", "resume" }));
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
        CHECK(outcomes.size() == 3 && outcomes != Outcomes(3, Chained));
        CHECK(!game.paused);
        CHECK(!game.misused);
    }
    return 0;
}

static int test_outcome_names()
{
    CHECK(std::string(outcome_name(Chained)) == "Chained");
    CHECK(std::string(outcome_name(FellBack)) == "FellBack");
    CHECK(std::string(outcome_name(NotDone)) == "NotDone");
    CHECK(std::string(outcome_name(NotRun)) == "NotRun");
    return 0;
}

int main()
{
    for (auto test : { test_three_actions_one_pause,
                       test_advance_then_until,
                       test_waits_until_ready,
                       test_wait_has_a_limit,
                       test_runs_on_while_far_off,
                       test_ready_when_the_timed_part_ends,
                       test_ready_while_the_panel_opens,
                       test_ready_after_a_missed_tap,
                       test_ready_on_time,
                       test_ready_later_than_expected,
                       test_timed_part_not_counted,
                       test_stop_in_a_timed_part,
                       test_run_on_is_cut_short,
                       test_wait_is_cut_short,
                       test_when_dp_is_read,
                       test_range_inside_strategy,
                       test_empty_range,
                       test_until_gives_up,
                       test_not_enough_dp,
                       test_run_paused_fails,
                       test_every_action_fails_in_the_pause,
                       test_ends_after_fallback,
                       test_step_fails,
                       test_pause_fails,
                       test_failed_normal_action_does_not_stop_the_rest,
                       test_resume_fails,
                       test_connection_lost,
                       test_stop_before_start,
                       test_stop_mid_chain,
                       test_stop_while_stepping,
                       test_stop_during_fallback,
                       test_battle_ends_while_stepping,
                       test_battle_ends_elsewhere,
                       test_misread_battle_end,
                       test_confirmed_end_is_final,
                       test_wait_despite_misreads,
                       test_battle_end_and_stop_together,
                       test_always_resumes,
                       test_outcome_names }) {
        if (int r = test()) {
            return r;
        }
    }
}
