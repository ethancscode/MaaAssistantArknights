#include "../src/MaaCore/FastBattle/GameClock.h"
#include "check.h"

using asst::fast::GameClock;

static int test_pause_is_not_counted()
{
    GameClock clock;
    CHECK(clock.elapsed_ms(12'345) == 0);

    clock.start(0);
    clock.pause(1000);
    CHECK(clock.elapsed_ms(3000) == 1000);
    clock.resume(5000);
    CHECK(clock.elapsed_ms(6000) == 2000);
    return 0;
}

static int test_repeats_change_nothing()
{
    GameClock clock;
    clock.start(0);
    clock.resume(500);
    CHECK(clock.elapsed_ms(1000) == 1000);
    clock.pause(1000);
    clock.pause(4000);
    CHECK(clock.elapsed_ms(9000) == 1000);
    clock.resume(9000);
    clock.resume(9500);
    CHECK(clock.elapsed_ms(10'000) == 2000);
    return 0;
}

static int test_speed()
{
    GameClock clock;
    clock.start(0);
    clock.set_speed(0.2, 1000);
    CHECK(clock.elapsed_ms(2000) == 1200);
    clock.set_speed(2.0, 2000);
    CHECK(clock.elapsed_ms(2000) == 1200);
    CHECK(clock.elapsed_ms(3000) == 3200);

    // Changed while paused: applies from the resume on.
    clock.pause(3000);
    clock.set_speed(1.0, 4000);
    CHECK(clock.elapsed_ms(5000) == 3200);
    clock.resume(5000);
    CHECK(clock.elapsed_ms(6000) == 4200);
    return 0;
}

static int test_start_resets()
{
    GameClock clock;
    clock.start(0);
    clock.set_speed(2.0, 0);
    clock.pause(1000);
    clock.start(5000);
    CHECK(clock.elapsed_ms(5000) == 0);
    CHECK(clock.elapsed_ms(6000) == 1000);
    return 0;
}

// Short runs at a slow speed must add up without losing the fractions.
static int test_no_drift()
{
    GameClock clock;
    clock.start(0);
    clock.set_speed(0.2, 0);
    for (int now = 0; now < 3000; now += 3) {
        clock.pause(now + 3);
        clock.resume(now + 3);
    }
    CHECK(clock.elapsed_ms(3000) == 600);
    return 0;
}

// The game stood still during a time that was counted.
static int test_take_back()
{
    GameClock clock;
    clock.start(0);
    clock.pause(5000);
    clock.take_back(4000);
    CHECK(clock.elapsed_ms(9000) == 1000);
    clock.resume(9000);
    CHECK(clock.elapsed_ms(9500) == 1500);

    // Counted at the speed it had.
    clock.set_speed(0.2, 9500);
    clock.pause(14'500);
    CHECK(clock.elapsed_ms(14'500) == 2500);
    clock.take_back(5000);
    CHECK(clock.elapsed_ms(14'500) == 1500);

    GameClock not_started;
    not_started.take_back(1000);
    CHECK(not_started.elapsed_ms(5000) == 0);
    return 0;
}

int main()
{
    for (auto test : { test_pause_is_not_counted,
                       test_repeats_change_nothing,
                       test_speed,
                       test_start_resets,
                       test_no_drift,
                       test_take_back }) {
        if (int r = test()) {
            return r;
        }
    }
}
