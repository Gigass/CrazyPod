#include "config.h"

#ifdef IPOD_6G

#include <stdint.h>
#include <string.h>

#include "button.h"
#include "kernel.h"
#include "lcd.h"
#include "string-extra.h"
#include "system.h"

#include "lvgl.h"

#include "crazypod_artwork.h"
#include "crazypod_coverflow.h"
#include "crazypod_coverflow_motion.h"
#include "crazypod_frameclock.h"
#include "crazypod_music.h"

#define FLOW_CACHE_SLOTS CRAZYPOD_COVERFLOW_ARTWORK_SLOTS
#define FLOW_PREFETCH_AHEAD 25
#define FLOW_PREFETCH_BEHIND 25
#define FLOW_PREFETCH_VISIBLE 6
#define FLOW_COVER_SIZE CRAZYPOD_COVERFLOW_ARTWORK_SIZE
/* Status bar widgets end at y = 23; during a 0 -> 90 deg turn a cover's
 * near corner peaks at y = 30.5 px (rest side walls sit at 37.2 px), and
 * the album caption starts at y = 180. */
#define FLOW_TOP 28
#define FLOW_BOTTOM 180
#ifdef HAVE_WHEEL_POSITION
#define FLOW_WHEEL_POSITIONS 96
/* Match Rockbox clickwheel untouch timeout so a 1-packet finger skip mid-spin
 * does not re-arm the fresh-touch dead band. */
#define FLOW_UNTOUCH_USEC 150000u
#endif
/* Minimum spacing between renders on hardware so panels without TE cannot
 * tight-spin while TE-locked panels hit every 66.9 Hz scan edge cleanly. */
#define FLOW_HW_MIN_FRAME_USEC 9000u
/* While covers move, the title and artist rows are presented at most this
 * often, in a frame of their own so the moving band never merges with them. */
#define FLOW_METADATA_TICKS ((HZ * 8 / 100) > 0 ? (HZ * 8 / 100) : 1)
#define FLOW_PREFETCH_TICKS ((HZ / 10) > 0 ? (HZ / 10) : 1)
/* Depth shading range on CrazyPod's dark floor: centre/near edge = 100% (64),
 * recessed far edges gently shade down to ~69% (44) for clear stack contrast. */
#define FLOW_SHADE_MIN_WEIGHT 44u
#define FLOW_SHADE_FULL_WEIGHT 64u
#define FLOW_SHADE_NEAR_HEIGHT 126
#define FLOW_SHADE_FAR_HEIGHT 72
/* Floor reflection falloff under each cover on the black background. */
#define FLOW_REFL_MIN_ROWS 8
#define FLOW_REFL_MAX_ROWS 16
#define FLOW_REFL_SEAM_WEIGHT 18u

struct flow_cache_entry {
    int album_index;
    const lv_image_dsc_t *image;
};

struct flow_dirty_rect {
    bool valid;
    int x1;
    int y1;
    int x2;
    int y2;
};

struct flow_face {
    const fb_data *source;
    int album_index;
    int width;
    int height;
    int32_t top0_q16;
    int32_t top_delta_q16;
    int32_t h0_q16;
    int32_t h1_q16;
    bool placeholder;
    bool linear;
};

struct flow_column {
    int32_t y0_q16;
    int32_t height_q16;
    int32_t t_q30;
    const struct flow_face *face;
};

static struct flow_cache_entry cache[FLOW_CACHE_SLOTS];
static struct crazypod_flow_visible visible_covers[CRAZYPOD_FLOW_MAX_VISIBLE];
static struct flow_face faces[CRAZYPOD_FLOW_MAX_VISIBLE];
static struct flow_column columns[LCD_WIDTH];
static bool flow_active;
static bool flow_dirty;
static bool prefetch_pending;
static bool prefetch_deep_pending;
static int selected_album;
static int metadata_album;
static struct crazypod_flow_motion motion;
static int flow_direction;
static int prefetched_visual_album;
static long last_prefetch;
static long last_input;
static long last_metadata_present;
static struct crazypod_frameclock render_clock;
#ifndef SIMULATOR
static uint32_t last_render_usec;
static uint32_t pending_present_seq;
static bool waiting_for_present;
#endif
static unsigned artwork_generation_seen;
static bool cache_initialized;
static bool wheel_input_suspended;
static bool compositing_suspended;
static bool wheel_tracking;
#ifdef HAVE_WHEEL_POSITION
static bool have_wheel_touch;
static uint32_t last_wheel_touch_usec;
#endif
static int wheel_position;
static int wheel_feedback_direction;
static bool first_present;
static struct flow_dirty_rect deferred_top;
static struct flow_dirty_rect deferred_bottom;
static void (*boost_cpu)(int ticks);

extern struct frame_buffer_t lcd_framebuffer_default;

static void reset_deferred_presents(void)
{
    memset(&deferred_top, 0, sizeof(deferred_top));
    memset(&deferred_bottom, 0, sizeof(deferred_bottom));
}

static void accumulate_dirty_rect(
    struct flow_dirty_rect *dirty,
    int x1, int y1, int x2, int y2)
{
    if(x1 > x2 || y1 > y2)
        return;
    if(!dirty->valid) {
        dirty->valid = true;
        dirty->x1 = x1;
        dirty->y1 = y1;
        dirty->x2 = x2;
        dirty->y2 = y2;
        return;
    }
    if(x1 < dirty->x1)
        dirty->x1 = x1;
    if(y1 < dirty->y1)
        dirty->y1 = y1;
    if(x2 > dirty->x2)
        dirty->x2 = x2;
    if(y2 > dirty->y2)
        dirty->y2 = y2;
}

static bool queue_dirty_present(struct flow_dirty_rect *dirty)
{
    if(!dirty->valid)
        return false;
    crazypod_present_queue_music_rect(
        dirty->x1, dirty->y1,
        dirty->x2 - dirty->x1 + 1,
        dirty->y2 - dirty->y1 + 1);
    dirty->valid = false;
    return true;
}

static bool queue_deferred_present(void)
{
    if(queue_dirty_present(&deferred_top))
        return true;
    return queue_dirty_present(&deferred_bottom);
}

void crazypod_coverflow_configure(void (*boost)(int ticks))
{
    boost_cpu = boost;
}

static fb_data *framebuffer(void)
{
    return (fb_data *)lcd_framebuffer_default.data;
}

static inline unsigned alpha_weight6(int alpha)
{
    if(alpha <= 0)
        return 0;
    if(alpha >= 255)
        return 64;
    return ((unsigned)alpha + 2u) >> 2;
}

static inline __attribute__((always_inline)) fb_data blend565_weight(
    fb_data foreground, fb_data background, unsigned foreground_weight)
{
    unsigned inverse;
    unsigned result;

    if(foreground_weight == 0)
        return background;
    if(foreground_weight >= 64)
        return foreground;
    /*
     * Use 6-bit weights. With a maximum weight sum of 64, the blue product
     * cannot carry into the red lane of the packed 0xf81f pair. The old
     * 8-bit multiply allowed exactly that and produced saturated blue noise.
     */
    inverse = 64u - foreground_weight;
    result =
        (((foreground & 0xf81f) * foreground_weight +
          (background & 0xf81f) * inverse) >> 6) & 0xf81f;
    result |=
        (((foreground & 0x07e0) * foreground_weight +
          (background & 0x07e0) * inverse) >> 6) & 0x07e0;
    return (fb_data)result;
}

static inline fb_data blend565(fb_data foreground, fb_data background,
                               int alpha)
{
    return blend565_weight(
        foreground, background, alpha_weight6(alpha));
}

static inline __attribute__((always_inline)) fb_data shade565_weight(
    fb_data color, unsigned weight)
{
    unsigned result;

    if(weight >= 64)
        return color;
    if(weight == 0)
        return LCD_BLACK;
    result = (((color & 0xf81f) * weight) >> 6) & 0xf81f;
    result |= (((color & 0x07e0) * weight) >> 6) & 0x07e0;
    return (fb_data)result;
}

/* Spread RGB565 into 32-bit lanes (0x07E0F81F: G in bits 21..26, R in 11..15,
 * B in 0..4) so 5-bit bilinear weights (0..32) never carry across channels. */
static inline __attribute__((always_inline)) uint32_t unpack_lanes(
    fb_data color)
{
    return ((uint32_t)color | ((uint32_t)color << 16)) & 0x07e0f81fu;
}

static inline __attribute__((always_inline)) fb_data pack_lanes(
    uint32_t lanes)
{
    return (fb_data)(lanes | (lanes >> 16));
}

static inline __attribute__((always_inline)) uint32_t lerp_lanes5(
    uint32_t a, uint32_t b, unsigned w5)
{
    if(w5 == 0)
        return a;
    if(w5 >= 32u)
        return b;
    return ((a * (32u - w5) + b * w5) >> 5) & 0x07e0f81fu;
}

static const lv_image_dsc_t *cached_image(int album_index)
{
    int i;

    for(i = 0; i < FLOW_CACHE_SLOTS; ++i) {
        if(cache[i].album_index == album_index)
            return cache[i].image;
    }
    return NULL;
}

static bool index_is_wanted(int index)
{
    int visual_album = motion.selected;

    return index >= visual_album - FLOW_PREFETCH_BEHIND &&
           index <= visual_album + FLOW_PREFETCH_AHEAD;
}

static struct flow_cache_entry *cache_entry_for(int album_index)
{
    int i;

    for(i = 0; i < FLOW_CACHE_SLOTS; ++i) {
        if(cache[i].album_index == album_index)
            return &cache[i];
    }
    return NULL;
}

static struct flow_cache_entry *cache_slot_for(int album_index)
{
    struct flow_cache_entry *farthest = NULL;
    int farthest_distance = -1;
    int visual_album = motion.selected;
    int i;

    for(i = 0; i < FLOW_CACHE_SLOTS; ++i) {
        int distance;

        if(cache[i].album_index < 0)
            return &cache[i];
        if(!index_is_wanted(cache[i].album_index))
            return &cache[i];
        distance = cache[i].album_index - visual_album;
        if(distance < 0)
            distance = -distance;
        if(distance > farthest_distance) {
            farthest = &cache[i];
            farthest_distance = distance;
        }
    }
    (void)album_index;
    return farthest;
}

static void append_prefetch_candidate(int *order, int *count,
                                      int candidate)
{
    int i;

    if(*count >= FLOW_CACHE_SLOTS)
        return;
    for(i = 0; i < *count; ++i) {
        if(order[i] == candidate)
            return;
    }
    order[(*count)++] = candidate;
}

static bool prefetch_covers(bool include_distant)
{
    int count = crazypod_music_album_count();
    int direction = flow_direction == 0 ? 1 : flow_direction;
    int visual_album = motion.selected;
    int order[FLOW_CACHE_SLOTS];
    int order_count = 0;
    int distance;
    int candidate_number;
    int maximum_distance = include_distant
        ? FLOW_PREFETCH_AHEAD : FLOW_PREFETCH_VISIBLE;
    bool complete = true;

    prefetched_visual_album = visual_album;

    append_prefetch_candidate(order, &order_count, visual_album);
    /*
     * Both visible sides must win over invisible directional look-ahead.
     * Direction only decides which side of an equal-distance pair goes first.
     */
    for(distance = 1; distance <= maximum_distance; ++distance) {
        int ahead = visual_album + direction * distance;
        int behind = visual_album - direction * distance;

        append_prefetch_candidate(order, &order_count, ahead);
        append_prefetch_candidate(order, &order_count, behind);
    }
    if(include_distant) {
        for(distance = maximum_distance + 1;
            distance <= FLOW_PREFETCH_BEHIND;
            ++distance) {
            int ahead = visual_album + direction * distance;
            int behind = visual_album - direction * distance;

            append_prefetch_candidate(order, &order_count, ahead);
            append_prefetch_candidate(order, &order_count, behind);
        }
    }
    for(candidate_number = 0;
        candidate_number < order_count;
        ++candidate_number) {
        int album_index = order[candidate_number];
        struct flow_cache_entry *entry;
        struct crazypod_track track;
        bool have_track;
        const lv_image_dsc_t *image;
        bool decode_allowed;
        int slot;

        if(album_index < 0 || album_index >= count)
            continue;
        entry = cache_entry_for(album_index);
        if(entry == NULL) {
            entry = cache_slot_for(album_index);
            if(entry == NULL)
                continue;
            entry->album_index = album_index;
            entry->image = NULL;
        }
        slot = (int)(entry - cache);
        have_track = crazypod_music_copy_album_track(
            album_index, 0, &track);
        /*
         * Visible covers may read/decode on demand. Distant look-ahead is
         * cache-only so an idle CoverFlow never walks and decodes the whole
         * surrounding window just to prepare off-screen albums.
         */
        decode_allowed = !include_distant ||
            candidate_number <= FLOW_PREFETCH_VISIBLE * 2;
        image = !have_track
            ? NULL
            : decode_allowed
                ? crazypod_artwork_load_priority(
                      slot, &track, FLOW_COVER_SIZE,
                      candidate_number)
                : crazypod_artwork_load_cached_priority(
                      slot, &track, FLOW_COVER_SIZE,
                      candidate_number);
        if(image == NULL)
            entry->image = NULL;
        if(have_track && image == NULL &&
           crazypod_artwork_state(slot, &track, FLOW_COVER_SIZE) ==
               CRAZYPOD_ARTWORK_PENDING)
            complete = false;
        if(image != NULL && entry->image != image) {
            entry->image = image;
            flow_dirty = true;
        }
    }
    return complete;
}

static void reset_cache(void)
{
    int i;

    for(i = 0; i < FLOW_CACHE_SLOTS; ++i) {
        cache[i].album_index = -1;
        cache[i].image = NULL;
    }
    cache_initialized = true;
}

static fb_data placeholder_sample(int album_index, int x, int y,
                                  int width, int height)
{
    int base = 28 + ((unsigned)album_index & 3) * 4;
    int gradient;
    int dx;
    int dy;
    int radius_squared;
    int outer_radius = width * 27 / 100;
    int inner_radius = width * 8 / 100;
    fb_data color;

    if(x < 0)
        x = 0;
    if(x >= width)
        x = width - 1;
    if(y < 0)
        y = 0;
    if(y >= height)
        y = height - 1;
    dx = x - width / 2;
    dy = y - height / 2;
    radius_squared = dx * dx + dy * dy;
    gradient = 188 + (y * 52 >> 7);
    color = LCD_RGBPACK(base * gradient >> 8,
                        base * gradient >> 8,
                        (base + 2) * gradient >> 8);
    if(x < 3 || x >= width - 3 || y < 3 || y >= height - 3)
        return blend565(LCD_RGBPACK(245, 245, 248), color, 104);
    if(radius_squared <= outer_radius * outer_radius) {
        fb_data disc = LCD_RGBPACK(24, 24, 30);

        if(radius_squared <= inner_radius * inner_radius)
            disc = LCD_RGBPACK(222, 222, 228);
        return blend565(disc, color, 218);
    }
    return color;
}

static inline fb_data sample_face_row(
    const struct flow_face *face, int u0, int u1, unsigned u_w5, int sy)
{
    const fb_data *row;

    if(sy < 0)
        sy = 0;
    else if(sy >= face->height)
        sy = face->height - 1;
    if(face->placeholder)
        return placeholder_sample(
            face->album_index, u0, sy, face->width, face->height);
    row = face->source + sy * face->width;
    if(!face->linear || u_w5 == 0 || u0 == u1)
        return row[u0];
    return pack_lanes(lerp_lanes5(
        unpack_lanes(row[u0]), unpack_lanes(row[u1]), u_w5));
}

static inline unsigned column_shade_weight(int32_t height_q16)
{
    int height_px = height_q16 >> 16;

    if(height_px >= FLOW_SHADE_NEAR_HEIGHT)
        return FLOW_SHADE_FULL_WEIGHT;
    if(height_px <= FLOW_SHADE_FAR_HEIGHT)
        return FLOW_SHADE_MIN_WEIGHT;
    return FLOW_SHADE_MIN_WEIGHT +
        (unsigned)((height_px - FLOW_SHADE_FAR_HEIGHT) *
                   (int)(FLOW_SHADE_FULL_WEIGHT - FLOW_SHADE_MIN_WEIGHT)) /
        (unsigned)(FLOW_SHADE_NEAR_HEIGHT - FLOW_SHADE_FAR_HEIGHT);
}

static void submit_cover_columns(
    const struct crazypod_flow_visible *visible, int slot)
{
    struct crazypod_flow_edge edge[2];
    struct flow_face *face = &faces[slot];
    const lv_image_dsc_t *image;
    int32_t x0;
    int32_t x1;
    int edge0;
    int edge1;
    bool reversed;
    int32_t left_q16;
    int32_t width_q16;
    int first;
    int end;
    int32_t offset_q16;
    int32_t t;
    int32_t dt;
    int32_t h0;
    int32_t h1;
    int32_t top0;
    int32_t top_delta;
    int px;

    crazypod_flow_motion_project(visible->pose, edge);
    x0 = edge[0].x;
    x1 = edge[1].x;
    edge0 = (x0 + 32767) >> 16;
    edge1 = (x1 + 32767) >> 16;
    reversed = x0 > x1;
    left_q16 = reversed ? x1 : x0;
    width_q16 = reversed ? (x0 - x1) : (x1 - x0);
    first = reversed ? edge1 : edge0;
    end = reversed ? edge0 : edge1;
    if(first < 0)
        first = 0;
    if(end > LCD_WIDTH)
        end = LCD_WIDTH;
    if(first >= end || width_q16 <= 0)
        return;

    h0 = edge[0].bottom - edge[0].top;
    h1 = edge[1].bottom - edge[1].top;
    if(h0 <= 0 && h1 <= 0)
        return;
    top0 = edge[0].top;
    top_delta = edge[1].top - edge[0].top;

    image = cached_image(visible->album);
    if(image == NULL || image->header.cf != LV_COLOR_FORMAT_RGB565 ||
       image->header.w <= 0 || image->header.h <= 0) {
        face->source = NULL;
        face->width = FLOW_COVER_SIZE;
        face->height = FLOW_COVER_SIZE;
        face->placeholder = true;
    }
    else {
        face->source = (const fb_data *)image->data;
        face->width = image->header.w;
        face->height = image->header.h;
        face->placeholder = false;
    }
    face->album_index = visible->album;
    face->top0_q16 = top0;
    face->top_delta_q16 = top_delta;
    face->h0_q16 = h0;
    face->h1_q16 = h1;
    face->linear = visible->linear;

    offset_q16 = (first << 16) + 32768 - left_q16;
    if(offset_q16 < 0)
        offset_q16 = 0;
    else if(offset_q16 > width_q16)
        offset_q16 = width_q16;
    t = (int32_t)(((int64_t)offset_q16 << 30) / width_q16);
    dt = (end - first > 1)
        ? (int32_t)((1LL << 46) / width_q16)
        : 0;
    if(reversed) {
        t = (1 << 30) - t;
        dt = -dt;
    }

    for(px = first; px < end; ++px, t += dt) {
        int32_t tc = t;
        int32_t h_q16;

        if(tc < 0)
            tc = 0;
        else if(tc > (1 << 30))
            tc = 1 << 30;
        h_q16 = h0 + (int32_t)(((int64_t)(h1 - h0) * tc) >> 30);
        if(h_q16 <= 0)
            continue;
        /* All covers share y = -9 and half-extent 35, so a taller projected
         * column is strictly closer to the camera and vertically covers every
         * farther cover at this screen column. */
        if(h_q16 >= columns[px].height_q16) {
            columns[px].height_q16 = h_q16;
            columns[px].y0_q16 =
                top0 + (int32_t)(((int64_t)top_delta * tc) >> 30);
            columns[px].t_q30 = tc;
            columns[px].face = face;
        }
    }
}

static void draw_column(fb_data *pixels, int px)
{
    const struct flow_column *col = &columns[px];
    const struct flow_face *face = col->face;
    fb_data *dst = pixels + FLOW_TOP * LCD_WIDTH + px;
    int py = FLOW_TOP;
    int src_w;
    int src_h;
    int64_t u_num_q16;
    int u0;
    int u1;
    unsigned u_w5;
    int32_t y0_q16;
    int32_t y1_q16;
    int32_t v_step_q16;
    int top_edge;
    int bot_edge;
    int first_row;
    int last_row;
    unsigned shade_w6;
    int refl_rows;
    int r;

    if(face == NULL || col->height_q16 <= 0) {
        for(; py < FLOW_BOTTOM; ++py, dst += LCD_WIDTH)
            *dst = LCD_BLACK;
        return;
    }

    src_w = face->width;
    src_h = face->height;
    /* Perspective-correct horizontal texel coordinate: u = (t * h1) / h(t). */
    u_num_q16 = ((int64_t)face->h1_q16 * col->t_q30) >> 30;
    if(face->linear && !face->placeholder) {
        int32_t u_q5 =
            (int32_t)((u_num_q16 * (int64_t)src_w * 32) / col->height_q16) -
            16;
        int32_t max_u_q5 = (src_w - 1) * 32;

        if(u_q5 < 0)
            u_q5 = 0;
        else if(u_q5 > max_u_q5)
            u_q5 = max_u_q5;
        u0 = u_q5 >> 5;
        u_w5 = (unsigned)(u_q5 & 31);
        u1 = u0 + 1 < src_w ? u0 + 1 : u0;
    }
    else {
        u0 = (int)((u_num_q16 * (int64_t)src_w) / col->height_q16);
        if(u0 < 0)
            u0 = 0;
        else if(u0 >= src_w)
            u0 = src_w - 1;
        u1 = u0;
        u_w5 = 0;
    }

    v_step_q16 = (int32_t)(((int64_t)src_h << 32) / col->height_q16);
    if(v_step_q16 < 1)
        v_step_q16 = 1;
    shade_w6 = column_shade_weight(col->height_q16);

    y0_q16 = col->y0_q16;
    y1_q16 = y0_q16 + col->height_q16;
    top_edge = y0_q16 >> 16;
    bot_edge = y1_q16 >> 16;

    /* Background above the cover silhouette. */
    {
        int bg_end = top_edge < FLOW_BOTTOM ? top_edge : FLOW_BOTTOM;

        while(py < bg_end) {
            *dst = LCD_BLACK;
            dst += LCD_WIDTH;
            ++py;
        }
    }

    /* Anti-aliased top edge row. */
    if(top_edge >= FLOW_TOP && top_edge < FLOW_BOTTOM) {
        unsigned cov = (unsigned)(65536 - (y0_q16 & 65535));
        unsigned w6 = (((cov + 512u) >> 10) * shade_w6) >> 6;
        fb_data color = sample_face_row(face, u0, u1, u_w5, 0);

        *dst = shade565_weight(color, w6);
        dst += LCD_WIDTH;
        ++py;
    }

    /* Opaque interior rows of the cover. */
    first_row = py;
    last_row = bot_edge < FLOW_BOTTOM ? bot_edge : FLOW_BOTTOM;
    if(first_row < last_row) {
        int32_t v_q16 = (int32_t)(
            ((int64_t)((first_row << 16) + 32768 - y0_q16) * v_step_q16) >>
            16);

        if(face->placeholder) {
            for(; py < last_row; ++py, dst += LCD_WIDTH, v_q16 += v_step_q16) {
                int sy = v_q16 >> 16;
                fb_data color = placeholder_sample(
                    face->album_index, u0, sy, src_w, src_h);

                *dst = shade_w6 >= 64u
                    ? color : shade565_weight(color, shade_w6);
            }
        }
        else if(!face->linear) {
            const fb_data *src_col = face->source + u0;

            if(shade_w6 >= 64u) {
                for(; py < last_row;
                    ++py, dst += LCD_WIDTH, v_q16 += v_step_q16) {
                    int sy = v_q16 >> 16;

                    if(sy < 0)
                        sy = 0;
                    else if(sy >= src_h)
                        sy = src_h - 1;
                    *dst = src_col[sy * src_w];
                }
            }
            else {
                for(; py < last_row;
                    ++py, dst += LCD_WIDTH, v_q16 += v_step_q16) {
                    int sy = v_q16 >> 16;

                    if(sy < 0)
                        sy = 0;
                    else if(sy >= src_h)
                        sy = src_h - 1;
                    *dst = shade565_weight(src_col[sy * src_w], shade_w6);
                }
            }
        }
        else {
            int32_t max_v = (src_h - 1) << 16;

            for(; py < last_row; ++py, dst += LCD_WIDTH, v_q16 += v_step_q16) {
                int32_t v_lin = v_q16 - 32768;
                int sy0;
                int sy1;
                unsigned v_w5;
                uint32_t c0;
                uint32_t c1;
                fb_data color;

                if(v_lin <= 0) {
                    sy0 = 0;
                    sy1 = 0;
                    v_w5 = 0;
                }
                else if(v_lin >= max_v) {
                    sy0 = src_h - 1;
                    sy1 = src_h - 1;
                    v_w5 = 0;
                }
                else {
                    sy0 = v_lin >> 16;
                    sy1 = sy0 + 1;
                    v_w5 = (unsigned)((v_lin >> 11) & 31);
                }
                c0 = unpack_lanes(face->source[sy0 * src_w + u0]);
                if(u_w5 != 0 && u0 != u1)
                    c0 = lerp_lanes5(
                        c0, unpack_lanes(face->source[sy0 * src_w + u1]),
                        u_w5);
                if(v_w5 != 0 && sy0 != sy1) {
                    c1 = unpack_lanes(face->source[sy1 * src_w + u0]);
                    if(u_w5 != 0 && u0 != u1)
                        c1 = lerp_lanes5(
                            c1,
                            unpack_lanes(face->source[sy1 * src_w + u1]),
                            u_w5);
                    c0 = lerp_lanes5(c0, c1, v_w5);
                }
                color = pack_lanes(c0);
                *dst = shade_w6 >= 64u
                    ? color : shade565_weight(color, shade_w6);
            }
        }
    }

    /* Anti-aliased bottom cover/reflection seam row. */
    if(py == bot_edge && bot_edge >= FLOW_TOP && bot_edge < FLOW_BOTTOM) {
        unsigned bot_cov = (unsigned)(y1_q16 & 65535);
        unsigned cover_w6 = (bot_cov + 512u) >> 10;
        unsigned seam_w6 = cover_w6 +
            (((64u - cover_w6) * FLOW_REFL_SEAM_WEIGHT) >> 6);
        unsigned w6 = (seam_w6 * shade_w6) >> 6;
        fb_data color = sample_face_row(face, u0, u1, u_w5, src_h - 1);

        *dst = shade565_weight(color, w6);
        dst += LCD_WIDTH;
        ++py;
    }

    /* Mirrored dark-glass floor reflection fading to black above captions. */
    refl_rows = (col->height_q16 >> 16) / 6;
    if(refl_rows < FLOW_REFL_MIN_ROWS)
        refl_rows = FLOW_REFL_MIN_ROWS;
    else if(refl_rows > FLOW_REFL_MAX_ROWS)
        refl_rows = FLOW_REFL_MAX_ROWS;
    for(r = 0; r < refl_rows && py < FLOW_BOTTOM; ++r) {
        int target_py = bot_edge + 1 + r;

        if(target_py < py)
            continue;
        while(py < target_py && py < FLOW_BOTTOM) {
            *dst = LCD_BLACK;
            dst += LCD_WIDTH;
            ++py;
        }
        if(py >= FLOW_BOTTOM)
            break;
        {
            unsigned rem = (unsigned)(refl_rows - r);
            unsigned refl_w6 =
                (FLOW_REFL_SEAM_WEIGHT * rem * rem) /
                (unsigned)(refl_rows * refl_rows);
            unsigned w6 = (refl_w6 * shade_w6) >> 6;
            int32_t v_refl =
                ((src_h << 16) - 32768) - (r + 1) * v_step_q16;
            int sy = v_refl >> 16;

            if(w6 == 0)
                break;
            *dst = shade565_weight(
                sample_face_row(face, u0, u1, u_w5, sy), w6);
            dst += LCD_WIDTH;
            ++py;
        }
    }

    /* Background below the reflection down to the caption top. */
    while(py < FLOW_BOTTOM) {
        *dst = LCD_BLACK;
        dst += LCD_WIDTH;
        ++py;
    }
}

static void render_flow(uint32_t now_usec)
{
    uint32_t render_started_us = crazypod_monotonic_usec();
    fb_data *pixels = framebuffer();
    int visible_count;
    int i;
    int px;

    memset(columns, 0, sizeof(columns));
    visible_count = crazypod_flow_motion_sample(
        &motion, now_usec, visible_covers);
    for(i = 0; i < visible_count; ++i)
        submit_cover_columns(&visible_covers[i], i);
    for(px = 0; px < LCD_WIDTH; ++px)
        draw_column(pixels, px);

    /* Initialize the route once, then keep motion DMA inside the native
     * CoverFlow band. LVGL dirt outside this band is drained separately. */
    if(first_present) {
        crazypod_present_queue_full();
        first_present = false;
        reset_deferred_presents();
    }
    else
        crazypod_present_queue_music_rect(
            0, FLOW_TOP, LCD_WIDTH, FLOW_BOTTOM - FLOW_TOP);
#ifndef SIMULATOR
    last_render_usec = render_started_us;
    pending_present_seq = crazypod_present_sequence();
    waiting_for_present = true;
#endif
    crazypod_present_note_render(
        CRAZYPOD_RENDER_MUSIC,
        crazypod_monotonic_usec() - render_started_us);
}

static void apply_scroll_feedback(
    int applied, long now, bool emit_wheel_feedback)
{
    int direction = applied < 0 ? -1 : 1;

    flow_direction = direction;
    selected_album = motion.selected;
    metadata_album = motion.selected;
    wheel_feedback_direction = emit_wheel_feedback ? direction : 0;
    last_input = now;
    flow_dirty = true;
    prefetch_pending = true;
    prefetch_deep_pending = true;
    last_prefetch = 0;
}

void crazypod_coverflow_enter(int selected)
{
    int count = crazypod_music_album_count();
    uint32_t now_usec;

    if(count <= 0)
        return;
    if(selected < 0)
        selected = 0;
    if(selected >= count)
        selected = count - 1;
    if(!cache_initialized)
        reset_cache();
    now_usec = crazypod_monotonic_usec();
    selected_album = selected;
    metadata_album = selected;
    crazypod_flow_motion_reset(&motion, count, selected, now_usec);
    flow_direction = 1;
    prefetched_visual_album = -1;
    last_prefetch = current_tick;
    last_input = current_tick;
    last_metadata_present = current_tick;
    crazypod_frameclock_reset(&render_clock, current_tick);
#ifndef SIMULATOR
    last_render_usec = now_usec - FLOW_HW_MIN_FRAME_USEC;
    waiting_for_present = false;
#endif
    artwork_generation_seen = crazypod_artwork_generation();
    wheel_input_suspended = false;
    compositing_suspended = false;
    wheel_tracking = false;
#ifdef HAVE_WHEEL_POSITION
    have_wheel_touch = false;
    last_wheel_touch_usec = now_usec;
#endif
    wheel_position = -1;
    wheel_feedback_direction = 0;
    first_present = true;
    reset_deferred_presents();
    flow_active = true;
    flow_dirty = true;
    prefetch_pending = !prefetch_covers(false);
    prefetch_deep_pending = true;
#ifdef HAVE_WHEEL_POSITION
    wheel_send_events(false);
#endif
}

bool crazypod_coverflow_warm(int selected)
{
    int count = crazypod_music_album_count();
    bool complete;

    if(count <= 0 || flow_active)
        return count <= 0;
    if(selected < 0)
        selected = 0;
    if(selected >= count)
        selected = count - 1;
    if(!cache_initialized)
        reset_cache();
    selected_album = selected;
    metadata_album = selected;
    crazypod_flow_motion_reset(
        &motion, count, selected, crazypod_monotonic_usec());
    flow_direction = 1;
    prefetched_visual_album = -1;
    complete = prefetch_covers(false);
    prefetch_deep_pending = true;
    last_prefetch = current_tick;
    return complete;
}

void crazypod_coverflow_leave(void)
{
    flow_active = false;
    metadata_album = -1;
    motion.phase = CRAZYPOD_FLOW_IDLE;
    wheel_input_suspended = false;
    compositing_suspended = false;
    wheel_tracking = false;
#ifdef HAVE_WHEEL_POSITION
    have_wheel_touch = false;
#endif
    wheel_position = -1;
    wheel_feedback_direction = 0;
    first_present = false;
#ifndef SIMULATOR
    waiting_for_present = false;
#endif
    reset_deferred_presents();
    prefetch_pending = false;
    prefetch_deep_pending = false;
#ifdef HAVE_WHEEL_POSITION
    wheel_send_events(true);
#endif
}

bool crazypod_coverflow_active(void)
{
    return flow_active;
}

bool crazypod_coverflow_compositing_active(void)
{
    return flow_active && !compositing_suspended;
}

bool crazypod_coverflow_motion_active(void)
{
    return crazypod_coverflow_compositing_active() &&
        !wheel_input_suspended &&
        (flow_dirty || wheel_tracking ||
         deferred_top.valid || deferred_bottom.valid ||
         crazypod_flow_motion_animating(
             &motion, crazypod_monotonic_usec()));
}

void crazypod_coverflow_set_compositing_suspended(bool suspended)
{
    if(!flow_active || compositing_suspended == suspended)
        return;
    compositing_suspended = suspended;
    reset_deferred_presents();
    if(suspended)
        return;

    /* LVGL owned the framebuffer while a modal surface was visible. Rebuild
     * the complete route before returning to native band-only presents. */
    first_present = true;
    flow_dirty = true;
    crazypod_frameclock_reset(&render_clock, current_tick);
#ifndef SIMULATOR
    waiting_for_present = false;
#endif
}

void crazypod_coverflow_set_input_suspended(bool suspended)
{
    int album_index;
    uint32_t now_usec;

    if(!flow_active || wheel_input_suspended == suspended)
        return;
    wheel_input_suspended = suspended;
    wheel_tracking = false;
#ifdef HAVE_WHEEL_POSITION
    have_wheel_touch = false;
#endif
    wheel_position = -1;
    wheel_feedback_direction = 0;
    last_input = current_tick;
    now_usec = crazypod_monotonic_usec();
    if(suspended) {
        album_index = crazypod_coverflow_center_album();
        selected_album = album_index;
        metadata_album = album_index;
        crazypod_flow_motion_reset(
            &motion, crazypod_music_album_count(), album_index, now_usec);
        flow_dirty = true;
    }
    else {
        /* The lock screen replaces every panel row. Rebuild the complete
         * album-flow route once before returning to partial TE updates. */
        first_present = true;
        reset_deferred_presents();
        flow_dirty = true;
#ifndef SIMULATOR
        waiting_for_present = false;
#endif
    }
#ifdef HAVE_WHEEL_POSITION
    /*
     * CoverFlow normally consumes absolute wheel position directly. The lock
     * screen consumes Rockbox queue events, so hand wheel ownership back while
     * locked and reclaim it only after the unlock transition completes.
     */
    wheel_send_events(suspended);
#endif
}

int crazypod_coverflow_step(int direction)
{
    int count = crazypod_music_album_count();
    uint32_t now_usec;
    int applied;

    if(count <= 0 || direction == 0)
        return selected_album;
    /* Discrete steps come from remote buttons or the simulator. Physical
     * click-wheel motion is sampled directly by sample_wheel_position(). */
    now_usec = crazypod_monotonic_usec();
    crazypod_flow_motion_set_count(&motion, count, now_usec);
    applied = crazypod_flow_motion_scroll(&motion, direction, now_usec);
    if(applied == 0)
        return selected_album;

    wheel_tracking = false;
    wheel_position = -1;
    apply_scroll_feedback(applied, current_tick, false);
    return selected_album;
}

int crazypod_coverflow_center_album(void)
{
    int count = crazypod_music_album_count();
    int album_index = motion.selected;

    if(album_index < 0)
        album_index = 0;
    if(album_index >= count)
        album_index = count > 0 ? count - 1 : 0;
    return album_index;
}

int crazypod_coverflow_selected_album(void)
{
    return metadata_album;
}

int crazypod_coverflow_take_wheel_feedback(void)
{
    int direction = wheel_feedback_direction;

    wheel_feedback_direction = 0;
    return direction;
}

static void sample_wheel_position(long now, uint32_t now_usec)
{
#ifdef HAVE_WHEEL_POSITION
    int current = wheel_status();
    bool touched = wheel_touch_status();

    if(touched) {
        if(!wheel_tracking) {
            wheel_tracking = true;
            wheel_position = current >= 0
                ? current % FLOW_WHEEL_POSITIONS : -1;
            if(!have_wheel_touch ||
               (now_usec - last_wheel_touch_usec) >= FLOW_UNTOUCH_USEC)
                crazypod_flow_motion_touch(&motion);
            have_wheel_touch = true;
        }
        else if(current >= 0) {
            current %= FLOW_WHEEL_POSITIONS;
            if(wheel_position < 0)
                wheel_position = current;
            else {
                int delta = current - wheel_position;

                if(delta < -FLOW_WHEEL_POSITIONS / 2)
                    delta += FLOW_WHEEL_POSITIONS;
                else if(delta > FLOW_WHEEL_POSITIONS / 2)
                    delta -= FLOW_WHEEL_POSITIONS;
                wheel_position = current;
                if(delta != 0) {
                    int applied = crazypod_flow_motion_wheel(
                        &motion, now_usec, delta);

                    if(applied != 0)
                        apply_scroll_feedback(applied, now, true);
                }
            }
        }
        last_wheel_touch_usec = now_usec;
        last_input = now;
        return;
    }
    if(wheel_tracking) {
        wheel_tracking = false;
        wheel_position = -1;
        last_wheel_touch_usec = now_usec;
        last_input = now;
    }
#else
    (void)now;
    (void)now_usec;
#endif
}

void crazypod_coverflow_invalidate(void)
{
    if(flow_active)
        flow_dirty = true;
}

void crazypod_coverflow_capture_flush(
    int x, int y, int width, int height)
{
    int x2;
    int y2;

    if(!flow_active || width <= 0 || height <= 0)
        return;
    x2 = x + width - 1;
    y2 = y + height - 1;
    if(x < 0)
        x = 0;
    if(y < 0)
        y = 0;
    if(x2 >= LCD_WIDTH)
        x2 = LCD_WIDTH - 1;
    if(y2 >= LCD_HEIGHT)
        y2 = LCD_HEIGHT - 1;
    if(x > x2 || y > y2)
        return;

    if(y < FLOW_TOP)
        accumulate_dirty_rect(
            &deferred_top, x, y, x2,
            y2 < FLOW_TOP ? y2 : FLOW_TOP - 1);
    if(y2 >= FLOW_BOTTOM)
        accumulate_dirty_rect(
            &deferred_bottom, x,
            y > FLOW_BOTTOM ? y : FLOW_BOTTOM,
            x2, y2);
    if(y < FLOW_BOTTOM && y2 >= FLOW_TOP)
        flow_dirty = true;
}

static bool coverflow_frame_due(long now, uint32_t now_usec)
{
#ifdef SIMULATOR
    (void)now_usec;
    return crazypod_frameclock_due(&render_clock, now);
#else
    (void)now;
    if(waiting_for_present) {
        if(crazypod_present_sequence() == pending_present_seq)
            return false;
        waiting_for_present = false;
    }
    return (now_usec - last_render_usec) >= FLOW_HW_MIN_FRAME_USEC;
#endif
}

static void schedule_next_frame(long now)
{
#ifdef SIMULATOR
    crazypod_frameclock_schedule_next(&render_clock, now);
#else
    (void)now;
#endif
}

void crazypod_coverflow_tick(void)
{
    bool animating;
    bool frame_due;
    int count;
    unsigned artwork_generation;
    uint32_t now_usec;

    if(!crazypod_coverflow_compositing_active())
        return;
    now_usec = crazypod_monotonic_usec();
    count = crazypod_music_album_count();
    crazypod_flow_motion_set_count(&motion, count, now_usec);
    if(!wheel_input_suspended)
        sample_wheel_position(current_tick, now_usec);
    if(crazypod_flow_motion_settle_if_done(&motion, now_usec))
        flow_dirty = true;
    selected_album = motion.selected;
    metadata_album = motion.selected;
    animating = crazypod_flow_motion_animating(&motion, now_usec);
    if(crazypod_coverflow_motion_active() && boost_cpu != NULL)
        boost_cpu(HZ / 10 > 0 ? HZ / 10 : 1);
    frame_due = coverflow_frame_due(current_tick, now_usec);

    artwork_generation = crazypod_artwork_generation();
    if(artwork_generation != artwork_generation_seen) {
        artwork_generation_seen = artwork_generation;
        prefetch_pending = true;
        last_prefetch = 0;
    }
    if(motion.selected != prefetched_visual_album) {
        prefetch_pending = true;
        prefetch_deep_pending = true;
        last_prefetch = 0;
    }
    if(prefetch_pending &&
       (last_prefetch == 0 ||
        current_tick - last_prefetch >= FLOW_PREFETCH_TICKS)) {
        prefetch_pending = !prefetch_covers(false);
        last_prefetch = current_tick;
    }
    /* Keep distant cache work out of active scrolling. The visible window
     * above remains active so newly approaching covers decode promptly. */
    if(!prefetch_pending && prefetch_deep_pending &&
       !wheel_tracking && !animating &&
       current_tick - last_input >= FLOW_PREFETCH_TICKS) {
        prefetch_deep_pending = !prefetch_covers(true);
        last_prefetch = current_tick;
    }
    if(frame_due && (flow_dirty || animating)) {
        if(animating && !flow_dirty &&
           (deferred_top.valid || deferred_bottom.valid) &&
           !TIME_BEFORE(current_tick,
                        last_metadata_present + FLOW_METADATA_TICKS) &&
           queue_deferred_present()) {
            last_metadata_present = current_tick;
#ifndef SIMULATOR
            last_render_usec = now_usec;
            pending_present_seq = crazypod_present_sequence();
            waiting_for_present = true;
#endif
            schedule_next_frame(current_tick);
        }
        else {
            render_flow(now_usec);
            schedule_next_frame(current_tick);
            flow_dirty = false;
        }
    }
    else if(frame_due && !animating && queue_deferred_present()) {
        last_metadata_present = current_tick;
#ifndef SIMULATOR
        last_render_usec = now_usec;
        pending_present_seq = crazypod_present_sequence();
        waiting_for_present = true;
#endif
        schedule_next_frame(current_tick);
    }
}

#endif
