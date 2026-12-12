#include "config.h"

#include "../../../crazypod_l10n.h"

#include <stdio.h>

#include "lvgl.h"

#include "../../../crazypod_notes.h"
#include "../../presentation/crazypod_ui_widgets.h"
#include "crazypod_notes_screen.h"

#define CRAZYPOD_NOTES_FONT (&lv_font_source_han_sans_sc_14_cjk)
/* Light keeps the cream paper; dark is a near-black
 * page with near-white ink (contrast well above 4.5:1),
 * matching the dark list and status bar. */
#define LIGHT_INK 0x141418
#define LIGHT_PAPER 0xF5EEDC
#define LIGHT_PAPER_BORDER 0xB7A98E
#define LIGHT_BODY 0x302A22
#define LIGHT_MUTED 0x5F5F68
#define DARK_INK 0xF2F2F5
#define DARK_PAPER 0x1C1C21
#define DARK_PAPER_BORDER 0x3A3A42
#define DARK_BODY 0xECECF0
#define DARK_MUTED 0xA7A7B3

void crazypod_notes_screen_render_reader(
    lv_obj_t *content, uint32_t note_id, int first_line,
    int lines, bool dark)
{
    /* 9 lines x 34 characters x 4 UTF-8 bytes, plus
     * the inserted line breaks. */
    static char window[9 * 34 * 4 + 16];
    const struct crazypod_note *note =
        crazypod_note_find(note_id);
    lv_obj_t *paper;
    lv_obj_t *label;
    char progress[32];
    int maximum = lines > CRAZYPOD_NOTE_WINDOW_LINES
        ? lines - CRAZYPOD_NOTE_WINDOW_LINES : 0;
    int first = first_line;

    if(first > maximum)
        first = maximum;
    if(first < 0)
        first = 0;
    label = crazypod_ui_widget_label(content,
                       note == NULL ? CP_TR("Missing Note") :
                       note->title[0] != '\0' ? note->title
                                              : CP_TR("Untitled"),
                       CRAZYPOD_NOTES_FONT,
                       dark ? DARK_INK : LIGHT_INK, LV_OPA_COVER);
    lv_obj_set_pos(label, 14, 42);
    lv_obj_set_width(label, 292);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);

    paper = crazypod_ui_widget_box(content, 10, 64, 300, 145, 6,
                     dark ? DARK_PAPER : LIGHT_PAPER,
                     LV_OPA_COVER);
    lv_obj_set_style_border_width(paper, 1, 0);
    lv_obj_set_style_border_color(
        paper,
        lv_color_hex(dark ? DARK_PAPER_BORDER
                          : LIGHT_PAPER_BORDER), 0);
    lv_obj_set_style_border_opa(paper, 180, 0);
    window[0] = '\0';
    if(note != NULL)
        (void)crazypod_note_read_window(
            note_id, first, window, sizeof(window));
    label = crazypod_ui_widget_label(paper,
                       window[0] != '\0' ? window
                                         : CP_TR("This note is empty."),
                       CRAZYPOD_NOTES_FONT,
                       dark ? DARK_BODY : LIGHT_BODY,
                       window[0] != '\0' ? 255 : 200);
    lv_obj_set_pos(label, 9, 7);
    lv_obj_set_width(label, 282);
    lv_obj_set_height(label, 126);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_CLIP);

    snprintf(progress, sizeof(progress), CP_FMT("%d / %d"),
             first + 1, lines);
    label = crazypod_ui_widget_label(content, progress,
                       &lv_font_montserrat_8,
                       dark ? DARK_MUTED : LIGHT_MUTED,
                       LV_OPA_COVER);
    lv_obj_set_width(label, 292);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(label, 14, 216);
}
