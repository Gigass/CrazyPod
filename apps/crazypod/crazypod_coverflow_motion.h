#ifndef CRAZYPOD_COVERFLOW_MOTION_H
#define CRAZYPOD_COVERFLOW_MOTION_H

#include <stdbool.h>
#include <stdint.h>

/* Stock iPod Classic Cover Flow motion, strip recycling and 3D projection.
 * Pure fixed-point (signed Q16) with no LCD, LVGL or driver dependencies,
 * so the geometry, retargeting and wheel quantisation can be tested on host.
 *
 * Constants and laws match the reverse-engineered iPod Classic 1.1.2 / 2.0.4 /
 * 2.0.5 firmware (verified by AstraPod against stock emulator captures):
 * - Eye at z = 160, focal length 160 px about (160, 120), 70x70 cover quads.
 * - Centre slot (0, -9, 72.5, yaw 0 deg) projects to 128x128 px.
 * - Side slots k >= 1 at (+/- (55 + 15*(k-1)), -9, 40, +/- 90 deg).
 * - Every scroll snapshots each live cover's current pose and eases all axes
 *   (x, y, z, yaw) to the new slot over 1000 ms with E(t) = 1 - (1 - t)^5.
 * - Wheel input uses 4 raw positions per album (96 per turn), keeps the signed
 *   remainder across reversals and touches, applies the stock touch dead band
 *   (6 positions, cleared after 4 accumulated), and ignores >= 36 jumps. */

#define CRAZYPOD_FLOW_ONE 65536
#define CRAZYPOD_FLOW_CAMERA 160
#define CRAZYPOD_FLOW_HALF 35
#define CRAZYPOD_FLOW_BAND 100
#define CRAZYPOD_FLOW_SPACING 15
#define CRAZYPOD_FLOW_SCROLL_US 1000000u
/* The 200-unit visible band holds at most 14 covers at 15-unit spacing. */
#define CRAZYPOD_FLOW_MAX_VISIBLE 16
#define CRAZYPOD_FLOW_WHEEL_DIV 4
#define CRAZYPOD_FLOW_WHEEL_DEADBAND 6
#define CRAZYPOD_FLOW_WHEEL_MAX_DELTA 36
/* ceil(0.995 * 65536): switch from nearest to bilinear filtering near rest. */
#define CRAZYPOD_FLOW_LINEAR_THRESHOLD 65209

enum crazypod_flow_phase {
    CRAZYPOD_FLOW_IDLE = 0,
    CRAZYPOD_FLOW_SCROLL,
};

struct crazypod_flow_pose {
    int32_t x;
    int32_t y;
    int32_t z;
    int32_t yaw;
};

struct crazypod_flow_edge {
    int32_t x;
    int32_t top;
    int32_t bottom;
    int32_t depth;
};

struct crazypod_flow_visible {
    int album;
    struct crazypod_flow_pose pose;
    bool linear;
};

struct crazypod_flow_motion {
    int count;
    int selected;
    int first;
    int length;
    uint32_t start_us;
    enum crazypod_flow_phase phase;
    struct crazypod_flow_pose start[CRAZYPOD_FLOW_MAX_VISIBLE];
    int wheel_rem;
    int touch_threshold;
    int touch_sum;
};

/* Reset the carousel to rest on `selected` within `count` albums. */
void crazypod_flow_motion_reset(
    struct crazypod_flow_motion *motion, int count, int selected,
    uint32_t now_usec);

/* Adjust album count while preserving the current visual strip where valid. */
void crazypod_flow_motion_set_count(
    struct crazypod_flow_motion *motion, int count, uint32_t now_usec);

/* Arm the stock fresh-touch dead band without interrupting active motion or
 * discarding the signed wheel remainder. */
void crazypod_flow_motion_touch(struct crazypod_flow_motion *motion);

/* Feed raw signed wheel positions (96 per revolution). Returns the signed
 * number of album steps actually applied after clamping to [0, count - 1]. */
int crazypod_flow_motion_wheel(
    struct crazypod_flow_motion *motion, uint32_t now_usec, int delta_clicks);

/* Scroll directly by `steps` albums (used by wheel detents, remote buttons and
 * simulator keys). Returns the signed number of steps actually applied. */
int crazypod_flow_motion_scroll(
    struct crazypod_flow_motion *motion, int steps, uint32_t now_usec);

/* True while the 1000 ms ease timer is still running. */
bool crazypod_flow_motion_animating(
    const struct crazypod_flow_motion *motion, uint32_t now_usec);

/* Transition from SCROLL to IDLE once the 1000 ms timer completes, preventing
 * 32-bit microsecond wrap-around during long idle periods. Returns true if
 * the phase transitioned to IDLE on this call. */
bool crazypod_flow_motion_settle_if_done(
    struct crazypod_flow_motion *motion, uint32_t now_usec);

/* Sample all covers currently inside the visible band |x| < 100, sorted from
 * largest |x| toward centre with the highest-z cover last. */
int crazypod_flow_motion_sample(
    const struct crazypod_flow_motion *motion, uint32_t now_usec,
    struct crazypod_flow_visible out[CRAZYPOD_FLOW_MAX_VISIBLE]);

/* Project a cover's left (u = 0) and right (u = 1) vertical edges into Q16
 * LCD coordinates on a 320x240 viewport. */
void crazypod_flow_motion_project(
    struct crazypod_flow_pose pose, struct crazypod_flow_edge edges[2]);

/* Stock quintic ease-out E(t) = 1 - (1 - t)^5 in Q16. */
int32_t crazypod_flow_motion_progress(uint32_t elapsed_usec);

#endif
