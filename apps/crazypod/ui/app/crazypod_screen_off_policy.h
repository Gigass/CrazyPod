#ifndef CRAZYPOD_SCREEN_OFF_POLICY_H
#define CRAZYPOD_SCREEN_OFF_POLICY_H

#include <stdbool.h>
#include <stdint.h>

#include "../navigation/crazypod_ui_routes.h"

#define CRAZYPOD_WAIT_BLOCK (-1)

int crazypod_screen_off_shorter_wait(int first, int second);
int crazypod_screen_off_alarm_wait(
    uint32_t now_epoch, uint32_t alarm_epoch,
    unsigned ticks_per_second);

/* Pages the user opened to look at content do not
 * auto-screen-off: book and note readers, a photo in
 * detail view, and the clock face. Timers only count
 * while actually running (stopwatch, workout), so a
 * paused timer left open still saves power. Everything
 * else -- desktop, lists, settings, and the music
 * now-playing page (listening needs no screen) --
 * follows the normal timeout. Video playback is a
 * synchronous loop outside the route system and keeps
 * its own backlight alive while playing. */
bool crazypod_screen_off_route_exempt(
    enum crazypod_route route, bool stopwatch_running,
    bool workout_running);

/* A zero timeout already means always-on and a negative
 * one is the hold-switch always-off override; neither
 * is fought. Once locked (including a manual lock from
 * an exempt page) the normal timeout applies again. */
static inline bool crazypod_screen_off_exempt_decision(
    bool exempt_route, bool locked, int timeout_ticks)
{
    return exempt_route && !locked && timeout_ticks > 0;
}

/* Restart the countdown at a quarter of the timeout, so
 * even the shortest positive setting (1 s) gets several
 * restarts per period while a 30 s setting is only
 * touched every few seconds. Zero means no restart is
 * needed. */
static inline int crazypod_screen_off_keepalive_interval(
    int timeout_ticks)
{
    int interval;

    if(timeout_ticks <= 0)
        return 0;
    interval = timeout_ticks / 4;
    return interval > 0 ? interval : 1;
}

#endif
