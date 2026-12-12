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

    if(track != NULL) {
        if(defer_media) {
            descriptor = crazypod_artwork_load_priority(
                artwork_slot, track, size,
                CRAZYPOD_MENU_ARTWORK_PRIORITY);
            if(descriptor == NULL)
                *crazypod_preview_motion_media_deferred_flag() = true;
        }
        else {
            descriptor = cache_only
                ? crazypod_artwork_load_cached_priority(
                      artwork_slot, track, size, 180)
                : crazypod_artwork_load(
                      artwork_slot, track, size);
        }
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
    if(descriptor != NULL) {
        lv_obj_t *image = lv_image_create(sleeve);
        lv_image_set_src(image, descriptor);
        lv_obj_center(image);
        lv_obj_remove_flag(image, LV_OBJ_FLAG_CLICKABLE);
    }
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
    struct crazypod_track current;
    bool have_current;
    lv_obj_t *card;
    lv_obj_t *bar;

    (void)selected;
    defer_media = defer_media_value;
    have_current = copy_current_track(&current);

    {
        bool light = crazypod_ui_widget_light_mode();

        card = crazypod_ui_widget_box(
            parent, 170, 42, 140, 192, 14,
            light ? COLOR_WHITE : 0x101014, LV_OPA_COVER);
        lv_obj_set_style_border_width(card, 1, 0);
        lv_obj_set_style_border_color(
            card,
            lv_color_hex(light ? 0xD9D9DE : 0x2C2C34), 0);
        lv_obj_set_style_border_opa(card, LV_OPA_COVER, 0);
    }

    (void)make_procedural_record_sleeve(
        card, have_current ? &current : NULL, 14, 14, 112, 0,
        CRAZYPOD_PREVIEW_ARTWORK_SLOT, false);

    add_flat_text(
        card, have_current ? current.title : CP_TR("Now Playing"),
        14, 138, 112, crazypod_runtime_font_at_size_weight(16, 700),
        crazypod_ui_widget_light_mode() ? 0x141418 : 0xF2F2F5,
        LV_OPA_COVER);
    add_flat_text(
        card,
        have_current && current.artist[0] != '\0'
            ? current.artist : CP_TR("Local Music"),
        14, 160, 112, crazypod_runtime_font_at_size_weight(10, 400),
        crazypod_ui_widget_light_mode() ? 0x5F5F68 : 0xC6C6CE,
        LV_OPA_COVER);

    bar = crazypod_ui_widget_box(
        card, 14, 176, 112, 1, 0,
        crazypod_ui_widget_light_mode() ? 0xD9D9DE : 0x2C2C34,
        LV_OPA_COVER);
    (void)bar;

    crazypod_ui_widget_box(card, 14, 184, 2, 7, 1, 0xFA233B,
                           LV_OPA_COVER);
    crazypod_ui_widget_box(card, 18, 187, 2, 4, 1, 0xFA233B,
                           LV_OPA_COVER);
    add_flat_text(
        card, CP_TR("Now Playing"), 26, 180, 100,
        crazypod_runtime_font_at_size_weight(10, 400),
        crazypod_ui_widget_light_mode() ? 0x141418 : 0xF2F2F5,
        220);
}

#endif
