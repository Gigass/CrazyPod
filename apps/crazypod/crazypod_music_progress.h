#ifndef CRAZYPOD_MUSIC_PROGRESS_H
#define CRAZYPOD_MUSIC_PROGRESS_H

#include <stdint.h>
#include <stdbool.h>

/* Counters describe the active pass, never an estimate of remaining time. */
enum crazypod_music_phase {
    CP_MUSIC_WAIT,
    CP_MUSIC_CHECK,
    CP_MUSIC_COUNT,
    CP_MUSIC_READ,
    CP_MUSIC_INDEX,
    CP_MUSIC_WRITE,
    CP_MUSIC_SYNC,
    CP_MUSIC_ART,
};

struct crazypod_music_progress {
    enum crazypod_music_phase phase;
    uint32_t done;
    uint32_t total;
};

/* A changed directory may grow while it is scanned. Drop the denominator
 * rather than presenting a ratio that is no longer meaningful. */
static inline bool crazypod_music_has_total(
    struct crazypod_music_progress p)
{
    return p.total != 0 && p.done <= p.total;
}

static inline unsigned crazypod_music_percent(
    struct crazypod_music_progress p)
{
    if(!crazypod_music_has_total(p))
        return 0;
    unsigned value = (unsigned)((uint64_t)p.done * 100 / p.total);
    /* The file still has to be synced, closed and renamed. */
    if(p.phase == CP_MUSIC_WRITE && value == 100)
        return 99;
    return value;
}

static inline bool crazypod_music_progress_changed(
    struct crazypod_music_progress a, struct crazypod_music_progress b)
{
    return a.phase != b.phase || a.done != b.done || a.total != b.total;
}

#endif
