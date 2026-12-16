#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "config.h"
#include "bmp.h"
#include "core_alloc.h"
#include "crazypod_book_cover.h"
#include "crazypod_books.h"
#include "crazypod_image.h"

/* Quantifies the cover cache: rendering is cache-only
 * (a miss reads no disk at all and draws the
 * placeholder); the background load decodes the JPEG
 * once and stores a 72x101 thumbnail; a different
 * requested size is a memory hit (size is not in the
 * key); after LRU eviction the thumbnail file serves
 * the cover with no JPEG decode and ~14.5 KiB of reads
 * instead of the full cover file. Rendering never
 * probes. */

#define TEST_BOOKS 20
#define COVER_FILE_BYTES (200 * 1024)

static struct crazypod_book test_books[TEST_BOOKS];
static int probe_calls;
static int jpeg_calls;
static long jpeg_bytes_read;
static void *allocations[4];

const struct custom_format format_native = { 0 };
struct buflib_callbacks buflib_ops_locked = { 0 };

off_t filesize(int fd)
{
    struct stat info;

    return fstat(fd, &info) == 0 ? info.st_size : -1;
}

int core_alloc_ex(size_t size, struct buflib_callbacks *ops)
{
    int i;

    (void)ops;
    for(i = 0; i < 4; ++i) {
        if(allocations[i] == NULL) {
            allocations[i] = malloc(size);
            return allocations[i] != NULL ? i : -1;
        }
    }
    return -1;
}

void *core_get_data(int handle)
{
    return allocations[handle];
}

int core_free(int handle)
{
    free(allocations[handle]);
    allocations[handle] = NULL;
    return -1;
}

void lv_image_cache_drop(const lv_image_dsc_t *descriptor)
{
    (void)descriptor;
}

void crazypod_image_decode_lock(void)
{
}

void crazypod_image_decode_unlock(void)
{
}

bool crazypod_image_configure_rgb565(
    lv_image_dsc_t *descriptor, const fb_data *pixels,
    int width, int height)
{
    memset(descriptor, 0, sizeof(*descriptor));
    descriptor->header.magic = LV_IMAGE_HEADER_MAGIC;
    descriptor->header.cf = LV_COLOR_FORMAT_RGB565;
    descriptor->header.w = (uint32_t)width;
    descriptor->header.h = (uint32_t)height;
    descriptor->header.stride =
        (uint32_t)width * sizeof(fb_data);
    descriptor->data_size =
        (size_t)width * height * sizeof(fb_data);
    descriptor->data = (const uint8_t *)pixels;
    return true;
}

const struct crazypod_book *crazypod_book_get(int index)
{
    return index >= 0 && index < TEST_BOOKS
        ? &test_books[index] : NULL;
}

bool crazypod_book_probe(int index)
{
    (void)index;
    ++probe_calls;
    return true;
}

int read_jpeg_file(const char *filename, struct bitmap *bm,
                   int maxsize, int format,
                   const struct custom_format *cformat)
{
    FILE *file = fopen(filename, "rb");
    fb_data *pixels = (fb_data *)bm->data;
    int i;

    (void)maxsize;
    (void)format;
    (void)cformat;
    ++jpeg_calls;
    if(file != NULL) {
        fseek(file, 0, SEEK_END);
        jpeg_bytes_read += ftell(file);
        fclose(file);
    }
    bm->width = 72;
    bm->height = 101;
    for(i = 0; i < 72 * 101; ++i)
        pixels[i] = (fb_data)(0x1000 + i);
    return 0;
}

int read_bmp_file(const char *filename, struct bitmap *bm,
                  int maxsize, int format,
                  const struct custom_format *cformat)
{
    (void)filename;
    (void)bm;
    (void)maxsize;
    (void)format;
    (void)cformat;
    return -1;
}

static long file_size(const char *path)
{
    struct stat info;

    return stat(path, &info) == 0 ? (long)info.st_size : -1;
}

int main(int argc, char **argv)
{
    char thumb_path[MAX_PATH + 16];
    const lv_image_dsc_t *image;
    FILE *file;
    int i;

    assert(argc == 2);
    for(i = 0; i < TEST_BOOKS; ++i) {
        snprintf(test_books[i].cover_path,
                 sizeof(test_books[i].cover_path),
                 "%s/cover%02d.jpg", argv[1], i);
        test_books[i].size = 1000 + (uint32_t)i;
        test_books[i].mtime = 42;
        test_books[i].details_loaded = true;
        file = fopen(test_books[i].cover_path, "wb");
        assert(file != NULL);
        assert(fseek(file, COVER_FILE_BYTES - 1, SEEK_SET) == 0);
        assert(fputc(0x5a, file) != EOF);
        fclose(file);
    }
    snprintf(thumb_path, sizeof(thumb_path),
             "%s.thumb", test_books[0].cover_path);

    /* Render path is cache-only: a cold miss returns
     * NULL with zero disk work (no decode, no thumbnail
     * read or write) so scrolling never blocks on it. */
    assert(crazypod_book_cover_needs_load(0));
    image = crazypod_book_cover_get(0, 72, 101);
    assert(image == NULL);
    assert(jpeg_calls == 0 && jpeg_bytes_read == 0);
    assert(file_size(thumb_path) == -1);
    printf("cover render miss: jpeg_calls=0 thumb=none\n");

    /* Background load: one JPEG decode, thumbnail stored,
     * then rendering hits the LRU. */
    assert(crazypod_book_cover_load(0));
    assert(!crazypod_book_cover_needs_load(0));
    assert(!crazypod_book_cover_load(0));
    image = crazypod_book_cover_get(0, 72, 101);
    assert(image != NULL);
    assert(image->header.w == 72 && image->header.h == 101);
    assert(jpeg_calls == 1);
    assert(jpeg_bytes_read == COVER_FILE_BYTES);
    assert(file_size(thumb_path) ==
           24 + 72 * 101 * 2);
    printf("cover first: jpeg_bytes=%ld thumb_bytes=%ld\n",
           jpeg_bytes_read, file_size(thumb_path));

    /* Different requested size: memory hit, no re-decode. */
    image = crazypod_book_cover_get(0, 70, 86);
    assert(image != NULL && jpeg_calls == 1);

    /* Evict book 0 from the 16-slot LRU: rendering misses
     * again without disk work, and the background load is
     * a thumbnail hit with no JPEG decode. */
    for(i = 1; i < TEST_BOOKS; ++i) {
        assert(crazypod_book_cover_get(i, 72, 101) == NULL);
        assert(crazypod_book_cover_load(i));
        assert(crazypod_book_cover_get(i, 72, 101) != NULL);
    }
    assert(jpeg_calls == TEST_BOOKS);
    assert(crazypod_book_cover_needs_load(0));
    assert(crazypod_book_cover_get(0, 72, 101) == NULL);
    assert(crazypod_book_cover_load(0));
    image = crazypod_book_cover_get(0, 72, 101);
    assert(image != NULL);
    assert(jpeg_calls == TEST_BOOKS);
    assert(((const fb_data *)image->data)[100] ==
           (fb_data)(0x1000 + 100));
    printf("cover thumb hit: jpeg_calls=%d (no decode)\n",
           jpeg_calls);

    /* Corrupt thumbnail: evict again, expect one decode
     * and a rebuilt thumbnail. */
    file = fopen(thumb_path, "r+b");
    assert(file != NULL);
    assert(fseek(file, 40, SEEK_SET) == 0);
    assert(fputc(0xff, file) != EOF);
    fclose(file);
    /* Bump mtimes so every other cover is a fresh key
     * and loading them evicts book 0 from the LRU. */
    for(i = 1; i < TEST_BOOKS; ++i) {
        test_books[i].mtime = 43;
        assert(crazypod_book_cover_load(i));
    }
    assert(jpeg_calls == TEST_BOOKS + TEST_BOOKS - 1);
    assert(crazypod_book_cover_get(0, 72, 101) == NULL);
    assert(crazypod_book_cover_load(0));
    image = crazypod_book_cover_get(0, 72, 101);
    assert(image != NULL);
    assert(jpeg_calls == TEST_BOOKS + TEST_BOOKS);

    /* A failed cover (unsupported PNG) is remembered:
     * no repeated load attempts, render stays a miss. */
    snprintf(test_books[1].cover_path,
             sizeof(test_books[1].cover_path),
             "%s/cover.png", argv[1]);
    assert(crazypod_book_cover_needs_load(1));
    assert(!crazypod_book_cover_load(1));
    assert(!crazypod_book_cover_needs_load(1));
    assert(crazypod_book_cover_get(1, 72, 101) == NULL);
    assert(jpeg_calls == TEST_BOOKS + TEST_BOOKS);

    /* Prefetch order: nearest first, scroll direction
     * wins each distance, clipped at the list ends. */
    {
        static const int forward[] = {6, 4, 7, 3, 8, 2};
        static const int backward[] = {4, 6, 3, 7, 2, 8};
        int order[6];

        assert(crazypod_book_cover_prefetch_order(
                   5, 1, 20, order, 6) == 6);
        assert(memcmp(order, forward, sizeof(order)) == 0);
        assert(crazypod_book_cover_prefetch_order(
                   5, -1, 20, order, 6) == 6);
        assert(memcmp(order, backward, sizeof(order)) == 0);
        assert(crazypod_book_cover_prefetch_order(
                   0, 1, 20, order, 6) == 3);
        assert(order[0] == 1 && order[1] == 2 &&
               order[2] == 3);
        assert(crazypod_book_cover_prefetch_order(
                   19, -1, 20, order, 6) == 3);
        assert(order[0] == 18 && order[1] == 17 &&
               order[2] == 16);
        assert(crazypod_book_cover_prefetch_order(
                   5, 1, 0, order, 6) == 0);
        printf("cover prefetch order: +1,-1,+2,-2,+3,-3"
               " / reversed\n");
    }

    /* Rendering path never probes. */
    assert(probe_calls == 0);
    puts("Book cover: cache-only render, thumb LRU and"
         " prefetch order pass");
    return 0;
}
