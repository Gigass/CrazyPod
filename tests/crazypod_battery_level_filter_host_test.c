/* Host test for the battery percentage display filter.
 *
 * Reproduces the reported real-device failures at realistic
 * rates (power thread steps twice a second; raw percentages move
 * at fractions of a point per minute, not one point per step):
 * charging froze at one percentage for many minutes, and the
 * device shut down from a displayed 66%.  The charge and
 * discharge tables disagree by tens of points at the same
 * voltage, so plugging in switches the raw value instantly.
 *
 * Expectations that changed with the anchored-target filter:
 * counter-direction correction now starts after 60 seconds of
 * sustained disagreement instead of 5-15 minutes, a plateaued
 * anchor decays instead of freezing forever, a load sag is
 * given back after recovery instead of being kept forever, and
 * the boot seed corrects fast for 180 seconds.  Every scenario
 * asserts numeric bounds and prints the measured values.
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

static double display_points(const struct battery_level_filter *filter)
{
    return filter->milli / 1000.0;
}

static double abs_double(double value)
{
    return value < 0 ? -value : value;
}

/* Feed a constant raw value; returns the displayed level. */
static int feed(struct battery_level_filter *filter, int raw,
                bool charging, int steps)
{
    int level = -1;
    int i;

    for (i = 0; i < steps; i++) {
        level = battery_level_filter_step(filter, raw, charging);
        assert(level >= 0 && level <= 100);
    }
    return level;
}

/* Seed and settle past the 180-second provisional period. */
static int settle(struct battery_level_filter *filter, int raw,
                  bool charging)
{
    battery_level_filter_init(filter);
    return feed(filter, raw, charging, 400);
}

/* The reported freeze: display 66%, plug in, charge table reads
 * 30% and rises at a realistic 0.8 points per minute.  The
 * display must start rising at once, never fall, and never sit
 * on one integer for many minutes. */
static void test_plug_in_charging_never_freezes(void)
{
    struct battery_level_filter filter;
    int level = settle(&filter, 66, false);
    int first_milli_step = -1;
    int first_level_step = -1;
    int last_change_step = 0;
    int max_stall_steps = 0;
    double max_target_err = 0;
    int prev_milli = filter.milli;
    int i;

    assert(level == 66);
    for (i = 0; i < 60 * 120; i++) {
        double raw_f = 30.0 + 0.8 * i / 120.0;
        int raw = (int)raw_f;
        double target = raw + 36.0 * (100 - raw) / 70.0;
        int next = battery_level_filter_step(&filter, raw, true);

        assert(filter.milli >= prev_milli);
        prev_milli = filter.milli;
        if (first_milli_step < 0 && filter.milli > 66000)
            first_milli_step = i;
        if (next != level) {
            if (first_level_step < 0)
                first_level_step = i;
            else if (i - last_change_step > max_stall_steps)
                max_stall_steps = i - last_change_step;
            last_change_step = i;
            level = next;
        }
        if (abs_double(display_points(&filter) - target) >
            max_target_err)
            max_target_err =
                abs_double(display_points(&filter) - target);
    }
    printf("plug66: first rise %.1fs, first point %.2fmin, "
           "max stall %.2fmin, max |disp-target| %.2f, "
           "level after 60min %d\n",
           first_milli_step / 2.0, first_level_step / 120.0,
           max_stall_steps / 120.0, max_target_err, level);
    assert(first_milli_step >= 0 && first_milli_step <= 180);
    /* Worst raw-integer phase: the target crosses 67 only when
     * the raw value reaches 33.  Subsequent points are regular. */
    assert(first_level_step <= 480);
    assert(max_stall_steps <= 360);
    assert(max_target_err <= 1.0);
    assert(level >= 88 && level <= 90);
}

/* Small table disagreement on a plateau: display 66%, charge
 * raw stuck at 62%.  Correction must begin in about 90 seconds,
 * not after the old 15-minute small-margin freeze. */
static void test_small_plateau_corrects(void)
{
    struct battery_level_filter filter;
    int level = settle(&filter, 66, false);
    int first_drop_step = -1;
    int i;

    assert(level == 66);
    for (i = 0; i < 7 * 120; i++) {
        level = battery_level_filter_step(&filter, 62, true);
        if (first_drop_step < 0 && filter.milli < 66000)
            first_drop_step = i;
    }
    printf("plateau66/62: correction starts %.1fs, "
           "level after 7min %d (%.2f)\n",
           first_drop_step / 2.0, level, display_points(&filter));
    assert(first_drop_step >= 0 && first_drop_step <= 240);
    assert(level <= 65);
}

/* Full discharge to empty at normal and heavy rates.  The old
 * fixed 1%/minute slew fell unboundedly behind the heavy rates;
 * the error-proportional rate must keep the lag bounded, and
 * the low bounds must tighten it near empty. */
static void test_discharge_rates_track(void)
{
    static const double rates[3] = { 0.24, 2.0, 3.0 };
    int r;

    for (r = 0; r < 3; r++) {
        struct battery_level_filter filter;
        double max_dev = 0;
        double max_low_dev = 0;
        int prev_milli;
        int level;
        int i;
        int steps = (int)(100.0 / rates[r] * 120);

        battery_level_filter_init(&filter);
        level = feed(&filter, 100, false, 1);
        prev_milli = filter.milli;
        for (i = 0; i <= steps; i++) {
            double raw_f = 100.0 - rates[r] * i / 120.0;
            double dev;

            if (raw_f < 0)
                raw_f = 0;
            level = battery_level_filter_step(
                &filter, (int)raw_f, false);
            assert(filter.milli <= prev_milli);
            prev_milli = filter.milli;
            dev = display_points(&filter) - raw_f;
            if (i >= 5 * 120 && dev > max_dev)
                max_dev = dev;
            if (raw_f <= 20.0 && dev > max_low_dev)
                max_low_dev = dev;
        }
        printf("discharge %.2f/min: max dev %.2f, "
               "dev below raw20 %.2f, final level %d\n",
               rates[r], max_dev, max_low_dev, level);
        assert(max_dev <= 3.0);
        assert(max_low_dev <= 2.6);
        assert(level <= 2);
    }
}

/* Voltage collapse from a displayed 66%: raw falls 6.6 points
 * per minute.  The hard bounds must force the display into
 * single digits before empty, never a two-digit shutdown. */
static void test_collapse_never_two_digit_shutdown(void)
{
    struct battery_level_filter filter;
    double at_raw10 = -1;
    double at_raw5 = -1;
    int level = settle(&filter, 66, false);
    int i;

    assert(level == 66);
    for (i = 0; i <= 10 * 120; i++) {
        double raw_f = 66.0 - 6.6 * i / 120.0;

        if (raw_f < 0)
            raw_f = 0;
        level = battery_level_filter_step(
            &filter, (int)raw_f, false);
        if (at_raw10 < 0 && raw_f <= 10.0)
            at_raw10 = display_points(&filter);
        if (at_raw5 < 0 && raw_f <= 5.0)
            at_raw5 = display_points(&filter);
    }
    printf("collapse 6.6/min: display %.2f at raw10, "
           "%.2f at raw5, final %d\n", at_raw10, at_raw5, level);
    assert(at_raw10 >= 0 && at_raw10 <= 12.0);
    assert(at_raw5 >= 0 && at_raw5 <= 5.6);
    assert(level <= 2);
}

/* Rested-seed over-read: seeded 86%, loaded raw is 56% and
 * falling at 2 points per minute.  The provisional period must
 * close most of the error within minutes.  Also a settled
 * display of 66% with raw already at 16% must fall at once. */
static void test_seed_overestimate_corrects(void)
{
    struct battery_level_filter filter;
    int level;
    int close_step = -1;
    int i;

    battery_level_filter_init(&filter);
    level = feed(&filter, 86, false, 1);
    assert(level == 86);
    for (i = 0; i < 5 * 120; i++) {
        double raw_f = 56.0 - 2.0 * i / 120.0;

        level = battery_level_filter_step(
            &filter, (int)raw_f, false);
        if (close_step < 0 &&
            display_points(&filter) - raw_f <= 3.0)
            close_step = i;
    }
    printf("seed86/raw56: within 3 points after %.1fs, "
           "level %d\n", close_step / 2.0, level);
    assert(close_step >= 0 && close_step <= 5 * 120);

    level = settle(&filter, 66, false);
    level = feed(&filter, 16, false, 120);
    printf("display66/raw16: level after 1min %d, ", level);
    assert(level <= 61);
    level = feed(&filter, 16, false, 7 * 120);
    printf("after 8min %d\n", level);
    assert(level <= 19);
}

/* Anchored charging all the way to full: raw 30% rising
 * 0.8 points per minute to 99, then the charger reports full.
 * Monotonic, bounded stall, reaches a true 100. */
static void test_charging_to_full(void)
{
    struct battery_level_filter filter;
    int level = settle(&filter, 66, false);
    int last_change_step = 0;
    int max_stall_steps = 0;
    int prev_milli = filter.milli;
    int full_steps = 0;
    int i;

    for (i = 0; i < 87 * 120; i++) {
        double raw_f = 30.0 + 0.8 * i / 120.0;
        int raw = (int)raw_f;
        int next;

        if (raw > 99)
            raw = 99;
        next = battery_level_filter_step(&filter, raw, true);
        assert(filter.milli >= prev_milli);
        prev_milli = filter.milli;
        if (next != level) {
            if (level > 66 &&
                i - last_change_step > max_stall_steps)
                max_stall_steps = i - last_change_step;
            last_change_step = i;
            level = next;
        }
        if (raw_f >= 99.0)
            break;
    }
    printf("charge to full: level %d before done, "
           "max stall %.2fmin, ", level, max_stall_steps / 120.0);
    assert(level >= 98 && level <= 99);
    assert(max_stall_steps <= 360);
    while (level < 100 && full_steps < 120) {
        level = battery_level_filter_step(&filter, 100, true);
        full_steps++;
    }
    printf("100 after %.1fs of done\n", full_steps / 2.0);
    assert(level == 100);
    assert(full_steps <= 60);
}

/* Plug/unplug bounce every four minutes, raw jitter across a
 * threshold, and a single-sample plug bounce: none may freeze
 * the display, re-anchor on one sample, or drift far. */
static void test_bounce_and_jitter(void)
{
    struct battery_level_filter filter;
    int level = settle(&filter, 66, false);
    int cycle;
    int i;

    for (cycle = 0; cycle < 3; cycle++) {
        int start_milli = filter.milli;
        int charge_raw0 = level - 36;
        int discharge_raw0;

        for (i = 0; i < 4 * 120; i++) {
            double raw_f = charge_raw0 + 0.8 * i / 120.0;

            level = battery_level_filter_step(
                &filter, (int)raw_f, true);
        }
        printf("bounce cycle %d: charge %.2f -> %.2f, ",
               cycle, start_milli / 1000.0,
               display_points(&filter));
        assert(filter.milli - start_milli >= 200);
        start_milli = filter.milli;
        /* Unplug: surface charge makes the discharge table read
         * far above the display. */
        discharge_raw0 = level + 15;
        for (i = 0; i < 4 * 120; i++) {
            double raw_f = discharge_raw0 + 0.9 -
                           0.24 * i / 120.0;

            level = battery_level_filter_step(
                &filter, (int)raw_f, false);
        }
        printf("discharge -> %.2f\n", display_points(&filter));
        assert(start_milli - filter.milli >= 100);
        assert(level >= 60 && level <= 75);
    }

    level = settle(&filter, 60, false);
    {
        int min_milli = filter.milli;
        int max_milli = filter.milli;

        for (i = 0; i < 10 * 120; i++) {
            int raw = (i / 120) % 2 ? 59 : 61;

            level = battery_level_filter_step(
                &filter, raw, false);
            if (filter.milli < min_milli)
                min_milli = filter.milli;
            if (filter.milli > max_milli)
                max_milli = filter.milli;
        }
        printf("raw jitter 59/61: display %.2f..%.2f\n",
               min_milli / 1000.0, max_milli / 1000.0);
        assert(min_milli >= 57000 && max_milli <= 63000);
        assert(max_milli - min_milli >= 500);
    }

    level = settle(&filter, 66, false);
    for (i = 0; i < 10 * 120; i++) {
        double raw_f = 30.0 + 0.8 * i / 120.0;

        level = battery_level_filter_step(
            &filter, (int)raw_f, true);
    }
    {
        int anchor_offset = filter.anchor_offset;
        int before_milli = filter.milli;

        level = battery_level_filter_step(&filter, 66, false);
        assert(filter.anchor_offset == anchor_offset);
        assert(before_milli - filter.milli <= 100);
        level = feed(&filter, 38, true, 120);
        printf("single-sample bounce: anchor kept, "
               "display %.2f -> %.2f\n",
               before_milli / 1000.0, display_points(&filter));
        assert(filter.milli > before_milli);
    }
}

/* Load sag: raw falls 18 points for ten seconds, then recovers.
 * The display may lose about a point, and must give it back
 * after recovery instead of under-reading forever. */
static void test_load_sag_recovers(void)
{
    struct battery_level_filter filter;
    int level = settle(&filter, 60, false);
    int recover_step = -1;
    int i;

    assert(level == 60);
    level = feed(&filter, 42, false, 20);
    printf("sag: display %.2f after 10s at raw42, ",
           display_points(&filter));
    assert(filter.milli >= 58900);
    for (i = 0; i < 5 * 120; i++) {
        level = battery_level_filter_step(&filter, 60, false);
        if (recover_step < 0 && filter.milli >= 59900)
            recover_step = i;
    }
    printf("back above 59.9 after %.1fs, final %.2f\n",
           recover_step / 2.0, display_points(&filter));
    assert(recover_step >= 0);
    assert(filter.milli >= 59800);
}

/* Coupled simulation: voltage EMA (32 samples, 2 Hz, as now
 * configured for the iPod 6G) feeding the filter.  A 110 mV,
 * ten-second sag at 40% must not strand the display low. */
static void test_ema_sag_recovers(void)
{
    struct battery_level_filter filter;
    int voltage_avg = 3770 * 32;
    int level = settle(&filter, raw_level(3770, false), false);
    int lowest_milli = filter.milli;
    int i;

    assert(level == 40);
    for (i = 0; i < 20; i++) {
        voltage_avg += 3660 - voltage_avg / 32;
        level = battery_level_filter_step(
            &filter, raw_level(voltage_avg / 32, false), false);
        if (filter.milli < lowest_milli)
            lowest_milli = filter.milli;
    }
    for (i = 0; i < 10 * 120; i++) {
        voltage_avg += 3770 - voltage_avg / 32;
        level = battery_level_filter_step(
            &filter, raw_level(voltage_avg / 32, false), false);
        if (filter.milli < lowest_milli)
            lowest_milli = filter.milli;
    }
    printf("ema sag: lowest %.2f, final %.2f\n",
           lowest_milli / 1000.0, display_points(&filter));
    /* A 110 mV sag in the flat part of the curve may dip the
     * display by up to two points through the EMA tail, but no
     * more, and it must climb back. */
    assert(lowest_milli >= 38000);
    assert(filter.milli >= 39500);
}

/* Plugged in but net discharging (weak charger, heavy load):
 * the target falls, and after the 60-second gate the display
 * must follow it down instead of freezing on the anchor. */
static void test_plugged_net_discharge(void)
{
    struct battery_level_filter filter;
    int level = settle(&filter, 66, false);
    double target;
    int i;

    assert(level == 66);

    for (i = 0; i < 100; i++) {
        double raw_f = 30.0 - 0.5 * i / 120.0;

        level = battery_level_filter_step(
            &filter, (int)raw_f, true);
    }
    assert(filter.milli == 66000);
    for (i = 100; i < 20 * 120; i++) {
        double raw_f = 30.0 - 0.5 * i / 120.0;

        level = battery_level_filter_step(
            &filter, (int)raw_f, true);
    }
    target = 20.0 + filter.anchor_offset / 1000.0;
    printf("plugged net discharge: display %.2f after 20min, "
           "target %.2f\n", display_points(&filter), target);
    assert(filter.milli <= 58000);
    assert(abs_double(display_points(&filter) - target) <= 2.0);
}

/* Low bounds apply to the discharge table only: a charge-table
 * raw of 8% under an anchored 66% display must not snap the
 * display to single digits, while a discharge raw of 5% must
 * pull a 30% display down within seconds. */
static void test_low_bounds_discharge_only(void)
{
    struct battery_level_filter filter;
    int level = settle(&filter, 66, false);

    level = feed(&filter, 8, true, 10 * 120);
    printf("charging raw8 anchor66: level %d after 10min\n",
           level);
    assert(level >= 63);

    level = settle(&filter, 30, false);
    level = feed(&filter, 5, false, 10);
    printf("discharge raw5 from 30: level %d after 5s\n", level);
    assert(level <= 5);

    battery_level_filter_init(&filter);
    level = feed(&filter, 20, false, 10);
    level = feed(&filter, 3, false, 20);
    assert(level <= 5);
}

/* Table switch at one voltage with no charging progress: the
 * display holds through the anchor-trust delay, then the offset
 * decay starts correcting it instead of freezing forever. */
static void test_plug_in_plateau_eventually_corrects(void)
{
    struct battery_level_filter filter;
    int level = settle(&filter, raw_level(3950, false), false);

    assert(level == 75);
    assert(raw_level(3950, true) == 30);
    level = feed(&filter, raw_level(3950, true), true, 500);
    printf("plug plateau 75/30: %.2f after 250s\n",
           display_points(&filter));
    assert(level >= 74);
    assert(filter.milli >= 74500);
    level = feed(&filter, raw_level(3950, true), true, 20 * 120);
    printf("plug plateau 75/30: %.2f after 20min more\n",
           display_points(&filter));
    assert(filter.milli < 74000);
}

/* Sustained counter-direction disagreement after the seed
 * period: hold for the 60-second gate, then correct at up to
 * 1.2 points per minute in either direction. */
static void test_sustained_reverse_corrects(void)
{
    struct battery_level_filter filter;
    int level = settle(&filter, 50, false);

    level = feed(&filter, 80, false, 100);
    assert(level == 50);
    level = feed(&filter, 80, false, 1400);
    printf("reverse up 50->80: level %d after 12.5min\n", level);
    assert(level >= 62 && level <= 67);

    level = settle(&filter, 75, true);
    level = feed(&filter, 71, true, 100);
    assert(level == 75);
    level = feed(&filter, 71, true, 500);
    printf("reverse down 75->71: level %d after 5min\n", level);
    assert(level >= 70 && level <= 72);
}

/* Full-charge convergence and the 99 cap while the bolt is on. */
static void test_full_charge_converges(void)
{
    struct battery_level_filter filter;
    int level;
    int steps = 0;

    battery_level_filter_init(&filter);
    level = feed(&filter, 92, true, 10);
    assert(level == 92);
    while (level < 100 && steps < 120) {
        level = battery_level_filter_step(&filter, 100, true);
        steps++;
    }
    printf("full from 92: 100 after %.1fs\n", steps / 2.0);
    assert(level == 100);
    assert(steps <= 60);

    battery_level_filter_init(&filter);
    level = feed(&filter, 100, false, 10);
    assert(level == 100);
    level = feed(&filter, 99, true, 1);
    assert(level == 99);
    level = feed(&filter, 99, true, 100);
    assert(level == 99);
}

/* Slow voltage discharge through the real table at a realistic
 * pace: one millivolt per minute. */
static void test_slow_discharge_tracks_table(void)
{
    struct battery_level_filter filter;
    int level;
    int max_dev = 0;
    int millivolts;
    int i;

    battery_level_filter_init(&filter);
    level = feed(&filter, raw_level(4170, false), false, 1);
    for (millivolts = 4170; millivolts >= 3670; millivolts--) {
        int raw = raw_level(millivolts, false);
        int prev_milli = filter.milli;

        for (i = 0; i < 120; i++) {
            level = battery_level_filter_step(
                &filter, raw, false);
            assert(filter.milli <= prev_milli);
            prev_milli = filter.milli;
        }
        if (level - raw > max_dev)
            max_dev = level - raw;
        assert(level - raw <= 3);
    }
    printf("slow table discharge: max dev %d, final level %d\n",
           max_dev, level);
    assert(level <= 15);
}

/* Rest-window calibration: after an unplug anchor, a quiet
 * discharging voltage (constant EMA millivolts) must calibrate
 * the anchored offset away faster than the percentage-only
 * filter, while a moving voltage must not.  Display starts at
 * 80, unplug raw reads 70 (offset +10); ten quiet minutes at a
 * constant raw 70 should pull the display most of the way to
 * the rested raw value. */
static void test_rest_window_calibration(void)
{
    struct battery_level_filter quiet;
    struct battery_level_filter plain;
    struct battery_level_filter moving;
    int i;

    battery_level_filter_init(&quiet);
    battery_level_filter_init(&plain);
    battery_level_filter_init(&moving);
    for (i = 0; i < 400; i++) {
        battery_level_filter_step_voltage(&quiet, 80, false, 3980);
        battery_level_filter_step(&plain, 80, false);
        battery_level_filter_step_voltage(&moving, 80, false, 3980);
    }
    for (i = 0; i < 10; i++) {
        battery_level_filter_step_voltage(&quiet, 40, true, 4170);
        battery_level_filter_step(&plain, 40, true);
        battery_level_filter_step_voltage(&moving, 40, true, 4170);
    }
    for (i = 0; i < 1200; i++) {
        /* Ten minutes unplugged at raw 70.  Quiet: constant
         * voltage.  Moving: voltage swinging 40 mV, so the
         * relaxation state stays up and no calibration runs. */
        battery_level_filter_step_voltage(&quiet, 70, false, 3920);
        battery_level_filter_step(&plain, 70, false);
        battery_level_filter_step_voltage(&moving, 70, false,
                                          (i / 60) % 2 ? 3960 : 3920);
    }
    printf("rest calibration: quiet %.2f plain %.2f moving %.2f\n",
           display_points(&quiet), display_points(&plain),
           display_points(&moving));
    assert(display_points(&quiet) < display_points(&plain) - 1.0);
    assert(display_points(&quiet) >= 69.5);
    assert(display_points(&moving) >
           display_points(&quiet) + 0.5);
}

/* Deep idle stretches the power thread step from 0.5 s to 2 s.
 * The filter counts nominal 2 Hz steps, so powermgmt replays
 * each held sample for the four nominal steps that elapsed.
 * Same wall-clock scenario as the rest-window test (display 80,
 * unplug raw 70, ten quiet minutes): one step per 2 s wake
 * leaves the +10 anchor almost untouched, the replayed feed
 * calibrates like the normal 2 Hz feed. */
static void test_deep_idle_replay_restores_wall_time(void)
{
    struct battery_level_filter stretched;
    struct battery_level_filter replayed;
    int i;
    int step;

    battery_level_filter_init(&stretched);
    battery_level_filter_init(&replayed);
    for (i = 0; i < 400; i++) {
        battery_level_filter_step_voltage(&stretched, 80, false, 3980);
        battery_level_filter_step_voltage(&replayed, 80, false, 3980);
    }
    for (i = 0; i < 10; i++) {
        battery_level_filter_step_voltage(&stretched, 40, true, 4170);
        battery_level_filter_step_voltage(&replayed, 40, true, 4170);
    }
    /* Ten minutes of 2 s deep-idle wakes. */
    for (i = 0; i < 300; i++) {
        battery_level_filter_step_voltage(&stretched, 70, false, 3920);
        for (step = 0; step < 4; step++)
            battery_level_filter_step_voltage(
                &replayed, 70, false, 3920);
    }
    printf("deep idle replay: stretched %.2f replayed %.2f\n",
           display_points(&stretched), display_points(&replayed));
    assert(display_points(&stretched) > 79.0);
    assert(display_points(&replayed) < 71.5);
    assert(display_points(&replayed) >= 69.5);
}

/* Low-battery announcements re-arm after the percentage recovers
 * (charging back up, then discharging again), with hysteresis so
 * jitter around a threshold does not repeat them. */
static void test_battery_level_event_rearms(void)
{
    int last_sent = 100;

    /* Discharge through every threshold: each announces once. */
    assert(battery_level_event_update(60, &last_sent) == 0);
    assert(battery_level_event_update(50, &last_sent) == 50);
    assert(battery_level_event_update(49, &last_sent) == 0);
    assert(battery_level_event_update(30, &last_sent) == 30);
    assert(battery_level_event_update(15, &last_sent) == 15);
    assert(battery_level_event_update(5, &last_sent) == 5);
    assert(battery_level_event_update(4, &last_sent) == 0);

    /* Jitter a point or two above a threshold does not re-arm. */
    assert(battery_level_event_update(7, &last_sent) == 0);
    assert(battery_level_event_update(5, &last_sent) == 0);

    /* Charge back up: recovery itself announces nothing, and
     * discharging again re-announces every recovered threshold. */
    assert(battery_level_event_update(40, &last_sent) == 0);
    assert(battery_level_event_update(30, &last_sent) == 30);
    assert(battery_level_event_update(15, &last_sent) == 15);
    assert(battery_level_event_update(5, &last_sent) == 5);

    /* Partial recovery re-arms only the thresholds risen over:
     * back to 20, the 30/50 announcements stay spent. */
    assert(battery_level_event_update(20, &last_sent) == 0);
    assert(battery_level_event_update(15, &last_sent) == 15);

    /* Charger-connected suppression (last_sent = 0) lifts as the
     * percentage recovers, so a later drop announces again. */
    last_sent = 0;
    assert(battery_level_event_update(4, &last_sent) == 0);
    assert(battery_level_event_update(66, &last_sent) == 0);
    assert(battery_level_event_update(50, &last_sent) == 50);
    printf("battery level event re-arm: ok\n");
}

int main(void)
{
    test_plug_in_charging_never_freezes();
    test_small_plateau_corrects();
    test_discharge_rates_track();
    test_collapse_never_two_digit_shutdown();
    test_seed_overestimate_corrects();
    test_charging_to_full();
    test_bounce_and_jitter();
    test_load_sag_recovers();
    test_ema_sag_recovers();
    test_plugged_net_discharge();
    test_low_bounds_discharge_only();
    test_plug_in_plateau_eventually_corrects();
    test_sustained_reverse_corrects();
    test_full_charge_converges();
    test_slow_discharge_tracks_table();
    test_rest_window_calibration();
    test_deep_idle_replay_restores_wall_time();
    test_battery_level_event_rearms();
    puts("battery_level_filter=ok");
    return 0;
}
