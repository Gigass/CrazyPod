#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "crazypod_organizer.h"
#include "../apps/crazypod/ui/features/organizer/crazypod_calendar_controller.h"

const char *crazypod_l10n_text(const char *text)
{
    return text;
}

/* Fake event store: the controller only reads through
 * count/get for the index and count queries. */
static struct crazypod_calendar_event events[] = {
    { 1, 20261216, "09:00", "today a", true },
    { 2, 20261215, "", "past", true },
    { 3, 20261216, "10:00", "today b", true },
    { 4, 20261220, "", "future", true },
    { 5, 20261216, "", "today c", false },
    { 6, 20270101, "", "next year", true },
};

int crazypod_calendar_event_count(void)
{
    return (int)(sizeof(events) / sizeof(events[0]));
}

const struct crazypod_calendar_event *
crazypod_calendar_event_get(int index)
{
    if(index < 0 || index >= crazypod_calendar_event_count())
        return NULL;
    return &events[index];
}

const struct crazypod_calendar_event *
crazypod_calendar_event_find(uint32_t id)
{
    int i;

    for(i = 0; i < crazypod_calendar_event_count(); ++i)
        if(events[i].id == id)
            return &events[i];
    return NULL;
}

uint32_t crazypod_calendar_event_add(
    int date, const char *time, const char *summary)
{
    (void)date;
    (void)time;
    (void)summary;
    return 0;
}

bool crazypod_calendar_event_update(
    uint32_t id, int date, const char *time,
    const char *summary)
{
    (void)id;
    (void)date;
    (void)time;
    (void)summary;
    return false;
}

int main(void)
{
    /* Single-pass counts must agree with probing the
     * index queries one position at a time, which is
     * what the menu code did before. */
    assert(crazypod_calendar_controller_event_count_on_date(
               20261216) == 3);
    assert(crazypod_calendar_controller_event_count_on_date(
               20261215) == 1);
    assert(crazypod_calendar_controller_event_count_on_date(
               20261217) == 0);
    assert(crazypod_calendar_controller_upcoming_event_count(
               20261216) == 5);
    assert(crazypod_calendar_controller_upcoming_event_count(
               20270101) == 1);
    assert(crazypod_calendar_controller_upcoming_event_count(
               20270102) == 0);

    assert(crazypod_calendar_controller_event_index_on_date(
               20261216, 0) == 0);
    assert(crazypod_calendar_controller_event_index_on_date(
               20261216, 1) == 2);
    assert(crazypod_calendar_controller_event_index_on_date(
               20261216, 2) == 4);
    assert(crazypod_calendar_controller_event_index_on_date(
               20261216, 3) == -1);
    assert(crazypod_calendar_controller_upcoming_event_index(
               20261216, 0) == 0);
    assert(crazypod_calendar_controller_upcoming_event_index(
               20261216, 4) == 5);
    assert(crazypod_calendar_controller_upcoming_event_index(
               20261216, 5) == -1);

    puts("crazypod_calendar_controller_host_test ok");
    return 0;
}
