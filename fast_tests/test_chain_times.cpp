#include <cstdint>
#include <optional>
#include <vector>

#include "../src/MaaCore/FastBattle/ChainTimes.h"
#include "check.h"

using namespace asst::fast;

static constexpr auto Chained = ActionOutcome::Chained;
static constexpr auto FellBack = ActionOutcome::FellBack;
static constexpr auto NotDone = ActionOutcome::NotDone;
static constexpr auto NotRun = ActionOutcome::NotRun;

// A game that reports its times as FastBattleGame does. Every call takes real time; the game's clock runs only while
// the game does. It starts at 1000 ms, when the first action's conditions are met.
struct TimedGame : IChainGame
{
    static constexpr int LookMs = 30;    // from taking a screenshot to the end of its comparison
    static constexpr int ConfirmMs = 20; // from a tap to seeing its result

    ChainTimes times;
    int64_t now = 1000;
    int game_ms = 500;
    int match_on = 1;
    int fails_paused = -1;
    int fails_normal = -1;

    bool pause() override
    {
        game_ms += 40;
        now += 40 + ConfirmMs;
        return true;
    }

    bool resume() override
    {
        now += 10;
        const int64_t tapped_at = now;
        now += ConfirmMs;
        game_ms += ConfirmMs;
        times.resumed(tapped_at, now);
        return true;
    }

    bool step(int frames) override
    {
        now += frames * 100;
        game_ms += frames * 33;
        times.triggered(now);
        now += ConfirmMs;
        return true;
    }

    bool matches(const UntilSpec&) override
    {
        const int64_t taken_at = now;
        now += LookMs;
        const bool matched = --match_on <= 0;
        if (matched) {
            times.triggered(taken_at);
        }
        return matched;
    }

    Ready can_run(size_t index, int) override
    {
        now += 5;
        return static_cast<int>(index) != fails_paused ? Ready::Yes : Ready::Never;
    }

    bool wait_step(int) override { return false; }

    int frames_to_spare(size_t, int) override { return 0; }

    bool run_on(size_t, int) override { return false; }

    void remember_dp() override {}

    bool run_paused(size_t index) override
    {
        now += 70;
        times.input(index, now, game_ms);
        now += ConfirmMs;
        times.triggered(now);
        return true;
    }

    bool run_normal(size_t index) override
    {
        times.fell_back(index);
        now += 200;
        game_ms += 200;
        if (static_cast<int>(index) == fails_normal) {
            return false;
        }
        times.triggered(now);
        times.input(index, now, game_ms);
        now += 900;
        game_ms += 300;
        times.triggered(now);
        return true;
    }

    bool in_battle() override { return true; }

    bool stop_requested() override { return false; }

    bool lost_control() override { return false; }

    std::vector<ActionTimes> run(const std::vector<FastFields>& fields)
    {
        const ChainRange range { 2, 2 + fields.size() }; // not the first actions of the strategy
        std::vector<FastFields> all(2);
        all.insert(all.end(), fields.begin(), fields.end());
        times.triggered(now);
        times.begin(range);
        now += 3;
        const auto outcomes = run_chain(*this, range, all);
        std::vector<ActionTimes> result;
        for (size_t i = 0; i < outcomes.size(); ++i) {
            result.push_back(times.report(range.begin + i, outcomes[i]));
        }
        return result;
    }
};

static int test_chained()
{
    TimedGame game;
    const auto seen = game.run(std::vector<FastFields>(2));
    CHECK(seen[0].trigger_at == 1000);
    CHECK(seen[0].input_at == 1000 + 3 + 60 + 5 + 70 && seen[0].input_game_ms == 540);
    // The action before it was seen to be done.
    CHECK(seen[1].trigger_at == seen[0].input_at + 20);
    CHECK(seen[1].input_at == seen[1].trigger_at + 5 + 70);
    for (const auto& action : seen) {
        CHECK(action.unpaused_at == seen[1].input_at + 20 + 10);
        CHECK(action.resumed_at == action.unpaused_at + 20);
    }
    return 0;
}

static int test_advance_and_until()
{
    std::vector<FastFields> fields(1);
    fields[0].advance = 2;
    TimedGame stepped;
    auto seen = stepped.run(fields);
    CHECK(seen[0].trigger_at == 1063 + 200);
    CHECK(seen[0].input_at == seen[0].trigger_at + 20 + 75);

    // The time to compare the picture is part of the reaction.
    fields[0].until = UntilSpec {};
    TimedGame at_once;
    seen = at_once.run(fields);
    CHECK(seen[0].trigger_at == 1063 + 220 && seen[0].input_at == seen[0].trigger_at + 30 + 75);

    TimedGame later;
    later.match_on = 3;
    seen = later.run(fields);
    CHECK(seen[0].trigger_at == 1063 + 220 + 2 * (30 + 120));
    CHECK(seen[0].input_at == seen[0].trigger_at + 30 + 75);
    return 0;
}

static int test_fell_back()
{
    TimedGame game;
    game.fails_paused = 3;
    const auto seen = game.run(std::vector<FastFields>(3));
    CHECK(seen[0].trigger_at == 1000 && seen[0].resumed_at == seen[0].unpaused_at + 20);
    // Its own wait took 200 ms, and it was not done in the pause that ended before.
    CHECK(seen[1].trigger_at == seen[0].resumed_at + 200 && seen[1].input_at == seen[1].trigger_at);
    CHECK(seen[1].unpaused_at == -1 && seen[1].resumed_at == -1);
    // The third belongs to the second pause. Its turn came when the one before it was seen to be done.
    CHECK(seen[2].trigger_at == seen[1].input_at + 900);
    CHECK(seen[2].input_at == seen[2].trigger_at + 60 + 5 + 70);
    CHECK(seen[2].unpaused_at == seen[2].input_at + 20 + 10 && seen[2].resumed_at == seen[2].unpaused_at + 20);

    TimedGame failed;
    failed.fails_paused = 2;
    failed.fails_normal = 2;
    CHECK(failed.run(std::vector<FastFields>(1))[0] == ActionTimes {});

    // Looking for the battle again later says nothing about the ordinary action.
    game.times.resumed(9000, 9020);
    CHECK(game.times.report(3, FellBack) == seen[1]);
    CHECK(game.times.report(2, Chained) == seen[0]);
    return 0;
}

// Counted from the moment the action before was done.
static int test_waited_frames()
{
    ChainTimes times;
    times.begin({ 3, 7 });
    times.stepped(2); // the first action of a chain has none before it
    times.input(3, 50, 5);
    times.done(60);
    CHECK(times.frames() == 0);
    times.stepped(3);
    times.input(4, 70, 6);
    times.done(80);

    times.stepped(1);
    times.ran(200.4);
    times.ran(0.3);
    times.stepped(40);
    CHECK(times.frames() > 241.6 && times.frames() < 241.8);
    times.input(5, 90, 7);
    times.done(95);

    CHECK(times.report(3, Chained).waited_frames == -1 && times.report(3, Chained).estimated_frames == -1);
    CHECK(times.report(4, Chained).waited_frames == 3 && times.report(4, Chained).estimated_frames == 0);
    CHECK(times.report(5, Chained).waited_frames == 242 && times.report(5, Chained).estimated_frames == 201);
    CHECK(times.report(5, Chained).trigger_at == 80);

    // How long an action waited that was done the ordinary way is not known.
    times.stepped(1);
    times.fell_back(6);
    times.input(6, 100, 8);
    CHECK(times.report(6, FellBack).waited_frames == -1);

    times.done(110);
    times.begin({ 7, 8 });
    times.stepped(5);
    times.input(7, 120, 9);
    CHECK(times.report(7, Chained).waited_frames == -1);
    return 0;
}

static int test_resumed_without_tap()
{
    ChainTimes times;
    times.begin({ 0, 1 });
    times.input(0, 50, 5);
    times.resumed(std::nullopt, 80);
    CHECK(times.report(0, Chained).unpaused_at == -1 && times.report(0, Chained).resumed_at == 80);
    return 0;
}

// Tried in the pause, seen not to have worked, and then its ordinary wait failed too.
static int test_tried_twice()
{
    ChainTimes times;
    times.triggered(10);
    times.begin({ 0, 1 });
    times.slowed(0, true);
    times.input(0, 50, 5);
    times.resumed(60, 80);
    times.fell_back(0);
    CHECK(times.report(0, NotDone) == ActionTimes {});
    return 0;
}

// Sent, but not seen to work, and then Stop came.
static int test_not_run()
{
    ChainTimes times;
    times.triggered(10);
    times.begin({ 0, 2 });
    times.input(0, 50, 5);
    times.slowed(0, true);
    const auto sent = times.report(0, NotRun);
    CHECK(sent.trigger_at == -1 && sent.input_at == 50 && sent.slowed);
    CHECK(times.report(1, NotRun) == ActionTimes {});
    CHECK(times.report(0, NotDone).trigger_at == 10);
    return 0;
}

int main()
{
    int failed = 0;
    for (auto test : { test_chained,
                       test_advance_and_until,
                       test_fell_back,
                       test_waited_frames,
                       test_resumed_without_tap,
                       test_tried_twice,
                       test_not_run }) {
        failed += test() != 0;
    }
    return failed;
}
