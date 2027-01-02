#include "config.h"

#include "crazypod_l10n.h"

#ifdef IPOD_6G

#include <limits.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "dir.h"
#include "file.h"

#include "crazypod_checksum.h"
#include "crazypod_notes.h"

#define NOTES_DIRECTORY "/Notes"
#define NOTES_STATE_DIRECTORY "/.crazypod"
#define LEGACY_DIRECTORY NOTES_STATE_DIRECTORY "/notes"
#define LEGACY_INDEX_PATH LEGACY_DIRECTORY "/index.bin"
#define LEGACY_DRAFT_PATH LEGACY_DIRECTORY "/draft.bin"
#define LEGACY_MIGRATED_PATH \
    LEGACY_DIRECTORY "/migrated-to-notes-folder"
#define NOTES_MAX 128
#define NOTES_PATH_SIZE 288
#define NOTES_CHUNK_SIZE 1024
/* Body search reads bigger chunks than the reader: its
 * window is static, not stack, and sequential reads are
 * the whole cost. The carry area holds a query that
 * spans a chunk boundary. */
#define NOTES_SEARCH_CHUNK_SIZE 4096
#define NOTES_SEARCH_CARRY_SIZE 512
/* Migration scratch file: a fixed hidden name, so a
 * user's own "<note>.txt.tmp" is never truncated. The
 * scan skips dotfiles, so it never shows as a note. */
#define NOTES_MIGRATE_TMP_PATH \
    NOTES_DIRECTORY "/.crazypod-migrate.tmp"
/* Line checkpoints recorded while counting lines: the
 * byte offset of every 32nd line, halving (stride
 * doubling) when the table fills, so paging backwards
 * never rescans from the file head. */
#define NOTES_CHECKPOINT_MAX 256
#define NOTES_CHECKPOINT_STRIDE 32
/* Legacy on-disk formats, read only for migration. */
#define LEGACY_MAGIC 0x43504e54u
#define LEGACY_DRAFT_MAGIC 0x43504452u
#define LEGACY_VERSION 1u
#define LEGACY_MAX 64
#define LEGACY_TITLE_SIZE 96
#define LEGACY_BODY_SIZE 4096

struct legacy_note_disk {
    uint32_t id;
    uint32_t updated_sequence;
    uint32_t pinned;
    uint32_t deleted;
    char title[LEGACY_TITLE_SIZE];
};

struct legacy_index_disk {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    uint32_t count;
    uint32_t next_id;
    uint32_t next_sequence;
    struct legacy_note_disk notes[LEGACY_MAX];
    uint32_t checksum;
};

struct legacy_draft_disk {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    uint32_t source_id;
    char title[LEGACY_TITLE_SIZE];
    char body[LEGACY_BODY_SIZE];
    uint32_t checksum;
};

static struct crazypod_note notes[NOTES_MAX];
static int note_count;
static char search_cache_query[128];
static uint32_t search_cache_ids[NOTES_MAX];
static int search_cache_count = -1;
static unsigned scan_generation;
static unsigned search_cache_generation;
/* Reader caches: line count and the byte offset of a
 * known line, so paging scans only the lines crossed
 * instead of restarting at the file head. Keys include
 * the file name: ids are reassigned on every scan, and
 * a different note can reuse an id with the same size
 * and mtime (FAT mtimes have two-second granularity). */
static uint32_t line_count_id;
static uint32_t line_count_size;
static uint32_t line_count_mtime;
static char line_count_name[CRAZYPOD_NOTE_NAME_SIZE];
static int line_count_value;
static uint32_t window_cache_id;
static uint32_t window_cache_size;
static uint32_t window_cache_mtime;
static char window_cache_name[CRAZYPOD_NOTE_NAME_SIZE];
static int window_cache_line;
static uint32_t window_cache_offset;
/* Checkpoints share the line-count key: they are built
 * by the same scan that counts the lines. Entry i is
 * the byte offset where line i * checkpoint_stride
 * starts. */
static uint32_t checkpoint_offsets[NOTES_CHECKPOINT_MAX];
static int checkpoint_count;
static int checkpoint_stride;
/* Set once a migration pass succeeds this boot, even
 * if the marker file could not be written: re-entering
 * Notes must not re-read every migrated file for the
 * identical-content check. A failed pass still retries
 * on the next entry, as before. */
static bool migration_settled;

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

static void copy_text(char *destination, size_t size,
                      const char *source)
{
    if(size == 0)
        return;
    snprintf(destination, size, "%s", source != NULL ? source : "");
}

/* Copy at most size-1 bytes without splitting UTF-8. */
static void copy_text_truncated(
    char *destination, size_t size, const char *source,
    size_t length)
{
    if(size == 0)
        return;
    if(length >= size)
        length = size - 1;
    while(length > 0 &&
          ((unsigned char)source[length] & 0xc0) == 0x80)
        --length;
    memcpy(destination, source, length);
    destination[length] = '\0';
}

static char fold_ascii(char value)
{
    return value >= 'A' && value <= 'Z'
        ? (char)(value - 'A' + 'a') : value;
}

static bool match_at(
    const char *text, const char *query, size_t query_length)
{
    size_t i;

    for(i = 0; i < query_length; ++i) {
        char value = text[i] == '\0' ? ' ' : text[i];

        if(fold_ascii(value) != fold_ascii(query[i]))
            return false;
    }
    return true;
}

/*
 * Case-insensitive (ASCII) substring search over a
 * byte range. NUL bytes in the text match a space in
 * the query, as the old NUL-to-space pass made them;
 * taking a length removes that extra pass over every
 * search chunk.
 */
static bool contains_bytes(
    const char *text, size_t length,
    const char *query, size_t query_length)
{
    size_t last_start;
    size_t start;
    char first;

    if(query_length == 0)
        return true;
    if(query_length > length)
        return false;
    last_start = length - query_length;
    first = query[0];
    if(!((first >= 'a' && first <= 'z') ||
         (first >= 'A' && first <= 'Z') || first == ' ')) {
        /* One exact byte to skip to (CJK lead byte,
         * digit, punctuation): memchr is word-wide. */
        const char *cursor = text;

        for(;;) {
            const char *hit = memchr(
                cursor, (unsigned char)first,
                (size_t)(text + last_start + 1 - cursor));

            if(hit == NULL)
                return false;
            if(match_at(hit, query, query_length))
                return true;
            cursor = hit + 1;
        }
    }
    for(start = 0; start <= last_start; ++start) {
        char value = text[start] == '\0' ? ' ' : text[start];

        if(fold_ascii(value) == fold_ascii(first) &&
           match_at(text + start, query, query_length))
            return true;
    }
    return false;
}

static bool contains_text(const char *text, const char *query)
{
    if(query == NULL || query[0] == '\0')
        return true;
    return contains_bytes(
        text, strlen(text), query, strlen(query));
}

/* Read until the buffer is full or EOF; -1 on error.
 * A short read is not EOF, so callers comparing two
 * files must not treat it as one. */
static ssize_t read_fill(int fd, void *buffer, size_t size)
{
    unsigned char *cursor = buffer;
    size_t used = 0;

    while(used < size) {
        ssize_t count = read(fd, cursor + used, size - used);

        if(count < 0)
            return -1;
        if(count == 0)
            break;
        used += (size_t)count;
    }
    return (ssize_t)used;
}

static int compare_text(const char *left, const char *right)
{
    while(*left != '\0' && *right != '\0') {
        unsigned char a = (unsigned char)fold_ascii(*left);
        unsigned char b = (unsigned char)fold_ascii(*right);
        if(a != b)
            return a < b ? -1 : 1;
        ++left;
        ++right;
    }
    if(*left == *right)
        return 0;
    return *left == '\0' ? -1 : 1;
}

/* ------------------------------------------------------------------ */
/* Legacy migration                                                    */
/* ------------------------------------------------------------------ */

static bool legacy_index_read(struct legacy_index_disk *index)
{
    int fd = open(LEGACY_INDEX_PATH, O_RDONLY);
    bool valid;

    if(fd < 0)
        return false;
    valid = read_exact(fd, index, sizeof(*index)) &&
        index->magic == LEGACY_MAGIC &&
        index->version == LEGACY_VERSION &&
        index->size == sizeof(*index) &&
        index->count <= LEGACY_MAX &&
        index->checksum == crazypod_checksum_with_zeroed_u32(
            index, sizeof(*index),
            offsetof(struct legacy_index_disk, checksum));
    if(close(fd) < 0)
        valid = false;
    if(valid) {
        uint32_t i;

        /* A title that fills its field has no NUL;
         * never let string code run past it. */
        for(i = 0; i < index->count; ++i)
            index->notes[i].title[LEGACY_TITLE_SIZE - 1] = '\0';
    }
    return valid;
}

static bool legacy_draft_read(struct legacy_draft_disk *draft)
{
    int fd = open(LEGACY_DRAFT_PATH, O_RDONLY);
    bool valid;

    if(fd < 0)
        return false;
    valid = read_exact(fd, draft, sizeof(*draft)) &&
        draft->magic == LEGACY_DRAFT_MAGIC &&
        draft->version == LEGACY_VERSION &&
        draft->size == sizeof(*draft) &&
        draft->checksum == crazypod_checksum_with_zeroed_u32(
            draft, sizeof(*draft),
            offsetof(struct legacy_draft_disk, checksum));
    if(close(fd) < 0)
        valid = false;
    if(valid) {
        draft->title[LEGACY_TITLE_SIZE - 1] = '\0';
        draft->body[LEGACY_BODY_SIZE - 1] = '\0';
    }
    return valid;
}

static void legacy_body_path(
    char *path, size_t size, uint32_t id)
{
    snprintf(path, size, LEGACY_DIRECTORY "/%lu.txt",
             (unsigned long)id);
}

/* Make a title safe as a FAT file name. */
static void sanitize_title(
    char *destination, size_t size, const char *title)
{
    size_t used = 0;
    const char *cursor = title != NULL ? title : "";

    while(*cursor != '\0' && used + 1 < size) {
        char value = *cursor++;

        if(value == '/' || value == '\\' || value == ':' ||
           value == '*' || value == '?' || value == '"' ||
           value == '<' || value == '>' || value == '|' ||
           (unsigned char)value < 0x20)
            value = '-';
        destination[used++] = value;
    }
    while(used > 0 &&
          (destination[used - 1] == ' ' ||
           destination[used - 1] == '.'))
        --used;
    /* Drop a UTF-8 sequence cut by the size limit or
     * by the forced NUL on a full legacy title: walk
     * back over continuation bytes to the lead byte
     * and compare with the length it announces. */
    {
        size_t tail = used;
        size_t expected = 1;

        while(tail > 0 &&
              ((unsigned char)destination[tail - 1] &
               0xc0) == 0x80)
            --tail;
        if(tail > 0) {
            unsigned char lead =
                (unsigned char)destination[tail - 1];

            if((lead & 0xe0) == 0xc0)
                expected = 2;
            else if((lead & 0xf0) == 0xe0)
                expected = 3;
            else if((lead & 0xf8) == 0xf0)
                expected = 4;
            if(used - (tail - 1) < expected)
                used = tail - 1;
        }
        else if(used > 0) {
            /* Nothing but continuation bytes. */
            used = 0;
        }
    }
    destination[used] = '\0';
    /* The scan skips dotfiles; a migrated ".foo" would
     * be invisible. */
    if(destination[0] == '.')
        destination[0] = '-';
    if(destination[0] == '\0')
        copy_text(destination, size, CP_FMT("Untitled"));
}

static bool files_identical(const char *left, const char *right)
{
    static unsigned char left_chunk[NOTES_CHUNK_SIZE];
    static unsigned char right_chunk[NOTES_CHUNK_SIZE];
    int left_fd = open(left, O_RDONLY);
    int right_fd;
    bool identical = true;

    if(left_fd < 0)
        return false;
    right_fd = open(right, O_RDONLY);
    if(right_fd < 0) {
        close(left_fd);
        return false;
    }
    /* Different sizes cannot be identical: do not read
     * a large same-named user file to find out. */
    {
        off_t left_size = lseek(left_fd, 0, SEEK_END);
        off_t right_size = lseek(right_fd, 0, SEEK_END);

        if(left_size >= 0 && right_size >= 0 &&
           left_size != right_size) {
            close(left_fd);
            close(right_fd);
            return false;
        }
        if(lseek(left_fd, 0, SEEK_SET) < 0 ||
           lseek(right_fd, 0, SEEK_SET) < 0) {
            close(left_fd);
            close(right_fd);
            return false;
        }
    }
    for(;;) {
        ssize_t left_count = read_fill(
            left_fd, left_chunk, sizeof(left_chunk));
        ssize_t right_count = read_fill(
            right_fd, right_chunk, sizeof(right_chunk));

        if(left_count < 0 || right_count < 0 ||
           left_count != right_count ||
           (left_count > 0 &&
            memcmp(left_chunk, right_chunk,
                   (size_t)left_count) != 0)) {
            identical = false;
            break;
        }
        if(left_count == 0)
            break;
    }
    close(left_fd);
    close(right_fd);
    return identical;
}

/* Exact content check against in-memory text, with a
 * size pre-check so a longer file is not read whole.
 * Length-aware: a NUL in the file is not a match. */
static bool file_equals_text(const char *path, const char *text)
{
    static char existing[LEGACY_BODY_SIZE];
    size_t length = strlen(text);
    int fd = open(path, O_RDONLY);
    off_t size;
    bool equal;

    if(fd < 0)
        return false;
    size = lseek(fd, 0, SEEK_END);
    if(size < 0 || (uintmax_t)size != (uintmax_t)length ||
       lseek(fd, 0, SEEK_SET) < 0) {
        close(fd);
        return false;
    }
    equal = length == 0 ||
        (length <= sizeof(existing) &&
         read_fill(fd, existing, length) == (ssize_t)length &&
         memcmp(existing, text, length) == 0);
    close(fd);
    return equal;
}

/* Stream-copy source to a fresh target; never overwrite. */
static bool copy_file_new(const char *source, const char *target)
{
    static unsigned char chunk[NOTES_CHUNK_SIZE];
    int source_fd;
    int target_fd;
    bool success = true;

    source_fd = open(source, O_RDONLY);
    if(source_fd < 0)
        return false;
    target_fd = open(NOTES_MIGRATE_TMP_PATH,
                     O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(target_fd < 0) {
        close(source_fd);
        return false;
    }
    for(;;) {
        ssize_t count = read(source_fd, chunk, sizeof(chunk));

        if(count < 0) {
            success = false;
            break;
        }
        if(count == 0)
            break;
        if(!write_exact(target_fd, chunk, (size_t)count)) {
            success = false;
            break;
        }
    }
    if(fsync(target_fd) < 0)
        success = false;
    if(close(target_fd) < 0)
        success = false;
    close(source_fd);
    if(!success || file_exists(target) ||
       rename(NOTES_MIGRATE_TMP_PATH, target) < 0) {
        remove(NOTES_MIGRATE_TMP_PATH);
        return false;
    }
    return true;
}

static bool write_file_new(const char *target, const char *text)
{
    int fd;
    bool success;

    fd = open(NOTES_MIGRATE_TMP_PATH,
              O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd < 0)
        return false;
    success = write_exact(fd, text, strlen(text));
    if(fsync(fd) < 0)
        success = false;
    if(close(fd) < 0)
        success = false;
    if(!success || file_exists(target) ||
       rename(NOTES_MIGRATE_TMP_PATH, target) < 0) {
        remove(NOTES_MIGRATE_TMP_PATH);
        return false;
    }
    return true;
}

/*
 * Pick /Notes/<base>.txt, then "<base> 2.txt", ... A
 * candidate that already holds identical content counts
 * as migrated, which makes a retried migration after a
 * partial failure produce no duplicates.
 */
static bool migrate_one_file(const char *source, const char *base)
{
    char target[NOTES_PATH_SIZE];
    int suffix;

    for(suffix = 1; suffix <= 99; ++suffix) {
        if(suffix == 1)
            snprintf(target, sizeof(target),
                     NOTES_DIRECTORY "/%s.txt", base);
        else
            snprintf(target, sizeof(target),
                     NOTES_DIRECTORY "/%s %d.txt", base, suffix);
        if(!file_exists(target))
            return copy_file_new(source, target);
        if(files_identical(source, target))
            return true;
    }
    return false;
}

static bool migrate_one_text(const char *text, const char *base)
{
    char target[NOTES_PATH_SIZE];
    int suffix;

    for(suffix = 1; suffix <= 99; ++suffix) {
        if(suffix == 1)
            snprintf(target, sizeof(target),
                     NOTES_DIRECTORY "/%s.txt", base);
        else
            snprintf(target, sizeof(target),
                     NOTES_DIRECTORY "/%s %d.txt", base, suffix);
        if(!file_exists(target))
            return write_file_new(target, text);
        if(file_equals_text(target, text))
            return true;
    }
    return false;
}

static bool legacy_id_known(
    const struct legacy_index_disk *index, bool have_index,
    uint32_t id)
{
    uint32_t i;

    if(!have_index)
        return false;
    for(i = 0; i < index->count; ++i) {
        if(index->notes[i].id == id)
            return true;
    }
    return false;
}

/*
 * One-time migration. Legacy data is only read, never
 * deleted; the marker is written last, so an interrupted
 * migration retries on the next entry and the identical-
 * content check above keeps it duplicate-free. Deleted
 * notes keep a "(Deleted)" suffix instead of silently
 * resurrecting, and an unsaved draft is preserved too.
 */
static void migrate_legacy_notes(void)
{
    static struct legacy_index_disk index;
    static struct legacy_draft_disk draft;
    bool have_index;
    bool have_draft;
    bool success = true;
    uint32_t i;
    DIR *directory;
    struct DIRENT *entry;
    int fd;

    if(migration_settled || file_exists(LEGACY_MIGRATED_PATH))
        return;
    mkdir(NOTES_DIRECTORY);
    have_index = legacy_index_read(&index);
    if(have_index) {
        for(i = 0; i < index.count; ++i) {
            const struct legacy_note_disk *note =
                &index.notes[i];
            char base[LEGACY_TITLE_SIZE + 32];
            char clean[LEGACY_TITLE_SIZE];
            char source[NOTES_PATH_SIZE];

            sanitize_title(clean, sizeof(clean), note->title);
            if(note->deleted)
                snprintf(base, sizeof(base), "%s (%s)",
                         clean, CP_FMT("Deleted"));
            else
                copy_text(base, sizeof(base), clean);
            legacy_body_path(source, sizeof(source), note->id);
            if(file_exists(source)) {
                if(!migrate_one_file(source, base))
                    success = false;
            }
            else if(!migrate_one_text("", base)) {
                /* Title-only note: keep it as empty file. */
                success = false;
            }
        }
    }
    /* Orphan bodies whose index entry is gone. */
    directory = opendir(LEGACY_DIRECTORY);
    if(directory != NULL) {
        while((entry = readdir(directory)) != NULL) {
            char *end = NULL;
            unsigned long id;
            char base[64];
            char source[NOTES_PATH_SIZE];

            if(entry->d_name[0] < '0' ||
               entry->d_name[0] > '9')
                continue;
            id = strtoul(entry->d_name, &end, 10);
            if(end == NULL || strcmp(end, ".txt") != 0 ||
               (dir_get_info(directory, entry).attribute &
                ATTR_DIRECTORY) != 0 ||
               (id <= UINT32_MAX &&
                legacy_id_known(&index, have_index,
                                (uint32_t)id)))
                continue;
            snprintf(base, sizeof(base), "%s %lu",
                     CP_FMT("NOTE"), id);
            snprintf(source, sizeof(source),
                     LEGACY_DIRECTORY "/%s", entry->d_name);
            if(!migrate_one_file(source, base))
                success = false;
        }
        closedir(directory);
    }
    have_draft = legacy_draft_read(&draft);
    if(have_draft &&
       (draft.title[0] != '\0' || draft.body[0] != '\0')) {
        char base[LEGACY_TITLE_SIZE + 32];
        char clean[LEGACY_TITLE_SIZE];
        bool duplicate = false;

        /* A draft identical to its saved note adds nothing. */
        if(have_index && draft.source_id != 0) {
            for(i = 0; i < index.count; ++i) {
                char source[NOTES_PATH_SIZE];

                if(index.notes[i].id != draft.source_id ||
                   strcmp(index.notes[i].title,
                          draft.title) != 0)
                    continue;
                legacy_body_path(
                    source, sizeof(source), draft.source_id);
                duplicate = file_equals_text(
                    source, draft.body);
            }
        }
        if(!duplicate) {
            sanitize_title(clean, sizeof(clean),
                           draft.title[0] != '\0'
                               ? draft.title : CP_FMT("Untitled"));
            snprintf(base, sizeof(base), "%s (%s)",
                     clean, CP_FMT("Draft"));
            if(!migrate_one_text(draft.body, base))
                success = false;
        }
    }
    if(!success)
        return;
    migration_settled = true;
    mkdir(NOTES_STATE_DIRECTORY);
    mkdir(LEGACY_DIRECTORY);
    fd = open(LEGACY_MIGRATED_PATH,
              O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd >= 0) {
        (void)write_exact(fd, "1\n", 2);
        (void)fsync(fd);
        close(fd);
    }
}

/* ------------------------------------------------------------------ */
/* Catalog scan                                                        */
/* ------------------------------------------------------------------ */

static bool note_extension(const char *name, bool *markdown)
{
    size_t length = strlen(name);
    const char *extension;

    if(length >= 5) {
        extension = name + length - 4;
        if(extension[0] == '.' &&
           fold_ascii(extension[1]) == 't' &&
           fold_ascii(extension[2]) == 'x' &&
           fold_ascii(extension[3]) == 't') {
            *markdown = false;
            return true;
        }
    }
    if(length < 4)
        return false;
    extension = name + length - 3;
    if(extension[0] == '.' &&
       fold_ascii(extension[1]) == 'm' &&
       fold_ascii(extension[2]) == 'd') {
        *markdown = true;
        return true;
    }
    return false;
}

static bool note_before(
    const struct crazypod_note *left,
    const struct crazypod_note *right)
{
    int order;

    if(left->mtime != right->mtime)
        return left->mtime > right->mtime;
    order = compare_text(left->title, right->title);
    if(order != 0)
        return order < 0;
    return compare_text(left->name, right->name) < 0;
}

void crazypod_notes_scan(void)
{
    DIR *directory;
    struct DIRENT *entry;
    int i;

    migrate_legacy_notes();
    mkdir(NOTES_DIRECTORY);
    note_count = 0;
    search_cache_count = -1;
    ++scan_generation;
    directory = opendir(NOTES_DIRECTORY);
    if(directory != NULL) {
        while((entry = readdir(directory)) != NULL) {
            struct dirinfo info;
            struct crazypod_note candidate;
            bool markdown;
            size_t name_length;
            size_t title_length;
            int low;
            int high;
            int keep;

            if(entry->d_name[0] == '.' ||
               !note_extension(entry->d_name, &markdown))
                continue;
            info = dir_get_info(directory, entry);
            if(info.attribute & ATTR_DIRECTORY)
                continue;
            name_length = strlen(entry->d_name);
            if(name_length >= CRAZYPOD_NOTE_NAME_SIZE)
                continue;
            memset(&candidate, 0, sizeof(candidate));
            candidate.size = info.size > 0
                ? (uint32_t)info.size : 0;
            candidate.mtime = info.mtime > 0
                ? (uint32_t)info.mtime : 0;
            candidate.markdown = markdown;
            copy_text(candidate.name, sizeof(candidate.name),
                      entry->d_name);
            title_length = name_length - (markdown ? 3 : 4);
            copy_text_truncated(
                candidate.title, sizeof(candidate.title),
                entry->d_name, title_length);
            if(candidate.title[0] == '\0')
                continue;
            /*
             * Keep the list sorted as it grows and keep
             * scanning past NOTES_MAX: the cap keeps the
             * newest NOTES_MAX notes, not whichever the
             * directory order happened to return first.
             * Binary search for the insertion point, one
             * memmove to open the slot.
             */
            low = 0;
            high = note_count;
            while(low < high) {
                int middle = low + (high - low) / 2;

                if(note_before(&candidate, &notes[middle]))
                    high = middle;
                else
                    low = middle + 1;
            }
            if(low >= NOTES_MAX)
                continue;
            keep = note_count < NOTES_MAX
                ? note_count : NOTES_MAX - 1;
            if(keep > low)
                memmove(&notes[low + 1], &notes[low],
                        (size_t)(keep - low) *
                            sizeof(notes[0]));
            notes[low] = candidate;
            if(note_count < NOTES_MAX)
                ++note_count;
        }
        closedir(directory);
    }
    for(i = 0; i < note_count; ++i)
        notes[i].id = (uint32_t)i + 1;
}

void crazypod_notes_init(void)
{
    note_count = 0;
    search_cache_count = -1;
    line_count_id = 0;
    window_cache_id = 0;
    checkpoint_count = 0;
    migration_settled = false;
}

int crazypod_notes_count(void)
{
    return note_count;
}

const struct crazypod_note *crazypod_note_get(int index)
{
    if(index < 0 || index >= note_count)
        return NULL;
    return &notes[index];
}

const struct crazypod_note *crazypod_note_find(uint32_t id)
{
    if(id == 0 || id > (uint32_t)note_count)
        return NULL;
    return &notes[id - 1];
}

static void note_path(
    const struct crazypod_note *note, char *path, size_t size)
{
    snprintf(path, size, NOTES_DIRECTORY "/%s", note->name);
}

/* ------------------------------------------------------------------ */
/* Streaming body access                                               */
/* ------------------------------------------------------------------ */

struct note_reader {
    int fd;
    unsigned char chunk[NOTES_CHUNK_SIZE];
    size_t used;
    size_t length;
    uint32_t offset; /* offset of chunk[used] */
    bool bom_checked;
    int pushback[2];
    int pushback_count;
};

static bool reader_open(
    struct note_reader *reader, const struct crazypod_note *note,
    uint32_t offset)
{
    char path[NOTES_PATH_SIZE];

    note_path(note, path, sizeof(path));
    reader->fd = open(path, O_RDONLY);
    if(reader->fd < 0)
        return false;
    reader->used = 0;
    reader->length = 0;
    reader->offset = offset;
    reader->bom_checked = offset != 0;
    reader->pushback_count = 0;
    if(offset != 0 && lseek(reader->fd, (off_t)offset,
                            SEEK_SET) < 0) {
        close(reader->fd);
        reader->fd = -1;
        return false;
    }
    return true;
}

static void reader_close(struct note_reader *reader)
{
    if(reader->fd >= 0)
        close(reader->fd);
    reader->fd = -1;
}

/* Next byte, or -1 at end. A UTF-8 BOM is skipped. */
static int reader_byte(struct note_reader *reader)
{
    int value;

    if(reader->pushback_count > 0) {
        value = reader->pushback[0];
        reader->pushback[0] = reader->pushback[1];
        --reader->pushback_count;
        ++reader->offset;
        return value;
    }
    if(reader->used >= reader->length) {
        ssize_t count = read(
            reader->fd, reader->chunk, sizeof(reader->chunk));

        if(count <= 0)
            return -1;
        reader->used = 0;
        reader->length = (size_t)count;
    }
    value = reader->chunk[reader->used++];
    ++reader->offset;
    if(!reader->bom_checked) {
        reader->bom_checked = true;
        if(value == 0xef) {
            int second = reader_byte(reader);
            int third = second == 0xbb
                ? reader_byte(reader) : -1;

            if(second == 0xbb && third == 0xbf)
                return reader_byte(reader);
            /* Not a BOM: replay the probed bytes. */
            if(second >= 0) {
                reader->pushback[reader->pushback_count++] =
                    second;
                --reader->offset;
            }
            if(third >= 0) {
                reader->pushback[reader->pushback_count++] =
                    third;
                --reader->offset;
            }
        }
    }
    return value;
}

static int character_size(int first)
{
    if(first < 0x80)
        return 1;
    if((first & 0xe0) == 0xc0)
        return 2;
    if((first & 0xf0) == 0xe0)
        return 3;
    if((first & 0xf8) == 0xf0)
        return 4;
    return 1;
}

/*
 * Read one logical character (up to 4 bytes) into bytes.
 * Returns its byte length, 0 at end of file. LF, CRLF
 * and a lone CR all read as one '\n'; NUL bytes become
 * spaces.
 */
static int reader_character(
    struct note_reader *reader, char *bytes)
{
    int first = reader_byte(reader);
    int size;
    int i;

    if(first < 0)
        return 0;
    if(first == '\r') {
        int next = reader_byte(reader);

        if(next >= 0 && next != '\n') {
            /* Not CRLF: the peeked byte starts the
             * next character. Pushback has room: it
             * only holds BOM-probe bytes (consumed by
             * the first character) or one peeked byte
             * (popped as this character's first byte).
             * reader.offset steps back so it keeps
             * naming the next unread byte, which is
             * what the window cache stores. */
            reader->pushback[reader->pushback_count++] = next;
            --reader->offset;
        }
        bytes[0] = '\n';
        return 1;
    }
    if(first == 0)
        first = ' ';
    bytes[0] = (char)first;
    size = character_size(first);
    for(i = 1; i < size; ++i) {
        int next = reader_byte(reader);

        if(next < 0) {
            bytes[i] = '\0';
            return i;
        }
        bytes[i] = (char)next;
    }
    return size;
}

static bool line_count_cache_matches(
    const struct crazypod_note *note)
{
    return line_count_id == note->id &&
        line_count_size == note->size &&
        line_count_mtime == note->mtime &&
        strcmp(line_count_name, note->name) == 0;
}

static bool window_cache_matches(
    const struct crazypod_note *note)
{
    return window_cache_id == note->id &&
        window_cache_size == note->size &&
        window_cache_mtime == note->mtime &&
        strcmp(window_cache_name, note->name) == 0;
}

static void window_cache_store(
    const struct crazypod_note *note, int line, uint32_t offset)
{
    window_cache_id = note->id;
    window_cache_size = note->size;
    window_cache_mtime = note->mtime;
    copy_text(window_cache_name, sizeof(window_cache_name),
              note->name);
    window_cache_line = line;
    window_cache_offset = offset;
}

/* Record where a line starts, if it is a checkpoint
 * line. When the table fills, drop every other entry
 * and double the stride; the kept entries are exactly
 * the multiples of the new stride. */
static void checkpoint_record(int line, uint32_t offset)
{
    int index;

    if(line % checkpoint_stride != 0)
        return;
    index = line / checkpoint_stride;
    if(index >= NOTES_CHECKPOINT_MAX) {
        int i;

        for(i = 0; i < NOTES_CHECKPOINT_MAX / 2; ++i)
            checkpoint_offsets[i] =
                checkpoint_offsets[i * 2];
        checkpoint_count = NOTES_CHECKPOINT_MAX / 2;
        checkpoint_stride *= 2;
        if(line % checkpoint_stride != 0)
            return;
        index = line / checkpoint_stride;
    }
    if(index == checkpoint_count) {
        checkpoint_offsets[index] = offset;
        ++checkpoint_count;
    }
}

int crazypod_note_line_count(uint32_t id)
{
    const struct crazypod_note *note = crazypod_note_find(id);
    struct note_reader reader;
    char bytes[4];
    int length;
    int column = 0;
    int lines = 1;

    if(note == NULL)
        return 1;
    if(line_count_cache_matches(note))
        return line_count_value;
    if(!reader_open(&reader, note, 0))
        return 1;
    checkpoint_stride = NOTES_CHECKPOINT_STRIDE;
    checkpoint_count = 1;
    checkpoint_offsets[0] = 0;
    while((length = reader_character(&reader, bytes)) > 0) {
        int units;

        if(bytes[0] == '\n') {
            ++lines;
            column = 0;
            checkpoint_record(lines - 1, reader.offset);
            continue;
        }
        units = (unsigned char)bytes[0] < 0x80 ? 1 : 2;
        if(column + units > CRAZYPOD_NOTE_WRAP_UNITS) {
            ++lines;
            column = 0;
            /* The wrapping character starts the line;
             * it is not consumed yet. */
            checkpoint_record(
                lines - 1, reader.offset - (uint32_t)length);
        }
        column += units;
    }
    reader_close(&reader);
    line_count_id = id;
    line_count_size = note->size;
    line_count_mtime = note->mtime;
    copy_text(line_count_name, sizeof(line_count_name),
              note->name);
    line_count_value = lines;
    return lines;
}

bool crazypod_note_read_window(
    uint32_t id, int first_line, char *output, size_t size)
{
    const struct crazypod_note *note = crazypod_note_find(id);
    struct note_reader reader;
    char bytes[4];
    int length;
    int line = 0;
    int column = 0;
    size_t used = 0;
    uint32_t start_offset = 0;
    bool reached_end = false;

    if(note == NULL || output == NULL || size == 0)
        return false;
    output[0] = '\0';
    if(first_line < 0)
        first_line = 0;
    if(first_line > INT_MAX - CRAZYPOD_NOTE_WINDOW_LINES)
        first_line = INT_MAX - CRAZYPOD_NOTE_WINDOW_LINES;
    /*
     * Start from the nearest known line at or before
     * first_line: the last window served, or a line
     * checkpoint from the line-count scan. Without
     * checkpoints, paging backwards rescanned from the
     * file head on every step.
     */
    if(window_cache_matches(note) &&
       window_cache_line <= first_line) {
        line = window_cache_line;
        start_offset = window_cache_offset;
    }
    if(line_count_cache_matches(note) &&
       checkpoint_count > 0) {
        int index = first_line / checkpoint_stride;

        if(index >= checkpoint_count)
            index = checkpoint_count - 1;
        if(index * checkpoint_stride > line) {
            line = index * checkpoint_stride;
            start_offset = checkpoint_offsets[index];
        }
    }
    if(!reader_open(&reader, note, start_offset))
        return false;
    /* Skip to first_line, then collect the window.
     * Wrap semantics match crazypod_ui_text_note_window:
     * a character that would pass 40 half-width units
     * starts the next visual line. */
    while((length = reader_character(&reader, bytes)) > 0) {
        bool newline = bytes[0] == '\n';
        int units = newline ? 0
            : (unsigned char)bytes[0] < 0x80 ? 1 : 2;

        if(!newline &&
           column + units > CRAZYPOD_NOTE_WRAP_UNITS) {
            if(line >= first_line && used + 1 < size)
                output[used++] = '\n';
            ++line;
            column = 0;
            if(line == first_line) {
                /* The wrapping character starts the
                 * line; it is not consumed yet. */
                window_cache_store(
                    note, line,
                    reader.offset - (uint32_t)length);
            }
            if(line >= first_line +
                       CRAZYPOD_NOTE_WINDOW_LINES)
                break;
        }
        if(line >= first_line + CRAZYPOD_NOTE_WINDOW_LINES)
            break;
        if(line >= first_line &&
           !(newline && line >= first_line +
                         CRAZYPOD_NOTE_WINDOW_LINES - 1) &&
           used + (size_t)length < size) {
            /* Whole characters only: never split a
             * UTF-8 sequence at the output limit. */
            memcpy(output + used, bytes, (size_t)length);
            used += (size_t)length;
        }
        if(newline) {
            ++line;
            column = 0;
            if(line == first_line)
                window_cache_store(note, line, reader.offset);
        }
        else
            column += units;
    }
    if(length == 0)
        reached_end = true;
    reader_close(&reader);
    output[used] = '\0';
    if(first_line == 0)
        window_cache_store(note, 0, 0);
    else if(reached_end && line < first_line) {
        /* Past the end: anchor at EOF so a repeated
         * request does not rescan the whole file.
         * Paging back above this line misses the
         * anchor and rescans correctly. */
        window_cache_store(note, line, reader.offset);
    }
    return true;
}

bool crazypod_note_read_range(
    uint32_t id, uint32_t offset, char *output, size_t size,
    size_t *read_count)
{
    const struct crazypod_note *note = crazypod_note_find(id);
    struct note_reader reader;
    size_t used = 0;

    if(read_count != NULL)
        *read_count = 0;
    if(note == NULL || output == NULL || size == 0)
        return false;
    if(!reader_open(&reader, note, offset))
        return false;
    while(used + 1 < size) {
        ssize_t count = read(
            reader.fd, output + used, size - 1 - used);

        if(count < 0) {
            reader_close(&reader);
            output[0] = '\0';
            return false;
        }
        if(count == 0)
            break;
        used += (size_t)count;
    }
    reader_close(&reader);
    output[used] = '\0';
    if(read_count != NULL)
        *read_count = used;
    return true;
}

/* ------------------------------------------------------------------ */
/* Search                                                              */
/* ------------------------------------------------------------------ */

static bool note_body_contains(
    const struct crazypod_note *note, const char *query)
{
    static char window[
        NOTES_SEARCH_CHUNK_SIZE + NOTES_SEARCH_CARRY_SIZE];
    struct note_reader reader;
    size_t query_length = strlen(query);
    size_t keep = query_length > 0 ? query_length - 1 : 0;
    size_t carried = 0;

    /* A query longer than the carry area can still
     * match inside a chunk; only a match spanning a
     * boundary past the carry would be missed. The
     * on-device keyboard caps queries at 32 bytes. */
    if(keep > NOTES_SEARCH_CARRY_SIZE)
        keep = NOTES_SEARCH_CARRY_SIZE;
    if(!reader_open(&reader, note, 0))
        return false;
    for(;;) {
        ssize_t count = read_fill(
            reader.fd, window + carried,
            NOTES_SEARCH_CHUNK_SIZE);
        size_t total;

        if(count < 0) {
            reader_close(&reader);
            return false;
        }
        if(count == 0)
            break;
        total = carried + (size_t)count;
        if(contains_bytes(window, total, query, query_length)) {
            reader_close(&reader);
            return true;
        }
        if(count < NOTES_SEARCH_CHUNK_SIZE)
            break;
        carried = total < keep ? total : keep;
        memmove(window, window + total - carried, carried);
    }
    reader_close(&reader);
    return false;
}

static bool note_matches_query(
    const struct crazypod_note *note, const char *query)
{
    return contains_text(note->title, query) ||
        note_body_contains(note, query);
}

static int notes_search_refresh(const char *query)
{
    int i;

    if(query == NULL)
        query = "";
    if(search_cache_count >= 0 &&
       search_cache_generation == scan_generation &&
       strcmp(search_cache_query, query) == 0)
        return search_cache_count;
    /*
     * Typing extends the query one character at a
     * time. A note matching the longer query also
     * matched its prefix, so the cached result is a
     * superset: re-check only those notes instead of
     * re-reading every body on every keystroke. The
     * cached query must be whole, not truncated to
     * fit its buffer, for the prefix to be sound.
     */
    if(search_cache_count >= 0 &&
       search_cache_generation == scan_generation &&
       strlen(search_cache_query) <
           sizeof(search_cache_query) - 1 &&
       strncmp(query, search_cache_query,
               strlen(search_cache_query)) == 0) {
        int kept = 0;

        for(i = 0; i < search_cache_count; ++i) {
            const struct crazypod_note *note =
                crazypod_note_find(search_cache_ids[i]);

            if(note != NULL && note_matches_query(note, query))
                search_cache_ids[kept++] = note->id;
        }
        search_cache_count = kept;
    }
    else {
        search_cache_count = 0;
        for(i = 0; i < note_count; ++i) {
            if(note_matches_query(&notes[i], query) &&
               search_cache_count < NOTES_MAX)
                search_cache_ids[search_cache_count++] =
                    notes[i].id;
        }
    }
    snprintf(search_cache_query, sizeof(search_cache_query),
             "%s", query);
    search_cache_generation = scan_generation;
    return search_cache_count;
}

int crazypod_notes_search_count(const char *query)
{
    return notes_search_refresh(query);
}

const struct crazypod_note *crazypod_notes_search_get(
    const char *query, int index)
{
    if(index < 0 || index >= notes_search_refresh(query))
        return NULL;
    return crazypod_note_find(search_cache_ids[index]);
}

#endif
