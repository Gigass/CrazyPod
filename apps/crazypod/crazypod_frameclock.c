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

static struct crazypod_frameclock present_clock;
static bool present_initialized;
static bool home_interaction_active;
static int home_live_y1;
static int home_live_y2;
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
static bool deferred_present_pending;
static int deferred_present_x1;
static int deferred_present_y1;
static int deferred_present_x2;
static int deferred_present_y2;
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

int crazypod_frameclock_wait_ticks(
    const struct crazypod_frameclock *clock, long now)
{
    int32_t remaining;

    if(!TIME_BEFORE(now, clock->next_tick))
        return 0;
    remaining = (int32_t)(
        (uint32_t)clock->next_tick - (uint32_t)now);
    return remaining > 0 ? (int)remaining : 0;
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

void crazypod_present_init(long now)
{
    crazypod_frameclock_reset(&present_clock, now);
    present_initialized = true;
    home_interaction_active = false;
    home_live_y1 = 0;
    home_live_y2 = 0;
    present_pending = false;
    present_sync = PRESENT_SYNC_NONE;
    deferred_present_pending = false;
    memset(&present_diagnostics, 0, sizeof(present_diagnostics));
}

void crazypod_present_set_home_interaction(
    bool active, int live_y1, int live_y2)
{
    home_interaction_active = active;
    home_live_y1 = live_y1;
    home_live_y2 = live_y2;
}

static bool rect_is_home_live(int y1, int y2)
{
    return home_interaction_active &&
        home_live_y2 > home_live_y1 &&
        y1 >= home_live_y1 && y2 < home_live_y2;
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
    if(!deferred_present_pending) {
        deferred_present_x1 = x1;
        deferred_present_y1 = y1;
        deferred_present_x2 = x2;
        deferred_present_y2 = y2;
        deferred_present_pending = true;
        return;
    }
    if(x1 < deferred_present_x1)
        deferred_present_x1 = x1;
    if(y1 < deferred_present_y1)
        deferred_present_y1 = y1;
    if(x2 > deferred_present_x2)
        deferred_present_x2 = x2;
    if(y2 > deferred_present_y2)
        deferred_present_y2 = y2;
}

static void promote_deferred_present(void)
{
    if(!deferred_present_pending)
        return;
    set_present_rect(
        deferred_present_x1, deferred_present_y1,
        deferred_present_x2, deferred_present_y2,
        PRESENT_SYNC_NONE);
    deferred_present_pending = false;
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
    if(x == 0 && y == 0 && x2 == LCD_WIDTH - 1 &&
       y2 == LCD_HEIGHT - 1) {
        if(present_pending && present_sync != PRESENT_SYNC_NONE) {
            merge_deferred_present_rect(x, y, x2, y2);
            return;
        }
        if(present_pending || deferred_present_pending)
            ++present_diagnostics.coalesced_requests;
        set_present_rect(x, y, x2, y2, PRESENT_SYNC_NONE);
        deferred_present_pending = false;
        return;
    }
    if(!present_pending) {
        set_present_rect(x, y, x2, y2, sync);
        return;
    }
    if(present_x1 == 0 && present_y1 == 0 &&
       present_x2 == LCD_WIDTH - 1 &&
       present_y2 == LCD_HEIGHT - 1) {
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
        /* The app-name strip rides the icon band's frame so the
         * name never lags the selected icon while scrolling. */
        if(!rect_is_home_live(y, y2)) {
            merge_deferred_present_rect(x, y, x2, y2);
            return;
        }
    }
    if(sync != PRESENT_SYNC_NONE &&
       present_sync == PRESENT_SYNC_NONE &&
       !rect_is_home_live(present_y1, present_y2)) {
        merge_deferred_present_rect(
            present_x1, present_y1, present_x2, present_y2);
        set_present_rect(x, y, x2, y2, sync);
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
    deferred_present_pending = false;
}

static bool crazypod_present_is_full(void)
{
    return present_x1 == 0 && present_y1 == 0 &&
        present_x2 == LCD_WIDTH - 1 &&
        present_y2 == LCD_HEIGHT - 1;
}

static void submit_pending_present(bool force)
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
    if(!submitted && force) {
        /*
         * A caller that must get this frame on the panel
         * (the book loading page before a synchronous
         * slice) cannot leave it queued behind a failed
         * TE-synchronized submit: the deferred full frame
         * would never be promoted while the UI thread is
         * busy, freezing the panel on whatever strip was
         * last pushed. Push unsynchronized instead; a
         * possible tear beats a frozen screen. Halves
         * avoid the exact-full path, which is the one
         * that waits for a frame edge and can refuse.
         */
        if(full) {
            lcd_update_rect(0, 0, LCD_WIDTH, LCD_HEIGHT / 2);
            lcd_update_rect(
                0, LCD_HEIGHT / 2,
                LCD_WIDTH, LCD_HEIGHT - LCD_HEIGHT / 2);
        }
        else
            lcd_update_rect(
                present_x1, present_y1,
                present_x2 - present_x1 + 1,
                present_y2 - present_y1 + 1);
        submitted = true;
    }
    duration_us = crazypod_monotonic_usec() - started_us;
    if(!submitted) {
        ++present_diagnostics.sync_submit_failures;
        present_diagnostics.last_present_us = duration_us;
        if(duration_us > present_diagnostics.max_present_us)
            present_diagnostics.max_present_us = duration_us;
        if(duration_us > CRAZYPOD_FRAME_BUDGET_US)
            ++present_diagnostics.present_timeouts;
        return;
    }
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

void crazypod_present_now(void)
{
    submit_pending_present(false);
}

void crazypod_present_flush(void)
{
    int guard;

    /*
     * Drain the pending frame and anything deferred
     * behind it (a synchronized band can own the first
     * submit while a full loading frame waits in the
     * deferred slot). One present_now only pushes the
     * band and promotes the full frame; without draining,
     * a following synchronous slice froze the panel on
     * the band strip. Bounded: each submit consumes one
     * queued frame and promotion happens at most once.
     */
    for(guard = 0; guard < 4 && present_pending; ++guard)
        submit_pending_present(true);
}

void crazypod_present_tick(void)
{
    long now = current_tick;
    uint32_t late_ticks;

    if(!present_pending)
        return;

    /* While a finger remains on the Home wheel, ordinary LVGL dirt can
       continue to arrive from playback progress, status timers, or a frame
       queued just before the touch began. Keep it in the framebuffer until
       release; only the TE-synchronized Home band may reach the panel.
       The app-name strip below the band is exempt so the name tracks
       the selected icon instead of showing the previous app. */
    if(home_interaction_active && present_sync == PRESENT_SYNC_NONE &&
       !crazypod_present_is_full() &&
       !rect_is_home_live(present_y1, present_y2))
        return;

    /* Full-screen updates bypass the software frame clock. The LCD driver
       still waits for TE/FMARK when hardware synchronization is available.
       Force the drain: if frame sync is unavailable, the exact-full
       submit can refuse every retry, leaving the present sequence
       stuck and a scene-transition overlay covering the new page
       forever (the reader first frame froze this way while
       background work kept running). The forced path falls back
       to two unsynchronized halves; a possible tear beats a
       permanently frozen panel. */
    if(crazypod_present_is_full()) {
        crazypod_present_flush();
        crazypod_frameclock_reset(&present_clock, now);
        return;
    }

    if(!crazypod_frameclock_due(&present_clock, now))
        return;

    if(TIME_AFTER(now, present_clock.next_tick)) {
        late_ticks = (uint32_t)(now - present_clock.next_tick);
        ++present_diagnostics.deadline_misses;
        if(late_ticks > present_diagnostics.max_late_ticks)
            present_diagnostics.max_late_ticks = late_ticks;
    }
    crazypod_present_now();
    crazypod_frameclock_schedule_next(&present_clock, now);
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
