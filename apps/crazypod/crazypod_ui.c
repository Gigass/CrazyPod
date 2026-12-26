#include "config.h"
#ifdef IPOD_6G
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "audio.h"
#include "backlight.h"
#include "button.h"
#include "dir.h"
#include "events.h"
#include "file.h"
#include "font.h"
#include "kernel.h"
#include "lcd.h"
#include "misc.h"
#if defined(HAVE_HARDWARE_CLICK) && !defined(SIMULATOR)
#include "piezo.h"
#endif
#include "powermgmt.h"
#include "playlist.h"
#include "settings.h"
#include "sound.h"
#include "system.h"
#include "timefuncs.h"
#include "usb.h"
#ifdef SIMULATOR
#include <stdlib.h>
#include "screendump.h"
#endif

#include "lvgl.h"
#include "src/misc/cache/instance/lv_image_cache.h"

#include "accessory/crazypod_iap_simple.h"
#include "crazypod_audio_shims.h"
#include "crazypod_apps.h"
#include "crazypod_artwork.h"
#include "crazypod_appearance.h"
#include "crazypod_books.h"
#include "crazypod_coverflow.h"
#include "crazypod_frameclock.h"
#include "crazypod_image.h"
#include "crazypod_icons.h"
#include "crazypod_lyrics.h"
#include "crazypod_l10n.h"
#include "crazypod_runtime_font.h"
#include "crazypod_screen_recording.h"
#include "crazypod_lcd.h"
#include "crazypod_music.h"
#include "crazypod_miniapp_input.h"
#include "crazypod_notes.h"
#include "crazypod_organizer.h"
#include "crazypod_playlist.h"
#include "crazypod_photos.h"
#include "crazypod_presets.h"
#include "crazypod_state.h"
#include "crazypod_ui.h"
#include "platform/crazypod_platform_display.h"
#include "ui/app/crazypod_miniapp_repro.h"
#include "ui/app/crazypod_simulator_snapshot.h"
#include "ui/app/crazypod_choice_coordinator.h"
#include "ui/app/crazypod_cpu_boost_policy.h"
#include "ui/app/crazypod_menu_preview.h"
#include "ui/app/crazypod_menu_rows.h"
#include "ui/app/crazypod_route_renderer.h"
#include "ui/app/crazypod_scene_transition.h"
#include "ui/app/crazypod_scene_transition_demo.h"
#include "ui/app/crazypod_app_launcher.h"
#include "ui/app/crazypod_route_actions.h"
#include "ui/app/crazypod_runtime_services.h"
#include "ui/app/crazypod_app_input.h"
#include "ui/app/crazypod_feature_input.h"
#include "ui/app/crazypod_playback.h"
#include "ui/app/crazypod_composition.h"
#include "ui/features/organizer/crazypod_organizer_feature.h"
#include "ui/navigation/crazypod_ui_routes.h"
#include "ui/features/settings/crazypod_settings_feature.h"
#include "ui/presentation/crazypod_ui_text.h"
#include "ui/presentation/crazypod_ui_widgets.h"
#include "ui/presentation/crazypod_artwork_widget.h"
#include "ui/presentation/crazypod_alpha_jump_hud.h"
#include "ui/features/books/crazypod_books_feature.h"
#include "ui/features/notes/crazypod_notes_feature.h"
#include "ui/features/photos/crazypod_photos_feature.h"
#include "ui/shell/crazypod_app_catalog.h"
#include "ui/shell/crazypod_desktop.h"
#include "ui/shell/crazypod_desktop_native.h"
#include "ui/shell/crazypod_home_input.h"
#include "ui/shell/crazypod_home_actions.h"
#include "ui/presentation/crazypod_menu_list.h"
#include "ui/features/miniapps/crazypod_miniapps_feature.h"
#include "ui/features/music/crazypod_music_feature.h"
#include "ui/navigation/crazypod_feature_dispatcher.h"
#include "ui/navigation/crazypod_input_event.h"
#include "ui/navigation/crazypod_route_registry.h"
#include "ui/navigation/crazypod_render_scheduler.h"
#include "ui/features/now_playing/crazypod_now_playing_feature.h"
#include "ui/shell/crazypod_extras_preview.h"
#include "ui/navigation/crazypod_route_query.h"
#include "ui/presentation/crazypod_popup_motion.h"
#include "ui/presentation/crazypod_preview_motion.h"
#include "ui/presentation/crazypod_preview_primitives.h"
#include "ui/presentation/crazypod_overlay_glass.h"
#include "ui/presentation/crazypod_screen_corners.h"
#include "ui/presentation/crazypod_glass_panel.h"
#include "ui/presentation/crazypod_glass_sampler.h"
#include "ui/features/customize/crazypod_customize_feature.h"
#include "ui/shell/crazypod_lock_screen.h"
#include "ui/shell/crazypod_now_capsule.h"
#include "ui/shell/crazypod_power_prompt.h"
#include "ui/shell/crazypod_shell.h"
#include "ui/shell/crazypod_screenshot_feedback.h"
#include "ui/shell/crazypod_status_bar.h"
#include "ui/shell/crazypod_system_event.h"
#include "ui/shell/crazypod_system_prompts.h"
#include "ui/shell/crazypod_usb_prompt.h"
#include "crazypod_videos.h"
#include "crazypod_wallpaper.h"
#include "crazypod_workouts.h"

#define CRAZYPOD_STATUS_BAR_HEIGHT 32
/* One boost request covers running work plus the deferred
 * work it schedules (longest: the 120 ms preview settle).
 * Still-active animations/workers/scan renew the
 * deadline every iteration, so a longer request only
 * lengthens the boosted idle tail after the work ends. */
#define CRAZYPOD_CPU_BOOST_MAX_TICKS \
    ((HZ / 5) > 0 ? (HZ / 5) : 1)
/* Tail after the last iteration that saw active work: two
 * frame intervals at the 50 fps target, enough for the
 * completion callbacks and one-tick deferred renders. */
#define CRAZYPOD_CPU_BOOST_TAIL_TICKS \
    ((HZ / 20) > 0 ? (HZ / 20) : 1)
#define CRAZYPOD_METADATA_FONT (crazypod_runtime_font_at_size(18))
#define CRAZYPOD_HOME_TRACK_FONT (crazypod_runtime_font_at_size(15))
static bool cpu_is_boosted;
static long boost_until;
static struct crazypod_frameclock lvgl_clock;
static int rendered_route_depth;
static enum crazypod_route rendered_route;
static bool rendered_route_valid;
static int appearance_tile_size(void);
static struct route_state *current_route(void);
static const char *route_item_title(
    const struct route_state *state, int index);
static int route_item_count(
    const struct route_state *state);
static bool route_item_is_current(
    const struct route_state *state, int index);
static void render_current_route(bool transition);
static void play_wheel_feedback(long button);
#ifdef SIMULATOR
static void activate_selected(void);
#endif
static void begin_music_scan(void);
static void close_product(void);
static void headphone_changed(bool inserted)
{
    crazypod_playback_headphone_changed(inserted);
    crazypod_system_prompts_headphone_changed(inserted);
}
static bool modal_prompt_visible(void)
{
    return crazypod_desktop_hold_feedback_visible() ||
        crazypod_system_prompts_usb_visible() ||
        crazypod_system_prompts_power_visible() ||
        crazypod_system_prompts_power_hold_feedback_visible() ||
        crazypod_system_prompts_headphone_visible() ||
        crazypod_home_actions_visible() ||
        crazypod_now_playing_overlay_visible();
}
static bool coverflow_overlay_visible(bool locked)
{
    return locked || modal_prompt_visible() ||
        crazypod_choice_coordinator_visible() ||
        crazypod_scene_transition_active();
}
static void set_cpu_boost(bool enabled)
{
    if(cpu_is_boosted == enabled)
        return;
    cpu_boost(enabled);
    cpu_is_boosted = enabled;
}
void crazypod_ui_adopt_boot_cpu_boost(void)
{
    /* The counted cpu_boost(true) was already taken by platform
     * init; only the ownership flag moves, so the matching
     * release stays paired with exactly one boost. */
    cpu_is_boosted = true;
}
static void keep_cpu_boosted(int ticks)
{
    long deadline = crazypod_cpu_boost_deadline(
        current_tick, ticks, CRAZYPOD_CPU_BOOST_MAX_TICKS);

    set_cpu_boost(true);
    if(TIME_AFTER(deadline, boost_until))
        boost_until = deadline;
}
/* Work that must keep the CPU boosted while it runs. The
 * renewals at the end of the main loop and the release
 * test share this predicate so they cannot disagree: an
 * animation advancing behind the lock screen, for example,
 * used to renew the deadline every iteration while the
 * release test ignored it, pinning the boost for as long
 * as the lock screen was up. */
static bool cpu_boost_work_active(bool locked)
{
    /* A transition stays boosted through its finishing
     * present and reveal, after its animation stops
     * reporting activity. */
    if(crazypod_scene_transition_active())
        return true;
    if(locked ? crazypod_lock_screen_motion_active()
              : (lv_anim_activity(NULL) ||
                 crazypod_desktop_motion_active() ||
                 crazypod_coverflow_motion_active()))
        return true;
    if(crazypod_music_is_scanning() && !locked)
        return true;
    /* Book opening slices run one per iteration while the
     * user waits on the loading page; background extraction
     * after the open is not included and stays unboosted. */
    if(!locked && crazypod_books_feature_opening_pending())
        return true;
    return crazypod_artwork_busy() || crazypod_photos_busy() ||
        crazypod_videos_busy();
}
static void refresh_lock_clock(void)
{
    crazypod_lock_screen_refresh_clock();
}
static void refresh_lock_appearance(void)
{
    crazypod_lock_screen_refresh_appearance();
}
static void show_lock_screen(bool turn_display_off)
{
    crazypod_lock_screen_show(turn_display_off);
}

static void process_lock_state(void)
{
    crazypod_lock_screen_process();
}

static long main_button_base(long button)
{
    return button & BUTTON_MAIN;
}

static bool handle_lock_button(long button, intptr_t data)
{
    return crazypod_lock_screen_handle_button(button, data);
}

static void update_status_bars(lv_timer_t *timer)
{
    (void)timer;
    if(!is_backlight_on(true))
        return;
    /* Time/battery setters under a transition overlay
     * stale the captured destination; the next 1 Hz
     * tick after the reveal applies them. */
    if(!crazypod_scene_transition_active())
        crazypod_status_bars_update();
    if(crazypod_lock_screen_is_locked())
        refresh_lock_clock();
}

static int appearance_tile_size(void)
{
    static const int sizes[] = { 88, 96, 104, 112, 120 };
    int scale = crazypod_appearance_get()->icon_scale;

    /* A legacy (v1/v2) appearance file is copied into the
     * live appearance before it is validated, so an
     * out-of-range icon_scale can reach here. Clamp it
     * instead of reading past the table. */
    if(scale < 0)
        scale = 0;
    else if(scale >= (int)(sizeof(sizes) / sizeof(sizes[0])))
        scale = (int)(sizeof(sizes) / sizeof(sizes[0])) - 1;
    return sizes[scale];
}

static long ui_now(void)
{
    return current_tick;
}

static const char *route_item_detail(
    const struct route_state *state, int index);

static void configure_composition(void)
{
    const struct crazypod_composition_host host = {
        .metadata_font = CRAZYPOD_METADATA_FONT,
        .now = ui_now,
        .render = render_current_route,
        .item_count = route_item_count,
        .item_detail = route_item_detail,
        .item_title = route_item_title,
        .item_is_current = route_item_is_current,
        .render_artwork = crazypod_artwork_widget_create,
        .boost = keep_cpu_boosted,
        .set_boost = set_cpu_boost,
        .close_product = close_product,
        .refresh_menu_rows = crazypod_menu_rows_refresh,
        .begin_music_scan = begin_music_scan,
        .show_lock = show_lock_screen,
    };

    crazypod_composition_configure(&host);
    crazypod_coverflow_configure(keep_cpu_boosted);
    crazypod_runtime_services_configure(render_current_route);
}

static bool lock_screen_begin_unlock_transition(void)
{
    bool captured;

    lv_refr_now(NULL);
    captured = crazypod_scene_transition_begin(
        CRAZYPOD_SCENE_MOTION_POP);
    if(captured)
        crazypod_app_input_cancel_pending();
    return captured;
}

static void lock_screen_unlocked(bool transition_started)
{
    bool product_active = crazypod_shell_product_active();
    lv_obj_t *target = product_active
        ? crazypod_shell_product_screen()
        : crazypod_desktop_screen();

    crazypod_playback_request_refresh_after_unlock(
        crazypod_present_sequence(), false);
    if(!product_active)
        /* Keep the captured backdrop: the icon band
         * holds only wallpaper, and every path that
         * changes the wallpaper or appearance already
         * discards it. Discarding here forced a 66 KB
         * recapture inside the unlock transition. The
         * reveal redraw after the transition refreshes
         * the backdrop from the framebuffer anyway. */
        crazypod_desktop_native_invalidate(false);
    lv_obj_invalidate(target);
    if(!transition_started)
        return;
    lv_refr_now(NULL);
    if(!product_active)
        crazypod_desktop_render_icon_snapshot(
            appearance_tile_size());
    /* The desktop was just refreshed and its icon band
     * composited above; commit must not refresh again.
     * For the desktop the reveal is static: its periodic
     * updaters (status, capsule, wheel, playback) wait
     * out the transition, so the final transition frame
     * already is the desktop. A product page may update
     * itself, so it keeps the reveal redraw. */
    (void)crazypod_scene_transition_commit_prepared(
        crazypod_desktop_screen(), !product_active);
}

static bool prewarm_desktop(void)
{
    return crazypod_desktop_prewarm_step(
        appearance_tile_size());
}

static void create_lock_screen(void)
{
    const struct crazypod_lock_screen_callbacks callbacks = {
        .play_wheel_feedback = play_wheel_feedback,
        .previous_track =
            crazypod_playback_previous_or_restart_async,
        .toggle_playback = crazypod_playback_toggle_async,
        .next_track = crazypod_playback_next_async,
        .refresh_media = crazypod_playback_refresh_lock_screen,
        .begin_unlock_transition =
            lock_screen_begin_unlock_transition,
        .unlocked = lock_screen_unlocked,
        .lock_inhibited =
            crazypod_music_library_preparing_artwork,
        .prewarm_desktop = prewarm_desktop,
        .lock_shown = crazypod_desktop_prewarm_reset,
    };
    lv_obj_t *root = crazypod_lock_screen_create(
        crazypod_desktop_screen(), &callbacks);

    crazypod_screen_corners_create(root, 2);
}

static struct route_state *current_route(void)
{
    return crazypod_ui_routes_current();
}

static int calendar_today_date(void)
{
    struct tm *now = get_time();

    return (now->tm_year + 1900) * 10000 +
           (now->tm_mon + 1) * 100 + now->tm_mday;
}

static int route_item_count(const struct route_state *state)
{
    return crazypod_route_query_item_count(
        state, crazypod_music_search_query());
}

static const char *route_item_detail(
    const struct route_state *state, int index)
{
    return crazypod_route_query_item_detail(state, index);
}

static const char *route_item_title(const struct route_state *state, int index)
{
    return crazypod_route_query_item_title(
        state, index, crazypod_music_search_query(),
        crazypod_organizer_feature_stopwatch_running(),
        crazypod_organizer_feature_workout_running());
}

static bool route_item_is_current(const struct route_state *state, int index)
{
    return crazypod_route_query_item_is_current(state, index);
}

static void render_current_route(bool transition)
{
    struct route_state *state = current_route();
    enum crazypod_scene_motion_kind motion =
        CRAZYPOD_SCENE_MOTION_NONE;
    int depth = crazypod_ui_routes_depth();
    bool captured = false;

    crazypod_render_scheduler_reset();
    if(transition) {
        if(depth > rendered_route_depth)
            motion = CRAZYPOD_SCENE_MOTION_PUSH;
        else if(depth < rendered_route_depth)
            motion = CRAZYPOD_SCENE_MOTION_POP;
        else if(rendered_route_valid && state != NULL &&
                state->route != rendered_route)
            motion = CRAZYPOD_SCENE_MOTION_REPLACE;
        captured = crazypod_scene_transition_begin(motion);
        if(captured)
            crazypod_app_input_cancel_pending();
    }
    crazypod_route_renderer_render(
        state, current_tick, false);
    rendered_route_depth = depth;
    if(state != NULL) {
        rendered_route = state->route;
        rendered_route_valid = true;
    }
    if(captured)
        (void)crazypod_scene_transition_commit(
            crazypod_desktop_screen());
}

 static void begin_music_scan(void)
{
    crazypod_music_library_begin(current_tick);
}

#ifdef SIMULATOR
static void begin_note_composer(uint32_t id, bool resume_draft)
{
    crazypod_route_actions_begin_note(id, resume_draft);
}
#endif

static void close_product(void)
{
    bool captured;

    if(!crazypod_shell_product_active())
        return;
    captured = crazypod_scene_transition_begin(
        CRAZYPOD_SCENE_MOTION_POP);
    if(captured)
        crazypod_app_input_cancel_pending();
    if(crazypod_coverflow_active())
        crazypod_coverflow_leave();
    crazypod_app_launcher_cancel_pending();
    crazypod_music_library_leave(current_tick);
    crazypod_artwork_cancel_product_requests();
    if(crazypod_miniapps_feature_is_open()) {
        crazypod_miniapps_feature_reset_input();
        crazypod_miniapps_feature_close();
    }
    crazypod_route_actions_commit_pending_main_menu_reorder();
    crazypod_choice_coordinator_dismiss(false);
    crazypod_now_playing_overlay_dismiss(false);
    crazypod_shell_close_product();
    crazypod_ui_routes_clear();
    rendered_route_depth = 0;
    rendered_route_valid = false;
    lv_obj_invalidate(crazypod_desktop_screen());
    crazypod_desktop_native_invalidate(true);
    crazypod_desktop_set_selected(
        crazypod_desktop_selected(), false);
    if(captured) {
        lv_refr_now(NULL);
        crazypod_desktop_render_icon_snapshot(
            appearance_tile_size());
        if(crazypod_scene_transition_commit_prepared(
               crazypod_desktop_screen(), true))
            /* The refresh above only staged the desktop in
             * the framebuffer for the transition's target
             * snapshot; it also queued a full present. Drop
             * that queued present so the panel keeps showing
             * the outgoing page until the first transition
             * frame, instead of flashing the desktop for one
             * frame before the old page covers it again. If
             * the commit failed there is no transition, and
             * the queued present is what puts the desktop on
             * the panel, so it must stay. */
            crazypod_present_take_fullscreen_ownership();
    }
    else
        lv_refr_now(NULL);
}

#ifdef SIMULATOR
static void push_route(enum crazypod_route route, int group)
{
    crazypod_route_actions_push(route, group);
}
#endif

#ifdef SIMULATOR
static void activate_selected(void)
{
    crazypod_route_actions_activate(current_tick);
}

static void move_selected(int direction)
{
    crazypod_route_actions_move(direction, current_tick);
}
#endif

static void update_persistent_state(lv_timer_t *timer)
{
    (void)timer;
    /* A due checkpoint save (write + fsync on the HDD)
     * must not land inside a transition frame; the
     * next 1 Hz tick runs it. Reading progress has its
     * own real-time checkpoint and is unaffected. */
    if(crazypod_scene_transition_active())
        return;
    crazypod_state_tick();
}

static void dock_connected(void)
{
    if(!crazypod_system_prompts_prepare_dock())
        return;
    if(crazypod_lock_screen_is_locked())
        return;
    backlight_on();
    crazypod_app_launcher_open_now_playing();
}

void crazypod_ui_usb_prompt_init(void)
{
    crazypod_system_prompts_initialize_usb();
}

static void play_wheel_feedback(long button)
{
    long base;

    if(button == BUTTON_NONE || (button & (SYS_EVENT | BUTTON_REL)) != 0)
        return;

    base = main_button_base(button);
    if(base != BUTTON_SCROLL_FWD && base != BUTTON_SCROLL_BACK)
        return;
    if((button & BUTTON_REPEAT) != 0 &&
       !global_settings.keyclick_repeats)
        return;

#if defined(HAVE_HARDWARE_CLICK) && !defined(SIMULATOR)
    if(global_settings.keyclick_hardware)
        piezo_button_beep(false, false);
#endif
    if(global_settings.keyclick)
        system_sound_play(SOUND_KEYCLICK);
}

static bool handle_confirmation(const struct route_state *state)
{
    bool overlay =
        crazypod_choice_coordinator_owns_route_state(state);
    struct crazypod_notes_confirmation_result notes =
        crazypod_notes_feature_confirm(
            state, crazypod_ui_routes_depth() +
                (overlay ? 2 : 0));
    struct crazypod_books_confirmation_result books;
    struct crazypod_organizer_confirmation_result organizer;

    if(crazypod_route_actions_confirm_photos(
           state, current_tick))
        return true;
    if(notes.handled) {
        if(!notes.succeeded) {
            if(overlay)
                crazypod_choice_coordinator_show_receipt(
                    CP_TR("Failed"), false,
                    current_tick, false);
            else
                render_current_route(false);
            if(!overlay)
                crazypod_choice_coordinator_show_receipt(
                    CP_TR("Failed"), false,
                    current_tick, false);
            return true;
        }
        if(notes.navigation ==
           CRAZYPOD_NOTES_CONFIRMATION_RESET_MENU) {
            crazypod_ui_routes_reset(NOTES_ROUTE_MENU, -1, 0);
        }
        else if(notes.navigation ==
                CRAZYPOD_NOTES_CONFIRMATION_RESET_MENU_SHOW_DELETED) {
            crazypod_ui_routes_reset(NOTES_ROUTE_MENU, -1, 0);
            crazypod_ui_routes_push(NOTES_ROUTE_DELETED, -1, 0);
        }
        else if(notes.navigation ==
                CRAZYPOD_NOTES_CONFIRMATION_TRUNCATE)
            crazypod_ui_routes_truncate(notes.depth);
        if(overlay) {
            bool deleted =
                state->route != NOTES_ROUTE_DISCARD_CONFIRM;

            crazypod_choice_coordinator_show_receipt(
                deleted ? CP_TR("Deleted") : CP_TR("Done"),
                true, current_tick, true);
        }
        else {
            render_current_route(true);
            crazypod_choice_coordinator_show_receipt(
                state->route != NOTES_ROUTE_DISCARD_CONFIRM
                    ? CP_TR("Deleted") : CP_TR("Done"),
                true, current_tick, false);
        }
        return true;
    }

    books = crazypod_books_feature_confirm(state);
    if(books.handled) {
        if(books.deleted) {
            crazypod_books_feature_invalidate_metadata();
            if(overlay)
                crazypod_ui_routes_reset(
                    BOOKS_ROUTE_MENU, -1, 0);
            else
                crazypod_app_launcher_open_books();
        }
        else if(!overlay)
            render_current_route(false);
        if(overlay)
            crazypod_choice_coordinator_show_receipt(
                books.deleted
                    ? CP_TR("Deleted") : CP_TR("Delete Failed"),
                books.deleted, current_tick, books.deleted);
        else
            crazypod_choice_coordinator_show_receipt(
                books.deleted
                    ? CP_TR("Deleted") : CP_TR("Delete Failed"),
                books.deleted, current_tick, false);
        return true;
    }

    organizer = crazypod_organizer_feature_confirm(
        state, current_tick, HZ, calendar_today_date());
    if(!organizer.handled)
        return false;
    if(!organizer.succeeded) {
        if(overlay)
            crazypod_choice_coordinator_show_receipt(
                CP_TR("Failed"), false, current_tick, false);
        else
            render_current_route(false);
        if(!overlay)
            crazypod_choice_coordinator_show_receipt(
                CP_TR("Failed"), false,
                current_tick, false);
        return true;
    }
    if(organizer.navigation ==
       CRAZYPOD_ORGANIZER_CONFIRMATION_SHOW_CALENDAR_DAY) {
        crazypod_route_actions_show_calendar_day(
            organizer.date);
    }
    else {
        crazypod_ui_routes_reset(WORKOUT_ROUTE_MENU, -1, 1);
        if(organizer.navigation ==
           CRAZYPOD_ORGANIZER_CONFIRMATION_SHOW_WORKOUT_HISTORY)
            crazypod_ui_routes_push(
                WORKOUT_ROUTE_HISTORY, -1, 0);
    }
    if(overlay) {
        bool deleted =
            state->route != WORKOUT_ROUTE_FINISH_CONFIRM;

        crazypod_choice_coordinator_show_receipt(
            deleted ? CP_TR("Deleted") : CP_TR("Saved"),
            true, current_tick, true);
    }
    else {
        render_current_route(true);
        crazypod_choice_coordinator_show_receipt(
            state->route != WORKOUT_ROUTE_FINISH_CONFIRM
                ? CP_TR("Deleted") : CP_TR("Saved"),
            true, current_tick, false);
    }
    return true;
}

 static void configure_feature_input(void)
{
    const struct crazypod_feature_input_host host = {
        .now = ui_now,
        .render = render_current_route,
        .boost = keep_cpu_boosted,
    };

    crazypod_feature_input_configure(&host);
}

static void configure_app_input(void)
{
    const struct crazypod_app_input_host host = {
        .feature_bindings =
            crazypod_feature_input_bindings(),
        .system_events = {
            .usb_prompt_request =
                crazypod_system_prompts_show_usb,
            .usb_prompt_done =
                crazypod_system_prompts_usb_done,
            .usb_prompt_extracted =
                crazypod_system_prompts_usb_extracted,
            .usb_connected =
                crazypod_system_prompts_usb_connected,
            .usb_disconnected =
                crazypod_system_prompts_usb_disconnected,
            .headphone_changed = headphone_changed,
            .power_off =
                crazypod_system_prompts_power_off,
            .reboot = crazypod_system_prompts_reboot,
        },
        .power_prompt_visible =
            crazypod_system_prompts_power_visible,
        .handle_power_prompt =
            crazypod_system_prompts_handle_power,
#if defined(HAVE_USB_POWER) && !defined(USB_NONE)
        .usb_prompt_visible =
            crazypod_system_prompts_usb_visible,
        .handle_usb_prompt =
            crazypod_system_prompts_handle_usb,
#else
        .usb_prompt_visible = NULL,
        .handle_usb_prompt = NULL,
#endif
        .headphone_prompt_visible =
            crazypod_system_prompts_headphone_visible,
        .handle_headphone_prompt =
            crazypod_system_prompts_handle_headphone,
        .handle_power_hold =
            crazypod_system_prompts_handle_power_hold,
        .begin_power_hold =
            crazypod_system_prompts_begin_power_hold,
        .show_lock = show_lock_screen,
        .handle_lock = handle_lock_button,
        .locked = crazypod_lock_screen_is_locked,
        .lock_media_controls_ready =
            crazypod_lock_screen_media_controls_ready,
        .close_product = close_product,
        .render = render_current_route,
        .handle_confirmation = handle_confirmation,
        .previous_track = crazypod_playback_previous_or_restart,
        .toggle_playback = crazypod_playback_toggle,
        .previous_track_async =
            crazypod_playback_previous_or_restart_async,
        .toggle_playback_async = crazypod_playback_toggle_async,
        .next_track_async = crazypod_playback_next_async,
        .open_now_playing =
            crazypod_app_launcher_open_now_playing,
        .dock_connected = dock_connected,
        .begin_music_scan = begin_music_scan,
    };

    crazypod_app_input_configure(&host);
}

static void handle_button(long button, intptr_t data)
{
    if(crazypod_scene_transition_active() &&
       (button & SYS_EVENT) == 0) {
        /* Swallow releases too, not just presses: a quick
         * press-and-release inside the transition had its
         * press dropped here but its release delivered, and
         * release-driven actions (PLAY in a photo detail
         * sets the wallpaper) fired on a gesture the user
         * made against the outgoing page. Pending gestures
         * were already cancelled when the transition began,
         * so no release is owed to the app input. The lock
         * screen is the one exception: its post-unlock
         * SELECT release guard must still see the release,
         * or it would eat the first SELECT tap after the
         * unlock. It takes no other action on a release. */
        if((button & BUTTON_REL) != 0)
            (void)handle_lock_button(button, data);
        return;
    }
    crazypod_app_input_handle(button, data, current_tick);
}
static uint32_t rockbox_tick_ms(void)
{
    return (uint32_t)((current_tick * 1000L) / HZ);
}

static bool platform_capture_desktop_native(
    const lv_area_t *area)
{
    return !crazypod_lock_screen_is_locked() &&
        !crazypod_shell_product_active() && !modal_prompt_visible() &&
        !crazypod_scene_transition_owns_framebuffer() &&
        area->y1 < CRAZYPOD_DESKTOP_NATIVE_BOTTOM &&
        area->y2 >= CRAZYPOD_DESKTOP_NATIVE_TOP;
}

static void platform_queue_present(
    int x, int y, int width, int height)
{
    if(crazypod_scene_transition_owns_framebuffer())
        crazypod_present_queue_full();
    else if(crazypod_lock_screen_is_locked() &&
            crazypod_lock_screen_motion_active())
        /* The unlock hold and opening animation move a small region
         * continuously; commit it on the panel's TE phase like Home. */
        crazypod_present_queue_home_rect(x, y, width, height);
    else
        crazypod_present_queue_rect(x, y, width, height);
}

static void process_deferred_route_render(void)
{
    crazypod_render_scheduler_service(current_tick);
}

/*
 * Cap the main-loop sleep for frame-driven work at the
 * next frame deadline, taking the minimum with every
 * other wait. A fixed frame interval slept after the
 * work stretches 2-tick frames to 3 ticks whenever the
 * work itself consumed a tick. An arrived deadline
 * sleeps zero for exactly one round: the frame service
 * later in that same iteration runs lv_timer_handler()
 * and schedules the next deadline, so this cannot spin.
 *
 * Delayed or paused animations are not frame-driven.
 * They only cap the sleep at their wake deadline (never
 * before the frame that would run the animation timer),
 * so the loop and the CPU boost are not pinned at frame
 * rate while nothing can move.
 */
static int frame_deadline_wait_ticks(
    lv_display_t *display, int wait_ticks)
{
    uint32_t anim_wake_ms;
    bool anim_advancing = lv_anim_activity(&anim_wake_ms);
    int frame_wait = crazypod_frameclock_wait_ticks(
        &lvgl_clock, current_tick);
    bool locked = crazypod_lock_screen_is_locked();
    /* A finishing transition has no advancing animation
     * left, but its final present and overlay teardown
     * still wait on this loop; sleeping at idle cadence
     * there left the destination covered and input
     * dropped for up to a static wait after the motion
     * had already ended. */
    bool frame_driven = anim_advancing ||
        crazypod_scene_transition_active() ||
        crazypod_lock_screen_motion_active() ||
        lv_display_refresh_pending(display) ||
        (!locked &&
         (crazypod_desktop_motion_active() ||
          crazypod_coverflow_motion_active() ||
          crazypod_miniapps_feature_motion_active()));

    if(frame_driven)
        return MIN(wait_ticks, frame_wait);
    if(anim_wake_ms != LV_ANIM_NO_WAKE) {
        uint64_t wake_ticks =
            ((uint64_t)anim_wake_ms * HZ + 999) / 1000;

        if(wake_ticks < (uint64_t)frame_wait)
            wake_ticks = (uint64_t)frame_wait;
        if(wake_ticks < (uint64_t)wait_ticks)
            wait_ticks = (int)wake_ticks;
    }
    return wait_ticks;
}
#ifdef SIMULATOR
static bool simulator_prepare_snapshot(void)
{
    const struct crazypod_simulator_snapshot_host host = {
        .show_power_prompt =
            crazypod_system_prompts_show_power,
        .show_lock = show_lock_screen,
        .open_app = crazypod_app_launcher_open,
        .open_root_route = crazypod_app_launcher_open_root,
        .push_route = push_route, .pop_route = crazypod_route_actions_pop,
        .render = render_current_route,
        .activate_selected = activate_selected,
        .move_selection = move_selected,
        .begin_note_composer = begin_note_composer,
        .show_calendar_day =
            crazypod_route_actions_show_calendar_day,
    };

    return crazypod_simulator_snapshot_prepare(&host);
}
#endif

/*
 * Boot work deferred past the lock screen's first
 * frame, one stage per main-loop iteration. Boot
 * presents the lock screen, so nothing below is
 * needed to draw it; each stage is disk work or a
 * font load that used to sit between power-on and
 * that frame:
 *   queue restore  one file_exists() per queued track
 *   home wallpaper 153,600-byte store read or decode
 *   composition    18 px metadata font (+ JP fallback)
 *   mini-app runtime  stage recovery + registry scan
 *                  (three directory walks, ~6 opens
 *                  per installed package)
 *   runtime services  alarm store, now-playing theme,
 *                  capsule frosted-glass render, and
 *                  the stepped package-scan request
 *   presets/notes/books/workouts  one state file each
 *                  (books probes three candidates)
 * Stages run in dependency order (the theme prepare
 * inside runtime services reads the mini-app
 * registry; the capsule glass reads the home
 * wallpaper) and finish within a few iterations of
 * the lock frame -- long before the 500 ms unlock
 * hold can complete -- while input queued during a
 * stage is drained on the same iteration. Entry
 * points that could observe unfinished state sooner
 * complete their piece synchronously (queue save /
 * resume, mini-app prepare / rescan begin, catalog
 * loads), matching the deferred catalog pattern.
 * While mass storage owns the filesystem the loop
 * never reaches the service, so stages simply wait
 * for disconnect instead of touching the disk.
 */
#define CRAZYPOD_BOOT_DEFERRED_STAGES 9
static int boot_deferred_stage;

static bool boot_deferred_pending(void)
{
    return boot_deferred_stage <
        CRAZYPOD_BOOT_DEFERRED_STAGES;
}

static void boot_deferred_service(void)
{
    if(!boot_deferred_pending())
        return;
    keep_cpu_boosted(HZ / 10);
    if(boot_deferred_stage == 0)
        crazypod_state_restore_queue();
    else if(boot_deferred_stage == 1)
        crazypod_desktop_ensure_wallpaper();
    else if(boot_deferred_stage == 2)
        configure_composition();
    else if(boot_deferred_stage == 3)
        crazypod_miniapps_feature_initialize_runtime();
    else if(boot_deferred_stage == 4)
        crazypod_runtime_services_start();
    else if(boot_deferred_stage == 5)
        crazypod_presets_load();
    else if(boot_deferred_stage == 6)
        crazypod_notes_init();
    else if(boot_deferred_stage == 7)
        crazypod_books_init();
    else
        crazypod_workouts_init();
    ++boot_deferred_stage;
}

void crazypod_ui_run(void)
{
    lv_display_t *display;
#ifdef SIMULATOR
    bool simulator_snapshot_pending;
    bool simulator_recording_pending = false;
    long simulator_snapshot_due = 0;
    long simulator_snapshot_settle = HZ / 2;
    long simulator_recording_due = 0;
    int simulator_recording_seconds = 0;
    int simulator_snapshot_stage = 0;
#endif

    /* Icon/wallpaper loading, CRC work and LVGL page
     * construction must not run at the normal clock. On
     * hardware platform init hands its boot boost to this
     * thread (crazypod_ui_adopt_boot_cpu_boost), making this
     * a no-op; on the simulator it takes the boost here.
     * Either way the counted cpu_boost() stays paired with
     * one release. */
    set_cpu_boost(true);
    lcd_set_viewport(NULL);
#ifdef HAVE_SW_POWEROFF
    /* CrazyPod owns Play-hold poweroff instead of Rockbox's LCD path. */
    button_set_sw_poweroff_state(false);
#endif
    crazypod_present_init(current_tick);
    crazypod_scene_transition_reset();
    rendered_route_depth = 0;
    rendered_route_valid = false;
    crazypod_frameclock_reset(&lvgl_clock, current_tick);
    crazypod_now_capsule_reset_motion(current_tick);
    crazypod_image_init();
    crazypod_artwork_init();
    crazypod_icons_init();
    crazypod_photos_init();
    crazypod_videos_init();
    crazypod_screen_recording_init();
    crazypod_wallpaper_init();
    /* Mini-app runtime init (stage recovery + registry
     * scan) is a boot-deferred stage; the feature host
     * wiring below is pure struct setup. */
    crazypod_miniapps_feature_initialize();

    {
        const struct crazypod_platform_display_host display_host = {
            .capture_desktop_native =
                platform_capture_desktop_native,
            .capture_flush =
                crazypod_desktop_native_capture_flush,
            .coverflow_active =
                crazypod_coverflow_compositing_active,
            .coverflow_invalidate =
                crazypod_coverflow_invalidate,
            .coverflow_capture_flush =
                crazypod_coverflow_capture_flush,
            .queue_present = platform_queue_present,
        };
        display = crazypod_platform_display_init(
            rockbox_tick_ms, &display_host);
    }
    font_unload_all();
    (void)crazypod_runtime_font_init();

    {
        const struct crazypod_desktop_host desktop_host = {
            .create_corner_masks = crazypod_screen_corners_create,
            .refresh_corner_masks = crazypod_screen_corners_refresh,
            .refresh_lock_appearance = refresh_lock_appearance,
        };
        (void)crazypod_desktop_create(
            current_tick, CRAZYPOD_HOME_TRACK_FONT, &desktop_host);
    }
    /* Composition config resolves the 18 px metadata
     * font; it is a boot-deferred stage. Feature/app
     * input wiring is struct setup the lock screen's
     * first input needs, so it stays. The system
     * prompts host must also be wired now, not in the
     * deferred composition stage: the main loop ticks
     * it from the first iteration, and its now()
     * callback was still NULL then, crashing the UI
     * thread under the lock screen. Composition
     * re-configures the same host in its stage. */
    configure_feature_input();
    configure_app_input();
    {
        const struct crazypod_system_prompts_host prompts = {
            .now = ui_now,
            .close_product = close_product,
            .present = crazypod_present_now,
        };

        crazypod_system_prompts_configure(&prompts);
    }
    create_lock_screen();
    update_status_bars(NULL);
    lv_timer_create(update_status_bars, 1000, NULL);
    lv_timer_create(crazypod_playback_update_timer, 250, NULL);
    lv_timer_create(update_persistent_state, 1000, NULL);

    /*
     * No desktop frame here: boot presents the lock
     * screen, so rendering the desktop underneath it
     * (a full 320x240 LVGL refresh whose present queue
     * entry the lock frame then overwrote) only delayed
     * the lock frame. The boot logo stays on the panel
     * until the lock screen presents over it below;
     * runtime services start in a boot-deferred stage.
     */
    lv_screen_load(crazypod_desktop_screen());
    crazypod_system_prompts_set_ui_ready();
    boost_until = current_tick + HZ / 2;
    crazypod_playback_initialize();
    crazypod_now_playing_navigation_initialize();
    crazypod_now_capsule_initialize_artwork();
    crazypod_photos_feature_initialize_media();
    crazypod_customize_feature_initialize_media();
#ifdef SIMULATOR
    crazypod_scene_transition_demo_init();
    simulator_snapshot_pending =
        getenv("CRAZYPOD_SIM_DUMP") != NULL;
    if(simulator_snapshot_pending) {
        simulator_snapshot_settle =
            crazypod_simulator_snapshot_settle_ticks();
        simulator_snapshot_due = current_tick + HZ / 2;
    }
    {
        const char *record_seconds =
            getenv("CRAZYPOD_SIM_RECORD_SECONDS");
        int seconds = record_seconds != NULL
            ? atoi(record_seconds) : 0;

        if(seconds > 0 &&
           crazypod_screen_recording_toggle(current_tick) ==
               CRAZYPOD_SCREEN_RECORDING_COUNTDOWN_STARTED) {
            simulator_recording_pending = true;
            simulator_recording_seconds = seconds;
            simulator_recording_due = current_tick + 3 * HZ;
        }
    }
#endif
    crazypod_music_library_initialize(current_tick);
    crazypod_lock_screen_initialize_backlight_state();
#if defined(SIMULATOR) || \
    defined(CRAZYPOD_REPRO_DIAGNOSTICS)
    (void)crazypod_miniapp_repro_start(
        current_tick);
#endif
    while(true) {
        long button;
        bool locked;
        bool screen_off;
        int drained = 0;
        int wait_ticks;
        /* Once mass storage is acknowledged, the host owns the filesystem.
         * The UI thread must not run timers, services, rendering or accept
         * local actions until USB broadcasts disconnect. */
        if(crazypod_system_prompts_storage_active()) {
            /* The host owns the filesystem and the UI must
             * not run; do not sleep boosted waiting for the
             * disconnect broadcast. USB work boosts itself. */
            set_cpu_boost(false);
            do {
                intptr_t data;

                button = button_get_w_tmo(drained == 0 ? HZ : 0);
                if(button == BUTTON_NONE)
                    break;
                data = button_get_data();
                if(button == SYS_USB_DISCONNECTED)
                    handle_button(button, data);
                else
                    (void)crazypod_iap_simple_handle_event(button, data);
                ++drained;
            } while(crazypod_system_prompts_storage_active() &&
                    drained < 64);
            if(crazypod_system_prompts_storage_active()) {
                set_cpu_boost(false);
                continue;
            }
        }
        boot_deferred_service();
        process_lock_state();
        wait_ticks = crazypod_runtime_services_prepare_wait(
            current_tick, &screen_off);
        /* Deferred boot stages advance one per iteration;
         * do not sleep a static-screen second between
         * them, locked or screen-off. */
        if(boot_deferred_pending() && wait_ticks > 1)
            wait_ticks = 1;
        if(!screen_off) {
            int input_wait = crazypod_app_input_wait_ticks(current_tick);
            int recording_wait =
                crazypod_screen_recording_wait_ticks(current_tick);
            if(input_wait < wait_ticks)
                wait_ticks = input_wait;
            if(recording_wait < wait_ticks)
                wait_ticks = recording_wait;
            wait_ticks = MIN(wait_ticks,
                crazypod_render_scheduler_wait_ticks(current_tick));
            if(crazypod_playback_refresh_after_unlock_pending() &&
               wait_ticks > 1)
                wait_ticks = 1;
            wait_ticks = frame_deadline_wait_ticks(
                display, wait_ticks);
#ifdef SIMULATOR
            if(simulator_snapshot_pending) {
                long snapshot_wait =
                    simulator_snapshot_due - current_tick;

                if(snapshot_wait <= 0)
                    wait_ticks = 1;
                else if(snapshot_wait < wait_ticks)
                    wait_ticks = (int)snapshot_wait;
            }
#endif
#if defined(SIMULATOR) || \
    defined(CRAZYPOD_REPRO_DIAGNOSTICS)
            {
                int repro_wait = crazypod_miniapp_repro_wait_ticks();

                if(repro_wait < wait_ticks)
                    wait_ticks = repro_wait;
            }
#endif
        }
        if(cpu_is_boosted) {
            /* Screen-off releases the boost unconditionally
             * in the tick below, so busy workers must not
             * block the deadline wake: with no alarm pending
             * the wait would otherwise block boosted until
             * the next button press. */
            bool work_active = !screen_off &&
                cpu_boost_work_active(
                    crazypod_lock_screen_is_locked());

            if(!work_active &&
               crazypod_cpu_boost_deadline_reached(
                   current_tick, boost_until))
                set_cpu_boost(false);
            else
                /* Wake at the deadline to release instead
                 * of sleeping boosted until the next
                 * periodic wake. */
                wait_ticks = crazypod_cpu_boost_wait_ticks(
                    wait_ticks, current_tick, boost_until,
                    cpu_is_boosted, work_active);
        }
        button = button_get_w_tmo(wait_ticks);
        process_lock_state();
        while(button != BUTTON_NONE && drained < 16) {
            intptr_t data = button_get_data();
            handle_button(button, data);
            ++drained;
            if(crazypod_system_prompts_storage_active())
                break;
            button = button_get_w_tmo(0);
        }
        if(crazypod_system_prompts_storage_active()) {
            set_cpu_boost(false);
            continue;
        }
        process_lock_state();
        locked = crazypod_lock_screen_is_locked();
        crazypod_coverflow_set_compositing_suspended(
            coverflow_overlay_visible(locked));
        if(crazypod_runtime_services_screen_off_tick()) {
            set_cpu_boost(false);
            continue;
        }
        crazypod_app_input_tick(current_tick, locked);
        crazypod_system_prompts_tick();
        crazypod_alpha_jump_hud_tick(current_tick,
            !locked && crazypod_shell_product_active());
        crazypod_runtime_services_tick(
            current_tick,
            crazypod_frameclock_due(&lvgl_clock, current_tick),
            locked);
        /* Deferred renders and artwork/media polling wait
         * out a transition: under the overlay they only
         * stale the captured destination and compete with
         * its frames. */
        if(!locked && !crazypod_scene_transition_active()) {
            process_deferred_route_render();
            crazypod_playback_warm_album_flow(
                current_tick, false);
            crazypod_playback_process_artwork();
            crazypod_playback_process_media();
        }
        {
            bool home_active =
                !locked && !crazypod_shell_product_active() &&
                !modal_prompt_visible();
            bool wheel_touch_active =
                crazypod_desktop_wheel_touch_active();

            /* Live strip: app name (y=150) and indicators
             * (y=169) below the native icon band. */
            crazypod_present_set_home_interaction(
                home_active && wheel_touch_active,
                CRAZYPOD_DESKTOP_NATIVE_BOTTOM, 180);
            crazypod_now_capsule_tick(
                current_tick,
                home_active &&
                    !crazypod_scene_transition_active(),
                wheel_touch_active);
        }
        if(!locked && !crazypod_scene_transition_active()) {
            crazypod_playback_tick_wave(current_tick);
        }
        if(crazypod_frameclock_due(&lvgl_clock, current_tick)) {
            if(!locked && !crazypod_scene_transition_active())
                crazypod_render_scheduler_refresh_rows();
            lv_timer_handler();
            crazypod_frameclock_schedule_next(&lvgl_clock, current_tick);
        }
        if(!locked) {
            int coverflow_feedback;

            if(crazypod_desktop_motion_active())
                keep_cpu_boosted(CRAZYPOD_CPU_BOOST_TAIL_TICKS);
            crazypod_desktop_render_icon(
                appearance_tile_size(),
                crazypod_shell_product_active() ||
                modal_prompt_visible() ||
                crazypod_scene_transition_owns_framebuffer());
            if(!crazypod_scene_transition_active())
                crazypod_coverflow_tick();
            coverflow_feedback =
                crazypod_coverflow_take_wheel_feedback();
            if(coverflow_feedback != 0)
                play_wheel_feedback(
                    coverflow_feedback < 0
                        ? BUTTON_SCROLL_BACK
                        : BUTTON_SCROLL_FWD);
            crazypod_playback_sync_album_flow();
        }
        crazypod_present_tick();
        crazypod_scene_transition_service();
        {
            enum crazypod_screen_recording_event recording_event =
                crazypod_screen_recording_service(current_tick);

#ifdef SIMULATOR
            if(simulator_recording_pending &&
               recording_event ==
                   CRAZYPOD_SCREEN_RECORDING_EVENT_STARTED) {
                simulator_recording_due = current_tick +
                    simulator_recording_seconds * HZ;
            }
            crazypod_scene_transition_demo_service(
                recording_event, current_tick);
#endif
            crazypod_screenshot_feedback_show_recording_event(
                recording_event);
        }
        if(!locked)
            crazypod_playback_service_after_unlock(
                crazypod_present_sequence());
#if defined(CRAZYPOD_REPRO_DIAGNOSTICS) && \
    !defined(SIMULATOR)
        crazypod_miniapp_repro_service(
            current_tick);
        if(crazypod_miniapp_repro_cpu_boost_requested())
            keep_cpu_boosted(HZ / 10);
#endif
#ifdef SIMULATOR
        crazypod_miniapp_repro_service(
            current_tick);
        if(simulator_recording_pending &&
           !TIME_BEFORE(current_tick, simulator_recording_due)) {
            (void)crazypod_screen_recording_stop(current_tick);
            simulator_recording_pending = false;
            if(getenv("CRAZYPOD_SIM_EXIT_AFTER_RECORD") != NULL)
                exit(0);
        }
        if(simulator_snapshot_pending &&
           !TIME_BEFORE(current_tick, simulator_snapshot_due)) {
            if(simulator_snapshot_stage == 0) {
                simulator_snapshot_pending =
                    simulator_prepare_snapshot();
                simulator_snapshot_stage = 1;
                simulator_snapshot_due =
                    current_tick + simulator_snapshot_settle;
            }
            else {
                lv_refr_now(display);
                crazypod_present_tick();
                crazypod_simulator_snapshot_write_profile();
                screen_dump();
                simulator_snapshot_pending = false;
                if(getenv(
                       "CRAZYPOD_SIM_EXIT_AFTER_DUMP") != NULL)
                    exit(0);
            }
        }
#endif
        /* Delayed or paused animations neither hold the
         * boost nor block its release. Lock-screen motion
         * (hold-to-unlock, opening, desktop prewarm) renews
         * explicitly; animations behind the lock screen do
         * not, matching cpu_boost_work_active(). */
        if(locked ? crazypod_lock_screen_motion_active()
                  : lv_anim_activity(NULL))
            keep_cpu_boosted(CRAZYPOD_CPU_BOOST_TAIL_TICKS);
        if(crazypod_artwork_busy() || crazypod_photos_busy() ||
           crazypod_videos_busy())
            keep_cpu_boosted(CRAZYPOD_CPU_BOOST_TAIL_TICKS);
        if(crazypod_music_is_scanning() && !locked)
            keep_cpu_boosted(CRAZYPOD_CPU_BOOST_TAIL_TICKS);
        if(!cpu_boost_work_active(locked) &&
           crazypod_cpu_boost_deadline_reached(
               current_tick, boost_until))
            set_cpu_boost(false);
    }
}

#endif
