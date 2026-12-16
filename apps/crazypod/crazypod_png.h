#ifndef CRAZYPOD_PNG_H
#define CRAZYPOD_PNG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Streaming PNG decoder for reader illustrations.
 *
 * The whole image is never held in memory: IDAT data
 * flows through the firmware inflater, each row is
 * unfiltered in place, and source pixels are
 * area-averaged into the output box row by row.
 * Transparency is composited over white (EPUB diagrams
 * are usually dark lines on transparency, which must
 * stay readable on the dark reader theme).
 *
 * Supported: gray 1/2/4/8/16, RGB 8/16, palette
 * 1/2/4/8 (with tRNS), gray+alpha and RGBA 8/16.
 * Adam7 interlace is rejected (the caller shows the
 * placeholder), as are source rows over
 * CRAZYPOD_PNG_MAX_ROW_BYTES. No gamma correction.
 */
#define CRAZYPOD_PNG_MAX_ROW_BYTES 8192
#define CRAZYPOD_PNG_MAX_OUTPUT_WIDTH 288
#define CRAZYPOD_PNG_MAX_OUTPUT_HEIGHT 160

/* Bytes of caller-provided workspace the decoder
 * needs (inflater state, two source rows, scaling
 * accumulators). Allocate it transiently (core_alloc)
 * and free it after the decode; nothing is retained. */
size_t crazypod_png_workspace_size(void);

/* Decode `path` fitted into max_width x max_height
 * (aspect kept, small images scaled up to the box like
 * the JPEG path) as RGB565 into `pixels`, which must
 * hold max_width * max_height entries. On success
 * width/height receive the fitted size. */
bool crazypod_png_decode(
    const char *path, uint16_t *pixels,
    int max_width, int max_height,
    int *width, int *height,
    void *workspace, size_t workspace_size);

#endif
