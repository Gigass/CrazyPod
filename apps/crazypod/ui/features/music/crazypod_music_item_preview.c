#include "config.h"

#include "../../../crazypod_l10n.h"

#ifdef IPOD_6G

#include <stdio.h>

#include "lvgl.h"

#include "../../../crazypod_artwork.h"
#include "../../../crazypod_music.h"
#include "../../../crazypod_playlist.h"
#include "../../presentation/crazypod_ui_widgets.h"
#include "../../presentation/crazypod_preview_primitives.h"
#include "crazypod_music_item_preview.h"

#define COLOR_CYAN 0x55D6E7
#define COLOR_WHITE 0xFFFFFF

enum crazypod_preview_icon {
    CRAZYPOD_PREVIEW_ICON_ARTIST,
    CRAZYPOD_PREVIEW_ICON_PLAYLISTS
};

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

static uint32_t text_hash(const char *text)
{
    uint32_t hash = 2166136261u;

    if(text == NULL)
        return hash;
    while(*text != '\0') {
        hash ^= (unsigned char)*text++;
        hash *= 16777619u;
    }
    return hash;
}

static uint32_t artwork_color(const char *text, int variant)
{
    static const uint32_t palette[] = {
        0x8A2BE2, 0x1D78F2, 0xE5446D, 0xE4812C,
        0x13A48C, 0x5A55D6, 0xB0388E, 0x276A82
    };

    return palette[(text_hash(text) + (uint32_t)variant * 3u) %
                   (sizeof(palette) / sizeof(palette[0]))];
}

static lv_obj_t *make_preview_icon_part(
    lv_obj_t *parent, int x, int y, int width, int height,
    int radius, lv_opa_t opacity)
{
    return make_box(
        parent, x, y, width, height, radius,
        crazypod_ui_widget_light_mode() ? 0x0B6B82 : COLOR_CYAN,
        opacity);
}

static lv_obj_t *make_music_preview_icon(
    lv_obj_t *parent, enum crazypod_preview_icon icon, int x, int y)
{
    bool light = crazypod_ui_widget_light_mode();
    lv_obj_t *stage = make_box(
        parent, x, y, 96, 96, 24,
        light ? 0xF2F2F5 : 0x102A38,
        light ? LV_OPA_COVER : 188);

    lv_obj_set_style_bg_grad_color(
        stage,
        lv_color_hex(light ? 0xE4E4E8 : 0x07131B), 0);
    lv_obj_set_style_bg_grad_dir(stage, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_border_width(stage, 1, 0);
    lv_obj_set_style_border_color(
        stage,
        lv_color_hex(light ? 0xD9D9DE : COLOR_CYAN), 0);
    lv_obj_set_style_border_opa(
        stage, light ? LV_OPA_COVER : 58, 0);
    if(icon == CRAZYPOD_PREVIEW_ICON_ARTIST) {
        make_preview_icon_part(
            stage, 29, 13, 30, 30, LV_RADIUS_CIRCLE, 245);
        make_preview_icon_part(
            stage, 17, 48, 54, 27, LV_RADIUS_CIRCLE, 225);
        make_box(stage, 27, 62, 34, 14, 7,
                 light ? 0xF2F2F5 : 0x102A38,
                 light ? LV_OPA_COVER : 188);
    }
    else {
        int row;

        for(row = 0; row < 3; ++row) {
            make_preview_icon_part(
                stage, 17, 20 + row * 20, 10, 10,
                LV_RADIUS_CIRCLE, 235);
            make_preview_icon_part(
                stage, 34, 22 + row * 20, 38, 6, 3, 220);
        }
    }
    return stage;
}

static void create_artwork(
    lv_obj_t *parent, const struct crazypod_track *track,
    int x, int y, int size, int slot)
{
    const lv_image_dsc_t *descriptor =
        track != NULL
            ? crazypod_artwork_load(slot, track, size) : NULL;
    bool light_placeholder =
        descriptor == NULL && crazypod_ui_widget_light_mode();
    lv_obj_t *card = make_box(
        parent, x, y, size, size, 7,
        light_placeholder ? 0xE8E8ED
            : artwork_color(track != NULL ? track->album : "", 0),
        LV_OPA_COVER);

    lv_obj_set_style_bg_grad_color(
        card,
        lv_color_hex(light_placeholder ? 0xD8D8E0
            : artwork_color(
                track != NULL ? track->artist : "", 1)), 0);
    lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_shadow_width(card, 5, 0);
    lv_obj_set_style_shadow_offset_y(card, 2, 0);
    lv_obj_set_style_shadow_color(card, lv_color_hex(0x000000), 0);
    lv_obj_set_style_shadow_opa(
        card, crazypod_ui_widget_light_mode() ? 28 : 55, 0);
    lv_obj_set_style_clip_corner(card, true, 0);
    if(descriptor != NULL) {
        lv_obj_t *image = lv_image_create(card);

        lv_image_set_src(image, descriptor);
        lv_obj_center(image);
    }
    else {
        lv_obj_t *symbol = make_label(
            card, LV_SYMBOL_AUDIO, &lv_font_montserrat_16,
            light_placeholder ? 0x5F5F68 : COLOR_WHITE,
            light_placeholder ? LV_OPA_COVER : 210);

        lv_obj_center(symbol);
    }
}

static void format_time_ms(
    unsigned long milliseconds, char *buffer, size_t size)
{
    unsigned long seconds = milliseconds / 1000;

    snprintf(buffer, size, "%u:%02u",
             (unsigned)((seconds / 60) % 10000),
             (unsigned)(seconds % 60));
}

void crazypod_music_item_preview_render(
    lv_obj_t *parent, const struct route_state *state,
    const struct crazypod_track *track,
    const lv_font_t *metadata_font)
{
    const char *title = "";
    const char *detail = "";
    struct crazypod_track album_track;
    struct crazypod_album album;
    struct crazypod_playlist playlist;
    char artist[72];
    char text[192];

    if(state->route == MUSIC_ROUTE_ARTISTS) {
        bool have_artist = crazypod_music_copy_artist(
            state->selected, artist, sizeof(artist));
        int count = crazypod_music_artist_track_count(state->selected);

        make_music_preview_icon(
            parent, CRAZYPOD_PREVIEW_ICON_ARTIST,
            crazypod_preview_centered_x(96),
            crazypod_preview_visual_y(96));
        title = have_artist ? artist : "";
        snprintf(text, sizeof(text), CP_FMT("%d songs"), count);
        detail = text;
    }
    else if(state->route == MUSIC_ROUTE_ALBUMS) {
        bool have_album = crazypod_music_copy_album(
            state->selected, &album);
        bool have_track = crazypod_music_copy_album_track(
            state->selected, 0, &album_track);

        create_artwork(
            parent, have_track ? &album_track : NULL,
            crazypod_preview_centered_x(72),
            crazypod_preview_visual_y(72), 72,
                       CRAZYPOD_PREVIEW_ARTWORK_SLOT);
        title = have_album ? album.title : "";
        detail = have_album ? album.artist : "";
    }
    else if(state->route == MUSIC_ROUTE_PLAYLISTS) {
        bool have_playlist = crazypod_music_copy_playlist(
            state->selected, &playlist);

        make_music_preview_icon(
            parent, CRAZYPOD_PREVIEW_ICON_PLAYLISTS,
            crazypod_preview_centered_x(96),
            crazypod_preview_visual_y(96));
        title = have_playlist ? playlist.name : "";
        snprintf(text, sizeof(text), CP_FMT("%d songs"),
                 have_playlist ? playlist.track_count : 0);
        detail = text;
    }
    else {
        char duration[16];

        create_artwork(
            parent, track, crazypod_preview_centered_x(72),
            crazypod_preview_visual_y(72), 72,
                       CRAZYPOD_PREVIEW_ARTWORK_SLOT);
        title = track != NULL ? track->title : CP_TR("No Track");
        if(track != NULL) {
            format_time_ms(track->duration_ms, duration, sizeof(duration));
            snprintf(
                text, sizeof(text),
                "%s  " LV_SYMBOL_BULLET "  %s  "
                LV_SYMBOL_BULLET "  %s",
                track->artist, track->album, duration);
            detail = text;
        }
    }

    crazypod_preview_make_caption(
        parent, title, metadata_font,
        detail, &lv_font_montserrat_10);
}



#endif
