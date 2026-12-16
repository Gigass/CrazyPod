#include "config.h"

#ifdef IPOD_6G

#include <string.h>

#include "file.h"
#include "inflate.h"

#include "crazypod_png.h"

/* Workspace layout, carved out of the caller's block:
 * inflater state, two source rows (unfilter needs the
 * previous row), the output-row area accumulators, one
 * source row's horizontal sums, palette + tRNS. */
#define PNG_ACCUM_VALUES (CRAZYPOD_PNG_MAX_OUTPUT_WIDTH * 3)

static size_t align_up(size_t value, size_t alignment)
{
    return (value + alignment - 1) & ~(alignment - 1);
}

size_t crazypod_png_workspace_size(void)
{
    size_t size = 0;

    size += align_up(inflate_size, 8) +
        (inflate_align > 0 ? inflate_align : 1);
    size += 2 * CRAZYPOD_PNG_MAX_ROW_BYTES;
    size += PNG_ACCUM_VALUES * sizeof(uint64_t);
    size += PNG_ACCUM_VALUES * sizeof(uint32_t);
    size += 256 * 3 + 256;
    return align_up(size, 8);
}

struct png_decoder {
    int fd;
    uint32_t idat_remaining;
    bool stream_done;
    bool failed;

    uint32_t source_width;
    uint32_t source_height;
    int bit_depth;
    int color_type;
    int channels;
    size_t row_bytes;
    int filter_bpp;
    int palette_count;
    int trns_count;
    uint16_t trns_gray;
    uint16_t trns_red;
    uint16_t trns_green;
    uint16_t trns_blue;
    bool has_trns_color;

    const uint8_t *palette;
    const uint8_t *trns_alpha;
    uint8_t *previous_row;
    uint8_t *current_row;
    size_t row_filled;
    uint32_t rows_done;
    int filter;
    bool have_filter;

    int output_width;
    int output_height;
    uint16_t *pixels;
    uint64_t *accum;
    uint32_t *row_accum;
    int accum_row;
};

static bool read_exact(int fd, void *buffer, size_t size)
{
    uint8_t *cursor = buffer;

    while(size > 0) {
        ssize_t count = read(fd, cursor, size);

        if(count <= 0)
            return false;
        cursor += count;
        size -= (size_t)count;
    }
    return true;
}

static bool skip_bytes(int fd, uint32_t size)
{
    uint8_t scratch[256];

    if(size == 0)
        return true;
    if(lseek(fd, (off_t)size, SEEK_CUR) >= 0)
        return true;
    while(size > 0) {
        size_t want = size < sizeof(scratch)
            ? size : sizeof(scratch);

        if(!read_exact(fd, scratch, want))
            return false;
        size -= (uint32_t)want;
    }
    return true;
}

static uint32_t be32(const uint8_t *bytes)
{
    return ((uint32_t)bytes[0] << 24) |
        ((uint32_t)bytes[1] << 16) |
        ((uint32_t)bytes[2] << 8) | bytes[3];
}

static uint16_t be16(const uint8_t *bytes)
{
    return (uint16_t)(((uint16_t)bytes[0] << 8) | bytes[1]);
}

/* Read one chunk header; on success the file sits at
 * the chunk data and *length is its size. */
static bool read_chunk_header(
    struct png_decoder *decoder, uint32_t *length,
    char type[5])
{
    uint8_t header[8];

    if(!read_exact(decoder->fd, header, sizeof(header)))
        return false;
    *length = be32(header);
    memcpy(type, header + 4, 4);
    type[4] = '\0';
    return *length <= 0x7fffffffu;
}

/* Inflater input: the concatenation of all IDAT
 * payloads, skipping chunk framing and any chunks in
 * between. Reads straight into the inflater's buffer. */
static uint32_t png_reader(void *block, uint32_t block_size,
                           void *context)
{
    struct png_decoder *decoder = context;
    uint8_t *output = block;
    uint32_t filled = 0;

    while(filled < block_size && !decoder->stream_done) {
        uint32_t want;
        ssize_t count;

        if(decoder->idat_remaining == 0) {
            uint32_t length;
            char type[5];

            /* CRC of the chunk just finished, then the
             * next header. */
            if(!skip_bytes(decoder->fd, 4) ||
               !read_chunk_header(decoder, &length, type)) {
                decoder->stream_done = true;
                break;
            }
            if(strcmp(type, "IDAT") == 0) {
                decoder->idat_remaining = length;
                continue;
            }
            if(strcmp(type, "IEND") == 0 ||
               !skip_bytes(decoder->fd, length)) {
                decoder->stream_done = true;
                break;
            }
            /* skip_bytes above consumed the data; the
             * loop's CRC skip consumes its CRC. */
            continue;
        }
        want = block_size - filled;
        if(want > decoder->idat_remaining)
            want = decoder->idat_remaining;
        count = read(decoder->fd, output + filled, want);
        if(count <= 0) {
            decoder->stream_done = true;
            break;
        }
        filled += (uint32_t)count;
        decoder->idat_remaining -= (uint32_t)count;
    }
    return filled;
}

static int paeth(int left, int above, int upper_left)
{
    int estimate = left + above - upper_left;
    int distance_left = estimate > left
        ? estimate - left : left - estimate;
    int distance_above = estimate > above
        ? estimate - above : above - estimate;
    int distance_upper = estimate > upper_left
        ? estimate - upper_left : upper_left - estimate;

    if(distance_left <= distance_above &&
       distance_left <= distance_upper)
        return left;
    if(distance_above <= distance_upper)
        return above;
    return upper_left;
}

static bool unfilter_row(struct png_decoder *decoder)
{
    uint8_t *row = decoder->current_row;
    const uint8_t *previous = decoder->previous_row;
    size_t i;

    switch(decoder->filter) {
    case 0:
        break;
    case 1:
        for(i = (size_t)decoder->filter_bpp;
            i < decoder->row_bytes; ++i)
            row[i] = (uint8_t)(row[i] +
                row[i - decoder->filter_bpp]);
        break;
    case 2:
        for(i = 0; i < decoder->row_bytes; ++i)
            row[i] = (uint8_t)(row[i] + previous[i]);
        break;
    case 3:
        for(i = 0; i < decoder->row_bytes; ++i) {
            int left = i >= (size_t)decoder->filter_bpp
                ? row[i - decoder->filter_bpp] : 0;

            row[i] = (uint8_t)(row[i] +
                (left + previous[i]) / 2);
        }
        break;
    case 4:
        for(i = 0; i < decoder->row_bytes; ++i) {
            int left = i >= (size_t)decoder->filter_bpp
                ? row[i - decoder->filter_bpp] : 0;
            int upper_left =
                i >= (size_t)decoder->filter_bpp
                    ? previous[i - decoder->filter_bpp] : 0;

            row[i] = (uint8_t)(row[i] +
                paeth(left, previous[i], upper_left));
        }
        break;
    default:
        return false;
    }
    return true;
}

/* One source sample (channel `channel` of pixel `x`)
 * scaled to 8 bits, plus the raw value for tRNS
 * comparison when `raw` is given. */
static int sample_value(
    const struct png_decoder *decoder, uint32_t x,
    int channel, uint16_t *raw)
{
    const uint8_t *row = decoder->current_row;
    int depth = decoder->bit_depth;

    if(depth == 16) {
        size_t at = ((size_t)x * decoder->channels +
                     channel) * 2;
        uint16_t value = be16(row + at);

        if(raw != NULL)
            *raw = value;
        return value >> 8;
    }
    if(depth == 8) {
        uint8_t value = row[(size_t)x * decoder->channels +
                            channel];

        if(raw != NULL)
            *raw = value;
        return value;
    }
    /* Sub-byte gray/palette: one channel, packed. */
    {
        size_t bit = (size_t)x * (size_t)depth;
        int shift = 8 - depth - (int)(bit % 8);
        int value = (row[bit / 8] >> shift) &
            ((1 << depth) - 1);
        int maximum = (1 << depth) - 1;

        if(raw != NULL)
            *raw = (uint16_t)value;
        return decoder->color_type == 3
            ? value : value * 255 / maximum;
    }
}

/* Source pixel as RGB composited over white. */
static void pixel_rgb(
    const struct png_decoder *decoder, uint32_t x,
    int rgb[3])
{
    int alpha = 255;

    switch(decoder->color_type) {
    case 0: { /* gray */
        uint16_t raw = 0;
        int gray = sample_value(decoder, x, 0, &raw);

        if(decoder->has_trns_color && raw == decoder->trns_gray)
            alpha = 0;
        rgb[0] = rgb[1] = rgb[2] = gray;
        break;
    }
    case 2: { /* RGB */
        uint16_t raw[3] = { 0, 0, 0 };
        int channel;

        for(channel = 0; channel < 3; ++channel)
            rgb[channel] =
                sample_value(decoder, x, channel, &raw[channel]);
        if(decoder->has_trns_color &&
           raw[0] == decoder->trns_red &&
           raw[1] == decoder->trns_green &&
           raw[2] == decoder->trns_blue)
            alpha = 0;
        break;
    }
    case 3: { /* palette */
        int index = sample_value(decoder, x, 0, NULL);

        if(index >= decoder->palette_count) {
            rgb[0] = rgb[1] = rgb[2] = 255;
            break;
        }
        rgb[0] = decoder->palette[index * 3];
        rgb[1] = decoder->palette[index * 3 + 1];
        rgb[2] = decoder->palette[index * 3 + 2];
        if(index < decoder->trns_count)
            alpha = decoder->trns_alpha[index];
        break;
    }
    case 4: { /* gray + alpha */
        int gray = sample_value(decoder, x, 0, NULL);

        alpha = sample_value(decoder, x, 1, NULL);
        rgb[0] = rgb[1] = rgb[2] = gray;
        break;
    }
    default: { /* RGBA */
        int channel;

        for(channel = 0; channel < 3; ++channel)
            rgb[channel] =
                sample_value(decoder, x, channel, NULL);
        alpha = sample_value(decoder, x, 3, NULL);
        break;
    }
    }
    if(alpha < 255) {
        int channel;

        for(channel = 0; channel < 3; ++channel)
            rgb[channel] = (rgb[channel] * alpha +
                255 * (255 - alpha) + 127) / 255;
    }
}

static void flush_output_row(struct png_decoder *decoder)
{
    uint64_t divisor = (uint64_t)decoder->source_width *
        decoder->source_height;
    uint16_t *row = decoder->pixels +
        (size_t)decoder->accum_row * decoder->output_width;
    int x;

    for(x = 0; x < decoder->output_width; ++x) {
        int channel;
        int rgb[3];

        for(channel = 0; channel < 3; ++channel) {
            uint64_t value =
                decoder->accum[x * 3 + channel] / divisor;

            rgb[channel] = value > 255 ? 255 : (int)value;
        }
        /* Standard RGB565, matching the iPod 6G panel
         * format and the LVGL descriptor the caller
         * wraps these pixels in. */
        row[x] = (uint16_t)(((rgb[0] >> 3) << 11) |
                            ((rgb[1] >> 2) << 5) |
                            (rgb[2] >> 3));
    }
    memset(decoder->accum, 0,
           (size_t)decoder->output_width * 3 *
               sizeof(uint64_t));
}

/* Area-average one unfiltered source row into the
 * output. Source pixel x covers [x*out_w, (x+1)*out_w)
 * in units where output pixel ox covers
 * [ox*src_w, (ox+1)*src_w); the overlap is its weight.
 * The same holds vertically, so an output pixel's
 * weights sum to src_w * src_h (the flush divisor).
 * Upscaling is the same math with wider overlaps. */
static void scale_row(struct png_decoder *decoder)
{
    uint32_t source_y = decoder->rows_done;
    uint32_t x;
    int channel;
    int output_y;
    int last_output_y;

    memset(decoder->row_accum, 0,
           (size_t)decoder->output_width * 3 *
               sizeof(uint32_t));
    for(x = 0; x < decoder->source_width; ++x) {
        int rgb[3];
        uint32_t start = x * (uint32_t)decoder->output_width;
        uint32_t end = start + (uint32_t)decoder->output_width;
        int output_x = (int)(start / decoder->source_width);

        pixel_rgb(decoder, x, rgb);
        for(; (uint32_t)output_x * decoder->source_width <
                  end &&
              output_x < decoder->output_width;
            ++output_x) {
            uint32_t pixel_start =
                (uint32_t)output_x * decoder->source_width;
            uint32_t pixel_end =
                pixel_start + decoder->source_width;
            uint32_t weight =
                (end < pixel_end ? end : pixel_end) -
                (start > pixel_start ? start : pixel_start);

            for(channel = 0; channel < 3; ++channel)
                decoder->row_accum[output_x * 3 + channel] +=
                    (uint32_t)rgb[channel] * weight;
        }
    }

    output_y = (int)((uint64_t)source_y *
                     decoder->output_height /
                     decoder->source_height);
    last_output_y = (int)(((uint64_t)(source_y + 1) *
                           decoder->output_height - 1) /
                          decoder->source_height);
    if(last_output_y >= decoder->output_height)
        last_output_y = decoder->output_height - 1;
    for(; output_y <= last_output_y; ++output_y) {
        uint64_t start = (uint64_t)source_y *
            decoder->output_height;
        uint64_t end = start + decoder->output_height;
        uint64_t pixel_start = (uint64_t)output_y *
            decoder->source_height;
        uint64_t pixel_end =
            pixel_start + decoder->source_height;
        uint64_t weight =
            (end < pixel_end ? end : pixel_end) -
            (start > pixel_start ? start : pixel_start);
        int output_x;

        while(decoder->accum_row < output_y) {
            flush_output_row(decoder);
            ++decoder->accum_row;
        }
        for(output_x = 0; output_x < decoder->output_width;
            ++output_x)
            for(channel = 0; channel < 3; ++channel)
                decoder->accum[output_x * 3 + channel] +=
                    (uint64_t)decoder->row_accum[
                        output_x * 3 + channel] * weight;
    }
}

/* Inflater output: assemble filter byte + row, then
 * unfilter and scale it before the next row arrives. */
static uint32_t png_writer(const void *block,
                           uint32_t block_size, void *context)
{
    struct png_decoder *decoder = context;
    const uint8_t *input = block;
    uint32_t used = 0;

    if(decoder->failed)
        return 0;
    while(used < block_size) {
        size_t want;
        size_t take;

        if(decoder->rows_done >= decoder->source_height)
            return block_size; /* trailing padding */
        if(!decoder->have_filter) {
            decoder->filter = input[used++];
            decoder->have_filter = true;
            decoder->row_filled = 0;
            continue;
        }
        want = decoder->row_bytes - decoder->row_filled;
        take = block_size - used < want
            ? block_size - used : want;
        memcpy(decoder->current_row + decoder->row_filled,
               input + used, take);
        decoder->row_filled += take;
        used += (uint32_t)take;
        if(decoder->row_filled == decoder->row_bytes) {
            uint8_t *swap;

            if(!unfilter_row(decoder)) {
                decoder->failed = true;
                return 0;
            }
            scale_row(decoder);
            ++decoder->rows_done;
            swap = decoder->previous_row;
            decoder->previous_row = decoder->current_row;
            decoder->current_row = swap;
            decoder->have_filter = false;
        }
    }
    return block_size;
}

static bool parse_header_chunks(
    struct png_decoder *decoder, uint8_t *palette,
    uint8_t *trns_alpha)
{
    static const uint8_t signature[8] = {
        137, 80, 78, 71, 13, 10, 26, 10
    };
    uint8_t found[8];
    bool have_ihdr = false;

    if(!read_exact(decoder->fd, found, sizeof(found)) ||
       memcmp(found, signature, sizeof(signature)) != 0)
        return false;
    for(;;) {
        uint32_t length;
        char type[5];

        if(!read_chunk_header(decoder, &length, type))
            return false;
        if(strcmp(type, "IHDR") == 0) {
            uint8_t ihdr[13];

            if(have_ihdr || length != sizeof(ihdr) ||
               !read_exact(decoder->fd, ihdr, sizeof(ihdr)) ||
               !skip_bytes(decoder->fd, 4))
                return false;
            have_ihdr = true;
            decoder->source_width = be32(ihdr);
            decoder->source_height = be32(ihdr + 4);
            decoder->bit_depth = ihdr[8];
            decoder->color_type = ihdr[9];
            /* Compression/filter methods are fixed by
             * the spec; Adam7 interlace would need the
             * whole image (or seven passes), so it is
             * rejected to the placeholder. */
            if(ihdr[10] != 0 || ihdr[11] != 0 ||
               ihdr[12] != 0)
                return false;
        }
        else if(strcmp(type, "PLTE") == 0) {
            if(length == 0 || length % 3 != 0 ||
               length > 256 * 3 ||
               !read_exact(decoder->fd, palette, length) ||
               !skip_bytes(decoder->fd, 4))
                return false;
            decoder->palette_count = (int)(length / 3);
        }
        else if(strcmp(type, "tRNS") == 0) {
            uint8_t trns[256];

            if(length > sizeof(trns) ||
               !read_exact(decoder->fd, trns, length) ||
               !skip_bytes(decoder->fd, 4))
                return false;
            if(decoder->color_type == 3) {
                memcpy(trns_alpha, trns, length);
                decoder->trns_count = (int)length;
            }
            else if(decoder->color_type == 0 &&
                    length >= 2) {
                decoder->trns_gray = be16(trns);
                decoder->has_trns_color = true;
            }
            else if(decoder->color_type == 2 &&
                    length >= 6) {
                decoder->trns_red = be16(trns);
                decoder->trns_green = be16(trns + 2);
                decoder->trns_blue = be16(trns + 4);
                decoder->has_trns_color = true;
            }
        }
        else if(strcmp(type, "IDAT") == 0) {
            if(!have_ihdr)
                return false;
            decoder->idat_remaining = length;
            return true;
        }
        else if(strcmp(type, "IEND") == 0)
            return false;
        else if(!skip_bytes(decoder->fd, length + 4))
            return false;
    }
}

static bool validate_format(struct png_decoder *decoder)
{
    int bits_per_pixel;

    if(decoder->source_width == 0 ||
       decoder->source_height == 0 ||
       decoder->source_width > 65536 ||
       decoder->source_height > 65536)
        return false;
    switch(decoder->color_type) {
    case 0:
        decoder->channels = 1;
        if(decoder->bit_depth != 1 &&
           decoder->bit_depth != 2 &&
           decoder->bit_depth != 4 &&
           decoder->bit_depth != 8 &&
           decoder->bit_depth != 16)
            return false;
        break;
    case 2:
        decoder->channels = 3;
        if(decoder->bit_depth != 8 &&
           decoder->bit_depth != 16)
            return false;
        break;
    case 3:
        decoder->channels = 1;
        if(decoder->palette_count == 0 ||
           (decoder->bit_depth != 1 &&
            decoder->bit_depth != 2 &&
            decoder->bit_depth != 4 &&
            decoder->bit_depth != 8))
            return false;
        break;
    case 4:
        decoder->channels = 2;
        if(decoder->bit_depth != 8 &&
           decoder->bit_depth != 16)
            return false;
        break;
    case 6:
        decoder->channels = 4;
        if(decoder->bit_depth != 8 &&
           decoder->bit_depth != 16)
            return false;
        break;
    default:
        return false;
    }
    bits_per_pixel = decoder->channels * decoder->bit_depth;
    decoder->row_bytes =
        ((size_t)decoder->source_width * bits_per_pixel +
         7) / 8;
    if(decoder->row_bytes > CRAZYPOD_PNG_MAX_ROW_BYTES)
        return false;
    decoder->filter_bpp = (bits_per_pixel + 7) / 8;
    return true;
}

bool crazypod_png_decode(
    const char *path, uint16_t *pixels,
    int max_width, int max_height,
    int *width, int *height,
    void *workspace, size_t workspace_size)
{
    struct png_decoder decoder;
    uint8_t *cursor = workspace;
    uint8_t *palette;
    uint8_t *trns_alpha;
    struct inflate *inflater;
    int result;

    if(path == NULL || pixels == NULL || workspace == NULL ||
       max_width <= 0 || max_height <= 0 ||
       max_width > CRAZYPOD_PNG_MAX_OUTPUT_WIDTH ||
       max_height > CRAZYPOD_PNG_MAX_OUTPUT_HEIGHT ||
       workspace_size < crazypod_png_workspace_size())
        return false;
    memset(&decoder, 0, sizeof(decoder));
    decoder.fd = open(path, O_RDONLY);
    if(decoder.fd < 0)
        return false;

    /* Carve the workspace. The inflater needs its own
     * alignment; everything else is naturally aligned
     * by the offsets below. */
    inflater = (struct inflate *)align_up(
        (size_t)(uintptr_t)cursor,
        inflate_align > 0 ? inflate_align : 1);
    cursor = (uint8_t *)inflater +
        align_up(inflate_size, 8);
    decoder.previous_row = cursor;
    cursor += CRAZYPOD_PNG_MAX_ROW_BYTES;
    decoder.current_row = cursor;
    cursor += CRAZYPOD_PNG_MAX_ROW_BYTES;
    decoder.accum = (uint64_t *)cursor;
    cursor += PNG_ACCUM_VALUES * sizeof(uint64_t);
    decoder.row_accum = (uint32_t *)cursor;
    cursor += PNG_ACCUM_VALUES * sizeof(uint32_t);
    palette = cursor;
    cursor += 256 * 3;
    trns_alpha = cursor;
    decoder.palette = palette;
    decoder.trns_alpha = trns_alpha;
    memset(decoder.previous_row, 0,
           CRAZYPOD_PNG_MAX_ROW_BYTES);
    memset(decoder.accum, 0,
           PNG_ACCUM_VALUES * sizeof(uint64_t));

    if(!parse_header_chunks(&decoder, palette, trns_alpha) ||
       !validate_format(&decoder)) {
        close(decoder.fd);
        return false;
    }

    /* Fit the box, keeping aspect (upscale included,
     * matching the JPEG resize path). */
    if((uint64_t)max_width * decoder.source_height <=
       (uint64_t)max_height * decoder.source_width) {
        decoder.output_width = max_width;
        decoder.output_height = (int)(
            (uint64_t)decoder.source_height * max_width /
            decoder.source_width);
    }
    else {
        decoder.output_height = max_height;
        decoder.output_width = (int)(
            (uint64_t)decoder.source_width * max_height /
            decoder.source_height);
    }
    if(decoder.output_width < 1)
        decoder.output_width = 1;
    if(decoder.output_height < 1)
        decoder.output_height = 1;
    decoder.pixels = pixels;
    decoder.accum_row = 0;

    result = inflate(inflater, INFLATE_ZLIB,
                     png_reader, &decoder,
                     png_writer, &decoder);
    close(decoder.fd);
    if(result != 0 || decoder.failed ||
       decoder.rows_done != decoder.source_height)
        return false;
    while(decoder.accum_row < decoder.output_height) {
        flush_output_row(&decoder);
        ++decoder.accum_row;
    }
    if(width != NULL)
        *width = decoder.output_width;
    if(height != NULL)
        *height = decoder.output_height;
    return true;
}

#endif
