#include <algorithm>
#include <functional>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include "../src/MaaCore/FastBattle/ChainRunner.h"
#include "../src/MaaCore/FastBattle/PauseControl.h"
#include "../src/MaaCore/FastBattle/Stretch.h"
#include "check.h"

using namespace asst::fast;

static constexpr int Retry = 500;
static constexpr int64_t Never = 1'000'000'000;

static constexpr int64_t WorkingLimitMs = 40'000; // after Stop, while looks work
static constexpr int64_t DeadLimitMs = 10'000; // after Stop, if none does; a command cut short by Stop adds up to 5 s

struct State
{
    bool paused = false;
    bool card = false;
    bool oper = false;
    bool wheel = false;

    bool clean() const { return !paused && !card && !oper && !wheel; }
};

enum class Looks
{
    Work,
    Fail, // at once
    Hang, // until the time limit of one screenshot
};

struct Setup
{
    State start;
    int look_ms = 50;
    bool early = false;           // a look shows its beginning, not its end
    int lag_ms = 0;               // until a change shows
    int missed_tap = 0;           // the tap without effect, counted from 1
    bool moving = false;
    bool no_speed_button = false; // so that everything looks selected
    int64_t covered_until = 0;    // by something no tap closes
    int64_t stop_at = Never;
    int64_t end_at = Never;       // of the battle
    int64_t broken_from = Never;
    Looks broken = Looks::Fail;
    int64_t slow_look_at = Never; // the first look from here on takes 9 s and fails, as in a reconnect cut by Stop
    int64_t misread_at = Never;   // from here on, screenshots do not look like a battle,
    int misread = 0;              // so many of them
};

// The game, the time and the connection. Checks every tap.
struct SimGame : IPauseScreen
{
    Setup setup;
    int64_t now = 0;
    int looks = 0;
    int taps = 0;
    int clears = 0;
    std::string wrong; // the first rule that was broken

    explicit SimGame(const Setup& s) :
        setup(s)
    {
        // Whatever led here happened just now, so it may not show yet.
        m_states = { { -1'000'000, State { .paused = !s.start.paused } }, { 0, s.start } };
    }

    // The start state shows already.
    void settle() { m_states = { { -1'000'000, setup.start } }; }

    const State& state() const { return m_states.back().second; }

    void change(const State& state) { m_states.emplace_back(now, state); }

    std::optional<PauseView> look() override
    {
        ++looks;
        m_blind = now >= setup.broken_from;
        if (m_blind) {
            now += setup.broken == Looks::Hang ? 3000 : 16;
            return std::nullopt;
        }
        if (now >= setup.slow_look_at) {
            setup.slow_look_at = Never;
            now += 9000;
            return std::nullopt;
        }
        // The end of the battle takes two screenshots to believe.
        int64_t shown = 0;
        if (!shows_battle(shown) && !shows_battle(shown)) {
            m_over = true;
            return std::nullopt;
        }
        m_over = false;
        const State seen = state_at(shown - setup.lag_ms);
        PauseView view;
        view.wheel = seen.wheel && shown >= setup.covered_until;
        if (!seen.wheel && shown >= setup.covered_until) {
            view.icon = seen.paused ? PauseIcon::Paused : PauseIcon::Running;
            view.selected = seen.card || seen.oper || setup.no_speed_button;
        }
        m_seen = seen;
        m_view = view;
        return view;
    }

    void keep() override {}

    bool still() override { return !setup.moving; }

    bool tap_pause() override
    {
        if (m_blind) {
            broke(m_view.icon == PauseIcon::Hidden, "blind tap on a covered button");
            broke(!state().paused, "blind tap on a running game");
        }
        if (State next = state(); tap() && !next.wheel && now >= setup.covered_until) {
            next.paused = !next.paused;
            change(next);
        }
        return true;
    }

    void undo() override
    {
        broke(m_blind || (!m_view.wheel && !m_view.selected), "nothing seen to undo");
        State next = state();
        if (!tap()) {
            return;
        }
        if (m_view.wheel) {
            next.wheel = false;
        }
        else if (m_seen.card) {
            next.card = !next.card; // a second tap selects it again
        }
        else {
            next.oper = false;
        }
        change(next);
    }

    void cleared() override
    {
        ++clears;
        broke(m_view.wheel || m_view.selected || m_view.icon == PauseIcon::Hidden, "not clear");
    }

    int64_t now_ms() override { return now; }

    bool in_battle() override { return !m_over; }

    bool stop_requested() override { return now >= setup.stop_at; }

    bool connection_lost() override { return now >= setup.broken_from && now < setup.stop_at; }

    // Ordinary code believes one screenshot.
    bool look_once()
    {
        int64_t shown = 0;
        m_over = !shows_battle(shown);
        return !m_over;
    }

private:
    bool shows_battle(int64_t& shown)
    {
        shown = setup.early ? now + 1 : now + setup.look_ms;
        now += setup.look_ms;
        if (shown >= setup.misread_at && setup.misread > 0) {
            --setup.misread;
            return false;
        }
        return shown < setup.end_at;
    }

    State state_at(int64_t time) const
    {
        for (auto iter = m_states.rbegin(); iter != m_states.rend(); ++iter) {
            if (iter->first <= time) {
                return iter->second;
            }
        }
        return m_states.front().second;
    }

    bool tap()
    {
        broke(m_over, "tap after the battle");
        now += 30;
        return ++taps != setup.missed_tap;
    }

    void broke(bool rule, const char* text)
    {
        if (rule && wrong.empty()) {
            wrong = text;
        }
    }

    std::vector<std::pair<int64_t, State>> m_states;
    State m_seen;
    PauseView m_view;
    bool m_blind = false;
    bool m_over = false;
};

enum class Before
{
    OrdinaryCode, // Stop came outside a chain, so only leave() runs
    Chain,        // the chain resumes the game, then leave() runs
};

// Runs every way out as the game does, and checks what holds for all of them.
static int leave_battle(SimGame& game, Before before)
{
    PauseControl control(game, Retry);
    if (before == Before::Chain) {
        control.pressed_in_pairs(true);
        control.touched();
        control.resume();
    }
    control.leave();

    CHECK(game.wrong.empty());
    const Setup& setup = game.setup;
    const int64_t since = setup.stop_at == Never ? 0 : setup.stop_at;
    // Without Stop, both can run.
    const int64_t took = game.now - since;
    if (setup.broken_from <= since) {
        CHECK(took <= DeadLimitMs);
    }
    else if (setup.broken_from == Never && setup.stop_at != Never) {
        CHECK(took <= WorkingLimitMs);
    }
    else if (setup.broken_from != Never) {
        CHECK(took <= WorkingLimitMs + DeadLimitMs);
    }
    if (setup.broken_from == Never && game.in_battle()) {
        CHECK(game.state().clean());
    }
    return 0;
}

static std::vector<State> start_states()
{
    std::vector<State> states;
    for (bool paused : { false, true }) {
        states.push_back({ .paused = paused });
        states.push_back({ .paused = paused, .card = true });
        states.push_back({ .paused = paused, .oper = true });
        states.push_back({ .paused = paused, .wheel = true });
        states.push_back({ .paused = paused, .card = true, .wheel = true });
    }
    return states;
}

static int64_t slowest = 0;
static int64_t most_looks = 0;
static int64_t slowest_dead = 0;
static int runs = 0;

static int run(const Setup& setup)
{
    for (Before before : { Before::OrdinaryCode, Before::Chain }) {
        SimGame game(setup);
        ++runs;
        if (leave_battle(game, before)) {
            std::cerr << "  " << game.wrong << " | chain " << (before == Before::Chain) << " paused "
                      << setup.start.paused << " card " << setup.start.card << " oper " << setup.start.oper << " wheel "
                      << setup.start.wheel << " look " << setup.look_ms << " early " << setup.early << " lag "
                      << setup.lag_ms << " missed " << setup.missed_tap << " moving " << setup.moving << " covered "
                      << setup.covered_until << " stop " << setup.stop_at << " end " << setup.end_at << " broken "
                      << setup.broken_from << " hang " << (setup.broken == Looks::Hang) << " | took " << game.now
                      << " paused " << game.state().paused << " card " << game.state().card << " oper "
                      << game.state().oper << " wheel " << game.state().wheel << '\n';
            return 1;
        }
        if (setup.stop_at != Never && setup.broken_from == Never) {
            slowest = std::max(slowest, game.now - setup.stop_at);
            most_looks = std::max<int64_t>(most_looks, game.looks);
        }
        if (setup.broken_from == 0 && setup.stop_at == 0) {
            slowest_dead = std::max(slowest_dead, game.now);
        }
    }
    return 0;
}

// Every start state, look duration, missed tap and moment of Stop, with working looks, a battle that ends or a
// connection that breaks.
static int test_sweep()
{
    Setup setup;
    for (const State& start : start_states()) {
        setup.start = start;
        for (int look_ms : { 50, 120, 300, 490, 700, 1000, 1500 }) {
            setup.look_ms = look_ms;
            for (int variant = 0; variant < 2 * 2 * 3 * 5; ++variant) {
                setup.early = variant % 2;
                setup.moving = variant / 2 % 2;
                setup.lag_ms = std::vector { 0, 200, 450 }[variant / 4 % 3];
                setup.missed_tap = variant / 12;
                for (int64_t stop_at : { int64_t { 0 }, int64_t { 100 }, int64_t { 900 }, int64_t { 3000 }, Never }) {
                    setup.stop_at = stop_at;

                    for (int64_t covered_until : { 0, 2000 }) {
                        setup.covered_until = covered_until;
                        if (int r = run(setup)) {
                            return r;
                        }
                    }
                    setup.covered_until = 0;
                    for (int64_t end_at : { 0, 400, 1300, 4000 }) {
                        setup.end_at = end_at;
                        if (int r = run(setup)) {
                            return r;
                        }
                    }
                    setup.end_at = Never;
                    for (Looks broken : { Looks::Fail, Looks::Hang }) {
                        setup.broken = broken;
                        for (int64_t broken_from : { 0, 700, 1700, 4000 }) {
                            setup.broken_from = broken_from;
                            if (int r = run(setup)) {
                                return r;
                            }
                        }
                    }
                    setup.broken_from = Never;
                }
            }
        }
    }
    std::cout << runs << " runs; after Stop at most " << slowest << " ms and " << most_looks << " looks, "
              << slowest_dead << " ms with a dead connection\n";
    return 0;
}

// Stop during an ordinary deployment: paused, the wheel open, and slow screenshots that all work.
static int test_slow_connection()
{
    for (int look_ms : { 700, 1000, 1500 }) {
        for (int missed_tap : { 0, 1 }) {
            SimGame game(
                { .start = { .paused = true, .wheel = true },
                  .look_ms = look_ms,
                  .missed_tap = missed_tap,
                  .moving = true,
                  .stop_at = 0 });
            CHECK(PauseControl(game, Retry).leave());
            CHECK(game.state().clean() && game.wrong.empty());
        }
    }
    return 0;
}

// The connection breaks while the wheel is open in a game known to be paused.
static int test_covered_then_blind()
{
    SimGame game({ .start = { .paused = true } });
    PauseControl control(game, Retry);
    CHECK(control.pause());
    State open = game.state();
    open.wheel = true;
    game.change(open);
    control.touched();
    game.setup.stop_at = game.now;
    game.setup.broken_from = game.now + 100;
    CHECK(!control.resume() && !control.leave());
    CHECK(game.taps == 0 && game.wrong.empty());

    // The same if the look that saw it was not its own.
    SimGame other({ .start = { .paused = true } });
    PauseControl second(other, Retry);
    CHECK(second.pause());
    second.saw({ .wheel = true });
    other.setup.stop_at = other.now;
    other.setup.broken_from = other.now;
    CHECK(!second.resume() && other.taps == 0);

    // Not covered: one tap, and leave() neither taps nor looks again.
    SimGame open_button({ .start = { .paused = true } });
    PauseControl third(open_button, Retry);
    CHECK(third.pause());
    open_button.setup.stop_at = open_button.now;
    open_button.setup.broken_from = open_button.now;
    CHECK(!third.resume());
    const int looks = open_button.looks;
    CHECK(!third.leave() && open_button.looks == looks);
    CHECK(open_button.taps == 1 && open_button.state().clean() && open_button.wrong.empty());
    return 0;
}

// Giving up on a button that stays covered is not final: Stop much later tries again.
static int test_after_giving_up()
{
    SimGame game({ .start = { .paused = true }, .covered_until = 300'000 });
    PauseControl control(game, Retry);
    CHECK(!control.resume());
    CHECK(game.now >= 60'000 && game.now <= 65'000 && game.taps == 0);

    game.now = 400'000;
    game.setup.stop_at = game.now;
    CHECK(control.leave());
    CHECK(game.state().clean() && game.now <= 402'000);
    return 0;
}

// Tries used up before Stop do not count after it.
static int test_stop_while_trying()
{
    SimGame game({ .start = { .paused = true }, .covered_until = 63'000, .stop_at = 59'000 });
    PauseControl control(game, Retry);
    CHECK(control.resume() && game.state().clean());
    const int looks = game.looks;
    CHECK(control.leave() && game.looks == looks);
    return 0;
}

static int test_no_speed_button()
{
    for (int64_t stop_at : { int64_t { 0 }, Never }) {
        SimGame game({ .start = { .paused = true }, .no_speed_button = true, .stop_at = stop_at });
        PauseControl control(game, Retry);
        CHECK(control.resume() && !game.state().paused && game.clears == 0);
    }
    SimGame game({ .start = { .paused = true }, .no_speed_button = true });
    CHECK(!PauseControl(game, Retry).clear() && game.state().paused && game.now <= 5000);
    return 0;
}

static int test_clear()
{
    for (const State& start : start_states()) {
        SimGame game({ .start = start });
        PauseControl control(game, Retry);
        control.touched();
        CHECK(control.clear() && game.clears == 1 && game.wrong.empty());
        CHECK(game.state().paused == start.paused && !game.state().card && !game.state().oper && !game.state().wheel);
    }

    // What was just seen needs no waiting.
    SimGame clean({ .start = { .paused = true } });
    clean.now = 10'000;
    PauseControl control(clean, Retry);
    control.touched();
    control.result_seen();
    CHECK(control.clear() && clean.now <= 10'200 && clean.taps == 0);

    SimGame stopped({ .start = { .paused = true, .card = true }, .stop_at = 0 });
    CHECK(!PauseControl(stopped, Retry).clear() && stopped.taps == 0 && stopped.looks == 0);
    return 0;
}

// A whole strategy of one chain: the real runner and cleanup, with ordinary code after them that believes one
// screenshot, as MAA's does.
struct ChainGame : IChainGame
{
    SimGame& game;
    PauseControl& control;
    std::vector<int> done;
    int fails_paused = -1; // this action cannot be done in the pause
    int far_off = -1;      // this one has to wait, first with the game running
    bool has_run_on = false;

    ChainGame(SimGame& g, PauseControl& c, size_t count) :
        game(g),
        control(c),
        done(count)
    {
    }

    bool pause() override { return control.pause() && control.clear(); }

    bool resume() override
    {
        const bool running = control.resume();
        m_lost = m_lost || (!running && game.in_battle());
        return running;
    }

    bool step(int) override
    {
        control.pressed_in_pairs(true);
        return control.pause();
    }

    bool matches(const UntilSpec&) override { return true; }

    Ready can_run(size_t index, int) override
    {
        if (static_cast<int>(index) == far_off && !has_run_on) {
            return control.clear() ? Ready::NotYet : Ready::Never;
        }
        return control.clear() && static_cast<int>(index) != fails_paused ? Ready::Yes : Ready::Never;
    }

    bool wait_step(int) override { return false; }

    int frames_to_spare(size_t, int) override { return 60; }

    bool run_on(size_t, int frames) override
    {
        struct Running final : IRunningGame
        {
            ChainGame& chain;

            explicit Running(ChainGame& c) :
                chain(c)
            {
            }

            bool look() override { return chain.game.look().has_value(); }

            bool reason_shows() override { return false; }

            int64_t now_ms() override { return chain.game.now_ms(); }

            bool in_battle() override { return chain.in_battle(); }

            bool stop_requested() override { return chain.stop_requested(); }

            bool lost_control() override { return chain.lost_control(); }
        } running(*this);

        has_run_on = true;
        if (!resume()) {
            return false;
        }
        const int64_t until = game.now_ms() + frames * 1000 / FramesPerSecond;
        return watch_stretch(running, until) != StretchEnd::Cut && pause();
    }

    void remember_dp() override {}

    bool run_paused(size_t index) override
    {
        ++done[index];
        control.touched();
        const bool seen = game.look().has_value();
        if (seen) {
            control.result_seen();
        }
        return seen;
    }

    bool run_normal(size_t index) override
    {
        if (game.state().paused && game.wrong.empty()) {
            game.wrong = "ordinary action on a paused game";
        }
        if (done[index] == 0) {
            ++done[index];
            // It pauses, looks, and forgets the pause if that does not show a battle.
            State paused = game.state();
            paused.paused = true;
            game.change(paused);
            if (game.look_once() && !game.stop_requested()) {
                paused.paused = false;
                game.change(paused);
            }
        }
        control.pressed_elsewhere();
        return true;
    }

    bool in_battle() override { return game.in_battle(); }

    bool stop_requested() override { return game.stop_requested(); }

    bool lost_control() override { return m_lost || game.connection_lost() || control.battle_over(); }

private:
    bool m_lost = false;
};

static int run_strategy(const Setup& setup, int fails_paused, int advance, int far_off)
{
    SimGame game(setup);
    game.settle();
    PauseControl control(game, Retry);
    ChainGame chain(game, control, 3);
    chain.fails_paused = fails_paused;
    chain.far_off = far_off;
    std::vector<FastFields> fields(3);
    fields[1].advance = advance;
    ++runs;

    const auto outcomes = run_chain(chain, { 0, 3 }, fields);
    battle_goes_on(chain); // as after every range
    const bool working = setup.broken_from == Never;
    const bool ended = game.now >= setup.end_at;
    const bool stopped = game.stop_requested();
    if (working && !ended && !stopped) {
        CHECK(std::ranges::count(chain.done, 1) == 3);
        CHECK(std::ranges::count(outcomes, ActionOutcome::NotRun) == 0);
        CHECK(!game.state().paused);
    }
    // The wait for the battle's end.
    while (!game.stop_requested() && game.now < 100'000 && working && game.look_once()) {
    }
    control.leave();

    if (!game.wrong.empty()) {
        std::cerr << game.wrong << '\n';
    }
    CHECK(game.wrong.empty());
    if (working && game.now < setup.end_at) {
        CHECK(game.state().clean());
    }
    if (setup.stop_at != Never && setup.slow_look_at == Never) {
        CHECK(game.now - setup.stop_at <= WorkingLimitMs);
    }
    return 0;
}

static int test_whole_strategy()
{
    Setup setup;
    const int before = runs;
    for (int look_ms : { 50, 300, 1000, 1500 }) {
        setup.look_ms = look_ms;
        for (int variant = 0; variant < 2 * 2 * 4 * 3; ++variant) {
            setup.early = variant % 2;
            setup.lag_ms = variant / 2 % 2 * 300;
            const int fails_paused = variant / 4 % 4 - 1;
            const int advance = variant / 16 == 1;
            const int far_off = variant / 16 == 2 ? 1 : -1;
            for (int64_t at = 0; at <= 24 * look_ms; at += look_ms / 2) {
                std::vector<Setup> cases;
                for (int64_t stop_at : { Never, at + 700, int64_t { 5000 } }) {
                    setup.stop_at = stop_at;
                    for (int misread : { 1, 2, 3, 5 }) {
                        cases.push_back(setup);
                        cases.back().misread_at = at;
                        cases.back().misread = misread;
                    }
                    cases.push_back(setup);
                    cases.back().end_at = at;
                    cases.push_back(setup);
                    cases.back().broken_from = at;
                }
                setup.stop_at = at + 8000;
                cases.push_back(setup);
                cases.back().slow_look_at = at;
                for (const Setup& one : cases) {
                    if (run_strategy(one, fails_paused, advance, far_off)) {
                        std::cerr << "  look " << one.look_ms << " early " << one.early << " lag " << one.lag_ms
                                  << " fails " << fails_paused << " advance " << advance << " far off " << far_off
                                  << " misread " << one.misread << " at " << one.misread_at << " end " << one.end_at
                                  << " broken " << one.broken_from << " slow " << one.slow_look_at << " stop "
                                  << one.stop_at << '\n';
                        return 1;
                    }
                }
            }
        }
    }
    std::cout << runs - before << " whole strategies\n";
    return 0;
}

// Two misread screenshots while paused.
static int test_misread_end()
{
    for (int misread : { 1, 2, 3, 5 }) {
        SimGame game({ .start = {}, .misread_at = 400, .misread = misread });
        PauseControl control(game, Retry);
        ChainGame chain(game, control, 3);
        const auto outcomes = run_chain(chain, { 0, 3 }, std::vector<FastFields>(3));
        CHECK(std::ranges::count(outcomes, ActionOutcome::NotRun) == 0);
        CHECK(std::ranges::count(chain.done, 1) == 3);
        CHECK(game.in_battle() && game.state().clean() && game.wrong.empty());
    }
    return 0;
}

// Three ranges as run_fast_actions() runs them: a chain, an ordinary action with a wait before it, and a chain.
static void run_ranges(ChainGame& chain)
{
    const std::vector<FastFields> fields(3);
    for (size_t index = 0; index < 3; ++index) {
        if (index != 1) {
            run_chain(chain, { index, index + 1 }, fields);
        }
        else if (battle_goes_on(chain)) {
            const auto wait = [&] {
                for (int look = 0; look < 10; ++look) {
                    if (!chain.game.look_once()) {
                        return false;
                    }
                }
                return true;
            };
            if (wait_despite_misreads(chain, wait)) {
                chain.run_normal(index);
            }
        }
        if (!battle_goes_on(chain)) {
            break;
        }
    }
}

// Screenshots stop looking like a battle for a while, at any moment: no action is left out before one that is done.
// If the battle was taken to be over, that was found out only once, and the game is still left running.
static int test_no_gaps()
{
    int given_up = 0;
    int all_done = 0;
    for (int64_t at = 0; at < 4000; at += 25) {
        for (int misread : { 1, 2, 5, 32, 33, 40, 60, 100, 200 }) {
            SimGame game({ .start = {}, .misread_at = at, .misread = misread });
            game.settle();
            PauseControl control(game, Retry);
            ChainGame chain(game, control, 3);
            run_ranges(chain);

            CHECK(std::ranges::is_sorted(chain.done, std::greater {}));
            const auto done = std::ranges::count(chain.done, 1);
            CHECK(control.battle_over() || done == 3);
            all_done += done == 3;
            given_up += control.battle_over();
            CHECK(game.now <= 10'000);

            game.setup.misread = 0;
            control.leave();
            CHECK(game.state().clean() && game.wrong.empty());
        }
    }
    CHECK(given_up > 0 && all_done > 0);
    return 0;
}

// A real end is confirmed once in the action loop and once in the destructor.
static int test_end_confirmed_once()
{
    SimGame game({ .start = {}, .end_at = 400 });
    game.settle();
    PauseControl control(game, Retry);
    ChainGame chain(game, control, 3);
    run_ranges(chain);
    CHECK(control.battle_over() && game.now <= 400 + 2000);
    const int64_t loop_ended = game.now;
    control.leave();
    CHECK(game.now - loop_ended <= 2000 && game.wrong.empty());
    return 0;
}

// The way out began before Stop, and Stop cuts its long look short.
static int test_stop_cuts_a_look()
{
    SimGame game({ .start = { .paused = true }, .stop_at = 8000, .slow_look_at = 0 });
    CHECK(PauseControl(game, Retry).leave() && game.state().clean() && game.wrong.empty());

    // It comes during the last of the 120 tries before Stop.
    SimGame last({ .start = { .paused = true }, .look_ms = 1000, .covered_until = 121'000, .stop_at = 119'500 });
    CHECK(PauseControl(last, Retry).leave() && last.state().clean() && last.wrong.empty());
    return 0;
}

// One tap of a pair was missed, so the game runs, and then nothing can be seen.
static int test_missed_half_of_a_pair()
{
    SimGame game({ .start = { .paused = true } });
    PauseControl control(game, Retry);
    CHECK(control.pause());
    game.change({});
    control.pressed_in_pairs(true);
    game.setup.broken_from = game.now;
    game.setup.stop_at = game.now;
    CHECK(!control.resume() && game.taps == 0 && !game.state().paused);
    return 0;
}

int main()
{
    int failed = 0;
    for (auto test : { test_slow_connection,
                       test_covered_then_blind,
                       test_after_giving_up,
                       test_stop_while_trying,
                       test_no_speed_button,
                       test_clear,
                       test_misread_end,
                       test_no_gaps,
                       test_end_confirmed_once,
                       test_stop_cuts_a_look,
                       test_missed_half_of_a_pair,
                       test_whole_strategy,
                       test_sweep }) {
        failed += test() != 0;
    }
    return failed;
}
