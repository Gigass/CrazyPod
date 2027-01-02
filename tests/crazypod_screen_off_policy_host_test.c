#include <assert.h>
#include <limits.h>
#include <stdint.h>

#include "app/crazypod_screen_off_policy.h"

int main(void)
{
    assert(crazypod_screen_off_shorter_wait(
               CRAZYPOD_WAIT_BLOCK, CRAZYPOD_WAIT_BLOCK) ==
           CRAZYPOD_WAIT_BLOCK);
    assert(crazypod_screen_off_shorter_wait(
               CRAZYPOD_WAIT_BLOCK, 30) == 30);
    assert(crazypod_screen_off_shorter_wait(40, 30) == 30);

    assert(crazypod_screen_off_alarm_wait(100, 0, 100) ==
           CRAZYPOD_WAIT_BLOCK);
    assert(crazypod_screen_off_alarm_wait(100, 100, 100) == 1);
    assert(crazypod_screen_off_alarm_wait(100, 101, 100) == 100);
    assert(crazypod_screen_off_alarm_wait(0, 101, 100) == 100);
    assert(crazypod_screen_off_alarm_wait(100, 200, 0) == 1);
    assert(crazypod_screen_off_alarm_wait(
               1, UINT32_MAX, 100) == INT_MAX);

    /* Content-viewing pages are exempt. */
    assert(crazypod_screen_off_route_exempt(
               BOOKS_ROUTE_READER, false, false));
    assert(crazypod_screen_off_route_exempt(
               NOTES_ROUTE_READER, false, false));
    assert(crazypod_screen_off_route_exempt(
               PHOTOS_ROUTE_DETAIL, false, false));
    assert(crazypod_screen_off_route_exempt(
               CLOCK_ROUTE_VIEW, false, false));
    /* Timers only while running. */
    assert(crazypod_screen_off_route_exempt(
               STOPWATCH_ROUTE_VIEW, true, false));
    assert(!crazypod_screen_off_route_exempt(
               STOPWATCH_ROUTE_VIEW, false, false));
    assert(crazypod_screen_off_route_exempt(
               WORKOUT_ROUTE_ACTIVE, false, true));
    assert(!crazypod_screen_off_route_exempt(
               WORKOUT_ROUTE_ACTIVE, false, false));
    /* Lists, settings and now-playing are not. */
    assert(!crazypod_screen_off_route_exempt(
               MUSIC_ROUTE_NOW_PLAYING, true, true));
    assert(!crazypod_screen_off_route_exempt(
               BOOKS_ROUTE_LIBRARY, false, false));
    assert(!crazypod_screen_off_route_exempt(
               PHOTOS_ROUTE_LIBRARY, false, false));
    assert(!crazypod_screen_off_route_exempt(
               SETTINGS_ROUTE_MENU, false, false));
    assert(!crazypod_screen_off_route_exempt(
               CLOCK_ROUTE_MENU, false, false));

    assert(crazypod_screen_off_exempt_decision(
               true, false, 3000));
    assert(!crazypod_screen_off_exempt_decision(
               true, true, 3000));
    assert(!crazypod_screen_off_exempt_decision(
               true, false, 0));
    assert(!crazypod_screen_off_exempt_decision(
               true, false, -1));
    assert(!crazypod_screen_off_exempt_decision(
               false, false, 3000));
    assert(crazypod_screen_off_keepalive_interval(0) == 0);
    assert(crazypod_screen_off_keepalive_interval(-5) == 0);
    assert(crazypod_screen_off_keepalive_interval(1) == 1);
    assert(crazypod_screen_off_keepalive_interval(3000) ==
           750);
    return 0;
}
