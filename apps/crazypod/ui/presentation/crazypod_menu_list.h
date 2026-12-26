#ifndef CRAZYPOD_MENU_LIST_H
#define CRAZYPOD_MENU_LIST_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#include "../crazypod_menu_icon.h"
#include "../navigation/crazypod_ui_routes.h"

void crazypod_menu_list_reset(enum crazypod_route route);
void crazypod_menu_list_clear(void);
bool crazypod_menu_list_matches(enum crazypod_route route);

void crazypod_menu_list_bind_row(int row, lv_obj_t *box,
                                 lv_obj_t *label, lv_obj_t *marker);
void crazypod_menu_list_bind_icon(int row, lv_obj_t *circle,
                                  lv_obj_t *icon);
void crazypod_menu_list_bind_bar(int row, lv_obj_t *bar);
void crazypod_menu_list_bind_detail(int row, lv_obj_t *detail);
void crazypod_menu_list_bind_scroll_thumb(lv_obj_t *thumb);
void crazypod_menu_list_bind_scroll_track(lv_obj_t *track);
bool crazypod_menu_list_row_bound(int row);

void crazypod_menu_list_refresh_row(
    int row, bool visible, const char *title, const char *detail,
    bool selected, bool light,
    lv_opa_t label_opa, uint32_t panel_color, uint32_t primary_color,
    uint32_t secondary_color, bool gradient,
    enum crazypod_menu_icon icon,
    lv_opa_t icon_opa, const char *marker_text, lv_opa_t marker_opa);
void crazypod_menu_list_refresh_scroll(int y, int height, bool visible);

/* Record what a full render already drew, without touching
 * any object, so the first incremental refresh after it
 * repaints only rows that actually changed instead of
 * treating every bound row as never-applied. Callers must
 * pass the values the refresh path will pass for the same
 * row (see crazypod_menu_rows_refresh); a mismatch is safe,
 * it only costs one full row refresh. */
void crazypod_menu_list_seed_row(
    int row, bool visible, const char *title, const char *detail,
    bool selected, bool light,
    lv_opa_t label_opa, uint32_t panel_color, uint32_t primary_color,
    uint32_t secondary_color, bool gradient,
    enum crazypod_menu_icon icon,
    lv_opa_t icon_opa, const char *marker_text, lv_opa_t marker_opa);
void crazypod_menu_list_seed_scroll(int y, int height, bool visible);

#endif
