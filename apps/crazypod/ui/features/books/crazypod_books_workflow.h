#ifndef CRAZYPOD_BOOKS_WORKFLOW_H
#define CRAZYPOD_BOOKS_WORKFLOW_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

struct crazypod_books_workflow_host {
    lv_obj_t *parent;
    const lv_font_t *metadata_font;
    const uint32_t *page_colors;
    const uint32_t *ink_colors;
    void (*set_status_palette)(uint32_t foreground, uint32_t background);
    void (*status_foreground)(void);
    void (*present)(void);
    void (*finish_transition)(void);
    void (*render_route)(bool transition);
    bool (*push_reader)(int book_index);
    long (*now)(void);
};

void crazypod_books_workflow_configure(
    const struct crazypod_books_workflow_host *host);
void crazypod_books_workflow_reset_view(void);
void crazypod_books_workflow_invalidate_metadata(void);
void crazypod_books_workflow_ensure_metadata(void);
bool crazypod_books_workflow_apply_font_size(int value);
bool crazypod_books_workflow_prepare_book(int index);
void crazypod_books_workflow_begin_reader(
    int index, uint32_t offset);
/* Asynchronous opening slices, driven from the runtime
 * tick so the loading page stays live between slices. */
void crazypod_books_workflow_service_opening(void);
bool crazypod_books_workflow_opening_pending(void);
bool crazypod_books_workflow_background_due(void);
/* True once page-turn/scroll input has been quiet long
 * enough for idle disk work (next-page prefetch) that
 * must not queue ahead of the reader's next flip. */
bool crazypod_books_workflow_input_quiet(long now);
/* Ticks until input is quiet (0 when already quiet), so
 * work gated only on the quiet period can sleep until
 * then instead of polling. */
int crazypod_books_workflow_input_quiet_wait_ticks(long now);
/* Recent page-turn/scroll input pauses background slices. */
void crazypod_books_workflow_note_input(long now);
/* Ticks until the next background slice is due (at least
 * one), so the main loop can sleep until then instead of
 * waking at media cadence between throttled slices. */
int crazypod_books_workflow_background_wait_ticks(long now);

#endif
