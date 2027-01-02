#include "config.h"

#include "../../crazypod_l10n.h"

#ifdef IPOD_6G

#include "lvgl.h"

#include "crazypod_ui_menu_layout.h"
#include "crazypod_ui_widgets.h"
#include "crazypod_empty_state.h"
#include "crazypod_menu_icon_assets.h"
#include "crazypod_menu_list.h"
#include "../navigation/crazypod_route_query.h"
#include "crazypod_marquee.h"
#include "crazypod_menu_screen.h"

#define CRAZYPOD_VISIBLE_ROWS 6
#define CRAZYPOD_MENU_HEADER_X 16
#define CRAZYPOD_MENU_HEADER_Y 38
#define CRAZYPOD_MENU_HEADER_WIDTH 128
#define CRAZYPOD_MENU_HEADER_HEIGHT 24
#define CRAZYPOD_MENU_ROW_X 8
#define CRAZYPOD_MENU_ROW_Y 64
#define CRAZYPOD_MENU_ROW_WIDTH 140
#define CRAZYPOD_MENU_ROW_HEIGHT 28
#define CRAZYPOD_MENU_ROW_STEP 28
#define CRAZYPOD_MENU_SCROLL_X 153
#define CRAZYPOD_MENU_SCROLL_Y 66
#define CRAZYPOD_MENU_SCROLL_HEIGHT 164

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

/* No selected fill, so selected text keeps the theme
 * ink in both themes. */
static uint32_t row_text_ink(
    const struct crazypod_menu_screen_context *context,
    bool selected)
{
    (void)selected;
    return context->text_color;
}

static void render_empty(
    const struct crazypod_menu_screen_context *context,
    bool wide, const char *symbol, const char *title,
    const char *message)
{
    if(wide)
        crazypod_empty_state_render(
            context->parent, symbol, title, message);
    else
        /* Dark lists own only the left pane; a centered
         * empty panel covered the preview on the right. */
        crazypod_empty_state_render_area(
            context->parent, CRAZYPOD_MENU_ROW_X,
            CRAZYPOD_MENU_ROW_WIDTH, symbol, title, message);
}

void crazypod_menu_screen_render(
    const struct route_state *state,
    const struct crazypod_menu_screen_context *context)
{
    int count = context->item_count;
    int start;
    int row;
    lv_obj_t *header;
    bool light = context->light_theme;
    bool wide = context->wide_layout;
    /* Settings lists carry the value subtitles users
     * scan for; deepen only those (other light lists
     * keep the quieter detail) and give Settings a
     * thinner, paler scrollbar to match. */
    bool settings = state->route >= SETTINGS_ROUTE_MENU &&
        state->route <= SETTINGS_ROUTE_MAIN_MENU_ACTIONS;
    int row_x = wide ? 8 : CRAZYPOD_MENU_ROW_X;
    int row_y = wide ? 56 : CRAZYPOD_MENU_ROW_Y;
    int row_width = wide ? 304 : CRAZYPOD_MENU_ROW_WIDTH;
    int row_height = wide ? 34 : CRAZYPOD_MENU_ROW_HEIGHT;
    int row_step = wide ? 36 : CRAZYPOD_MENU_ROW_STEP;
    int visible = wide ? 5 : CRAZYPOD_VISIBLE_ROWS;

    crazypod_menu_list_reset(state->route);
    header = make_label(context->parent, crazypod_route_query_title(state),
                        context->header_font != NULL
                            ? context->header_font
                            : context->metadata_font,
                        context->text_color, light ? 230 : 175);
    lv_obj_set_pos(header, CRAZYPOD_MENU_HEADER_X,
                   wide ? 34 : CRAZYPOD_MENU_HEADER_Y);
    lv_obj_set_width(header, wide ? 288 : CRAZYPOD_MENU_HEADER_WIDTH);
    lv_obj_set_height(header,
                      wide ? 24 : CRAZYPOD_MENU_HEADER_HEIGHT);
    lv_label_set_long_mode(header, LV_LABEL_LONG_MODE_DOTS);

    if(count <= 0) {
        if(state->route == DIY_ROUTE_WALLPAPER_FILES)
            render_empty(
                context, wide, LV_SYMBOL_IMAGE, CP_TR("No Pictures"),
                CP_TR("Add JPG or BMP files to /Pictures."));
        else if(state->route == PHOTOS_ROUTE_LIBRARY)
            render_empty(context, wide,
                LV_SYMBOL_IMAGE,
                CP_TR("No Pictures"),
                CP_TR("Add JPG, JPEG or BMP files to /Pictures."));
        else if(state->route == PHOTOS_ROUTE_VIDEOS ||
                state->route == PHOTOS_ROUTE_DELETE_VIDEOS)
            render_empty(context, wide,
                LV_SYMBOL_PLAY,
                CP_TR("No Videos"),
                CP_TR("Convert MPG or MPEG files into /Videos."));
        else if(state->route == PHOTOS_ROUTE_FAVORITES)
            render_empty(context, wide,
                LV_SYMBOL_IMAGE,
                CP_TR("No Favorites"),
                               CP_TR("Hold Select on a photo to save it here."));
        else if(state->route == EXTRAS_ROUTE_MENU)
            render_empty(context, wide,
                LV_SYMBOL_DIRECTORY,
                CP_TR("Nothing Hidden"),
                CP_TR("Hide apps in Settings > Main Menu."));
        else if(state->route == UTILITIES_ROUTE_MENU)
            render_empty(context, wide,
                LV_SYMBOL_FILE,
                CP_TR("No Mini Apps"),
                CP_TR("Copy a CPK directly to /MiniApps."));
        else if(state->route == NOTES_ROUTE_MENU)
            render_empty(context, wide,
                LV_SYMBOL_EDIT,
                CP_TR("No Notes"),
                CP_TR("Add TXT or MD files to /Notes."));
        else if(state->route == BOOKS_ROUTE_LIBRARY)
            render_empty(context, wide,
                LV_SYMBOL_FILE,
                CP_TR("No Books"),
                CP_TR("Add EPUB, TXT or Markdown files to /Books."));
        else if(state->route == BOOKS_ROUTE_RECENTS)
            render_empty(context, wide,
                LV_SYMBOL_FILE,
                CP_TR("No Recent Books"),
                CP_TR("Open a book to add it here."));
        else if(state->route == BOOKS_ROUTE_FAVORITES)
            render_empty(context, wide,
                LV_SYMBOL_FILE,
                CP_TR("No Favorites"),
                CP_TR("Favorite a book from Book Actions."));
        else if(state->route == BOOKS_ROUTE_BOOKMARKS)
            render_empty(context, wide,
                LV_SYMBOL_FILE,
                CP_TR("No Bookmark"),
                CP_TR("Press PLAY while reading to save this page."));
        else if(state->route == PODCASTS_ROUTE_MENU)
            render_empty(context, wide,
                LV_SYMBOL_AUDIO,
                CP_TR("No Podcasts"),
                CP_TR("Add audio files under /Podcasts and rescan."));
        else if(state->route == CONTACTS_ROUTE_LIST)
            render_empty(context, wide,
                NULL,
                CP_TR("No Contacts"),
                CP_TR("Add VCF files to /Contacts."));
        else if(state->route == WORKOUT_ROUTE_HISTORY)
            render_empty(context, wide,
                LV_SYMBOL_PLAY,
                CP_TR("No Workouts"),
                CP_TR("Start a time-only workout first."));
        else if(state->route == NOTES_ROUTE_SEARCH_RESULTS)
            render_empty(context, wide,
                LV_SYMBOL_EDIT,
                CP_TR("No Matching Notes"),
                CP_TR("Try a different search."));
        else if(state->route == BOOKS_ROUTE_CHAPTERS)
            render_empty(context, wide,
                LV_SYMBOL_FILE,
                CP_TR("No Chapters"),
                CP_TR("This book has no chapter list."));
        else if(state->route == MUSIC_ROUTE_PLAYLISTS)
            render_empty(context, wide,
                LV_SYMBOL_AUDIO,
                CP_TR("No Playlists"),
                CP_TR("Add playlist files to /Playlists."));
        else if(state->route == MUSIC_ROUTE_PLAYLIST_SONGS)
            render_empty(context, wide,
                LV_SYMBOL_AUDIO,
                CP_TR("Empty Playlist"),
                CP_TR("This playlist has no songs."));
        else if(state->route == MUSIC_ROUTE_ALL ||
                state->route == MUSIC_ROUTE_ARTISTS ||
                state->route == MUSIC_ROUTE_ARTIST_SONGS ||
                state->route == MUSIC_ROUTE_ALBUMS ||
                state->route == MUSIC_ROUTE_ALBUM_SONGS ||
                state->route == MUSIC_ROUTE_SONGS ||
                state->route == MUSIC_ROUTE_SEARCH_RESULTS ||
                state->route == MUSIC_ROUTE_QUEUE)
            render_empty(
                context, wide, LV_SYMBOL_AUDIO, CP_TR("Nothing Here"),
                CP_TR("Add local music and rescan."));
        else
            render_empty(
                context, wide, LV_SYMBOL_DIRECTORY,
                CP_TR("Nothing Here"),
                CP_TR("There is nothing to show here."));
        return;
    }

    start = crazypod_ui_menu_window_start(
        count, state->selected, visible);

    for(row = 0; row < visible; ++row) {
        int index = start + row;
        int y = row_y + row * row_step;
        bool selected = index == state->selected;
        lv_obj_t *row_box;
        lv_obj_t *label;
        lv_obj_t *marker;
        const char *title;
        const char *detail = NULL;
        const char *marker_text;
        enum crazypod_menu_icon icon_id;
        int text_x = 12;
        int text_width = wide ? 272 : 120;

        if(index >= count)
            break;
        /* Selection is the small accent bar only, in
         * every app and both themes: no fill block, no
         * border, no shadow. */
        row_box = make_box(context->parent,
                           row_x, y,
                           row_width,
                           row_height, wide ? 12 : 8,
                           context->panel_color,
                           LV_OPA_TRANSP);
        {
            /* Every row carries its accent bar, bound for
             * the incremental refresh to toggle. Creating
             * it only on the selected row left the bar
             * behind when the selection moved. */
            lv_obj_t *row_bar = make_box(
                row_box, context->light_theme ? 1 : 0,
                context->light_theme ? 6 : 8, 3,
                row_height - (context->light_theme ? 12 : 16), 2,
                context->light_theme ? 0x2A2A31 : 0xFA233B,
                context->light_theme ? 200 : LV_OPA_COVER);

            lv_obj_set_style_border_width(row_box, 0, 0);
            lv_obj_set_style_shadow_width(row_box, 0, 0);
            lv_obj_set_style_shadow_opa(row_box, LV_OPA_TRANSP, 0);
            if(!selected)
                lv_obj_add_flag(row_bar, LV_OBJ_FLAG_HIDDEN);
            crazypod_menu_list_bind_bar(row, row_bar);
        }

        {
            icon_id =
                crazypod_route_query_item_icon(state, index);
            const lv_image_dsc_t *icon_asset =
                crazypod_menu_icon_asset(icon_id);

            {
                lv_obj_t *circle = make_box(
                    row_box, 0, 0, wide ? 24 : 21,
                    wide ? 24 : 21,
                    LV_RADIUS_CIRCLE, context->text_color,
                    context->light_theme
                        ? (selected ? 20 : 12)
                        : (selected ? 45 : 18));
                lv_obj_t *icon = lv_image_create(circle);

                lv_obj_align(circle, LV_ALIGN_LEFT_MID, 6, 0);
                if(icon_asset != NULL)
                    lv_image_set_src(icon, icon_asset);
                else
                    lv_obj_add_flag(circle, LV_OBJ_FLAG_HIDDEN);
                lv_obj_set_style_image_recolor(
                    icon,
                    lv_color_hex(row_text_ink(context, selected)),
                    0);
                lv_obj_set_style_image_recolor_opa(
                    icon, LV_OPA_COVER, 0);
                lv_obj_set_style_opa(
                    icon, selected ? 255 : 170, 0);
                lv_obj_center(icon);
                crazypod_menu_list_bind_icon(row, circle, icon);
                if(icon_asset != NULL) {
                    text_x = wide ? 38 : 34;
                    text_width = wide ? 248 : 88;
                }
            }
        }
        title = context->item_title(state, index);
        if(title == NULL)
            title = "";
        label = make_label(row_box, title,
                           context->row_font != NULL
                               ? context->row_font
                               : context->metadata_font,
                           row_text_ink(context, selected),
                           selected ? 255 : 195);
        lv_obj_set_width(label, text_width);
        if(wide) {
            /* Query the detail once per row: some
             * features format it into a static buffer,
             * so a second query is pure repeat work. */
            detail = context->item_detail != NULL
                ? context->item_detail(state, index) : NULL;
            lv_obj_set_pos(label, text_x,
                           detail != NULL && detail[0] != '\0'
                               ? 4 : 8);
        }
        else {
            crazypod_ui_widget_align_row_label(
                label, text_x, CRAZYPOD_UI_ROW_LABEL_TEXT);
        }
        crazypod_marquee_configure(label, selected);

        if(wide) {
            lv_obj_t *sub = make_label(
                row_box, detail != NULL ? detail : "",
                context->detail_font != NULL
                    ? context->detail_font
                    : context->row_font,
                row_text_ink(context, selected),
                settings ? (selected ? 235 : 205)
                         : (selected ? 190 : 155));

            lv_obj_set_width(sub, text_width);
            lv_obj_set_pos(sub, text_x, 20);
            crazypod_marquee_configure(sub, selected);
            crazypod_menu_list_bind_detail(row, sub);
        }
        marker_text = context->item_is_current(state, index)
            ? LV_SYMBOL_OK :
            light ? "" :
            selected ? LV_SYMBOL_PLAY : LV_SYMBOL_BULLET;
        marker = make_label(row_box, marker_text,
                            &lv_font_montserrat_8,
                            row_text_ink(context, selected),
                            selected ? 205 : 140);
        crazypod_ui_widget_align_row_label(
            marker, wide ? row_width - 16 : 128,
            CRAZYPOD_UI_ROW_LABEL_MARKER);
        crazypod_menu_list_bind_row(row, row_box, label, marker);
        /* Seed the applied state with exactly what was
         * just drawn, in the values the incremental
         * refresh passes (crazypod_menu_rows_refresh:
         * primary/secondary are its fixed highlight,
         * not the context's, and dark rows carry no
         * detail). Without this the first scroll step
         * after every full render re-applied all rows. */
        crazypod_menu_list_seed_row(
            row, true, title, wide ? detail : "",
            selected, light, selected ? 255 : 195,
            context->panel_color,
            light ? 0xE4E4E8 : 0x26262C,
            light ? 0xE4E4E8 : 0x26262C,
            context->gradient_highlight, icon_id,
            selected ? 255 : 170, marker_text,
            selected ? 205 : 140);
    }

    {
        /* Always create track+thumb (hidden when the
         * list fits) so an incremental refresh can show
         * or hide the scrollbar when the count crosses
         * the visible-row threshold. */
        int track_height = wide ? 168 : CRAZYPOD_MENU_SCROLL_HEIGHT;
        int thumb_height = track_height;
        int thumb_y = wide ? 64 : CRAZYPOD_MENU_SCROLL_Y;
        lv_obj_t *track;
        lv_obj_t *bar;

        if(count > visible)
            crazypod_ui_menu_scroll_thumb(
                count, state->selected, visible,
                wide ? 64 : CRAZYPOD_MENU_SCROLL_Y, track_height, 12,
                &thumb_y, &thumb_height);
        track = make_box(context->parent,
                       settings ? 313
                           : wide ? 312 : CRAZYPOD_MENU_SCROLL_X,
                       wide ? 64 : CRAZYPOD_MENU_SCROLL_Y,
                       settings ? 2 : wide ? 3 : 2,
                       track_height, 1,
                       context->text_color,
                       settings ? 16 : light ? 28 : 40);
        bar = make_box(context->parent,
                       settings ? 313
                           : wide ? 312 : CRAZYPOD_MENU_SCROLL_X,
                       thumb_y, settings ? 2 : wide ? 3 : 2,
                       thumb_height, 1,
                       context->text_color,
                       settings ? 95 : light ? 150 : 170);
        if(count <= visible) {
            lv_obj_add_flag(track, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
        }
        crazypod_menu_list_bind_scroll_track(track);
        crazypod_menu_list_bind_scroll_thumb(bar);
        /* Same seeding as the rows, in the refresh
         * path's values: a fitting list reports
         * height 0 there, not the track height. */
        crazypod_menu_list_seed_scroll(
            thumb_y, count > visible ? thumb_height : 0,
            count > visible);
    }

}



#endif
