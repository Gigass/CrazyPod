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

#include "crazypod_book_image.h"
#include "crazypod_epub.h"
#include "crazypod_image.h"
#include "crazypod_png.h"

#define BOOK_IMAGE_SLOTS 2
#define BOOK_IMAGE_WIDTH CRAZYPOD_READER_IMAGE_MAX_WIDTH
#define BOOK_IMAGE_HEIGHT CRAZYPOD_READER_IMAGE_MAX_HEIGHT
/* Same decode headroom the cover path gives the JPEG
 * decoder beside its pixel buffer. */
#define BOOK_IMAGE_DECODE_EXTRA (64 * 1024)

struct book_image_slot {
    uint32_t key;
    uint32_t last_used;
    bool valid;
    bool failed;
    bool pinned;
    lv_image_dsc_t descriptor;
    fb_data pixels[BOOK_IMAGE_WIDTH * BOOK_IMAGE_HEIGHT];
};

static struct book_image_slot image_slots[BOOK_IMAGE_SLOTS];
static uint32_t image_use_counter;

static uint32_t path_hash(const char *path)
{
    uint32_t hash = 2166136261u;

    while(*path != '\0') {
        hash ^= (unsigned char)*path++;
        hash *= 16777619u;
    }
    return hash;
}

/* Book identity plus the placeholder's virtual offset:
 * unique per illustration, stable across page turns,
 * font changes and reopens. */
static uint32_t image_key(int book_index, uint32_t offset)
{
    const struct crazypod_book *book =
        crazypod_book_get(book_index);

    if(book == NULL)
        return 0;
    {
        uint32_t key = path_hash(book->path) ^
            (offset * 16777619u) ^ book->size ^
            (book->mtime * 16777619u);

        /* Zero is the empty-slot sentinel in slot_for;
         * a key that XORs to it would make this
         * illustration unloadable forever. */
        return key != 0 ? key : 0x9e3779b9u;
    }
}

static struct book_image_slot *slot_for(uint32_t key)
{
    int i;

    if(key == 0)
        return NULL;
    for(i = 0; i < BOOK_IMAGE_SLOTS; ++i) {
        if(image_slots[i].key == key &&
           (image_slots[i].valid || image_slots[i].failed))
            return &image_slots[i];
    }
    return NULL;
}

const lv_image_dsc_t *crazypod_book_image_get(
    int book_index, uint32_t offset)
{
    struct book_image_slot *slot =
        slot_for(image_key(book_index, offset));

    if(slot == NULL || !slot->valid)
        return NULL;
    slot->last_used = ++image_use_counter;
    return &slot->descriptor;
}

bool crazypod_book_image_failed(
    int book_index, uint32_t offset)
{
    struct book_image_slot *slot =
        slot_for(image_key(book_index, offset));

    return slot != NULL && slot->failed;
}

bool crazypod_book_image_needs_load(
    int book_index, uint32_t offset)
{
    uint32_t key = image_key(book_index, offset);

    return key != 0 && slot_for(key) == NULL;
}

void crazypod_book_image_retain(
    int book_index, const uint32_t *offsets, int count)
{
    int i;
    int j;

    for(i = 0; i < BOOK_IMAGE_SLOTS; ++i) {
        image_slots[i].pinned = false;
        for(j = 0; offsets != NULL && j < count; ++j) {
            if(image_slots[i].key ==
                   image_key(book_index, offsets[j]) &&
               (image_slots[i].valid ||
                image_slots[i].failed))
                image_slots[i].pinned = true;
        }
    }
}

static struct book_image_slot *evict_slot(void)
{
    struct book_image_slot *slot = NULL;
    int i;

    /* Prefer a never-used slot, then the least
     * recently used unpinned one. The retained pair
     * (current/next) fits the two slots, so a pinned
     * slot is only evicted when the caller retained
     * more than the cache holds. */
    for(i = 0; i < BOOK_IMAGE_SLOTS; ++i) {
        if(!image_slots[i].valid && !image_slots[i].failed)
            return &image_slots[i];
        if(image_slots[i].pinned)
            continue;
        if(slot == NULL ||
           image_slots[i].last_used < slot->last_used)
            slot = &image_slots[i];
    }
    if(slot != NULL)
        return slot;
    slot = &image_slots[0];
    for(i = 1; i < BOOK_IMAGE_SLOTS; ++i) {
        if(image_slots[i].last_used < slot->last_used)
            slot = &image_slots[i];
    }
    return slot;
}

enum image_kind {
    IMAGE_UNKNOWN,
    IMAGE_JPEG,
    IMAGE_PNG,
    IMAGE_BMP,
};

/* Sniff the file instead of trusting the extension:
 * EPUB producers mislabel images often enough that a
 * PNG named .jpg should still show. */
static enum image_kind sniff_image(const char *path)
{
    static const uint8_t png_signature[8] = {
        137, 80, 78, 71, 13, 10, 26, 10
    };
    uint8_t header[8];
    ssize_t count;
    int fd = open(path, O_RDONLY);

    if(fd < 0)
        return IMAGE_UNKNOWN;
    count = read(fd, header, sizeof(header));
    close(fd);
    if(count >= 3 && header[0] == 0xff &&
       header[1] == 0xd8 && header[2] == 0xff)
        return IMAGE_JPEG;
    if(count >= 8 &&
       memcmp(header, png_signature, sizeof(header)) == 0)
        return IMAGE_PNG;
    if(count >= 2 && header[0] == 'B' && header[1] == 'M')
        return IMAGE_BMP;
    return IMAGE_UNKNOWN;
}

static bool decode_resized(
    const char *path, enum image_kind kind,
    struct book_image_slot *slot)
{
    struct bitmap bitmap;
    fb_data *decode_buffer;
    size_t pixel_bytes =
        BOOK_IMAGE_WIDTH * BOOK_IMAGE_HEIGHT *
        sizeof(fb_data);
    size_t decode_bytes = pixel_bytes + BOOK_IMAGE_DECODE_EXTRA;
    int decode_handle;
    int result;
    int row;

    decode_handle = core_alloc_ex(
        decode_bytes, &buflib_ops_locked);
    if(decode_handle < 0)
        return false;
    decode_buffer = core_get_data(decode_handle);
    memset(&bitmap, 0, sizeof(bitmap));
    bitmap.width = BOOK_IMAGE_WIDTH;
    bitmap.height = BOOK_IMAGE_HEIGHT;
    bitmap.data = (unsigned char *)decode_buffer;

    /* FORMAT_RESIZE makes the JPEG decoder pick an
     * IDCT downsample (1/2, 1/4, 1/8) before the final
     * resize, so a multi-megapixel illustration never
     * materializes at full size. */
    crazypod_image_decode_lock();
    if(kind == IMAGE_JPEG)
        result = read_jpeg_file(
            path, &bitmap, (int)decode_bytes,
            FORMAT_NATIVE | FORMAT_RESIZE |
                FORMAT_KEEP_ASPECT,
            &format_native);
    else
        result = read_bmp_file(
            path, &bitmap, (int)decode_bytes,
            FORMAT_NATIVE | FORMAT_RESIZE |
                FORMAT_KEEP_ASPECT,
            &format_native);
    crazypod_image_decode_unlock();

    if(result < 0 || bitmap.width <= 0 ||
       bitmap.height <= 0 ||
       bitmap.width > BOOK_IMAGE_WIDTH ||
       bitmap.height > BOOK_IMAGE_HEIGHT ||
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

static bool decode_png(
    const char *path, struct book_image_slot *slot)
{
    size_t workspace_size = crazypod_png_workspace_size();
    int workspace_handle;
    void *workspace;
    int width = 0;
    int height = 0;
    bool ok;

    workspace_handle = core_alloc_ex(
        workspace_size, &buflib_ops_locked);
    if(workspace_handle < 0)
        return false;
    workspace = core_get_data(workspace_handle);
    /* Serialized with the other image decoders: the
     * inflater workspace is transient, but two decodes
     * at once would double the peak. */
    crazypod_image_decode_lock();
    ok = crazypod_png_decode(
        path, slot->pixels, BOOK_IMAGE_WIDTH,
        BOOK_IMAGE_HEIGHT, &width, &height,
        workspace, workspace_size);
    crazypod_image_decode_unlock();
    core_free(workspace_handle);
    return ok && crazypod_image_configure_rgb565(
        &slot->descriptor, slot->pixels, width, height);
}

bool crazypod_book_image_load(
    int book_index,
    const struct crazypod_book_page_image *image)
{
    const struct crazypod_epub_image *images = NULL;
    struct book_image_slot *slot;
    static char file_path[MAX_PATH];
    enum image_kind kind;
    uint32_t key;
    int count;
    bool decoded;

    if(image == NULL || !image->present)
        return false;
    key = image_key(book_index, image->offset);
    if(key == 0 || slot_for(key) != NULL)
        return false;
    /* Claim the slot before validating, so a stale
     * sidecar (image list no longer matching the
     * page) is remembered as failed like a decode
     * failure. Returning unclaimed left needs_load
     * true forever: the background service retried
     * every tick and the main loop never slept. */
    slot = evict_slot();
    if(slot->valid)
        lv_image_cache_drop(&slot->descriptor);
    slot->valid = false;
    slot->failed = false;
    slot->pinned = false;
    slot->key = key;
    slot->last_used = ++image_use_counter;
    count = crazypod_epub_chapter_images(
        image->chapter, &images);
    if(image->image_index < 0 ||
       image->image_index >= count ||
       images[image->image_index].offset +
               (uint32_t)image->chapter *
                   CRAZYPOD_EPUB_CHAPTER_STRIDE !=
           image->offset) {
        slot->failed = true;
        return false;
    }

    decoded = crazypod_epub_image_file(
                  images[image->image_index].path,
                  file_path, sizeof(file_path)) &&
        (kind = sniff_image(file_path)) != IMAGE_UNKNOWN &&
        (kind == IMAGE_PNG
             ? decode_png(file_path, slot)
             : decode_resized(file_path, kind, slot));
    if(!decoded) {
        /* Missing file or a corrupt image (unsupported
         * formats are hidden at extraction and never
         * reach here): the placeholder caption stays,
         * and the failure is not retried while the
         * page is retained. */
        slot->failed = true;
        return false;
    }
    slot->valid = true;
    return true;
}

#endif
