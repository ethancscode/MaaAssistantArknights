#include <string>
#include <vector>

#include "../src/MaaCore/FastBattle/PauseControl.h"
#include "check.h"

using namespace asst::fast;

static constexpr int Retry = 500;
static constexpr int Limit = 3000;

// A game whose picture lags behind. Every look takes 10 ms.
struct FakeScreen : IPauseScreen
{
    int64_t now = 0;
    bool paused = false;
    int lag = 0;         // ms until a change shows
    int missed = 0;      // so many taps have no effect
    int presses = 1;     // how often one tap presses the button
    bool tap_ok = true;  // what tap_pause returns
    bool blind = false;  // no screenshots
    bool hidden = false; // the icon is covered
    int battle_ms = 1'000'000;
    int stop_ms = 1'000'000;
    int lost_ms = 1'000'000;
    int look_ms = 10;
    int taps = 0;

    std::optional<PauseIcon> look() override
    {
        now += look_ms;
        if (blind) {
            return std::nullopt;
        }
        if (hidden) {
            return PauseIcon::Hidden;
        }
        const bool shown = now - m_changed_at >= lag ? paused : m_before;
        return shown ? PauseIcon::Paused : PauseIcon::Running;
    }

    bool tap_pause() override
    {
        ++taps;
        now += 30;
        if (missed > 0) {
            --missed;
            return tap_ok;
        }
        m_before = paused;
        m_changed_at = now;
        paused = paused != (presses % 2 == 1);
        return tap_ok;
    }

    int64_t now_ms() override { return now; }

    bool in_battle() override { return now < battle_ms; }

    bool stop_requested() override { return now >= stop_ms; }

    bool lost_control() override { return now >= lost_ms; }

private:
    bool m_before = false;
    int64_t m_changed_at = -1'000'000;
};

static int test_pause_and_resume()
{
    for (int lag : { 0, 40, 300, 490 }) {
        FakeScreen screen;
        screen.lag = lag;
        PauseControl control(screen, Retry, Limit);
        CHECK(control.pause() && screen.paused && screen.taps == 1);
        CHECK(control.pause() && screen.paused && screen.taps == 1);
        CHECK(control.resume() && !screen.paused && screen.taps == 2);
        CHECK(control.resume() && !screen.paused && screen.taps == 2);
    }
    return 0;
}

static int test_already_there()
{
    FakeScreen paused;
    paused.paused = true;
    CHECK(PauseControl(paused, Retry, Limit).pause() && paused.taps == 0);

    FakeScreen running;
    CHECK(PauseControl(running, Retry, Limit).resume() && running.taps == 0);
    return 0;
}

static int test_missed_tap()
{
    FakeScreen screen;
    screen.missed = 1;
    PauseControl control(screen, Retry, Limit);
    CHECK(control.pause() && screen.paused && screen.taps == 2);
    CHECK(screen.now >= Retry); // not before the retry time

    screen.missed = 1;
    CHECK(control.resume() && !screen.paused && screen.taps == 4);
    return 0;
}

// A write that is repeated after a restart can press twice, which changes nothing.
static int test_doubled_tap()
{
    FakeScreen screen;
    screen.presses = 2;
    PauseControl control(screen, Retry, Limit);
    CHECK(!control.pause());
    CHECK(control.resume() && !screen.paused);

    FakeScreen once;
    once.paused = true;
    once.presses = 2;
    PauseControl other(once, Retry, Retry + 100);
    CHECK(!other.resume() && once.paused);
    once.presses = 1;
    CHECK(other.resume() && !once.paused);
    return 0;
}

// Stop comes right after the pausing tap, while the screen still shows a running game.
static int test_stop_before_the_pause_shows()
{
    FakeScreen screen;
    screen.lag = 200;
    screen.stop_ms = 45;
    PauseControl control(screen, Retry, Limit);
    CHECK(!control.pause());
    CHECK(screen.paused && screen.taps == 1);
    CHECK(control.resume());
    CHECK(!screen.paused && screen.taps == 2);
    return 0;
}

static int test_stop_does_not_keep_the_game_paused()
{
    FakeScreen screen;
    screen.stop_ms = 100;
    PauseControl control(screen, Retry, Limit);
    CHECK(control.pause());
    screen.now = 200;
    CHECK(!control.pause());
    CHECK(control.resume() && !screen.paused);
    return 0;
}

// With adb there are no screenshots after Stop.
static int test_blind_after_stop()
{
    FakeScreen screen;
    PauseControl control(screen, Retry, Limit);
    CHECK(control.pause());
    screen.blind = true;
    CHECK(!control.resume());
    CHECK(!screen.paused && screen.taps == 2);
    CHECK(!control.resume());
    CHECK(!screen.paused && screen.taps == 2);
    return 0;
}

static int test_blind_never_guesses()
{
    FakeScreen unknown;
    unknown.blind = true;
    PauseControl first(unknown, Retry, Limit);
    CHECK(!first.pause() && !first.resume() && unknown.taps == 0);

    // A sequence that may have been cut short leaves the state unknown.
    FakeScreen broken;
    PauseControl second(broken, Retry, Limit);
    CHECK(second.pause());
    second.pressed_in_pairs(false);
    broken.blind = true;
    CHECK(!second.resume() && broken.taps == 1);
    return 0;
}

static int test_a_few_missing_screenshots()
{
    FakeScreen screen;
    PauseControl control(screen, Retry, Limit);
    CHECK(control.pause());

    struct Flicker : FakeScreen
    {
        int looks = 0;

        std::optional<PauseIcon> look() override
        {
            const auto icon = FakeScreen::look();
            return ++looks % 3 == 0 ? icon : std::nullopt;
        }
    } flicker;

    PauseControl other(flicker, Retry, Limit);
    CHECK(other.pause() && flicker.paused && flicker.taps == 1);
    CHECK(other.resume() && !flicker.paused && flicker.taps == 2);
    return 0;
}

static int test_hidden_icon()
{
    FakeScreen screen;
    screen.hidden = true;
    PauseControl control(screen, Retry, Limit);
    CHECK(!control.pause() && !control.resume() && screen.taps == 0);
    CHECK(screen.now >= 2 * Limit && screen.now <= 2 * Limit + 100);
    return 0;
}

static int test_battle_end()
{
    FakeScreen screen;
    screen.battle_ms = 5;
    PauseControl control(screen, Retry, Limit);
    CHECK(!control.pause() && !control.resume() && screen.taps == 0);

    FakeScreen paused;
    paused.paused = true;
    paused.battle_ms = 5;
    CHECK(!PauseControl(paused, Retry, Limit).resume() && paused.taps == 0);
    return 0;
}

// A failed step can leave the game running; pausing it again waits for the screen to settle.
static int test_after_a_step()
{
    FakeScreen screen;
    PauseControl control(screen, Retry, Limit);
    CHECK(control.pause());
    screen.tap_pause();
    screen.tap_pause();
    control.pressed_in_pairs(true);
    CHECK(control.pause() && screen.paused && screen.taps == 3);

    screen.tap_pause();
    control.pressed_in_pairs(true);
    CHECK(control.pause() && screen.paused && screen.taps == 5);

    screen.tap_pause();
    control.pressed_in_pairs(false);
    CHECK(control.resume() && !screen.paused && screen.taps == 6);
    return 0;
}

// Stop comes right after other code paused the game: the lagging screen still shows it running.
static int test_pressed_by_other_code()
{
    FakeScreen screen;
    screen.lag = 200;
    PauseControl control(screen, Retry, Limit);
    CHECK(control.pause() && control.resume());
    screen.tap_pause();
    control.pressed_elsewhere();
    CHECK(control.resume());
    CHECK(!screen.paused && screen.taps == 4);

    // Without a screenshot it does not claim to know, and does not press.
    screen.blind = true;
    control.pressed_elsewhere();
    CHECK(!control.resume() && screen.taps == 4);
    return 0;
}

// A hanging adb: every screenshot fails, and takes as long as pause and resume may take altogether.
static int test_blind_and_slow()
{
    FakeScreen screen;
    PauseControl control(screen, Retry, Limit);
    CHECK(control.pause());
    screen.blind = true;
    screen.look_ms = Limit;
    const int64_t start = screen.now;
    CHECK(!control.resume());
    CHECK(!screen.paused && screen.taps == 2);
    CHECK(screen.now - start <= 2 * Limit);
    CHECK(!control.resume() && screen.taps == 2);
    return 0;
}

static int test_lost_control()
{
    // One tap at once, if the game is known to be paused.
    FakeScreen screen;
    PauseControl control(screen, Retry, Limit);
    CHECK(control.pause());
    screen.blind = true;
    screen.lost_ms = 0;
    CHECK(!control.resume() && !screen.paused && screen.taps == 2);
    const int64_t start = screen.now;
    CHECK(!control.resume() && !control.pause() && screen.taps == 2);
    CHECK(screen.now - start <= 20);

    // Not while the button is covered.
    FakeScreen covered;
    PauseControl other(covered, Retry, Limit);
    CHECK(other.pause());
    covered.hidden = true;
    covered.lost_ms = 0;
    CHECK(!other.resume() && covered.taps == 1);
    covered.blind = true;
    CHECK(!other.resume() && covered.taps == 1);
    return 0;
}

int main()
{
    for (auto test : { test_pause_and_resume,
                       test_already_there,
                       test_missed_tap,
                       test_doubled_tap,
                       test_stop_before_the_pause_shows,
                       test_stop_does_not_keep_the_game_paused,
                       test_blind_after_stop,
                       test_blind_never_guesses,
                       test_a_few_missing_screenshots,
                       test_hidden_icon,
                       test_battle_end,
                       test_after_a_step,
                       test_pressed_by_other_code,
                       test_blind_and_slow,
                       test_lost_control }) {
        if (int r = test()) {
            return r;
        }
    }
}
