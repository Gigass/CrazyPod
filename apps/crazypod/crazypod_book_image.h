#ifndef CRAZYPOD_BOOK_IMAGE_H
#define CRAZYPOD_BOOK_IMAGE_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#include "crazypod_books.h"

/* Decoded EPUB illustrations for the reader page.
 *
 * Three slots hold the current, next and previous
 * page images (288x120 RGB565 each, ~67.5 KiB per
 * slot, ~203 KiB of BSS in total). Rendering only
 * looks up the cache; the background service decodes
 * one image per slice after input settles, so page
 * turns never wait on a decode. A failed decode is
 * remembered in its slot and not retried while the
 * page is retained; the placeholder caption shows
 * in the same box instead.
 *
 * JPEG and BMP go through the existing resize
 * decoders (IDCT downsampling for JPEG), PNG through
 * the streaming decoder in crazypod_png.c. GIF, SVG,
 * WebP and interlaced PNG are unsupported and fail
 * to the placeholder. */

/* Cache-only lookup for rendering. NULL on a miss or
 * a known decode failure. */
const lv_image_dsc_t *crazypod_book_image_get(
    int book_index, uint32_t offset);

/* True when this page image is neither cached nor
 * known to fail, so a background load would help. */
bool crazypod_book_image_needs_load(
    int book_index, uint32_t offset);

/* Background service only: resolve the image file
 * (extracting it from the archive for zip books) and
 * decode it into a slot. True when the image newly
 * became available. */
bool crazypod_book_image_load(
    int book_index,
    const struct crazypod_book_page_image *image);

/* Pin the retained page images (current/next/previous
 * offsets of one book) against eviction; everything
 * else becomes evictable in LRU order. Cheap and
 * disk-free; call whenever the retained set changes. */
void crazypod_book_image_retain(
    int book_index, const uint32_t *offsets, int count);

#endif
