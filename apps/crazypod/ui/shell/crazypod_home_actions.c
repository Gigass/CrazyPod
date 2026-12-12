#include "config.h"

#include "../../crazypod_l10n.h"

#ifdef IPOD_6G

#include <stdio.h>
#include <string.h>

#include "backlight.h"
#include "button.h"
#include "iap-usb.h"
#include "misc.h"
#include "settings.h"
#include "sound.h"

#include "../../crazypod_state.h"
#include "../presentation/crazypod_menu_icon_assets.h"
#include "../presentation/crazypod_overlay_glass.h"
#include "../presentation/crazypod_popup_layout.h"
#include "../presentation/crazypod_popup_motion.h"
#include "../presentation/crazypod_ui_widgets.h"
#include "crazypod_desktop_native.h"
#include "crazypod_home_actions.h"

#define COLOR_WHITE 0xFFFFFF
#define COLOR_ACCENT 0xDBD1BD
#define COLOR_INK 0x141418
#define COLOR_LIGHT_ACCENT 0xFA233B
#define HOME_ACTION_COUNT 4
#define HOME_ACTION_ICON_CIRCLE_SIZE 42

enum home_action {
    HOME_ACTION_QUEUE = 0,
    HOME_ACTION_BRIGHTNESS,
    HOME_ACTION_VOLUME,
    HOME_ACTION_APPEARANCE,
};

struct home_actions_state {
    lv_obj_t *parent;
    lv_obj_t *root;
    lv_obj_t *panel;
    lv_obj_t *cells[HOME_ACTION_COUNT];
    lv_obj_t *icons[HOME_ACTION_COUNT];
    lv_obj_t *circles[HOME_ACTION_COUNT];
    lv_obj_t *sun;
    lv_obj_t *moon;
    lv_obj_t *detail;
    lv_obj_t *caption;
    lv_obj_t *level_arc;
    lv_obj_t *level_value;
    enum home_action selected;
    bool adjusting;
    bool light;
    struct crazypod_home_actions_callbacks callbacks;
};

static struct home_actions_state actions;

static bool appearance_dark(void)
{
    return actions.callbacks.appearance_dark != NULL &&
        actions.callbacks.appearance_dark();
}

static const char *action_title(enum home_action action)
{
    switch(action) {
    case HOME_ACTION_QUEUE:
        return CP_TR("Playback Queue");
    case HOME_ACTION_BRIGHTNESS:
        return CP_TR("Brightness");
    case HOME_ACTION_VOLUME:
        return CP_TR("VOLUME");
    case HOME_ACTION_APPEARANCE:
        return appearance_dark()
            ? CP_TR("Appearance: Dark")
            : CP_TR("Appearance: Light");
    }
    return "";
}

static enum crazypod_menu_icon action_icon(enum home_action action)
{
    switch(action) {
    case HOME_ACTION_QUEUE:
        return CRAZYPOD_MENU_ICON_QUEUE;
    case HOME_ACTION_BRIGHTNESS:
        return CRAZYPOD_MENU_ICON_BRIGHTNESS;
    case HOME_ACTION_VOLUME:
        return CRAZYPOD_MENU_ICON_SPEAKER;
    case HOME_ACTION_APPEARANCE:
        return CRAZYPOD_MENU_ICON_NONE;
    }
    return CRAZYPOD_MENU_ICON_NONE;
}

static lv_obj_t *make_box(
    lv_obj_t *parent, int x, int y, int width, int height,
    int radius, uint32_t color, lv_opa_t opacity)
{
    return crazypod_ui_widget_box(
        parent, x, y, width, height, radius, color, opacity);
}

static lv_obj_t *make_label(
    lv_obj_t *parent, const char *text, const lv_font_t *font,
    uint32_t color, lv_opa_t opacity)
{
    return crazypod_ui_widget_label(
        parent, text, font, color, opacity);
}

static uint32_t ink_color(void)
{
    return actions.light ? COLOR_INK : COLOR_WHITE;
}

static uint32_t accent_color(void)
{
    return actions.light ? COLOR_LIGHT_ACCENT : COLOR_ACCENT;
}

static void clear_objects(void)
{
    actions.root = NULL;
    actions.panel = NULL;
    memset(actions.cells, 0, sizeof(actions.cells));
    memset(actions.icons, 0, sizeof(actions.icons));
    memset(actions.circles, 0, sizeof(actions.circles));
    actions.sun = NULL;
    actions.moon = NULL;
    actions.detail = NULL;
    actions.caption = NULL;
    actions.level_arc = NULL;
    actions.level_value = NULL;
}

static void delete_overlay(void)
{
    if(actions.panel != NULL && lv_obj_is_valid(actions.panel))
        lv_anim_delete(actions.panel, NULL);
    if(actions.root != NULL && lv_obj_is_valid(actions.root))
        lv_obj_delete(actions.root);
    clear_objects();
}

static void begin_overlay(int width, int height)
{
    struct crazypod_popup_geometry geometry =
        crazypod_popup_centered_geometry(width, height);

    delete_overlay();
    actions.light = !appearance_dark();
    crazypod_ui_widget_set_light_mode(actions.light);
    actions.root = make_box(
        actions.parent, 0, 0, LCD_WIDTH, LCD_HEIGHT,
        0, 0x000000, LV_OPA_TRANSP);
    lv_obj_remove_flag(actions.root, LV_OBJ_FLAG_CLICKABLE);
    if(actions.light) {
        lv_obj_t *page;

        crazypod_desktop_native_discard_modal_underlay();
        page = crazypod_overlay_glass_panel(
            actions.root, 0, 32, LCD_WIDTH, LCD_HEIGHT - 32);
        lv_obj_remove_flag(page, LV_OBJ_FLAG_CLICKABLE);
        geometry.x = (LCD_WIDTH - width) / 2;
        geometry.y = 32 + (LCD_HEIGHT - 32 - height) / 2;
        actions.panel = make_box(
            page, geometry.x, geometry.y - 32,
            width, height, 0, 0x000000, LV_OPA_TRANSP);
        lv_obj_remove_flag(
            actions.panel, LV_OBJ_FLAG_CLICKABLE);
        return;
    }
    (void)crazypod_desktop_native_create_modal_underlay(actions.root);
    actions.panel = crazypod_overlay_glass_panel(
        actions.root, geometry.x, geometry.y,
        geometry.width, geometry.height);
    crazypod_popup_animate(actions.panel, geometry.y);
}

/* The appearance cell is identical to the other three:
 * same translucent glass disc, no colour of its own.
 * Only the line glyph changes with the mode: a sun in
 * light mode, a crescent moon in dark mode. */
static void refresh_appearance_button(void)
{
    int index = (int)HOME_ACTION_APPEARANCE;
    bool dark = appearance_dark();
    bool selected = actions.selected == HOME_ACTION_APPEARANCE;

    if(actions.circles[index] == NULL ||
       !lv_obj_is_valid(actions.circles[index]))
        return;
    lv_obj_set_style_bg_color(
        actions.circles[index],
        lv_color_hex(ink_color()), 0);
    lv_obj_set_style_bg_opa(actions.circles[index], 20, 0);
    lv_obj_set_style_border_width(actions.circles[index], 0, 0);
    if(actions.sun != NULL && lv_obj_is_valid(actions.sun)) {
        lv_obj_set_style_opa(
            actions.sun, selected ? LV_OPA_COVER : 200, 0);
        if(dark)
            lv_obj_add_flag(actions.sun, LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_remove_flag(actions.sun, LV_OBJ_FLAG_HIDDEN);
    }
    if(actions.moon != NULL && lv_obj_is_valid(actions.moon)) {
        lv_obj_set_style_opa(
            actions.moon, selected ? LV_OPA_COVER : 200, 0);
        if(dark)
            lv_obj_remove_flag(actions.moon, LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(actions.moon, LV_OBJ_FLAG_HIDDEN);
    }
}

static void refresh_action_selection(void)
{
    int index;

    for(index = 0; index < HOME_ACTION_COUNT; ++index) {
        bool selected = index == (int)actions.selected;

        lv_obj_set_style_bg_color(
            actions.cells[index],
            lv_color_hex(actions.light
                ? COLOR_INK
                : (selected ? COLOR_ACCENT : COLOR_WHITE)), 0);
        lv_obj_set_style_bg_opa(
            actions.cells[index],
            selected ? (actions.light ? 18 : 38)
                     : (actions.light ? 5 : 9), 0);
        lv_obj_set_style_border_width(actions.cells[index], 1, 0);
        lv_obj_set_style_border_color(
            actions.cells[index],
            lv_color_hex(actions.light
                ? COLOR_INK
                : (selected ? COLOR_ACCENT : COLOR_WHITE)), 0);
        lv_obj_set_style_border_opa(
            actions.cells[index], selected ? 170 : 48, 0);
        if(actions.icons[index] != NULL)
            lv_obj_set_style_opa(
                actions.icons[index],
                selected ? LV_OPA_COVER : 200, 0);
    }
    refresh_appearance_button();
    if(actions.caption != NULL &&
       lv_obj_is_valid(actions.caption))
        CP_LV_LABEL_SET_TEXT(
            actions.caption, action_title(actions.selected));
}

/* One stroked arc of the moon outline. No fill, no
 * background arc and no knob: only the 2 px ink line. */
static void make_glyph_arc(
    lv_obj_t *parent, int x, int y, int size,
    int start_angle, int end_angle)
{
    lv_obj_t *arc = lv_arc_create(parent);

    lv_obj_set_pos(arc, x, y);
    lv_obj_set_size(arc, size, size);
    lv_arc_set_rotation(arc, 0);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_angles(arc, start_angle, end_angle);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_pad_all(arc, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(arc, 0, LV_PART_INDICATOR);
    lv_obj_set_style_pad_all(arc, 0, LV_PART_KNOB);
    lv_obj_set_style_bg_opa(arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(arc, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 2, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(
        arc, lv_color_hex(ink_color()), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(
        arc, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(
        arc, true, LV_PART_INDICATOR);
}

/* Line-only sun/moon in the same ink as the other three
 * icons. Both glyphs stay inside the centred 28x28 box
 * (7..35) that the 28 px icon assets occupy in the
 * 42 px circle, so nothing spills past the glass disc. */
static void make_appearance_glyphs(lv_obj_t *circle)
{
    const int center = HOME_ACTION_ICON_CIRCLE_SIZE / 2;
    int i;
    lv_obj_t *ring;

    /* Sun: ink ring with eight short ink rays. */
    actions.sun = make_box(circle, 0, 0,
        HOME_ACTION_ICON_CIRCLE_SIZE,
        HOME_ACTION_ICON_CIRCLE_SIZE, 0, 0x000000,
        LV_OPA_TRANSP);
    lv_obj_remove_flag(actions.sun, LV_OBJ_FLAG_CLICKABLE);
    for(i = 0; i < 8; ++i) {
        lv_obj_t *ray = make_box(actions.sun,
            center - 1, center - 14, 2, 5, 1,
            ink_color(), LV_OPA_COVER);

        lv_obj_remove_flag(ray, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_transform_pivot_x(ray, 1, 0);
        lv_obj_set_style_transform_pivot_y(ray, 14, 0);
        lv_obj_set_style_transform_rotation(ray, i * 450, 0);
    }
    ring = make_box(actions.sun, center - 7, center - 7,
        14, 14, LV_RADIUS_CIRCLE, 0x000000, LV_OPA_TRANSP);
    lv_obj_remove_flag(ring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_border_width(ring, 2, 0);
    lv_obj_set_style_border_color(
        ring, lv_color_hex(ink_color()), 0);
    lv_obj_set_style_border_opa(ring, LV_OPA_COVER, 0);

    /* Moon: crescent outline from two ink arcs whose
     * tips meet on the right; the inside stays clear
     * glass instead of an opaque cut-out disc. */
    actions.moon = make_box(circle, 0, 0,
        HOME_ACTION_ICON_CIRCLE_SIZE,
        HOME_ACTION_ICON_CIRCLE_SIZE, 0, 0x000000,
        LV_OPA_TRANSP);
    lv_obj_remove_flag(actions.moon, LV_OBJ_FLAG_CLICKABLE);
    make_glyph_arc(actions.moon, center - 12, center - 12,
        24, 60, 300);
    make_glyph_arc(actions.moon, center - 4, center - 10,
        20, 90, 270);
}

static void show_action_list(void)
{
    const int width = 236;
    const int height = 124;
    const int inset = 12;
    /* 12 + 4*47 + 3*8 + 12 = 236: four equal cells with
     * equal side insets and no leftover pixels. */
    const int gap = 8;
    const int cells_y = 35;
    const int cell_height = 58;
    const int cells_width = width - 2 * inset;
    const int cell_width =
        (cells_width - gap * (HOME_ACTION_COUNT - 1)) /
        HOME_ACTION_COUNT;
    lv_obj_t *title;
    int index;

    actions.adjusting = false;
    begin_overlay(width, height);
    title = make_label(
        actions.panel, CP_TR("ACTIONS"),
        &lv_font_montserrat_10, ink_color(), 165);
    lv_obj_set_pos(title, inset, 11);
    lv_obj_set_width(title, width - 2 * inset);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);

    for(index = 0; index < HOME_ACTION_COUNT; ++index) {
        const enum home_action action = (enum home_action)index;
        const lv_image_dsc_t *asset =
            crazypod_home_action_icon_asset(action_icon(action));
        bool scaled_icon = asset == NULL;

        if(scaled_icon)
            asset = crazypod_menu_icon_asset(action_icon(action));
        lv_obj_t *circle;
        int x = inset + index * (cell_width + gap);
        (void)scaled_icon;

        actions.cells[index] = make_box(
            actions.panel, x, cells_y,
            cell_width, cell_height, 10,
            ink_color(), 9);
        circle = make_box(
            actions.cells[index], 0, 0,
            HOME_ACTION_ICON_CIRCLE_SIZE,
            HOME_ACTION_ICON_CIRCLE_SIZE,
            LV_RADIUS_CIRCLE, ink_color(), 20);
        lv_obj_center(circle);
        actions.circles[index] = circle;
        if(action == HOME_ACTION_APPEARANCE) {
            make_appearance_glyphs(circle);
            continue;
        }
        actions.icons[index] = lv_image_create(circle);
        lv_image_set_src(actions.icons[index], asset);
        if(scaled_icon)
            lv_image_set_scale(actions.icons[index], 512);
        lv_obj_set_style_image_recolor(
            actions.icons[index], lv_color_hex(ink_color()), 0);
        lv_obj_set_style_image_recolor_opa(
            actions.icons[index], LV_OPA_COVER, 0);
        lv_obj_center(actions.icons[index]);
    }
    actions.caption = make_label(
        actions.panel, action_title(actions.selected),
        &lv_font_montserrat_10, ink_color(), 220);
    lv_obj_set_pos(actions.caption, inset, cells_y + cell_height + 7);
    lv_obj_set_width(actions.caption, width - 2 * inset);
    lv_obj_set_style_text_align(
        actions.caption, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(
        actions.caption, LV_LABEL_LONG_MODE_DOTS);
    refresh_action_selection();
}

static int current_level_percent(void)
{
    int value;
    int minimum;
    int maximum;

    if(actions.selected == HOME_ACTION_BRIGHTNESS) {
        value = global_settings.brightness;
        minimum = MIN_BRIGHTNESS_SETTING;
        maximum = MAX_BRIGHTNESS_SETTING;
    }
    else {
        value = global_status.volume;
        minimum = sound_min(SOUND_VOLUME);
        maximum = sound_max(SOUND_VOLUME);
    }
    if(maximum <= minimum)
        return 0;
    return (value - minimum) * 100 / (maximum - minimum);
}

static void refresh_adjustment(void)
{
    char percent[8];
    int value = current_level_percent();

    if(value < 0)
        value = 0;
    if(value > 100)
        value = 100;
    snprintf(percent, sizeof(percent), "%d%%", value);
    lv_arc_set_value(actions.level_arc, value);
    CP_LV_LABEL_SET_TEXT(actions.level_value, percent);
}

static void show_adjustment(void)
{
    const int width = 198;
    const int height = 190;
    lv_obj_t *title;
    lv_obj_t *icon;
    const lv_image_dsc_t *asset =
        crazypod_menu_icon_asset(action_icon(actions.selected));

    actions.adjusting = true;
    begin_overlay(width, height);
    title = make_label(
        actions.panel, action_title(actions.selected),
        &lv_font_montserrat_10, ink_color(), 175);
    lv_obj_set_pos(title, 12, 12);
    lv_obj_set_width(title, width - 24);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);

    actions.level_arc = lv_arc_create(actions.panel);
    lv_obj_set_pos(actions.level_arc, (width - 112) / 2, 38);
    lv_obj_set_size(actions.level_arc, 112, 112);
    lv_arc_set_range(actions.level_arc, 0, 100);
    lv_arc_set_bg_angles(actions.level_arc, 0, 360);
    lv_arc_set_rotation(actions.level_arc, 270);
    lv_obj_remove_flag(actions.level_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(actions.level_arc, 8, LV_PART_MAIN);
    lv_obj_set_style_arc_color(
        actions.level_arc, lv_color_hex(ink_color()), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(actions.level_arc, 48, LV_PART_MAIN);
    lv_obj_set_style_arc_width(actions.level_arc, 8, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(
        actions.level_arc, lv_color_hex(accent_color()),
        LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(
        actions.level_arc, true, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(
        actions.level_arc, LV_OPA_TRANSP, LV_PART_KNOB);

    if(asset != NULL) {
        icon = lv_image_create(actions.panel);
        lv_image_set_src(icon, asset);
        lv_obj_set_style_image_recolor(
            icon, lv_color_hex(ink_color()), 0);
        lv_obj_set_style_image_recolor_opa(icon, LV_OPA_COVER, 0);
        lv_obj_set_style_opa(icon, 220, 0);
        lv_obj_align(icon, LV_ALIGN_CENTER, 0, -14);
    }
    actions.level_value = make_label(
        actions.panel, "", &lv_font_montserrat_24,
        ink_color(), 245);
    lv_obj_set_width(actions.level_value, 86);
    lv_obj_set_style_text_align(
        actions.level_value, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(actions.level_value, LV_ALIGN_CENTER, 0, 13);
    actions.detail = make_label(
        actions.panel, CP_TR("Wheel adjusts"),
        &lv_font_montserrat_8, ink_color(), 155);
    lv_obj_set_pos(actions.detail, 10, 163);
    lv_obj_set_width(actions.detail, width - 20);
    lv_obj_set_style_text_align(
        actions.detail, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(actions.detail, LV_LABEL_LONG_MODE_DOTS);
    refresh_adjustment();
}

static void move_selection(int direction)
{
    int next;

    if(direction == 0 || actions.adjusting)
        return;
    next = (int)actions.selected + (direction > 0 ? 1 : -1);
    if(next < 0)
        next = HOME_ACTION_COUNT - 1;
    if(next >= HOME_ACTION_COUNT)
        next = 0;
    actions.selected = (enum home_action)next;
    refresh_action_selection();
}

static void adjust_level(int direction)
{
    if(direction == 0 || !actions.adjusting)
        return;
    if(actions.selected == HOME_ACTION_BRIGHTNESS) {
        int next = global_settings.brightness + direction;

        if(next < MIN_BRIGHTNESS_SETTING)
            next = MIN_BRIGHTNESS_SETTING;
        if(next > MAX_BRIGHTNESS_SETTING)
            next = MAX_BRIGHTNESS_SETTING;
        if(next != global_settings.brightness) {
            global_settings.brightness = next;
            backlight_set_brightness(next);
            crazypod_state_mark_dirty();
        }
    }
    else if(actions.selected == HOME_ACTION_VOLUME) {
        int next = global_status.volume + direction * 2;

        if(next < sound_min(SOUND_VOLUME))
            next = sound_min(SOUND_VOLUME);
        if(next > sound_max(SOUND_VOLUME))
            next = sound_max(SOUND_VOLUME);
        if(next != global_status.volume) {
            sound_set_volume(next);
            global_status.volume = next;
            iap_on_volume(next);
            crazypod_state_mark_dirty();
        }
    }
    refresh_adjustment();
}

static void activate(void)
{
    if(actions.adjusting) {
        show_action_list();
        return;
    }
    if(actions.selected == HOME_ACTION_APPEARANCE) {
        if(actions.callbacks.toggle_appearance != NULL)
            actions.callbacks.toggle_appearance();
        /* Stay open, rebuilt in the new mode so the
         * panel, button and caption all follow. */
        show_action_list();
        return;
    }
    if(actions.selected == HOME_ACTION_QUEUE) {
        void (*open_queue)(void) = actions.callbacks.open_queue;

        crazypod_home_actions_dismiss(true);
        if(open_queue != NULL)
            open_queue();
        return;
    }
    show_adjustment();
}

void crazypod_home_actions_configure(
    lv_obj_t *parent,
    const struct crazypod_home_actions_callbacks *callbacks)
{
    actions.parent = parent;
    if(callbacks != NULL)
        actions.callbacks = *callbacks;
}

void crazypod_home_actions_show(void)
{
    if(actions.parent == NULL || crazypod_home_actions_visible())
        return;
    actions.selected = HOME_ACTION_QUEUE;
    crazypod_desktop_native_prepare_modal();
    crazypod_overlay_glass_prepare(true);
    show_action_list();
}

void crazypod_home_actions_dismiss(bool restore_desktop)
{
    if(!crazypod_home_actions_visible())
        return;
    delete_overlay();
    actions.adjusting = false;
    if(restore_desktop)
        crazypod_desktop_native_restore_after_modal();
}

bool crazypod_home_actions_visible(void)
{
    return actions.root != NULL && lv_obj_is_valid(actions.root);
}

bool crazypod_home_actions_handle_button(
    long base, bool repeated, intptr_t data)
{
    int direction = 0;
    int step = 1;

    if(!crazypod_home_actions_visible())
        return false;
#ifdef HAVE_WHEEL_ACCELERATION
    step = button_apply_acceleration((unsigned int)data);
#else
    (void)data;
#endif
    if(step < 1)
        step = 1;
    if(step > 3)
        step = 3;
    if(base == BUTTON_SCROLL_FWD)
        direction = step;
    else if(base == BUTTON_SCROLL_BACK)
        direction = -step;
    if(direction != 0) {
        if(actions.adjusting)
            adjust_level(direction);
        else
            move_selection(direction);
    }
    else if(base == BUTTON_SELECT && !repeated)
        activate();
    else if(base == BUTTON_MENU && !repeated)
        crazypod_home_actions_dismiss(true);
    else if(base == BUTTON_PLAY && !repeated &&
            actions.callbacks.toggle_playback != NULL)
        actions.callbacks.toggle_playback();
    return true;
}

#endif
