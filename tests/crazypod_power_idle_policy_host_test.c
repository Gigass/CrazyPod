#include <assert.h>

#include "power-idle-policy.h"

#define HZ_TEST 100
#define NORMAL_STEP (HZ_TEST / 2)
#define DEEP_STEP (HZ_TEST * 2)
#define DISKSAFE_MV 3500

static int step(bool deep_idle, bool charging, bool audio,
                bool shutdown, int percent, int voltage_mv)
{
    return power_idle_step_ticks(
        deep_idle, charging, audio, shutdown,
        percent, voltage_mv, DISKSAFE_MV, HZ_TEST);
}

static enum power_idle_auto_poweroff decide(
    bool inhibited, bool playing_or_charging,
    int timeout_minutes, bool usb, bool audio_idle,
    long tick, long last_event, long last_disk)
{
    return power_idle_auto_poweroff_decide(
        inhibited, playing_or_charging, timeout_minutes,
        usb, audio_idle, tick, last_event, last_disk,
        HZ_TEST);
}

int main(void)
{
    long timeout_ticks = 10L * 60 * HZ_TEST;

    /* Battery sampling: only quiet deep idle stretches. */
    assert(step(false, false, false, false, 80, 3900) ==
           NORMAL_STEP);
    assert(step(true, false, false, false, 80, 3900) ==
           DEEP_STEP);
    assert(step(true, true, false, false, 80, 3900) ==
           NORMAL_STEP);
    assert(step(true, false, true, false, 80, 3900) ==
           NORMAL_STEP);
    assert(step(true, false, false, true, 80, 3900) ==
           NORMAL_STEP);
    /* Low battery keeps the fast step, by percent and by
     * voltage, including the exact threshold. */
    assert(step(true, false, false, false, 14, 3900) ==
           NORMAL_STEP);
    assert(step(true, false, false, false, 15, 3900) ==
           DEEP_STEP);
    assert(step(true, false, false, false, 80,
                DISKSAFE_MV + 150) == NORMAL_STEP);
    assert(step(true, false, false, false, 80,
                DISKSAFE_MV + 151) == DEEP_STEP);
    /* No voltage reading reads as low battery. */
    assert(step(true, false, false, false, 80, 0) ==
           NORMAL_STEP);

    /* Idle auto-poweroff: locked holds the countdown. */
    assert(decide(true, false, 10, false, true,
                  timeout_ticks + 1, 0, 0) ==
           POWER_IDLE_POWEROFF_RESET_TIMER);
    assert(decide(false, true, 10, false, true,
                  timeout_ticks + 1, 0, 0) ==
           POWER_IDLE_POWEROFF_RESET_TIMER);
    /* Unlocked and idle past the timeout powers off, but
     * only once both activity stamps are past it. */
    assert(decide(false, false, 10, false, true,
                  timeout_ticks + 1, 0, 0) ==
           POWER_IDLE_POWEROFF_NOW);
    assert(decide(false, false, 10, false, true,
                  timeout_ticks, 0, 0) ==
           POWER_IDLE_POWEROFF_NONE);
    assert(decide(false, false, 10, false, true,
                  timeout_ticks + 1, 0, timeout_ticks) ==
           POWER_IDLE_POWEROFF_NONE);
    /* Timeout disabled, USB, or audio busy never power off
     * through the idle path. */
    assert(decide(false, false, 0, false, true,
                  timeout_ticks + 1, 0, 0) ==
           POWER_IDLE_POWEROFF_NONE);
    assert(decide(false, false, 10, true, true,
                  timeout_ticks + 1, 0, 0) ==
           POWER_IDLE_POWEROFF_NONE);
    assert(decide(false, false, 10, false, false,
                  timeout_ticks + 1, 0, 0) ==
           POWER_IDLE_POWEROFF_NONE);
    return 0;
}
