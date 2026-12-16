#include <stdbool.h>
#include <string.h>

#include "crazypod_ui_text.h"

/* 282 px label: a CJK glyph is ~14 px, ASCII ~7 px,
 * so one visual line holds about 40 half-width units. */
#define CRAZYPOD_NOTE_WRAP_UNITS 40

static int note_character_units(const char *text)
{
    return (unsigned char)text[0] < 0x80 ? 1 : 2;
}

void crazypod_ui_text_copy_truncated(
    char *destination, size_t size, const char *source)
{
    size_t used = 0;

    if(destination == NULL || size == 0)
        return;
    destination[0] = '\0';
    if(source == NULL)
        return;
    while(source[used] != '\0') {
        int bytes = crazypod_ui_text_character_size(source + used);

        if(used + (size_t)bytes >= size)
            break;
        used += (size_t)bytes;
    }
    memcpy(destination, source, used);
    destination[used] = '\0';
}

int crazypod_ui_text_character_size(const char *text)
{
    unsigned char value = (unsigned char)text[0];

    if((value & 0x80) == 0)
        return 1;
    if((value & 0xe0) == 0xc0 && text[1] != '\0')
        return 2;
    if((value & 0xf0) == 0xe0 && text[1] != '\0' &&
       text[2] != '\0')
        return 3;
    if((value & 0xf8) == 0xf0 && text[1] != '\0' &&
       text[2] != '\0' && text[3] != '\0')
        return 4;
    return 1;
}

int crazypod_ui_text_note_line_count(const char *body)
{
    const char *cursor = body;
    int column = 0;
    int lines = 1;

    while(cursor != NULL && *cursor != '\0') {
        int units;

        if(*cursor == '\n') {
            ++lines;
            column = 0;
            ++cursor;
            continue;
        }
        units = note_character_units(cursor);
        if(column + units > CRAZYPOD_NOTE_WRAP_UNITS) {
            ++lines;
            column = 0;
        }
        column += units;
        cursor += crazypod_ui_text_character_size(cursor);
    }
    return lines;
}

void crazypod_ui_text_note_window(const char *body, int first_line,
                                  char *output, size_t size)
{
    const char *cursor = body;
    size_t used = 0;
    int line = 0;
    int column = 0;

    if(output == NULL || size == 0)
        return;
    output[0] = '\0';
    if(first_line < 0)
        first_line = 0;
    while(cursor != NULL && *cursor != '\0' &&
          line < first_line + CRAZYPOD_NOTE_WINDOW_LINES) {
        int bytes;
        int units;
        bool newline = *cursor == '\n';

        bytes = newline ? 1 :
            crazypod_ui_text_character_size(cursor);
        units = newline ? 0 : note_character_units(cursor);
        if(!newline &&
           column + units > CRAZYPOD_NOTE_WRAP_UNITS) {
            if(line >= first_line && used + 1 < size)
                output[used++] = '\n';
            ++line;
            column = 0;
            if(line >= first_line + CRAZYPOD_NOTE_WINDOW_LINES)
                break;
        }
        if(line >= first_line &&
           !(newline &&
             line >= first_line + CRAZYPOD_NOTE_WINDOW_LINES - 1)) {
            int i;

            for(i = 0; i < bytes && used + 1 < size; ++i)
                output[used++] = cursor[i];
        }
        cursor += bytes;
        if(newline) {
            ++line;
            column = 0;
        }
        else
            column += units;
    }
    output[used] = '\0';
}

const char *crazypod_ui_text_with_cursor(const char *text, size_t cursor,
                                         char *output, size_t size)
{
    size_t length;

    if(output == NULL || size < 2)
        return text;
    length = strlen(text);
    if(cursor > length)
        cursor = length;
    if(length + 2 > size) {
        length = size - 2;
        while(length > 0 &&
              ((unsigned char)text[length] & 0xc0) == 0x80)
            --length;
    }
    if(cursor > length)
        cursor = length;
    while(cursor > 0 && cursor < length &&
          ((unsigned char)text[cursor] & 0xc0) == 0x80)
        --cursor;
    memcpy(output, text, cursor);
    output[cursor] = '|';
    memcpy(output + cursor + 1, text + cursor, length - cursor);
    output[length + 1] = '\0';
    return output;
}

void crazypod_ui_text_append(char *buffer, size_t size, const char *text)
{
    size_t used = strlen(buffer);
    size_t available;
    size_t copied = 0;

    if(used >= size - 1 || text == NULL)
        return;
    available = size - used - 1;
    while(text[copied] != '\0') {
        int bytes = crazypod_ui_text_character_size(text + copied);
        int i;

        if(copied + (size_t)bytes > available)
            break;
        for(i = 0; i < bytes; ++i)
            buffer[used + copied + (size_t)i] =
                text[copied + (size_t)i];
        copied += (size_t)bytes;
    }
    buffer[used + copied] = '\0';
}

void crazypod_ui_text_backspace(char *buffer)
{
    size_t length = strlen(buffer);

    if(length == 0)
        return;
    --length;
    while(length > 0 &&
          ((unsigned char)buffer[length] & 0xc0) == 0x80)
        --length;
    buffer[length] = '\0';
}

void crazypod_ui_text_insert(char *buffer, size_t size,
                             size_t *cursor, const char *text)
{
    size_t length = strlen(buffer);
    size_t insert_length = text != NULL ? strlen(text) : 0;

    if(cursor == NULL || insert_length == 0 || length >= size - 1)
        return;
    if(*cursor > length)
        *cursor = length;
    if(insert_length > size - length - 1) {
        insert_length = size - length - 1;
        while(insert_length > 0 &&
              ((unsigned char)text[insert_length] & 0xc0) == 0x80)
            --insert_length;
    }
    memmove(buffer + *cursor + insert_length,
            buffer + *cursor, length - *cursor + 1);
    memcpy(buffer + *cursor, text, insert_length);
    *cursor += insert_length;
}

void crazypod_ui_text_backspace_at(char *buffer, size_t *cursor)
{
    size_t start;
    size_t length;

    if(cursor == NULL || *cursor == 0)
        return;
    length = strlen(buffer);
    if(*cursor > length)
        *cursor = length;
    start = *cursor - 1;
    while(start > 0 &&
          ((unsigned char)buffer[start] & 0xc0) == 0x80)
        --start;
    memmove(buffer + start, buffer + *cursor,
            length - *cursor + 1);
    *cursor = start;
}

void crazypod_ui_text_move_cursor(const char *buffer, size_t *cursor,
                                  int direction)
{
    size_t length;

    if(buffer == NULL || cursor == NULL || direction == 0)
        return;
    length = strlen(buffer);
    if(*cursor > length)
        *cursor = length;
    if(direction < 0) {
        if(*cursor == 0)
            return;
        --*cursor;
        while(*cursor > 0 &&
              ((unsigned char)buffer[*cursor] & 0xc0) == 0x80)
            --*cursor;
    }
    else {
        if(*cursor >= length)
            return;
        ++*cursor;
        while(*cursor < length &&
              ((unsigned char)buffer[*cursor] & 0xc0) == 0x80)
            ++*cursor;
    }
}
