/* SPDX-License-Identifier: GPL-3.0-or-later
 * Offline test of the display helper supervision policy (a380x_xpkit_supervisor.h). It replays the X-Plane session
 * of 2026-11-29: a helper delivering frames, a 15 s main-thread stall on a Mac out of disk space and memory, the kill,
 * restarts that need far longer than usual to deliver their first frame, and the recovery. Then the back-off of a
 * helper that keeps failing, the permanent exits, the simulator-stall exemption and the renewed budget.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "a380x_xpkit_supervisor.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

/* The plugin's side of one frame: returns 1 when the helper is killed. */
static int frame(A380XXpKitSupervisor *s, double now, unsigned seq, double progress, int *recovered)
{
    return a380x_xpkit_sup_watch(s, now, seq, progress, 0, recovered);
}

int main(void)
{
    A380XXpKitSupervisor s = {0};
    double t, delay, progress;
    unsigned seq = 0;
    int recovered = 0, quick = 0, killed = 0;

    /* First start while X-Plane loads: no frame for 60 s is still the startup allowance. */
    a380x_xpkit_sup_spawned(&s, 0.0, 0, 0.0);
    CHECK(!frame(&s, 60.0, 0, 0.0, &recovered));
    CHECK(frame(&s, 90.5, 0, 0.0, &recovered));          /* nothing at all for 90 s: killed */
    s = (A380XXpKitSupervisor){0};
    a380x_xpkit_sup_spawned(&s, 0.0, 0, 0.0);

    /* X-Plane loads for 515 s between the helper's start and the first flight loop (tester log 2026-12-18): not its
     * fault. The startup allowance runs from the first loop. */
    a380x_xpkit_sup_spawned(&s, 420.0, 0, 0.0);
    CHECK(!a380x_xpkit_sup_watch(&s, 935.0, 0, 0.0, a380x_xpkit_sup_sim_stalled(0.0, 935.0), &recovered));
    CHECK(!a380x_xpkit_sup_watch(&s, 1020.0, 0, 0.0, a380x_xpkit_sup_sim_stalled(1019.98, 1020.0), &recovered));
    CHECK(a380x_xpkit_sup_watch(&s, 1026.0, 0, 0.0, a380x_xpkit_sup_sim_stalled(1025.98, 1026.0), &recovered));
    s = (A380XXpKitSupervisor){0};
    a380x_xpkit_sup_spawned(&s, 0.0, 0, 0.0);

    /* Frames from t = 5 s at 30 Hz until the stall at 300 s. */
    for (t = 5.0; t < 300.0; t += 1.0 / 30.0) {
        seq += 2; progress = t;
        CHECK(!frame(&s, t, seq, progress, &recovered));
        CHECK(!recovered);
    }
    CHECK(s.first_frame_at > 0.0 && s.restarts == 0 && s.lost_at == 0.0);
    /* The main thread stands still: no frame, no heartbeat. 14 s is tolerated, 15 s is not. */
    CHECK(!frame(&s, 314.0, seq, progress, &recovered));
    CHECK(frame(&s, 315.1, seq, progress, &recovered));
    delay = a380x_xpkit_sup_lost(&s, 315.1, 0, &quick);
    CHECK(quick && delay == XPKIT_RESTART_DELAY && s.restarts == 1);
    CHECK(!a380x_xpkit_sup_hold_expired(&s, 320.0));       /* PFD/ND hold the last frame for a moment ... */
    CHECK(a380x_xpkit_sup_hold_expired(&s, 325.2));        /* ... then native, not a frozen PFD */

    /* The restart on the busy Mac: 11-12 s just to create the first page, the first frame after 43 s. The old
     * policy killed it after 15 s (the previous helper's frame counter was non-zero); now the startup allowance. */
    a380x_xpkit_sup_spawned(&s, 317.1, seq, progress);
    for (t = 317.1; t < 360.0; t += 0.5) {
        killed |= frame(&s, t, seq, progress, &recovered);
        CHECK(!recovered);
    }
    CHECK(!killed);
    CHECK(a380x_xpkit_sup_hold_expired(&s, 359.0));        /* native displays and flyPad meanwhile */
    seq += 1;                                              /* half-written (odd) frame: not a frame yet */
    CHECK(!frame(&s, 360.0, seq, progress, &recovered) && !recovered);
    seq += 1; progress = 360.0;
    CHECK(!frame(&s, 360.1, seq, progress, &recovered));
    CHECK(recovered);                                       /* web displays and flyPad back */
    CHECK(!a380x_xpkit_sup_hold_expired(&s, 360.1) && s.lost_at == 0.0);
    /* From now on the running watchdog: 15 s without progress kills it. */
    CHECK(frame(&s, 375.2, seq, progress, &recovered));
    delay = a380x_xpkit_sup_lost(&s, 375.2, 0, &quick);
    CHECK(quick && s.restarts == 2);

    /* A helper that never delivers: the third quick restart, then retries 30, 60, 120, 240, 300, 300 s apart. */
    delay = a380x_xpkit_sup_lost(&s, 380.0, 0, &quick);
    CHECK(quick && s.restarts == 3 && delay == XPKIT_RESTART_DELAY);
    {
        const double expected[] = {30.0, 60.0, 120.0, 240.0, 300.0, 300.0};
        for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); ++i) {
            delay = a380x_xpkit_sup_lost(&s, 400.0 + (double)i, 0, &quick);
            CHECK(!quick && delay == expected[i]);
        }
    }
    CHECK(s.lost_at == 375.2);                              /* still the first unrecovered loss */

    /* A retry that works: frames again, and after 2 min of frames a fresh budget of quick restarts. */
    a380x_xpkit_sup_spawned(&s, 1000.0, seq, progress);
    seq += 2; progress = 1003.0;
    CHECK(!frame(&s, 1003.0, seq, progress, &recovered) && recovered);
    for (t = 1003.0; t < 1124.0; t += 0.5) { seq += 2; progress = t; CHECK(!frame(&s, t, seq, progress, &recovered)); }
    CHECK(s.restarts == 0 && s.retries == 0);
    delay = a380x_xpkit_sup_lost(&s, 1130.0, 0, &quick);
    CHECK(quick && delay == XPKIT_RESTART_DELAY && s.restarts == 1);

    /* A stalled simulator loop (scenery loading) is not the helper's fault. */
    a380x_xpkit_sup_spawned(&s, 2000.0, seq, progress);
    seq += 2; progress = 2001.0;
    CHECK(!frame(&s, 2001.0, seq, progress, &recovered));
    CHECK(!a380x_xpkit_sup_watch(&s, 2030.0, seq, progress, 1, &recovered));
    CHECK(!frame(&s, 2040.0, seq, progress, &recovered));
    CHECK(frame(&s, 2045.1, seq, progress, &recovered));

    /* Permanent: the helper says it cannot run here (no further start); a crash or a kill is not permanent. */
    CHECK(a380x_xpkit_sup_lost(&s, 2046.0, 1, &quick) < 0.0 && !quick);
    CHECK(a380x_xpkit_sup_permanent_exit(2) && a380x_xpkit_sup_permanent_exit(4) && a380x_xpkit_sup_permanent_exit(9));
    CHECK(!a380x_xpkit_sup_permanent_exit(0) && !a380x_xpkit_sup_permanent_exit(1) && !a380x_xpkit_sup_permanent_exit(15));

    /* The way of the pictures on Windows: the second helper lost in a session changes it, for good, and says so once. A helper that
     * could not be started, a healthy period and a plugin switched off and on do not count and do not forget. */
    s = (A380XXpKitSupervisor){0};
    CHECK(!a380x_xpkit_sup_png(&s) && !a380x_xpkit_sup_ended(&s) && !a380x_xpkit_sup_png(&s));
    (void)a380x_xpkit_sup_lost(&s, 10.0, 0, &quick); (void)a380x_xpkit_sup_lost(&s, 12.0, 0, &quick);
    CHECK(!a380x_xpkit_sup_png(&s));
    s.first_frame_at = 20.0; CHECK(!frame(&s, 200.0, 8, 200.0, &recovered) && s.restarts == 0 && !a380x_xpkit_sup_png(&s));
    a380x_xpkit_sup_reset(&s); CHECK(s.first_frame_at == 0.0 && s.watch_progress == 0.0 && s.ended == 1);
    CHECK(a380x_xpkit_sup_ended(&s) && a380x_xpkit_sup_png(&s) && !a380x_xpkit_sup_ended(&s) && a380x_xpkit_sup_png(&s));
    a380x_xpkit_sup_reset(&s); CHECK(a380x_xpkit_sup_png(&s) && s.restarts == 0);

    /* What helps, in the pilot's words: WebView2 only on Windows, the installer for missing or mixed files. */
    CHECK(strstr(a380x_xpkit_sup_advice(1, 9), "WebView2") && !strstr(a380x_xpkit_sup_advice(0, 9), "WebView2"));
    CHECK(strstr(a380x_xpkit_sup_advice(1, 4), "Repair") && strstr(a380x_xpkit_sup_advice(1, 8), "Repair") && strstr(a380x_xpkit_sup_advice(0, 4), "Repair"));
    CHECK(strstr(a380x_xpkit_sup_advice(1, 0), "virus") && strstr(a380x_xpkit_sup_advice(0, 0), "Repair") && strstr(a380x_xpkit_sup_advice(1, 5), "Log.txt"));

    if (failures) { fprintf(stderr, "%d supervision checks failed\n", failures); return 1; }
    puts("Display helper supervision: startup allowance after a restart on a busy Mac, 10 s frame hold then native, recovery to the web displays and flyPad, 3 quick restarts then 30 s..5 min retries, renewed budget after 2 min of frames, simulator stalls exempt, permanent exits, PNG snapshots after two lost helpers passed");
    return 0;
}
