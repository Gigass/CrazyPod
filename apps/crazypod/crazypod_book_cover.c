#include "config.h"

#ifdef IPOD_6G

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bmp.h"
#include "core_alloc.h"
#include "file.h"
#include "jpeg_load.h"
#include "src/misc/cache/instance/lv_image_cache.h"

#include "crazypod_book_cover.h"
#include "crazypod_books.h"
#include "crazypod_image.h"

/* 16 slots: scrolling a library shelf revisits covers
 * well past the old 4-slot FIFO, which re-decoded the
 * JPEG on almost every pass. 16 * 72 * 101 * 2 bytes of
 * RGB565 is ~227 KiB of BSS. */
#define BOOK_COVER_SLOTS 16
#define BOOK_COVER_WIDTH 72
#define BOOK_COVER_HEIGHT 101
#define BOOK_COVER_DECODE_EXTRA (64 * 1024)

/* On-disk thumbnail: canonical 72x101 RGB565 beside the
 * persisted cover file ("<cover>.thumb"), so a cold boot
 * reads ~14.5 KiB instead of decoding the full JPEG.
 * Header-validated like the music artwork cache; a torn
 * or stale entry is rebuilt from the cover. */
#define BOOK_COVER_THUMB_MAGIC 0x43504254u
#define BOOK_COVER_THUMB_VERSION 1u

struct book_cover_thumb_header {
    uint32_t magic;
    uint32_t version;
    uint32_t key;
    uint32_t data_size;
    uint32_t checksum;
    uint16_t width;
    uint16_t height;
};

struct book_cover_slot {
    uint32_t key;
    uint32_t last_used;
    bool valid;
    bool failed;
    lv_image_dsc_t descriptor;
    fb_data pixels[BOOK_COVER_WIDTH * BOOK_COVER_HEIGHT];
};

static struct book_cover_slot cover_slots[BOOK_COVER_SLOTS];
static uint32_t cover_use_counter;

static uint32_t path_hash(const char *path)
{
    uint32_t hash = 2166136261u;

    while(*path != '\0') {
        hash ^= (unsigned char)*path++;
        hash *= 16777619u;
    }
    return hash;
}

static bool cover_read_exact(int fd, void *buffer, size_t size)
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

static bool cover_write_exact(
    int fd, const void *buffer, size_t size)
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

static uint32_t cover_checksum(const void *data, size_t size)
{
    const unsigned char *bytes = data;
    uint32_t hash = 2166136261u;
    size_t i;

    for(i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 16777619u;
    }
    return hash;
}

static bool cover_thumb_path(
    const char *cover_path, char *path, size_t size)
{
    int result = snprintf(path, size, "%s.thumb", cover_path);

    return result >= 0 && (size_t)result < size;
}

static bool cover_thumb_load(
    const char *cover_path, uint32_t key,
    struct book_cover_slot *slot)
{
    struct book_cover_thumb_header header;
    char path[MAX_PATH];
    int fd;
    bool valid;

    if(!cover_thumb_path(cover_path, path, sizeof(path)))
        return false;
    fd = open(path, O_RDONLY);
    if(fd < 0)
        return false;
    valid = cover_read_exact(fd, &header, sizeof(header)) &&
        header.magic == BOOK_COVER_THUMB_MAGIC &&
        header.version == BOOK_COVER_THUMB_VERSION &&
        header.key == key &&
        header.width > 0 &&
        header.width <= BOOK_COVER_WIDTH &&
        header.height > 0 &&
        header.height <= BOOK_COVER_HEIGHT &&
        header.data_size ==
            (uint32_t)header.width * header.height *
                sizeof(fb_data) &&
        filesize(fd) ==
            (off_t)(sizeof(header) + header.data_size) &&
        cover_read_exact(
            fd, slot->pixels, header.data_size) &&
        cover_checksum(slot->pixels, header.data_size) ==
            header.checksum;
    close(fd);
    if(!valid)
        return false;
    return crazypod_image_configure_rgb565(
        &slot->descriptor, slot->pixels,
        header.width, header.height);
}

static void cover_thumb_store(
    const char *cover_path, uint32_t key,
    const struct book_cover_slot *slot)
{
    struct book_cover_thumb_header header;
    char path[MAX_PATH];
    char temporary[MAX_PATH];
    int fd;
    bool complete;

    if(!cover_thumb_path(cover_path, path, sizeof(path)) ||
       snprintf(temporary, sizeof(temporary),
                "%s.tmp", path) >= (int)sizeof(temporary))
        return;
    memset(&header, 0, sizeof(header));
    header.magic = BOOK_COVER_THUMB_MAGIC;
    header.version = BOOK_COVER_THUMB_VERSION;
    header.key = key;
    header.width = (uint16_t)slot->descriptor.header.w;
    header.height = (uint16_t)slot->descriptor.header.h;
    header.data_size =
        (uint32_t)header.width * header.height *
            sizeof(fb_data);
    header.checksum =
        cover_checksum(slot->pixels, header.data_size);
    fd = open(temporary, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if(fd < 0)
        return;
    /* No fsync: rebuildable cache, header checksum
     * rejects a torn write and the cover is re-decoded. */
    complete = cover_write_exact(fd, &header, sizeof(header)) &&
        cover_write_exact(fd, slot->pixels, header.data_size);
    close(fd);
    if(!complete || rename(temporary, path) < 0)
        remove(temporary);
}

static int ascii_lower(int value)
{
    return value >= 'A' && value <= 'Z'
        ? value - 'A' + 'a' : value;
}

static bool extension_is(const char *path, const char *wanted)
{
    const char *dot = strrchr(path, '.');

    if(dot == NULL)
        return false;
    while(*dot != '\0' && *wanted != '\0') {
        if(ascii_lower((unsigned char)*dot) !=
           ascii_lower((unsigned char)*wanted))
            return false;
        ++dot;
        ++wanted;
    }
    return *dot == '\0' && *wanted == '\0';
}

static bool decode_cover(const char *path, struct book_cover_slot *slot)
{
    struct bitmap bitmap;
    fb_data *decode_buffer;
    size_t pixel_bytes =
        BOOK_COVER_WIDTH * BOOK_COVER_HEIGHT * sizeof(fb_data);
    size_t decode_bytes = pixel_bytes + BOOK_COVER_DECODE_EXTRA;
    int decode_handle;
    int result;
    int row;

    if(!extension_is(path, ".jpg") &&
       !extension_is(path, ".jpeg") &&
       !extension_is(path, ".bmp"))
        return false;
    decode_handle = core_alloc_ex(
        decode_bytes, &buflib_ops_locked);
    if(decode_handle < 0)
        return false;
    decode_buffer = core_get_data(decode_handle);
    memset(&bitmap, 0, sizeof(bitmap));
    /* Always decode the canonical thumbnail size; the
     * preview scales down for smaller boxes. Keying the
     * cache by requested size decoded the same cover
     * twice (70x86 shelf and 72x101 preview). */
    bitmap.width = BOOK_COVER_WIDTH;
    bitmap.height = BOOK_COVER_HEIGHT;
    bitmap.data = (unsigned char *)decode_buffer;

    crazypod_image_decode_lock();
    if(extension_is(path, ".jpg") ||
       extension_is(path, ".jpeg"))
        result = read_jpeg_file(
            path, &bitmap, decode_bytes,
            FORMAT_NATIVE | FORMAT_RESIZE | FORMAT_KEEP_ASPECT,
            &format_native);
    else
        result = read_bmp_file(
            path, &bitmap, decode_bytes,
            FORMAT_NATIVE | FORMAT_RESIZE | FORMAT_KEEP_ASPECT,
            &format_native);
    crazypod_image_decode_unlock();

    if(result < 0 || bitmap.width <= 0 || bitmap.height <= 0 ||
       bitmap.width > BOOK_COVER_WIDTH ||
       bitmap.height > BOOK_COVER_HEIGHT ||
       bitmap.data == NULL) {
        core_free(decode_handle);
        return false;
    }
    for(row = 0; row < bitmap.height; ++row) {
        memcpy(slot->pixels + row * bitmap.width,
               (fb_data *)bitmap.data + row * bitmap.width,
               (size_t)bitmap.width * sizeof(fb_data));
    }
    core_free(decode_handle);
    return crazypod_image_configure_rgb565(
        &slot->descriptor, slot->pixels,
        bitmap.width, bitmap.height);
}

static uint32_t cover_key(const struct crazypod_book *book)
{
    return path_hash(book->cover_path) ^
        book->size ^ (book->mtime * 16777619u);
}

static struct book_cover_slot *cover_slot_for(uint32_t key)
{
    int i;

    for(i = 0; i < BOOK_COVER_SLOTS; ++i) {
        if(cover_slots[i].key == key &&
           (cover_slots[i].valid || cover_slots[i].failed))
            return &cover_slots[i];
    }
    return NULL;
}

const lv_image_dsc_t *crazypod_book_cover_get(
    int book_index, int max_width, int max_height)
{
    const struct crazypod_book *book;
    struct book_cover_slot *slot;

    (void)max_width;
    (void)max_height;
    /* Cache-only: this runs inside list/preview
     * rendering, where a .thumb read blocked 5-25 ms
     * and a first decode 100-450 ms per scroll step.
     * The deferred probe fills cover_path and the
     * background cover service loads the pixels; both
     * trigger a re-render, and until then the caller
     * draws the placeholder cover. */
    book = crazypod_book_get(book_index);
    if(book == NULL || book->cover_path[0] == '\0')
        return NULL;
    slot = cover_slot_for(cover_key(book));
    if(slot == NULL || !slot->valid)
        return NULL;
    slot->last_used = ++cover_use_counter;
    return &slot->descriptor;
}

bool crazypod_book_cover_needs_load(int book_index)
{
    const struct crazypod_book *book =
        crazypod_book_get(book_index);

    if(book == NULL || book->cover_path[0] == '\0')
        return false;
    return cover_slot_for(cover_key(book)) == NULL;
}

bool crazypod_book_cover_load(int book_index)
{
    const struct crazypod_book *book;
    uint32_t key;
    struct book_cover_slot *slot = NULL;
    int i;

    book = crazypod_book_get(book_index);
    if(book == NULL || book->cover_path[0] == '\0')
        return false;
    key = cover_key(book);
    if(cover_slot_for(key) != NULL)
        return false;

    /* LRU eviction, preferring a never-used slot. */
    for(i = 0; i < BOOK_COVER_SLOTS; ++i) {
        if(!cover_slots[i].valid && !cover_slots[i].failed) {
            slot = &cover_slots[i];
            break;
        }
        if(slot == NULL ||
           cover_slots[i].last_used < slot->last_used)
            slot = &cover_slots[i];
    }
    if(slot->valid)
        lv_image_cache_drop(&slot->descriptor);
    slot->valid = false;
    slot->failed = false;
    slot->key = key;
    slot->last_used = ++cover_use_counter;
    if(cover_thumb_load(book->cover_path, key, slot)) {
        slot->valid = true;
        return true;
    }
    if(!decode_cover(book->cover_path, slot)) {
        /* A cover that failed to decode (including PNG,
         * which the decoder does not support) must not be
         * retried on every background slice. */
        slot->failed = true;
        return false;
    }
    slot->valid = true;
    cover_thumb_store(book->cover_path, key, slot);
    return true;
}

int crazypod_book_cover_prefetch_order(
    int center, int direction, int count,
    int *out, int capacity)
{
    int written = 0;
    int step = direction < 0 ? -1 : 1;
    int distance;

    if(out == NULL || capacity <= 0 || count <= 0)
        return 0;
    for(distance = 1; distance <= 3; ++distance) {
        int ahead = center + step * distance;
        int behind = center - step * distance;

        if(ahead >= 0 && ahead < count &&
           written < capacity)
            out[written++] = ahead;
        if(behind >= 0 && behind < count &&
           written < capacity)
            out[written++] = behind;
    }
    return written;
}

#endif
