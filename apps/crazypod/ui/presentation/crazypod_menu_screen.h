#ifndef CRAZYPOD_MENU_SCREEN_H
#define CRAZYPOD_MENU_SCREEN_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#include "../navigation/crazypod_ui_routes.h"

struct crazypod_menu_screen_context {
    lv_obj_t *parent;
    int item_count;
    uint32_t primary_color;
    uint32_t secondary_color;
    uint32_t panel_color;
    uint32_t text_color;
    bool gradient_highlight;
    bool light_theme;
    bool wide_layout;
    const lv_font_t *metadata_font;
    const lv_font_t *header_font;
    const lv_font_t *row_font;
    const char *(*item_title)(
        const struct route_state *state, int index);
    const char *(*item_detail)(
        const struct route_state *state, int index);
    const lv_font_t *detail_font;
    bool (*item_is_current)(
        const struct route_state *state, int index);
};

void crazypod_menu_screen_render(
    const struct route_state *state,
    const struct crazypod_menu_screen_context *context);

#endif
