#include "config.h"

#include <stddef.h>
#include <string.h>

#include "crazypod_time_sync.h"

#ifdef IPOD_6G
#include "file.h"
#include "timefuncs.h"
#endif

#define TIME_SYNC_PATH "/.crazypod/time-sync.txt"

static bool parse_number(
    const char **cursor, int digits, int *value)
{
    const char *text = *cursor;
    int result = 0;
    int i;

    for(i = 0; i < digits; ++i) {
        if(text[i] < '0' || text[i] > '9')
            return false;
        result = result * 10 + (text[i] - '0');
    }
    *cursor = text + digits;
    *value = result;
    return true;
}

static bool expect(const char **cursor, char wanted)
{
    if(**cursor != wanted)
        return false;
    ++*cursor;
    return true;
}

static int days_in_month(int year, int month)
{
    static const int days[] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
    };
    bool leap = year % 4 == 0 &&
        (year % 100 != 0 || year % 400 == 0);

    if(month == 2 && leap)
        return 29;
    return days[month - 1];
}

bool crazypod_time_sync_parse(
    const char *text, struct tm *out)
{
    const char *cursor = text;
    int year;
    int month;
    int day;
    int hour;
    int minute;
    int second;

    if(text == NULL || out == NULL)
        return false;
    while(*cursor == ' ' || *cursor == '\t')
        ++cursor;
    if(!parse_number(&cursor, 4, &year) ||
       !expect(&cursor, '-') ||
       !parse_number(&cursor, 2, &month) ||
       !expect(&cursor, '-') ||
       !parse_number(&cursor, 2, &day))
        return false;
    if(*cursor == ' ' || *cursor == 'T')
        ++cursor;
    else
        return false;
    if(!parse_number(&cursor, 2, &hour) ||
       !expect(&cursor, ':') ||
       !parse_number(&cursor, 2, &minute) ||
       !expect(&cursor, ':') ||
       !parse_number(&cursor, 2, &second))
        return false;
    while(*cursor == ' ' || *cursor == '\t' ||
          *cursor == '\r' || *cursor == '\n')
        ++cursor;
    if(*cursor != '\0')
        return false;
    if(year < 2000 || year > 2099 ||
       month < 1 || month > 12 ||
       day < 1 || day > days_in_month(year, month) ||
       hour > 23 || minute > 59 || second > 59)
        return false;
    memset(out, 0, sizeof(*out));
    out->tm_year = year - 1900;
    out->tm_mon = month - 1;
    out->tm_mday = day;
    out->tm_hour = hour;
    out->tm_min = minute;
    out->tm_sec = second;
    out->tm_isdst = -1;
    return true;
}

void crazypod_time_sync_apply(void)
{
#ifdef IPOD_6G
    char buffer[64];
    struct tm now;
    int fd;
    int length;

    fd = open(TIME_SYNC_PATH, O_RDONLY);
    if(fd < 0)
        return;
    length = read(fd, buffer, sizeof(buffer) - 1);
    close(fd);
    /* One-shot: always remove, even on parse failure,
     * so a bad file is not retried every boot. */
    remove(TIME_SYNC_PATH);
    if(length <= 0)
        return;
    buffer[length] = '\0';
    if(!crazypod_time_sync_parse(buffer, &now))
        return;
    set_day_of_week(&now);
    set_day_of_year(&now);
    (void)set_time(&now);
#endif
}
