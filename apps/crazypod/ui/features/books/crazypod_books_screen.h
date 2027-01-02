#ifndef CRAZYPOD_BOOKS_SCREEN_H
#define CRAZYPOD_BOOKS_SCREEN_H

#include <stdint.h>

#include "lvgl.h"

#include "../../../crazypod_books.h"

/* `image` is the page illustration pagination found
 * (NULL or present=false for a plain text page) and
 * `image_pixels` its decoded pixels from the image
 * cache, or NULL while it loads (an empty box holds
 * the space so the layout never moves when the image
 * lands) or after a failure (`image_failed`: no box
 * and no "[图：alt]" text, the following figcaption
 * body text closes up under the preceding text). */
void crazypod_books_screen_render_reader(
    lv_obj_t *content, int book_index, uint32_t page_offset,
    const char *page_text,
    const struct crazypod_book_page_image *image,
    const lv_image_dsc_t *image_pixels, bool image_failed,
    uint32_t page_color, uint32_t ink_color,
    bool toolbar_visible);
/* The reader surface persists between page turns so a
 * turn updates it in place; a full render resets it
 * before cleaning the content it lives in. */
bool crazypod_books_screen_reader_attached(lv_obj_t *parent);
void crazypod_books_screen_reset_reader(void);
void crazypod_books_screen_render_stats(lv_obj_t *content);
void crazypod_books_screen_render_info(lv_obj_t *content,
                                       int book_index);

#endif
