#include "config.h"

#ifdef IPOD_6G

#include <string.h>

#include "kernel.h"
#include "lcd.h"
#include "system.h"

#include "crazypod_frameclock.h"

#ifndef SIMULATOR
#include "lcd-s5l8702.h"
#endif

#ifdef SIMULATOR
#include "crc32.h"

extern struct frame_buffer_t lcd_framebuffer_default;
#endif

#define PRESENT_DEFERRED_SLOTS 2
#define PRESENT_MERGE_MAX_GAP_ROWS 32

struct present_rect {
    bool valid;
    int x1;
    int y1;
    int x2;
    int y2;
};

static struct crazypod_frameclock present_clock;
static bool present_initialized;
static bool home_interaction_active;
static bool last_sync_failed;
static bool present_pending;
static int present_x1;
static int present_y1;
static int present_x2;
static int present_y2;
enum present_sync_mode {
    PRESENT_SYNC_NONE = 0,
    PRESENT_SYNC_HOME,
    PRESENT_SYNC_MUSIC,
};
static enum present_sync_mode present_sync;
static struct present_rect deferred_presents[PRESENT_DEFERRED_SLOTS];
static uint32_t present_sequence;
static long present_tick;
static struct crazypod_present_diagnostics present_diagnostics;
#ifdef SIMULATOR
static uint32_t simulator_present_crc;
#endif

void crazypod_frameclock_reset(struct crazypod_frameclock *clock, long now)
{
    clock->next_tick = now;
    clock->tick_error = 0;
}

bool crazypod_frameclock_due(const struct crazypod_frameclock *clock, long now)
{
    return !TIME_BEFORE(now, clock->next_tick);
}

void crazypod_frameclock_schedule_next(struct crazypod_frameclock *clock,
                                       long now)
{
    do {
        int interval = HZ / CRAZYPOD_TARGET_FPS;

        clock->tick_error += HZ % CRAZYPOD_TARGET_FPS;
        if(clock->tick_error >= CRAZYPOD_TARGET_FPS) {
            ++interval;
            clock->tick_error -= CRAZYPOD_TARGET_FPS;
        }
        if(interval < 1)
            interval = 1;
        clock->next_tick += interval;
    } while(!TIME_BEFORE(now, clock->next_tick));
}

uint32_t crazypod_monotonic_usec(void)
{
#ifdef SIMULATOR
    return (uint32_t)(((uint64_t)(uint32_t)current_tick * 1000000u) / HZ);
#else
    return (uint32_t)USEC_TIMER;
#endif
}

static void clear_deferred_presents(void)
{
    int i;

    for(i = 0; i < PRESENT_DEFERRED_SLOTS; ++i)
        deferred_presents[i].valid = false;
}

static bool has_deferred_present(void)
{
    int i;

    for(i = 0; i < PRESENT_DEFERRED_SLOTS; ++i) {
        if(deferred_presents[i].valid)
            return true;
    }
    return false;
}

static bool is_full_rect(int x1, int y1, int x2, int y2)
{
    return x1 == 0 && y1 == 0 &&
        x2 == LCD_WIDTH - 1 && y2 == LCD_HEIGHT - 1;
}

static bool rects_vertically_close(
    int a_y1, int a_y2, int b_y1, int b_y2)
{
    return a_y2 + PRESENT_MERGE_MAX_GAP_ROWS >= b_y1 &&
        b_y2 + PRESENT_MERGE_MAX_GAP_ROWS >= a_y1;
}

static int rect_vertical_gap(
    int a_y1, int a_y2, int b_y1, int b_y2)
{
    if(b_y1 > a_y2)
        return b_y1 - a_y2;
    if(a_y1 > b_y2)
        return a_y1 - b_y2;
    return 0;
}

static void merge_into_rect(
    struct present_rect *slot, int x1, int y1, int x2, int y2)
{
    if(!slot->valid) {
        slot->x1 = x1;
        slot->y1 = y1;
        slot->x2 = x2;
        slot->y2 = y2;
        slot->valid = true;
        return;
    }
    if(x1 < slot->x1)
        slot->x1 = x1;
    if(y1 < slot->y1)
        slot->y1 = y1;
    if(x2 > slot->x2)
        slot->x2 = x2;
    if(y2 > slot->y2)
        slot->y2 = y2;
}

void crazypod_present_init(long now)
{
    crazypod_frameclock_reset(&present_clock, now);
    present_initialized = true;
    home_interaction_active = false;
    last_sync_failed = false;
    present_pending = false;
    present_sync = PRESENT_SYNC_NONE;
    clear_deferred_presents();
    memset(&present_diagnostics, 0, sizeof(present_diagnostics));
}

void crazypod_present_set_home_interaction(bool active)
{
    home_interaction_active = active;
}

static void set_present_rect(
    int x1, int y1, int x2, int y2,
    enum present_sync_mode sync)
{
    present_x1 = x1;
    present_y1 = y1;
    present_x2 = x2;
    present_y2 = y2;
    present_sync = sync;
    present_pending = true;
}

static void merge_deferred_present_rect(
    int x1, int y1, int x2, int y2)
{
    int i;
    int closest_index = 0;
    int closest_gap;

    if(is_full_rect(x1, y1, x2, y2)) {
        deferred_presents[0].valid = true;
        deferred_presents[0].x1 = x1;
        deferred_presents[0].y1 = y1;
        deferred_presents[0].x2 = x2;
        deferred_presents[0].y2 = y2;
        for(i = 1; i < PRESENT_DEFERRED_SLOTS; ++i)
            deferred_presents[i].valid = false;
        return;
    }
    if(deferred_presents[0].valid &&
       is_full_rect(
           deferred_presents[0].x1, deferred_presents[0].y1,
           deferred_presents[0].x2, deferred_presents[0].y2))
        return;

    for(i = 0; i < PRESENT_DEFERRED_SLOTS; ++i) {
        if(!deferred_presents[i].valid)
            continue;
        if(rects_vertically_close(
               deferred_presents[i].y1, deferred_presents[i].y2,
               y1, y2)) {
            merge_into_rect(&deferred_presents[i], x1, y1, x2, y2);
            if(PRESENT_DEFERRED_SLOTS == 2 &&
               deferred_presents[0].valid &&
               deferred_presents[1].valid &&
               rects_vertically_close(
                   deferred_presents[0].y1, deferred_presents[0].y2,
                   deferred_presents[1].y1, deferred_presents[1].y2)) {
                merge_into_rect(
                    &deferred_presents[0],
                    deferred_presents[1].x1, deferred_presents[1].y1,
                    deferred_presents[1].x2, deferred_presents[1].y2);
                deferred_presents[1].valid = false;
            }
            return;
        }
    }
    for(i = 0; i < PRESENT_DEFERRED_SLOTS; ++i) {
        if(!deferred_presents[i].valid) {
            merge_into_rect(&deferred_presents[i], x1, y1, x2, y2);
            return;
        }
    }

    closest_gap = rect_vertical_gap(
        deferred_presents[0].y1, deferred_presents[0].y2, y1, y2);
    for(i = 1; i < PRESENT_DEFERRED_SLOTS; ++i) {
        int gap = rect_vertical_gap(
            deferred_presents[i].y1, deferred_presents[i].y2, y1, y2);

        if(gap < closest_gap) {
            closest_gap = gap;
            closest_index = i;
        }
    }
    merge_into_rect(&deferred_presents[closest_index], x1, y1, x2, y2);
}

static void promote_deferred_present(void)
{
    int i;

    if(!deferred_presents[0].valid)
        return;
    set_present_rect(
        deferred_presents[0].x1, deferred_presents[0].y1,
        deferred_presents[0].x2, deferred_presents[0].y2,
        PRESENT_SYNC_NONE);
    for(i = 1; i < PRESENT_DEFERRED_SLOTS; ++i)
        deferred_presents[i - 1] = deferred_presents[i];
    deferred_presents[PRESENT_DEFERRED_SLOTS - 1].valid = false;
}

static void queue_present_rect(
    int x, int y, int width, int height,
    enum present_sync_mode sync)
{
    int x2;
    int y2;

    if(!present_initialized)
        crazypod_present_init(current_tick);
    if(width <= 0 || height <= 0)
        return;
    if(x < 0) {
        width += x;
        x = 0;
    }
    if(y < 0) {
        height += y;
        y = 0;
    }
    if(x >= LCD_WIDTH || y >= LCD_HEIGHT || width <= 0 || height <= 0)
        return;
    if(x + width > LCD_WIDTH)
        width = LCD_WIDTH - x;
    if(y + height > LCD_HEIGHT)
        height = LCD_HEIGHT - y;

    ++present_diagnostics.queue_requests;
    x2 = x + width - 1;
    y2 = y + height - 1;

    /* A synchronized moving band owns the next panel frame. Even a complete
       ordinary framebuffer must wait instead of discarding that request. */
    if(is_full_rect(x, y, x2, y2)) {
        if(present_pending && present_sync != PRESENT_SYNC_NONE) {
            merge_deferred_present_rect(x, y, x2, y2);
            return;
        }
        if(present_pending || has_deferred_present())
            ++present_diagnostics.coalesced_requests;
        set_present_rect(x, y, x2, y2, PRESENT_SYNC_NONE);
        clear_deferred_presents();
        return;
    }
    if(!present_pending) {
        set_present_rect(x, y, x2, y2, sync);
        return;
    }
    if(is_full_rect(present_x1, present_y1, present_x2, present_y2)) {
        if(sync != PRESENT_SYNC_NONE) {
            merge_deferred_present_rect(
                present_x1, present_y1, present_x2, present_y2);
            set_present_rect(x, y, x2, y2, sync);
            return;
        }
        ++present_diagnostics.coalesced_requests;
        return;
    }

    /* Never turn a TE-synchronized moving band plus an unrelated LVGL
       region into one large bounding rectangle. The moving band owns the
       next panel frame; ordinary dirt waits in a separate slot. */
    if(sync == PRESENT_SYNC_NONE &&
       present_sync != PRESENT_SYNC_NONE) {
        merge_deferred_present_rect(x, y, x2, y2);
        return;
    }
    if(sync != PRESENT_SYNC_NONE &&
       present_sync == PRESENT_SYNC_NONE) {
        merge_deferred_present_rect(
            present_x1, present_y1, present_x2, present_y2);
        set_present_rect(x, y, x2, y2, sync);
        return;
    }

    /* Keep disjoint ordinary regions (e.g. status bar + Home title/capsule)
       separate so they never coalesce across an untouched middle band. */
    if(sync == PRESENT_SYNC_NONE &&
       present_sync == PRESENT_SYNC_NONE &&
       !rects_vertically_close(present_y1, present_y2, y, y2)) {
        merge_deferred_present_rect(x, y, x2, y2);
        return;
    }

    ++present_diagnostics.coalesced_requests;
    if(sync != PRESENT_SYNC_NONE)
        present_sync = sync;
    if(x < present_x1)
        present_x1 = x;
    if(y < present_y1)
        present_y1 = y;
    if(x2 > present_x2)
        present_x2 = x2;
    if(y2 > present_y2)
        present_y2 = y2;
}

void crazypod_present_queue_rect(int x, int y, int width, int height)
{
    queue_present_rect(
        x, y, width, height, PRESENT_SYNC_NONE);
}

void crazypod_present_queue_home_rect(
    int x, int y, int width, int height)
{
    queue_present_rect(
        x, y, width, height, PRESENT_SYNC_HOME);
}

void crazypod_present_queue_music_rect(
    int x, int y, int width, int height)
{
    queue_present_rect(
        x, y, width, height, PRESENT_SYNC_MUSIC);
}

void crazypod_present_queue_full(void)
{
    crazypod_present_queue_rect(0, 0, LCD_WIDTH, LCD_HEIGHT);
}

void crazypod_present_take_fullscreen_ownership(void)
{
    if(!present_initialized)
        crazypod_present_init(current_tick);
    present_pending = false;
    present_sync = PRESENT_SYNC_NONE;
    last_sync_failed = false;
    clear_deferred_presents();
}

static bool crazypod_present_is_full(void)
{
    return is_full_rect(present_x1, present_y1, present_x2, present_y2);
}

void crazypod_present_now(void)
{
    uint32_t duration_us;
    uint32_t started_us;
    bool full;
    bool submitted = true;

    if(!present_pending)
        return;

    full = crazypod_present_is_full();
    started_us = crazypod_monotonic_usec();
#ifndef SIMULATOR
    if(present_sync == PRESENT_SYNC_HOME && !full)
        submitted = lcd_update_rect_frame_sync(
            present_x1, present_y1,
            present_x2 - present_x1 + 1,
            present_y2 - present_y1 + 1);
    else if(present_sync == PRESENT_SYNC_MUSIC && !full)
        submitted = lcd_update_rect_music_sync(
            present_x1, present_y1,
            present_x2 - present_x1 + 1,
            present_y2 - present_y1 + 1);
    else if(full)
        submitted = lcd_update_full_sync();
    else
#endif
        lcd_update_rect(present_x1, present_y1,
                        present_x2 - present_x1 + 1,
                        present_y2 - present_y1 + 1);
    duration_us = crazypod_monotonic_usec() - started_us;
    if(!submitted) {
        last_sync_failed = true;
        ++present_diagnostics.sync_submit_failures;
        present_diagnostics.last_present_us = duration_us;
        if(duration_us > present_diagnostics.max_present_us)
            present_diagnostics.max_present_us = duration_us;
        if(duration_us > CRAZYPOD_FRAME_BUDGET_US)
            ++present_diagnostics.present_timeouts;
        return;
    }
    last_sync_failed = false;
    present_pending = false;
    present_sync = PRESENT_SYNC_NONE;
    ++present_sequence;
    present_tick = current_tick;
    ++present_diagnostics.presents;
    if(full)
        ++present_diagnostics.full_presents;
    present_diagnostics.last_present_us = duration_us;
    if(duration_us > present_diagnostics.max_present_us)
        present_diagnostics.max_present_us = duration_us;
    if(duration_us > CRAZYPOD_FRAME_BUDGET_US)
        ++present_diagnostics.present_timeouts;
#ifdef SIMULATOR
    simulator_present_crc = crc_32(
        lcd_framebuffer_default.data,
        (uint32_t)(
            lcd_framebuffer_default.elems * sizeof(fb_data)),
        0xffffffffu);
#endif
    promote_deferred_present();
}

void crazypod_present_tick(void)
{
    long now = current_tick;
    uint32_t late_ticks;
    bool bypass_software_gate;

    if(!present_pending)
        return;

    /* While Home horizontal motion or wheel contact is active, ordinary LVGL
       dirt can continue to arrive from selection chrome, playback progress,
       status timers, or a frame queued before motion began. Keep it in the
       framebuffer until motion settles; only TE-synchronized Home frames may
       reach the panel. */
    if(home_interaction_active && present_sync == PRESENT_SYNC_NONE &&
       !crazypod_present_is_full())
        return;

    /* Full-screen updates bypass the software frame clock. The LCD driver
       still waits for TE/FMARK when hardware synchronization is available. */
    if(crazypod_present_is_full()) {
        crazypod_present_now();
        crazypod_frameclock_reset(&present_clock, current_tick);
        return;
    }

    /* Hardware TE-synchronized Home and CoverFlow motion frames pace directly
       on the panel's TE phase instead of beating against the 50 Hz software
       cadence. After a sync submit failure, fall back to the software clock so
       retries never tight-spin within the same tick. */
    bypass_software_gate =
        (present_sync == PRESENT_SYNC_HOME ||
         present_sync == PRESENT_SYNC_MUSIC) &&
        !last_sync_failed;
    if(!bypass_software_gate &&
       !crazypod_frameclock_due(&present_clock, now))
        return;

    if(!bypass_software_gate &&
       TIME_AFTER(now, present_clock.next_tick)) {
        late_ticks = (uint32_t)(now - present_clock.next_tick);
        ++present_diagnostics.deadline_misses;
        if(late_ticks > present_diagnostics.max_late_ticks)
            present_diagnostics.max_late_ticks = late_ticks;
    }
    crazypod_present_now();
    if(bypass_software_gate)
        crazypod_frameclock_reset(&present_clock, current_tick);
    crazypod_frameclock_schedule_next(&present_clock, current_tick);
}

uint32_t crazypod_present_sequence(void)
{
    return present_sequence;
}

long crazypod_present_last_tick(void)
{
    return present_tick;
}

void crazypod_present_note_render(
    enum crazypod_render_source source, uint32_t duration_us)
{
    if(source == CRAZYPOD_RENDER_HOME) {
        ++present_diagnostics.home_renders;
        present_diagnostics.last_home_render_us = duration_us;
        if(duration_us > present_diagnostics.max_home_render_us)
            present_diagnostics.max_home_render_us = duration_us;
        if(duration_us > CRAZYPOD_FRAME_BUDGET_US)
            ++present_diagnostics.home_render_timeouts;
    }
    else if(source == CRAZYPOD_RENDER_MUSIC) {
        ++present_diagnostics.music_renders;
        present_diagnostics.last_music_render_us = duration_us;
        if(duration_us > present_diagnostics.max_music_render_us)
            present_diagnostics.max_music_render_us = duration_us;
        if(duration_us > CRAZYPOD_FRAME_BUDGET_US)
            ++present_diagnostics.music_render_timeouts;
    }
}

void crazypod_present_get_diagnostics(
    struct crazypod_present_diagnostics *diagnostics)
{
    if(diagnostics != NULL)
        *diagnostics = present_diagnostics;
}

#ifdef SIMULATOR
uint32_t crazypod_present_framebuffer_crc(void)
{
    return simulator_present_crc;
}
#endif

#endif
