#include "config.h"

#ifdef IPOD_6G

#include "audio.h"
#include "backlight.h"
#include "kernel.h"
#include "powermgmt.h"
#include "system.h"
#include "lvgl.h"
#include "../../crazypod_artwork.h"
#include "../../crazypod_coverflow.h"
#include "../../crazypod_frameclock.h"
#include "../../crazypod_music.h"
#include "../../crazypod_photos.h"
#include "../../crazypod_state.h"
#include "../../crazypod_videos.h"
#include "../../miniapps/runtime/crazypod_miniapp_alarm_service.h"
#include "../../miniapps/runtime/crazypod_miniapp_host_system.h"
#include "../features/books/crazypod_books_feature.h"
#include "../features/customize/crazypod_customize_feature.h"
#include "../features/miniapps/crazypod_miniapps_feature.h"
#include "../features/now_playing/crazypod_now_playing_feature.h"
#include "../features/music/crazypod_music_feature.h"
#include "../features/organizer/crazypod_organizer_feature.h"
#include "../features/photos/crazypod_photos_feature.h"
#include "../navigation/crazypod_ui_routes.h"
#include "../shell/crazypod_desktop.h"
#include "../shell/crazypod_lock_screen.h"
#include "../shell/crazypod_now_capsule.h"
#include "../shell/crazypod_shell.h"
#include "../shell/crazypod_system_prompts.h"
#include "crazypod_route_actions.h"
#include "crazypod_choice_coordinator.h"
#include "crazypod_scene_transition.h"
#include "crazypod_miniapp_repro.h"
#include "crazypod_runtime_services.h"
#include "crazypod_screen_off_policy.h"

#if defined(SIMULATOR) || \
    defined(CRAZYPOD_REPRO_DIAGNOSTICS)
#define REPRO_MARK(PHASE, VALUE) \
    crazypod_miniapp_repro_trace_marker((PHASE), (VALUE))
#else
#define REPRO_MARK(PHASE, VALUE) do { } while(0)
#endif

static void (*render_route)(bool transition);
static bool screen_off_idle;
static long screen_keepalive_due_tick;

#define CRAZYPOD_STATIC_WAIT_TICKS \
    (HZ > 0 ? HZ : 1)
#define CRAZYPOD_CLOCK_WAIT_TICKS \
    ((HZ / 4) > 0 ? (HZ / 4) : 1)
#define CRAZYPOD_PLAYBACK_WAIT_TICKS \
    ((HZ / 10) > 0 ? (HZ / 10) : 1)
#define CRAZYPOD_MEDIA_WAIT_TICKS \
    ((HZ / 20) > 0 ? (HZ / 20) : 1)
#define CRAZYPOD_FRAME_WAIT_TICKS \
    ((HZ / CRAZYPOD_TARGET_FPS) > 0 \
        ? (HZ / CRAZYPOD_TARGET_FPS) : 1)

static bool route_screen_exempt(
    const struct route_state *state)
{
    return state != NULL &&
        crazypod_screen_off_route_exempt(
            state->route,
            crazypod_organizer_feature_stopwatch_running(),
            crazypod_organizer_feature_workout_running());
}

bool crazypod_runtime_services_screen_exempt(void)
{
    bool exempt_route = false;

    if(crazypod_shell_product_active() &&
       crazypod_ui_routes_depth() > 0)
        exempt_route = route_screen_exempt(
            crazypod_ui_routes_current());
    return crazypod_screen_off_exempt_decision(
        exempt_route, crazypod_lock_screen_is_locked(),
        backlight_get_current_timeout());
}

/* Restart the backlight countdown before it can expire.
 * backlight_on() on an already-lit panel only resets the
 * timer (the driver skips the hardware write), so this
 * never flickers. It runs only while an exempt page is
 * up, unlocked and lit; leaving the page, pausing its
 * timer or locking stops it and the countdown then runs
 * from the last restart, i.e. a full timeout from
 * leaving. */
static void screen_keepalive_tick(
    const struct route_state *state, bool routed,
    long now, bool locked)
{
    int timeout_ticks = backlight_get_current_timeout();
    int interval = crazypod_screen_off_keepalive_interval(
        timeout_ticks);
    bool exempt = routed &&
        crazypod_screen_off_exempt_decision(
            route_screen_exempt(state), locked,
            timeout_ticks);

    if(!exempt || !is_backlight_on(true)) {
        /* Re-entering an exempt page restarts at once
         * instead of inheriting a stale deadline. */
        screen_keepalive_due_tick = 0;
        return;
    }
    /* A charger change can shrink the timeout far below
     * the interval the pending deadline was computed
     * from; restart now instead of trusting it. */
    if(screen_keepalive_due_tick != 0 &&
       TIME_BEFORE(now, screen_keepalive_due_tick) &&
       screen_keepalive_due_tick - now <= interval)
        return;
    backlight_on();
    screen_keepalive_due_tick = now + interval;
}

static int active_route_wait_ticks(long now)
{
    const struct route_state *state;
    enum crazypod_route route;
    int wait = CRAZYPOD_STATIC_WAIT_TICKS;

    if(!crazypod_shell_product_active() ||
       crazypod_ui_routes_depth() <= 0)
        return CRAZYPOD_STATIC_WAIT_TICKS;
    state = crazypod_ui_routes_current();
    if(state == NULL)
        return CRAZYPOD_STATIC_WAIT_TICKS;
    route = state->route;
    if(route == BOOKS_ROUTE_READER &&
       !crazypod_choice_coordinator_visible())
        wait = crazypod_books_feature_reader_wait_ticks(
            state, now, CRAZYPOD_STATIC_WAIT_TICKS);
    else if(route == CLOCK_ROUTE_VIEW)
        wait = CRAZYPOD_CLOCK_WAIT_TICKS;
    else if(route == STOPWATCH_ROUTE_VIEW ||
            route == WORKOUT_ROUTE_ACTIVE)
        wait = CRAZYPOD_PLAYBACK_WAIT_TICKS;
    if(route_screen_exempt(state)) {
        int interval =
            crazypod_screen_off_keepalive_interval(
                backlight_get_current_timeout());

        /* Wake in time for the next keepalive restart;
         * with a normal timeout the page's own wake is
         * already far inside the interval, so only a
         * very short timeout shortens the wait. An
         * overlay over the page keeps the exemption. */
        if(interval > 0 && interval < wait)
            wait = interval;
    }
    return wait;
}

void crazypod_runtime_services_configure(
    void (*render)(bool transition))
{
    render_route = render;
}

void crazypod_runtime_services_start(void)
{
    screen_off_idle = false;
    screen_keepalive_due_tick = 0;
    /* Request, do not run, the package scan: the scan
     * walks three directories, loads the package
     * index and CRC-verifies (then extracts) every changed
     * .cpk. The tick services it one package per idle
     * slice; entering the
     * package or theme list completes it synchronously.
     * The installed registry is already loaded, so the
     * lists are correct for installed packages meanwhile. */
    crazypod_miniapps_feature_request_rescan();
    crazypod_miniapp_alarm_initialize();
    crazypod_now_playing_theme_prepare();
    crazypod_now_capsule_refresh_material();
}

/* Home (desktop) and now-playing animate playback state
 * (capsule, progress, wave) and keep the 100 ms cadence;
 * other pages only need the 250 ms capsule refresh, which
 * matches the playback update timer. Button input wakes
 * the wait immediately either way. */
static int playback_wait_ticks(void)
{
    if(!crazypod_shell_product_active())
        return CRAZYPOD_PLAYBACK_WAIT_TICKS;
    if(crazypod_ui_routes_depth() > 0 &&
       crazypod_ui_routes_current()->route ==
           MUSIC_ROUTE_NOW_PLAYING)
        return CRAZYPOD_PLAYBACK_WAIT_TICKS;
    return CRAZYPOD_CLOCK_WAIT_TICKS;
}

static int runtime_wait_ticks(long now)
{
    int status;
    int wait;

    if(crazypod_music_catalog_load_pending())
        return 1;
    /* The stepped package scan pauses while a mini app
     * is open; pinning the loop to media cadence then
     * woke it 20 times a second for the whole session
     * without the scan advancing. Closing the app is an
     * input event, which wakes the loop and resumes it. */
    if(crazypod_miniapps_feature_rescan_pending() &&
       !crazypod_miniapps_feature_is_open())
        return CRAZYPOD_MEDIA_WAIT_TICKS;
    if(crazypod_lock_screen_is_locked()) {
        if(crazypod_lock_screen_motion_active())
            return CRAZYPOD_FRAME_WAIT_TICKS;
        if(is_backlight_on(true)) {
            if(crazypod_artwork_busy())
                return CRAZYPOD_MEDIA_WAIT_TICKS;
            status = audio_status();
            if((status & AUDIO_STATUS_PLAY) != 0)
                return CRAZYPOD_CLOCK_WAIT_TICKS;
        }
        /* Background book extraction does not run while
         * locked, so it must not shorten this wait. */
        return CRAZYPOD_STATIC_WAIT_TICKS;
    }
    /* Only animations that can actually move pin the
     * loop to frame rate; delayed or paused ones are
     * woken at their deadline by the main loop instead. */
    if(lv_anim_activity(NULL) ||
       crazypod_desktop_motion_active() ||
       crazypod_coverflow_motion_active())
        return CRAZYPOD_FRAME_WAIT_TICKS;
    if(crazypod_artwork_busy() || crazypod_photos_busy() ||
       crazypod_videos_busy())
        return CRAZYPOD_MEDIA_WAIT_TICKS;
    wait = active_route_wait_ticks(now);
    {
        /* Frame rate while the open app is changing;
         * 10 Hz once its scheduled ticks stay unchanged
         * (a paused now-playing theme), instead of the
         * frame-rate pin its unconditional scheduled-work
         * report used to impose. */
        int miniapp_wait =
            crazypod_miniapps_feature_wait_ticks(HZ);

        if(miniapp_wait < wait)
            wait = miniapp_wait;
    }
    if(crazypod_music_is_scanning() ||
       crazypod_music_catalog_validation() ==
           CRAZYPOD_MUSIC_VALIDATION_RUNNING) {
        if(CRAZYPOD_CLOCK_WAIT_TICKS < wait)
            wait = CRAZYPOD_CLOCK_WAIT_TICKS;
    }
    status = audio_status();
    if((status & AUDIO_STATUS_PLAY) != 0 &&
       (status & AUDIO_STATUS_PAUSE) == 0) {
        int playback_wait = playback_wait_ticks();

        if(playback_wait < wait)
            wait = playback_wait;
    }
    /* Background extraction slices are throttled to one
     * chapter per half second; sleep until the next slice
     * is due instead of waking at media cadence between
     * slices. Opening slices keep media cadence. A shorter
     * wait above still services extraction when it wakes. */
    if(crazypod_books_feature_background_pending()) {
        int books_wait =
            crazypod_books_feature_background_wait_ticks(
                now, CRAZYPOD_MEDIA_WAIT_TICKS);

        if(books_wait < wait)
            wait = books_wait;
    }
    return wait;
}

static int screen_off_wait_ticks(void)
{
    uint32_t now = crazypod_miniapp_host_epoch_seconds();
    int wait = crazypod_screen_off_alarm_wait(
        now, crazypod_miniapp_alarm_next_epoch(), HZ);

    if(crazypod_miniapp_alarm_save_pending()) {
        uint32_t save_epoch =
            crazypod_miniapp_alarm_next_save_epoch();
        int save_wait;

        /* A backed-off save retry can be minutes away;
         * sleep until then instead of waking every second.
         * Epoch 0 means the save is due now. */
        save_wait = save_epoch == 0 ? 1 :
            crazypod_screen_off_alarm_wait(
                now, save_epoch, HZ);
        wait = crazypod_screen_off_shorter_wait(
            wait, save_wait);
    }
    return wait;
}

static void screen_off_alarm_tick(void)
{
    crazypod_miniapp_alarm_tick(
        crazypod_miniapp_host_epoch_seconds());
}

static void service_miniapp(
    bool active, long now, bool frame_due)
{
    int events;
#if defined(SIMULATOR) || \
    defined(CRAZYPOD_REPRO_DIAGNOSTICS)
    long started = current_tick;
#endif

    events = crazypod_miniapps_feature_service(
        active, frame_due, now, HZ);
#if defined(SIMULATOR) || \
    defined(CRAZYPOD_REPRO_DIAGNOSTICS)
    if(current_tick != started)
        REPRO_MARK(
            "miniapp-service-duration",
            current_tick - started);
#endif

    if((events & CRAZYPOD_MINIAPPS_SERVICE_CLOSE) != 0) {
        crazypod_route_actions_pop();
        return;
    }
    if((events & CRAZYPOD_MINIAPPS_SERVICE_RENDER) != 0) {
#if defined(SIMULATOR) || \
    defined(CRAZYPOD_REPRO_DIAGNOSTICS)
        started = current_tick;
#endif
        render_route(false);
#if defined(SIMULATOR) || \
    defined(CRAZYPOD_REPRO_DIAGNOSTICS)
        if(current_tick != started)
            REPRO_MARK(
                "miniapp-render-duration",
                current_tick - started);
#endif
    }
}

void crazypod_runtime_services_tick(
    long now, bool frame_due, bool locked)
{
    struct route_state *state = crazypod_ui_routes_current();
    bool routed = crazypod_shell_product_active() &&
        crazypod_ui_routes_depth() > 0;
    bool photos_route = routed &&
        ((state->route >= PHOTOS_ROUTE_MENU &&
          state->route <= PHOTOS_ROUTE_DETAIL) ||
         state->route == DIY_ROUTE_WALLPAPER_FILES ||
         state->route == DIY_ROUTE_WALLPAPER_CROP);
    bool videos_route = routed &&
        state->route >= PHOTOS_ROUTE_MENU &&
        state->route <= PHOTOS_ROUTE_DETAIL;
    bool miniapp_active = !locked && routed &&
        ((state->route == MINIAPP_ROUTE_VIEW &&
          crazypod_miniapps_feature_is_open()) ||
         (state->route == MUSIC_ROUTE_NOW_PLAYING &&
         crazypod_now_playing_theme_open()));

    crazypod_miniapp_alarm_tick(
        crazypod_miniapp_host_epoch_seconds());
    screen_keepalive_tick(state, routed, now, locked);
    /* Deferred boot work, one slice per tick after the
     * lock frame: the persisted music catalog first
     * (the capsule and lock screen read it), then one
     * package of the mini-app scan. Entry points complete
     * either synchronously, so this only warms them. */
    /* The catalog load is a synchronous disk read and
     * parse; keep it out of the unlock hold/opening and
     * scene transitions, where it would land inside an
     * animation frame. It still runs while the lock
     * screen sits idle, and right after the reveal. */
    if(crazypod_music_catalog_load_pending() &&
       !crazypod_scene_transition_active() &&
       !crazypod_lock_screen_motion_active())
        (void)crazypod_music_ensure_catalog_loaded();
    else if(!crazypod_desktop_motion_active() &&
            !crazypod_scene_transition_active() &&
            !crazypod_lock_screen_motion_active()) {
        /* A changed package's CRC/extract step is the
         * heavy slice; keep it out of desktop scrolling
         * and scene transitions. It resumes when idle,
         * and list entry still completes it at once. */
        bool rescan_pending =
            crazypod_miniapps_feature_rescan_pending();
        long slice_start = current_tick;
        int steps = 0;

        /* One package per wake made the boot scan wake
         * the whole loop 20 times a second for as many
         * 50 ms slices as there are packages, although
         * an unchanged package's step is a cheap index
         * check. Spend a small tick budget per wake
         * instead (the lock-screen prewarm uses the same
         * budget); a changed package's CRC/extract step
         * still runs alone, and input queued during the
         * slice is handled on the next loop pass, at
         * most a budget later. */
        do {
            crazypod_miniapps_feature_service_rescan();
            ++steps;
        } while(steps < 32 &&
                current_tick - slice_start < 2 &&
                crazypod_miniapps_feature_rescan_pending() &&
                !crazypod_miniapps_feature_is_open());
        if(rescan_pending &&
           !crazypod_miniapps_feature_rescan_pending()) {
            crazypod_now_playing_theme_catalog_changed();
            if(routed && !locked &&
               (state->route == UTILITIES_ROUTE_MENU ||
                state->route == DIY_ROUTE_NOW_PLAYING_THEMES) &&
               render_route != NULL)
                render_route(false);
        }
    }

    crazypod_music_set_scan_suspended(locked);
    crazypod_artwork_set_lock_suspended(
        locked && !is_backlight_on(true));
    crazypod_photos_set_lock_suspended(locked);
    crazypod_videos_set_lock_suspended(locked);
    crazypod_photos_set_route_suspended(!photos_route);
    crazypod_videos_set_route_suspended(!videos_route);
    if(!locked) {
        if(videos_route) {
            crazypod_photos_ensure_catalog();
            crazypod_videos_ensure_catalog();
        }
        else if(photos_route)
            crazypod_photos_ensure_catalog();
    }
    if(!locked && routed)
        crazypod_photos_runtime_service(state, now);
    if(!locked)
        crazypod_wallpaper_crop_runtime_service(now);
    /* Starting a scan or artwork preparation waits out
     * the transition instead of competing with its
     * frames for disk and CPU. */
    if(!crazypod_scene_transition_active())
        crazypod_music_library_service(
            now, locked ||
                 crazypod_system_prompts_storage_active());
    /* Background chapter extraction must never starve a
     * scene transition's first/final frames: one slice can
     * take a noticeable fraction of a second on the HDD,
     * and this tick runs before the LVGL timer and the
     * present tick. Opening slices still run (the loading
     * page depends on them); only the post-open background
     * pass waits out the ~340 ms transition. */
    if(!locked &&
       (crazypod_books_feature_opening_pending() ||
        !crazypod_scene_transition_active()) &&
       crazypod_books_feature_service_background(now) &&
       routed && !crazypod_choice_coordinator_visible())
        render_route(false);
    if(!locked && routed && crazypod_organizer_feature_service(
           state->route, now, HZ) &&
       !crazypod_choice_coordinator_visible())
        render_route(false);
    /* Locking must not strand the latest reading progress
     * in memory: the reader checkpoint is paused while
     * locked, so flush it here (a no-op when clean). */
    if(locked)
        crazypod_books_feature_flush_progress();
    if(!locked && routed &&
       !crazypod_choice_coordinator_visible() &&
       crazypod_books_feature_service_reader(state, now))
        render_route(false);
    if(miniapp_active && crazypod_now_playing_theme_open()) {
        crazypod_now_playing_artwork_sync();
        crazypod_miniapps_feature_refresh_now_playing_artwork();
    }
    service_miniapp(miniapp_active, now, frame_due);
}

int crazypod_runtime_services_prepare_wait(
    long now, bool *screen_off)
{
    bool active = crazypod_lock_screen_is_locked() &&
        !is_backlight_on(true);

    *screen_off = active;
    /* Locked with the backlight off is the deep-idle state:
     * the power thread may stretch its battery sampling
     * step and the remote poll may back off.  Any button
     * wakes this loop and clears it before the next wait,
     * so wake response stays interrupt-driven. */
    powermgmt_set_deep_idle(active);
    if(!active) {
        screen_off_idle = false;
        return runtime_wait_ticks(now);
    }
    if(!screen_off_idle) {
        crazypod_runtime_services_tick(now, false, true);
        crazypod_books_feature_flush_progress();
        crazypod_state_save(false);
        screen_off_idle = true;
    }
    return crazypod_screen_off_shorter_wait(
        screen_off_wait_ticks(), crazypod_state_wait_ticks());
}

bool crazypod_runtime_services_screen_off_tick(void)
{
    if(!crazypod_lock_screen_is_locked() ||
       is_backlight_on(true)) {
        screen_off_idle = false;
        return false;
    }
    screen_off_alarm_tick();
    crazypod_state_tick();
    return true;
}

#endif
