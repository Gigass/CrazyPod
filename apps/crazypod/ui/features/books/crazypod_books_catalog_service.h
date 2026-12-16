#ifndef CRAZYPOD_BOOKS_CATALOG_SERVICE_H
#define CRAZYPOD_BOOKS_CATALOG_SERVICE_H

#include <stdbool.h>

/* Catalog persistence for the books feature. Probes
 * only mark the catalog dirty; this service coalesces
 * the whole-file rewrite until it has been dirty and
 * input has been quiet long enough, so library
 * scrolling never pays for it. */

void crazypod_books_catalog_service_note_input(long now);

/* Coalesced catalog write. True when a write ran. */
bool crazypod_books_catalog_service_flush(long now);

bool crazypod_books_catalog_service_pending(void);
int crazypod_books_catalog_service_wait_ticks(long now);

#endif
