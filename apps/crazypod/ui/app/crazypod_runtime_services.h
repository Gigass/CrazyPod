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

/* True while a screen-off-exempt page (see
 * crazypod_screen_off_policy.h) is current and the
 * device is unlocked. Used as the lock screen's
 * auto-lock inhibit fallback behind the keepalive
 * restarts, so a stalled UI loop cannot lock the
 * device mid-read or mid-view, while the lock button
 * still works from those pages. */
bool crazypod_runtime_services_screen_exempt(void);

#endif
