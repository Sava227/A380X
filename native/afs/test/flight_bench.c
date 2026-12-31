/* SPDX-License-Identifier: GPL-3.0-or-later
 * The flight-control law (native/avionics/a380x_fctl.h, a380x_law.h) and the autopilot (afs_*.c) together on a strip
 * model of the aircraft (bench_airframe.h) at the frame rates of a real simulator: take-off and flying by hand,
 * cruise modes, manual and automatic landings in wind and turbulence. Every case has limits.
 *
 * It is not X-Plane's flight model: it shows that the two fit together and keeps later changes honest. The numbers of
 * a real flight come from the flight recorder (Output/A380X-XP12_flight_data.bin, tools/read_flight_data.py).
 *
 * Two airframes fly the same cases: the strip model as it is, and -measured with the control power and the stability of
 * the simulator's own aircraft, identified from the flight recorded on 2026-12-23 (elevator and stabiliser 0.7 to 0.75
 * of the strip model, ailerons 0.95, neutral point 2.3 ft closer), and 0.7 ft more since the outer wings moved 1.2 ft ahead in the
 * aircraft file of 2026-12-26. The cases also pass with 1.8 ft instead of these 0.7.
 *
 *   flight_bench [-measured]           run the cases
 *   flight_bench -measured -engines    the engines as X-Plane has them, too: go-arounds, alpha floor and engine failures
 *   flight_bench ... -v                print every result
 *
 * At take-off speed the engines of the aircraft file give 30 to 40 % more thrust than the real ones (80,000 lbf against about
 * 56,000 to 61,000). With an outer engine out rudder and ailerons hold that in the air from 149 kt at 480 t and 160 kt at 390 t
 * with 5 deg of bank, the real thrust from 125 to 134 kt (FlyByWire's tables: 123). So take-offs and go-arounds below about 480 t
 * are flown here slower than the aircraft can be held with 5 deg of bank: harder than the real thing. */
#include <stdio.h>
#include <stdlib.h>
#include "a380x_fctl.h"
#include "bench_airframe.h"
#include "afs_core.h"
#include "a380x_motion.h"

static int checks, failures, verbose, measured, engines;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define LAT0 45.0
#define LON0 10.0
#define LOC_N 3600.0      /* localizer antenna, m past the threshold (ils.loc_n: another place) */
#define GS_N 320.0
#define WHEEL_FT 18.0     /* the radio altimeters above the wheels, approach attitude */

static Plant P;
static A380XFctlState F;
static A380XFctlOutputs O;
static AfsState A;
static AfsSensors S;
static AfsPlan PL;
static double fps, t, fuel, stick_p, stick_r, pedal, flap_lever, brake_lever, hold_ias;
static int takeoff_thrust, autopilot;
static double lever = 25;
static double faster = 1, wall;    /* X-Plane's time, so many times faster than ours: long frames of flight; the last frame in our time */
static A380XMotion motion;
static int idle[4];               /* this lever is at idle, the others are where `lever` says */
static double reading = 1;        /* what the simulator shows of the rudder: 1 its angle, 0 nothing, -1 the wrong sign */
static struct { int on; double loc_offset, loc_angle, loc_n; int runway, ls, plan_gone; } ils;
static AfsRunway held;

static double lim(double v, double a) { return v < -a ? -a : v > a ? a : v; }
static double noise(void) { return rand() / (double)RAND_MAX * 2 - 1; }
static int uneven(void) { double most = 0, least = 1; int i; for (i = 0; i < 4; i++) { const double f = P.fr[i] * (1 - P.gone[i]); most = fmax(most, f); least = fmin(least, f); } return most > .4 && least < .5 * most; }
static int flap_index(void) { return P.flap_deg > 30 ? 4 : P.flap_deg > 20 ? 3 : P.flap_deg > 10 ? 2 : P.slat > .5 ? 1 : 0; }

static void fresh(double rate, double mass_t, double cg_ft, double ias, double alt_ft, double flap, unsigned seed)
{
    srand(seed); fps = rate; t = 0;
    memset(&P, 0, sizeof P); memset(&F, 0, sizeof F); memset(&ils, 0, sizeof ils); memset(idle, 0, sizeof idle);
    plant_init(&P);
    if (engines) { P.recorded_engine = 1; P.thrust_max = 84213 * 4.4482; }    /* acf _thrust_max_limit */
    fuel = .4 * (mass_t - 280) * 1000;
    plant_load(&P, mass_t * 1000, fuel);
    P.cg_z_ft = cg_ft; if (measured) { P.k_elev = .75; P.k_ths = .7; P.k_ail = .95; P.cg_z_ft += 3.0; }
    P.ail_rat2 = .45; P.seed = seed * 7919u + 1u;
    P.flap_deg = flap_lever = flap; P.slat = flap > 0 || ias < 200; P.gear = flap > 25;
    plant_trim(&P, ias, alt_ft * PL_FT, 0, 0);
    pl_substep(&P, 1e-6);   /* the first load factor and rates */
    a380x_fctl_init(&F); F.mode = A380X_FCTL_FLIGHT; F.blend = 1; F.airborne_s = 100;
    stick_p = stick_r = pedal = brake_lever = 0; hold_ias = ias; takeoff_thrust = autopilot = 0;
}
static void sense(double dt)
{
    int i;
    memset(&S, 0, sizeof S);
    S.dt = dt; S.time = t; S.powered = 1; S.ias = P.ias; S.mach = P.mach; S.tas = P.tas; S.gs = P.gs;
    S.alt = S.elev_ft = P.h / PL_FT; S.vs = -P.vd / PL_FT * 60; S.ra = fmax((P.h - P.gnd) / PL_FT - WHEEL_FT, -5);
    S.pitch = P.theta * PL_R2D; S.roll = P.phi * PL_R2D; S.hdg_true = afs_wrap360(P.psi * PL_R2D); S.trk_true = afs_wrap360(P.trk); S.fpa = P.gamma;
    S.aoa = P.alpha; S.nz = P.nz; S.p = P.p * PL_R2D; S.q = P.q * PL_R2D; S.r = P.r * PL_R2D; S.beta = -P.beta;
    S.accel_valid = !P.on_ground; S.accel_inertial = P.ax_path / PL_KT;
    S.lat = LAT0 + P.N / 111194.93; S.lon = LON0 + P.E / (111194.93 * cos(LAT0 * PL_D2R));
    S.on_ground = P.on_ground; S.nose_on_ground = P.nose_gnd; S.mass_kg = P.mass; S.gear_down = P.gear > .5;
    S.flap_handle = P.flap_deg > 30 ? 1 : P.flap_deg > 20 ? .75 : P.flap_deg > 10 ? .5 : 0;
    S.n_eng = 4; S.tla_valid = S.lever_thr_valid = S.joy_valid = S.law_present = S.law_ready = 1;
    for (i = 0; i < 4; i++) { S.eng_running[i] = !P.dead[i]; S.tla[i] = idle[i] ? 0 : lever; S.lever_thr[i] = idle[i] ? 0 : lever > 40 ? 1 : .88; S.thr_use[i] = P.given[i]; }
    if (ils.on) {
        double th = 3 * PL_D2R, a = ils.loc_angle * PL_D2R, ant = ils.loc_n > 0 ? ils.loc_n : LOC_N, dn = P.N - ant, de = P.E - ils.loc_offset;
        double x = -dn * sin(a) + de * cos(a), along = dn * cos(a) + de * sin(a), d = GS_N - P.N, dft = d / PL_FT, curve = dft * dft / (2 * 20.9e6);
        S.loc_course = afs_wrap360(ils.loc_angle); S.loc_lat = LAT0 + ant / 111194.93;
        S.loc_lon = LON0 + ils.loc_offset / (111194.93 * cos(LAT0 * PL_D2R));
        S.loc_xtk_m = x; S.loc_dev_deg = atan2(x, fmax(-along, 90)) * PL_R2D; S.loc_valid = -along > -900;
        S.gs_angle = 3; S.gs_dist_nm = d / 1852; S.gs_dev_ft = S.elev_ft - WHEEL_FT - (P.gnd / PL_FT + dft * tan(th) + curve);
        S.gs_dev_deg = atan2(S.elev_ft - WHEEL_FT - P.gnd / PL_FT - curve, fmax(dft, 100)) * PL_R2D - 3;
        S.gs_valid = d > 90 && fabs(S.gs_dev_deg) < 2;
        PL.rwy_valid = ils.runway > 0 && !ils.plan_gone; afs_landing_runway(&held, &PL, &A);   /* as in afs_plugin.c */
        S.rwy_valid = held.valid; S.rwy_ls = ils.ls; S.rwy_course = 0; S.rwy_xtk_m = P.E; S.rwy_thr_m = P.N;
    }
}
static void event(AfsEventType e) { afs_event(&A, &S, &PL, e, 0); }

typedef struct { double nzl, nzh, ql, qh, bank, alpha, pitch_l, pitch_h, ias, alt, h0, elevator, reversals, last_rate, last; } Seen;
static Seen seen;
static void look(void) { memset(&seen, 0, sizeof seen); seen.nzl = seen.ql = seen.pitch_l = 9e9; seen.nzh = seen.qh = seen.pitch_h = seen.alpha = -9e9; seen.h0 = P.h; seen.last = P.o_elev * 30; }

/* One X-Plane frame: the orders of the last physics step, the laws, the next step. */
static void frame(void)
{
    char lines[AFS_LOG_MAX][160];
    A380XFctlInputs in;
    const double step = 1 / fps * (1 + .25 * noise()), dt = faster > 1 ? a380x_motion_dt(&motion, wall, t, 1) : step;   /* what the laws count */
    int i;
    wall = step / faster;
    sense(dt);
    if (autopilot) { afs_step(&A, &S, &PL); (void)afs_take_log(&A, lines, AFS_LOG_MAX); }
    memset(&in, 0, sizeof in);
    in.dt = in.rotation_dt = dt; in.rotation_clock_valid = in.enabled = in.powered = in.adr_valid = in.ir_valid = in.gear_contacts_valid = 1;
    in.on_ground = P.on_ground; in.main_on_ground = P.main_gnd; in.nose_on_ground = P.nose_gnd; in.takeoff_power = in.go_around_power = takeoff_thrust || (autopilot && lever > 40);
    in.thrust_uneven = in.takeoff_power && uneven();
    if (autopilot && A.out.ap_controls) {
        in.afs = 1; in.afs_nz = A.out.law_nz; in.afs_nz_rate = A.out.law_nz_rate; in.afs_bank = A.out.law_bank;
        in.afs_roll_rate = A.out.law_roll_rate; in.afs_roll_acc = A.out.law_roll_acc; in.afs_align = A.out.law_align; in.afs_beta = A.out.law_beta;
        in.afs_flare = A.out.law_flare; in.afs_derotate = A.out.law_derotate; in.afs_yaw = A.out.yaw_controls && P.on_ground; in.afs_pedals = A.out.pedals;
    } else { in.stick_pitch = stick_p; in.stick_roll = stick_r; in.pedals = pedal; }
    in.ias_kt = P.ias; in.tas_kt = P.tas; in.gs_kt = P.gs; in.mach = P.mach; in.vs_fpm = S.vs; in.pitch_deg = S.pitch; in.roll_deg = S.roll;
    in.alpha_deg = P.alpha; in.q_dps = S.q; in.p_dps = S.p; in.r_dps = S.r; in.nz = P.nz; in.yaw_channel_valid = 1; in.beta_deg = -P.beta;
    in.ra_valid = 1; in.ra_ft = S.ra; in.flap_index = flap_index(); in.mass_kg = P.mass; in.fuel_kg = fuel; in.gear_moment_nm = P.gear_M;
    in.surfaces_valid = 1; in.elevator_deg = P.de; in.aileron_deg = P.da; in.rudder_deg = reading * P.dr;
    a380x_fctl_step(&F, &in, &O);
    P.o_elev = O.pitch; P.o_ail = O.roll; P.o_rud = O.yaw;
    if (O.auto_trim) P.ths = pl_clamp(P.ths + O.trim_rate_deg_s * dt, -10, 10);
    if (O.steering) P.nose_steer_deg = O.nose_deg;
    P.flap_deg += lim(flap_lever - P.flap_deg, dt); if (P.flap_deg > 1) P.slat = 1;
    P.spoiler += lim(brake_lever - P.spoiler, .4 * dt);
    if (autopilot) { for (i = 0; i < 4; i++) if (A.out.athr_controls) P.thr[i] = A.out.throttle[i]; else if (idle[i] || lever <= 0) P.thr[i] = 0; else if (lever > 40) P.thr[i] = 1; }
    else if (hold_ias > 0) for (i = 0; i < 4; i++) P.thr[i] = pl_clamp(P.thr[i] + (.02 * (hold_ias - P.ias) - .10 * P.ax_path / PL_KT) * dt, 0, .9);
    {
        double rate = (P.o_elev * 30 - seen.last) / dt;
        seen.last = P.o_elev * 30; seen.elevator = fmax(seen.elevator, fabs(rate));
        if (fabs(rate) > 2) { if (rate * seen.last_rate < 0) seen.reversals++; seen.last_rate = rate; }
    }
    P.writer = autopilot && A.out.athr_controls;
    plant_frame(&P, step); t += step;
    seen.nzl = fmin(seen.nzl, P.nz); seen.nzh = fmax(seen.nzh, P.nz); seen.ql = fmin(seen.ql, P.q * PL_R2D); seen.qh = fmax(seen.qh, P.q * PL_R2D);
    seen.bank = fmax(seen.bank, fabs(P.phi * PL_R2D)); seen.alpha = fmax(seen.alpha, P.alpha); seen.ias = fmax(seen.ias, P.ias);
    seen.pitch_l = fmin(seen.pitch_l, P.theta * PL_R2D); seen.pitch_h = fmax(seen.pitch_h, P.theta * PL_R2D); seen.alt = fmax(seen.alt, fabs(P.h - seen.h0) / PL_FT);
    if (!isfinite(P.theta) || fabs(P.theta) > 1.2 || fabs(P.phi) > 2) { printf("FAIL: control lost at %.1f s\n", t); exit(1); }
}
static void run(double seconds, double pitch, double roll) { const double end = t + seconds; while (t < end) { stick_p = pitch; stick_r = roll; frame(); } }

/* ---------------------------------------------------------------- flying by hand */
static void by_hand(double mass, double cg, double ias, double alt, double flap)
{
    double path;
    fresh(25, mass, cg, ias, alt, flap, 1); look(); run(40, 0, 0);
    CHECK(seen.alt < 120 && seen.qh - seen.ql < .1 && seen.bank < .2, "%.0f t %.0f kt hands off: altitude %.0f ft, q %.2f..%.2f", mass, ias, seen.alt, seen.ql, seen.qh);
    look(); run(4, .3, 0); CHECK(seen.nzh > 1.08 && seen.nzh < 1.35, "%.0f kt pull: %.2f g", ias, seen.nzh);
    run(2, 0, 0); path = P.gamma; hold_ias = P.ias; look(); run(15, 0, 0);
    CHECK(fabs(P.gamma - path) < .6 && seen.nzl > .9, "%.0f kt pull released: path %.1f then %.1f, %.2f g", ias, path, P.gamma, seen.nzl);
    fresh(25, mass, cg, ias, alt, flap, 1); run(5, 0, 0); run(3, 0, .5); path = P.phi * PL_R2D; look(); run(10, 0, 0);
    CHECK(path > 8 && path < 20 && fabs(P.phi * PL_R2D - path) < 4.5 && seen.alt < 120, "%.0f kt turn: %.1f deg, %.1f ten seconds later, %.0f ft", ias, path, P.phi * PL_R2D, seen.alt);
    fresh(25, mass, cg, ias, alt, flap, 1); run(5, 0, 0); look(); run(14, 0, 1);
    CHECK(seen.bank > 60 && seen.bank < 69, "%.0f kt full roll: %.1f deg", ias, seen.bank);
    fresh(25, mass, cg, ias, alt, flap, 1); run(5, 0, 0); hold_ias = -1; for (int i = 0; i < 4; i++) P.thr[i] = .05;
    look(); run(35, 1, 0); CHECK(seen.alpha < O.alpha_max + 1 && seen.nzh < 2.65 && seen.pitch_h < 31 && O.alpha_floor, "%.0f kt full aft at idle: alpha %.1f (max %.1f), %.2f g, pitch %.1f", ias, seen.alpha, O.alpha_max, seen.nzh, seen.pitch_h);
    look(); run(12, 0, 0); CHECK(seen.nzl > .4, "%.0f kt stick released at alpha max: %.2f g", ias, seen.nzl);
    fresh(25, mass, cg, ias, alt, flap, 1); run(5, 0, 0); look(); run(12, -1, 0);
    CHECK(seen.pitch_l > -16 && seen.nzl > -1.1, "%.0f kt full forward: pitch %.1f, %.2f g", ias, seen.pitch_l, seen.nzl);
}
static double stick_lag;
static void hold_attitude(double want, double most)   /* a pilot with a reaction time */
{
    double u = lim(.10 * (want - P.theta * PL_R2D - .9 * P.q * PL_R2D), most);
    stick_lag += ((fabs(u) < .04 ? 0 : u) - stick_lag) * fmin(1, 1 / fps / .25);
    stick_p = fabs(stick_lag) < .03 ? 0 : stick_lag;
}
static void take_off(double rate, double mass, double cg, double most, double ths, double turb)
{
    double vr = 100 + mass * .085, off = 0, at = 0, back = 0; int lifted = 0, rotating = 0, i;
    fresh(rate, mass, cg, 140, 1000, 17, 1);
    P.gear = 1; P.turb = turb; hold_ias = -1; takeoff_thrust = 1; stick_lag = 0;
    P.h = 5.3; P.gnd = 0; P.theta = -1 * PL_D2R; P.vn = 2; P.ve = P.vd = P.q = 0; P.ths = ths;
    F.mode = A380X_FCTL_GROUND; F.blend = 0; F.airborne_s = 0;
    for (i = 0; i < 4; i++) { P.thr[i] = .9; P.fr[i] = .2; }
    look();
    while (t < 120 && !(lifted && t > off + 12)) {
        if (P.ias > vr) rotating = 1;
        if (rotating) hold_attitude(12.5, most); else stick_p = 0;
        pedal = lifted ? 0 : lim(-.10 * P.E - .12 * P.psi * PL_R2D, .5);
        stick_r = lifted ? lim(-.03 * P.phi * PL_R2D, .4) : 0; if (fabs(stick_r) < .03) stick_r = 0;
        frame();
        if (!lifted && rotating && !P.on_ground) { lifted = 1; off = t; at = P.theta * PL_R2D; look(); }
        if (lifted && t > off + 1 && P.on_ground) back++;
    }
    if (verbose) printf("take-off %.0f t: lift-off at %.1f deg, then %.1f deg, %.2f..%.2f g, q min %.1f\n", mass, at, seen.pitch_h, seen.nzl, seen.nzh, seen.ql);
    CHECK(lifted && at < 11.5 && back == 0, "take-off %.0f t: lift-off at %.1f deg, back on the runway %.0f frames", mass, at, back);
    CHECK(seen.pitch_h < 14.5 && seen.nzl > (turb > 0 ? .75 : .93) && seen.nzh < (turb > 0 ? 1.5 : 1.3) && seen.ql > -1, "after lift-off %.0f t: pitch %.1f, %.2f..%.2f g, q %.1f", mass, seen.pitch_h, seen.nzl, seen.nzh, seen.ql);
}
static void land_by_hand(double mass, double rate)
{
    double v = 136 + (mass - 390) * .16, want, h; int flare = 0, i;
    fresh(rate, mass, 99.1, v, 700, 32, 1); P.gear = 1; plant_trim(&P, v, 700 * PL_FT, -3, 0); pl_substep(&P, 1e-6); P.N = -700 * PL_FT / tan(3 * PL_D2R) + 100;
    stick_lag = 0; want = P.theta * PL_R2D;
    while (t < 200 && !(P.touched && P.gs < 60)) {
        h = P.h / PL_FT - WHEEL_FT;
        if (h < 60) flare = 1;
        if (!flare) { want += (-3 + lim(.02 * (-(P.N - GS_N) * tan(3 * PL_D2R) / PL_FT - h), 1.5) - P.gamma) * .12 / fps; hold_attitude(want, .5); }
        else if (!P.touched) {
            stick_p = lim(.0012 * (-fmax(150, 11 * h) + P.vd / PL_FT * 60) - .05 * P.q * PL_R2D, .7); if (fabs(stick_p) < .04) stick_p = 0;
            hold_ias = -1; if (h < 30) for (i = 0; i < 4; i++) P.thr[i] = 0;
        } else { stick_p = 0; P.gnd_spoiler = fmin(1, P.gnd_spoiler + 1 / fps); P.mu_brake = .12; }
        frame();
    }
    if (verbose) printf("landing by hand %.0f t: %.0f fpm at %.1f deg\n", mass, P.td_vs, P.td_pitch);
    CHECK(P.touched && -P.td_vs < 320 && P.td_pitch < 11.5, "landing by hand %.0f t %.0f fps: %.0f fpm, pitch %.1f", mass, rate, P.td_vs, P.td_pitch);
}

/* ---------------------------------------------------------------- the autopilot */
static void engage(double ias, double alt, double hdg)
{
    int i;
    autopilot = 1; afs_init(&A); afs_plan_clear(&PL);
    pl_substep(&P, 1e-6); sense(1 / fps); afs_step(&A, &S, &PL);
    A.sel_spd = ias; A.sel_hdg = hdg; A.fcu_alt = alt; A.spd_managed = 0;
    event(AFS_EV_ATHR); event(AFS_EV_AP1); event(AFS_EV_HDG_PULL); event(AFS_EV_ALT_HOLD);
    for (i = 0; i < 4; ++i) S.lever_thr[i] = P.given[i];     /* the levers matched to the thrust, then A/THR and CL */
    afs_step(&A, &S, &PL);
}
static void cruise(double rate, double mass, double ias, double alt, double turb)
{
    const double rough = turb > 0 ? 1 : 0;
    fresh(rate, mass, 99.1, ias, alt, 0, 1); P.turb = turb; engage(ias, alt, 360); run(5, 0, 0); look(); run(25, 0, 0);
    CHECK(A.ap1 && seen.alt < (rough ? 60 : 8) && seen.bank < (rough ? 4 : .2) && seen.qh - seen.ql < (rough ? 2.5 : .05) && seen.reversals < (rough ? 60 : 1),
          "%.0f ft level: %.0f ft, bank %.1f, q %.2f..%.2f, %.0f elevator reversals", alt, seen.alt, seen.bank, seen.ql, seen.qh, seen.reversals);
    A.sel_hdg = 50; look(); run(alt > 30000 ? 90 : 55, 0, 0);
    CHECK(fabs(afs_wrap180(S.hdg_true - 50)) < (rough ? 3 : 1) && seen.bank < (rough ? 30 : 26) && seen.alt < (rough ? 90 : 40), "%.0f ft turn: heading %.1f, bank %.1f, %.0f ft", alt, S.hdg_true, seen.bank, seen.alt);
    A.fcu_alt = alt + 3000; event(AFS_EV_ALT_PULL); look(); run(alt > 30000 ? 260 : 100, 0, 0);
    CHECK(rough || (seen.nzl > .88 && seen.nzh < 1.14 && seen.reversals < 4), "%.0f ft climb and ALT*: %.2f..%.2f g, %.0f elevator reversals", alt, seen.nzl, seen.nzh, seen.reversals);
    A.sel_spd = ias - 30; flap_lever = 0; run(alt > 30000 ? 100 : 60, 0, 0); look(); run(20, 0, 0);
    CHECK(rough || (fabs(S.ias - ias + 30) < 5 && seen.alt < 15), "%.0f ft slower: %.0f kt, %.0f ft", alt, S.ias, seen.alt);
}
/* Time acceleration on a slow computer: so many seconds of flight in each frame. Every frame must count (once, above one second, the laws
 * stood still in every second frame and the aircraft was lost), and level flight, turn, climb and a new speed stay what they are. */
static void accelerated(double fps_wall, double rate, double ias, double alt, double turb)
{
    const double rough = turb > 0;
    fresh(25, 430, 99.1, ias, alt, 0, 1); P.turb = turb; engage(ias, alt, 360); run(10, 0, 0);
    memset(&motion, 0, sizeof motion); faster = rate; fps = fps_wall / rate; wall = 1 / fps_wall; run(10, 0, 0); look(); run(300, 0, 0);
    CHECK(A.ap1 && seen.alt < (rough ? 90 : 15) && seen.bank < (rough ? 5 : 1.5), "%.0f times faster, %.0f frames a second, %.0f ft level: %.0f ft, bank %.1f", rate, fps_wall, alt, seen.alt, seen.bank);
    A.sel_hdg = 90; look(); run(240, 0, 0);
    CHECK(fabs(afs_wrap180(S.hdg_true - 90)) < (1 / fps > 1 ? 14 : 3) && seen.bank < 30 && seen.alt < (rough ? 300 : 60), "%.0f times faster, %.0f frames a second, turn: heading %.1f, bank %.1f, %.0f ft", rate, fps_wall, S.hdg_true, seen.bank, seen.alt);
    A.fcu_alt = alt + 2000; event(AFS_EV_ALT_PULL); look(); run(alt > 30000 ? 600 : 240, 0, 0); A.sel_spd = ias - 20; run(alt > 30000 ? 400 : 200, 0, 0);
    CHECK(fabs(P.h / PL_FT - alt - 2000) < (rough ? 90 : 40) && fabs(P.ias - ias + 20) < (rough ? 9 : 4) && seen.nzl > (rough ? .7 : .88) && seen.nzh < (rough ? 1.35 : 1.15),
          "%.0f times faster, %.0f frames a second, climb: %+.0f ft of 2000, %+.1f kt, %.2f..%.2f g", rate, fps_wall, P.h / PL_FT - alt, P.ias - ias + 20, seen.nzl, seen.nzh);
    if (verbose) printf("%.0f times faster, %.0f frames a second, %.0f ft: heading %.1f, %+.0f ft of 2000, %+.1f kt\n", rate, fps_wall, alt, S.hdg_true, P.h / PL_FT - alt, P.ias - ias + 20);
    faster = 1;
}
typedef struct { double fps, mass, cg, north, east, turb, side, loc_offset, loc_angle, slope; int runway; unsigned seed; double sink, lateral, rollout, loc_n; int ls; double brake; } Landing;
static double light_s;             /* AUTOLAND light */
static void fail(int e, int lever_idle) { for (; e; e /= 10) if (lever_idle) idle[e % 10 - 1] = 1; else P.dead[e % 10 - 1] = 1; }   /* 12: engines 1 and 2 */
static void autoland(const Landing *l, int out, double below)      /* out: this engine fails below so many feet; brake .12: a wet runway, that also holds the wheels less */
{
    double v = 136 + (l->mass - 390) * .16 + (l->turb > 0 || l->north < 0 ? 5 : 0), down = 0, wide = 0, sink = 0, line = l->ls < 0 ? l->loc_offset : 0; int was, mct = 0;
    fresh(l->fps, l->mass, l->cg, v, 3000, 32, l->seed); P.gear = 1; P.turb = l->turb; P.wind_n = l->north * PL_KT; P.wind_e = l->east * PL_KT;
    ils.plan_gone = 0; memset(&held, 0, sizeof(held));
    ils.on = 1; ils.loc_offset = l->loc_offset; ils.loc_angle = l->loc_angle; ils.loc_n = l->loc_n; ils.runway = l->runway; ils.ls = l->ls;
    P.N = -3000 * PL_FT / tan(3 * PL_D2R) - 5500; P.E = l->side + l->loc_offset + (P.N - (l->loc_n > 0 ? l->loc_n : LOC_N)) * tan(l->loc_angle * PL_D2R); plant_trim(&P, v, 3000 * PL_FT, 0, l->side > 0 ? -25 : 25);
    engage(v, 3000, l->side > 0 ? 335 : 25); event(AFS_EV_APPR); event(AFS_EV_AP2);
    light_s = 0;
    while (t < 500 && !(P.touched && P.gs < 40)) {
        light_s += A.autoland_light / fps;
        if (S.ra < below) fail(out, 0);
        P.gnd = P.N > 0 ? l->slope / 100 * pl_clamp(P.N, 0, 3600) : 0;
        ils.plan_gone = P.touched && t > down + 30;   /* the FMS clears its plan then (phase DONE) */
        was = P.touched; frame();
        if (S.ra < 95 && !P.touched) mct |= A.lvr_mct;
        if (P.touched) { if (!was) { down = t; sink = -P.td_vs + l->slope / 100 * P.gs * PL_KT / PL_FT * 60; look(); } P.gnd_spoiler = fmin(1, P.gnd_spoiler + 1 / fps); P.mu_brake = t > down + 3 ? (l->brake > 0 ? l->brake : .2) : 0; if (l->brake > 0 && l->brake < .15) P.grip = .3; wide = fmax(wide, fabs(P.E - line)); }
    }
    if (verbose && out) printf("engine %d out below %.0f ft, ", out, below);
    if (verbose) printf("autoland %.0f fps %.0f t wind %+.0f/%+.0f gusts %.1f: %.0f fpm, %+.1f m, %.0f m, pitch %.1f, bank %+.1f, roll-out %.1f m, nose %.1f deg/s\n",
                        l->fps, l->mass, l->north, l->east, l->turb, -sink, P.td_lat, P.td_n, P.td_pitch, P.td_bank, wide, seen.ql);
    CHECK(P.touched, "no touchdown");
    CHECK(!mct, "engine %d out: LVR MCT just before the touchdown", out);
    CHECK(sink < l->sink + (measured && l->turb > 0 ? 60 : 0) && sink > 20 && fabs(P.td_lat - line) < l->lateral && P.td_n > 250 && P.td_n < 1100 && P.td_pitch < 11 && fabs(P.td_bank) < 5,
          "autoland %.0f fps %.0f t wind %+.0f/%+.0f gusts %.1f: %.0f fpm, %.1f m beside, %.0f m past, pitch %.1f, bank %.1f", l->fps, l->mass, l->north, l->east, l->turb, -sink, P.td_lat, P.td_n, P.td_pitch, P.td_bank);
    CHECK(wide < l->rollout && seen.ql > -7, "roll-out: %.1f m beside the centreline, nose down at %.1f deg/s", wide, seen.ql);
    if (verbose && light_s > 0) printf("  AUTOLAND light %.1f s\n", light_s);
    CHECK(light_s < .01 || l->turb > 0, "AUTOLAND light on for %.1f s beside a good approach", light_s);
    CHECK(A.out.ap_controls || P.gs < 45, "the autopilots stay to the end of the roll-out");
}

/* the hand-over between the pilot and the autopilot */
static void hand_over(double stick, double limit)          /* the autopilot goes on while the pilot still pulls */
{
    double vs;
    fresh(20, 430, 99.1, 250, 10000, 0, 1); run(5, 0, 0); run(4, stick, 0);
    vs = S.vs; engage(250, 10000, 360); A.sel_vs = vs; event(AFS_EV_VS_PULL); A.sel_vs = vs; look();
    { double top = -9e9, end = t + 20; while (t < end) { frame(); top = fmax(top, S.vs); }
      if (verbose) printf("autopilot on in a pull of %.2f: %.0f fpm, top %.0f fpm\n", stick, vs, top);
      CHECK(top < vs + limit, "autopilot on in a pull of %.2f: %.0f fpm goes to %.0f fpm", stick, vs, top); }
}
static void disconnect_in_flare(double height)             /* and off just above the runway, stick released */
{
    int off = 0;
    fresh(25, 390, 99.1, 136, 3000, 32, 1); P.gear = 1; ils.on = 1; ils.runway = 1;
    P.N = -3000 * PL_FT / tan(3 * PL_D2R) - 5500; P.E = 900; plant_trim(&P, 136, 3000 * PL_FT, 0, -25);
    engage(136, 3000, 335); event(AFS_EV_APPR); event(AFS_EV_AP2);
    while (t < 500 && !P.touched) {
        if (!off && P.N > -2000 && S.ra < height) { off = 1; autopilot = 0; hold_ias = -1; stick_p = stick_r = pedal = 0; look(); }
        frame();
    }
    if (verbose) printf("autopilot off at %.0f ft: %.0f fpm, pitch %.1f, q min %.1f\n", height, P.td_vs, P.td_pitch, seen.ql);
    CHECK(off && P.touched && -P.td_vs < 340 && seen.ql > -1.6, "autopilot off at %.0f ft: %.0f fpm, q min %.1f", height, P.td_vs, seen.ql);
}
static void touch_and_go(double v2, int hands)             /* TOGA after an automatic touchdown, CL again at 800 ft */
{
    double t0 = 0, low = 9e9, lev = 0; int up = 0;
    fresh(25, 390, 99.1, 136, 3000, 32, 1); P.gear = 1; ils.on = 1; ils.runway = 1; PL.v2 = v2;
    P.N = -3000 * PL_FT / tan(3 * PL_D2R) - 5500; P.E = 900; plant_trim(&P, 136, 3000 * PL_FT, 0, -25);
    engage(136, 3000, 335); PL.v2 = v2; event(AFS_EV_APPR); event(AFS_EV_AP2);
    while (t < 500 && !P.touched) frame();
    while (t < 500 && t0 < 45) {
        t0 += 1 / fps;
        if (t0 > 2 && !up) lever = 45;
        if (t0 > 2 && !up) { hold_attitude(P.ias > 138 ? 11 : 1, .6); }
        else hold_attitude(hands, .6);
        frame();
        if (!up && S.ra > 800) { up = 1; lever = 25; lev = t; }
        if (up && t > lev + 4) low = fmin(low, A.out.athr_controls ? A.out.throttle[0] : 1);
    }
    lever = 25;
    if (verbose) printf("touch-and-go, V2 %.0f: lat %d vert %d thr %d, least thrust order %.2f, %.0f ft, %.0f fpm\n", v2, A.lat, A.vert, A.thr, low, S.ra, S.vs);
    CHECK(up && A.thr != AFS_THR_RETARD && A.vert != AFS_VERT_ROLLOUT && A.lat != AFS_LAT_ROLLOUT && low > .3, "touch-and-go, V2 %.0f: vert %d thr %d, least thrust %.2f", v2, A.vert, A.thr, low);
}
/* TOGA on the glide slope: the height that is lost until the aircraft climbs, and the least speed on the way. Only with the
 * engines as they are (-engines): how fast they come is what this is about. tap: the levers go back to CL after so many
 * seconds, while the engines are still on their way up (0: they stay at TOGA). */
static void go_around(double height, double mass, double wind_n, double turb, unsigned seed, double tap)
{
    const double v = 136 + (mass - 390) * .16 + (wind_n < 0 || turb > 0 ? 5 : 0);
    double low = 9e9, slow = 9e9, at = -1, h0 = 0, climb = 0, full = 0, most = 0;
    fresh(25, mass, 99.1, v, 3000, 32, seed); P.gear = 1; P.turb = turb; P.wind_n = wind_n * PL_KT; ils.on = 1; ils.runway = 1; PL.v2 = v;
    P.N = -3000 * PL_FT / tan(3 * PL_D2R) - 5500; P.E = 900; plant_trim(&P, v, 3000 * PL_FT, 0, -25);
    engage(v, 3000, 335); PL.v2 = v; event(AFS_EV_APPR); event(AFS_EV_AP2);
    while (t < 500 && !(at >= 0 && t > at + 25)) {
        if (at < 0 && P.N > -9000 && S.ra < height) { at = t; h0 = S.ra; lever = 45; flap_lever = 22; }
        if (at >= 0 && tap > 0 && t > at + tap) lever = 25;
        frame();
        if (at < 0) continue;
        low = fmin(low, S.ra); slow = fmin(slow, P.ias);
        if (!climb && S.vs > 200) climb = t - at;
        if (!full && P.fr[1] > (tap > 0 ? .7 : .9)) full = t - at;
        if (t < at + 6) most = P.fr[1];
    }
    lever = 25;
    if (verbose) printf("go-around at %.0f ft, %.0f t, wind %+.0f, gusts %.1f: %.0f ft lost, least speed %.0f kt (VAPP %.0f), climbing after %.1f s, 90 %% thrust after %.1f s\n", h0, mass, wind_n, turb, h0 - low, slow, v, climb, full);
    CHECK(at >= 0 && h0 - low < 60 && slow > v - (turb > 0 ? 13 : 6) && climb > 0 && climb < 7, "go-around at %.0f ft, %.0f t: %.0f ft lost, %.0f kt, climbing after %.1f s", h0, mass, h0 - low, slow, climb);
    CHECK(tap <= 0 || (most > .7 && full > 0 && full < 6), "go-around at %.0f ft, TOGA for %.1f s, then CL: %.0f %% of the thrust after 6 s, 70 %% after %.1f s", h0, tap, 100 * most, full);
}
/* ---------------------------------------------------------------- an engine out (-engines: the thrust is what it is about) */
static struct { double trk, base, bank, track, beta, turn, slow, top, sink, turned; int way, swings, off; } W;
static void watch(double trk) { memset(&W, 0, sizeof W); W.trk = trk; W.base = W.top = P.h / PL_FT; W.slow = 9e9; W.turned = P.phi * PL_R2D; W.way = 1; }
static void see(void)      /* after every frame */
{
    const double bank = P.phi * PL_R2D, h = P.h / PL_FT;
    W.bank = fmax(W.bank, fabs(bank)); W.track = fmax(W.track, fabs(afs_wrap180(P.trk - W.trk))); W.beta = fmax(W.beta, fabs(P.beta));
    W.turn = fmax(W.turn, fabs(P.r * PL_R2D)); W.slow = fmin(W.slow, P.ias); W.top = fmax(W.top, h); W.sink = fmax(W.sink, W.top - h);
    if ((bank - W.turned) * W.way >= 0) W.turned = bank; else if (fabs(bank - W.turned) > 2) { W.way = -W.way; W.turned = bank; W.swings++; }     /* it rolls back by 2 deg */
    if (!A.ap1 && !A.ap2) W.off = 1;
}
static void fly(double seconds) { const double end = t + seconds; while (t < end) { frame(); see(); } }
static void bank_speeds(double vls, double gd) { PL.vls = vls; PL.gd = gd; }
/* It fails at V1 (the FMS's speeds, CONF 2, TOGA). The pilot needs 0.7 s, holds the runway with the pedals, rotates once the yaw has
 * stopped, 12 kt above V2 at the latest, and takes his feet away. hands 0: he leaves roll and yaw alone, 1: he only holds the wings level. The autopilot from 400 ft:
 * it has to climb better than the 3 % that four engines must manage with one out (14 CFR 25.121).
 * hands 2: with wind from the side (kt, + from the left); he holds the wings level from the rotation on, as one has to there. */
static void v1_cut(int load, int e, int hands, double east)
{
    static const double speed[3][4] = { { 390, 125, 130, 136 }, { 480, 132, 137, 147 }, { 560, 143, 149, 159 } };
    const double *v = speed[load]; const int outer = e == 1 || e == 4;
    double wide = 0, off = 0, on = 0, cut = 0, want = 12.5, press, hold = 0, bank = 0, turn = 0, sink = 0, beta = 0; int go = 0, up = 0, i, swings = 0;
    fresh(25, v[0], 99.1, 140, 1000, 17, 1); P.gear = 1; hold_ias = -1; takeoff_thrust = 1; stick_lag = 0;
    P.h = 5.3; P.gnd = 0; P.theta = -1 * PL_D2R; P.vn = 2; P.ve = P.vd = P.q = 0; P.ias = 0; P.ths = 4.2;     /* what the automatic take-off trim sets for this CG */
    P.wind_e = east * PL_KT;
    F.mode = A380X_FCTL_GROUND; F.blend = 0; F.airborne_s = 0;
    for (i = 0; i < 4; i++) { P.thr[i] = 1; P.fr[i] = .2; }
    autopilot = 1; lever = 45; afs_init(&A); afs_plan_clear(&PL); PL.v2 = v[3]; bank_speeds(v[3], v[3] + 66); pl_substep(&P, 1e-6); sense(1 / fps); afs_step(&A, &S, &PL); A.fcu_alt = 10000; A.sel_hdg = 0;
    while (t < 160 && !(A.ap1 && t > on + 50)) {
        const double psi = P.psi * PL_R2D, r = P.r * PL_R2D;
        if (!cut && t > 2 && P.ias > v[1]) { cut = t; fail(e, 0); }
        press = lim(-.10 * P.E - .3 * psi - .4 * r, 1);
        if (up) pedal *= exp(-1 / fps / .7); else if (!cut || t > cut + .7) pedal += (press - pedal) * fmin(1, 1 / fps / .3);
        if (cut && t > cut + 1 && P.ias > v[2] && ((fabs(r) < 1 && fabs(psi) < 2) || P.ias > v[3] + 12)) go = 1;
        if (up) want = pl_clamp(want + lim(.05 * (P.ias - v[3] - 4) + .6 * P.ax_path / PL_KT, 1) / fps, 4, 17);
        if (go) hold_attitude(want, .55); else stick_p = 0;
        stick_r = up && hands ? lim(-.03 * P.phi * PL_R2D, .5) : 0; if (fabs(stick_r) < .03) stick_r = 0;
        if (hands > 1) stick_r = hold += ((go ? lim(-.05 * P.phi * PL_R2D - .06 * P.p * PL_R2D, .8) : 0) - hold) * fmin(1, 1 / fps / .25);
        frame(); see();
        if (!up) wide = fmax(wide, fabs(P.E));
        if (!up && go && !P.on_ground) { up = 1; off = t; watch(0); }
        if (up) P.gear = S.ra < 60;
        if (up && !A.ap1 && S.ra > 400 && t > off + 5) { bank = W.bank; turn = W.turn; sink = W.sink; beta = W.beta; swings = W.swings; on = t; watch(0); event(AFS_EV_AP1); }
    }
    lever = 25;
    if (verbose) printf("V1 cut, engine %d, %.0f t, wind %+.0f kt, %s: %.0f m beside the centreline; by hand bank %.1f, turn %.1f deg/s, sideslip %.1f; autopilot: bank %.1f, track %+.1f, %+.0f ft in 50 s\n", e, v[0], east, hands ? "wings level" : "hands off",
                        wide, bank, turn, beta, W.bank, afs_wrap180(P.trk), P.h / PL_FT - W.base);
    CHECK(up && wide < (outer ? 60 : 20), "V1 cut, engine %d, %.0f t, wind %+.0f kt: lifted off %d, %.0f m beside the centreline", e, v[0], east, up, wide);
    CHECK(bank < (hands > 1 ? 10 : 8) && turn < (hands > 1 ? 2.5 : 1.7) && beta < 6 && sink < 2 && swings < 4, "V1 cut, engine %d, %.0f t, hands %d: bank %.1f, turn %.1f deg/s, sideslip %.1f, sinks %.0f ft, %d swings", e, v[0], hands, bank, turn, beta, sink, swings);
    CHECK(A.ap1 && !W.off && W.bank < 10 && fabs(afs_wrap180(P.trk)) < 15 && W.sink < 2 && W.swings < 4 && P.h / PL_FT - W.base > .03 * 50 * v[3] * PL_KT / PL_FT,
          "V1 cut, engine %d, %.0f t, hands %d, then the autopilot: on %d, bank %.1f, track %+.1f, sinks %.0f ft, %d swings, %+.0f ft", e, v[0], hands, A.ap1, W.bank, afs_wrap180(P.trk), W.sink, W.swings, P.h / PL_FT - W.base);
}
/* It fails in the climb or in level flight with the autopilot, then turns to both sides. */
static void out_en_route(int e, double mass, double ias, double alt, double flap, double climb, double vls, double gd)
{
    double bank, track, a, b;
    fresh(25, mass, 99.1, ias, alt, flap, 1); engage(ias, alt, 360); bank_speeds(vls, gd);
    if (climb > 0) { A.fcu_alt = alt + climb; event(AFS_EV_ALT_PULL); }
    fly(12); fail(e, 0); watch(0); fly(60); bank = W.bank; track = W.track;
    CHECK(A.ap1 && !W.off && bank < 10 && track < 5 && W.swings < 4 && (climb > 0 || W.sink < 30), "engine %d fails at %.0f kt, %.0f ft: autopilot %d, bank %.1f, track %.1f, %d swings, sinks %.0f ft", e, ias, alt, A.ap1, bank, track, W.swings, W.sink);
    A.sel_hdg = 50; watch(50); fly(alt > 30000 ? 110 : 60); a = afs_wrap180(S.hdg_true - 50); bank = W.bank;
    A.sel_hdg = 330; watch(330); fly(alt > 30000 ? 150 : 80); b = afs_wrap180(S.hdg_true - 330);
    if (verbose) printf("engine %d fails at %.0f kt, %.0f ft, %.0f t: track %.1f; turns: %.1f deg of bank, heading %+.1f and %+.1f, %.0f kt at the end\n", e, ias, alt, mass, track, fmax(bank, W.bank), a, b, P.ias);
    CHECK(A.ap1 && !W.off && fabs(a) < 4 && fabs(b) < 4 && fmax(bank, W.bank) < 27, "engine %d out at %.0f kt, %.0f ft, turns: autopilot %d, heading %+.1f and %+.1f, bank %.1f", e, ias, alt, A.ap1, a, b, fmax(bank, W.bank));
}
/* It fails, runs again, fails and runs again: what was held against it has to go as fast as it came. */
static void out_and_back(int e, double seconds)
{
    fresh(25, 480, 99.1, 250, 8000, 0, 1); engage(250, 8000, 360); bank_speeds(205, 224); fly(10); fail(e, 0); watch(0); fly(seconds);
    memset(P.dead, 0, sizeof P.dead); fly(6); fail(e, 0); fly(1.5); memset(P.dead, 0, sizeof P.dead); fly(40);
    if (verbose) printf("engine %d fails twice and runs again: bank %.1f, track %.1f, %d swings\n", e, W.bank, W.track, W.swings);
    CHECK(A.ap1 && !W.off && W.bank < 6 && W.track < 3 && W.swings < 5 && W.sink < 30 && fabs(P.beta) < .3, "engine %d fails twice and runs again: autopilot %d, bank %.1f, track %.1f, %d swings, sinks %.0f ft, sideslip %.1f at the end", e, A.ap1, W.bank, W.track, W.swings, W.sink, P.beta);
}
/* The localizer from the side at approach speed, where the other modes may only bank 15 deg. */
static void out_intercept(int e, double angle)
{
    double over = 0, bank = 0;
    fresh(25, 390, 99.1, 136, 3000, 32, 1); P.gear = 1; ils.on = 1; ils.runway = 1; memset(&held, 0, sizeof(held));
    P.N = -3000 * PL_FT / tan(3 * PL_D2R) - 16000; P.E = 4500; plant_trim(&P, 136, 3000 * PL_FT, 0, -angle); fail(e, 0);
    engage(136, 3000, 360 - angle); PL.v2 = 136; bank_speeds(136, 202); event(AFS_EV_APPR); event(AFS_EV_AP2);
    while (t < 260 && P.N < -9000) { frame(); over = fmax(over, -P.E); bank = fmax(bank, fabs(P.phi * PL_R2D)); }
    if (verbose) printf("engine %d out, localizer from %.0f deg: %.0f m too far, bank %.1f, then %+.1f m\n", e, angle, over, bank, P.E);
    CHECK((A.ap1 || A.ap2) && over < 100 && bank < 29 && fabs(P.E) < 10, "engine %d out, localizer from %.0f deg: %.0f m too far, bank %.1f, then %+.1f m", e, angle, over, bank, P.E);
}
/* The approach flown down to a height with the autopilot, then TOGA. after < 0: out since the approach, else so many seconds after TOGA.
 * 700 ft in the first minute: 14 CFR 25.121 asks for 2.7 %, about 400. */
static void out_go_around(int e, int lever_idle, double height, double mass, double after, double most_track)
{
    const double v = 136 + (mass - 390) * .16; double at = -1, h0 = 0, lost = 0; int out = 0;
    fresh(25, mass, 99.1, v, 3000, 32, 1); P.gear = 1; ils.on = 1; ils.runway = 1;
    P.N = -3000 * PL_FT / tan(3 * PL_D2R) - 5500; P.E = 900; plant_trim(&P, v, 3000 * PL_FT, 0, -25);
    if (after < 0) { fail(e, lever_idle); out = 1; }
    engage(v, 3000, 335); PL.v2 = v; bank_speeds(v, v + 66); event(AFS_EV_APPR); event(AFS_EV_AP2);
    while (t < 500 && !(at >= 0 && t > at + 60)) {
        if (at < 0 && P.N > -9000 && S.ra < height) { at = t; h0 = S.ra; lever = 45; flap_lever = 22; watch(P.trk); }
        if (at >= 0 && !out && t > at + after) { fail(e, lever_idle); out = 1; }
        frame(); if (at < 0) continue;
        see(); lost = fmax(lost, h0 - S.ra); if (S.vs > 500) P.gear = 0;
    }
    lever = 25;
    if (verbose) printf("go-around at %.0f ft, %.0f t, engine %d %s%s: bank %.1f, track %.1f (%+.1f after a minute), %.0f ft lost, least speed %.0f kt (VAPP %.0f), %.0f fpm\n", h0, mass, e, lever_idle ? "at idle" : "out", after < 0 ? "" : after > 0 ? " later" : " at TOGA",
                        W.bank, W.track, afs_wrap180(P.trk - W.trk), lost, W.slow, v, S.vs);
    CHECK(at >= 0 && (A.ap1 || A.ap2) && !W.off && W.bank < (mass < 360 ? 12 : 10) && W.track < most_track && W.swings < 5 && lost < 60 && W.slow > v - 6 && P.h / PL_FT - W.base > 700,
          "go-around at %.0f ft, %.0f t, engine %d %s: autopilot %d, bank %.1f, track %.1f, %d swings, %.0f ft lost, %.0f kt, %+.0f ft after a minute", h0, mass, e, lever_idle ? "at idle" : "out", A.ap1, W.bank, W.track, W.swings, lost, W.slow, P.h / PL_FT - W.base);
}
/* TOGA in the flare: the thrust needs 5 s, the wheels touch. Attitude and ailerons have to stay, or the aircraft rolls on along the
 * runway to 200 kt; with an outer engine out it turns over. e 0: all four run. wind + from the left. */
static void touched_go_around(int e, double height, double mass, double wind)
{
    const int outer = e == 1 || e == 4; const double v = 136 + (mass - 390) * .16; double at = -1, wheels = 0, nose = 0, wide = 0;
    fresh(25, mass, 99.1, v, 3000, 32, 1); P.gear = 1; ils.on = 1; ils.runway = 1; P.wind_e = wind * PL_KT;
    P.N = -3000 * PL_FT / tan(3 * PL_D2R) - 5500; P.E = 900; plant_trim(&P, v, 3000 * PL_FT, 0, -25); if (e) fail(e, 0);
    engage(v, 3000, 335); PL.v2 = v; bank_speeds(v, v + 66); event(AFS_EV_APPR); event(AFS_EV_AP2);
    while (t < 500 && !(at >= 0 && t > at + 40)) {
        if (at < 0 && P.N > -9000 && S.ra < height) { at = t; lever = 45; flap_lever = 22; watch(P.trk); }
        frame(); if (at < 0) continue;
        see(); if (S.vs > 500) P.gear = 0;
        if (P.on_ground) { wheels += 1 / fps; nose = fmax(nose, P.theta * PL_R2D); }
        if (S.ra < 30) wide = fmax(wide, fabs(P.E));
    }
    lever = 25;
    if (verbose) printf("go-around from %.0f ft, %.0f t, engine %d out, wind %+.0f kt: wheels on the runway for %.1f s, pitch %.1f there, %.0f m beside the centreline; bank %.1f, track %.1f, %d swings, %+.0f ft\n",
                        height, mass, e, wind, wheels, nose, wide, W.bank, W.track, W.swings, P.h / PL_FT - W.base);
    CHECK(P.touched && wheels < 7 && nose < 10.5 && wide < 20, "go-around from %.0f ft, %.0f t, engine %d out, wind %+.0f kt: touched %d, for %.1f s, pitch %.1f, %.0f m beside the centreline", height, mass, e, wind, P.touched, wheels, nose, wide);
    CHECK((A.ap1 || A.ap2) && !W.off && W.bank < (outer ? 10 : 7) && W.track < (outer ? 16 : 4) && W.swings < 5 && P.h / PL_FT - W.base > 500,
          "go-around from %.0f ft, %.0f t, engine %d out, wind %+.0f kt: autopilot %d, bank %.1f, track %.1f, %d swings, %+.0f ft", height, mass, e, wind, A.ap1, W.bank, W.track, W.swings, P.h / PL_FT - W.base);
}
/* Both engines of one side. With speed the autopilot flies it. At VAPP and TOGA nobody can: it has to let go early enough for the pilot,
 * who takes the thrust away, lowers the nose and levels the wings. */
static void two_out(int e)
{
    double h0, hand = 0, low = 9e9, trk; int off = 0;
    fresh(25, 390, 99.1, 220, 1500, 0, 1); engage(220, 1500, 360); bank_speeds(186, 202); fly(10); fail(e, 0); watch(0); fly(60);
    CHECK(A.ap1 && !W.off && W.bank < 10 && W.track < 10 && W.swings < 5 && W.sink < 60, "engines %d fail at 220 kt: autopilot %d, bank %.1f, track %.1f, %d swings, sinks %.0f ft", e, A.ap1, W.bank, W.track, W.swings, W.sink);
    if (verbose) printf("engines %d fail at 220 kt, 1500 ft: bank %.1f, track %.1f, sinks %.0f ft, %.0f kt\n", e, W.bank, W.track, W.sink, P.ias);
    fresh(25, 390, 99.1, 136, 1500, 32, 1); P.gear = 1; engage(136, 1500, 360); PL.v2 = 136; bank_speeds(136, 202); fly(5);
    lever = 45; flap_lever = 22; fail(e, 0); watch(0); h0 = P.h / PL_FT;
    while (t < 80 && !(off && t > hand + 40)) {
        if (!off && !A.ap1) { off = 1; hand = t; autopilot = 0; hold_ias = -1; stick_lag = 0; watch(P.trk); }
        if (off && t > hand + 1) {      /* he needs a second */
            int i;
            for (i = 0; i < 4; i++) P.thr[i] = P.ias < 185 ? .35 : .6;
            hold_attitude(P.ias < 185 ? -1 : 5, .5); stick_r = lim(-.04 * P.phi * PL_R2D, 1); if (fabs(stick_r) < .03) stick_r = 0;
        }
        frame(); see(); if (off) low = fmin(low, P.h / PL_FT - h0);
    }
    lever = 25; trk = P.phi * PL_R2D;
    if (verbose) printf("engines %d fail at 136 kt, then TOGA: the autopilot lets go after %.1f s, the pilot loses %.0f ft, bank up to %.1f, %+.1f at the end, %.0f kt\n", e, hand - 5, -low, W.bank, trk, P.ias);
    CHECK(off && hand < 12 && W.bank < 60 && fabs(trk) < 5 && low > -1400, "engines %d fail at 136 kt, then TOGA: autopilot off %d after %.1f s, bank %.1f, then %.1f, %.0f ft", e, off, hand - 5, W.bank, trk, low);
}
/* Levers at idle in level flight until alpha floor: the speed that is left and the height that is lost. */
static void alpha_floor(double mass, double alt)
{
    double low = 9e9, slow = 9e9, at = -1, h0 = 0, full = 0;
    fresh(25, mass, 99.1, 220, alt, 0, 1); engage(220, alt, 360); run(5, 0, 0); event(AFS_EV_AP_INSTINCTIVE); lever = 0;
    while (t < 500 && !(at >= 0 && t > at + 25)) {
        stick_p = P.ias > 190 && at < 0 ? 0 : 1;
        frame();
        if (at < 0 && A.afloor) { at = t; h0 = P.h / PL_FT; }
        if (at < 0) continue;
        low = fmin(low, P.h / PL_FT - h0); slow = fmin(slow, P.ias);
        if (!full && P.fr[1] > .9) full = t - at;
    }
    lever = 25;
    if (verbose) printf("alpha floor, %.0f t at %.0f ft: least speed %.0f kt, lowest %+.0f ft, 90 %% thrust after %.1f s\n", mass, alt, slow, low, full);
    CHECK(at >= 0 && full > 0 && full < 8.5 && low > -60 && slow > 120, "alpha floor, %.0f t: %.0f kt, %.0f ft, 90 %% thrust after %.1f s", mass, slow, low, full);
}
int main(int argc, char **argv)
{
    static const Landing landing[] = {
        /* fps mass  cg    north east turb side  offset angle slope rwy seed  fpm  m    m  antenna; own localizer; brake */
        { 25, 390, 99.1,    0,    0, 0,   900,   0, 0,    0,   1, 1, 240, 1.0,  2, 0, 0, 0 },
        { 15, 390, 99.1,    0,    0, 0,  -900,   0, 0,    0,   1, 1, 260, 1.0,  2, 0, 0, 0 },
        { 60, 330, 99.1,    0,    0, 0,   900,   0, 0,    0,   1, 1, 260, 1.0,  2, 0, 0, 0 },
        { 25, 500, 97.0,    0,    0, 0,   900,   0, 0,    0,   1, 1, 260, 1.0,  2, 0, 0, 0 },
        { 25, 390, 99.1,    0,   25, 0,   900,   0, 0,    0,   1, 1, 280, 2.0,  9, 0, 0, 0 },
        { 25, 390, 99.1,    0,  -25, 0,   900,   0, 0,    0,   1, 1, 280, 2.0,  9, 0, 0, 0 },
        { 25, 330, 99.1,    0,   30, 0,  -900,   0, 0,    0,   1, 1, 280, 3.0, 10, 0, 0, 0 },
        { 20, 480, 99.1,    0,  -30, 0,   900,   0, 0,    0,   1, 1, 280, 3.0, 10, 0, 0, 0 },
        { 25, 390, 99.1,  -10,    0, 0,   900,   0, 0,    0,   1, 1, 280, 1.0,  2, 0, 0, 0 },
        { 25, 390, 99.1,   25,    0, 0,   900,   0, 0,    0,   1, 1, 280, 1.0,  2, 0, 0, 0 },
        { 25, 390, 99.1,    0,    0, 0,   900,   0, 0,    1.0, 1, 1, 300, 1.0,  2, 0, 0, 0 },
        { 25, 390, 99.1,    0,    0, 0,   900,   0, 0,   -1.0, 1, 1, 300, 1.0,  2, 0, 0, 0 },
        { 25, 390, 99.1,    0,    0, 0,   900,   8, .18,  0,   1, 1, 240, 1.0,  2, 0, 0, 0 },   /* a localizer beside the runway (WMKK 32R) */
        { 25, 390, 99.1,    0,    0, 0,   900,   4, 0,    0,   0, 1, 240, 6.0,  7, 0, 0, 0 },   /* no runway data: the beam alone */
        { 25, 390, 99.1,    0,    0, 0,   900,  99, 1.45, 0,   1, 1, 260, 3.0,  4, 0, 0, 0 },   /* offset localizers: VTSP 27 */
        { 25, 390, 99.1,    0,    0, 0,   900, 163, 2.4,  0,   1, 1, 260, 5.0,  6, 0, 0, 0 },   /* KDTW 22R, KJFK 22R */
        { 25, 390, 99.1,    0,    0, 0,  -900, 176, 2.58, 0,   1, 1, 260, 6.0,  7, 0, 0, 0 },   /* KDTW 04L */
        /* with the real place of the antenna, the beam is 40 to 85 m beside the runway at the touchdown */
        { 25, 390, 99.1,    0,    0, 0,   900, 121, 1.45, 0,   1, 1, 260, 3.0,  6, 2749, 1, 0 },   /* VTSP 27 */
        { 25, 390, 99.1,    0,   10, 0,   900,-123,-1.76, 0,   1, 1, 260, 3.0,  6, 2127, 1, 0 },   /* ENDU 28 */
        { 25, 390, 99.1,    0,    0, 0,  -900,  62,-.16,  0,   1, 1, 260, 3.0,  6, 3933, 1, 0 },   /* HLLS 13 */
        { 25, 390, 99.1,    0,  -10, 0,   900,-185,-3.16, 0,   1, 1, 260, 5.0,  8, 2249, 1, 0 },   /* ZYTL 10 */
        /* a long roll-out: the flight plan is gone 30 s after the touchdown, at 60 kt */
        { 25, 390, 99.1,    0,    0, 0,   900,-180,-2.38, 0,   1, 1, 260, 5.0,  6, 3358, 1, .1 },   /* KDTW 22R */
        { 25, 390, 99.1,    0,   10, 0,   900,-131, .10,  0,   1, 1, 260, 5.0,  8, 3161, 1, .1 },   /* LFMN 04R */
        /* a parallel runway's localizer, tuned by hand (UBBN, 115 m): the AP follows that beam, not the flight plan's runway */
        { 25, 390, 99.1,    0,    0, 0,   900, 115, 0,    0,   1, 1, 240, 1.0,  2, 0, -1, 0 },
        { 25, 390, 99.1,    0,    0, 0,  -900, -90, 0,    0,   1, 1, 240, 1.0,  2, 0, -1, 0 },
        { 25, 390, 99.1,    5,   10, 1.0, 900,   0, 0,    0,   1, 2, 420, 9.0, 12, 0, 0, 0 },
        { 25, 390, 99.1,    5,   10, 1.0, 900,   0, 0,    0,   1, 3, 420, 9.0, 12, 0, 0, 0 },
        { 15, 450, 99.1,   10,  -10, 1.0, 900,   0, 0,    0,   1, 4, 450, 9.0, 12, 0, 0, 0 },
    };
    static const struct { int out; double below; Landing l; } out_landing[] = {     /* an engine out since the approach, or from that height on */
        { 1, 9999, { 25, 390, 99.1, 0,   0, 0,    900, 0, 0, 0, 1, 1, 280, 1.5,  4, 0, 0, 0 } },
        { 2, 9999, { 25, 390, 99.1, 0,   0, 0,   -900, 0, 0, 0, 1, 1, 280, 1.5,  4, 0, 0, 0 } },
        { 3, 9999, { 25, 390, 99.1, 0,   0, 0,    900, 0, 0, 0, 1, 1, 280, 1.5,  4, 0, 0, 0 } },
        { 4, 9999, { 25, 390, 99.1, 0,   0, 0,   -900, 0, 0, 0, 1, 1, 280, 1.5,  4, 0, 0, 0 } },
        { 1, 9999, { 25, 390, 99.1, 0,  20, 0,    900, 0, 0, 0, 1, 1, 280, 3.0,  9, 0, 0, 0 } },
        { 1, 9999, { 25, 390, 99.1, 0, -20, 0,    900, 0, 0, 0, 1, 1, 280, 3.0,  9, 0, 0, 0 } },
        { 4, 9999, { 25, 390, 99.1, 5,  10, 1.0,  900, 0, 0, 0, 1, 2, 420, 9.0, 12, 0, 0, 0 } },
        { 1,  400, { 25, 330, 99.1, 0,   0, 0,    900, 0, 0, 0, 1, 1, 280, 1.5,  4, 0, 0, 0 } },
        { 4,   60, { 25, 390, 99.1, 0,   0, 0,    900, 0, 0, 0, 1, 1, 280, 4.0,  5, 0, 0, 0 } },
        { 1, 9999, { 25, 390, 99.1, 0,  20, 0,    900, 0, 0, 0, 1, 1, 280, 3.0, 10, 0, 0, .12 } },
        { 1,  100, { 25, 390, 99.1, 0,  30, 0,    900, 0, 0, 0, 1, 1, 280, 6.0, 18, 0, 0, .12 } },
        { 4,  100, { 25, 390, 99.1, 0,  30, 0,    900, 0, 0, 0, 1, 1, 280, 6.0, 18, 0, 0, .12 } },
        { 2,   20, { 25, 390, 99.1, 0, -30, 0,    900, 0, 0, 0, 1, 1, 280, 3.0, 18, 0, 0, .12 } },
    };
    unsigned k;
    int e, i;
    if (argc > 1 && !strcmp(argv[1], "-measured")) { measured = 1; --argc; ++argv; }
    if (argc > 1 && !strcmp(argv[1], "-engines")) { engines = 1; --argc; ++argv; }
    verbose = argc > 1 && !strcmp(argv[1], "-v");
    if (argc > 1 && !strcmp(argv[1], "-ils")) {   /* from stdin: name, antenna past the threshold (m), beside the centreline (m, + right), beam - runway (deg) */
        char name[64]; Landing l = { 25, 390, 99.1, 0, 0, 0, 900, 0, 0, 0, 1, 1, 300, 5, 10, 0, 1, 0 };
        while (scanf("%63s %lf %lf %lf", name, &l.loc_n, &l.loc_offset, &l.loc_angle) == 4) {
            const int before = failures;
            l.side = l.loc_offset > 0 ? 900 : -900;
            autoland(&l, 0, 0);
            printf("%s %s touchdown %+.1f m, %.0f fpm\n", failures == before ? "ok " : "BAD", name, P.td_lat, P.td_vs);
        }
        return failures != 0;
    }
    by_hand(430, 99.1, 250, 10000, 0);
    by_hand(390, 99.1, 145, 3000, 32);
    by_hand(390, 96.5, 190, 5000, 0);
    hand_over(.19, 600); hand_over(.5, 1400); disconnect_in_flare(20); disconnect_in_flare(8);
    touch_and_go(150, 9); touch_and_go(0, 9);
    take_off(25, 380, 99.1, .55, 1, 0); take_off(25, 450, 96.5, .55, 2, 0); take_off(25, 560, 99.1, .9, 3, 0); take_off(15, 450, 99.1, .55, 1, 1.5);
    land_by_hand(390, 25); land_by_hand(330, 60);
    cruise(25, 430, 290, 12000, 0); cruise(15, 430, 250, 6000, 0); cruise(25, 430, 270, 31000, 0); cruise(20, 430, 290, 12000, 1.5);
    accelerated(60, 2, 290, 12000, 0); accelerated(20, 4, 290, 12000, 1); accelerated(20, 8, 262, 35000, 0); accelerated(60, 16, 262, 35000, 0);
    accelerated(20, 16, 290, 12000, 0); accelerated(20, 16, 290, 12000, 1); accelerated(15, 16, 290, 12000, 0); accelerated(15, 16, 262, 35000, 0); accelerated(13.5, 16, 290, 12000, 1);
    for (k = 0; k < sizeof landing / sizeof landing[0]; ++k) autoland(&landing[k], 0, 0);
    if (engines) {
        go_around(200, 390, 0, 0, 1, 0); go_around(100, 390, 0, 0, 1, 0); go_around(50, 390, 0, 0, 1, 0);
        go_around(100, 330, 0, 0, 1, 0); go_around(100, 480, 0, 0, 1, 0);
        go_around(100, 390, 25, 0, 1, 0); go_around(100, 390, 10, 1.5, 2, 0); go_around(100, 390, 10, 1.5, 3, 0);
        go_around(100, 390, 0, 0, 1, .5); go_around(100, 390, 0, 0, 1, 1.5); go_around(100, 480, 0, 0, 1, 3);
        alpha_floor(430, 10000); alpha_floor(380, 25000);
        for (i = 0; i < 3; ++i) for (e = 1; e <= 4; ++e) { v1_cut(i, e, 0, 0); v1_cut(i, e, 1, 0); if (e == 1) { v1_cut(i, e, 2, 20); v1_cut(i, e, 2, -20); } }
        for (e = 1; e <= 4; ++e) {
            static const double height[4] = { 50, 100, 200, 1000 };
            out_en_route(e, 480, 250, 8000, 0, 6000, 205, 224); out_en_route(e, 430, 270, 31000, 0, 0, 195, 212);
            for (i = 0; i < 4; ++i) out_go_around(e, 0, height[i], 390, -1, 10);
            out_go_around(e, 1, 100, 390, -1, 10); out_go_around(e, 0, 200, 390, 0, 15); out_go_around(e, 0, 200, 390, 6, 12);
        }
        out_go_around(1, 0, 100, 330, -1, 22); out_go_around(4, 0, 100, 480, -1, 8);
        for (e = 1; e <= 4; ++e) { out_and_back(e, e * 5); out_intercept(e, 30 + 10 * e); }
        for (e = 1; e <= 4; e += 3) { reading = 0; out_go_around(e, 0, 200, 390, 2, 12); reading = -1; out_go_around(e, 0, 200, 390, 2, 12); reading = NAN; out_go_around(e, 0, 200, 390, 2, 12); reading = 1; }
        for (e = 0; e <= 4; ++e) { touched_go_around(e, 12, 390, 0); touched_go_around(e, 12, 390, 25); touched_go_around(e, 12, 480, -25); touched_go_around(e, 6, 390, e % 2 ? 15 : -15); }
        two_out(12); two_out(43);
        for (k = 0; k < sizeof out_landing / sizeof out_landing[0]; ++k) autoland(&out_landing[k].l, out_landing[k].out, out_landing[k].below);
    }
    if (failures) { printf("flight bench: %d of %d checks failed\n", failures, checks); return 1; }
    printf("flight bench%s%s: %d checks passed (by hand, take-off, cruise modes, %u automatic landings%s)\n", measured ? ", airframe as measured in the simulator" : "",
           engines ? ", X-Plane's engines at our pace" : "", checks, (unsigned)(sizeof landing / sizeof landing[0]), engines ? ", go-arounds, alpha floor, engines out" : "");
    return 0;
}
