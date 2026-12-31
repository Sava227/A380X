/* SPDX-License-Identifier: GPL-3.0-or-later
 * Time step and body rates for control laws in X-Plane plugins (A380XAFS and A380XAvionics share this header).
 *
 * Time: the flight loop's own argument is wall time. When X-Plane cannot hold 20 frames/s it slows the simulated
 * world down, and a law that integrates wall time then runs too fast. a380x_motion_dt gives the simulated time of
 * the frame from sim/time/total_flight_time_sec; that float is coarse after some hours, so late in a flight the
 * wall time is scaled with the measured ratio of the two clocks instead.
 *
 * Rates: X-Plane 12.4 sometimes reports P, Q or R as exactly 0 for frames or seconds while the aircraft turns. A
 * rate loop kicks the surface at every such frame. a380x_motion_rates puts the rate from the attitude change there. */
#ifndef A380X_MOTION_H
#define A380X_MOTION_H

#include <math.h>

#define A380X_MOTION_FASTEST 20.0   /* X-Plane's time runs up to 16 times faster than ours; and a little room */

typedef struct {
    int clock_known, attitude_known;
    double flight_time, ratio;      /* ratio: simulated seconds per wall second, filtered */
    double flown;                   /* s of flight in the last frame, however long; 0 not known */
    double theta, phi, psi;
} A380XMotion;

static inline double a380x_motion_dt(A380XMotion *m, double wall_dt, double flight_time, int running)
{
    double step, out, frame;
    if (!(wall_dt > 0.0) || !isfinite(wall_dt)) wall_dt = 0.0;
    frame = wall_dt; m->flown = 0.0;
    if (wall_dt > 0.25) wall_dt = 0.25;
    if (!running || !isfinite(flight_time) || flight_time < 0.0) {
        m->clock_known = 0;
        return running ? wall_dt : 0.0;
    }
    if (!m->clock_known) { m->clock_known = 1; m->flight_time = flight_time; m->ratio = 1.0; return wall_dt; }
    step = flight_time - m->flight_time;
    m->flight_time = flight_time;
    /* Another flight: nothing to integrate. A long frame is none: with the time sixteen times faster and fifteen frames a second X-Plane
     * flies more than a second in each. The laws once took those for new flights and stood still in every second one: control was lost.
     * Twice the room: the frame that X-Plane flew may be longer than the one it measured. */
    if (step < 0.0 || step > fmax(1.0, 2.0 * A380X_MOTION_FASTEST * frame)) return 0.0;
    m->flown = step;
    if (frame > 0.001) {
        double r = step / frame;
        r = r > A380X_MOTION_FASTEST ? A380X_MOTION_FASTEST : r;
        m->ratio += (r - m->ratio) * (1.0 - exp(-wall_dt / 1.0));
    }
    /* Resolution of a float at this time: 2^-23 of it. While that is fine enough for this frame, the clock is right,
     * also when it stands still. */
    if (flight_time * 1.2e-7 < 0.02 * wall_dt) out = step;
    else out = wall_dt * m->ratio;
    return out > 0.25 ? 0.25 : out;
}

/* The laws give one order for each frame. Up to about 1.2 s of flight in one frame they fly well (native/afs/test/flight_bench.c), then the
 * aircraft begins to swing. */
#define A380X_MOTION_LONGEST 1.2

/* Attitude in deg, rates in deg/s (+ right wing down / nose up / nose right). dt: simulated time since the last call. */
static inline void a380x_motion_rates(A380XMotion *m, double theta, double phi, double psi, double dt,
                                      double *p, double *q, double *r)
{
    const double d2r = 0.017453292519943295;
    if (m->attitude_known && dt > 0.0 && (*p == 0.0 || *q == 0.0 || *r == 0.0) && fabs(phi - m->phi) < 10.0) {
        double dth = (theta - m->theta) / dt, dph = (phi - m->phi) / dt, dps = remainder(psi - m->psi, 360.0) / dt;
        double ct = cos(theta * d2r), st = sin(theta * d2r), cp = cos(phi * d2r), sp = sin(phi * d2r);
        double pe = dph - dps * st, qe = dth * cp + dps * ct * sp, re = dps * ct * cp - dth * sp;
        if (isfinite(pe) && isfinite(qe) && isfinite(re) && fabs(pe) < 40.0 && fabs(qe) < 20.0 && fabs(re) < 20.0) {
            if (*p == 0.0) *p = pe;
            if (*q == 0.0) *q = qe;
            if (*r == 0.0) *r = re;
        }
    }
    m->theta = theta; m->phi = phi; m->psi = psi;       /* also with dt = 0: putting the aircraft elsewhere in a pause is not a motion */
    m->attitude_known = isfinite(theta) && isfinite(phi) && isfinite(psi);
    if (!isfinite(*p)) *p = 0.0;
    if (!isfinite(*q)) *q = 0.0;
    if (!isfinite(*r)) *r = 0.0;
}

#endif
