#include "config.h"

#ifdef IPOD_6G

#include "kernel.h"

#include "../app/crazypod_menu_preview.h"
#include "../presentation/crazypod_menu_list.h"
#include "../presentation/crazypod_preview_motion.h"
#include "crazypod_render_scheduler.h"

static struct {
    struct crazypod_render_scheduler_host host;
    bool rows_pending;
    bool route_pending;
    bool preview_pending;
    long route_due;
    long preview_due;
} scheduler;

void crazypod_render_scheduler_configure(
    const struct crazypod_render_scheduler_host *host)
{
    if(host != NULL)
        scheduler.host = *host;
}

/* The host is wired by composition config, a
 * boot-deferred stage, while schedule/service entry
 * points are reachable from the first main-loop
 * iteration. Never dereference it unchecked: an
 * unwired host reads as "no route available" and the
 * pending work is dropped instead of crashing the UI
 * thread under the lock screen. */
static bool scheduler_route_available(void)
{
    return scheduler.host.route_available != NULL &&
        scheduler.host.route_available();
}

static struct route_state *scheduler_current_route(void)
{
    return scheduler.host.current_route != NULL
        ? scheduler.host.current_route() : NULL;
}

static void scheduler_render_route(void)
{
    if(scheduler.host.render_route != NULL)
        scheduler.host.render_route(false);
}

void crazypod_render_scheduler_reset(void)
{
    scheduler.rows_pending = false;
    scheduler.route_pending = false;
    scheduler.preview_pending = false;
}

void crazypod_render_scheduler_schedule_rows(void)
{
    scheduler.rows_pending = true;
}

void crazypod_render_scheduler_refresh_rows(void)
{
    if(!scheduler.rows_pending)
        return;
    scheduler.rows_pending = false;
    if(scheduler_route_available()) {
        struct route_state *state = scheduler_current_route();

        if(state != NULL &&
           crazypod_menu_list_matches(state->route) &&
           (scheduler.host.refresh_menu_rows == NULL ||
            !scheduler.host.refresh_menu_rows(state)))
            /* Structural change (empty, grew, shrank):
             * incremental rows cannot represent it. */
            scheduler_render_route();
    }
}

void crazypod_render_scheduler_schedule_route(long due)
{
    scheduler.route_due = due;
    scheduler.route_pending = true;
}

void crazypod_render_scheduler_schedule_preview(long due)
{
    scheduler.preview_due = due;
    scheduler.preview_pending = true;
}

bool crazypod_render_scheduler_preview_pending(void)
{
    return scheduler.preview_pending;
}

bool crazypod_render_scheduler_blocked(void)
{
    return scheduler.route_pending ||
        scheduler.preview_pending ||
        crazypod_preview_motion_media_refresh_pending();
}

static int wait_until(long due, long now)
{
    long remaining = due - now;

    if(remaining <= 0)
        return 1;
    return remaining > HZ ? HZ : (int)remaining;
}

int crazypod_render_scheduler_wait_ticks(long now)
{
    int wait = HZ > 0 ? HZ : 1;
    int pending_wait;

    if(scheduler.rows_pending) {
        /* Row refresh runs on the frame clock; without
         * this the last scroll step could wait for the
         * one-second static timeout before repainting. */
        pending_wait = HZ / 50 > 0 ? HZ / 50 : 1;
        if(pending_wait < wait)
            wait = pending_wait;
    }
    if(scheduler.route_pending) {
        pending_wait = wait_until(scheduler.route_due, now);
        if(pending_wait < wait)
            wait = pending_wait;
    }
    if(scheduler.preview_pending) {
        pending_wait = wait_until(scheduler.preview_due, now);
        if(pending_wait < wait)
            wait = pending_wait;
    }
    if(crazypod_preview_motion_media_refresh_pending() &&
       !scheduler.preview_pending) {
        /* When a preview settle blocks the media refresh,
         * the preview deadline above already governs the
         * wake-up; counting the overdue media deadline
         * too would spin the loop at 100 Hz until then. */
        pending_wait = wait_until(
            crazypod_preview_motion_media_due(), now);
        if(pending_wait < wait)
            wait = pending_wait;
    }
    return wait;
}

void crazypod_render_scheduler_service(long now)
{
    struct route_state *state;

    if(scheduler.route_pending &&
       !TIME_BEFORE(now, scheduler.route_due)) {
        /* Consume the request before rendering: the
         * wired render resets the scheduler itself, but
         * an unwired render_route is a no-op here and
         * leaving route_pending set would keep
         * blocked() true and the wait at one tick,
         * spinning the main loop on a static screen.
         * Clearing first also preserves a route render
         * scheduled re-entrantly by the render. */
        scheduler.route_pending = false;
        if(scheduler_route_available())
            scheduler_render_route();
    }
    if(scheduler.preview_pending &&
       !TIME_BEFORE(now, scheduler.preview_due)) {
        if(scheduler_route_available()) {
            state = scheduler_current_route();
            if(state != NULL &&
               crazypod_menu_list_matches(state->route)) {
                scheduler.preview_pending = false;
                if(crazypod_menu_preview_motion_ready() &&
                   crazypod_preview_motion_has_content())
                    crazypod_preview_motion_start_exit();
                else
                    crazypod_menu_preview_render(
                        state, false);
            }
            else
                scheduler.preview_pending = false;
        }
        else
            scheduler.preview_pending = false;
    }
    if(!crazypod_preview_motion_media_refresh_pending() ||
       TIME_BEFORE(
           now, crazypod_preview_motion_media_due()))
        return;
    if(scheduler_route_available()) {
        state = scheduler_current_route();
        if(state != NULL &&
           crazypod_menu_list_matches(state->route) &&
           !scheduler.preview_pending &&
           !crazypod_preview_motion_active()) {
            crazypod_preview_motion_clear_media_refresh();
            crazypod_menu_preview_render(state, false);
        }
        else if(state == NULL ||
                !crazypod_menu_list_matches(state->route))
            crazypod_preview_motion_clear_media_refresh();
    }
    else
        crazypod_preview_motion_clear_media_refresh();
}

#endif
