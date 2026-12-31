/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_situation_load.h: in which order a situation is loaded, and when an automatic file is due. No X-Plane in here.
 *   START    the new flight begins at the saved place (refused: nothing has changed)
 *   SCENERY  X-Plane loads the scenery. Nothing is written before the aircraft really is at the saved place; from then on a
 *            flying aircraft is held there. If it does not get there, the load is given up and nothing was written
 *   SETTLE   first use of the file; still held until FlyByWire's modules have power and pressure, flaps and gear are where
 *            they were and the engines turn as they did
 *   FLY      let go; a few frames later, with the airspeed back, the file is used a second time: that wipes every warning,
 *            timer and mode change of the time before
 * In a replay everything waits, X-Plane shows another time then. HOLD is an order for one frame: the caller gives the aircraft back
 * in every frame that does not repeat it, so no way out of a load can leave it standing in the air.
 * GUARD goes with every frame of a load: what the plugin does at a new flight is kept away (RAT, last flight's fuel). */
#ifndef A380X_SITUATION_LOAD_H
#define A380X_SITUATION_LOAD_H
#include <math.h>
#include <string.h>

enum { SIT_IDLE, SIT_START, SIT_SCENERY, SIT_SETTLE, SIT_FLY };
enum {
    SIT_DO_START = 1, SIT_DO_GUARD = 2, SIT_DO_HOLD = 4, SIT_DO_USE = 8, SIT_DO_SPOOL = 16, SIT_DO_LET_GO = 32,
    SIT_DO_USE_AGAIN = 64, SIT_DO_END = 128,
    SIT_DO_CLOSE = 256,     /* open pages and a running preset end: they hold numbers of the old plan */
    SIT_DO_RUN = 512,       /* a pause that was there before the load is lifted: nothing settles in it */
    SIT_DO_GIVE_UP = 1024   /* l->why */
};
enum { SIT_NOT_THERE = 1, SIT_OTHER_FLIGHT, SIT_TOO_LONG };
#define SIT_SCENERY_MAX_S 60.0
#define SIT_AWAY_S 20.0         /* started, but not at the saved place: X-Plane has not done what was asked */
#define SIT_MOVED_S 2.0         /* it was there before: the pilot has begun another flight */
#define SIT_SETTLE_MIN_S 3.0
#define SIT_SETTLE_MAX_S 40.0
#define SIT_SPOOL_S 10.0        /* engines that are not there by then get their saved speed */
#define SIT_FLY_MAX_S 2.0
#define SIT_LOAD_MAX_S 180.0    /* all together, without pauses: also when X-Plane starts the flight again and again */

typedef struct {
    int phase, frames, moving, cockpit, started, settled;
    int late, why;              /* something was still missing when the time was up; why it was given up */
    double t, away, total;
} SitLoad;
typedef struct {
    double dt;                  /* real seconds since the last frame */
    int paused, replay;
    int again;                  /* since the last frame: a new flight has begun, or the aircraft was loaded again */
    int here;                   /* the aircraft is at the saved place */
    int scenery_busy;           /* sim/graphics/scenery/async_scenery_load_in_progress */
    int power, surfaces, engines, map;   /* there, or not needed */
    double ias_error_kt;
} SitLoadIn;

/* moving: saved in the air; cockpit: "Load the cockpit only", the aircraft stays where it is */
static inline void sit_load_begin(SitLoad *l, int moving, int cockpit)
{
    memset(l, 0, sizeof *l);
    l->phase = cockpit ? SIT_SETTLE : SIT_START;
    l->moving = moving && !cockpit;
    l->cockpit = cockpit;
}
static inline void sit_load_started(SitLoad *l, int ok)
{
    if (l->phase != SIT_START) return;
    l->phase = ok ? SIT_SCENERY : SIT_IDLE;
    l->frames = 0; l->t = 0.0;
}
static inline void sit_load_resume(SitLoad *l, int moving)   /* the start has loaded this plugin again (sit_note) */
{
    sit_load_begin(l, moving, 0);
    l->phase = SIT_SCENERY; l->started = 1;
}
static inline void sit_load_phase(SitLoad *l, int phase) { l->phase = phase; l->frames = 0; l->t = l->away = 0.0; }
static inline int sit_load_cockpit(SitLoad *l)
{
    switch (++l->frames) {
    case 1: return SIT_DO_GUARD | SIT_DO_CLOSE;           /* the pages change in the next frame */
    case 3: return SIT_DO_GUARD | SIT_DO_USE;
    case 6: l->phase = SIT_IDLE; return SIT_DO_GUARD | SIT_DO_USE_AGAIN | SIT_DO_END;
    default: return SIT_DO_GUARD;
    }
}
static inline int sit_load_step(SitLoad *l, const SitLoadIn *in)   /* the orders of this frame */
{
    double dt = in->dt > 0.0 ? fmin(in->dt, 0.25) : 0.0;           /* a frame that loads scenery takes seconds */
    int o, there;
    if (l->phase == SIT_IDLE) return 0;
    if (l->phase == SIT_START) return SIT_DO_START;
    if (in->again) {                                               /* our own start, or one more */
        if (l->cockpit) { l->phase = SIT_IDLE; l->why = SIT_OTHER_FLIGHT; return SIT_DO_GIVE_UP; }
        l->started = 1;
        sit_load_phase(l, SIT_SCENERY);
    }
    if (in->replay) return SIT_DO_GUARD;
    if (l->cockpit) return sit_load_cockpit(l);
    if (l->phase != SIT_SCENERY && in->paused) dt = 0.0;           /* nothing settles while X-Plane is paused */
    else ++l->frames;
    l->t += dt; l->total += dt;
    l->away = in->here || !l->started ? 0.0 : l->away + dt;
    l->why = l->away > (l->settled ? SIT_MOVED_S : SIT_AWAY_S) ? (l->settled ? SIT_OTHER_FLIGHT : SIT_NOT_THERE)
             : l->phase == SIT_SCENERY && !in->here && l->t > SIT_SCENERY_MAX_S ? SIT_NOT_THERE
             : l->total > SIT_LOAD_MAX_S ? SIT_TOO_LONG : 0;
    if (l->why) { l->phase = SIT_IDLE; return SIT_DO_GIVE_UP; }
    o = SIT_DO_GUARD | (l->moving && in->here && l->phase != SIT_FLY ? SIT_DO_HOLD : 0);
    if (l->phase == SIT_SCENERY) {
        if (in->here && ((l->frames >= 10 && l->started && !in->scenery_busy) || l->t > SIT_SCENERY_MAX_S)) {
            sit_load_phase(l, SIT_SETTLE);
            l->settled = 1;
            o |= SIT_DO_USE | SIT_DO_RUN;
        }
    } else if (in->paused || !in->here) return o;                  /* another flight: never moved back, nor used there */
    else if (l->phase == SIT_SETTLE) {
        there = in->power && in->surfaces && in->engines && in->map;
        if (!in->engines && l->t >= SIT_SPOOL_S) o |= SIT_DO_SPOOL;
        if ((there && l->t >= SIT_SETTLE_MIN_S) || l->t >= SIT_SETTLE_MAX_S) {
            l->late = !there;
            sit_load_phase(l, SIT_FLY);
            if (l->moving) o = (o & ~SIT_DO_HOLD) | SIT_DO_LET_GO;
        }
    } else if (l->frames >= 3 && (!l->moving || fabs(in->ias_error_kt) <= 10.0 || l->t >= SIT_FLY_MAX_S)) {
        l->phase = SIT_IDLE;
        o |= SIT_DO_USE_AGAIN | SIT_DO_END;
    }
    return o;
}

/* Automatic files: in the air the ring, on the ground one file of its own and only with a flight plan in the FMS. So a
 * restart after a crash, at the gate and with an empty FMS, never writes over the flight that is to be continued. */
enum { SIT_AUTO_NONE, SIT_AUTO_GROUND, SIT_AUTO_FLIGHT };
typedef struct { double since; } SitAuto;
static inline int sit_auto_due(SitAuto *a, double sim_dt, double minutes, int in_air, double height_ft, double speed_kt, int has_plan)
{
    int what = in_air ? (height_ft >= 500.0 ? SIT_AUTO_FLIGHT : SIT_AUTO_NONE)
                      : has_plan && speed_kt < 30.0 ? SIT_AUTO_GROUND : SIT_AUTO_NONE;
    if (sim_dt > 0.0) a->since += sim_dt;
    if (!(minutes > 0.0) || a->since < 60.0 * minutes || !what) return SIT_AUTO_NONE;   /* just off the ground: soon */
    a->since = 0.0;
    return what;
}
#endif
