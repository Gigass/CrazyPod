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
/* Reader wrap: 40 half-width units per visual line
 * (CJK glyphs count 2), matching
 * ui/presentation/crazypod_ui_text.c. */
#define CRAZYPOD_NOTE_WRAP_UNITS 40
/* Reader paper shows seven whole lines (126 px at a
 * 17 px line height), matching the light reader. */
#define CRAZYPOD_NOTE_WINDOW_LINES 7

struct crazypod_note {
    uint32_t id;
    uint32_t size;
    uint32_t mtime;
    bool markdown;
    char title[CRAZYPOD_NOTE_TITLE_SIZE];
    char name[CRAZYPOD_NOTE_NAME_SIZE];
};

/* Resets caches only; no directory scan at boot. */
void crazypod_notes_init(void);
/*
 * Migrates legacy notes if needed, then scans /Notes
 * and caches the list (newest modification first, title
 * ascending on ties; at most 128 notes, the newest
 * ones). Call when entering Notes; list, search and
 * reader then use the cache without touching the disk
 * again.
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
 * read with bounded memory. A UTF-8 BOM is skipped and
 * LF, CRLF and lone-CR line endings all read as '\n'.
 * Counting lines also records line checkpoints, so
 * paging either way re-reads only a few lines.
 */
int crazypod_note_line_count(uint32_t id);
bool crazypod_note_read_window(
    uint32_t id, int first_line, char *output, size_t size);
bool crazypod_note_read_range(
    uint32_t id, uint32_t offset, char *output, size_t size,
    size_t *read_count);

#endif
