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
 *  - slew-rate limited, so it can never jump in one step;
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
 * thread steps about twice a second, so one tenth per step is
 * 1% per 5 seconds: far faster than a real battery drains or
 * charges, far slower than a table-switch jump. */
#define BATTERY_FILTER_SLEW_TENTHS      1
/* Raw at or below this is treated as genuinely low: slew down at
 * 1% per step and ignore the monotonic hold. */
#define BATTERY_FILTER_LOW_PERCENT      5
#define BATTERY_FILTER_LOW_SLEW_TENTHS  10
/* Counter-direction movement is only believed when the raw value
 * disagrees by more than this many tenths... */
#define BATTERY_FILTER_REVERSE_MARGIN   50
/* ...for this many consecutive steps (about five minutes, long
 * enough for the voltage filter to settle after plug/unplug). */
#define BATTERY_FILTER_REVERSE_STEPS    600

struct battery_level_filter {
    int tenths;         /* displayed percentage * 10, -1 = unseeded */
    int reverse_steps;  /* consecutive counter-direction disagreements */
};

static inline void battery_level_filter_init(
    struct battery_level_filter *filter)
{
    filter->tenths = -1;
    filter->reverse_steps = 0;
}

/* Feed one raw percentage sample (0..100, negative = unknown) and
 * whether the charger is currently supplying power.  Returns the
 * filtered percentage 0..100, or -1 while no valid sample was seen. */
static inline int battery_level_filter_step(
    struct battery_level_filter *filter, int raw_percent, bool charging)
{
    int raw_tenths;
    int delta;
    int slew = BATTERY_FILTER_SLEW_TENTHS;

    if (raw_percent < 0)
        return filter->tenths < 0 ? -1 : (filter->tenths + 5) / 10;
    if (raw_percent > 100)
        raw_percent = 100;
    raw_tenths = raw_percent * 10;

    if (filter->tenths < 0) {
        /* First sample after boot: nothing to smooth against. */
        filter->tenths = raw_tenths;
        filter->reverse_steps = 0;
        return raw_percent;
    }

    delta = raw_tenths - filter->tenths;

    if (!charging && raw_percent <= BATTERY_FILTER_LOW_PERCENT &&
        delta < 0) {
        /* Genuinely low: never let smoothing hide it. */
        filter->reverse_steps = 0;
        slew = BATTERY_FILTER_LOW_SLEW_TENTHS;
    } else if ((charging && delta < 0) || (!charging && delta > 0)) {
        /* Moving against the expected direction.  This is the
         * charge/discharge table switch or a load transient, not a
         * real change, so hold still unless the raw value insists
         * by a wide margin for a sustained period. */
        if (delta > BATTERY_FILTER_REVERSE_MARGIN ||
            delta < -BATTERY_FILTER_REVERSE_MARGIN) {
            if (++filter->reverse_steps < BATTERY_FILTER_REVERSE_STEPS)
                return (filter->tenths + 5) / 10;
        } else {
            filter->reverse_steps = 0;
            return (filter->tenths + 5) / 10;
        }
    } else {
        filter->reverse_steps = 0;
    }

    if (delta > slew)
        delta = slew;
    else if (delta < -slew)
        delta = -slew;
    filter->tenths += delta;

    if (filter->tenths < 0)
        filter->tenths = 0;
    else if (filter->tenths > 1000)
        filter->tenths = 1000;

    return (filter->tenths + 5) / 10;
}

#endif /* BATTERY_LEVEL_FILTER_H */
