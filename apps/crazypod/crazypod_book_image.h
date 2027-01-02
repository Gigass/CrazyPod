#ifndef CRAZYPOD_BOOK_IMAGE_H
#define CRAZYPOD_BOOK_IMAGE_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#include "crazypod_books.h"

/* Decoded EPUB illustrations for the reader page.
 *
 * Two slots hold the current and next page images
 * (240x80 RGB565 each, ~37.5 KiB per slot, ~75 KiB
 * of BSS in total). Rendering only looks up the
 * cache; the background service decodes one image
 * per slice after input settles, so page turns never
 * wait on a decode. A failed decode is remembered in
 * its slot and not retried while the page is
 * retained; the renderer then shows no image and no
 * placeholder box, just the surrounding text.
 *
 * JPEG and BMP go through the existing resize
 * decoders (IDCT downsampling for JPEG), PNG through
 * the streaming decoder in crazypod_png.c. GIF, SVG,
 * WebP and interlaced PNG are classified hidden at
 * extraction and never reach the decoder. */

/* Cache-only lookup for rendering. NULL on a miss or
 * a known decode failure. */
const lv_image_dsc_t *crazypod_book_image_get(
    int book_index, uint32_t offset);

/* True when this page image is neither cached nor
 * known to fail, so a background load would help. */
bool crazypod_book_image_needs_load(
    int book_index, uint32_t offset);

/* True when this page image is a remembered decode
 * failure, so the renderer drops the image block
 * instead of holding a loading placeholder box. */
bool crazypod_book_image_failed(
    int book_index, uint32_t offset);

/* Background service only: resolve the image file
 * (extracting it from the archive for zip books) and
 * decode it into a slot. True when the image newly
 * became available. */
bool crazypod_book_image_load(
    int book_index,
    const struct crazypod_book_page_image *image);

/* Pin the retained page images (current/next
 * offsets of one book) against eviction; everything
 * else becomes evictable in LRU order. Cheap and
 * disk-free; call whenever the retained set changes. */
void crazypod_book_image_retain(
    int book_index, const uint32_t *offsets, int count);

#endif
