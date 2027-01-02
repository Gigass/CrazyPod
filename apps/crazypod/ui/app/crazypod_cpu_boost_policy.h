#ifndef CRAZYPOD_CPU_BOOST_POLICY_H
#define CRAZYPOD_CPU_BOOST_POLICY_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Pure deadline arithmetic for the UI thread's counted CPU
 * boost. Tick values wrap like Rockbox's current_tick, so
 * every comparison is a signed 32-bit difference.
 *
 * A boost request only has to cover work that is already
 * running plus the short deferred work it schedules (the
 * longest such delay is the 120 ms menu-preview settle).
 * Work that is still active when the deadline passes --
 * animations, artwork/photo/video workers, music scan --
 * renews the deadline every UI iteration, and synchronous
 * work cannot be unboosted mid-run because the release is
 * only evaluated between iterations. Capping one request
 * therefore trims only the idle tail after the work ends,
 * never the work itself.
 */

/* Deadline for one boost request, capped at maximum ticks. */
long crazypod_cpu_boost_deadline(
    long now, int requested_ticks, int maximum_ticks);

/* True when the deadline has been reached. */
bool crazypod_cpu_boost_deadline_reached(long now, long deadline);

/*
 * Cap a main-loop wait so the loop wakes at the boost
 * deadline and releases the boost instead of sleeping
 * boosted until the next periodic wake (up to a second on
 * a static page). While boost-worthy work is active the
 * wait is unchanged: that work renews the deadline, so
 * waking for it would only add wakeups. A negative wait
 * means block indefinitely and is capped the same way.
 * When the deadline has already passed the wait is
 * returned unchanged; the caller releases before waiting.
 */
int crazypod_cpu_boost_wait_ticks(
    int wait_ticks, long now, long deadline,
    bool boosted, bool work_active);

#endif
