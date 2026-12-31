/* SPDX-License-Identifier: GPL-3.0-or-later
 * Display helper supervision policy (pure C, no X-Plane): a380x_xpkit_adapter.inc spawns, watches and kills the
 * helper; this file decides when. Tested by test_xpkit_supervisor.c.
 *
 * Why (X-Plane session 2026-11-29): the Mac ran out of disk space and memory, and the helper's main thread stood
 * still for 15 s. It was killed and restarted, but every restart then needed 11-12 s just to create its first
 * WebKit page (0.5 s normally) and was killed by the 15 s watchdog of a running helper before its first frame.
 * After 3 restarts in 50 s the plugin gave up for the rest of the session: native PFD/ND and the native flyPad
 * ("the old version") although the Mac recovered a minute later. Now:
 *  - a helper that has not delivered its first PFD frame yet gets the startup allowance (90 s), also on a restart;
 *  - 3 quick restarts (2 s apart), then retries 30 s, 60 s, ... up to every 5 min for as long as the plugin runs:
 *    the web displays return when the Mac does. Only a helper that reports it cannot run here (exit status 2-9:
 *    wrong arguments, shared memory, protocol version, Windows WebView2 setup) ends the attempts;
 *  - a helper delivering frames for 2 min earns a fresh restart budget (a later hiccup starts quick restarts again);
 *  - after a loss the PFD/ND hold their last web frame for at most 10 s, then the native renderers draw until a new
 *    helper delivers frames (no frozen PFD while a restart waits for a busy Mac);
 *  - Windows: a helper that ended by itself or had to be killed twice in one X-Plane session takes its pictures the slower
 *    way (PNG snapshots of the browser) from then on. The faster one (Windows.Graphics.Capture) depends on the graphics
 *    driver and is what can end it; a helper that only runs slower beats one that keeps ending.
 */
#ifndef A380X_XPKIT_SUPERVISOR_H
#define A380X_XPKIT_SUPERVISOR_H

#define XPKIT_MAX_RESTARTS 3        /* quick restarts in a row ... */
#define XPKIT_RESTART_DELAY 2.0     /* ... this far apart, */
#define XPKIT_RETRY_DELAY 30.0      /* then retries after 30 s, 60 s, 120 s ... */
#define XPKIT_RETRY_MAX 300.0       /* ... and every 5 min at most */
#define XPKIT_WATCHDOG 15.0         /* helper with frames: seconds without a PFD frame or heartbeat */
#define XPKIT_STARTUP_WATCHDOG 90.0 /* helper before its first PFD frame (X-Plane loading, a restart on a busy Mac) */
#define XPKIT_HEALTHY_RESET 120.0   /* frames this long: a fresh restart budget */
#define XPKIT_PNG_AFTER 2           /* helpers lost in this X-Plane session: the next ones take PNG snapshots (Windows) */
#define XPKIT_HOLD 10.0             /* PFD/ND hold their last web frame this long after a loss, then native */

typedef struct {
    int restarts;           /* quick restarts since the last healthy period */
    int retries;            /* slow retries since then */
    unsigned spawn_seq;     /* PFD frame sequence when the running helper started */
    double first_frame_at;  /* the running helper's first PFD frame; 0 before */
    double lost_at;         /* the loss not recovered yet; 0 none */
    double watch_since;     /* last progress (PFD frame or heartbeat) */
    double watch_progress;  /* the PFD frame time seen then */
    int ended;              /* helpers that ended by themselves or were killed; kept by a380x_xpkit_sup_reset */
} A380XXpKitSupervisor;

/* The plugin was enabled or disabled: everything anew, but what this PC did to the helper is remembered. */
static inline void a380x_xpkit_sup_reset(A380XXpKitSupervisor *s)
{
    int ended = s->ended;
    *s = (A380XXpKitSupervisor){0};
    s->ended = ended;
}
/* A running helper ended by itself or was killed by the watchdog. 1: with this one the next helpers change to PNG snapshots. */
static inline int a380x_xpkit_sup_ended(A380XXpKitSupervisor *s) { return ++s->ended == XPKIT_PNG_AFTER; }
static inline int a380x_xpkit_sup_png(const A380XXpKitSupervisor *s) { return s->ended >= XPKIT_PNG_AFTER; }

/* A helper was started (first start or restart). seq/progress: the PFD frame sequence and time left by the
 * previous helper (0 on the first start). */
static inline void a380x_xpkit_sup_spawned(A380XXpKitSupervisor *s, double now, unsigned seq, double progress)
{
    s->spawn_seq = seq;
    s->first_frame_at = 0.0;
    s->watch_since = now;
    s->watch_progress = progress;
}

/* The simulator's own loop stood still: more than 1 s since the last one, or none yet since the helper's start (X-Plane
 * loading the aircraft and the scenery, for minutes: the helper has no state to draw before the first loop). */
static inline int a380x_xpkit_sup_sim_stalled(double loop_time, double now)
{
    return loop_time <= 0.0 || now - loop_time > 1.0;
}

/* Every frame while the helper runs. seq/progress: PFD frame sequence and time; sim_stalled: the simulator loop
 * itself stood still (loading), which is not the helper's fault. Returns 1 when the helper must be killed.
 * *recovered is set to 1 on the first frame after a loss (web displays again). */
static inline int a380x_xpkit_sup_watch(A380XXpKitSupervisor *s, double now, unsigned seq, double progress,
                                        int sim_stalled, int *recovered)
{
    if (recovered) *recovered = 0;
    if (seq != s->spawn_seq && !(seq & 1u) && s->first_frame_at <= 0.0) {
        s->first_frame_at = now;
        if (s->lost_at > 0.0 && recovered) *recovered = 1;
        s->lost_at = 0.0;
    }
    if (s->first_frame_at > 0.0 && now - s->first_frame_at >= XPKIT_HEALTHY_RESET) s->restarts = s->retries = 0;
    if (progress != s->watch_progress) { s->watch_progress = progress; s->watch_since = now; }
    if (sim_stalled) s->watch_since = now;
    return now - s->watch_since > (s->first_frame_at > 0.0 ? XPKIT_WATCHDOG : XPKIT_STARTUP_WATCHDOG);
}

/* The helper is gone (exited or killed). permanent: it cannot run here. Returns the delay before the next start,
 * or a negative value for none. *quick is set to 1 for a quick restart (s->restarts of XPKIT_MAX_RESTARTS). */
static inline double a380x_xpkit_sup_lost(A380XXpKitSupervisor *s, double now, int permanent, int *quick)
{
    double delay = XPKIT_RETRY_DELAY;
    if (quick) *quick = 0;
    if (s->lost_at <= 0.0) s->lost_at = now;
    s->first_frame_at = 0.0;
    if (permanent) return -1.0;
    if (s->restarts < XPKIT_MAX_RESTARTS) {
        ++s->restarts;
        if (quick) *quick = 1;
        return XPKIT_RESTART_DELAY;
    }
    for (int i = 0; i < s->retries && delay < XPKIT_RETRY_MAX; ++i) delay *= 2.0;
    if (delay > XPKIT_RETRY_MAX) delay = XPKIT_RETRY_MAX;
    ++s->retries;
    return delay;
}

/* 1 while the PFD/ND should no longer hold the last web frame of a lost helper (native until frames return). */
static inline int a380x_xpkit_sup_hold_expired(const A380XXpKitSupervisor *s, double now)
{
    return s->lost_at > 0.0 && now - s->lost_at > XPKIT_HOLD;
}

/* Exit status of a helper that cannot run here (arguments, shared memory, protocol version, WebView2 setup). */
static inline int a380x_xpkit_sup_permanent_exit(int status) { return status >= 2 && status <= 9; }

/* What the pilot reads when the web displays cannot run here, with what helps. status: the helper's exit status, 0 when it
 * could not even be started. */
static inline const char *a380x_xpkit_sup_advice(int windows, int status)
{
    if (windows && status == 9) return "The A380X displays need Microsoft Edge WebView2. Install it and restart X-Plane.";
    if (status == 4 || status == 8) return "Files of the A380X displays are missing or mixed. Press Repair in the A380X Installer.";
    if (!status) return windows ? "A380XDisplayHost.exe is missing or blocked. Allow it in the virus scanner, or press Repair in the A380X Installer."
                                : "A380XDisplayHost is missing. Press Repair in the A380X Installer.";
    return "The A380X displays cannot run here, so simple ones are used. Log.txt says why.";
}

#endif
