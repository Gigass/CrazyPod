#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "app/crazypod_cpu_boost_policy.h"

/* HZ is 100 on the target: one tick is 10 ms. */
#define HZ_TICKS 100
#define MAX_TICKS (HZ_TICKS / 5)
#define TAIL_TICKS (HZ_TICKS / 20)

int main(void)
{
    /* Requests longer than the cap are trimmed to it: the
     * old HZ/2 and HZ/3 requests become 200 ms tails. */
    assert(crazypod_cpu_boost_deadline(1000, HZ_TICKS / 2,
               MAX_TICKS) == 1000 + MAX_TICKS);
    assert(crazypod_cpu_boost_deadline(1000, HZ_TICKS / 3,
               MAX_TICKS) == 1000 + MAX_TICKS);
    /* Short requests and the renewal tail pass through. */
    assert(crazypod_cpu_boost_deadline(1000, TAIL_TICKS,
               MAX_TICKS) == 1000 + TAIL_TICKS);
    assert(crazypod_cpu_boost_deadline(1000, 1, MAX_TICKS) ==
           1001);
    /* Degenerate requests still hold for one tick. */
    assert(crazypod_cpu_boost_deadline(1000, 0, MAX_TICKS) ==
           1001);
    assert(crazypod_cpu_boost_deadline(1000, -5, MAX_TICKS) ==
           1001);

    assert(!crazypod_cpu_boost_deadline_reached(1019, 1020));
    assert(crazypod_cpu_boost_deadline_reached(1020, 1020));
    assert(crazypod_cpu_boost_deadline_reached(1021, 1020));

    /* A static page waits a full second; the wait must wake
     * at the boost deadline instead of sleeping boosted. */
    assert(crazypod_cpu_boost_wait_ticks(
               HZ_TICKS, 1000, 1020, true, false) == 20);
    /* Blocking waits (screen off, no alarm) cap the same. */
    assert(crazypod_cpu_boost_wait_ticks(
               -1, 1000, 1020, true, false) == 20);
    /* A shorter periodic wait is left alone. */
    assert(crazypod_cpu_boost_wait_ticks(
               10, 1000, 1020, true, false) == 10);
    /* Active work renews the deadline, so no cap and no
     * extra wakeups while it runs. */
    assert(crazypod_cpu_boost_wait_ticks(
               HZ_TICKS, 1000, 1020, true, true) == HZ_TICKS);
    assert(crazypod_cpu_boost_wait_ticks(
               -1, 1000, 1020, true, true) == -1);
    /* Not boosted: nothing to release. */
    assert(crazypod_cpu_boost_wait_ticks(
               HZ_TICKS, 1000, 1020, false, false) == HZ_TICKS);
    /* Deadline already passed: caller releases before the
     * wait, so the wait itself is unchanged. */
    assert(crazypod_cpu_boost_wait_ticks(
               HZ_TICKS, 1020, 1020, true, false) == HZ_TICKS);
    assert(crazypod_cpu_boost_wait_ticks(
               HZ_TICKS, 1030, 1020, true, false) == HZ_TICKS);

    /* Tick wraparound: deadline just past the 32-bit wrap. */
    {
        long now = (long)(int32_t)0x7ffffff0;
        long deadline = crazypod_cpu_boost_deadline(
            now, HZ_TICKS / 2, MAX_TICKS);

        assert(!crazypod_cpu_boost_deadline_reached(
            now, deadline));
        assert(crazypod_cpu_boost_wait_ticks(
                   HZ_TICKS, now, deadline, true, false) ==
               MAX_TICKS);
        assert(crazypod_cpu_boost_deadline_reached(
            deadline, deadline));
    }

    puts("crazypod cpu boost policy host test passed");
    return 0;
}
