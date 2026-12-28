#ifndef CRAZYPOD_BOOKS_H
#define CRAZYPOD_BOOKS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "file.h"

#define CRAZYPOD_BOOKMARK_NONE UINT32_MAX
/* Bookmarks kept per book. Toggling a new page past
 * this cap reports CRAZYPOD_BOOKMARK_TOGGLE_FULL
 * instead of evicting an older bookmark. */
#define CRAZYPOD_BOOK_BOOKMARKS_MAX 16

/* Reader page geometry, shared by pagination and rendering.
 * Pagination must fit above the toolbar even while it is
 * visible, so a whole line that does not fit moves to the
 * next page instead of being clipped under the toolbar. */
#define CRAZYPOD_READER_TEXT_Y 36
#define CRAZYPOD_READER_TOOLBAR_Y 206
#define CRAZYPOD_READER_TEXT_HEIGHT \
    (CRAZYPOD_READER_TOOLBAR_Y - CRAZYPOD_READER_TEXT_Y)
/* Visual line height per font size (small, default,
 * large): the text area holds 11/10/8 lines. An
 * illustration reserves a fixed block of lines (the
 * image alone; no "[图：alt]" line is shown under
 * it, the figcaption body text follows the block as
 * ordinary text) so pagination never depends on the
 * decoded image's aspect ratio; the image is fitted
 * into the block's pixel box. */
static inline int crazypod_reader_line_height(int font_size)
{
    static const int heights[] = { 15, 17, 21 };

    return heights[font_size < 0 ? 0 :
                   font_size > 2 ? 2 : font_size];
}
static inline int crazypod_reader_image_block_lines(
    int font_size)
{
    static const int lines[] = { 6, 5, 4 };

    return lines[font_size < 0 ? 0 :
                 font_size > 2 ? 2 : font_size];
}
/* Decoded illustration box, centered inside the
 * 300 px text column (x = 40 on the 320 px screen).
 * The height fits the shortest image block (large
 * font, 4 lines * 21 px = 84) so the reader
 * never transform-scales the bitmap: LVGL's image
 * transform garbles RGB565 sources in this build
 * (verified in the simulator), so every font size
 * draws the decoded pixels 1:1, vertically centered
 * in the block. */
#define CRAZYPOD_READER_IMAGE_MAX_WIDTH 240
#define CRAZYPOD_READER_IMAGE_MAX_HEIGHT 80

enum crazypod_book_format {
    CRAZYPOD_BOOK_TXT,
    CRAZYPOD_BOOK_MARKDOWN,
    CRAZYPOD_BOOK_EPUB,
};

struct crazypod_book {
    char path[MAX_PATH];
    char title[96];
    char author[96];
    enum crazypod_book_format format;
    uint32_t size;
    uint32_t content_size;
    uint32_t mtime;
    uint32_t progress;
    /* First bookmark, or CRAZYPOD_BOOKMARK_NONE:
     * kept in sync with bookmarks[0] so single-
     * bookmark readers keep working. The full list
     * is sorted ascending, deduplicated, and holds
     * bookmark_count valid entries. */
    uint32_t bookmark;
    uint32_t bookmarks[CRAZYPOD_BOOK_BOOKMARKS_MAX];
    uint8_t bookmark_count;
    bool favorite;
    bool details_loaded;
    bool probe_failed;
    /* Package prepare failed once (damaged or
     * encrypted): chapter lists render from this
     * flag instead of re-extracting the package on
     * every frame. A rescan retries. */
    bool prepare_failed;
};

typedef void (*crazypod_book_progress_callback)(
    int percent, const char *stage, void *context);

void crazypod_books_init(void);
/* The persisted catalog is not read during platform
 * init; reading progress is. Entering Books calls this
 * first: true when the catalog was loaded (or already
 * was), false when the caller must fall back to the
 * scanning loading page. */
bool crazypod_books_ensure_catalog(void);
void crazypod_books_scan(void);
bool crazypod_books_scan_needed(void);
void crazypod_books_invalidate_scan(void);
int crazypod_books_count(void);
const struct crazypod_book *crazypod_book_get(int index);
int crazypod_books_recent_index(void);
/* True when the most recent book has a saved position
 * to continue from (the Books menu Continue row). */
bool crazypod_books_has_continue(void);
int crazypod_books_recent_count(void);
int crazypod_books_recent_at(int position);
int crazypod_books_favorite_count(void);
int crazypod_books_favorite_at(int position);
/* The one illustration a page carries, if any. The
 * placeholder text stays inside the page text at
 * [text_before, text_before + placeholder_len) only
 * as the split point (it is never rendered); the
 * renderer splits the page around it and shows the
 * image plus the following figcaption body text.
 * `offset` is the placeholder's virtual book offset
 * (the image cache key), `chapter`/`image_index`
 * locate the image file in the EPUB layer, and
 * `pre_lines`/`block_lines` are the text lines before
 * the image block and the lines the block (image
 * only) reserves in this page's line budget. */
struct crazypod_book_page_image {
    bool present;
    int chapter;
    int image_index;
    uint32_t offset;
    uint16_t placeholder_len;
    uint16_t text_before;
    uint8_t pre_lines;
    uint8_t block_lines;
};
bool crazypod_book_read_page(int index, uint32_t offset,
                             char *text, size_t size,
                             uint32_t *next_offset);
bool crazypod_book_read_page_ex(
    int index, uint32_t offset, char *text, size_t size,
    uint32_t *next_offset,
    struct crazypod_book_page_image *image);
/* Page starts immediately before offset, ascending, at
 * most capacity of them, found by paginating forward
 * from the chapter (or book) start. Lets the reader
 * step back one page at a time even when its in-memory
 * history is empty (resume, or flipping back further
 * than the history reaches). */
bool crazypod_book_previous_pages(int index, uint32_t offset,
                                  uint32_t *starts,
                                  int capacity, int *count);
bool crazypod_book_set_progress(int index, uint32_t offset);
/* Whole-book display percent (0..100) for a stored
 * offset. The one calculation behind the library,
 * Continue, bookmark and reader-toolbar
 * percents, so they always agree. EPUB offsets are
 * weighted by extracted chapter sizes plus illustration
 * blocks (see crazypod_book_progress.h); plain text is
 * offset over file size. Rounded to nearest; 0 only
 * before starting, 100 only at the end. */
int crazypod_book_progress_percent(int index,
                                   uint32_t offset);
bool crazypod_books_progress_dirty(void);
bool crazypod_books_flush_progress(void);
/* Catalog (probed title/author) persistence is
 * debounced: probes only mark it dirty instead of
 * rewriting the whole file per book. The background
 * service flushes it when idle, and leaving the books
 * pages, lock, screen-off and shutdown flush it through
 * crazypod_books_flush_progress above. */
bool crazypod_books_catalog_dirty(void);
bool crazypod_books_flush_catalog(void);
/* Periodic checkpoint: same rotation, no fsync. The
 * durable flush above still syncs the latest position. */
bool crazypod_books_checkpoint_progress(void);
enum crazypod_bookmark_toggle_result {
    CRAZYPOD_BOOKMARK_TOGGLE_FAILED,
    CRAZYPOD_BOOKMARK_TOGGLE_ADDED,
    CRAZYPOD_BOOKMARK_TOGGLE_REMOVED,
    /* The book already holds the maximum number of
     * bookmarks and this page is not one of them;
     * nothing changed and nothing was saved. */
    CRAZYPOD_BOOKMARK_TOGGLE_FULL,
};
/* Add offset as a bookmark, or remove it when it
 * already is one; other bookmarks are untouched.
 * The change is saved durably before returning
 * ADDED/REMOVED, and rolled back on save failure. */
enum crazypod_bookmark_toggle_result
crazypod_book_toggle_bookmark_ex(int index, uint32_t offset);
bool crazypod_book_toggle_bookmark(int index, uint32_t offset);
bool crazypod_book_has_bookmark(int index, uint32_t offset);
bool crazypod_book_toggle_favorite(int index);
bool crazypod_book_probe(int index);
bool crazypod_book_is_prepared(int index);
bool crazypod_book_prepare(int index);
bool crazypod_book_prepare_with_progress(
    int index, crazypod_book_progress_callback callback, void *context);
/* True when opening at offset needs no chapter
 * extraction (plain text, or the EPUB chapter is
 * already cached), so the reader can open at once
 * instead of behind the loading page. */
bool crazypod_book_offset_ready(int index, uint32_t offset);
/* One first-pages extraction slice (one chapter), for
 * the asynchronous opening flow. */
bool crazypod_book_first_pages_step(
    uint32_t offset, uint32_t *ready_bytes, bool *done);
/* Background extraction slice; true while work remains. */
bool crazypod_books_background_step(void);
bool crazypod_books_background_pending(void);
int crazypod_book_chapter_count(int index);
bool crazypod_book_chapter_get(int index, int chapter,
                               char *title, size_t title_size,
                               uint32_t *offset);
bool crazypod_book_delete(int index);
int crazypod_books_font_size(void);
int crazypod_books_theme(void);
bool crazypod_books_set_font_size(int value);
bool crazypod_books_set_theme(int value);

#endif
