#include <assert.h>
#include <stdio.h>

#include "config.h"
#include "crazypod_books.h"
#include "crazypod_books_catalog_service.h"

/* Catalog flush coalesces until idle and quiet.
 * HZ is 100 in the test stubs, so ticks are 10 ms. */

static bool catalog_dirty;
static int catalog_flushes;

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

    assert(!crazypod_books_catalog_service_pending());
    assert(!crazypod_books_catalog_service_flush(now));

    /* Dirty alone is not enough; it needs 2 s idle
     * and 1 s input-quiet, then writes exactly once. */
    catalog_dirty = true;
    assert(crazypod_books_catalog_service_pending());
    assert(crazypod_books_catalog_service_wait_ticks(now) == 1);
    assert(!crazypod_books_catalog_service_flush(now));
    now += 199;
    assert(!crazypod_books_catalog_service_flush(now));
    crazypod_books_catalog_service_note_input(now);
    now += 1;
    assert(!crazypod_books_catalog_service_flush(now));
    now += 99;
    assert(catalog_flushes == 0);
    assert(crazypod_books_catalog_service_flush(now));
    assert(catalog_flushes == 1);
    assert(!crazypod_books_catalog_service_flush(now));
    assert(catalog_flushes == 1);
    assert(!crazypod_books_catalog_service_pending());
    printf("catalog idle flush: writes=1 after idle"
           " and quiet\n");

    puts("Books catalog service: debounce passes");
    return 0;
}
