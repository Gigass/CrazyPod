#include "config.h"

#include "../../crazypod_l10n.h"

#ifdef IPOD_6G

#include <stdio.h>
#include <string.h>

#include "../../crazypod_runtime_font.h"
#include "crazypod_choice_overlay.h"
#include "crazypod_popup_layout.h"
#include "crazypod_ui_widgets.h"

#define CHOICE_ROWS 5
#define CHOICE_ROWS_DARK 4
#define COLOR_LIGHT_INK 0x141418
#define COLOR_LIGHT_MUTED 0x5F5F68
#define COLOR_WHITE 0xFFFFFF
#define COLOR_SUCCESS 0x34DB7A
#define COLOR_FAILURE 0xFF4D59
#define POPUP_MIN_WIDTH 156
#define POPUP_MAX_WIDTH (LCD_WIDTH - 32)
#define POPUP_ROW_LABEL_CHROME_WIDTH 72
#define POPUP_ROW_HEIGHT 28
#define POPUP_ACTION_ROW_Y 38
#define POPUP_CHOICE_ROW_Y 50
#define POPUP_BOTTOM_PADDING 10

struct choice_overlay_view {
    int kind;
    int id;
    int selected;
    int count;
    bool receipt_visible;
    bool action_layout;
    lv_obj_t *root;
    lv_obj_t *panel;
    lv_obj_t *title;
    lv_obj_t *value;
    lv_obj_t *rows[CHOICE_ROWS];
    lv_obj_t *hold_fills[CHOICE_ROWS];
    lv_obj_t *swatches[CHOICE_ROWS];
    lv_obj_t *labels[CHOICE_ROWS];
    lv_obj_t *markers[CHOICE_ROWS];
    lv_obj_t *scroll_track;
    lv_obj_t *scroll_thumb;
    lv_obj_t *receipt_ring;
    lv_obj_t *receipt_symbol;
    lv_obj_t *receipt_label;
    struct crazypod_popup_geometry geometry;
    int row_index[CHOICE_ROWS];
    bool row_selected[CHOICE_ROWS];
    bool row_current[CHOICE_ROWS];
    bool row_has_color[CHOICE_ROWS];
    uint32_t row_color[CHOICE_ROWS];
    int row_width;
    int row_y;
    int visible_start;
    bool hold_feedback_active;
    const lv_font_t *metadata_font;
    struct crazypod_choice_overlay_callbacks callbacks;
};

static struct choice_overlay_view view;
static bool crazypod_choice_overlay_light;

static int visible_cap(void)
{
    return crazypod_choice_overlay_light
        ? CHOICE_ROWS : CHOICE_ROWS_DARK;
}

static int row_height(void)
{
    return crazypod_choice_overlay_light
        ? 34 : POPUP_ROW_HEIGHT;
}

static int row_step(void)
{
    return crazypod_choice_overlay_light
        ? 36 : POPUP_ROW_HEIGHT;
}
static void refresh(void);

static void hold_feedback_anim(void *target, int32_t value)
{
    lv_obj_set_width(target, value);
}

static void stop_hold_feedback(bool restore)
{
    int row;

    if(!view.hold_feedback_active)
        return;
    for(row = 0; row < CHOICE_ROWS; ++row) {
        if(view.hold_fills[row] != NULL) {
            lv_anim_delete(
                view.hold_fills[row], hold_feedback_anim);
            lv_obj_set_width(view.hold_fills[row], 0);
        }
    }
    view.hold_feedback_active = false;
    if(restore)
        refresh();
}

static void receipt_scale_anim(void *target, int32_t value)
{
    lv_obj_set_style_transform_scale(target, value, 0);
}

static void receipt_opa_anim(void *target, int32_t value)
{
    lv_obj_set_style_opa(target, (lv_opa_t)value, 0);
}

static void set_content_hidden(bool hidden)
{
    int row;

    if(view.title == NULL)
        return;
    if(hidden) {
        lv_obj_add_flag(view.title, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(view.value, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(view.scroll_track, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(view.scroll_thumb, LV_OBJ_FLAG_HIDDEN);
        for(row = 0; row < CHOICE_ROWS; ++row)
            lv_obj_add_flag(view.rows[row], LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(view.title, LV_OBJ_FLAG_HIDDEN);
    /* The action layout keeps the value label hidden for
     * the overlay's whole life; do not resurrect it. */
    if(!view.action_layout)
        lv_obj_remove_flag(view.value, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(view.scroll_track, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(view.scroll_thumb, LV_OBJ_FLAG_HIDDEN);
    for(row = 0; row < CHOICE_ROWS; ++row)
        lv_obj_remove_flag(view.rows[row], LV_OBJ_FLAG_HIDDEN);
    /* Rows past the item count (or the dark layout's
     * smaller cap) and the scroll bar when every item
     * fits are hidden by refresh(), not by this helper.
     * Let it re-apply that state so the restore above
     * only undoes this helper's own hiding; no redraw
     * happens in between, so nothing flashes. Without
     * this, a failed receipt-panel allocation left the
     * rows and thumb hidden for good. */
    refresh();
}

static struct crazypod_popup_geometry calculate_geometry(void)
{
    int content_width;
    int title_width;
    int longest_item = 0;
    int visible_rows;
    int index;
    int width;
    int height;

    if(crazypod_choice_overlay_light) {
        /* The light layout is a full page below the status
         * bar; measuring the title and every item (100
         * rows for a year picker) only to discard the
         * result was pure waste. */
        struct crazypod_popup_geometry page;

        view.row_y = 24;
        page.x = 0;
        page.y = 32;
        page.width = LCD_WIDTH;
        page.height = LCD_HEIGHT - 32;
        return page;
    }
    title_width = crazypod_popup_text_width(
        view.callbacks.title(
            view.kind, view.id, view.callbacks.context),
        &lv_font_montserrat_10);
    for(index = 0; index < view.count; ++index) {
        int item_width = crazypod_popup_text_width(
            view.callbacks.item_title(
                view.kind, view.id, index,
                view.callbacks.context),
            view.metadata_font);

        if(item_width > longest_item)
            longest_item = item_width;
    }
    content_width = title_width + 28;
    if(longest_item + POPUP_ROW_LABEL_CHROME_WIDTH > content_width)
        content_width = longest_item + POPUP_ROW_LABEL_CHROME_WIDTH;
    width = crazypod_popup_clamp_width(
        content_width, 0,
        POPUP_MIN_WIDTH, POPUP_MAX_WIDTH);
    visible_rows = view.count < visible_cap()
        ? view.count : visible_cap();
    if(visible_rows < 1)
        visible_rows = 1;
    view.row_y = view.action_layout
        ? POPUP_ACTION_ROW_Y : POPUP_CHOICE_ROW_Y;
    height = view.row_y +
        visible_rows * POPUP_ROW_HEIGHT +
        POPUP_BOTTOM_PADDING;
    return crazypod_popup_centered_geometry(width, height);
}

static void set_label_text_if_changed(
    lv_obj_t *label, const char *text)
{
    const char *resolved = crazypod_l10n_text(
        text != NULL ? text : "");

    if(label != NULL &&
       strcmp(lv_label_get_text(label), resolved) != 0)
        CP_LV_LABEL_SET_TEXT(label, text);
}

static void refresh(void)
{
    int start;
    int row;
    int current_index;
    char value[160];

    if(view.root == NULL || view.panel == NULL ||
       view.receipt_visible)
        return;
    view.count = view.callbacks.count(
        view.kind, view.id, view.callbacks.context);
    if(view.count <= 0) {
        view.selected = 0;
        return;
    }
    if(view.selected < 0)
        view.selected = 0;
    if(view.selected >= view.count)
        view.selected = view.count - 1;

    set_label_text_if_changed(
        view.title,
        view.callbacks.title(
            view.kind, view.id, view.callbacks.context));
    if(view.action_layout)
        set_label_text_if_changed(view.value, "");
    else {
        snprintf(
            value, sizeof(value), CP_FMT("%s  %d/%d"),
            view.callbacks.item_title(
                view.kind, view.id, view.selected,
                view.callbacks.context),
            view.selected + 1, view.count);
        set_label_text_if_changed(view.value, value);
    }

    if(view.count <= visible_cap())
        start = 0;
    else {
        start = view.selected - visible_cap() / 2;
        if(start < 0)
            start = 0;
        if(start > view.count - visible_cap())
            start = view.count - visible_cap();
    }

    view.visible_start = start;
    current_index = view.callbacks.current_index(
        view.kind, view.id, view.callbacks.context);
    for(row = 0; row < CHOICE_ROWS; ++row) {
        int index = start + row;
        bool selected = index == view.selected;
        bool current;
        uint32_t swatch_color = COLOR_WHITE;
        bool has_color;
        const char *title;

        if(index >= view.count || row >= visible_cap()) {
            if(!lv_obj_has_flag(
                   view.rows[row], LV_OBJ_FLAG_HIDDEN))
                lv_obj_add_flag(
                    view.rows[row], LV_OBJ_FLAG_HIDDEN);
            view.row_index[row] = -1;
            continue;
        }
        current = index == current_index;
        title = view.callbacks.item_title(
            view.kind, view.id, index,
            view.callbacks.context);
        has_color = view.callbacks.item_color(
            view.kind, view.id, index, &swatch_color,
            view.callbacks.context);
        /* Moving the selection within an unchanged window
         * only restyles the old and new rows; the other
         * rows keep their label, marker, swatch and
         * opacity, so skip their style writes entirely.
         * The title is still compared in case the same
         * index now resolves to different text. */
        if(view.row_index[row] == index &&
           view.row_selected[row] == selected &&
           view.row_current[row] == current &&
           view.row_has_color[row] == has_color &&
           view.row_color[row] == swatch_color &&
           !lv_obj_has_flag(
               view.rows[row], LV_OBJ_FLAG_HIDDEN) &&
           strcmp(lv_label_get_text(view.labels[row]),
                  crazypod_l10n_text(
                      title != NULL ? title : "")) == 0) {
            if(lv_obj_get_width(view.hold_fills[row]) != 0)
                lv_obj_set_width(view.hold_fills[row], 0);
            continue;
        }
        view.row_index[row] = index;
        view.row_selected[row] = selected;
        view.row_current[row] = current;
        view.row_has_color[row] = has_color;
        view.row_color[row] = swatch_color;
        lv_obj_remove_flag(view.rows[row], LV_OBJ_FLAG_HIDDEN);
        set_label_text_if_changed(view.labels[row], title);
        set_label_text_if_changed(
            view.markers[row],
            current ? LV_SYMBOL_OK :
            crazypod_choice_overlay_light ? "" :
            selected ? LV_SYMBOL_PLAY : LV_SYMBOL_BULLET);
        /* Floating panels carry no selection bar:
         * the selected row is a subtle background
         * tint plus full-strength label text. */
        lv_obj_set_style_bg_color(
            view.rows[row],
            lv_color_hex(crazypod_choice_overlay_light
                             ? COLOR_LIGHT_INK : COLOR_WHITE), 0);
        lv_obj_set_style_bg_opa(
            view.rows[row],
            selected ? (crazypod_choice_overlay_light
                            ? 40 : 58)
                     : LV_OPA_TRANSP, 0);
        lv_obj_set_style_shadow_width(view.rows[row], 0, 0);
        lv_obj_set_style_shadow_opa(
            view.rows[row], LV_OPA_TRANSP, 0);
        /* Destructive rows carry a red swatch; their hold
         * progress must fill red, not success green. */
        lv_obj_set_style_bg_color(
            view.hold_fills[row],
            lv_color_hex(has_color && swatch_color == 0xFF4D59
                             ? COLOR_FAILURE : COLOR_SUCCESS), 0);
        lv_obj_set_style_border_width(view.rows[row], 0, 0);
        lv_obj_set_style_border_opa(view.rows[row], 0, 0);
        lv_obj_set_style_text_opa(
            view.labels[row],
            crazypod_choice_overlay_light
                ? (selected ? 255 : 195)
                : (selected ? 255 : 180), 0);
        lv_obj_set_style_text_opa(
            view.markers[row], current ? 235 :
            selected ? 190 : 135, 0);
        if(lv_obj_get_width(view.hold_fills[row]) != 0)
            lv_obj_set_width(view.hold_fills[row], 0);

        lv_obj_set_style_bg_color(
            view.swatches[row],
            lv_color_hex(has_color ? swatch_color : COLOR_WHITE), 0);
        if(crazypod_choice_overlay_light && !has_color) {
            /* No color to show: drop the empty circle and
             * let the label use the full row width. */
            lv_obj_add_flag(
                view.swatches[row], LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_x(view.labels[row], 12);
            lv_obj_set_width(view.labels[row], 258);
        }
        else if(crazypod_choice_overlay_light) {
            lv_obj_remove_flag(
                view.swatches[row], LV_OBJ_FLAG_HIDDEN);
            /* The swatch is created nearly transparent as a
             * placeholder; a real color must be opaque or
             * the color picker shows blank circles. */
            lv_obj_set_style_bg_opa(
                view.swatches[row], LV_OPA_COVER, 0);
            /* A white swatch on the white panel needs an
             * outline to exist at all. */
            lv_obj_set_style_border_width(
                view.swatches[row], 1, 0);
            lv_obj_set_style_border_color(
                view.swatches[row], lv_color_hex(0x9A9AA4), 0);
            lv_obj_set_style_border_opa(
                view.swatches[row], LV_OPA_COVER, 0);
            lv_obj_set_x(view.labels[row], 38);
            lv_obj_set_width(view.labels[row], 232);
        }
        else
            lv_obj_set_style_bg_opa(
                view.swatches[row],
                has_color ? LV_OPA_COVER
                          : selected ? 72 : 28, 0);
    }

    if(view.count > visible_cap()) {
        const int track_y = view.row_y +
            (crazypod_choice_overlay_light ? 8 : 3);
        const int track_height = crazypod_choice_overlay_light
            ? 168 : CHOICE_ROWS_DARK * POPUP_ROW_HEIGHT - 6;
        int thumb_height =
            track_height * visible_cap() / view.count;
        int thumb_y;

        if(thumb_height < 12)
            thumb_height = 12;
        thumb_y = track_y + (track_height - thumb_height) *
            view.selected / (view.count - 1);
        if(lv_obj_get_y(view.scroll_thumb) != thumb_y)
            lv_obj_set_y(view.scroll_thumb, thumb_y);
        if(lv_obj_get_height(view.scroll_thumb) != thumb_height)
            lv_obj_set_height(view.scroll_thumb, thumb_height);
        if(lv_obj_has_flag(
               view.scroll_thumb, LV_OBJ_FLAG_HIDDEN))
            lv_obj_remove_flag(
                view.scroll_thumb, LV_OBJ_FLAG_HIDDEN);
        if(lv_obj_has_flag(
               view.scroll_track, LV_OBJ_FLAG_HIDDEN))
            lv_obj_remove_flag(
                view.scroll_track, LV_OBJ_FLAG_HIDDEN);
    }
    else {
        if(!lv_obj_has_flag(
               view.scroll_thumb, LV_OBJ_FLAG_HIDDEN))
            lv_obj_add_flag(view.scroll_thumb, LV_OBJ_FLAG_HIDDEN);
        if(!lv_obj_has_flag(
               view.scroll_track, LV_OBJ_FLAG_HIDDEN))
            lv_obj_add_flag(view.scroll_track, LV_OBJ_FLAG_HIDDEN);
    }
}

void crazypod_choice_overlay_dismiss(void)
{
    stop_hold_feedback(false);
    crazypod_ui_widget_light_layer_clear();
    if(view.root != NULL) {
        if(view.panel != NULL)
            lv_anim_delete(view.panel, NULL);
        if(view.receipt_ring != NULL)
            lv_anim_delete(view.receipt_ring, NULL);
        lv_obj_delete(view.root);
    }
    memset(&view, 0, sizeof(view));
}

/* Reset is called on every route render; it must tear
 * the overlay down, not just forget it, or the light
 * layer panels stay on screen with no owner. */
void crazypod_choice_overlay_reset(void)
{
    crazypod_choice_overlay_dismiss();
}

void crazypod_choice_overlay_show(
    lv_obj_t *parent, int kind, int id, int selected,
    const lv_font_t *metadata_font,
    const struct crazypod_choice_overlay_callbacks *callbacks)
{
    lv_obj_t *track;
    int row;

    if(parent == NULL || metadata_font == NULL ||
       callbacks == NULL || callbacks->count == NULL ||
       callbacks->current_index == NULL ||
       callbacks->title == NULL ||
       callbacks->item_title == NULL ||
       callbacks->item_color == NULL ||
       callbacks->action_layout == NULL ||
       callbacks->create_panel == NULL)
        return;

    crazypod_choice_overlay_dismiss();
    for(row = 0; row < CHOICE_ROWS; ++row)
        view.row_index[row] = -1;
    crazypod_choice_overlay_light =
        crazypod_ui_widget_light_mode();
    view.kind = kind;
    view.id = id;
    view.callbacks = *callbacks;
    view.action_layout = callbacks->action_layout(
        kind, id, callbacks->context);
    view.metadata_font = metadata_font;
    view.count = callbacks->count(kind, id, callbacks->context);
    view.geometry = calculate_geometry();
    view.row_width = view.geometry.width -
        (crazypod_choice_overlay_light ? 16 : 24);
    view.selected = selected < 0
        ? callbacks->current_index(kind, id, callbacks->context)
        : selected;
    view.root = crazypod_ui_widget_box(
        parent, 0, 0, LCD_WIDTH, LCD_HEIGHT,
        0, 0x000000, LV_OPA_TRANSP);
    lv_obj_remove_flag(view.root, LV_OBJ_FLAG_CLICKABLE);
    if(callbacks->create_underlay != NULL)
        (void)callbacks->create_underlay(
            view.root, callbacks->context);
    if(!crazypod_choice_overlay_light)
        /* Flush the preserved underlay (and the removal
         * of any previous popup) before the glass panel
         * samples the framebuffer, or a sub-page panel
         * shows the previous popup as a ghost. */
        lv_refr_now(NULL);
    view.panel = callbacks->create_panel(
        view.root, view.geometry.x, view.geometry.y,
        view.geometry.width, view.geometry.height,
        callbacks->context);
    if(view.panel == NULL) {
        crazypod_choice_overlay_dismiss();
        return;
    }

    if(crazypod_choice_overlay_light) {
        /* Match the light menu pages: header at y=34
         * absolute (panel starts below the status bar),
         * left aligned, value/count at the right. */
        view.title = crazypod_ui_widget_label(
            view.panel, "",
            crazypod_runtime_font_at_size_weight(18, 700),
            COLOR_LIGHT_INK, 230);
        lv_obj_set_width(view.title, 196);
        lv_label_set_long_mode(
            view.title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(view.title, 16, 2);
        view.value = crazypod_ui_widget_label(
            view.panel, "",
            crazypod_runtime_font_at_size_weight(10, 400),
            COLOR_LIGHT_MUTED, LV_OPA_COVER);
        lv_obj_set_width(view.value, 92);
        lv_obj_set_style_text_align(
            view.value, LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_long_mode(
            view.value, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(view.value, 212, 9);
    }
    else {
        view.title = crazypod_ui_widget_label(
            view.panel, "", &lv_font_montserrat_10,
            COLOR_WHITE, 215);
        lv_obj_set_width(view.title, view.geometry.width - 24);
        lv_obj_set_style_text_align(
            view.title, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(
            view.title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(view.title, 12, 12);
        view.value = crazypod_ui_widget_label(
            view.panel, "", &lv_font_montserrat_8,
            COLOR_WHITE, 200);
        lv_obj_set_width(view.value, view.geometry.width - 24);
        lv_obj_set_style_text_align(
            view.value, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(
            view.value, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(view.value, 12, 29);
    }
    if(view.action_layout)
        lv_obj_add_flag(view.value, LV_OBJ_FLAG_HIDDEN);

    for(row = 0; row < CHOICE_ROWS; ++row) {
        bool light = crazypod_choice_overlay_light;
        int y = view.row_y + row * row_step();

        view.rows[row] = crazypod_ui_widget_box(
            view.panel, light ? 8 : 12, y,
            view.row_width, row_height(), light ? 12 : 8,
            COLOR_WHITE, LV_OPA_TRANSP);
        view.hold_fills[row] = crazypod_ui_widget_box(
            view.rows[row], 0, 0, 0,
            row_height(), light ? 12 : 8,
            COLOR_SUCCESS, 68);
        view.swatches[row] = crazypod_ui_widget_box(
            view.rows[row],
            light ? 6 : 9, light ? 5 : 9,
            light ? 24 : 9, light ? 24 : 9,
            LV_RADIUS_CIRCLE,
            light ? COLOR_LIGHT_INK : COLOR_WHITE,
            light ? 12 : 35);
        view.labels[row] = crazypod_ui_widget_label(
            view.rows[row], "",
            light ? crazypod_runtime_font_at_size_weight(15, 400)
                  : metadata_font,
            light ? COLOR_LIGHT_INK : COLOR_WHITE, 180);
        lv_obj_set_width(
            view.labels[row],
            light ? 232 : view.row_width - 54);
        lv_obj_set_style_text_align(
            view.labels[row], LV_TEXT_ALIGN_LEFT, 0);
        if(light)
            lv_obj_set_pos(view.labels[row], 38, 8);
        else
            crazypod_ui_widget_align_row_label(
                view.labels[row], 24,
                CRAZYPOD_UI_ROW_LABEL_TEXT);
        lv_label_set_long_mode(
            view.labels[row], LV_LABEL_LONG_MODE_DOTS);
        view.markers[row] = crazypod_ui_widget_label(
            view.rows[row], LV_SYMBOL_BULLET,
            &lv_font_montserrat_8,
            crazypod_choice_overlay_light ? COLOR_LIGHT_INK
                                          : COLOR_WHITE, 90);
        lv_obj_set_width(view.markers[row], 24);
        lv_obj_set_style_text_align(
            view.markers[row], LV_TEXT_ALIGN_CENTER, 0);
        crazypod_ui_widget_align_row_label(
            view.markers[row], view.row_width - 27,
            CRAZYPOD_UI_ROW_LABEL_MARKER);
    }

    track = crazypod_ui_widget_box(
        view.panel,
        crazypod_choice_overlay_light
            ? 312 : view.geometry.width - 8,
        view.row_y +
            (crazypod_choice_overlay_light ? 8 : 3),
        crazypod_choice_overlay_light ? 3 : 2,
        crazypod_choice_overlay_light
            ? 168 : CHOICE_ROWS_DARK * POPUP_ROW_HEIGHT - 6,
        1,
        crazypod_choice_overlay_light
            ? COLOR_LIGHT_INK : COLOR_WHITE,
        crazypod_choice_overlay_light ? 28 : 40);
    view.scroll_track = track;
    view.scroll_thumb = crazypod_ui_widget_box(
        view.panel,
        crazypod_choice_overlay_light
            ? 312 : view.geometry.width - 8,
        view.row_y +
            (crazypod_choice_overlay_light ? 8 : 3),
        crazypod_choice_overlay_light ? 3 : 2, 20, 1,
        crazypod_choice_overlay_light
            ? COLOR_LIGHT_INK : COLOR_WHITE,
        crazypod_choice_overlay_light ? 150 : 170);

    refresh();
    if(callbacks->animate_panel != NULL)
        callbacks->animate_panel(
            view.panel, view.geometry.y,
            callbacks->context);
}

bool crazypod_choice_overlay_move(int direction)
{
    int next;

    if(!crazypod_choice_overlay_visible() ||
       view.receipt_visible || view.count <= 0)
        return false;
    /* No restore refresh here: stop already zeroes the
     * hold fills, and the refresh below (or the caller's
     * cancel path at the limit) repaints the rows.  The
     * restoring variant refreshed twice per wheel step
     * while a hold was active. */
    stop_hold_feedback(false);
    next = view.selected + direction;
    if(next < 0)
        next = 0;
    if(next >= view.count)
        next = view.count - 1;
    if(next == view.selected)
        return false;
    view.selected = next;
    refresh();
    return true;
}

void crazypod_choice_overlay_begin_hold_feedback(int duration_ms)
{
    lv_anim_t animation;
    int row = view.selected - view.visible_start;

    if(!crazypod_choice_overlay_visible() ||
       view.receipt_visible || row < 0 || row >= CHOICE_ROWS ||
       view.hold_fills[row] == NULL || duration_ms <= 0)
        return;
    /* Widths are reset by stop itself; a restore refresh
     * only re-ran every row callback before the animation
     * started. */
    stop_hold_feedback(false);
    view.hold_feedback_active = true;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, view.hold_fills[row]);
    lv_anim_set_exec_cb(&animation, hold_feedback_anim);
    lv_anim_set_values(&animation, 0, view.row_width);
    lv_anim_set_duration(&animation, duration_ms);
    lv_anim_set_path_cb(&animation, lv_anim_path_linear);
    lv_anim_start(&animation);
}

void crazypod_choice_overlay_cancel_hold_feedback(void)
{
    stop_hold_feedback(true);
}

void crazypod_choice_overlay_show_receipt(
    const char *label, bool success, bool animated)
{
    /* The light receipt panel is opaque white, so the
     * bright dark-mode accents and white label would be
     * nearly invisible there; use deep variants. */
    uint32_t color = crazypod_choice_overlay_light
        ? (success ? 0x1E9E4A : 0xD92D20)
        : (success ? COLOR_SUCCESS : COLOR_FAILURE);
    const char *symbol = success ? LV_SYMBOL_OK : LV_SYMBOL_CLOSE;
    const char *resolved_label = label != NULL ? label : "";
    struct crazypod_popup_geometry geometry;
    lv_obj_t *old_panel;
    lv_obj_t *new_panel;
    int label_width;
    int label_height;
    int receipt_y = 10;
    int receipt_size = 48;
    int receipt_gap = 10;
    lv_anim_t animation;

    if(!crazypod_choice_overlay_visible() ||
       view.panel == NULL || view.receipt_visible)
        return;
    stop_hold_feedback(false);
    label_width = crazypod_popup_text_width(
        resolved_label, view.metadata_font);
    geometry = crazypod_popup_centered_geometry(
        crazypod_popup_clamp_width(
            label_width, 22, 132, 208),
        1);
    label_height = crazypod_popup_wrapped_text_height(
        resolved_label, view.metadata_font,
        geometry.width - 20, 1);
    geometry = crazypod_popup_centered_geometry(
        geometry.width,
        receipt_y + receipt_size + receipt_gap +
            label_height + 10);
    old_panel = view.panel;
    set_content_hidden(true);
    /* The dark panel is frosted glass that samples the
     * backdrop, so the hidden choice content must be
     * flushed first. The light panel is opaque white and
     * samples nothing; forcing a full refresh there only
     * added a frame of latency. */
    if(!crazypod_choice_overlay_light)
        lv_refr_now(NULL);
    new_panel = view.callbacks.create_panel(
        view.root, geometry.x, geometry.y,
        geometry.width, geometry.height,
        view.callbacks.context);
    if(new_panel == NULL) {
        set_content_hidden(false);
        return;
    }
    view.panel = new_panel;
    view.geometry = geometry;
    crazypod_ui_widget_light_layer_remove(old_panel);
    lv_obj_delete(old_panel);
    view.title = NULL;
    view.value = NULL;
    view.scroll_track = NULL;
    view.scroll_thumb = NULL;
    memset(view.rows, 0, sizeof(view.rows));
    memset(view.hold_fills, 0, sizeof(view.hold_fills));
    memset(view.swatches, 0, sizeof(view.swatches));
    memset(view.labels, 0, sizeof(view.labels));
    memset(view.markers, 0, sizeof(view.markers));

    view.receipt_ring = crazypod_ui_widget_box(
        view.panel, (geometry.width - receipt_size) / 2,
        receipt_y, receipt_size, receipt_size, LV_RADIUS_CIRCLE,
        color, 24);
    lv_obj_set_style_border_width(view.receipt_ring, 2, 0);
    lv_obj_set_style_border_color(
        view.receipt_ring, lv_color_hex(color), 0);
    lv_obj_set_style_border_opa(view.receipt_ring, 220, 0);
    view.receipt_symbol = crazypod_ui_widget_label(
        view.receipt_ring, symbol,
        &lv_font_montserrat_24, color, LV_OPA_COVER);
    lv_obj_center(view.receipt_symbol);
    view.receipt_label = crazypod_ui_widget_label(
        view.panel, resolved_label, view.metadata_font,
        crazypod_choice_overlay_light ? COLOR_LIGHT_INK
                                      : COLOR_WHITE,
        LV_OPA_COVER);
    lv_obj_set_width(
        view.receipt_label, geometry.width - 20);
    lv_obj_set_height(view.receipt_label, label_height);
    lv_obj_set_style_text_align(
        view.receipt_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(
        view.receipt_label, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_line_space(
        view.receipt_label, 1, 0);
    lv_obj_set_pos(
        view.receipt_label, 10,
        receipt_y + receipt_size + receipt_gap);
    view.receipt_visible = true;

    lv_anim_delete(view.receipt_ring, NULL);
    if(!animated) {
        lv_obj_set_style_transform_scale(
            view.receipt_ring, LV_SCALE_NONE, 0);
        lv_obj_set_style_opa(
            view.receipt_ring, LV_OPA_COVER, 0);
        return;
    }
    lv_obj_set_style_transform_scale(view.receipt_ring, 176, 0);
    lv_obj_set_style_opa(view.receipt_ring, 0, 0);

    lv_anim_init(&animation);
    lv_anim_set_var(&animation, view.receipt_ring);
    lv_anim_set_exec_cb(&animation, receipt_scale_anim);
    lv_anim_set_values(&animation, 176, LV_SCALE_NONE);
    lv_anim_set_duration(&animation, 240);
    lv_anim_set_path_cb(&animation, lv_anim_path_overshoot);
    lv_anim_start(&animation);

    lv_anim_init(&animation);
    lv_anim_set_var(&animation, view.receipt_ring);
    lv_anim_set_exec_cb(&animation, receipt_opa_anim);
    lv_anim_set_values(&animation, 0, LV_OPA_COVER);
    lv_anim_set_duration(&animation, 150);
    lv_anim_set_path_cb(&animation, lv_anim_path_ease_out);
    lv_anim_start(&animation);
}

bool crazypod_choice_overlay_visible(void)
{
    return view.kind != 0 && view.root != NULL;
}

bool crazypod_choice_overlay_receipt_visible(void)
{
    return crazypod_choice_overlay_visible() &&
        view.receipt_visible;
}

int crazypod_choice_overlay_kind(void)
{
    return view.kind;
}

int crazypod_choice_overlay_id(void)
{
    return view.id;
}

int crazypod_choice_overlay_selected(void)
{
    return view.selected;
}

#endif
