#include "config.h"

#ifdef IPOD_6G

#include "kernel.h"
#include "storage.h"

#include "../../../crazypod_books.h"
#include "crazypod_books_catalog_service.h"

/* Catalog writes coalesce: flush once the details have
 * been dirty this long and input has been quiet, or
 * immediately when leaving the books pages. */
#define CATALOG_IDLE_TICKS (2 * HZ)
#define CATALOG_QUIET_TICKS HZ

static long last_input_tick;
static bool input_seen;
static long catalog_dirty_since;
static bool catalog_dirty_seen;

void crazypod_books_catalog_service_note_input(long now)
{
    last_input_tick = now;
    input_seen = true;
}

bool crazypod_books_catalog_service_flush(long now)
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
    /* The catalog is a rebuildable cache: never wake a
     * sleeping HDD just to write it. It rides the next
     * natural wake (the reader's prefetch batch calls
     * this again while the disk is spinning) or the
     * flush on leaving the books pages. */
    if(!storage_disk_is_active() &&
       !storage_get_ssd_mode())
        return false;
    (void)crazypod_books_flush_catalog();
    /* Success clears the dirty flag; a failed write
     * retries after another idle period, not per tick. */
    catalog_dirty_since = now;
    catalog_dirty_seen = crazypod_books_catalog_dirty();
    return true;
}

bool crazypod_books_catalog_service_pending(void)
{
    return crazypod_books_catalog_dirty();
}

int crazypod_books_catalog_service_wait_ticks(long now)
{
    long due;
    long remaining;

    if(!crazypod_books_catalog_dirty())
        return 60 * HZ;
    due = catalog_dirty_seen
        ? catalog_dirty_since + CATALOG_IDLE_TICKS
        : now + 1;
    if(input_seen &&
       TIME_BEFORE(due, last_input_tick + CATALOG_QUIET_TICKS))
        due = last_input_tick + CATALOG_QUIET_TICKS;
    remaining = due - now;
    if(remaining < 1)
        remaining = 1;
    /* Due but waiting for a natural wake: recheck at a
     * slow cadence instead of spinning the main loop. */
    if(!storage_disk_is_active() &&
       !storage_get_ssd_mode() &&
       remaining < 5 * HZ)
        remaining = 5 * HZ;
    if(remaining > 60 * HZ)
        remaining = 60 * HZ;
    return (int)remaining;
}

#endif
