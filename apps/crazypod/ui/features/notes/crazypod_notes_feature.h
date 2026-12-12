#ifndef CRAZYPOD_NOTES_FEATURE_H
#define CRAZYPOD_NOTES_FEATURE_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#include "../../crazypod_menu_icon.h"
#include "../../navigation/crazypod_ui_routes.h"
#include "../crazypod_feature.h"

struct crazypod_notes_activation_host {
    void (*render)(bool transition);
    void (*push)(enum crazypod_route route, int group);
    void (*open_reader)(uint32_t id);
};

int crazypod_notes_feature_item_count(
    const struct route_state *state);
const char *crazypod_notes_feature_title(
    const struct route_state *state);
bool crazypod_notes_feature_item_title(
    const struct route_state *state, int index,
    const char **title);
bool crazypod_notes_feature_item_detail(
    const struct route_state *state, int index,
    const char **detail);
enum crazypod_menu_icon crazypod_notes_feature_item_icon(
    const struct route_state *state, int index);
bool crazypod_notes_feature_activate(
    const struct route_state *state,
    const struct crazypod_notes_activation_host *host);
bool crazypod_notes_feature_render(
    const struct route_state *state, lv_obj_t *parent);
bool crazypod_notes_feature_handle_input(
    const struct route_state *state,
    const struct crazypod_input_event *event,
    const struct crazypod_feature_input_context *context);
/* Scan /Notes (and migrate legacy notes) on entry. */
void crazypod_notes_feature_enter(void);
void crazypod_notes_feature_load_reader(uint32_t id);
/* Notes-only appearance, toggled from the home menu. */
bool crazypod_notes_feature_dark(void);
bool crazypod_notes_feature_route_dark(
    enum crazypod_route route);
void crazypod_notes_feature_toggle_dark(void);

#endif
