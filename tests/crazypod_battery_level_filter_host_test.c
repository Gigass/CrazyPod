/* Host test for the battery percentage display filter.
 *
 * Reproduces the reported jumps with the real iPod 6G voltage
 * tables: plugging the charger in switches from the discharge to
 * the charge table, so the same voltage suddenly reads tens of
 * percent lower (and the reverse on unplug).  Load transients sag
 * the voltage and the raw percentage with it.  The filtered
 * percentage must never jump, never move against the expected
 * direction, and never mask a genuinely low battery.
 */
#include <assert.h>
#include <stdio.h>

#include "battery-level-filter.h"

/* firmware/target/arm/s5l8702/ipod6g/powermgmt-6g.c */
static const short percent_to_volt_discharge[11] = {
    3500, 3670, 3720, 3750, 3770, 3800, 3860, 3920, 3980, 4070, 4170
};
static const short percent_to_volt_charge[11] = {
    3700, 3820, 3900, 3950, 3990, 4030, 4070, 4120, 4170, 4190, 4200
};

/* Same interpolation as voltage_to_percent() in firmware/powermgmt.c */
static int voltage_to_percent(int voltage, const short *table)
{
    int i = 0;

    if (voltage <= table[0])
        return 0;
    if (voltage >= table[10])
        return 100;
    while (i < 10 && table[i + 1] < voltage)
        i++;
    return i * 10 + (voltage - table[i]) * 10 / (table[i + 1] - table[i]);
}

static int raw_level(int millivolts, bool charging)
{
    return voltage_to_percent(millivolts, charging
        ? percent_to_volt_charge : percent_to_volt_discharge);
}

/* Feed one sample, asserting the display never jumps by more than
 * one point in a single step. */
static int step(struct battery_level_filter *filter, int raw,
                bool charging, int previous)
{
    int level = battery_level_filter_step(filter, raw, charging);

    assert(level >= 0 && level <= 100);
    if (previous >= 0) {
        assert(level - previous <= 1);
        assert(previous - level <= 1);
    }
    return level;
}

static void test_plug_in_does_not_drop(void)
{
    struct battery_level_filter filter;
    int level = -1;
    int i;

    battery_level_filter_init(&filter);
    /* Settled at 3950 mV discharging: raw reads 75%. */
    for (i = 0; i < 10; i++)
        level = step(&filter, raw_level(3950, false), false, level);
    assert(level == 75);

    /* Charger plugged in: same voltage now reads 30% on the charge
     * table.  The display must not plunge. */
    assert(raw_level(3950, true) == 30);
    for (i = 0; i < 500; i++) {
        int next = step(&filter, raw_level(3950, true), true, level);
        assert(next >= level);
        level = next;
    }
    assert(level == 75);
}

static void test_charging_rises_smoothly(void)
{
    struct battery_level_filter filter;
    int level = -1;
    int millivolts;
    int i;

    battery_level_filter_init(&filter);
    for (i = 0; i < 10; i++)
        level = step(&filter, raw_level(3950, false), false, level);

    /* Voltage climbs to full over about ten minutes of steps;
     * the display only ever rises, one point at a time. */
    for (millivolts = 3950; millivolts <= 4200; millivolts++) {
        int next = step(&filter, raw_level(millivolts, true),
                        true, level);
        assert(next >= level);
        level = next;
    }
    for (i = 0; i < 600; i++)
        level = step(&filter, 100, true, level);
    assert(level == 100);

    /* Unplug at full: discharge table reads 100% at 4170 mV and
     * less as the surface charge bleeds off; no sudden drop. */
    for (millivolts = 4170; millivolts >= 4070; millivolts--) {
        int next = step(&filter, raw_level(millivolts, false),
                        false, level);
        assert(next <= level);
        level = next;
    }
    assert(level >= 90);
}

static void test_load_sag_does_not_bounce(void)
{
    struct battery_level_filter filter;
    int level = -1;
    int i;

    battery_level_filter_init(&filter);
    for (i = 0; i < 10; i++)
        level = step(&filter, raw_level(3860, false), false, level);
    assert(level == 60);

    /* Disk spin-up sags the voltage 110 mV for ten seconds: raw
     * falls to about 42%.  Display may drift down slightly but
     * must not plunge, and must not bounce back up afterwards. */
    for (i = 0; i < 20; i++) {
        int next = step(&filter, raw_level(3750, false), false, level);
        assert(next <= level);
        level = next;
    }
    assert(level >= 57);
    for (i = 0; i < 200; i++) {
        int next = step(&filter, raw_level(3860, false), false, level);
        assert(next <= level);
        level = next;
    }
    assert(level >= 57 && level <= 60);
}

static void test_slow_discharge_tracks(void)
{
    struct battery_level_filter filter;
    int level = -1;
    int millivolts;
    int i;

    battery_level_filter_init(&filter);
    /* 4170 mV down to 3670 mV, five steps per millivolt: the
     * display falls monotonically and stays close to the raw
     * estimate. */
    for (millivolts = 4170; millivolts >= 3670; millivolts--) {
        int raw = raw_level(millivolts, false);
        for (i = 0; i < 5; i++) {
            int next = step(&filter, raw, false, level);
            if (level >= 0)
                assert(next <= level);
            level = next;
        }
        assert(level - raw <= 5);
    }
    assert(level <= 15);
}

static void test_low_battery_not_masked(void)
{
    struct battery_level_filter filter;
    int level = -1;
    int i;

    battery_level_filter_init(&filter);
    for (i = 0; i < 10; i++)
        level = step(&filter, 20, false, level);
    assert(level == 20);

    /* Raw collapses to 3%: the display must reach the low range
     * within seconds, not slew down at the normal rate. */
    for (i = 0; i < 20; i++)
        level = battery_level_filter_step(&filter, 3, false);
    assert(level <= 5);
}

static void test_sustained_reverse_eventually_corrects(void)
{
    struct battery_level_filter filter;
    int level = -1;
    int i;

    battery_level_filter_init(&filter);
    for (i = 0; i < 10; i++)
        level = step(&filter, 50, false, level);
    assert(level == 50);

    /* Raw insists on 80% while discharging (estimate really was
     * wrong, e.g. after a long sleep): hold at first, then correct
     * upward slowly, never jumping. */
    for (i = 0; i < 100; i++)
        level = step(&filter, 80, false, level);
    assert(level == 50);
    for (i = 0; i < 1500; i++)
        level = step(&filter, 80, false, level);
    assert(level >= 75);
}

int main(void)
{
    test_plug_in_does_not_drop();
    test_charging_rises_smoothly();
    test_load_sag_does_not_bounce();
    test_slow_discharge_tracks();
    test_low_battery_not_masked();
    test_sustained_reverse_eventually_corrects();
    puts("battery_level_filter=ok");
    return 0;
}
