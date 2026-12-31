/* SPDX-License-Identifier: GPL-3.0-or-later
 * What the crew reads of the four engines and X-Plane's two-spool model does not have (docs/ENGINE_BEHAVIOUR.md): exhaust gas
 * temperature with light-up, start peak, overshoot and cooling, oil that warms up, vibration, nacelle temperature, and four
 * engines that are not one. For the displays only: nothing here goes back to X-Plane, so thrust, fuel and speeds stay its own.
 *
 *   a380x_life_step(...)         one step: the values of the four engines
 *   a380x_life_steady_egt(...)   the temperature a settled engine has
 *   a380x_life_idle_n2(...)      X-Plane's own idle speed, which the fan speed of the displays is counted from
 *
 * The state is a few temperatures. Without one (first step, a new flight) the engines are as if they had run or stood for
 * long, so nothing has to be saved for a flight to go on. */
#ifndef A380X_ENGINE_LIFE_H
#define A380X_ENGINE_LIFE_H

#include <math.h>
#include "../afs/a380x_spool.h"          /* a380x_rough_air */

enum { A380X_LIFE_ENGINES = 4 };
#define A380X_LIFE_IDLE_N2 69.5          /* until the engine was seen at idle (a380x_thrust.h A380X_XP_IDLE_N2) */
#define A380X_LIFE_FAILURE_EGT 600.0     /* X-Plane's own EGT ends at 460 C (acf _max_EGT); above this it burns */

typedef struct {
    int burning[A380X_LIFE_ENGINES], motoring[A380X_LIFE_ENGINES];      /* motoring: the starter turns it without fuel */
    double n1[A380X_LIFE_ENGINES];       /* fan speed on the A380's scale, % (a380x_thrust_shown_n1) */
    double n2[A380X_LIFE_ENGINES];       /* X-Plane's N2, the HP core, % */
    double xp_egt_c[A380X_LIFE_ENGINES]; /* X-Plane's own EGT, for its failures only; NAN = not known */
    int oil_pump_failed[A380X_LIFE_ENGINES];    /* the FWS says OIL PRESS LO then: the SD has to show why */
    double idle_n1, toga_n1;             /* limits, % */
    double sat_c, mach, altitude_ft, nz;
} A380XEngineLifeInputs;

typedef struct {
    int known;
    unsigned seed;
    double egt_c[A380X_LIFE_ENGINES], oil_c[A380X_LIFE_ENGINES], nacelle_c[A380X_LIFE_ENGINES];
    double metal[A380X_LIFE_ENGINES];    /* how far the turbine has soaked: the power it is warm for, 0..1 */
    double idle_n2[A380X_LIFE_ENGINES], seen_n2[A380X_LIFE_ENGINES];    /* 0 = not seen yet */
    double seen_throttle[A380X_LIFE_ENGINES], settled_s[A380X_LIFE_ENGINES];
    double n2[A380X_LIFE_ENGINES], flicker[A380X_LIFE_ENGINES], oil_lost[A380X_LIFE_ENGINES];    /* of the pressure, 0..1 */
    A380XRoughAir air;
} A380XEngineLife;

typedef struct {
    double egt_c[A380X_LIFE_ENGINES], oil_c[A380X_LIFE_ENGINES], oil_psi[A380X_LIFE_ENGINES], nacelle_c[A380X_LIFE_ENGINES];
    double vibration[3][A380X_LIFE_ENGINES];    /* N1, N2, N3, in the units of the SD */
} A380XEngineLifeValues;

static inline double a380x_life_clamp(double v, double low, double high) { return v < low ? low : v > high ? high : v; }
/* The share of the way to a goal that is made in dt with a time constant. */
static inline double a380x_life_way(double dt, double seconds) { return 1.0 - exp(-dt / seconds); }

/* EGT of a settled engine, C. A fit to FlyByWire's A380X engine model (its corrected EGT and fuel flow, evaluated from
 * 17 to 95 % N1, sea level to FL430, ISA -35 to +30: 1,886 points, rms 1.7 C, never more than 7 C apart). Static at
 * sea level: 18.6 % 373 C, 50 % 489, 70 % 620, 83.8 % 755; climb 800, cruise at FL350 688. */
static inline double a380x_life_steady_egt(double n1, double sat_c, double mach, double altitude_ft)
{
    const double m = a380x_life_clamp(mach, 0.0, 0.92), h = a380x_life_clamp(altitude_ft, -1000.0, 43000.0) * 1e-4;
    const double theta = (a380x_life_clamp(sat_c, -80.0, 60.0) + 273.15) / 288.15 * (1.0 + 0.2 * m * m);
    const double x = a380x_life_clamp(0.01 * n1 / sqrt(theta), 0.15, 1.05);
    return theta * (317.9 + x * (316.4 + x * (-236.2 + x * 573.1)) + m * (411.2 - 351.1 * x - 138.7 * m) + h * (14.0 * x - 11.7));
}

/* EGT during the start between the outside air (0) and idle (1), over N2 / idle N2: FlyByWire's start curve (N3 there) at
 * its corner points. Light-up near 28 % N2, the peak at 90 % of the idle speed, then it falls to idle. */
static inline double a380x_life_start_egt(double x)
{
    static const double at[] = {0.17, 0.40, 0.45, 0.50, 0.55, 0.60, 0.65, 0.70, 0.75, 0.80, 0.85, 0.90, 0.95, 1.00};
    static const double egt[] = {0.0, 0.011, 0.360, 0.486, 0.630, 0.795, 0.937, 1.036, 1.107, 1.169, 1.221, 1.231, 1.156, 1.0};
    const int last = (int)(sizeof(at) / sizeof(at[0])) - 1;
    int k = 1;
    if (!(x > at[0])) return 0.0;
    if (x >= at[last]) return 1.0;
    while (x > at[k]) ++k;
    return egt[k - 1] + (egt[k] - egt[k - 1]) * (x - at[k - 1]) / (at[k] - at[k - 1]);
}

/* X-Plane's N2 with a closed throttle is no constant: 68.4 to 69.2 % on the ground, 71 % at 190 kt. Learnt while an engine
 * stands at idle, and from one that has settled at up to three quarters of its thrust (N2 = idle + (100 - idle) * throttle):
 * until the first idle in the air the gauges stood 3 % beside the ring of the lever. throttle: ENGN_thro_use, NAN = not known;
 * at idle it is a little open too (a380x_spool.h: no engine idles like the other). */
static inline double a380x_life_idle_n2(A380XEngineLife *s, int i, int burning, double throttle, double n2, double dt)
{
    const double open = fmax(throttle, 0.0), closed = open < 0.75 ? (n2 - 100.0 * open) / (1.0 - open) : 0.0;
    const double rate = s->seen_n2[i] > 0.0 && dt > 0.0 ? fabs(n2 - s->seen_n2[i]) / dt : 1.0;
    const double moved = dt > 0.0 ? fabs(throttle - s->seen_throttle[i]) / dt : 1.0;
    s->settled_s[i] = rate < 0.2 && moved < 0.01 ? s->settled_s[i] + dt : 0.0;
    if (burning && closed > 66.0 && closed < 80.0 && (throttle <= 0.02 ? rate < 0.5 : s->settled_s[i] > 2.0))
        s->idle_n2[i] = s->idle_n2[i] > 0.0 ? s->idle_n2[i] + (closed - s->idle_n2[i]) * a380x_life_way(fmin(dt, 2.0), 3.0) : closed;
    s->seen_throttle[i] = throttle;
    s->seen_n2[i] = n2;
    return s->idle_n2[i] > 0.0 ? s->idle_n2[i] : A380X_LIFE_IDLE_N2;
}

/* The exhaust without a fire, after dt: FlyByWire's two rates, quick to 135 C above the air, then slow. blown: the starter
 * turns the core and blows it cold. */
static inline double a380x_life_cooled(double egt_c, double sat_c, double n2, int blown, double dt)
{
    const double above = egt_c - sat_c;
    if (blown) return egt_c + (fmin(12.0, above) - above) * a380x_life_way(dt, 700.0 / fmax(n2, 5.0));
    if (above > 140.0) return egt_c + (135.0 - above) * a380x_life_way(dt, 38.8);
    return egt_c + (fmin(30.0, above) - above) * a380x_life_way(dt, 1374.0);
}

static inline double a380x_life_noise(A380XEngineLife *s)      /* -1..1 */
{
    s->seed = s->seed * 1103515245u + 12345u;
    return (double)((s->seed >> 8) & 0x7fffffu) / 4194303.5 - 1.0;
}

static inline void a380x_life_step(A380XEngineLife *s, const A380XEngineLifeInputs *in, double dt, A380XEngineLifeValues *out)
{
    /* Engines of one aircraft: age and tolerances. EGT for the same thrust, light-up, oil, balance of the three shafts. */
    static const double egt_own[A380X_LIFE_ENGINES] = {5.0, -8.0, 11.0, -3.0};           /* C at take-off power */
    static const double light_own[A380X_LIFE_ENGINES] = {0.000, 0.022, 0.010, 0.034};    /* of the idle N2 later */
    static const double oil_own[A380X_LIFE_ENGINES] = {2.0, -3.0, 4.0, -1.0};            /* C, and psi at half */
    static const double vibration_own[3][A380X_LIFE_ENGINES] = {
        {0.42, 0.27, 0.51, 0.33}, {0.24, 0.35, 0.19, 0.29}, {0.31, 0.22, 0.38, 0.26}};
    const double span = in->toga_n1 > in->idle_n1 ? in->toga_n1 - in->idle_n1 : 70.0;
    double rough;
    int i, k;
    if (!(dt > 0.0) || !isfinite(dt)) dt = 0.0;
    if (dt > 2.0) dt = 2.0;
    rough = a380x_rough_air(&s->air, in->nz, dt);
    for (i = 0; i < A380X_LIFE_ENGINES; ++i) {
        const double n2 = isfinite(in->n2[i]) ? fmax(in->n2[i], 0.0) : 0.0, n1 = isfinite(in->n1[i]) ? fmax(in->n1[i], 0.0) : 0.0;
        const double power = in->burning[i] ? a380x_life_clamp((n1 - in->idle_n1) / span, 0.0, 1.1) : 0.0;
        const double x = n2 / (s->idle_n2[i] > 0.0 ? s->idle_n2[i] : A380X_LIFE_IDLE_N2), turning = fmin(x, 1.0);
        double goal, seconds;
        if (!s->known) {
            s->n2[i] = n2;
            s->metal[i] = power;
            s->oil_c[i] = in->burning[i] ? 74.0 + 0.2 * in->sat_c + 38.0 * power : in->sat_c;
            s->nacelle_c[i] = in->burning[i] ? 120.0 + 0.35 * in->sat_c + 130.0 * power : in->sat_c;
        }
        s->flicker[i] += -s->flicker[i] * fmin(dt / 2.5, 1.0) + 1.7320508 * sqrt(fmin(2.0 * dt / 2.5, 1.0)) * a380x_life_noise(s);
        /* ---- exhaust gas ---- */
        if (in->burning[i]) {
            const double cold = a380x_life_clamp((75.0 - s->oil_c[i]) / 60.0, 0.0, 1.0), rate = dt > 0.0 ? (n2 - s->n2[i]) / dt : 0.0;
            const int start = x < 0.96;
            const double was = s->egt_c[i];
            goal = a380x_life_steady_egt(fmax(n1, in->idle_n1), in->sat_c, in->mach, in->altitude_ft) + egt_own[i] * (0.4 + 0.6 * power);
            if (start) {                                                        /* light-up, peak, idle */
                const double later = light_own[i] * a380x_life_clamp((0.95 - x) / 0.3, 0.0, 1.0);
                goal = in->sat_c + (goal - in->sat_c) * a380x_life_start_egt(x - later);
            } else {
                /* More fuel than the speed needs while it accelerates, less while it slows down; and the clearances
                 * of a turbine that is not yet warm for this power cost some degrees, more after a short taxi. */
                goal += a380x_life_clamp(9.0 * rate, -45.0, 45.0);
                goal += power > s->metal[i] ? (18.0 + 14.0 * cold) * (power - s->metal[i]) : 10.0 * (s->metal[i] - power);
            }
            goal += 0.8 * s->flicker[i];
            if (goal > 820.0) goal = 820.0 + 28.0 * (1.0 - exp((820.0 - goal) / 28.0));     /* a healthy engine: no amber (850) */
            if (isfinite(in->xp_egt_c[i]) && in->xp_egt_c[i] > A380X_LIFE_FAILURE_EGT) goal = fmax(goal, in->xp_egt_c[i]);
            s->egt_c[i] = s->known ? was + (goal - was) * a380x_life_way(dt, goal > was ? 1.2 : 1.8) : goal;
            if (start && s->known)      /* what is still warm from the last run */
                s->egt_c[i] = fmax(s->egt_c[i], a380x_life_cooled(was, in->sat_c, n2, 1, dt));
        } else {
            s->egt_c[i] = s->known ? a380x_life_cooled(s->egt_c[i], in->sat_c, n2, in->motoring[i], dt) : in->sat_c;
        }
        s->metal[i] += (power - s->metal[i]) * a380x_life_way(dt, power > s->metal[i] ? 75.0 : 120.0);
        /* ---- oil: 40 C, the least for take-off power, two to five minutes after a cold start ---- */
        goal = in->burning[i] ? 74.0 + 0.2 * in->sat_c + 38.0 * power + oil_own[i] : in->sat_c;
        seconds = in->burning[i] ? 260.0 / (1.0 + 1.5 * power) : 6000.0;
        s->oil_c[i] += (goal - s->oil_c[i]) * a380x_life_way(dt, seconds);
        goal = in->burning[i] ? 120.0 + 0.35 * in->sat_c + 130.0 * power : in->sat_c;
        s->nacelle_c[i] += (goal - s->nacelle_c[i]) * a380x_life_way(dt, in->burning[i] ? 200.0 : 3000.0);
        s->oil_lost[i] += ((in->oil_pump_failed[i] ? 1.0 : 0.0) - s->oil_lost[i]) * a380x_life_way(dt, 1.5);
        out->egt_c[i] = s->egt_c[i];
        out->oil_c[i] = s->oil_c[i];
        out->nacelle_c[i] = s->nacelle_c[i];
        /* FlyByWire's oil pressure of the core speed; cold oil is thick. */
        out->oil_psi[i] = fmax(0.0, -0.88921 + 0.23711 * n2 + 0.00682 * n2 * n2 + 0.5 * oil_own[i] * turning) *
                          (1.0 + 0.22 * a380x_life_clamp((55.0 - s->oil_c[i]) / 55.0, 0.0, 1.0)) * (1.0 - s->oil_lost[i]);
        /* ---- vibration: grows with the speed; the fan has its worst speed in the band the FADEC keeps out of
         * (62.5-73.5 %), the core one on the way up during a start ---- */
        for (k = 0; k < 3; ++k) {
            const double speed = k == 0 ? n1 / 85.0 : 0.01 * n2, band = k == 0 ? (n1 - 68.0) / 5.0 : (x - 0.62 - 0.05 * k) / 0.10;
            double v = vibration_own[k][i] * (0.35 * fmin(4.0 * speed, 1.0) + 0.65 * speed * speed + (k == 0 ? 0.55 : 0.9) * exp(-band * band));
            v += fmin(speed, 1.0) * (0.03 * s->flicker[i] + (k == 0 ? 0.35 : 0.10) * rough);
            out->vibration[k][i] = a380x_life_clamp(v, 0.0, 9.9);
        }
        s->n2[i] = n2;
    }
    s->known = 1;
}

#endif
