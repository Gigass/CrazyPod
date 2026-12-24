#include "config.h"

#include "../../crazypod_l10n.h"

#ifdef IPOD_6G

#include <stdbool.h>
#include <stdio.h>

#include "audio.h"
#include "powermgmt.h"
#include "timefuncs.h"

#include "../../crazypod_screen_recording.h"
#include "../presentation/crazypod_ui_widgets.h"
#include "crazypod_status_bar.h"

#define STATUS_WHITE 0xFFFFFF
#define STATUS_DARK 0x08080D
#define STATUS_RECORDING 0xFF3B30
/* Low battery turns the fill red (the iOS convention) while
 * unplugged.  Plugged in -- including charge-complete, which the
 * old charging flag excluded -- clears it. */
#define STATUS_LOW_BATTERY 0xFF3B30
#define STATUS_LOW_BATTERY_LEVEL 20

/* Battery glyph is 36px wide at BATTERY_X; the fill spans the 33px
 * inside it. The glyph grew from 27x12 so the percentage can use
 * montserrat_12: at montserrat_10 the 7px digits were the least
 * legible text on the status bar. */
#define BATTERY_X 250
#define BATTERY_FILL_MIN 4
#define BATTERY_FILL_MAX 33
/* Battery number: montserrat_12 digits are about 9px tall inside
 * their line. crazypod_ui_widget_label() would swap a plain-text
 * montserrat font for the taller runtime font, which no longer fits
 * the 12px fill, so the font is pinned after creation. The line is
 * shifted up so the digits sit centered inside the fill. */
#define BATTERY_DIGIT_FONT (&lv_font_montserrat_12)
#define BATTERY_DIGIT_Y (-2)

/* The charging bolt sits left of the glyph so it never overlaps the number */
#define BATTERY_CHARGE_X (BATTERY_X - 9)

struct status_bar {
    lv_obj_t *time;
    lv_obj_t *battery;
    lv_obj_t *battery_fill;
    lv_obj_t *battery_cap;
    lv_obj_t *battery_percent;      /* number over the empty part */
    lv_obj_t *battery_percent_fill; /* same number, clipped to the fill */
    lv_obj_t *charge;
    lv_obj_t *playing;
    int rendered_minute;
    int rendered_battery_width;
    int rendered_battery_percent;
    int rendered_charging;
    int rendered_playing;
    int rendered_low_battery;
    bool visible;
    uint32_t palette_foreground;
    uint32_t palette_background;
    bool palette_valid;
};

static struct status_bar status_bars[CRAZYPOD_STATUS_BAR_COUNT];
static lv_obj_t *recording_indicator;
static int rendered_recording = -1;

static struct status_bar *status_bar_at(int index)
{
    if(index < 0 || index >= CRAZYPOD_STATUS_BAR_COUNT)
        return NULL;
    return &status_bars[index];
}

void crazypod_status_bar_create(int index, lv_obj_t *screen)
{
    struct status_bar *bar = status_bar_at(index);

    if(bar == NULL || screen == NULL)
        return;
    bar->time = crazypod_ui_widget_label(
        screen, "00:00", &lv_font_montserrat_12,
        STATUS_WHITE, LV_OPA_COVER);
    lv_obj_set_pos(bar->time, 34, 7);
    /* The desktop bar floats over the wallpaper; a dark
     * outline keeps white glyphs readable on a bright
     * image and is invisible against dark pages. */
    lv_obj_set_style_text_outline_stroke_color(
        bar->time, lv_color_hex(0x000000), 0);
    lv_obj_set_style_text_outline_stroke_width(
        bar->time, 1, 0);
    lv_obj_set_style_text_outline_stroke_opa(
        bar->time, 140, 0);

    bar->playing = crazypod_ui_widget_label(
        screen, LV_SYMBOL_PLAY, &lv_font_montserrat_10,
        STATUS_WHITE, LV_OPA_COVER);
    lv_obj_set_style_text_outline_stroke_color(
        bar->playing, lv_color_hex(0x000000), 0);
    lv_obj_set_style_text_outline_stroke_width(
        bar->playing, 1, 0);
    lv_obj_set_style_text_outline_stroke_opa(
        bar->playing, 140, 0);
    lv_obj_set_pos(bar->playing, BATTERY_X - 25, 11);
    lv_obj_add_flag(bar->playing, LV_OBJ_FLAG_HIDDEN);

    if(recording_indicator == NULL) {
        recording_indicator = crazypod_ui_widget_box(
            lv_layer_top(), BATTERY_X - 38, 14, 7, 7,
            LV_RADIUS_CIRCLE, STATUS_RECORDING, LV_OPA_COVER);
        lv_obj_add_flag(
            recording_indicator, LV_OBJ_FLAG_HIDDEN);
    }

    bar->battery = crazypod_ui_widget_box(
        screen, BATTERY_X, 10, 36, 14, 4, STATUS_WHITE, 92);
    /* Dark outline so the white glyph survives a bright
     * wallpaper (palette changes keep the outline). */
    lv_obj_set_style_border_width(bar->battery, 1, 0);
    lv_obj_set_style_border_color(
        bar->battery, lv_color_hex(0x000000), 0);
    lv_obj_set_style_border_opa(bar->battery, 150, 0);
    /* The number is drawn twice at the same spot: light text on the empty
     * part of the glyph, and dark text inside the fill. The fill clips its
     * children, so each digit changes colour exactly where the fill ends. */
    bar->battery_percent = crazypod_ui_widget_label(
        bar->battery, "100", BATTERY_DIGIT_FONT,
        STATUS_WHITE, LV_OPA_COVER);
    lv_obj_set_style_text_font(
        bar->battery_percent, BATTERY_DIGIT_FONT, 0);
    lv_obj_set_width(bar->battery_percent, BATTERY_FILL_MAX);
    lv_obj_set_style_text_align(
        bar->battery_percent, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(bar->battery_percent, 1, 1 + BATTERY_DIGIT_Y);
    bar->battery_fill = crazypod_ui_widget_box(
        bar->battery, 1, 1, BATTERY_FILL_MAX, 12, 3,
        STATUS_WHITE, LV_OPA_COVER);
    bar->battery_percent_fill = crazypod_ui_widget_label(
        bar->battery_fill, "100", BATTERY_DIGIT_FONT,
        STATUS_DARK, LV_OPA_COVER);
    lv_obj_set_style_text_font(
        bar->battery_percent_fill, BATTERY_DIGIT_FONT, 0);
    lv_obj_set_width(bar->battery_percent_fill, BATTERY_FILL_MAX);
    lv_obj_set_style_text_align(
        bar->battery_percent_fill, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(bar->battery_percent_fill, 0, BATTERY_DIGIT_Y);
    bar->charge = crazypod_ui_widget_label(
        screen, LV_SYMBOL_CHARGE, &lv_font_montserrat_10,
        STATUS_WHITE, LV_OPA_COVER);
    lv_obj_set_style_text_outline_stroke_color(
        bar->charge, lv_color_hex(0x000000), 0);
    lv_obj_set_style_text_outline_stroke_width(
        bar->charge, 1, 0);
    lv_obj_set_style_text_outline_stroke_opa(
        bar->charge, 140, 0);
    lv_obj_set_pos(bar->charge, BATTERY_CHARGE_X, 11);
    /* Hidden until the first update proves a charger is present,
     * so the first frame never flashes a bolt. */
    lv_obj_add_flag(bar->charge, LV_OBJ_FLAG_HIDDEN);
    bar->battery_cap = crazypod_ui_widget_box(
        screen, BATTERY_X + 38, 14, 2, 6, 1, STATUS_WHITE, 165);
    lv_obj_set_style_border_width(bar->battery_cap, 1, 0);
    lv_obj_set_style_border_color(
        bar->battery_cap, lv_color_hex(0x000000), 0);
    lv_obj_set_style_border_opa(bar->battery_cap, 150, 0);
    bar->palette_valid = false;
    bar->palette_foreground = STATUS_WHITE;
    bar->palette_background = STATUS_DARK;
    bar->rendered_minute = -1;
    bar->rendered_battery_width = -1;
    bar->rendered_battery_percent = -1;
    bar->rendered_charging = -1;
    bar->rendered_playing = -1;
    bar->rendered_low_battery = -1;
    bar->visible = true;
}

/* The fill (and the number clipped inside it) follows
 * the low-battery state, not just the palette, so both
 * the 1 Hz update and a palette change reapply it. */
static void apply_battery_fill_color(struct status_bar *bar)
{
    bool low = bar->rendered_low_battery > 0;

    lv_obj_set_style_bg_color(
        bar->battery_fill,
        lv_color_hex(low ? STATUS_LOW_BATTERY
                         : bar->palette_foreground), 0);
    lv_obj_set_style_text_color(
        bar->battery_percent_fill,
        lv_color_hex(low ? STATUS_WHITE
                         : bar->palette_background), 0);
}

void crazypod_status_bars_update(void)
{
    char time_text[8];
    char percent_text[8];
    struct tm *now = get_time();
    int minute = now->tm_hour * 60 + now->tm_min;
    int level = battery_level();
    int battery_width;
    bool charging = false;
    int status = audio_status();
    bool playing = (status & AUDIO_STATUS_PLAY) != 0 &&
                   (status & AUDIO_STATUS_PAUSE) == 0;
    bool screen_recording = crazypod_screen_recording_active();
    bool time_formatted = false;
    bool percent_formatted = false;
    int i;

    if(recording_indicator != NULL &&
       rendered_recording != screen_recording) {
        if(screen_recording)
            lv_obj_remove_flag(
                recording_indicator, LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(
                recording_indicator, LV_OBJ_FLAG_HIDDEN);
        rendered_recording = screen_recording;
    }

    if(level < 0)
        level = 0;
    if(level > 100)
        level = 100;
    /* The fill is proportional to the number inside it: 20% fills
     * a fifth of the glyph, 50% half.  (The old formula started
     * at 3px and stretched the rest, so 20% looked like 29% and
     * 50% like 58%.)  A 3px floor keeps a low battery visible
     * without shifting the whole scale. */
    battery_width = level > 0
        ? (BATTERY_FILL_MAX * level + 50) / 100
        : 0;
    if(level > 0 && battery_width < BATTERY_FILL_MIN)
        battery_width = BATTERY_FILL_MIN;
#if CONFIG_CHARGING >= CHARGING_MONITOR
    /* The bolt stays until the displayed level reaches 100, so
     * it never vanishes while the number is still climbing to
     * full after the charger reports done. */
    charging = charge_state > DISCHARGING && level < 100;
#endif

    for(i = 0; i < CRAZYPOD_STATUS_BAR_COUNT; ++i) {
        struct status_bar *bar = &status_bars[i];

        if(bar->time == NULL)
            continue;
        if(!bar->visible)
            continue;
        if(bar->rendered_minute != minute) {
            if(!time_formatted) {
                snprintf(time_text, sizeof(time_text), CP_FMT("%02d:%02d"),
                         now->tm_hour, now->tm_min);
                time_formatted = true;
            }
            CP_LV_LABEL_SET_TEXT(bar->time, time_text);
            bar->rendered_minute = minute;
        }
        if(bar->rendered_battery_percent != level) {
            if(!percent_formatted) {
                snprintf(percent_text, sizeof(percent_text), "%d", level);
                percent_formatted = true;
            }
            lv_label_set_text(bar->battery_percent, percent_text);
            lv_label_set_text(bar->battery_percent_fill, percent_text);
            bar->rendered_battery_percent = level;
        }
        if(bar->rendered_battery_width != battery_width) {
            lv_obj_set_width(bar->battery_fill, battery_width);
            bar->rendered_battery_width = battery_width;
        }
        {
            int low_battery =
                level <= STATUS_LOW_BATTERY_LEVEL &&
#if CONFIG_CHARGING >= CHARGING_MONITOR
                charge_state <= DISCHARGING;
#else
                true;
#endif

            if(bar->rendered_low_battery != low_battery) {
                bar->rendered_low_battery = low_battery;
                apply_battery_fill_color(bar);
            }
        }
        if(bar->rendered_charging != charging) {
            if(charging)
                lv_obj_remove_flag(
                    bar->charge, LV_OBJ_FLAG_HIDDEN);
            else
                lv_obj_add_flag(
                    bar->charge, LV_OBJ_FLAG_HIDDEN);
            bar->rendered_charging = charging;
        }
        if(bar->rendered_playing != playing) {
            if(playing)
                lv_obj_remove_flag(
                    bar->playing, LV_OBJ_FLAG_HIDDEN);
            else
                lv_obj_add_flag(
                    bar->playing, LV_OBJ_FLAG_HIDDEN);
            bar->rendered_playing = playing;
        }
    }
}

void crazypod_status_bar_set_palette(
    int index, uint32_t foreground, uint32_t background)
{
    struct status_bar *bar = status_bar_at(index);

    if(bar == NULL || bar->time == NULL)
        return;
    if(bar->palette_valid &&
       bar->palette_foreground == foreground &&
       bar->palette_background == background)
        return;
    bar->palette_valid = true;
    bar->palette_foreground = foreground;
    bar->palette_background = background;
    lv_obj_set_style_text_color(
        bar->time, lv_color_hex(foreground), 0);
    lv_obj_set_style_text_color(
        bar->playing, lv_color_hex(foreground), 0);
    lv_obj_set_style_text_color(
        bar->battery_percent, lv_color_hex(foreground), 0);
    lv_obj_set_style_bg_color(
        bar->battery, lv_color_hex(foreground), 0);
    apply_battery_fill_color(bar);
    lv_obj_set_style_bg_color(
        bar->battery_cap, lv_color_hex(foreground), 0);
    lv_obj_set_style_text_color(
        bar->charge, lv_color_hex(foreground), 0);
}

void crazypod_status_bar_foreground(int index)
{
    struct status_bar *bar = status_bar_at(index);

    if(bar == NULL || bar->time == NULL)
        return;
    lv_obj_move_foreground(bar->time);
    lv_obj_move_foreground(bar->playing);
    if(recording_indicator != NULL)
        lv_obj_move_foreground(recording_indicator);
}

void crazypod_status_bar_set_visible(int index, bool visible)
{
    struct status_bar *bar = status_bar_at(index);
    lv_obj_t *objects[4];
    int i;

    if(bar == NULL || bar->time == NULL)
        return;
    if(bar->visible == visible)
        return;
    bar->visible = visible;
    objects[0] = bar->time;
    objects[1] = bar->battery;
    objects[2] = bar->battery_cap;
    objects[3] = NULL;
    for(i = 0; objects[i] != NULL; ++i) {
        if(visible)
            lv_obj_remove_flag(objects[i], LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(objects[i], LV_OBJ_FLAG_HIDDEN);
    }
    if(!visible) {
        lv_obj_add_flag(bar->charge, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(bar->playing, LV_OBJ_FLAG_HIDDEN);
    }
    if(visible) {
        bar->rendered_charging = -1;
        bar->rendered_playing = -1;
        /* Refresh now instead of showing the stale frame until
         * the next 1 Hz tick. */
        crazypod_status_bars_update();
    }
}

#endif
