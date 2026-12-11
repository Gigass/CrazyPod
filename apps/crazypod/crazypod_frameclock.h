#ifndef CRAZYPOD_FRAMECLOCK_H
#define CRAZYPOD_FRAMECLOCK_H

#include "config.h"

#ifdef IPOD_6G

#include <stdbool.h>
#include <stdint.h>

/* The iPod 6G kernel runs at 100 Hz. A 50 fps cadence maps to an exact
 * two-tick interval, reducing LCD/CPU work while keeping wheel motion smooth.
 * The LCD driver still waits for TE/FMARK when the panel exposes a usable
 * synchronization edge. */
#define CRAZYPOD_TARGET_FPS 50
#define CRAZYPOD_FRAME_BUDGET_US \
    (1000000u / CRAZYPOD_TARGET_FPS)

enum crazypod_render_source {
    CRAZYPOD_RENDER_HOME = 0,
    CRAZYPOD_RENDER_MUSIC,
};

struct crazypod_present_diagnostics {
    uint32_t queue_requests;
    uint32_t coalesced_requests;
    uint32_t presents;
    uint32_t full_presents;
    uint32_t deadline_misses;
    uint32_t max_late_ticks;
    uint32_t present_timeouts;
    uint32_t sync_submit_failures;
    uint32_t last_present_us;
    uint32_t max_present_us;
    uint32_t home_renders;
    uint32_t home_render_timeouts;
    uint32_t last_home_render_us;
    uint32_t max_home_render_us;
    uint32_t music_renders;
    uint32_t music_render_timeouts;
    uint32_t last_music_render_us;
    uint32_t max_music_render_us;
};

struct crazypod_frameclock {
    long next_tick;
    int tick_error;
};

void crazypod_frameclock_reset(struct crazypod_frameclock *clock, long now);
bool crazypod_frameclock_due(const struct crazypod_frameclock *clock, long now);
/* Ticks until the next frame deadline, 0 when it has
 * already arrived. Sleeping this long after frame work
 * keeps the cadence on the deadline grid instead of
 * adding a fixed frame interval after the work. */
int crazypod_frameclock_wait_ticks(
    const struct crazypod_frameclock *clock, long now);
void crazypod_frameclock_schedule_next(struct crazypod_frameclock *clock,
                                       long now);
uint32_t crazypod_monotonic_usec(void);

void crazypod_present_init(long now);
/* While the Home wheel is touched, ordinary LVGL dirt is held until
 * release so it cannot tear against the TE-synchronized icon band.
 * Dirt fully inside [live_y1, live_y2) is exempt: it carries the
 * selected app name and indicators, which must track the wheel in
 * the same frame as the icons instead of showing the previous app. */
void crazypod_present_set_home_interaction(
    bool active, int live_y1, int live_y2);
void crazypod_present_queue_rect(int x, int y, int width, int height);
void crazypod_present_queue_home_rect(
    int x, int y, int width, int height);
void crazypod_present_queue_music_rect(
    int x, int y, int width, int height);
void crazypod_present_queue_full(void);
/* A full-screen compositor supersedes every queued partial framebuffer. */
void crazypod_present_take_fullscreen_ownership(void);
/* Commit an already-rendered queued frame before a synchronous operation. */
void crazypod_present_now(void);
/* Drain pending + deferred frames onto the panel, falling
 * back to unsynchronized pushes when a TE-synchronized
 * submit refuses. For loading pages that must be visible
 * before synchronous work slices. */
void crazypod_present_flush(void);
void crazypod_present_tick(void);
uint32_t crazypod_present_sequence(void);
long crazypod_present_last_tick(void);
void crazypod_present_note_render(
    enum crazypod_render_source source, uint32_t duration_us);
void crazypod_present_get_diagnostics(
    struct crazypod_present_diagnostics *diagnostics);

#ifdef SIMULATOR
uint32_t crazypod_present_framebuffer_crc(void);
#endif

#endif

#endif
