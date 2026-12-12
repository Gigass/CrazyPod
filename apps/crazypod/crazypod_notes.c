#include "config.h"

#include "crazypod_l10n.h"

#ifdef IPOD_6G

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
#define NOTES_APPEARANCE_PATH \
    NOTES_STATE_DIRECTORY "/notes-appearance"
#define NOTES_APPEARANCE_TEMP \
    NOTES_STATE_DIRECTORY "/notes-appearance.tmp"
#define LEGACY_DIRECTORY NOTES_STATE_DIRECTORY "/notes"
#define LEGACY_INDEX_PATH LEGACY_DIRECTORY "/index.bin"
#define LEGACY_DRAFT_PATH LEGACY_DIRECTORY "/draft.bin"
#define LEGACY_MIGRATED_PATH \
    LEGACY_DIRECTORY "/migrated-to-notes-folder"
#define NOTES_MAX 128
#define NOTES_PATH_SIZE 288
#define NOTES_CHUNK_SIZE 1024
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
static bool dark_appearance;
static bool appearance_loaded;
static char search_cache_query[128];
static uint32_t search_cache_ids[NOTES_MAX];
static int search_cache_count = -1;
static unsigned scan_generation;
static unsigned search_cache_generation;
/* Reader caches: line count and the byte offset of a
 * known line, so paging forward scans only the lines
 * crossed instead of restarting at the file head. */
static uint32_t line_count_id;
static uint32_t line_count_size;
static uint32_t line_count_mtime;
static int line_count_value;
static uint32_t window_cache_id;
static uint32_t window_cache_size;
static uint32_t window_cache_mtime;
static int window_cache_line;
static uint32_t window_cache_offset;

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

static bool contains_text(const char *text, const char *query)
{
    const char *start;

    if(query == NULL || query[0] == '\0')
        return true;
    for(start = text; *start != '\0'; ++start) {
        const char *left = start;
        const char *right = query;
        while(*left != '\0' && *right != '\0' &&
              fold_ascii(*left) == fold_ascii(*right)) {
            ++left;
            ++right;
        }
        if(*right == '\0')
            return true;
    }
    return false;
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
/* Appearance                                                          */
/* ------------------------------------------------------------------ */

static void appearance_load(void)
{
    char text[16];
    int fd;
    ssize_t count;

    dark_appearance = false;
    appearance_loaded = true;
    fd = open(NOTES_APPEARANCE_PATH, O_RDONLY);
    if(fd < 0)
        return;
    count = read(fd, text, sizeof(text) - 1);
    close(fd);
    if(count <= 0)
        return;
    text[count] = '\0';
    dark_appearance = strncmp(text, "dark", 4) == 0;
}

bool crazypod_notes_dark(void)
{
    if(!appearance_loaded)
        appearance_load();
    return dark_appearance;
}

bool crazypod_notes_set_dark(bool dark)
{
    static const char dark_text[] = "dark\n";
    static const char light_text[] = "light\n";
    const char *text = dark ? dark_text : light_text;
    int fd;
    bool success;

    /* Update the cache first so the page recolors even
     * if the state file cannot be written. */
    dark_appearance = dark;
    appearance_loaded = true;
    mkdir(NOTES_STATE_DIRECTORY);
    fd = open(NOTES_APPEARANCE_TEMP,
              O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd < 0)
        return false;
    success = write_exact(fd, text, strlen(text));
    if(fsync(fd) < 0)
        success = false;
    if(close(fd) < 0)
        success = false;
    if(!success || rename(NOTES_APPEARANCE_TEMP,
                          NOTES_APPEARANCE_PATH) < 0) {
        remove(NOTES_APPEARANCE_TEMP);
        return false;
    }
    return true;
}

bool crazypod_notes_toggle_dark(void)
{
    return crazypod_notes_set_dark(!crazypod_notes_dark());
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
    destination[used] = '\0';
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
    for(;;) {
        ssize_t left_count = read(
            left_fd, left_chunk, sizeof(left_chunk));
        ssize_t right_count = read(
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

/* Stream-copy source to a fresh target; never overwrite. */
static bool copy_file_new(const char *source, const char *target)
{
    static unsigned char chunk[NOTES_CHUNK_SIZE];
    char temporary[NOTES_PATH_SIZE];
    int source_fd;
    int target_fd;
    bool success = true;

    snprintf(temporary, sizeof(temporary), "%s.tmp", target);
    source_fd = open(source, O_RDONLY);
    if(source_fd < 0)
        return false;
    target_fd = open(temporary,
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
       rename(temporary, target) < 0) {
        remove(temporary);
        return false;
    }
    return true;
}

static bool write_file_new(const char *target, const char *text)
{
    char temporary[NOTES_PATH_SIZE];
    int fd;
    bool success;

    snprintf(temporary, sizeof(temporary), "%s.tmp", target);
    fd = open(temporary, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd < 0)
        return false;
    success = write_exact(fd, text, strlen(text));
    if(fsync(fd) < 0)
        success = false;
    if(close(fd) < 0)
        success = false;
    if(!success || file_exists(target) ||
       rename(temporary, target) < 0) {
        remove(temporary);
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
        int fd;
        bool identical = false;

        if(suffix == 1)
            snprintf(target, sizeof(target),
                     NOTES_DIRECTORY "/%s.txt", base);
        else
            snprintf(target, sizeof(target),
                     NOTES_DIRECTORY "/%s %d.txt", base, suffix);
        if(!file_exists(target))
            return write_file_new(target, text);
        fd = open(target, O_RDONLY);
        if(fd >= 0) {
            static char existing[LEGACY_BODY_SIZE + 1];
            ssize_t count = read(
                fd, existing, sizeof(existing) - 1);

            if(count >= 0) {
                existing[count] = '\0';
                identical = strcmp(existing, text) == 0;
            }
            close(fd);
        }
        if(identical)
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

    if(file_exists(LEGACY_MIGRATED_PATH))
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
               legacy_id_known(&index, have_index,
                               (uint32_t)id))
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
                static char body[LEGACY_BODY_SIZE];

                if(index.notes[i].id != draft.source_id ||
                   strcmp(index.notes[i].title,
                          draft.title) != 0)
                    continue;
                legacy_body_path(
                    source, sizeof(source), draft.source_id);
                fd = open(source, O_RDONLY);
                if(fd >= 0) {
                    ssize_t count = read(
                        fd, body, sizeof(body) - 1);

                    if(count >= 0) {
                        body[count] = '\0';
                        duplicate =
                            strcmp(body, draft.body) == 0;
                    }
                    close(fd);
                }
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
        while((entry = readdir(directory)) != NULL &&
              note_count < NOTES_MAX) {
            struct dirinfo info;
            struct crazypod_note *note;
            bool markdown;
            size_t name_length;
            size_t title_length;

            if(entry->d_name[0] == '.' ||
               !note_extension(entry->d_name, &markdown))
                continue;
            info = dir_get_info(directory, entry);
            if(info.attribute & ATTR_DIRECTORY)
                continue;
            name_length = strlen(entry->d_name);
            if(name_length >= CRAZYPOD_NOTE_NAME_SIZE)
                continue;
            note = &notes[note_count];
            memset(note, 0, sizeof(*note));
            note->size = info.size > 0
                ? (uint32_t)info.size : 0;
            note->mtime = info.mtime > 0
                ? (uint32_t)info.mtime : 0;
            note->markdown = markdown;
            copy_text(note->name, sizeof(note->name),
                      entry->d_name);
            title_length = name_length - (markdown ? 3 : 4);
            copy_text_truncated(
                note->title, sizeof(note->title),
                entry->d_name, title_length);
            if(note->title[0] == '\0')
                continue;
            ++note_count;
        }
        closedir(directory);
    }
    /* Insertion sort: at most NOTES_MAX entries, once
     * per entry into Notes. */
    for(i = 1; i < note_count; ++i) {
        struct crazypod_note value = notes[i];
        int j = i - 1;

        while(j >= 0 && note_before(&value, &notes[j])) {
            notes[j + 1] = notes[j];
            --j;
        }
        notes[j + 1] = value;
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
    appearance_load();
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
 * Returns its byte length, 0 at end of file. CR of a
 * CRLF pair is reported as a lone '\r' for callers to
 * skip; NUL bytes become spaces.
 */
static int reader_character(
    struct note_reader *reader, char *bytes)
{
    int first = reader_byte(reader);
    int size;
    int i;

    if(first < 0)
        return 0;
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
    if(line_count_id == id &&
       line_count_size == note->size &&
       line_count_mtime == note->mtime)
        return line_count_value;
    if(!reader_open(&reader, note, 0))
        return 1;
    while((length = reader_character(&reader, bytes)) > 0) {
        if(bytes[0] == '\r')
            continue;
        if(bytes[0] == '\n') {
            ++lines;
            column = 0;
            continue;
        }
        if(++column >= CRAZYPOD_NOTE_WRAP_COLUMNS) {
            ++lines;
            column = 0;
        }
    }
    reader_close(&reader);
    line_count_id = id;
    line_count_size = note->size;
    line_count_mtime = note->mtime;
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

    if(note == NULL || output == NULL || size == 0)
        return false;
    output[0] = '\0';
    if(first_line < 0)
        first_line = 0;
    if(window_cache_id == id &&
       window_cache_size == note->size &&
       window_cache_mtime == note->mtime &&
       window_cache_line <= first_line) {
        line = window_cache_line;
        start_offset = window_cache_offset;
    }
    if(!reader_open(&reader, note, start_offset))
        return false;
    /* Skip to first_line, then collect the window. */
    while((length = reader_character(&reader, bytes)) > 0) {
        bool newline = bytes[0] == '\n';
        bool wrapped = false;

        if(bytes[0] == '\r')
            continue;
        if(line >= first_line &&
           line < first_line + CRAZYPOD_NOTE_WINDOW_LINES) {
            int i;

            for(i = 0; i < length && used + 1 < size; ++i)
                output[used++] = bytes[i];
        }
        if(newline) {
            ++line;
            column = 0;
        }
        else if(++column >= CRAZYPOD_NOTE_WRAP_COLUMNS) {
            wrapped = true;
            ++line;
            column = 0;
        }
        if(line == first_line && (newline || wrapped)) {
            window_cache_id = id;
            window_cache_size = note->size;
            window_cache_mtime = note->mtime;
            window_cache_line = line;
            window_cache_offset = reader.offset;
        }
        if(line >= first_line + CRAZYPOD_NOTE_WINDOW_LINES)
            break;
        if(wrapped && line > first_line &&
           line <= first_line + CRAZYPOD_NOTE_WINDOW_LINES &&
           used + 1 < size)
            output[used++] = '\n';
    }
    reader_close(&reader);
    output[used] = '\0';
    if(first_line == 0) {
        window_cache_id = id;
        window_cache_size = note->size;
        window_cache_mtime = note->mtime;
        window_cache_line = 0;
        window_cache_offset = 0;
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
    static char window[NOTES_CHUNK_SIZE + 128];
    struct note_reader reader;
    size_t query_length = strlen(query);
    size_t keep = query_length > 0 ? query_length - 1 : 0;
    size_t carried = 0;

    if(keep >= sizeof(window) - NOTES_CHUNK_SIZE)
        keep = sizeof(window) - NOTES_CHUNK_SIZE - 1;
    if(!reader_open(&reader, note, 0))
        return false;
    for(;;) {
        ssize_t count = read(
            reader.fd, window + carried, NOTES_CHUNK_SIZE);
        size_t total;
        size_t i;

        if(count < 0) {
            reader_close(&reader);
            return false;
        }
        if(count == 0)
            break;
        total = carried + (size_t)count;
        window[total] = '\0';
        for(i = 0; i < total; ++i) {
            if(window[i] == '\0')
                window[i] = ' ';
        }
        if(contains_text(window, query)) {
            reader_close(&reader);
            return true;
        }
        carried = total < keep ? total : keep;
        memmove(window, window + total - carried, carried);
    }
    reader_close(&reader);
    return false;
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
    search_cache_count = 0;
    for(i = 0; i < note_count; ++i) {
        if((contains_text(notes[i].title, query) ||
             note_body_contains(&notes[i], query)) &&
           search_cache_count < NOTES_MAX)
            search_cache_ids[search_cache_count++] =
                notes[i].id;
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
