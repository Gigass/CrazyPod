#ifndef CRAZYPOD_BOOKS_COVER_SERVICE_H
#define CRAZYPOD_BOOKS_COVER_SERVICE_H

#include <stdbool.h>

/* Deferred cover loading and catalog persistence for
 * the books feature. Rendering only queues requests
 * here (cheap stores); the feature's background
 * service runs one slice per tick in priority order:
 * visible cover, metadata probe, catalog idle flush,
 * chapter extraction. Only covers actually on screen
 * are queued; neighbor covers load when they become
 * the selection, not speculatively. */

enum crazypod_books_cover_service_result {
    /* Nothing queued at this priority. */
    CRAZYPOD_COVER_SERVICE_IDLE,
    /* Queued but still settling / input is active. */
    CRAZYPOD_COVER_SERVICE_WAITING,
    /* One cover was loaded or dropped; no re-render. */
    CRAZYPOD_COVER_SERVICE_WORKED,
    /* A visible cover landed; re-render the preview. */
    CRAZYPOD_COVER_SERVICE_RERENDER,
};

/* A cover that is on screen now (menu stage, actions,
 * info): load it. Render-safe. */
void crazypod_books_cover_service_request_displayed(
    int book_index);

/* The selected list row's cover. Re-requesting the
 * same selection is a no-op; moving drops the old
 * selection's queued cover. Render-safe. */
void crazypod_books_cover_service_request_selection(
    int book_index, int position);

/* Scroll/page input: the catalog flush waits for
 * quiet input. */
void crazypod_books_cover_service_note_input(long now);

/* Visible-cover slice (highest priority). */
enum crazypod_books_cover_service_result
crazypod_books_cover_service_visible(long now);

/* Coalesced catalog write once it has been dirty and
 * input quiet long enough. True when a write ran. */
bool crazypod_books_cover_service_catalog(long now);

bool crazypod_books_cover_service_pending(void);
int crazypod_books_cover_service_wait_ticks(long now);

#endif
