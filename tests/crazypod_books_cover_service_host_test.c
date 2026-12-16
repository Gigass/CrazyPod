#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "crazypod_book_cover.h"
#include "crazypod_books.h"
#include "crazypod_books_cover_service.h"

/* Queue policy: only covers on screen load. The
 * selected cover loads after a 100 ms settle; moving
 * drops the old selection's queued cover; neighbor
 * covers are never queued speculatively; displayed
 * menu-stage covers load in queue order with one
 * re-render at the end; the catalog flush coalesces
 * until idle and quiet. HZ is 100 in the test stubs,
 * so ticks are 10 ms. */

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
    long now = 1000;

    /* Select book 5. Nothing loads during the settle
     * window; then the visible cover loads and asks
     * for a re-render. Its neighbors (4, 6, ...) are
     * never queued. */
    crazypod_books_cover_service_request_selection(5, 5);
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
    assert(!cover_loaded[4] && !cover_loaded[6]);
    assert(!crazypod_books_cover_service_pending());

    /* Moving before the settle drops the old
     * selection's queued cover: only the new
     * selection loads. */
    crazypod_books_cover_service_request_selection(7, 7);
    now += 5;
    crazypod_books_cover_service_request_selection(8, 8);
    assert(crazypod_books_cover_service_visible(now) ==
           CRAZYPOD_COVER_SERVICE_WAITING);
    now += 10;
    assert(crazypod_books_cover_service_visible(now) ==
           CRAZYPOD_COVER_SERVICE_RERENDER);
    assert(load_order[load_count - 1] == 8);
    assert(!cover_loaded[7]);
    assert(!crazypod_books_cover_service_pending());
    printf("cover queue: visible only, loads=%d "
           "(5,8), neighbors untouched\n", load_count);

    /* Displayed menu covers queue behind the
     * selection; no re-render until the last visible
     * cover lands. */
    crazypod_books_cover_service_request_selection(
        20, 20);
    crazypod_books_cover_service_request_displayed(25);
    crazypod_books_cover_service_request_displayed(26);
    now += 10;
    assert(crazypod_books_cover_service_visible(now) ==
           CRAZYPOD_COVER_SERVICE_WAITING);
    now += 10;
    assert(crazypod_books_cover_service_visible(now) ==
           CRAZYPOD_COVER_SERVICE_WORKED);
    assert(load_order[load_count - 1] == 20);
    assert(crazypod_books_cover_service_visible(now) ==
           CRAZYPOD_COVER_SERVICE_WORKED);
    assert(load_order[load_count - 1] == 25);
    assert(crazypod_books_cover_service_visible(now) ==
           CRAZYPOD_COVER_SERVICE_RERENDER);
    assert(load_order[load_count - 1] == 26);
    assert(!crazypod_books_cover_service_pending());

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

    puts("Books cover service: visible-only queue,"
         " settle and catalog debounce pass");
    return 0;
}
