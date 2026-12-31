/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380 PRIM flight-control laws and nosewheel / body-wheel steering for the X-Plane port
 * (docs/FLIGHT_CONTROLS.md). XPLM-free core; the X-Plane adapter is a380x_fctl.inc.
 *
 * THIS IS SIMULATION SOFTWARE, NOT REAL-WORLD FLIGHT-CONTROL SOFTWARE. It is an original port law
 * written from the public Airbus normal-law description (FlyByWire A32NX/A380X documentation, Airbus
 * flight-crew training material as summarised there), not FBW's PRIM code: the structure and the
 * limits are Airbus', the gains are port values for X-Plane's flight model and need in-sim tuning.
 *
 * The surfaces in the air come from a380x_law.h: every order, the sidestick's and the autopilot's, is a
 * load factor, a bank angle or roll rate and a sideslip that the aircraft reaches smoothly.
 * Pitch (normal law, flight mode): the sidestick commands a load-factor increment with automatic pitch
 * trim. Stick released = 1 g with the flight path held and turn compensation up to 33° bank. Protections:
 * load factor (−1..+2.5 g clean, 0..+2 g flaps), pitch attitude (+30° / +25° CONF FULL, −15°), high angle of
 * attack (α prot..α max, auto-trim frozen, A.FLOOR request), high speed (VMO+6 / MMO+0.01: nose-up demand,
 * reduced nose-down authority, trim frozen). Ground mode = direct; the flight law takes over at liftoff from
 * the order the rotation law had reached. Flare mode below 100 ft RA = attitude memorised and lowered 2° over
 * 8 s (the pilot flares); after the main gear touches, the nose is lowered at about 1°/s unless the pilot
 * holds it; ground mode after confirmed nose-gear touchdown.
 * Autopilot: A380XAFS gives load factor, bank and sideslip (ALIGN) itself; the sidestick does not move.
 * Roll: the sidestick commands a roll rate (max 15°/s); stick released holds the bank (≤ 33°) or
 * returns it to 33°; bank limit 67° (45° in high-AoA protection, 40° in high-speed protection, where a
 * released stick returns to wings level). Airborne manual yaw: pedals command sideslip;
 * yaw damping and turn coordination remain active.
 * Direct law (pass-through, manual trim) without IR/ADR data. The AP keeps its own actuator path.
 *
 * Steering: hand wheel (tiller) ±70° (full ≤ 20 kt, 0 at 70 kt), pedals ±6° (full ≤ 40 kt, 0 at
 * 130 kt; at every speed when an engine fails on the take-off roll). Without a hardware tiller the
 * pedals also steer the full ±70° at taxi speeds (≤ 10 kt,
 * blended out by 30 kt), unless the pilot separates the tiller from the pedals as on the real aircraft
 * (flyPad setting "Separate Tiller from Rudder Inputs"). Body-wheel steering opposite to the nose gear
 * beyond 20° of nose-wheel angle below 20 kt, up to 15°. The actuators are rate limited (heavy-aircraft
 * feel). A pushback tug turns the nose wheels itself: the hand wheel and the pedals are disconnected then.
 */
#ifndef A380X_FCTL_H
#define A380X_FCTL_H

#include <math.h>
#include <string.h>
#include "a380x_law.h"
#include "a380x_tail_ground.h"

#define A380X_FCTL_R2D 57.29577951308232
#define A380X_FCTL_G 9.80665
#define A380X_FCTL_KT 0.5144444444444444

enum { A380X_FCTL_LAW_OFF = 0, A380X_FCTL_LAW_NORMAL = 1, A380X_FCTL_LAW_DIRECT = 2 };
enum { A380X_FCTL_GROUND = 0, A380X_FCTL_FLIGHT = 1, A380X_FCTL_FLARE = 2 };
/* Protection bits (a380x/xp12/fbw/protections). */
enum { A380X_FCTL_PROT_ALPHA = 1, A380X_FCTL_PROT_HIGH_SPEED = 2, A380X_FCTL_PROT_PITCH = 4,
       A380X_FCTL_PROT_BANK = 8, A380X_FCTL_PROT_LOAD = 16, A380X_FCTL_PROT_ALPHA_FLOOR = 32 };

typedef struct {
    double dt;                     /* legacy adapter step (0: paused) */
    double rotation_dt;            /* actual simulator time elapsed */
    int rotation_clock_valid;      /* if absent, use dt for standalone callers */
    int enabled, powered;          /* crew switch (command), PRIM power */
    int adr_valid, ir_valid;       /* air data and inertial data for the normal law */
    int on_ground;                 /* any gear on the ground */
    int tail_geometry_valid;       /* valid tail terrain estimate, mains supported, nose clear */
    double tail_clearance_m, tail_closing_m_s;
    int gear_contacts_valid, main_on_ground, nose_on_ground;
    int go_around_power;           /* thrust intent independent of takeoff actuator ownership */
    int takeoff_power;             /* simulator takeoff-power intent; independent of entered VR */
    int thrust_uneven;             /* takeoff power, and an engine gives much less than the others */
    int ap_pitch_roll, ap_yaw;     /* an AP flies pitch/roll (own actuator path); AP rudder (ALIGN / ROLL OUT) */
    double ap_pitch, ap_roll;      /* the AP's yoke orders, for a bumpless handover at disconnect */
    double stick_pitch, stick_roll, pedals;   /* pilot, X-Plane yoke ratios: + nose up / right / right */
    int tiller_hardware;           /* a hardware tiller axis is assigned */
    int separate_tiller;           /* large nose-wheel angles come from the tiller alone, assigned or not */
    double tiller;                 /* hand wheel −1..1 (+ right): hardware + keyboard */
    double ias_kt, tas_kt, gs_kt, mach, vs_fpm;
    double pitch_deg, roll_deg, alpha_deg;
    double q_dps, p_dps, r_dps;    /* body rates: + nose up, + right wing down, + nose right */
    double nz;                     /* normal load factor, g */
    int yaw_channel_valid;
    double beta_deg;               /* heading relative to flown path, + right */
    int ra_valid;
    double ra_ft;
    int flap_index;                /* FLAPS lever 0 (clean) .. 4 (FULL) */
    double vmo_kt, mmo;            /* 0: A380 defaults 340 kt / M 0.89 */
    double mass_kg, fuel_kg;       /* 0: not known */
    double gear_moment_nm;         /* N m: pitching moment of the landing gear, + nose up */
    int surfaces_valid;            /* measured surfaces, deg: + nose up / right wing down / nose right */
    double elevator_deg, aileron_deg, rudder_deg;
    /* Orders of A380XAFS (a380x/afs/wire/state). While `afs` is set they replace the sidestick. */
    int afs;
    double afs_nz, afs_nz_rate;    /* load-factor increment around the flight path, g; g/s */
    double afs_bank, afs_roll_rate, afs_roll_acc;   /* deg, deg/s, deg/s^2 */
    int afs_align; double afs_beta;                 /* ALIGN: sideslip, deg, + nose right of the path */
    int afs_flare, afs_derotate;
    int afs_yaw; double afs_pedals;                 /* ROLL OUT: rudder and nose wheel, -1..1 */
} A380XFctlInputs;

typedef struct {
    int law, mode, protections, active;   /* active: artificial-stability corrections are being written */
    double pitch, roll, yaw;              /* total surface orders −1..1 */
    double artstab_pitch, artstab_roll, artstab_yaw;   /* = order − pilot input (X-Plane artstab) */
    int auto_trim;
    double trim_rate_deg_s;               /* THS order, + nose up */
    int steering;                         /* nose / body steering orders valid (on the ground) */
    double nose_deg, body_deg;            /* + right (body gear: opposite to the nose gear) */
    double nz_cmd, q_cmd, p_cmd, alpha_prot, alpha_max;
    int alpha_floor;                      /* A.FLOOR request for the A/THR */
    int rotation_active;                 /* ground pitch-rate law currently delivering an order */
    int rotation_tail_limited;           /* internal diagnostic: not a PFD indication */
    int beta_active;
    double beta_cmd;                      /* internal; no change to public contract */
    int flying;                           /* the flight law delivers pitch, roll and yaw (X-Plane's own law must rest) */
    int afs;                              /* it flies the orders of A380XAFS */
} A380XFctlOutputs;

typedef struct {
    int initialized, sensed, law, mode, prot;
    double blend;                 /* 0 ground (direct) .. 1 flight law */
    double airborne_s, ground_s, flight_s, release_s, roll_release_s;
    double gamma_ref; int gamma_hold;
    double bank_ref; int bank_hold;
    double flare_theta0, flare_t, flare_nose_s, flare_gap_s;
    int flare_main_contact;
    double nz_f, alpha_f, alpha_wind, alpha_dot, ias_prev, ias_rate;
    double trend;                 /* kt/s: airspeed trend for the flight law, gusts filtered out */
    int prot_alpha, prot_hs;
    double nose_deg, body_deg;
    int rotation_active;
    double rotation_q, rotation_int, rotation_order;
    double last_pitch, last_roll, last_yaw;   /* orders delivered last, -1..1: the next law starts from them */
    int afs_was;                  /* the autopilot's orders were flown in the last step */
    A380XLawState fly;            /* the flight law; fly.init: it is running */
    double rudder_carry;          /* deg: rudder of the flight law at touchdown, fading on the ground */
    double gear_m;                /* N m: pitching moment of the main gear, filtered */
    double level_i;               /* roll order that holds the wings level in the autopilot's roll-out, steady part */
    int was_on_ground;
} A380XFctlState;

/* X-Plane calibration, not Airbus specifications. This profile covers the sidestick, the pedals and the
 * takeoff rotation; the response in the air is tuned in a380x_law.h. */
typedef struct {
    double kp;                  /* normalized order per degree/second of rate error */
    double ki;                  /* normalized order per degree of accumulated rate error */
    double kff;                 /* normalized order per degree/second of rate demand */
    double lag_s;               /* demand filter time constant, seconds */
    double acceleration_deg_s2; /* demand slew limit, degrees/second squared */
} A380XFctlAxisTuning;

typedef struct {
    double arm_ias_kt, arm_gs_kt; /* X-Plane gates; not A380 trigger speeds */
    double target_deg_s;         /* deg/s per shaped stick unit, not a certified limit */
    double actuator_reversion_per_s; /* stock ACF per-step slew, normalized order / simulator s */
    A380XFctlAxisTuning response;
} A380XFctlRotationTuning;

typedef struct {
    double beta_clean_deg, beta_flaps_deg;  /* target per full pedal travel */
} A380XFctlYawTuning;

typedef struct {            /* the manual sidestick in the air */
    double nz_rate, flare_nz_rate;        /* g/s */
    double flare_w, flare_rate;           /* rad/s: response close to the ground; deg/s at full stick */
    double gamma_k, gamma_g, gamma_rate;  /* flight path held: 1/s, g, g/s */
    double roll_rate, roll_acc;           /* deg/s, deg/s^2 at full stick */
    double hold_rate, hold_acc;           /* the same while a bank is held */
    double derotation, derotation_k;      /* deg/s, nose down: largest; 1/s: per degree above the attitude on the wheels */
} A380XFctlManualTuning;

typedef struct {
    double stick_deadband;      /* normalized stick magnitude */
    double stick_linear_mix;    /* fraction of linear response; rest is cubic */
    double gain_reference_kt;   /* indicated airspeed at unity gain, knots */
    double gain_floor_kt;       /* lower bound on airspeed used in scheduling, knots */
    double gain_min, gain_max;  /* dimensionless schedule bounds */
    A380XFctlManualTuning manual;
    A380XFctlRotationTuning rotation;
    A380XFctlYawTuning yaw;
} A380XFctlTuning;

static const A380XFctlTuning a380x_fctl_tuning = {
    .stick_deadband = 0.03,
    .stick_linear_mix = 0.5,
    .gain_reference_kt = 250.0,
    .gain_floor_kt = 60.0,
    .gain_min = 0.35,
    .gain_max = 2.5,
    .manual = {.nz_rate = 1.0, .flare_nz_rate = 1.2, .flare_w = 2.4, .flare_rate = 5.0, .gamma_k = 0.25, .gamma_g = 0.14, .gamma_rate = 0.15,
               .roll_rate = 15.0, .roll_acc = 9.0, .hold_rate = 5.0, .hold_acc = 4.0, .derotation = 2.0, .derotation_k = 0.35},
    .yaw = {.beta_clean_deg = 5., .beta_flaps_deg = 6.},
    /* Rotation response is separate from the airborne law; 3 deg/s is
     * an Airbus normal-rotation reference, not the full-stick mapping. */
    .rotation = {
        .arm_ias_kt = 105.0, .arm_gs_kt = 80.0, .target_deg_s = 6.0,
        .actuator_reversion_per_s = 2.0,
        .response = {.kp = 0.13, .ki = 0.045, .kff = 0.049, .lag_s = 0.25, .acceleration_deg_s2 = 7.0},
    },
};

static inline double a380x_fctl_clamp(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }
/* The autopilot's roll-out: the wings stay level. In a crosswind the wing on its side lifts by itself between touchdown and
 * 60 kt when nobody holds it: from 30 kt on the bench aircraft tipped over. Quiet within 0.7 deg, because no runway is flat. */
static inline double a380x_fctl_wings_level(A380XFctlState *s, double phi, double p, double ias, double dt)
{
    const double off = phi > 0.7 ? phi - 0.7 : phi < -0.7 ? phi + 0.7 : 0.0, share = a380x_fctl_clamp((ias - 40.0) / 20.0, 0.0, 1.0);
    if (dt > 0.0) s->level_i = a380x_fctl_clamp(s->level_i - 0.04 * off * dt, -0.7, 0.7);
    return share * a380x_fctl_clamp(s->level_i - 0.12 * off - 0.08 * p, -1.0, 1.0);
}
static inline double a380x_fctl_finite(double v, double fallback) { return isfinite(v) ? v : fallback; }

/* Sidestick shaping: 3 % deadband, then half linear / half cubic (fine control near neutral). */
static inline double a380x_fctl_shape(double s)
{
    double a;
    s = a380x_fctl_clamp(a380x_fctl_finite(s, 0.0), -1.0, 1.0);
    a = fabs(s);
    if (a <= a380x_fctl_tuning.stick_deadband) return 0.0;
    a = (a - a380x_fctl_tuning.stick_deadband) / (1.0 - a380x_fctl_tuning.stick_deadband);
    a = a380x_fctl_tuning.stick_linear_mix * a +
        (1.0 - a380x_fctl_tuning.stick_linear_mix) * a * a * a;
    return s < 0 ? -a : a;
}

static inline double a380x_fctl_rate(double current, double target, double rate, double dt)
{
    double step = rate * dt;
    return current + a380x_fctl_clamp(target - current, -step, step);
}

static inline double a380x_fctl_lag(double current, double target, double tau, double dt)
{
    return tau > 0 ? current + (target - current) * (1.0 - exp(-dt / tau)) : target;
}

/* α prot / α max (deg, X-Plane body AoA) by FLAPS lever, reduced at high Mach. Port values below the
 * installed model's 15° stall-warning AoA. This model flies at 8.4° at VLS clean: α prot is the incidence at
 * 1.12 times the stall speed, α max the one at the stall speed, when VLS is 1.23 times it. */
static inline void a380x_fctl_alpha_limits(int flap_index, double mach, double *prot, double *max)
{
    static const double p[5] = {10.3, 11.5, 11.5, 11.0, 10.5};
    static const double m[5] = {13.0, 14.5, 14.5, 14.0, 13.5};
    int k = flap_index < 0 ? 0 : flap_index > 4 ? 4 : flap_index;
    double mach_cut = mach > 0.5 ? 6.0 * (mach - 0.5) : 0.0;
    *prot = p[k] - mach_cut;
    *max = m[k] - mach_cut;
}

/* Gain schedule on dynamic pressure: the surfaces' effect grows with IAS². */
static inline double a380x_fctl_gain(double ias_kt)
{
    double v = fmax(ias_kt, a380x_fctl_tuning.gain_floor_kt);
    double ratio = a380x_fctl_tuning.gain_reference_kt / v;
    return a380x_fctl_clamp(ratio * ratio, a380x_fctl_tuning.gain_min, a380x_fctl_tuning.gain_max);
}

static inline void a380x_fctl_init(A380XFctlState *s)
{
    memset(s, 0, sizeof(*s));
    s->initialized = 1;
    s->nz_f = 1.0;
}

/* The pilot's pedals, or the autopilot's in ROLL OUT. */
static inline double a380x_fctl_pedals(const A380XFctlInputs *i)
{
    return a380x_fctl_clamp(a380x_fctl_finite(i->afs_yaw ? i->afs_pedals : i->pedals, 0.0), -1.0, 1.0);
}

/* Steering: nose wheel (tiller + pedals, speed scheduled) and opposite body-wheel steering. */
static inline void a380x_fctl_steering(A380XFctlState *s, const A380XFctlInputs *i, A380XFctlOutputs *o)
{
    double gs = fabs(a380x_fctl_finite(i->gs_kt, 0.0)), dt = i->dt, nose, body = 0.0;
    double tiller_auth = 70.0 * a380x_fctl_clamp((70.0 - gs) / 50.0, 0.0, 1.0);
    /* An engine fails on the take-off roll: with the thrust of the aircraft file's engines the rudder alone holds the runway
     * only from about 155 kt (with the real thrust about 130), so the pedals go on turning the nose wheels. At 8 deg their
     * tyres hold all the side force they can (measured in the simulator); 6 deg left a light aircraft too little. */
    double pedal_auth = i->thrust_uneven ? 8.0 : 6.0 * a380x_fctl_clamp((130.0 - gs) / 90.0, 0.0, 1.0);
    nose = a380x_fctl_clamp(a380x_fctl_finite(i->tiller, 0.0), -1.0, 1.0) * tiller_auth
         + a380x_fctl_pedals(i) * pedal_auth;
    /* Keyboard / twist-grip pilots: the pedals turn the aircraft at taxi speed. Shaped like the sidestick: small
     * corrections stay small, and a twist grip that does not rest exactly in the middle does not steer. */
    if (!i->tiller_hardware && !i->separate_tiller && !i->afs_yaw)
        nose += 64.0 * a380x_fctl_clamp((30.0 - gs) / 20.0, 0.0, 1.0) * a380x_fctl_shape(i->pedals);
    nose = a380x_fctl_clamp(nose, -70.0, 70.0);
    if (!i->on_ground) nose = 0.0;               /* centring in flight */
    s->nose_deg = a380x_fctl_rate(s->nose_deg, nose, 20.0, dt);   /* nose-gear slew, deg/s */
    if (i->on_ground && gs < 20.0 && fabs(s->nose_deg) > 20.0)
        body = -(s->nose_deg > 0 ? 1.0 : -1.0) * fmin(15.0, (fabs(s->nose_deg) - 20.0) * 15.0 / 50.0);
    s->body_deg = a380x_fctl_rate(s->body_deg, body, 5.0, dt);
    o->steering = 1;
    o->nose_deg = s->nose_deg;
    o->body_deg = s->body_deg;
}

/* Pushback tug: its tow bar turns the nose wheels and the body gear stays straight, whatever the pilots steer. The
 * wheels move from where they are to the tug's angle, and after the disconnect to the order of the steering
 * (straight without one), each at the steering's own rates. */
typedef struct { int active; double nose_deg, body_deg; } A380XFctlTug;

static inline void a380x_fctl_tug(A380XFctlTug *t, int attached, double tug_deg, double wheel_deg, double body_wheel_deg,
                                  double dt, A380XFctlOutputs *o)
{
    double nose = o->steering ? o->nose_deg : 0.0, body = o->steering ? o->body_deg : 0.0;
    if (!attached && !t->active) return;
    if (!t->active) {
        t->active = 1;
        t->nose_deg = a380x_fctl_clamp(a380x_fctl_finite(wheel_deg, 0.0), -70.0, 70.0);
        t->body_deg = a380x_fctl_clamp(a380x_fctl_finite(body_wheel_deg, 0.0), -15.0, 15.0);
    }
    if (attached) { nose = a380x_fctl_clamp(a380x_fctl_finite(tug_deg, 0.0), -70.0, 70.0); body = 0.0; }
    t->nose_deg = a380x_fctl_rate(t->nose_deg, nose, 20.0, dt);
    t->body_deg = a380x_fctl_rate(t->body_deg, body, 5.0, dt);
    t->active = attached || fabs(t->nose_deg - nose) > 0.01 || fabs(t->body_deg - body) > 0.01;
    o->steering = 1;
    o->nose_deg = t->nose_deg;
    o->body_deg = t->body_deg;
}

/* Closed pitch-rate loop, limited to the order the artstab channel can actually deliver.
 * On engagement the demand starts at measured rate and feedback starts at the previous order. */
static inline void a380x_fctl_rotate(A380XFctlState *s, double target, double pilot, double q, double G, double dt)
{
    const A380XFctlAxisTuning *t = &a380x_fctl_tuning.rotation.response;
    double kp = t->kp * G, ki = t->ki * G, kff = t->kff * G, e, order;
    double lo = fmax(-1.0, pilot - 1.0), hi = fmin(1.0, pilot + 1.0);
    if (!s->rotation_active) {
        s->rotation_active = 1;
        s->rotation_q = q;
        s->rotation_order = a380x_fctl_clamp(s->last_pitch, lo, hi);
        s->rotation_int = s->rotation_order - kff * q;
        return;
    }
    s->rotation_q = a380x_fctl_rate(s->rotation_q,
        a380x_fctl_lag(s->rotation_q, target, t->lag_s, dt),
        t->acceleration_deg_s2, dt);
    e = s->rotation_q - q;
    order = s->rotation_int + kp * e + kff * s->rotation_q;
    if (!((order >= hi && e > 0.0) || (order <= lo && e < 0.0)))
        s->rotation_int = a380x_fctl_clamp(s->rotation_int + ki * e * dt, -0.8, 0.8);
    s->rotation_order = a380x_fctl_clamp(s->rotation_int + kp * e + kff * s->rotation_q, lo, hi);
}

/* What the flight law has to know about the airframe and its motion. */
static inline void a380x_fctl_law_input(const A380XFctlInputs *i, double dt, A380XLawIn *l)
{
    A380XLawAir air;
    memset(l, 0, sizeof(*l));
    air.ias_kt = i->ias_kt; air.tas_kt = i->tas_kt; air.mach = i->mach; air.mass_kg = i->mass_kg;
    air.fuel_kg = i->fuel_kg > 0 ? i->fuel_kg : -1.0;
    air.aileron = a380x_law_aileron_share(i->ias_kt);
    a380x_law_model(&air, &l->m);
    l->dt = dt;
    l->theta = a380x_fctl_finite(i->pitch_deg, 0.0); l->phi = a380x_fctl_finite(i->roll_deg, 0.0);
    l->q = a380x_fctl_finite(i->q_dps, 0.0); l->p = a380x_fctl_finite(i->p_dps, 0.0); l->r = a380x_fctl_finite(i->r_dps, 0.0);
    l->q_hi = 99.0; l->q_lo = -99.0;
}

/* One PRIM frame. */
static inline void a380x_fctl_step(A380XFctlState *s, const A380XFctlInputs *i, A380XFctlOutputs *o)
{
    const A380XFctlManualTuning *mt = &a380x_fctl_tuning.manual;
    double dt = a380x_fctl_clamp(a380x_fctl_finite(i->dt, 0.0), 0.0, 0.25);
    double rotation_dt = i->rotation_clock_valid && dt > 0.0
        ? a380x_fctl_clamp(a380x_fctl_finite(i->rotation_dt, 0.0), 0.0, 0.25) : dt;
    double pilot_pitch = a380x_fctl_clamp(a380x_fctl_finite(i->stick_pitch, 0.0), -1, 1);
    double pilot_roll = a380x_fctl_clamp(a380x_fctl_finite(i->stick_roll, 0.0), -1, 1);
    double pilot_yaw = a380x_fctl_clamp(a380x_fctl_finite(i->pedals, 0.0), -1, 1), pedals = a380x_fctl_pedals(i);
    double ias = a380x_fctl_finite(i->ias_kt, 0.0), V = fmax(a380x_fctl_finite(i->tas_kt, 0.0) * A380X_FCTL_KT, 50.0);
    double theta = a380x_fctl_finite(i->pitch_deg, 0.0), phi = a380x_fctl_finite(i->roll_deg, 0.0);
    double q = a380x_fctl_finite(i->q_dps, 0.0), p = a380x_fctl_finite(i->p_dps, 0.0), r = a380x_fctl_finite(i->r_dps, 0.0);
    double mach = a380x_fctl_finite(i->mach, 0.0), G = a380x_fctl_gain(ias);
    double vmo = i->vmo_kt > 100 ? i->vmo_kt : 340.0, mmo = i->mmo > 0.3 ? i->mmo : 0.89;
    double gamma, g_over_v = A380X_FCTL_G / V * A380X_FCTL_R2D;   /* deg/s of pitch rate per g */
    int full = i->flap_index >= 4, flaps = i->flap_index > 0, prot = 0, afs, normal;
    double nz_max = flaps ? 2.0 : 2.5, nz_min = flaps ? 0.0 : -1.0;
    double theta_max = full ? 25.0 : 30.0, theta_min = -15.0, phi_max = 67.0;
    double sp, sr, a_prot, a_max, a_floor, ias_pred, mach_pred, c, level, n, k_hs = 0.0, p_dem, pitch, roll, yaw, wings = 0.0;
    int rotate, flare_usable, retain_flare;
    A380XLawIn in;

    if (!s->initialized) a380x_fctl_init(s);
    memset(o, 0, sizeof(*o));
    a380x_fctl_alpha_limits(i->flap_index, mach, &a_prot, &a_max);
    o->alpha_prot = a_prot; o->alpha_max = a_max;
    if (!i->enabled || !i->powered) {           /* released: X-Plane's own controls and steering */
        a380x_fctl_init(s);
        o->law = A380X_FCTL_LAW_OFF;
        o->pitch = pilot_pitch; o->roll = pilot_roll; o->yaw = pilot_yaw;
        s->last_pitch = pilot_pitch; s->last_roll = pilot_roll; s->last_yaw = pilot_yaw;
        return;
    }
    s->law = i->adr_valid && i->ir_valid ? A380X_FCTL_LAW_NORMAL : A380X_FCTL_LAW_DIRECT;
    o->law = s->law;
    normal = s->law == A380X_FCTL_LAW_NORMAL;
    /* The autopilot flies through this law: the sidestick counts as released. */
    afs = i->afs && normal && !i->ap_pitch_roll && isfinite(i->afs_nz) && isfinite(i->afs_bank);
    sp = afs ? 0.0 : a380x_fctl_shape(i->stick_pitch);
    sr = afs ? 0.0 : a380x_fctl_shape(i->stick_roll);
    a380x_fctl_steering(s, i, o);

    /* ---- mode: ground / flight / flare ---- */
    flare_usable = normal && i->ra_valid && isfinite(i->ra_ft) && i->ra_ft <= 120.0 && !i->go_around_power;
    if (s->mode != A380X_FCTL_FLARE) {
        s->flare_main_contact = 0;
        s->flare_nose_s = s->flare_gap_s = 0.0;
    }
    retain_flare = s->mode == A380X_FCTL_FLARE && flare_usable && i->gear_contacts_valid;
    if (retain_flare && dt > 0) {
        const double contact_dt = i->rotation_clock_valid ? rotation_dt : dt;
        if (i->on_ground && i->main_on_ground) s->flare_main_contact = 1;
        if (i->on_ground && i->main_on_ground && i->nose_on_ground)
            s->flare_nose_s += contact_dt;
        else s->flare_nose_s = 0;
        if (s->flare_main_contact && !(i->on_ground && i->main_on_ground))
            s->flare_gap_s += contact_dt;
        else s->flare_gap_s = 0;
    }
    /* A brief nose contact or bounce does not end flare; an implausible or
     * unavailable contact report never latches the on-ground flare mode. */
    retain_flare = retain_flare && s->flare_main_contact &&
        s->flare_nose_s < .12 && s->flare_gap_s < .75;
    if (i->on_ground) {
        if (!s->was_on_ground) s->flight_s = s->airborne_s;
        s->ground_s += dt; s->airborne_s = 0;
        if (!retain_flare) {
            /* A landing: the law carries the nose until its gear is down, also after a bounce. */
            const int nose_up = normal && i->gear_contacts_valid && i->main_on_ground && !i->nose_on_ground && (afs || !i->takeoff_power);
            if (s->mode != A380X_FCTL_GROUND && s->ground_s > 0.0) s->mode = A380X_FCTL_GROUND;
            if (!nose_up || s->ground_s > 20.0) s->blend = a380x_fctl_rate(s->blend, 0.0, 1.0 / 2.0, dt);
            /* A skip during the takeoff roll goes straight back to the rotation law. */
            if (dt > 0 && s->flight_s < 5.0 && i->takeoff_power && !afs) s->blend = 0.0;
        }
    } else {
        s->airborne_s += dt; s->ground_s = 0;
        if (s->mode == A380X_FCTL_GROUND) s->mode = A380X_FCTL_FLIGHT;
        if (dt > 0) {
            /* The law had only a part of the elevator, or the rudder was the pedals': it starts from where they are. */
            if (s->blend < 1.0 || (s->was_on_ground && i->go_around_power)) memset(&s->fly, 0, sizeof(s->fly));
            s->blend = 1.0;
        }
        if (s->mode == A380X_FCTL_FLIGHT && flare_usable && i->ra_ft < 100.0 &&
            i->vs_fpm < 0 && s->airborne_s > 10.0) {
            s->mode = A380X_FCTL_FLARE; s->flare_theta0 = theta; s->flare_t = 0;
        } else if (s->mode == A380X_FCTL_FLARE && (!flare_usable ||
            (s->flare_main_contact && !retain_flare))) s->mode = A380X_FCTL_FLIGHT;
    }
    if (dt > 0) s->was_on_ground = i->on_ground;
    o->mode = s->mode;
    s->nz_f = a380x_fctl_lag(s->nz_f, a380x_fctl_finite(i->nz, 1.0), 0.5, dt);
    gamma = asin(a380x_fctl_clamp(a380x_fctl_finite(i->vs_fpm, 0.0) * 0.00508 / V, -1, 1)) * A380X_FCTL_R2D;
    {   /* Angle of attack for the protections: what the aircraft does itself (attitude minus flight path) plus the
         * wind, slowly. One gust neither trips them nor drops the autopilot in the flare. */
        double own = (theta - gamma) / fmax(cos(phi / A380X_FCTL_R2D), 0.5), seen = a380x_fctl_finite(i->alpha_deg, own), was = s->alpha_f;
        s->alpha_wind = s->sensed ? a380x_fctl_lag(s->alpha_wind, seen - own, 2.5, dt) : seen - own;
        s->alpha_f = own + s->alpha_wind;
        if (dt > 0 && s->sensed) s->alpha_dot = a380x_fctl_lag(s->alpha_dot, (s->alpha_f - was) / dt, 0.4, dt);
        s->sensed = 1;
    }
    if (dt > 0 && s->ias_prev > 0) s->ias_rate = a380x_fctl_lag(s->ias_rate, a380x_fctl_clamp((ias - s->ias_prev) / dt, -20, 20), 1.0, dt);
    s->ias_prev = ias;
    s->trend = i->on_ground ? 0.0 : a380x_fctl_lag(s->trend, s->ias_rate, 2.5, dt);

    /* Enter only on a settled ground roll with usable air data and an aft order. Once active,
     * keep rate feedback through stick release, and yield at once on rejected takeoff or AP/direct. */
    rotate = normal && !i->ap_pitch_roll && !afs && i->on_ground &&
        s->blend <= 0.0 && i->takeoff_power && isfinite(i->q_dps) &&
        isfinite(i->ias_kt) && isfinite(i->gs_kt) &&
        (s->rotation_active ||
         (sp > 0.0 && ias >= a380x_fctl_tuning.rotation.arm_ias_kt &&
          i->gs_kt >= a380x_fctl_tuning.rotation.arm_gs_kt));
    if (rotate) {
        const double requested = a380x_fctl_tuning.rotation.target_deg_s * sp;
        const double target = a380x_tail_rotation_target(requested, i->tail_geometry_valid,
                                      i->tail_clearance_m, i->tail_closing_m_s);
        if (rotation_dt > 0.0) a380x_fctl_rotate(s, target, pilot_pitch, q, G, rotation_dt);
        o->rotation_tail_limited = s->rotation_active && target < requested;
    } else if (dt > 0.0 || !normal || i->ap_pitch_roll) s->rotation_active = 0;

    if (afs && i->on_ground && s->mode == A380X_FCTL_GROUND) wings = a380x_fctl_wings_level(s, phi, p, ias, dt); else s->level_i = 0.0;

    /* Direct law, the AP's own path, or ground mode: the flight law rests and will start from these orders. */
    if (!normal || i->ap_pitch_roll || s->blend <= 0.0) {
        double hand_pitch = i->ap_pitch_roll ? a380x_fctl_finite(i->ap_pitch, 0.0) :
                            s->rotation_active && rotate ? s->rotation_order : pilot_pitch;
        double hand_roll = i->ap_pitch_roll ? a380x_fctl_finite(i->ap_roll, 0.0) : afs ? wings : pilot_roll;
        memset(&s->fly, 0, sizeof(s->fly));
        s->rudder_carry = 0.0;
        s->gamma_hold = s->bank_hold = 0; s->bank_ref = phi; s->gamma_ref = gamma;
        s->release_s = s->roll_release_s = 0.0;
        s->prot_alpha = s->prot_hs = 0; s->prot = 0; s->afs_was = 0;
        o->pitch = hand_pitch; o->roll = hand_roll; o->yaw = pedals;
        if (normal && !i->on_ground && !i->ap_yaw && s->blend > 0.0) {
            double r_turn = g_over_v * tan(a380x_fctl_clamp(phi, -60, 60) / A380X_FCTL_R2D) * cos(phi / A380X_FCTL_R2D);
            o->yaw = a380x_fctl_clamp(pedals - a380x_fctl_clamp(0.10 * G * (r - r_turn), -0.25, 0.25), -1, 1);
        }
        o->artstab_yaw = i->ap_yaw ? 0.0 : o->yaw - pilot_yaw;
        o->active = normal;
        o->rotation_active = s->rotation_active && rotate;
        o->artstab_pitch = o->rotation_active ? hand_pitch - pilot_pitch : 0.0;
        o->artstab_roll = afs ? hand_roll - pilot_roll : 0.0;
        if (dt > 0.0) { s->last_pitch = hand_pitch; s->last_roll = hand_roll; s->last_yaw = o->yaw; }
        o->q_cmd = o->rotation_active ? s->rotation_q : q;
        o->p_cmd = p; o->nz_cmd = s->nz_f;
        return;
    }

    /* ---- the flight law ---- */
    a380x_fctl_law_input(i, dt, &in);
    in.beta = a380x_fctl_clamp(a380x_fctl_finite(i->beta_deg, 0.0), -30.0, 30.0);
    in.beta_trim = i->yaw_channel_valid && !i->ap_yaw && isfinite(i->beta_deg) && fabs(i->beta_deg) <= 45.0 && ias > 95.0 && !i->on_ground;
    {   /* The rudder as X-Plane shows it, but never further from the last order than what the ailerons add to it: a reading that
         * is missing, stuck or of the wrong sign must not turn round what the yaw law learns from it. */
        const double order = s->last_yaw * A380X_LAW_RUDDER_DEG;
        in.rudder = i->surfaces_valid ? a380x_fctl_clamp(a380x_fctl_finite(i->rudder_deg, order), order - 3.0, order + 3.0) : order;
    }
    in.nz = a380x_fctl_finite(i->nz, 1.0);
    in.speed_rate = i->on_ground ? 0.0 : a380x_fctl_clamp(s->trend, -4.0, 4.0) / fmax(ias, 90.0);
    {   /* main gear on the runway: elevator against the moment of its load */
        double jp, jr, jy, m = i->mass_kg > 0 ? i->mass_kg : 430000.0;
        a380x_law_inertia(m, i->fuel_kg > 0 ? i->fuel_kg : -1.0, &jp, &jr, &jy);
        double arm = a380x_fctl_clamp(-a380x_fctl_finite(i->gear_moment_nm, 0.0), 0.0, 10.0 * m * A380X_FCTL_G);
        s->gear_m = i->on_ground ? (i->nose_on_ground ? s->gear_m : a380x_fctl_lag(s->gear_m, arm, 0.15, dt)) : 0.0;
        in.ground = i->on_ground && i->main_on_ground;
        in.gear_deg = a380x_fctl_clamp(s->gear_m / (m * jp) * A380X_FCTL_R2D / in.m.mde, 0.0, 25.0);
        /* Nose gear down: the elevator goes to neutral with the blend. The wheels touch in an automatic go-around: nobody
         * pulls, so the attitude stays and the aircraft flies again a few knots later. */
        in.q_order = i->nose_on_ground ? q : afs && i->go_around_power ? 0.0 : 4.0 * sp - a380x_fctl_clamp(mt->derotation_k * (theta + 1.0), 0.7, mt->derotation);
    }
    if (!s->fly.init)
        a380x_law_start(&s->fly, &in,
            i->surfaces_valid ? i->elevator_deg : s->last_pitch * A380X_LAW_ELEVATOR_DEG,
            i->surfaces_valid ? i->aileron_deg : s->last_roll * A380X_LAW_AILERON_DEG,
            in.rudder);
    c = cos(theta / A380X_FCTL_R2D) * cos(phi / A380X_FCTL_R2D);

    /* ---- protections (normal law, airborne) ---- */
    if (!s->prot_alpha && !i->on_ground && s->alpha_f > (i->ra_valid && i->ra_ft < 100 ? a_max : a_prot)) s->prot_alpha = 1;
    else if (s->prot_alpha && (i->on_ground || sp < -0.5 || (s->alpha_f < a_prot - 1.0 && sp <= 0.3))) s->prot_alpha = 0;
    /* High speed: VMO+6 / MMO+0.01, anticipated with the 5 s speed trend. */
    ias_pred = ias + 5.0 * a380x_fctl_clamp(s->trend, 0.0, 4.0);
    mach_pred = mach * ias_pred / fmax(ias, 60.0);
    if (!s->prot_hs && (ias_pred > vmo + 6.0 || mach_pred > mmo + 0.01) && ias > vmo - 15.0) s->prot_hs = 1;
    /* it ends on the same predicted speed it starts on (hysteresis), or it toggled every step between VMO - 15 and VMO */
    else if (s->prot_hs && ias < vmo && mach < mmo && ias_pred < vmo + 3.0 && mach_pred < mmo + 0.005) s->prot_hs = 0;
    if (s->prot_alpha) { prot |= A380X_FCTL_PROT_ALPHA; phi_max = 45.0; }
    if (s->prot_hs) { prot |= A380X_FCTL_PROT_HIGH_SPEED; phi_max = 40.0; }

    /* ---- pitch: the load factor wanted ---- */
    {   /* The load factor of this flight path in this turn. Beyond 33 deg of bank that of 33 deg stays: there the
         * aircraft descends unless the pilot pulls. */
        double phi_c = a380x_fctl_clamp(phi, -33.0, 33.0) / A380X_FCTL_R2D;
        level = cos(theta / A380X_FCTL_R2D) * cos(phi_c) + tan(phi_c) * sin(phi_c);
    }
    if (afs && !i->on_ground) {
        n = level + a380x_fctl_clamp(i->afs_nz, -0.5, 0.5) / fmax(cos(phi / A380X_FCTL_R2D), 0.7);
        in.n_rate = a380x_fctl_clamp(a380x_fctl_finite(i->afs_nz_rate, 0.05), 0.01, 1.0);
        if (i->afs_flare) { in.w_n = mt->flare_w; in.flare = 1; }
        /* The pilot's order ends with the stick; the reference model keeps the change smooth. */
        if (!s->afs_was) s->fly.n_order = a380x_fctl_clamp(s->fly.n_order, level - 0.05, level + 0.05);
        s->gamma_hold = 0; s->release_s = 0.0;
        s->flare_theta0 = theta; s->flare_t = 0.0;   /* the flare law starts from here when the autopilot goes off */
    } else if (s->mode == A380X_FCTL_FLARE) {
        /* Flare law: attitude memorised at entry, lowered 2° over 8 s; the stick turns it at up to 5°/s and a released
         * stick holds it. With the main gear on the runway the nose comes down at a gentle rate, unless the stick
         * holds it. */
        const double down = 2.0 * fmin(s->flare_t += dt, 8.0) / 8.0;
        s->flare_theta0 = a380x_fctl_clamp(s->flare_theta0 + mt->flare_rate * sp * dt, theta + down - 4.0, theta + down + 4.0);
        n = c + (0.6 * (s->flare_theta0 - down - theta) + mt->flare_rate * sp) / g_over_v;
        in.n_rate = mt->flare_nz_rate;
        in.w_n = mt->flare_w;
        in.flare = 1;
    } else {
        double s_eff = sp, dnz;
        if (s->prot_hs) {
            /* Nose-down authority fades to zero by VMO+16 / MMO+0.04 (full forward stick then holds about
             * that speed) and an automatic nose-up demand grows with the overspeed. */
            k_hs = a380x_fctl_clamp(fmax((ias_pred - vmo) / 16.0, (mach_pred - mmo) / 0.04), 0.0, 1.0);
            if (s_eff < 0) s_eff *= 1.0 - k_hs;
        }
        dnz = s_eff >= 0 ? s_eff * (nz_max - 1.0) : s_eff * (1.0 - nz_min);
        /* Flight-path stability: stick released (after 1 s) holds the flight path angle. */
        if (fabs(sp) > 0.0) { s->release_s = 0; s->gamma_hold = 0; }
        else if ((s->release_s += dt) > 1.0 && !s->gamma_hold && fabs(q - g_over_v * (level - c)) < 1.0) {
            s->gamma_hold = 1; s->gamma_ref = gamma;
        }
        if (s->gamma_hold && fabs(phi) <= 33.0 && !s->prot_alpha && !s->prot_hs)
            dnz += a380x_fctl_clamp(mt->gamma_k * (s->gamma_ref - gamma) / g_over_v, -mt->gamma_g, mt->gamma_g);
        n = level + dnz;
        in.n_rate = s->gamma_hold ? mt->gamma_rate : mt->nz_rate;
    }
    if (s->prot_hs)
        n += 0.3 * k_hs + 0.03 * fmax(0.0, fmax(ias - vmo - 16.0, (mach - mmo - 0.04) * 600.0));
    if (n >= nz_max || n <= nz_min) prot |= A380X_FCTL_PROT_LOAD;
    n = a380x_fctl_clamp(n, nz_min, nz_max);
    if (s->prot_alpha || s->mode == A380X_FCTL_FLARE) {
        /* High-AoA protection: the stick commands α between α prot (released) and α max (full aft). The load factor
         * of that α is the present one plus the lift of the α still missing. */
        const int fl = s->mode == A380X_FCTL_FLARE;     /* in the flare the stick has the whole of it, up to alpha max */
        double a_cmd = fl ? a_max : a_prot + fmax(sp, 0.0) * (a_max - a_prot) + fmin(sp, 0.0) * 4.0;
        double top = s->nz_f + (fl ? 2.0 : 1.0) * in.m.nza * (a_cmd - s->alpha_f - 0.5 * s->alpha_dot);
        if (n > top) { n = fmax(top, nz_min); in.n_rate = fmax(in.n_rate, 0.6); }
    }
    in.n_order = n;
    {   /* pitch attitude: the rate fades out towards the limit */
        double theta_pred = theta + 0.8 * q;
        in.q_hi = 0.6 * (theta_max - theta_pred); in.q_lo = -0.6 * (theta_pred - theta_min);
        if (n > c + in.q_hi / g_over_v || n < c + in.q_lo / g_over_v) {
            if (theta > theta_max - 3 || theta < theta_min + 3) prot |= A380X_FCTL_PROT_PITCH;
            in.n_rate = fmax(in.n_rate, 0.8);
        }
    }
    /* Auto-trim: THS unloads the elevator (not in protections, steep bank, flare or just after liftoff). */
    if (s->mode == A380X_FCTL_FLIGHT && s->airborne_s > 5.0 && !s->prot_alpha && !s->prot_hs &&
        fabs(phi) <= 33.0 && s->nz_f > 0.5 && s->nz_f < 1.5 && ias > 100.0)
        in.ths_limit = flaps ? 0.5 : 0.3;

    /* ---- roll ---- */
    if (afs) {
        in.bank_mode = 1;
        in.phi_order = i->on_ground ? 0.0 : a380x_fctl_clamp(i->afs_bank, -33.0, 33.0);
        in.p_max = a380x_fctl_clamp(a380x_fctl_finite(i->afs_roll_rate, 3.0), 0.5, 15.0);
        in.p_acc = a380x_fctl_clamp(a380x_fctl_finite(i->afs_roll_acc, 1.5), 0.2, 15.0);
        s->bank_hold = 0; s->roll_release_s = 0.0;
    } else {
        p_dem = sr * mt->roll_rate;
        if (sr == 0.0) {
            if (!s->bank_hold && ((s->roll_release_s += dt) > 0.5 || fabs(p) < 2.0)) {
                s->bank_hold = 1; s->bank_ref = a380x_fctl_clamp(phi + 0.35 * p, -33.0, 33.0);
            }
        } else { s->bank_hold = 0; s->roll_release_s = 0.0; }
        if (s->bank_hold) {
            if (s->prot_hs) s->bank_ref = 0.0;                          /* high speed: wings level */
            in.bank_mode = 1; in.phi_order = s->bank_ref;
            in.p_max = mt->hold_rate; in.p_acc = mt->hold_acc;
        } else {
            in.p_max = mt->roll_rate; in.p_acc = mt->roll_acc;
            if (fabs(phi) > 33.0) p_dem -= 0.44 * (fabs(phi) - 33.0) * (phi > 0 ? 1.0 : -1.0);   /* spiral stability */
        }
        /* The bank limit: the rate fades out, and beyond it the aircraft rolls back. */
        if (p_dem * phi > 0 && fabs(p_dem) > 0.6 * (phi_max - fabs(phi))) {
            p_dem = (p_dem > 0 ? 1.0 : -1.0) * fmax(0.0, 0.6 * (phi_max - fabs(phi)));
            if (fabs(phi) > phi_max - 5.0) prot |= A380X_FCTL_PROT_BANK;
        }
        if (fabs(phi) > phi_max) {
            /* back at least this fast; the stick may do it faster, and a released stick goes on to 33 deg (or level) */
            const double back = fmin(5.0, 0.8 * (fabs(phi) - phi_max));
            p_dem = phi > 0 ? fmin(p_dem, -back) : fmax(p_dem, back);
            prot |= A380X_FCTL_PROT_BANK;
        }
        in.p_order = p_dem;
    }

    /* ---- yaw: the pedals command sideslip; damper and turn coordination stay ---- */
    in.beta_order = in.beta_trim ? (afs ? (i->afs_align ? a380x_fctl_clamp(i->afs_beta, -10.0, 10.0) : 0.0)
                                        : pedals * (flaps ? a380x_fctl_tuning.yaw.beta_flaps_deg : a380x_fctl_tuning.yaw.beta_clean_deg)) : 0.0;

    a380x_law_step(&s->fly, &in);
    pitch = s->fly.de / A380X_LAW_ELEVATOR_DEG;
    roll = s->fly.da / A380X_LAW_AILERON_DEG;
    yaw = s->fly.dr / A380X_LAW_RUDDER_DEG;
    if (in.beta_trim) { o->beta_active = 1; o->beta_cmd = s->fly.beta; s->rudder_carry = 0.0; }
    else {
        /* On the ground the pedals move the rudder itself. What the flight law held against the crosswind fades. */
        double damper = a380x_fctl_clamp(0.10 * G * (r - g_over_v * sin(a380x_fctl_clamp(phi, -60, 60) / A380X_FCTL_R2D)), -0.25, 0.25);
        if (s->rudder_carry == 0.0) s->rudder_carry = s->last_yaw - (pedals - damper) + 1e-9;
        s->rudder_carry = a380x_fctl_lag(s->rudder_carry, 1e-9, 4.0, dt);
        yaw = a380x_fctl_clamp(pedals - damper + s->rudder_carry, -1.0, 1.0);
        s->fly.dr_trim = 0.0;
    }
    o->q_cmd = s->fly.q_d; o->p_cmd = s->fly.p; o->nz_cmd = s->fly.n_order;
    o->auto_trim = in.ths_limit > 0;
    o->trim_rate_deg_s = s->fly.ths_rate;

    /* α floor (A/THR TOGA): between α prot and α max, from liftoff down to 100 ft RA, below M 0.6. */
    a_floor = a_prot + 0.6 * (a_max - a_prot);
    o->alpha_floor = !i->on_ground && (!i->ra_valid || i->ra_ft > 100.0 || s->mode != A380X_FCTL_FLARE) && mach < 0.6 &&
        (s->alpha_f > a_floor || (s->prot_alpha && sp > 0.55));
    if (o->alpha_floor) prot |= A380X_FCTL_PROT_ALPHA_FLOOR;

    /* After the nose gear has touched, back to the direct stick within 2 s. */
    o->pitch = a380x_fctl_clamp((1.0 - s->blend) * (afs ? 0.0 : pilot_pitch) + s->blend * pitch, -1, 1);
    o->roll = a380x_fctl_clamp((1.0 - s->blend) * (afs ? wings : pilot_roll) + s->blend * roll, -1, 1);
    o->yaw = a380x_fctl_clamp(yaw, -1, 1);
    /* Not limited to +-1: with the stick fully back and a nose-down order (angle-of-attack protection) the difference
     * is larger. */
    o->artstab_pitch = o->pitch - pilot_pitch;
    o->artstab_roll = o->roll - pilot_roll;
    o->artstab_yaw = i->ap_yaw ? 0.0 : o->yaw - pilot_yaw;
    if (dt > 0.0) { s->last_pitch = o->pitch; s->last_roll = o->roll; s->last_yaw = o->yaw; }
    o->active = o->flying = 1;
    o->afs = afs;
    if (dt > 0.0) s->afs_was = afs;
    o->protections = s->prot = prot;
}

#endif
