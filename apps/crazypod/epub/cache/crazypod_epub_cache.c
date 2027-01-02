#include "config.h"

#ifdef IPOD_6G

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "dir.h"
#include "file.h"

#include "crazypod_epub_cache.h"

#define EPUB_CACHE_MAGIC 0x43504550u
#define EPUB_INFO_MAGIC 0x43504549u
/* Version 9: the image sidecar (chNNN.img9) gains a
 * hidden flag for illustrations the reader cannot
 * show. Chapter text is
 * byte-identical to version 8 and reading progress
 * keeps its format and offsets; metadata/info records
 * re-probe once and chapters without a .img9 sidecar
 * re-extract once. */
#define EPUB_CACHE_VERSION 9u
/* Book metadata record version 10 stores only the
 * chapters the book has: header, chapter_count
 * records, checksum. Version 9 always stored all 384
 * chapter slots, so every prepare read, checksummed
 * and (on a cache miss) wrote 39,140 bytes even for a
 * 20-chapter book that needs 2,740. Load still accepts
 * version 9 (verifying its full checksum once); the
 * next save rewrites it as version 10. The info record
 * stays at version 9 so probing caches are not
 * invalidated by this change. This is a rebuildable
 * cache only; reading progress is untouched. */
#define EPUB_BOOK_CACHE_VERSION 10u

struct epub_cache_header_disk {
    uint32_t magic;
    uint32_t version;
    uint32_t source_size;
    uint32_t source_mtime;
    char source_path[MAX_PATH];
    uint32_t text_size;
    uint32_t chapter_count;
    char title[96];
    char author[96];
    /* Unused since covers stopped being displayed;
     * kept so v9 records keep their size and checksum
     * layout. Written empty, ignored on load. */
    char cover_path[MAX_PATH];
};

struct epub_info_disk {
    uint32_t magic;
    uint32_t version;
    uint32_t source_size;
    uint32_t source_mtime;
    char source_path[MAX_PATH];
    char title[96];
    char author[96];
    /* Unused since covers stopped being displayed;
     * kept so v9 records keep their size and checksum
     * layout. Written empty, ignored on load. */
    char cover_path[MAX_PATH];
    uint32_t checksum;
};

/* One record buffer for both record kinds, streamed
 * in pieces: the old whole-record statics held the
 * full 384-chapter table twice over (~39 KiB here
 * plus the caller's copy). Load/save copy fields out
 * before returning, so the two never coexist. */
static union {
    struct epub_cache_header_disk header;
    struct epub_info_disk info;
} record_disk;

static uint32_t hash_bytes(uint32_t hash, const void *data, size_t size)
{
    const unsigned char *bytes = data;
    size_t i;

    for(i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 16777619u;
    }
    return hash;
}

static uint32_t info_checksum(const struct epub_info_disk *info)
{
    return hash_bytes(
        2166136261u, info,
        offsetof(struct epub_info_disk, checksum));
}

static bool read_exact(int fd, void *buffer, size_t size)
{
    unsigned char *cursor = buffer;

    while(size > 0) {
        ssize_t count = read(fd, cursor, size);
        if(count <= 0)
            return false;
        cursor += count;
        size -= (size_t)count;
    }
    return true;
}

static bool write_exact(int fd, const void *buffer, size_t size)
{
    const unsigned char *cursor = buffer;

    while(size > 0) {
        ssize_t count = write(fd, cursor, size);
        if(count <= 0)
            return false;
        cursor += count;
        size -= (size_t)count;
    }
    return true;
}

struct record_segment {
    const void *data;
    size_t size;
};

static bool save_record_segments(
    const char *path, const struct record_segment *segments,
    int segment_count)
{
    char temporary[MAX_PATH];
    int fd;
    bool success;
    int i;

    if(snprintf(temporary, sizeof(temporary), "%s.tmp", path) >=
       (int)sizeof(temporary))
        return false;
    fd = open(temporary, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd < 0) {
        crazypod_epub_cache_reset_directory();
        crazypod_epub_cache_ensure_directory();
        fd = open(temporary, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if(fd < 0)
            return false;
    }
    /* No fsync: metadata/info records are rebuildable
     * caches guarded by a checksum, and each fsync on
     * the mechanical disk stalled book opening for
     * seconds. A torn record fails its checksum and
     * the package is re-parsed. */
    success = true;
    for(i = 0; success && i < segment_count; ++i)
        success = write_exact(
            fd, segments[i].data, segments[i].size);
    close(fd);
    if(!success || rename(temporary, path) < 0) {
        remove(temporary);
        return false;
    }
    return true;
}

static bool save_record(
    const char *path, const void *record, size_t record_size)
{
    struct record_segment segment = { record, record_size };

    return save_record_segments(path, &segment, 1);
}

uint32_t crazypod_epub_cache_path_hash(const char *path)
{
    return hash_bytes(2166136261u, path, strlen(path));
}

static bool cache_directory_ready;

void crazypod_epub_cache_ensure_directory(void)
{
    /* Two mkdir calls on the FAT disk for every probe and
     * prepare added up while scrolling the library; the
     * directory only needs creating once per boot. */
    if(cache_directory_ready)
        return;
    mkdir(EPUB_CACHE_PARENT);
    mkdir(EPUB_CACHE_DIRECTORY);
    cache_directory_ready = true;
}

void crazypod_epub_cache_reset_directory(void)
{
    /* USB or a failed save may have removed the directory
     * underneath us; create it again on next use. */
    cache_directory_ready = false;
}

void crazypod_epub_cache_paths(
    const char *source_path, struct crazypod_epub_cache_paths *paths)
{
    unsigned long hash =
        (unsigned long)crazypod_epub_cache_path_hash(source_path);

    snprintf(paths->text, sizeof(paths->text),
             EPUB_CACHE_DIRECTORY "/%08lx.txt", hash);
    snprintf(paths->metadata, sizeof(paths->metadata),
             EPUB_CACHE_DIRECTORY "/%08lx.meta", hash);
    snprintf(paths->info, sizeof(paths->info),
             EPUB_CACHE_DIRECTORY "/%08lx.info", hash);
    snprintf(paths->temporary, sizeof(paths->temporary),
             EPUB_CACHE_DIRECTORY "/%08lx.tmp", hash);
    snprintf(paths->extract_root, sizeof(paths->extract_root),
             EPUB_CACHE_DIRECTORY "/%08lx.epub", hash);
    snprintf(paths->probe_root, sizeof(paths->probe_root),
             EPUB_CACHE_DIRECTORY "/%08lx.probe", hash);
    snprintf(paths->chapter_dir, sizeof(paths->chapter_dir),
             EPUB_CACHE_DIRECTORY "/%08lx.chapters", hash);
}

bool crazypod_epub_cache_load_book(
    const char *source_path, uint32_t source_size,
    uint32_t source_mtime, const char *text_path,
    const char *metadata_path, struct crazypod_epub_cache_book *book,
    struct crazypod_epub_cache_chapter *chapters)
{
    struct epub_cache_header_disk *header = &record_disk.header;
    uint32_t checksum;
    uint32_t hash;
    size_t chapter_bytes;
    int fd;
    bool valid;

    (void)text_path;
    fd = open(metadata_path, O_RDONLY);
    if(fd < 0)
        return false;
    /* String fields are NUL-checked before any
     * strcmp/snprintf touches them: a torn record
     * must fail validation, not read past the field
     * looking for a terminator. */
    valid = read_exact(fd, header, sizeof(*header)) &&
        header->magic == EPUB_CACHE_MAGIC &&
        (header->version == EPUB_CACHE_VERSION ||
         header->version == EPUB_BOOK_CACHE_VERSION) &&
        header->source_size == source_size &&
        header->source_mtime == source_mtime &&
        memchr(header->source_path, '\0',
               sizeof(header->source_path)) != NULL &&
        memchr(header->title, '\0',
               sizeof(header->title)) != NULL &&
        memchr(header->author, '\0',
               sizeof(header->author)) != NULL &&
        memchr(header->cover_path, '\0',
               sizeof(header->cover_path)) != NULL &&
        strcmp(header->source_path, source_path) == 0 &&
        header->chapter_count <= CRAZYPOD_EPUB_CHAPTER_MAX;
    if(!valid) {
        close(fd);
        return false;
    }
    /* Publish the header fields before the version 9
     * tail check below reuses the record buffer as
     * scratch. The caller only uses book/chapters when
     * this returns true. */
    memset(book, 0, sizeof(*book));
    book->text_size = header->text_size;
    book->chapter_count = header->chapter_count;
    snprintf(book->title, sizeof(book->title), "%s", header->title);
    snprintf(book->author, sizeof(book->author), "%s",
             header->author);
    hash = hash_bytes(2166136261u, header, sizeof(*header));
    chapter_bytes = (size_t)book->chapter_count *
        sizeof(*chapters);
    valid = read_exact(fd, chapters, chapter_bytes);
    if(valid) {
        uint32_t i;

        hash = hash_bytes(hash, chapters, chapter_bytes);
        for(i = 0; i < book->chapter_count; ++i) {
            if(memchr(chapters[i].title, '\0',
                      sizeof(chapters[i].title)) == NULL) {
                valid = false;
                break;
            }
        }
    }
    if(valid && header->version == EPUB_CACHE_VERSION) {
        /* Version 9 stored every chapter slot; verify
         * the unused tail in chunks so the old checksum
         * still guards the whole record, once, before
         * the next save rewrites it shorter. */
        size_t remaining = (CRAZYPOD_EPUB_CHAPTER_MAX -
            book->chapter_count) * sizeof(*chapters);

        while(valid && remaining > 0) {
            size_t chunk = remaining < sizeof(record_disk)
                ? remaining : sizeof(record_disk);

            valid = read_exact(fd, &record_disk, chunk);
            if(valid) {
                hash = hash_bytes(hash, &record_disk, chunk);
                remaining -= chunk;
            }
        }
    }
    valid = valid &&
        read_exact(fd, &checksum, sizeof(checksum)) &&
        checksum == hash;
    close(fd);
    return valid;
}

bool crazypod_epub_cache_save_book(
    const char *source_path, uint32_t source_size,
    uint32_t source_mtime, const char *metadata_path,
    const struct crazypod_epub_cache_book *book,
    const struct crazypod_epub_cache_chapter *chapters)
{
    struct epub_cache_header_disk *header = &record_disk.header;
    struct record_segment segments[3];
    uint32_t checksum;
    size_t chapter_bytes;

    if(book->chapter_count > CRAZYPOD_EPUB_CHAPTER_MAX)
        return false;
    memset(header, 0, sizeof(*header));
    header->magic = EPUB_CACHE_MAGIC;
    header->version = EPUB_BOOK_CACHE_VERSION;
    header->source_size = source_size;
    header->source_mtime = source_mtime;
    snprintf(header->source_path, sizeof(header->source_path),
             "%s", source_path);
    header->text_size = book->text_size;
    header->chapter_count = book->chapter_count;
    snprintf(header->title, sizeof(header->title), "%s", book->title);
    snprintf(header->author, sizeof(header->author), "%s",
             book->author);
    chapter_bytes = (size_t)book->chapter_count *
        sizeof(*chapters);
    checksum = hash_bytes(
        hash_bytes(2166136261u, header, sizeof(*header)),
        chapters, chapter_bytes);
    segments[0].data = header;
    segments[0].size = sizeof(*header);
    segments[1].data = chapters;
    segments[1].size = chapter_bytes;
    segments[2].data = &checksum;
    segments[2].size = sizeof(checksum);
    return save_record_segments(metadata_path, segments, 3);
}

bool crazypod_epub_cache_load_info(
    const char *source_path, uint32_t source_size,
    uint32_t source_mtime, const char *info_path,
    struct crazypod_epub_cache_info *info)
{
    int fd = open(info_path, O_RDONLY);
    bool valid;

    if(fd < 0)
        return false;
    valid = read_exact(fd, &record_disk.info, sizeof(record_disk.info)) &&
        record_disk.info.magic == EPUB_INFO_MAGIC &&
        record_disk.info.version == EPUB_CACHE_VERSION &&
        record_disk.info.source_size == source_size &&
        record_disk.info.source_mtime == source_mtime &&
        memchr(record_disk.info.source_path, '\0',
               sizeof(record_disk.info.source_path)) != NULL &&
        memchr(record_disk.info.title, '\0',
               sizeof(record_disk.info.title)) != NULL &&
        memchr(record_disk.info.author, '\0',
               sizeof(record_disk.info.author)) != NULL &&
        memchr(record_disk.info.cover_path, '\0',
               sizeof(record_disk.info.cover_path)) != NULL &&
        strcmp(record_disk.info.source_path, source_path) == 0 &&
        record_disk.info.checksum == info_checksum(&record_disk.info);
    close(fd);
    if(!valid)
        return false;
    snprintf(info->title, sizeof(info->title), "%s", record_disk.info.title);
    snprintf(info->author, sizeof(info->author), "%s", record_disk.info.author);
    return true;
}

bool crazypod_epub_cache_save_info(
    const char *source_path, uint32_t source_size,
    uint32_t source_mtime, const char *info_path,
    const struct crazypod_epub_cache_info *info)
{
    memset(&record_disk.info, 0, sizeof(record_disk.info));
    record_disk.info.magic = EPUB_INFO_MAGIC;
    record_disk.info.version = EPUB_CACHE_VERSION;
    record_disk.info.source_size = source_size;
    record_disk.info.source_mtime = source_mtime;
    snprintf(record_disk.info.source_path, sizeof(record_disk.info.source_path),
             "%s", source_path);
    snprintf(record_disk.info.title,
             sizeof(record_disk.info.title), "%s", info->title);
    snprintf(record_disk.info.author,
             sizeof(record_disk.info.author), "%s", info->author);
    record_disk.info.checksum = info_checksum(&record_disk.info);
    return save_record(info_path, &record_disk.info, sizeof(record_disk.info));
}

void crazypod_epub_cache_remove(const char *source_path)
{
    static const char *const suffixes[] = {
        ".txt", ".meta", ".info", ".tmp", ".cover.tmp",
        ".cover.jpg", ".cover.jpeg", ".cover.bmp", ".cover.png",
        ".cover.jpg.thumb", ".cover.jpeg.thumb",
        ".cover.bmp.thumb", ".cover.png.thumb"
    };
    uint32_t hash;
    char path[MAX_PATH];
    size_t i;

    if(source_path == NULL)
        return;
    hash = crazypod_epub_cache_path_hash(source_path);
    for(i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); ++i) {
        snprintf(path, sizeof(path),
                 EPUB_CACHE_DIRECTORY "/%08lx%s",
                 (unsigned long)hash, suffixes[i]);
        remove(path);
    }
}

#endif
