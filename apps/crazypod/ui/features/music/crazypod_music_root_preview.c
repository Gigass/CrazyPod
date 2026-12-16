#include "config.h"

#include "../../../crazypod_l10n.h"

#ifdef IPOD_6G

#include <stdio.h>
#include <string.h>

#include "../../../crazypod_artwork.h"
#include "../../../crazypod_runtime_font.h"
#include "../../../crazypod_music.h"
#include "../../../crazypod_playlist.h"
#include "../../presentation/crazypod_preview_ambient.h"
#include "../../presentation/crazypod_preview_motion.h"
#include "../../presentation/crazypod_preview_primitives.h"
#include "../../presentation/crazypod_ui_widgets.h"
#include "crazypod_music_root_preview.h"

#define COLOR_WHITE 0xFFFFFF
#define COLOR_CYAN 0x26CFF5
#define CRAZYPOD_METADATA_FONT (&lv_font_source_han_sans_sc_14_cjk)
#define CRAZYPOD_MENU_NOW_ARTWORK_SIZE 68
#define CRAZYPOD_MENU_FLOW_ARTWORK_SIZE 58
#define CRAZYPOD_MENU_FLOW_ARTWORK_SLOT_BASE \
    (CRAZYPOD_COVERFLOW_ARTWORK_SLOTS - 3)
#define CRAZYPOD_MENU_ALBUM_ARTWORK_SIZE 67
#define CRAZYPOD_MENU_ARTWORK_PRIORITY 20

static bool defer_media;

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

static bool copy_current_track(struct crazypod_track *track)
{
    char path[MAX_PATH];
    int index = crazypod_queue_copy_path(
            crazypod_queue_index(), path, sizeof(path))
        ? crazypod_music_find_track(path) : -1;
    return crazypod_music_copy_track(index, track);
}

typedef struct crazypod_preview_ambient_spec ambient_spec;


/* A soft light band that glides across a sleeve and is clipped by it. */

/* Asymmetric ticks so a spinning disc or reel visibly turns. */

static lv_obj_t *make_procedural_record_sleeve(
    lv_obj_t *parent, const struct crazypod_track *track,
    int x, int y, int size, int seed,
    int artwork_slot, bool cache_only)
{
    const char *primary_key =
        track != NULL && track->album[0] != '\0'
            ? track->album : CP_TR("CrazyPod");
    const char *secondary_key =
        track != NULL && track->artist[0] != '\0'
            ? track->artist : CP_TR("Local Music");
    uint32_t primary = artwork_color(primary_key, seed);
    uint32_t secondary = artwork_color(secondary_key, seed + 11);
    lv_obj_t *sleeve = crazypod_ui_widget_box(
        parent, x, y, size, size, size > 40 ? 5 : 3,
        primary, LV_OPA_COVER);
    lv_obj_t *label;
    const lv_image_dsc_t *descriptor = NULL;

    (void)defer_media;
    (void)cache_only;
    if(track != NULL) {
        /* Never decode artwork synchronously while rendering
         * the music home: a cold cover used to block the UI
         * thread on HDD reads. Queue it and let the deferred
         * refresh swap the placeholder for the real sleeve. */
        descriptor = crazypod_artwork_load_priority(
            artwork_slot, track, size,
            CRAZYPOD_MENU_ARTWORK_PRIORITY);
        if(descriptor == NULL)
            *crazypod_preview_motion_media_deferred_flag() = true;
    }

    lv_obj_set_style_bg_grad_color(
        sleeve, lv_color_hex(secondary), 0);
    lv_obj_set_style_bg_grad_dir(
        sleeve, seed % 2 == 0
            ? LV_GRAD_DIR_HOR : LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_border_width(sleeve, 1, 0);
    lv_obj_set_style_border_color(
        sleeve, lv_color_hex(0xF3F5F6), 0);
    lv_obj_set_style_border_opa(sleeve, 62, 0);
    if(descriptor != NULL) {
        lv_obj_t *image = lv_image_create(sleeve);
        lv_image_set_src(image, descriptor);
        lv_obj_center(image);
        lv_obj_remove_flag(image, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_clip_corner(sleeve, true, 0);
        return sleeve;
    }
    crazypod_preview_add_bevel(
        sleeve, size, size, 0xFFFFFF, 0x111315);
    crazypod_ui_widget_box(
        sleeve, 3, 4, 2, size - 8, 1,
        0xFFFFFF, 36);
    label = crazypod_ui_widget_box(
        sleeve, size / 3, size / 3,
        size / 3, size / 3,
        LV_RADIUS_CIRCLE, 0xF2E7CA, 210);
    crazypod_ui_widget_box(
        label, size / 9, size / 9,
        size / 9, size / 9,
        LV_RADIUS_CIRCLE, 0x25282A, 235);
    crazypod_ui_widget_box(sleeve, size / 7, size - size / 5,
             size * 3 / 7, 2, 1,
             0xFFFFFF, 105);
    crazypod_ui_widget_box(sleeve, size - size / 4, size - size / 5,
             size / 10, 2, 1, 0xFFFFFF, 62);
    lv_obj_set_style_clip_corner(sleeve, true, 0);
    return sleeve;
}
static void add_flat_text(
    lv_obj_t *parent, const char *text, int x, int y, int width,
    const lv_font_t *font, uint32_t color, lv_opa_t opa)
{
    lv_obj_t *label = lv_label_create(parent);

    lv_obj_set_pos(label, x, y);
    /* Long titles/artists must ellipsize inside the card
     * instead of spilling past its right edge. */
    lv_obj_set_width(label, width);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_set_style_text_opa(label, opa, 0);
    lv_label_set_text(label, crazypod_l10n_text(text));
}

void crazypod_music_root_preview_render(
    lv_obj_t *parent, int selected, bool defer_media_value)
{
    static const char *const labels[] = {
        CP_TR("Now Playing"), CP_TR("Album Flow"),
        CP_TR("All Music"), CP_TR("Playlists"),
        CP_TR("Artists"), CP_TR("Albums"),
        CP_TR("Songs"), CP_TR("Search")
    };
    struct crazypod_track track;
    struct crazypod_album album;
    struct crazypod_playlist playlist;
    char title[96];
    char subtitle[96];
    char footer[96];
    bool have_track = false;
    lv_obj_t *card;

    if(selected < 0 || selected > 7)
        selected = 0;
    defer_media = defer_media_value;

    /* The card used to ignore the selection and always show
     * Now Playing, so scrolling the music home gave no
     * feedback about the highlighted entry. Show the entry
     * the user is actually on, with its real count. */
    switch(selected) {
    case 1:
    case 5:
        have_track = crazypod_music_album_count() > 0 &&
            crazypod_music_copy_album_track(0, 0, &track);
        if(crazypod_music_album_count() > 0 &&
           crazypod_music_copy_album(0, &album)) {
            snprintf(title, sizeof(title), "%s", album.title);
            snprintf(subtitle, sizeof(subtitle), "%s",
                     album.artist[0] != '\0' ? album.artist
                                              : CP_TR("Local Music"));
        }
        else {
            snprintf(title, sizeof(title), "%s", labels[selected]);
            snprintf(subtitle, sizeof(subtitle), "%s",
                     CP_TR("Local Music"));
        }
        snprintf(footer, sizeof(footer), "%d %s",
                 crazypod_music_album_count(),
                 crazypod_l10n_text(CP_TR("Albums")));
        break;
    case 3:
        have_track = crazypod_music_playlist_count() > 0 &&
            crazypod_music_copy_playlist_track(0, 0, &track);
        if(crazypod_music_playlist_count() > 0 &&
           crazypod_music_copy_playlist(0, &playlist)) {
            snprintf(title, sizeof(title), "%s", playlist.name);
            snprintf(subtitle, sizeof(subtitle), "%u %s",
                     (unsigned)playlist.track_count,
                     crazypod_l10n_text(CP_TR("Songs")));
        }
        else {
            snprintf(title, sizeof(title), "%s", labels[selected]);
            snprintf(subtitle, sizeof(subtitle), "%s",
                     CP_TR("Local Music"));
        }
        snprintf(footer, sizeof(footer), "%d %s",
                 crazypod_music_playlist_count(),
                 crazypod_l10n_text(CP_TR("Playlists")));
        break;
    case 4:
        have_track = crazypod_music_artist_count() > 0 &&
            crazypod_music_copy_artist_track(0, 0, &track);
        if(have_track) {
            snprintf(title, sizeof(title), "%s",
                     track.artist[0] != '\0' ? track.artist
                                              : labels[selected]);
            snprintf(subtitle, sizeof(subtitle), "%s",
                     track.album[0] != '\0' ? track.album
                                             : CP_TR("Local Music"));
        }
        else {
            snprintf(title, sizeof(title), "%s", labels[selected]);
            snprintf(subtitle, sizeof(subtitle), "%s",
                     CP_TR("Local Music"));
        }
        snprintf(footer, sizeof(footer), "%d %s",
                 crazypod_music_artist_count(),
                 crazypod_l10n_text(CP_TR("Artists")));
        break;
    case 2:
    case 6:
        have_track = crazypod_music_track_count() > 0 &&
            crazypod_music_copy_track(0, &track);
        if(have_track) {
            snprintf(title, sizeof(title), "%s", track.title);
            snprintf(subtitle, sizeof(subtitle), "%s",
                     track.artist[0] != '\0' ? track.artist
                                              : CP_TR("Local Music"));
        }
        else {
            snprintf(title, sizeof(title), "%s", labels[selected]);
            snprintf(subtitle, sizeof(subtitle), "%s",
                     CP_TR("Local Music"));
        }
        snprintf(footer, sizeof(footer), "%d %s",
                 crazypod_music_track_count(),
                 crazypod_l10n_text(CP_TR("Songs")));
        break;
    case 7:
        have_track = copy_current_track(&track);
        snprintf(title, sizeof(title), "%s", labels[selected]);
        snprintf(subtitle, sizeof(subtitle), "%d %s",
                 crazypod_music_track_count(),
                 crazypod_l10n_text(CP_TR("Songs")));
        snprintf(footer, sizeof(footer), "%s",
                 CP_TR("Local Music"));
        break;
    default:
        have_track = copy_current_track(&track);
        if(have_track) {
            snprintf(title, sizeof(title), "%s", track.title);
            snprintf(subtitle, sizeof(subtitle), "%s",
                     track.artist[0] != '\0' ? track.artist
                                              : CP_TR("Local Music"));
            snprintf(footer, sizeof(footer), "%s",
                     track.album[0] != '\0' ? track.album
                                             : labels[selected]);
        }
        else {
            snprintf(title, sizeof(title), "%s", labels[selected]);
            snprintf(subtitle, sizeof(subtitle), "%s",
                     CP_TR("Local Music"));
            snprintf(footer, sizeof(footer), "%d %s",
                     crazypod_music_track_count(),
                     crazypod_l10n_text(CP_TR("Songs")));
        }
        break;
    }

    card = crazypod_ui_widget_box(
        parent, 170, 42, 140, 192, 14, 0x16161C, 210);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(
        card, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_opa(card, 18, 0);

    (void)make_procedural_record_sleeve(
        card, have_track ? &track : NULL, 14, 14, 112, 0,
        CRAZYPOD_PREVIEW_ARTWORK_SLOT, false);

    add_flat_text(
        card, title, 14, 138, 112,
        crazypod_runtime_font_at_size_weight(16, 700),
        COLOR_WHITE, LV_OPA_COVER);
    add_flat_text(
        card, subtitle, 14, 160, 112,
        crazypod_runtime_font_at_size_weight(10, 400),
        0xC6C6CE, LV_OPA_COVER);

    (void)crazypod_ui_widget_box(
        card, 14, 176, 112, 1, 0, 0xFFFFFF, 24);

    crazypod_ui_widget_box(card, 14, 184, 2, 7, 1, 0xFA233B,
                           LV_OPA_COVER);
    crazypod_ui_widget_box(card, 18, 187, 2, 4, 1, 0xFA233B,
                           LV_OPA_COVER);
    add_flat_text(
        card, footer, 26, 180, 100,
        crazypod_runtime_font_at_size_weight(10, 400),
        0xFFFFFF, 220);
}

#endif
