#include "config.h"

#include "../../crazypod_l10n.h"

#ifdef IPOD_6G

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "button.h"
#include "kernel.h"

#include "../../crazypod_appearance.h"
#include "../../crazypod_apps.h"
#include "../../crazypod_frameclock.h"
#include "../../crazypod_icons.h"
#include "../../crazypod_wallpaper.h"
#include "../presentation/crazypod_hold_feedback.h"
#include "../presentation/crazypod_ui_widgets.h"
#include "crazypod_app_catalog.h"
#include "crazypod_desktop.h"
#include "crazypod_desktop_native.h"
#include "crazypod_now_capsule.h"
#include "crazypod_status_bar.h"

#define COLOR_WHITE 0xFFFFFF
#define HOME_POSITION_ONE (1L << 16)
#define HOME_WHEEL_POSITIONS 96
#define HOME_WHEEL_CLICKS_PER_DETENT 8
#define HOME_WHEEL_RELEASE_TICKS \
    (((HZ * 6) / 100) > 0 ? ((HZ * 6) / 100) : 1)
#define HOME_SPRING_STIFFNESS 503
#define HOME_SPRING_DAMPING 37
#define HOME_SPRING_POSITION_EPSILON (HOME_POSITION_ONE / 1024)
#define HOME_SPRING_VELOCITY_EPSILON (HOME_POSITION_ONE / 64)
#define HOME_INDICATOR_WIDTH 5
#define HOME_SELECTED_INDICATOR_WIDTH 14
#define HOME_INDICATOR_GAP 4

static struct crazypod_desktop_host desktop_host;
static lv_obj_t *screen;
static lv_obj_t *wallpaper;
static lv_obj_t *title;
static lv_obj_t *indicators[CRAZYPOD_APP_COUNT];
/* Last applied selection chrome, so a detent only writes
 * the LVGL setters that actually changed. Every setter
 * invalidates its object, so
 * rewriting all sixteen indicators per detent repainted
 * the whole strip even though moving the selection by
 * one only changes two of them. */
static char title_applied[64];
static int indicator_applied_x[CRAZYPOD_APP_COUNT];
static int indicator_applied_width[CRAZYPOD_APP_COUNT];
static int indicator_applied_opa[CRAZYPOD_APP_COUNT];
static bool indicator_applied_visible[CRAZYPOD_APP_COUNT];
static bool chrome_applied_valid;
static int selected_app;
static int32_t position_q16;
static int32_t spring_velocity_q16;
static long motion_last_tick;
static long wheel_last_seen;
static int wheel_position;
static int wheel_detent_accumulator;
static int wheel_feedback_direction;
static bool desktop_active;
/* Home wallpaper pixels are not read at create time:
 * boot presents the lock screen first, so the desktop
 * is built underneath it and its wallpaper (a
 * 153,600-byte store read or a decode, plus the
 * 307,200-byte default BMP) is ensured in an idle
 * slice after the lock frame. */
static bool wallpaper_loaded;
static bool wheel_tracking;
static bool springing;
static lv_obj_t *hold_feedback_root;
static bool hold_feedback_teardown_pending;
static int prewarm_cursor;
static struct crazypod_hold_feedback hold_feedback;
/* Visible apps as catalogue indices, rebuilt only when
 * the persisted menu order or enabled mask changes.
 * The uncached lookups rescanned the order, the known
 * table and the catalogue for every icon of every
 * scroll frame and twice per spring tick. The export
 * fingerprint (16 order bytes + mask) is the exact
 * input those lookups depend on, so a settings change
 * is picked up on the next frame with no invalidation
 * call to forget. */
static int visible_catalog_indices[CRAZYPOD_APP_COUNT];
static int visible_catalog_count;
static uint8_t visible_order_cache[CRAZYPOD_APP_COUNT];
static uint32_t visible_mask_cache;
static bool visible_cache_valid;

static int visible_app_count(void)
{
    uint8_t order[CRAZYPOD_APP_COUNT];
    uint32_t mask;
    int i;

    crazypod_apps_export(order, sizeof(order), &mask);
    if(visible_cache_valid && mask == visible_mask_cache &&
       memcmp(order, visible_order_cache, sizeof(order)) == 0)
        return visible_catalog_count;
    memcpy(visible_order_cache, order, sizeof(order));
    visible_mask_cache = mask;
    visible_catalog_count = 0;
    for(i = 0; i < CRAZYPOD_APP_COUNT; ++i) {
        enum crazypod_app_id id =
            (enum crazypod_app_id)order[i];

        if(crazypod_apps_is_enabled(id))
            visible_catalog_indices[visible_catalog_count++] =
                crazypod_app_catalog_index(id);
    }
    visible_cache_valid = true;
    return visible_catalog_count;
}

static int visible_catalog_index(int index)
{
    if(index < 0 || index >= visible_app_count())
        return -1;
    return visible_catalog_indices[index];
}

static void hold_feedback_teardown_ready(lv_event_t *event)
{
    lv_display_t *display = lv_event_get_target(event);

    lv_display_remove_event_cb_with_user_data(
        display, hold_feedback_teardown_ready, NULL);
    if(!hold_feedback_teardown_pending)
        return;
    hold_feedback_teardown_pending = false;
    crazypod_desktop_native_restore_after_modal();
}

static const struct crazypod_app_descriptor *visible_app(int index)
{
    return crazypod_app_catalog_at(visible_catalog_index(index));
}

static void update_selection_chrome(void)
{
    int visible_count = visible_app_count();
    int indicator_strip_width = visible_count > 0
        ? HOME_SELECTED_INDICATOR_WIDTH +
            (visible_count - 1) *
                (HOME_INDICATOR_WIDTH + HOME_INDICATOR_GAP)
        : 0;
    int indicator_x = (LCD_WIDTH - indicator_strip_width) / 2;
    const struct crazypod_app_descriptor *selected =
        visible_app(selected_app);
    int i;

    if(title != NULL && selected != NULL &&
       (!chrome_applied_valid ||
        strcmp(title_applied, selected->name) != 0)) {
        lv_point_t text_size;
        int title_width;

        CP_LV_LABEL_SET_TEXT(title, selected->name);
        snprintf(title_applied, sizeof(title_applied),
                 "%s", selected->name);
        /* Size the label to the text instead of the full
         * screen width: the dirty area then covers the
         * name, not a 320px strip of wallpaper, on every
         * detent. The 2px each side keeps the outline
         * stroke inside the label. */
        lv_text_get_size(
            &text_size, lv_label_get_text(title),
            lv_obj_get_style_text_font(title, LV_PART_MAIN),
            0, 0, LV_COORD_MAX, LV_TEXT_FLAG_EXPAND);
        title_width = text_size.x + 4;
        if(title_width > LCD_WIDTH)
            title_width = LCD_WIDTH;
        lv_obj_set_width(title, title_width);
        lv_obj_set_pos(title, (LCD_WIDTH - title_width) / 2, 150);
    }
    for(i = 0; i < CRAZYPOD_APP_COUNT; ++i) {
        int width = i == selected_app
            ? HOME_SELECTED_INDICATOR_WIDTH
            : HOME_INDICATOR_WIDTH;
        int opa = i == selected_app ? LV_OPA_COVER : 140;
        bool visible = i < visible_count;

        if(indicators[i] == NULL)
            continue;
        if(!visible) {
            if(!chrome_applied_valid ||
               indicator_applied_visible[i]) {
                lv_obj_add_flag(
                    indicators[i], LV_OBJ_FLAG_HIDDEN);
                indicator_applied_visible[i] = false;
            }
            continue;
        }
        if(!chrome_applied_valid ||
           !indicator_applied_visible[i]) {
            lv_obj_remove_flag(
                indicators[i], LV_OBJ_FLAG_HIDDEN);
            indicator_applied_visible[i] = true;
            indicator_applied_x[i] = -1;
            indicator_applied_width[i] = -1;
            indicator_applied_opa[i] = -1;
        }
        if(indicator_applied_x[i] != indicator_x) {
            lv_obj_set_x(indicators[i], indicator_x);
            indicator_applied_x[i] = indicator_x;
        }
        if(indicator_applied_width[i] != width) {
            lv_obj_set_width(indicators[i], width);
            indicator_applied_width[i] = width;
        }
        if(indicator_applied_opa[i] != opa) {
            lv_obj_set_style_bg_opa(indicators[i], opa, 0);
            indicator_applied_opa[i] = opa;
        }
        indicator_x += width + HOME_INDICATOR_GAP;
    }
    chrome_applied_valid = true;
}

static void layout(void)
{
    update_selection_chrome();
    crazypod_desktop_native_invalidate(false);
}

static int clamp_selected(int selected)
{
    int count = visible_app_count();

    if(selected < 0)
        return 0;
    if(selected >= count)
        return count > 0 ? count - 1 : 0;
    return selected;
}

static int32_t selected_position_q16(void)
{
    return selected_app * HOME_POSITION_ONE;
}

static void start_spring(void)
{
    springing = position_q16 != selected_position_q16() ||
        spring_velocity_q16 != 0;
    if(springing)
        crazypod_desktop_native_invalidate(false);
}

#ifdef HAVE_WHEEL_POSITION
static bool set_selected_target(int selected)
{
    selected = clamp_selected(selected);

    if(selected == selected_app)
        return false;
    selected_app = selected;
    update_selection_chrome();
    start_spring();
    return true;
}
#endif

static void advance_spring_tick(int32_t maximum)
{
    int32_t target = selected_position_q16();
    int64_t acceleration;

    if(!springing)
        return;
    acceleration =
        (int64_t)(target - position_q16) * HOME_SPRING_STIFFNESS -
        (int64_t)spring_velocity_q16 * HOME_SPRING_DAMPING;
    spring_velocity_q16 += (int32_t)(acceleration / HZ);
    position_q16 += spring_velocity_q16 / HZ;
    if(position_q16 < 0) {
        position_q16 = 0;
        if(spring_velocity_q16 < 0)
            spring_velocity_q16 = 0;
    }
    else if(position_q16 > maximum) {
        position_q16 = maximum;
        if(spring_velocity_q16 > 0)
            spring_velocity_q16 = 0;
    }
    if(position_q16 >= target - HOME_SPRING_POSITION_EPSILON &&
       position_q16 <= target + HOME_SPRING_POSITION_EPSILON &&
       spring_velocity_q16 >= -HOME_SPRING_VELOCITY_EPSILON &&
       spring_velocity_q16 <= HOME_SPRING_VELOCITY_EPSILON) {
        position_q16 = target;
        spring_velocity_q16 = 0;
        springing = false;
    }
}

#ifdef HAVE_WHEEL_POSITION
static void apply_wheel_clicks(int delta)
{
    int direction;

    wheel_detent_accumulator += delta;
    while(wheel_detent_accumulator >= HOME_WHEEL_CLICKS_PER_DETENT ||
          wheel_detent_accumulator <= -HOME_WHEEL_CLICKS_PER_DETENT) {
        direction = wheel_detent_accumulator < 0 ? -1 : 1;
        if(!set_selected_target(selected_app + direction)) {
            wheel_detent_accumulator = 0;
            if((direction < 0 && spring_velocity_q16 < 0) ||
               (direction > 0 && spring_velocity_q16 > 0))
                spring_velocity_q16 = 0;
            return;
        }
        wheel_detent_accumulator -=
            direction * HOME_WHEEL_CLICKS_PER_DETENT;
        wheel_feedback_direction = direction;
    }
}

static void sample_wheel(long now)
{
    int current = wheel_status();

    if(current >= 0) {
        current %= HOME_WHEEL_POSITIONS;
        if(!wheel_tracking) {
            wheel_tracking = true;
            wheel_position = current;
            wheel_detent_accumulator = 0;
            motion_last_tick = now;
        }
        else {
            int delta = current - wheel_position;

            if(delta < -HOME_WHEEL_POSITIONS / 2)
                delta += HOME_WHEEL_POSITIONS;
            else if(delta > HOME_WHEEL_POSITIONS / 2)
                delta -= HOME_WHEEL_POSITIONS;
            wheel_position = current;
            if(delta != 0)
                apply_wheel_clicks(delta);
        }
        wheel_last_seen = now;
        return;
    }
    if(wheel_tracking &&
       !TIME_BEFORE(now,
                    wheel_last_seen + HOME_WHEEL_RELEASE_TICKS)) {
        wheel_tracking = false;
        wheel_position = -1;
        wheel_detent_accumulator = 0;
        motion_last_tick = now;
    }
}
#endif

static void advance_motion(long now)
{
    long elapsed = now - motion_last_tick;
    long steps;

    if(elapsed <= 0)
        return;
    motion_last_tick = now;
    if(elapsed > HZ / 2) {
        bool was_springing = springing;

        position_q16 = selected_position_q16();
        spring_velocity_q16 = 0;
        springing = false;
        if(was_springing)
            crazypod_desktop_native_invalidate(false);
        return;
    }
    {
        bool was_springing = springing;
        int count = visible_app_count();
        int32_t maximum =
            (count > 0 ? count - 1 : 0) * HOME_POSITION_ONE;

        for(steps = 0; steps < elapsed; ++steps)
            advance_spring_tick(maximum);
        /* Invalidate on the settling frame too: it can
         * land a pixel from the last springing frame,
         * which otherwise stayed on the panel at rest.
         * The native renderer drops the redraw when the
         * integer centres did not move, so this costs
         * no present in that case. */
        if(springing || was_springing)
            crazypod_desktop_native_invalidate(false);
    }
}

lv_obj_t *crazypod_desktop_create(
    long now, const lv_font_t *metadata_font,
    const struct crazypod_desktop_host *host)
{
    int i;

    memset(&desktop_host, 0, sizeof(desktop_host));
    if(host != NULL)
        desktop_host = *host;
    (void)now;
    chrome_applied_valid = false;
    title_applied[0] = '\0';
    screen = lv_obj_create(NULL);
    crazypod_ui_widget_make_plain(screen);
    lv_obj_set_style_bg_color(
        screen, lv_color_hex(crazypod_appearance_home_color()), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    wallpaper_loaded = false;
    wallpaper = lv_image_create(screen);
    lv_obj_add_flag(wallpaper, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_pos(wallpaper, 0, 0);
    lv_obj_remove_flag(wallpaper, LV_OBJ_FLAG_CLICKABLE);
    crazypod_status_bar_create(0, screen);

    title = crazypod_ui_widget_label(
        screen,
        visible_app(0) != NULL ? visible_app(0)->name : "",
        &lv_font_montserrat_16, COLOR_WHITE, LV_OPA_COVER);
    lv_obj_set_width(title, LCD_WIDTH);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(title, 0, 150);
    /* White text sits directly on the wallpaper, which
     * can be a bright custom image or a light background
     * color; a dark outline (as on the lock screen)
     * keeps the app name readable either way. */
    lv_obj_set_style_text_outline_stroke_color(
        title, lv_color_hex(0x000000), 0);
    lv_obj_set_style_text_outline_stroke_width(title, 1, 0);
    lv_obj_set_style_text_outline_stroke_opa(title, 170, 0);
    for(i = 0; i < CRAZYPOD_APP_COUNT; ++i)
        /* Plain white dots, no border or shadow: the
         * selected dot is wider and fully opaque, the
         * rest are smaller at 140 opacity. */
        indicators[i] = crazypod_ui_widget_box(
            screen, 0, 169, 5, 4,
            LV_RADIUS_CIRCLE, COLOR_WHITE, 140);

    crazypod_now_capsule_create(screen, metadata_font);
    selected_app = 0;
    position_q16 = 0;
    spring_velocity_q16 = 0;
    motion_last_tick = now;
    wheel_last_seen = now;
    wheel_position = -1;
    wheel_detent_accumulator = 0;
    wheel_feedback_direction = 0;
    desktop_active = true;
    wheel_tracking = false;
    springing = false;
#ifdef HAVE_WHEEL_POSITION
    wheel_send_events(false);
#endif
    prewarm_cursor = 0;
    crazypod_desktop_native_reset();
    layout();
    if(desktop_host.create_corner_masks != NULL)
        desktop_host.create_corner_masks(screen, 0);
    return screen;
}

lv_obj_t *crazypod_desktop_screen(void)
{
    return screen;
}

int crazypod_desktop_selected(void)
{
    return selected_app;
}

void crazypod_desktop_set_selected(int selected, bool animated)
{
    selected = clamp_selected(selected);
    wheel_tracking = false;
    wheel_detent_accumulator = 0;
    motion_last_tick = current_tick;
    if(animated) {
        if(selected != selected_app) {
            selected_app = selected;
            update_selection_chrome();
        }
        start_spring();
    }
    else {
        selected_app = selected;
        position_q16 = selected * HOME_POSITION_ONE;
        spring_velocity_q16 = 0;
        springing = false;
        layout();
    }
}

void crazypod_desktop_move_selection(int direction)
{
    int count = visible_app_count();
    int selected = selected_app + direction;

    if(count <= 1 || direction == 0 ||
       selected < 0 || selected >= count ||
       selected == selected_app)
        return;
    crazypod_desktop_set_selected(selected, true);
}

void crazypod_desktop_set_active(bool active, long now)
{
    desktop_active = active;
#ifdef HAVE_WHEEL_POSITION
    wheel_send_events(!active);
#endif
    if(active)
        return;
    wheel_tracking = false;
    wheel_position = -1;
    wheel_detent_accumulator = 0;
    wheel_feedback_direction = 0;
    advance_motion(now);
    position_q16 = selected_app * HOME_POSITION_ONE;
    spring_velocity_q16 = 0;
    springing = false;
}

void crazypod_desktop_tick(long now)
{
    if(!desktop_active)
        return;
#ifdef HAVE_WHEEL_POSITION
    sample_wheel(now);
#else
    (void)now;
#endif
    advance_motion(now);
}

void crazypod_desktop_tick_motion(long now)
{
    if(!desktop_active)
        return;
    advance_motion(now);
}

bool crazypod_desktop_motion_active(void)
{
    return desktop_active &&
        (wheel_tracking || springing);
}

bool crazypod_desktop_wheel_touch_active(void)
{
#ifdef HAVE_WHEEL_POSITION
    return desktop_active && wheel_touch_status();
#else
    return false;
#endif
}

int crazypod_desktop_take_wheel_feedback(void)
{
    int direction = wheel_feedback_direction;

    wheel_feedback_direction = 0;
    return direction;
}

bool crazypod_desktop_hold_feedback_visible(void)
{
    return hold_feedback_root != NULL ||
        hold_feedback_teardown_pending;
}

void crazypod_desktop_hold_feedback_dismiss(
    bool preserve_underlay)
{
    lv_obj_t *root = hold_feedback_root;
    lv_display_t *display;

    if(root == NULL)
        return;
    if(preserve_underlay)
        crazypod_desktop_native_preserve_modal_underlay();
    crazypod_hold_feedback_dismiss(&hold_feedback);
    hold_feedback_root = NULL;
    hold_feedback_teardown_pending = true;
    display = lv_obj_get_display(root);
    lv_display_remove_event_cb_with_user_data(
        display, hold_feedback_teardown_ready, NULL);
    lv_display_add_event_cb(
        display, hold_feedback_teardown_ready,
        LV_EVENT_REFR_READY, NULL);
    lv_obj_delete(root);
}

void crazypod_desktop_hold_feedback_begin(
    const char *symbol, int duration_ms)
{
    if(!desktop_active ||
       screen == NULL || !lv_obj_is_valid(screen) ||
       crazypod_desktop_hold_feedback_visible())
        return;
    crazypod_desktop_native_prepare_modal();
    hold_feedback_root = crazypod_ui_widget_box(
        screen, 0, 0, LCD_WIDTH, LCD_HEIGHT,
        0, 0x000000, LV_OPA_TRANSP);
    lv_obj_remove_flag(
        hold_feedback_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_foreground(hold_feedback_root);
    (void)crazypod_desktop_native_create_modal_underlay(
        hold_feedback_root);
    crazypod_hold_feedback_begin_topbar(
        &hold_feedback, hold_feedback_root,
        symbol, duration_ms);
    if(hold_feedback.root == NULL)
        crazypod_desktop_hold_feedback_dismiss(false);
}

void crazypod_desktop_ensure_wallpaper(void)
{
    const lv_image_dsc_t *image;

    if(screen == NULL || wallpaper_loaded)
        return;
    wallpaper_loaded = true;
    image = crazypod_custom_home_wallpaper();
    if(image == NULL &&
       crazypod_appearance_get()->home_wallpaper[0] == '\0' &&
       crazypod_appearance_get()->home_background == 0)
        image = crazypod_default_wallpaper();
    if(image != NULL) {
        lv_image_set_src(wallpaper, image);
        lv_obj_remove_flag(wallpaper, LV_OBJ_FLAG_HIDDEN);
        /* Background colour stays as create set it
         * (appearance home colour), exactly as when the
         * wallpaper loaded inside create. */
    }
    /* No full-screen invalidate: this runs under the
     * lock screen, and the unlock reveal invalidates
     * the desktop itself. lv_image_set_src already
     * invalidated the wallpaper object. */
}

void crazypod_desktop_refresh_appearance(void)
{
    const lv_image_dsc_t *custom =
        crazypod_custom_home_wallpaper();

    if(screen == NULL)
        return;
    wallpaper_loaded = true;
    if(custom != NULL) {
        lv_image_set_src(wallpaper, custom);
        lv_obj_remove_flag(wallpaper, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_color(
            screen, lv_color_hex(0x141419), 0);
    }
    else if(crazypod_appearance_get()->home_wallpaper[0] == '\0' &&
            crazypod_appearance_get()->home_background == 0 &&
            crazypod_default_wallpaper() != NULL) {
        lv_image_set_src(wallpaper, crazypod_default_wallpaper());
        lv_obj_remove_flag(wallpaper, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_color(
            screen, lv_color_hex(0x141419), 0);
    }
    else {
        lv_obj_add_flag(wallpaper, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_color(
            screen, lv_color_hex(crazypod_appearance_home_color()), 0);
    }
    crazypod_icons_load_theme(crazypod_appearance_get()->icon_theme);
    crazypod_desktop_native_invalidate_icons();
    prewarm_cursor = 0;
    crazypod_now_capsule_refresh_material();
    crazypod_now_capsule_refresh_appearance();
    crazypod_desktop_native_invalidate(true);
    /* Appearance/language changes can rename the selected
     * app without changing its source string; force the
     * chrome cache to reapply once. */
    chrome_applied_valid = false;
    layout();
    if(desktop_host.refresh_corner_masks != NULL)
        desktop_host.refresh_corner_masks();
    if(desktop_host.refresh_lock_appearance != NULL)
        desktop_host.refresh_lock_appearance();
    lv_obj_invalidate(screen);
}

/* Centred icon a few pixels larger than its neighbours
 * (default tile 120: 124 centred, 116 beside it). The
 * size follows the animated position, not the detent
 * selection, so while scrolling the two icons crossing
 * the centre trade sizes continuously and the emphasis
 * never jumps ahead of the icon it belongs to. Sizes
 * are quantized to even pixels: a crossing icon then
 * re-scales in at most four steps per detent instead
 * of every frame, and only its own cache slot. */
static int desktop_icon_size(
    int tile_size, int index, int32_t position)
{
    int selected_size = (tile_size + tile_size / 24 + 1) & ~1;
    int normal_size = (tile_size - tile_size / 24 + 1) & ~1;
    int32_t distance = index * HOME_POSITION_ONE - position;
    int size;

    if(selected_size > 124)
        selected_size = 124;
    if(distance < 0)
        distance = -distance;
    if(distance >= HOME_POSITION_ONE)
        return normal_size;
    size = normal_size + (int)(((int64_t)
        (selected_size - normal_size) *
        (HOME_POSITION_ONE - distance)) >> 16);
    size = (size + 1) & ~1;
    if(size < normal_size)
        size = normal_size;
    if(size > selected_size)
        size = selected_size;
    return size;
}

static void render_desktop_icons(
    int tile_size, bool blocked, bool snapshot)
{
    bool rendered;
    uint32_t render_started_us;
    int count = visible_app_count();
    int app_indices[CRAZYPOD_DESKTOP_NATIVE_MAX_VISIBLE];
    int centers_x[CRAZYPOD_DESKTOP_NATIVE_MAX_VISIBLE];
    int icon_sizes[CRAZYPOD_DESKTOP_NATIVE_MAX_VISIBLE];
    int widest = (tile_size + tile_size / 24 + 1) & ~1;
    int whole = position_q16 >> 16;
    int spacing = tile_size + 6;
    int first = whole - 2;
    int visible = 0;
    int index;

    if(blocked)
        return;
    for(index = first;
        index < first + CRAZYPOD_DESKTOP_NATIVE_MAX_VISIBLE;
        ++index) {
        int center_x;

        if(index < 0 || index >= count)
            continue;
        center_x = 160 + (int)(((int64_t)
            (index * HOME_POSITION_ONE - position_q16) * spacing) >> 16);
        /* Cull by the widest (centred) size so an icon
         * growing toward the centre is never dropped a
         * frame early at the screen edge. */
        if(center_x + widest / 2 <= 0 ||
           center_x - widest / 2 >= LCD_WIDTH)
            continue;
        app_indices[visible] = visible_catalog_index(index);
        centers_x[visible] = center_x;
        icon_sizes[visible] = desktop_icon_size(
            tile_size, index, position_q16);
        ++visible;
    }
    render_started_us = crazypod_monotonic_usec();
    rendered = snapshot
        ? crazypod_desktop_native_render_snapshot(
            app_indices, centers_x, icon_sizes, visible)
        : crazypod_desktop_native_render(
            app_indices, centers_x, icon_sizes, visible, false);
    if(!rendered)
        return;
    if(snapshot)
        return;
    crazypod_present_note_render(
        CRAZYPOD_RENDER_HOME,
        crazypod_monotonic_usec() - render_started_us);
}

void crazypod_desktop_render_icon(
    int tile_size, bool blocked)
{
    /* Called every unlocked main-loop iteration; when
     * the band is clean the native renderer would only
     * early-return after this file rebuilt the visible
     * icon list with catalogue lookups. Skip that work
     * (up to 50 times a second during other animations)
     * until something invalidates the band. */
    if(blocked || !crazypod_desktop_native_dirty())
        return;
    render_desktop_icons(tile_size, blocked, false);
}

void crazypod_desktop_render_icon_snapshot(int tile_size)
{
    render_desktop_icons(tile_size, false, true);
}

void crazypod_desktop_prewarm_reset(void)
{
    prewarm_cursor = 0;
}

bool crazypod_desktop_prewarm_step(int tile_size)
{
    int count = visible_app_count();
    int index = -1;

    if(screen == NULL || count <= 0)
        return false;
    /* Nearest to the selection first: the selected icon
     * and its visible neighbours are what the unlock
     * transition and the first scroll need; the rest
     * follow while the lock screen stays up. The cursor
     * walks attempts, not icons: with the selection at
     * an edge half the attempts land out of range, and
     * counting them against the icon total used to stop
     * halfway through the catalogue, leaving the far
     * icons to load from disk mid-scroll. Walk until a
     * real icon is found; 2 * count attempts always
     * cover every index. */
    while(prewarm_cursor < 2 * count) {
        int distance = (prewarm_cursor + 1) / 2;
        int candidate = (prewarm_cursor % 2 == 0)
            ? selected_app + distance
            : selected_app - distance;

        ++prewarm_cursor;
        if(candidate >= 0 && candidate < count) {
            index = candidate;
            break;
        }
    }
    if(index < 0)
        return false;
    {
        int app_index = visible_catalog_index(index);

        /* Prewarm at the size this icon is first drawn
         * at, so the centred icon does not re-scale on
         * the unlock frame. Already-warm icons at the
         * right size return immediately, so re-walking
         * the catalogue each lock is cheap and only the
         * icons whose centred/neighbour size changed
         * with a new selection actually re-scale. */
        (void)crazypod_desktop_native_prewarm_icon(
            app_index,
            desktop_icon_size(tile_size, index,
                              selected_app * HOME_POSITION_ONE));
    }
    /* More remain while an unvisited attempt could
     * still land on a real icon. */
    while(prewarm_cursor < 2 * count) {
        int distance = (prewarm_cursor + 1) / 2;
        int candidate = (prewarm_cursor % 2 == 0)
            ? selected_app + distance
            : selected_app - distance;

        if(candidate >= 0 && candidate < count)
            return true;
        ++prewarm_cursor;
    }
    return false;
}

#endif
