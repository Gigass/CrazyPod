#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "dir.h"
#include "crazypod_books.h"
#include "crazypod_epub.h"

#define CATALOG_PATH "/.crazypod/books/catalog.bin"
#define CATALOG_TEMP "/.crazypod/books/catalog.tmp"
#define LIBRARY_PATH "/.crazypod/books/library.bin"
#define LIBRARY_TEMP "/.crazypod/books/library.tmp"
#define LIBRARY_BACKUP "/.crazypod/books/library.bak"

struct test_file {
    /* The version 3 state record is 5,664 bytes;
     * the catalog and book text stay far below. */
    unsigned char data[8192];
    size_t size;
    bool exists;
};

struct open_file {
    struct test_file *file;
    size_t offset;
};

struct crazypod_books_test_directory {
    int next;
    bool plain;
};

static struct test_file catalog;
static struct test_file temporary;
static struct test_file library;
static struct test_file library_temporary;
static struct test_file library_backup;
static struct test_file book_text;
static int probe_call_count;
static int prepare_call_count;
static int catalog_write_count;
static int fsync_call_count;
static struct open_file handles[4];
static struct crazypod_books_test_directory books_directory;
static struct DIRENT book_entry;
static int directory_open_count;

static struct test_file *test_file_at(const char *path)
{
    if(strcmp(path, CATALOG_PATH) == 0)
        return &catalog;
    if(strcmp(path, CATALOG_TEMP) == 0)
        return &temporary;
    if(strcmp(path, LIBRARY_PATH) == 0)
        return &library;
    if(strcmp(path, LIBRARY_TEMP) == 0)
        return &library_temporary;
    if(strcmp(path, LIBRARY_BACKUP) == 0)
        return &library_backup;
    if(strcmp(path, "/cache/book.txt") == 0)
        return &book_text;
    return NULL;
}

int books_test_open(const char *path, int flags, ...)
{
    struct test_file *file = test_file_at(path);
    int i;

    (void)flags;
    if(file == NULL || (!file->exists && !(flags & O_CREAT)))
        return -1;
    if(flags & O_CREAT)
        file->exists = true;
    if(flags & O_TRUNC)
        file->size = 0;
    for(i = 0; i < 4; ++i) {
        if(handles[i].file == NULL) {
            handles[i].file = file;
            handles[i].offset = 0;
            return i;
        }
    }
    return -1;
}

ssize_t books_test_read(int fd, void *data, size_t size)
{
    struct open_file *handle = &handles[fd];
    size_t available = handle->file->size - handle->offset;

    if(size > available)
        size = available;
    memcpy(data, handle->file->data + handle->offset, size);
    handle->offset += size;
    return (ssize_t)size;
}

ssize_t books_test_write(int fd, const void *data, size_t size)
{
    struct open_file *handle = &handles[fd];

    assert(handle->offset + size <= sizeof(handle->file->data));
    memcpy(handle->file->data + handle->offset, data, size);
    handle->offset += size;
    if(handle->file->size < handle->offset)
        handle->file->size = handle->offset;
    return (ssize_t)size;
}

off_t books_test_lseek(int fd, off_t offset, int origin)
{
    (void)origin;
    handles[fd].offset = (size_t)offset;
    return offset;
}

off_t filesize(int fd)
{
    return (off_t)handles[fd].file->size;
}

int books_test_close(int fd)
{
    handles[fd].file = NULL;
    handles[fd].offset = 0;
    return 0;
}

int books_test_fsync(int fd)
{
    (void)fd;
    ++fsync_call_count;
    return 0;
}

int books_test_rename(const char *from, const char *to)
{
    struct test_file *source = test_file_at(from);
    struct test_file *target = test_file_at(to);

    if(source == NULL || target == NULL || !source->exists)
        return -1;
    if(strcmp(to, CATALOG_PATH) == 0)
        ++catalog_write_count;
    *target = *source;
    memset(source, 0, sizeof(*source));
    return 0;
}

int books_test_remove(const char *path)
{
    struct test_file *file = test_file_at(path);

    if(file == NULL || !file->exists)
        return -1;
    memset(file, 0, sizeof(*file));
    return 0;
}

DIR *opendir(const char *path)
{
    if(strcmp(path, "/Books") != 0 &&
       strcmp(path, "/Books/Plain") != 0)
        return NULL;
    ++directory_open_count;
    books_directory.next = 0;
    books_directory.plain = strcmp(path, "/Books/Plain") == 0;
    return &books_directory;
}

struct DIRENT *readdir(DIR *directory)
{
    static const char *const names[] = {
        "Novel.epub", "Series.epub", "Plain"
    };
    int index = directory->next++;

    if(directory->plain || index >= 3)
        return NULL;
    snprintf(book_entry.d_name, sizeof(book_entry.d_name),
             "%s", names[index]);
    return &book_entry;
}

struct dirinfo dir_get_info(DIR *directory, struct DIRENT *entry)
{
    struct dirinfo info = { 1234, 5678, 0 };

    (void)directory;
    if(strcmp(entry->d_name, "Novel.epub") != 0)
        info.attribute = ATTR_DIRECTORY;
    return info;
}

int closedir(DIR *directory)
{
    (void)directory;
    return 0;
}

int mkdir(const char *path)
{
    (void)path;
    return 0;
}

unsigned char *iso_decode_ex(
    const unsigned char *source, unsigned char *target,
    int codepage, int count, int target_size)
{
    (void)source;
    (void)codepage;
    (void)count;
    (void)target_size;
    return target;
}

void crazypod_epub_set_progress_callback(
    crazypod_epub_progress_callback callback, void *context)
{
    (void)callback;
    (void)context;
}

bool crazypod_epub_probe(
    const char *path, uint32_t size, uint32_t mtime,
    char *title, size_t title_size,
    char *author, size_t author_size)
{
    (void)size;
    (void)mtime;
    ++probe_call_count;
    if(strcmp(path, "/Books/Novel.epub") != 0)
        return false;
    snprintf(title, title_size, "Probed Novel");
    snprintf(author, author_size, "Probed Author");
    return true;
}

bool crazypod_epub_prepare(
    const char *path, uint32_t size, uint32_t mtime,
    char *text_path, size_t text_path_size, uint32_t *text_size)
{
    (void)size;
    (void)mtime;
    (void)text_path;
    ++prepare_call_count;
    if(strcmp(path, "/Books/Series.epub") == 0)
        return false;
    if(text_path_size > 0)
        snprintf(text_path, text_path_size, "/cache/book.txt");
    if(text_size != NULL)
        *text_size = 900;
    return true;
}

bool crazypod_epub_ensure_chapter(
    int chapter, char *text_path, size_t text_path_size,
    uint32_t *text_size)
{
    (void)chapter;
    if(text_path_size > 0)
        snprintf(text_path, text_path_size, "/cache/book.txt");
    if(text_size != NULL)
        *text_size = 900;
    return true;
}

bool crazypod_epub_offset_ready(uint32_t offset)
{
    (void)offset;
    return true;
}

bool crazypod_epub_first_pages_step(
    uint32_t offset, uint32_t byte_count,
    uint32_t *ready_bytes, bool *done)
{
    (void)offset;
    if(ready_bytes != NULL)
        *ready_bytes = byte_count;
    if(done != NULL)
        *done = true;
    return true;
}

void crazypod_epub_background_anchor(uint32_t offset)
{
    (void)offset;
}

bool crazypod_epub_background_step(void)
{
    return false;
}

bool crazypod_epub_background_pending(void)
{
    return false;
}

int crazypod_epub_chapter_count(void)
{
    return 1;
}

bool crazypod_epub_chapter_get(
    int index, char *title, size_t title_size, uint32_t *offset)
{
    (void)index;
    (void)title;
    (void)title_size;
    (void)offset;
    return false;
}

void crazypod_epub_book_info(
    char *title, size_t title_size,
    char *author, size_t author_size)
{
    if(title_size > 0)
        snprintf(title, title_size, "Cached Novel");
    if(author_size > 0)
        snprintf(author, author_size, "Author");
}

void crazypod_epub_remove_cache(const char *path)
{
    (void)path;
}

void crazypod_epub_forget_cached_state(void)
{
}

bool crazypod_epub_directory_is_book(const char *path)
{
    return strcmp(path, "/Books/Series.epub") == 0;
}

int crazypod_epub_chapter_images(
    int chapter, const struct crazypod_epub_image **images)
{
    (void)chapter;
    if(images != NULL)
        *images = NULL;
    return 0;
}

bool crazypod_epub_image_file(
    const char *package_path, char *path, size_t path_size)
{
    (void)package_path;
    (void)path;
    (void)path_size;
    return false;
}

bool crazypod_epub_remove_directory_book(const char *path)
{
    return crazypod_epub_directory_is_book(path);
}

static void put_u32(unsigned char *data, size_t offset,
                    uint32_t value)
{
    memcpy(data + offset, &value, sizeof(value));
}

static uint32_t get_u32(const unsigned char *data,
                        size_t offset)
{
    uint32_t value;

    memcpy(&value, data + offset, sizeof(value));
    return value;
}

/* Write a version 1/2 state record (1,312 bytes, one
 * bookmark) for Novel.epub as the main library file,
 * with the same FNV checksum the loader verifies. */
static void write_legacy_library(uint32_t version,
                                 uint32_t bookmark,
                                 uint32_t progress)
{
    uint32_t hash = 2166136261u;
    const char *path = "/Books/Novel.epub";
    size_t i;

    memset(&library, 0, sizeof(library));
    library.exists = true;
    library.size = 1312;
    put_u32(library.data, 0, 0x4350424bu);
    put_u32(library.data, 4, version);
    put_u32(library.data, 8, 1312);
    put_u32(library.data, 12, 1);
    put_u32(library.data, 16, 1000);
    put_u32(library.data, 20, 1);
    put_u32(library.data, 24, 0);
    for(i = 0; path[i] != '\0'; ++i) {
        hash ^= (unsigned char)path[i];
        hash *= 16777619u;
    }
    put_u32(library.data, 28, hash);
    put_u32(library.data, 32, progress);
    put_u32(library.data, 36, bookmark);
    put_u32(library.data, 40, 1);
    put_u32(library.data, 44, 999);
    hash = 2166136261u;
    for(i = 0; i < 1308; ++i) {
        hash ^= library.data[i];
        hash *= 16777619u;
    }
    for(i = 0; i < 4; ++i) {
        hash ^= 0;
        hash *= 16777619u;
    }
    put_u32(library.data, 1308, hash);
    library_backup.exists = false;
    library_temporary.exists = false;
}

int main(void)
{
    const struct crazypod_book *book;

    {
        int line;

        book_text.exists = true;
        for(line = 0; line < 45; ++line) {
            int written = snprintf(
                (char *)book_text.data + book_text.size,
                sizeof(book_text.data) - book_text.size,
                "line %02d pad pad pad\n", line);

            assert(written == 20);
            book_text.size += (size_t)written;
        }
        assert(book_text.size == 900);
    }
    crazypod_books_init();
    assert(crazypod_books_scan_needed());
    crazypod_books_scan();
    assert(catalog.exists);
    /* Novel.epub file plus Series.epub directory book; the
     * plain folder is recursed, the book folder is not. */
    assert(crazypod_books_count() == 2);
    assert(directory_open_count == 2);
    assert(strcmp(crazypod_book_get(1)->path,
                  "/Books/Series.epub") == 0);
    /* A deferred probe only marks the catalog dirty:
     * no whole-file rewrite per probe while scrolling.
     * The coalesced flush (without fsync) persists
     * title/author, so the next cold boot renders
     * the row with zero probes. */
    probe_call_count = 0;
    fsync_call_count = 0;
    catalog_write_count = 0;
    assert(!crazypod_books_catalog_dirty());
    assert(crazypod_book_probe(0));
    assert(probe_call_count == 1 && fsync_call_count == 0);
    assert(crazypod_books_catalog_dirty());
    assert(catalog_write_count == 0);
    assert(crazypod_books_flush_catalog());
    assert(!crazypod_books_catalog_dirty());
    assert(catalog_write_count == 1 &&
           fsync_call_count == 0);
    /* A second flush with nothing pending writes nothing. */
    assert(crazypod_books_flush_catalog());
    assert(catalog_write_count == 1);
    printf("catalog debounce: probe writes=0 flush"
           " writes=1\n");
    crazypod_books_init();
    /* The catalog load is deferred off the boot path:
     * init alone publishes no books, and entering Books
     * completes the load synchronously. */
    assert(crazypod_books_scan_needed());
    assert(crazypod_books_count() == 0);
    assert(crazypod_books_ensure_catalog());
    assert(!crazypod_books_scan_needed());
    book = crazypod_book_get(0);
    assert(book != NULL && book->details_loaded);
    assert(strcmp(book->title, "Probed Novel") == 0);
    assert(strcmp(book->author, "Probed Author") == 0);
    assert(crazypod_book_probe(0));
    assert(probe_call_count == 1);
    printf("catalog details: cold-boot probes=0\n");
    catalog_write_count = 0;
    assert(crazypod_book_prepare(0));
    assert(crazypod_book_get(0)->content_size == 900);
    assert(crazypod_book_is_prepared(0));
    /* Prepare also debounces instead of rewriting. */
    assert(crazypod_books_catalog_dirty());
    assert(catalog_write_count == 0);
    assert(crazypod_books_flush_catalog());
    assert(catalog_write_count == 1);

    /* Previous-page lookup paginates from the chapter
     * start and returns the exact page starts before an
     * offset, so stepping back never skips a page. */
    {
        char text[2048];
        uint32_t boundaries[8];
        uint32_t starts[64];
        uint32_t next = 0;
        int count = 0;
        int i;

        for(i = 0; i < 4; ++i) {
            boundaries[i] = next;
            assert(crazypod_book_read_page(
                0, next, text, sizeof(text), &next));
            assert(next > boundaries[i]);
        }
        assert(crazypod_book_previous_pages(
            0, boundaries[3], starts, 64, &count));
        assert(count == 3);
        for(i = 0; i < 3; ++i)
            assert(starts[i] == boundaries[i]);
        assert(!crazypod_book_previous_pages(
            0, 0, starts, 64, &count));
        assert(count == 0);
    }

    /* Rescan keeps the extracted size for the same book. */
    crazypod_books_scan();
    assert(crazypod_book_get(0)->content_size == 900);
    assert(crazypod_book_prepare(0));

    /* Page turns only mark progress dirty; the periodic
     * checkpoint rotates records without fsync, and the
     * durable flush afterwards still syncs once. */
    fsync_call_count = 0;
    assert(crazypod_book_set_progress(0, 42));
    assert(crazypod_books_progress_dirty());
    assert(!library.exists && fsync_call_count == 0);
    assert(crazypod_books_checkpoint_progress());
    assert(!crazypod_books_progress_dirty());
    assert(library.exists && fsync_call_count == 0);
    assert(crazypod_books_flush_progress());
    assert(fsync_call_count == 1);
    /* A second flush with nothing pending is a no-op. */
    assert(crazypod_books_flush_progress());
    assert(fsync_call_count == 1);

    /* The previous record is kept as a backup: a torn main
     * file falls back to it instead of losing progress. */
    assert(crazypod_book_set_progress(0, 84));
    assert(crazypod_books_flush_progress());
    assert(library_backup.exists);
    library.data[20] ^= 1;
    crazypod_books_init();
    assert(crazypod_books_ensure_catalog());
    assert(crazypod_books_count() == 2);
    assert(crazypod_book_get(0)->progress == 42);

    /* A complete temp file (crash before rename) is also
     * recovered when main and backup are both unusable. */
    assert(crazypod_book_set_progress(0, 126));
    assert(crazypod_books_flush_progress());
    library_temporary = library;
    library.data[20] ^= 1;
    library_backup.data[20] ^= 1;
    crazypod_books_init();
    assert(crazypod_books_ensure_catalog());
    assert(crazypod_books_count() == 2);
    assert(crazypod_book_get(0)->progress == 126);

    /* Crash mid-rotation of a bookmark save: main is
     * gone, backup holds the previous record and temp
     * the newest. The temp record must win even though
     * no page turn bumped the recent sequence. */
    assert(crazypod_book_toggle_bookmark(0, 42));
    library_temporary = library;
    library.exists = false;
    crazypod_books_init();
    assert(crazypod_books_ensure_catalog());
    assert(crazypod_books_count() == 2);
    assert(crazypod_book_get(0)->progress == 126);
    assert(crazypod_book_get(0)->bookmark == 42);
    printf("state rotation: bookmark temp record wins\n");

    /* Multiple bookmarks: adding keeps the others,
     * the list stays sorted, removing one page
     * leaves the rest, and the cap reports FULL
     * without changing or evicting anything. */
    assert(crazypod_book_get(0)->bookmark_count == 1);
    assert(crazypod_book_toggle_bookmark_ex(0, 84) ==
           CRAZYPOD_BOOKMARK_TOGGLE_ADDED);
    assert(crazypod_book_toggle_bookmark_ex(0, 0) ==
           CRAZYPOD_BOOKMARK_TOGGLE_ADDED);
    book = crazypod_book_get(0);
    assert(book->bookmark_count == 3);
    assert(book->bookmarks[0] == 0 &&
           book->bookmarks[1] == 42 &&
           book->bookmarks[2] == 84);
    assert(book->bookmark == 0);
    assert(crazypod_book_has_bookmark(0, 42));
    assert(!crazypod_book_has_bookmark(0, 43));
    assert(crazypod_book_toggle_bookmark_ex(0, 42) ==
           CRAZYPOD_BOOKMARK_TOGGLE_REMOVED);
    book = crazypod_book_get(0);
    assert(book->bookmark_count == 2);
    assert(book->bookmarks[0] == 0 &&
           book->bookmarks[1] == 84);
    {
        int i;

        for(i = 0; i < 14; ++i)
            assert(crazypod_book_toggle_bookmark_ex(
                       0, (uint32_t)(100 + i * 10)) ==
                   CRAZYPOD_BOOKMARK_TOGGLE_ADDED);
    }
    assert(crazypod_book_get(0)->bookmark_count ==
           CRAZYPOD_BOOK_BOOKMARKS_MAX);
    assert(crazypod_book_toggle_bookmark_ex(0, 240) ==
           CRAZYPOD_BOOKMARK_TOGGLE_FULL);
    assert(!crazypod_book_toggle_bookmark(0, 240));
    assert(crazypod_book_get(0)->bookmark_count ==
           CRAZYPOD_BOOK_BOOKMARKS_MAX);
    assert(crazypod_book_toggle_bookmark_ex(0, 100) ==
           CRAZYPOD_BOOKMARK_TOGGLE_REMOVED);
    assert(crazypod_book_toggle_bookmark_ex(0, 240) ==
           CRAZYPOD_BOOKMARK_TOGGLE_ADDED);
    /* The whole list survives a cold boot. */
    crazypod_books_init();
    assert(crazypod_books_ensure_catalog());
    book = crazypod_book_get(0);
    assert(book->bookmark_count ==
           CRAZYPOD_BOOK_BOOKMARKS_MAX);
    assert(book->bookmarks[0] == 0 &&
           book->bookmarks[1] == 84 &&
           book->bookmarks[15] == 240);
    assert(book->progress == 126);
    printf("multi-bookmarks: add/remove/full/reload pass\n");

    /* Legacy version 2 record: its single bookmark
     * (offset 0 is a real bookmark there) migrates
     * to a one-entry list, progress and favorite
     * carry over, and the file is rewritten as
     * version 3 through the usual rotation. */
    write_legacy_library(2, 0, 126);
    crazypod_books_init();
    assert(crazypod_books_ensure_catalog());
    book = crazypod_book_get(0);
    assert(book->bookmark_count == 1);
    assert(book->bookmarks[0] == 0 && book->bookmark == 0);
    assert(book->progress == 126 && book->favorite);
    assert(get_u32(library.data, 4) == 3);
    assert(library.size == 5664);
    assert(get_u32(library.data, 8) == 5664);
    /* Legacy version 1 record: bookmark 0 meant
     * "none", a real offset migrates as in v2. */
    write_legacy_library(1, 0, 42);
    crazypod_books_init();
    assert(crazypod_books_ensure_catalog());
    book = crazypod_book_get(0);
    assert(book->bookmark_count == 0);
    assert(book->bookmark == CRAZYPOD_BOOKMARK_NONE);
    assert(book->progress == 42);
    write_legacy_library(1, 84, 42);
    crazypod_books_init();
    assert(crazypod_books_ensure_catalog());
    book = crazypod_book_get(0);
    assert(book->bookmark_count == 1);
    assert(book->bookmarks[0] == 84);
    printf("legacy state: v1/v2 bookmark migration pass\n");

    /* A failed probe is cached, not retried per render. */
    probe_call_count = 0;
    assert(!crazypod_book_probe(1));
    assert(!crazypod_book_probe(1));
    assert(probe_call_count == 1);

    /* A failed prepare is cached too: chapter lists
     * render count/title per frame and must not
     * re-extract a damaged package each time. */
    prepare_call_count = 0;
    assert(crazypod_book_chapter_count(1) == 0);
    assert(crazypod_book_chapter_count(1) == 0);
    assert(!crazypod_book_prepare(1));
    assert(prepare_call_count == 1);
    printf("prepare failure: cached, calls=1\n");

    directory_open_count = 0;
    crazypod_books_init();
    assert(crazypod_books_ensure_catalog());
    assert(!crazypod_books_scan_needed());
    assert(crazypod_books_count() == 2);
    assert(directory_open_count == 0);
    book = crazypod_book_get(0);
    assert(book != NULL);
    assert(strcmp(book->path, "/Books/Novel.epub") == 0);
    assert(book->size == 1234 && book->mtime == 5678);
    assert(book->content_size == 900);

    /* Recents order is cached; a progress write must
     * invalidate it so the newest book moves to front. */
    assert(crazypod_books_recent_count() == 1);
    assert(crazypod_books_recent_index() == 0);
    assert(crazypod_books_recent_at(0) == 0);
    assert(crazypod_books_recent_at(1) == -1);
    assert(crazypod_books_recent_at(-1) == -1);
    assert(crazypod_books_has_continue());
    assert(crazypod_book_set_progress(1, 10));
    assert(crazypod_books_recent_count() == 2);
    assert(crazypod_books_recent_index() == 1);
    assert(crazypod_books_recent_at(0) == 1);
    assert(crazypod_books_recent_at(1) == 0);
    assert(crazypod_books_recent_at(2) == -1);
    assert(crazypod_book_set_progress(0, 126));
    assert(crazypod_books_recent_at(0) == 0);
    assert(crazypod_books_recent_at(1) == 1);

    catalog.data[0] ^= 1;
    crazypod_books_init();
    assert(crazypod_books_scan_needed());
    assert(!crazypod_books_ensure_catalog());
    assert(crazypod_books_scan_needed());
    assert(crazypod_books_count() == 0);
    crazypod_books_scan();

    crazypod_books_invalidate_scan();
    assert(crazypod_books_scan_needed());
    assert(!catalog.exists);
    assert(!crazypod_books_catalog_dirty());
    crazypod_books_init();
    assert(crazypod_books_scan_needed());
    assert(crazypod_books_count() == 0);

    puts("Books catalog: cold-boot reuse and USB invalidation pass");
    return 0;
}
