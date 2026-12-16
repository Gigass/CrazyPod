#include "config.h"

#ifdef IPOD_6G

#include <string.h>

#include "kernel.h"

#include "../../../crazypod_book_cover.h"
#include "../../../crazypod_books.h"
#include "crazypod_books_cover_service.h"

/* A visible cover loads once the selection has settled
 * this long, so fast scrolling only ever draws the
 * placeholder and never queues disk work per step. */
#define COVER_VISIBLE_SETTLE_TICKS \
    ((HZ / 10) > 0 ? (HZ / 10) : 1)
/* Catalog writes coalesce: flush once the details have
 * been dirty this long and input has been quiet, or
 * immediately when leaving the books pages. */
#define CATALOG_IDLE_TICKS (2 * HZ)
#define CATALOG_QUIET_TICKS HZ

/* The selected cover plus the menu-stage covers (at
 * most four on screen at once) fit comfortably. */
#define COVER_QUEUE_CAPACITY 12

static int cover_queue[COVER_QUEUE_CAPACITY];
static int cover_queue_count;
static int selection_index = -1;
static int selection_position = -1;
static bool visible_due_seen;
static long visible_due_tick;
static long last_input_tick;
static bool input_seen;
static long catalog_dirty_since;
static bool catalog_dirty_seen;

static int queue_find(int book_index)
{
    int i;

    for(i = 0; i < cover_queue_count; ++i) {
        if(cover_queue[i] == book_index)
            return i;
    }
    return -1;
}

static void queue_remove(int at)
{
    if(at < 0 || at >= cover_queue_count)
        return;
    memmove(&cover_queue[at], &cover_queue[at + 1],
            (size_t)(cover_queue_count - at - 1) *
                sizeof(cover_queue[0]));
    --cover_queue_count;
}

static void queue_request(int book_index, bool front)
{
    int at;

    if(!crazypod_book_cover_needs_load(book_index) ||
       queue_find(book_index) >= 0 ||
       cover_queue_count >= COVER_QUEUE_CAPACITY)
        return;
    at = front ? 0 : cover_queue_count;
    memmove(&cover_queue[at + 1], &cover_queue[at],
            (size_t)(cover_queue_count - at) *
                sizeof(cover_queue[0]));
    cover_queue[at] = book_index;
    ++cover_queue_count;
}

void crazypod_books_cover_service_request_displayed(
    int book_index)
{
    queue_request(book_index, false);
}

void crazypod_books_cover_service_request_selection(
    int book_index, int position)
{
    int at;

    if(book_index == selection_index &&
       position == selection_position) {
        /* Re-render of the same row (for example after
         * its probe landed and cover_path appeared):
         * make sure the selected cover is queued. */
        queue_request(book_index, true);
        return;
    }
    /* Moving: the old selection's queued cover no
     * longer matters; covers still on screen elsewhere
     * (menu stage) keep their place in the queue. */
    at = queue_find(selection_index);
    if(at >= 0)
        queue_remove(at);
    selection_index = book_index;
    selection_position = position;
    visible_due_seen = false;
    queue_request(book_index, true);
}

void crazypod_books_cover_service_note_input(long now)
{
    last_input_tick = now;
    input_seen = true;
}

/* Drop entries that no longer need a load (already
 * cached, failed, or cover_path went away). Cheap: no
 * disk access, so it may clear several in one slice. */
static void queue_prune(void)
{
    int i;

    for(i = cover_queue_count - 1; i >= 0; --i) {
        if(!crazypod_book_cover_needs_load(
               cover_queue[i]))
            queue_remove(i);
    }
}

enum crazypod_books_cover_service_result
crazypod_books_cover_service_visible(long now)
{
    int book_index;

    queue_prune();
    if(cover_queue_count == 0) {
        visible_due_seen = false;
        return CRAZYPOD_COVER_SERVICE_IDLE;
    }
    if(!visible_due_seen) {
        visible_due_seen = true;
        visible_due_tick = now + COVER_VISIBLE_SETTLE_TICKS;
    }
    if(TIME_BEFORE(now, visible_due_tick))
        return CRAZYPOD_COVER_SERVICE_WAITING;
    book_index = cover_queue[0];
    queue_remove(0);
    if(!crazypod_book_cover_load(book_index))
        return CRAZYPOD_COVER_SERVICE_WORKED;
    /* Several visible covers (menu stage) land in
     * consecutive slices; re-render once when the last
     * one arrives instead of restarting the preview
     * motion for each. */
    if(cover_queue_count > 0)
        return CRAZYPOD_COVER_SERVICE_WORKED;
    return CRAZYPOD_COVER_SERVICE_RERENDER;
}

bool crazypod_books_cover_service_catalog(long now)
{
    if(!crazypod_books_catalog_dirty()) {
        catalog_dirty_seen = false;
        return false;
    }
    if(!catalog_dirty_seen) {
        catalog_dirty_seen = true;
        catalog_dirty_since = now;
        return false;
    }
    if(now - catalog_dirty_since < CATALOG_IDLE_TICKS)
        return false;
    if(input_seen &&
       now - last_input_tick < CATALOG_QUIET_TICKS)
        return false;
    (void)crazypod_books_flush_catalog();
    /* Success clears the dirty flag; a failed write
     * retries after another idle period, not per tick. */
    catalog_dirty_since = now;
    catalog_dirty_seen = crazypod_books_catalog_dirty();
    return true;
}

bool crazypod_books_cover_service_pending(void)
{
    return cover_queue_count > 0 ||
        crazypod_books_catalog_dirty();
}

int crazypod_books_cover_service_wait_ticks(long now)
{
    long due = 0;
    bool have_due = false;
    long remaining;

    if(cover_queue_count > 0) {
        due = visible_due_seen
            ? visible_due_tick
            : now + COVER_VISIBLE_SETTLE_TICKS;
        have_due = true;
    }
    if(crazypod_books_catalog_dirty()) {
        long catalog_due = catalog_dirty_seen
            ? catalog_dirty_since + CATALOG_IDLE_TICKS
            : now + 1;

        if(input_seen &&
           TIME_BEFORE(catalog_due,
                       last_input_tick +
                           CATALOG_QUIET_TICKS))
            catalog_due = last_input_tick +
                CATALOG_QUIET_TICKS;
        if(!have_due || TIME_BEFORE(catalog_due, due)) {
            due = catalog_due;
            have_due = true;
        }
    }
    if(!have_due)
        return 60 * HZ;
    remaining = due - now;
    if(remaining < 1)
        remaining = 1;
    if(remaining > 60 * HZ)
        remaining = 60 * HZ;
    return (int)remaining;
}

#endif
