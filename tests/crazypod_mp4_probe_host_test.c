#include <assert.h>
#include <stdint.h>
#include <string.h>

#include "crazypod_mp4_probe.h"

struct memory_file {
    const uint8_t *data;
    size_t size;
    unsigned reads;
};

static bool memory_read_at(
    void *context, uint64_t offset, void *buffer, size_t size)
{
    struct memory_file *file = context;

    ++file->reads;
    if(offset > file->size || size > file->size - (size_t)offset)
        return false;
    memcpy(buffer, file->data + offset, size);
    return true;
}

static struct crazypod_mp4_info probe(
    const uint8_t *data, size_t size, unsigned *reads)
{
    struct memory_file file = { data, size, 0 };
    struct crazypod_mp4_info info;

    (void)crazypod_mp4_probe(memory_read_at, &file, size, &info);
    if(reads != NULL)
        *reads = file.reads;
    return info;
}

/* Minimal box builder over a fixed buffer. */
struct builder {
    uint8_t data[4096];
    size_t size;
};

static void put_bytes(struct builder *b, const void *p, size_t n)
{
    assert(b->size + n <= sizeof(b->data));
    memcpy(b->data + b->size, p, n);
    b->size += n;
}

static void put_be32(struct builder *b, uint32_t value)
{
    uint8_t bytes[4] = {
        (uint8_t)(value >> 24), (uint8_t)(value >> 16),
        (uint8_t)(value >> 8), (uint8_t)value,
    };

    put_bytes(b, bytes, sizeof(bytes));
}

static void put_be16(struct builder *b, uint16_t value)
{
    uint8_t bytes[2] = { (uint8_t)(value >> 8), (uint8_t)value };

    put_bytes(b, bytes, sizeof(bytes));
}

static void put_fourcc(struct builder *b, const char type[4])
{
    put_bytes(b, type, 4);
}

static void put_zeros(struct builder *b, size_t count)
{
    static const uint8_t zeros[64];

    while(count > 0) {
        size_t chunk = count < sizeof(zeros) ? count : sizeof(zeros);

        put_bytes(b, zeros, chunk);
        count -= chunk;
    }
}

/* Start a box, returning the offset of its size field. */
static size_t box_begin(struct builder *b, const char type[4])
{
    size_t start = b->size;

    put_be32(b, 0);
    put_fourcc(b, type);
    return start;
}

static void box_end(struct builder *b, size_t start)
{
    uint32_t size = (uint32_t)(b->size - start);

    b->data[start] = (uint8_t)(size >> 24);
    b->data[start + 1] = (uint8_t)(size >> 16);
    b->data[start + 2] = (uint8_t)(size >> 8);
    b->data[start + 3] = (uint8_t)size;
}

static void add_ftyp(struct builder *b)
{
    size_t box = box_begin(b, "ftyp");

    put_fourcc(b, "isom");
    put_be32(b, 0x200);
    put_fourcc(b, "isom");
    put_fourcc(b, "avc1");
    box_end(b, box);
}

static void add_mvhd(struct builder *b)
{
    size_t box = box_begin(b, "mvhd");

    put_be32(b, 0);       /* version/flags */
    put_be32(b, 0);       /* creation */
    put_be32(b, 0);       /* modification */
    put_be32(b, 1000);    /* timescale */
    put_be32(b, 90500);   /* duration: 90.5 s */
    put_zeros(b, 80);
    box_end(b, box);
}

static void add_track(
    struct builder *b, const char handler[4],
    const char codec[4], uint16_t width, uint16_t height,
    bool with_avcc)
{
    size_t trak = box_begin(b, "trak");
    size_t mdia = box_begin(b, "mdia");
    size_t box;

    box = box_begin(b, "mdhd");
    put_be32(b, 0);
    put_be32(b, 0);
    put_be32(b, 0);
    put_be32(b, 90000);   /* timescale */
    put_be32(b, 90000 * 60); /* 60 s */
    put_zeros(b, 4);
    box_end(b, box);

    box = box_begin(b, "hdlr");
    put_be32(b, 0);
    put_be32(b, 0);
    put_fourcc(b, handler);
    put_zeros(b, 12);
    box_end(b, box);

    {
        size_t minf = box_begin(b, "minf");
        size_t stbl = box_begin(b, "stbl");
        size_t stsd = box_begin(b, "stsd");
        size_t entry;

        put_be32(b, 0);   /* version/flags */
        put_be32(b, 1);   /* entry count */
        entry = box_begin(b, codec);
        put_zeros(b, 6);  /* reserved */
        put_be16(b, 1);   /* data reference */
        if(memcmp(handler, "vide", 4) == 0) {
            put_zeros(b, 16);
            put_be16(b, width);
            put_be16(b, height);
            put_zeros(b, 86 - 36);
            if(with_avcc) {
                size_t avcc = box_begin(b, "avcC");

                put_bytes(b, "\x01\x42\x00\x1e", 4);
                put_zeros(b, 8);
                box_end(b, avcc);
            }
        } else {
            put_zeros(b, 28);
        }
        box_end(b, entry);
        box_end(b, stsd);
        box_end(b, stbl);
        box_end(b, minf);
    }
    box_end(b, mdia);
    box_end(b, trak);
}

static void test_h264_with_audio_moov_at_end(void)
{
    struct builder b = { { 0 }, 0 };
    struct crazypod_mp4_info info;
    unsigned reads = 0;
    size_t moov;

    add_ftyp(&b);
    {
        size_t mdat = box_begin(&b, "mdat");

        put_zeros(&b, 512);
        box_end(&b, mdat);
    }
    moov = box_begin(&b, "moov");
    add_mvhd(&b);
    add_track(&b, "vide", "avc1", 640, 480, true);
    add_track(&b, "soun", "mp4a", 0, 0, false);
    box_end(&b, moov);

    info = probe(b.data, b.size, &reads);
    assert(info.is_mp4);
    assert(info.has_video && info.has_audio);
    assert(strcmp(info.video_codec, "avc1") == 0);
    assert(strcmp(info.audio_codec, "mp4a") == 0);
    assert(info.width == 640 && info.height == 480);
    assert(info.avc_profile == 66);
    assert(info.avc_level == 30);
    assert(info.duration_ms == 60000);
    /* Header reads only: mdat payload is seeked over. */
    assert(reads < 64);
}

static void test_mpeg4_and_audio_only(void)
{
    struct builder b = { { 0 }, 0 };
    struct crazypod_mp4_info info;
    size_t moov;

    add_ftyp(&b);
    moov = box_begin(&b, "moov");
    add_track(&b, "vide", "mp4v", 320, 240, false);
    box_end(&b, moov);
    info = probe(b.data, b.size, NULL);
    assert(info.is_mp4 && info.has_video && !info.has_audio);
    assert(strcmp(info.video_codec, "mp4v") == 0);
    assert(info.width == 320 && info.height == 240);
    assert(info.avc_profile == 0 && info.avc_level == 0);

    memset(&b, 0, sizeof(b));
    add_ftyp(&b);
    moov = box_begin(&b, "moov");
    add_track(&b, "soun", "mp4a", 0, 0, false);
    box_end(&b, moov);
    info = probe(b.data, b.size, NULL);
    assert(info.is_mp4 && !info.has_video && info.has_audio);
}

static void test_largesize_and_size_zero(void)
{
    struct builder b = { { 0 }, 0 };
    struct crazypod_mp4_info info;
    size_t moov;

    add_ftyp(&b);
    /* mdat with 64-bit largesize. */
    put_be32(&b, 1);
    put_fourcc(&b, "mdat");
    put_be32(&b, 0);
    put_be32(&b, 16 + 100);
    put_zeros(&b, 100);
    moov = box_begin(&b, "moov");
    add_track(&b, "vide", "avc1", 320, 240, true);
    box_end(&b, moov);
    info = probe(b.data, b.size, NULL);
    assert(info.is_mp4 && info.has_video);
    assert(info.width == 320 && info.height == 240);
}

static void test_rejects_garbage_and_truncation(void)
{
    struct builder b = { { 0 }, 0 };
    struct crazypod_mp4_info info;
    static const uint8_t garbage[] = {
        0x00, 0x00, 0x00, 0x10, 'f', 't', 'y', 'p',
        'i', 's', 'o', 'm', 0, 0, 0, 0,
    };
    size_t moov;

    info = probe((const uint8_t *)"not a video file at all", 23, NULL);
    assert(!info.is_mp4);

    info = probe(garbage, 4, NULL);
    assert(!info.is_mp4);

    /* ftyp alone: MP4-family, but no track information. */
    info = probe(garbage, sizeof(garbage), NULL);
    assert(info.is_mp4 && !info.has_video);

    /* Truncated inside moov: must not read out of bounds or
     * claim a codec it never saw. */
    add_ftyp(&b);
    moov = box_begin(&b, "moov");
    add_track(&b, "vide", "avc1", 640, 480, true);
    box_end(&b, moov);
    info = probe(b.data, b.size - 20, NULL);
    assert(info.is_mp4);
    assert(!info.has_video);

    /* Hostile box size claiming far past EOF. */
    memset(&b, 0, sizeof(b));
    put_be32(&b, 0xffffffffu);
    put_fourcc(&b, "moov");
    put_zeros(&b, 64);
    info = probe(b.data, b.size, NULL);
    assert(!info.is_mp4 && !info.has_video);
}

int main(void)
{
    test_h264_with_audio_moov_at_end();
    test_mpeg4_and_audio_only();
    test_largesize_and_size_zero();
    test_rejects_garbage_and_truncation();
    return 0;
}
