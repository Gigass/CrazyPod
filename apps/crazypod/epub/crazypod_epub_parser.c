#include "config.h"

#ifdef IPOD_6G

#include <stdio.h>
#include <string.h>

#include "file.h"

#include "crazypod_epub_parser.h"

bool crazypod_epub_join_path(
    char *output, size_t size, const char *left, const char *right)
{
    int result;

    if(left[0] == '\0')
        result = snprintf(output, size, "%s", right);
    else
        result = snprintf(output, size, "%s/%s", left, right);
    return result > 0 && (size_t)result < size;
}

int crazypod_epub_ascii_lower(int value)
{
    return value >= 'A' && value <= 'Z'
        ? value - 'A' + 'a' : value;
}

bool crazypod_epub_ascii_equal(const char *left, const char *right)
{
    while(*left != '\0' && *right != '\0') {
        if(crazypod_epub_ascii_lower((unsigned char)*left) !=
           crazypod_epub_ascii_lower((unsigned char)*right))
            return false;
        ++left;
        ++right;
    }
    return *left == '\0' && *right == '\0';
}

static bool xml_name_character(char value)
{
    return (value >= 'A' && value <= 'Z') ||
           (value >= 'a' && value <= 'z') ||
           (value >= '0' && value <= '9') ||
           value == '_' || value == '-' || value == '.';
}

const char *crazypod_epub_find_start_tag(
    const char *cursor, const char *local_name)
{
    size_t wanted = strlen(local_name);

    while((cursor = strchr(cursor, '<')) != NULL) {
        const char *name = cursor + 1;
        const char *local;
        const char *end;

        if(*name == '/' || *name == '!' || *name == '?') {
            ++cursor;
            continue;
        }
        end = name;
        while(xml_name_character(*end) || *end == ':')
            ++end;
        local = end;
        while(local > name && local[-1] != ':')
            --local;
        if((size_t)(end - local) == wanted) {
            size_t i;
            for(i = 0; i < wanted; ++i) {
                if(crazypod_epub_ascii_lower(
                       (unsigned char)local[i]) !=
                   crazypod_epub_ascii_lower(
                       (unsigned char)local_name[i]))
                    break;
            }
            if(i == wanted)
                return cursor;
        }
        ++cursor;
    }
    return NULL;
}

const char *crazypod_epub_find_tag_end(const char *cursor)
{
    char quote = '\0';

    for(; *cursor != '\0'; ++cursor) {
        if(quote != '\0') {
            if(*cursor == quote)
                quote = '\0';
        }
        else if(*cursor == '"' || *cursor == '\'')
            quote = *cursor;
        else if(*cursor == '>')
            return cursor;
    }
    return NULL;
}

bool crazypod_epub_token_contains(
    const char *tokens, const char *wanted)
{
    size_t wanted_length = strlen(wanted);

    while(*tokens != '\0') {
        const char *end;
        while(*tokens == ' ' || *tokens == '\t' ||
              *tokens == '\r' || *tokens == '\n')
            ++tokens;
        end = tokens;
        while(*end != '\0' && *end != ' ' && *end != '\t' &&
              *end != '\r' && *end != '\n')
            ++end;
        if((size_t)(end - tokens) == wanted_length &&
           strncmp(tokens, wanted, wanted_length) == 0)
            return true;
        tokens = end;
    }
    return false;
}

static int hex_value(char value)
{
    if(value >= '0' && value <= '9')
        return value - '0';
    if(value >= 'a' && value <= 'f')
        return value - 'a' + 10;
    if(value >= 'A' && value <= 'F')
        return value - 'A' + 10;
    return -1;
}

static bool decode_href(char *output, size_t size, const char *href)
{
    size_t used = 0;
    const char *cursor = href;
    const char *colon = strchr(href, ':');
    const char *slash = strchr(href, '/');

    if(colon != NULL && (slash == NULL || colon < slash))
        return false;
    while(*cursor != '\0' && *cursor != '#' && *cursor != '?') {
        int high;
        int low;
        char value = *cursor++;

        if(value == '%' && (high = hex_value(cursor[0])) >= 0 &&
           cursor[1] != '\0' &&
           (low = hex_value(cursor[1])) >= 0) {
            value = (char)((high << 4) | low);
            cursor += 2;
            if(value == '\0')
                return false;
        }
        if(value == '\\')
            value = '/';
        if(used + 1 >= size)
            return false;
        output[used++] = value;
    }
    output[used] = '\0';
    return used > 0;
}

static bool normalize_path(
    char *output, size_t size, const char *input)
{
    const char *cursor = input;
    size_t used = 0;
    bool absolute = *cursor == '/';

    if(absolute) {
        if(size < 2)
            return false;
        output[used++] = '/';
        while(*cursor == '/')
            ++cursor;
    }
    while(*cursor != '\0') {
        const char *end = strchr(cursor, '/');
        size_t length = end != NULL
            ? (size_t)(end - cursor) : strlen(cursor);

        if(length == 0 || (length == 1 && cursor[0] == '.')) {
            /* Nothing. */
        }
        else if(length == 2 && cursor[0] == '.' && cursor[1] == '.') {
            if(used <= (absolute ? 1u : 0u))
                return false;
            if(used > 0 && output[used - 1] == '/')
                --used;
            while(used > (absolute ? 1u : 0u) &&
                  output[used - 1] != '/')
                --used;
        }
        else {
            if(used > 0 && output[used - 1] != '/') {
                if(used + 1 >= size)
                    return false;
                output[used++] = '/';
            }
            if(used + length >= size)
                return false;
            memcpy(output + used, cursor, length);
            used += length;
        }
        if(end == NULL)
            break;
        cursor = end + 1;
        while(*cursor == '/')
            ++cursor;
    }
    if(used == 0)
        return false;
    output[used] = '\0';
    return true;
}

bool crazypod_epub_resolve_href(
    char *output, size_t size, const char *root,
    const char *directory, const char *href)
{
    static char decoded[MAX_PATH];
    static char combined[MAX_PATH * 2];
    static char normalized[MAX_PATH];
    int result;
    size_t root_length = strlen(root);

    if(!decode_href(decoded, sizeof(decoded), href))
        return false;
    if(decoded[0] == '/')
        result = snprintf(
            combined, sizeof(combined), "%s/%s", root, decoded + 1);
    else
        result = snprintf(
            combined, sizeof(combined), "%s/%s", directory, decoded);
    if(result <= 0 || (size_t)result >= sizeof(combined) ||
       !normalize_path(normalized, sizeof(normalized), combined))
        return false;
    if(strncmp(normalized, root, root_length) != 0 ||
       (normalized[root_length] != '\0' &&
        normalized[root_length] != '/'))
        return false;
    result = snprintf(output, size, "%s", normalized);
    return result >= 0 && (size_t)result < size;
}

bool crazypod_epub_extract_attribute(
    const char *start, const char *end, const char *name,
    char *output, size_t size)
{
    const char *cursor = start;
    size_t name_length = strlen(name);

    while(cursor < end) {
        const char *match = NULL;
        const char *scan;
        const char *value;
        char quote;
        size_t length;

        /*
         * Search only inside this tag. An unbounded strstr
         * scanned the rest of a ~76 KB package file for
         * every attribute a manifest item did not have
         * (e.g. properties), which made parsing a
         * complete-series OPF quadratic on device.
         */
        for(scan = cursor; scan + name_length <= end; ++scan) {
            if(memcmp(scan, name, name_length) == 0) {
                match = scan;
                break;
            }
        }
        if(match == NULL)
            return false;
        if(match > start &&
           ((match[-1] >= 'A' && match[-1] <= 'Z') ||
            (match[-1] >= 'a' && match[-1] <= 'z') ||
            match[-1] == '-' || match[-1] == '_')) {
            cursor = match + name_length;
            continue;
        }
        value = match + name_length;
        while(value < end && (*value == ' ' || *value == '\t'))
            ++value;
        if(value >= end || *value != '=') {
            cursor = value;
            continue;
        }
        ++value;
        while(value < end && (*value == ' ' || *value == '\t'))
            ++value;
        if(value >= end || (*value != '"' && *value != '\''))
            return false;
        quote = *value++;
        cursor = value;
        while(cursor < end && *cursor != quote)
            ++cursor;
        if(cursor >= end)
            return false;
        length = (size_t)(cursor - value);
        if(length >= size)
            length = size - 1;
        memcpy(output, value, length);
        output[length] = '\0';
        return true;
    }
    return false;
}

bool crazypod_epub_image_name_supported(const char *path)
{
    const char *slash;
    const char *dot;

    if(path == NULL)
        return false;
    slash = strrchr(path, '/');
    dot = strrchr(path, '.');
    if(dot == NULL || (slash != NULL && dot < slash))
        return false;
    return crazypod_epub_ascii_equal(dot, ".jpg") ||
        crazypod_epub_ascii_equal(dot, ".jpeg") ||
        crazypod_epub_ascii_equal(dot, ".png") ||
        crazypod_epub_ascii_equal(dot, ".bmp");
}

bool crazypod_epub_png_header_interlaced(
    const uint8_t *header, size_t size)
{
    static const uint8_t signature[8] = {
        137, 80, 78, 71, 13, 10, 26, 10
    };

    /* 8 signature + 4 length + 4 "IHDR" + 4 width +
     * 4 height + depth/color/compression/filter, then
     * the interlace byte at offset 28. */
    return header != NULL && size >= 29 &&
        memcmp(header, signature, sizeof(signature)) == 0 &&
        memcmp(header + 12, "IHDR", 4) == 0 &&
        header[28] == 1;
}

/* Case-insensitive substring for ASCII keywords;
 * non-ASCII (Chinese) keywords compare bytewise,
 * which is exact for UTF-8. */
static bool text_contains_keyword(
    const char *text, const char *keyword)
{
    size_t keyword_size = strlen(keyword);
    const char *cursor;

    if(text == NULL || keyword_size == 0)
        return false;
    for(cursor = text; *cursor != '\0'; ++cursor) {
        size_t i = 0;

        while(i < keyword_size && cursor[i] != '\0' &&
              crazypod_epub_ascii_lower(
                  (unsigned char)cursor[i]) ==
                  crazypod_epub_ascii_lower(
                      (unsigned char)keyword[i]))
            ++i;
        if(i == keyword_size)
            return true;
    }
    return false;
}

static bool any_keyword(
    const char *path, const char *alt,
    const char *const *keywords, size_t count)
{
    size_t i;

    for(i = 0; i < count; ++i) {
        if(text_contains_keyword(path, keywords[i]) ||
           text_contains_keyword(alt, keywords[i]))
            return true;
    }
    return false;
}

/* Names that only decoration carries. "chapter"
 * or "title" alone is not here: a chapter-head
 * illustration is real art and must show. */
static const char *const strong_decorative_names[] = {
    "logo", "ornament", "divider", "separator",
    "fleuron", "dingbat", "spacer", "copyright",
    "colophon", "publisher", "decoration",
    "decorative", "chapter-title", "chapter_title",
    "title-image", "title_image", "titlepage",
    "title-page", "title_page", "header-image",
    "header_image", "banner-title", "imprint",
    "\xe5\x88\x86\xe9\x9a\x94", /* 分隔 */
    "\xe8\x8a\xb1\xe8\xbe\xb9", /* 花边 */
    "\xe7\x89\x88\xe6\x9d\x83", /* 版权 */
    "\xe5\x87\xba\xe7\x89\x88\xe7\xa4\xbe", /* 出版社 */
    "\xe8\xa3\x85\xe9\xa5\xb0", /* 装饰 */
    "\xe7\xab\xa0\xe8\x8a\x82\xe6\xa0\x87\xe9\xa2\x98",
    /* 章节标题 */
    "\xe6\xa0\x87\xe9\xa2\x98\xe5\x9b\xbe", /* 标题图 */
    "\xe5\x8d\xb7\xe9\xa6\x96", /* 卷首 */
};

/* A strong name hides regardless of pixel size, so
 * the caller can skip probing (or, for a zip book's
 * PNG, extracting) the image file entirely. */
bool crazypod_epub_image_name_decorative(
    const char *path, const char *alt)
{
    return any_keyword(
        path, alt, strong_decorative_names,
        sizeof(strong_decorative_names) /
            sizeof(strong_decorative_names[0]));
}

bool crazypod_epub_image_decorative(
    const char *path, const char *alt,
    uint32_t offset, int width, int height)
{
    /* Words decoration often carries but art can too;
     * they only hide with supporting geometry or a
     * chapter-head position. */
    static const char *const weak[] = {
        "icon", "bullet", "banner", "header", "title",
        "chapter", "rule", "line",
        "\xe5\x9b\xbe\xe6\xa0\x87", /* 图标 */
        "\xe6\xa0\x87\xe5\xbf\x97", /* 标志 */
        "\xe7\xab\xa0\xe9\xa6\x96", /* 章首 */
        "\xe6\xa8\xaa\xe5\xb9\x85", /* 横幅 */
        "\xe6\xa0\x87\xe9\xa2\x98", /* 标题 */
    };
    /* Words that mark real art. They win over weak
     * keywords and chapter-head position, but not
     * over rule/icon geometry or a strong name. */
    static const char *const art[] = {
        "illustration", "plate", "map", "figure",
        "scene", "portrait",
        "\xe6\x8f\x92\xe5\x9b\xbe", /* 插图 */
        "\xe6\x8f\x92\xe7\x94\xbb", /* 插画 */
        "\xe5\x9c\xb0\xe5\x9b\xbe", /* 地图 */
        "\xe5\x9b\xbe\xe7\x89\x88", /* 图版 */
    };
    bool chapter_head = offset < 800;
    bool known = width > 0 && height > 0;

    if(crazypod_epub_image_name_decorative(path, alt))
        return true;
    if(known) {
        /* A rule or spacer strip, either way round. */
        if((height <= 20 && width >= 4 * height) ||
           (width <= 20 && height >= 4 * width))
            return true;
        /* Too small to read as art: an icon, bullet
         * or tracking pixel. */
        if(width <= 64 && height <= 64)
            return true;
        /* An extreme banner is a title strip, not a
         * scene; maps and plates stay under this. */
        if(width >= 5 * height &&
           !any_keyword(path, alt, art,
                        sizeof(art) / sizeof(art[0])))
            return true;
        /* At the chapter head a wide strip is the
         * chapter-title art; the same shape mid-text
         * is a scene and shows. */
        if(chapter_head && width >= 3 * height &&
           !any_keyword(path, alt, art,
                        sizeof(art) / sizeof(art[0])))
            return true;
    }
    if(any_keyword(path, alt, art,
                   sizeof(art) / sizeof(art[0])))
        return false;
    if(any_keyword(path, alt, weak,
                   sizeof(weak) / sizeof(weak[0]))) {
        /* A weak name hides only when the shape or
         * position backs it up: a banner shape, a
         * small image, or the chapter head with no
         * readable size. Mid-text art with an
         * unlucky name still shows. */
        if(!known)
            return chapter_head;
        return width >= 2 * height ||
            (width <= 160 && height <= 160);
    }
    return false;
}

void crazypod_epub_directory_of(
    char *directory, size_t size, const char *path)
{
    const char *slash = strrchr(path, '/');
    size_t length = slash != NULL ? (size_t)(slash - path) : 0;

    if(length >= size)
        length = size - 1;
    memcpy(directory, path, length);
    directory[length] = '\0';
}

#endif
