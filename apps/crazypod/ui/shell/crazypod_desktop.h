#ifndef CRAZYPOD_DESKTOP_H
#define CRAZYPOD_DESKTOP_H

#include <stdbool.h>

#include "lvgl.h"

struct crazypod_desktop_host {
    void (*create_corner_masks)(lv_obj_t *screen, int index);
    void (*refresh_corner_masks)(void);
    void (*refresh_lock_appearance)(void);
};

lv_obj_t *crazypod_desktop_create(
    long now, const lv_font_t *metadata_font,
    const struct crazypod_desktop_host *host);
lv_obj_t *crazypod_desktop_screen(void);
int crazypod_desktop_selected(void);
void crazypod_desktop_set_selected(int selected, bool animated);
void crazypod_desktop_move_selection(int direction);
void crazypod_desktop_set_active(bool active, long now);
void crazypod_desktop_tick(long now);
/* Advance the selection spring without sampling the
 * wheel (scene transitions drop wheel input). */
void crazypod_desktop_tick_motion(long now);
bool crazypod_desktop_motion_active(void);
bool crazypod_desktop_wheel_touch_active(void);
int crazypod_desktop_take_wheel_feedback(void);
void crazypod_desktop_hold_feedback_begin(
    const char *symbol, int duration_ms);
void crazypod_desktop_hold_feedback_dismiss(
    bool preserve_underlay);
bool crazypod_desktop_hold_feedback_visible(void);
void crazypod_desktop_refresh_appearance(void);
/* Load the home wallpaper deferred at create time;
 * idempotent, and refresh_appearance supersedes it. */
void crazypod_desktop_ensure_wallpaper(void);
void crazypod_desktop_render_icon(
    int tile_size, bool blocked);
void crazypod_desktop_render_icon_snapshot(int tile_size);
/* Prewarm one desktop icon (nearest to the selection
 * first); returns true while more remain. Reset when
 * the lock screen shows so a selection change since
 * the last lock re-checks centred/neighbour sizes. */
bool crazypod_desktop_prewarm_step(int tile_size);
void crazypod_desktop_prewarm_reset(void);

#endif
