#ifndef CRAZYPOD_BOOKS_FEATURE_H
#define CRAZYPOD_BOOKS_FEATURE_H

#include "lvgl.h"

#include "../../crazypod_menu_icon.h"
#include "../../navigation/crazypod_ui_routes.h"
#include "../crazypod_feature.h"

struct crazypod_books_activation_host {
    void (*render)(bool transition);
    void (*operation_failed)(void);
    void (*push)(enum crazypod_route route, int group);
    void (*pop)(void);
    void (*show_font_size)(int selected);
    void (*show_theme)(int selected);
};

struct crazypod_books_runtime_host {
    lv_obj_t *parent;
    const lv_font_t *metadata_font;
    const uint32_t *page_colors;
    const uint32_t *ink_colors;
    void (*set_status_palette)(
        uint32_t foreground, uint32_t background);
    void (*status_foreground)(void);
    void (*present)(void);
    void (*finish_transition)(void);
    void (*render_route)(bool transition);
    bool (*push_reader)(int book_index);
    long (*now)(void);
};

struct crazypod_books_confirmation_result {
    bool handled;
    bool deleted;
};

int crazypod_books_feature_item_count(
    const struct route_state *state);
const char *crazypod_books_feature_title(
    const struct route_state *state);
bool crazypod_books_feature_item_detail(
    const struct route_state *state, int index,
    const char **detail);
bool crazypod_books_feature_item_title(
    const struct route_state *state, int index,
    const char **title);
enum crazypod_menu_icon crazypod_books_feature_item_icon(
    const struct route_state *state, int index);
bool crazypod_books_feature_item_is_current(
    const struct route_state *state, int index);
bool crazypod_books_feature_activate(
    const struct route_state *state,
    const struct crazypod_books_activation_host *host);
bool crazypod_books_feature_render(
    const struct route_state *state, lv_obj_t *parent);
void crazypod_books_feature_enter_reader(long now);
int crazypod_books_feature_reader_wait_ticks(
    const struct route_state *state, long now, int maximum);
bool crazypod_books_feature_service_reader(
    const struct route_state *state, long now);
void crazypod_books_feature_flush_progress(void);
/* Page-turn/scroll input: background extraction yields. */
void crazypod_books_feature_note_input(long now);
/* Queue a deferred metadata probe (render-safe). */
void crazypod_books_feature_request_probe(int index);
/* Background slice (main loop): deferred probe,
 * catalog idle flush, illustration decode or one
 * chapter extraction, in that priority order. True
 * when the caller should re-render (a probe just
 * landed). */
bool crazypod_books_feature_service_background(long now);
bool crazypod_books_feature_opening_pending(void);
bool crazypod_books_feature_background_pending(void);
/* Wait for pending book work: opening slices keep the
 * caller's cadence (the loading page is live), background
 * extraction sleeps until its next throttled slice. */
int crazypod_books_feature_background_wait_ticks(
    long now, int opening_wait_ticks);
const uint32_t *crazypod_books_feature_page_colors(void);
const uint32_t *crazypod_books_feature_ink_colors(void);
void crazypod_books_feature_reset_view(void);
/* True while the persistent reader surface is still
 * attached to parent, so the route renderer can update
 * it in place instead of cleaning and rebuilding. */
bool crazypod_books_feature_surface_attached(lv_obj_t *parent);
bool crazypod_books_feature_handle_input(
    const struct route_state *state,
    const struct crazypod_input_event *event,
    const struct crazypod_feature_input_context *context);
void crazypod_books_feature_configure_runtime(
    const struct crazypod_books_runtime_host *host);
void crazypod_books_feature_ensure_metadata(void);
void crazypod_books_feature_invalidate_metadata(void);
bool crazypod_books_feature_apply_font_size(int value);
void crazypod_books_feature_begin_reader(
    int index, uint32_t offset);
void crazypod_books_feature_turn_page(int direction);
bool crazypod_books_feature_reader_page_bookmarked(void);
/* Bookmarks on the book being read, for the
 * list-full receipt after a failed add. */
int crazypod_books_feature_reader_bookmark_count(void);
bool crazypod_books_feature_toggle_reader_bookmark(void);
struct crazypod_books_confirmation_result
crazypod_books_feature_confirm(
    const struct route_state *state);

#endif
