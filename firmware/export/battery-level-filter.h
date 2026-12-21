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
 * The raw percentage comes from a voltage lookup table, and the charge
 * and discharge tables disagree wildly at the same voltage (on the
 * iPod 6G, 3950 mV reads ~73% discharging but ~30% charging).  The
 * table switches the instant a charger is plugged or unplugged, so
 * the raw percentage jumps by tens of points even though the real
 * state of charge did not change.  Load transients (disk spin-up,
 * CPU boost, backlight) also sag the terminal voltage, which the
 * flat middle of the discharge curve amplifies into several percent.
 *
 * This filter turns the raw percentage into a believable one:
 *  - slew-rate limited to a physically plausible rate (a real
 *    charge or discharge moves about 1% per minute or slower, so
 *    1% per 10 seconds is already generous), so load sag cannot
 *    drag the display down and leave it permanently under-reading
 *    when the voltage recovers;
 *  - monotonic in the expected direction: it does not rise while
 *    discharging or fall while charging, unless the raw value has
 *    disagreed by a wide margin for a sustained period (that means
 *    the estimate really was wrong, e.g. after a long sleep);
 *  - a genuinely low raw reading bypasses the monotonic hold and
 *    slews down fast, so low-battery warnings are never masked.
 *
 * Safety decisions (forced shutdown, disk-safe) must keep using the
 * raw voltage, not this filtered percentage.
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

/* Percentages are tracked in tenths so the slew limit can move the
 * display by less than one point per power-thread step.  The power
 * thread steps about twice a second.  Normal movement is one tenth
 * every two steps (1% per 10 seconds): still several times faster
 * than a real charge/discharge, but slow enough that a ten-second
 * load sag costs at most one displayed point instead of two or
 * three that the monotonic hold would then never give back.
 * The final approach to a reported full charge moves faster so
 * convergence does not take many minutes.  A large disagreement
 * alone does not speed movement up: a load sag looks exactly
 * like one, and speeding up for it is what permanently
 * under-reads after the voltage recovers. */
#define BATTERY_FILTER_SLEW_TENTHS      1
#define BATTERY_FILTER_SLEW_STEPS       2
/* Discharging downward movement is slower still: 1% per minute.
 * The voltage EMA (tau about a minute) keeps the raw value
 * depressed for minutes after a load sag ends, so even 1% per
 * 10 seconds lets the display chase the sag down and the
 * monotonic hold then keeps it there.  A real discharge is
 * slower than 1% per minute, so tracking is unaffected. */
#define BATTERY_FILTER_DOWN_SLEW_STEPS  12
#define BATTERY_FILTER_FULL_SLEW_TENTHS 2
/* Raw at or below this while discharging slews down at the
 * normal rate instead of the slow discharge rate, so a display
 * that is far above a genuinely low battery converges in
 * minutes, not tens of minutes. */
#define BATTERY_FILTER_LOWISH_PERCENT   10
/* Raw at or below this is treated as genuinely low: slew down at
 * 1% per step and ignore the monotonic hold. */
#define BATTERY_FILTER_LOW_PERCENT      5
#define BATTERY_FILTER_LOW_SLEW_TENTHS  10
/* Counter-direction movement is only believed when the raw value
 * disagrees by more than this many tenths for this many
 * consecutive steps (about five minutes, long enough for the
 * voltage filter to settle after plug/unplug)... */
#define BATTERY_FILTER_REVERSE_MARGIN   50
#define BATTERY_FILTER_REVERSE_STEPS    600
/* ...or by a smaller margin for much longer (about fifteen
 * minutes).  Without this tier a 3-5 point table error would
 * freeze the display forever: the raw value would never cross
 * the displayed one, so charging would appear stuck. */
#define BATTERY_FILTER_SMALL_REVERSE_MARGIN 20
#define BATTERY_FILTER_SMALL_REVERSE_STEPS  1800

struct battery_level_filter {
    int tenths;         /* displayed percentage * 10, -1 = unseeded */
    int reverse_steps;  /* counter-direction disagreement credit */
    int slew_phase;     /* steps since the last slew movement */
    int reverse_latched; /* sustained correction in progress */
    int last_charging;  /* -1 unknown, else previous charging flag */
};

static inline void battery_level_filter_init(
    struct battery_level_filter *filter)
{
    filter->tenths = -1;
    filter->reverse_steps = 0;
    filter->slew_phase = 0;
    filter->reverse_latched = 0;
    filter->last_charging = -1;
}

/* The displayed integer never rounds up: 99.9% is not full, and
 * 20.9% is still low.  Full is shown only at a true 100. */
static inline int battery_level_filter_display(
    const struct battery_level_filter *filter)
{
    return filter->tenths < 0 ? -1 : filter->tenths / 10;
}

/* Feed one raw percentage sample (0..100, negative = unknown) and
 * whether the charger is currently supplying power.  Returns the
 * filtered percentage 0..100, or -1 while no valid sample was
 * seen.  The first sample seeds the display as-is: each table is
 * calibrated for the terminal voltage in its own state, so a
 * boot-while-charging raw value is already the right estimate. */
static inline int battery_level_filter_step(
    struct battery_level_filter *filter, int raw_percent, bool charging)
{
    int raw_tenths;
    int delta;
    int slew = BATTERY_FILTER_SLEW_TENTHS;
    int slew_steps = BATTERY_FILTER_SLEW_STEPS;

    if (raw_percent < 0)
        return battery_level_filter_display(filter);
    if (raw_percent > 100)
        raw_percent = 100;
    raw_tenths = raw_percent * 10;

    if (filter->tenths < 0) {
        /* First sample after boot: nothing to smooth against. */
        filter->tenths = raw_tenths;
        filter->reverse_steps = 0;
        filter->slew_phase = 0;
        filter->reverse_latched = 0;
        filter->last_charging = charging ? 1 : 0;
        return raw_percent;
    }

    /* While charging, 100 means the charger reported full (raw
     * 100).  A display seeded or held at 100 from the discharge
     * table is pulled back to 99 so it never shows full with the
     * bolt still on. */
    if (charging && raw_percent < 100 && filter->tenths > 990)
        filter->tenths = 990;

    if (filter->last_charging != (charging ? 1 : 0)) {
        /* Plug/unplug starts a new disagreement; credit earned
         * against the other table must not carry over. */
        filter->reverse_steps = 0;
        filter->reverse_latched = 0;
        filter->last_charging = charging ? 1 : 0;
    }

    delta = raw_tenths - filter->tenths;
    if (delta == 0) {
        filter->reverse_steps = 0;
        filter->reverse_latched = 0;
        filter->slew_phase = 0;
        return battery_level_filter_display(filter);
    }

    if (!charging && raw_percent <= BATTERY_FILTER_LOW_PERCENT &&
        delta < 0) {
        /* Genuinely low: never let smoothing hide it. */
        filter->reverse_steps = 0;
        slew = BATTERY_FILTER_LOW_SLEW_TENTHS;
        slew_steps = 1;
    } else if ((charging && delta < 0) || (!charging && delta > 0)) {
        /* Moving against the expected direction.  This is the
         * charge/discharge table switch or a load transient, not a
         * real change, so hold still unless the raw value insists
         * by a wide margin for a sustained period. */
        int margin = delta > 0 ? delta : -delta;
        int steps_needed;

        if (filter->reverse_latched) {
            /* A sustained correction, once believed, runs until
             * the display is within half a point of the raw
             * value instead of stopping at the margin threshold
             * and leaving a permanent 2-point residue. */
            if (margin <= 5) {
                filter->reverse_latched = 0;
                filter->reverse_steps = 0;
                filter->slew_phase = 0;
                return battery_level_filter_display(filter);
            }
        } else {
            if (margin > BATTERY_FILTER_REVERSE_MARGIN)
                steps_needed = BATTERY_FILTER_REVERSE_STEPS;
            else if (margin >= BATTERY_FILTER_SMALL_REVERSE_MARGIN)
                steps_needed = BATTERY_FILTER_SMALL_REVERSE_STEPS;
            else {
                /* Leaky bucket, not a reset: the raw value is an
                 * integer percent and one ADC LSB is about a
                 * point in the flat part of the curve, so the
                 * margin jitters across the threshold and a hard
                 * reset would never let the credit accumulate. */
                if (filter->reverse_steps > 2)
                    filter->reverse_steps -= 2;
                else
                    filter->reverse_steps = 0;
                filter->slew_phase = 0;
                return battery_level_filter_display(filter);
            }
            if (++filter->reverse_steps < steps_needed) {
                filter->slew_phase = 0;
                return battery_level_filter_display(filter);
            }
            filter->reverse_latched = 1;
        }
    } else {
        filter->reverse_steps = 0;
        filter->reverse_latched = 0;
        if (!charging && delta < 0 &&
            raw_percent > BATTERY_FILTER_LOWISH_PERCENT) {
            slew_steps = BATTERY_FILTER_DOWN_SLEW_STEPS;
        } else if (charging && raw_percent >= 100 && delta > 0) {
            /* The charger reports full: converge promptly instead
             * of sitting below 100 with the bolt already gone. */
            slew = BATTERY_FILTER_FULL_SLEW_TENTHS;
            slew_steps = 1;
        }
    }

    if (++filter->slew_phase < slew_steps)
        return battery_level_filter_display(filter);
    filter->slew_phase = 0;

    if (delta > slew)
        delta = slew;
    else if (delta < -slew)
        delta = -slew;
    filter->tenths += delta;

    if (filter->tenths < 0)
        filter->tenths = 0;
    else if (filter->tenths > 1000)
        filter->tenths = 1000;

    return battery_level_filter_display(filter);
}


#endif /* BATTERY_LEVEL_FILTER_H */
