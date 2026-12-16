#ifndef CRAZYPOD_BOOK_SESSION_H
#define CRAZYPOD_BOOK_SESSION_H

#include <stdbool.h>
#include <stdint.h>

void crazypod_book_session_reset(void);
void crazypod_book_session_begin(int book_index);
bool crazypod_book_session_load(int book_index, uint32_t offset);
void crazypod_book_session_set_error(const char *message);
bool crazypod_book_session_turn(int direction);
/* Merged wheel jump of count pages in one direction. */
bool crazypod_book_session_turn_pages(
    int direction, int count);
/* Next-page prefetch: while the reader is idle the
 * caller may load the next page into the session buffer
 * so the flip itself needs no disk read. Pending is
 * false at the book end, when the buffer already holds
 * the next page, and after a failed prefetch (retried
 * only once the page changes, never in a tick loop).
 * The caller owns the idle/disk arbitration: run this
 * only when input has been quiet and no cover probe or
 * background extraction slice is due. */
bool crazypod_book_session_prefetch_pending(void);
bool crazypod_book_session_prefetch_next(void);
int crazypod_book_session_index(void);
uint32_t crazypod_book_session_offset(void);
const char *crazypod_book_session_text(void);
bool crazypod_book_session_has_text(void);

#endif
