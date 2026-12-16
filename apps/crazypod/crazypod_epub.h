#ifndef CRAZYPOD_EPUB_H
#define CRAZYPOD_EPUB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Virtual reader offsets: chapter * stride + offset in
 * that chapter's extracted text. Chapters extract lazily,
 * so offsets must not depend on other chapters' sizes. */
#define CRAZYPOD_EPUB_CHAPTER_STRIDE (4u * 1024u * 1024u)

typedef void (*crazypod_epub_progress_callback)(
    int percent, const char *stage, void *context);

void crazypod_epub_set_progress_callback(
    crazypod_epub_progress_callback callback, void *context);
bool crazypod_epub_probe(const char *epub_path,
                         uint32_t source_size,
                         uint32_t source_mtime,
                         char *title, size_t title_size,
                         char *author, size_t author_size,
                         char *cover_path, size_t cover_path_size);
bool crazypod_epub_prepare(const char *epub_path,
                           uint32_t source_size,
                           uint32_t source_mtime,
                           char *text_path,
                           size_t text_path_size,
                           uint32_t *text_size);
/* Extract one chapter's text if needed (priority path when
 * the reader reaches unprepared content). */
bool crazypod_epub_ensure_chapter(
    int chapter, char *text_path, size_t text_path_size,
    uint32_t *text_size);
/* Extract chapters from the one containing offset until at
 * least byte_count readable bytes follow it (first pages). */
bool crazypod_epub_ensure_range(
    uint32_t offset, uint32_t byte_count);
/* One slice of ensure_range: extract a single chapter
 * toward byte_count readable bytes from offset, so the
 * caller can yield to the UI between chapters. Sets
 * *done when enough is ready (or chapters run out).
 * A new offset restarts the slice state. */
bool crazypod_epub_first_pages_step(
    uint32_t offset, uint32_t byte_count,
    uint32_t *ready_bytes, bool *done);
/* Point the background pass at the reading position: it
 * only pre-extracts that chapter and the next one. */
void crazypod_epub_background_anchor(uint32_t offset);
/* One background slice: extract the next pending chapter
 * inside the anchored window. True while more remain. */
bool crazypod_epub_background_step(void);
bool crazypod_epub_background_pending(void);
void crazypod_epub_text_path(const char *epub_path,
                             char *text_path,
                             size_t text_path_size);
int crazypod_epub_chapter_count(void);
bool crazypod_epub_chapter_get(int index, char *title,
                               size_t title_size, uint32_t *offset);
void crazypod_epub_book_info(char *title, size_t title_size,
                             char *author, size_t author_size,
                             char *cover_path, size_t cover_path_size);
void crazypod_epub_remove_cache(const char *epub_path);
/* One embedded illustration in an extracted chapter.
 * `offset` is the placeholder's byte offset inside the
 * chapter text, `placeholder_len` its byte length there,
 * and `path` the package-relative image file (empty for
 * external or source-less references). `hidden` marks
 * illustrations the reader cannot show (external,
 * GIF/SVG/WebP/other formats, interlaced PNG): the
 * placeholder bytes stay in the chapter text so stored
 * reading offsets never move, but pagination skips
 * them without reserving space or leaving "[图]" text.
 * At most CRAZYPOD_EPUB_IMAGE_MAX_PER_CHAPTER are
 * reported; further placeholders stay plain text. */
#define CRAZYPOD_EPUB_IMAGE_MAX_PER_CHAPTER 128
struct crazypod_epub_image {
    uint32_t offset;
    uint16_t placeholder_len;
    bool hidden;
    char path[160];
};
/* Images of an ensured chapter, ascending by offset.
 * The array is cached and stays valid until another
 * chapter (or book) is queried. Returns the count. */
int crazypod_epub_chapter_images(
    int chapter, const struct crazypod_epub_image **images);
/* Filesystem path for a package-relative image of the
 * prepared book, extracting it from the archive first
 * for zip books. Directory books read in place. */
bool crazypod_epub_image_file(
    const char *package_path, char *path, size_t path_size);
/* Drop in-memory directory/prepared caches (after USB). */
void crazypod_epub_forget_cached_state(void);
bool crazypod_epub_directory_is_book(const char *epub_path);
bool crazypod_epub_remove_directory_book(const char *epub_path);

#endif
