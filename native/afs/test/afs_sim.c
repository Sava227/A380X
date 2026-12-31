/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380XAFS offline closed-loop simulator: the AFS core (the same .c files as the plugin) flies a
 * point-mass A380-class model through the flight-control law it commands in X-Plane:
 *   pitch  stick -> deadband 3 %, 0.5 a + 0.5 a^3 -> delta-nz x 1.5 aft / 2.0 fwd; released -> FPA hold
 *          (A380XAvionics C law); load factor follows the order with law_tau (airframe + law lag)
 *   roll   stick -> roll rate x 15 deg/s; released -> bank hold
 *   thrust 4 engines, first-order spool lag, density lapse, Mach lapse, non-linear throttle curve
 *   air    ISA, wind + gusts
 * Scenarios check the requirements of the AFS (SID / STAR / plan tracking, constraints, A/THR speed
 * hold without hunting, ILS approach and autoland, go-around and hold, protections, disconnections).
 * Exit code = number of failed checks. Option -v prints the AFS log. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../afs_core.h"

#define S_WING 845.0
#define T0_N   1240000.0

static int g_fail, g_pass, g_verbose;
static const char *g_scn = "";

#define CHECK(cond, ...) do { \
    if (cond) { ++g_pass; printf("  PASS  "); } else { ++g_fail; printf("  FAIL  "); } \
    printf(__VA_ARGS__); printf("\n"); } while (0)

/* ---------------------------------------------------------------------------------------------- */
/* Aircraft model                                                                                  */
/* ---------------------------------------------------------------------------------------------- */
typedef struct {
    double lat, lon, h, V, gam, psi, phi, p, nz;
    double gam_ref, rel_t, phi_ref;
    double fr[4];             /* spooled thrust fraction */
    double thr_use[4];
    double tla[4];
    double mass, flaps;
    int gear, on_ground;
    double wn, we;            /* wind toward north / east, m/s */
    double gust, gust_sigma;  /* airspeed gust, m/s */
    double law_tau, spool_tau;
    double gnd;               /* ground elevation ft */
    double alpha;
    double td_vs;             /* touchdown sink fpm */
    int touched;
    double stick_p, stick_r, pedal;
    double joy_p, joy_r, joy_y;
    double vdot;              /* m/s2 inertial rate of the air-path speed (gusts excluded) */
    double beta;              /* rad sideslip: heading = air-path direction psi + beta (rudder, airborne) */
    int dead;                 /* bit 0-3: this engine has failed */
    double brakes;            /* speed brakes 0..1 */
} Ac;

static double isa_T(double h_ft) { double h = h_ft * AFS_FT; return h < 11000.0 ? 288.15 - 0.0065 * h : 216.65; }
static double isa_sigma(double h_ft)
{
    double h = h_ft * AFS_FT;
    if (h < 11000.0) return pow(isa_T(h_ft) / 288.15, 4.2559);
    return 0.29708 * exp(-(h - 11000.0) / 6341.6);
}
static double isa_a(double h_ft) { return sqrt(1.4 * 287.05 * isa_T(h_ft)); }

static double detent_thr(double tla)
{
    if (tla <= 0.0) return 0.0;
    if (tla <= 25.0) return 0.88 * tla / 25.0;
    if (tla <= 35.0) return 0.88 + 0.07 * (tla - 25.0) / 10.0;
    return fmin(1.0, 0.95 + 0.05 * (tla - 35.0) / 10.0);
}

static double shaped(double s, double db)
{
    double a = fabs(s);
    if (a < db) return 0.0;
    a = (a - db) / (1.0 - db);
    a = 0.5 * a + 0.5 * a * a * a;
    return s > 0 ? a : -a;
}

static double cl0(const Ac *ac) { return 0.30 + 0.85 * ac->flaps; }

static double frand(void) { return (rand() / (double)RAND_MAX) * 2.0 - 1.0; }

static void ac_step(Ac *ac, double dt)
{
    double sig = isa_sigma(ac->h), rho = 1.225 * sig, q = 0.5 * rho * ac->V * ac->V;
    double W = ac->mass * AFS_G, M = ac->V / isa_a(ac->h), T = 0.0, CL, CD, D;
    double vn, ve, vu, sp, dnz, nz_cmd, pc, v_prev = ac->V;
    int i;
    for (i = 0; i < 4; ++i) {
        double target = ac->dead >> i & 1 ? 0.0 : ac->thr_use[i] <= 0.0 ? 0.04 : 0.04 + 0.96 * pow(fmin(ac->thr_use[i], 1.0), 1.3);
        double tau = target > ac->fr[i] ? ac->spool_tau : ac->spool_tau * 0.8;
        ac->fr[i] += (target - ac->fr[i]) * fmin(dt / tau, 1.0);
        T += ac->fr[i] * T0_N / 4.0 * pow(sig, 0.75) * (1.0 - 0.25 * M);
    }
    /* gusts: first-order random airspeed disturbance (time constant 3 s) */
    ac->gust += (-ac->gust / 3.0) * dt + ac->gust_sigma * sqrt(2.0 * dt / 3.0) * frand() * 1.7;
    if (ac->on_ground) {
        double mu = ac->touched ? 0.25 : 0.015, L = q * S_WING * (cl0(ac) + 0.1);
        CD = 0.017 + 0.03 * ac->flaps + 0.015 * ac->gear + (ac->touched ? 0.05 : 0.0);
        D = q * S_WING * CD;
        ac->V += ((T - D - mu * fmax(W - L, 0.0)) / ac->mass) * dt;
        if (ac->V < 0.0) ac->V = 0.0;
        ac->gam = 0.0; ac->phi = 0.0; ac->p = 0.0; ac->nz = 1.0;
        ac->psi += ac->pedal * 4.0 * AFS_D2R * afs_clamp(ac->V / 40.0, 0.0, 1.0) * dt;
        ac->alpha = 0.0;
        /* rotation by the pilot at VR */
        if (!ac->touched && ac->stick_p > 0.2 && ac->V > 0.0) {
            double CLr = W / fmax(q * S_WING, 1.0);
            if (CLr < cl0(ac) + 5.5 * 9.0 * AFS_D2R) { ac->on_ground = 0; ac->gam = 0.5 * AFS_D2R; ac->nz = 1.0; }
        }
    } else {
        /* pitch law */
        sp = ac->stick_p;
        if (fabs(sp) < 0.03) {
            ac->rel_t += dt;
            if (ac->rel_t < 1.0) ac->gam_ref = ac->gam;
            dnz = ac->V / AFS_G * afs_clamp(0.25 * (ac->gam_ref - ac->gam), -1.5 * AFS_D2R, 1.5 * AFS_D2R);
        } else {
            ac->rel_t = 0.0;
            ac->gam_ref = ac->gam;
            dnz = shaped(sp, 0.03) * (sp > 0 ? 1.5 : 2.0);
        }
        nz_cmd = cos(ac->gam) / fmax(cos(ac->phi), 0.3) + dnz;
        ac->nz += (nz_cmd - ac->nz) * fmin(dt / ac->law_tau, 1.0);
        /* roll law */
        if (fabs(ac->stick_r) < 0.03) {
            pc = afs_clamp(1.5 * (ac->phi_ref - ac->phi), -5.0 * AFS_D2R, 5.0 * AFS_D2R);
        } else {
            ac->phi_ref = ac->phi;
            pc = shaped(ac->stick_r, 0.03) * 15.0 * AFS_D2R;
        }
        if (fabs(ac->phi) > 33.0 * AFS_D2R && fabs(ac->stick_r) < 0.03) ac->phi_ref = afs_clamp(ac->phi_ref, -33.0 * AFS_D2R, 33.0 * AFS_D2R);
        ac->p += (pc - ac->p) * fmin(dt / 0.25, 1.0);
        ac->phi = afs_clamp(ac->phi + ac->p * dt, -67.0 * AFS_D2R, 67.0 * AFS_D2R);
        CL = W * ac->nz / fmax(q * S_WING, 1.0);
        ac->alpha = (CL - cl0(ac)) / 5.5 * AFS_R2D;
        CD = 0.017 + 0.03 * ac->flaps + 0.015 * ac->gear + 0.03 * ac->brakes + 0.045 * CL * CL;
        D = q * S_WING * CD;
        ac->V += ((T - D) / ac->mass - AFS_G * sin(ac->gam)) * dt;
        ac->gam += AFS_G / ac->V * (ac->nz * cos(ac->phi) - cos(ac->gam)) * dt;
        ac->psi += AFS_G * tan(ac->phi) / ac->V * dt;
        /* rudder: sideslip up to 12 deg at full pedal, 1 s lag */
        ac->beta += (ac->pedal * 12.0 * AFS_D2R - ac->beta) * fmin(dt / 1.0, 1.0);
    }
    ac->vdot = dt > 0.0 ? (ac->V - v_prev) / dt : 0.0;
    ac->psi = fmod(ac->psi + 4.0 * AFS_PI, 2.0 * AFS_PI);
    vn = ac->V * cos(ac->gam) * cos(ac->psi) + ac->wn;
    ve = ac->V * cos(ac->gam) * sin(ac->psi) + ac->we;
    vu = ac->V * sin(ac->gam);
    if (ac->on_ground) { vn -= ac->wn; ve -= ac->we; }
    ac->lat += vn * dt / (6371000.0) * AFS_R2D;
    ac->lon += ve * dt / (6371000.0 * cos(ac->lat * AFS_D2R)) * AFS_R2D;
    ac->h += vu * dt / AFS_FT;
    if (!ac->on_ground && ac->h <= ac->gnd) {
        ac->h = ac->gnd;
        ac->on_ground = 1;
        ac->touched = 1;
        ac->psi += ac->beta;      /* the tyres align the motion with the heading */
        ac->beta = 0.0;
        ac->td_vs = vu / AFS_FT * 60.0;
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* ILS (same geometry as afs_plugin.c)                                                             */
/* ---------------------------------------------------------------------------------------------- */
typedef struct { int on; double loc_lat, loc_lon, crs, gs_lat, gs_lon, gs_elev, angle; } Ils;

static void ils_sense(const Ils *ils, AfsSensors *s)
{
    double alat, alon, xtk, atk, dist;
    s->loc_valid = s->gs_valid = 0;
    if (!ils->on) return;
    afs_gc_dest(ils->loc_lat, ils->loc_lon, ils->crs + 180.0, 30.0, &alat, &alon);
    afs_gc_xtk(alat, alon, ils->loc_lat, ils->loc_lon, s->lat, s->lon, &xtk, &atk, NULL);
    dist = 30.0 - atk;
    s->loc_course = ils->crs; s->loc_lat = ils->loc_lat; s->loc_lon = ils->loc_lon;
    s->loc_xtk_m = xtk * AFS_NM;
    s->loc_dev_deg = atan2(xtk, fmax(dist, 0.05)) * AFS_R2D;
    s->loc_valid = dist > -0.5 && dist < 35.0 && fabs(s->loc_dev_deg) < 35.0;
    {
        double glat, glon, x2, a2, d_nm, d_ft, curv, th = ils->angle * AFS_D2R;
        afs_gc_dest(ils->gs_lat, ils->gs_lon, ils->crs + 180.0, 30.0, &glat, &glon);
        afs_gc_xtk(glat, glon, ils->gs_lat, ils->gs_lon, s->lat, s->lon, &x2, &a2, NULL);
        d_nm = 30.0 - a2; d_ft = d_nm * 6076.12; curv = d_ft * d_ft / (2.0 * 20.9e6);
        s->gs_angle = ils->angle; s->gs_dist_nm = d_nm;
        s->gs_dev_ft = s->elev_ft - (ils->gs_elev + d_ft * tan(th) + curv);
        s->gs_dev_deg = atan2(s->elev_ft - ils->gs_elev - curv, fmax(d_ft, 100.0)) * AFS_R2D - ils->angle;
        s->gs_valid = s->loc_valid && d_nm > 0.05 && d_nm < 25.0 && fabs(s->gs_dev_deg) < 2.0;
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* World                                                                                            */
/* ---------------------------------------------------------------------------------------------- */
#define LAT0 45.0
#define LON0 10.0
static void ll(double x_nm, double y_nm, double *lat, double *lon) { afs_from_local(LAT0, LON0, x_nm, y_nm, lat, lon); }

typedef struct {
    Ac ac;
    AfsState afs;
    AfsSensors s;
    AfsPlan p;
    Ils ils;
    double t;
    int pilot_follows_fd;
    /* metrics */
    int thr_reversals; double last_dthr, last_thr;
    double wall;                /* s: the wall clock runs ahead of the simulated time by this much */
    struct { int dead, dark[2], taken, law_out, eng_off, no_loc, no_gs; double bank, pitch, ias; } f;   /* faults and readings; 0: as flown */
} World;

static World W;

/* sentences for the pilot since they were last looked at; `bad`: one that is cut off or shouts */
static struct { int count; char text[16][AFS_NOTE_LEN], bad[AFS_NOTE_LEN]; } N;

static AfsLeg *add_leg(int type, const char *id, double x, double y)
{
    AfsLeg *l = &W.p.leg[W.p.count++];
    memset(l, 0, sizeof(*l));
    l->type = type;
    snprintf(l->ident, sizeof(l->ident), "%s", id);
    if (type != A380X_AFS_LEG_NONE && !(isnan(x))) { l->has_fix = 1; ll(x, y, &l->fix_lat, &l->fix_lon); }
    if (type == A380X_AFS_LEG_NONE) l->flags = A380X_AFS_LEGF_DISCONTINUITY;
    l->leg_dist_nm = NAN;
    l->rho_nm = l->arc_radius_nm = l->length_nm = l->length_min = l->vpa = NAN;
    l->alt1 = l->alt2 = l->speed = NAN;
    l->hold_dist_nm = l->hold_time_min = NAN;
    l->segment = A380X_AFS_SEG_ENROUTE;
    return l;
}

static void finish_plan(void)
{
    int i;
    for (i = 1; i < W.p.count; ++i) {
        AfsLeg *a = &W.p.leg[i - 1], *b = &W.p.leg[i];
        if (a->has_fix && b->has_fix && isnan(b->leg_dist_nm)) b->leg_dist_nm = afs_gc_dist_nm(a->fix_lat, a->fix_lon, b->fix_lat, b->fix_lon);
        if (isnan(b->leg_dist_nm)) b->leg_dist_nm = 3.0;
    }
    W.p.valid = 1;
    W.p.version++;
    W.p.serial++;
}

static void world_init(void)
{
    memset(&W, 0, sizeof(W));
    afs_init(&W.afs);
    afs_plan_clear(&W.p);
    {   /* tuning: AFS_G_<gain>=value overrides a gain */
#define SIM_G_ENV(n, d, lo, hi, desc) { const char *v = getenv("AFS_G_" #n); if (v) W.afs.g.n = atof(v); }
        AFS_GAINS(SIM_G_ENV)
#undef SIM_G_ENV
    }
    W.ac.mass = 450000.0;
    W.ac.law_tau = 0.9;
    W.ac.spool_tau = 2.5;
    W.ac.gnd = 0.0;
    W.pilot_follows_fd = 1;
}

static void place(double x, double y, double h, double ias, double hdg, int ground)
{
    double sig;
    ll(x, y, &W.ac.lat, &W.ac.lon);
    W.ac.h = h;
    sig = isa_sigma(h);
    W.ac.V = ias * AFS_KT / sqrt(sig);
    W.ac.psi = hdg * AFS_D2R;
    W.ac.on_ground = ground;
    W.ac.nz = 1.0;
}

static void sense(double dt)
{
    AfsSensors *s = &W.s;
    Ac *ac = &W.ac;
    double sig = isa_sigma(ac->h), vn, ve, vu, Va = ac->V + ac->gust;
    int i;
    s->dt = dt;
    s->time = W.t;
    s->powered = 1;
    s->tas = Va / AFS_KT;
    s->ias = s->tas * sqrt(sig);
    s->mach = Va / isa_a(ac->h);
    vn = ac->V * cos(ac->gam) * cos(ac->psi) + (ac->on_ground ? 0.0 : ac->wn);
    ve = ac->V * cos(ac->gam) * sin(ac->psi) + (ac->on_ground ? 0.0 : ac->we);
    vu = ac->V * sin(ac->gam);
    s->gs = hypot(vn, ve) / AFS_KT;
    s->trk_true = afs_wrap360(atan2(ve, vn) * AFS_R2D);
    s->fpa = atan2(vu, fmax(hypot(vn, ve), 1.0)) * AFS_R2D;
    s->alt = ac->h;
    s->elev_ft = ac->h;
    s->vs = vu / AFS_FT * 60.0;
    s->ra = ac->h - ac->gnd;
    s->pitch = ac->gam * AFS_R2D + ac->alpha;
    s->roll = ac->phi * AFS_R2D;
    s->hdg_true = afs_wrap360((ac->psi + ac->beta) * AFS_R2D);
    s->magvar = 0.0;
    s->aoa = ac->alpha;
    s->accel_valid = !ac->on_ground;
    s->accel_inertial = ac->vdot / AFS_KT;
    s->nz = ac->nz;
    s->p = ac->p * AFS_R2D;
    s->lat = ac->lat;
    s->lon = ac->lon;
    s->on_ground = ac->on_ground;
    s->mass_kg = ac->mass;
    s->flap_handle = ac->flaps;
    s->gear_down = ac->gear;
    s->n_eng = 4;
    s->tla_valid = 1;
    s->lever_thr_valid = 1;
    for (i = 0; i < 4; ++i) {
        s->eng_running[i] = !(ac->dead >> i & 1);
        s->tla[i] = ac->tla[i];
        s->lever_thr[i] = detent_thr(ac->tla[i]);
        s->thr_use[i] = ac->thr_use[i];
    }
    ils_sense(&W.ils, s);
    s->joy_valid = 1;
    s->joy_pitch = ac->joy_p; s->joy_roll = ac->joy_r; s->joy_yaw = ac->joy_y;
    s->powered = !W.f.dead;
    s->ap_dark[0] = W.f.dark[0]; s->ap_dark[1] = W.f.dark[1];
    s->controls_taken = W.f.taken;
    s->law_present = W.f.law_out;
    if (W.f.bank != 0.0) s->roll = W.f.bank;
    if (W.f.pitch != 0.0) s->pitch = W.f.pitch;
    if (W.f.ias > 0.0) s->ias = W.f.ias;
    for (i = 0; i < 4; ++i) if (W.f.eng_off & 1 << i) s->eng_running[i] = 0;
    if (W.f.no_loc) s->loc_valid = 0;
    if (W.f.no_gs) s->gs_valid = 0;
    W.afs.wall = W.t + W.wall;
}

static void set_levers(double tla) { int i; for (i = 0; i < 4; ++i) W.ac.tla[i] = tla; }

static void ev(AfsEventType e, int amount) { sense(0.05); afs_event(&W.afs, &W.s, &W.p, e, amount); }

static void flush_log(void)
{
    char lines[AFS_LOG_MAX][160];
    int n = afs_take_log(&W.afs, lines, AFS_LOG_MAX), i;
    if (g_verbose) for (i = 0; i < n; ++i) printf("    [%s %7.1f] %s\n", g_scn, W.t, lines[i]);
    while (N.count < 16 && afs_take_note(&W.afs, N.text[N.count])) {
        const char *t = N.text[N.count++];
        n = (int)strlen(t);
        if (n < 20 || n > AFS_NOTE_LEN - 2 || t[n - 1] != '.' || strchr(t, '!') || strstr(t, "nan")) snprintf(N.bad, sizeof(N.bad), "%s", t);
    }
}

static void step(double dt)
{
    AfsOutputs *o;
    int i;
    sense(dt);
    afs_step(&W.afs, &W.s, &W.p);
    o = &W.afs.out;
    if (o->sequence_to >= 0 && o->sequence_to < W.p.count) { W.p.active = o->sequence_to; W.p.serial++; }
    for (i = 0; i < 4; ++i) W.ac.thr_use[i] = o->athr_controls ? o->throttle[i] : detent_thr(W.ac.tla[i]);
    if (o->ap_controls) {
        W.ac.stick_p = o->stick_pitch;
        W.ac.stick_r = o->stick_roll;
    } else if (W.pilot_follows_fd && o->fd_valid && !W.ac.on_ground) {
        W.ac.stick_p = afs_stick_for(afs_clamp(0.02 * o->fd_pitch, -0.3, 0.3) / 1.5, &W.afs.g);
        W.ac.stick_r = afs_stick_for(afs_clamp(0.8 * o->fd_roll, -15.0, 15.0) / 15.0, &W.afs.g);
    } else if (!W.ac.on_ground) {
        W.ac.stick_p = 0.0;
        W.ac.stick_r = 0.0;
    }
    W.ac.pedal = o->yaw_controls ? o->pedals : 0.0;
    /* throttle reversal count (A/THR hunting): direction changes of the command moving > 0.004/s */
    if (o->athr_controls) {
        double d = (W.afs.law.throttle - W.last_thr) / dt;
        if (fabs(d) > 0.004) {
            if (W.last_dthr != 0.0 && (d > 0) != (W.last_dthr > 0)) W.thr_reversals++;
            W.last_dthr = d;
        }
    }
    W.last_thr = W.afs.law.throttle;
    ac_step(&W.ac, dt);
    W.t += dt;
    flush_log();
}

static double xtk_to_fix_line(int leg)
{
    /* cross-track from the straight route segment leg-1 -> leg (nm) */
    double x, a;
    AfsLeg *A = &W.p.leg[leg - 1], *B = &W.p.leg[leg];
    afs_gc_xtk(A->fix_lat, A->fix_lon, B->fix_lat, B->fix_lon, W.ac.lat, W.ac.lon, &x, &a, NULL);
    return x;
}

/* FM emulation: managed speed by altitude (the native FMS gives it in X-Plane) */
static void fm_climb_speeds(void)
{
    double h = W.ac.h;
    W.p.fm_valid = 1;
    W.p.managed_valid = 1;
    if (h < 10000.0) { W.p.managed_kt = 250.0; W.p.managed_is_mach = 0; }
    else {
        double m = 300.0 * AFS_KT / sqrt(isa_sigma(h)) / isa_a(h);
        if (m >= 0.85) { W.p.managed_is_mach = 1; W.p.managed_mach = 0.85; }
        else { W.p.managed_is_mach = 0; W.p.managed_kt = 300.0; }
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* Scenario 1: takeoff and SID                                                                      */
/* ---------------------------------------------------------------------------------------------- */
static void scn_departure(void)
{
    double dt = 0.05, max_xtk_straight = 0.0, max_route_dev = 0.0, alt_at_w2 = NAN, spd_err_max = 0.0;
    int saw_lvr_clb = 0, saw_alt_cst = 0, saw_clb_after = 0, saw_nav = 0, saw_srs = 0, i, w2, worst_leg = -1;
    double t_cst = -1, t_tgt_change = -1, tgt_prev = 0;
    AfsLeg *l;
    g_scn = "SID";
    printf("[1] Takeoff, SID with CA / DF / TF / fly-by turns, ALT CST, CLB, FL200\n");
    world_init();
    place(0, 0, 0, 0, 90, 1);
    W.ac.flaps = 0.4; W.ac.gear = 1;
    /* plan: runway, CA 090 to 1500, DF W1, TF W2 (at or below 5000), TF W3 (at or above 7000), TF W4, W5 */
    add_leg(A380X_AFS_LEG_IF, "RW09", 0, 0)->flags |= A380X_AFS_LEGF_ORIGIN;
    W.p.leg[0].segment = A380X_AFS_SEG_ORIGIN;
    l = add_leg(A380X_AFS_LEG_CA, "1500", NAN, 0); l->has_course = 1; l->course = 90; l->alt_desc = '+'; l->alt1 = 1500; l->segment = A380X_AFS_SEG_SID;
    l = add_leg(A380X_AFS_LEG_DF, "W1", 9, 8); l->segment = A380X_AFS_SEG_SID;
    l = add_leg(A380X_AFS_LEG_TF, "W2", 22, 12); l->alt_desc = '-'; l->alt1 = 5000; l->segment = A380X_AFS_SEG_SID; w2 = 3;
    l = add_leg(A380X_AFS_LEG_TF, "W3", 34, 0); l->alt_desc = '+'; l->alt1 = 7000; l->segment = A380X_AFS_SEG_SID;
    l = add_leg(A380X_AFS_LEG_TF, "W4", 52, 0); l->segment = A380X_AFS_SEG_SID;
    add_leg(A380X_AFS_LEG_TF, "W5", 70, 25);
    add_leg(A380X_AFS_LEG_TF, "W6", 120, 25);
    finish_plan();
    W.p.active = 1;
    W.p.v2 = 150; W.p.vls = 0; W.p.thr_red_valid = 1; W.p.thr_red_alt = 1500; W.p.acc_valid = 1; W.p.acc_alt = 3000;
    W.p.cruise_alt = 35000; W.p.flex_temp = 50;
    fm_climb_speeds();
    for (i = 0; i < 20; ++i) step(dt);
    W.afs.fcu_alt = 20000;
    set_levers(AFS_TLA_FLX);
    for (; W.t < 1500.0 && W.ac.h < 20000.0 + 5; ) {
        int lat = W.afs.lat, k = W.afs.ln.to_leg;
        if (W.ac.on_ground && W.s.ias > 145.0) W.ac.stick_p = 0.35;   /* pilot rotates at VR */
        if (!W.ac.on_ground && W.afs.airborne_t > 6.0 && !W.afs.ap1) ev(AFS_EV_AP1, 0);
        if (W.ac.h > 400.0) W.ac.gear = 0;
        if (W.afs.vert == AFS_VERT_SRS) saw_srs = 1;
        if (W.afs.lvr_clb) { saw_lvr_clb = 1; set_levers(AFS_TLA_CL); }
        if (W.ac.h > 3000.0) W.ac.flaps = fmax(0.0, W.ac.flaps - 0.02 * dt * 10);
        if (lat == AFS_LAT_NAV) saw_nav = 1;
        fm_climb_speeds();
        step(dt);
        if (W.afs.alt_cst && W.afs.vert == AFS_VERT_ALT) { saw_alt_cst = 1; if (t_cst < 0) t_cst = W.t; }
        if (saw_alt_cst && W.afs.vert == AFS_VERT_CLB) saw_clb_after = 1;
        if (k == w2 + 1 && isnan(alt_at_w2)) alt_at_w2 = W.ac.h;
        /* straight-leg tracking: TF legs from W2 on, more than 4 nm from both fixes */
        if (lat == AFS_LAT_NAV && k >= 4 && !W.afs.ln.in_transition) {
            AfsLeg *A = &W.p.leg[k - 1], *B = &W.p.leg[k];
            double da = afs_gc_dist_nm(A->fix_lat, A->fix_lon, W.ac.lat, W.ac.lon), db = afs_gc_dist_nm(B->fix_lat, B->fix_lon, W.ac.lat, W.ac.lon);
            if (da > 4.0 && db > 4.0 && fabs(xtk_to_fix_line(k)) > max_xtk_straight) { max_xtk_straight = fabs(xtk_to_fix_line(k)); worst_leg = k; }
        }
        if (lat == AFS_LAT_NAV && k >= 4) {   /* distance to the route polyline (fly-by cuts corners by design) */
            double d1 = fabs(xtk_to_fix_line(k)), d0 = fabs(xtk_to_fix_line(k - 1));
            max_route_dev = fmax(max_route_dev, fmin(d0, d1));
        }
        if (fabs(W.afs.speed_target - tgt_prev) > 0.5) { t_tgt_change = W.t; tgt_prev = W.afs.speed_target; }
        if ((W.afs.vert == AFS_VERT_CLB || W.afs.vert == AFS_VERT_OP_CLB) && W.ac.h > 3500 && W.t - t_cst > 40.0 &&
            W.t - t_tgt_change > 60.0)
        {
            double e = fabs(W.afs.speed_target - W.s.ias);
            if (e > spd_err_max && getenv("AFS_TRACE")) printf("    trace t=%.0f h=%.0f tgt=%.1f ias=%.1f iasf=%.1f vert=%s fpa=%.2f thr=%.2f flaps=%.2f\n", W.t, W.ac.h, W.afs.speed_target, W.s.ias, W.afs.law.ias_f, afs_vert_name(W.afs.vert), W.s.fpa, W.afs.law.throttle, W.ac.flaps);
            spd_err_max = fmax(spd_err_max, e);
        }
    }
    for (i = 0; i < 1200; ++i) step(dt);   /* level-off at FL200 */
    printf("  t=%.0f s alt=%.0f mode %s/%s/%s leg %d\n", W.t, W.ac.h, afs_lat_name(W.afs.lat), afs_vert_name(W.afs.vert),
           afs_thr_name(W.afs.thr), W.afs.ln.to_leg);
    CHECK(saw_srs, "SRS engaged at takeoff thrust");
    CHECK(saw_lvr_clb, "LVR CLB at thrust reduction altitude, A/THR active after CL");
    CHECK(saw_nav, "NAV engaged after takeoff (armed, 30 ft)");
    CHECK(alt_at_w2 <= 5050.0, "W2 'at or below 5000': crossed at %.0f ft", alt_at_w2);
    CHECK(saw_alt_cst, "ALT CST at the W2 constraint");
    CHECK(saw_clb_after, "CLB resumed after W2 sequenced");
    CHECK(max_xtk_straight < 0.15, "straight legs cross-track max %.3f nm (< 0.15, leg %d)", max_xtk_straight, worst_leg);
    CHECK(max_route_dev < 1.6, "route deviation incl. fly-by corners max %.2f nm", max_route_dev);
    CHECK(spd_err_max < 6.0, "CLB speed on elevator steady error max %.1f kt", spd_err_max);
    CHECK(W.afs.vert == AFS_VERT_ALT && fabs(W.ac.h - 20000.0) < 30.0, "FL200 captured: %s at %.0f ft", afs_vert_name(W.afs.vert), W.ac.h);
    CHECK(W.afs.ln.to_leg >= 6, "sequenced to leg %d (W5/W6)", W.afs.ln.to_leg);
}

/* ---------------------------------------------------------------------------------------------- */
/* Scenario 2: A/THR speed / Mach hold                                                              */
/* ---------------------------------------------------------------------------------------------- */
static void athr_speed_case(const char *name, double alt, double ias0, double gust, double spool, double law_tau,
                            double mass, int mach_case)
{
    double dt = 0.05, err_max = 0.0, err_sum = 0.0, overshoot = 0.0, alt_dev = 0.0, true_sum = 0.0;
    int n = 0, i;
    double tgt1;
    g_scn = name;
    world_init();
    W.ac.gust_sigma = gust;
    W.ac.spool_tau = spool;
    W.ac.law_tau = law_tau;
    W.ac.mass = mass;
    W.ac.flaps = ias0 < 200.0 ? 0.3 : 0.0;   /* slats/flaps out below green dot */
    place(0, 0, alt, ias0, 90, 0);
    add_leg(A380X_AFS_LEG_IF, "A", 0, 0);
    add_leg(A380X_AFS_LEG_TF, "B", 600, 0);
    finish_plan();
    W.p.active = 1;
    W.afs.fcu_alt = alt;
    set_levers(AFS_TLA_CL);
    {   /* trim throttle */
        int k;
        for (k = 0; k < 4; ++k) { W.ac.thr_use[k] = 0.6; W.ac.fr[k] = 0.04 + 0.96 * pow(0.6, 1.3); }
    }
    step(dt);
    W.afs.spd_managed = 0;
    W.afs.sel_spd = ias0;
    if (mach_case) { W.afs.mach_mode = 1; W.afs.sel_mach = floor(W.s.mach * 100.0 + 0.5) / 100.0; }
    ev(AFS_EV_AP1, 0);
    ev(AFS_EV_ATHR, 0);
    W.afs.alt_target = alt;
    ev(AFS_EV_ALT_HOLD, 0);
    for (i = 0; i < 1200; ++i) step(dt);   /* settle 60 s */
    W.thr_reversals = 0;
    tgt1 = mach_case ? W.afs.sel_mach : W.afs.sel_spd;
    for (i = 0; i < 1200; ++i) {
        step(dt);
        err_max = fmax(err_max, fabs(W.s.ias - W.afs.speed_target));
        err_sum += fabs(W.s.ias - W.afs.speed_target); ++n;
        true_sum += fabs(W.ac.V * sqrt(isa_sigma(W.ac.h)) / AFS_KT - W.afs.speed_target);
        alt_dev = fmax(alt_dev, fabs(W.ac.h - alt));
    }
    printf("  %-28s steady: |e| mean %.2f kt (air-path %.2f) max %.2f kt, throttle reversals %d / 60 s, alt dev %.0f ft\n", name,
           err_sum / n, true_sum / n, err_max, W.thr_reversals, alt_dev);
    /* in gusts: the worst of 20 random sequences plus a margin (2.6 / 1.7 kt and 10 reversals on average) */
    CHECK(true_sum / n < (gust > 0 ? 2.8 : 0.5), "%s mean air-path speed error %.2f kt", name, true_sum / n);
    CHECK(err_sum / n < (gust > 0 ? 3.8 : 1.0), "%s mean speed error %.2f kt", name, err_sum / n);
    CHECK(W.thr_reversals <= (gust > 0 ? 18 : 3), "%s throttle reversals %d in 60 s (no hunting)", name, W.thr_reversals);
    /* step +15 kt (or +0.02 M) */
    W.thr_reversals = 0;
    if (mach_case) W.afs.sel_mach = tgt1 + 0.02; else W.afs.sel_spd = tgt1 + 15.0;
    {
        double t0 = W.t, t_settle = -1.0, e_avg = W.s.ias - W.afs.speed_target, t_sat = 0.0, t_unsettled = 0.0;
        for (i = 0; i < 3000; ++i) {
            double e;
            step(dt);
            /* in turbulence the response is judged on the 10 s average of the speed error (a gust is not an
             * overshoot); in calm air on the raw speed */
            e = W.s.ias - W.afs.speed_target;
            if (gust > 0.0) { e_avg += (e - e_avg) * dt / 10.0; e = e_avg; }
            if (getenv("AFS_TRACE_ATHR") && !strcmp(getenv("AFS_TRACE_ATHR"), name) && i % 40 == 0)
                printf("    t=%5.0f ef=%6.2f e=%6.2f thr=%.3f gust=%5.2f acc=%5.2f\n", W.t - t0, e, W.s.ias - W.afs.speed_target,
                       W.afs.law.throttle, W.ac.gust / AFS_KT, W.afs.law.athr_accel);
            if (W.t - t0 > 5.0) overshoot = fmax(overshoot, e);
            if (fabs(e) > 2.0) t_settle = -1.0; else if (t_settle < 0) t_settle = W.t - t0;
            if (t_settle < 0) {   /* thrust-limited: throttle held at the lever (CL) limit while short of the target */
                t_unsettled += dt;
                if (W.afs.law.throttle >= detent_thr(AFS_TLA_CL) - 0.005) t_sat += dt;
            }
            alt_dev = fmax(alt_dev, fabs(W.ac.h - alt));
        }
        printf("  %-28s step: overshoot %.1f kt, settled (|e|<2) after %.0f s, reversals %d, alt dev %.0f ft\n", name,
               overshoot, t_settle, W.thr_reversals, alt_dev);
        CHECK(overshoot < 4.0, "%s step overshoot %.1f kt", name, overshoot);
        if (t_settle >= 90.0 && t_sat > 0.6 * t_unsettled)
            CHECK(t_settle < 150.0, "%s settled in %.0f s, thrust-limited (throttle at the CL limit %.0f%% of the time)", name,
                  t_settle, 100.0 * t_sat / fmax(t_unsettled, 1.0));
        else
            CHECK(t_settle >= 0.0 && t_settle < (gust > 0 ? 150.0 : 90.0), "%s settled in %.0f s", name, t_settle);
        CHECK(alt_dev < 60.0, "%s altitude held within %.0f ft", name, alt_dev);
    }
}

/* ---------------------------------------------------------------------------------------------- */
/* Scenario 1b: main gear back on the runway 2 s after lift-off (tester log, December 2026)         */
/* ---------------------------------------------------------------------------------------------- */
static void scn_rotation_bounce(void)
{
    double dt = 0.05, t_bounce = -1.0;
    int i, bounced = 0, srs_after = 0, cleared = 0;
    g_scn = "bounce";
    printf("[1b] Take-off with a main-gear bounce 2 s after lift-off: SRS / take-off modes stay\n");
    world_init();
    place(0, 0, 0, 0, 90, 1);
    W.ac.flaps = 0.4; W.ac.gear = 1;
    add_leg(A380X_AFS_LEG_IF, "RW09", 0, 0)->flags |= A380X_AFS_LEGF_ORIGIN;
    W.p.leg[0].segment = A380X_AFS_SEG_ORIGIN;
    add_leg(A380X_AFS_LEG_TF, "W1", 0, 20);
    finish_plan();
    W.p.active = 1;
    W.p.v2 = 150; W.p.thr_red_valid = 1; W.p.thr_red_alt = 1500; W.p.acc_valid = 1; W.p.acc_alt = 3000;
    W.p.cruise_alt = 35000; W.p.flex_temp = 50;
    fm_climb_speeds();
    for (i = 0; i < 20; ++i) step(dt);
    W.afs.fcu_alt = 10000;
    set_levers(AFS_TLA_FLX);
    for (; W.t < 300.0 && W.ac.h < 1000.0; ) {
        if (W.ac.on_ground && W.s.ias > 145.0) W.ac.stick_p = 0.35;
        if (!bounced && !W.ac.on_ground && W.afs.airborne_t > 2.0) {
            W.ac.h = W.ac.gnd; W.ac.on_ground = 1; bounced = 1; t_bounce = W.t;   /* back on the mains */
        }
        if (bounced && W.ac.on_ground && W.t - t_bounce > 1.0) { W.ac.on_ground = 0; W.ac.gam = 0.5 * AFS_D2R; }
        if (bounced && W.afs.vert == AFS_VERT_NONE) cleared = 1;
        fm_climb_speeds();
        step(dt);
        if (bounced && !W.ac.on_ground && W.afs.vert == AFS_VERT_SRS) srs_after = 1;
    }
    CHECK(bounced, "bounce simulated");
    CHECK(!cleared && srs_after, "SRS kept through the bounce (cleared %d, SRS after %d)", cleared, srs_after);
    CHECK(W.afs.takeoff && !W.afs.landed, "still in the take-off phase after the bounce (landed %d)", W.afs.landed);
}

static void scn_athr(void)
{
    printf("[2] A/THR speed / Mach hold (SPEED / MACH, ALT), steps, gusts, model variations\n");
    athr_speed_case("FL100 250 kt", 10000, 250, 0.0, 2.5, 0.9, 450000, 0);
    athr_speed_case("FL100 250 kt gusts", 10000, 250, 1.5, 2.5, 0.9, 450000, 0);
    athr_speed_case("FL350 M.84", 35000, 270, 0.0, 2.5, 0.9, 450000, 1);
    athr_speed_case("FL350 M.84 gusts heavy", 35000, 270, 1.0, 2.5, 0.9, 560000, 1);
    athr_speed_case("FL100 slow spool 4 s", 10000, 250, 0.5, 4.0, 1.4, 350000, 0);
    athr_speed_case("FL050 approach 180 kt", 5000, 180, 0.5, 3.0, 1.2, 380000, 0);
}

/* ---------------------------------------------------------------------------------------------- */
/* Scenario 3: STAR, managed descent, RF, ILS, autoland, roll-out                                   */
/* ---------------------------------------------------------------------------------------------- */
static void build_arrival(void)
{
    AfsLeg *l;
    /* runway 27 threshold at (0,0), landing west; LOC antenna 2.5 nm west, GS 0.17 nm past threshold */
    W.ils.on = 1;
    ll(-2.5, 0, &W.ils.loc_lat, &W.ils.loc_lon);
    W.ils.crs = 270.0;
    ll(-0.17, 0.08, &W.ils.gs_lat, &W.ils.gs_lon);
    W.ils.gs_elev = 0.0;
    W.ils.angle = 3.0;
    add_leg(A380X_AFS_LEG_IF, "E1", 160, 40);
    l = add_leg(A380X_AFS_LEG_TF, "S1", 110, 40); l->alt_desc = '+'; l->alt1 = 15000; l->segment = A380X_AFS_SEG_STAR;
    l = add_leg(A380X_AFS_LEG_TF, "S2", 70, 30); l->alt_desc = '@'; l->alt1 = 10000; l->spd_desc = 1; l->speed = 250; l->segment = A380X_AFS_SEG_STAR;
    l = add_leg(A380X_AFS_LEG_TF, "S3", 40, 20); l->alt_desc = '+'; l->alt1 = 6000; l->segment = A380X_AFS_SEG_STAR;
    /* RF: 90 deg right turn of radius 5 nm from S4 (heading west) to S5 (heading north), centre north of S4 */
    l = add_leg(A380X_AFS_LEG_TF, "S4", 30, 20); l->segment = A380X_AFS_SEG_STAR;
    l = add_leg(A380X_AFS_LEG_RF, "S5", 25, 25); l->has_arc = 1; ll(30, 25, &l->arc_lat, &l->arc_lon); l->turn = 2;
    l->arc_radius_nm = 5.0; l->segment = A380X_AFS_SEG_STAR; l->leg_dist_nm = 5.0 * AFS_PI / 2.0;
    l = add_leg(A380X_AFS_LEG_TF, "D1", 25, 8); l->alt_desc = '+'; l->alt1 = 3000; l->segment = A380X_AFS_SEG_APPROACH;
    l = add_leg(A380X_AFS_LEG_TF, "CI27", 16, 4); l->alt_desc = '@'; l->alt1 = 3000; l->segment = A380X_AFS_SEG_APPROACH;
    l = add_leg(A380X_AFS_LEG_CF, "FF27", 9.5, 0); l->has_course = 1; l->course = 270; l->alt_desc = '@'; l->alt1 = 3000; l->segment = A380X_AFS_SEG_APPROACH;
    l = add_leg(A380X_AFS_LEG_CF, "RW27", 0, 0); l->has_course = 1; l->course = 270; l->alt_desc = '@'; l->alt1 = 50; l->segment = A380X_AFS_SEG_APPROACH;
    l->flags |= A380X_AFS_LEGF_DESTINATION;
    W.p.destination = W.p.count - 1;
    /* missed approach: CA 270 to 1500, DF MA1, TF MA2, HM at MA2 (right turns, inbound 090, 1 min) */
    l = add_leg(A380X_AFS_LEG_CA, "1500", NAN, 0); l->has_course = 1; l->course = 270; l->alt_desc = '+'; l->alt1 = 1500;
    l->segment = A380X_AFS_SEG_MISSED; l->flags |= A380X_AFS_LEGF_MISSED_START;
    W.p.first_missed = W.p.count - 1;
    l = add_leg(A380X_AFS_LEG_DF, "MA1", -10, -8); l->segment = A380X_AFS_SEG_MISSED; l->alt_desc = '+'; l->alt1 = 3000;
    l = add_leg(A380X_AFS_LEG_TF, "MA2", 5, -12); l->segment = A380X_AFS_SEG_MISSED;
    l = add_leg(A380X_AFS_LEG_HM, "MA2", 5, -12); l->segment = A380X_AFS_SEG_MISSED; l->hold_valid = 1; l->hold_inbound = 90;
    l->hold_turn = 2; l->hold_time_min = 1.0;
    finish_plan();
    W.p.dest_elev = 0.0;
    W.p.cruise_alt = 25000;
}

static void fm_descent_speeds(void)
{
    double dist = afs_gc_dist_nm(W.ac.lat, W.ac.lon, W.p.leg[W.p.destination].fix_lat, W.p.leg[W.p.destination].fix_lon);
    W.p.fm_valid = 1;
    W.p.managed_valid = 1;
    W.p.managed_is_mach = 0;
    W.p.vapp = 140.0;
    if (dist < 9.0) { W.p.managed_kt = 140.0; W.p.vls = 128.0; }
    else if (dist < 20.0) { W.p.managed_kt = 170.0; W.p.vls = 150.0; }
    else if (W.ac.h < 10500.0 || W.afs.ln.to_leg >= 2) { W.p.managed_kt = 250.0; W.p.vls = 0; }
    else { W.p.managed_kt = 300.0; W.p.vls = 0; }
}

static void scn_arrival(int go_around)
{
    double dt = 0.05, gs_dev_max = 0.0, loc_dev_max = 0.0, cst_err[16], rollout_dev = 0.0, max_rf_xtk = 0.0, spd_app = 0.0;
    double hold_xtk = 0.0, td_dist = NAN;
    int k_prev = -1, saw_land = 0, saw_flare = 0, saw_ga = 0, saw_hold = 0, saw_dual = 0, cap3 = 0, i, saw_loc = 0, saw_gs = 0;
    int seq_ma2 = 0;
    for (i = 0; i < 16; ++i) cst_err[i] = NAN;
    g_scn = go_around ? "GA" : "ARR";
    printf(go_around ? "[4] ILS approach, go-around at 200 ft, missed approach, hold\n"
                     : "[3] STAR, managed DES with constraints, RF, ILS approach, autoland, roll-out\n");
    world_init();
    build_arrival();
    W.p.active = 1;
    place(170, 40, 25000, 300, 270, 0);
    W.ac.mass = 380000.0;
    W.ac.wn = -6.67; W.ac.we = 3.86; /* wind from 330 deg at 15 kt: 13 kt crosswind from the right on runway 27 */
    W.ac.gust_sigma = 0.3;
    set_levers(AFS_TLA_CL);
    { int k; for (k = 0; k < 4; ++k) { W.ac.thr_use[k] = 0.5; W.ac.fr[k] = 0.5; } }
    fm_descent_speeds();
    step(dt);
    W.afs.fcu_alt = 25000;
    ev(AFS_EV_AP1, 0);
    ev(AFS_EV_ATHR, 0);
    ev(AFS_EV_HDG_PUSH, 0);
    ev(AFS_EV_ALT_HOLD, 0);
    for (i = 0; i < 200; ++i) { fm_descent_speeds(); step(dt); }
    CHECK(W.afs.lat == AFS_LAT_NAV, "NAV engaged in cruise (%s)", afs_lat_name(W.afs.lat));
    W.afs.fcu_alt = 3000;
    ev(AFS_EV_ALT_PUSH, 0);
    CHECK(W.afs.vert == AFS_VERT_DES, "DES engaged by ALT push (%s)", afs_vert_name(W.afs.vert));
    while (W.t < 3000.0 && !W.ac.touched) {
        int k = W.afs.ln.to_leg;
        double dist = afs_gc_dist_nm(W.ac.lat, W.ac.lon, 0.0 + LAT0, LON0);
        fm_descent_speeds();
        if (dist < 25.0 && W.ac.flaps < 0.3) W.ac.flaps = 0.3;
        if (dist < 14.0 && !W.afs.appr_pb) { ev(AFS_EV_APPR, 0); ev(AFS_EV_AP2, 0); }
        if (dist < 12.0) { W.ac.flaps = 0.7; W.ac.gear = 1; }
        if (dist < 7.0) W.ac.flaps = 1.0;
        if (k != k_prev && k_prev >= 0 && k_prev < 16 && W.p.leg[k_prev].alt_desc) {
            AfsLeg *L = &W.p.leg[k_prev];
            double e = L->alt_desc == '+' ? fmin(0.0, W.ac.h - L->alt1) : L->alt_desc == '-' ? fmax(0.0, W.ac.h - L->alt1) : W.ac.h - L->alt1;
            cst_err[k_prev] = e;
            printf("    sequenced %-5s at %6.0f ft (constraint %c%.0f)  %s/%s/%s\n", L->ident, W.ac.h, L->alt_desc, L->alt1,
                   afs_lat_name(W.afs.lat), afs_vert_name(W.afs.vert), afs_thr_name(W.afs.thr));
        }
        k_prev = k;
        if (W.afs.lat == AFS_LAT_NAV && k == 5) max_rf_xtk = fmax(max_rf_xtk, fabs(W.afs.ln.xtk_nm));
        if (W.afs.lat == AFS_LAT_LOC) saw_loc = 1;
        if (W.afs.vert == AFS_VERT_GS) saw_gs = 1;
        if (W.afs.lat == AFS_LAT_LOC && W.s.ra < 1500 && W.s.ra > 100) loc_dev_max = fmax(loc_dev_max, fabs(W.s.loc_dev_deg));
        if (W.afs.vert == AFS_VERT_GS && W.s.ra < 1500 && W.s.ra > 200) gs_dev_max = fmax(gs_dev_max, fabs(W.s.gs_dev_ft));
        if (W.afs.vert == AFS_VERT_GS && W.s.ra < 1000 && W.s.ra > 100) spd_app = fmax(spd_app, fabs(W.s.ias - W.afs.speed_target));
        if (W.afs.ap1 && W.afs.ap2) saw_dual = 1;
        if (W.afs.land_cap == AFS_CAP_LAND3_DUAL) cap3 = 1;
        if (W.afs.land) saw_land = 1;
        if (W.afs.flare) saw_flare = 1;
        if (W.afs.retard) set_levers(0.0);     /* pilot follows the RETARD call-out (manual p.22) */
        if (getenv("AFS_TRACE_LAND") && W.s.ra < 120.0 && ((int)(W.t * 20.0)) % 10 == 0) {
            double x, y;
            afs_to_local(LAT0, LON0, W.ac.lat, W.ac.lon, &x, &y);
            printf("    ra=%5.1f y=%6.1f m hdg=%6.2f trk=%6.2f beta=%5.2f ped=%5.2f ai=%5.2f bank=%5.2f lat=%s align=%d\n", W.s.ra, y * AFS_NM,
                   W.s.hdg_true, W.s.trk_true, W.ac.beta * AFS_R2D, W.afs.out.pedals, W.afs.law.align_i, W.s.roll, afs_lat_name(W.afs.lat), W.afs.align);
        }
        if (go_around && W.s.ra < 200.0 && W.afs.land && !saw_ga) {
            set_levers(AFS_TLA_TOGA);
            saw_ga = 1;
            step(dt);
            CHECK(W.afs.vert == AFS_VERT_SRS_GA && (W.afs.lat == AFS_LAT_GA_TRK || W.afs.lat == AFS_LAT_NAV),
                  "go-around: %s / %s (GA TRK, NAV engages above 100 ft when armed)", afs_vert_name(W.afs.vert), afs_lat_name(W.afs.lat));
            CHECK(W.afs.ap1 && W.afs.ap2, "both APs stay engaged in go-around");
            break;
        }
        step(dt);
    }
    if (go_around) {
        double t_end = W.t + 900.0;
        int saw_lvr = 0, saw_nav = 0;
        W.afs.fcu_alt = 3000;
        while (W.t < t_end) {
            fm_descent_speeds();
            W.p.managed_kt = W.ac.h > 2500 ? 210 : 160;
            if (W.ac.h > 200) W.ac.gear = 0;
            if (W.afs.lvr_clb) { saw_lvr = 1; set_levers(AFS_TLA_CL); }
            if (W.ac.h > 1500) W.ac.flaps = 0.5;
            if (W.afs.lat == AFS_LAT_NAV) saw_nav = 1;
            if (W.afs.ln.in_hold) {
                saw_hold = 1;
                if (W.afs.lnav.hold_phase == AFS_HP_OUTBOUND || W.afs.lnav.hold_phase == AFS_HP_INBOUND ||
                    W.afs.lnav.hold_phase == AFS_HP_OUTBOUND_TURN || W.afs.lnav.hold_phase == AFS_HP_INBOUND_TURN)
                    if (W.t > t_end - 400.0) hold_xtk = fmax(hold_xtk, fabs(W.afs.ln.xtk_nm));
            }
            if (W.afs.ln.to_leg == W.p.count - 1) seq_ma2 = 1;
            step(dt);
        }
        printf("  t=%.0f s alt=%.0f mode %s/%s/%s leg %d hold phase %d\n", W.t, W.ac.h, afs_lat_name(W.afs.lat),
               afs_vert_name(W.afs.vert), afs_thr_name(W.afs.thr), W.afs.ln.to_leg, W.afs.lnav.hold_phase);
        CHECK(saw_lvr, "LVR CLB in the go-around, A/THR active after CL");
        CHECK(saw_nav, "NAV engaged on the missed approach");
        CHECK(seq_ma2 && saw_hold, "hold at MA2 entered (HM)");
        CHECK(hold_xtk < 0.5, "racetrack (arcs and legs) cross-track max %.2f nm in the established hold", hold_xtk);
        CHECK(fabs(W.ac.h - 3000.0) < 60.0 && W.afs.vert == AFS_VERT_ALT, "missed approach altitude 3000 held (%.0f, %s)", W.ac.h, afs_vert_name(W.afs.vert));
        return;
    }
    {
        double x, y;
        afs_to_local(LAT0, LON0, W.ac.lat, W.ac.lon, &x, &y);
        td_dist = -x * 6076.12;
    }
    for (i = 0; i < 1200 && W.ac.V > 5.0; ++i) {
        double x, y;
        if (W.afs.retard || W.ac.on_ground) set_levers(0.0);
        step(dt);
        afs_to_local(LAT0, LON0, W.ac.lat, W.ac.lon, &x, &y);
        if (getenv("AFS_TRACE_LAND") && i % 20 == 0)
            printf("    gnd V=%5.1f y=%6.1f m hdg=%6.2f ped=%5.2f ai=%5.2f xtk=%6.1f lat=%s\n", W.ac.V / AFS_KT, y * AFS_NM, W.s.hdg_true,
                   W.afs.out.pedals, W.afs.law.align_i, W.s.loc_xtk_m, afs_lat_name(W.afs.lat));
        rollout_dev = fmax(rollout_dev, fabs(y * AFS_NM));
    }
    for (i = 0; i < 16; ++i) if (!isnan(cst_err[i])) CHECK(fabs(cst_err[i]) < 250.0, "constraint at %-5s met (error %.0f ft)", W.p.leg[i].ident, cst_err[i]);
    CHECK(max_rf_xtk < 0.3, "RF leg cross-track max %.2f nm", max_rf_xtk);
    CHECK(saw_loc && saw_gs, "LOC and G/S captured");
    CHECK(saw_dual && cap3, "AP1+AP2 in approach, LAND3 DUAL");
    CHECK(loc_dev_max < 0.25, "LOC tracking 1500-100 ft: max %.3f deg", loc_dev_max);
    CHECK(gs_dev_max < 35.0, "G/S tracking 1500-200 ft: max %.1f ft", gs_dev_max);
    CHECK(spd_app < 6.0, "A/THR SPEED on the glide slope: max error %.1f kt", spd_app);
    CHECK(saw_land && saw_flare, "LAND and FLARE");
    CHECK(W.ac.touched && W.ac.td_vs > -360.0 && W.ac.td_vs < -30.0, "touchdown sink rate %.0f fpm", W.ac.td_vs);
    CHECK(td_dist > 600.0 && td_dist < 3000.0, "touchdown %.0f ft past the threshold", td_dist);
    CHECK(W.afs.lat == AFS_LAT_ROLLOUT, "ROLL OUT (%s)", afs_lat_name(W.afs.lat));
    CHECK(rollout_dev < 8.0, "roll-out centreline deviation max %.1f m", rollout_dev);
    CHECK(!W.afs.athr, "A/THR disengaged when the levers reach idle after RETARD");
}

/* ---------------------------------------------------------------------------------------------- */
/* Scenario 5: protections and disconnections                                                       */
/* ---------------------------------------------------------------------------------------------- */
static void scn_protections(void)
{
    double dt = 0.05;
    int i, afloor = 0, togalk = 0;
    g_scn = "PROT";
    printf("[5] Alpha floor, TOGA LK, AP disconnection (sidestick, instinctive), A/THR at idle, discontinuity\n");
    world_init();
    place(0, 0, 10000, 250, 90, 0);
    add_leg(A380X_AFS_LEG_IF, "A", 0, 0);
    add_leg(A380X_AFS_LEG_TF, "B", 20, 0);
    add_leg(A380X_AFS_LEG_NONE, "DISC", NAN, 0);
    add_leg(A380X_AFS_LEG_TF, "C", 80, 0);
    finish_plan();
    W.p.active = 1;
    set_levers(AFS_TLA_CL);
    { int k; for (k = 0; k < 4; ++k) { W.ac.thr_use[k] = 0.5; W.ac.fr[k] = 0.5; } }
    step(dt);
    W.afs.fcu_alt = 10000;
    ev(AFS_EV_AP1, 0);
    ev(AFS_EV_HDG_PUSH, 0);
    ev(AFS_EV_ALT_HOLD, 0);
    for (i = 0; i < 100; ++i) step(dt);
    /* A/THR off, levers idle, speed decays in ALT until alpha floor */
    set_levers(0.0);
    for (i = 0; i < 6000 && !afloor; ++i) { step(dt); if (W.afs.afloor) afloor = 1; }
    CHECK(afloor, "alpha floor at AoA %.1f deg, IAS %.0f kt (A/THR engaged, TOGA)", W.s.aoa, W.s.ias);
    for (i = 0; i < 1200; ++i) { step(dt); if (W.afs.toga_lk) togalk = 1; }
    CHECK(togalk, "TOGA LK after the alpha-floor condition (thrust %.2f)", W.afs.law.throttle);
    ev(AFS_EV_ATHR_INSTINCTIVE, 0);
    step(dt);
    CHECK(!W.afs.athr && !W.afs.toga_lk, "instinctive pb: A/THR off, TOGA LK cleared");
    set_levers(AFS_TLA_CL);
    ev(AFS_EV_ATHR, 0);
    for (i = 0; i < 400; ++i) step(dt);
    CHECK(W.afs.athr && W.afs.athr_active, "A/THR re-engaged with the FCU pb (active, levers CL)");
    /* discontinuity -> HDG */
    for (i = 0; i < 6000 && W.afs.lat == AFS_LAT_NAV; ++i) step(dt);
    CHECK(W.afs.lat == AFS_LAT_HDG && W.afs.mode_reversion, "discontinuity: NAV -> HDG with reversion (%s)", afs_lat_name(W.afs.lat));
    /* sidestick takeover */
    W.ac.joy_p = 0.3;
    step(dt);
    CHECK(!W.afs.ap1 && W.afs.ap_disc_warn, "sidestick movement disconnects the AP with warning");
    W.ac.joy_p = 0.0;
    ev(AFS_EV_AP_INSTINCTIVE, 0);
    step(dt);
    CHECK(!W.afs.ap_disc_warn, "instinctive pb cancels the AP-off warning");
    for (i = 0; i < 40; ++i) step(dt);
    ev(AFS_EV_AP1, 0);
    step(dt);
    CHECK(W.afs.ap1, "AP1 re-engaged");
    ev(AFS_EV_AP2, 0);
    step(dt);
    CHECK(!W.afs.ap1 && W.afs.ap2, "AP2 pressed: AP1 drops outside approach (last selected = engaged)");
    set_levers(0.0);
    for (i = 0; i < 5; ++i) step(dt);
    CHECK(!W.afs.athr, "all levers at idle: A/THR disengaged (manual p.15)");
    /* overspeed */
    W.ac.V = (W.afs.vmo_ias + 10.0) * AFS_KT / sqrt(isa_sigma(W.ac.h));
    step(dt);
    CHECK(!W.afs.ap2 && W.afs.ap_disc_warn, "overspeed VMO + 6 disconnects the AP");
}


/* ---------------------------------------------------------------------------------------------- */
/* Scenario 6: selected guidance (FCU): HDG turns, OP CLB, V/S, OP DES, ALT capture, SPD, TRK/FPA     */
/* ---------------------------------------------------------------------------------------------- */
static int run_until(double tmax, int (*cond)(void))
{
    double t_end = W.t + tmax;
    while (W.t < t_end) { step(0.05); if (cond && cond()) return 1; }
    return 0;
}
static double g_hdg_goal;
static int hdg_reached(void) { return fabs(afs_wrap180(W.s.hdg_true - g_hdg_goal)) < 1.0 && fabs(W.s.roll) < 2.0; }
static int alt_held(void) { return W.afs.vert == AFS_VERT_ALT; }

static void scn_selected(void)
{
    double bank_max = 0.0, vs_err = 0.0, spd_err = 0.0, min_hdg_path = 999.0;
    int i, ok, left_ok = 1;
    g_scn = "SEL";
    printf("[6] Selected guidance: HDG turns, OP CLB, V/S, OP DES, ALT capture, selected SPD, TRK / FPA\n");
    world_init();
    place(0, 0, 15000, 280, 90, 0);
    W.ac.mass = 420000.0;
    add_leg(A380X_AFS_LEG_IF, "A", 0, 0);
    add_leg(A380X_AFS_LEG_TF, "B", 300, 0);
    finish_plan();
    W.p.active = 1;
    set_levers(AFS_TLA_CL);
    { int k; for (k = 0; k < 4; ++k) { W.ac.thr_use[k] = 0.55; W.ac.fr[k] = 0.04 + 0.96 * pow(0.55, 1.3); } }
    step(0.05);
    W.afs.fcu_alt = 15000;
    W.afs.spd_managed = 0; W.afs.sel_spd = 280;
    ev(AFS_EV_AP1, 0);
    ev(AFS_EV_ATHR, 0);
    ev(AFS_EV_ALT_HOLD, 0);
    W.afs.sel_hdg = 90;
    ev(AFS_EV_HDG_PULL, 0);
    for (i = 0; i < 200; ++i) step(0.05);
    CHECK(W.afs.lat == AFS_LAT_HDG && W.afs.vert == AFS_VERT_ALT && W.afs.thr == AFS_THR_SPEED, "HDG / ALT / SPEED (%s / %s / %s)",
          afs_lat_name(W.afs.lat), afs_vert_name(W.afs.vert), afs_thr_name(W.afs.thr));
    /* right turn 090 -> 180 */
    ev(AFS_EV_HDG_ROTATE, 90);
    g_hdg_goal = 180.0;
    {
        double t_end = W.t + 120.0;
        ok = 0;
        while (W.t < t_end) { step(0.05); bank_max = fmax(bank_max, fabs(W.s.roll)); if (hdg_reached()) { ok = 1; break; } }
    }
    CHECK(ok, "HDG 180 reached (right turn), bank max %.1f deg", bank_max);
    CHECK(bank_max < W.afs.g.bank_max + 1.0, "HDG turn bank within the selected-mode limit %.0f deg: %.1f", W.afs.g.bank_max, bank_max);
    run_until(20.0, NULL);
    CHECK(fabs(afs_wrap180(W.s.hdg_true - 180.0)) < 1.0, "HDG 180 held: %.1f", W.s.hdg_true);
    /* 150 deg left: 180 -> 030 must turn left (shortest way) */
    ev(AFS_EV_HDG_ROTATE, -150);
    g_hdg_goal = 30.0;
    {
        double t_end = W.t + 150.0;
        ok = 0;
        while (W.t < t_end) {
            step(0.05);
            if (W.s.hdg_true > 185.0 && W.s.hdg_true < 300.0) left_ok = 0;   /* went right */
            min_hdg_path = fmin(min_hdg_path, W.s.hdg_true);
            if (hdg_reached()) { ok = 1; break; }
        }
    }
    CHECK(ok && left_ok, "HDG 030 reached by the shortest (left) turn");
    /* OP CLB to FL200 */
    W.afs.fcu_alt = 15000;
    ev(AFS_EV_ALT_ROTATE, 5);
    CHECK(fabs(W.afs.fcu_alt - 20000.0) < 1.0, "FCU ALT rotate 5 clicks (1000 ft step): %.0f", W.afs.fcu_alt);
    ev(AFS_EV_ALT_PULL, 0);
    step(0.05);
    CHECK(W.afs.vert == AFS_VERT_OP_CLB, "ALT pull: OP CLB (%s)", afs_vert_name(W.afs.vert));
    for (i = 0; i < 100; ++i) step(0.05);
    CHECK(W.afs.thr == AFS_THR_CLB, "OP CLB: A/THR THR CLB (%s)", afs_thr_name(W.afs.thr));
    {
        double t_end = W.t + 600.0;
        while (W.t < t_end && W.afs.vert != AFS_VERT_ALT) {
            step(0.05);
            if (W.afs.vert == AFS_VERT_OP_CLB && W.t > t_end - 560.0) spd_err = fmax(spd_err, fabs(W.s.ias - W.afs.speed_target));
        }
    }
    run_until(60.0, NULL);
    CHECK(W.afs.vert == AFS_VERT_ALT && fabs(W.ac.h - 20000.0) < 30.0, "FL200 captured from OP CLB (%.0f ft)", W.ac.h);
    CHECK(spd_err < 8.0, "OP CLB speed on elevator: max error %.1f kt", spd_err);
    /* V/S -1500 to 12000 */
    W.afs.fcu_alt = 12000;
    ev(AFS_EV_VS_ROTATE, -15);
    ev(AFS_EV_VS_PULL, 0);
    step(0.05);
    CHECK(W.afs.vert == AFS_VERT_VS && fabs(W.afs.sel_vs + 1500.0) < 1.0, "V/S pull: V/S %.0f", W.afs.sel_vs);
    {
        double t_end = W.t + 500.0, t0 = W.t;
        while (W.t < t_end && W.afs.vert == AFS_VERT_VS) {
            step(0.05);
            if (W.t - t0 > 15.0) { vs_err = fmax(vs_err, fabs(W.s.vs + 1500.0)); spd_err = fmax(spd_err, fabs(W.s.ias - W.afs.speed_target)); }
        }
    }
    ok = run_until(120.0, alt_held);
    run_until(30.0, NULL);
    CHECK(vs_err < 150.0, "V/S -1500 held: max error %.0f fpm", vs_err);
    CHECK(ok && fabs(W.ac.h - 12000.0) < 30.0, "12000 captured from V/S (%.0f ft)", W.ac.h);
    /* selected speed change in ALT */
    ev(AFS_EV_SPD_ROTATE, -30);
    run_until(120.0, NULL);
    CHECK(fabs(W.s.ias - 250.0) < 2.0, "selected SPD 250 held in ALT: %.1f kt", W.s.ias);
    /* OP DES to 8000 */
    W.afs.fcu_alt = 8000;
    ev(AFS_EV_ALT_PULL, 0);
    step(0.05);
    CHECK(W.afs.vert == AFS_VERT_OP_DES, "ALT pull: OP DES (%s)", afs_vert_name(W.afs.vert));
    for (i = 0; i < 200; ++i) step(0.05);
    CHECK(W.afs.thr == AFS_THR_IDLE, "OP DES: THR IDLE (%s)", afs_thr_name(W.afs.thr));
    ok = run_until(400.0, alt_held);
    run_until(40.0, NULL);
    CHECK(ok && fabs(W.ac.h - 8000.0) < 30.0 && W.afs.thr == AFS_THR_SPEED, "8000 captured from OP DES, A/THR SPEED (%.0f ft, %s)", W.ac.h,
          afs_thr_name(W.afs.thr));
    /* TRK / FPA */
    ev(AFS_EV_TRK_FPA, 0);
    step(0.05);
    CHECK(W.afs.lat == AFS_LAT_TRK, "TRK-FPA: HDG -> TRK (%s)", afs_lat_name(W.afs.lat));
    W.afs.fcu_alt = 5000;
    ev(AFS_EV_VS_ROTATE, -30);
    ev(AFS_EV_VS_PULL, 0);
    step(0.05);
    {
        double t0 = W.t, fe = 0.0;
        while (W.t < t0 + 60.0) { step(0.05); if (W.t - t0 > 15.0) fe = fmax(fe, fabs(W.s.fpa - W.afs.sel_fpa)); }
        CHECK(W.afs.vert == AFS_VERT_FPA && fabs(W.afs.sel_fpa + 3.0) < 0.05 && fe < 0.3, "FPA -3.0 held: max error %.2f deg", fe);
    }
}

/* A fast descent with the speed brakes out is caught thousands of feet above the altitude. When the brakes go in, the aircraft gets
 * faster on that path until the autopilot leaves at VMO + 6 and it falls through. The speed limit flattens the path to the altitude;
 * it never turns it away from the altitude. in_ft: the brakes go in so far above it, 0: as soon as it is caught. */
static int captured(void) { return W.afs.vert == AFS_VERT_ALT_CPT; }
static void scn_fast_capture(double from, double to, double ias, double in_ft, const char *name)
{
    double most = 0, lowest = 1e9, highest = -1e9, wrong = 0, off = 0;
    int i, ok, was_on;
    g_scn = "CPT";
    world_init();
    place(0, 0, from, ias, 90, 0);
    W.ac.mass = 420000.0;
    add_leg(A380X_AFS_LEG_IF, "A", 0, 0); add_leg(A380X_AFS_LEG_TF, "B", 300, 0); finish_plan(); W.p.active = 1;
    set_levers(AFS_TLA_CL);
    for (i = 0; i < 4; ++i) { W.ac.thr_use[i] = 0.55; W.ac.fr[i] = 0.04 + 0.96 * pow(0.55, 1.3); }
    step(0.05);
    W.afs.spd_managed = 0; W.afs.sel_spd = ias; W.afs.fcu_alt = from;
    ev(AFS_EV_AP1, 0); ev(AFS_EV_ATHR, 0); ev(AFS_EV_ALT_HOLD, 0);
    W.afs.sel_hdg = 90; ev(AFS_EV_HDG_PULL, 0);
    for (i = 0; i < 100; ++i) step(0.05);
    W.afs.fcu_alt = to; W.ac.brakes = to < from;
    ev(AFS_EV_ALT_PULL, 0);
    ok = run_until(900.0, captured);
    was_on = W.afs.ap1;
    printf("  %s: caught at %.0f ft with %.0f kt and %.0f ft/min\n", name, W.ac.h, W.s.ias, W.s.vs);
    for (i = 0; i < 12000; ++i) {
        const double before = W.ac.h;
        if (in_ft <= 0.0 || W.ac.h < to + in_ft) W.ac.brakes = fmax(W.ac.brakes - 0.05 / 4.0, 0.0);     /* four seconds */
        step(0.05);
        most = fmax(most, W.s.ias); lowest = fmin(lowest, W.ac.h); highest = fmax(highest, W.ac.h);
        if (W.afs.vert == AFS_VERT_ALT_CPT && (to - from) * (W.ac.h - before) < 0) wrong += 0.05;
        if (!W.afs.ap1) off = 1;
    }
    CHECK(ok && was_on && !off && fabs(W.ac.h - to) < 30.0, "%s: AP1 %s, levels at %.0f ft (%.0f), most %.0f kt", name, off || !was_on ? "went off" : "stays on", W.ac.h, to, most);
    CHECK(to < from ? lowest > to - 60.0 : highest < to + 60.0, "%s: never beyond the altitude (%.0f to %.0f ft)", name, lowest, highest);
    CHECK(wrong < 3.0, "%s: never away from it (%.1f s)", name, wrong);
}

/* ---------------------------------------------------------------------------------------------- */
/* Scenario 3b: the state wire through an automatic landing (what the FMA shows) and a hop            */
/* ---------------------------------------------------------------------------------------------- */
enum { HOP_NORMAL, HOP_TAKEOFF_IN_CL, HOP_SLOW };
static void scn_landing_wire(int kind)
{
    static const char *const what[] = {
        "bounce after the touchdown",
        "the same after a take-off with the levers in CL (no take-off flag)",
        "hop at 75 kt in the roll-out"};
    static A380XAfsStateWire w;
    double dt = 0.05, t_td = -1.0, t_up = -1.0;
    int i, cap_td = 0, land_lost = 0, armed = 0, cap_lost = 0, rollout_lost = 0, second = 0;
    g_scn = "WIRE";
    printf("[3b] Automatic landing, main gear up for 0.3 s: LAND, ROLL OUT and the capability stay (%s)\n", what[kind]);
    world_init();
    build_arrival();
    W.p.active = 8;
    place(12, 0, 3000, 170, 270, 0);
    W.ac.mass = 380000.0;
    W.ac.flaps = 0.7; W.ac.gear = 1;
    set_levers(AFS_TLA_CL);
    { int k; for (k = 0; k < 4; ++k) { W.ac.thr_use[k] = 0.4; W.ac.fr[k] = 0.4; } }
    fm_descent_speeds();
    step(dt);
    if (kind == HOP_TAKEOFF_IN_CL) W.afs.takeoff = 0;   /* a start in the air sets it (first_frame) */
    W.afs.fcu_alt = 3000;
    ev(AFS_EV_AP1, 0);
    ev(AFS_EV_ATHR, 0);
    ev(AFS_EV_ALT_HOLD, 0);
    ev(AFS_EV_APPR, 0);
    ev(AFS_EV_AP2, 0);
    for (i = 0; i < 12000 && (t_td < 0.0 || W.ac.V > 40.0 * AFS_KT); ++i) {
        double dist = afs_gc_dist_nm(W.ac.lat, W.ac.lon, LAT0, LON0);
        fm_descent_speeds();
        if (dist < 7.0) W.ac.flaps = 1.0;
        if (W.afs.retard || W.ac.on_ground) set_levers(0.0);
        step(dt);
        afs_fill_state_wire(&W.afs, &W.s, &W.p, &w, (uint32_t)i + 1u);
        if (w.land_active && !W.s.on_ground && t_td < 0.0) cap_td = w.land_capability;   /* the last one before the touchdown */
        if (W.s.on_ground && t_td < 0.0) t_td = W.t;
        if (t_td >= 0.0 && W.t > t_td + dt) {   /* one step for the mode change */
            if (!w.land_active) land_lost = 1;
            if (!w.rollout_active) rollout_lost = 1;
            if (w.land_armed) armed = 1;
            if (w.land_capability != cap_td) cap_lost = 1;
        }
        if (t_td >= 0.0 && t_up < 0.0 && (kind == HOP_SLOW ? W.ac.V < 75.0 * AFS_KT : W.t > t_td + 0.8)) { W.ac.on_ground = 0; W.ac.h = W.ac.gnd + 1.0; W.ac.gam = 0.0; t_up = W.t; }
        if (t_up >= 0.0 && !second && W.t > t_up + 0.3) { W.ac.on_ground = 1; W.ac.h = W.ac.gnd; W.ac.gam = 0.0; second = 1; }
    }
    CHECK(t_td >= 0.0 && second, "landed, up and down again");
    CHECK(cap_td == AFS_CAP_LAND3_DUAL, "LAND3 DUAL before the touchdown (%d)", cap_td);
    CHECK(!rollout_lost, "ROLL OUT kept to 40 kt");
    CHECK(!land_lost, "LAND active through the roll-out");
    CHECK(!cap_lost, "capability kept through the roll-out (now %d)", w.land_capability);
    CHECK(!armed, "LAND not armed again after the touchdown");
}

/* NAV at FL350: the turns are planned with the bank that is flown up there (17 deg), so they end on the next leg */
static void scn_cruise_turns(void)
{
    double worst[6] = {0};
    int i, seen = 0;
    g_scn = "cruise turns";
    world_init();
    place(0, 0, 35000, 280, 90, 0);
    add_leg(A380X_AFS_LEG_IF, "A", 0, 0);
    add_leg(A380X_AFS_LEG_TF, "B", 60, 0);
    add_leg(A380X_AFS_LEG_TF, "C", 60, -60);                   /* 90 deg right */
    add_leg(A380X_AFS_LEG_TF, "D", 120, -60);                  /* 90 deg left */
    add_leg(A380X_AFS_LEG_TF, "E", 180, -60 - 60 * tan(45 * AFS_D2R));   /* 45 deg right */
    finish_plan();
    W.p.active = 1;
    W.afs.fcu_alt = 35000;
    set_levers(AFS_TLA_CL);
    { int k; for (k = 0; k < 4; ++k) { W.ac.thr_use[k] = 0.6; W.ac.fr[k] = 0.04 + 0.96 * pow(0.6, 1.3); } }
    step(0.05);
    W.afs.spd_managed = 0;
    W.afs.sel_spd = 280;
    ev(AFS_EV_AP1, 0); ev(AFS_EV_ATHR, 0);
    W.afs.alt_target = 35000; ev(AFS_EV_ALT_HOLD, 0); ev(AFS_EV_HDG_PUSH, 0);
    for (i = 0; i < 20 * 1500; ++i) {
        step(0.05);
        if (W.afs.ln.to_leg >= 2 && W.afs.ln.to_leg < 5) {
            worst[W.afs.ln.to_leg] = fmax(worst[W.afs.ln.to_leg], fabs(W.afs.ln.xtk_nm));
            seen |= 1 << W.afs.ln.to_leg;
        }
        if (W.afs.ln.to_leg == 4 && W.afs.ln.dtg_nm < 20) break;
    }
    printf("  turns at FL350, %.0f kt over the ground: at most %.2f, %.2f and %.2f nm beside the path\n", W.s.gs, worst[2], worst[3], worst[4]);
    CHECK(seen == 0x1c && worst[2] < 0.25 && worst[3] < 0.25 && worst[4] < 0.25, "turns: legs %x, %.2f, %.2f, %.2f nm", seen, worst[2], worst[3], worst[4]);
}

/* ---------------------------------------------------------------------------------------------- */
/* Scenario 7: what the autopilot does differently with an engine out. This aircraft does not yaw:*/
/* flight_bench.c flies the failures.                                                             */
/* ---------------------------------------------------------------------------------------------- */
static void scn_engine_out(void)
{
    static const double rotate[3] = { 136, 151, 171 };    /* kt: V2 is 150 */
    AfsGains *g = &W.afs.g;
    double failed_at, want, bank;
    int i, k, two;
    g_scn = "EO";
    printf("[7] An engine out: SRS speed, levers left at TOGA, bank limit, a bank that cannot be held\n");
    for (k = 0; k < 3; ++k) {
        world_init();
        place(0, 0, 0, 0, 90, 1);
        W.ac.mass = 420000.0; W.ac.flaps = 0.4; W.ac.gear = 1;
        W.p.v2 = 150; W.p.vls = 135; W.p.thr_red_valid = 1; W.p.thr_red_alt = 1500; W.p.acc_valid = 1; W.p.acc_alt = 1500; W.p.cruise_alt = 35000;
        for (i = 0; i < 20; ++i) step(0.05);
        W.afs.fcu_alt = 10000;
        set_levers(AFS_TLA_TOGA);
        while (W.t < 120.0 && W.ac.on_ground) { if (W.s.ias > rotate[k]) W.ac.stick_p = 0.35; step(0.05); }
        W.ac.dead = 1; failed_at = W.s.ias; want = 150.0 + afs_clamp(failed_at - 150.0, 0.0, 15.0);
        for (i = 0; i < 120; ++i) step(0.05);
        ev(AFS_EV_AP1, 0);
        for (i = 0; i < 300; ++i) step(0.05);
        CHECK(W.afs.ap1 && W.afs.vert == AFS_VERT_SRS && fabs(W.afs.speed_target - want) < 1.5, "engine 1 fails at %.0f kt (V2 150): SRS flies %.0f kt, %s",
              failed_at, W.afs.speed_target, afs_vert_name(W.afs.vert));
    }
    /* the levers stay at TOGA past the acceleration altitude, the gear is still down */
    for (i = 0; i < 6000 && !W.afs.acc_done; ++i) step(0.05);
    for (i = 0; i < 400; ++i) step(0.05);
    CHECK(W.afs.acc_done && !W.afs.go_around && W.afs.vert != AFS_VERT_SRS_GA, "levers left at TOGA: not a go-around (%s / %s)", afs_lat_name(W.afs.lat), afs_vert_name(W.afs.vert));
    set_levers(AFS_TLA_CL); for (i = 0; i < 20; ++i) step(0.05);
    set_levers(AFS_TLA_TOGA); for (i = 0; i < 20; ++i) step(0.05);
    CHECK(W.afs.go_around && W.afs.vert == AFS_VERT_SRS_GA, "levers to TOGA again: a go-around (%s / %s)", afs_lat_name(W.afs.lat), afs_vert_name(W.afs.vert));
    /* bank limit: 15 deg when slow */
    {
        AfsSensors s = W.s; AfsPlan p = W.p;
        double slow, fast, clean, none, four;
        p.vls = 135; p.gd = 200; s.flap_handle = 0.4;
        s.ias = 145; slow = afs_bank_limit(&s, &p, g); s.ias = 152; fast = afs_bank_limit(&s, &p, g);
        s.flap_handle = 0; s.ias = 190; clean = afs_bank_limit(&s, &p, g);
        s.flap_handle = 0.4; s.ias = 200; p.vls = 0; none = afs_bank_limit(&s, &p, g);
        s.eng_running[0] = 1; s.ias = 145; p.vls = 135; for (i = 0; i < 4; ++i) s.thr_use[i] = 0.9;
        four = afs_bank_limit(&s, &p, g);
        CHECK(slow == 15.0 && fast == g->bank_max && clean == 15.0 && none == 15.0 && four == g->bank_max,
              "bank limit with an engine out: %.0f slow, %.0f fast, %.0f clean below green dot, %.0f without a VLS; on four engines %.0f", slow, fast, clean, none, four);
    }
    /* A bank that is not reached: with an engine out the autopilot gives up while the bank is small, on four engines it goes on. */
    for (two = 1; two >= 0; --two) {
        double off_at = -1.0, t0;
        world_init();
        place(0, 0, 5000, 150, 90, 0);
        W.ac.mass = 420000.0; W.ac.flaps = 0.4;
        W.p.vls = 140; set_levers(AFS_TLA_CL);
        for (k = 0; k < 4; ++k) { W.ac.thr_use[k] = 0.6; W.ac.fr[k] = 0.5; }
        W.ac.dead = two ? 3 : 0;
        step(0.05);
        W.afs.fcu_alt = 5000;
        ev(AFS_EV_AP1, 0); ev(AFS_EV_ALT_HOLD, 0);
        W.afs.sel_hdg = 180; ev(AFS_EV_HDG_PULL, 0);
        for (t0 = W.t, bank = 0.0, i = 0; i < 160 && off_at < 0.0; ++i) {
            W.ac.phi = -8.0 * AFS_D2R; W.ac.p = 0.0;
            step(0.05);
            bank = fmax(bank, W.afs.bank_cmd);
            if (!W.afs.ap1) off_at = W.t - t0;
        }
        CHECK(two ? off_at > 3.0 && off_at < 8.0 && W.afs.ap_disc_warn : off_at < 0.0, "8 deg to the wrong side with %.0f deg ordered, %d engines out: autopilot off after %.1f s", bank, 2 * two, off_at);
    }
}

/* TOGA just above the runway and the wheels touch. The go-around goes on: SRS / GA TRK and the autopilots stay. Levers back to idle: the pilot
 * stays on the runway, the autopilots go off (his stick counts at once) and the go-around modes with them. */
static void scn_go_around_touch(int stay)
{
    double dt = 0.05, t_ga = -1.0, t_td = -1.0;
    int i, up = 0, lost = 0, off = 0;
    g_scn = "GA touch";
    printf("[3c] TOGA at 3 ft, the wheels touch, %s\n", stay ? "levers to idle: a landing after all" : "the go-around goes on");
    world_init(); build_arrival(); W.p.active = 8; place(12, 0, 3000, 170, 270, 0);
    W.ac.mass = 380000.0; W.ac.flaps = 0.7; W.ac.gear = 1; set_levers(AFS_TLA_CL);
    { int k; for (k = 0; k < 4; ++k) { W.ac.thr_use[k] = 0.4; W.ac.fr[k] = 0.4; } }
    fm_descent_speeds(); step(dt); W.afs.fcu_alt = 3000;
    ev(AFS_EV_AP1, 0); ev(AFS_EV_ATHR, 0); ev(AFS_EV_ALT_HOLD, 0); ev(AFS_EV_APPR, 0); ev(AFS_EV_AP2, 0);
    for (i = 0; i < 12000 && !(t_td >= 0.0 && W.t > t_td + 8.0); ++i) {
        fm_descent_speeds();
        if (afs_gc_dist_nm(W.ac.lat, W.ac.lon, LAT0, LON0) < 7.0) W.ac.flaps = 1.0;
        if (t_ga < 0.0 && W.afs.retard) set_levers(0.0);
        if (t_ga < 0.0 && !W.s.on_ground && W.afs.flare && W.s.ra < 3.0) { set_levers(AFS_TLA_TOGA); t_ga = W.t; }
        if (t_ga >= 0.0 && t_td < 0.0 && W.t > t_ga + 0.5) { W.ac.on_ground = 1; W.ac.h = W.ac.gnd; W.ac.gam = 0.0; t_td = W.t; }
        if (t_td >= 0.0 && stay && W.t > t_td + 1.0) set_levers(0.0);
        if (t_td >= 0.0 && !stay && !up && W.t > t_td + 1.0) { W.ac.on_ground = 0; W.ac.h = W.ac.gnd + 1.0; W.ac.gam = 2.0 * AFS_D2R; up = 1; }
        step(dt);
        if (t_td >= 0.0 && W.afs.vert != AFS_VERT_SRS_GA) lost = 1;
        if (t_td >= 0.0 && !off && !W.afs.ap1 && !W.afs.ap2) { off = 1; if (stay) CHECK(W.t < t_td + 1.3, "the autopilots go off with the levers (%.2f s after the touch)", W.t - t_td); }
    }
    CHECK(t_td >= 0.0, "TOGA just above the runway, then the wheels touch");
    if (stay) CHECK(off && lost && W.afs.landed && !W.afs.go_around && W.afs.ap_disc_warn, "given up: AP off %d, modes cleared %d, landed %d, warning %d", off, lost, W.afs.landed, W.afs.ap_disc_warn);
    else CHECK(!off && !lost && W.afs.go_around, "goes on: AP off %d, SRS lost %d", off, lost);
}
#include "afs_notes.h"

int main(int argc, char **argv)
{
    int i;
    for (i = 1; i < argc; ++i) if (!strcmp(argv[i], "-v")) g_verbose = 1;
    srand(1234);
    scn_departure();
    N.count = 0;             /* its plan ends in the air */
    scn_athr();
    silent("speed hold, climbs, descents");
    scn_arrival(0);
    silent("arrival, automatic landing, roll-out");
    scn_arrival(1);
    silent("go-around and hold");
    scn_protections();
    N.count = 0;             /* notes_ap() has them one by one */
    scn_selected();
    printf("[6b] An altitude caught in a fast descent, and then the speed brakes go in\n");
    scn_fast_capture(29000, 13000, 325, 2500, "FL290 to 13000 ft at 325 kt, brakes in 2500 ft above");
    scn_fast_capture(24000, 10000, 335, 4000, "FL240 to 10000 ft at 335 kt, brakes in 4000 ft above");
    scn_fast_capture(24000, 10000, 310, 0, "FL240 to 10000 ft at 310 kt, brakes in when caught");
    scn_cruise_turns();
    silent("selected modes and NAV in cruise");
    scn_rotation_bounce();   /* last: the gust scenarios depend on the random sequence */
    scn_landing_wire(HOP_NORMAL);
    scn_landing_wire(HOP_TAKEOFF_IN_CL);
    silent("take-off, a bounce at the landing");
    scn_landing_wire(HOP_SLOW);
    scn_engine_out();
    scn_go_around_touch(0);
    scn_go_around_touch(1);
    scn_notes();
    printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail;
}
