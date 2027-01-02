/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___ /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Battery percentage display filter.
 *
 * The raw percentage comes from a voltage lookup table, and the
 * charge and discharge tables disagree wildly at the same voltage
 * (on the iPod 6G, 3896 mV reads about 66% discharging but only
 * about 19% charging).  The table switches the instant a charger
 * is plugged or unplugged, so the raw percentage jumps by tens of
 * points even though the real state of charge did not change.
 * Load transients (disk spin-up, CPU boost, backlight) also sag
 * the terminal voltage, which the flat middle of the discharge
 * curve amplifies into several percent.
 *
 * The previous filter held the display monotonic and only let it
 * move against the expected direction after 5-15 minutes of
 * sustained disagreement, then corrected at 6%/minute.  On real
 * hardware that froze the display for many minutes while charging
 * (the charge table reads far below the display, so every step
 * looked like counter-direction movement), and its fixed
 * 1%/minute discharge slew let the error grow without bound
 * under heavy load.  This filter instead tracks a target:
 *
 *  - On a confirmed plug/unplug flip the display is trusted and
 *    the table offset (display - raw) is anchored.  The target
 *    is raw plus the offset scaled by the fraction of the table
 *    still to travel, so the offset converges to zero exactly at
 *    full (charging) or empty (discharging) and the target moves
 *    in the expected direction from the first raw step: charging
 *    never freezes and never dives to meet the charge table.
 *  - If the raw value makes no expected-direction progress, the
 *    anchored offset decays slowly toward zero, so a wrong anchor
 *    (weak charger, net discharge while plugged in, surface
 *    charge after unplug) is corrected instead of trusted
 *    forever.  Real progress pauses the decay, because the
 *    scaling above already converges the offset then.
 *  - The display moves toward the target at an error-proportional
 *    rate, clamp(0.6 + 1.8 * (|err| - 1), 0.6, 6) %/minute, so a
 *    fast real discharge is tracked with a bounded lag of about
 *    two points instead of an ever-growing one, while a small
 *    error (load sag) moves the display only slowly.  Downward
 *    movement is capped at 3%/minute outside the low-battery
 *    bounds: no real discharge is faster, and the voltage EMA
 *    tail would otherwise turn a ten-second load sag into a
 *    several-point dip that then has to climb back.  A sudden
 *    error over five points is capped at 1.5%/minute for its
 *    first 30 seconds for the same reason; a sustained large
 *    error (a genuinely wrong estimate) then gets the full
 *    downward rate, and the low bounds override both caps.
 *  - Movement against the expected direction (target below the
 *    display while charging, above it while discharging) needs
 *    60 seconds of sustained disagreement, then proceeds at up
 *    to 1.2%/minute.  The credit is a leaky bucket: jitter and
 *    single-sample plug bounce neither clear it nor re-anchor.
 *  - Genuinely low discharge readings have hard bounds that no
 *    anchor can override, so the display can never sit at a
 *    two-digit value while the battery collapses.  A low charge
 *    table reading is not low in this sense (it is mostly table
 *    offset), so the bounds apply only while discharging.
 *  - For 180 seconds after the boot seed the correction rate is
 *    much faster in both directions: the seed is a rested or
 *    boot-loaded voltage and can over-read by ten points or more
 *    in the flat part of the curve.
 *
 * Safety decisions (forced shutdown, disk-safe) do not use this
 * filtered percentage; they use the EMA-filtered voltage, which
 * the power thread now samples on every step.
 *
 * Copyright (C) 2026 CrazyPod contributors
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 ****************************************************************************/
#ifndef BATTERY_LEVEL_FILTER_H
#define BATTERY_LEVEL_FILTER_H

#include <stdbool.h>

/* Percentages are tracked in milli-percent (1000 per point) and
 * rates in milli-percent per minute.  The power thread steps
 * about twice a second, so a rate is divided by 120 steps with
 * the remainder kept in a phase accumulator; jitter across the
 * target must not clear the phase or the display would stall. */
#define BATTERY_FILTER_STEPS_PER_MINUTE 120
/* Error-proportional rate: 0.6%/minute at one point of error,
 * plus 1.8%/minute per extra point, capped at 6%/minute.  A
 * real 2-3%/minute discharge then equilibrates 1.8-2.3 points
 * behind the target; a one-point load-sag error creeps. */
#define BATTERY_FILTER_RATE_BASE        600
#define BATTERY_FILTER_RATE_PER_POINT   1800
#define BATTERY_FILTER_RATE_MAX         6000
#define BATTERY_FILTER_DOWN_RATE_MAX    3000
#define BATTERY_FILTER_SAG_RATE         1500
#define BATTERY_FILTER_SAG_STEPS        60
/* Counter-direction movement: 60 seconds of sustained credit,
 * then at most 1.2%/minute.  Credit leaks at two steps per
 * forward step instead of resetting, so threshold jitter cannot
 * starve it and a single opposite sample cannot clear it. */
#define BATTERY_FILTER_REVERSE_STEPS    120
#define BATTERY_FILTER_REVERSE_RATE     1200
/* A plug/unplug flip must persist this many steps (3 seconds)
 * before it re-anchors; one bouncing sample changes nothing.
 * Repeated instability for about eight minutes is accepted as a
 * real flip so the display cannot hold forever. */
#define BATTERY_FILTER_FLIP_STEPS       6
#define BATTERY_FILTER_UNSTABLE_STEPS   480
/* Anchored offset decay when the raw value makes no progress in
 * the expected direction: 0.2 points per minute, starting after
 * a delay that grows with the offset (a large table-switch
 * offset is trusted for up to three minutes, a small one is
 * corrected within about a minute and a half). */
#define BATTERY_FILTER_DECAY_RATE       200
#define BATTERY_FILTER_DECAY_DELAY_MIN  40
#define BATTERY_FILTER_DECAY_DELAY_MAX  360
/* Boot-seed provisional period: 180 seconds of fast bidirectional
 * correction, 4%/minute floor rising to 10%/minute for a large
 * seed error, bypassing the counter-direction gate.  If the error
 * is still over three points when the period ends it extends
 * until the error closes or ten minutes pass, so a very wrong
 * seed is not stranded by the normal downward rate cap. */
#define BATTERY_FILTER_SEED_STEPS       360
#define BATTERY_FILTER_SEED_MAX_STEPS   1200
#define BATTERY_FILTER_SEED_RATE_BASE   4000
#define BATTERY_FILTER_SEED_RATE_MAX    10000
/* Low-battery hard bounds, discharging only.  At raw <= 20 with
 * more than two points of error the rate floor is 6%/minute; at
 * raw <= 10 the display is capped at raw + 2 immediately; at
 * raw <= 5 it converges to the raw value at 2%/second.  A
 * reported full charge converges at 24%/minute. */
#define BATTERY_FILTER_LOWISH_PERCENT   20
#define BATTERY_FILTER_CAP_PERCENT      10
#define BATTERY_FILTER_LOW_PERCENT      5
#define BATTERY_FILTER_LOW_RATE         120000
#define BATTERY_FILTER_FULL_RATE        24000
/* Rest-window calibration (see header comment): voltage history
 * ring at two steps/second, dV over 60 steps (30 seconds).
 * Fast movement is > 15 mV/30 s (0.5 mV/s); quiet is at most
 * 1 mV/30 s on the integer EMA voltage.  Quiet must hold for
 * 240 steps (two minutes) with relaxation below 300 permille
 * before the anchored offset calibrates away at an extra
 * 1.5 points/minute while discharging. */
#define BATTERY_FILTER_VOLT_RING        64
#define BATTERY_FILTER_VOLT_SPAN_STEPS  60
#define BATTERY_FILTER_VOLT_FAST_MV     15
#define BATTERY_FILTER_VOLT_QUIET_MV    1
#define BATTERY_FILTER_QUIET_STEPS      240
#define BATTERY_FILTER_RELAX_LOW        300
#define BATTERY_FILTER_CAL_RATE         1500

struct battery_level_filter {
    int milli;          /* displayed percentage * 1000, -1 unseeded */
    int anchor_offset;  /* display - raw at the flip, milli-percent */
    int anchor_raw;     /* raw percentage at the flip */
    int anchor_active;  /* an offset is anchored */
    int charging;       /* stable charging flag, -1 unknown */
    int pending_steps;  /* consecutive steps of a candidate flip */
    int unstable_age;   /* pending steps since last stable run */
    int stable_steps;   /* consecutive steps matching the stable flag */
    int since_progress; /* steps since expected-direction raw progress */
    int progress_ref;   /* best raw seen since the flip */
    int reverse_credit; /* counter-direction disagreement credit */
    int move_phase;     /* rate accumulator remainder */
    int decay_phase;    /* offset decay accumulator remainder */
    int seed_steps;     /* steps since the boot seed */
    int seed_done;      /* provisional seed correction finished */
    int large_err_steps; /* sustained large downward error credit */
    short volt_ring[BATTERY_FILTER_VOLT_RING]; /* EMA mV history */
    int volt_idx;       /* next ring slot to write */
    int volt_count;     /* samples stored, capped at ring size */
    int relax;          /* relaxation state r, permille 0..1000 */
    int quiet_steps;    /* consecutive quiet-voltage steps */
    int cal_phase;      /* calibration rate accumulator remainder */
};

static inline void battery_level_filter_init(
    struct battery_level_filter *filter)
{
    filter->milli = -1;
    filter->anchor_offset = 0;
    filter->anchor_raw = 0;
    filter->anchor_active = 0;
    filter->charging = -1;
    filter->pending_steps = 0;
    filter->unstable_age = 0;
    filter->stable_steps = 0;
    filter->since_progress = 0;
    filter->progress_ref = 0;
    filter->reverse_credit = 0;
    filter->move_phase = 0;
    filter->decay_phase = 0;
    filter->seed_steps = 0;
    filter->seed_done = 0;
    filter->large_err_steps = 0;
    filter->volt_idx = 0;
    filter->volt_count = 0;
    filter->relax = 0;
    filter->quiet_steps = 0;
    filter->cal_phase = 0;
}

/* The displayed integer never rounds up: 99.9% is not full, and
 * 20.9% is still low.  Full is shown only at a true 100. */
static inline int battery_level_filter_display(
    const struct battery_level_filter *filter)
{
    return filter->milli < 0 ? -1 : filter->milli / 1000;
}

static inline int battery_filter_clamp(int value, int low, int high)
{
    if (value < low)
        return low;
    if (value > high)
        return high;
    return value;
}

/* The target the display tracks.  With an anchored offset the
 * offset is scaled by the fraction of the table still to travel:
 * charging, offset * (100 - raw) / (100 - anchor_raw), which is
 * the full offset at the flip and zero at raw 100; discharging,
 * offset * raw / anchor_raw, zero at raw 0.  The scale is clamped
 * to at most one so raw moving the wrong way past the anchor
 * (net discharge while plugged in) tracks in parallel instead of
 * extrapolating the offset.  Without an anchor (since boot) the
 * target is the raw value itself. */
static inline int battery_filter_target(
    const struct battery_level_filter *filter, int raw_percent,
    bool charging)
{
    int target = raw_percent * 1000;

    if (filter->anchor_active && filter->anchor_offset != 0) {
        if (filter->charging) {
            int span = 100 - filter->anchor_raw;
            int left = 100 - raw_percent;

            if (span > 0) {
                if (left > span)
                    left = span;
                target += filter->anchor_offset * left / span;
            }
        } else if (filter->anchor_raw > 0) {
            int left = raw_percent;

            if (left > filter->anchor_raw)
                left = filter->anchor_raw;
            target += filter->anchor_offset * left /
                      filter->anchor_raw;
        } else {
            target += filter->anchor_offset;
        }
    }

    target = battery_filter_clamp(target, 0, 100000);
    if (charging && raw_percent < 100 && target > 99000)
        target = 99000;
    if (!charging && raw_percent <= BATTERY_FILTER_CAP_PERCENT &&
        target > raw_percent * 1000 + 2000)
        target = raw_percent * 1000 + 2000;
    if (!charging && raw_percent <= BATTERY_FILTER_LOW_PERCENT &&
        target > raw_percent * 1000)
        target = raw_percent * 1000;
    return target;
}

/* Feed one raw percentage sample (0..100, negative = unknown) and
 * whether the charger is currently supplying power.  Returns the
 * filtered percentage 0..100, or -1 while no valid sample was
 * seen.  The first sample seeds the display as-is: each table is
 * calibrated for the terminal voltage in its own state, so a
 * boot-while-charging raw value is already the right estimate,
 * and the provisional period corrects a rested over-read. */
static inline int battery_level_filter_step_voltage(
    struct battery_level_filter *filter, int raw_percent, bool charging,
    int millivolts)
{
    int raw_milli;
    int target;
    int err;
    int abs_err;
    int rate;
    int move;
    bool opposite;
    bool provisional;

    if (raw_percent < 0)
        return battery_level_filter_display(filter);
    if (raw_percent > 100)
        raw_percent = 100;
    raw_milli = raw_percent * 1000;

    if (filter->milli < 0) {
        /* First sample after boot: nothing to smooth against. */
        filter->milli = raw_milli;
        filter->charging = charging ? 1 : 0;
        filter->seed_steps = 0;
        return raw_percent;
    }
    if (filter->seed_steps < 100000)
        filter->seed_steps++;
    provisional = !filter->seed_done;

    /* Relaxation state and quiet-voltage window from the EMA
     * voltage.  Without a voltage input both stay inert and the
     * filter behaves exactly as the anchored target alone. */
    if (millivolts > 0) {
        int delta = 0;
        bool have_delta = false;

        if (filter->volt_count >= BATTERY_FILTER_VOLT_SPAN_STEPS) {
            int old_idx = filter->volt_idx -
                          BATTERY_FILTER_VOLT_SPAN_STEPS;

            if (old_idx < 0)
                old_idx += BATTERY_FILTER_VOLT_RING;
            delta = millivolts - filter->volt_ring[old_idx];
            have_delta = true;
        }
        filter->volt_ring[filter->volt_idx] = (short)millivolts;
        filter->volt_idx = (filter->volt_idx + 1) %
                           BATTERY_FILTER_VOLT_RING;
        if (filter->volt_count < BATTERY_FILTER_VOLT_RING)
            filter->volt_count++;

        if (have_delta && (delta > BATTERY_FILTER_VOLT_FAST_MV ||
                           delta < -BATTERY_FILTER_VOLT_FAST_MV)) {
            filter->relax += (1000 - filter->relax) / 10;
            filter->quiet_steps = 0;
        } else {
            filter->relax = filter->relax * 359 / 360;
            if (have_delta && delta <= BATTERY_FILTER_VOLT_QUIET_MV &&
                delta >= -BATTERY_FILTER_VOLT_QUIET_MV) {
                if (filter->quiet_steps < 100000)
                    filter->quiet_steps++;
            } else if (have_delta) {
                filter->quiet_steps = 0;
            }
        }
    }

    /* Hard caps use the actual plug state, not the debounced one,
     * so plugging into a low battery cannot snap the display to
     * the charge table's low reading, and unplugging at a low
     * reading is capped at once.  While charging, 100 means the
     * charger reported full; a display held at 100 from the
     * discharge table is pulled back to 99 so it never shows
     * full with the bolt still on. */
    if (charging && raw_percent < 100 && filter->milli > 99000)
        filter->milli = 99000;
    if (!charging && raw_percent <= BATTERY_FILTER_CAP_PERCENT &&
        filter->milli > raw_milli + 2000)
        filter->milli = raw_milli + 2000;

    if ((charging ? 1 : 0) != filter->charging) {
        /* Candidate flip: hold the display (the raw table has
         * already switched, so its value is not comparable yet)
         * until the new state persists.  A single bouncing
         * sample therefore neither re-anchors nor clears the
         * reverse credit. */
        filter->pending_steps++;
        filter->unstable_age++;
        filter->stable_steps = 0;
        if (filter->pending_steps < BATTERY_FILTER_FLIP_STEPS &&
            filter->unstable_age < BATTERY_FILTER_UNSTABLE_STEPS)
            return battery_level_filter_display(filter);

        /* Confirmed flip: trust the display, anchor the table
         * offset.  The target equals the display at this raw
         * value and moves with the raw value from here. */
        filter->charging = charging ? 1 : 0;
        filter->anchor_active = 1;
        filter->anchor_raw = raw_percent;
        filter->anchor_offset = filter->milli - raw_milli;
        filter->progress_ref = raw_percent;
        filter->since_progress = 0;
        filter->pending_steps = 0;
        filter->unstable_age = 0;
    } else {
        filter->pending_steps = 0;
        if (filter->stable_steps < 100000)
            filter->stable_steps++;
        if (filter->stable_steps >= 20)
            filter->unstable_age = 0;
    }

    if (filter->anchor_active) {
        int delay;
        int offset_abs = filter->anchor_offset;

        /* Expected-direction raw progress pauses offset decay:
         * the target scaling already converges the offset while
         * the battery really charges or discharges, and decaying
         * as well would cancel the target's movement and freeze
         * the display again.  The reference only moves with
         * progress, so jitter around one raw value cannot keep
         * resetting the delay. */
        if (filter->charging && raw_percent > filter->progress_ref) {
            filter->progress_ref = raw_percent;
            filter->since_progress = 0;
        } else if (!filter->charging &&
                   raw_percent < filter->progress_ref) {
            filter->progress_ref = raw_percent;
            filter->since_progress = 0;
        } else if (filter->since_progress < 100000) {
            filter->since_progress++;
        }

        if (offset_abs < 0)
            offset_abs = -offset_abs;
        delay = battery_filter_clamp(offset_abs / 40,
                                     BATTERY_FILTER_DECAY_DELAY_MIN,
                                     BATTERY_FILTER_DECAY_DELAY_MAX);
        if (filter->anchor_offset != 0 &&
            filter->since_progress > delay) {
            int decay;

            filter->decay_phase += BATTERY_FILTER_DECAY_RATE;
            decay = filter->decay_phase /
                    BATTERY_FILTER_STEPS_PER_MINUTE;
            filter->decay_phase %= BATTERY_FILTER_STEPS_PER_MINUTE;
            if (decay > offset_abs)
                decay = offset_abs;
            if (filter->anchor_offset > 0)
                filter->anchor_offset -= decay;
            else
                filter->anchor_offset += decay;
        }
    }

    /* Rest-window calibration: quiet discharging voltage is
     * OCV-like, so shrink the anchored offset faster.  Charging
     * is excluded: its terminal voltage is inflated by the
     * charge current and never reads as OCV. */
    if (!charging && filter->charging == 0 && filter->anchor_active &&
        filter->anchor_offset != 0 &&
        filter->quiet_steps > BATTERY_FILTER_QUIET_STEPS &&
        filter->relax < BATTERY_FILTER_RELAX_LOW) {
        int offset_abs = filter->anchor_offset;
        int decay;

        if (offset_abs < 0)
            offset_abs = -offset_abs;
        filter->cal_phase += BATTERY_FILTER_CAL_RATE;
        decay = filter->cal_phase / BATTERY_FILTER_STEPS_PER_MINUTE;
        filter->cal_phase %= BATTERY_FILTER_STEPS_PER_MINUTE;
        if (decay > offset_abs)
            decay = offset_abs;
        if (filter->anchor_offset > 0)
            filter->anchor_offset -= decay;
        else
            filter->anchor_offset += decay;
    }

    target = battery_filter_target(filter, raw_percent, charging);
    err = target - filter->milli;
    abs_err = err > 0 ? err : -err;
    if (provisional &&
        filter->seed_steps > BATTERY_FILTER_SEED_STEPS &&
        (abs_err <= 3000 ||
         filter->seed_steps > BATTERY_FILTER_SEED_MAX_STEPS)) {
        filter->seed_done = 1;
        provisional = false;
    }
    if (err == 0) {
        if (filter->reverse_credit > 0)
            filter->reverse_credit--;
        return battery_level_filter_display(filter);
    }
    opposite = (filter->charging && err < 0) ||
               (!filter->charging && err > 0);

    if (opposite) {
        if (filter->reverse_credit < BATTERY_FILTER_REVERSE_STEPS)
            filter->reverse_credit++;
    } else if (filter->reverse_credit > 1) {
        filter->reverse_credit -= 2;
    } else {
        filter->reverse_credit = 0;
    }
    if (opposite && !provisional &&
        filter->reverse_credit < BATTERY_FILTER_REVERSE_STEPS)
        return battery_level_filter_display(filter);

    if (err < -5000) {
        if (filter->large_err_steps < 120)
            filter->large_err_steps++;
    } else if (filter->large_err_steps > 1) {
        filter->large_err_steps -= 2;
    } else {
        filter->large_err_steps = 0;
    }

    rate = BATTERY_FILTER_RATE_BASE +
           (BATTERY_FILTER_RATE_PER_POINT / 100) *
           (abs_err - 1000) / 10;
    rate = battery_filter_clamp(rate, BATTERY_FILTER_RATE_BASE,
                                BATTERY_FILTER_RATE_MAX);
    if (provisional) {
        int seed_rate = BATTERY_FILTER_SEED_RATE_BASE +
                        6 * (abs_err - 2000) / 10;

        seed_rate = battery_filter_clamp(
            seed_rate, BATTERY_FILTER_SEED_RATE_BASE,
            BATTERY_FILTER_SEED_RATE_MAX);
        if (seed_rate > rate)
            rate = seed_rate;
    }
    if (opposite && !provisional &&
        rate > BATTERY_FILTER_REVERSE_RATE)
        rate = BATTERY_FILTER_REVERSE_RATE;
    if (err < 0 && !provisional &&
        rate > BATTERY_FILTER_DOWN_RATE_MAX)
        rate = BATTERY_FILTER_DOWN_RATE_MAX;
    if (err < -5000 && !provisional &&
        filter->large_err_steps < BATTERY_FILTER_SAG_STEPS &&
        rate > BATTERY_FILTER_SAG_RATE)
        rate = BATTERY_FILTER_SAG_RATE;
    if (!charging && raw_percent <= BATTERY_FILTER_LOWISH_PERCENT &&
        err < -2000 && rate < BATTERY_FILTER_RATE_MAX)
        rate = BATTERY_FILTER_RATE_MAX;
    if (!charging && raw_percent <= BATTERY_FILTER_LOW_PERCENT &&
        err < 0)
        rate = BATTERY_FILTER_LOW_RATE;
    if (charging && raw_percent >= 100 && err > 0 &&
        rate < BATTERY_FILTER_FULL_RATE)
        rate = BATTERY_FILTER_FULL_RATE;

    filter->move_phase += rate;
    move = filter->move_phase / BATTERY_FILTER_STEPS_PER_MINUTE;
    filter->move_phase %= BATTERY_FILTER_STEPS_PER_MINUTE;
    if (move > abs_err)
        move = abs_err;
    filter->milli += err > 0 ? move : -move;
    filter->milli = battery_filter_clamp(filter->milli, 0, 100000);

    return battery_level_filter_display(filter);
}

/* Percentage-only entry point: no voltage, so no relaxation or
 * rest-window calibration. */
static inline int battery_level_filter_step(
    struct battery_level_filter *filter, int raw_percent, bool charging)
{
    return battery_level_filter_step_voltage(filter, raw_percent,
                                             charging, -1);
}

/* Low-battery announcement thresholds (SYS_BATTERY_UPDATE).
 *
 * *last_sent is the lowest threshold already announced, or 100
 * when every threshold is armed, or 0 while a charger connection
 * suppresses announcements.  Returns the threshold to announce
 * now, or 0 for none, and updates *last_sent.
 *
 * A threshold re-arms once the percentage rises at least
 * BATTERY_LEVEL_EVENT_HYSTERESIS points above it, so charging
 * (or a rest-window correction) back up and discharging again
 * announces again, while jitter of a point or two around a
 * threshold does not repeat the announcement.  Re-arming raises
 * *last_sent only to the next threshold above the recovered
 * percentage, so thresholds the percentage never rose back over
 * stay disarmed and the recovery itself announces nothing. */
#define BATTERY_LEVEL_EVENT_HYSTERESIS 3

static inline int battery_level_event_update(int percent,
                                             int *last_sent)
{
    static const int levels[] = { 5, 15, 30, 50, 0 };
    const int *level = levels;
    int rearmed = 100;

    while (*level) {
        if (percent < *level + BATTERY_LEVEL_EVENT_HYSTERESIS) {
            rearmed = *level;
            break;
        }
        level++;
    }
    if (rearmed > *last_sent)
        *last_sent = rearmed;

    for (level = levels; *level; level++) {
        if (percent <= *level && *last_sent > *level) {
            *last_sent = *level;
            return *level;
        }
    }
    return 0;
}

#endif /* BATTERY_LEVEL_FILTER_H */
