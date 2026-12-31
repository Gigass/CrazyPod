#include "crazypod_coverflow_motion.h"

#define FLOW_ONE CRAZYPOD_FLOW_ONE
#define FLOW_CAMERA CRAZYPOD_FLOW_CAMERA
#define FLOW_HALF CRAZYPOD_FLOW_HALF
#define FLOW_BAND CRAZYPOD_FLOW_BAND
#define FLOW_SPACING CRAZYPOD_FLOW_SPACING
#define FLOW_SCROLL_US CRAZYPOD_FLOW_SCROLL_US

static int abs_int(int value)
{
    return value < 0 ? -value : value;
}

static int32_t abs_q16(int32_t value)
{
    return value < 0 ? -value : value;
}

static int32_t mul_q16(int32_t a, int32_t b)
{
    return (int32_t)(((int64_t)a * b + (FLOW_ONE / 2)) >> 16);
}

static int clamp_album(int count, int album)
{
    if(count <= 0)
        return 0;
    if(album < 0)
        return 0;
    if(album >= count)
        return count - 1;
    return album;
}

/* Base pose for relative slot `rel` without the linear 15 * rel term. Keeping
 * the album-distance offset in 64-bit arithmetic avoids Q16 world overflow on
 * very large libraries. */
static struct crazypod_flow_pose slot_base(int rel)
{
    int sign = (rel > 0) - (rel < 0);
    struct crazypod_flow_pose pose;

    pose.x = sign * (55 - FLOW_SPACING) * FLOW_ONE;
    pose.y = -9 * FLOW_ONE;
    pose.z = rel != 0 ? 40 * FLOW_ONE : 145 * (FLOW_ONE / 2);
    pose.yaw = sign * 90 * FLOW_ONE;
    return pose;
}

static void init_rest_strip(
    struct crazypod_flow_motion *motion, uint32_t now_usec)
{
    int i;

    motion->start_us = now_usec;
    motion->phase = CRAZYPOD_FLOW_IDLE;
    if(motion->count <= 0) {
        motion->selected = 0;
        motion->first = 0;
        motion->length = 0;
        return;
    }
    motion->selected = clamp_album(motion->count, motion->selected);
    motion->first = motion->selected > 3 ? motion->selected - 3 : 0;
    motion->length = motion->count - motion->selected > 3
        ? motion->selected - motion->first + 4
        : motion->count - motion->first;
    if(motion->length > CRAZYPOD_FLOW_MAX_VISIBLE)
        motion->length = CRAZYPOD_FLOW_MAX_VISIBLE;
    for(i = 0; i < motion->length; ++i) {
        int rel = motion->first + i - motion->selected;
        struct crazypod_flow_pose pose = slot_base(rel);

        pose.x += rel * FLOW_SPACING * FLOW_ONE;
        motion->start[i] = pose;
    }
}

int32_t crazypod_flow_motion_progress(uint32_t elapsed_usec)
{
    int32_t t;
    int32_t t2;
    int32_t power;

    if(elapsed_usec >= FLOW_SCROLL_US)
        return FLOW_ONE;
    /* FLOW_SCROLL_US (1,000,000) is divisible by 32, so the numerator stays
     * within unsigned 32-bit range on ARM. */
    t = (int32_t)(((FLOW_SCROLL_US - elapsed_usec) * (FLOW_ONE / 32u)) /
                  (FLOW_SCROLL_US / 32u));
    t2 = mul_q16(t, t);
    power = mul_q16(mul_q16(t2, t2), t);
    return FLOW_ONE - power;
}

static int anchor_slot(const struct crazypod_flow_motion *motion, int slot)
{
    if(slot < 0)
        return 0;
    if(slot >= motion->length)
        return motion->length - 1;
    return slot;
}

static int32_t scroll_progress(
    const struct crazypod_flow_motion *motion, uint32_t now_usec)
{
    if(motion->phase != CRAZYPOD_FLOW_SCROLL)
        return FLOW_ONE;
    return crazypod_flow_motion_progress(now_usec - motion->start_us);
}

static struct crazypod_flow_visible eval_cover(
    const struct crazypod_flow_motion *motion, int album, int32_t e)
{
    int rel = album - motion->selected;
    int slot = album - motion->first;
    int anchor = anchor_slot(motion, slot);
    struct crazypod_flow_pose a = motion->start[anchor];
    struct crazypod_flow_pose b = slot_base(rel);
    int64_t from_slots = slot - anchor;
    int64_t to_slots = rel;
    int64_t x = (int64_t)a.x + mul_q16(b.x - a.x, e) +
        (int64_t)FLOW_SPACING *
            (from_slots * (FLOW_ONE - e) + to_slots * e);
    struct crazypod_flow_visible out;

    out.album = album;
    if(x < INT32_MIN)
        out.pose.x = INT32_MIN;
    else if(x > INT32_MAX)
        out.pose.x = INT32_MAX;
    else
        out.pose.x = (int32_t)x;
    out.pose.y = a.y + mul_q16(b.y - a.y, e);
    out.pose.z = a.z + mul_q16(b.z - a.z, e);
    out.pose.yaw = a.yaw + mul_q16(b.yaw - a.yaw, e);
    out.linear = e >= CRAZYPOD_FLOW_LINEAR_THRESHOLD;
    return out;
}

/* Binary search for the first album whose current x lies past -FLOW_BAND.
 * Because cover order and spacing are monotone, this finds the visible strip
 * in O(log N) regardless of library size or scroll burst length. */
static int find_first_visible(
    const struct crazypod_flow_motion *motion, int32_t e)
{
    int lo;
    int hi;

    if(motion->phase != CRAZYPOD_FLOW_SCROLL)
        return motion->first;
    lo = 0;
    hi = motion->count;
    while(lo < hi) {
        int mid = lo + (hi - lo) / 2;

        if(eval_cover(motion, mid, e).pose.x <= -FLOW_BAND * FLOW_ONE)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

static void snapshot_strip(
    struct crazypod_flow_motion *motion, uint32_t now_usec)
{
    struct crazypod_flow_pose next[CRAZYPOD_FLOW_MAX_VISIBLE];
    int32_t e = scroll_progress(motion, now_usec);
    int first = find_first_visible(motion, e);
    int n = 0;
    int a;
    int i;

    if(first >= motion->count && motion->count > 0)
        first = motion->count - 1;
    for(a = first; a < motion->count && n < CRAZYPOD_FLOW_MAX_VISIBLE; ++a) {
        struct crazypod_flow_pose pose;

        if(motion->phase != CRAZYPOD_FLOW_SCROLL && n == motion->length)
            break;
        pose = eval_cover(motion, a, e).pose;
        if(motion->phase == CRAZYPOD_FLOW_SCROLL &&
           pose.x >= FLOW_BAND * FLOW_ONE && n > 0)
            break;
        next[n++] = pose;
    }
    for(i = 0; i < n; ++i)
        motion->start[i] = next[i];
    motion->first = first;
    motion->length = n;
    motion->start_us = now_usec;
}

void crazypod_flow_motion_reset(
    struct crazypod_flow_motion *motion, int count, int selected,
    uint32_t now_usec)
{
    motion->count = count < 0 ? 0 : count;
    motion->selected = clamp_album(motion->count, selected);
    motion->wheel_rem = 0;
    motion->touch_threshold = 0;
    motion->touch_sum = 0;
    init_rest_strip(motion, now_usec);
}

void crazypod_flow_motion_set_count(
    struct crazypod_flow_motion *motion, int count, uint32_t now_usec)
{
    int clamped_count = count < 0 ? 0 : count;

    if(clamped_count == motion->count)
        return;
    motion->count = clamped_count;
    if(motion->count <= 0) {
        motion->selected = 0;
        motion->first = 0;
        motion->length = 0;
        motion->phase = CRAZYPOD_FLOW_IDLE;
        return;
    }
    if(motion->selected >= motion->count || motion->length <= 0 ||
       motion->phase == CRAZYPOD_FLOW_IDLE) {
        init_rest_strip(motion, now_usec);
        return;
    }
    if(motion->first >= motion->count) {
        init_rest_strip(motion, now_usec);
        return;
    }
    if(motion->first + motion->length > motion->count)
        motion->length = motion->count - motion->first;
}

void crazypod_flow_motion_touch(struct crazypod_flow_motion *motion)
{
    motion->touch_threshold = CRAZYPOD_FLOW_WHEEL_DEADBAND;
    motion->touch_sum = 0;
}

int crazypod_flow_motion_scroll(
    struct crazypod_flow_motion *motion, int steps, uint32_t now_usec)
{
    int clamped;

    if(motion->count <= 0 || steps == 0)
        return 0;
    clamped = steps;
    if(clamped < -motion->selected)
        clamped = -motion->selected;
    if(clamped > motion->count - 1 - motion->selected)
        clamped = motion->count - 1 - motion->selected;
    if(clamped == 0)
        return 0;
    if(motion->length <= 0)
        init_rest_strip(motion, now_usec);
    snapshot_strip(motion, now_usec);
    motion->selected += clamped;
    motion->phase = CRAZYPOD_FLOW_SCROLL;
    return clamped;
}

int crazypod_flow_motion_wheel(
    struct crazypod_flow_motion *motion, uint32_t now_usec, int delta_clicks)
{
    int steps;

    if(delta_clicks == 0 || motion->count <= 0)
        return 0;
    if(abs_int(delta_clicks) >= CRAZYPOD_FLOW_WHEEL_MAX_DELTA)
        return 0;
    if(abs_int(delta_clicks) < motion->touch_threshold) {
        motion->touch_sum += delta_clicks;
        if(abs_int(motion->touch_sum) >= CRAZYPOD_FLOW_WHEEL_DIV)
            motion->touch_threshold = 0;
        return 0;
    }
    motion->touch_threshold = 0;
    motion->touch_sum = 0;
    motion->wheel_rem += delta_clicks;
    steps = motion->wheel_rem / CRAZYPOD_FLOW_WHEEL_DIV;
    motion->wheel_rem -= steps * CRAZYPOD_FLOW_WHEEL_DIV;
    if(steps == 0)
        return 0;
    return crazypod_flow_motion_scroll(motion, steps, now_usec);
}

bool crazypod_flow_motion_animating(
    const struct crazypod_flow_motion *motion, uint32_t now_usec)
{
    if(motion->phase != CRAZYPOD_FLOW_SCROLL || motion->count <= 0)
        return false;
    return (now_usec - motion->start_us) < FLOW_SCROLL_US;
}

bool crazypod_flow_motion_settle_if_done(
    struct crazypod_flow_motion *motion, uint32_t now_usec)
{
    if(motion->phase != CRAZYPOD_FLOW_SCROLL)
        return false;
    if(motion->count > 0 && (now_usec - motion->start_us) < FLOW_SCROLL_US)
        return false;
    init_rest_strip(motion, now_usec);
    return true;
}

int crazypod_flow_motion_sample(
    const struct crazypod_flow_motion *motion, uint32_t now_usec,
    struct crazypod_flow_visible out[CRAZYPOD_FLOW_MAX_VISIBLE])
{
    int32_t e;
    int first;
    int limit;
    int n = 0;
    int a;

    if(motion->count <= 0 || motion->length <= 0)
        return 0;
    e = scroll_progress(motion, now_usec);
    first = find_first_visible(motion, e);
    limit = motion->phase == CRAZYPOD_FLOW_SCROLL
        ? motion->count
        : motion->first + motion->length;
    if(limit > motion->count)
        limit = motion->count;

    for(a = first; a < limit && n < CRAZYPOD_FLOW_MAX_VISIBLE; ++a) {
        struct crazypod_flow_visible v = eval_cover(motion, a, e);
        int pos;

        if(v.pose.x >= FLOW_BAND * FLOW_ONE &&
           motion->phase == CRAZYPOD_FLOW_SCROLL)
            break;
        if(v.pose.x <= -FLOW_BAND * FLOW_ONE ||
           v.pose.x >= FLOW_BAND * FLOW_ONE)
            continue;
        pos = n++;
        while(pos > 0 && abs_q16(v.pose.x) > abs_q16(out[pos - 1].pose.x)) {
            out[pos] = out[pos - 1];
            --pos;
        }
        out[pos] = v;
    }
    if(n > 1) {
        int front = n - 1;
        int i;
        struct crazypod_flow_visible front_cover;

        for(i = n - 2; i >= 0; --i) {
            if(out[i].pose.z > out[front].pose.z)
                front = i;
        }
        front_cover = out[front];
        for(i = front; i < n - 1; ++i)
            out[i] = out[i + 1];
        out[n - 1] = front_cover;
    }
    return n;
}

/* First-quadrant sine table at 5-degree steps with linear interpolation,
 * matching Apple's stock Cover Flow firmware. */
static int32_t flow_sin_q16(int32_t degrees_q16)
{
    static const int32_t table[19] = {
        0,     5712,  11380, 16962, 22415, 27697, 32768, 37590, 42126, 46341,
        50203, 53684, 56756, 59396, 61584, 63303, 64540, 65287, 65536
    };
    uint32_t angle = (uint32_t)abs_q16(degrees_q16);
    unsigned index;
    int32_t value;

    if(angle > (uint32_t)(180 * FLOW_ONE))
        angle %= (uint32_t)(360 * FLOW_ONE);
    if(angle > (uint32_t)(180 * FLOW_ONE))
        angle = (uint32_t)(360 * FLOW_ONE) - angle;
    if(angle > (uint32_t)(90 * FLOW_ONE))
        angle = (uint32_t)(180 * FLOW_ONE) - angle;
    index = angle / (uint32_t)(5 * FLOW_ONE);
    if(index > 18u)
        index = 18u;
    value = table[index];
    if(index < 18u) {
        uint32_t rem = angle - index * (uint32_t)(5 * FLOW_ONE);

        value += mul_q16(table[index + 1] - value, (int32_t)(rem / 5u));
    }
    return degrees_q16 < 0 ? -value : value;
}

/* Q8 denominator keeps the perspective divide within 32 bits on ARM. */
static int32_t flow_camera_scale(int32_t depth_q16)
{
    int32_t denom_q8 = (depth_q16 + 128) >> 8;

    if(denom_q8 <= 0)
        denom_q8 = 1;
    return (int32_t)(((uint32_t)FLOW_CAMERA * (uint32_t)FLOW_ONE * 256u) /
                     (uint32_t)denom_q8);
}

void crazypod_flow_motion_project(
    struct crazypod_flow_pose pose, struct crazypod_flow_edge edges[2])
{
    int32_t cosine = flow_sin_q16(90 * FLOW_ONE - abs_q16(pose.yaw));
    int32_t sine = flow_sin_q16(pose.yaw);
    int32_t dx = FLOW_HALF * cosine;
    int32_t dz = FLOW_HALF * sine;
    int32_t half_height = FLOW_HALF * FLOW_ONE;
    int i;

    for(i = 0; i < 2; ++i) {
        int32_t depth = FLOW_CAMERA * FLOW_ONE - (pose.z + (i != 0 ? dz : -dz));
        int32_t scale = flow_camera_scale(depth);

        edges[i].x = 160 * FLOW_ONE +
            mul_q16(pose.x + (i != 0 ? dx : -dx), scale);
        edges[i].top = 120 * FLOW_ONE + mul_q16(pose.y - half_height, scale);
        edges[i].bottom = 120 * FLOW_ONE + mul_q16(pose.y + half_height, scale);
        edges[i].depth = depth;
    }
}
