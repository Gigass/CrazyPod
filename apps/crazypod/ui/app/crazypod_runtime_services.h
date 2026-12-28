#ifndef CRAZYPOD_RUNTIME_SERVICES_H
#define CRAZYPOD_RUNTIME_SERVICES_H

#include <stdbool.h>

void crazypod_runtime_services_configure(
    void (*render)(bool transition));
void crazypod_runtime_services_start(void);
int crazypod_runtime_services_prepare_wait(
    long now, bool *screen_off);
bool crazypod_runtime_services_screen_off_tick(void);
void crazypod_runtime_services_tick(
    long now, bool frame_due, bool locked);

/* The book reader never auto-screens-off: while it is the
 * current route and the device is unlocked, the backlight
 * countdown is restarted well before it can expire, so the
 * display neither goes dark nor flickers back on. A zero
 * timeout already means always-on and a negative one is the
 * hold-switch always-off override; neither is fought. Once
 * locked (including a manual lock from the reader) or off
 * the reader route, the normal timeout applies again. */
static inline bool crazypod_reader_screen_exempt_decision(
    bool reader_route, bool locked, int timeout_ticks)
{
    return reader_route && !locked && timeout_ticks > 0;
}

/* Restart the countdown at a quarter of the timeout, so
 * even the shortest positive setting (1 s) gets several
 * restarts per period while a 30 s setting is only touched
 * every few seconds. Zero means no restart is needed. */
static inline int crazypod_reader_keepalive_interval_ticks(
    int timeout_ticks)
{
    int interval;

    if(timeout_ticks <= 0)
        return 0;
    interval = timeout_ticks / 4;
    return interval > 0 ? interval : 1;
}

bool crazypod_runtime_services_reader_screen_exempt(void);

#endif
