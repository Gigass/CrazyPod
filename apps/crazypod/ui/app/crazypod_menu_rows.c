#include "config.h"

#ifdef IPOD_6G

#include "../features/music/crazypod_music_feature.h"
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

bool crazypod_menu_rows_refresh(const struct route_state *state)
{
    int count = crazypod_route_query_item_count(
        state, crazypod_music_search_query());
    /* Same rule as the route renderer: music stays dark,
     * every other app list is the wide light layout. The
     * incremental refresh must use the same visible-row
     * count as the full render or the selection window
     * drifts away from the rows on screen. */
    bool light =
        (int)state->route > (int)MUSIC_ROUTE_NOW_PLAYING;
    int visible_rows =
        light ? VISIBLE_ROWS_LIGHT : VISIBLE_ROWS_DARK;
    int start;
    int row;

    if(!crazypod_menu_list_matches(state->route) || count <= 0)
        return false; /* empty state needs a full render */
    if(state->selected < 0 || state->selected >= count) {
        /* The catalog shrank under the selection; clamp
         * here so no row is left unselected. The route
         * state is the caller's mutable current route. */
        ((struct route_state *)state)->selected =
            state->selected < 0 ? 0 : count - 1;
    }
    {
        int needed = count < visible_rows ? count : visible_rows;
        int row_index;

        for(row_index = 0; row_index < needed; ++row_index) {
            if(!crazypod_menu_list_row_bound(row_index))
                return false; /* grew past the full render */
        }
    }
    start = crazypod_ui_menu_window_start(
        count, state->selected, visible_rows);

    /* Hoisted out of the row loop: these getters
     * cannot change mid-refresh, so querying them
     * per row was repeat work on every scroll step.
     * Rows at or past visible_rows are never bound
     * by this route's full render, so the loop
     * stops there instead of refreshing a phantom
     * sixth row on light lists. */
    {
        const char *search_query =
            crazypod_music_search_query();
        bool stopwatch_running =
            crazypod_organizer_feature_stopwatch_running();
        bool workout_running =
            crazypod_organizer_feature_workout_running();

        for(row = 0; row < visible_rows; ++row) {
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
                    state, index, search_query,
                    stopwatch_running, workout_running) : "",
                /* Dark lists bind no detail label and the
                 * detail query returns NULL for them;
                 * skip the per-row dispatch. */
                visible && light
                    ? crazypod_route_query_item_detail(state, index)
                    : "",
                selected, light,
                selected ? 255 : 195,
                light ? COLOR_LIGHT_PANEL : COLOR_PANEL,
                /* Match the full render exactly: music dark
                 * rows use the fixed panel highlight, light
                 * rows the shallow selected fill, no gradient. */
                light ? COLOR_LIGHT_SELECTED : 0x26262C,
                light ? COLOR_LIGHT_SELECTED : 0x26262C,
                false,
                icon, selected ? 255 : 170,
                marker_text, selected ? 205 : 140);
        }
    }
    {
        int thumb_height = 0;
        int thumb_y = light ? SCROLL_Y_LIGHT : SCROLL_Y_DARK;

        if(count > visible_rows)
            crazypod_ui_menu_scroll_thumb(
                count, state->selected, visible_rows,
                light ? SCROLL_Y_LIGHT : SCROLL_Y_DARK,
                light ? SCROLL_HEIGHT_LIGHT : SCROLL_HEIGHT_DARK,
                12, &thumb_y, &thumb_height);
        crazypod_menu_list_refresh_scroll(
            thumb_y, thumb_height, count > visible_rows);
    }
    return true;
}

#endif
