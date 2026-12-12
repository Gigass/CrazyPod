#include "config.h"

#include "../../../crazypod_l10n.h"

#include <stdio.h>
#include <string.h>

#include "lvgl.h"

#include "../../../crazypod_books.h"
#include "../../presentation/crazypod_ui_widgets.h"
#include "crazypod_books_feature.h"
#include "crazypod_books_screen.h"

#define CRAZYPOD_BOOKS_FONT (&lv_font_source_han_sans_sc_14_cjk)
#define CRAZYPOD_BOOKS_INK 0x141418
/* Light panel on the white page: dark text stays at full
 * contrast instead of white text on a dark card. */
#define CRAZYPOD_BOOKS_PANEL 0xF2F2F5
#define CRAZYPOD_BOOKS_PANEL_BORDER 0xD9D9DE
/* Stats/info follow the global mode as a group so the
 * panel and its text never end up white on white. */
static uint32_t books_ink(void)
{
    return crazypod_ui_widget_light_mode()
        ? CRAZYPOD_BOOKS_INK : 0xF2F2F5;
}
static uint32_t books_panel(void)
{
    return crazypod_ui_widget_light_mode()
        ? CRAZYPOD_BOOKS_PANEL : 0x1C1C22;
}
static uint32_t books_panel_border(void)
{
    return crazypod_ui_widget_light_mode()
        ? CRAZYPOD_BOOKS_PANEL_BORDER : 0x2C2C34;
}

void crazypod_books_screen_render_reader(
    lv_obj_t *content, int book_index, uint32_t page_offset,
    const char *page_text, uint32_t page_color, uint32_t ink_color,
    bool toolbar_visible)
{
    const struct crazypod_book *book =
        crazypod_book_get(book_index);
    int theme = crazypod_books_feature_effective_theme();
    int font_size = crazypod_books_font_size();
    const lv_font_t *reader_font = font_size == 2
        ? &lv_font_source_han_sans_sc_16_cjk
        : CRAZYPOD_BOOKS_FONT;
    lv_obj_t *page;
    lv_obj_t *toolbar;
    lv_obj_t *label;
    char progress[24];
    uint32_t total = book != NULL && book->content_size > 0
        ? book->content_size : book != NULL ? book->size : 0;
    unsigned percent = total > 0
        ? (unsigned)((uint64_t)page_offset * 100u / total) : 0;

    page = crazypod_ui_widget_box(content, 0, 0, 320, 240, 0,
                    page_color, LV_OPA_COVER);
    label = crazypod_ui_widget_label(
        page,
        page_text[0] != '\0'
            ? page_text : CP_TR("This book could not be decoded."),
        reader_font, ink_color,
        LV_OPA_COVER);
    lv_obj_set_pos(label, 10, CRAZYPOD_READER_TEXT_Y);
    lv_obj_set_width(label, 300);
    lv_obj_set_height(label, toolbar_visible
        ? CRAZYPOD_READER_TEXT_HEIGHT : 196);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
    {
        static const int scales[] = { 224, 256, 256 };

        lv_obj_set_style_transform_scale_x(
            label, scales[font_size], 0);
        lv_obj_set_style_transform_scale_y(
            label, scales[font_size], 0);
        lv_obj_set_style_transform_pivot_x(label, 0, 0);
        lv_obj_set_style_transform_pivot_y(label, 0, 0);
        if(font_size == 0) {
            lv_obj_set_width(label, 343);
            lv_obj_set_height(label, toolbar_visible
                ? CRAZYPOD_READER_SMALL_TEXT_HEIGHT : 224);
        }
    }

    if(!toolbar_visible)
        return;
    toolbar = crazypod_ui_widget_box(
        page, 0, CRAZYPOD_READER_TOOLBAR_Y, 320, 34, 0,
        theme == 3 ? 0xFFFFFF : 0x000000,
        theme == 3 ? 24 : 15);
    label = crazypod_ui_widget_label(toolbar, LV_SYMBOL_LEFT,
                       &lv_font_montserrat_16,
                       ink_color, 230);
    lv_obj_set_pos(label, 47, 6);
    label = crazypod_ui_widget_label(
        toolbar,
        LV_SYMBOL_LIST,
        &lv_font_montserrat_16,
        ink_color, 230);
    lv_obj_set_pos(label, 151, 6);
    label = crazypod_ui_widget_label(toolbar, LV_SYMBOL_RIGHT,
                       &lv_font_montserrat_16,
                       ink_color, 230);
    lv_obj_set_pos(label, 255, 6);
    snprintf(progress, sizeof(progress), "%u%%", percent);
    /* The shared widget layer renders montserrat_8 text at
     * 12 px, so y=23 overflowed the 34 px toolbar and the
     * percent was clipped; 115 opacity was also only about
     * 2.4:1 on the light page themes. */
    label = crazypod_ui_widget_label(toolbar, progress, &lv_font_montserrat_8,
                       ink_color, 230);
    lv_obj_set_width(label, 42);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(label, 139, 19);
}

/* Copy at most capacity-1 bytes without splitting a UTF-8
 * sequence (a byte-count precision such as %.60s can cut a
 * CJK character in half and render as garbage), marking a
 * truncated value with an ellipsis. */
static void copy_truncated(char *dst, size_t capacity,
                           const char *src)
{
    size_t length;
    size_t cut;

    if(capacity < 4)
        return;
    if(src == NULL)
        src = "";
    length = strlen(src);
    if(length < capacity) {
        memcpy(dst, src, length + 1);
        return;
    }
    cut = capacity - 4; /* room for "..." and the NUL */
    while(cut > 0 &&
          ((unsigned char)src[cut] & 0xC0u) == 0x80u)
        --cut;
    memcpy(dst, src, cut);
    memcpy(dst + cut, "...", 4);
}

void crazypod_books_screen_render_stats(lv_obj_t *content)
{
    lv_obj_t *label;
    lv_obj_t *panel;
    char text[160];

    label = crazypod_ui_widget_label(content, CP_TR("READING STATS"),
                       &lv_font_montserrat_16,
                       books_ink(), LV_OPA_COVER);
    lv_obj_set_pos(label, 14, 43);
    panel = crazypod_ui_widget_box(content, 14, 74, 292, 126, 10,
                     books_panel(), LV_OPA_COVER);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_border_color(
        panel, lv_color_hex(books_panel_border()), 0);
    lv_obj_set_style_border_opa(panel, LV_OPA_COVER, 0);
    snprintf(text, sizeof(text),
             CP_FMT("%d books\n%d recently opened\n%d favorites\n\n"
                    "Progress is stored on this iPod."),
             crazypod_books_count(),
             crazypod_books_recent_count(),
             crazypod_books_favorite_count());
    label = crazypod_ui_widget_label(panel, text, CRAZYPOD_BOOKS_FONT,
                       books_ink(), LV_OPA_COVER);
    lv_obj_set_pos(label, 14, 13);
    lv_obj_set_width(label, 264);
    lv_obj_set_style_text_line_space(label, 4, 0);
}

void crazypod_books_screen_render_info(lv_obj_t *content,
                                       int book_index)
{
    const struct crazypod_book *book;
    lv_obj_t *label;
    lv_obj_t *panel;
    char text[256];
    char title[61];
    char author[61];
    char path[81];
    const char *format;

    crazypod_book_probe(book_index);
    book = crazypod_book_get(book_index);
    format = book == NULL ? "" :
        book->format == CRAZYPOD_BOOK_TXT ? CP_TR("TXT") :
        book->format == CRAZYPOD_BOOK_MARKDOWN ? CP_TR("Markdown") : CP_TR("EPUB");

    label = crazypod_ui_widget_label(content, CP_TR("BOOK INFO"),
                       &lv_font_montserrat_16,
                       books_ink(), LV_OPA_COVER);
    lv_obj_set_pos(label, 14, 43);
    panel = crazypod_ui_widget_box(content, 14, 74, 292, 144, 10,
                     books_panel(), LV_OPA_COVER);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_border_color(
        panel, lv_color_hex(books_panel_border()), 0);
    lv_obj_set_style_border_opa(panel, LV_OPA_COVER, 0);
    copy_truncated(title, sizeof(title),
                   book != NULL ? book->title
                                : CP_FMT("Missing Book"));
    copy_truncated(author, sizeof(author),
                   book != NULL ? book->author : "");
    copy_truncated(path, sizeof(path),
                   book != NULL ? book->path : "");
    snprintf(text, sizeof(text),
             CP_FMT("%.60s\n%s%.60s%s\n%.8s · %lu KB\n\n%.80s"),
             title,
             book != NULL && book->author[0] != '\0' ? CP_FMT("by ") : "",
             author,
             book != NULL && book->author[0] != '\0' ? "" : CP_FMT("Unknown author"),
             format,
             (unsigned long)(book != NULL ? book->size / 1024u : 0),
             path);
    label = crazypod_ui_widget_label(panel, text, CRAZYPOD_BOOKS_FONT,
                       books_ink(), LV_OPA_COVER);
    lv_obj_set_pos(label, 12, 10);
    lv_obj_set_width(label, 268);
    lv_obj_set_height(label, 124);
    lv_obj_set_style_text_line_space(label, 3, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
}
