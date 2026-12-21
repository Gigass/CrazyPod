#ifndef CRAZYPOD_MINIAPP_RUNTIME_CONTROLLER_H
#define CRAZYPOD_MINIAPP_RUNTIME_CONTROLLER_H

#include <stdbool.h>

#include "../../../../../miniapps/sdk/crazypod_miniapp_native.h"
#include "../../navigation/crazypod_ui_routes.h"

struct crazypod_miniapp_activation_host {
    void (*push)(enum crazypod_route route, int group);
    void (*render)(bool transition);
};

void crazypod_miniapp_runtime_reset_input(void);
void crazypod_miniapp_runtime_initialize(void);
int crazypod_miniapp_runtime_prepare(void);
void crazypod_miniapp_runtime_rescan(void);
void crazypod_miniapp_runtime_request_rescan(void);
void crazypod_miniapp_runtime_service_rescan(void);
/* Complete a requested/stepped rescan synchronously.
 * Entry points that present the package list call this
 * so a deferred boot/USB scan cannot show a partial
 * list; a no-op when nothing is pending or a mini app
 * is open (the scan stays pending for later). */
void crazypod_miniapp_runtime_finish_rescan(void);
bool crazypod_miniapp_runtime_rescan_pending(void);
void crazypod_miniapp_runtime_note_error(int error);
int crazypod_miniapp_runtime_last_error(void);
int crazypod_miniapp_runtime_last_error_index(void);
void crazypod_miniapp_runtime_opened(void);
void crazypod_miniapp_runtime_push_wheel(
    const struct cp_input_event *event);
void crazypod_miniapp_runtime_push_wheel_coalesced(
    const struct cp_input_event *event);
bool crazypod_miniapp_runtime_next_input(
    bool frame_due, struct cp_input_event *event);
void crazypod_miniapp_runtime_request_render(void);
bool crazypod_miniapp_runtime_take_render(void);
bool crazypod_miniapp_runtime_motion_active(void);
/* Main-loop sleep cap for the open app: frame rate
 * while it is changing, 10 Hz once its scheduled ticks
 * have been unchanged for a while, one second when it
 * has no scheduled work. */
int crazypod_miniapp_runtime_wait_ticks(long ticks_per_second);
bool crazypod_miniapp_runtime_service(
    bool active, bool frame_due, long tick, long ticks_per_second);
bool crazypod_miniapp_runtime_activate(
    const struct route_state *state,
    const struct crazypod_miniapp_activation_host *host);
unsigned crazypod_miniapp_runtime_input_count(void);

#endif
