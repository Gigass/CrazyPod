#include "config.h"

#ifdef IPOD_6G

#include <stdio.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "dir.h"
#include "file.h"
#include "rbunicode.h"

#include "crazypod_book_progress.h"
#include "crazypod_books.h"
#include "crazypod_epub.h"

#define BOOKS_DIRECTORY "/Books"
#define BOOKS_STATE_DIRECTORY "/.crazypod/books"
#define BOOKS_STATE_PATH BOOKS_STATE_DIRECTORY "/library.bin"
#define BOOKS_STATE_TEMP BOOKS_STATE_DIRECTORY "/library.tmp"
#define BOOKS_STATE_BACKUP BOOKS_STATE_DIRECTORY "/library.bak"
#define BOOKS_CATALOG_PATH BOOKS_STATE_DIRECTORY "/catalog.bin"
#define BOOKS_CATALOG_TEMP BOOKS_STATE_DIRECTORY "/catalog.tmp"
#define BOOKS_MAGIC 0x4350424bu
/* Version 3 stores up to CRAZYPOD_BOOK_BOOKMARKS_MAX
 * bookmarks per book. Versions 1 and 2 share the
 * smaller legacy record below (one bookmark, with
 * version 1 also using 0 for "none"); both still
 * load and migrate, their single bookmark becoming
 * the first of the list. The size field must match
 * the record size its version implies, so a torn or
 * foreign file never passes as either layout. */
#define BOOKS_VERSION 3u
#define BOOKS_VERSION_LEGACY 2u
#define BOOKS_VERSION_LEGACY_V1 1u
#define BOOKS_CATALOG_MAGIC 0x43504243u
/* Version 2 persists probed title/author so a
 * cold boot does not re-probe every book while the
 * library scrolls. The catalog is a rebuildable cache;
 * an old or torn one simply triggers a rescan. */
#define BOOKS_CATALOG_VERSION 2u
#define BOOKS_MAX 64
#define BOOKS_SCAN_DEPTH 6
#define BOOK_PAGE_INPUT_SIZE 1536
/* Sequential page reads reuse one input window instead
 * of seeking and re-reading 1536 bytes for every page:
 * a default-font page consumes about 630 bytes of CJK
 * or 450 of English, so the old per-page read fetched
 * 2.4-3.4x the bytes paginated and paid a seek per
 * flip/prefetch/probe step. A 4 KiB window serves about
 * six CJK pages per disk read. Pagination still sees
 * at most BOOK_PAGE_INPUT_SIZE bytes from the page
 * offset, exactly as a fresh read presented, so page
 * boundaries and stored progress do not move. */
#define BOOK_PAGE_WINDOW_SIZE 4096
#define BOOK_ENCODING_SAMPLE_SIZE 4096
/* Cap the search for the first non-ASCII byte: a
 * pure-ASCII book used to be read end to end on
 * first open just to conclude it was UTF-8. GBK
 * text after more than this much ASCII preamble
 * is misread as UTF-8; real books declare their
 * encoding long before here. */
#define BOOK_ENCODING_SCAN_MAX (64 * 1024)

enum book_text_encoding {
    BOOK_TEXT_ENCODING_UNKNOWN,
    BOOK_TEXT_ENCODING_UTF8,
    BOOK_TEXT_ENCODING_GBK,
};

struct book_progress_disk {
    uint32_t path_hash;
    uint32_t progress;
    /* Mirror of bookmarks[0] (or
     * CRAZYPOD_BOOKMARK_NONE), kept so the first
     * bookmark stays where the legacy record had
     * it; bookmarks[] is authoritative on load. */
    uint32_t bookmark;
    uint32_t favorite;
    uint32_t recent_sequence;
    uint32_t bookmark_count;
    uint32_t bookmarks[CRAZYPOD_BOOK_BOOKMARKS_MAX];
};

struct books_state_disk {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    uint32_t count;
    uint32_t next_sequence;
    uint32_t font_size;
    uint32_t theme;
    struct book_progress_disk entries[BOOKS_MAX];
    uint32_t checksum;
};

/* Versions 1/2 layout, read-only: converted to the
 * version 3 record in memory on load. */
struct book_progress_disk_legacy {
    uint32_t path_hash;
    uint32_t progress;
    uint32_t bookmark;
    uint32_t favorite;
    uint32_t recent_sequence;
};

struct books_state_disk_legacy {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    uint32_t count;
    uint32_t next_sequence;
    uint32_t font_size;
    uint32_t theme;
    struct book_progress_disk_legacy entries[BOOKS_MAX];
    uint32_t checksum;
};

struct books_catalog_header_disk {
    uint32_t magic;
    uint32_t version;
    uint32_t entry_size;
    uint32_t count;
    uint32_t checksum;
};

struct book_catalog_entry_disk {
    char path[MAX_PATH];
    char title[96];
    char author[96];
    /* Unused since covers stopped being displayed;
     * kept so existing catalogs keep their entry size
     * and stay valid. Written empty, ignored on load. */
    char cover_path[MAX_PATH];
    uint32_t format;
    uint32_t size;
    uint32_t content_size;
    uint32_t mtime;
    uint32_t details_loaded;
};

static struct crazypod_book books[BOOKS_MAX];
static uint32_t recent_sequences[BOOKS_MAX];
/* Recents in display order, rebuilt lazily after the
 * sequences or the catalog change. Row title and detail
 * both resolve a position on every scroll step, and the
 * rank scan this replaces cost O(position * BOOKS_MAX)
 * each time -- about 41k iterations per step at the end
 * of a full 64-book Recents list. */
static int recent_order[BOOKS_MAX];
static int recent_order_count;
static bool recent_order_dirty = true;
static unsigned char book_text_encodings[BOOKS_MAX];
static bool book_utf8_bom[BOOKS_MAX];
static int book_count;
static bool books_scan_loaded;
static bool books_scan_dirty;
/* Boot defers the catalog file read until Books is
 * first entered; scan_needed stays true until then so
 * no caller mistakes the empty table for an empty
 * library. */
static bool books_catalog_load_pending;
static int active_epub_index = -1;
static bool progress_dirty;
static bool catalog_dirty;

static bool books_catalog_save(void);
static bool progress_unsynced;
static bool books_state_directory_ready;
/* One open page file, reused across page turns instead of
 * an open/close (FAT directory walk) for every page. */
static int page_fd = -1;
static int page_fd_index = -1;
static char page_fd_path[MAX_PATH];
/* Input window over the page file above, keyed by book
 * index + source path + file offset. Dropped wherever
 * the page fd closes (scan, USB invalidation, delete,
 * source switch), so it can never serve bytes from a
 * file that changed under it. UTF-8/EPUB/Markdown only;
 * GBK keeps its decode-per-page path. */
static unsigned char page_window[BOOK_PAGE_WINDOW_SIZE];
static int page_window_index = -1;
static char page_window_path[MAX_PATH];
static uint32_t page_window_start;
static size_t page_window_length;
static bool page_window_eof;
/* Chapter weight/image learning is idempotent for the
 * chapter just learned; repeating it per page cost two
 * path hashes and a slot scan per flip. */
static int learned_index = -1;
static int learned_chapter = -1;
static uint32_t learned_chapter_size;
static uint32_t learned_content_size;
/* Page starts reconstructed by previous_pages, kept so
 * flipping back past the session history (or resuming
 * mid-chapter and turning back repeatedly) does not
 * re-paginate the chapter from its start on every
 * rebuild. Keyed by book identity, chapter base and
 * font size; dropped with the page fd. Chapters longer
 * than the table fall back to re-pagination. */
#define PREVIOUS_STARTS_CAPACITY 1024
static uint32_t previous_starts[PREVIOUS_STARTS_CAPACITY];
static int previous_starts_count;
static int previous_starts_index = -1;
static uint32_t previous_starts_hash;
static uint32_t previous_starts_content_size;
static uint32_t previous_starts_base;
static int previous_starts_font = -1;
static uint32_t previous_starts_covered;
/* Extracted chapter text sizes and visible illustration
 * counts learned while reading an EPUB, for the weighted
 * progress percent (see crazypod_book_progress.h). 0 =
 * chapter not read yet; those are estimated from the
 * known chapters. In-memory only: stored progress
 * offsets do not change.
 *
 * Tables are kept for the last few books read, keyed by
 * path hash + content size rather than library index, so
 * they survive rescans and switching books. The old
 * single active-book table was dropped on every switch,
 * which made the same stored offset show one percent in
 * the reader and a different one in the library after
 * opening another book. Four slots cover Continue plus
 * the books a reader alternates between; a book evicted
 * from the slots falls back to the source-size estimate
 * until reopened. The chapter cap matches the EPUB
 * chapter table limit. */
#define BOOK_CHAPTER_WEIGHT_MAX 384
#define BOOK_WEIGHT_SLOTS 4
struct book_weight_slot {
    uint32_t path_hash;
    uint32_t content_size;
    uint32_t last_used;
    uint32_t sizes[BOOK_CHAPTER_WEIGHT_MAX];
    uint16_t images[BOOK_CHAPTER_WEIGHT_MAX];
};
static struct book_weight_slot
    book_weight_slots[BOOK_WEIGHT_SLOTS];
static uint32_t book_weight_clock;
/* Visible illustration offsets of the chapter most
 * recently paginated, so the percent for a page in that
 * chapter counts the illustrations actually turned
 * past instead of spreading them proportionally. A
 * prefetch or previous-page probe of another chapter
 * replaces the table; the percent then falls back to
 * the proportional spread (a few permille) until the
 * displayed chapter is paginated again. */
static uint32_t progress_image_offsets[
    CRAZYPOD_EPUB_IMAGE_MAX_PER_CHAPTER];
static int progress_image_count;
static int progress_image_chapter = -1;
static uint32_t progress_image_hash;
static uint32_t progress_image_content_size;

static uint32_t path_hash(const char *path);

static struct book_weight_slot *book_weight_slot_for(
    const struct crazypod_book *book, bool create)
{
    uint32_t hash = path_hash(book->path);
    struct book_weight_slot *oldest = NULL;
    int i;

    for(i = 0; i < BOOK_WEIGHT_SLOTS; ++i) {
        struct book_weight_slot *slot =
            &book_weight_slots[i];

        if(slot->content_size != 0 &&
           slot->path_hash == hash &&
           slot->content_size == book->content_size) {
            slot->last_used = ++book_weight_clock;
            return slot;
        }
        if(oldest == NULL ||
           slot->last_used < oldest->last_used)
            oldest = slot;
    }
    if(!create || book->content_size == 0)
        return NULL;
    memset(oldest, 0, sizeof(*oldest));
    oldest->path_hash = hash;
    oldest->content_size = book->content_size;
    oldest->last_used = ++book_weight_clock;
    return oldest;
}

static void reset_chapter_weights(int index)
{
    /* Only the USB invalidation path calls this now:
     * the disk is about to change under the tables.
     * Ordinary rescans keep them, keyed by path. */
    (void)index;
    memset(book_weight_slots, 0, sizeof(book_weight_slots));
    progress_image_count = 0;
    progress_image_chapter = -1;
}

static void learn_chapter_weight(int index, int chapter,
                                 uint32_t size)
{
    struct book_weight_slot *slot;

    if(index < 0 || index >= book_count ||
       chapter < 0 || chapter >= BOOK_CHAPTER_WEIGHT_MAX ||
       size == 0)
        return;
    slot = book_weight_slot_for(&books[index], true);
    if(slot != NULL)
        slot->sizes[chapter] = size;
}

static void learn_chapter_images(
    int index, int chapter,
    const struct crazypod_epub_image *images, int count)
{
    struct book_weight_slot *slot;
    int visible = 0;
    int i;

    if(index < 0 || index >= book_count ||
       chapter < 0 || chapter >= BOOK_CHAPTER_WEIGHT_MAX ||
       images == NULL || count < 0)
        return;
    if(count > CRAZYPOD_EPUB_IMAGE_MAX_PER_CHAPTER)
        count = CRAZYPOD_EPUB_IMAGE_MAX_PER_CHAPTER;
    progress_image_count = 0;
    for(i = 0; i < count; ++i) {
        if(images[i].hidden)
            continue;
        progress_image_offsets[progress_image_count++] =
            images[i].offset;
        ++visible;
    }
    progress_image_chapter = chapter;
    progress_image_hash = path_hash(books[index].path);
    progress_image_content_size =
        books[index].content_size;
    slot = book_weight_slot_for(&books[index], true);
    if(slot != NULL)
        slot->images[chapter] =
            (uint16_t)(visible > 65535 ? 65535 : visible);
}
/* content_size snapshot across a rescan, keyed by path. */
static uint32_t scan_snapshot_hash[BOOKS_MAX];
static uint32_t scan_snapshot_size[BOOKS_MAX];
static uint32_t scan_snapshot_mtime[BOOKS_MAX];
static uint32_t scan_snapshot_content[BOOKS_MAX];
static char scan_snapshot_title[BOOKS_MAX][96];
static char scan_snapshot_author[BOOKS_MAX][96];
static bool scan_snapshot_details[BOOKS_MAX];
static int scan_snapshot_count;

static void close_page_fd(void)
{
    if(page_fd >= 0)
        close(page_fd);
    page_fd = -1;
    page_fd_index = -1;
    page_fd_path[0] = '\0';
    page_window_index = -1;
    page_window_path[0] = '\0';
    page_window_length = 0;
    learned_index = -1;
    learned_chapter = -1;
    previous_starts_count = 0;
    previous_starts_index = -1;
    previous_starts_covered = 0;
}
static struct books_state_disk persisted;
static unsigned char page_input[BOOK_PAGE_INPUT_SIZE];
static unsigned char page_utf8[BOOK_PAGE_INPUT_SIZE * 3 + 1];
static unsigned char encoding_sample[BOOK_ENCODING_SAMPLE_SIZE];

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

static uint32_t path_hash(const char *path)
{
    return hash_bytes(2166136261u, path, strlen(path));
}

/* The checksum covers the whole record with the
 * checksum field itself read as zero, for either
 * record layout: checksum_offset is where that
 * field sits and size is the full record size. */
static uint32_t state_checksum_bytes(const void *state,
                                     size_t size,
                                     size_t checksum_offset)
{
    static const uint32_t zero = 0;
    const unsigned char *bytes = state;
    uint32_t hash = hash_bytes(2166136261u, bytes,
                               checksum_offset);

    hash = hash_bytes(hash, &zero, sizeof(zero));
    if(size > checksum_offset + sizeof(zero))
        hash = hash_bytes(
            hash, bytes + checksum_offset + sizeof(zero),
            size - checksum_offset - sizeof(zero));
    return hash;
}

static uint32_t state_checksum(const struct books_state_disk *state)
{
    return state_checksum_bytes(
        state, sizeof(*state),
        offsetof(struct books_state_disk, checksum));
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

static uint32_t catalog_hash_header(
    const struct books_catalog_header_disk *header)
{
    return hash_bytes(
        2166136261u, header,
        offsetof(struct books_catalog_header_disk, checksum));
}

static bool utf8_valid(const unsigned char *data, size_t count,
                       bool allow_truncated_tail)
{
    size_t i = 0;

    while(i < count) {
        unsigned char first = data[i];
        size_t needed;

        if(first < 0x80) {
            ++i;
            continue;
        }
        if(first >= 0xc2 && first <= 0xdf)
            needed = 2;
        else if(first >= 0xe0 && first <= 0xef)
            needed = 3;
        else if(first >= 0xf0 && first <= 0xf4)
            needed = 4;
        else
            return false;
        if(i + needed > count)
            return allow_truncated_tail;
        if((data[i + 1] & 0xc0) != 0x80)
            return false;
        if(first == 0xe0 && data[i + 1] < 0xa0)
            return false;
        if(first == 0xed && data[i + 1] >= 0xa0)
            return false;
        if(first == 0xf0 && data[i + 1] < 0x90)
            return false;
        if(first == 0xf4 && data[i + 1] >= 0x90)
            return false;
        if(needed >= 3 && (data[i + 2] & 0xc0) != 0x80)
            return false;
        if(needed == 4 && (data[i + 3] & 0xc0) != 0x80)
            return false;
        i += needed;
    }
    return true;
}

static bool gbk_lead(unsigned char value)
{
    return value >= 0x81 && value <= 0xfe;
}

static bool gbk_trail(unsigned char value)
{
    return value >= 0x40 && value <= 0xfe && value != 0x7f;
}

static bool gbk_valid(const unsigned char *data, size_t count,
                      bool allow_truncated_tail)
{
    size_t i = 0;

    while(i < count) {
        if(data[i] < 0x80) {
            ++i;
            continue;
        }
        if(!gbk_lead(data[i]))
            return false;
        if(i + 1 >= count)
            return allow_truncated_tail;
        if(!gbk_trail(data[i + 1]))
            return false;
        i += 2;
    }
    return true;
}

static enum book_text_encoding detect_text_encoding(int fd, bool *has_bom)
{
    size_t sample_count = 0;
    size_t scanned = 0;
    bool found_high_byte = false;
    bool at_file_start = true;

    *has_bom = false;
    if(lseek(fd, 0, SEEK_SET) < 0)
        return BOOK_TEXT_ENCODING_UTF8;
    while(sample_count < sizeof(encoding_sample)) {
        ssize_t count = read(fd, encoding_sample + sample_count,
                             sizeof(encoding_sample) - sample_count);
        size_t i;

        if(count <= 0)
            break;
        if(at_file_start && count >= 3 &&
           encoding_sample[0] == 0xef &&
           encoding_sample[1] == 0xbb &&
           encoding_sample[2] == 0xbf) {
            *has_bom = true;
            return BOOK_TEXT_ENCODING_UTF8;
        }
        at_file_start = false;
        if(!found_high_byte) {
            scanned += (size_t)count;
            for(i = 0; i < (size_t)count; ++i) {
                if(encoding_sample[i] >= 0x80)
                    break;
            }
            if(i == (size_t)count) {
                sample_count = 0;
                if(scanned >= BOOK_ENCODING_SCAN_MAX)
                    break;
                continue;
            }
            memmove(encoding_sample, encoding_sample + i,
                    (size_t)count - i);
            sample_count = (size_t)count - i;
            found_high_byte = true;
        } else {
            sample_count += (size_t)count;
        }
    }
    if(!found_high_byte)
        return BOOK_TEXT_ENCODING_UTF8;
    if(!utf8_valid(encoding_sample, sample_count, true) &&
       gbk_valid(encoding_sample, sample_count, true))
        return BOOK_TEXT_ENCODING_GBK;
    return BOOK_TEXT_ENCODING_UTF8;
}

static uint32_t align_gbk_offset(int fd, uint32_t target)
{
    uint32_t boundary = 0;
    uint32_t cursor = target;
    uint32_t position;

    while(cursor > 0) {
        uint32_t start = cursor > sizeof(page_input)
            ? cursor - sizeof(page_input) : 0;
        size_t wanted = cursor - start;
        ssize_t count;
        size_t i;

        if(lseek(fd, start, SEEK_SET) < 0)
            return 0;
        count = read(fd, page_input, wanted);
        if(count <= 0)
            return 0;
        for(i = (size_t)count; i > 0; --i) {
            if(page_input[i - 1] == '\n' ||
               page_input[i - 1] == '\r') {
                boundary = start + (uint32_t)i;
                cursor = 0;
                break;
            }
        }
        if(cursor != 0)
            cursor = start;
    }

    position = boundary;
    while(position < target) {
        size_t wanted = target - position;
        ssize_t count;
        size_t i = 0;

        if(wanted > sizeof(page_input))
            wanted = sizeof(page_input);
        if(lseek(fd, position, SEEK_SET) < 0)
            return boundary;
        count = read(fd, page_input, wanted);
        if(count <= 0)
            return boundary;
        while(i < (size_t)count && position < target) {
            uint32_t character_start = position;

            if(page_input[i] < 0x80) {
                ++i;
                ++position;
                continue;
            }
            if(i + 1 >= (size_t)count) {
                if(position + 1 >= target)
                    return character_start;
                break;
            }
            if(gbk_lead(page_input[i]) &&
               gbk_trail(page_input[i + 1])) {
                if(position + 2 > target)
                    return character_start;
                i += 2;
                position += 2;
            } else {
                ++i;
                ++position;
            }
        }
    }
    return position;
}

static size_t utf8_character_bytes(const unsigned char *data,
                                   size_t count, size_t offset)
{
    unsigned char value = data[offset];
    size_t bytes = 1;

    if((value & 0xe0) == 0xc0)
        bytes = 2;
    else if((value & 0xf0) == 0xe0)
        bytes = 3;
    else if((value & 0xf8) == 0xf0)
        bytes = 4;
    return offset + bytes <= count ? bytes : 0;
}

/* Bytes of the window that form whole GBK characters.
 * An invalid pair (lead byte with a non-trail byte
 * after it, from a corrupt or mixed-encoding file)
 * counts as one byte so the page still loads; only a
 * lone lead byte at the very end of a non-final
 * window is held back, since its trail byte may sit
 * in the next window. At EOF it is included (and
 * sanitized below) instead of stranding the reader
 * on a page that can never advance. */
static size_t complete_gbk_bytes(const unsigned char *data,
                                 size_t count, bool at_eof)
{
    size_t i = 0;

    while(i < count) {
        if(data[i] < 0x80 || !gbk_lead(data[i])) {
            ++i;
        } else if(i + 1 < count) {
            i += gbk_trail(data[i + 1]) ? 2 : 1;
        } else if(at_eof) {
            ++i;
        } else {
            break;
        }
    }
    return i;
}

/* The GB2312 decoder consumes two bytes for any high
 * byte, so an invalid lead byte would swallow the
 * ASCII character after it. Replace every high byte
 * that does not start a valid pair with '?' first:
 * one source byte, one replacement character, and
 * the following text stays intact. */
static void sanitize_gbk_bytes(unsigned char *data,
                               size_t count)
{
    size_t i = 0;

    while(i < count) {
        if(data[i] < 0x80) {
            ++i;
        } else if(gbk_lead(data[i]) && i + 1 < count &&
                  gbk_trail(data[i + 1])) {
            i += 2;
        } else {
            data[i] = '?';
            ++i;
        }
    }
}

/* Chapter illustrations for paginate_text (EPUB only;
 * NULL/0 for plain text). `page_offset` is the local
 * chapter offset the input window starts at, so image
 * offsets compare directly. */
struct paginate_images {
    const struct crazypod_epub_image *images;
    int count;
    int chapter;
    uint32_t page_offset;
    uint32_t chapter_base;
    int block_lines;
    struct crazypod_book_page_image *result;
};

/* Advance widths in 1/16 px for the 14 px reader font
 * (from its glyph table; the few ASCII symbols the font
 * lacks use the fallback font's approximate width).
 * Pagination used to count ASCII as half a CJK glyph,
 * but real English advances average ~8 px, so a
 * 41-unit line overflowed the 300 px label, wrapped
 * again in LVGL, and the extra lines were clipped off
 * the page bottom and lost. */
static const unsigned char reader_ascii_advance[95] = {
    75, 64, 96, 144, 112, 217, 163, 56, 75, 75,
    144, 136, 59, 136, 59, 112, 134, 134, 134, 134,
    134, 134, 134, 134, 134, 134, 59, 59, 144, 144,
    144, 120, 176, 147, 152, 163, 158, 143, 129, 168,
    161, 53, 116, 155, 132, 198, 161, 172, 144, 172,
    151, 142, 139, 160, 143, 208, 143, 148, 140, 75,
    88, 75, 96, 112, 80, 131, 123, 131, 124, 84,
    132, 125, 57, 60, 118, 53, 192, 125, 131, 131,
    131, 82, 113, 80, 125, 108, 169, 114, 111, 109,
    80, 64, 80, 144, 0
};

static int reader_character_advance(
    const unsigned char *utf8, size_t count, size_t input)
{
    unsigned char value = utf8[input];
    uint32_t codepoint;

    if(value < 0x80) {
        int advance = value >= 0x20
            ? reader_ascii_advance[value - 0x20] : 75;

        return advance > 0 ? advance : 75;
    }
    if((value & 0xe0) == 0xc0 && input + 1 < count)
        codepoint = ((value & 0x1f) << 6) |
            (utf8[input + 1] & 0x3f);
    else if((value & 0xf0) == 0xe0 && input + 2 < count)
        codepoint = ((value & 0x0f) << 12) |
            ((utf8[input + 1] & 0x3f) << 6) |
            (utf8[input + 2] & 0x3f);
    else
        codepoint = 0x10000;
    if(codepoint >= 0x1100)
        return 224; /* full-width: 14 px */
    if(codepoint < 0x250)
        return 128; /* accented Latin */
    return 160;
}

/* `input_limited` (when non-NULL) reports that the
 * result depended on where the input window ended:
 * the page ran out of input, or an illustration
 * placeholder / character was torn by the window end.
 * A caller serving a short cached window tail must
 * then re-read and paginate again; every other stop
 * (page full, output full) is window-independent. */
static size_t paginate_text(const unsigned char *utf8, size_t utf8_count,
                            const unsigned char *source, size_t source_count,
                            bool source_is_gbk, bool markdown,
                            char *text, size_t size,
                            int max_lines, int max_line_units,
                            bool at_eof,
                            const struct paginate_images *page_images,
                            bool *input_limited)
{
    size_t input = 0;
    size_t source_input = 0;
    size_t output = 0;
    int visual_lines = 1;
    int line_units = 0;
    int image_index = 0;
    bool image_placed = false;

    if(input_limited != NULL)
        *input_limited = false;
    if(page_images != NULL && page_images->result != NULL)
        memset(page_images->result, 0,
               sizeof(*page_images->result));

    while(input < utf8_count && source_input < source_count &&
          output + 1 < size) {
        unsigned char value;

        if(page_images != NULL && page_images->count > 0) {
            uint32_t absolute = page_images->page_offset +
                (uint32_t)source_input;
            const struct crazypod_epub_image *image;

            while(image_index < page_images->count &&
                  page_images->images[image_index].offset <
                      absolute)
                ++image_index;
            image = image_index < page_images->count
                ? &page_images->images[image_index] : NULL;
            if(image != NULL && image->offset == absolute) {
                size_t placeholder = image->placeholder_len;
                int pre_lines = output == 0 ? 0 :
                    text[output - 1] == '\n'
                        ? visual_lines - 1 : visual_lines;

                if(image->hidden) {
                    /* Unsupported/external illustration:
                     * skip the placeholder and the line
                     * break that ended it, reserving no
                     * space and leaving no "[图]" text.
                     * The bytes stay in the chapter text,
                     * so consumed offsets (and stored
                     * progress) are exactly as before.
                     * Surrounding paragraph breaks and
                     * any figcaption text remain. */
                    if(placeholder > utf8_count - input) {
                        if(output > 0) {
                            if(input_limited != NULL)
                                *input_limited = true;
                            break;
                        }
                        /* Torn placeholder at the very
                         * end of the chapter: consume
                         * the rest rather than show it. */
                        input = utf8_count;
                        source_input = source_count;
                        ++image_index;
                        break;
                    }
                    if(placeholder < 5 ||
                       memcmp(utf8 + input,
                              "[\xe5\x9b\xbe", 4) != 0 ||
                       utf8[input + placeholder - 1] !=
                           ']') {
                        /* Sidecar disagrees with the
                         * text (stale cache): plain
                         * text, as for visible images. */
                        ++image_index;
                    }
                    else {
                        input += placeholder;
                        source_input += placeholder;
                        ++image_index;
                        if(input < utf8_count &&
                           utf8[input] == '\n') {
                            ++input;
                            ++source_input;
                        }
                        continue;
                    }
                }

                /* One image block per page, and only
                 * when the whole block fits: otherwise
                 * the placeholder starts the next page,
                 * so text and image never overlap and
                 * back-pagination (which replays this
                 * same function) lands on the same
                 * boundaries. */
                if(image_placed)
                    break;
                if(placeholder > utf8_count - input) {
                    if(output > 0) {
                        if(input_limited != NULL)
                            *input_limited = true;
                        break;
                    }
                    /* Truncated placeholder at the very
                     * end of the chapter: plain text. */
                    ++image_index;
                }
                else if(output + placeholder >= size) {
                    if(output > 0)
                        break;
                    ++image_index;
                }
                else if(memcmp(utf8 + input,
                               "[\xe5\x9b\xbe", 4) != 0 ||
                        utf8[input + placeholder - 1] !=
                            ']') {
                    /* Sidecar disagrees with the text
                     * (stale cache): plain text. */
                    ++image_index;
                }
                else if(pre_lines +
                            page_images->block_lines >
                        max_lines && output > 0)
                    break;
                else {
                    /* Copy the placeholder into the page
                     * text as the renderer's split point
                     * only; it is never shown. */
                    memcpy(text + output, utf8 + input,
                           placeholder);
                    if(page_images->result != NULL) {
                        struct crazypod_book_page_image
                            *result = page_images->result;

                        result->present = true;
                        result->chapter =
                            page_images->chapter;
                        result->image_index = image_index;
                        result->offset =
                            page_images->chapter_base +
                            image->offset;
                        result->placeholder_len =
                            image->placeholder_len;
                        result->text_before =
                            (uint16_t)output;
                        result->pre_lines =
                            (uint8_t)pre_lines;
                        result->block_lines =
                            (uint8_t)page_images->block_lines;
                    }
                    output += placeholder;
                    input += placeholder;
                    source_input += placeholder;
                    ++image_index;
                    image_placed = true;
                    visual_lines = pre_lines +
                        page_images->block_lines;
                    /* Following text starts below the
                     * block; the paragraph break that
                     * ended the placeholder's line is
                     * swallowed instead of counting as
                     * a blank line. */
                    line_units = max_line_units + 1;
                    if(input < utf8_count &&
                       utf8[input] == '\n') {
                        ++input;
                        ++source_input;
                    }
                    continue;
                }
            }
        }
        value = utf8[input];
        size_t character_bytes =
            utf8_character_bytes(utf8, utf8_count, input);
        size_t source_bytes = character_bytes;
        int units;

        if(character_bytes == 0) {
            /* Truncated UTF-8 sequence. Mid-book it is
             * split by the read window and the next
             * page re-reads it whole; at EOF it will
             * never complete, so consume it as one
             * replacement character instead of leaving
             * an empty page that cannot advance. */
            if(!at_eof || output + 3 >= size) {
                if(!at_eof && input_limited != NULL)
                    *input_limited = true;
                break;
            }
            if(line_units + 224 > max_line_units) {
                if(visual_lines >= max_lines)
                    break;
                ++visual_lines;
                line_units = 0;
            }
            memcpy(text + output, "\xef\xbf\xbd", 3);
            output += 3;
            input = utf8_count;
            source_input = source_count;
            break;
        }
        if(source_is_gbk) {
            source_bytes = source[source_input] < 0x80 ? 1 : 2;
            if(source_input + source_bytes > source_count) {
                if(input_limited != NULL)
                    *input_limited = true;
                break;
            }
        }
        if(markdown && (value == '#' || value == '*' || value == '`')) {
            input += character_bytes;
            source_input += source_bytes;
            continue;
        }
        if(value == '\r') {
            input += character_bytes;
            source_input += source_bytes;
            continue;
        }
        if(value == '\n') {
            if(visual_lines >= max_lines)
                break;
            text[output++] = '\n';
            input += character_bytes;
            source_input += source_bytes;
            ++visual_lines;
            line_units = 0;
            continue;
        }
        if(output + character_bytes >= size)
            break;
        units = reader_character_advance(utf8, utf8_count, input);
        if(line_units + units > max_line_units) {
            if(visual_lines >= max_lines)
                break;
            ++visual_lines;
            line_units = 0;
        }
        memcpy(text + output, utf8 + input, character_bytes);
        output += character_bytes;
        input += character_bytes;
        source_input += source_bytes;
        line_units += units;
    }
    if((input >= utf8_count ||
        source_input >= source_count) &&
       input_limited != NULL)
        *input_limited = true;
    text[output] = '\0';
    return source_input;
}

static void ensure_books_state_directory(void)
{
    if(books_state_directory_ready)
        return;
    mkdir("/.crazypod");
    mkdir(BOOKS_STATE_DIRECTORY);
    books_state_directory_ready = true;
}

static int open_state_temp(const char *path)
{
    int fd;

    ensure_books_state_directory();
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd < 0) {
        /* Directory may have been removed over USB. */
        books_state_directory_ready = false;
        ensure_books_state_directory();
        fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    }
    return fd;
}

static bool state_save_ex(bool sync)
{
    int fd;
    bool success;

    persisted.magic = BOOKS_MAGIC;
    persisted.version = BOOKS_VERSION;
    persisted.size = sizeof(persisted);
    /* Every save is a new generation. Load picks the
     * newest valid record among main/backup/temp, and
     * that only works if a bookmark/favorite/settings
     * save (which assigns no recent sequence) still
     * outranks the backup it rotated away from. */
    if(++persisted.next_sequence == 0)
        persisted.next_sequence = 1;
    persisted.checksum = state_checksum(&persisted);
    fd = open_state_temp(BOOKS_STATE_TEMP);
    if(fd < 0)
        return false;
    success = write_exact(fd, &persisted, sizeof(persisted));
    /* The periodic reader checkpoint skips the fsync: the
     * temp/backup/main rotation still leaves a valid record
     * (newest checksum-valid wins on load), and lock,
     * shutdown and leaving the reader re-save with fsync
     * before the latest position must be durable. Every
     * other save (bookmark, favorite, settings) syncs. */
    if(sync && fsync(fd) < 0)
        success = false;
    close(fd);
    if(!success) {
        remove(BOOKS_STATE_TEMP);
        return false;
    }
    /* Keep the previous record as a backup until the new
     * one is in place: power loss anywhere in this sequence
     * leaves a valid main, backup or temp file to load. */
    (void)rename(BOOKS_STATE_PATH, BOOKS_STATE_BACKUP);
    if(rename(BOOKS_STATE_TEMP, BOOKS_STATE_PATH) < 0) {
        (void)rename(BOOKS_STATE_BACKUP, BOOKS_STATE_PATH);
        remove(BOOKS_STATE_TEMP);
        return false;
    }
    progress_dirty = false;
    progress_unsynced = !sync;
    return true;
}

static bool state_save(void)
{
    return state_save_ex(true);
}

bool crazypod_books_progress_dirty(void)
{
    return progress_dirty;
}

bool crazypod_books_flush_progress(void)
{
    bool progress_ok;
    bool catalog_ok;

    /* Durable flush (lock, screen-off, shutdown, leaving
     * the reader, USB): also re-save a checkpoint that was
     * written without fsync, so the latest position is on
     * stable storage, not just in the disk cache. The
     * debounced catalog rides along so probed details
     * survive the same exits; progress goes first because
     * it is the record that must not be lost. */
    progress_ok = (!progress_dirty && !progress_unsynced) ||
        state_save_ex(true);
    catalog_ok = !catalog_dirty || books_catalog_save();
    return progress_ok && catalog_ok;
}

bool crazypod_books_checkpoint_progress(void)
{
    return !progress_dirty || state_save_ex(false);
}

static const char *extension(const char *path)
{
    const char *dot = strrchr(path, '.');
    return dot != NULL ? dot : "";
}

static bool text_equal_ignore_case(const char *left, const char *right)
{
    while(*left != '\0' && *right != '\0') {
        char a = *left++;
        char b = *right++;
        if(a >= 'A' && a <= 'Z')
            a = (char)(a - 'A' + 'a');
        if(b >= 'A' && b <= 'Z')
            b = (char)(b - 'A' + 'a');
        if(a != b)
            return false;
    }
    return *left == *right;
}

static bool book_format(const char *path, enum crazypod_book_format *format)
{
    const char *suffix = extension(path);

    if(text_equal_ignore_case(suffix, ".txt")) {
        *format = CRAZYPOD_BOOK_TXT;
        return true;
    }
    if(text_equal_ignore_case(suffix, ".md") ||
       text_equal_ignore_case(suffix, ".markdown")) {
        *format = CRAZYPOD_BOOK_MARKDOWN;
        return true;
    }
    if(text_equal_ignore_case(suffix, ".epub")) {
        *format = CRAZYPOD_BOOK_EPUB;
        return true;
    }
    return false;
}

static bool append_path(char *output, size_t size, const char *directory,
                        const char *name)
{
    int result = snprintf(output, size, "%s/%s", directory, name);
    return result > 0 && (size_t)result < size;
}

static void title_from_path(char *title, size_t size, const char *path)
{
    const char *name = strrchr(path, '/');
    const char *dot;
    size_t length;

    name = name != NULL ? name + 1 : path;
    dot = strrchr(name, '.');
    length = dot != NULL ? (size_t)(dot - name) : strlen(name);
    if(length >= size)
        length = size - 1;
    memcpy(title, name, length);
    title[length] = '\0';
}

static const struct book_progress_disk *saved_progress(uint32_t hash)
{
    uint32_t i;
    for(i = 0; i < persisted.count; ++i) {
        if(persisted.entries[i].path_hash == hash)
            return &persisted.entries[i];
    }
    return NULL;
}

/* Load a saved bookmark list into a catalog book,
 * keeping the checks the single bookmark had: a
 * plain-text bookmark at or past the end of the
 * file now at this path is dropped (same path,
 * different book), while an EPUB bookmark is kept
 * until the book is prepared and its virtual size
 * is known. The result is sorted and deduplicated
 * whatever the record held. */
static void apply_saved_bookmarks(
    struct crazypod_book *book,
    const struct book_progress_disk *saved)
{
    uint32_t i;

    book->bookmark = CRAZYPOD_BOOKMARK_NONE;
    book->bookmark_count = 0;
    for(i = 0; i < CRAZYPOD_BOOK_BOOKMARKS_MAX; ++i)
        book->bookmarks[i] = CRAZYPOD_BOOKMARK_NONE;
    if(saved == NULL)
        return;
    for(i = 0; i < saved->bookmark_count &&
               i < CRAZYPOD_BOOK_BOOKMARKS_MAX; ++i) {
        uint32_t offset = saved->bookmarks[i];
        int position = book->bookmark_count;
        int j;

        if(offset == CRAZYPOD_BOOKMARK_NONE ||
           (book->format != CRAZYPOD_BOOK_EPUB &&
            offset >= book->content_size))
            continue;
        for(j = 0; j < book->bookmark_count; ++j) {
            if(book->bookmarks[j] == offset) {
                position = -1;
                break;
            }
            if(book->bookmarks[j] > offset) {
                position = j;
                break;
            }
        }
        if(position < 0 ||
           book->bookmark_count >=
               CRAZYPOD_BOOK_BOOKMARKS_MAX)
            continue;
        for(j = book->bookmark_count; j > position; --j)
            book->bookmarks[j] = book->bookmarks[j - 1];
        book->bookmarks[position] = offset;
        ++book->bookmark_count;
    }
    if(book->bookmark_count > 0)
        book->bookmark = book->bookmarks[0];
}

static void add_book(const char *path, const struct dirinfo *info,
                     enum crazypod_book_format format)
{
    const struct book_progress_disk *saved;
    struct crazypod_book *book;
    uint32_t hash;

    if(book_count >= BOOKS_MAX)
        return;
    book = &books[book_count];
    memset(book, 0, sizeof(*book));
    book->bookmark = CRAZYPOD_BOOKMARK_NONE;
    snprintf(book->path, sizeof(book->path), "%s", path);
    title_from_path(book->title, sizeof(book->title), path);
    book->format = format;
    book->size = info->size > 0 ? (uint32_t)info->size : 0;
    book->content_size =
        format == CRAZYPOD_BOOK_EPUB ? 0 : book->size;
    book->mtime = info->mtime > 0 ? (uint32_t)info->mtime : 0;
    hash = path_hash(path);
    if(format == CRAZYPOD_BOOK_EPUB) {
        int i;

        /*
         * A rescan used to zero the extracted-text size the
         * catalog had stored, so the next open looked like a
         * first open. Restore it when path, size and mtime
         * still match the book that was prepared before.
         */
        for(i = 0; i < scan_snapshot_count; ++i) {
            if(scan_snapshot_hash[i] == hash &&
               scan_snapshot_size[i] == book->size &&
               scan_snapshot_mtime[i] == book->mtime) {
                book->content_size = scan_snapshot_content[i];
                if(scan_snapshot_details[i]) {
                    snprintf(book->title, sizeof(book->title),
                             "%s", scan_snapshot_title[i]);
                    snprintf(book->author,
                             sizeof(book->author),
                             "%s", scan_snapshot_author[i]);
                    book->details_loaded = true;
                }
                break;
            }
        }
    }
    saved = saved_progress(hash);
    if(saved != NULL) {
        book->progress = format == CRAZYPOD_BOOK_EPUB ||
                         saved->progress < book->content_size
            ? saved->progress : 0;
        apply_saved_bookmarks(book, saved);
        book->favorite = saved->favorite != 0;
        recent_sequences[book_count] = saved->recent_sequence;
    }
    ++book_count;
    recent_order_dirty = true;
}

static void reset_book_catalog(void)
{
    memset(books, 0, sizeof(books));
    memset(recent_sequences, 0, sizeof(recent_sequences));
    recent_order_count = 0;
    recent_order_dirty = true;
    memset(book_text_encodings, 0, sizeof(book_text_encodings));
    memset(book_utf8_bom, 0, sizeof(book_utf8_bom));
    book_count = 0;
    active_epub_index = -1;
}

static void catalog_entry_from_book(
    struct book_catalog_entry_disk *entry,
    const struct crazypod_book *book)
{
    memset(entry, 0, sizeof(*entry));
    snprintf(entry->path, sizeof(entry->path), "%s", book->path);
    if(book->details_loaded) {
        snprintf(entry->title, sizeof(entry->title),
                 "%s", book->title);
        snprintf(entry->author, sizeof(entry->author),
                 "%s", book->author);
        entry->details_loaded = 1;
    }
    entry->format = (uint32_t)book->format;
    entry->size = book->size;
    entry->content_size = book->content_size;
    entry->mtime = book->mtime;
}

static bool books_catalog_save(void)
{
    struct books_catalog_header_disk header;
    struct book_catalog_entry_disk entry;
    uint32_t hash;
    int fd;
    int i;
    bool success;

    memset(&header, 0, sizeof(header));
    header.magic = BOOKS_CATALOG_MAGIC;
    header.version = BOOKS_CATALOG_VERSION;
    header.entry_size = sizeof(entry);
    header.count = (uint32_t)book_count;
    hash = catalog_hash_header(&header);
    for(i = 0; i < book_count; ++i) {
        catalog_entry_from_book(&entry, &books[i]);
        hash = hash_bytes(hash, &entry, sizeof(entry));
    }
    header.checksum = hash;

    fd = open_state_temp(BOOKS_CATALOG_TEMP);
    if(fd < 0)
        return false;
    success = write_exact(fd, &header, sizeof(header));
    for(i = 0; success && i < book_count; ++i) {
        catalog_entry_from_book(&entry, &books[i]);
        success = write_exact(fd, &entry, sizeof(entry));
    }
    /* No fsync: rebuildable cache guarded by checksum.
     * Callers debounce through catalog_dirty, so this
     * whole-file rewrite runs when idle or on leaving
     * the books pages, not after every probe; a torn
     * catalog only costs a rescan, progress is separate. */
    close(fd);
    if(!success || rename(BOOKS_CATALOG_TEMP,
                          BOOKS_CATALOG_PATH) < 0) {
        remove(BOOKS_CATALOG_TEMP);
        return false;
    }
    catalog_dirty = false;
    return true;
}

bool crazypod_books_catalog_dirty(void)
{
    return catalog_dirty;
}

bool crazypod_books_flush_catalog(void)
{
    /* A failed write stays dirty so the idle service
     * retries it instead of losing the probed details. */
    return !catalog_dirty || books_catalog_save();
}

static bool books_catalog_load(void)
{
    struct books_catalog_header_disk header;
    struct book_catalog_entry_disk entry;
    uint32_t hash;
    uint32_t i;
    int fd = open(BOOKS_CATALOG_PATH, O_RDONLY);
    bool valid;

    if(fd < 0)
        return false;
    valid = read_exact(fd, &header, sizeof(header)) &&
        header.magic == BOOKS_CATALOG_MAGIC &&
        header.version == BOOKS_CATALOG_VERSION &&
        header.entry_size == sizeof(entry) &&
        header.count <= BOOKS_MAX &&
        filesize(fd) == (off_t)(sizeof(header) +
            header.count * sizeof(entry));
    hash = valid ? catalog_hash_header(&header) : 0;
    reset_book_catalog();
    for(i = 0; valid && i < header.count; ++i) {
        const struct book_progress_disk *saved;
        struct crazypod_book *book;

        valid = read_exact(fd, &entry, sizeof(entry)) &&
            memchr(entry.path, '\0', sizeof(entry.path)) != NULL &&
            memchr(entry.title, '\0',
                   sizeof(entry.title)) != NULL &&
            memchr(entry.author, '\0',
                   sizeof(entry.author)) != NULL &&
            memchr(entry.cover_path, '\0',
                   sizeof(entry.cover_path)) != NULL &&
            strncmp(entry.path, BOOKS_DIRECTORY "/",
                    sizeof(BOOKS_DIRECTORY)) == 0 &&
            entry.format <= CRAZYPOD_BOOK_EPUB;
        if(!valid)
            break;
        hash = hash_bytes(hash, &entry, sizeof(entry));
        book = &books[book_count];
        memset(book, 0, sizeof(*book));
        snprintf(book->path, sizeof(book->path), "%s", entry.path);
        title_from_path(book->title, sizeof(book->title), entry.path);
        book->format = (enum crazypod_book_format)entry.format;
        book->size = entry.size;
        book->content_size = book->format == CRAZYPOD_BOOK_EPUB
            ? entry.content_size : entry.size;
        book->mtime = entry.mtime;
        if(entry.details_loaded != 0) {
            if(entry.title[0] != '\0')
                snprintf(book->title, sizeof(book->title),
                         "%s", entry.title);
            snprintf(book->author, sizeof(book->author),
                     "%s", entry.author);
            book->details_loaded = true;
        }
        book->bookmark = CRAZYPOD_BOOKMARK_NONE;
        saved = saved_progress(path_hash(book->path));
        if(saved != NULL) {
            book->progress = book->format == CRAZYPOD_BOOK_EPUB ||
                             saved->progress < book->content_size
                ? saved->progress : 0;
            apply_saved_bookmarks(book, saved);
            book->favorite = saved->favorite != 0;
            recent_sequences[book_count] = saved->recent_sequence;
        }
        ++book_count;
        recent_order_dirty = true;
    }
    close(fd);
    valid = valid && hash == header.checksum;
    if(!valid)
        reset_book_catalog();
    return valid;
}

static void scan_directory(const char *path, int depth)
{
    DIR *directory;
    struct DIRENT *entry;

    if(depth > BOOKS_SCAN_DEPTH || book_count >= BOOKS_MAX)
        return;
    directory = opendir(path);
    if(directory == NULL)
        return;
    while((entry = readdir(directory)) != NULL &&
          book_count < BOOKS_MAX) {
        struct dirinfo info;
        enum crazypod_book_format format;
        char child[MAX_PATH];

        if(entry->d_name[0] == '.' ||
           !append_path(child, sizeof(child), path, entry->d_name))
            continue;
        info = dir_get_info(directory, entry);
        if(info.attribute & ATTR_DIRECTORY) {
            /*
             * An unpacked .epub directory (Apple Books
             * layout) is one book; do not recurse into
             * its chapters and images.
             */
            if(crazypod_epub_directory_is_book(child))
                add_book(child, &info, CRAZYPOD_BOOK_EPUB);
            else
                scan_directory(child, depth + 1);
        }
        else if(book_format(child, &format))
            add_book(child, &info, format);
    }
    closedir(directory);
}

/* The record size a version must declare: version 3
 * has the multi-bookmark layout, versions 1/2 the
 * legacy one. Anything else is not a record this
 * build can trust, whatever its checksum says. */
static bool state_header_valid(const uint32_t header[5])
{
    if(header[0] != BOOKS_MAGIC || header[3] > BOOKS_MAX)
        return false;
    if(header[1] == BOOKS_VERSION)
        return header[2] == sizeof(struct books_state_disk);
    if(header[1] == BOOKS_VERSION_LEGACY ||
       header[1] == BOOKS_VERSION_LEGACY_V1)
        return header[2] ==
            sizeof(struct books_state_disk_legacy);
    return false;
}

/* Restore the bookmark invariant (sorted,
 * deduplicated, no NONE entries, mirror in sync)
 * on a checksum-valid record, so later code never
 * has to re-check it. A count past the cap cannot
 * come from a record this build wrote: the file
 * is rejected and the rotation falls back. */
static bool sanitize_state_bookmarks(
    struct books_state_disk *state)
{
    uint32_t i;

    for(i = 0; i < state->count; ++i) {
        struct book_progress_disk *entry =
            &state->entries[i];
        uint32_t sorted[CRAZYPOD_BOOK_BOOKMARKS_MAX];
        uint32_t kept = 0;
        uint32_t j;

        if(entry->bookmark_count >
           CRAZYPOD_BOOK_BOOKMARKS_MAX)
            return false;
        for(j = 0; j < entry->bookmark_count; ++j) {
            uint32_t offset = entry->bookmarks[j];
            uint32_t position = kept;
            uint32_t k;

            if(offset == CRAZYPOD_BOOKMARK_NONE)
                continue;
            for(k = 0; k < kept; ++k) {
                if(sorted[k] == offset) {
                    position = UINT32_MAX;
                    break;
                }
                if(sorted[k] > offset) {
                    position = k;
                    break;
                }
            }
            if(position == UINT32_MAX)
                continue;
            for(k = kept; k > position; --k)
                sorted[k] = sorted[k - 1];
            sorted[position] = offset;
            ++kept;
        }
        memset(entry->bookmarks, 0,
               sizeof(entry->bookmarks));
        memcpy(entry->bookmarks, sorted,
               kept * sizeof(sorted[0]));
        entry->bookmark_count = kept;
        entry->bookmark = kept > 0 ? sorted[0]
                                   : CRAZYPOD_BOOKMARK_NONE;
    }
    return true;
}

static bool load_state_file(
    const char *path, struct books_state_disk *loaded,
    bool *legacy)
{
    uint32_t header[5];
    int fd = open(path, O_RDONLY);
    bool valid;

    *legacy = false;
    if(fd < 0)
        return false;
    if(!read_exact(fd, header, sizeof(header)) ||
       !state_header_valid(header) ||
       lseek(fd, 0, SEEK_SET) < 0) {
        close(fd);
        return false;
    }
    if(header[1] == BOOKS_VERSION) {
        valid = read_exact(fd, loaded, sizeof(*loaded)) &&
            loaded->magic == BOOKS_MAGIC &&
            loaded->version == BOOKS_VERSION &&
            loaded->size == sizeof(*loaded) &&
            loaded->count <= BOOKS_MAX &&
            loaded->checksum == state_checksum(loaded) &&
            sanitize_state_bookmarks(loaded);
    }
    else {
        static struct books_state_disk_legacy old;
        uint32_t i;

        valid = read_exact(fd, &old, sizeof(old)) &&
            old.magic == BOOKS_MAGIC &&
            old.version == header[1] &&
            old.size == sizeof(old) &&
            old.count <= BOOKS_MAX &&
            old.checksum == state_checksum_bytes(
                &old, sizeof(old),
                offsetof(struct books_state_disk_legacy,
                         checksum));
        if(valid) {
            /* Migrate: the one legacy bookmark
             * becomes the first (only) entry of the
             * list. Version 1 also wrote 0 for
             * "none"; version 2 already used
             * CRAZYPOD_BOOKMARK_NONE, so a version 2
             * bookmark at offset 0 survives. */
            memset(loaded, 0, sizeof(*loaded));
            loaded->magic = BOOKS_MAGIC;
            loaded->version = BOOKS_VERSION;
            loaded->size = sizeof(*loaded);
            loaded->count = old.count;
            loaded->next_sequence = old.next_sequence;
            loaded->font_size = old.font_size;
            loaded->theme = old.theme;
            for(i = 0; i < old.count; ++i) {
                struct book_progress_disk *entry =
                    &loaded->entries[i];
                uint32_t bookmark =
                    old.entries[i].bookmark;

                entry->path_hash =
                    old.entries[i].path_hash;
                entry->progress = old.entries[i].progress;
                entry->favorite = old.entries[i].favorite;
                entry->recent_sequence =
                    old.entries[i].recent_sequence;
                if(old.version ==
                       BOOKS_VERSION_LEGACY_V1 &&
                   bookmark == 0)
                    bookmark = CRAZYPOD_BOOKMARK_NONE;
                entry->bookmark = bookmark;
                if(bookmark != CRAZYPOD_BOOKMARK_NONE) {
                    entry->bookmark_count = 1;
                    entry->bookmarks[0] = bookmark;
                }
            }
            *legacy = true;
        }
    }
    close(fd);
    return valid;
}

/* Backup/temp candidates only win when strictly newer
 * than the record already loaded, and next_sequence
 * sits in the first 20 bytes: peek at the header and
 * read the full record (plus its checksum pass) only
 * for a candidate that can actually win. The normal
 * boot -- valid main, older backup, no temp -- used
 * to read and checksum all three. A candidate whose
 * header is torn or not newer cannot be the newest
 * valid record, exactly as the full read concluded
 * before. Either layout may win: a crash during the
 * first version 3 save can leave a legacy main with
 * a newer version 3 temp, or the reverse after a
 * downgrade, and next_sequence still orders them. */
static bool load_state_candidate(
    const char *path, const struct books_state_disk *loaded,
    bool have_state, struct books_state_disk *candidate,
    bool *legacy)
{
    uint32_t header[5];
    int fd;

    *legacy = false;
    if(!have_state)
        return load_state_file(path, candidate, legacy);
    fd = open(path, O_RDONLY);
    if(fd < 0)
        return false;
    if(!read_exact(fd, header, sizeof(header)) ||
       !state_header_valid(header) ||
       (int32_t)(header[4] - loaded->next_sequence) <= 0) {
        close(fd);
        return false;
    }
    close(fd);
    return load_state_file(path, candidate, legacy) &&
        (int32_t)(candidate->next_sequence -
                  loaded->next_sequence) > 0;
}

void crazypod_books_init(void)
{
    static struct books_state_disk loaded;
    static struct books_state_disk candidate;
    bool migrate_legacy = false;
    bool candidate_legacy = false;
    bool repair_state = false;
    bool have_state = false;

    close_page_fd();
    progress_dirty = false;
    progress_unsynced = false;
    catalog_dirty = false;
    scan_snapshot_count = 0;
    mkdir(BOOKS_DIRECTORY);
    reset_book_catalog();
    books_scan_loaded = false;
    books_scan_dirty = true;
    memset(&persisted, 0, sizeof(persisted));
    persisted.magic = BOOKS_MAGIC;
    persisted.version = BOOKS_VERSION;
    persisted.size = sizeof(persisted);
    persisted.next_sequence = 1;
    persisted.font_size = 1;
    /* Newest valid record wins: a crash between writing the
     * temp file and renaming it leaves the latest progress
     * in the temp file, and a torn main file falls back to
     * the backup instead of losing every record. */
    if(load_state_file(BOOKS_STATE_PATH, &loaded,
                       &migrate_legacy))
        have_state = true;
    if(load_state_candidate(BOOKS_STATE_BACKUP, &loaded,
                            have_state, &candidate,
                            &candidate_legacy)) {
        loaded = candidate;
        have_state = true;
        repair_state = true;
        migrate_legacy = candidate_legacy;
    }
    if(load_state_candidate(BOOKS_STATE_TEMP, &loaded,
                            have_state, &candidate,
                            &candidate_legacy)) {
        loaded = candidate;
        have_state = true;
        repair_state = true;
        migrate_legacy = candidate_legacy;
    }
    if(have_state) {
        /* A legacy winner was already converted to
         * the version 3 layout by the loader; the
         * save below persists the migration through
         * the usual rotation, so the legacy record
         * remains as the backup until it lands. */
        persisted = loaded;
        if(persisted.next_sequence == 0)
            persisted.next_sequence = 1;
    }
    if(migrate_legacy || repair_state)
        (void)state_save();
    books_catalog_load_pending = true;
}

bool crazypod_books_ensure_catalog(void)
{
    if(!books_catalog_load_pending)
        return books_scan_loaded && !books_scan_dirty;
    books_catalog_load_pending = false;
    if(books_catalog_load()) {
        books_scan_loaded = true;
        books_scan_dirty = false;
        return true;
    }
    return false;
}

void crazypod_books_scan(void)
{
    int i;

    close_page_fd();
    /* Learned chapter weights are keyed by path, not by
     * the library indexes rebuilt below, so they stay
     * valid (and the library percent stays put) across
     * the rescan. */
    scan_snapshot_count = 0;
    for(i = 0; i < book_count && i < BOOKS_MAX; ++i) {
        if(books[i].format != CRAZYPOD_BOOK_EPUB ||
           (books[i].content_size == 0 &&
            !books[i].details_loaded))
            continue;
        scan_snapshot_hash[scan_snapshot_count] =
            path_hash(books[i].path);
        scan_snapshot_size[scan_snapshot_count] = books[i].size;
        scan_snapshot_mtime[scan_snapshot_count] =
            books[i].mtime;
        scan_snapshot_content[scan_snapshot_count] =
            books[i].content_size;
        scan_snapshot_details[scan_snapshot_count] =
            books[i].details_loaded;
        snprintf(scan_snapshot_title[scan_snapshot_count],
                 sizeof(scan_snapshot_title[0]),
                 "%s", books[i].title);
        snprintf(scan_snapshot_author[scan_snapshot_count],
                 sizeof(scan_snapshot_author[0]),
                 "%s", books[i].author);
        ++scan_snapshot_count;
    }
    reset_book_catalog();
    scan_directory(BOOKS_DIRECTORY, 0);
    scan_snapshot_count = 0;
    books_catalog_load_pending = false;
    books_scan_loaded = true;
    books_scan_dirty = false;
    (void)books_catalog_save();
}

bool crazypod_books_scan_needed(void)
{
    return !books_scan_loaded || books_scan_dirty;
}

void crazypod_books_invalidate_scan(void)
{
    /* USB is about to change the disk under us: persist any
     * debounced reading progress and drop cached handles
     * and in-memory EPUB state before it does. The
     * catalog is deleted below, so do not flush it. */
    catalog_dirty = false;
    (void)crazypod_books_flush_progress();
    close_page_fd();
    reset_chapter_weights(-1);
    crazypod_epub_forget_cached_state();
    books_state_directory_ready = false;
    books_catalog_load_pending = false;
    books_scan_dirty = true;
    remove(BOOKS_CATALOG_TEMP);
    remove(BOOKS_CATALOG_PATH);
}

int crazypod_books_count(void)
{
    return book_count;
}

const struct crazypod_book *crazypod_book_get(int index)
{
    return index >= 0 && index < book_count ? &books[index] : NULL;
}

/* Same order the old per-position rank scan produced:
 * distinct sequences descending, lowest catalog index
 * winning a tie (a book sharing another's sequence
 * stays out, exactly as the ceiling scan left it). */
static void recent_order_rebuild(void)
{
    uint32_t ceiling = UINT32_MAX;

    recent_order_count = 0;
    recent_order_dirty = false;
    while(recent_order_count < book_count &&
          recent_order_count < BOOKS_MAX) {
        uint32_t best = 0;
        int result = -1;
        int i;

        for(i = 0; i < book_count; ++i) {
            if(recent_sequences[i] < ceiling &&
               recent_sequences[i] > best) {
                best = recent_sequences[i];
                result = i;
            }
        }
        if(result < 0)
            break;
        recent_order[recent_order_count++] = result;
        ceiling = best;
    }
}

int crazypod_books_recent_index(void)
{
    if(recent_order_dirty)
        recent_order_rebuild();
    return recent_order_count > 0 ? recent_order[0] : -1;
}

bool crazypod_books_has_continue(void)
{
    const struct crazypod_book *book =
        crazypod_book_get(crazypod_books_recent_index());

    return book != NULL && book->progress > 0;
}

int crazypod_books_recent_count(void)
{
    int count = 0;
    int i;
    for(i = 0; i < book_count; ++i) {
        if(recent_sequences[i] > 0)
            ++count;
    }
    return count;
}

int crazypod_books_recent_at(int position)
{
    if(position < 0)
        return -1;
    if(recent_order_dirty)
        recent_order_rebuild();
    return position < recent_order_count
        ? recent_order[position] : -1;
}

int crazypod_books_favorite_count(void)
{
    int count = 0;
    int i;
    for(i = 0; i < book_count; ++i) {
        if(books[i].favorite)
            ++count;
    }
    return count;
}

int crazypod_books_favorite_at(int position)
{
    int visible = 0;
    int i;
    for(i = 0; i < book_count; ++i) {
        if(books[i].favorite && visible++ == position)
            return i;
    }
    return -1;
}

static struct book_progress_disk *progress_entry(int index)
{
    uint32_t hash;
    uint32_t i;

    if(index < 0 || index >= book_count)
        return NULL;
    hash = path_hash(books[index].path);
    for(i = 0; i < persisted.count; ++i) {
        if(persisted.entries[i].path_hash == hash)
            return &persisted.entries[i];
    }
    if(persisted.count >= BOOKS_MAX) {
        /* The table is full of records for books that
         * left the catalog (deleted over USB, or past
         * the catalog cap): evict the stalest such
         * record instead of never saving this book's
         * progress, bookmark or favorite again. A
         * record for a book still in the catalog is
         * never evicted; with at most BOOKS_MAX books
         * catalogued and this one among them, a stale
         * record always exists. */
        int victim = -1;
        uint32_t victim_sequence = UINT32_MAX;
        int book_index;

        for(i = 0; i < persisted.count; ++i) {
            bool catalogued = false;

            for(book_index = 0; book_index < book_count;
                ++book_index) {
                if(path_hash(books[book_index].path) ==
                   persisted.entries[i].path_hash) {
                    catalogued = true;
                    break;
                }
            }
            if(!catalogued &&
               persisted.entries[i].recent_sequence <
                   victim_sequence) {
                victim = (int)i;
                victim_sequence =
                    persisted.entries[i].recent_sequence;
            }
        }
        if(victim < 0)
            return NULL;
        i = (uint32_t)victim;
        memset(&persisted.entries[i], 0,
               sizeof(persisted.entries[i]));
        persisted.entries[i].path_hash = hash;
        persisted.entries[i].bookmark =
            CRAZYPOD_BOOKMARK_NONE;
        return &persisted.entries[i];
    }
    i = persisted.count++;
    memset(&persisted.entries[i], 0, sizeof(persisted.entries[i]));
    persisted.entries[i].path_hash = hash;
    persisted.entries[i].bookmark = CRAZYPOD_BOOKMARK_NONE;
    return &persisted.entries[i];
}

bool crazypod_book_read_page_ex(
    int index, uint32_t offset, char *text, size_t size,
    uint32_t *next_offset,
    struct crazypod_book_page_image *image)
{
    struct crazypod_book *book =
        index >= 0 && index < book_count ? &books[index] : NULL;
    const char *source_path;
    static char epub_path[MAX_PATH];
    const unsigned char *utf8 = page_input;
    size_t utf8_count;
    size_t source_count;
    size_t consumed;
    bool source_is_gbk = false;
    uint32_t epub_local_offset = 0;
    uint32_t epub_chapter_base = 0;
    uint32_t epub_chapter_size = 0;
    int epub_chapter = -1;
    ssize_t count;
    int font_size;
    int max_lines;
    int max_line_units;
    int fd;
    bool chapter_learned = false;
    struct paginate_images page_images;
    const struct paginate_images *images = NULL;
    uint32_t file_offset;
    bool paginated = false;

    if(text == NULL || size == 0 || book == NULL)
        return false;
    /* Whole lines that fit in CRAZYPOD_READER_TEXT_HEIGHT
     * above the visible toolbar: small 194/17, default
     * 170/17, large 170/20 (label height / font line
     * height). Lines beyond this go to the next page. */
    font_size = crazypod_books_font_size();
    max_lines = font_size == 0 ? 11 :
                font_size == 2 ? 8 : 10;
    /* Line capacity in 1/16 px of 14 px-font advance:
     * small renders in a 343 px unscaled label, default
     * in 300 px, large uses the 16 px font so the same
     * table advances scale by 16/14. A few px of margin
     * cover kerning differences. */
    max_line_units = font_size == 0 ? 339 * 16 :
                     font_size == 2 ? 259 * 16 :
                     296 * 16;
    source_path = book->path;
    if(book->format == CRAZYPOD_BOOK_EPUB) {
        /*
         * Virtual offsets: chapter * stride + local offset.
         * Ensure that chapter's text exists (priority
         * extraction when flipping into unprepared
         * content), then read inside its cache file.
         */
        int chapter;
        uint32_t chapter_size = 0;

        if(active_epub_index != index ||
           book->content_size == 0) {
            if(!crazypod_epub_prepare(
                   book->path, book->size, book->mtime,
                   epub_path, sizeof(epub_path),
                   &book->content_size))
                return false;
            active_epub_index = index;
            catalog_dirty = true;
        }
        if(offset >= book->content_size)
            offset = 0;
        chapter = (int)(offset /
            CRAZYPOD_EPUB_CHAPTER_STRIDE);
        /* Advance past chapters that cannot be read
         * (missing/corrupt package entry, empty text)
         * and past the end of a chapter, instead of
         * stranding the reader on a page that can
         * never load with the rest of the book behind
         * it. The skipped chapter is retried on the
         * next visit; nothing is cached as empty. */
        for(;;) {
            if(chapter >= crazypod_epub_chapter_count())
                return false;
            if(!crazypod_epub_ensure_chapter(
                   chapter, epub_path, sizeof(epub_path),
                   &chapter_size) ||
               offset % CRAZYPOD_EPUB_CHAPTER_STRIDE >=
                   chapter_size) {
                ++chapter;
                offset = (uint32_t)chapter *
                    CRAZYPOD_EPUB_CHAPTER_STRIDE;
                continue;
            }
            break;
        }
        /* The ensured chapter's real text size weights
         * the progress percent; chapters not read yet
         * are approximated from the known ones. */
        epub_chapter = chapter;
        chapter_learned =
            learned_index == index &&
            learned_chapter == chapter &&
            learned_chapter_size == chapter_size &&
            learned_content_size == book->content_size;
        if(!chapter_learned)
            learn_chapter_weight(index, chapter,
                                 chapter_size);
        crazypod_epub_background_anchor(offset);
        source_path = epub_path;
        /* Read at the local offset; next_offset is
         * translated back below. */
        epub_local_offset = offset %
            CRAZYPOD_EPUB_CHAPTER_STRIDE;
        epub_chapter_base = (uint32_t)chapter *
            CRAZYPOD_EPUB_CHAPTER_STRIDE;
        epub_chapter_size = chapter_size;
    }
    else if(offset >= book->content_size)
        offset = 0;
    if(page_fd >= 0 && page_fd_index == index &&
       strcmp(page_fd_path, source_path) == 0) {
        fd = page_fd;
    }
    else {
        close_page_fd();
        fd = open(source_path, O_RDONLY);
        if(fd < 0)
            return false;
        page_fd = fd;
        page_fd_index = index;
        snprintf(page_fd_path, sizeof(page_fd_path),
                 "%s", source_path);
    }
    if(book->format != CRAZYPOD_BOOK_EPUB) {
        if(book_text_encodings[index] == BOOK_TEXT_ENCODING_UNKNOWN) {
            book_text_encodings[index] =
                detect_text_encoding(fd, &book_utf8_bom[index]);
            if(book_text_encodings[index] == BOOK_TEXT_ENCODING_GBK &&
               offset > 0)
                offset = align_gbk_offset(fd, offset);
        }
        source_is_gbk =
            book_text_encodings[index] == BOOK_TEXT_ENCODING_GBK;
        if(!source_is_gbk && book_utf8_bom[index] && offset < 3)
            offset = 3;
    }
    if(book->format == CRAZYPOD_BOOK_EPUB &&
       epub_chapter >= 0) {
        memset(&page_images, 0, sizeof(page_images));
        page_images.count = crazypod_epub_chapter_images(
            epub_chapter, &page_images.images);
        /* Visible illustrations weigh into the progress
         * percent as page blocks; hidden ones reserve
         * no space and weigh nothing. Learned once per
         * chapter visit, not once per page. */
        if(!chapter_learned) {
            learn_chapter_images(
                index, epub_chapter, page_images.images,
                page_images.count);
            learned_index = index;
            learned_chapter = epub_chapter;
            learned_chapter_size = epub_chapter_size;
            learned_content_size = book->content_size;
        }
        page_images.chapter = epub_chapter;
        page_images.page_offset = epub_local_offset;
        page_images.chapter_base = epub_chapter_base;
        page_images.block_lines =
            crazypod_reader_image_block_lines(font_size);
        page_images.result = image;
        if(page_images.count > 0)
            images = &page_images;
        else if(image != NULL)
            memset(image, 0, sizeof(*image));
    }
    else if(image != NULL)
        memset(image, 0, sizeof(*image));
    file_offset = book->format == CRAZYPOD_BOOK_EPUB
        ? epub_local_offset : offset;
    if(!source_is_gbk &&
       page_window_index == index &&
       strcmp(page_window_path, source_path) == 0 &&
       file_offset >= page_window_start &&
       file_offset - page_window_start <
           page_window_length) {
        /* Window hit: paginate the cached slice with no
         * seek or disk read. The slice is capped at the
         * old per-page read size so boundaries match a
         * fresh read byte for byte; only a short tail
         * whose pagination depended on the window end
         * falls through to a refill below. */
        size_t delta = (size_t)(file_offset -
                                page_window_start);
        size_t available = page_window_length - delta;
        size_t slice = available < BOOK_PAGE_INPUT_SIZE
            ? available : BOOK_PAGE_INPUT_SIZE;
        bool limited = false;

        consumed = paginate_text(
            page_window + delta, slice,
            page_window + delta, slice, false,
            book->format == CRAZYPOD_BOOK_MARKDOWN, text,
            size, max_lines, max_line_units,
            available < BOOK_PAGE_INPUT_SIZE &&
                page_window_eof,
            images, &limited);
        paginated =
            !(available < BOOK_PAGE_INPUT_SIZE &&
              !page_window_eof && limited);
    }
    if(!paginated) {
        if(lseek(fd, (off_t)file_offset, SEEK_SET) < 0) {
            close_page_fd();
            return false;
        }
        if(source_is_gbk) {
            unsigned char *end;

            count = read(fd, page_input,
                         sizeof(page_input));
            if(count < 0)
                close_page_fd();
            if(count <= 0)
                return false;
            source_count = complete_gbk_bytes(
                page_input, (size_t)count,
                count < (ssize_t)sizeof(page_input));
            if(source_count == 0)
                return false;
            sanitize_gbk_bytes(page_input, source_count);
            end = iso_decode_ex(
                page_input, page_utf8, GB_2312,
                (int)source_count,
                (int)(sizeof(page_utf8) - 1));
            utf8 = page_utf8;
            utf8_count = (size_t)(end - page_utf8);
            consumed = paginate_text(
                utf8, utf8_count, page_input, source_count,
                true, false, text, size, max_lines,
                max_line_units,
                count < (ssize_t)sizeof(page_input),
                images, NULL);
        }
        else {
            size_t slice;

            count = read(fd, page_window,
                         sizeof(page_window));
            if(count < 0)
                close_page_fd();
            if(count <= 0)
                return false;
            page_window_index = index;
            snprintf(page_window_path,
                     sizeof(page_window_path), "%s",
                     source_path);
            page_window_start = file_offset;
            page_window_length = (size_t)count;
            page_window_eof =
                count < (ssize_t)sizeof(page_window);
            slice = page_window_length <
                    BOOK_PAGE_INPUT_SIZE
                ? page_window_length
                : BOOK_PAGE_INPUT_SIZE;
            consumed = paginate_text(
                page_window, slice, page_window, slice,
                false,
                book->format == CRAZYPOD_BOOK_MARKDOWN,
                text, size, max_lines, max_line_units,
                count < (ssize_t)BOOK_PAGE_INPUT_SIZE,
                images, NULL);
        }
    }
    if(next_offset != NULL) {
        if(book->format == CRAZYPOD_BOOK_EPUB) {
            uint32_t local_next = epub_local_offset +
                (uint32_t)consumed;

            *next_offset = local_next >= epub_chapter_size
                ? epub_chapter_base +
                      CRAZYPOD_EPUB_CHAPTER_STRIDE
                : epub_chapter_base + local_next;
        }
        else
            *next_offset = offset + (uint32_t)consumed;
    }
    return true;
}

bool crazypod_book_read_page(int index, uint32_t offset,
                             char *text, size_t size,
                             uint32_t *next_offset)
{
    return crazypod_book_read_page_ex(
        index, offset, text, size, next_offset, NULL);
}

bool crazypod_book_previous_pages(int index, uint32_t offset,
                                  uint32_t *starts,
                                  int capacity, int *count)
{
    struct crazypod_book *book =
        index >= 0 && index < book_count ? &books[index] : NULL;
    static char probe_text[2048];
    uint32_t base = 0;
    uint32_t current;
    int found = 0;
    int guard;
    bool caching;

    if(count != NULL)
        *count = 0;
    if(book == NULL || starts == NULL || capacity <= 0 ||
       offset == 0)
        return false;
    if(book->format == CRAZYPOD_BOOK_EPUB) {
        /* Paginate from this chapter's start; at a chapter
         * boundary the previous pages are the tail of the
         * chapter before it. */
        base = offset / CRAZYPOD_EPUB_CHAPTER_STRIDE *
            CRAZYPOD_EPUB_CHAPTER_STRIDE;
        if(base == offset)
            base -= CRAZYPOD_EPUB_CHAPTER_STRIDE;
    }
    /* Reuse the starts an earlier rebuild paginated:
     * answering from the table, or extending it from
     * its last start, instead of re-paginating the
     * whole chapter on every history rebuild. */
    caching =
        previous_starts_index == index &&
        previous_starts_hash == path_hash(book->path) &&
        previous_starts_content_size ==
            book->content_size &&
        previous_starts_base == base &&
        previous_starts_font == crazypod_books_font_size() &&
        previous_starts_count > 0;
    if(!caching) {
        previous_starts_count = 0;
        previous_starts_index = index;
        previous_starts_hash = path_hash(book->path);
        previous_starts_content_size = book->content_size;
        previous_starts_base = base;
        previous_starts_font = crazypod_books_font_size();
        previous_starts_covered = base;
        caching = true;
    }
    if(offset <= previous_starts_covered) {
        int total = 0;
        int first;

        while(total < previous_starts_count &&
              previous_starts[total] < offset)
            ++total;
        found = total < capacity ? total : capacity;
        first = total - found;
        memcpy(starts, previous_starts + first,
               (size_t)found * sizeof(*starts));
        if(count != NULL)
            *count = found;
        return found > 0;
    }
    current = previous_starts_count > 0
        ? previous_starts[previous_starts_count - 1]
        : base;
    /* Seed the tail with the cached starts before the
     * resume point, so a short extension still returns
     * a full history window. */
    if(previous_starts_count > 1) {
        int total = previous_starts_count - 1;

        found = total < capacity ? total : capacity;
        memcpy(starts,
               previous_starts + (total - found),
               (size_t)found * sizeof(*starts));
    }
    /* The guard only stops a pathological book whose
     * pagination fails to advance; real chapters and
     * books paginate far fewer pages than this. */
    for(guard = 0; current < offset && guard < 200000;
        ++guard) {
        uint32_t next = current;
        bool known = caching &&
            previous_starts_count > 0 &&
            previous_starts[previous_starts_count - 1] ==
                current;

        if(found < capacity)
            starts[found++] = current;
        else {
            memmove(starts, starts + 1,
                    (size_t)(capacity - 1) * sizeof(*starts));
            starts[capacity - 1] = current;
        }
        if(caching && !known) {
            if(previous_starts_count <
               PREVIOUS_STARTS_CAPACITY) {
                previous_starts[previous_starts_count++] =
                    current;
            }
            else {
                /* Chapter longer than the table: drop it
                 * and finish this rebuild uncached, as
                 * before. The next rebuild starts over. */
                previous_starts_count = 0;
                previous_starts_index = -1;
                previous_starts_covered = base;
                caching = false;
            }
        }
        if(!crazypod_book_read_page(index, current,
                                    probe_text,
                                    sizeof(probe_text),
                                    &next) ||
           next <= current) {
            if(caching)
                previous_starts_covered = current;
            break;
        }
        if(previous_starts_index != index) {
            /* The probe switched source files (missing
             * chapter skip) and dropped the table; do
             * not resurrect it with mixed starts. */
            caching = false;
        }
        else if(caching && next > previous_starts_covered)
            previous_starts_covered = next;
        current = next;
    }
    if(count != NULL)
        *count = found;
    return found > 0;
}

bool crazypod_book_set_progress(int index, uint32_t offset)
{
    struct book_progress_disk *entry = progress_entry(index);
    if(entry == NULL)
        return false;
    if(books[index].content_size > 0 &&
       offset >= books[index].content_size)
        offset = books[index].content_size - 1;
    books[index].progress = offset;
    recent_sequences[index] = persisted.next_sequence++;
    recent_order_dirty = true;
    entry->progress = offset;
    entry->recent_sequence = recent_sequences[index];
    /*
     * Debounced: a page turn used to rewrite and fsync the
     * whole state file on the mechanical disk. The caller
     * flushes on leaving the reader / screen-off / the
     * periodic checkpoint; a crash loses only the last
     * few seconds of progress.
     */
    progress_dirty = true;
    return true;
}

int crazypod_book_progress_percent(int index,
                                   uint32_t offset)
{
    const struct crazypod_book *book =
        crazypod_book_get(index);
    uint32_t total;

    if(book == NULL || offset == CRAZYPOD_BOOKMARK_NONE)
        return 0;
    if(book->format == CRAZYPOD_BOOK_EPUB) {
        /* content_size is chapters * stride; weighting
         * by extracted chapter sizes (plus illustration
         * blocks) is what makes the percent move inside
         * a chapter instead of only jumping at chapter
         * boundaries. The retained per-book table makes
         * this the same value in the reader, library,
         * Continue and bookmark; a book not
         * read recently uses the source-size estimate
         * until reopened. */
        struct book_weight_slot *slot;
        uint32_t images_before = UINT32_MAX;
        int chapter = (int)(offset /
            CRAZYPOD_EPUB_CHAPTER_STRIDE);

        if(book->content_size == 0)
            return 0;
        slot = book_weight_slot_for(book, false);
        if(chapter == progress_image_chapter &&
           progress_image_hash == path_hash(book->path) &&
           progress_image_content_size ==
               book->content_size) {
            uint32_t local = offset %
                CRAZYPOD_EPUB_CHAPTER_STRIDE;
            int i;

            images_before = 0;
            for(i = 0; i < progress_image_count; ++i)
                if(progress_image_offsets[i] < local)
                    ++images_before;
        }
        return crazypod_book_progress_percent_value(
            crazypod_book_progress_permille(
                offset, book->content_size, book->size,
                slot != NULL ? slot->sizes : NULL,
                slot != NULL ? slot->images : NULL,
                BOOK_CHAPTER_WEIGHT_MAX, images_before),
            offset > 0);
    }
    total = book->content_size > 0
        ? book->content_size : book->size;
    if(total == 0)
        return 0;
    if(offset >= total)
        return 100;
    return crazypod_book_progress_percent_value(
        (unsigned)((uint64_t)offset * 1000u / total),
        offset > 0);
}

bool crazypod_book_has_bookmark(int index, uint32_t offset)
{
    const struct crazypod_book *book =
        crazypod_book_get(index);
    int i;

    if(book == NULL || offset == CRAZYPOD_BOOKMARK_NONE)
        return false;
    for(i = 0; i < book->bookmark_count; ++i) {
        if(book->bookmarks[i] == offset)
            return true;
    }
    return false;
}

enum crazypod_bookmark_toggle_result
crazypod_book_toggle_bookmark_ex(int index, uint32_t offset)
{
    struct book_progress_disk *entry = progress_entry(index);
    struct crazypod_book *book;
    uint32_t previous_bookmarks[
        CRAZYPOD_BOOK_BOOKMARKS_MAX];
    uint8_t previous_count;
    uint32_t previous_entry_bookmarks[
        CRAZYPOD_BOOK_BOOKMARKS_MAX];
    uint32_t previous_entry_count;
    uint32_t previous_entry_bookmark;
    enum crazypod_bookmark_toggle_result result;
    int position;
    int i;

    if(entry == NULL || offset == CRAZYPOD_BOOKMARK_NONE)
        return CRAZYPOD_BOOKMARK_TOGGLE_FAILED;
    book = &books[index];
    memcpy(previous_bookmarks, book->bookmarks,
           sizeof(previous_bookmarks));
    previous_count = book->bookmark_count;
    memcpy(previous_entry_bookmarks, entry->bookmarks,
           sizeof(previous_entry_bookmarks));
    previous_entry_count = entry->bookmark_count;
    previous_entry_bookmark = entry->bookmark;
    position = book->bookmark_count;
    for(i = 0; i < book->bookmark_count; ++i) {
        if(book->bookmarks[i] == offset) {
            position = i;
            break;
        }
        if(book->bookmarks[i] > offset) {
            position = i;
            break;
        }
    }
    if(position < book->bookmark_count &&
       book->bookmarks[position] == offset) {
        for(i = position; i + 1 < book->bookmark_count; ++i)
            book->bookmarks[i] = book->bookmarks[i + 1];
        --book->bookmark_count;
        book->bookmarks[book->bookmark_count] =
            CRAZYPOD_BOOKMARK_NONE;
        result = CRAZYPOD_BOOKMARK_TOGGLE_REMOVED;
    }
    else {
        if(book->bookmark_count >=
           CRAZYPOD_BOOK_BOOKMARKS_MAX)
            return CRAZYPOD_BOOKMARK_TOGGLE_FULL;
        for(i = book->bookmark_count; i > position; --i)
            book->bookmarks[i] = book->bookmarks[i - 1];
        book->bookmarks[position] = offset;
        ++book->bookmark_count;
        result = CRAZYPOD_BOOKMARK_TOGGLE_ADDED;
    }
    book->bookmark = book->bookmark_count > 0
        ? book->bookmarks[0] : CRAZYPOD_BOOKMARK_NONE;
    /* The persisted list is the catalog list: any
     * saved bookmark the catalog load dropped as
     * out of range for the file now at this path
     * is pruned here instead of riding along. */
    memset(entry->bookmarks, 0, sizeof(entry->bookmarks));
    memcpy(entry->bookmarks, book->bookmarks,
           book->bookmark_count * sizeof(book->bookmarks[0]));
    entry->bookmark_count = book->bookmark_count;
    entry->bookmark = book->bookmark;
    if(state_save())
        return result;
    /* The caller reports failure; do not let the
     * change ride along on the next successful save. */
    memcpy(book->bookmarks, previous_bookmarks,
           sizeof(previous_bookmarks));
    book->bookmark_count = previous_count;
    book->bookmark = previous_count > 0
        ? previous_bookmarks[0] : CRAZYPOD_BOOKMARK_NONE;
    memcpy(entry->bookmarks, previous_entry_bookmarks,
           sizeof(previous_entry_bookmarks));
    entry->bookmark_count = previous_entry_count;
    entry->bookmark = previous_entry_bookmark;
    return CRAZYPOD_BOOKMARK_TOGGLE_FAILED;
}

bool crazypod_book_toggle_bookmark(int index, uint32_t offset)
{
    enum crazypod_bookmark_toggle_result result =
        crazypod_book_toggle_bookmark_ex(index, offset);

    return result == CRAZYPOD_BOOKMARK_TOGGLE_ADDED ||
           result == CRAZYPOD_BOOKMARK_TOGGLE_REMOVED;
}

bool crazypod_book_toggle_favorite(int index)
{
    struct book_progress_disk *entry = progress_entry(index);
    bool previous;

    if(entry == NULL)
        return false;
    previous = books[index].favorite;
    books[index].favorite = !books[index].favorite;
    entry->favorite = books[index].favorite ? 1 : 0;
    if(state_save())
        return true;
    books[index].favorite = previous;
    entry->favorite = previous ? 1 : 0;
    return false;
}

static bool prepare_epub_book(int index)
{
    struct crazypod_book *book =
        index >= 0 && index < book_count ? &books[index] : NULL;
    char text_path[MAX_PATH];
    char title[96];
    uint32_t previous_content_size;

    if(book == NULL || book->format != CRAZYPOD_BOOK_EPUB)
        return false;
    if(active_epub_index == index && book->content_size > 0 &&
       book->details_loaded)
        return true;
    if(book->prepare_failed)
        return false;
    previous_content_size = book->content_size;
    if(!crazypod_epub_prepare(
           book->path, book->size, book->mtime,
           text_path, sizeof(text_path), &book->content_size)) {
        /* Chapter count/title rendering reaches here
         * per frame; without this flag a damaged book
         * re-extracted its container, OPF and
         * navigation on every render. */
        book->prepare_failed = true;
        return false;
    }
    active_epub_index = index;
    /* Retain (or start) this book's weight table under
     * its final content size, so the library percent
     * after closing matches the reader percent. */
    (void)book_weight_slot_for(book, true);
    title[0] = '\0';
    crazypod_epub_book_info(
        title, sizeof(title),
        book->author, sizeof(book->author));
    if(title[0] != '\0')
        snprintf(book->title, sizeof(book->title), "%s", title);
    book->details_loaded = true;
    if(book->content_size != previous_content_size ||
       previous_content_size == 0)
        catalog_dirty = true;
    return true;
}

bool crazypod_book_probe(int index)
{
    struct crazypod_book *book =
        index >= 0 && index < book_count ? &books[index] : NULL;
    char title[96];

    if(book == NULL)
        return false;
    if(book->details_loaded)
        return true;
    if(book->probe_failed)
        return false;
    if(book->format != CRAZYPOD_BOOK_EPUB) {
        book->details_loaded = true;
        return true;
    }
    title[0] = '\0';
    if(!crazypod_epub_probe(
           book->path, book->size, book->mtime,
           title, sizeof(title),
           book->author, sizeof(book->author))) {
        /*
         * Probing runs from list rendering; a damaged book
         * must not re-parse its package on every frame.
         * A rescan (new book objects) retries it.
         */
        book->probe_failed = true;
        return false;
    }
    if(title[0] != '\0')
        snprintf(book->title, sizeof(book->title), "%s", title);
    book->details_loaded = true;
    /* Persist so the next cold boot renders this row
     * without probing again, but debounced: rewriting
     * the whole catalog after every probe put a full
     * file write back into library scrolling. */
    catalog_dirty = true;
    return true;
}

bool crazypod_book_is_prepared(int index)
{
    const struct crazypod_book *book = crazypod_book_get(index);

    return book != NULL &&
        (book->format != CRAZYPOD_BOOK_EPUB ||
         (active_epub_index == index &&
          book->content_size > 0 && book->details_loaded));
}

bool crazypod_book_prepare(int index)
{
    return crazypod_book_prepare_with_progress(index, NULL, NULL);
}

struct book_prepare_progress_bridge {
    crazypod_book_progress_callback callback;
    void *context;
};

static void book_prepare_epub_progress(
    int percent, const char *stage, void *context)
{
    struct book_prepare_progress_bridge *bridge = context;

    if(bridge == NULL || bridge->callback == NULL)
        return;
    if(percent < 0)
        percent = 0;
    if(percent > 100)
        percent = 100;
    bridge->callback(percent * 92 / 100, stage, bridge->context);
}

bool crazypod_book_prepare_with_progress(
    int index, crazypod_book_progress_callback callback, void *context)
{
    struct crazypod_book *book =
        index >= 0 && index < book_count ? &books[index] : NULL;
    struct book_prepare_progress_bridge bridge = {
        .callback = callback,
        .context = context,
    };
    bool result;

    if(book == NULL)
        return false;
    if(book->format != CRAZYPOD_BOOK_EPUB)
        return crazypod_book_probe(index);
    crazypod_epub_set_progress_callback(
        callback != NULL ? book_prepare_epub_progress : NULL,
        callback != NULL ? &bridge : NULL);
    result = prepare_epub_book(index);
    crazypod_epub_set_progress_callback(NULL, NULL);
    return result;
}

bool crazypod_book_offset_ready(int index, uint32_t offset)
{
    const struct crazypod_book *book = crazypod_book_get(index);

    if(book == NULL)
        return false;
    if(book->format != CRAZYPOD_BOOK_EPUB)
        return true;
    return crazypod_book_is_prepared(index) &&
        crazypod_epub_offset_ready(offset);
}

bool crazypod_book_first_pages_step(
    uint32_t offset, uint32_t *ready_bytes, bool *done)
{
    /* About three pages of text is enough to show the
     * first screen; front matter is many tiny chapters,
     * and extracting 20 KB of it synchronously took ten
     * chapters on a complete-series book. The background
     * pass extracts the rest while reading. */
    return crazypod_epub_first_pages_step(
        offset, 2048, ready_bytes, done);
}

bool crazypod_books_background_step(void)
{
    return crazypod_epub_background_step();
}

bool crazypod_books_background_pending(void)
{
    return crazypod_epub_background_pending();
}

int crazypod_book_chapter_count(int index)
{
    const struct crazypod_book *book = crazypod_book_get(index);

    if(book == NULL)
        return 0;
    if(book->format != CRAZYPOD_BOOK_EPUB)
        return 1;
    return prepare_epub_book(index)
        ? crazypod_epub_chapter_count() : 0;
}

bool crazypod_book_chapter_get(int index, int chapter,
                               char *title, size_t title_size,
                               uint32_t *offset)
{
    const struct crazypod_book *book = crazypod_book_get(index);

    if(book == NULL || chapter < 0)
        return false;
    if(book->format != CRAZYPOD_BOOK_EPUB) {
        if(chapter != 0)
            return false;
        if(title != NULL && title_size > 0)
            snprintf(title, title_size, "%s", book->title);
        if(offset != NULL)
            *offset = 0;
        return true;
    }
    return prepare_epub_book(index) &&
           crazypod_epub_chapter_get(
               chapter, title, title_size, offset);
}

bool crazypod_book_delete(int index)
{
    char path[MAX_PATH];
    uint32_t hash;
    uint32_t i;

    if(index < 0 || index >= book_count ||
       strncmp(books[index].path, BOOKS_DIRECTORY "/",
               sizeof(BOOKS_DIRECTORY)) != 0)
        return false;
    snprintf(path, sizeof(path), "%s", books[index].path);
    hash = path_hash(path);
    close_page_fd();
    if(crazypod_epub_directory_is_book(path)) {
        if(!crazypod_epub_remove_directory_book(path))
            return false;
    }
    else if(remove(path) < 0)
        return false;
    if(books[index].format == CRAZYPOD_BOOK_EPUB)
        crazypod_epub_remove_cache(path);
    for(i = 0; i < persisted.count; ++i) {
        if(persisted.entries[i].path_hash == hash) {
            uint32_t tail = persisted.count - i - 1;
            if(tail > 0)
                memmove(&persisted.entries[i],
                        &persisted.entries[i + 1],
                        tail * sizeof(persisted.entries[0]));
            --persisted.count;
            memset(&persisted.entries[persisted.count], 0,
                   sizeof(persisted.entries[0]));
            break;
        }
    }
    crazypod_books_scan();
    return state_save();
}

int crazypod_books_font_size(void)
{
    return persisted.font_size <= 2 ? (int)persisted.font_size : 1;
}

int crazypod_books_theme(void)
{
    return persisted.theme <= 3 ? (int)persisted.theme : 0;
}

bool crazypod_books_set_font_size(int value)
{
    uint32_t previous;

    if(value < 0 || value > 2)
        return false;
    previous = persisted.font_size;
    persisted.font_size = (uint32_t)value;
    if(state_save())
        return true;
    persisted.font_size = previous;
    return false;
}

bool crazypod_books_set_theme(int value)
{
    uint32_t previous;

    if(value < 0 || value > 3)
        return false;
    previous = persisted.theme;
    persisted.theme = (uint32_t)value;
    if(state_save())
        return true;
    persisted.theme = previous;
    return false;
}

#endif
