#ifndef CRAZYPOD_SCENE_TRANSITION_H
#define CRAZYPOD_SCENE_TRANSITION_H

#include <stdbool.h>

#include "lvgl.h"

#include "../presentation/crazypod_scene_motion.h"

bool crazypod_scene_transition_begin(
    enum crazypod_scene_motion_kind kind);
bool crazypod_scene_transition_commit(lv_obj_t *parent);
/* A successful commit drops any present queued while
 * staging the destination, so the destination cannot
 * flash on the panel ahead of the first transition
 * frame; a failed commit keeps it.
 * Commit when the caller already refreshed the destination
 * into the framebuffer (and composited any native layer
 * over it), so commit must not refresh again: a refresh
 * here also advances running animations into the capture.
 * reveal_static additionally promises the destination does
 * not change while the transition runs (the caller gates
 * its periodic updaters), so at reveal the panel already
 * shows the destination exactly and destroying the overlay
 * must not invalidate it into a duplicate full redraw. */
bool crazypod_scene_transition_commit_prepared(
    lv_obj_t *parent, bool reveal_static);
bool crazypod_scene_transition_active(void);
bool crazypod_scene_transition_owns_framebuffer(void);
void crazypod_scene_transition_service(void);
void crazypod_scene_transition_finish(void);
void crazypod_scene_transition_reset(void);

#endif
