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
/* Neighbors prefetch after a longer settle, and pause
 * while scroll input is still arriving. */
#define COVER_PREFETCH_SETTLE_TICKS \
    ((HZ * 3 / 20) > 0 ? (HZ * 3 / 20) : 1)
/* One prefetch per slice, paced so input and rendering
 * get the main loop back between thumbnail reads. */
#define COVER_PREFETCH_INTERVAL_TICKS \
    ((HZ / 20) > 0 ? (HZ / 20) : 1)
/* Catalog writes coalesce: flush once the details have
 * been dirty this long and input has been quiet, or
 * immediately when leaving the books pages. */
#define CATALOG_IDLE_TICKS (2 * HZ)
#define CATALOG_QUIET_TICKS HZ

#define COVER_QUEUE_CAPACITY 12

struct cover_queue_entry {
    int book_index;
    bool visible;
};

static struct cover_queue_entry cover_queue[
    COVER_QUEUE_CAPACITY];
static int cover_queue_count;
static int selection_index = -1;
static int selection_position = -1;
static unsigned selection_generation;
static unsigned selection_seen_generation;
static long selection_seen_tick;
static bool visible_due_seen;
static long visible_due_tick;
static long prefetch_next_tick;
static long last_input_tick;
static bool input_seen;
static long catalog_dirty_since;
static bool catalog_dirty_seen;

static int queue_find(int book_index)
{
    int i;

    for(i = 0; i < cover_queue_count; ++i) {
        if(cover_queue[i].book_index == book_index)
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

static void queue_push(int book_index, bool visible,
                       bool front)
{
    int at;

    if(cover_queue_count >= COVER_QUEUE_CAPACITY)
        return;
    at = front ? 0 : cover_queue_count;
    memmove(&cover_queue[at + 1], &cover_queue[at],
            (size_t)(cover_queue_count - at) *
                sizeof(cover_queue[0]));
    cover_queue[at].book_index = book_index;
    cover_queue[at].visible = visible;
    ++cover_queue_count;
}

static void queue_request(int book_index, bool visible,
                          bool front)
{
    int at;

    if(!crazypod_book_cover_needs_load(book_index))
        return;
    at = queue_find(book_index);
    if(at >= 0) {
        if(visible)
            cover_queue[at].visible = true;
        return;
    }
    queue_push(book_index, visible, front);
}

void crazypod_books_cover_service_request_displayed(
    int book_index)
{
    queue_request(book_index, true, false);
}

void crazypod_books_cover_service_request_selection(
    int book_index, int position,
    const int *neighbors, int neighbor_count)
{
    int i;

    if(book_index == selection_index &&
       position == selection_position) {
        /* Re-render of the same row (for example after
         * its probe landed and cover_path appeared):
         * make sure the selected cover is queued, but do
         * not rebuild or restart the prefetch order. */
        queue_request(book_index, true, true);
        return;
    }
    /* Moving: stale neighbors and the old selection no
     * longer matter; covers still on screen elsewhere
     * (menu stage) keep their visible priority. */
    for(i = cover_queue_count - 1; i >= 0; --i) {
        if(!cover_queue[i].visible ||
           cover_queue[i].book_index == selection_index)
            queue_remove(i);
    }
    selection_index = book_index;
    selection_position = position;
    ++selection_generation;
    visible_due_seen = false;
    queue_request(book_index, true, true);
    for(i = 0; neighbors != NULL && i < neighbor_count;
        ++i)
        queue_request(neighbors[i], false, false);
}

void crazypod_books_cover_service_note_input(long now)
{
    last_input_tick = now;
    input_seen = true;
}

static void note_selection_seen(long now)
{
    if(selection_seen_generation != selection_generation) {
        selection_seen_generation = selection_generation;
        selection_seen_tick = now;
    }
}

/* Drop entries that no longer need a load (already
 * cached, failed, or cover_path went away). Cheap: no
 * disk access, so it may clear several in one slice. */
static void queue_prune(void)
{
    int i;

    for(i = cover_queue_count - 1; i >= 0; --i) {
        if(!crazypod_book_cover_needs_load(
               cover_queue[i].book_index))
            queue_remove(i);
    }
}

enum crazypod_books_cover_service_result
crazypod_books_cover_service_visible(long now)
{
    int i;
    int book_index;

    note_selection_seen(now);
    queue_prune();
    for(i = 0; i < cover_queue_count; ++i) {
        if(cover_queue[i].visible)
            break;
    }
    if(i >= cover_queue_count) {
        visible_due_seen = false;
        return CRAZYPOD_COVER_SERVICE_IDLE;
    }
    if(!visible_due_seen) {
        visible_due_seen = true;
        visible_due_tick = now + COVER_VISIBLE_SETTLE_TICKS;
    }
    if(TIME_BEFORE(now, visible_due_tick))
        return CRAZYPOD_COVER_SERVICE_WAITING;
    book_index = cover_queue[i].book_index;
    queue_remove(i);
    if(!crazypod_book_cover_load(book_index))
        return CRAZYPOD_COVER_SERVICE_WORKED;
    /* Several visible covers (menu stage) land in
     * consecutive slices; re-render once when the last
     * one arrives instead of restarting the preview
     * motion for each. */
    for(i = 0; i < cover_queue_count; ++i) {
        if(cover_queue[i].visible)
            return CRAZYPOD_COVER_SERVICE_WORKED;
    }
    return CRAZYPOD_COVER_SERVICE_RERENDER;
}

static long prefetch_due_tick(void)
{
    long due = selection_seen_tick +
        COVER_PREFETCH_SETTLE_TICKS;

    if(input_seen &&
       TIME_BEFORE(due, last_input_tick +
                            COVER_PREFETCH_SETTLE_TICKS))
        due = last_input_tick +
            COVER_PREFETCH_SETTLE_TICKS;
    if(TIME_BEFORE(due, prefetch_next_tick))
        due = prefetch_next_tick;
    return due;
}

enum crazypod_books_cover_service_result
crazypod_books_cover_service_prefetch(long now)
{
    int i;
    int book_index;

    note_selection_seen(now);
    queue_prune();
    for(i = 0; i < cover_queue_count; ++i) {
        if(!cover_queue[i].visible)
            break;
    }
    if(i >= cover_queue_count)
        return CRAZYPOD_COVER_SERVICE_IDLE;
    if(TIME_BEFORE(now, prefetch_due_tick()))
        return CRAZYPOD_COVER_SERVICE_WAITING;
    book_index = cover_queue[i].book_index;
    queue_remove(i);
    (void)crazypod_book_cover_load(book_index);
    prefetch_next_tick = now + COVER_PREFETCH_INTERVAL_TICKS;
    return CRAZYPOD_COVER_SERVICE_WORKED;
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
    int i;
    long remaining;

    note_selection_seen(now);
    for(i = 0; i < cover_queue_count; ++i) {
        long entry_due;

        if(cover_queue[i].visible)
            entry_due = visible_due_seen
                ? visible_due_tick
                : now + COVER_VISIBLE_SETTLE_TICKS;
        else
            entry_due = prefetch_due_tick();
        if(!have_due || TIME_BEFORE(entry_due, due)) {
            due = entry_due;
            have_due = true;
        }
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
