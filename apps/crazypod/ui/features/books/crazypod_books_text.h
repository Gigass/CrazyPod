#ifndef CRAZYPOD_BOOKS_TEXT_H
#define CRAZYPOD_BOOKS_TEXT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Pure text helpers for the Books list and reader.
 * They only inspect page text pagination already
 * produced; they never change offsets, so stored
 * reading progress is unaffected. */

/* Chapter number shown in list subtitles: the
 * 1-based position in the chapter list, derived
 * from the stored virtual offset alone. Reading
 * the chapter table here would prepare (unzip)
 * the book inside row rendering. */
unsigned crazypod_books_text_chapter_number(
    uint32_t progress, uint32_t chapter_stride);

/* Visual line slots `length` bytes of page text
 * occupy at `font_size`, using the same advance
 * rules as pagination. `exact` (when non-NULL) is
 * false when the text contains characters whose
 * advance pagination knows more precisely than
 * this helper (ASCII letters and digits), so a
 * caller that positions following text by this
 * count can fall back instead of risking overlap. */
int crazypod_books_text_visual_lines(
    const char *text, size_t length, int font_size,
    bool *exact);

struct crazypod_book_heading {
    bool present;
    /* Byte span of the heading line itself, without
     * its trailing newline. */
    size_t start;
    size_t end;
    /* Visual line slots before the heading line,
     * including a blank line in front of it. */
    int lines_before;
    bool blank_before;
};

/* Find the first chapter-heading line in page text.
 * Extraction marks headings only by shape: no
 * paragraph indent, a blank line before (or the
 * start of the page), a short line, and an
 * indented paragraph after. A "第X章" / "Chapter N"
 * line qualifies on its pattern alone. A heading
 * deep in the page is only reported when the text
 * before it has exact visual-line counts. */
bool crazypod_books_text_find_heading(
    const char *text, int font_size,
    struct crazypod_book_heading *heading);

/* Length of the figcaption line at the start of
 * the text following an illustration, or 0 when
 * that text does not look like a caption (an
 * indented or long first line is body text). */
size_t crazypod_books_text_caption_length(
    const char *text);

/* Split `text` around its chapter heading into
 * before/heading/after segment buffers. Render
 * only: pagination and stored offsets never see
 * this. False when there is no heading line or a
 * segment does not fit its buffer. */
bool crazypod_books_text_split_heading(
    const char *text, int font_size,
    char *before, size_t before_capacity,
    char *heading_text, size_t heading_capacity,
    char *after, size_t after_capacity,
    struct crazypod_book_heading *heading);

bool crazypod_books_text_is_blank(const char *text);

/* Caption gray, one step darker than the usual
 * secondary gray: 82% ink over the page color
 * instead of about 60%, so it stays clearly
 * readable on every page theme while still
 * reading as secondary to the body. The caption
 * gets its own label in this color. */
uint32_t crazypod_books_text_caption_color(
    uint32_t ink_color, uint32_t page_color);

/* Split the text following an illustration into
 * its figcaption line and the body after it.
 * `blank_lines` counts paragraph breaks before
 * the caption, which the caller keeps as empty
 * line slots. False when there is no caption or
 * a segment does not fit its buffer. */
bool crazypod_books_text_split_caption(
    const char *text,
    char *caption, size_t caption_capacity,
    char *rest, size_t rest_capacity,
    int *blank_lines);

#endif
