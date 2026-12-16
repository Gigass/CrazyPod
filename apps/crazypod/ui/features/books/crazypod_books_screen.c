#include "config.h"

#include "../../../crazypod_l10n.h"

#include <stdio.h>
#include <string.h>

#include "lvgl.h"

#include "../../../crazypod_books.h"
#include "../../presentation/crazypod_ui_widgets.h"
#include "crazypod_books_screen.h"

#define CRAZYPOD_BOOKS_FONT (&lv_font_source_han_sans_sc_14_cjk)
#define CRAZYPOD_BOOKS_INK 0x141418
/* Light panel on the white page: dark text stays at full
 * contrast instead of white text on a dark card. */
#define CRAZYPOD_BOOKS_PANEL 0xF2F2F5
#define CRAZYPOD_BOOKS_PANEL_BORDER 0xD9D9DE

/* One reader text label at a visual y/height inside
 * the text column, with the small font's inverse
 * scale so its unscaled box covers the same area. */
static void reader_label(
    lv_obj_t *page, const char *text,
    const lv_font_t *reader_font, uint32_t ink_color,
    int font_size, int y, int height, bool caption)
{
    static const int scales[] = { 224, 256, 256 };
    lv_obj_t *label = crazypod_ui_widget_label(
        page, text, reader_font, ink_color, LV_OPA_COVER);

    lv_obj_set_pos(label, 10, y);
    lv_obj_set_width(label, font_size == 0 ? 343 : 300);
    lv_obj_set_height(label, font_size == 0
        ? height * 256 / 224 : height);
    lv_label_set_long_mode(label, caption
        ? LV_LABEL_LONG_MODE_DOTS
        : LV_LABEL_LONG_MODE_WRAP);
    if(caption)
        lv_obj_set_style_text_align(
            label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_transform_scale_x(
        label, scales[font_size], 0);
    lv_obj_set_style_transform_scale_y(
        label, scales[font_size], 0);
    lv_obj_set_style_transform_pivot_x(label, 0, 0);
    lv_obj_set_style_transform_pivot_y(label, 0, 0);
}

/* Split page text around the illustration placeholder
 * into the static segment buffers. Returns false when
 * the placeholder does not line up with the text, in
 * which case the caller renders the plain page. */
static char reader_before[2048];
static char reader_caption[128];
static char reader_after[2048];

static bool reader_split_image_text(
    const char *page_text,
    const struct crazypod_book_page_image *image)
{
    size_t length = strlen(page_text);
    size_t before = image->text_before;
    size_t caption = image->placeholder_len;

    if(before + caption > length ||
       caption >= sizeof(reader_caption))
        return false;
    memcpy(reader_before, page_text, before);
    reader_before[before] = '\0';
    memcpy(reader_caption, page_text + before, caption);
    reader_caption[caption] = '\0';
    memcpy(reader_after, page_text + before + caption,
           length - before - caption + 1);
    return true;
}

void crazypod_books_screen_render_reader(
    lv_obj_t *content, int book_index, uint32_t page_offset,
    const char *page_text,
    const struct crazypod_book_page_image *image,
    const lv_image_dsc_t *image_pixels,
    uint32_t page_color, uint32_t ink_color,
    bool toolbar_visible)
{
    int theme = crazypod_books_theme();
    int font_size = crazypod_books_font_size();
    const lv_font_t *reader_font = font_size == 2
        ? &lv_font_source_han_sans_sc_16_cjk
        : CRAZYPOD_BOOKS_FONT;
    lv_obj_t *page;
    lv_obj_t *toolbar;
    lv_obj_t *label;
    char progress[24];
    /* Same weighted calculation as the library,
     * Continue and bookmark percents. */
    unsigned percent = (unsigned)
        crazypod_book_progress_percent(
            book_index, page_offset);
    bool has_image = image != NULL && image->present &&
        page_text[0] != '\0' &&
        reader_split_image_text(page_text, image);

    page = crazypod_ui_widget_box(content, 0, 0, 320, 240, 0,
                    page_color, LV_OPA_COVER);
    if(!has_image) {
        /* Plain text page: the original single label. */
        reader_label(
            page,
            page_text[0] != '\0'
                ? page_text
                : CP_TR("This book could not be decoded."),
            reader_font, ink_color, font_size,
            CRAZYPOD_READER_TEXT_Y,
            toolbar_visible
                ? CRAZYPOD_READER_TEXT_HEIGHT : 196,
            false);
    }
    else {
        int line_height =
            crazypod_reader_line_height(font_size);
        int block_height = image->block_lines * line_height;
        int image_box_height = block_height - line_height;
        int image_y = CRAZYPOD_READER_TEXT_Y +
            image->pre_lines * line_height;
        int caption_y = image_y + image_box_height;
        int after_y = caption_y + line_height;
        int after_height = (toolbar_visible
                ? CRAZYPOD_READER_TOOLBAR_Y : 232) - after_y;

        if(reader_before[0] != '\0')
            reader_label(
                page, reader_before, reader_font,
                ink_color, font_size,
                CRAZYPOD_READER_TEXT_Y,
                image->pre_lines * line_height, false);
        if(image_pixels != NULL) {
            lv_obj_t *picture = lv_image_create(page);
            int width = image_pixels->header.w;
            int height = image_pixels->header.h;

            /* Drawn 1:1, never transform-scaled: the
             * decode box fits every font size's block
             * (see CRAZYPOD_READER_IMAGE_MAX_HEIGHT),
             * and LVGL's image transform garbles
             * RGB565 sources in this build. */
            lv_image_set_src(picture, image_pixels);
            lv_obj_set_size(picture, width, height);
            lv_obj_set_pos(
                picture,
                (320 - width) / 2,
                image_y + (image_box_height - height) / 2);
        }
        else {
            /* Loading or failed: hold the exact
             * centered 240x80 box so the caption and
             * following text do not move when the
             * image lands. */
            lv_obj_t *box = crazypod_ui_widget_box(
                page, 40,
                image_y + (image_box_height -
                    CRAZYPOD_READER_IMAGE_MAX_HEIGHT) / 2,
                CRAZYPOD_READER_IMAGE_MAX_WIDTH,
                CRAZYPOD_READER_IMAGE_MAX_HEIGHT,
                4, ink_color, 10);

            lv_obj_set_style_border_width(box, 1, 0);
            lv_obj_set_style_border_color(
                box, lv_color_hex(ink_color), 0);
            lv_obj_set_style_border_opa(box, 70, 0);
        }
        reader_label(page, reader_caption, reader_font,
                     ink_color, font_size, caption_y,
                     line_height, true);
        if(reader_after[0] != '\0' && after_height > 0)
            reader_label(page, reader_after, reader_font,
                         ink_color, font_size, after_y,
                         after_height, false);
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
                       CRAZYPOD_BOOKS_INK, LV_OPA_COVER);
    lv_obj_set_pos(label, 14, 43);
    panel = crazypod_ui_widget_box(content, 14, 74, 292, 126, 10,
                     CRAZYPOD_BOOKS_PANEL, LV_OPA_COVER);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_border_color(
        panel, lv_color_hex(CRAZYPOD_BOOKS_PANEL_BORDER), 0);
    lv_obj_set_style_border_opa(panel, LV_OPA_COVER, 0);
    snprintf(text, sizeof(text),
             CP_FMT("%d books\n%d recently opened\n%d favorites\n\n"
                    "Progress is stored on this iPod."),
             crazypod_books_count(),
             crazypod_books_recent_count(),
             crazypod_books_favorite_count());
    label = crazypod_ui_widget_label(panel, text, CRAZYPOD_BOOKS_FONT,
                       CRAZYPOD_BOOKS_INK, LV_OPA_COVER);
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

    /* Probe is deferred by the feature; show what is
     * already known and re-render when it lands. */
    book = crazypod_book_get(book_index);
    format = book == NULL ? "" :
        book->format == CRAZYPOD_BOOK_TXT ? CP_TR("TXT") :
        book->format == CRAZYPOD_BOOK_MARKDOWN ? CP_TR("Markdown") : CP_TR("EPUB");

    label = crazypod_ui_widget_label(content, CP_TR("BOOK INFO"),
                       &lv_font_montserrat_16,
                       CRAZYPOD_BOOKS_INK, LV_OPA_COVER);
    lv_obj_set_pos(label, 14, 43);
    panel = crazypod_ui_widget_box(content, 14, 74, 292, 144, 10,
                     CRAZYPOD_BOOKS_PANEL, LV_OPA_COVER);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_border_color(
        panel, lv_color_hex(CRAZYPOD_BOOKS_PANEL_BORDER), 0);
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
                       CRAZYPOD_BOOKS_INK, LV_OPA_COVER);
    lv_obj_set_pos(label, 12, 10);
    lv_obj_set_width(label, 268);
    lv_obj_set_height(label, 124);
    lv_obj_set_style_text_line_space(label, 3, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
}
