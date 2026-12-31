#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "crazypod_coverflow_motion.h"

#define ONE CRAZYPOD_FLOW_ONE
#define LCD_WIDTH 320

static struct crazypod_flow_motion m;

static double q16_to_double(int32_t value)
{
    return (double)value / (double)ONE;
}

static bool approx(double actual, double expected, double tolerance)
{
    return fabs(actual - expected) <= tolerance;
}

static const struct crazypod_flow_visible *find_cover(
    const struct crazypod_flow_visible *visible, int count, int album)
{
    int i;

    for(i = 0; i < count; ++i) {
        if(visible[i].album == album)
            return &visible[i];
    }
    return NULL;
}

static bool has_onscreen_cover(
    const struct crazypod_flow_motion *flow, uint32_t now_usec)
{
    struct crazypod_flow_visible visible[CRAZYPOD_FLOW_MAX_VISIBLE];
    int count = crazypod_flow_motion_sample(flow, now_usec, visible);
    int i;

    for(i = 0; i < count; ++i) {
        struct crazypod_flow_edge edge[2];
        int x0;
        int x1;
        int left;
        int right;

        crazypod_flow_motion_project(visible[i].pose, edge);
        assert(edge[0].depth > 0 && edge[1].depth > 0);
        assert(edge[0].bottom > edge[0].top && edge[1].bottom > edge[1].top);
        x0 = (edge[0].x + 32767) >> 16;
        x1 = (edge[1].x + 32767) >> 16;
        left = x0 < x1 ? x0 : x1;
        right = x0 < x1 ? x1 : x0;
        if(left < right && left < LCD_WIDTH && right > 0)
            return true;
    }
    return false;
}

/* Verify rest poses and projected pixel edges against the reverse-engineered
 * Apple iPod Classic 1.1.2 / 2.0.4 / 2.0.5 firmware constants. */
static void test_rest_geometry_matches_stock_firmware(void)
{
    struct crazypod_flow_visible visible[CRAZYPOD_FLOW_MAX_VISIBLE];
    struct crazypod_flow_edge edge[2];
    const struct crazypod_flow_visible *cover;
    const double right_near[3] = { 263.53, 291.76, 320.00 };
    const double right_far[3] = { 216.77, 232.26, 247.74 };
    int n;
    int k;

    crazypod_flow_motion_reset(&m, 24, 10, 0);
    assert(!crazypod_flow_motion_animating(&m, 0));
    n = crazypod_flow_motion_sample(&m, 0, visible);
    assert(n == 7);
    /* Front cover is emitted last with highest z. */
    assert(visible[n - 1].album == 10);
    for(k = 0; k < n; ++k)
        assert(visible[k].linear);

    /* Centre cover: 96..224 x 39.54..167.54 (128x128 px). */
    crazypod_flow_motion_project(visible[n - 1].pose, edge);
    assert(approx(q16_to_double(edge[0].x), 96.0, 0.08));
    assert(approx(q16_to_double(edge[1].x), 224.0, 0.08));
    assert(approx(q16_to_double(edge[0].top), 39.54, 0.08));
    assert(approx(q16_to_double(edge[0].bottom), 167.54, 0.08));
    assert(approx(q16_to_double(edge[0].bottom - edge[0].top), 128.0, 0.1));

    /* Right walls k = 1..3 and left mirror walls k = -1..-3. */
    for(k = 1; k <= 3; ++k) {
        cover = find_cover(visible, n, 10 + k);
        assert(cover != NULL);
        crazypod_flow_motion_project(cover->pose, edge);
        assert(approx(q16_to_double(edge[0].x), right_far[k - 1], 0.15));
        assert(approx(q16_to_double(edge[1].x), right_near[k - 1], 0.15));
        assert(approx(q16_to_double(edge[1].top), 37.18, 0.15));
        assert(approx(q16_to_double(edge[1].bottom), 168.94, 0.15));

        cover = find_cover(visible, n, 10 - k);
        assert(cover != NULL);
        crazypod_flow_motion_project(cover->pose, edge);
        assert(approx(q16_to_double(edge[0].x), 320.0 - right_near[k - 1],
                      0.15));
        assert(approx(q16_to_double(edge[1].x), 320.0 - right_far[k - 1],
                      0.15));
    }

    /* Even at the peak of a 0 -> 90 deg turn (~54 deg), the projected cover
     * stays completely within the CoverFlow band [28, 180]. */
    crazypod_flow_motion_scroll(&m, 1, 0);
    for(k = 0; k <= 1000; k += 10) {
        int count = crazypod_flow_motion_sample(&m, (uint32_t)k * 1000u, visible);
        int i;

        for(i = 0; i < count; ++i) {
            crazypod_flow_motion_project(visible[i].pose, edge);
            assert(q16_to_double(edge[0].top) >= 28.0);
            assert(q16_to_double(edge[1].top) >= 28.0);
            assert(q16_to_double(edge[0].bottom) <= 180.0);
            assert(q16_to_double(edge[1].bottom) <= 180.0);
        }
    }
}

static void test_quintic_ease_out_and_linear_threshold(void)
{
    struct crazypod_flow_visible visible[CRAZYPOD_FLOW_MAX_VISIBLE];
    int32_t e0 = crazypod_flow_motion_progress(0);
    int32_t e100 = crazypod_flow_motion_progress(100000u);
    int32_t e500 = crazypod_flow_motion_progress(500000u);
    int32_t e700 = crazypod_flow_motion_progress(700000u);
    int32_t e1000 = crazypod_flow_motion_progress(1000000u);
    int32_t prev = 0;
    uint32_t t;
    int n;

    assert(e0 == 0);
    assert(approx(q16_to_double(e100), 1.0 - pow(0.9, 5.0), 0.0005));
    assert(approx(q16_to_double(e500), 1.0 - pow(0.5, 5.0), 0.0005));
    assert(approx(q16_to_double(e700), 1.0 - pow(0.3, 5.0), 0.0005));
    assert(e1000 == ONE);
    assert(crazypod_flow_motion_progress(2500000u) == ONE);
    /* Quintic ease-out moves fast up front, then decelerates monotonically. */
    assert(e100 > ONE * 4 / 10);
    assert(e500 - e100 < e100 * 2);
    for(t = 0; t <= CRAZYPOD_FLOW_SCROLL_US; t += 10000u) {
        int32_t cur = crazypod_flow_motion_progress(t);

        assert(cur >= prev);
        prev = cur;
    }

    crazypod_flow_motion_reset(&m, 20, 5, 1000u);
    assert(crazypod_flow_motion_scroll(&m, 1, 1000u) == 1);
    n = crazypod_flow_motion_sample(&m, 1000u + 500000u, visible);
    assert(n > 0 && !visible[0].linear);
    n = crazypod_flow_motion_sample(&m, 1000u + 700000u, visible);
    assert(n > 0 && visible[0].linear);
}

static void test_retarget_is_continuous_and_fans_mid_scroll(void)
{
    struct crazypod_flow_visible before[CRAZYPOD_FLOW_MAX_VISIBLE];
    struct crazypod_flow_visible after[CRAZYPOD_FLOW_MAX_VISIBLE];
    const struct crazypod_flow_visible *a;
    const struct crazypod_flow_visible *b;
    int n_before;
    int n_after;
    int i;
    int32_t max_z_album6 = 0;
    uint32_t t;

    crazypod_flow_motion_reset(&m, 24, 5, 1000u);
    assert(crazypod_flow_motion_scroll(&m, 1, 1000u) == 1);

    /* Retarget +1 at t = 150 ms: every live cover must keep its exact pose. */
    n_before = crazypod_flow_motion_sample(&m, 1000u + 150000u, before);
    assert(crazypod_flow_motion_scroll(&m, 1, 1000u + 150000u) == 1);
    n_after = crazypod_flow_motion_sample(&m, 1000u + 150000u, after);
    assert(n_before > 0 && n_after > 0);
    for(i = 0; i < n_before; ++i) {
        b = find_cover(after, n_after, before[i].album);
        assert(b != NULL);
        assert(b->pose.x == before[i].pose.x);
        assert(b->pose.y == before[i].pose.y);
        assert(b->pose.z == before[i].pose.z);
        assert(b->pose.yaw == before[i].pose.yaw);
    }

    /* Album 6 was retargeted to the left wall before reaching the centre, so
     * it sweeps past in a recessed fan rather than popping forward to 72.5. */
    for(t = 0; t <= CRAZYPOD_FLOW_SCROLL_US; t += 20000u) {
        int n = crazypod_flow_motion_sample(
            &m, 1000u + 150000u + t, after);

        a = find_cover(after, n, 6);
        if(a != NULL && a->pose.z > max_z_album6)
            max_z_album6 = a->pose.z;
    }
    assert(max_z_album6 > 40 * ONE);
    assert(max_z_album6 < 145 * (ONE / 2));

    /* Mid-scroll reversal returns smoothly to the original selection. */
    crazypod_flow_motion_reset(&m, 24, 5, 5000u);
    assert(crazypod_flow_motion_scroll(&m, 1, 5000u) == 1);
    n_before = crazypod_flow_motion_sample(&m, 5000u + 120000u, before);
    assert(crazypod_flow_motion_scroll(&m, -1, 5000u + 120000u) == -1);
    n_after = crazypod_flow_motion_sample(&m, 5000u + 120000u, after);
    a = find_cover(before, n_before, 5);
    b = find_cover(after, n_after, 5);
    assert(a != NULL && b != NULL);
    assert(a->pose.x == b->pose.x && a->pose.yaw == b->pose.yaw);
    assert(crazypod_flow_motion_settle_if_done(
        &m, 5000u + 120000u + CRAZYPOD_FLOW_SCROLL_US));
    assert(m.selected == 5 && m.phase == CRAZYPOD_FLOW_IDLE);
}

/* Matches Apple's emu/r_single wheel quantisation, remainder retention across
 * reversals, fresh-touch dead band, and >= 36 jump rejection. */
static void test_stock_wheel_quantisation_remainder_and_deadband(void)
{
    crazypod_flow_motion_reset(&m, 24, 0, 0);

    /* +6, +6, +6, -6, -6 -> steps +1, +2, +1, -1, -1 (selected: 1,3,4,3,2). */
    assert(crazypod_flow_motion_wheel(&m, 40000u, 6) == 1);
    assert(m.selected == 1 && m.wheel_rem == 2);
    assert(crazypod_flow_motion_wheel(&m, 2540000u, 6) == 2);
    assert(m.selected == 3 && m.wheel_rem == 0);
    assert(crazypod_flow_motion_wheel(&m, 5040000u, 6) == 1);
    assert(m.selected == 4 && m.wheel_rem == 2);
    assert(crazypod_flow_motion_wheel(&m, 7540000u, -6) == -1);
    assert(m.selected == 3 && m.wheel_rem == 0);
    assert(crazypod_flow_motion_wheel(&m, 10040000u, -6) == -1);
    assert(m.selected == 2 && m.wheel_rem == -2);

    /* Remainder keeps its sign through reversal: +3 then -1 leaves +2. */
    crazypod_flow_motion_reset(&m, 24, 5, 0);
    assert(crazypod_flow_motion_wheel(&m, 1000u, 3) == 0);
    assert(m.wheel_rem == 3);
    assert(crazypod_flow_motion_wheel(&m, 2000u, -1) == 0);
    assert(m.wheel_rem == 2);
    assert(crazypod_flow_motion_wheel(&m, 3000u, 2) == 1);
    assert(m.selected == 6 && m.wheel_rem == 0);

    /* Fresh touch arms the 6-position dead band cleared after 4 positions. */
    crazypod_flow_motion_touch(&m);
    assert(crazypod_flow_motion_wheel(&m, 10000u, 1) == 0);
    assert(crazypod_flow_motion_wheel(&m, 20000u, 1) == 0);
    assert(crazypod_flow_motion_wheel(&m, 30000u, 1) == 0);
    assert(crazypod_flow_motion_wheel(&m, 40000u, 1) == 0);
    assert(m.touch_threshold == 0 && m.wheel_rem == 0);
    assert(crazypod_flow_motion_wheel(&m, 50000u, 4) == 1);
    assert(m.selected == 7);

    /* A fast initial move (>= 6) acts immediately and clears the dead band. */
    crazypod_flow_motion_touch(&m);
    assert(crazypod_flow_motion_wheel(&m, 60000u, 6) == 1);
    assert(m.selected == 8 && m.touch_threshold == 0 && m.wheel_rem == 2);
    assert(crazypod_flow_motion_wheel(&m, 70000u, 2) == 1);
    assert(m.selected == 9);

    /* Impossible >= 36 jump is ignored. */
    assert(crazypod_flow_motion_wheel(&m, 80000u, 36) == 0);
    assert(crazypod_flow_motion_wheel(&m, 90000u, -40) == 0);
    assert(m.selected == 9);
}

/* Stress test ported from AstraPod stock_fast_scroll.c: fast flicks to either
 * end and mid-glide reversals must never leave a blank frame. */
static void test_fast_flicks_edges_and_reversals_stay_visible(void)
{
    int direction;

    for(direction = -1; direction <= 1; direction += 2) {
        uint32_t now = 2000u;
        uint32_t t;
        int start = direction > 0 ? 0 : 255;
        int end = direction > 0 ? 255 : 0;

        crazypod_flow_motion_reset(&m, 256, start, 0);
        for(; now <= 29u * 2000u; now += 2000u)
            crazypod_flow_motion_scroll(&m, direction * 9, now);
        assert(m.selected == end);

        for(t = now; t <= now + CRAZYPOD_FLOW_SCROLL_US; t += 2000u)
            assert(has_onscreen_cover(&m, t));

        now += 480000u;
        assert(has_onscreen_cover(&m, now));
        assert(crazypod_flow_motion_scroll(&m, -direction * 9, now) ==
               -direction * 9);
        assert(m.length > 0);
        for(t = now; t <= now + CRAZYPOD_FLOW_SCROLL_US; t += 2000u)
            assert(has_onscreen_cover(&m, t));
    }
}

static void test_end_clamps_dynamic_count_and_timer_wrap(void)
{
    struct crazypod_flow_visible visible[CRAZYPOD_FLOW_MAX_VISIBLE];
    uint32_t start = UINT32_MAX - 200000u;

    /* At either boundary, further scrolling is a no-op with no bounce. */
    crazypod_flow_motion_reset(&m, 5, 0, 100u);
    assert(crazypod_flow_motion_scroll(&m, -1, 200u) == 0);
    assert(!crazypod_flow_motion_animating(&m, 200u));
    assert(crazypod_flow_motion_scroll(&m, 10, 200u) == 4);
    assert(m.selected == 4);
    assert(crazypod_flow_motion_scroll(&m, 1, 300u) == 0);
    assert(m.start_us == 200u);

    /* Dynamic album count growth and shrink stay safe. */
    crazypod_flow_motion_reset(&m, 2, 1, 0);
    assert(crazypod_flow_motion_sample(&m, 0, visible) == 2);
    crazypod_flow_motion_set_count(&m, 10, 100u);
    assert(crazypod_flow_motion_sample(&m, 100u, visible) == 5);
    crazypod_flow_motion_set_count(&m, 1, 200u);
    assert(m.selected == 0);
    assert(crazypod_flow_motion_sample(&m, 200u, visible) == 1);
    crazypod_flow_motion_set_count(&m, 0, 300u);
    assert(crazypod_flow_motion_sample(&m, 300u, visible) == 0);

    /* Unsigned 32-bit USEC_TIMER wrap-around. */
    crazypod_flow_motion_reset(&m, 10, 3, start);
    assert(crazypod_flow_motion_scroll(&m, 1, start) == 1);
    assert(crazypod_flow_motion_animating(&m, start + 500000u));
    assert(!crazypod_flow_motion_animating(
        &m, start + CRAZYPOD_FLOW_SCROLL_US));
    assert(crazypod_flow_motion_settle_if_done(
        &m, start + CRAZYPOD_FLOW_SCROLL_US));
    assert(m.phase == CRAZYPOD_FLOW_IDLE);
}

int main(void)
{
    test_rest_geometry_matches_stock_firmware();
    test_quintic_ease_out_and_linear_threshold();
    test_retarget_is_continuous_and_fans_mid_scroll();
    test_stock_wheel_quantisation_remainder_and_deadband();
    test_fast_flicks_edges_and_reversals_stay_visible();
    test_end_clamps_dynamic_count_and_timer_wrap();
    puts("crazypod_coverflow_motion_host_test: ok");
    return 0;
}
