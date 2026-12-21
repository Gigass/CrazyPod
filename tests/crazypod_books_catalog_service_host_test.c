#include <assert.h>
#include <stdio.h>

#include "config.h"
#include "crazypod_books.h"
#include "crazypod_books_catalog_service.h"

/* Catalog flush coalesces until idle and quiet.
 * HZ is 100 in the test stubs, so ticks are 10 ms. */

static bool catalog_dirty;
static int catalog_flushes;
static bool disk_active = true;

bool storage_disk_is_active(void)
{
    return disk_active;
}

bool storage_get_ssd_mode(void)
{
    return false;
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

    /* Due but the HDD is asleep: the rebuildable catalog
     * must not wake it. It flushes on the next natural
     * wake, and the wait cadence stays slow meanwhile. */
    catalog_dirty = true;
    disk_active = false;
    assert(!crazypod_books_catalog_service_flush(now));
    now += 1000;
    assert(!crazypod_books_catalog_service_flush(now));
    assert(catalog_flushes == 1);
    assert(crazypod_books_catalog_service_wait_ticks(now) ==
           5 * 100);
    disk_active = true;
    assert(crazypod_books_catalog_service_flush(now));
    assert(catalog_flushes == 2);
    printf("catalog piggyback: asleep writes=0, "
           "wake writes=1\n");

    puts("Books catalog service: debounce passes");
    return 0;
}
