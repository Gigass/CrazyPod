#ifndef CRAZYPOD_NOTES_CONTROLLER_H
#define CRAZYPOD_NOTES_CONTROLLER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void crazypod_notes_controller_load_reader(uint32_t id);
uint32_t crazypod_notes_controller_reader_id(void);
int crazypod_notes_controller_reader_lines(void);

const char *crazypod_notes_controller_query(void);
void crazypod_notes_controller_clear_query(void);
/* Both report whether the query actually changed, so
 * callers can skip a render for a full query or an
 * empty backspace. */
bool crazypod_notes_controller_append_query(const char *text);
bool crazypod_notes_controller_backspace_query(void);

#endif
