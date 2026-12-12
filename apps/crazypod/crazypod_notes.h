#ifndef CRAZYPOD_NOTES_H
#define CRAZYPOD_NOTES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Notes are read-only on the device. The user copies
 * UTF-8 .txt/.md files into /Notes on a computer; the
 * file name without its extension is the title. Legacy
 * notes from /.crazypod/notes are migrated into /Notes
 * once (see crazypod_notes_scan) and never deleted.
 */
#define CRAZYPOD_NOTE_TITLE_SIZE 128
#define CRAZYPOD_NOTE_NAME_SIZE 256
/* Lines wrap after this many characters in the reader.
 * Must match CRAZYPOD_NOTE_WRAP_COLUMNS in
 * ui/presentation/crazypod_ui_text.c. */
#define CRAZYPOD_NOTE_WRAP_COLUMNS 34
#define CRAZYPOD_NOTE_WINDOW_LINES 9

struct crazypod_note {
    uint32_t id;
    uint32_t size;
    uint32_t mtime;
    bool markdown;
    char title[CRAZYPOD_NOTE_TITLE_SIZE];
    char name[CRAZYPOD_NOTE_NAME_SIZE];
};

/* Loads the cached appearance only; no directory scan. */
void crazypod_notes_init(void);
/*
 * Migrates legacy notes if needed, then scans /Notes
 * and caches the list (newest modification first, title
 * ascending on ties). Call when entering Notes; list,
 * search and reader then use the cache without touching
 * the disk again.
 */
void crazypod_notes_scan(void);
int crazypod_notes_count(void);
const struct crazypod_note *crazypod_note_get(int index);
const struct crazypod_note *crazypod_note_find(uint32_t id);
int crazypod_notes_search_count(const char *query);
const struct crazypod_note *crazypod_notes_search_get(
    const char *query, int index);
/*
 * Segmented reading: the body is streamed in small
 * chunks, never loaded whole, so notes well past 64 KiB
 * read with bounded memory.
 */
int crazypod_note_line_count(uint32_t id);
bool crazypod_note_read_window(
    uint32_t id, int first_line, char *output, size_t size);
bool crazypod_note_read_range(
    uint32_t id, uint32_t offset, char *output, size_t size,
    size_t *read_count);

/* Notes-only appearance, persisted across restarts. */
bool crazypod_notes_dark(void);
bool crazypod_notes_set_dark(bool dark);
bool crazypod_notes_toggle_dark(void);

#endif
