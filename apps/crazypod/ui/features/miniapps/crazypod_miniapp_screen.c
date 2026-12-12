#include "config.h"

#include "../../../crazypod_l10n.h"

#include <string.h>

#ifdef IPOD_6G

#include "../../../crazypod_miniapps.h"
#include "../../presentation/crazypod_hold_feedback.h"
#include "../../presentation/crazypod_popup_layout.h"
#include "../../presentation/crazypod_ui_widgets.h"
#include "crazypod_miniapp_input.h"
#include "crazypod_miniapp_scene.h"
#include "crazypod_miniapp_screen.h"
#include "../../../miniapps/runtime/crazypod_miniapp_text_prompt_service.h"

#define COLOR_DETAIL 0x08080D
#define COLOR_WHITE 0xFFFFFF
static bool mini_light(void)
{
    return crazypod_ui_widget_light_mode();
}
static uint32_t mini_panel(void)
{
    return mini_light() ? 0xFFFFFF : 0x24242C;
}
static uint32_t mini_ink(void)
{
    return mini_light() ? 0x141418 : COLOR_WHITE;
}

static lv_obj_t *screen_parent;
static lv_obj_t *overlay_parent;
static struct crazypod_hold_feedback menu_hold_feedback;

/* The prompt service reports the action keys in English; show them
 * in the UI language like the instruction line below them. */
static const char *prompt_choice_label(void)
{
    const char *choice = crazypod_miniapp_text_prompt_choice();

    if(strcmp(choice, "SPACE") == 0)
        return CP_TR("Space");
    if(strcmp(choice, "DELETE") == 0)
        return CP_TR("DELETE");
    if(strcmp(choice, "CANCEL") == 0)
        return CP_TR("Cancel");
    if(strcmp(choice, "DONE") == 0)
        return CP_TR("Done");
    return choice;
}

static void render_text_prompt(void)
{
    lv_obj_t *panel;
    lv_obj_t *label;
    lv_obj_t *field;
    const char *title = crazypod_miniapp_text_prompt_title();
    const char *heading =
        title[0] != '\0' ? title : CP_TR("TEXT INPUT");
    const char *instruction = CP_TR(
        "WHEEL: CHOOSE   SELECT: APPLY   MENU: CANCEL");
    struct crazypod_popup_geometry geometry;
    int measured_width;
    int content_width;
    int instruction_height;
    int choice_width;
    int heading_y = 12;
    int heading_height;
    int field_y;
    int field_height = 42;
    int choice_y;
    int choice_height = 38;
    int instruction_y;

    measured_width = crazypod_popup_text_width(
        instruction, &lv_font_montserrat_8);
    content_width = crazypod_popup_text_width(
        heading, &lv_font_source_han_sans_sc_14_cjk);
    if(content_width > measured_width)
        measured_width = content_width;
    content_width = crazypod_popup_text_width(
        crazypod_miniapp_text_prompt_value(),
        &lv_font_source_han_sans_sc_14_cjk);
    if(content_width > measured_width)
        measured_width = content_width;
    geometry = crazypod_popup_centered_geometry(
        crazypod_popup_clamp_width(
            measured_width, 22, 210, LCD_WIDTH - 32),
        1);
    content_width = geometry.width - 28;
    instruction_height = crazypod_popup_wrapped_text_height(
        instruction, &lv_font_montserrat_8,
        content_width, 2);
    heading_height = lv_font_get_line_height(
        &lv_font_source_han_sans_sc_14_cjk);
    field_y = heading_y + heading_height + 10;
    choice_y = field_y + field_height + 10;
    instruction_y = choice_y + choice_height + 6;
    geometry = crazypod_popup_centered_geometry(
        geometry.width, instruction_y + instruction_height + 12);
    panel = crazypod_ui_widget_box(
        overlay_parent, geometry.x, geometry.y,
        geometry.width, geometry.height,
        14, mini_panel(), LV_OPA_COVER);
    label = crazypod_ui_widget_label(
        panel, heading,
        &lv_font_source_han_sans_sc_14_cjk,
        mini_ink(), LV_OPA_COVER);
    lv_obj_set_pos(label, 14, heading_y);
    lv_obj_set_size(label, content_width, heading_height);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    field = crazypod_ui_widget_box(
        panel, 14, field_y, content_width, field_height, 8,
        mini_light() ? 0xF2F2F5 : 0x101016, LV_OPA_COVER);
    /* An empty field otherwise reads as a blank box with no hint
     * where typed characters will land. */
    label = crazypod_ui_widget_label(
        field,
        crazypod_miniapp_text_prompt_value()[0] != '\0'
            ? crazypod_miniapp_text_prompt_value() : "_",
        &lv_font_source_han_sans_sc_14_cjk,
        crazypod_miniapp_text_prompt_value()[0] != '\0'
            ? mini_ink() : 0x80808A,
        LV_OPA_COVER);
    lv_obj_set_pos(label, 8, 10);
    lv_obj_set_size(label, content_width - 16, 22);
    lv_obj_set_style_text_align(
        label, LV_TEXT_ALIGN_LEFT, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_SCROLL_CIRCULAR);
    choice_width = crazypod_popup_clamp_width(
        crazypod_popup_text_width(
            prompt_choice_label(),
            &lv_font_montserrat_12),
        18, 96, content_width);
    field = crazypod_ui_widget_box(
        panel, (geometry.width - choice_width) / 2,
        choice_y, choice_width, choice_height, 9,
        0xFFFFFF, LV_OPA_COVER);
    label = crazypod_ui_widget_label(
        field, prompt_choice_label(),
        &lv_font_montserrat_12, 0x111116, LV_OPA_COVER);
    lv_obj_set_pos(label, 8, 10);
    lv_obj_set_size(label, choice_width - 16, 23);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    label = crazypod_ui_widget_label(
        panel, instruction,
        &lv_font_montserrat_8,
        mini_light() ? 0x5F5F68 : 0xB8B8C2, LV_OPA_COVER);
    lv_obj_set_pos(label, 14, instruction_y);
    lv_obj_set_size(
        label, content_width, instruction_height);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_LEFT, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
}

static void render_exit_prompt(void)
{
    bool exit_selected = crazypod_miniapp_input_exit_selected();
    lv_obj_t *panel;
    lv_obj_t *label;
    lv_obj_t *button;
    struct crazypod_popup_geometry geometry;
    int cancel_width;
    int exit_width;
    int button_width;
    int gap = 8;
    int title_y = 18;
    int title_height;
    int button_y;
    int button_height = 36;

    if(!crazypod_miniapp_input_exit_prompt_visible())
        return;
    cancel_width = crazypod_popup_text_width(
        CP_TR("Cancel"),
        &lv_font_source_han_sans_sc_14_cjk);
    exit_width = crazypod_popup_text_width(
        CP_TR("Exit"),
        &lv_font_source_han_sans_sc_14_cjk);
    button_width = (cancel_width > exit_width
        ? cancel_width : exit_width) + 32;
    if(button_width < 82)
        button_width = 82;
    title_height = lv_font_get_line_height(
        &lv_font_source_han_sans_sc_14_cjk);
    button_y = title_y + title_height + 18;
    geometry = crazypod_popup_centered_geometry(
        crazypod_popup_clamp_width(
            button_width * 2 + gap, 15,
            198, LCD_WIDTH - 32),
        button_y + button_height + 17);
    button_width = (geometry.width - 30 - gap) / 2;
    panel = crazypod_ui_widget_box(
        overlay_parent, geometry.x, geometry.y,
        geometry.width, geometry.height,
        14, mini_panel(), LV_OPA_COVER);
    label = crazypod_ui_widget_label(
        panel, CP_TR("EXIT MINI APP?"),
        &lv_font_source_han_sans_sc_14_cjk,
        mini_ink(), LV_OPA_COVER);
    lv_obj_set_pos(label, 15, title_y);
    lv_obj_set_size(label, geometry.width - 30, title_height);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    button = crazypod_ui_widget_box(
        panel, 15, button_y, button_width, button_height, 9,
        exit_selected ? (mini_light() ? 0xE4E4E8 : 0x34343D)
            : (mini_light() ? 0x141418 : COLOR_WHITE),
        exit_selected ? 180 : LV_OPA_COVER);
    label = crazypod_ui_widget_label(
        button, CP_TR("Cancel"),
        &lv_font_source_han_sans_sc_14_cjk,
        exit_selected ? mini_ink()
            : (mini_light() ? COLOR_WHITE : 0x111116), LV_OPA_COVER);
    lv_obj_set_pos(label, 8, 9);
    lv_obj_set_size(label, button_width - 16, 18);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
        button = crazypod_ui_widget_box(
        panel, 15 + button_width + gap,
        button_y, button_width, button_height, 9,
        exit_selected ? 0xFF453A
            : (mini_light() ? 0xE4E4E8 : 0x34343D),
        exit_selected ? LV_OPA_COVER : 180);
    label = crazypod_ui_widget_label(
        button, CP_TR("Exit"),
        &lv_font_source_han_sans_sc_14_cjk,
        mini_ink(), LV_OPA_COVER);
    lv_obj_set_pos(label, 8, 9);
    lv_obj_set_size(label, button_width - 16, 18);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
}

static void render_error(void)
{
    lv_obj_t *label;

    lv_obj_set_style_bg_color(
        screen_parent, lv_color_hex(mini_light() ? 0xFFFFFF : COLOR_DETAIL), 0);
    label = crazypod_ui_widget_label(
        screen_parent, CP_TR("APP RENDER ERROR"),
        &lv_font_montserrat_12, 0xFF453A, LV_OPA_COVER);
    lv_obj_set_pos(label, 30, 126);
    lv_obj_set_width(label, 260);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
}

void crazypod_miniapp_screen_reset(void)
{
    crazypod_hold_feedback_dismiss(&menu_hold_feedback);
    if(overlay_parent != NULL && lv_obj_is_valid(overlay_parent))
        lv_obj_delete(overlay_parent);
    overlay_parent = NULL;
    screen_parent = NULL;
    crazypod_miniapp_scene_reset();
}

void crazypod_miniapp_screen_begin_menu_hold(int duration_ms)
{
    crazypod_hold_feedback_begin(
        &menu_hold_feedback, screen_parent,
        LV_SYMBOL_CLOSE, duration_ms);
}

void crazypod_miniapp_screen_cancel_menu_hold(void)
{
    crazypod_hold_feedback_dismiss(&menu_hold_feedback);
}

bool crazypod_miniapp_screen_attached(lv_obj_t *parent)
{
    return parent != NULL && screen_parent == parent &&
        crazypod_miniapp_scene_attached(parent);
}

void crazypod_miniapp_screen_render(
    lv_obj_t *parent, uint32_t accent)
{
    if(overlay_parent != NULL && lv_obj_is_valid(overlay_parent))
        lv_obj_delete(overlay_parent);
    overlay_parent = NULL;
    screen_parent = parent;
    crazypod_miniapp_scene_attach(parent, accent);
    if(!crazypod_miniapp_scene_has_content())
        render_error();
    if(crazypod_miniapp_input_exit_prompt_visible() ||
       crazypod_miniapp_text_prompt_visible()) {
        overlay_parent = lv_obj_create(parent);
        lv_obj_remove_style_all(overlay_parent);
        lv_obj_set_pos(overlay_parent, 0, 0);
        lv_obj_set_size(overlay_parent, LCD_WIDTH, LCD_HEIGHT);
        lv_obj_remove_flag(overlay_parent, LV_OBJ_FLAG_SCROLLABLE);
        if(crazypod_miniapp_text_prompt_visible())
            render_text_prompt();
        else
            render_exit_prompt();
    }
}

#endif
