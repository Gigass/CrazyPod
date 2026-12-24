#include "config.h"

#include <string.h>

#include "crazypod_books_text.h"

/* Line capacity in 1/16 px of 14 px-font advance,
 * mirroring paginate_text in crazypod_books.c. */
static int line_capacity_units(int font_size)
{
    return (font_size <= 0 ? 339 :
            font_size >= 2 ? 259 : 296) * 16;
}

/* The heading renders one size step up (or with
 * letter spacing at the large size), so it must
 * fit the 300 px column at that larger size. */
static int heading_capacity_units(int font_size)
{
    return (font_size <= 0 ? 296 :
            font_size >= 2 ? 250 : 259) * 16;
}

static size_t utf8_bytes(const char *text, size_t length,
                         size_t at, uint32_t *codepoint)
{
    unsigned char value = (unsigned char)text[at];

    if(value < 0x80) {
        *codepoint = value;
        return 1;
    }
    if((value & 0xe0) == 0xc0 && at + 1 < length) {
        *codepoint = ((value & 0x1f) << 6) |
            ((unsigned char)text[at + 1] & 0x3f);
        return 2;
    }
    if((value & 0xf0) == 0xe0 && at + 2 < length) {
        *codepoint = ((value & 0x0f) << 12) |
            (((unsigned char)text[at + 1] & 0x3f) << 6) |
            ((unsigned char)text[at + 2] & 0x3f);
        return 3;
    }
    if((value & 0xf8) == 0xf0 && at + 3 < length) {
        *codepoint = 0x10000;
        return 4;
    }
    *codepoint = 0x10000;
    return 1;
}

/* Advance in 1/16 px, mirroring
 * reader_character_advance in crazypod_books.c.
 * ASCII letters and digits use a flat average
 * here and mark the count inexact. */
static int character_units(uint32_t codepoint, bool *exact)
{
    if(codepoint < 0x80) {
        if((codepoint >= '0' && codepoint <= '9') ||
           (codepoint >= 'A' && codepoint <= 'Z') ||
           (codepoint >= 'a' && codepoint <= 'z'))
            *exact = false;
        return codepoint == ' ' ? 75 : 128;
    }
    if(codepoint >= 0x1100)
        return 224; /* full-width: 14 px */
    if(codepoint < 0x250)
        return 128; /* accented Latin */
    return 160;
}

unsigned crazypod_books_text_chapter_number(
    uint32_t progress, uint32_t chapter_stride)
{
    if(chapter_stride == 0)
        return 1;
    return (unsigned)(progress / chapter_stride) + 1u;
}

int crazypod_books_text_visual_lines(
    const char *text, size_t length, int font_size,
    bool *exact)
{
    int capacity = line_capacity_units(font_size);
    int lines = 1;
    int line_units = 0;
    size_t at = 0;
    bool precise = true;

    if(text == NULL || length == 0) {
        if(exact != NULL)
            *exact = true;
        return 0;
    }
    while(at < length) {
        uint32_t codepoint;
        size_t bytes;
        int units;

        if(text[at] == '\n') {
            ++lines;
            line_units = 0;
            ++at;
            continue;
        }
        if(text[at] == '\r') {
            ++at;
            continue;
        }
        bytes = utf8_bytes(text, length, at, &codepoint);
        units = character_units(codepoint, &precise);
        if(line_units + units > capacity) {
            ++lines;
            line_units = 0;
        }
        line_units += units;
        at += bytes;
    }
    /* A trailing newline ends the last line instead
     * of starting a new slot. */
    if(length > 0 && text[length - 1] == '\n' && lines > 1)
        --lines;
    if(exact != NULL)
        *exact = precise;
    return lines;
}

static bool line_is_indented(const char *line, size_t length)
{
    /* Paragraphs carry two U+3000 ideographic
     * spaces; block quotes carry more. */
    return length >= 3 &&
        memcmp(line, "\xe3\x80\x80", 3) == 0;
}

static bool line_is_placeholder(const char *line,
                                size_t length)
{
    return length >= 4 &&
        memcmp(line, "[\xe5\x9b\xbe", 4) == 0;
}

static bool line_is_blank(const char *line, size_t length)
{
    size_t at;

    for(at = 0; at < length; ++at) {
        if(line[at] != ' ' && line[at] != '\t' &&
           line[at] != '\r')
            return false;
    }
    return true;
}

/* "第X章", "第X节", "第X回" near the line start, or
 * an ASCII "Chapter N" / "CHAPTER N". */
static bool line_is_chapter_pattern(const char *line,
                                    size_t length)
{
    size_t at;

    if(length >= 7 &&
       (memcmp(line, "Chapter ", 8) == 0 ||
        memcmp(line, "CHAPTER ", 8) == 0))
        return true;
    if(length < 6 ||
       memcmp(line, "\xe7\xac\xac", 3) != 0)
        return false;
    for(at = 3; at + 3 <= length && at <= 15; at += 3) {
        if(memcmp(line + at, "\xe7\xab\xa0", 3) == 0 ||
           memcmp(line + at, "\xe8\x8a\x82", 3) == 0 ||
           memcmp(line + at, "\xe5\x9b\x9e", 3) == 0)
            return true;
    }
    return false;
}

static bool line_ends_sentence(const char *line,
                               size_t length)
{
    static const char *const endings[] = {
        "\xe3\x80\x82", /* 。 */
        "\xef\xbc\x81", /* ！ */
        "\xef\xbc\x9f", /* ？ */
        "\xef\xbc\x9b", /* ； */
        "\xef\xbc\x8c", /* ， */
        "\xe3\x80\x81", /* 、 */
    };
    size_t i;
    char last;

    if(length == 0)
        return false;
    for(i = 0; i < sizeof(endings) / sizeof(endings[0]);
        ++i) {
        if(length >= 3 &&
           memcmp(line + length - 3, endings[i], 3) == 0)
            return true;
    }
    last = line[length - 1];
    return last == '.' || last == '!' || last == '?' ||
        last == ';' || last == ',';
}

static int line_units(const char *line, size_t length)
{
    int units = 0;
    size_t at = 0;
    bool exact = true;

    while(at < length) {
        uint32_t codepoint;
        size_t bytes = utf8_bytes(line, length, at,
                                  &codepoint);

        units += character_units(codepoint, &exact);
        at += bytes;
    }
    return units;
}

/* The line after `at` (a newline offset), as a span. */
static bool next_line(const char *text, size_t total,
                      size_t at, size_t *start,
                      size_t *length)
{
    size_t begin = at + 1;
    size_t end = begin;

    if(begin > total)
        return false;
    while(end < total && text[end] != '\n')
        ++end;
    *start = begin;
    *length = end - begin;
    return true;
}

bool crazypod_books_text_find_heading(
    const char *text, int font_size,
    struct crazypod_book_heading *heading)
{
    size_t total;
    size_t at = 0;
    bool previous_blank = true; /* page start */

    if(heading == NULL)
        return false;
    memset(heading, 0, sizeof(*heading));
    if(text == NULL || text[0] == '\0')
        return false;
    total = strlen(text);
    while(at <= total) {
        size_t end = at;
        size_t start;
        size_t length;
        bool pattern;
        bool followed;

        while(end < total && text[end] != '\n')
            ++end;
        start = at;
        /* Markdown heading marks are stripped by
         * pagination, leaving a leading space. */
        while(start < end &&
              (text[start] == ' ' || text[start] == '\t'))
            ++start;
        length = end - start;
        pattern = line_is_chapter_pattern(text + start,
                                          length);
        if(length > 0 && previous_blank &&
           !line_is_indented(text + start, length) &&
           !line_is_placeholder(text + start, length) &&
           length <= 60 &&
           line_units(text + start, length) <=
               heading_capacity_units(font_size) &&
           (pattern ||
            !line_ends_sentence(text + start, length))) {
            size_t follow_start;
            size_t follow_length;

            followed = end >= total;
            if(!followed &&
               next_line(text, total, end, &follow_start,
                         &follow_length)) {
                if(line_is_indented(text + follow_start,
                                    follow_length) ||
                   line_is_placeholder(text + follow_start,
                                       follow_length) ||
                   follow_start + follow_length >= total)
                    followed = true;
                else if(line_is_blank(text + follow_start,
                                      follow_length)) {
                    size_t after_start;
                    size_t after_length;

                    followed = follow_start +
                            follow_length >= total ||
                        (next_line(text, total,
                                   follow_start +
                                       follow_length,
                                   &after_start,
                                   &after_length) &&
                         (line_is_indented(
                              text + after_start,
                              after_length) ||
                          line_is_placeholder(
                              text + after_start,
                              after_length) ||
                          pattern));
                }
                else if(pattern)
                    followed = true;
            }
            if(followed) {
                bool exact = true;
                int lines_before =
                    crazypod_books_text_visual_lines(
                        text, at, font_size, &exact);

                /* A heading at the page top needs no
                 * line count; deeper in, only exact
                 * counts may position what follows. */
                if(at == 0 || exact ||
                   line_is_blank(text, at)) {
                    heading->present = true;
                    heading->start = start;
                    heading->end = end;
                    heading->lines_before = lines_before;
                    heading->blank_before = at > 0;
                    return true;
                }
                return false;
            }
        }
        if(end >= total)
            break;
        previous_blank = line_is_blank(text + at, end - at);
        at = end + 1;
    }
    return false;
}

size_t crazypod_books_text_caption_length(const char *text)
{
    size_t total;
    size_t start = 0;
    size_t end;
    size_t follow_start;
    size_t follow_length;

    if(text == NULL || text[0] == '\0')
        return 0;
    total = strlen(text);
    /* Extraction leaves a paragraph break between
     * the placeholder and the figcaption; the
     * returned length includes it so the caller can
     * wrap the whole prefix. */
    while(start < total &&
          (text[start] == '\n' || text[start] == '\r'))
        ++start;
    end = start;
    while(end < total && text[end] != '\n')
        ++end;
    if(end == start || end - start > 72 ||
       line_is_indented(text + start, end - start) ||
       line_is_placeholder(text + start, end - start) ||
       line_is_blank(text + start, end - start))
        return 0;
    if(end >= total)
        return end;
    if(!next_line(text, total, end, &follow_start,
                  &follow_length))
        return end;
    if(line_is_indented(text + follow_start,
                        follow_length) ||
       line_is_blank(text + follow_start, follow_length) ||
       line_is_placeholder(text + follow_start,
                           follow_length) ||
       follow_start + follow_length >= total)
        return end;
    return 0;
}

bool crazypod_books_text_split_heading(
    const char *text, int font_size,
    char *before, size_t before_capacity,
    char *heading_text, size_t heading_capacity,
    char *after, size_t after_capacity,
    struct crazypod_book_heading *heading)
{
    size_t after_start;
    size_t heading_length;

    if(!crazypod_books_text_find_heading(
           text, font_size, heading))
        return false;
    after_start = heading->end +
        (text[heading->end] == '\n' ? 1 : 0);
    heading_length = heading->end - heading->start;
    if(heading->start >= before_capacity ||
       heading_length >= heading_capacity ||
       strlen(text + after_start) >= after_capacity)
        return false;
    memcpy(before, text, heading->start);
    before[heading->start] = '\0';
    memcpy(heading_text, text + heading->start,
           heading_length);
    heading_text[heading_length] = '\0';
    memcpy(after, text + after_start,
           strlen(text + after_start) + 1);
    return true;
}

bool crazypod_books_text_is_blank(const char *text)
{
    size_t at;

    if(text == NULL)
        return true;
    for(at = 0; text[at] != '\0'; ++at) {
        if(text[at] != '\n' && text[at] != ' ' &&
           text[at] != '\t' && text[at] != '\r')
            return false;
    }
    return true;
}

uint32_t crazypod_books_text_caption_color(
    uint32_t ink_color, uint32_t page_color)
{
    uint32_t result = 0;
    int shift;

    for(shift = 16; shift >= 0; shift -= 8) {
        uint32_t ink = (ink_color >> shift) & 0xFFu;
        uint32_t page = (page_color >> shift) & 0xFFu;
        uint32_t channel =
            (ink * 82u + page * 18u) / 100u;

        result |= channel << shift;
    }
    return result;
}

bool crazypod_books_text_split_caption(
    const char *text,
    char *caption, size_t caption_capacity,
    char *rest, size_t rest_capacity,
    int *blank_lines)
{
    size_t length =
        crazypod_books_text_caption_length(text);
    size_t start = 0;
    size_t rest_length;
    int blanks = 0;

    if(length == 0)
        return false;
    while(start < length &&
          (text[start] == '\n' || text[start] == '\r')) {
        if(text[start] == '\n')
            ++blanks;
        ++start;
    }
    if(length - start + 1 > caption_capacity)
        return false;
    /* The caption line's own newline is not a
     * blank line before the body. */
    if(text[length] == '\n')
        ++length;
    rest_length = strlen(text + length);
    if(rest_length + 1 > rest_capacity)
        return false;
    memcpy(caption, text + start, length - start);
    caption[length - start] = '\0';
    memcpy(rest, text + length, rest_length + 1);
    if(blank_lines != NULL)
        *blank_lines = blanks;
    return true;
}
