#include "config.h"

#ifdef IPOD_6G

#include <string.h>

#include "../../../crazypod_notes.h"
#include "../../presentation/crazypod_ui_text.h"
#include "crazypod_notes_controller.h"

#define CRAZYPOD_NOTES_QUERY_SIZE 33

static uint32_t reader_id;
static int reader_lines = 1;
static char query[CRAZYPOD_NOTES_QUERY_SIZE];

void crazypod_notes_controller_load_reader(uint32_t id)
{
    reader_id = id;
    /* Streamed once on open; paging then reads only
     * the visible window segment. */
    reader_lines = crazypod_note_line_count(id);
}

uint32_t crazypod_notes_controller_reader_id(void)
{
    return reader_id;
}

int crazypod_notes_controller_reader_lines(void)
{
    return reader_lines;
}

const char *crazypod_notes_controller_query(void)
{
    return query;
}

void crazypod_notes_controller_clear_query(void)
{
    query[0] = '\0';
}

bool crazypod_notes_controller_append_query(const char *text)
{
    size_t length = strlen(query);

    crazypod_ui_text_append(query, sizeof(query), text);
    return strlen(query) != length;
}

bool crazypod_notes_controller_backspace_query(void)
{
    size_t length = strlen(query);

    crazypod_ui_text_backspace(query);
    return strlen(query) != length;
}

#endif
