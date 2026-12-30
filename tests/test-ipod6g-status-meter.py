#!/usr/bin/env python3
"""Exercise the iPod 6G status meter with synthetic 2 Hz power traces."""
from pathlib import Path
import re
import subprocess
import tempfile

firmware = Path(__file__).resolve().parents[1] / "firmware"
power = (firmware / "powermgmt.c").read_text(encoding="utf-8")
target = (firmware / "target/arm/s5l8702/ipod6g/powermgmt-6g.c").read_text(
    encoding="utf-8")


def extract(source, pattern):
    match = re.search(pattern, source, re.M | re.S)
    if not match:
        raise ValueError(f"Missing production code matching {pattern}")
    return match.group() + "\n"


harness = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#define CP36_STATUS_METER
#define CONFIG_BATTERY_MEASURE 1
#define VOLTAGE_MEASURE 1
#define CURRENT_MEASURE 2
#define HAVE_DISK_STORAGE
#define CONFIG_CHARGING 2
#define CHARGING_MONITOR 2
#define BATT_AVE_SAMPLES 128
#define POWER_THREAD_STEP_TICKS 50
#define CHARGER 3
static int mv, source, busy, samples, updates, charger_input_state;
static int voltage_now, voltage_avg, shutdown_timeout, percent_now = 50;
static bool charger_inserted(void) { return source != 0; }
static bool charging_state(void) { return source == 1; }
static bool charge_complete(void) { return source == 3; }
static bool storage_disk_is_active(void) { return busy; }
static bool usb_inserted(void) { return false; }
static int _battery_voltage(void) { ++samples; return mv; }
static void battery_status_update(void) { ++updates; }
static void power_off(void) { assert(false); }
static bool query_force_shutdown(void) { return false; }
static void sys_poweroff(void) { assert(false); }
'''
for name in ("battery_level_disksafe", "percent_to_volt_discharge",
             "percent_to_volt_charge"):
    harness += extract(target, rf"^unsigned short {name}\b[^;]+;")
harness += extract(power, r"^static int voltage_to_percent\(.*?^\}")
harness += extract(power, r"^static volatile int cp36_shown\b.*?"
                          r"^static void cp36_meter_sample\(.*?^\}")
for name in ("average_init", "average_step", "power_thread_step"):
    harness += extract(power, rf"^static (?:inline )?void {name}" + r"\(.*?^\}")
harness += r'''
int main(void)
{
    int n = 0;
    while (scanf("%d%d%d", &mv, &source, &busy) == 3) {
        int old_mv = voltage_now, old_avg = voltage_avg, old_updates = updates;
        charger_input_state = charger_inserted() ? CHARGER : 0;
        if (!n)
            average_init();
        else
            power_thread_step();
        if (n && busy && !source) {
            assert(voltage_now == old_mv && voltage_avg == old_avg);
            assert(updates == old_updates && percent_now == 50);
        }
        ++n;
        assert(samples == n);
        assert(cp36_display_charging() == (source == 1));
        printf("%d\n", cp36_display_percent());
    }
    return 0;
}
'''

CHARGING, IDLE, FULL = 1, 2, 3


def phase(seconds, mv, source=0, end=None, busy=False):
    n = 2 * seconds
    delta = 0 if end is None else end - mv
    return [(mv + delta * i // (n - 1), source, int(busy)) for i in range(n)]


def trace(*parts, critical=False):
    # A fresh process resets all function-local history, as on cold boot.
    rows = [row for part in parts for row in part]
    data = "".join("%d %d %d\n" % row for row in rows)
    result = subprocess.run([str(binary)], input=data, stdout=subprocess.PIPE,
                            text=True, check=True)
    levels = list(map(int, result.stdout.split()))
    assert len(levels) == len(rows) and 0 <= min(levels) <= max(levels) <= 100
    if not critical:
        assert all(abs(a - b) <= 1 for a, b in zip(levels, levels[1:]))
    return levels


with tempfile.TemporaryDirectory() as directory:
    file = Path(directory) / "meter.c"
    file.write_text(harness, encoding="utf-8")
    binary = file.with_suffix("")
    subprocess.run(["cc", "-std=c99", "-Wall", "-Wextra", "-Werror",
                    str(file), "-o", str(binary)], check=True)

    plugged, unplugged = phase(300, 3925, CHARGING), phase(300, 3932)
    assert set(trace(plugged, unplugged, plugged)) == {25}
    assert set(trace(unplugged, plugged, unplugged)) == {72}
    assert set(trace(phase(60, 3800), phase(200, 3900, IDLE))) == {50}

    up = trace(phase(40, 3800), phase(45, 4030, CHARGING),
               phase(600, 4030, CHARGING, end=4140))
    assert up == sorted(up) and up[0] == 50 and 65 <= up[-1] < 100
    down = trace(phase(40, 3980), phase(480, 3980, end=3860, busy=True),
                 phase(180, 3980))
    assert down == sorted(down, reverse=True) and down[0] == 80
    assert 0 < down[-1] < 68

    full = trace(phase(60, 4200, CHARGING), phase(20, 4200, IDLE),
                 phase(40, 4200, FULL))
    assert set(full[:160]) == {99} and full[-1] == 100
    weak = trace(phase(30, 3980), phase(40, 4060, CHARGING),
                 phase(220, 3810, CHARGING))
    assert weak[140] == 80 and weak[-1] < 75
    assert trace(phase(30, 3720), phase(90, 3630))[-1] <= 9
    low = trace(phase(20, 3800), phase(5, 3490), critical=True)
    assert low[44] > 0 and low[45] == 0

print("iPod 6G status meter passed charge, discharge and busy-drive traces")
