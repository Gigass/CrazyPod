#include "config.h"

#include "../../../crazypod_l10n.h"

#include <stdio.h>
#include <string.h>

#include "lvgl.h"

#include "../../../crazypod_books.h"
#include "../../presentation/crazypod_ui_widgets.h"
#include "crazypod_books_screen.h"
#include "crazypod_books_text.h"

#define CRAZYPOD_BOOKS_FONT (&lv_font_source_han_sans_sc_14_cjk)
#define CRAZYPOD_BOOKS_INK 0x141418
/* Light panel on the white page: dark text stays at full
 * contrast instead of white text on a dark card. */
#define CRAZYPOD_BOOKS_PANEL 0xF2F2F5
#define CRAZYPOD_BOOKS_PANEL_BORDER 0xD9D9DE

/* Split page text around the illustration placeholder
 * into the static segment buffers. The placeholder
 * itself ("[图：alt]") is dropped, never rendered:
 * the page shows the image and the figcaption body
 * text that follows it. Returns false when the
 * placeholder does not line up with the text, in
 * which case the caller renders the plain page. */
static char reader_before[2048];
static char reader_after[2048];
/* Heading split segments and the caption-markup
 * copy of the after-image text. */
static char reader_segment[2048];
static char reader_heading_text[80];
static char reader_caption_text[2304];

enum reader_label_style {
    READER_STYLE_BODY = 0,
    READER_STYLE_HEADING,
};

static bool reader_split_image_text(
    const char *page_text,
    const struct crazypod_book_page_image *image)
{
    size_t length = strlen(page_text);
    size_t before = image->text_before;
    size_t placeholder = image->placeholder_len;

    if(before + placeholder > length ||
       before >= sizeof(reader_before) ||
       length - before - placeholder >=
           sizeof(reader_after))
        return false;
    memcpy(reader_before, page_text, before);
    reader_before[before] = '\0';
    memcpy(reader_after, page_text + before + placeholder,
           length - before - placeholder + 1);
    return true;
}

/* Persistent reader surface. A page turn used to delete
 * and recreate the page, its labels and the toolbar,
 * then invalidate the whole 320x240 content. The view
 * below is built once and updated in place: a turn sets
 * the text of the labels that changed (layout of the new
 * page text is unavoidable) and the percent, so LVGL
 * repaints the text column instead of the full screen,
 * and a re-render with nothing changed (bookmark toggle,
 * image service) touches no object at all. The route
 * renderer only takes this path while the surface is
 * still attached; any full render resets it. */
struct reader_label_state {
    int y;
    int height;
    int style;
    bool recolor;
    bool visible;
    bool valid;
};

static struct {
    lv_obj_t *page;
    lv_obj_t *parent;
    /* Before / heading / after-heading / after-image
     * / caption segments; a plain page uses the
     * first three. The caption label is built in
     * the deep caption gray. */
    lv_obj_t *labels[5];
    struct reader_label_state label_state[5];
    lv_obj_t *picture;
    lv_obj_t *placeholder;
    lv_obj_t *toolbar;
    lv_obj_t *percent;
    int theme;
    int font_size;
    bool toolbar_visible;
    bool picture_visible;
    int picture_x;
    int picture_y;
    int picture_width;
    int picture_height;
    const lv_image_dsc_t *picture_src;
    uint32_t picture_offset;
    bool placeholder_visible;
    int placeholder_y;
    int placeholder_height;
    uint32_t ink_color;
} reader_view;

void crazypod_books_screen_reset_reader(void)
{
    memset(&reader_view, 0, sizeof(reader_view));
}

bool crazypod_books_screen_reader_attached(lv_obj_t *parent)
{
    return reader_view.page != NULL &&
        reader_view.parent == parent &&
        lv_obj_get_parent(reader_view.page) == parent;
}

static lv_obj_t *reader_make_label(
    lv_obj_t *page, const lv_font_t *reader_font,
    uint32_t ink_color, int font_size)
{
    static const int scales[] = { 224, 256, 256 };
    lv_obj_t *label = crazypod_ui_widget_label(
        page, "", reader_font, ink_color, LV_OPA_COVER);

    lv_obj_set_pos(label, 10, CRAZYPOD_READER_TEXT_Y);
    lv_obj_set_width(label, font_size == 0 ? 343 : 300);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_transform_scale_x(
        label, scales[font_size], 0);
    lv_obj_set_style_transform_scale_y(
        label, scales[font_size], 0);
    lv_obj_set_style_transform_pivot_x(label, 0, 0);
    lv_obj_set_style_transform_pivot_y(label, 0, 0);
    lv_obj_add_flag(label, LV_OBJ_FLAG_HIDDEN);
    return label;
}

static void reader_build(
    lv_obj_t *content, int theme, int font_size,
    const lv_font_t *reader_font,
    uint32_t page_color, uint32_t ink_color)
{
    lv_obj_t *label;
    int i;

    memset(&reader_view, 0, sizeof(reader_view));
    reader_view.parent = content;
    reader_view.theme = theme;
    reader_view.font_size = font_size;
    reader_view.ink_color = ink_color;
    reader_view.page = crazypod_ui_widget_box(
        content, 0, 0, 320, 240, 0,
        page_color, LV_OPA_COVER);
    for(i = 0; i < 5; ++i)
        reader_view.labels[i] = reader_make_label(
            reader_view.page, reader_font,
            i == 4 ? crazypod_books_text_caption_color(
                         ink_color, page_color)
                   : ink_color,
            font_size);
    reader_view.picture = lv_image_create(reader_view.page);
    lv_obj_add_flag(reader_view.picture, LV_OBJ_FLAG_HIDDEN);
    reader_view.placeholder = crazypod_ui_widget_box(
        reader_view.page, 40, 0,
        CRAZYPOD_READER_IMAGE_MAX_WIDTH,
        CRAZYPOD_READER_IMAGE_MAX_HEIGHT,
        6, ink_color, 10);
    lv_obj_set_style_border_width(
        reader_view.placeholder, 1, 0);
    lv_obj_set_style_border_color(
        reader_view.placeholder, lv_color_hex(ink_color), 0);
    lv_obj_set_style_border_opa(reader_view.placeholder, 70, 0);
    lv_obj_add_flag(
        reader_view.placeholder, LV_OBJ_FLAG_HIDDEN);

    reader_view.toolbar = crazypod_ui_widget_box(
        reader_view.page, 0, CRAZYPOD_READER_TOOLBAR_Y,
        320, 34, 0,
        theme == 3 ? 0xFFFFFF : 0x000000,
        theme == 3 ? 24 : 15);
    /* Hairline so the translucent toolbar reads as a
     * separate surface on the light page themes. */
    crazypod_ui_widget_box(
        reader_view.toolbar, 0, 0, 320, 1, 0,
        ink_color, 36);
    label = crazypod_ui_widget_label(
        reader_view.toolbar, LV_SYMBOL_LEFT,
        &lv_font_montserrat_16, ink_color, 230);
    lv_obj_set_pos(label, 47, 6);
    label = crazypod_ui_widget_label(
        reader_view.toolbar, LV_SYMBOL_LIST,
        &lv_font_montserrat_16, ink_color, 230);
    lv_obj_set_pos(label, 151, 6);
    label = crazypod_ui_widget_label(
        reader_view.toolbar, LV_SYMBOL_RIGHT,
        &lv_font_montserrat_16, ink_color, 230);
    lv_obj_set_pos(label, 255, 6);
    /* The shared widget layer renders montserrat_8 text
     * at 12 px, so y=23 overflowed the 34 px toolbar and
     * the percent was clipped; 115 opacity was also only
     * about 2.4:1 on the light page themes. */
    reader_view.percent = crazypod_ui_widget_label(
        reader_view.toolbar, "", &lv_font_montserrat_8,
        ink_color, 230);
    lv_obj_set_width(reader_view.percent, 42);
    lv_obj_set_style_text_align(
        reader_view.percent, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(reader_view.percent, 139, 19);
    reader_view.toolbar_visible = true;
}

/* Restyle a slot only when its role changes. The
 * heading steps one font size up from the body
 * (small: native 14 px instead of the 224/256
 * scale; medium: the 16 px face; large: already
 * 16 px, so letter spacing carries the step).
 * There is no bold face in the reader fonts, so
 * size plus spacing is the available weight. */
static void reader_apply_style(
    int slot, int style, bool recolor)
{
    lv_obj_t *label = reader_view.labels[slot];
    struct reader_label_state *state =
        &reader_view.label_state[slot];
    int font_size = reader_view.font_size;
    bool heading = style == READER_STYLE_HEADING;
    static const int scales[] = { 224, 256, 256 };
    const lv_font_t *font = heading
        ? (font_size == 0 ? CRAZYPOD_BOOKS_FONT
                          : &lv_font_source_han_sans_sc_16_cjk)
        : (font_size == 2
               ? &lv_font_source_han_sans_sc_16_cjk
               : CRAZYPOD_BOOKS_FONT);
    int scale = heading ? 256 : scales[font_size];

    if(state->valid && state->style == style &&
       state->recolor == recolor)
        return;
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_width(label,
                     heading || font_size != 0 ? 300 : 343);
    lv_obj_set_style_transform_scale_x(label, scale, 0);
    lv_obj_set_style_transform_scale_y(label, scale, 0);
    lv_obj_set_style_text_letter_space(
        label, heading ? 1 : 0, 0);
    lv_label_set_recolor(label, recolor);
    state->style = style;
    state->recolor = recolor;
}

/* Show one text segment in label slot, touching the
 * object only when text or geometry actually changed.
 * A NULL text hides the slot. */
static void reader_apply_label(
    int slot, const char *text, int y, int height,
    int style, bool recolor)
{
    lv_obj_t *label = reader_view.labels[slot];
    struct reader_label_state *state =
        &reader_view.label_state[slot];
    int font_size = reader_view.font_size;

    if(text == NULL) {
        if(!state->valid || state->visible)
            lv_obj_add_flag(label, LV_OBJ_FLAG_HIDDEN);
        state->visible = false;
        state->valid = true;
        return;
    }
    reader_apply_style(slot, style, recolor);
    if(!state->valid || !state->visible)
        lv_obj_remove_flag(label, LV_OBJ_FLAG_HIDDEN);
    if(strcmp(lv_label_get_text(label),
              crazypod_l10n_text(text)) != 0)
        CP_LV_LABEL_SET_TEXT(label, text);
    if(!state->valid || state->y != y)
        lv_obj_set_y(label, y);
    if(!state->valid || state->height != height)
        lv_obj_set_height(label,
            font_size == 0 && style == READER_STYLE_BODY
                ? height * 256 / 224 : height);
    state->y = y;
    state->height = height;
    state->visible = true;
    state->valid = true;
}

/* Heading segment geometry: the heading keeps its
 * paginated line slot, borrowing half of the blank
 * line in front of it (when there is one) as extra
 * space above, so following text never moves. */
static int reader_heading_y(
    const struct crazypod_book_heading *heading,
    int line_height)
{
    int y = CRAZYPOD_READER_TEXT_Y +
        heading->lines_before * line_height;

    if(heading->blank_before)
        y -= line_height / 2;
    return y;
}

void crazypod_books_screen_render_reader(
    lv_obj_t *content, int book_index, uint32_t page_offset,
    const char *page_text,
    const struct crazypod_book_page_image *image,
    const lv_image_dsc_t *image_pixels, bool image_failed,
    uint32_t page_color, uint32_t ink_color,
    bool toolbar_visible)
{
    int theme = crazypod_books_theme();
    int font_size = crazypod_books_font_size();
    const lv_font_t *reader_font = font_size == 2
        ? &lv_font_source_han_sans_sc_16_cjk
        : CRAZYPOD_BOOKS_FONT;
    char progress[24];
    /* Same weighted calculation as the library,
     * Continue and bookmark percents. */
    unsigned percent = (unsigned)
        crazypod_book_progress_percent(
            book_index, page_offset);
    bool has_image = image != NULL && image->present &&
        page_text[0] != '\0' &&
        reader_split_image_text(page_text, image);

    /* Theme/font changes arrive through the reading
     * settings route, whose full render already reset
     * this view; rebuilding here is only a safety net. */
    if(reader_view.page != NULL &&
       (reader_view.parent != content ||
        reader_view.theme != theme ||
        reader_view.font_size != font_size ||
        reader_view.ink_color != ink_color)) {
        if(lv_obj_get_parent(reader_view.page) == content)
            lv_obj_delete(reader_view.page);
        crazypod_books_screen_reset_reader();
    }
    if(reader_view.page == NULL)
        reader_build(content, theme, font_size,
                     reader_font, page_color, ink_color);

    if(!has_image) {
        int line_height =
            crazypod_reader_line_height(font_size);
        struct crazypod_book_heading heading;
        bool split = page_text[0] != '\0' &&
            crazypod_books_text_split_heading(
                page_text, font_size,
                reader_before, sizeof(reader_before),
                reader_heading_text,
                sizeof(reader_heading_text),
                reader_after, sizeof(reader_after),
                &heading);

        if(split) {
            int after_y = CRAZYPOD_READER_TEXT_Y +
                (heading.lines_before + 1) * line_height;
            int bottom = toolbar_visible
                ? CRAZYPOD_READER_TOOLBAR_Y : 232;

            reader_apply_label(
                0,
                crazypod_books_text_is_blank(reader_before)
                    ? NULL : reader_before,
                CRAZYPOD_READER_TEXT_Y,
                heading.lines_before * line_height,
                READER_STYLE_BODY, false);
            reader_apply_label(
                1, reader_heading_text,
                reader_heading_y(&heading, line_height),
                line_height + (heading.blank_before
                    ? line_height / 2 : 0),
                READER_STYLE_HEADING, false);
            reader_apply_label(
                2,
                reader_after[0] != '\0' &&
                        bottom - after_y > 0
                    ? reader_after : NULL,
                after_y, bottom - after_y,
                READER_STYLE_BODY, false);
        }
        else {
            /* Plain text page: the original single
             * label. */
            reader_apply_label(
                0,
                page_text[0] != '\0'
                    ? page_text
                    : CP_TR("Blank page"),
                CRAZYPOD_READER_TEXT_Y,
                toolbar_visible
                    ? CRAZYPOD_READER_TEXT_HEIGHT : 196,
                READER_STYLE_BODY, false);
            reader_apply_label(1, NULL, 0, 0,
                               READER_STYLE_BODY, false);
            reader_apply_label(2, NULL, 0, 0,
                               READER_STYLE_BODY, false);
        }
        reader_apply_label(3, NULL, 0, 0,
                           READER_STYLE_BODY, false);
        reader_apply_label(4, NULL, 0, 0,
                           READER_STYLE_BODY, false);
        if(reader_view.picture_visible) {
            lv_obj_add_flag(
                reader_view.picture, LV_OBJ_FLAG_HIDDEN);
            reader_view.picture_visible = false;
            reader_view.picture_src = NULL;
        }
        if(reader_view.placeholder_visible) {
            lv_obj_add_flag(
                reader_view.placeholder, LV_OBJ_FLAG_HIDDEN);
            reader_view.placeholder_visible = false;
        }
    }
    else {
        int line_height =
            crazypod_reader_line_height(font_size);
        /* The block is the image alone now: no
         * "[图：alt]" line under it, so the
         * figcaption body text starts right below
         * the image. A decode failure drops the
         * block entirely and that text closes up. */
        int block_height = image_failed ? 0 :
            image->block_lines * line_height;
        int image_box_height = block_height;
        int image_y = CRAZYPOD_READER_TEXT_Y +
            image->pre_lines * line_height;
        int after_y = image_y + block_height;
        int after_height = (toolbar_visible
                ? CRAZYPOD_READER_TOOLBAR_Y : 232) - after_y;

        {
            struct crazypod_book_heading heading;
            /* Split a copy: reader_before is the
             * source, reader_segment takes the text
             * after the heading, then reader_before
             * is truncated to the text before it. */
            bool split = reader_before[0] != '\0' &&
                crazypod_books_text_split_heading(
                    reader_before, font_size,
                    reader_segment,
                    sizeof(reader_segment),
                    reader_heading_text,
                    sizeof(reader_heading_text),
                    reader_caption_text,
                    sizeof(reader_caption_text),
                    &heading);

            if(split) {
                int post_y = CRAZYPOD_READER_TEXT_Y +
                    (heading.lines_before + 1) *
                        line_height;

                memcpy(reader_segment, reader_caption_text,
                       strlen(reader_caption_text) + 1);
                reader_before[heading.start] = '\0';
                reader_apply_label(
                    0,
                    crazypod_books_text_is_blank(reader_before)
                        ? NULL : reader_before,
                    CRAZYPOD_READER_TEXT_Y,
                    heading.lines_before * line_height,
                    READER_STYLE_BODY, false);
                reader_apply_label(
                    1, reader_heading_text,
                    reader_heading_y(&heading,
                                     line_height),
                    line_height + (heading.blank_before
                        ? line_height / 2 : 0),
                    READER_STYLE_HEADING, false);
                reader_apply_label(
                    2,
                    reader_segment[0] != '\0' &&
                            image_y - post_y > 0
                        ? reader_segment : NULL,
                    post_y, image_y - post_y,
                    READER_STYLE_BODY, false);
            }
            else {
                reader_apply_label(
                    0,
                    reader_before[0] != '\0'
                        ? reader_before : NULL,
                    CRAZYPOD_READER_TEXT_Y,
                    image->pre_lines * line_height,
                    READER_STYLE_BODY, false);
                reader_apply_label(1, NULL, 0, 0,
                                   READER_STYLE_BODY,
                                   false);
                reader_apply_label(2, NULL, 0, 0,
                                   READER_STYLE_BODY,
                                   false);
            }
        }
        if(image_pixels != NULL) {
            int width = image_pixels->header.w;
            int height = image_pixels->header.h;
            int x = (320 - width) / 2;
            int y = image_y +
                (image_box_height - height) / 2;

            /* Drawn 1:1, never transform-scaled: the
             * decode box fits every font size's block
             * (see CRAZYPOD_READER_IMAGE_MAX_HEIGHT),
             * and LVGL's image transform garbles
             * RGB565 sources in this build. */
            if(reader_view.picture_src != image_pixels ||
               reader_view.picture_offset != image->offset) {
                lv_image_set_src(
                    reader_view.picture, image_pixels);
                reader_view.picture_src = image_pixels;
                reader_view.picture_offset = image->offset;
            }
            if(reader_view.picture_width != width ||
               reader_view.picture_height != height) {
                lv_obj_set_size(
                    reader_view.picture, width, height);
                reader_view.picture_width = width;
                reader_view.picture_height = height;
            }
            if(reader_view.picture_x != x ||
               reader_view.picture_y != y) {
                lv_obj_set_pos(reader_view.picture, x, y);
                reader_view.picture_x = x;
                reader_view.picture_y = y;
            }
            if(!reader_view.picture_visible) {
                lv_obj_remove_flag(
                    reader_view.picture, LV_OBJ_FLAG_HIDDEN);
                reader_view.picture_visible = true;
            }
            if(reader_view.placeholder_visible) {
                lv_obj_add_flag(
                    reader_view.placeholder,
                    LV_OBJ_FLAG_HIDDEN);
                reader_view.placeholder_visible = false;
            }
        }
        else if(image_failed) {
            /* Decode failed: no image, no placeholder
             * box, no "[图：alt]" text. */
            if(reader_view.placeholder_visible) {
                lv_obj_add_flag(
                    reader_view.placeholder,
                    LV_OBJ_FLAG_HIDDEN);
                reader_view.placeholder_visible = false;
            }
            if(reader_view.picture_visible) {
                lv_obj_add_flag(
                    reader_view.picture, LV_OBJ_FLAG_HIDDEN);
                reader_view.picture_visible = false;
                reader_view.picture_src = NULL;
            }
        }
        else {
            /* Loading: hold the exact centered
             * 240x80 box so the following text does
             * not move when the image lands. */
            int y = image_y + (image_box_height -
                CRAZYPOD_READER_IMAGE_MAX_HEIGHT) / 2;

            if(reader_view.placeholder_y != y) {
                lv_obj_set_y(reader_view.placeholder, y);
                reader_view.placeholder_y = y;
            }
            if(!reader_view.placeholder_visible) {
                lv_obj_remove_flag(
                    reader_view.placeholder,
                    LV_OBJ_FLAG_HIDDEN);
                reader_view.placeholder_visible = true;
            }
            if(reader_view.picture_visible) {
                lv_obj_add_flag(
                    reader_view.picture, LV_OBJ_FLAG_HIDDEN);
                reader_view.picture_visible = false;
                reader_view.picture_src = NULL;
            }
        }
        {
            /* Caption in its own deep-gray label,
             * body below it in the after-image slot;
             * no caption means the whole text is
             * body, exactly as before. */
            int blanks = 0;
            bool has_caption =
                reader_after[0] != '\0' &&
                after_height > 0 &&
                crazypod_books_text_split_caption(
                    reader_after,
                    reader_caption_text,
                    sizeof(reader_caption_text),
                    reader_segment,
                    sizeof(reader_segment), &blanks);

            if(has_caption) {
                int caption_y = after_y +
                    blanks * line_height;
                int caption_lines =
                    crazypod_books_text_visual_lines(
                        reader_caption_text,
                        strlen(reader_caption_text),
                        font_size, NULL);
                int rest_y = caption_y +
                    caption_lines * line_height;

                reader_apply_label(
                    4, reader_caption_text, caption_y,
                    caption_lines * line_height,
                    READER_STYLE_BODY, false);
                reader_apply_label(
                    3,
                    reader_segment[0] != '\0' &&
                            after_y + after_height -
                                    rest_y > 0
                        ? reader_segment : NULL,
                    rest_y,
                    after_y + after_height - rest_y,
                    READER_STYLE_BODY, false);
            }
            else {
                reader_apply_label(
                    4, NULL, 0, 0,
                    READER_STYLE_BODY, false);
                reader_apply_label(
                    3,
                    reader_after[0] != '\0' &&
                            after_height > 0
                        ? reader_after : NULL,
                    after_y, after_height,
                    READER_STYLE_BODY, false);
            }
        }
    }

    if(reader_view.toolbar_visible != toolbar_visible) {
        if(toolbar_visible)
            lv_obj_remove_flag(
                reader_view.toolbar, LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(
                reader_view.toolbar, LV_OBJ_FLAG_HIDDEN);
        reader_view.toolbar_visible = toolbar_visible;
    }
    if(toolbar_visible) {
        snprintf(progress, sizeof(progress), "%u%%", percent);
        if(strcmp(lv_label_get_text(reader_view.percent),
                  progress) != 0)
            CP_LV_LABEL_SET_TEXT(
                reader_view.percent, progress);
    }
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
    char title[41];
    char author[41];
    char path[61];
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
