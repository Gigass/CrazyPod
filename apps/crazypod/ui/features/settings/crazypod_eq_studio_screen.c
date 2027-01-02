#include "config.h"

#include "../../../crazypod_l10n.h"

#ifdef IPOD_6G

#include <stdio.h>
#include <string.h>

#include "../../presentation/crazypod_ui_widgets.h"
#include "crazypod_eq_studio_screen.h"

#define WHITE 0xFFFFFF
#define MUTED 0x8E8E93
#define GREEN 0x30D158
#define ROSE 0xFF375F
#define CYAN 0x26CFF5
#define AMBER 0xFFB340
#define GAIN_MAX 240
#define INK 0x141418

/* The active chip sits on the user-chosen primary color,
 * which can be white, amber or cyan; white text on those
 * is unreadable, so light primaries get dark text. */
static uint32_t chip_text_color(uint32_t primary_color)
{
    unsigned luminance =
        ((primary_color >> 16) & 0xFF) * 299 +
        ((primary_color >> 8) & 0xFF) * 587 +
        (primary_color & 0xFF) * 114;

    return luminance > 140000 ? INK : WHITE;
}

static int bar_y(int gain)
{
    if(gain < -GAIN_MAX)
        gain = -GAIN_MAX;
    if(gain > GAIN_MAX)
        gain = GAIN_MAX;
    return 124 - gain * 38 / GAIN_MAX;
}

/* Persistent EQ surface. Every wheel step used to delete
 * and recreate about sixty objects and invalidate the
 * whole screen; adjusting one band's gain actually
 * changes one bar, its dot and two labels. The view is
 * built once and each render applies only the properties
 * whose model inputs moved, so LVGL repaints those small
 * areas. The route renderer only takes this path while
 * the surface is still attached; any full render resets
 * it. */
static struct {
    lv_obj_t *root;
    lv_obj_t *parent;
    lv_obj_t *enabled_label;
    lv_obj_t *editing_label;
    lv_obj_t *value_label;
    lv_obj_t *precut_label;
    lv_obj_t *bars[EQ_NUM_BANDS];
    lv_obj_t *dots[EQ_NUM_BANDS];
    lv_obj_t *band_labels[EQ_NUM_BANDS];
    lv_obj_t *band_name_label;
    lv_obj_t *role_label;
    lv_obj_t *mode_label;
    lv_obj_t *hint_label;
    lv_obj_t *play_label;
    lv_obj_t *chip_boxes[4];
    lv_obj_t *chip_labels[4];
    const lv_font_t *metadata_font;
    struct crazypod_eq_studio_model applied;
    uint32_t applied_primary;
    bool applied_valid;
} eq_view;

void crazypod_eq_studio_screen_reset(void)
{
    memset(&eq_view, 0, sizeof(eq_view));
}

bool crazypod_eq_studio_screen_attached(lv_obj_t *parent)
{
    return eq_view.root != NULL &&
        eq_view.parent == parent &&
        lv_obj_get_parent(eq_view.root) == parent;
}

static void set_text(lv_obj_t *label, const char *text)
{
    /* Compare resolved text: the label holds the
     * translation, not the CP_TR marker form. */
    if(strcmp(lv_label_get_text(label),
              crazypod_l10n_text(text)) != 0)
        CP_LV_LABEL_SET_TEXT(label, text);
}

static void set_text_color(lv_obj_t *label, uint32_t color)
{
    if(!lv_color_eq(
           lv_obj_get_style_text_color(label, LV_PART_MAIN),
           lv_color_hex(color)))
        lv_obj_set_style_text_color(
            label, lv_color_hex(color), 0);
}

static void set_text_opa(lv_obj_t *label, lv_opa_t opa)
{
    if(lv_obj_get_style_text_opa(label, LV_PART_MAIN) != opa)
        lv_obj_set_style_text_opa(label, opa, 0);
}

static void set_bg(lv_obj_t *box, uint32_t color, lv_opa_t opa)
{
    if(!lv_color_eq(
           lv_obj_get_style_bg_color(box, LV_PART_MAIN),
           lv_color_hex(color)))
        lv_obj_set_style_bg_color(box, lv_color_hex(color), 0);
    if(lv_obj_get_style_bg_opa(box, LV_PART_MAIN) != opa)
        lv_obj_set_style_bg_opa(box, opa, 0);
}

static const char *const fixed_labels[EQ_NUM_BANDS] = {
    "32", "64", "125", "250", "500",
    CP_TR("1k"), CP_TR("2k"), CP_TR("4k"), CP_TR("8k"),
    CP_TR("16k")
};

static void eq_build(
    lv_obj_t *parent, const lv_font_t *metadata_font)
{
    lv_obj_t *label;
    int index;

    memset(&eq_view, 0, sizeof(eq_view));
    eq_view.parent = parent;
    eq_view.metadata_font = metadata_font;
    eq_view.root = crazypod_ui_widget_box(
        parent, 0, 0, LCD_WIDTH, LCD_HEIGHT, 0,
        0x050508, LV_OPA_COVER);
    crazypod_ui_widget_box(
        eq_view.root, 0, 29, LCD_WIDTH, 35, 0, 0x101017, 235);
    label = crazypod_ui_widget_label(
        eq_view.root, CP_TR("EQ Studio"), metadata_font,
        WHITE, 245);
    lv_obj_set_pos(label, 14, 39);
    lv_obj_set_width(label, 120);
    eq_view.enabled_label = crazypod_ui_widget_label(
        eq_view.root, "", &lv_font_montserrat_10, GREEN, 240);
    lv_obj_set_width(eq_view.enabled_label, 60);
    lv_obj_set_style_text_align(
        eq_view.enabled_label, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(eq_view.enabled_label, 190, 41);
    eq_view.editing_label = crazypod_ui_widget_label(
        eq_view.root, "", &lv_font_montserrat_8, WHITE, 190);
    lv_obj_set_width(eq_view.editing_label, 54);
    lv_obj_set_style_text_align(
        eq_view.editing_label, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(eq_view.editing_label, 252, 42);

    eq_view.value_label = crazypod_ui_widget_label(
        eq_view.root, "", &lv_font_montserrat_10, WHITE, 220);
    lv_obj_set_pos(eq_view.value_label, 14, 66);
    lv_obj_set_width(eq_view.value_label, 198);
    lv_label_set_long_mode(
        eq_view.value_label, LV_LABEL_LONG_MODE_DOTS);
    eq_view.precut_label = crazypod_ui_widget_label(
        eq_view.root, "", &lv_font_montserrat_8, WHITE, 190);
    lv_obj_set_width(eq_view.precut_label, 90);
    lv_obj_set_style_text_align(
        eq_view.precut_label, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(eq_view.precut_label, 216, 68);

    crazypod_ui_widget_box(
        eq_view.root, 14, 124, 292, 1, 0, WHITE, 70);
    crazypod_ui_widget_box(
        eq_view.root, 14, 84, 292, 1, 0, WHITE, 18);
    crazypod_ui_widget_box(
        eq_view.root, 14, 163, 292, 1, 0, WHITE, 18);
    label = crazypod_ui_widget_label(
        eq_view.root, CP_TR("0 dB"), &lv_font_montserrat_8,
        WHITE, 165);
    lv_obj_set_pos(label, 16, 106);

    for(index = 0; index < EQ_NUM_BANDS; ++index) {
        int x = 29 + index * 27;

        eq_view.bars[index] = crazypod_ui_widget_box(
            eq_view.root, x - 5, 122, 10, 2, 4, GREEN, 235);
        eq_view.dots[index] = crazypod_ui_widget_box(
            eq_view.root, x - 2, 122, 4, 4,
            LV_RADIUS_CIRCLE, GREEN, 235);
        eq_view.band_labels[index] = crazypod_ui_widget_label(
            eq_view.root, fixed_labels[index],
            &lv_font_montserrat_8, MUTED, 205);
        /* Step is 27 px; a 28 px label overlapped its
         * neighbours. Keep 1 px clearance and ellipsize. */
        lv_obj_set_width(eq_view.band_labels[index], 26);
        lv_obj_set_style_text_align(
            eq_view.band_labels[index],
            LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(
            eq_view.band_labels[index],
            LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(eq_view.band_labels[index], x - 13, 159);
    }

    crazypod_ui_widget_box(
        eq_view.root, 0, 174, LCD_WIDTH, 44, 0, 0x111119, 235);
    eq_view.band_name_label = crazypod_ui_widget_label(
        eq_view.root, "", &lv_font_montserrat_16, WHITE, 245);
    lv_obj_set_pos(eq_view.band_name_label, 14, 175);
    lv_obj_set_width(eq_view.band_name_label, 44);
    eq_view.role_label = crazypod_ui_widget_label(
        eq_view.root, "", &lv_font_montserrat_8, WHITE, 190);
    lv_obj_set_pos(eq_view.role_label, 62, 177);
    lv_obj_set_width(eq_view.role_label, 75);
    eq_view.mode_label = crazypod_ui_widget_label(
        eq_view.root, "", &lv_font_montserrat_10, CYAN, 225);
    lv_obj_set_pos(eq_view.mode_label, 142, 176);
    lv_obj_set_width(eq_view.mode_label, 60);
    lv_obj_set_style_text_align(
        eq_view.mode_label, LV_TEXT_ALIGN_CENTER, 0);
    eq_view.hint_label = crazypod_ui_widget_label(
        eq_view.root, "", &lv_font_montserrat_8, WHITE, 190);
    lv_obj_set_pos(eq_view.hint_label, 205, 177);
    lv_obj_set_width(eq_view.hint_label, 98);
    lv_obj_set_style_text_align(
        eq_view.hint_label, LV_TEXT_ALIGN_RIGHT, 0);

    {
        static const char *const chip_titles[4] = {
            CP_TR("Gain"), CP_TR("Freq"),
            CP_TR("Q"), CP_TR("Precut")
        };
        int chip_index;

        for(chip_index = 0; chip_index < 4; ++chip_index) {
            /* Radius 10 on a 21 px chip: a full pill. */
            eq_view.chip_boxes[chip_index] =
                crazypod_ui_widget_box(
                    eq_view.root, 14 + chip_index * 66, 196,
                    58, 21, 10, WHITE, 20);
            eq_view.chip_labels[chip_index] =
                crazypod_ui_widget_label(
                    eq_view.chip_boxes[chip_index],
                    chip_titles[chip_index],
                    &lv_font_montserrat_8, WHITE, 195);
            lv_obj_set_width(
                eq_view.chip_labels[chip_index], 58);
            lv_obj_set_style_text_align(
                eq_view.chip_labels[chip_index],
                LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(
                eq_view.chip_labels[chip_index], 0, 3);
        }
    }

    crazypod_ui_widget_box(
        eq_view.root, 0, 218, LCD_WIDTH, 22, 0, 0x050508, 245);
    label = crazypod_ui_widget_label(
        eq_view.root, CP_TR("Menu Done"),
        &lv_font_montserrat_8, WHITE, 190);
    lv_obj_set_pos(label, 14, 225);
    label = crazypod_ui_widget_label(
        eq_view.root, CP_TR("Select Edit"),
        &lv_font_montserrat_8, WHITE, 230);
    lv_obj_set_pos(label, 113, 225);
    eq_view.play_label = crazypod_ui_widget_label(
        eq_view.root, "", &lv_font_montserrat_8, WHITE, 190);
    lv_obj_set_width(eq_view.play_label, 82);
    lv_obj_set_style_text_align(
        eq_view.play_label, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(eq_view.play_label, 224, 225);
}

static void eq_apply_bar(
    int index, const struct crazypod_eq_studio_model *model,
    uint32_t primary_color, bool force)
{
    const struct crazypod_eq_studio_model *previous =
        &eq_view.applied;
    int gain = model->bands[index].gain;
    int previous_gain = previous->bands[index].gain;
    bool selected = index == model->band;
    bool was_selected = index == previous->band;
    int absolute;

    if(gain < -GAIN_MAX)
        gain = -GAIN_MAX;
    if(gain > GAIN_MAX)
        gain = GAIN_MAX;
    if(previous_gain < -GAIN_MAX)
        previous_gain = -GAIN_MAX;
    if(previous_gain > GAIN_MAX)
        previous_gain = GAIN_MAX;
    absolute = gain < 0 ? -gain : gain;
    int height = absolute * 38 / GAIN_MAX;
    int x = 29 + index * 27;
    int y = gain >= 0 ? 124 - height : 125;
    int width = selected ? 16 : 10;
    uint32_t color = gain >= 0 ? GREEN : ROSE;
    lv_opa_t opacity = model->enabled ? 235 : 115;
    lv_obj_t *bar = eq_view.bars[index];
    lv_obj_t *dot = eq_view.dots[index];

    if(height < 2)
        height = 2;
    if(selected)
        color = primary_color;
    if(force || gain != previous_gain ||
       selected != was_selected) {
        lv_obj_set_pos(bar, x - width / 2, y);
        lv_obj_set_size(bar, width, height);
        lv_obj_set_pos(dot, x - 2, bar_y(gain) - 2);
    }
    set_bg(bar, color, opacity);
    set_bg(dot, color, opacity);
    if(force || selected != was_selected) {
        /* A charcoal primary would vanish on the black
         * background; the white outline keeps the
         * selected bar visible for any color. */
        lv_obj_set_style_border_width(bar, selected ? 1 : 0, 0);
        if(selected) {
            lv_obj_set_style_border_color(
                bar, lv_color_hex(WHITE), 0);
            lv_obj_set_style_border_opa(bar, 205, 0);
        }
    }
    set_text_color(
        eq_view.band_labels[index], selected ? WHITE : MUTED);
    set_text_opa(
        eq_view.band_labels[index], selected ? 245 : 205);
}

void crazypod_eq_studio_screen_render(
    lv_obj_t *parent,
    const struct crazypod_eq_studio_model *model,
    const lv_font_t *metadata_font,
    uint32_t primary_color)
{
    const struct eq_band_setting *current =
        &model->bands[model->band];
    char text[96];
    char gain_text[24];
    char frequency_text[24];
    char q_text[24];
    char precut_text[24];
    int max_gain = 0;
    int index;
    bool clipping_risk;
    bool force;

    if(eq_view.root != NULL &&
       (eq_view.parent != parent ||
        eq_view.metadata_font != metadata_font)) {
        if(lv_obj_get_parent(eq_view.root) == parent)
            lv_obj_delete(eq_view.root);
        crazypod_eq_studio_screen_reset();
    }
    force = eq_view.root == NULL;
    if(force)
        eq_build(parent, metadata_font);
    if(eq_view.applied_valid &&
       eq_view.applied_primary == primary_color &&
       memcmp(&eq_view.applied, model,
              sizeof(eq_view.applied)) == 0)
        return;

    set_text(eq_view.enabled_label,
             model->enabled ? CP_TR("On") : CP_TR("Bypass"));
    set_text_color(eq_view.enabled_label,
                   model->enabled ? GREEN : MUTED);
    set_text(eq_view.editing_label,
             model->editing ? CP_TR("EDIT") : CP_TR("BROWSE"));

    crazypod_eq_studio_format_db(
        gain_text, sizeof(gain_text), current->gain);
    crazypod_eq_studio_format_frequency(
        frequency_text, sizeof(frequency_text), current->cutoff);
    crazypod_eq_studio_format_q(
        q_text, sizeof(q_text), current->q);
    crazypod_eq_studio_format_precut(
        precut_text, sizeof(precut_text), model->precut);
    snprintf(text, sizeof(text), "%s  %s  %s",
             frequency_text, gain_text, q_text);
    set_text(eq_view.value_label, text);

    for(index = 0; index < EQ_NUM_BANDS; ++index) {
        if(model->bands[index].gain > max_gain)
            max_gain = model->bands[index].gain;
    }
    clipping_risk = max_gain > 0 && max_gain > model->precut;
    snprintf(text, sizeof(text), CP_FMT("Precut %s"), precut_text);
    set_text(eq_view.precut_label, text);
    set_text_color(eq_view.precut_label,
                   clipping_risk ? AMBER : WHITE);
    set_text_opa(eq_view.precut_label,
                 clipping_risk ? 245 : 190);

    for(index = 0; index < EQ_NUM_BANDS; ++index)
        eq_apply_bar(index, model, primary_color, force);

    set_text(eq_view.band_name_label,
             fixed_labels[model->band]);
    set_text(eq_view.role_label,
             crazypod_eq_studio_band_role(model->band));
    set_text(eq_view.mode_label,
             crazypod_eq_studio_mode_title(model->mode));
    set_text(eq_view.hint_label,
             model->editing ? CP_TR("Wheel adjusts")
                            : CP_TR("Wheel selects"));
    for(index = 0; index < 4; ++index) {
        bool active = (int)model->mode == index;

        set_bg(eq_view.chip_boxes[index],
               active ? primary_color : WHITE,
               active ? 210 : 20);
        set_text_color(
            eq_view.chip_labels[index],
            active ? chip_text_color(primary_color) : WHITE);
        set_text_opa(
            eq_view.chip_labels[index], active ? 255 : 195);
    }
    set_text(eq_view.play_label,
             model->editing ? CP_TR("Play Mode")
                            : CP_TR("Play A/B"));

    eq_view.applied = *model;
    eq_view.applied_primary = primary_color;
    eq_view.applied_valid = true;
}

#endif
