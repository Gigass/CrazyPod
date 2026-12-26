/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_ \ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Pure decisions for locked / screen-off power behaviour, kept
 * separate from powermgmt.c so the host tests can exercise them
 * without the power thread.  Nothing here decides the low
 * battery force shutdown or the user sleep timer: those stay in
 * powermgmt.c and are never inhibited by the lock screen.
 ****************************************************************************/
#ifndef POWER_IDLE_POLICY_H
#define POWER_IDLE_POLICY_H

#include <stdbool.h>

/* Battery sampling step for the power thread.
 *
 * The normal step is HZ/2 (2 Hz).  In deep idle -- locked with
 * the backlight off, reported by the UI through
 * powermgmt_set_deep_idle() -- the load is the tick interrupt
 * and a few polling threads, so the battery voltage moves far
 * slower than the 2 Hz sample and the step stretches to 2 s.
 * Every condition that makes the voltage move, or makes a
 * delayed sample matter, keeps the normal step:
 *
 * - charging: charge-complete detection counts steps and the
 *   charger plug/unplug broadcast rides this loop;
 * - audio playing or recording: real load, voltage sag;
 * - a shutdown already in progress: the force-off deadline
 *   is counted in steps;
 * - low battery (same threshold that switches average_step()
 *   to its fast EMA): the shutoff decision must not wait.
 *
 * A charger plugged in during deep idle is therefore reported
 * at most one stretched step (2 s) late; a button press wakes
 * the UI immediately and clears deep idle, so key response is
 * unaffected.
 */
static inline int power_idle_step_ticks(
    bool deep_idle, bool charging, bool audio_active,
    bool shutdown_pending, int percent, int voltage_mv,
    int disksafe_mv, int hz)
{
    int normal = hz / 2 > 0 ? hz / 2 : 1;

    if (!deep_idle || charging || audio_active ||
        shutdown_pending)
        return normal;
    if (percent < 15 || voltage_mv <= disksafe_mv + 150)
        return normal;
    return hz * 2 > normal ? hz * 2 : normal;
}

enum power_idle_auto_poweroff {
    /* Nothing to do this step. */
    POWER_IDLE_POWEROFF_NONE,
    /* Activity or an inhibit: restart the idle countdown. */
    POWER_IDLE_POWEROFF_RESET_TIMER,
    /* Idle for the full timeout: power off. */
    POWER_IDLE_POWEROFF_NOW,
};

/* Idle auto-poweroff decision for one power thread step.
 *
 * While the lock screen is up the user has explicitly put the
 * device away; it must not power itself off just for being
 * unused, so the countdown is held at zero and a full timeout
 * still applies after unlocking.  This only gates the idle
 * timeout: the low battery force shutdown and an explicitly
 * set sleep timer are decided by the caller before/after this
 * and keep working while locked.
 *
 * ticks are kernel ticks; last_event_tick and
 * last_disk_activity_tick are the caller's activity stamps.
 * TIME_AFTER semantics: strictly after the deadline.
 */
static inline enum power_idle_auto_poweroff
power_idle_auto_poweroff_decide(
    bool inhibited, bool playing_or_charging,
    int timeout_minutes, bool usb_inserted, bool audio_idle,
    long tick, long last_event_tick,
    long last_disk_activity_tick, int hz)
{
    long timeout = (long)timeout_minutes * 60 * hz;

    if (inhibited || playing_or_charging)
        return POWER_IDLE_POWEROFF_RESET_TIMER;
    if (!timeout || usb_inserted || !audio_idle)
        return POWER_IDLE_POWEROFF_NONE;
    if (tick - (last_event_tick + timeout) > 0 &&
        tick - (last_disk_activity_tick + timeout) > 0)
        return POWER_IDLE_POWEROFF_NOW;
    return POWER_IDLE_POWEROFF_NONE;
}

#endif /* POWER_IDLE_POLICY_H */
