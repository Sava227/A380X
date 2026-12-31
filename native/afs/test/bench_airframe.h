/* SPDX-License-Identifier: GPL-3.0-or-later
 * Bench airframe of the A380X for the flight-control and autoflight tests: a 6-degree-of-freedom strip model
 * of the lifting surfaces in A380X-XP12.acf (positions, chords, sweep, control-surface spans and chord ratios,
 * airfoil slopes), with the aircraft file's landing gear, engines and unit inertias. It is NOT X-Plane's flight
 * model (no propwash, no fuselage cross flow, simple finite-wing correction), but it has the same geometry, the
 * same control travel and rates, and the same order of events in a frame: plugins write the orders, then the
 * flight model integrates one frame with them.
 *
 * Multipliers (uncertainty of X-Plane's real derivatives): k_elev, k_ail, k_rud, k_ths (control power), k_damp (rate
 * damping); the static stability follows the CG.
 * An engine that is out (dead): its thrust goes within a second and the fan windmills.
 * Body axes: x forward, y right, z down. Angles rad inside, degrees in the interface. */
#ifndef A380_PLANT_H
#define A380_PLANT_H
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "../a380x_spool.h"

#define PL_PI 3.14159265358979323846
#define PL_D2R (PL_PI / 180.0)
#define PL_R2D (180.0 / PL_PI)
#define PL_G 9.80665
#define PL_FT 0.3048
#define PL_KT 0.5144444444444445
#define PL_MAX_STRIPS 160

typedef struct {
    double r[3], e[3], n[3], c[3];  /* position from the aircraft datum, unit span / lift-normal / chord vectors (body) */
    double area, chord;             /* m2, m */
    double slope;                   /* lift slope per deg in the plane normal to the span, finite wing included */
    double k3d;                     /* finite-wing part of the slope (for ground effect) */
    double alpha0;                  /* zero-lift angle, deg */
    int kind;                       /* 0 wing, 1 tailplane, 2 fin */
    int side;                       /* +1 right, -1 left, 0 centre */
    double tau_elev, tau_ail, tau_rud;   /* control effectiveness (0 = none here) */
    double flap_cl, flap_cm, slat_inc, spoi, sbrk;
    double cos_sweep;
} PlStrip;

typedef struct {
    /* configuration */
    double mass, J_pitch, J_roll, J_yaw;    /* kg, m2 */
    double cg_z_ft, cg_y_ft;
    double k_elev, k_ail, k_rud, k_ths, k_damp, k_fus;
    double ail_v1, ail_v2, ail_rat2;        /* aileron lockout schedule of the aircraft file, kt */
    double elev_rate, ail_rate, rud_rate;   /* deg/s */
    double gnd;                             /* runway elevation, m */
    double wind_n, wind_e;                  /* wind at 10 m toward north / east, m/s */
    double shear;                           /* 1: logarithmic wind profile below 100 m */
    double turb;                            /* gust intensity, m/s rms */
    double mu_brake;                        /* braking friction 0..0.35 */
    double grip;                            /* the most side force of a tyre, share of its load: 0.65 dry, 0.3 wet */
    double nose_steer_deg;                  /* nose-wheel angle */
    double flap_deg, slat, gear, spoiler, gnd_spoiler;   /* 0..32 deg, 0..1 */
    double thr[4];                          /* throttle ratio 0..1 (0.04 idle floor applied) */
    double spool_up, spool_dn;              /* s */
    double thrust_max;                      /* N per engine */
    /* X-Plane's own engine of this aircraft as recorded on 23 Dec (docs/ENGINE_BEHAVIOUR.md: speed within 0.6 % N2 while
     * it accelerates, 1.3 % while it slows down), behind the metering both throttle writers share: the levers (0) and the
     * A/THR (1), each with its own, and only the levers know N1 */
    int recorded_engine, writer;
    double given[4], fuel[4], n2[4], idle_n2;
    int dead[4]; double gone[4];            /* failed engines; 0..1: how much of the thrust has gone */
    A380XSpool spool[2];
    /* orders: ratio -1..1 (+ nose up / right wing down / nose right), stabiliser deg (+ nose up) */
    double o_elev, o_ail, o_rud, ths;
    /* state */
    double N, E, h;                         /* m (h above sea level) */
    double vn, ve, vd;                      /* m/s inertial */
    double phi, theta, psi;
    double p, q, r;
    double de, da, dr;                      /* surface positions, deg */
    double fr[4];
    double gu, gv, gw, gp;                  /* gusts in body axes, m/s; roll gust rad/s */
    /* outputs */
    double ias, tas, mach, alpha, beta, nz, ny, gamma, gs, trk, qbar, cl_w;
    double ax_path;                         /* m/s2 of airspeed change from the inertial acceleration */
    int on_ground, main_gnd, nose_gnd;
    double td_vs, td_lat, td_n, td_pitch, td_bank, td_drift;   /* first touchdown */
    double gear_force[5], gear_M;
    double ge;                              /* ground effect, share of the estimate */
    int touched;
    double t;
    unsigned seed;
    int ns;
    PlStrip s[PL_MAX_STRIPS];
    double wing_area, wing_span, tail_area, tail_span;
} Plant;

static double pl_clamp(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }
static double pl_recorded_thrust(double n2) { double n = pow(n2 / 100, 3.6); return pow(n, 2.84 - 1.04 * n); }
static double pl_rand(Plant *b) { b->seed = b->seed * 1103515245u + 12345u; return ((b->seed >> 8) & 0x7fffff) / (double)0x7fffff * 2.0 - 1.0; }
static double pl_tau(double cf) { double t = acos(2.0 * cf - 1.0); return 1.0 - (t - sin(t)) / PL_PI; }
static double pl_eta(double d) { d = fabs(d); return d < 10 ? 0.85 : d < 30 ? 0.85 - (d - 10) * 0.0125 : 0.60; }

static void pl_segment(Plant *b, int kind, int side, double x, double y, double z, double semi, double cr, double ct,
                       double sweep, double dihed, double a0, double al0, const int *elev, const int *ail, const int *rud,
                       const int *flap, const int *slat, const int *spoi, const int *sbrk, const int *has,
                       double cf_r, double cf_t)
{
    int i, k;
    double sl = sin(sweep * PL_D2R), cl = cos(sweep * PL_D2R), sd = sin(dihed * PL_D2R), cd = cos(dihed * PL_D2R);
    for (i = 0; i < 10; ++i) {
        PlStrip *s;
        double f = (i + 0.5) / 10.0, c = (cr + (ct - cr) * f) * PL_FT, cf = cf_r + (cf_t - cf_r) * f, nx, ny, nz, m;
        if (has && !has[i]) continue;
        s = &b->s[b->ns++];
        memset(s, 0, sizeof(*s));
        s->kind = kind; s->side = side; s->cos_sweep = cl;
        /* unit span vector in body axes */
        s->e[0] = -sl; s->e[1] = (side < 0 ? -1.0 : 1.0) * cl * cd; s->e[2] = -cl * sd;
        s->r[0] = -(z + semi * sl * f) * PL_FT;
        s->r[1] = (x + (side < 0 ? -1.0 : 1.0) * semi * cl * cd * f) * PL_FT;
        s->r[2] = -(y + semi * cl * sd * f) * PL_FT;
        s->area = c * (semi * PL_FT / 10.0) * cl;
        s->chord = c;
        /* lift normal = e x X (up for the right wing), mirrored for the left; fin: to the right */
        nx = 0.0; ny = s->e[2]; nz = -s->e[1];
        if (side < 0) { ny = -ny; nz = -nz; }
        if (kind == 2) { ny = 1.0; nz = 0.0; }
        m = sqrt(nx * nx + ny * ny + nz * nz);
        s->n[0] = nx / m; s->n[1] = ny / m; s->n[2] = nz / m;
        /* chord vector: X projected normal to the span */
        {
            double d = s->e[0], cx = 1.0 - d * s->e[0], cy = -d * s->e[1], cz = -d * s->e[2];
            m = sqrt(cx * cx + cy * cy + cz * cz);
            s->c[0] = cx / m; s->c[1] = cy / m; s->c[2] = cz / m;
        }
        s->slope = a0; s->alpha0 = al0;
        k = i;
        if (elev && elev[k]) s->tau_elev = pl_tau(cf);
        if (ail && ail[k]) s->tau_ail = pl_tau(cf);
        if (rud && rud[k]) s->tau_rud = pl_tau(cf);
        if (flap && flap[k]) { s->flap_cl = 1.16 * 1.79; s->flap_cm = -0.379; }   /* Fowler area and gap effect included */
        if (slat && slat[k]) s->slat_inc = 8.0;
        if (spoi && spoi[k]) s->spoi = 1.0;
        if (sbrk && sbrk[k]) s->sbrk = 1.0;
    }
}

static void plant_geometry(Plant *b)
{
    static const int f0[10] = {0,0,0,0,1,1,1,1,1,1}, s0[10] = {0,0,0,0,0,1,1,1,1,1}, b0[10] = {0,0,0,0,0,0,1,1,1,1};
    static const int a2[10] = {0,0,0,0,0,0,0,0,0,1}, f2[10] = {1,1,1,1,1,1,1,1,1,0}, s2[10] = {1,1,0,0,1,1,1,1,0,0};
    static const int p2[10] = {0,0,0,0,1,1,1,1,0,0}, b2[10] = {1,1,1,1,0,0,0,0,0,0};
    static const int f4[10] = {1,1,1,1,1,1,1,1,1,0}, p4[10] = {0,1,1,1,1,1,1,0,0,0}, all[10] = {1,1,1,1,1,1,1,1,1,1};
    static const int a6[10] = {0,1,1,1,1,1,1,1,0,0}, e8[10] = {0,1,1,1,1,1,1,1,1,0};
    const double aw = 0.118, atl = 0.105, av = 0.1083, al0 = -2.1;
    int i, k;
    b->ns = 0;
    for (k = 0; k < 2; ++k) {
        int sd = k ? 1 : -1;
        double g = sd;
        pl_segment(b, 0, sd, 0.0, -2.3, 68.2, 45, 61, 46.5, 33.5, 9.6, aw, al0 - 0.4, 0, 0, 0, f0, s0, 0, b0, 0, .26, .26);
        pl_segment(b, 0, sd, g * 37.0, 3.958, 93.04, 20, 46.5, 40, 38, 9.2, aw, al0, 0, a2, 0, f2, s2, p2, b2, 0, .27, .37);
        pl_segment(b, 0, sd, g * 52.557, 6.478, 105.35, 38, 40, 28.5, 33.5, 8.8, aw, al0, 0, 0, 0, f4, f4, p4, all, 0, .26, .26);
        pl_segment(b, 0, sd, g * 83.871, 11.325, 126.324, 51, 28.5, 11, 33.5, 8.4, aw, al0, 0, a6, 0, 0, 0, 0, 0, 0, .27, .37);
        pl_segment(b, 1, sd, 0.0, 11.57, 196.27, 58.88, 32.7, 13.4, 34, 6, atl, 0, e8, 0, 0, 0, 0, 0, 0, 0, .33, .25);
    }
    pl_segment(b, 2, 0, 0.0, 17.44, 179.87, 20, 26.5, 23.84, 54, 90, av, 0, 0, 0, 0, 0, 0, 0, 0, 0, .3, .3);
    pl_segment(b, 2, 0, 0.0, 17.63, 186.84, 62.87, 39.57, 15.42, 40.5, 90, av, 0, 0, 0, all, 0, 0, 0, 0, 0, .28, .30);
    /* finite-wing corrections */
    {
        double sw = 0, st = 0, sv = 0, bw = 77.05, bt = 2 * 58.88 * cos(34 * PL_D2R) * PL_FT, bv = (62.87 * cos(40.5 * PL_D2R) + 11.76) * PL_FT;
        for (i = 0; i < b->ns; ++i) { if (b->s[i].kind == 0) sw += b->s[i].area; else if (b->s[i].kind == 1) st += b->s[i].area; else sv += b->s[i].area; }
        b->wing_area = sw; b->wing_span = bw; b->tail_area = st; b->tail_span = bt;
        for (i = 0; i < b->ns; ++i) {
            PlStrip *s = &b->s[i];
            double ar = s->kind == 0 ? bw * bw / sw : s->kind == 1 ? bt * bt / st : 1.6 * bv * bv / sv;
            s->k3d = s->slope * PL_R2D * s->cos_sweep / (PL_PI * ar * 0.9);
        }
    }
}

static double pl_sigma(double h_m) { return h_m < 11000 ? pow(1 - 0.0065 * h_m / 288.15, 4.2559) : 0.29708 * exp(-(h_m - 11000) / 6341.6); }
static double pl_sound(double h_m) { double T = h_m < 11000 ? 288.15 - 0.0065 * h_m : 216.65; return sqrt(1.4 * 287.05 * T); }

/* Mass and fuel, kg: the moments of inertia as X-Plane adds them up (Cycle Dump.txt of 2026-12-20: shell, engines
 * and tanks with their radii of gyration). */
static void plant_load(Plant *b, double mass, double fuel)
{
    const double e = 25554.32, s = mass - e - fuel;
    b->mass = mass;
    b->J_pitch = (s * 14.48 * 14.48 + e * 4.27 * 4.27 + fuel * 8.81 * 8.81) / mass;
    b->J_roll = (s * 11.58 * 11.58 + e * 21.10 * 21.10 + fuel * 9.71 * 9.71) / mass;
    b->J_yaw = (s * 18.06 * 18.06 + e * 21.46 * 21.46 + fuel * 12.65 * 12.65) / mass;
}

static void plant_init(Plant *b)
{
    memset(b, 0, sizeof(*b));
    plant_load(b, 430000, 100000); b->ge = 1;
    b->cg_z_ft = 99.1; b->cg_y_ft = 2.8;
    b->k_elev = b->k_ail = b->k_rud = b->k_ths = b->k_damp = 1.0; b->k_fus = 0.7;
    b->ail_v1 = 200; b->ail_v2 = 250; b->ail_rat2 = 0;
    b->elev_rate = 60; b->ail_rate = 50; b->rud_rate = 60;
    b->spool_up = 3.0; b->spool_dn = 2.4; b->thrust_max = 72000 * 4.4482;
    b->seed = 12345u; b->h = 3000; b->shear = 1; b->idle_n2 = 70.9; b->grip = 0.65;
    plant_geometry(b);
}

/* body -> NED */
static void pl_rot(const Plant *b, const double v[3], double o[3])
{
    double cf = cos(b->phi), sf = sin(b->phi), ct = cos(b->theta), st = sin(b->theta), cp = cos(b->psi), sp = sin(b->psi);
    o[0] = ct * cp * v[0] + (sf * st * cp - cf * sp) * v[1] + (cf * st * cp + sf * sp) * v[2];
    o[1] = ct * sp * v[0] + (sf * st * sp + cf * cp) * v[1] + (cf * st * sp - sf * cp) * v[2];
    o[2] = -st * v[0] + sf * ct * v[1] + cf * ct * v[2];
}
static void pl_unrot(const Plant *b, const double v[3], double o[3])
{
    double cf = cos(b->phi), sf = sin(b->phi), ct = cos(b->theta), st = sin(b->theta), cp = cos(b->psi), sp = sin(b->psi);
    o[0] = ct * cp * v[0] + ct * sp * v[1] - st * v[2];
    o[1] = (sf * st * cp - cf * sp) * v[0] + (sf * st * sp + cf * cp) * v[1] + sf * ct * v[2];
    o[2] = (cf * st * cp + sf * sp) * v[0] + (cf * st * sp - sf * cp) * v[1] + cf * ct * v[2];
}

/* roll-control order -> surface effect ratio: aileron lockout with speed */
static double pl_ail_ratio(const Plant *b, double ias)
{
    if (ias <= b->ail_v1) return 1.0;
    if (ias >= b->ail_v2) return b->ail_rat2;
    return 1.0 + (b->ail_rat2 - 1.0) * (ias - b->ail_v1) / (b->ail_v2 - b->ail_v1);
}

static void pl_wind(const Plant *b, double w[3])
{
    double h = fmax(b->h - b->gnd, 0.0), f = 1.0;
    if (b->shear > 0) f = h >= 100 ? log(100 / 0.05) / log(10 / 0.05) : log(fmax(h, 1.0) / 0.05) / log(10 / 0.05);
    w[0] = b->wind_n * f; w[1] = b->wind_e * f; w[2] = 0;
}

static void pl_forces(Plant *b, double F[3], double M[3])
{
    double wned[3], vned[3], U0[3], rho = 1.225 * pl_sigma(b->h), Va, sig, agl = fmax(b->h - b->gnd, 0.0), eps;
    double cg[3] = { -b->cg_z_ft * PL_FT, 0.0, -b->cg_y_ft * PL_FT }, clsum = 0, W[3];
    double fl = pow(pl_clamp(b->flap_deg / 32.0, 0, 1), 0.72), sp_l, sp_r, ar, pgcap;   /* 17 deg gives 63 % of the lift (recorded flight) */
    int i, j;
    F[0] = F[1] = F[2] = M[0] = M[1] = M[2] = 0;
    pl_wind(b, wned);
    vned[0] = b->vn - wned[0]; vned[1] = b->ve - wned[1]; vned[2] = b->vd - wned[2];
    pl_unrot(b, vned, U0);
    U0[0] -= b->gu; U0[1] -= b->gv; U0[2] -= b->gw;
    Va = sqrt(U0[0] * U0[0] + U0[1] * U0[1] + U0[2] * U0[2]);
    if (Va < 0.1) Va = 0.1;
    b->tas = Va / PL_KT; b->ias = b->tas * sqrt(pl_sigma(b->h)); b->mach = Va / pl_sound(b->h);
    b->alpha = atan2(U0[2], fmax(U0[0], 0.1)) * PL_R2D;
    b->beta = asin(pl_clamp(U0[1] / Va, -1, 1)) * PL_R2D;
    b->qbar = 0.5 * rho * Va * Va;
    /* ground effect: share of the induced downwash the ground takes away (wing about 2 m above the CG datum) */
    { double x = 16.0 * fmax(agl - 2.0, 0.5) / b->wing_span; sig = b->ge / (1.0 + x * x); }
    ar = b->wing_span * b->wing_span / b->wing_area;
    /* roll spoilers: beyond 11 % of the order, up to 45 deg */
    sp_r = b->o_ail > 0.11 ? (b->o_ail - 0.11) / 0.89 : 0.0;
    sp_l = b->o_ail < -0.11 ? (-b->o_ail - 0.11) / 0.89 : 0.0;
    eps = 2.0 * b->cl_w / (PL_PI * ar * 0.9) * 0.85 * (1.0 - sig);       /* downwash at the tail, rad */
    pgcap = sqrt(1.0 - pow(pl_clamp(b->mach * 0.82, 0, 0.80), 2));
    for (i = 0; i < b->ns; ++i) {
        PlStrip *s = &b->s[i];
        double r[3], U[3], d, Un[3], Vn, un, wn, al, cl, cd, q, slope, f[3], L, D, w2;
        for (j = 0; j < 3; ++j) r[j] = s->r[j] - cg[j];
        W[0] = (b->p - b->gp) * (s->kind == 0 ? b->k_damp : 1.0); W[1] = b->q * b->k_damp; W[2] = b->r;
        U[0] = U0[0] + W[1] * r[2] - W[2] * r[1];
        U[1] = U0[1] + W[2] * r[0] - W[0] * r[2];
        U[2] = U0[2] + W[0] * r[1] - W[1] * r[0];
        if (s->kind == 1) U[2] -= eps * Va;
        d = U[0] * s->e[0] + U[1] * s->e[1] + U[2] * s->e[2];
        for (j = 0; j < 3; ++j) Un[j] = U[j] - d * s->e[j];
        un = Un[0] * s->c[0] + Un[1] * s->c[1] + Un[2] * s->c[2];
        wn = -(Un[0] * s->n[0] + Un[1] * s->n[1] + Un[2] * s->n[2]);
        Vn = sqrt(un * un + wn * wn); if (Vn < 0.1) Vn = 0.1;
        /* The fin keeps its power at every incidence: in the flight recorded on 2026-12-23 one factor (1.05 +- 0.07) fits from 3 to
         * 13 deg and from 100 to 230 kt, with up to 5.5 deg of sideslip. Simple sweep theory takes 30 % away at 10 deg. The rudder,
         * part of it: a take-off steered with the pedals (2026-12-05, 40 to 180 kt) is drawn within 0.6 deg of heading. */
        if (s->kind == 2) un = sqrt(U[0] * U[0] + U[2] * U[2]) * s->cos_sweep;
        al = atan2(wn, fmax(un, 0.1)) * PL_R2D;
        if (s->kind == 1) al -= b->k_ths * b->ths / s->cos_sweep;
        slope = s->slope / (1.0 + s->k3d * (1.0 - (s->kind == 2 ? 0.0 : sig))) / pgcap;
        al -= s->alpha0;
        if (s->tau_elev > 0) al -= s->tau_elev * pl_eta(b->de) * b->de * b->k_elev;
        if (s->tau_ail > 0) al -= s->side * s->tau_ail * pl_eta(b->da) * b->da * pl_ail_ratio(b, b->ias) * b->k_ail;
        if (s->tau_rud > 0) al -= s->tau_rud * pl_eta(b->dr) * b->dr * b->k_rud;
        cl = slope * al;
        {   /* stall: plateau at cl max (slats raise it) */
            double mx = (s->kind == 0 ? 2.1 + 0.6 * s->slat_inc / 8.0 * b->slat : 1.5) + s->flap_cl * fl * 0.7;
            cl = pl_clamp(cl + s->flap_cl * fl * s->cos_sweep, -mx, mx);
        }
        cd = 0.0055 + 0.006 * fl * (s->flap_cl > 0);
        if (s->spoi > 0) { double d2 = s->side > 0 ? sp_r : sp_l; cl -= 0.45 * d2; cd += 0.05 * d2; }
        if (s->sbrk > 0) { double d2 = fmax(b->spoiler * 0.5, b->gnd_spoiler); cl -= 0.9 * d2; cd += 0.10 * d2; }
        q = 0.5 * rho * Vn * Vn;
        L = q * s->area * cl; D = q * s->area * cd;
        if (s->kind == 2) L *= (un * un + wn * wn) / (Vn * Vn);
        w2 = atan2(wn, fmax(un, 0.1));
        for (j = 0; j < 3; ++j) f[j] = L * (s->n[j] * cos(w2) + s->c[j] * sin(w2)) - D * Un[j] / Vn;
        if (s->kind == 0) clsum += L * -s->n[2];
        for (j = 0; j < 3; ++j) F[j] += f[j];
        M[0] += r[1] * f[2] - r[2] * f[1]; M[1] += r[2] * f[0] - r[0] * f[2]; M[2] += r[0] * f[1] - r[1] * f[0];
        if (s->kind == 0) M[1] += q * s->area * s->chord * (-0.042 + s->flap_cm * fl);
    }
    b->cl_w = clsum / fmax(b->qbar * b->wing_area, 1.0);
    {   /* induced drag, body / gear / flap drag */
        double cdi = b->cl_w * b->cl_w / (PL_PI * ar * 0.85) * (1.0 - sig);
        double cd = cdi + 0.0085 + 0.018 * fl + 0.016 * b->gear + (b->mach > 0.8 ? 12 * pow(b->mach - 0.8, 2) : 0.0), D = b->qbar * b->wing_area * cd;
        for (j = 0; j < 3; ++j) F[j] -= D * U0[j] / Va;
    }
    {   /* fuselage: destabilising moments and side force */
        double vol = 2730.0 * b->k_fus;
        M[1] += 2.0 * 0.9 * b->qbar * vol * b->alpha * PL_D2R;
        M[2] -= 2.0 * 0.9 * b->qbar * vol * b->beta * PL_D2R;
        F[1] -= b->qbar * 0.35 * b->wing_area * b->beta * PL_D2R;
    }
    {   /* engines */
        static const double ez[4] = {115.8, 89.88, 89.88, 115.8}, ey[4] = {3.0, -2.59, -2.59, 3.0}, ex[4] = {-84.6, -48.93, 48.93, 84.6};
        for (i = 0; i < 4; ++i) {
            double T = (1.0 - b->gone[i]) * b->fr[i] * b->thrust_max * pow(pl_sigma(b->h), 0.75) * (1.0 - 0.25 * b->mach)
                     - b->gone[i] * 1.7 * b->qbar;      /* 0.25 of the fan's area */
            double r[3] = { -ez[i] * PL_FT - cg[0], ex[i] * PL_FT, -ey[i] * PL_FT - cg[2] };
            F[0] += T;
            M[1] += r[2] * T; M[2] -= r[1] * T;
        }
    }
}

static void pl_gear(Plant *b, double F[3], double M[3])
{
    /* nose, left wing gear, right wing gear, left body gear, right body gear: tyre bottom, extended (ft) */
    static const double gx[5] = {0, -20.25, 20.25, -8.63, 8.63}, gy[5] = {-15.15, -15.18, -15.18, -15.40, -15.40};
    static const double gz[5] = {14.96, 109.408, 109.408, 120.81, 120.81};
    static const double share[5] = {0.07, 0.2325, 0.2325, 0.2325, 0.2325};
    double cg[3] = { -b->cg_z_ft * PL_FT, 0.0, -b->cg_y_ft * PL_FT };
    int i;
    b->on_ground = b->main_gnd = b->nose_gnd = 0; b->gear_M = 0;
    for (i = 0; i < 5; ++i) b->gear_force[i] = 0;
    if (b->gear < 0.99) return;
    for (i = 0; i < 5; ++i) {
        double rb[3] = { -gz[i] * PL_FT - cg[0], gx[i] * PL_FT, -gy[i] * PL_FT - cg[2] }, rn[3], vb[3], v[3], pen, k, c, Fz, fn[3], fb[3];
        double hx, hy, vl, vs, s, mu, ang;
        pl_rot(b, rb, rn);
        pen = rn[2] - (b->h - b->gnd);
        if (pen <= 0) continue;
        vb[0] = b->q * rb[2] - b->r * rb[1]; vb[1] = b->r * rb[0] - b->p * rb[2]; vb[2] = b->p * rb[1] - b->q * rb[0];
        pl_rot(b, vb, v);
        v[0] += b->vn; v[1] += b->ve; v[2] += b->vd;
        k = share[i] * 430000 * PL_G / 0.30; c = 2 * 0.45 * sqrt(k * share[i] * 430000);
        Fz = k * pen + c * v[2]; if (Fz < 0) Fz = 0;
        b->gear_force[i] = Fz;
        b->on_ground = 1; if (i) b->main_gnd = 1; else b->nose_gnd = 1;
        ang = b->psi + (i == 0 ? b->nose_steer_deg * PL_D2R : 0.0);
        hx = cos(ang); hy = sin(ang);
        vl = v[0] * hx + v[1] * hy; vs = -v[0] * hy + v[1] * hx;
        s = atan2(vs, fabs(vl) + 0.5);
        mu = 0.015 + (i ? b->mu_brake : 0.0);
        fn[0] = -Fz * mu * hx * (vl > 0.05 ? 1 : 0); fn[1] = -Fz * mu * hy * (vl > 0.05 ? 1 : 0);
        s = pl_clamp(s * 5.0, -b->grip, b->grip);     /* per rad, from a take-off steered with the pedals in the simulator (5 Dec): it draws the recorded heading within 0.4 deg */
        fn[0] += Fz * s * hy; fn[1] += -Fz * s * hx;
        fn[2] = -Fz;
        pl_unrot(b, fn, fb);
        F[0] += fb[0]; F[1] += fb[1]; F[2] += fb[2];
        M[0] += rb[1] * fb[2] - rb[2] * fb[1]; M[1] += rb[2] * fb[0] - rb[0] * fb[2]; M[2] += rb[0] * fb[1] - rb[1] * fb[0];
        b->gear_M += rb[2] * fb[0] - rb[0] * fb[2];
    }
}

static void pl_substep(Plant *b, double dt)
{
    double F[3], M[3], acc[3], g[3], a[3], Ix = b->mass * b->J_roll, Iy = b->mass * b->J_pitch, Iz = b->mass * b->J_yaw;
    double pd, qd, rd, Va = fmax(b->tas * PL_KT, 1.0);
    int i, was = b->on_ground;
    /* surfaces: rate-limited travel toward the orders */
    b->de += pl_clamp(pl_clamp(b->o_elev, -1, 1) * 30.0 - b->de, -b->elev_rate * dt, b->elev_rate * dt);
    b->da += pl_clamp(pl_clamp(b->o_ail, -1, 1) * 25.0 - b->da, -b->ail_rate * dt, b->ail_rate * dt);
    b->dr += pl_clamp(pl_clamp(b->o_rud, -1, 1) * 30.0 - b->dr, -b->rud_rate * dt, b->rud_rate * dt);
    for (i = 0; i < 4 && b->recorded_engine; ++i) {
        double steady;
        b->fuel[i] = fmin(b->given[i], b->fuel[i] + dt / 3.665);
        steady = b->idle_n2 + (100 - b->idle_n2) * b->fuel[i];
        b->n2[i] += 1.151 * pow(steady / 100, 4.064) * pow(b->n2[i] / 100, -1.946) * (steady - b->n2[i]) * dt;
        b->fr[i] = pl_recorded_thrust(b->n2[i]);
    }
    for (i = 0; i < 4 && !b->recorded_engine; ++i) {
        double t = b->thr[i] <= 0 ? 0.04 : 0.04 + 0.96 * pow(fmin(b->thr[i], 1.0), 1.3);
        b->fr[i] += (t - b->fr[i]) * fmin(dt / (t > b->fr[i] ? b->spool_up : b->spool_dn), 1.0);
    }
    for (i = 0; i < 4; ++i) b->gone[i] += ((b->dead[i] ? 1.0 : 0.0) - b->gone[i]) * fmin(dt / 0.4, 1.0);
    if (b->turb > 0) {   /* Dryden-like gusts, first order */
        double h = fmax((b->h - b->gnd), 15.0), Lw = fmin(h, 530.0), Lu = fmin(h / pow(0.177 + 0.0027 * h, 1.2), 530.0), n = sqrt(3.0 * 2.0 * dt);
        b->gu += -b->gu * Va / Lu * dt + b->turb * 1.3 * sqrt(Va / Lu) * n * pl_rand(b);
        b->gv += -b->gv * Va / Lu * dt + b->turb * 1.3 * sqrt(Va / Lu) * n * pl_rand(b);
        b->gw += -b->gw * Va / Lw * dt + b->turb * sqrt(Va / Lw) * n * pl_rand(b);
        b->gp += -b->gp * Va / 60.0 * dt + b->turb * 0.012 * sqrt(Va / 60.0) * n * pl_rand(b);
    }
    pl_forces(b, F, M);
    pl_gear(b, F, M);
    b->nz = -F[2] / (b->mass * PL_G); b->ny = F[1] / (b->mass * PL_G);
    pl_rot(b, F, acc);
    g[0] = acc[0] / b->mass; g[1] = acc[1] / b->mass; g[2] = acc[2] / b->mass + PL_G;
    pd = (M[0] + (Iy - Iz) * b->q * b->r) / Ix; qd = (M[1] + (Iz - Ix) * b->p * b->r) / Iy; rd = (M[2] + (Ix - Iy) * b->p * b->q) / Iz;
    b->p += pd * dt; b->q += qd * dt; b->r += rd * dt;
    b->vn += g[0] * dt; b->ve += g[1] * dt; b->vd += g[2] * dt;
    b->phi += (b->p + (b->q * sin(b->phi) + b->r * cos(b->phi)) * tan(b->theta)) * dt;
    b->theta += (b->q * cos(b->phi) - b->r * sin(b->phi)) * dt;
    b->psi += (b->q * sin(b->phi) + b->r * cos(b->phi)) / cos(b->theta) * dt;
    b->N += b->vn * dt; b->E += b->ve * dt; b->h -= b->vd * dt;
    b->gs = hypot(b->vn, b->ve) / PL_KT;
    b->gamma = atan2(-b->vd, fmax(hypot(b->vn, b->ve), 0.5)) * PL_R2D;
    b->trk = atan2(b->ve, b->vn) * PL_R2D;
    {   /* inertial acceleration along the air path */
        double w[3], va[3], vm; pl_wind(b, w);
        va[0] = b->vn - w[0]; va[1] = b->ve - w[1]; va[2] = b->vd; vm = sqrt(va[0] * va[0] + va[1] * va[1] + va[2] * va[2]);
        a[0] = (g[0] * va[0] + g[1] * va[1] + g[2] * va[2]) / fmax(vm, 1.0);
        b->ax_path += (a[0] - b->ax_path) * fmin(dt / 0.1, 1.0);
    }
    if (!was && b->on_ground && b->main_gnd && !b->touched) {
        b->touched = 1; b->td_vs = -b->vd / PL_FT * 60.0; b->td_lat = b->E; b->td_n = b->N;
        b->td_pitch = b->theta * PL_R2D; b->td_bank = b->phi * PL_R2D; b->td_drift = fmod(b->psi * PL_R2D - b->trk + 540.0, 360.0) - 180.0;
    }
    b->t += dt;
}

/* One X-Plane frame. */
static void plant_frame(Plant *b, double dt)
{
    const int running[4] = {1, 1, 1, 1};
    int n = (int)ceil(dt / 0.0084), i;
    float now[4];
    double n1[4];
    if (n < 1) n = 1;
    for (i = 0; i < 4; ++i) { now[i] = (float)b->given[i]; n1[i] = 100.0 * pow(b->n2[i] / 100, 3.6); }
    if (b->recorded_engine) {
        a380x_spool_step(&b->spool[b->writer], b->thr, now, b->writer ? NULL : n1, running, b->nz, dt, b->given);
        a380x_spool_release(&b->spool[!b->writer], dt);
    } else memcpy(b->given, b->thr, sizeof(b->given));
    for (i = 0; i < n; ++i) pl_substep(b, dt / n);
}

/* Trim for level flight (or a flight-path angle, deg) at an indicated airspeed with a centred elevator. */
static void plant_trim(Plant *b, double ias_kt, double h_m, double gam_deg, double hdg_deg)
{
    double V, al = 4 * PL_D2R, F[3], M[3], thr, ths = 0, k;
    int it, i;
    b->h = h_m; V = ias_kt * PL_KT / sqrt(pl_sigma(h_m)); b->phi = 0; b->psi = hdg_deg * PL_D2R; b->p = b->q = b->r = 0;
    b->de = b->da = b->dr = 0; b->o_elev = b->o_ail = b->o_rud = 0; b->gu = b->gv = b->gw = b->gp = 0;
    thr = 0.25;
    for (it = 0; it < 400; ++it) {
        double w[3];
        pl_wind(b, w);
        b->theta = al + gam_deg * PL_D2R;
        b->vn = V * cos(gam_deg * PL_D2R) * cos(b->psi) + w[0]; b->ve = V * cos(gam_deg * PL_D2R) * sin(b->psi) + w[1]; b->vd = -V * sin(gam_deg * PL_D2R);
        for (i = 0; i < 4; ++i) b->fr[i] = thr;
        b->ths = ths;
        pl_forces(b, F, M);
        {
            double Fn[3], W = b->mass * PL_G, up, along;
            pl_rot(b, F, Fn);
            up = -Fn[2] - W; along = (Fn[0] * cos(b->psi) + Fn[1] * sin(b->psi)) * cos(gam_deg * PL_D2R) + (-Fn[2] - W) * sin(gam_deg * PL_D2R);
            al -= 0.4 * up / (b->qbar * b->wing_area * 4.5);
            thr -= 0.5 * along / (4 * b->thrust_max * pow(pl_sigma(h_m), 0.75));
            thr = pl_clamp(thr, 0.0, 1.0);
            k = b->qbar * b->tail_area * 0.06 * 33.0;     /* N m per deg */
            ths = pl_clamp(ths - 0.4 * M[1] / k, -10, 10);
        }
    }
    for (i = 0; i < 4; ++i) b->thr[i] = thr <= 0.04 ? 0.0 : pow((thr - 0.04) / 0.96, 1 / 1.3);
    if (b->recorded_engine) {
        double lo = 0, hi = 1;
        for (it = 0; it < 40; ++it) {
            const double u = (lo + hi) / 2;
            if (pl_recorded_thrust(b->idle_n2 + (100 - b->idle_n2) * u) < thr) lo = u; else hi = u;
        }
        for (i = 0; i < 4; ++i) { b->thr[i] = b->fuel[i] = lo; b->n2[i] = b->idle_n2 + (100 - b->idle_n2) * lo; }
        a380x_spool_release(&b->spool[0], 0); a380x_spool_release(&b->spool[1], 0);
    }
    memcpy(b->given, b->thr, sizeof(b->given));
    b->alpha = al * PL_R2D;
}

#endif
