#include "config.h"

#include "../../crazypod_l10n.h"

#ifdef IPOD_6G

#include <stdio.h>
#include <string.h>

#include "crazypod_marquee.h"
#include "crazypod_menu_icon_assets.h"
#include "crazypod_menu_list.h"
#include "crazypod_ui_text.h"

#define CRAZYPOD_MENU_LIST_ROWS 6

struct crazypod_menu_row_state {
    bool valid;
    bool visible;
    bool selected;
    bool light;
    bool gradient;
    lv_opa_t label_opa;
    lv_opa_t icon_opa;
    lv_opa_t marker_opa;
    uint32_t panel_color;
    uint32_t primary_color;
    uint32_t secondary_color;
    enum crazypod_menu_icon icon;
    char title[128];
    char detail[128];
    char marker[16];
};

struct crazypod_menu_list_view {
    bool valid;
    enum crazypod_route route;
    lv_obj_t *rows[CRAZYPOD_MENU_LIST_ROWS];
    lv_obj_t *labels[CRAZYPOD_MENU_LIST_ROWS];
    lv_obj_t *markers[CRAZYPOD_MENU_LIST_ROWS];
    lv_obj_t *circles[CRAZYPOD_MENU_LIST_ROWS];
    lv_obj_t *icons[CRAZYPOD_MENU_LIST_ROWS];
    lv_obj_t *bars[CRAZYPOD_MENU_LIST_ROWS];
    lv_obj_t *details[CRAZYPOD_MENU_LIST_ROWS];
    lv_obj_t *scroll_thumb;
    lv_obj_t *scroll_track;
    struct crazypod_menu_row_state applied[CRAZYPOD_MENU_LIST_ROWS];
    int scroll_y;
    int scroll_height;
    bool scroll_visible;
    bool scroll_valid;
};

static struct crazypod_menu_list_view view;

void crazypod_menu_list_reset(enum crazypod_route route)
{
    memset(&view, 0, sizeof(view));
    view.valid = true;
    view.route = route;
}

void crazypod_menu_list_clear(void)
{
    memset(&view, 0, sizeof(view));
}

bool crazypod_menu_list_matches(enum crazypod_route route)
{
    return view.valid && view.route == route;
}

void crazypod_menu_list_bind_row(int row, lv_obj_t *box,
                                 lv_obj_t *label, lv_obj_t *marker)
{
    if(row < 0 || row >= CRAZYPOD_MENU_LIST_ROWS)
        return;
    view.rows[row] = box;
    view.labels[row] = label;
    view.markers[row] = marker;
    view.applied[row].valid = false;
}

void crazypod_menu_list_bind_icon(int row, lv_obj_t *circle,
                                  lv_obj_t *icon)
{
    if(row < 0 || row >= CRAZYPOD_MENU_LIST_ROWS)
        return;
    view.circles[row] = circle;
    view.icons[row] = icon;
    view.applied[row].valid = false;
}

void crazypod_menu_list_bind_bar(int row, lv_obj_t *bar)
{
    if(row < 0 || row >= CRAZYPOD_MENU_LIST_ROWS)
        return;
    view.bars[row] = bar;
    view.applied[row].valid = false;
}

void crazypod_menu_list_bind_detail(int row, lv_obj_t *detail)
{
    if(row < 0 || row >= CRAZYPOD_MENU_LIST_ROWS)
        return;
    view.details[row] = detail;
    view.applied[row].valid = false;
}

void crazypod_menu_list_bind_scroll_thumb(lv_obj_t *thumb)
{
    view.scroll_thumb = thumb;
    view.scroll_valid = false;
}

void crazypod_menu_list_bind_scroll_track(lv_obj_t *track)
{
    view.scroll_track = track;
    view.scroll_valid = false;
}

bool crazypod_menu_list_row_bound(int row)
{
    return row >= 0 && row < CRAZYPOD_MENU_LIST_ROWS &&
        view.rows[row] != NULL;
}

static bool row_state_matches(
    const struct crazypod_menu_row_state *state,
    bool visible, const char *title, const char *detail,
    bool selected, bool light,
    lv_opa_t label_opa, uint32_t panel_color,
    uint32_t primary_color, uint32_t secondary_color,
    bool gradient, enum crazypod_menu_icon icon,
    lv_opa_t icon_opa, const char *marker_text,
    lv_opa_t marker_opa)
{
    return state->valid &&
        state->visible == visible &&
        state->selected == selected &&
        state->light == light &&
        state->gradient == gradient &&
        state->label_opa == label_opa &&
        state->icon_opa == icon_opa &&
        state->marker_opa == marker_opa &&
        state->panel_color == panel_color &&
        state->primary_color == primary_color &&
        state->secondary_color == secondary_color &&
        state->icon == icon &&
        strcmp(state->title, title) == 0 &&
        strcmp(state->detail, detail) == 0 &&
        strcmp(state->marker, marker_text) == 0;
}

static void row_state_store(
    struct crazypod_menu_row_state *state,
    bool visible, const char *title, const char *detail,
    bool selected, bool light,
    lv_opa_t label_opa, uint32_t panel_color,
    uint32_t primary_color, uint32_t secondary_color,
    bool gradient, enum crazypod_menu_icon icon,
    lv_opa_t icon_opa, const char *marker_text,
    lv_opa_t marker_opa)
{
    state->valid = true;
    state->visible = visible;
    state->selected = selected;
    state->light = light;
    state->gradient = gradient;
    state->label_opa = label_opa;
    state->icon_opa = icon_opa;
    state->marker_opa = marker_opa;
    state->panel_color = panel_color;
    state->primary_color = primary_color;
    state->secondary_color = secondary_color;
    state->icon = icon;
    crazypod_ui_text_copy_truncated(
        state->title, sizeof(state->title), title);
    crazypod_ui_text_copy_truncated(
        state->detail, sizeof(state->detail), detail);
    crazypod_ui_text_copy_truncated(
        state->marker, sizeof(state->marker), marker_text);
}

void crazypod_menu_list_seed_row(
    int row, bool visible, const char *title, const char *detail,
    bool selected, bool light,
    lv_opa_t label_opa, uint32_t panel_color, uint32_t primary_color,
    uint32_t secondary_color, bool gradient,
    enum crazypod_menu_icon icon,
    lv_opa_t icon_opa, const char *marker_text, lv_opa_t marker_opa)
{
    if(row < 0 || row >= CRAZYPOD_MENU_LIST_ROWS ||
       view.rows[row] == NULL)
        return;
    row_state_store(
        &view.applied[row], visible,
        title != NULL ? title : "",
        detail != NULL ? detail : "",
        selected, light, label_opa, panel_color,
        primary_color, secondary_color, gradient, icon,
        icon_opa, marker_text != NULL ? marker_text : "",
        marker_opa);
}

void crazypod_menu_list_seed_scroll(int y, int height, bool visible)
{
    view.scroll_valid = true;
    view.scroll_y = y;
    view.scroll_height = height;
    view.scroll_visible = visible;
}

/* No selected fill, so selected text keeps the theme
 * ink in both themes. */
static uint32_t row_text_ink(
    bool selected, bool light, bool gradient,
    uint32_t primary_color, uint32_t secondary_color)
{
    (void)selected;
    (void)gradient;
    (void)primary_color;
    (void)secondary_color;
    return light ? 0x141418 : 0xFFFFFF;
}

void crazypod_menu_list_refresh_row(
    int row, bool visible, const char *title, const char *detail,
    bool selected, bool light,
    lv_opa_t label_opa, uint32_t panel_color, uint32_t primary_color,
    uint32_t secondary_color, bool gradient,
    enum crazypod_menu_icon icon,
    lv_opa_t icon_opa, const char *marker_text, lv_opa_t marker_opa)
{
    lv_obj_t *box;
    struct crazypod_menu_row_state *applied;
    struct crazypod_menu_row_state previous;
    bool full;

    if(row < 0 || row >= CRAZYPOD_MENU_LIST_ROWS)
        return;
    box = view.rows[row];
    if(box == NULL)
        return;
    if(title == NULL)
        title = "";
    if(detail == NULL)
        detail = "";
    if(marker_text == NULL)
        marker_text = "";
    applied = &view.applied[row];
    /*
     * LVGL style setters do not short-circuit on equal
     * values; each one invalidates the row. Skip rows
     * whose full applied state is unchanged so moving
     * the selection only repaints the two rows whose
     * selected flag flipped. A changed row applies only
     * the property groups whose inputs actually moved:
     * when the window shifts by one, every row gets a
     * new title/detail, but its colors, opacities, bar
     * and icon circle are already correct, so re-setting
     * them was pure invalidation and style work.
     */
    if(row_state_matches(
           applied, visible, title, detail, selected, light,
           label_opa, panel_color, primary_color,
           secondary_color, gradient, icon, icon_opa,
           marker_text, marker_opa))
        return;
    previous = *applied;
    /* A row coming back from hidden (or first use) gets
     * every group: its marquee was parked while hidden
     * and its text may be stale. */
    full = !previous.valid || !previous.visible;
    row_state_store(
        applied, visible, title, detail, selected, light,
        label_opa, panel_color, primary_color,
        secondary_color, gradient, icon, icon_opa,
        marker_text, marker_opa);
    if(!visible) {
        crazypod_marquee_configure(
            view.labels[row], false);
        if(view.details[row] != NULL)
            crazypod_marquee_configure(
                view.details[row], false);
        lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    if(full || !previous.visible)
        lv_obj_remove_flag(box, LV_OBJ_FLAG_HIDDEN);
    {
        uint32_t ink = row_text_ink(
            selected, light, gradient,
            primary_color, secondary_color);
        uint32_t previous_ink = row_text_ink(
            previous.selected, previous.light,
            previous.gradient, previous.primary_color,
            previous.secondary_color);

        if(full || ink != previous_ink) {
            if(view.labels[row] != NULL)
                lv_obj_set_style_text_color(
                    view.labels[row], lv_color_hex(ink), 0);
            if(view.details[row] != NULL)
                lv_obj_set_style_text_color(
                    view.details[row], lv_color_hex(ink), 0);
            if(view.markers[row] != NULL)
                lv_obj_set_style_text_color(
                    view.markers[row], lv_color_hex(ink), 0);
            if(view.icons[row] != NULL)
                lv_obj_set_style_image_recolor(
                    view.icons[row], lv_color_hex(ink), 0);
        }
    }
    if(view.labels[row] != NULL) {
        if(full || previous.selected != selected ||
           strcmp(previous.title, title) != 0)
            crazypod_marquee_set_text(
                view.labels[row], title, selected);
        if(full || previous.label_opa != label_opa)
            lv_obj_set_style_text_opa(
                view.labels[row], label_opa, 0);
    }
    if(view.details[row] != NULL) {
        if(full || previous.selected != selected ||
           strcmp(previous.detail, detail) != 0)
            crazypod_marquee_set_text(
                view.details[row], detail, selected);
        if(full || previous.selected != selected) {
            /* Match the full render: Settings subtitles
             * are deeper than other light lists. */
            bool settings =
                view.route >= SETTINGS_ROUTE_MENU &&
                view.route <= SETTINGS_ROUTE_MAIN_MENU_ACTIONS;

            lv_obj_set_style_text_opa(
                view.details[row],
                settings ? (selected ? 235 : 205)
                         : (selected ? 190 : 155), 0);
        }
        if(light && view.labels[row] != NULL &&
           (full || previous.light != light ||
            (previous.detail[0] != '\0') !=
                (detail[0] != '\0')))
            lv_obj_set_y(view.labels[row],
                         detail[0] != '\0' ? 4 : 8);
    }
    /* One selected style for full and incremental
     * renders, in every app and both themes: the
     * small accent bar only. No fill block, no
     * border, no shadow. The bar flag setters
     * early-return when the flag is already right,
     * so toggling unconditionally cannot desync it
     * from the selection. The five constant box
     * styles are different: LVGL style setters do
     * not short-circuit, each one refreshes style
     * and invalidates the row. They only need
     * applying when this row was never applied or
     * was hidden (full): a visible row already
     * carries them from its full render (seeded
     * into the applied state) or an earlier refresh,
     * and nothing else restyles the row box. */
    if(view.bars[row] != NULL) {
        if(selected)
            lv_obj_remove_flag(
                view.bars[row], LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(view.bars[row], LV_OBJ_FLAG_HIDDEN);
    }
    if(full) {
        lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_grad_dir(box, LV_GRAD_DIR_NONE, 0);
        lv_obj_set_style_border_width(box, 0, 0);
        lv_obj_set_style_shadow_width(box, 0, 0);
        lv_obj_set_style_shadow_opa(box, LV_OPA_TRANSP, 0);
    }

    if(view.circles[row] != NULL) {
        const lv_image_dsc_t *asset =
            crazypod_menu_icon_asset(icon);
        bool has_icon = asset != NULL;
        bool had_icon =
            crazypod_menu_icon_asset(previous.icon) != NULL;

        /* Icon presence is structural: toggle the
         * pre-bound circle and move the text instead
         * of leaving the old geometry behind. Only
         * when presence (or theme) actually changed;
         * swapping one icon for another keeps the
         * same geometry. */
        if(full || previous.light != light ||
           had_icon != has_icon) {
            if(has_icon)
                lv_obj_remove_flag(
                    view.circles[row], LV_OBJ_FLAG_HIDDEN);
            else
                lv_obj_add_flag(
                    view.circles[row], LV_OBJ_FLAG_HIDDEN);
            if(view.labels[row] != NULL) {
                lv_obj_set_x(view.labels[row],
                             has_icon ? (light ? 38 : 34) : 12);
                lv_obj_set_width(view.labels[row],
                                 has_icon ? (light ? 248 : 88)
                                          : (light ? 272 : 120));
            }
            if(view.details[row] != NULL) {
                lv_obj_set_x(view.details[row],
                             has_icon ? 38 : 12);
                lv_obj_set_width(view.details[row],
                                 has_icon ? 248 : 272);
            }
        }
        if(full || previous.light != light ||
           previous.selected != selected)
            lv_obj_set_style_bg_opa(
                view.circles[row],
                light ? (selected ? 20 : 12)
                      : (selected ? 45 : 18), 0);
        if(view.icons[row] != NULL && has_icon) {
            if(full || previous.icon != icon)
                lv_image_set_src(view.icons[row], asset);
            if(full || previous.icon_opa != icon_opa)
                lv_obj_set_style_opa(
                    view.icons[row], icon_opa, 0);
        }
    }
    if(view.markers[row] != NULL) {
        /* A previously applied row's marker text is the
         * cached one; only a full row may disagree with
         * the object the full render built. */
        if(strcmp(full ? lv_label_get_text(view.markers[row])
                       : previous.marker,
                  marker_text) != 0)
            CP_LV_LABEL_SET_TEXT(view.markers[row], marker_text);
        if(full || previous.marker_opa != marker_opa)
            lv_obj_set_style_text_opa(
                view.markers[row], marker_opa, 0);
    }
}

void crazypod_menu_list_refresh_scroll(
    int y, int height, bool visible)
{
    if(view.scroll_thumb == NULL)
        return;
    if(view.scroll_valid && view.scroll_y == y &&
       view.scroll_height == height &&
       view.scroll_visible == visible)
        return;
    view.scroll_valid = true;
    view.scroll_y = y;
    view.scroll_height = height;
    view.scroll_visible = visible;
    if(visible) {
        lv_obj_remove_flag(view.scroll_thumb, LV_OBJ_FLAG_HIDDEN);
        if(view.scroll_track != NULL)
            lv_obj_remove_flag(
                view.scroll_track, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_y(view.scroll_thumb, y);
        lv_obj_set_height(view.scroll_thumb, height);
    }
    else {
        lv_obj_add_flag(view.scroll_thumb, LV_OBJ_FLAG_HIDDEN);
        if(view.scroll_track != NULL)
            lv_obj_add_flag(view.scroll_track, LV_OBJ_FLAG_HIDDEN);
    }
}

#endif
