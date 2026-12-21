#include "crazypod_miniapp_runtime_controller.h"

#include "../../../crazypod_miniapp_input.h"
#include "../../../crazypod_miniapps.h"
#include "crazypod_miniapp_activation.h"

/* A scheduled-work app is ticked at frame rate, but
 * some (the now-playing themes) report scheduled work
 * unconditionally and then return "unchanged" for as
 * long as playback is paused. After this many
 * consecutive unchanged ticks the host backs the tick
 * off to 10 Hz: input still wakes the loop at once and
 * resets the streak, and a time-based app change lands
 * within 100 ms instead of spinning at 50 Hz. */
#define UNCHANGED_TICK_BACKOFF 25

static struct {
    struct crazypod_miniapp_input_queue input;
    bool render_pending;
    bool rescan_requested;
    int last_error;
    int last_error_index;
    long last_service_tick;
    int unchanged_ticks;
} runtime;

void crazypod_miniapp_runtime_initialize(void)
{
    runtime.last_error = crazypod_miniapps_init();
    crazypod_miniapp_runtime_opened();
}

int crazypod_miniapp_runtime_prepare(void)
{
    if(runtime.rescan_requested || crazypod_miniapps_rescan_active()) {
        runtime.last_error = CRAZYPOD_MINIAPP_ERROR_BUSY;
        return runtime.last_error;
    }
    runtime.last_error = crazypod_miniapps_prepare();
    return runtime.last_error;
}

void crazypod_miniapp_runtime_rescan(void)
{
    runtime.rescan_requested = false;
    runtime.last_error = crazypod_miniapps_rescan();
}

void crazypod_miniapp_runtime_request_rescan(void)
{
    runtime.rescan_requested = true;
}

void crazypod_miniapp_runtime_service_rescan(void)
{
    int result;

    /* Installing a package while one is open fails with
     * BUSY and the package would be skipped (and dropped
     * from the package index) instead of deferred. Pause
     * the stepped scan until the app closes; the boot
     * scan now runs after the desktop frame, so this
     * window exists on every boot, not just after USB. */
    if(crazypod_miniapps_is_open())
        return;
    if(runtime.rescan_requested && !crazypod_miniapps_rescan_active()) {
        result = crazypod_miniapps_rescan_begin();
        if(result == CRAZYPOD_MINIAPP_OK)
            runtime.rescan_requested = false;
        else if(result != CRAZYPOD_MINIAPP_ERROR_BUSY) {
            runtime.rescan_requested = false;
            runtime.last_error = result;
        }
    }
    if(!crazypod_miniapps_rescan_active())
        return;
    if(!crazypod_miniapps_rescan_step())
        runtime.last_error = crazypod_miniapps_rescan_result();
}

void crazypod_miniapp_runtime_finish_rescan(void)
{
    if(crazypod_miniapps_is_open())
        return;
    while(crazypod_miniapp_runtime_rescan_pending())
        crazypod_miniapp_runtime_service_rescan();
}

bool crazypod_miniapp_runtime_rescan_pending(void)
{
    return runtime.rescan_requested || crazypod_miniapps_rescan_active();
}

void crazypod_miniapp_runtime_note_error(int error)
{
    runtime.last_error = error;
    if(error == CRAZYPOD_MINIAPP_OK)
        runtime.last_error_index = -1;
}

int crazypod_miniapp_runtime_last_error_index(void)
{
    return runtime.last_error_index;
}

int crazypod_miniapp_runtime_last_error(void)
{
    return runtime.last_error;
}

static bool tick_due(long tick, long deadline)
{
    return (long)(tick - deadline) >= 0;
}

void crazypod_miniapp_runtime_opened(void)
{
    crazypod_miniapp_runtime_reset_input();
    runtime.last_service_tick = 0;
    runtime.render_pending = false;
    runtime.unchanged_ticks = 0;
    (void)crazypod_miniapps_take_ui_refresh();
}

void crazypod_miniapp_runtime_reset_input(void)
{
    crazypod_miniapp_input_reset(&runtime.input);
}

void crazypod_miniapp_runtime_push_wheel(
    const struct cp_input_event *event)
{
    runtime.unchanged_ticks = 0;
    (void)crazypod_miniapp_input_push_wheel(&runtime.input, event);
}

void crazypod_miniapp_runtime_push_wheel_coalesced(
    const struct cp_input_event *event)
{
    runtime.unchanged_ticks = 0;
    (void)crazypod_miniapp_input_push_wheel_coalesced(
        &runtime.input, event);
}

bool crazypod_miniapp_runtime_next_input(
    bool frame_due, struct cp_input_event *event)
{
    return crazypod_miniapp_input_next(&runtime.input, frame_due, event);
}

void crazypod_miniapp_runtime_request_render(void)
{
    runtime.render_pending = true;
    runtime.unchanged_ticks = 0;
}

bool crazypod_miniapp_runtime_take_render(void)
{
    bool pending = runtime.render_pending;

    runtime.render_pending = false;
    return pending;
}

bool crazypod_miniapp_runtime_motion_active(void)
{
    return crazypod_miniapp_input_count(&runtime.input) > 0 ||
        runtime.render_pending ||
        (crazypod_miniapps_has_scheduled_work() &&
         runtime.unchanged_ticks < UNCHANGED_TICK_BACKOFF);
}

int crazypod_miniapp_runtime_wait_ticks(long ticks_per_second)
{
    long frame_wait;
    long backoff_wait;

    if(ticks_per_second <= 0)
        return 1;
    if(crazypod_miniapp_runtime_motion_active()) {
        frame_wait = ticks_per_second / 50;
        return frame_wait > 0 ? (int)frame_wait : 1;
    }
    if(crazypod_miniapps_has_scheduled_work()) {
        backoff_wait = ticks_per_second / 10;
        return backoff_wait > 0 ? (int)backoff_wait : 1;
    }
    return ticks_per_second > 0x7fffffffL
        ? 0x7fffffff : (int)ticks_per_second;
}

bool
crazypod_miniapp_runtime_service(
    bool active, bool frame_due, long tick, long ticks_per_second)
{
    struct cp_input_event input_event;
    bool service_due = frame_due ||
        runtime.last_service_tick == 0 ||
        tick_due(tick, runtime.last_service_tick + ticks_per_second);

    if(!active)
        crazypod_miniapp_runtime_reset_input();
    else if(crazypod_miniapp_runtime_next_input(frame_due, &input_event)) {
        runtime.unchanged_ticks = 0;
        (void)crazypod_miniapps_event(&input_event);
        if(!crazypod_miniapps_is_open())
            return true;
    }

    if(service_due) {
        runtime.last_service_tick = tick;
        if(active) {
            if(crazypod_miniapps_tick())
                runtime.unchanged_ticks = 0;
            else if(runtime.unchanged_ticks <
                    UNCHANGED_TICK_BACKOFF)
                ++runtime.unchanged_ticks;
            if(!crazypod_miniapps_is_open())
                return true;
        }
    }

    return false;
}

bool crazypod_miniapp_runtime_activate(
    const struct route_state *state,
    const struct crazypod_miniapp_activation_host *host)
{
    const struct crazypod_miniapp_activation_result action =
        crazypod_miniapp_activation_execute(
            state->route, state->selected);

    if(!action.handled)
        return false;
    crazypod_miniapp_runtime_note_error(action.error);
    runtime.last_error_index =
        action.opened ? -1 : action.selected;
    if(action.opened)
        host->push(MINIAPP_ROUTE_VIEW, action.selected);
    else if(state->route == UTILITIES_ROUTE_MENU)
        host->render(false);
    return true;
}

unsigned crazypod_miniapp_runtime_input_count(void)
{
    return crazypod_miniapp_input_count(&runtime.input);
}
