#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "crazypod_book_cover.h"
#include "crazypod_books.h"
#include "crazypod_books_cover_service.h"

/* Queue policy: the visible cover loads first after a
 * 100 ms settle, neighbors prefetch one per slice after
 * a 150 ms settle in the order they were queued, scroll
 * input pauses prefetch, moving rebuilds the queue, and
 * the catalog flush coalesces until idle and quiet.
 * HZ is 100 in the test stubs, so ticks are 10 ms. */

#define TEST_BOOKS 32

static bool cover_loaded[TEST_BOOKS];
static int load_order[TEST_BOOKS];
static int load_count;
static bool catalog_dirty;
static int catalog_flushes;

bool crazypod_book_cover_needs_load(int book_index)
{
    return book_index >= 0 && book_index < TEST_BOOKS &&
        !cover_loaded[book_index];
}

bool crazypod_book_cover_load(int book_index)
{
    assert(crazypod_book_cover_needs_load(book_index));
    cover_loaded[book_index] = true;
    load_order[load_count++] = book_index;
    return true;
}

bool crazypod_books_catalog_dirty(void)
{
    return catalog_dirty;
}

bool crazypod_books_flush_catalog(void)
{
    ++catalog_flushes;
    catalog_dirty = false;
    return true;
}

int main(void)
{
    static const int neighbors[] = {6, 4, 7, 3, 8, 2};
    /* Book indices need not be contiguous (recents). */
    static const int backward[] = {9, 11, 8, 12, 14, 13};
    long now = 1000;
    int i;

    /* Select book 5 scrolling forward. Nothing loads
     * during the settle window; the visible cover goes
     * first and asks for a re-render. */
    crazypod_books_cover_service_request_selection(
        5, 5, neighbors, 6);
    assert(crazypod_books_cover_service_pending());
    assert(crazypod_books_cover_service_visible(now) ==
           CRAZYPOD_COVER_SERVICE_WAITING);
    assert(load_count == 0);
    now += 9;
    assert(crazypod_books_cover_service_visible(now) ==
           CRAZYPOD_COVER_SERVICE_WAITING);
    now += 1;
    assert(crazypod_books_cover_service_visible(now) ==
           CRAZYPOD_COVER_SERVICE_RERENDER);
    assert(load_count == 1 && load_order[0] == 5);
    assert(crazypod_books_cover_service_visible(now) ==
           CRAZYPOD_COVER_SERVICE_IDLE);

    /* Prefetch waits for the 150 ms settle from when
     * the selection was first seen (tick 1000), then
     * loads one neighbor per slice in queue order,
     * paced 50 ms apart. */
    now = 1014;
    assert(crazypod_books_cover_service_prefetch(now) ==
           CRAZYPOD_COVER_SERVICE_WAITING);
    now = 1015;
    assert(crazypod_books_cover_service_prefetch(now) ==
           CRAZYPOD_COVER_SERVICE_WORKED);
    assert(load_order[1] == 6);
    assert(crazypod_books_cover_service_prefetch(now) ==
           CRAZYPOD_COVER_SERVICE_WAITING);
    now += 5;
    assert(crazypod_books_cover_service_prefetch(now) ==
           CRAZYPOD_COVER_SERVICE_WORKED);
    assert(load_order[2] == 4);

    /* Scroll input pauses prefetch for another settle
     * window even though the pacing interval elapsed. */
    crazypod_books_cover_service_note_input(now);
    now += 14;
    assert(crazypod_books_cover_service_prefetch(now) ==
           CRAZYPOD_COVER_SERVICE_WAITING);
    now += 1;
    assert(crazypod_books_cover_service_prefetch(now) ==
           CRAZYPOD_COVER_SERVICE_WORKED);
    assert(load_order[3] == 7);

    /* Moving to book 10 scrolling backward discards the
     * stale neighbors (3, 8, 2) and queues the new
     * direction's neighbors behind the visible cover. */
    crazypod_books_cover_service_request_selection(
        10, 10, backward, 6);
    assert(crazypod_books_cover_service_visible(now) ==
           CRAZYPOD_COVER_SERVICE_WAITING);
    now += 10;
    assert(crazypod_books_cover_service_visible(now) ==
           CRAZYPOD_COVER_SERVICE_RERENDER);
    assert(load_order[4] == 10);
    for(i = 0; i < 6; ++i) {
        now += 20;
        assert(crazypod_books_cover_service_prefetch(
                   now) == CRAZYPOD_COVER_SERVICE_WORKED);
        assert(load_order[5 + i] == backward[i]);
    }
    assert(crazypod_books_cover_service_prefetch(now) ==
           CRAZYPOD_COVER_SERVICE_IDLE);
    assert(!cover_loaded[3] && !cover_loaded[2]);
    assert(!crazypod_books_cover_service_pending());
    printf("cover queue: visible>prefetch order"
           " 5,6,4,7 then 10,9,11,8,12,14,13\n");

    /* A displayed menu cover jumps ahead of prefetch. */
    {
        static const int more[] = {21, 19};

        crazypod_books_cover_service_request_selection(
            20, 20, more, 2);
        crazypod_books_cover_service_request_displayed(25);
        now += 10;
        assert(crazypod_books_cover_service_visible(now) ==
               CRAZYPOD_COVER_SERVICE_WAITING);
        now += 10;
        /* No re-render until the last visible cover. */
        assert(crazypod_books_cover_service_visible(now) ==
               CRAZYPOD_COVER_SERVICE_WORKED);
        assert(load_order[load_count - 1] == 20);
        assert(crazypod_books_cover_service_visible(now) ==
               CRAZYPOD_COVER_SERVICE_RERENDER);
        assert(load_order[load_count - 1] == 25);
        now += 20;
        assert(crazypod_books_cover_service_prefetch(
                   now) == CRAZYPOD_COVER_SERVICE_WORKED);
        assert(load_order[load_count - 1] == 21);
    }

    /* Catalog flush coalesces: dirty alone is not
     * enough; it needs 2 s idle and 1 s input-quiet,
     * then writes exactly once. */
    catalog_dirty = true;
    assert(crazypod_books_cover_service_pending());
    assert(!crazypod_books_cover_service_catalog(now));
    now += 199;
    assert(!crazypod_books_cover_service_catalog(now));
    crazypod_books_cover_service_note_input(now);
    now += 1;
    assert(!crazypod_books_cover_service_catalog(now));
    now += 99;
    assert(catalog_flushes == 0);
    assert(crazypod_books_cover_service_catalog(now));
    assert(catalog_flushes == 1);
    assert(!crazypod_books_cover_service_catalog(now));
    assert(catalog_flushes == 1);
    printf("catalog idle flush: writes=1 after idle"
           " and quiet\n");

    puts("Books cover service: settle, priority,"
         " prefetch and catalog debounce pass");
    return 0;
}
