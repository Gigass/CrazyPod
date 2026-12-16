#ifndef CRAZYPOD_BOOK_COVER_H
#define CRAZYPOD_BOOK_COVER_H

#include <stdbool.h>

#include "lvgl.h"

/* Render path: LRU lookup only, never touches the disk.
 * A miss (or a cover that failed to decode) returns NULL
 * and the caller draws its placeholder; the background
 * cover service loads the cover and asks for a re-render. */
const lv_image_dsc_t *crazypod_book_cover_get(
    int book_index, int max_width, int max_height);

/* True when the book has a cover file that is neither in
 * the LRU nor known to fail decoding, so a background
 * load would do useful work. Cheap and disk-free. */
bool crazypod_book_cover_needs_load(int book_index);

/* Background service only: read the .thumb (or decode
 * the cover once and store the thumbnail) into the LRU.
 * True when a cover newly became available, so the
 * caller can re-render a visible placeholder. */
bool crazypod_book_cover_load(int book_index);

/* Neighbor positions to prefetch around a selection, in
 * load order: nearest first, the scroll direction wins
 * each distance (+1,-1,+2,-2,+3,-3 going forward).
 * Positions outside [0, count) are skipped. Returns how
 * many positions were written to out. */
int crazypod_book_cover_prefetch_order(
    int center, int direction, int count,
    int *out, int capacity);

#endif
