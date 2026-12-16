#include "config.h"

#include "../../../crazypod_l10n.h"

#ifdef IPOD_6G

#include <stdio.h>
#include <string.h>

#include "lvgl.h"

#include "../../../crazypod_music.h"
#include "../../presentation/crazypod_ui_menu_layout.h"
#include "../../presentation/crazypod_ui_widgets.h"
#include "../../presentation/crazypod_menu_list.h"
#include "crazypod_search_screen.h"

#define COLOR_WHITE 0xFFFFFF
#define COLOR_DETAIL 0x08080D
#define CRAZYPOD_VISIBLE_ROWS 6
#define CRAZYPOD_SEARCH_PREVIEW_ROWS 2
#define CRAZYPOD_MENU_HEADER_X 16
#define CRAZYPOD_MENU_HEADER_Y 38
#define CRAZYPOD_MENU_HEADER_WIDTH 128
#define CRAZYPOD_MENU_HEADER_HEIGHT 24
#define CRAZYPOD_MENU_ROW_X 8
#define CRAZYPOD_MENU_ROW_Y 64
#define CRAZYPOD_MENU_ROW_WIDTH 140
#define CRAZYPOD_MENU_ROW_HEIGHT 28
#define CRAZYPOD_MENU_ROW_STEP 28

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

/* The query highlight uses the user's appearance colors, which
 * can be white/cyan/amber: white text on those is unreadable,
 * so pick dark ink when the highlight gradient is light.
 * Static per render; no per-frame work. The selected row
 * uses the same ink, and the shared menu-list refresh
 * reapplies it when the selection moves. */
static uint32_t highlight_ink(
    const struct crazypod_search_screen_context *context)
{
    uint32_t colors[2] = {
        context->primary_color, context->secondary_color
    };
    unsigned luminance = 0;
    int i;

    for(i = 0; i < (context->gradient_highlight ? 2 : 1); ++i) {
        unsigned red = (colors[i] >> 16) & 0xff;
        unsigned green = (colors[i] >> 8) & 0xff;
        unsigned blue = colors[i] & 0xff;

        luminance += (54 * red + 183 * green + 19 * blue) >> 8;
    }
    if(context->gradient_highlight)
        luminance /= 2;
    return luminance >= 118 ? COLOR_DETAIL : COLOR_WHITE;
}

void crazypod_search_screen_render(
    const struct route_state *state,
    const struct crazypod_search_screen_context *context)
{
    int count = context->item_count;
    int start;
    int row;
    int result_count = context->query[0] != '\0'
        ? crazypod_music_search_count(context->query) : 0;
    lv_obj_t *label;
    lv_obj_t *query_box;
    uint32_t ink = highlight_ink(context);
    char text[96];

    crazypod_menu_list_reset(state->route);

    label = make_label(context->parent, CP_TR("SEARCH"),
                       context->metadata_font,
                       COLOR_WHITE, 165);
    lv_obj_set_pos(label, CRAZYPOD_MENU_HEADER_X,
                   CRAZYPOD_MENU_HEADER_Y);
    lv_obj_set_width(label, CRAZYPOD_MENU_HEADER_WIDTH);
    lv_obj_set_height(label, CRAZYPOD_MENU_HEADER_HEIGHT);

    query_box = context->make_panel(
        context->parent, CRAZYPOD_GLASS_SLOT_SEARCH_QUERY,
        170, 43, 136, 38, 12);
    if(context->query[0] != '\0') {
        lv_obj_t *active = make_box(
            query_box, 0, 0, 136, 38, 12,
            context->primary_color, 82);

        if(context->gradient_highlight) {
            lv_obj_set_style_bg_grad_color(
                active, lv_color_hex(context->secondary_color), 0);
            lv_obj_set_style_bg_grad_dir(active, LV_GRAD_DIR_HOR, 0);
        }
        lv_obj_remove_flag(active, LV_OBJ_FLAG_CLICKABLE);
    }
    label = make_label(query_box, LV_SYMBOL_KEYBOARD,
                       &lv_font_montserrat_12,
                       context->query[0] != '\0' ? ink : COLOR_WHITE,
                       context->query[0] != '\0' ? 235 : 155);
    lv_obj_set_pos(label, 10, 12);
    {
        /* Show the tail of a long query (the part just
         * typed) instead of dots truncating it away. */
        static char query_tail[64];
        const char *query = context->query;
        size_t length = strlen(query);

        if(length > 12) {
            size_t start = length - 12;

            while(query[start] != '\0' &&
                  ((unsigned char)query[start] & 0xc0) == 0x80)
                ++start;
            snprintf(query_tail, sizeof(query_tail),
                     "...%s", query + start);
            query = query_tail;
        }
        label = make_label(query_box,
                       context->query[0] != '\0'
                           ? query : CP_TR("Start typing"),
                       context->metadata_font,
                       context->query[0] != '\0' ? ink : COLOR_WHITE,
                       context->query[0] != '\0' ? 255 : 180);
    lv_obj_set_pos(label, 31, 10);
    lv_obj_set_width(label, 92);
    lv_obj_set_height(label, 23);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    }

    start = crazypod_ui_menu_window_start(
        count, state->selected, CRAZYPOD_VISIBLE_ROWS);

    for(row = 0; row < CRAZYPOD_VISIBLE_ROWS; ++row) {
        int index = start + row;
        int y = CRAZYPOD_MENU_ROW_Y + row * CRAZYPOD_MENU_ROW_STEP;
        bool selected = index == state->selected;
        lv_obj_t *row_box;
        lv_obj_t *marker;
        const char *title;

        if(index >= count)
            break;

        row_box = make_box(context->parent,
                           CRAZYPOD_MENU_ROW_X, y,
                           CRAZYPOD_MENU_ROW_WIDTH,
                           CRAZYPOD_MENU_ROW_HEIGHT, 8,
                           selected ? context->primary_color : context->panel_color,
                           selected ? 220 : LV_OPA_TRANSP);
        if(selected) {
            if(context->gradient_highlight) {
                lv_obj_set_style_bg_grad_color(
                    row_box, lv_color_hex(context->secondary_color), 0);
                lv_obj_set_style_bg_grad_dir(row_box, LV_GRAD_DIR_HOR, 0);
            }
            lv_obj_set_style_border_width(row_box, 1, 0);
            lv_obj_set_style_border_color(row_box,
                                           lv_color_hex(COLOR_WHITE), 0);
            lv_obj_set_style_border_opa(row_box, 90, 0);
        }

        title = context->item_title(state, index);
        label = make_label(row_box, title != NULL ? title : "",
                           context->metadata_font,
                           selected ? highlight_ink(context)
                                    : COLOR_WHITE,
                           selected ? 255 : 195);
        lv_obj_set_width(label, 104);
        crazypod_ui_widget_align_row_label(
            label, 14, CRAZYPOD_UI_ROW_LABEL_TEXT);
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);

        marker = make_label(row_box,
                            selected ? LV_SYMBOL_PLAY : "",
                            &lv_font_montserrat_8,
                            selected ? highlight_ink(context)
                                     : COLOR_WHITE,
                            selected ? 230 : 75);
        crazypod_ui_widget_align_row_label(
            marker, 128, CRAZYPOD_UI_ROW_LABEL_MARKER);
        crazypod_menu_list_bind_row(row, row_box, label, marker);
    }

    context->make_panel(
        context->parent, CRAZYPOD_GLASS_SLOT_SEARCH_RESULTS,
        170, 91, 136, 104, 12);
    snprintf(text, sizeof(text), CP_FMT("%d match%s"),
             result_count, result_count == 1 ? "" : "es");
    label = make_label(context->parent,
                       context->query[0] != '\0'
                           ? text : CP_TR("Live results"),
                       &lv_font_montserrat_10,
                       COLOR_WHITE,
                       context->query[0] != '\0' ? 225 : 175);
    lv_obj_set_pos(label, 182, 101);
    lv_obj_set_width(label, 112);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);

    if(context->query[0] == '\0') {
        label = make_label(context->parent,
                           CP_TR("Choose a letter, then press Select."),
                           &lv_font_montserrat_10,
                           COLOR_WHITE, 190);
        lv_obj_set_pos(label, 182, 125);
        lv_obj_set_width(label, 112);
        lv_obj_set_height(label, 52);
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
    }
    else if(result_count <= 0) {
        label = make_label(context->parent,
                           CP_TR("No title, artist or album matched."),
                           &lv_font_montserrat_10,
                           COLOR_WHITE, 190);
        lv_obj_set_pos(label, 182, 125);
        lv_obj_set_width(label, 112);
        lv_obj_set_height(label, 52);
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
    }
    else {
        int shown = result_count < CRAZYPOD_SEARCH_PREVIEW_ROWS
            ? result_count : CRAZYPOD_SEARCH_PREVIEW_ROWS;
        int i;
        for(i = 0; i < shown; ++i) {
            struct crazypod_track track;
            int y = 124 + i * 30;
            if(!crazypod_music_copy_search_track(
                   context->query, i, &track))
                continue;
            label = make_label(context->parent, track.title,
                               &lv_font_montserrat_10,
                               COLOR_WHITE, i == 0 ? 240 : 205);
            lv_obj_set_pos(label, 182, y);
            lv_obj_set_width(label, 112);
            lv_obj_set_height(label, 15);
            lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
            label = make_label(context->parent, track.artist,
                               &lv_font_montserrat_10,
                               COLOR_WHITE, 170);
            lv_obj_set_pos(label, 182, y + 15);
            lv_obj_set_width(label, 112);
            lv_obj_set_height(label, 15);
            lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
        }
    }

    label = make_label(context->parent,
                       CP_TR("Wheel Choose  Select Action"),
                       &lv_font_montserrat_8,
                       COLOR_WHITE, 190);
    lv_obj_set_pos(label, 174, 200);
    lv_obj_set_width(label, 128);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    label = make_label(context->parent,
                       CP_TR("Choose View Results to listen"),
                       &lv_font_montserrat_8,
                       COLOR_WHITE, 170);
    lv_obj_set_pos(label, 174, 216);
    lv_obj_set_width(label, 128);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
}



#endif
