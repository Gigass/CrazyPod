#include "crazypod_mp4_probe.h"

#include <string.h>

/*
 * Box walking only. Every offset/size is validated against its
 * parent box and the file size before any read, iteration counts
 * are capped, and nothing is allocated, so a hostile or truncated
 * file costs a handful of small header reads and nothing else.
 */

#define MP4_MAX_BOXES_PER_LEVEL 64
#define MP4_MAX_TRACKS 16

struct mp4_reader {
    crazypod_mp4_read_at_fn read_at;
    void *context;
    uint64_t file_size;
};

struct mp4_box {
    uint32_t type;
    uint64_t start; /* offset of the box header */
    uint64_t size;  /* header + content */
    uint64_t content;
    uint64_t content_size;
};

#define FOURCC(a, b, c, d) \
    (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | \
     ((uint32_t)(c) << 8) | (uint32_t)(d))

static uint16_t get_be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t get_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
        ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint64_t get_be64(const uint8_t *p)
{
    return ((uint64_t)get_be32(p) << 32) | get_be32(p + 4);
}

static bool read_exact(
    const struct mp4_reader *reader, uint64_t offset,
    void *buffer, size_t size)
{
    if(offset > reader->file_size ||
       (uint64_t)size > reader->file_size - offset)
        return false;
    return reader->read_at(reader->context, offset, buffer, size);
}

/* Read the box header at offset, bounded by limit (exclusive). */
static bool read_box(
    const struct mp4_reader *reader, uint64_t offset,
    uint64_t limit, struct mp4_box *box)
{
    uint8_t header[16];
    uint32_t size32;
    uint64_t header_size = 8;

    if(limit > reader->file_size)
        limit = reader->file_size;
    if(offset > limit || limit - offset < 8)
        return false;
    if(!read_exact(reader, offset, header, 8))
        return false;
    size32 = get_be32(header);
    box->type = get_be32(header + 4);
    if(size32 == 1) {
        if(limit - offset < 16 ||
           !read_exact(reader, offset + 8, header + 8, 8))
            return false;
        box->size = get_be64(header + 8);
        header_size = 16;
    } else if(size32 == 0) {
        box->size = limit - offset; /* extends to end of parent */
    } else {
        box->size = size32;
    }
    if(box->size < header_size || box->size > limit - offset)
        return false;
    /* 'uuid' carries a 16-byte usertype after the header. */
    if(box->type == FOURCC('u', 'u', 'i', 'd')) {
        if(box->size < header_size + 16)
            return false;
        header_size += 16;
    }
    box->start = offset;
    box->content = offset + header_size;
    box->content_size = box->size - header_size;
    return true;
}

static void copy_fourcc(char destination[5], uint32_t type)
{
    int i;

    for(i = 0; i < 4; ++i) {
        uint8_t c = (uint8_t)(type >> (24 - 8 * i));
        destination[i] = c >= 0x20 && c < 0x7f ? (char)c : '?';
    }
    destination[4] = '\0';
}

/* mvhd/mdhd: version 0 and 1 layouts share the tail we need. */
static uint32_t parse_duration_ms(
    const struct mp4_reader *reader, const struct mp4_box *box)
{
    uint8_t data[32];
    uint32_t timescale;
    uint64_t duration;

    if(box->content_size < 20 ||
       !read_exact(reader, box->content, data,
                   box->content_size < sizeof(data)
                       ? (size_t)box->content_size : sizeof(data)))
        return 0;
    if(data[0] == 1) {
        if(box->content_size < 32)
            return 0;
        timescale = get_be32(data + 20);
        duration = get_be64(data + 24);
    } else {
        timescale = get_be32(data + 12);
        duration = get_be32(data + 16);
    }
    if(timescale == 0)
        return 0;
    if(duration > 0xffffffffffffffffu / 1000u)
        return 0xffffffffu;
    duration = duration * 1000u / timescale;
    return duration > 0xffffffffu ? 0xffffffffu : (uint32_t)duration;
}

struct mp4_track {
    uint32_t handler;
    uint32_t duration_ms;
};

/*
 * stsd first entry. Visual entries carry width/height and may
 * carry an avcC child; audio entries only need their fourcc.
 */
static void parse_stsd(
    const struct mp4_reader *reader, const struct mp4_box *stsd,
    const struct mp4_track *track, struct crazypod_mp4_info *info)
{
    uint8_t head[8];
    struct mp4_box entry;
    bool is_video = track->handler == FOURCC('v', 'i', 'd', 'e');
    bool is_audio = track->handler == FOURCC('s', 'o', 'u', 'n');

    if((!is_video && !is_audio) || stsd->content_size < 8 ||
       !read_exact(reader, stsd->content, head, sizeof(head)) ||
       get_be32(head + 4) == 0)
        return;
    if(!read_box(reader, stsd->content + 8,
                 stsd->content + stsd->content_size, &entry))
        return;

    if(is_audio && !info->has_audio) {
        info->has_audio = true;
        copy_fourcc(info->audio_codec, entry.type);
        return;
    }
    if(!is_video || info->has_video)
        return;
    info->has_video = true;
    copy_fourcc(info->video_codec, entry.type);
    if(track->duration_ms != 0)
        info->duration_ms = track->duration_ms;

    /* VisualSampleEntry fixed part is 86 bytes from entry start:
     * width at +32, height at +34, child boxes at +86. */
    if(entry.size >= 36) {
        uint8_t dims[4];

        if(read_exact(reader, entry.start + 32, dims, sizeof(dims))) {
            info->width = get_be16(dims);
            info->height = get_be16(dims + 2);
        }
    }
    if(entry.type == FOURCC('a', 'v', 'c', '1') && entry.size > 86) {
        uint64_t offset = entry.start + 86;
        uint64_t limit = entry.start + entry.size;
        int count;

        for(count = 0; count < MP4_MAX_BOXES_PER_LEVEL; ++count) {
            struct mp4_box child;

            if(!read_box(reader, offset, limit, &child))
                break;
            if(child.type == FOURCC('a', 'v', 'c', 'C') &&
               child.content_size >= 4) {
                uint8_t avcc[4];

                if(read_exact(reader, child.content, avcc,
                              sizeof(avcc))) {
                    info->avc_profile = avcc[1];
                    info->avc_level = avcc[3];
                }
                break;
            }
            offset += child.size;
        }
    }
}

static void parse_minf(
    const struct mp4_reader *reader, const struct mp4_box *minf,
    const struct mp4_track *track, struct crazypod_mp4_info *info)
{
    uint64_t offset = minf->content;
    uint64_t limit = minf->content + minf->content_size;
    int count;

    for(count = 0; count < MP4_MAX_BOXES_PER_LEVEL; ++count) {
        struct mp4_box box;

        if(!read_box(reader, offset, limit, &box))
            return;
        if(box.type == FOURCC('s', 't', 'b', 'l')) {
            uint64_t inner = box.content;
            uint64_t inner_limit = box.content + box.content_size;
            int inner_count;

            for(inner_count = 0;
                inner_count < MP4_MAX_BOXES_PER_LEVEL; ++inner_count) {
                struct mp4_box inner_box;

                if(!read_box(reader, inner, inner_limit, &inner_box))
                    return;
                if(inner_box.type == FOURCC('s', 't', 's', 'd')) {
                    parse_stsd(reader, &inner_box, track, info);
                    return;
                }
                inner += inner_box.size;
            }
            return;
        }
        offset += box.size;
    }
}

static void parse_mdia(
    const struct mp4_reader *reader, const struct mp4_box *mdia,
    struct crazypod_mp4_info *info)
{
    struct mp4_track track;
    uint64_t offset = mdia->content;
    uint64_t limit = mdia->content + mdia->content_size;
    int count;

    memset(&track, 0, sizeof(track));
    /* hdlr/mdhd precede minf in practice, but do two passes so a
     * reordered file still identifies its tracks correctly. */
    for(count = 0; count < MP4_MAX_BOXES_PER_LEVEL; ++count) {
        struct mp4_box box;

        if(!read_box(reader, offset, limit, &box))
            break;
        if(box.type == FOURCC('h', 'd', 'l', 'r') &&
           box.content_size >= 12) {
            uint8_t data[12];

            if(read_exact(reader, box.content, data, sizeof(data)))
                track.handler = get_be32(data + 8);
        } else if(box.type == FOURCC('m', 'd', 'h', 'd')) {
            track.duration_ms = parse_duration_ms(reader, &box);
        }
        offset += box.size;
    }
    offset = mdia->content;
    for(count = 0; count < MP4_MAX_BOXES_PER_LEVEL; ++count) {
        struct mp4_box box;

        if(!read_box(reader, offset, limit, &box))
            return;
        if(box.type == FOURCC('m', 'i', 'n', 'f')) {
            parse_minf(reader, &box, &track, info);
            return;
        }
        offset += box.size;
    }
}

static void parse_trak(
    const struct mp4_reader *reader, const struct mp4_box *trak,
    struct crazypod_mp4_info *info)
{
    uint64_t offset = trak->content;
    uint64_t limit = trak->content + trak->content_size;
    int count;

    for(count = 0; count < MP4_MAX_BOXES_PER_LEVEL; ++count) {
        struct mp4_box box;

        if(!read_box(reader, offset, limit, &box))
            return;
        if(box.type == FOURCC('m', 'd', 'i', 'a')) {
            parse_mdia(reader, &box, info);
            return;
        }
        offset += box.size;
    }
}

static void parse_moov(
    const struct mp4_reader *reader, const struct mp4_box *moov,
    struct crazypod_mp4_info *info)
{
    uint64_t offset = moov->content;
    uint64_t limit = moov->content + moov->content_size;
    int count;
    int tracks = 0;

    for(count = 0; count < MP4_MAX_BOXES_PER_LEVEL; ++count) {
        struct mp4_box box;

        if(!read_box(reader, offset, limit, &box))
            return;
        if(box.type == FOURCC('m', 'v', 'h', 'd')) {
            if(info->duration_ms == 0)
                info->duration_ms = parse_duration_ms(reader, &box);
        } else if(box.type == FOURCC('t', 'r', 'a', 'k')) {
            if(++tracks > MP4_MAX_TRACKS)
                return;
            parse_trak(reader, &box, info);
        }
        offset += box.size;
    }
}

bool crazypod_mp4_probe(
    crazypod_mp4_read_at_fn read_at, void *context,
    uint64_t file_size, struct crazypod_mp4_info *info)
{
    struct mp4_reader reader;
    uint64_t offset = 0;
    int count;

    if(read_at == NULL || info == NULL)
        return false;
    memset(info, 0, sizeof(*info));
    reader.read_at = read_at;
    reader.context = context;
    reader.file_size = file_size;

    for(count = 0; count < MP4_MAX_BOXES_PER_LEVEL; ++count) {
        struct mp4_box box;

        if(!read_box(&reader, offset, file_size, &box))
            break;
        if(box.type == FOURCC('f', 't', 'y', 'p') ||
           box.type == FOURCC('s', 't', 'y', 'p'))
            info->is_mp4 = true;
        else if(box.type == FOURCC('m', 'o', 'o', 'v')) {
            info->is_mp4 = true;
            parse_moov(&reader, &box, info);
            break; /* everything we report lives in moov */
        }
        offset += box.size;
    }
    return info->is_mp4;
}
