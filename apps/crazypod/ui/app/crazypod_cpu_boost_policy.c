#include <limits.h>

#include "crazypod_cpu_boost_policy.h"

static int32_t tick_difference(long later, long earlier)
{
    return (int32_t)((uint32_t)later - (uint32_t)earlier);
}

long crazypod_cpu_boost_deadline(
    long now, int requested_ticks, int maximum_ticks)
{
    int ticks = requested_ticks;

    if(ticks < 1)
        ticks = 1;
    if(maximum_ticks >= 1 && ticks > maximum_ticks)
        ticks = maximum_ticks;
    return now + ticks;
}

bool crazypod_cpu_boost_deadline_reached(long now, long deadline)
{
    return tick_difference(now, deadline) >= 0;
}

int crazypod_cpu_boost_wait_ticks(
    int wait_ticks, long now, long deadline,
    bool boosted, bool work_active)
{
    int32_t remaining;

    if(!boosted || work_active)
        return wait_ticks;
    remaining = tick_difference(deadline, now);
    if(remaining <= 0)
        return wait_ticks;
    if(wait_ticks < 0 || remaining < wait_ticks)
        return remaining > INT_MAX ? INT_MAX : (int)remaining;
    return wait_ticks;
}
