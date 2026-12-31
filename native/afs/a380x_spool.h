/* SPDX-License-Identifier: GPL-3.0-or-later
 * What a FADEC does between the thrust that is wanted and the fuel that is given, for the two writers of
 * sim/flightmodel/engine/ENGN_thro_use (the levers in A380XAvionics, the A/THR in A380XAFS share this header).
 *
 * X-Plane's engine follows its throttle alone: from idle to 95 % of the thrust in 5.4 s, half of that inside two
 * seconds, and four engines that show the same digits at every moment. A real FADEC meters the fuel along a surge
 * margin: slowly while the core is slow, faster later (Trent 900: 15 to 95 % of the take-off thrust in 5.6 s, EASA
 * type certificate data sheet E.012, note 12), and no two engines take exactly the same time.
 *
 *   a380x_spool_step(...)   one frame: the throttle ratios to write, from the ratios that are wanted
 *
 * The steady thrust stays as it is (within 0.02 %, and TOGA is TOGA): the small differences between the engines add up
 * to nothing, also around the vertical axis. An engine is never held below the fuel its speed is good for: whatever took
 * the engines away for a moment (a replay, a bad value, idle in the flare), the thrust they still turn for is there at
 * once. Nothing here needs saving: a writer that takes over starts from what the engines get at that moment, and a flight
 * that begins in the air (also one out of a situation file) has its thrust at once. */
#ifndef A380X_SPOOL_H
#define A380X_SPOOL_H

#include <math.h>

#define A380X_SPOOL_ENGINES 4
/* Throttle ratio per second (ratio 0 = idle, 1 = TOGA; X-Plane's N2 is linear in it). The two numbers to change when
 * the engines feel too slow or too fast: at idle, and from half of the way up. Down it is quick, X-Plane's core takes its
 * three seconds anyway and each second of thrust more is runway in a take-off that is broken off (0.40: 40 m at 560 t). */
#define A380X_SPOOL_UP_IDLE 0.135
#define A380X_SPOOL_UP_HALF 0.175
#define A380X_SPOOL_DOWN 1.0

/* Roughness of the air from the load factor (g): 0 calm, 1 when it shakes by 0.1 g. Slow to come, slower to go. */
typedef struct { int known; double nz, rough; } A380XRoughAir;
static inline double a380x_rough_air(A380XRoughAir *a, double nz, double dt)
{
    double shake;
    if (!isfinite(nz)) nz = 1.0;
    if (!a->known) { a->known = 1; a->nz = nz; }
    a->nz += (nz - a->nz) * (1.0 - exp(-dt / 2.0));
    shake = fmin(10.0 * fabs(nz - a->nz), 1.0);
    return a->rough += (shake - a->rough) * (1.0 - exp(-dt / (shake > a->rough ? 1.5 : 6.0)));
}

typedef struct {
    int known;                              /* used[] is what this writer gave in the last frame */
    double fresh;                           /* s: a new flight has just begun */
    unsigned seed;
    double used[A380X_SPOOL_ENGINES];
    double wander[A380X_SPOOL_ENGINES], tremble[A380X_SPOOL_ENGINES];   /* slow and quick part, standard deviation 1 */
    A380XRoughAir air;
} A380XSpool;

/* Another writer had the engines for this frame of dt seconds (or nobody): start again from what they get. A new flight
 * stays new for a while, also when somebody else is quicker in its first frames. */
static inline void a380x_spool_release(A380XSpool *s, double dt)
{
    s->known = s->air.known = 0;
    if (dt > 0.0) s->fresh = fmax(s->fresh - fmin(dt, 0.25), 0.0);
}

/* A new flight: its engines already turn as they are wanted, so for two seconds they get that as it is. */
static inline void a380x_spool_new_flight(A380XSpool *s) { s->known = s->air.known = 0; s->fresh = 2.0; }

static inline double a380x_spool_noise(A380XSpool *s)   /* -1..1, variance 1/3 */
{
    s->seed = s->seed * 1103515245u + 12345u;
    return (double)((s->seed >> 8) & 0x7fffffu) / 4194303.5 - 1.0;
}

/* The fastest rise at a throttle ratio, per second. */
static inline double a380x_spool_up(double ratio)
{
    const double f = ratio <= 0.0 ? 0.0 : ratio >= 0.5 ? 1.0 : ratio * 2.0;
    return A380X_SPOOL_UP_IDLE + (A380X_SPOOL_UP_HALF - A380X_SPOOL_UP_IDLE) * f;
}

/* The ratio an engine turns for (X-Plane: N1 = 100 (N2/100)^3.6, N2 linear in the ratio from idle, 69 to 71 %: here the
 * highest, so never too much). */
static inline double a380x_spool_core(double n1)
{
    return n1 > 0.0 && n1 < 200.0 ? fmin(fmax((100.0 * pow(0.01 * n1, 1.0 / 3.6) - 71.0) / 29.0, 0.0), 1.0) : 0.0;
}

/* want: the ratios of the levers or of the A/THR. now: ENGN_thro_use as it is. n1: X-Plane's N1 in %, NULL when it is not
 * known. running: 0 gives the wanted ratio itself (start, stop and failures stay X-Plane's). nz: load factor in g, for the
 * roughness of the air. */
static inline void a380x_spool_step(A380XSpool *s, const double want[A380X_SPOOL_ENGINES],
                                    const float now[A380X_SPOOL_ENGINES], const double *n1,
                                    const int running[A380X_SPOOL_ENGINES],
                                    double nz, double dt, double out[A380X_SPOOL_ENGINES])
{
    /* Pace of each engine, and its place beside the common N1 (ratio 0.001 = 0.1 % N1). Both are chosen so that the
     * sum is nothing and that they do not turn the aircraft: arms 84.6 ft outside, 48.9 ft inside. */
    static const double pace[A380X_SPOOL_ENGINES] = { 1.020, 0.970, 1.005, 1.000 };
    static const double trim[A380X_SPOOL_ENGINES] = { 0.0026, -0.0031, -0.0004, 0.0009 };
    /* At idle nothing can be below: a little above, each its own. */
    static const double idle[A380X_SPOOL_ENGINES] = { 0.0045, 0.0012, 0.0030, 0.0004 };
    double shaking;
    int i;
    if (!(dt > 0.0) || !isfinite(dt)) dt = 0.0;
    if (dt > 2.0) dt = 2.0;                                 /* time sixteen times faster, eight frames a second */
    shaking = 0.0004 + 0.0040 * a380x_rough_air(&s->air, nz, dt);
    for (i = 0; i < A380X_SPOOL_ENGINES; ++i) {
        const double from = s->known ? s->used[i] : isfinite(now[i]) ? fmin(fmax((double)now[i], 0.0), 1.0) : 0.0;
        const double w = isfinite(want[i]) ? fmin(fmax(want[i], 0.0), 1.0) : from;      /* no order: as it is */
        double goal;
        /* noise with a memory of 9 s and of 0.7 s */
        s->wander[i] += -s->wander[i] * fmin(dt / 9.0, 1.0) + 1.7320508 * sqrt(fmin(2.0 * dt / 9.0, 1.0)) * a380x_spool_noise(s);
        s->tremble[i] += -s->tremble[i] * fmin(dt / 0.7, 1.0) + 1.7320508 * sqrt(fmin(2.0 * dt / 0.7, 1.0)) * a380x_spool_noise(s);
        if (!running[i] || !isfinite(want[i])) { out[i] = s->used[i] = w; continue; }
        {
            const double k = fmin(w / 0.10, 1.0);           /* 0 at idle, 1 from a tenth on */
            const double top = fmin((1.0 - w) / 0.05, 1.0); /* 0 at TOGA: nothing could be above it, so nothing is below */
            goal = w + (1.0 - k) * idle[i] + fmin(k, top) * trim[i]
                 + top * (0.0004 * s->wander[i] + shaking * s->tremble[i]);
        }
        if (!(s->fresh > 0.0)) {
            const double has = n1 ? fmax(from, a380x_spool_core(n1[i])) : from;
            goal = fmin(goal, has + a380x_spool_up(has) * pace[i] * dt);
            goal = fmax(goal, from - A380X_SPOOL_DOWN * pace[i] * dt);
        }
        out[i] = s->used[i] = fmin(fmax(goal, 0.0), 1.0);
    }
    s->known = 1;
    s->fresh = fmax(s->fresh - dt, 0.0);
}

#endif
