#include "config.h"

#include "../../crazypod_l10n.h"

#if defined(IPOD_6G) && defined(HAVE_USB_POWER) && !defined(USB_NONE)

#include <string.h>

#include "button.h"
#include "kernel.h"
#include "settings.h"
#include "usb.h"

#include "lvgl.h"

#include "../../accessory/crazypod_iap_simple.h"
#include "../../crazypod_frameclock.h"
#include "../../crazypod_state.h"
#include "../presentation/crazypod_popup_layout.h"
#include "../presentation/crazypod_ui_widgets.h"
#include "crazypod_desktop_native.h"
#include "crazypod_usb_prompt.h"

#define COLOR_WHITE 0xFFFFFF
#define COLOR_INK 0x141418
#define USB_PROMPT_TIMEOUT (5 * HZ)

struct usb_prompt_state {
    lv_obj_t *parent;
    lv_obj_t *root;
    lv_obj_t *panel;
    lv_obj_t *rows[2];
    lv_obj_t *bars[2];
    lv_obj_t *markers[2];
    int selected;
    bool light;
    unsigned request;
    struct crazypod_usb_prompt_callbacks callbacks;
    struct semaphore response;
    volatile bool registered;
    volatile bool ui_ready;
    volatile bool waiting;
    volatile bool response_sent;
    volatile unsigned request_id;
    volatile int result;
    bool data_blocking;
    bool teardown_pending;
};

static struct usb_prompt_state prompt;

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

void crazypod_usb_prompt_configure(
    lv_obj_t *parent,
    const struct crazypod_usb_prompt_callbacks *callbacks)
{
    prompt.parent = parent;
    if(callbacks != NULL)
        prompt.callbacks = *callbacks;
}

bool crazypod_usb_prompt_visible(void)
{
    return prompt.root != NULL || prompt.teardown_pending;
}

bool crazypod_usb_prompt_matches_request(unsigned request)
{
    return prompt.root != NULL && prompt.request == request;
}

bool crazypod_usb_prompt_data_blocking(void)
{
    return prompt.root != NULL && prompt.data_blocking;
}

static void refresh_prompt(void)
{
    int index;

    if(prompt.root == NULL)
        return;
    for(index = 0; index < 2; ++index) {
        bool selected = index == prompt.selected;

        /* Selection is the small accent bar only:
         * no fill block, no border, no shadow. */
        lv_obj_set_style_bg_opa(
            prompt.rows[index], LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(
            prompt.rows[index], 0, 0);
        lv_obj_set_style_shadow_width(
            prompt.rows[index], 0, 0);
        lv_obj_set_style_shadow_opa(
            prompt.rows[index], LV_OPA_TRANSP, 0);
        if(prompt.bars[index] != NULL) {
            if(selected)
                lv_obj_remove_flag(
                    prompt.bars[index], LV_OBJ_FLAG_HIDDEN);
            else
                lv_obj_add_flag(
                    prompt.bars[index], LV_OBJ_FLAG_HIDDEN);
        }
        CP_LV_LABEL_SET_TEXT(
            prompt.markers[index],
            selected ? LV_SYMBOL_PLAY : LV_SYMBOL_BULLET);
        lv_obj_set_style_text_opa(
            prompt.markers[index], selected ? 210 : 140, 0);
    }
}

static void teardown_refresh_ready(lv_event_t *event)
{
    lv_display_t *display = lv_event_get_target(event);

    lv_display_remove_event_cb_with_user_data(
        display, teardown_refresh_ready, NULL);
    if(!prompt.teardown_pending)
        return;
    prompt.teardown_pending = false;
    if(prompt.callbacks.dismissed != NULL)
        prompt.callbacks.dismissed();
}

void crazypod_usb_prompt_dismiss(void)
{
    lv_obj_t *root = prompt.root;
    bool had_prompt = root != NULL;
    lv_display_t *display;

    if(!had_prompt)
        return;

    if(prompt.panel != NULL)
        lv_anim_delete(prompt.panel, NULL);
    prompt.teardown_pending = had_prompt;
    prompt.root = NULL;
    prompt.panel = NULL;
    memset(prompt.rows, 0, sizeof(prompt.rows));
    memset(prompt.markers, 0, sizeof(prompt.markers));
    prompt.selected = 0;
    prompt.request = 0;
    prompt.data_blocking = false;
    display = lv_obj_get_display(root);
    lv_display_remove_event_cb_with_user_data(
        display, teardown_refresh_ready, NULL);
    lv_display_add_event_cb(
        display, teardown_refresh_ready, LV_EVENT_REFR_READY, NULL);
    lv_obj_delete(root);
}

static void apply_charge_mode(void)
{
#ifdef HAVE_USB_CHARGING_ENABLE
    if(global_settings.usb_charging != USB_CHARGING_FORCE) {
        global_settings.usb_charging = USB_CHARGING_FORCE;
        usb_charging_enable(global_settings.usb_charging);
        crazypod_state_mark_dirty();
    }
#endif
}

void crazypod_usb_prompt_show(unsigned request)
{
    static const char *const titles[] = { CP_TR("Charge"), CP_TR("Data") };
    static const char *const symbols[] = {
        LV_SYMBOL_CHARGE, LV_SYMBOL_DOWNLOAD
    };
    lv_obj_t *title;
    lv_obj_t *detail;
    struct crazypod_popup_geometry geometry;
    int content_width;
    int symbol_column_width = 0;
    int label_column_width = 0;
    int title_y = 7;
    int detail_y;
    int options_y;
    int option_height = 38;
    int option_gap = 8;
    int option_inset = 12;
    int option_inner_padding = 8;
    int marker_width = 16;
    int text_gap = 6;
    int option_width;
    int maximum_label_width;
    int index;
    uint32_t ink;

    if(prompt.parent == NULL || prompt.callbacks.create_panel == NULL) {
        prompt.result = USB_MODE_CHARGE;
        if(prompt.waiting && !prompt.response_sent) {
            prompt.response_sent = true;
            semaphore_release(&prompt.response);
        }
        return;
    }
    if(crazypod_usb_prompt_visible())
        crazypod_desktop_native_preserve_modal_underlay();
    crazypod_usb_prompt_dismiss();
    if(prompt.callbacks.before_show != NULL)
        prompt.callbacks.before_show();
    prompt.request = request;
    prompt.selected = 0;
    prompt.light = crazypod_ui_widget_light_mode();
    ink = prompt.light ? COLOR_INK : COLOR_WHITE;
    prompt.data_blocking = false;
    prompt.root = make_box(
        prompt.parent, 0, 0, LCD_WIDTH, LCD_HEIGHT,
        0, 0x000000, LV_OPA_TRANSP);
    lv_obj_remove_flag(prompt.root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_foreground(prompt.root);
    if(prompt.light)
        crazypod_desktop_native_discard_modal_underlay();
    else
        (void)crazypod_desktop_native_create_modal_underlay(
            prompt.root);
    content_width = crazypod_popup_text_width(
        CP_TR("Choose Mode"), &lv_font_montserrat_12) +
        2 * option_inset;
    if(crazypod_popup_text_width(
           CP_TR("USB CONNECTED"), &lv_font_montserrat_10) +
       2 * option_inset > content_width)
        content_width = crazypod_popup_text_width(
            CP_TR("USB CONNECTED"), &lv_font_montserrat_10) +
            2 * option_inset;
    for(index = 0; index < 2; ++index) {
        int symbol_width = crazypod_popup_text_width(
            symbols[index], &lv_font_montserrat_12);
        int label_width = crazypod_popup_text_width(
            titles[index], &lv_font_montserrat_10);

        if(symbol_width > symbol_column_width)
            symbol_column_width = symbol_width;
        if(label_width > label_column_width)
            label_column_width = label_width;
    }
    if(2 * (2 * option_inner_padding + symbol_column_width +
            2 * text_gap + label_column_width + marker_width) +
       option_gap + 2 * option_inset > content_width)
        content_width =
            2 * (2 * option_inner_padding + symbol_column_width +
                 2 * text_gap + label_column_width + marker_width) +
            option_gap + 2 * option_inset;
    detail_y = title_y +
        crazypod_popup_wrapped_text_height(
            CP_TR("USB CONNECTED"), &lv_font_montserrat_10,
            LCD_WIDTH, 0) + 10;
    options_y = detail_y +
        crazypod_popup_wrapped_text_height(
            CP_TR("Choose Mode"), &lv_font_montserrat_12,
            LCD_WIDTH, 0) + 13;
    geometry = crazypod_popup_centered_geometry(
        crazypod_popup_clamp_width(
            content_width, 0, 236, LCD_WIDTH - 32),
        options_y + option_height + 27);
    if(prompt.light) {
        int offset = (LCD_HEIGHT - 32 - geometry.height) / 2;

        if(offset < 0)
            offset = 0;
        title_y += offset;
        detail_y += offset;
        options_y += offset;
        geometry.x = 0;
        geometry.y = 32;
        geometry.width = LCD_WIDTH;
        geometry.height = LCD_HEIGHT - 32;
    }
    prompt.panel = prompt.callbacks.create_panel(
        prompt.root, geometry.x, geometry.y,
        geometry.width, geometry.height);
    option_width =
        (geometry.width - 2 * option_inset - option_gap) / 2;
    maximum_label_width = option_width -
        2 * option_inner_padding - symbol_column_width -
        2 * text_gap - marker_width;
    if(maximum_label_width < 1)
        maximum_label_width = 1;
    title = make_label(
        prompt.panel, CP_TR("USB CONNECTED"), &lv_font_montserrat_10,
        ink, 165);
    lv_obj_set_width(title, geometry.width - 2 * option_inset);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(title, option_inset, title_y);
    detail = make_label(
        prompt.panel, CP_TR("Choose Mode"), &lv_font_montserrat_12,
        ink, 235);
    lv_obj_set_width(detail, geometry.width - 2 * option_inset);
    lv_obj_set_style_text_align(detail, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(detail, option_inset, detail_y);

    for(index = 0; index < 2; ++index) {
        lv_obj_t *symbol;
        lv_obj_t *label;
        int x = option_inset + index * (option_width + option_gap);
        int label_width = crazypod_popup_text_width(
            titles[index], &lv_font_montserrat_10);
        int group_width;
        int group_x;

        if(label_width > maximum_label_width)
            label_width = maximum_label_width;
        group_width = symbol_column_width + 2 * text_gap +
            label_width + marker_width;
        group_x = (option_width - group_width) / 2;

        prompt.rows[index] = make_box(
            prompt.panel, x, options_y,
            option_width, option_height, 9,
            ink, LV_OPA_TRANSP);
        prompt.bars[index] = make_box(
            prompt.rows[index], 1, 6, 3,
            option_height - 12, 2,
            prompt.light ? COLOR_INK : 0xFA233B,
            prompt.light ? 200 : LV_OPA_COVER);
        symbol = make_label(
            prompt.rows[index], symbols[index],
            &lv_font_montserrat_12, ink, 220);
        lv_obj_set_width(symbol, symbol_column_width);
        lv_obj_set_style_text_align(
            symbol, LV_TEXT_ALIGN_CENTER, 0);
        crazypod_ui_widget_align_row_label(
            symbol, group_x, CRAZYPOD_UI_ROW_LABEL_MARKER);
        label = make_label(
            prompt.rows[index], titles[index],
            &lv_font_montserrat_10, ink, 235);
        lv_obj_set_width(label, label_width);
        lv_obj_set_style_text_align(
            label, LV_TEXT_ALIGN_CENTER, 0);
        crazypod_ui_widget_align_row_label(
            label, group_x + symbol_column_width + text_gap,
            CRAZYPOD_UI_ROW_LABEL_TEXT);
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
        prompt.markers[index] = make_label(
            prompt.rows[index], LV_SYMBOL_BULLET,
            &lv_font_montserrat_8, ink, 140);
        lv_obj_set_width(prompt.markers[index], marker_width);
        lv_obj_set_style_text_align(
            prompt.markers[index], LV_TEXT_ALIGN_CENTER, 0);
        crazypod_ui_widget_align_row_label(
            prompt.markers[index],
            group_x + symbol_column_width + text_gap +
                label_width + text_gap,
            CRAZYPOD_UI_ROW_LABEL_MARKER);
    }
    {
        lv_obj_t *hint = make_label(
            prompt.panel,
            CP_TR("No choice in 5s: Charge"),
            &lv_font_montserrat_8, ink, 150);

        lv_obj_set_width(hint, geometry.width - 2 * option_inset);
        lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(
            hint, option_inset, options_y + option_height + 6);
    }
    refresh_prompt();
    if(prompt.callbacks.animate_panel != NULL)
        prompt.callbacks.animate_panel(
            prompt.panel, geometry.y);
}

static void show_data_blocker(void)
{
    lv_obj_t *label;

    if(prompt.root == NULL)
        return;

    lv_anim_delete(prompt.panel, NULL);
    lv_obj_clean(prompt.root);
    prompt.panel = NULL;
    memset(prompt.rows, 0, sizeof(prompt.rows));
    memset(prompt.markers, 0, sizeof(prompt.markers));
    prompt.data_blocking = true;

    lv_obj_set_style_bg_color(
        prompt.root,
        lv_color_hex(prompt.light ? 0xFFFFFF : 0x000000), 0);
    lv_obj_set_style_bg_opa(prompt.root, LV_OPA_COVER, 0);
    lv_obj_move_foreground(prompt.root);

    label = make_label(
        prompt.root, LV_SYMBOL_USB, &lv_font_montserrat_24,
        prompt.light ? COLOR_INK : COLOR_WHITE, 220);
    lv_obj_set_size(label, LCD_WIDTH, 30);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(label, 0, 65);

    label = make_label(
        prompt.root, CP_TR("USB DATA MODE"), &lv_font_montserrat_16,
        prompt.light ? COLOR_INK : COLOR_WHITE, 235);
    lv_obj_set_size(label, LCD_WIDTH, 20);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(label, LV_ALIGN_CENTER, 0, 0);

    /*
     * The USB worker is released immediately after this function returns.
     * Present synchronously so the blocker reaches the LCD before storage
     * teardown can stall the UI thread.
     */
    lv_obj_invalidate(prompt.root);
    lv_refr_now(NULL);
    crazypod_present_now();
}

void crazypod_usb_prompt_finish(int mode)
{
    if(prompt.root == NULL && !prompt.waiting)
        return;
    if(mode == USB_MODE_CHARGE)
        apply_charge_mode();
    prompt.result = mode;
    if(prompt.root != NULL) {
        if(mode == USB_MODE_MASS_STORAGE)
            show_data_blocker();
        else
            crazypod_usb_prompt_dismiss();
    }
    if(prompt.waiting && !prompt.response_sent) {
        prompt.response_sent = true;
        semaphore_release(&prompt.response);
    }
}

static void move_selection(int direction)
{
    int next;

    if(prompt.root == NULL)
        return;
    next = prompt.selected + (direction > 0 ? 1 : -1);
    if(next < 0)
        next = 0;
    if(next > 1)
        next = 1;
    if(next == prompt.selected)
        return;
    prompt.selected = next;
    refresh_prompt();
}

bool crazypod_usb_prompt_handle_button(
    long base, bool repeated, intptr_t data)
{
    (void)data;

    if(prompt.root == NULL)
        return false;
    if(prompt.data_blocking)
        return true;
    if(base == BUTTON_SCROLL_FWD || base == BUTTON_RIGHT)
        move_selection(1);
    else if(base == BUTTON_SCROLL_BACK || base == BUTTON_LEFT)
        move_selection(-1);
    else if(base == BUTTON_SELECT && !repeated)
        crazypod_usb_prompt_finish(
            prompt.selected == 0
                ? USB_MODE_CHARGE : USB_MODE_MASS_STORAGE);
    else if(base == BUTTON_MENU && !repeated)
        crazypod_usb_prompt_finish(USB_MODE_CHARGE);
    return true;
}

static void inserted_event(unsigned short id, void *data)
{
    int *mode = data;

    (void)id;
    if(mode == NULL)
        return;
    if(crazypod_iap_simple_accessory_present()) {
        apply_charge_mode();
        *mode = USB_MODE_CHARGE;
        return;
    }
    if(!prompt.registered || !prompt.ui_ready) {
        *mode = USB_MODE_CHARGE;
        return;
    }
    while(semaphore_wait(&prompt.response, TIMEOUT_NOBLOCK) ==
          OBJ_WAIT_SUCCEEDED) {
    }
    prompt.result = USB_MODE_CHARGE;
    prompt.waiting = true;
    prompt.response_sent = false;
    ++prompt.request_id;
    button_queue_post(CRAZYPOD_USB_PROMPT_REQUEST, prompt.request_id);
    if(semaphore_wait(&prompt.response, USB_PROMPT_TIMEOUT) !=
       OBJ_WAIT_SUCCEEDED)
        prompt.result = USB_MODE_CHARGE;
    if(prompt.result == USB_MODE_CHARGE)
        apply_charge_mode();
    *mode = prompt.result;
    prompt.waiting = false;
    prompt.response_sent = false;
    button_queue_post(CRAZYPOD_USB_PROMPT_DONE, prompt.request_id);
}

static void extracted_event(unsigned short id, void *data)
{
    (void)id;
    (void)data;
    /* This callback runs on the USB worker, never on the LVGL thread. */
    button_queue_post(CRAZYPOD_USB_PROMPT_EXTRACTED, prompt.request_id);
}

void crazypod_usb_prompt_register(void)
{
    if(prompt.registered)
        return;
    semaphore_init(&prompt.response, 1, 0);
    prompt.result = USB_MODE_CHARGE;
    if(!add_event(SYS_EVENT_USB_EXTRACTED, extracted_event))
        return;
    prompt.registered =
        add_event(SYS_EVENT_USB_INSERTED, inserted_event) != 0;
    if(!prompt.registered)
        remove_event(SYS_EVENT_USB_EXTRACTED, extracted_event);
}

void crazypod_usb_prompt_set_ui_ready(bool ready)
{
    prompt.ui_ready = ready;
}

#endif
