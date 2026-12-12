#include "config.h"

#ifdef IPOD_6G

#include "../../crazypod_appearance.h"
#include "../features/music/crazypod_music_feature.h"
#include "../features/notes/crazypod_notes_feature.h"
#include "../features/organizer/crazypod_organizer_feature.h"
#include "../navigation/crazypod_route_query.h"
#include "../navigation/crazypod_ui_routes.h"
#include "../presentation/crazypod_menu_list.h"
#include "../presentation/crazypod_ui_menu_layout.h"
#include "crazypod_menu_rows.h"

#define VISIBLE_ROWS_DARK 6
#define VISIBLE_ROWS_LIGHT 5
#define SCROLL_Y_DARK 66
#define SCROLL_Y_LIGHT 64
#define SCROLL_HEIGHT_DARK 164
#define SCROLL_HEIGHT_LIGHT 168
#define COLOR_PANEL 0x1B1B22
#define COLOR_LIGHT_PANEL 0xFFFFFF
#define COLOR_LIGHT_SELECTED 0xE4E4E8

static uint32_t highlight_color(int color)
{
    return crazypod_appearance_color(color);
}

void crazypod_menu_rows_refresh(const struct route_state *state)
{
    int count = crazypod_route_query_item_count(
        state, crazypod_music_search_query());
    /* Same rule as the route renderer: music stays dark,
     * every other app list is the wide light layout, and
     * Notes may be wide dark. The incremental refresh
     * must use the same visible-row count as the full
     * render or the selection window drifts away from
     * the rows on screen. */
    bool notes_dark =
        crazypod_notes_feature_route_dark(state->route);
    bool light =
        (int)state->route > (int)MUSIC_ROUTE_NOW_PLAYING &&
        !notes_dark;
    bool wide = light ||
        (state->route >= NOTES_ROUTE_MENU &&
         state->route <= NOTES_ROUTE_READER);
    int visible_rows =
        wide ? VISIBLE_ROWS_LIGHT : VISIBLE_ROWS_DARK;
    int start;
    int row;

    if(!crazypod_menu_list_matches(state->route) || count <= 0)
        return;
    start = crazypod_ui_menu_window_start(
        count, state->selected, visible_rows);

    for(row = 0; row < VISIBLE_ROWS_DARK; ++row) {
        int index = start + row;
        bool visible = row < visible_rows && index < count;
        bool selected = visible && index == state->selected;
        enum crazypod_menu_icon icon = visible
            ? crazypod_route_query_item_icon(state, index)
            : CRAZYPOD_MENU_ICON_NONE;
        const char *marker_text =
            visible && crazypod_route_query_item_is_current(state, index)
                ? LV_SYMBOL_OK :
            light ? "" :
            selected ? LV_SYMBOL_PLAY :
            state->route == MUSIC_ROUTE_SEARCH ? "" : LV_SYMBOL_BULLET;

        crazypod_menu_list_refresh_row(
            row, visible,
            visible ? crazypod_route_query_item_title(
                state, index, crazypod_music_search_query(),
                crazypod_organizer_feature_stopwatch_running(),
                crazypod_organizer_feature_workout_running()) : "",
            visible ? crazypod_route_query_item_detail(
                state, index) : "",
            selected, light,
            selected ? 255 : 195,
            light ? COLOR_LIGHT_PANEL : COLOR_PANEL,
            light ? COLOR_LIGHT_SELECTED
            : notes_dark ? 0x2C2C34 :
                highlight_color(
                    crazypod_appearance_get()->primary_color),
            light ? COLOR_LIGHT_SELECTED
            : notes_dark ? 0x2C2C34 :
                highlight_color(
                    crazypod_appearance_get()->secondary_color),
            !light && !notes_dark &&
                crazypod_appearance_get()->highlight_style != 0,
            icon, selected ? 255 : 170,
            marker_text, selected ? 205 : 140);
    }
    if(count > visible_rows) {
        int thumb_height;
        int thumb_y;

        crazypod_ui_menu_scroll_thumb(
            count, state->selected, visible_rows,
            wide ? SCROLL_Y_LIGHT : SCROLL_Y_DARK,
            wide ? SCROLL_HEIGHT_LIGHT : SCROLL_HEIGHT_DARK,
            12, &thumb_y, &thumb_height);
        crazypod_menu_list_refresh_scroll(thumb_y, thumb_height);
    }
}

#endif
