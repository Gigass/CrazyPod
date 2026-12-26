#ifndef CRAZYPOD_EPUB_PARSER_H
#define CRAZYPOD_EPUB_PARSER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool crazypod_epub_join_path(
    char *output, size_t size, const char *left, const char *right);
int crazypod_epub_ascii_lower(int value);
bool crazypod_epub_ascii_equal(
    const char *left, const char *right);
const char *crazypod_epub_find_start_tag(
    const char *cursor, const char *local_name);
/* End of the tag starting at cursor: the first '>'
 * outside a quoted attribute value, so a value like
 * alt="a > b" or href="chapter>1.xhtml" does not
 * truncate the tag. NULL when unterminated. */
const char *crazypod_epub_find_tag_end(const char *cursor);
bool crazypod_epub_token_contains(
    const char *tokens, const char *wanted);
bool crazypod_epub_resolve_href(
    char *output, size_t size, const char *root,
    const char *directory, const char *href);
bool crazypod_epub_extract_attribute(
    const char *start, const char *end, const char *name,
    char *output, size_t size);
void crazypod_epub_directory_of(
    char *directory, size_t size, const char *path);
/* Reader illustration formats the decoders support,
 * by file name: JPEG, PNG and BMP. Everything else
 * (GIF, SVG, WebP, no extension, ...) is classified
 * hidden at extraction and never displayed. */
bool crazypod_epub_image_name_supported(const char *path);
/* Adam7 probe over the first 29 bytes of a PNG file
 * (signature + IHDR): true only for a well-formed
 * header whose interlace byte is 1. The streaming
 * decoder rejects interlaced PNGs, so they are
 * classified hidden instead of failing at display. */
bool crazypod_epub_png_header_interlaced(
    const uint8_t *header, size_t size);
/* Decorative-image classification for reader
 * illustrations: chapter-title banners, volume title
 * art, divider rules, publisher logos and tiny icons
 * hide so only real illustrations (body art, maps,
 * plates) reach the page. Combines the file name, alt
 * text, position in the chapter text (placeholder
 * offset; near zero is the chapter head) and the
 * probed pixel size (0 when unknown). Conservative:
 * an image that looks like an illustration shows
 * unless its geometry is a rule/icon, and unknown
 * cases show. */
bool crazypod_epub_image_decorative(
    const char *path, const char *alt,
    uint32_t offset, int width, int height);
/* Strong decorative name/alt alone (logo, divider,
 * chapter-title art, ...): hides at any pixel size,
 * so extraction need not probe the image file. */
bool crazypod_epub_image_name_decorative(
    const char *path, const char *alt);

#endif
