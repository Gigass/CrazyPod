#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "crazypod_time_sync.h"

int main(void)
{
    struct tm now;

    assert(crazypod_time_sync_parse(
        "2026-12-10 17:25:00", &now));
    assert(now.tm_year == 126);
    assert(now.tm_mon == 11);
    assert(now.tm_mday == 10);
    assert(now.tm_hour == 17);
    assert(now.tm_min == 25);
    assert(now.tm_sec == 0);

    assert(crazypod_time_sync_parse(
        "2028-02-29T23:59:59\n", &now));
    assert(now.tm_mday == 29);
    assert(crazypod_time_sync_parse(
        " 2000-01-01 00:00:00\r\n", &now));

    assert(!crazypod_time_sync_parse(
        "2026-02-29 00:00:00", &now));
    assert(!crazypod_time_sync_parse(
        "2026-13-01 00:00:00", &now));
    assert(!crazypod_time_sync_parse(
        "2026-12-10 24:00:00", &now));
    assert(!crazypod_time_sync_parse(
        "2026-12-10", &now));
    assert(!crazypod_time_sync_parse(
        "2026-12-10 17:25", &now));
    assert(!crazypod_time_sync_parse(
        "2026-12-10 17:25:00 junk", &now));
    assert(!crazypod_time_sync_parse("", &now));
    assert(!crazypod_time_sync_parse(NULL, &now));
    assert(!crazypod_time_sync_parse(
        "1999-12-31 23:59:59", &now));

    printf("crazypod time sync host tests passed\n");
    return 0;
}
