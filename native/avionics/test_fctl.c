/* SPDX-License-Identifier: GPL-3.0-or-later
 * Tests of the A380 flight-control laws and steering (a380x_fctl.h, docs/FLIGHT_CONTROLS.md).
 *
 * Unit checks (modes, AP bypass, direct law, steering schedule) and a closed-loop bench: a
 * hand-written heavy-jet airframe (point-mass longitudinal + short period, linear roll / Dutch roll,
 * a simple speed-holding thrust loop). It is NOT X-Plane's flight model; every closed-loop case is
 * re-flown with half and double control power, so the port gains are checked for robustness rather
 * than tuned to one model.
 */
#include "a380x_fctl.h"
#include <assert.h>
#include <stdio.h>

static int failures, checks;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

#define D2R 0.017453292519943295
#define R2D 57.29577951308232
#define G0 9.80665

/* ---------------------------------------------------------------- bench airframe */
typedef struct {
    double V, gam, theta, q, h, alpha;      /* m/s, rad */
    double phi, p, r, beta, psi;
    double ths_deg, thrust;                 /* stabiliser, N */
    double nz;
    double m, pitch_power, roll_power;      /* kg, control-power multipliers */
    int flaps, athr;
    double v_target;
} Bench;

static void bench_init(Bench *b, double kias, int flaps, double pitch_power, double roll_power)
{
    memset(b, 0, sizeof(*b));
    b->V = kias * 0.514444; b->m = 450000; b->flaps = flaps;
    b->pitch_power = pitch_power; b->roll_power = roll_power;
    b->h = 3000; b->athr = 1; b->v_target = b->V;
    b->ths_deg = 0; b->nz = 1;
}

static double bench_cl0(const Bench *b) { return b->flaps ? 0.9 : 0.25; }

/* Trim the bench: α for 1 g, then the stabiliser for zero elevator, and the thrust. */
static void bench_trim(Bench *b)
{
    const double rho = 1.225, S = 845, W = b->m * G0;
    double qbar = 0.5 * rho * b->V * b->V, cl = W / (qbar * S);
    b->alpha = (cl - bench_cl0(b)) / 5.5;
    b->theta = b->alpha; b->gam = 0;
    /* Cm = 0.02 - 1.2 (α - 0) + 0.06 * ths(deg)*D2R*... : solve ths for Cm = 0 with zero elevator. */
    b->ths_deg = -(0.02 - 1.2 * b->alpha) / (2.0 * D2R);
    b->thrust = qbar * S * (0.022 + 0.045 * cl * cl);
}

/* One bench step with the FBW surface orders (−1..1, + nose up / right). */
static void bench_step(Bench *b, double pitch, double roll, double yaw, double dt)
{
    const double rho = 1.225, S = 845, c = 12.3, Iyy = 6.5e7, W = b->m * G0;
    double qbar = 0.5 * rho * b->V * b->V, qref = 0.5 * rho * pow(250 * 0.514444, 2), sc = qbar / qref;
    double cl, cd, cm, lift, drag, de = pitch * 25 * D2R;
    b->alpha = b->theta - b->gam;
    cl = bench_cl0(b) + 5.5 * b->alpha + 0.35 * de * b->pitch_power;
    cl = fmin(cl, b->flaps ? 2.4 : 1.45);                              /* stall plateau */
    cd = 0.022 + 0.045 * cl * cl;
    cm = 0.02 - 1.2 * b->alpha - 25.0 * b->q * c / (2 * b->V) + 1.6 * de * b->pitch_power + 2.0 * b->ths_deg * D2R;
    lift = qbar * S * cl; drag = qbar * S * cd;
    b->thrust = fmax(0.0, fmin(1.2e6, b->thrust + (b->athr ? 0.02 * W * (b->v_target - b->V) * dt : 0)));
    b->V += ((b->thrust * cos(b->alpha) - drag) / b->m - G0 * sin(b->gam)) * dt;
    b->gam += ((lift + b->thrust * sin(b->alpha)) * cos(b->phi) - W * cos(b->gam)) / (b->m * b->V) * dt;
    b->q += qbar * S * c * cm / Iyy * dt;
    /* lateral-directional, derivatives scaled with dynamic pressure */
    {
        double Lp = -0.8 * sqrt(sc), Lda = 0.35 * sc * b->roll_power, Lb = -0.8 * sc, Nb = 0.5 * sc, Nr = -0.25 * sqrt(sc);
        double Ndr = 0.12 * sc, Yb = -0.1 * sqrt(sc);
        b->p += (Lp * b->p + Lda * roll + Lb * b->beta) * dt;
        b->r += (Nb * b->beta + Nr * b->r + Ndr * yaw) * dt;
        b->beta += (Yb * b->beta - b->r + G0 / b->V * sin(b->phi) * cos(b->theta)) * dt;
        b->phi += (b->p + (b->q * sin(b->phi) + b->r * cos(b->phi)) * tan(b->theta)) * dt;
        b->psi += (b->q * sin(b->phi) + b->r * cos(b->phi)) / cos(b->theta) * dt;
    }
    b->theta += (b->q * cos(b->phi) - b->r * sin(b->phi)) * dt;
    b->h += b->V * sin(b->gam) * dt;
    b->nz = lift / W;
}

static void bench_inputs(const Bench *b, A380XFctlInputs *i, double stick_pitch, double stick_roll, double dt)
{
    memset(i, 0, sizeof(*i));
    i->dt = dt; i->enabled = i->powered = i->adr_valid = i->ir_valid = 1;
    i->stick_pitch = stick_pitch; i->stick_roll = stick_roll;
    i->ias_kt = i->tas_kt = b->V / 0.514444; i->gs_kt = i->ias_kt; i->mach = b->V / 340.0;
    i->vs_fpm = b->V * sin(b->gam) / 0.00508;
    i->pitch_deg = b->theta * R2D; i->roll_deg = b->phi * R2D; i->alpha_deg = (b->theta - b->gam) * R2D;
    i->q_dps = b->q * R2D; i->p_dps = b->p * R2D; i->r_dps = b->r * R2D; i->nz = b->nz;
    i->ra_valid = 1; i->ra_ft = b->h / 0.3048; i->flap_index = b->flaps ? 3 : 0;
}

typedef struct { double max_nz, min_nz, max_theta, min_theta, max_alpha, max_phi, q_rms, h_dev, phi_end, gam_dev, max_kt; } Stats;

typedef double (*StickFn)(double t, const Bench *b);
static double zero(double t, const Bench *b) { (void)t; (void)b; return 0; }

/* Fly a case: settle 20 s hands off in the flight law, then the stick inputs for `seconds`. */
static Stats fly(Bench *b, A380XFctlState *s, StickFn pitch_fn, StickFn roll_fn, double seconds, double from_stats)
{
    const double dt = 0.02;
    Stats st;
    double t, h0 = 0, n = 0, gam0 = 0;
    A380XFctlInputs in; A380XFctlOutputs out;
    memset(&st, 0, sizeof(st));
    st.max_nz = st.max_theta = st.max_alpha = st.max_phi = -1e9; st.min_nz = st.min_theta = 1e9;
    for (t = 0; t < seconds; t += dt) {
        bench_inputs(b, &in, pitch_fn(t, b), roll_fn(t, b), dt);
        a380x_fctl_step(s, &in, &out);
        if (out.auto_trim) b->ths_deg += out.trim_rate_deg_s * dt;
        bench_step(b, out.pitch, out.roll, out.yaw, dt);
        assert(isfinite(b->V) && isfinite(b->theta) && isfinite(b->phi));
        if (t >= from_stats) {
            if (n == 0) { h0 = b->h; gam0 = b->gam * R2D; }
            st.max_nz = fmax(st.max_nz, b->nz); st.min_nz = fmin(st.min_nz, b->nz);
            st.max_theta = fmax(st.max_theta, b->theta * R2D); st.min_theta = fmin(st.min_theta, b->theta * R2D);
            st.max_alpha = fmax(st.max_alpha, (b->theta - b->gam) * R2D); st.max_phi = fmax(st.max_phi, fabs(b->phi * R2D));
            st.q_rms += b->q * R2D * b->q * R2D; n += 1; st.max_kt = fmax(st.max_kt, b->V / 0.514444);
            st.h_dev = fmax(st.h_dev, fabs(b->h - h0)); st.gam_dev = fmax(st.gam_dev, fabs(b->gam * R2D - gam0));
        }
    }
    st.q_rms = n > 0 ? sqrt(st.q_rms / n) : 0; st.phi_end = b->phi * R2D;
    return st;
}

static void airborne(A380XFctlState *s, Bench *b)
{
    /* Enter the flight law (liftoff blend completed) with the bench trimmed. */
    a380x_fctl_init(s);
    s->mode = A380X_FCTL_FLIGHT; s->blend = 1; s->airborne_s = 100;
    bench_trim(b);
}

static double pull_03(double t, const Bench *b) { (void)b; return t < 5 ? 0.3 : 0; }
static double full_aft(double t, const Bench *b) { (void)t; (void)b; return 1.0; }
static double full_fwd(double t, const Bench *b) { (void)b; return t < 15 ? -1.0 : 0; }
static double roll_half(double t, const Bench *b) { (void)b; return t < 2.0 ? 0.5 : 0; }
static double roll_full(double t, const Bench *b) { (void)b; return t < 12 ? 1.0 : 0; }
static double roll_hard(double t, const Bench *b) { (void)b; return t < 5 ? 1.0 : 0; }
static double roll_to_30(double t, const Bench *b) { return (t < 20 && b->phi * R2D < 30) ? 0.4 : 0; }

static void test_closed_loop(double power, const char *label)
{
    Bench b; A380XFctlState s; Stats st;
    /* 1. hands-off clean 250 kt and approach 150 kt: steady, path and altitude held, trim unloads */
    bench_init(&b, 250, 0, power, power); airborne(&s, &b);
    st = fly(&b, &s, zero, zero, 90, 20);
    CHECK(st.q_rms < 0.3 && st.h_dev < 120, "%s clean hands off: q rms %.2f, altitude drift %.0f m", label, st.q_rms, st.h_dev);
    CHECK(fabs(s.last_pitch) < 0.08, "%s auto-trim unloads the elevator: %.3f", label, s.last_pitch);
    bench_init(&b, 150, 1, power, power); airborne(&s, &b);
    st = fly(&b, &s, zero, zero, 60, 20);
    CHECK(st.q_rms < 0.3 && st.h_dev < 120, "%s approach hands off: q rms %.2f, drift %.0f m", label, st.q_rms, st.h_dev);
    bench_init(&b, 320, 0, power, power); airborne(&s, &b);
    st = fly(&b, &s, zero, zero, 60, 20);
    CHECK(st.q_rms < 0.3 && st.h_dev < 120, "%s 320 kt hands off: q rms %.2f, drift %.0f m", label, st.q_rms, st.h_dev);
    bench_init(&b, 140, 1, power, power); b.flaps = 1; airborne(&s, &b);
    st = fly(&b, &s, zero, zero, 60, 20);
    CHECK(st.q_rms < 0.3 && st.h_dev < 120, "%s 140 kt flaps hands off: q rms %.2f, drift %.0f m", label, st.q_rms, st.h_dev);
    /* high-speed protection: full forward stick at level-flight thrust from 330 kt, then released */
    bench_init(&b, 330, 0, power, power); airborne(&s, &b); b.athr = 0; b.h = 9000;
    st = fly(&b, &s, full_fwd, zero, 15, 0);
    CHECK(st.max_kt < 340 + 35, "%s high-speed protection in a dive: %.0f kt", label, st.max_kt);
    st = fly(&b, &s, zero, zero, 60, 40);
    CHECK(st.max_kt < 342, "%s back below VMO after the release: %.0f kt", label, st.max_kt);
    /* 2. small pull: about 1.2 g, then the new path is held */
    bench_init(&b, 250, 0, power, power); airborne(&s, &b);
    fly(&b, &s, zero, zero, 20, 99);
    st = fly(&b, &s, pull_03, zero, 5, 0);
    CHECK(st.max_nz > 1.08 && st.max_nz < 1.45, "%s 0.3 pull: max nz %.2f", label, st.max_nz);
    st = fly(&b, &s, zero, zero, 30, 15);   /* settled 15 s after the release */
    CHECK(st.gam_dev < 0.6 && st.q_rms < 0.3, "%s path held after release: γ dev %.2f q rms %.2f", label, st.gam_dev, st.q_rms);
    /* 3. full aft stick clean: load factor and attitude limits; α protection at low energy */
    bench_init(&b, 250, 0, power, power); airborne(&s, &b);
    st = fly(&b, &s, full_aft, zero, 25, 0);
    CHECK(st.max_nz < 2.65 && st.max_theta < 31.0, "%s full aft: nz %.2f θ %.1f", label, st.max_nz, st.max_theta);
    bench_init(&b, 180, 0, power, power); airborne(&s, &b); b.athr = 0; b.thrust *= 0.3;
    st = fly(&b, &s, full_aft, zero, 60, 0);
    {
        double ap, am; a380x_fctl_alpha_limits(0, 0.3, &ap, &am);
        CHECK(st.max_alpha < am + (power < 0.9 ? 1.5 : 1.0), "%s full aft at low energy: α %.1f (α max %.1f)", label, st.max_alpha, am);
    }
    /* 4. full forward: −15° pitch limit, load factor ≥ −1 g */
    bench_init(&b, 250, 0, power, power); airborne(&s, &b);
    st = fly(&b, &s, full_fwd, zero, 15, 0);
    CHECK(st.min_theta > -16.0 && st.min_nz > -1.15, "%s full forward: θ %.1f nz %.2f", label, st.min_theta, st.min_nz);
    /* 5. roll: rate demand, bank held when released, 67° limit, back to 33° */
    bench_init(&b, 250, 0, power, power); airborne(&s, &b);
    fly(&b, &s, zero, roll_half, 3, 99);
    {
        double phi_rel = b.phi * R2D;
        st = fly(&b, &s, zero, zero, 15, 3);
        CHECK(fabs(st.phi_end - phi_rel) < 4.0 && fabs(phi_rel) > 5.0, "%s bank held: released at %.1f, %.1f after 15 s", label, phi_rel, st.phi_end);
    }
    bench_init(&b, 220, 0, power, power); airborne(&s, &b);   /* (a steep descending bank at 250 kt reaches HSP: wings level) */
    st = fly(&b, &s, zero, roll_full, 12, 0);
    CHECK(st.max_phi < 68.5 && st.max_phi > 55, "%s full roll: max bank %.1f", label, st.max_phi);
    bench_init(&b, 220, 0, power, power); airborne(&s, &b);
    fly(&b, &s, zero, roll_hard, 5, 0);
    CHECK(fabs(b.phi * R2D) > 36, "%s rolled beyond 33: %.1f", label, b.phi * R2D);
    st = fly(&b, &s, zero, zero, 14, 10);
    CHECK(fabs(fabs(st.phi_end) - 33.0) < 3.0, "%s released beyond 33: %.1f", label, st.phi_end);
    /* 6. 30° turn, stick neutral: pitch compensation keeps the altitude */
    bench_init(&b, 250, 0, power, power); airborne(&s, &b);
    fly(&b, &s, zero, zero, 10, 99);
    st = fly(&b, &s, zero, roll_to_30, 40, 10);
    CHECK(st.h_dev < 120 && fabs(st.phi_end) > 25, "%s 30° turn: altitude change %.0f m, bank %.1f", label, st.h_dev, st.phi_end);
}

/* ---------------------------------------------------------------- unit checks */
static void base(A380XFctlInputs *i)
{
    memset(i, 0, sizeof(*i));
    i->dt = 0.05; i->enabled = i->powered = i->adr_valid = i->ir_valid = 1;
    i->ias_kt = i->tas_kt = 250; i->gs_kt = 250; i->mach = 0.45; i->nz = 1; i->pitch_deg = 3;
    i->ra_valid = 1; i->ra_ft = 5000;
}

static void test_modes_and_bypass(void)
{
    A380XFctlState s; A380XFctlInputs i; A380XFctlOutputs o; int k;
    a380x_fctl_init(&s); base(&i);
    i.enabled = 0; i.stick_pitch = 0.4; a380x_fctl_step(&s, &i, &o);
    CHECK(o.law == A380X_FCTL_LAW_OFF && !o.active && !o.steering && o.pitch == 0.4, "off: X-Plane's own controls");
    i.enabled = 1; i.on_ground = 1; i.gs_kt = 0; i.ias_kt = 0;
    a380x_fctl_step(&s, &i, &o);
    CHECK(o.mode == A380X_FCTL_GROUND && o.pitch == 0.4 && o.artstab_pitch == 0 && o.steering, "ground mode is direct");
    /* liftoff: the order is continuous, the law blends in over 5 s */
    i.on_ground = 0; i.ias_kt = i.tas_kt = 160; i.q_dps = 2;
    a380x_fctl_step(&s, &i, &o);
    /* (The stick is 0.4 aft: the law starts to pull at once, from where the elevator is.) */
    CHECK(o.mode == A380X_FCTL_FLIGHT && o.flying && o.pitch > 0.4 && o.pitch < 0.6, "liftoff continuous: %.3f", o.pitch);
    for (k = 0; k < 120; ++k) a380x_fctl_step(&s, &i, &o);
    CHECK(s.blend > 0.999 && o.active, "flight law after 5 s");
    /* AP engaged: no pitch/roll correction, the AP order is tracked */
    i.q_dps = 0; i.ap_pitch_roll = 1; i.ap_pitch = 0.12; i.ap_roll = -0.05; i.stick_pitch = 0.12;
    a380x_fctl_step(&s, &i, &o);
    CHECK(o.artstab_pitch == 0 && o.artstab_roll == 0 && !o.auto_trim && s.last_pitch == 0.12 && !o.flying, "AP bypass");
    i.ap_pitch_roll = 0; i.stick_pitch = 0;
    a380x_fctl_step(&s, &i, &o);
    CHECK(fabs(o.pitch - 0.12) < 0.02 && fabs(o.roll + 0.05) < 0.02, "AP disconnect handover: %.3f %.3f", o.pitch, o.roll);
    /* IR lost: direct law, pass-through, no corrections, no auto-trim */
    i.ir_valid = 0; i.stick_pitch = -0.3; a380x_fctl_step(&s, &i, &o);
    CHECK(o.law == A380X_FCTL_LAW_DIRECT && o.pitch == -0.3 && !o.active && !o.auto_trim, "direct law");
    /* flare: below 100 ft descending, attitude lowered 2° over 8 s with the stick released */
    i.ir_valid = 1; i.stick_pitch = 0; for (k = 0; k < 200; ++k) a380x_fctl_step(&s, &i, &o);
    i.ra_ft = 90; i.vs_fpm = -700; i.pitch_deg = 4;
    a380x_fctl_step(&s, &i, &o);
    CHECK(o.mode == A380X_FCTL_FLARE, "flare mode at 100 ft");
    i.ra_ft = 150; i.vs_fpm = 1500; a380x_fctl_step(&s, &i, &o);
    CHECK(o.mode == A380X_FCTL_FLIGHT, "go-around leaves the flare law");
    i.on_ground = 1; for (k = 0; k < 50; ++k) a380x_fctl_step(&s, &i, &o);
    CHECK(o.mode == A380X_FCTL_GROUND && s.blend == 0, "touchdown: ground mode within 2 s");
}

static void test_flare_contact_retention(void)
{
    A380XFctlState s, at_main;
    A380XFctlInputs i;
    A380XFctlOutputs o;
    double before;
    int k;
    a380x_fctl_init(&s); base(&i);
    s.mode = A380X_FCTL_FLIGHT; s.blend = 1; s.airborne_s = 100;
    i.ra_ft = 28; i.vs_fpm = -200; i.pitch_deg = 4;
    i.gear_contacts_valid = 1; i.stick_pitch = .25;
    a380x_fctl_step(&s,&i,&o);
    before = o.pitch;
    i.ra_ft = 2; i.on_ground = i.main_on_ground = 1;
    a380x_fctl_step(&s,&i,&o);
    CHECK(o.mode == A380X_FCTL_FLARE && !o.auto_trim && s.blend==1 && fabs(o.pitch-before)<.1,
          "main gear retains continuous flare pitch and trim freeze");
    at_main = s;
    i.on_ground = i.main_on_ground = 0;
    for (k=0; k<6; ++k) a380x_fctl_step(&s,&i,&o);
    CHECK(o.mode == A380X_FCTL_FLARE, "brief airborne bounce retains flare");
    i.on_ground = i.main_on_ground = i.nose_on_ground = 1;
    a380x_fctl_step(&s,&i,&o);
    CHECK(o.mode == A380X_FCTL_FLARE, "one-frame nose contact does not terminate flare");
    i.nose_on_ground = 0;
    for (k=0; k<5; ++k) a380x_fctl_step(&s,&i,&o);
    CHECK(o.mode == A380X_FCTL_FLARE, "nose bounce retains flare while mains stay supported");
    i.nose_on_ground = 1;
    for (k=0; k<4; ++k) a380x_fctl_step(&s,&i,&o);
    CHECK(o.mode == A380X_FCTL_GROUND && s.blend > .85 && !o.auto_trim,
          "confirmed nose contact starts the existing ground blend");
    i.nose_on_ground = i.main_on_ground = i.on_ground = 0;
    s = at_main;
    for (k=0; k<20; ++k) a380x_fctl_step(&s,&i,&o);
    CHECK(o.mode == A380X_FCTL_FLIGHT, "sustained loss of support leaves the flare latch");
    s=at_main; i.go_around_power=1;
    a380x_fctl_step(&s,&i,&o);
    CHECK(o.mode == A380X_FCTL_FLIGHT && !o.rotation_active, "go-around power exits flare without takeoff rotation");
    s=at_main; i.go_around_power=0; i.ra_valid=0;
    a380x_fctl_step(&s,&i,&o);
    CHECK(o.mode == A380X_FCTL_FLIGHT, "lost radio altitude does not retain flare");
    s=at_main; i.ra_valid=1; i.adr_valid=0; i.on_ground=i.main_on_ground=1;
    a380x_fctl_step(&s,&i,&o);
    CHECK(o.mode == A380X_FCTL_GROUND && o.law == A380X_FCTL_LAW_DIRECT && !o.auto_trim,
          "direct law bypasses flare retention");
    s=at_main; i.adr_valid=1; i.gear_contacts_valid=0;
    a380x_fctl_step(&s,&i,&o);
    CHECK(o.mode == A380X_FCTL_GROUND, "invalid contacts return to legacy ground selection");
    a380x_fctl_init(&s); i.gear_contacts_valid=1;
    a380x_fctl_step(&s,&i,&o);
    CHECK(o.mode == A380X_FCTL_GROUND, "runway spawn with mains alone cannot arm flare");
}

/* Reduced simulated beta response; the real surface/airframe still needs flight cards. */
static void test_sideslip_command(void)
{
    const struct { double ias, authority; int flaps; } model[] = {
        {280, 10, 0}, {247, 14, 0}, {204, 22, 2}
    };
    int k, sign;
    for (k=0;k<3;k++) for (sign=-1;sign<=1;sign+=2) {
        A380XFctlState s, stock;
        A380XFctlInputs i, bypass;
        A380XFctlOutputs o, stock_o;
        double rate=0, peak=0;
        base(&i);
        a380x_fctl_init(&s); s.mode=A380X_FCTL_FLIGHT; s.airborne_s=25; s.blend=1;
        stock=s;
        i.dt=.02; i.ias_kt=i.tas_kt=model[k].ias; i.flap_index=model[k].flaps;
        i.yaw_channel_valid=1; i.beta_deg=0;
        bypass=i; bypass.yaw_channel_valid=0;
        a380x_fctl_step(&s,&i,&o);
        a380x_fctl_step(&stock,&bypass,&stock_o);
        CHECK(o.beta_active && fabs(o.yaw-stock_o.yaw)<.012 &&
                o.pitch==stock_o.pitch && o.roll==stock_o.roll,
              "bumpless beta acquisition independent of pitch and roll");
        i.pedals=sign*.18;
        for (int n=0;n<390;n++) {
            i.r_dps=.65*rate;
            a380x_fctl_step(&s,&i,&o);
            rate += i.dt*(3*(model[k].authority*o.yaw-i.beta_deg)-1.85*rate);
            i.beta_deg += i.dt*rate;
            peak=fmax(peak,fabs(i.beta_deg));
        }
        CHECK(fabs(i.beta_deg-o.beta_cmd)<.35 && peak<fabs(o.beta_cmd)+1.1 &&
                o.beta_cmd*sign>.8 && fabs(o.yaw)<.35,
              "beta target %.2f tracked, %.2f at %.0f kt, peak %.2f", o.beta_cmd,
              i.beta_deg, i.ias_kt, peak);
        i.pedals=0;
        for (int n=0;n<360;n++) {
            i.r_dps=.65*rate;
            a380x_fctl_step(&s,&i,&o);
            rate += i.dt*(3*(model[k].authority*o.yaw-i.beta_deg)-1.85*rate);
            i.beta_deg += i.dt*rate;
        }
        CHECK(fabs(i.beta_deg)<.35 && fabs(o.beta_cmd)<.02, "released pedal returns toward zero beta: %.2f, order %.3f", i.beta_deg, o.beta_cmd);
    }
    {
        A380XFctlState s;
        A380XFctlInputs i;
        A380XFctlOutputs o;
        base(&i); a380x_fctl_init(&s); s.mode=A380X_FCTL_FLIGHT; s.airborne_s=25; s.blend=1;
        i.yaw_channel_valid=1; i.beta_deg=15; i.pedals=-1;
        for (k=0;k<400;k++) a380x_fctl_step(&s,&i,&o);
        CHECK(o.yaw<-.9 && o.yaw>=-1 && fabs(s.fly.dr_trim)<=26 && fabs(s.fly.dr)<=A380X_LAW_RUDDER_DEG+1e-9, "bounded order and integrator under opposing beta");
        i.ap_yaw=1; a380x_fctl_step(&s,&i,&o);
        CHECK(!o.beta_active && o.artstab_yaw==0, "AP yaw owns its order");
        i.ap_yaw=0; i.ap_pitch_roll=1; a380x_fctl_step(&s,&i,&o);
        CHECK(!o.beta_active && o.artstab_pitch==0 && o.artstab_roll==0, "stock AP path retained");
        i.ap_pitch_roll=0; i.beta_deg=NAN; i.r_dps=0; i.pedals=.2;
        for (k=0;k<800;k++) a380x_fctl_step(&s,&i,&o);
        CHECK(!o.beta_active && fabs(o.yaw-.2)<.001, "bad beta restores legacy pedal path");
        i.beta_deg=0; i.adr_valid=0; a380x_fctl_step(&s,&i,&o);
        CHECK(!o.beta_active && o.yaw==.2 && !o.active, "direct law bypasses sideslip control");
        i.adr_valid=1; i.on_ground=1; s.blend=0; a380x_fctl_step(&s,&i,&o);
        CHECK(!o.beta_active && o.yaw==.2, "ground steering and pedals are direct");
    }
}

/* An engine out turns the aircraft (deg/s^2, + nose right) from 4 s on; nobody touches anything, or there is a turn with the
 * sidestick. finds: the gain that looks for it; seen: the rudder is measured; reads: what the reading makes of the true angle
 * (1 right, 0 stuck in the middle, -1 the wrong sign, NAN no number); works: 0 when the rudder itself is jammed. */
typedef struct { double beta, phi, r, dr; double order[1700]; } EngineOut;
static EngineOut engine_out(double turn, double finds, int seen, double reads, double works, double stick)
{
    const double dt = .02, gain = a380x_law_tuning.yaw_out_w;
    EngineOut e = {0}; Bench b; A380XFctlState s; A380XFctlInputs i; A380XFctlOutputs o; double rudder = 0; int k;
    a380x_law_tuning.yaw_out_w = finds;
    bench_init(&b, 170, 3, 1, 1); b.m = 390000; airborne(&s, &b);
    for (k = 0; k < 1700; k++) {
        bench_inputs(&b, &i, 0, k > 200 && k < 450 ? stick : 0, dt);
        i.yaw_channel_valid = 1; i.beta_deg = -b.beta * R2D; i.surfaces_valid = seen;
        i.elevator_deg = s.last_pitch * A380X_LAW_ELEVATOR_DEG; i.aileron_deg = s.last_roll * A380X_LAW_AILERON_DEG; i.rudder_deg = reads * rudder;
        a380x_fctl_step(&s, &i, &o);
        if (o.auto_trim) b.ths_deg += o.trim_rate_deg_s * dt;
        if (k > 200) b.r += turn / R2D * dt;
        rudder = works * o.yaw * A380X_LAW_RUDDER_DEG;
        bench_step(&b, o.pitch, o.roll, works * o.yaw, dt);
        e.beta = fmax(e.beta, fabs(b.beta) * R2D); e.phi = fmax(e.phi, fabs(b.phi) * R2D);
        e.order[k] = o.yaw * A380X_LAW_RUDDER_DEG;
    }
    e.r = b.r * R2D; e.dr = rudder;
    a380x_law_tuning.yaw_out_w = gain;
    return e;
}
static void test_engine_out(void)
{
    static const double reads[] = { 1, 1, 0, .5, 2, -1, NAN };     /* the first one: no reading at all */
    const double finds = a380x_law_tuning.yaw_out_w; int side, n, k;
    for (side = -1; side <= 1; side += 2) {
        const EngineOut late = engine_out(side * 1.5, 0, 1, 1, 1, 0);      /* what the sideslip trim does alone */
        const EngineOut jam = engine_out(side * 1.5, finds, 1, 1, 0, 0);
        const EngineOut with = engine_out(0, finds, 1, 1, 1, side * .5), without = engine_out(0, 0, 1, 1, 1, side * .5);
        double most = 0;
        for (n = 0; n < (int)(sizeof(reads) / sizeof(reads[0])); n++) {
            const EngineOut e = engine_out(side * 1.5, finds, n > 0, reads[n], 1, 0);
            CHECK(e.beta < (reads[n] == 1 ? .6 : .72) * late.beta && e.phi < 1.2 && fabs(e.r) < .05 && e.dr * side < -10,
                  "engine out, rudder measured %d, reads %.1f times: sideslip %.2f (trim alone %.2f), bank %.2f, turns %.3f deg/s, rudder %.1f", n > 0, reads[n], e.beta, late.beta, e.phi, e.r, e.dr);
        }
        CHECK(jam.phi < 4 && jam.dr == 0, "an engine out and the rudder jammed: bank %.2f", jam.phi);
        for (k = 0; k < 1700; k++) most = fmax(most, fabs(with.order[k] - without.order[k]));
        CHECK(with.phi > 20 && most < .3, "all engines, a turn: bank %.1f, %.2f deg of rudder added", with.phi, most);
    }
}

/* Exercise guard precedence without resetting state at each subsystem boundary. */
/* TOGA in the flare with the autopilot on: the main wheels touch while the thrust comes. */
static void test_touched_go_around(void)
{
    A380XFctlState s, at_wheels;
    A380XFctlInputs i;
    A380XFctlOutputs o;
    double level;
    int k;
    a380x_fctl_init(&s); base(&i);
    s.mode=A380X_FCTL_FLIGHT; s.blend=1; s.airborne_s=100;
    i.ias_kt=i.gs_kt=134; i.tas_kt=136; i.mach=.2; i.pitch_deg=9; i.alpha_deg=9; i.ra_ft=5; i.vs_fpm=-200; i.flap_index=3;
    i.gear_contacts_valid=i.surfaces_valid=i.yaw_channel_valid=1; i.elevator_deg=10;
    i.afs=1; i.afs_nz_rate=.1; i.afs_roll_rate=7.5; i.afs_roll_acc=5; i.takeoff_power=i.go_around_power=1;
    for (k=0; k<50; ++k) a380x_fctl_step(&s,&i,&o);
    i.on_ground=i.main_on_ground=1; i.ra_ft=0; i.vs_fpm=0;
    at_wheels=s;
    for (k=0; k<200; ++k) a380x_fctl_step(&s,&i,&o);
    level=o.pitch;
    CHECK(s.blend==1 && o.q_cmd==0, "the wheels touch in an automatic go-around: the attitude is held");
    s=at_wheels; i.takeoff_power=0;     /* the rotation law is not available */
    for (k=0; k<200; ++k) a380x_fctl_step(&s,&i,&o);
    CHECK(s.blend==1 && o.q_cmd==0, "the attitude does not need the rotation law's channel");
    i.takeoff_power=1;
    i.q_dps=-1;
    for (k=0; k<10; ++k) a380x_fctl_step(&s,&i,&o);
    CHECK(o.pitch>level+.05, "a falling nose is stopped");
    i.q_dps=0; i.on_ground=i.main_on_ground=0; i.ra_ft=2;
    for (k=0; k<50; ++k) a380x_fctl_step(&s,&i,&o);
    i.on_ground=i.main_on_ground=1; i.ra_ft=0; i.roll_deg=-6;
    for (k=0; k<50; ++k) a380x_fctl_step(&s,&i,&o);
    CHECK(s.blend==1 && o.roll>.1, "a hop leaves elevator and ailerons with the law");
    i.roll_deg=0; i.afs_yaw=1; i.afs_pedals=.8;
    for (k=0; k<400; ++k) { i.rudder_deg=o.yaw*30; a380x_fctl_step(&s,&i,&o); }
    i.on_ground=i.main_on_ground=i.afs_yaw=0; i.ra_ft=2;
    for (k=0; k<5; ++k) { i.rudder_deg=o.yaw*30; a380x_fctl_step(&s,&i,&o); }
    CHECK(o.beta_active && o.yaw>.65, "in the air again the rudder starts from where the pedals had it");
    s=at_wheels; i=(A380XFctlInputs){0}; base(&i); i.ias_kt=i.gs_kt=134; i.gear_contacts_valid=i.on_ground=i.main_on_ground=i.takeoff_power=i.go_around_power=1; i.pitch_deg=9;
    for (k=0; k<150; ++k) a380x_fctl_step(&s,&i,&o);
    CHECK(s.blend==0, "by hand the take-off law follows: the pilot pulls");
}

static void test_integrated_mode_priority(void)
{
    A380XFctlState s;
    A380XFctlInputs i;
    A380XFctlOutputs o;
    base(&i);
    a380x_fctl_init(&s);
    s.mode=A380X_FCTL_FLIGHT; s.airborne_s=20; s.blend=1;
    i.ias_kt=145; i.gs_kt=140; i.ra_valid=1; i.ra_ft=80; i.vs_fpm=-350;
    i.flap_index=3; i.gear_contacts_valid=1; i.yaw_channel_valid=1;
    i.pedals=.18; i.stick_pitch=.68;
    a380x_fctl_step(&s,&i,&o);
    CHECK(o.mode==A380X_FCTL_FLARE && o.beta_active && !o.rotation_active, "airborne flare retains beta law, not rotation");
    i.on_ground=i.main_on_ground=i.tail_geometry_valid=1;
    i.tail_clearance_m=.85; i.tail_closing_m_s=.5;
    a380x_fctl_step(&s,&i,&o);
    CHECK(o.mode==A380X_FCTL_FLARE && !o.beta_active && !o.rotation_tail_limited &&
          !o.rotation_active && !o.auto_trim, "main-only flare does not engage takeoff tail or pedal tracking");
    i.takeoff_power=i.go_around_power=1;
    a380x_fctl_step(&s,&i,&o);
    CHECK(!o.rotation_active && !o.rotation_tail_limited && s.blend>0, "go-around on mains does not arm settled takeoff");
    i.on_ground=i.main_on_ground=i.tail_geometry_valid=0;
    a380x_fctl_step(&s,&i,&o);
    CHECK(o.mode==A380X_FCTL_FLIGHT && o.beta_active && !o.rotation_active, "go-around restores airborne pedal law");
    i.adr_valid=0;
    a380x_fctl_step(&s,&i,&o);
    CHECK(o.law==A380X_FCTL_LAW_DIRECT && !o.beta_active && !o.rotation_tail_limited &&
          !o.active && !o.protections && !o.auto_trim, "Direct preempts all three normal-law features");
}

static void test_protections(void)
{
    A380XFctlState s; A380XFctlInputs i; A380XFctlOutputs o; int k;
    a380x_fctl_init(&s); base(&i); s.mode = A380X_FCTL_FLIGHT; s.blend = 1; s.airborne_s = 100;
    i.ias_kt = 360; i.mach = 0.6; a380x_fctl_step(&s, &i, &o);
    CHECK((o.protections & A380X_FCTL_PROT_HIGH_SPEED) && o.nz_cmd > 1.0 && !o.auto_trim, "high speed: nose-up demand, trim frozen");
    i.ias_kt = 330; a380x_fctl_step(&s, &i, &o);
    CHECK(!(o.protections & A380X_FCTL_PROT_HIGH_SPEED), "high speed protection ends below VMO");
    {   /* slowly through VMO and back: one start, one end (it toggled between VMO - 15 and VMO, tester log 2026-12-18) */
        int on, was = 0, starts = 0, ends = 0;
        a380x_fctl_init(&s); base(&i); s.mode = A380X_FCTL_FLIGHT; s.blend = 1; s.airborne_s = 100; i.mach = 0.6; i.ias_kt = 310;
        for (k = 0; k < 1200; ++k) {
            i.ias_kt += (k < 600 ? 2.0 : -2.0) * i.dt;
            a380x_fctl_step(&s, &i, &o);
            on = (o.protections & A380X_FCTL_PROT_HIGH_SPEED) != 0;
            starts += on && !was; ends += !on && was; was = on;
        }
        CHECK(starts == 1 && ends == 1, "high speed protection: %d starts, %d ends through VMO and back", starts, ends);
    }
    i.ias_kt = 160; i.mach = 0.25; i.alpha_deg = i.pitch_deg = 13; for (k = 0; k < 120; ++k) a380x_fctl_step(&s, &i, &o);
    CHECK((o.protections & A380X_FCTL_PROT_ALPHA) && o.alpha_floor && !o.auto_trim, "high AoA protection + A.FLOOR");
    i.alpha_deg = i.pitch_deg = 5; i.stick_pitch = -0.8; a380x_fctl_step(&s, &i, &o);
    CHECK(!(o.protections & A380X_FCTL_PROT_ALPHA), "nose-down stick leaves α protection");
}

/* The autopilot's roll-out keeps the wings level: 30 kt from the left lift the left wing (right wing down). */
static void test_rollout_wings(void)
{
    A380XFctlState s; A380XFctlInputs i; A380XFctlOutputs o; int k;
    a380x_fctl_init(&s); base(&i);
    i.on_ground = i.main_on_ground = i.nose_on_ground = i.gear_contacts_valid = 1; i.ias_kt = i.tas_kt = i.gs_kt = 100;
    i.afs = 1; i.roll_deg = 4; i.stick_roll = 0.2;
    for (k = 0; k < 20; ++k) a380x_fctl_step(&s, &i, &o);
    CHECK(o.roll < -0.35 && o.roll > -1 && fabs(o.roll - o.artstab_roll - 0.2) < 1e-6, "right wing down: order %.2f to the left, whatever the stick does (%.2f)", o.roll, o.artstab_roll);
    i.roll_deg = -4; for (k = 0; k < 400; ++k) a380x_fctl_step(&s, &i, &o);
    CHECK(o.roll > 0.35, "left wing down: %.2f", o.roll);
    i.roll_deg = 0.6; for (k = 0; k < 2; ++k) a380x_fctl_step(&s, &i, &o);
    a380x_fctl_init(&s); for (k = 0; k < 400; ++k) a380x_fctl_step(&s, &i, &o);
    CHECK(o.roll == 0, "a runway that is not flat: %.3f", o.roll);
    i.roll_deg = 8; i.ias_kt = 39; a380x_fctl_step(&s, &i, &o);
    CHECK(o.roll == 0, "taxi speed: %.3f", o.roll);
    i.ias_kt = 100; i.afs = 0; a380x_fctl_step(&s, &i, &o);
    CHECK(o.artstab_roll == 0 && s.level_i == 0, "by hand the stick alone: %.3f", o.artstab_roll);
}

static void test_steering(void)
{
    A380XFctlState s; A380XFctlInputs i; A380XFctlOutputs o; int k;
    a380x_fctl_init(&s); base(&i); i.on_ground = 1; i.ias_kt = i.tas_kt = 5;
    i.tiller_hardware = 1; i.tiller = 1; i.gs_kt = 10;
    for (k = 0; k < 100; ++k) a380x_fctl_step(&s, &i, &o);
    CHECK(fabs(o.nose_deg - 70) < 1e-6, "tiller full at taxi speed: %.1f", o.nose_deg);
    CHECK(fabs(o.body_deg + 15) < 1e-6, "body-wheel steering opposite, 15°: %.1f", o.body_deg);
    i.gs_kt = 45; for (k = 0; k < 100; ++k) a380x_fctl_step(&s, &i, &o);
    CHECK(fabs(o.nose_deg - 35) < 0.5 && fabs(o.body_deg) < 1e-6, "tiller halved at 45 kt, BWS off: %.1f %.1f", o.nose_deg, o.body_deg);
    i.tiller = 0; i.pedals = 1; i.gs_kt = 85; for (k = 0; k < 100; ++k) a380x_fctl_step(&s, &i, &o);
    CHECK(fabs(o.nose_deg - 3) < 0.05, "pedals ±6° fading to 0 at 130 kt: %.2f", o.nose_deg);
    i.gs_kt = 145; for (k = 0; k < 100; ++k) a380x_fctl_step(&s, &i, &o);
    CHECK(o.nose_deg == 0, "no pedal steering at 145 kt: %.2f", o.nose_deg);
    i.thrust_uneven = 1; for (k = 0; k < 100; ++k) a380x_fctl_step(&s, &i, &o);
    CHECK(fabs(o.nose_deg - 8) < 1e-6 && o.body_deg == 0, "an engine out on the take-off roll: 8° at every speed: %.2f", o.nose_deg);
    i.thrust_uneven = 0;
    i.tiller_hardware = 0; i.gs_kt = 5; for (k = 0; k < 100; ++k) a380x_fctl_step(&s, &i, &o);
    CHECK(fabs(o.nose_deg - 70) < 1e-6, "no hardware tiller: pedals steer 70° at taxi speed: %.1f", o.nose_deg);
    i.pedals = -1; a380x_fctl_step(&s, &i, &o);
    CHECK(o.nose_deg > 68.9, "nose-gear slew limited (20°/s): %.1f", o.nose_deg);
    i.on_ground = 0; for (k = 0; k < 200; ++k) a380x_fctl_step(&s, &i, &o);
    CHECK(fabs(o.nose_deg) < 1e-6, "nose wheel centred in flight");
}

/* "Separate Tiller from Rudder Inputs": the pedals steer 6 deg at most, with or without a tiller axis. */
static void test_separate_tiller(void)
{
    A380XFctlState s; A380XFctlInputs i; A380XFctlOutputs o; int k, axis;
    for (axis = 0; axis < 2; ++axis) {
        a380x_fctl_init(&s); base(&i); i.on_ground = 1; i.ias_kt = i.tas_kt = i.gs_kt = 5;
        i.separate_tiller = 1; i.tiller_hardware = axis; i.pedals = 1;
        for (k = 0; k < 100; ++k) a380x_fctl_step(&s, &i, &o);
        CHECK(fabs(o.nose_deg - 6) < 1e-6 && o.body_deg == 0, "pedals alone, axis %d: %.1f", axis, o.nose_deg);
        i.pedals = 0; i.tiller = -0.5;
        for (k = 0; k < 100; ++k) a380x_fctl_step(&s, &i, &o);
        CHECK(fabs(o.nose_deg + 35) < 1e-6 && o.body_deg > 0, "half tiller, axis %d: %.1f", axis, o.nose_deg);
        i.tiller = -1; i.pedals = -1;
        for (k = 0; k < 100; ++k) a380x_fctl_step(&s, &i, &o);
        CHECK(fabs(o.nose_deg + 70) < 1e-6, "full tiller and pedals, axis %d: %.1f", axis, o.nose_deg);
        i.tiller = 0; i.pedals = 1; i.gs_kt = 85;
        for (k = 0; k < 200; ++k) a380x_fctl_step(&s, &i, &o);
        CHECK(fabs(o.nose_deg - 3) < 0.05, "pedals at 85 kt, axis %d: %.2f", axis, o.nose_deg);
    }
}

/* One frame with the tug after the steering law; the wheels never jump. */
static void tug_step(A380XFctlTug *t, int attached, double tug_deg, double wheel[2], const A380XFctlOutputs *law, A380XFctlOutputs *o)
{
    *o = *law;
    a380x_fctl_tug(t, attached, tug_deg, wheel[0], wheel[1], 0.05, o);
    if (!t->active && !attached) return;
    CHECK(o->steering && fabs(o->nose_deg - wheel[0]) <= 1.0 + 1e-9 && fabs(o->body_deg - wheel[1]) <= 0.25 + 1e-9,
          "wheels move at the steering's rate: nose %.2f -> %.2f, body %.2f -> %.2f", wheel[0], o->nose_deg, wheel[1], o->body_deg);
    wheel[0] = o->nose_deg; wheel[1] = o->body_deg;
}
static void test_tug(void)
{
    A380XFctlTug t = {0, 0, 0};
    A380XFctlOutputs law, o;
    double wheel[2] = {40, -6}, deg = 0;
    int k;
    memset(&law, 0, sizeof(law));
    law.steering = 1; law.nose_deg = 40; law.body_deg = -6;   /* pedals held */
    o = law; a380x_fctl_tug(&t, 0, 50, 10, 0, 0.05, &o);
    CHECK(!memcmp(&o, &law, sizeof(o)) && !t.active, "no tug: nothing changes");
    /* attached with the wheels turned: they straighten, whatever the pedals order */
    for (k = 0; k < 60; ++k) tug_step(&t, 1, 0, wheel, &law, &o);
    CHECK(t.active && wheel[0] == 0 && wheel[1] == 0, "wheels straight on the tow bar: %.2f %.2f", wheel[0], wheel[1]);
    /* the tug turns at 12 deg/s: the wheels keep up with it and the body gear stays straight */
    for (k = 0; k < 130; ++k) {
        deg = fmin(70.0, deg + 0.6);
        tug_step(&t, 1, deg, wheel, &law, &o);
        CHECK(fabs(wheel[0] - deg) < 1e-9 && wheel[1] == 0, "wheels follow the tug: %.2f for %.2f", wheel[0], deg);
    }
    /* a paused simulator holds them; bad values do not reach the wheels */
    o = law; a380x_fctl_tug(&t, 1, 0, wheel[0], wheel[1], 0.0, &o);
    CHECK(o.nose_deg == 70 && o.body_deg == 0, "paused: %.1f", o.nose_deg);
    tug_step(&t, 1, NAN, wheel, &law, &o);
    CHECK(o.nose_deg == 69, "no tug angle: towards straight, %.1f", o.nose_deg);
    /* released with the pedals still held: from the tug's angle to the law's order, then the law steers again */
    for (k = 0; k < 40 && t.active; ++k) tug_step(&t, 0, 0, wheel, &law, &o);
    CHECK(!t.active && k > 25 && k < 35 && o.nose_deg == 40 && o.body_deg == -6, "handed back after %d frames: %.2f %.2f", k, o.nose_deg, o.body_deg);
    o = law; a380x_fctl_tug(&t, 0, 0, 40, -6, 0.05, &o);
    CHECK(!memcmp(&o, &law, sizeof(o)), "the law's own orders again");
    /* no steering law (aircraft not powered): the tug steers all the same, and X-Plane gets straight wheels back */
    memset(&law, 0, sizeof(law)); memset(&t, 0, sizeof(t)); wheel[0] = wheel[1] = 0;
    for (k = 0; k < 40; ++k) tug_step(&t, 1, 30, wheel, &law, &o);
    CHECK(wheel[0] == 30, "towed without power: %.1f", wheel[0]);
    for (k = 0; k < 40 && t.active; ++k) tug_step(&t, 0, 0, wheel, &law, &o);
    CHECK(!t.active && fabs(o.nose_deg) < 0.02, "straight at the hand-over: %.2f", o.nose_deg);
    o = law; a380x_fctl_tug(&t, 0, 0, 0, 0, 0.05, &o);
    CHECK(!o.steering, "X-Plane steers again");
}

static void test_takeoff_rotation(void)
{
    A380XFctlState s;
    A380XFctlInputs i;
    A380XFctlOutputs o;
    double prior;
    int n;
    a380x_fctl_init(&s); base(&i);
    i.on_ground = 1; i.takeoff_power = 1; i.ias_kt = i.gs_kt = 20;
    i.stick_pitch = 0.68; i.stick_roll = -0.2; i.q_dps = 0.0;
    a380x_fctl_step(&s, &i, &o);
    CHECK(!o.rotation_active && o.pitch == i.stick_pitch && o.artstab_pitch == 0, "taxi remains direct");
    i.ias_kt = 95; i.gs_kt = 80;
    a380x_fctl_step(&s, &i, &o);
    CHECK(!o.rotation_active && o.pitch == i.stick_pitch, "early takeoff pull remains direct");
    i.ias_kt = 145; i.gs_kt = 135; i.takeoff_power = 0;
    a380x_fctl_step(&s, &i, &o);
    CHECK(!o.rotation_active, "air/ground speed alone cannot arm rotation");
    i.stick_pitch = 0; a380x_fctl_step(&s, &i, &o);
    i.takeoff_power = 1; i.stick_pitch = 0.68; i.dt = 0;
    a380x_fctl_step(&s, &i, &o);
    CHECK(!o.rotation_active, "pause does not engage rotation");
    i.dt = 0.02; a380x_fctl_step(&s, &i, &o);
    CHECK(o.rotation_active && o.pitch == 0 && o.q_cmd == 0, "rotation enters at the previous ground order");
    for (n = 0; n < 50; ++n) {
        /* Supply plausible observed rate so this activation test does not drive the integrator to its stop. */
        i.q_dps = o.q_cmd * 0.9;
        a380x_fctl_step(&s, &i, &o);
    }
    CHECK(o.q_cmd > 1.5 && o.q_cmd < 4.0 && o.pitch != i.stick_pitch,
          "pitch rate demand replaces direct order, %.3f deg/s", o.q_cmd);
    CHECK(o.roll == i.stick_roll && o.artstab_roll == 0 && !o.auto_trim && !o.alpha_floor,
          "rotation does not add roll, trim or protection authority");
    CHECK(fabs(o.pitch - i.stick_pitch - o.artstab_pitch) < 1e-12,
          "rotation order is delivered via artstab");
    prior = o.pitch; i.on_ground = 0;
    a380x_fctl_step(&s, &i, &o);
    CHECK(!o.rotation_active && o.flying && o.mode == A380X_FCTL_FLIGHT &&
          fabs(o.pitch - prior) < 0.12, "the flight law starts from the rotation's pitch order: %.3f after %.3f", o.pitch, prior);
    CHECK(s.blend == 1, "the flight law flies at once after lift-off");

    a380x_fctl_init(&s); i.on_ground = 1;
    a380x_fctl_step(&s, &i, &o);
    CHECK(o.rotation_active, "fresh high-speed roll in takeoff power enters rotation without FMS V_R");
    i.takeoff_power = 0; a380x_fctl_step(&s, &i, &o);
    CHECK(!o.rotation_active && !o.flying && o.pitch == i.stick_pitch && !o.artstab_pitch,
          "rejected takeoff cancels the rotation order");
    i.takeoff_power = 1; a380x_fctl_step(&s, &i, &o);
    i.adr_valid = 0; a380x_fctl_step(&s, &i, &o);
    CHECK(!o.rotation_active && !o.active && o.law == A380X_FCTL_LAW_DIRECT,
          "invalid air data returns to direct law during rotation");
    i.adr_valid = 1; a380x_fctl_step(&s, &i, &o);
    i.ap_pitch_roll = 1; i.ap_pitch = 0.10; a380x_fctl_step(&s, &i, &o);
    CHECK(!o.rotation_active && o.pitch == i.ap_pitch && o.artstab_pitch == 0,
          "rotation yields to the AP without adding a pitch correction");
}

/* A reduced pitch-axis bench only: vary control effectiveness and airspeed independently.
 * This catches a pass-through order or unstable rate feedback, not A380 ground dynamics. */
static void test_rotation_rate_bench(void)
{
    const double effectiveness[] = {6, 9, 14};
    const double ias[] = {130, 155, 180};
    const double stick = 0.68;
    const double demand = a380x_fctl_tuning.rotation.target_deg_s * a380x_fctl_shape(stick);
    for (int j = 0; j < 3; ++j) {
        A380XFctlState s; A380XFctlInputs i; A380XFctlOutputs o;
        double peak = 0;
        a380x_fctl_init(&s); base(&i);
        i.on_ground = 1; i.takeoff_power = 1; i.ias_kt = i.tas_kt = i.gs_kt = ias[j];
        i.dt = 0.02; i.stick_pitch = stick; i.q_dps = 0;
        for (int n = 0; n < 200; ++n) {
            a380x_fctl_step(&s, &i, &o);
            i.q_dps += i.dt * (effectiveness[j] * o.pitch - i.q_dps) / 0.4;
            peak = fmax(peak, i.q_dps);
        }
        CHECK(o.rotation_active && fabs(i.q_dps - demand) < 0.25 && peak < demand + 0.5,
              "rotation bench %.0f kt, power %.0f: %.3f demand %.3f peak %.3f",
              ias[j], effectiveness[j], i.q_dps, demand, peak);
    }
}

static void test_takeoff_tail_margin(void)
{
    A380XFctlInputs i;
    A380XFctlState free_state, guard_state;
    A380XFctlOutputs free_out, guard_out;
    base(&i);
    i.on_ground=1; i.takeoff_power=1; i.ias_kt=145; i.gs_kt=135; i.stick_pitch=.68;
    a380x_fctl_init(&free_state); a380x_fctl_init(&guard_state);
    for (int n=0; n<100; ++n) {
        i.tail_geometry_valid=0;
        a380x_fctl_step(&free_state,&i,&free_out);
        i.tail_geometry_valid=1; i.tail_clearance_m=2.0; i.tail_closing_m_s=.4;
        a380x_fctl_step(&guard_state,&i,&guard_out);
    }
    CHECK(!guard_out.rotation_tail_limited && free_out.q_cmd==guard_out.q_cmd &&
          free_out.pitch==guard_out.pitch, "nominal valid terrain has no effect");
    for (int n=0; n<25; ++n) {
        i.tail_geometry_valid=0;
        a380x_fctl_step(&free_state,&i,&free_out);
        i.tail_geometry_valid=1; i.tail_clearance_m=.77; i.tail_closing_m_s=1.0;
        a380x_fctl_step(&guard_state,&i,&guard_out);
    }
    CHECK(guard_out.rotation_tail_limited && guard_out.q_cmd < free_out.q_cmd*.35 &&
          guard_out.pitch < free_out.pitch, "closing tail margin reduces the actual rotation order");
    {
        double prior=guard_out.q_cmd;
        i.tail_geometry_valid=0;
        a380x_fctl_step(&guard_state,&i,&guard_out);
        CHECK(!guard_out.rotation_tail_limited && guard_out.q_cmd >= prior &&
            guard_out.q_cmd-prior <= i.dt*a380x_fctl_tuning.rotation.response.acceleration_deg_s2+1e-8,
            "loss of terrain releases via normal slew");
    }
    i.tail_geometry_valid=1;
    i.stick_pitch=-.6;
    for (int n=0; n<50; ++n) a380x_fctl_step(&guard_state,&i,&guard_out);
    CHECK(!guard_out.rotation_tail_limited && guard_out.q_cmd<0, "forward stick retains negative rate target");
    i.on_ground=0;
    a380x_fctl_step(&guard_state,&i,&guard_out);
    CHECK(!guard_out.rotation_tail_limited && !guard_out.rotation_active, "no tail augmentation beyond liftoff");
    i.on_ground=1; i.takeoff_power=0; i.stick_pitch=.68;
    for (int n=0; n<150; ++n) a380x_fctl_step(&guard_state,&i,&guard_out);
    CHECK(!guard_out.rotation_tail_limited && guard_out.pitch==i.stick_pitch, "no tail effect on reject");
}

int main(void)
{
    test_rotation_rate_bench();
    test_takeoff_rotation();
    test_takeoff_tail_margin();
    test_modes_and_bypass();
    test_flare_contact_retention();
    test_sideslip_command();
    test_engine_out();
    test_touched_go_around();
    test_integrated_mode_priority();
    test_protections();
    test_rollout_wings();
    test_steering();
    test_separate_tiller();
    test_tug();
    test_closed_loop(1.0, "nominal");
    test_closed_loop(0.5, "half control power");
    test_closed_loop(2.0, "double control power");
    if (failures) { printf("%d of %d checks failed\n", failures, checks); return 1; }
    printf("A380 flight controls: %d checks passed (modes, AP bypass, direct law, protections, engine out, steering, tug, rotation, "
           "closed loop at 0.5/1/2x control power)\n", checks);
    return 0;
}
