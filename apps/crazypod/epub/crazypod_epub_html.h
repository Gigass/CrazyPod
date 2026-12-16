#ifndef CRAZYPOD_EPUB_HTML_H
#define CRAZYPOD_EPUB_HTML_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

int crazypod_epub_html_decode_entity(const char *entity, char *output);
const char *crazypod_epub_html_find_ascii(const char *text,
                                          const char *needle);
bool crazypod_epub_html_copy_markup_text(char *output, size_t size,
                                         const char *start,
                                         const char *end);
/* One embedded image found in the chapter: `offset` is
 * the byte offset of its "[图：alt]" placeholder in the
 * extracted text, `href` the raw (entity-decoded)
 * src/xlink:href value ("" when the tag has no usable
 * source), `alt` the placeholder caption ("" when the
 * placeholder is a bare "[图]"). The text itself is
 * unchanged whether or not a callback is given, so
 * reading offsets never depend on images. */
typedef void (*crazypod_epub_html_image_callback)(
    uint32_t offset, const char *href, const char *alt,
    void *context);
/* Appends the chapter's plain text; *written (if given)
 * receives the bytes actually written, even on failure. */
bool crazypod_epub_html_append_text(
    const char *path, int output_fd, bool separator_before,
    uint32_t *written);
bool crazypod_epub_html_append_text_ex(
    const char *path, int output_fd, bool separator_before,
    uint32_t *written,
    crazypod_epub_html_image_callback image_callback,
    void *image_context);

#endif
