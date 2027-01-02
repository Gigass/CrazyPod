#ifndef CRAZYPOD_TIME_SYNC_H
#define CRAZYPOD_TIME_SYNC_H

#include <stdbool.h>
#include <time.h>

/* One-shot clock sync: if /.crazypod/time-sync.txt exists
 * at boot, its first line is local time in the format
 * "YYYY-MM-DD HH:MM:SS" (for example
 * "2026-12-10 17:25:00"). The value is written to the
 * RTC as local time and the file is deleted, whether or
 * not parsing succeeds, so it never applies twice. */
bool crazypod_time_sync_parse(
    const char *text, struct tm *out);
void crazypod_time_sync_apply(void);

#endif
