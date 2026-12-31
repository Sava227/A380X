/* SPDX-License-Identifier: GPL-3.0-or-later
 * Flight law of the A380X port: the surface orders in the air (XPLM-free core, docs/FLIGHT_CONTROLS.md).
 *
 * THIS IS SIMULATION SOFTWARE, NOT REAL-WORLD FLIGHT-CONTROL SOFTWARE.
 *
 * One law for the sidestick and the autopilot. An order (load factor, bank or roll rate, sideslip) first goes
 * through a reference model: limited in size and in rate, second order, slow enough for an aircraft of 400 t.
 * The surfaces then follow from a model of the airframe (what elevator, aileron and rudder does this motion
 * need), so most of the deflection is known in advance. The feedback only removes what is left: attitude and
 * rate errors against the reference, with a low bandwidth (about 1.5 rad/s). Why it is built like this:
 *
 *   - X-Plane runs the law once per frame. At 15 to 25 frames/s the loop sees its own orders 0.1 .. 0.25 s
 *     late: a fast rate loop hunts (the 2.9 Hz elevator of 2026-12-19), a slow one does not.
 *   - The load factor is never fed back quickly. The elevator's own lift moves nz at once and the wrong way
 *     round, so a loop closed on nz chatters with the elevator.
 *   - Gusts move the aircraft, not the reference: the surfaces stay quiet in turbulence.
 *
 * The gains are 1 / control power. The control power is computed from speed, Mach, mass and the moments of
 * inertia, so the closed loop is the same at every weight and speed. X-Plane computes the inertia itself from the
 * shape, the engines and the fuel (acf/_manual_rad_gyr is 0: the _Jxx/_Jyy/_Jzz_unitmass of the aircraft file are
 * not used); a380x_law_inertia repeats its sum (X-Plane's "Cycle Dump.txt" for this aircraft). The other constants
 * come from a strip model of the aircraft file (native/afs/test/bench_airframe.h). Recorded flights give the same
 * products of mass and inertia within 25 %; the loop is stable for control powers from half to 2.5 times the
 * estimate at 15 to 60 frames/s (native/afs/test/flight_bench.c).
 *
 * Units: degrees, seconds, g. Signs: elevator + nose up, aileron + right wing down, rudder + nose right,
 * sideslip + = nose to the right of the flown path (X-Plane's "beta"), THS + nose up. */
#ifndef A380X_LAW_H
#define A380X_LAW_H

#include <math.h>
#include <string.h>

#define A380X_LAW_R2D 57.29577951308232
#define A380X_LAW_G 9.80665
#define A380X_LAW_KT 0.5144444444444444
/* Surface travel of the aircraft file: an order of 1 is this many degrees. */
#define A380X_LAW_ELEVATOR_DEG 30.0
#define A380X_LAW_AILERON_DEG 25.0
#define A380X_LAW_RUDDER_DEG 30.0

/* ---------------------------------------------------------------- airframe */
typedef struct {
    double ias_kt, tas_kt, mach, mass_kg;
    double fuel_kg;                 /* negative: not known */
    double aileron;                 /* share of the aileron travel the aircraft gives at this speed, 0..1 */
} A380XLawAir;

typedef struct {                    /* per degree of surface / incidence, deg/s^2; per deg/s, 1/s */
    double mde, ma, mq, nza, mths;  /* pitch: elevator, incidence, pitch rate; g per degree; stabiliser */
    double lda, lp;                 /* roll: aileron, roll rate */
    double ndr, nb, nr;             /* yaw: rudder, sideslip (+ = stabilising), yaw rate */
    double gv;                      /* deg/s of flight-path rotation per g */
} A380XLawModel;

static inline double a380x_law_clamp(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline double a380x_law_lag(double y, double u, double tau, double dt) { return tau > 0 ? y + (u - y) * (1.0 - exp(-dt / tau)) : u; }
static inline double a380x_law_slew(double y, double u, double rate, double dt) { return y + a380x_law_clamp(u - y, -rate * dt, rate * dt); }

/* Share of the aileron travel the aircraft file gives at this speed (_ailn2_v1 / v2 / rat1 / rat2): all of it up to
 * 200 kt, 45 % from 250 kt on. No X-Plane dataref carries these values. */
static inline double a380x_law_aileron_share(double ias_kt)
{
    return 1.0 - 0.55 * a380x_law_clamp(((isfinite(ias_kt) ? ias_kt : 0.0) - 200.0) / 50.0, 0.0, 1.0);
}

/* Moments of inertia per mass, m^2, as X-Plane sums them up: shell, engines, tanks (radii of gyration in metres
 * from its dump of this aircraft). */
static inline void a380x_law_inertia(double mass_kg, double fuel_kg, double *pitch, double *roll, double *yaw)
{
    const double eng = 25554.0, m = mass_kg, f = a380x_law_clamp(fuel_kg < 0 ? 0.55 * (m - 290000.0) : fuel_kg, 0.0, 0.6 * m);
    const double shell = fmax(m - eng - f, 0.2 * m), all = shell + eng + f;
    *pitch = (shell * 14.48 * 14.48 + eng * 4.27 * 4.27 + f * 8.81 * 8.81) / all;
    *roll = (shell * 11.58 * 11.58 + eng * 21.10 * 21.10 + f * 9.71 * 9.71) / all;
    *yaw = (shell * 18.06 * 18.06 + eng * 21.46 * 21.46 + f * 12.65 * 12.65) / all;
}

static inline void a380x_law_model(const A380XLawAir *a, A380XLawModel *m)
{
    const double v = a380x_law_clamp(isfinite(a->ias_kt) ? a->ias_kt : 0.0, 95.0, 365.0);
    const double tas = fmax(isfinite(a->tas_kt) ? a->tas_kt : v, 0.95 * v);
    const double mach = a380x_law_clamp(isfinite(a->mach) ? a->mach : 0.0, 0.0, 0.85);
    const double t = a380x_law_clamp(isfinite(a->mass_kg) && a->mass_kg > 0 ? a->mass_kg : 430000.0, 250000.0, 650000.0) / 1000.0;
    double jp, jr, jy;
    const double ail = a380x_law_clamp(isfinite(a->aileron) ? a->aileron : 1.0, 0.0, 1.0);
    const double comp = 1.0 + 0.58 * (1.0 / sqrt(1.0 - mach * mach) - 1.0);   /* compressibility on a swept wing */
    const double q = v * v * comp, qv = q / tas;
    a380x_law_inertia(t * 1000.0, isfinite(a->fuel_kg) ? a->fuel_kg : -1.0, &jp, &jr, &jy);
    m->mde = 1.55 * q / (t * jp);
    m->ma = -2.70 * (1.0 + 0.24 * (comp - 1.0)) / comp * q / (t * jp);
    m->mq = -340.0 * qv / (t * jp);
    m->nza = 0.00122 * q / t;
    m->mths = 4.15 * q / (t * jp);
    m->lda = 1.28 * q / (t * jr) * ail;
    m->lp = -430.0 * qv / (t * jr);
    m->ndr = 0.72 * q / (t * jy);
    m->nb = 1.25 * q / (t * jy);
    m->nr = -135.0 * qv / (t * jy);
    m->gv = A380X_LAW_G / fmax(tas * A380X_LAW_KT, 45.0) * A380X_LAW_R2D;
}

/* ---------------------------------------------------------------- tuning */
/* Every gain with its limits. The adapter publishes them as a380x/xp12/fbw/gain/<name> (writable, for tuning in
 * flight); the values here are the ones the tests fly with. */
#define A380X_LAW_GAINS(G) \
    G(pitch_w,         1.9,   0.6,  4.0, "rad/s: load-factor reference") \
    G(pitch_z,         0.95,  0.6,  1.5, "damping of the same") \
    G(pitch_kq,        1.5,   0.0,  4.0, "1/s: feedback of the pitch-rate error") \
    G(pitch_ki,        0.75,  0.0,  4.0, "1/s^2: feedback of the pitch-attitude error") \
    G(pitch_ff,        0.85,  0.0,  1.2, "share of the model's elevator for a change of incidence") \
    G(pitch_e_max,     4.0,   1.0, 10.0, "deg/s: largest rate error the loop uses") \
    G(pitch_delay,     0.10,  0.0,  0.5, "s: actuator and airframe delay the reference is shown with") \
    G(pitch_kn,        0.25,  0.0,  2.0, "1/s: slow feedback of the load factor (flaps, speed, ground effect)") \
    G(pitch_kn_tau,    1.0,   0.2,  5.0, "s: filter of the same") \
    G(pitch_kn_max,    0.5,   0.0,  3.0, "deg/s: authority of the same") \
    G(flare_kq,        2.2,   0.0,  5.0, "1/s: pitch_kq close to the ground") \
    G(flare_ki,        1.8,   0.0,  6.0, "1/s^2: pitch_ki close to the ground") \
    G(flare_kn,        0.25,  0.0,  3.0, "1/s: pitch_kn close to the ground") \
    G(flare_kn_tau,    1.0,   0.1,  5.0, "s: filter of the same") \
    G(ground_kq,       2.8,   0.0,  6.0, "1/s: pitch-rate loop with the main gear on the runway") \
    G(ground_ki,       4.0,   0.0, 10.0, "1/s^2: integral of the same") \
    G(ground_acc,      1.5,   0.2,  5.0, "deg/s^2: how fast its order moves") \
    G(roll_w,          0.75,  0.3,  2.0, "rad/s: bank-angle loop") \
    G(roll_damping,    2.2,   0.5,  5.0, "1/s: least roll damping, airframe and law together") \
    G(roll_ki,         0.12,  0.0,  1.0, "aileron trim") \
    G(roll_delay,      0.10,  0.0,  0.5, "s: delay the reference is shown with") \
    G(roll_e_max,      8.0,   2.0, 20.0, "deg: largest bank error the loop uses") \
    G(yaw_w,           1.0,   0.3,  3.0, "rad/s: sideslip reference") \
    G(yaw_damping,     0.75,  0.1,  1.5, "Dutch-roll damping, airframe and law together") \
    G(yaw_ki,          0.25,  0.0,  1.0, "1/s: sideslip trim (engine failure, pedals)") \
    G(yaw_ff_turn,     1.0,   0.0,  2.0, "rudder that coordinates a turn") \
    G(yaw_out_w,       1.5,   0.0,  4.0, "rad/s: how fast the yawing moment of an engine that is out is found (0: only by the trim)") \
    G(yaw_out_min,     2.0,   0.0, 10.0, "deg of rudder left to the trim: gusts and faults of the model")

#define A380X_LAW_G_FIELD(n, v, lo, hi, d) double n;
typedef struct { A380X_LAW_GAINS(A380X_LAW_G_FIELD) } A380XLawTuning;
#define A380X_LAW_G_VALUE(n, v, lo, hi, d) v,
static A380XLawTuning a380x_law_tuning = { A380X_LAW_GAINS(A380X_LAW_G_VALUE) };

/* ---------------------------------------------------------------- state */
typedef struct {
    int init;
    double n_order;          /* g: the order after its rate limit */
    double n, n1;            /* g, g/s: load-factor reference */
    double n_d, n_e;         /* g: the same as the airframe should show it now; slow error of the load factor */
    int ground;              /* pitch-rate loop on the main gear */
    double q_d;              /* deg/s: pitch-rate reference as the airframe should show it now */
    double de_trim;          /* deg elevator: integral (what the airframe needs beyond the model) */
    double ths_rate;         /* deg/s */
    double phi, p;           /* deg, deg/s: bank reference */
    double phi_d, p_d;
    double da_trim;          /* deg aileron: integral */
    double beta, beta1;      /* deg, deg/s: sideslip reference */
    double r_d, dr_trim;
    double r_m, r_out;       /* deg/s: yaw rate the model expects; deg/s^2: what turns the aircraft besides (an engine that is out) */
    double de, da, dr;       /* deg: last orders */
} A380XLawState;

typedef struct {
    double dt;
    A380XLawModel m;
    double theta, phi, gamma;       /* deg */
    double q, p, r, beta;           /* deg/s, deg */
    /* orders */
    double n_order;                 /* g: load factor wanted (1 / cos(bank) keeps the flight path) */
    double n_rate;                  /* g/s: how fast the order may move */
    double w_n;                     /* rad/s: 0 = tuning */
    double nz;                      /* g, measured */
    double speed_rate;              /* 1/s: relative change of the airspeed */
    int flare;                      /* tighter loop close to the ground */
    int ground; double q_order;     /* main gear on the runway: pitch rate, deg/s */
    double gear_deg;                /* deg elevator against the moment of the main gear (+ nose up) */
    double q_hi, q_lo;              /* deg/s: pitch-rate limits of the protections (+-99: none) */
    int bank_mode;                  /* 1: hold / fly to phi_order, 0: roll rate p_order */
    double phi_order, p_order;
    double p_max, p_acc;            /* deg/s, deg/s^2 */
    double beta_order;              /* deg */
    int beta_trim;                  /* the sideslip is measured: its integral runs */
    double rudder;                  /* deg: where the rudder stands */
    double ths_limit;               /* deg/s: auto-trim rate limit, 0 = no auto-trim */
} A380XLawIn;

static inline void a380x_law_start_pitch(A380XLawState *s, const A380XLawIn *i, double de)
{
    const double c = cos(i->theta / A380X_LAW_R2D) * cos(i->phi / A380X_LAW_R2D);
    s->ground = i->ground;
    s->q_d = i->q;
    if (i->ground) {
        s->de_trim = a380x_law_clamp(de - i->gear_deg + i->m.mq * i->q / i->m.mde, -28.0, 28.0);
    } else {
        /* Load factor and pitch rate as they are: at lift-off the aircraft turns long before the lift follows. */
        const A380XLawTuning *t = &a380x_law_tuning;
        const double turn = c + i->q / i->m.gv;
        s->n = a380x_law_clamp(isfinite(i->nz) ? a380x_law_clamp(i->nz, turn - 0.5, turn + 0.5) : turn, 0.4, 1.8);
        s->n1 = a380x_law_clamp(i->m.nza * (i->q - i->m.gv * (s->n - c)), -0.4, 0.4);
        s->n_order = s->n + 2.0 * t->pitch_z / (i->w_n > 0 ? i->w_n : t->pitch_w) * s->n1;
        s->n_d = s->n; s->n_e = 0.0;
        s->de_trim = a380x_law_clamp(de - (i->m.gv * s->n1 - i->m.mq * i->q - i->m.ma * t->pitch_ff * (s->n - 1.0) / i->m.nza) / i->m.mde, -24.0, 24.0);
    }
    s->de = de;
}

/* Start from what the aircraft does now: no step in any surface. */
static inline void a380x_law_start(A380XLawState *s, const A380XLawIn *i, double de, double da, double dr)
{
    memset(s, 0, sizeof(*s));
    s->init = 1;
    a380x_law_start_pitch(s, i, de);
    s->phi = s->phi_d = i->phi;
    s->p = s->p_d = a380x_law_clamp(i->p, -15.0, 15.0);
    s->r_d = i->r;
    s->da = da; s->dr = dr;
    s->da_trim = i->m.lda > 0.05 ? a380x_law_clamp(da + i->m.lp * s->p / i->m.lda, -12.0, 12.0) : 0.0;
    if (i->beta_trim) {
        /* At lift-off the rudder stands against a crosswind or against an engine that is out: the sideslip tells which. */
        const double wind = i->m.nb * i->beta / i->m.ndr;
        s->dr_trim = a380x_law_clamp(dr, fmax(fmin(wind, 0.0), -10.0), fmin(fmax(wind, 0.0), 10.0));
        s->r_out = (s->dr_trim - dr) * i->m.ndr;
    } else s->dr_trim = a380x_law_clamp(dr, -10.0, 10.0);
    s->r_m = i->r;
}

/* The main gear is on the runway and the nose gear is not: lift and incidence no longer tell anything about the
 * flight path, and the weight on the wheels behind the centre of gravity pulls the nose down. The elevator holds
 * that moment (gear_deg) and lowers the nose at the rate wanted. */
static inline void a380x_law_ground_pitch(A380XLawState *s, const A380XLawIn *i)
{
    const A380XLawTuning *t = &a380x_law_tuning;
    const A380XLawModel *m = &i->m;
    const double was = s->q_d, dt = i->dt;
    double e, de;
    s->q_d = a380x_law_slew(s->q_d, i->q_order, t->ground_acc, dt);
    e = a380x_law_clamp(s->q_d - i->q, -t->pitch_e_max, t->pitch_e_max);
    de = ((s->q_d - was) / dt - m->mq * s->q_d + t->ground_kq * e) / m->mde + i->gear_deg + s->de_trim;
    if (!((de > A380X_LAW_ELEVATOR_DEG && e > 0) || (de < -A380X_LAW_ELEVATOR_DEG && e < 0)))
        s->de_trim = a380x_law_clamp(s->de_trim + t->ground_ki * e / m->mde * dt, -28.0, 28.0);
    s->ths_rate = 0.0;
    s->de = a380x_law_clamp(de, -A380X_LAW_ELEVATOR_DEG, A380X_LAW_ELEVATOR_DEG);
}

static inline void a380x_law_pitch(A380XLawState *s, const A380XLawIn *i)
{
    const A380XLawTuning *t = &a380x_law_tuning;
    const A380XLawModel *m = &i->m;
    const double dt = i->dt, w = i->w_n > 0 ? i->w_n : t->pitch_w;
    const double kq = i->flare ? t->flare_kq : t->pitch_kq, ki = i->flare ? t->flare_ki : t->pitch_ki;
    const double kn = i->flare ? t->flare_kn : t->pitch_kn, kn_tau = i->flare ? t->flare_kn_tau : t->pitch_kn_tau;
    const double c = cos(i->theta / A380X_LAW_R2D) * cos(i->phi / A380X_LAW_R2D);
    double n2, q_ref, q1, e, ff, de, d_lim = A380X_LAW_ELEVATOR_DEG;
    if (i->ground != s->ground) a380x_law_start_pitch(s, i, s->de);
    if (i->ground) { a380x_law_ground_pitch(s, i); return; }
    /* Protections limit the order in terms of pitch rate: the same limit as a load factor. */
    double hi = c + i->q_hi / m->gv, lo = c + i->q_lo / m->gv;
    double order = a380x_law_clamp(i->n_order, lo < hi ? lo : hi, hi);
    s->n_order = a380x_law_slew(s->n_order, order, i->n_rate, dt);
    n2 = w * w * (s->n_order - s->n) - 2.0 * t->pitch_z * w * s->n1;
    n2 = a380x_law_clamp(n2, -3.0, 3.0);
    s->n1 += n2 * dt;
    s->n += s->n1 * dt;
    /* Motion of the reference: the incidence follows the load factor, the attitude both. */
    q_ref = s->n1 / m->nza + m->gv * (s->n - c);
    q1 = n2 / m->nza + m->gv * s->n1;
    ff = (a380x_law_clamp(q1, -6.0, 6.0) - m->mq * q_ref - m->ma * t->pitch_ff * (s->n - 1.0) / m->nza) / m->mde;
    /* The incidence of 1 g changes with the speed; flaps, speed brakes and the ground change the lift. The load
     * factor shows it, slowly enough that neither gusts nor the elevator's own lift come back to the elevator. */
    s->n_d = a380x_law_lag(s->n_d, s->n, t->pitch_delay + dt, dt);
    s->n_e = a380x_law_lag(s->n_e, a380x_law_clamp(s->n_d - (isfinite(i->nz) ? i->nz : s->n_d), -0.3, 0.3), kn_tau, dt);
    q_ref += a380x_law_clamp(-2.0 * i->speed_rate * s->n / m->nza, -0.5, 0.5)
           + a380x_law_clamp(kn * s->n_e / m->nza, -t->pitch_kn_max, t->pitch_kn_max);
    s->q_d = a380x_law_lag(s->q_d, q_ref, t->pitch_delay + dt, dt);
    e = a380x_law_clamp(s->q_d - i->q, -t->pitch_e_max, t->pitch_e_max);
    de = ff + s->de_trim + kq * e / m->mde;
    if (!((de > d_lim && e > 0) || (de < -d_lim && e < 0)))
        s->de_trim = a380x_law_clamp(s->de_trim + ki * e / m->mde * dt, -28.0, 28.0);
    /* Auto-trim: the stabiliser takes over what the integral carries; the integral gives it back at once. */
    s->ths_rate = 0.0;
    if (i->ths_limit > 0) {
        const double want = 0.12 * s->de_trim * m->mde / m->mths;
        s->ths_rate = fabs(s->de_trim) < 0.15 ? 0.0 : a380x_law_clamp(want, -i->ths_limit, i->ths_limit);
        s->de_trim -= 0.9 * s->ths_rate * dt * m->mths / m->mde;
    }
    s->de = a380x_law_clamp(ff + s->de_trim + kq * e / m->mde, -d_lim, d_lim);
}

static inline void a380x_law_roll(A380XLawState *s, const A380XLawIn *i)
{
    const A380XLawTuning *t = &a380x_law_tuning;
    const A380XLawModel *m = &i->m;
    const double dt = i->dt;
    double p_dem, p1, e, ep, kp, kphi, da, lda = fmax(m->lda, 0.02);
    if (i->bank_mode) {
        /* Roll to the order and arrive there with the roll rate at zero. */
        const double d = i->phi_order - s->phi, a = fabs(d);
        p_dem = fmin(fmin(0.9 * a, sqrt(1.4 * i->p_acc * a)), i->p_max);
        p_dem = d < 0 ? -p_dem : p_dem;
    } else p_dem = a380x_law_clamp(i->p_order, -i->p_max, i->p_max);
    p1 = a380x_law_clamp((p_dem - s->p) / 0.35, -i->p_acc, i->p_acc);
    s->p += p1 * dt;
    s->phi += s->p * dt;
    if (!i->bank_mode) s->phi = a380x_law_lag(s->phi, i->phi, 3.0, dt);
    s->phi = a380x_law_clamp(s->phi, i->phi - t->roll_e_max, i->phi + t->roll_e_max);   /* never runs away from the aircraft */
    s->p_d = a380x_law_lag(s->p_d, s->p, t->roll_delay + dt, dt);
    s->phi_d = a380x_law_lag(s->phi_d, s->phi, t->roll_delay + dt, dt);
    s->phi_d = a380x_law_clamp(s->phi_d, i->phi - t->roll_e_max, i->phi + t->roll_e_max);
    e = s->phi_d - i->phi;
    ep = a380x_law_clamp(s->p_d - i->p, -6.0, 6.0);
    kp = fmax(0.0, t->roll_damping + m->lp);
    kphi = t->roll_w * (kp - m->lp);
    da = (p1 - m->lp * s->p + kp * ep + kphi * e) / lda + s->da_trim;
    if (fabs(da) < A380X_LAW_AILERON_DEG || da * e < 0) {
        /* an engine that is out leaves a sideslip when the rudder is at its stop: 16 deg of aileron hold it */
        const double most = 8.0 + a380x_law_clamp(fabs(s->r_out) / m->ndr - t->yaw_out_min, 0.0, 8.0);
        s->da_trim = a380x_law_clamp(s->da_trim + t->roll_ki * (kp - m->lp) * e / lda * dt, -most, most);
    }
    s->da = a380x_law_clamp(da, -A380X_LAW_AILERON_DEG, A380X_LAW_AILERON_DEG);
}

static inline void a380x_law_yaw(A380XLawState *s, const A380XLawIn *i)
{
    const A380XLawTuning *t = &a380x_law_tuning;
    const A380XLawModel *m = &i->m;
    const double dt = i->dt, ph = i->phi / A380X_LAW_R2D;
    const double r_turn = m->gv * sin(a380x_law_clamp(ph, -1.1, 1.1)) * cos(i->theta / A380X_LAW_R2D);
    const double w = t->yaw_w, b2 = w * w * (i->beta_order - s->beta) - 2.0 * w * s->beta1;
    const double wd = sqrt(fmax(m->nb, 0.02)), kr = fmax(0.0, 2.0 * t->yaw_damping * wd + m->nr);
    double r_ref, e, turn, out = 0.0;
    s->beta1 += b2 * dt;
    s->beta += s->beta1 * dt;
    r_ref = r_turn + s->beta1;
    s->r_d = a380x_law_lag(s->r_d, r_ref, 0.10 + dt, dt);
    e = a380x_law_clamp(s->r_d - i->r, -4.0, 4.0);
    if (i->beta_trim) {
        const double off = a380x_law_clamp(s->beta - i->beta, -4.0, 4.0);
        if (fabs(s->dr) < A380X_LAW_RUDDER_DEG || s->dr * off < 0.0)      /* no more of it with the rudder at its stop */
            s->dr_trim = a380x_law_clamp(s->dr_trim + t->yaw_ki * off * m->nb / m->ndr * dt, -26.0, 26.0);
    } else s->dr_trim = a380x_law_lag(s->dr_trim, 0.0, 4.0, dt);
    /* An engine that is out: the yaw rate shows at once that something turns the aircraft which rudder, sideslip and damping do not
     * explain, the sideslip only seconds later. The rudder gets it from here within about a second. */
    if (i->beta_trim && t->yaw_out_w > 0.0) {
        const double wo = t->yaw_out_w, off = i->r - s->r_m, most = A380X_LAW_RUDDER_DEG * m->ndr;
        s->r_m += (m->ndr * i->rudder - m->nb * i->beta + m->nr * i->r + s->r_out + 2.0 * wo * off) * dt;
        s->r_out = a380x_law_clamp(s->r_out + wo * wo * off * dt, -most, most);
        out = -s->r_out / m->ndr;
        out -= a380x_law_clamp(out, -t->yaw_out_min, t->yaw_out_min);
    } else { s->r_m = i->r; s->r_out = 0.0; }
    /* A steady turn needs rudder against the yaw damping of the airframe; the roll-in needs a little more. */
    turn = t->yaw_ff_turn * (m->gv * cos(ph) * s->p / A380X_LAW_R2D - m->nr * r_turn);
    s->dr = (turn + b2 - m->nr * s->beta1 + m->nb * s->beta + kr * e) / m->ndr + s->dr_trim + out;
    s->dr = a380x_law_clamp(s->dr, -A380X_LAW_RUDDER_DEG, A380X_LAW_RUDDER_DEG);
}

static inline void a380x_law_step(A380XLawState *s, const A380XLawIn *i)
{
    if (!(i->dt > 0)) return;
    a380x_law_pitch(s, i);
    a380x_law_roll(s, i);
    a380x_law_yaw(s, i);
}

#endif
