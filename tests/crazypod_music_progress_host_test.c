#include <assert.h>
#include "crazypod_music_progress.h"

int main(void)
{
    struct crazypod_music_progress p = { CP_MUSIC_WAIT, 0, 0 };
    struct crazypod_music_progress q;

    assert(!crazypod_music_has_total(p));
    assert(crazypod_music_percent(p) == 0);
    p.phase = CP_MUSIC_COUNT;
    p.done = 3805;
    assert(!crazypod_music_has_total(p));
    p.phase = CP_MUSIC_READ;
    p.total = 3805;
    for(p.done = 0; p.done <= 3805; p.done++) {
        assert(crazypod_music_has_total(p));
        assert(crazypod_music_percent(p) == p.done * 100 / 3805);
        q = p;
        assert(!crazypod_music_progress_changed(p, q));
        ++q.done;
        assert(crazypod_music_progress_changed(p, q));
    }
    assert(!crazypod_music_has_total(p));
    assert(!crazypod_music_percent(p));
    p.done = UINT32_MAX - 1;
    p.total = UINT32_MAX;
    assert(crazypod_music_percent(p) == 99);
    ++p.done;
    assert(crazypod_music_percent(p) == 100);
    q = p;
    p.phase = CP_MUSIC_WRITE;
    assert(crazypod_music_progress_changed(p, q));
    assert(crazypod_music_percent(p) == 99);
    p.phase = CP_MUSIC_ART;
    assert(crazypod_music_percent(p) == 100);
    q = p;
    --q.total;
    assert(crazypod_music_progress_changed(p, q));
    return 0;
}
