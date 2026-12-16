#include "config.h"

#ifdef IPOD_6G

#include <stdint.h>
#include <string.h>

#include "file.h"

#include "crazypod_epub_html.h"

static bool write_exact(int fd, const void *buffer, size_t size)
{
    const unsigned char *bytes = buffer;

    while(size > 0) {
        ssize_t count = write(fd, bytes, size);
        if(count <= 0)
            return false;
        bytes += count;
        size -= (size_t)count;
    }
    return true;
}

struct html_text_writer {
    int fd;
    size_t used;
    size_t written;
    bool has_text;
    bool pending_space;
    bool failed;
    int pending_breaks;
    /* Marker emitted just before the next real text:
     * paragraph/quote indent, a list bullet or number,
     * or a table-cell separator. Queuing it (instead of
     * writing it at the opening tag) keeps empty
     * elements from leaving stray markers behind. */
    char pending_prefix[48];
    size_t pending_prefix_size;
    char buffer[8192];
};

static bool writer_flush(struct html_text_writer *writer)
{
    if(writer->failed)
        return false;
    if(writer->used > 0 &&
       !write_exact(writer->fd, writer->buffer, writer->used)) {
        writer->failed = true;
        return false;
    }
    writer->written += writer->used;
    writer->used = 0;
    return true;
}

static bool writer_raw(struct html_text_writer *writer,
                       const char *text, size_t size)
{
    if(writer->used == 0 && size >= sizeof(writer->buffer)) {
        if(!write_exact(writer->fd, text, size)) {
            writer->failed = true;
            return false;
        }
        writer->written += size;
        return true;
    }
    while(size > 0) {
        size_t available = sizeof(writer->buffer) - writer->used;
        size_t count = size < available ? size : available;

        if(available == 0) {
            if(!writer_flush(writer))
                return false;
            continue;
        }
        memcpy(writer->buffer + writer->used, text, count);
        writer->used += count;
        text += count;
        size -= count;
    }
    return true;
}

static void writer_break(struct html_text_writer *writer, int count)
{
    if(count > writer->pending_breaks)
        writer->pending_breaks = count;
    writer->pending_space = false;
}

static void writer_space(struct html_text_writer *writer)
{
    if(writer->has_text && writer->pending_breaks == 0)
        writer->pending_space = true;
}

static void writer_set_prefix(struct html_text_writer *writer,
                              const char *prefix, size_t size)
{
    if(size > sizeof(writer->pending_prefix))
        size = sizeof(writer->pending_prefix);
    memcpy(writer->pending_prefix, prefix, size);
    writer->pending_prefix_size = size;
}

static void writer_clear_prefix(struct html_text_writer *writer)
{
    writer->pending_prefix_size = 0;
}

/* Queue `count` full-width spaces (U+3000) as the prefix,
 * optionally followed by a short marker such as a bullet. */
static void writer_indent_prefix(struct html_text_writer *writer,
                                 int count, const char *marker,
                                 size_t marker_size)
{
    char prefix[sizeof(writer->pending_prefix)];
    size_t used = 0;
    int i;

    for(i = 0; i < count &&
        used + 3 <= sizeof(prefix); ++i) {
        memcpy(prefix + used, "\xe3\x80\x80", 3);
        used += 3;
    }
    if(marker_size > sizeof(prefix) - used)
        marker_size = sizeof(prefix) - used;
    memcpy(prefix + used, marker, marker_size);
    writer_set_prefix(writer, prefix, used + marker_size);
}

static bool writer_text(struct html_text_writer *writer,
                        const char *text, size_t size)
{
    int i;

    if(size == 0)
        return true;
    if(writer->has_text) {
        for(i = 0; i < writer->pending_breaks; ++i) {
            if(!writer_raw(writer, "\n", 1))
                return false;
        }
        if(writer->pending_prefix_size == 0 &&
           writer->pending_breaks == 0 && writer->pending_space &&
           !writer_raw(writer, " ", 1))
            return false;
    }
    writer->pending_breaks = 0;
    writer->pending_space = false;
    writer->has_text = true;
    if(writer->pending_prefix_size > 0) {
        size_t prefix_size = writer->pending_prefix_size;

        writer->pending_prefix_size = 0;
        if(!writer_raw(writer, writer->pending_prefix,
                       prefix_size))
            return false;
    }
    return writer_raw(writer, text, size);
}

/* Byte offset the next writer_text call will start at,
 * counting the pending breaks/space/prefix it emits
 * first. Image placeholders report this so the sidecar
 * points exactly at the placeholder in the text. */
static uint32_t writer_next_offset(
    const struct html_text_writer *writer)
{
    size_t offset = writer->written + writer->used;

    if(writer->has_text) {
        offset += (size_t)writer->pending_breaks;
        if(writer->pending_prefix_size == 0 &&
           writer->pending_breaks == 0 &&
           writer->pending_space)
            offset += 1;
    }
    offset += writer->pending_prefix_size;
    return (uint32_t)offset;
}

static const char *tag_name(const char *tag)
{
    const char *name = tag[0] == '/' ? tag + 1 : tag;
    const char *colon = strchr(name, ':');

    /* Namespaced tags (<svg:image>) match by local name. */
    return colon != NULL ? colon + 1 : name;
}

static bool tag_matches(const char *tag, const char *name)
{
    return strcmp(tag_name(tag), name) == 0;
}

/* Like tag_matches, but also accepts a self-closing
 * spelling such as "img/" or "/img". */
static bool tag_is(const char *tag, const char *name)
{
    const char *found = tag_name(tag);
    size_t size = strlen(name);

    return strncmp(found, name, size) == 0 &&
        (found[size] == '\0' ||
         (found[size] == '/' && found[size + 1] == '\0'));
}

static bool tag_ignored(const char *tag)
{
    /* rt/rp/rtc carry ruby pronunciation guides; only
     * the base characters belong in the reading text. */
    return tag_matches(tag, "head") ||
           tag_matches(tag, "script") ||
           tag_matches(tag, "style") ||
           tag_matches(tag, "math") ||
           tag_matches(tag, "rt") ||
           tag_matches(tag, "rp") ||
           tag_matches(tag, "rtc");
}

static bool tag_break(const char *tag)
{
    static const char *const names[] = {
        "p", "div", "section", "article", "header", "footer",
        "aside", "blockquote", "pre", "figure", "figcaption",
        "ul", "ol", "dl", "dt", "dd", "li", "table", "tr",
        "caption", "thead", "tbody", "tfoot",
        "br", "br/", "hr", "hr/", "h1", "h2", "h3", "h4",
        "h5", "h6"
    };
    const char *name = tag_name(tag);
    size_t i;

    for(i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        if(strcmp(name, names[i]) == 0)
            return true;
    }
    return false;
}

static int encode_utf8(uint32_t value, char *output)
{
    if(value > 0 && value <= 0x7f) {
        output[0] = (char)value;
        return 1;
    }
    if(value >= 0x80 && value <= 0x7ff) {
        output[0] = (char)(0xc0 | (value >> 6));
        output[1] = (char)(0x80 | (value & 0x3f));
        return 2;
    }
    if(value >= 0x800 && value <= 0xffff &&
       !(value >= 0xd800 && value <= 0xdfff)) {
        output[0] = (char)(0xe0 | (value >> 12));
        output[1] = (char)(0x80 | ((value >> 6) & 0x3f));
        output[2] = (char)(0x80 | (value & 0x3f));
        return 3;
    }
    if(value >= 0x10000 && value <= 0x10ffff) {
        output[0] = (char)(0xf0 | (value >> 18));
        output[1] = (char)(0x80 | ((value >> 12) & 0x3f));
        output[2] = (char)(0x80 | ((value >> 6) & 0x3f));
        output[3] = (char)(0x80 | (value & 0x3f));
        return 4;
    }
    output[0] = '?';
    return 1;
}

struct named_entity {
    const char *name;
    uint32_t value;
};

/* The entities real books actually use. Ordered with
 * the frequent punctuation first because lookup is a
 * linear scan. A value of 0 means "drop silently"
 * (invisible joiners/marks, soft hyphen); the various
 * spaces map to a plain space so the writer's pending-
 * space collapsing still applies. */
static const struct named_entity named_entities[] = {
    { "amp", '&' }, { "lt", '<' }, { "gt", '>' },
    { "quot", '"' }, { "apos", '\'' }, { "nbsp", ' ' },
    { "ldquo", 0x201c }, { "rdquo", 0x201d },
    { "lsquo", 0x2018 }, { "rsquo", 0x2019 },
    { "mdash", 0x2014 }, { "ndash", 0x2013 },
    { "hellip", 0x2026 }, { "middot", 0x00b7 },
    { "bull", 0x2022 }, { "copy", 0x00a9 },
    { "reg", 0x00ae }, { "trade", 0x2122 },
    { "deg", 0x00b0 }, { "plusmn", 0x00b1 },
    { "times", 0x00d7 }, { "divide", 0x00f7 },
    { "frac12", 0x00bd }, { "frac14", 0x00bc },
    { "frac34", 0x00be }, { "sup1", 0x00b9 },
    { "sup2", 0x00b2 }, { "sup3", 0x00b3 },
    { "sect", 0x00a7 }, { "para", 0x00b6 },
    { "dagger", 0x2020 }, { "Dagger", 0x2021 },
    { "permil", 0x2030 }, { "prime", 0x2032 },
    { "Prime", 0x2033 }, { "lsaquo", 0x2039 },
    { "rsaquo", 0x203a }, { "laquo", 0x00ab },
    { "raquo", 0x00bb }, { "iexcl", 0x00a1 },
    { "iquest", 0x00bf }, { "cent", 0x00a2 },
    { "pound", 0x00a3 }, { "curren", 0x00a4 },
    { "yen", 0x00a5 }, { "euro", 0x20ac },
    { "brvbar", 0x00a6 }, { "uml", 0x00a8 },
    { "ordf", 0x00aa }, { "ordm", 0x00ba },
    { "not", 0x00ac }, { "shy", 0 },
    { "macr", 0x00af }, { "acute", 0x00b4 },
    { "micro", 0x00b5 }, { "cedil", 0x00b8 },
    { "ensp", ' ' }, { "emsp", ' ' },
    { "thinsp", ' ' }, { "zwnj", 0 }, { "zwj", 0 },
    { "lrm", 0 }, { "rlm", 0 },
    { "sbquo", 0x201a }, { "bdquo", 0x201e },
    { "oline", 0x203e }, { "frasl", 0x2044 },
    { "forall", 0x2200 }, { "part", 0x2202 },
    { "exist", 0x2203 }, { "empty", 0x2205 },
    { "nabla", 0x2207 }, { "isin", 0x2208 },
    { "notin", 0x2209 }, { "prod", 0x220f },
    { "sum", 0x2211 },
    { "larr", 0x2190 }, { "uarr", 0x2191 },
    { "rarr", 0x2192 }, { "darr", 0x2193 },
    { "harr", 0x2194 }, { "minus", 0x2212 },
    { "lowast", 0x2217 }, { "radic", 0x221a },
    { "infin", 0x221e }, { "ang", 0x2220 },
    { "and", 0x2227 }, { "or", 0x2228 },
    { "cap", 0x2229 }, { "cup", 0x222a },
    { "int", 0x222b }, { "there4", 0x2234 },
    { "sim", 0x223c }, { "cong", 0x2245 },
    { "asymp", 0x2248 }, { "ne", 0x2260 },
    { "equiv", 0x2261 }, { "le", 0x2264 },
    { "ge", 0x2265 }, { "sub", 0x2282 },
    { "sup", 0x2283 }, { "nsub", 0x2284 },
    { "sube", 0x2286 }, { "supe", 0x2287 },
    { "oplus", 0x2295 }, { "otimes", 0x2297 },
    { "perp", 0x22a5 }, { "sdot", 0x22c5 },
    { "lceil", 0x2308 }, { "rceil", 0x2309 },
    { "lfloor", 0x230a }, { "rfloor", 0x230b },
    { "lang", 0x27e8 }, { "rang", 0x27e9 },
    { "loz", 0x25ca }, { "star", 0x2606 }, { "starf", 0x2605 },
    { "check", 0x2713 }, { "cross", 0x2717 },
    { "spades", 0x2660 }, { "clubs", 0x2663 },
    { "hearts", 0x2665 }, { "diams", 0x2666 },
    { "alpha", 0x03b1 }, { "beta", 0x03b2 },
    { "gamma", 0x03b3 }, { "delta", 0x03b4 },
    { "epsilon", 0x03b5 }, { "theta", 0x03b8 },
    { "lambda", 0x03bb }, { "mu", 0x03bc },
    { "pi", 0x03c0 }, { "sigma", 0x03c3 },
    { "tau", 0x03c4 }, { "phi", 0x03c6 },
    { "omega", 0x03c9 }, { "Alpha", 0x0391 },
    { "Beta", 0x0392 }, { "Gamma", 0x0393 },
    { "Delta", 0x0394 }, { "Theta", 0x0398 },
    { "Lambda", 0x039b }, { "Pi", 0x03a0 },
    { "Sigma", 0x03a3 }, { "Phi", 0x03a6 },
    { "Omega", 0x03a9 },
    { "agrave", 0x00e0 }, { "aacute", 0x00e1 },
    { "acirc", 0x00e2 }, { "atilde", 0x00e3 },
    { "auml", 0x00e4 }, { "aring", 0x00e5 },
    { "aelig", 0x00e6 }, { "ccedil", 0x00e7 },
    { "egrave", 0x00e8 }, { "eacute", 0x00e9 },
    { "ecirc", 0x00ea }, { "euml", 0x00eb },
    { "igrave", 0x00ec }, { "iacute", 0x00ed },
    { "icirc", 0x00ee }, { "iuml", 0x00ef },
    { "ntilde", 0x00f1 }, { "ograve", 0x00f2 },
    { "oacute", 0x00f3 }, { "ocirc", 0x00f4 },
    { "otilde", 0x00f5 }, { "ouml", 0x00f6 },
    { "oslash", 0x00f8 }, { "ugrave", 0x00f9 },
    { "uacute", 0x00fa }, { "ucirc", 0x00fb },
    { "uuml", 0x00fc }, { "yacute", 0x00fd },
    { "yuml", 0x00ff }, { "szlig", 0x00df },
    { "Agrave", 0x00c0 }, { "Aacute", 0x00c1 },
    { "Acirc", 0x00c2 }, { "Atilde", 0x00c3 },
    { "Auml", 0x00c4 }, { "Aring", 0x00c5 },
    { "AElig", 0x00c6 }, { "Ccedil", 0x00c7 },
    { "Egrave", 0x00c8 }, { "Eacute", 0x00c9 },
    { "Ecirc", 0x00ca }, { "Euml", 0x00cb },
    { "Igrave", 0x00cc }, { "Iacute", 0x00cd },
    { "Icirc", 0x00ce }, { "Iuml", 0x00cf },
    { "Ntilde", 0x00d1 }, { "Ograve", 0x00d2 },
    { "Oacute", 0x00d3 }, { "Ocirc", 0x00d4 },
    { "Otilde", 0x00d5 }, { "Ouml", 0x00d6 },
    { "Oslash", 0x00d8 }, { "Ugrave", 0x00d9 },
    { "Uacute", 0x00da }, { "Ucirc", 0x00db },
    { "Uuml", 0x00dc }, { "Yacute", 0x00dd }
};

int crazypod_epub_html_decode_entity(const char *entity, char *output)
{
    size_t i;

    if(entity[0] == '#') {
        uint32_t value = 0;
        int base = 10;
        int index = 1;
        bool any = false;

        if(entity[index] == 'x' || entity[index] == 'X') {
            base = 16;
            ++index;
        }
        for(; entity[index] != '\0'; ++index) {
            int digit;

            if(entity[index] >= '0' && entity[index] <= '9')
                digit = entity[index] - '0';
            else if(base == 16 && entity[index] >= 'a' &&
                    entity[index] <= 'f')
                digit = entity[index] - 'a' + 10;
            else if(base == 16 && entity[index] >= 'A' &&
                    entity[index] <= 'F')
                digit = entity[index] - 'A' + 10;
            else
                return encode_utf8(0, output);
            any = true;
            value = value * (uint32_t)base + (uint32_t)digit;
            if(value > 0x10ffff)
                return encode_utf8(0, output);
        }
        if(!any)
            return encode_utf8(0, output);
        return encode_utf8(value, output);
    }
    for(i = 0; i < sizeof(named_entities) /
             sizeof(named_entities[0]); ++i) {
        if(strcmp(entity, named_entities[i].name) == 0) {
            if(named_entities[i].value == 0)
                return 0;
            return encode_utf8(named_entities[i].value,
                               output);
        }
    }
    output[0] = '?';
    return 1;
}

static bool ascii_prefix_ignore_case(const char *text, const char *prefix)
{
    while(*prefix != '\0') {
        char left = *text++;
        char right = *prefix++;
        if(left == '\0')
            return false;
        if(left >= 'A' && left <= 'Z')
            left = (char)(left - 'A' + 'a');
        if(right >= 'A' && right <= 'Z')
            right = (char)(right - 'A' + 'a');
        if(left != right)
            return false;
    }
    return true;
}

const char *crazypod_epub_html_find_ascii(const char *text,
                                          const char *needle)
{
    char first = needle[0];
    char alternate = first;

    if(first >= 'a' && first <= 'z')
        alternate = (char)(first - 'a' + 'A');
    else if(first >= 'A' && first <= 'Z')
        alternate = (char)(first - 'A' + 'a');
    for(; *text != '\0'; ++text) {
        if((*text == first || *text == alternate) &&
           ascii_prefix_ignore_case(text, needle))
            return text;
    }
    return NULL;
}

/* Characters that may appear between '&' and ';'.
 * Anything else means the '&' was literal text (a bare
 * ampersand), not the start of an entity. */
static bool entity_char(char value)
{
    return (value >= 'a' && value <= 'z') ||
        (value >= 'A' && value <= 'Z') ||
        (value >= '0' && value <= '9') || value == '#';
}

bool crazypod_epub_html_copy_markup_text(char *output, size_t size,
                                         const char *start,
                                         const char *end)
{
    size_t used = 0;
    bool in_tag = false;
    bool pending_space = false;

    while(start < end && used + 1 < size) {
        if(*start == '<') {
            in_tag = true;
            ++start;
            continue;
        }
        if(in_tag) {
            if(*start == '>')
                in_tag = false;
            ++start;
            continue;
        }
        if(*start == '&') {
            const char *semicolon = start + 1;

            while(semicolon < end && semicolon - start < 16 &&
                  entity_char(*semicolon))
                ++semicolon;
            if(semicolon < end && *semicolon == ';' &&
               semicolon > start + 1) {
                char entity[16];
                char decoded[4];
                int decoded_size;
                size_t entity_size =
                    (size_t)(semicolon - start - 1);

                memcpy(entity, start + 1, entity_size);
                entity[entity_size] = '\0';
                decoded_size =
                    crazypod_epub_html_decode_entity(entity, decoded);
                if(decoded_size == 1 && decoded[0] == ' ')
                    pending_space = used > 0;
                else if(decoded_size > 0 &&
                        used + (size_t)decoded_size < size) {
                    if(pending_space && used + 1 < size)
                        output[used++] = ' ';
                    pending_space = false;
                    memcpy(output + used, decoded,
                           (size_t)decoded_size);
                    used += (size_t)decoded_size;
                }
                start = semicolon + 1;
                continue;
            }
        }
        if(*start == ' ' || *start == '\t' ||
           *start == '\r' || *start == '\n') {
            pending_space = used > 0;
            ++start;
            continue;
        }
        if(pending_space && used + 1 < size)
            output[used++] = ' ';
        pending_space = false;
        output[used++] = *start++;
    }
    output[used] = '\0';
    return used > 0;
}

/* Find an attribute value inside a captured tag tail
 * such as ` src="a.jpg" alt='A map'`. Returns the raw
 * (still entity-encoded) value span. */
static bool attr_value(const char *attrs, const char *name,
                       const char **value, size_t *size)
{
    size_t name_size = strlen(name);
    const char *cursor = attrs;

    while(*cursor != '\0') {
        if((cursor == attrs || cursor[-1] == ' ' ||
            cursor[-1] == '\t' || cursor[-1] == '\n' ||
            cursor[-1] == '\r') &&
           ascii_prefix_ignore_case(cursor, name) &&
           (cursor[name_size] == '=' ||
            cursor[name_size] == ' ' ||
            cursor[name_size] == '\t')) {
            const char *found = cursor + name_size;

            while(*found == ' ' || *found == '\t')
                ++found;
            if(*found != '=') {
                cursor += name_size;
                continue;
            }
            ++found;
            while(*found == ' ' || *found == '\t')
                ++found;
            if(*found == '"' || *found == '\'') {
                char quote = *found++;

                *value = found;
                while(*found != '\0' && *found != quote)
                    ++found;
                *size = (size_t)(found - *value);
                return true;
            }
            *value = found;
            while(*found != '\0' && *found != ' ' &&
                  *found != '\t' && *found != '\n' &&
                  *found != '\r' && *found != '/')
                ++found;
            *size = (size_t)(found - *value);
            return true;
        }
        ++cursor;
    }
    return false;
}

/* Attribute as plain text: entities decoded, whitespace
 * collapsed and trimmed. Used for img alt text. */
static bool attr_text(const char *attrs, const char *name,
                      char *output, size_t size)
{
    const char *value;
    size_t value_size;
    size_t used = 0;
    size_t i = 0;
    bool pending_space = false;

    if(size == 0 || !attr_value(attrs, name, &value,
                                &value_size))
        return false;
    while(i < value_size) {
        char decoded[4];
        int decoded_size = 1;

        decoded[0] = value[i];
        if(value[i] == '&') {
            size_t end = i + 1;

            while(end < value_size && end - i < 16 &&
                  entity_char(value[end]))
                ++end;
            if(end < value_size && value[end] == ';' &&
               end > i + 1) {
                char entity[16];

                memcpy(entity, value + i + 1, end - i - 1);
                entity[end - i - 1] = '\0';
                decoded_size =
                    crazypod_epub_html_decode_entity(
                        entity, decoded);
                i = end + 1;
            }
            else
                ++i;
        }
        else
            ++i;
        if(decoded_size == 1 &&
           (decoded[0] == ' ' || decoded[0] == '\t' ||
            decoded[0] == '\r' || decoded[0] == '\n')) {
            pending_space = used > 0;
            continue;
        }
        if(decoded_size == 0)
            continue;
        if(pending_space && used + 1 < size)
            output[used++] = ' ';
        pending_space = false;
        if(used + (size_t)decoded_size >= size)
            break;
        memcpy(output + used, decoded, (size_t)decoded_size);
        used += (size_t)decoded_size;
    }
    /* Do not leave a UTF-8 sequence cut by the cap:
     * walk back over trailing continuation bytes to
     * their lead byte and drop the sequence only when
     * fewer continuations follow than it announces. */
    {
        size_t back = used;
        int continuations = 0;
        int expected = 0;

        while(back > 0 && continuations < 3 &&
              ((unsigned char)output[back - 1] & 0xc0) == 0x80) {
            --back;
            ++continuations;
        }
        if(back > 0) {
            unsigned char lead =
                (unsigned char)output[back - 1];

            if(lead >= 0xc0 && lead < 0xe0)
                expected = 1;
            else if(lead >= 0xe0 && lead < 0xf0)
                expected = 2;
            else if(lead >= 0xf0)
                expected = 3;
            if(expected > continuations)
                used = back - 1;
        }
        else if(continuations > 0)
            used = 0;
    }
    output[used] = '\0';
    return used > 0;
}

static bool attr_int(const char *attrs, const char *name,
                     int *result)
{
    const char *value;
    size_t size;
    size_t i = 0;
    int sign = 1;
    int number = 0;
    bool any = false;

    if(!attr_value(attrs, name, &value, &size))
        return false;
    if(i < size && value[i] == '-') {
        sign = -1;
        ++i;
    }
    for(; i < size && value[i] >= '0' && value[i] <= '9';
        ++i) {
        any = true;
        if(number < 100000)
            number = number * 10 + (value[i] - '0');
    }
    if(!any)
        return false;
    *result = sign * number;
    return true;
}

struct html_state {
    int ignore_depth;
    int svg_depth;
    crazypod_epub_html_image_callback image_callback;
    void *image_context;
    int blockquote_depth;
    int list_depth;
    struct {
        bool ordered;
        int counter;
    } lists[8];
    int cell_depth;
    int table_depth;
    int row_cells[4];
};

static int row_index(const struct html_state *state)
{
    int depth = state->table_depth;

    if(depth < 0)
        depth = 0;
    if(depth > 3)
        depth = 3;
    return depth;
}

/* Apply one parsed tag to the writer/state. `attrs` is
 * the captured attribute tail ("" when not captured).
 * Returns false only on a write failure. */
static bool handle_tag(struct html_text_writer *writer,
                       struct html_state *state,
                       const char *tag, const char *attrs,
                       bool self_closing)
{
    bool closing = tag[0] == '/';
    int indent;

    if(tag_ignored(tag)) {
        if(closing) {
            if(state->ignore_depth > 0)
                --state->ignore_depth;
        }
        else if(!self_closing)
            ++state->ignore_depth;
        return true;
    }
    if(state->ignore_depth > 0)
        return true;
    if(tag_is(tag, "svg")) {
        if(closing) {
            if(state->svg_depth > 0)
                --state->svg_depth;
        }
        else if(!self_closing)
            ++state->svg_depth;
        return true;
    }
    if(state->svg_depth > 0 && !tag_is(tag, "image") &&
       !tag_is(tag, "img"))
        return true;
    if(tag_break(tag) &&
       !(state->cell_depth > 0 &&
         (tag_is(tag, "p") || tag_is(tag, "div")))) {
        /* Paragraphs inside a table cell stay on the
         * row line so the cell separator still joins
         * them to the previous cell. */
        bool heading = !closing &&
            (tag_is(tag, "h1") || tag_is(tag, "h2") ||
             tag_is(tag, "h3") || tag_is(tag, "h4") ||
             tag_is(tag, "h5") || tag_is(tag, "h6"));

        /* A blank line before a heading is the only
         * distinction plain text can give it. */
        writer_break(writer, heading ? 2 : 1);
    }
    if(closing) {
        if(tag_is(tag, "blockquote")) {
            if(state->blockquote_depth > 0)
                --state->blockquote_depth;
            writer_clear_prefix(writer);
        }
        else if(tag_is(tag, "p") || tag_is(tag, "li") ||
                tag_is(tag, "dd"))
            writer_clear_prefix(writer);
        else if(tag_is(tag, "ul") || tag_is(tag, "ol")) {
            if(state->list_depth > 0)
                --state->list_depth;
            writer_clear_prefix(writer);
        }
        else if(tag_is(tag, "table")) {
            if(state->table_depth > 0)
                --state->table_depth;
        }
        else if(tag_is(tag, "tr"))
            state->row_cells[row_index(state)] = 0;
        else if(tag_is(tag, "td") || tag_is(tag, "th")) {
            if(state->cell_depth > 0)
                --state->cell_depth;
            writer_clear_prefix(writer);
        }
        return true;
    }
    if(tag_is(tag, "hr")) {
        writer_clear_prefix(writer);
        if(!writer_text(writer, "***", 3))
            return false;
        writer_break(writer, 1);
    }
    else if(tag_is(tag, "img") || tag_is(tag, "image")) {
        char alt[96];
        char placeholder[128];
        size_t used = 0;
        bool has_alt = attr_text(attrs, "alt", alt,
                                 sizeof(alt));

        if(state->image_callback != NULL) {
            char href[256];

            /* SVG <image> references its file through
             * xlink:href (EPUB 2) or href (EPUB 3);
             * <img> uses src. A reference with no
             * usable source still reports, with an
             * empty href, so extraction can classify
             * its placeholder hidden instead of leaving
             * "[图]" text in the page. */
            if(!attr_text(attrs, "src", href,
                          sizeof(href)) &&
               !attr_text(attrs, "xlink:href", href,
                          sizeof(href)) &&
               !attr_text(attrs, "href", href,
                          sizeof(href)))
                href[0] = '\0';
            state->image_callback(
                writer_next_offset(writer), href,
                has_alt ? alt : "",
                state->image_context);
        }
        /* Keep the picture's place and caption in the
         * text; the reader swaps the placeholder for
         * the decoded image when it can. */
        if(has_alt) {
            const char *open = "[\xe5\x9b\xbe\xef\xbc\x9a";
            size_t alt_size = strlen(alt);

            memcpy(placeholder, open, 7);
            used = 7;
            memcpy(placeholder + used, alt, alt_size);
            used += alt_size;
            placeholder[used++] = ']';
        }
        else {
            memcpy(placeholder, "[\xe5\x9b\xbe]", 5);
            used = 5;
        }
        if(!writer_text(writer, placeholder, used))
            return false;
    }
    else if(tag_is(tag, "blockquote")) {
        if(!self_closing) {
            ++state->blockquote_depth;
            indent = state->blockquote_depth;
            if(indent > 2)
                indent = 2;
            writer_indent_prefix(writer, 2 + 2 * indent,
                                 "", 0);
        }
    }
    else if(tag_is(tag, "p")) {
        if(!self_closing && state->list_depth == 0 &&
           state->cell_depth == 0) {
            indent = state->blockquote_depth;
            if(indent > 2)
                indent = 2;
            writer_indent_prefix(writer, 2 + 2 * indent,
                                 "", 0);
        }
    }
    else if(tag_is(tag, "ul") || tag_is(tag, "ol")) {
        if(!self_closing &&
           state->list_depth <
               (int)(sizeof(state->lists) /
                     sizeof(state->lists[0]))) {
            int start = 1;

            state->lists[state->list_depth].ordered =
                tag_is(tag, "ol");
            if(tag_is(tag, "ol"))
                (void)attr_int(attrs, "start", &start);
            state->lists[state->list_depth].counter =
                start - 1;
            ++state->list_depth;
        }
    }
    else if(tag_is(tag, "li")) {
        char marker[16];
        size_t marker_size = 0;
        int depth = state->list_depth;

        if(depth > 0 &&
           state->lists[depth - 1].ordered) {
            int value;
            int number;
            char digits[12];
            int digit_count = 0;

            if(attr_int(attrs, "value", &value))
                state->lists[depth - 1].counter = value - 1;
            number = ++state->lists[depth - 1].counter;
            if(number < 0) {
                marker[marker_size++] = '-';
                number = -number;
            }
            do {
                digits[digit_count++] =
                    (char)('0' + number % 10);
                number /= 10;
            } while(number > 0);
            while(digit_count > 0)
                marker[marker_size++] =
                    digits[--digit_count];
            marker[marker_size++] = '.';
            marker[marker_size++] = ' ';
        }
        else {
            memcpy(marker, "\xe2\x80\xa2 ", 4);
            marker_size = 4;
        }
        indent = depth - 1;
        if(indent < 0)
            indent = 0;
        if(indent > 4)
            indent = 4;
        writer_indent_prefix(writer, indent, marker,
                             marker_size);
    }
    else if(tag_is(tag, "dd")) {
        if(!self_closing)
            writer_indent_prefix(writer, 2, "", 0);
    }
    else if(tag_is(tag, "table")) {
        if(!self_closing) {
            ++state->table_depth;
            state->row_cells[row_index(state)] = 0;
        }
    }
    else if(tag_is(tag, "tr"))
        state->row_cells[row_index(state)] = 0;
    else if(tag_is(tag, "td") || tag_is(tag, "th")) {
        int index = row_index(state);

        if(!self_closing)
            ++state->cell_depth;
        if(state->row_cells[index] > 0)
            writer_set_prefix(writer, " | ", 3);
        ++state->row_cells[index];
    }
    return true;
}

bool crazypod_epub_html_append_text_ex(
    const char *path, int output_fd, bool separator_before,
    uint32_t *written,
    crazypod_epub_html_image_callback image_callback,
    void *image_context)
{
    /* Static: an 8 KB read buffer plus the writer's 8 KB
     * output buffer would strain the UI thread stack, and
     * extraction is single-threaded. */
    static char input[8192];
    static struct html_text_writer writer;
    /* Attribute tail, captured only for the few tags
     * whose attributes matter (img alt, ol start,
     * li value); a longer tail is truncated, which can
     * only lose a late alt text. */
    static char attrs[1024];
    struct html_state state;
    char tag[24];
    char entity[16];
    int tag_length = 0;
    int entity_length = 0;
    int attrs_length = 0;
    char tag_last = '\0';
    bool in_tag = false;
    char tag_quote = '\0';
    int comment_dashes = 0;
    bool in_comment = false;
    bool tag_name_done = false;
    bool capture_attrs = false;
    bool in_entity = false;
    int fd = open(path, O_RDONLY);
    ssize_t count;

    if(written != NULL)
        *written = 0;
    if(fd < 0)
        return false;
    memset(&writer, 0, sizeof(writer));
    memset(&state, 0, sizeof(state));
    state.image_callback = image_callback;
    state.image_context = image_context;
    writer.fd = output_fd;
    if(separator_before) {
        /* Emit the chapter separator through the writer
         * buffer instead of a separate 2-byte write to the
         * disk for every chapter. */
        writer.has_text = true;
        writer.pending_breaks = 2;
    }
    while((count = read(fd, input, sizeof(input))) > 0) {
        ssize_t i = 0;

        while(i < count) {
            char value = input[i];

            if(in_comment) {
                /* <!-- ... -->: consume through the
                 * closing dashes; a '>' inside the
                 * comment does not end it, and comment
                 * text never reaches the page. */
                if(value == '-')
                    ++comment_dashes;
                else if(value == '>' &&
                        comment_dashes >= 2) {
                    in_comment = false;
                    comment_dashes = 0;
                }
                else
                    comment_dashes = 0;
                ++i;
                continue;
            }
            if(in_tag) {
                if(tag_quote != '\0') {
                    /* '>' inside a quoted attribute
                     * value (alt="a > b") is data, not
                     * the end of the tag. */
                    if(value == tag_quote)
                        tag_quote = '\0';
                    if(capture_attrs &&
                       attrs_length <
                           (int)sizeof(attrs) - 1)
                        attrs[attrs_length++] = value;
                    ++i;
                    continue;
                }
                if(value == '"' || value == '\'') {
                    tag_quote = value;
                    if(capture_attrs &&
                       attrs_length <
                           (int)sizeof(attrs) - 1)
                        attrs[attrs_length++] = value;
                    ++i;
                    continue;
                }
                if(value == '>') {
                    tag[tag_length] = '\0';
                    attrs[attrs_length] = '\0';
                    if(!handle_tag(&writer, &state, tag,
                                   attrs,
                                   tag_last == '/')) {
                        close(fd);
                        if(written != NULL)
                            *written =
                                (uint32_t)writer.written;
                        return false;
                    }
                    in_tag = false;
                    tag_quote = '\0';
                    tag_length = 0;
                    attrs_length = 0;
                    tag_name_done = false;
                    capture_attrs = false;
                    tag_last = '\0';
                }
                else {
                    if(value != ' ' && value != '\t' &&
                       value != '\r' && value != '\n')
                        tag_last = value;
                    if(!tag_name_done) {
                        if(value == ' ' || value == '\t' ||
                           value == '\r' || value == '\n') {
                            tag_name_done = tag_length > 0;
                            if(tag_name_done) {
                                tag[tag_length] = '\0';
                                capture_attrs =
                                    tag_is(tag, "img") ||
                                    tag_is(tag, "image") ||
                                    tag_is(tag, "ol") ||
                                    tag_is(tag, "li");
                            }
                        }
                        else if(tag_length <
                                (int)sizeof(tag) - 1) {
                            if(value >= 'A' && value <= 'Z')
                                tag[tag_length++] =
                                    (char)(value - 'A' + 'a');
                            else
                                tag[tag_length++] = value;
                            if(tag_length == 3 &&
                               memcmp(tag, "!--", 3) == 0) {
                                in_tag = false;
                                in_comment = true;
                                comment_dashes = 0;
                                tag_length = 0;
                            }
                        }
                    }
                    else if(capture_attrs &&
                            attrs_length <
                                (int)sizeof(attrs) - 1)
                        attrs[attrs_length++] = value;
                }
                ++i;
                continue;
            }
            if(value == '<') {
                /* A '<' also ends a would-be entity: the
                 * '&' was literal text. Flush it below by
                 * falling through with in_entity set. */
                if(!in_entity) {
                    in_tag = true;
                    tag_quote = '\0';
                    tag_length = 0;
                    attrs_length = 0;
                    tag_name_done = false;
                    capture_attrs = false;
                    tag_last = '\0';
                    ++i;
                    continue;
                }
            }
            if(state.ignore_depth > 0 ||
               state.svg_depth > 0) {
                if(in_entity) {
                    /* Cannot normally happen (entities
                     * flush before a tag opens), but never
                     * spin on the '<' below. */
                    in_entity = false;
                    entity_length = 0;
                }
                /* Skip ignored text up to the next tag. */
                while(i < count && input[i] != '<')
                    ++i;
                continue;
            }
            if(in_entity) {
                if(value == ';' && entity_length > 0) {
                    char decoded[4];
                    int decoded_size;

                    entity[entity_length] = '\0';
                    decoded_size =
                        crazypod_epub_html_decode_entity(
                            entity, decoded);
                    if(decoded_size == 1 && decoded[0] == ' ')
                        writer_space(&writer);
                    else if(decoded_size > 0 &&
                            !writer_text(
                                &writer, decoded,
                                (size_t)decoded_size)) {
                        close(fd);
                        if(written != NULL)
                            *written =
                                (uint32_t)writer.written;
                        return false;
                    }
                    in_entity = false;
                    entity_length = 0;
                    ++i;
                    continue;
                }
                if(entity_char(value) &&
                   entity_length < (int)sizeof(entity) - 1) {
                    entity[entity_length++] = value;
                    ++i;
                    continue;
                }
                /* Bare '&' with no semicolon (or an
                 * overlong name): emit it and what
                 * followed literally instead of
                 * swallowing text up to some later ';',
                 * then reprocess the current character. */
                if(!writer_text(&writer, "&", 1) ||
                   (entity_length > 0 &&
                    !writer_text(&writer, entity,
                                 (size_t)entity_length))) {
                    close(fd);
                    if(written != NULL)
                        *written = (uint32_t)writer.written;
                    return false;
                }
                in_entity = false;
                entity_length = 0;
                continue;
            }
            if(value == '&') {
                in_entity = true;
                entity_length = 0;
                ++i;
                continue;
            }
            if(value == '\r' || value == '\n' ||
               value == '\t' || value == ' ') {
                /* Collapse a whitespace run in one step;
                 * writer_space is idempotent within it. */
                writer_space(&writer);
                while(i < count &&
                      (input[i] == '\r' || input[i] == '\n' ||
                       input[i] == '\t' || input[i] == ' '))
                    ++i;
                continue;
            }
            /*
             * Plain text run: hand the whole run to the
             * writer at once instead of one call per byte.
             * A 301-chapter book is ~16 MB of text; the
             * per-byte call chain dominated first-open time
             * on the iPod's ARM CPU.
             */
            {
                ssize_t start = i;

                while(i < count) {
                    char next = input[i];

                    if(next == '<' || next == '&' ||
                       next == '\r' || next == '\n' ||
                       next == '\t' || next == ' ')
                        break;
                    ++i;
                }
                if(!writer_text(&writer, input + start,
                                (size_t)(i - start))) {
                    close(fd);
                    if(written != NULL)
                        *written = (uint32_t)writer.written;
                    return false;
                }
            }
        }
    }
    close(fd);
    if(count == 0 && in_entity) {
        /* Trailing bare '&' at end of chapter. */
        if(!writer_text(&writer, "&", 1) ||
           (entity_length > 0 &&
            !writer_text(&writer, entity,
                         (size_t)entity_length)))
            count = -1;
    }
    if(count == 0 && separator_before &&
       writer.written == 0 && writer.used == 0) {
        /* Empty chapter: the separator still belongs in
         * the output, as the separate write did before. */
        int breaks = writer.pending_breaks;

        writer.pending_breaks = 0;
        while(breaks-- > 0 &&
              writer_raw(&writer, "\n", 1))
            ;
    }
    if(count != 0 || !writer_flush(&writer)) {
        if(written != NULL)
            *written = (uint32_t)writer.written;
        return false;
    }
    if(written != NULL)
        *written = (uint32_t)writer.written;
    return true;
}


bool crazypod_epub_html_append_text(
    const char *path, int output_fd, bool separator_before,
    uint32_t *written)
{
    return crazypod_epub_html_append_text_ex(
        path, output_fd, separator_before, written,
        NULL, NULL);
}

#endif
