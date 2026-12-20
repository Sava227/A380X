/* SPDX-License-Identifier: GPL-3.0-or-later
 * The flight-control law (native/avionics/a380x_fctl.h, a380x_law.h) and the autopilot (afs_*.c) together on a strip
 * model of the aircraft (bench_airframe.h) at the frame rates of a real simulator: take-off and flying by hand,
 * cruise modes, manual and automatic landings in wind and turbulence. Every case has limits.
 *
 * It is not X-Plane's flight model: it shows that the two fit together and keeps later changes honest. The numbers of
 * a real flight come from the flight recorder (Output/A380X-XP12_flight_data.bin, tools/read_flight_data.py).
 *
 *   flight_bench        run the cases
 *   flight_bench -v     print every result */
#include <stdio.h>
#include <stdlib.h>
#include "a380x_fctl.h"
#include "bench_airframe.h"
#include "afs_core.h"

static int checks, failures, verbose;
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
static struct { int on; double loc_offset, loc_angle, loc_n; int runway, ls, plan_gone; } ils;
static AfsRunway held;

static double lim(double v, double a) { return v < -a ? -a : v > a ? a : v; }
static double noise(void) { return rand() / (double)RAND_MAX * 2 - 1; }
static int flap_index(void) { return P.flap_deg > 30 ? 4 : P.flap_deg > 20 ? 3 : P.flap_deg > 10 ? 2 : P.slat > .5 ? 1 : 0; }

static void fresh(double rate, double mass_t, double cg_ft, double ias, double alt_ft, double flap, unsigned seed)
{
    srand(seed); fps = rate; t = 0;
    memset(&P, 0, sizeof P); memset(&F, 0, sizeof F); memset(&ils, 0, sizeof ils);
    plant_init(&P);
    fuel = .4 * (mass_t - 280) * 1000;
    plant_load(&P, mass_t * 1000, fuel);
    P.cg_z_ft = cg_ft; P.ail_rat2 = .45; P.seed = seed * 7919u + 1u;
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
    for (i = 0; i < 4; i++) { S.eng_running[i] = 1; S.tla[i] = lever; S.lever_thr[i] = lever > 40 ? 1 : .88; S.thr_use[i] = P.thr[i]; }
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
    const double dt = 1 / fps * (1 + .25 * noise());
    int i;
    sense(dt);
    if (autopilot) { afs_step(&A, &S, &PL); (void)afs_take_log(&A, lines, AFS_LOG_MAX); }
    memset(&in, 0, sizeof in);
    in.dt = in.rotation_dt = dt; in.rotation_clock_valid = in.enabled = in.powered = in.adr_valid = in.ir_valid = in.gear_contacts_valid = 1;
    in.on_ground = P.on_ground; in.main_on_ground = P.main_gnd; in.nose_on_ground = P.nose_gnd; in.takeoff_power = in.go_around_power = takeoff_thrust;
    if (autopilot && A.out.ap_controls) {
        in.afs = 1; in.afs_nz = A.out.law_nz; in.afs_nz_rate = A.out.law_nz_rate; in.afs_bank = A.out.law_bank;
        in.afs_roll_rate = A.out.law_roll_rate; in.afs_roll_acc = A.out.law_roll_acc; in.afs_align = A.out.law_align; in.afs_beta = A.out.law_beta;
        in.afs_flare = A.out.law_flare; in.afs_derotate = A.out.law_derotate; in.afs_yaw = A.out.yaw_controls && P.on_ground; in.afs_pedals = A.out.pedals;
    } else { in.stick_pitch = stick_p; in.stick_roll = stick_r; in.pedals = pedal; }
    in.ias_kt = P.ias; in.tas_kt = P.tas; in.gs_kt = P.gs; in.mach = P.mach; in.vs_fpm = S.vs; in.pitch_deg = S.pitch; in.roll_deg = S.roll;
    in.alpha_deg = P.alpha; in.q_dps = S.q; in.p_dps = S.p; in.r_dps = S.r; in.nz = P.nz; in.yaw_channel_valid = 1; in.beta_deg = -P.beta;
    in.ra_valid = 1; in.ra_ft = S.ra; in.flap_index = flap_index(); in.mass_kg = P.mass; in.fuel_kg = fuel; in.gear_moment_nm = P.gear_M;
    in.surfaces_valid = 1; in.elevator_deg = P.de; in.aileron_deg = P.da; in.rudder_deg = P.dr;
    a380x_fctl_step(&F, &in, &O);
    P.o_elev = O.pitch; P.o_ail = O.roll; P.o_rud = O.yaw;
    if (O.auto_trim) P.ths = pl_clamp(P.ths + O.trim_rate_deg_s * dt, -10, 10);
    if (O.steering) P.nose_steer_deg = O.nose_deg;
    P.flap_deg += lim(flap_lever - P.flap_deg, dt); if (P.flap_deg > 1) P.slat = 1;
    P.spoiler += lim(brake_lever - P.spoiler, .4 * dt);
    if (autopilot) { for (i = 0; i < 4; i++) if (A.out.athr_controls) P.thr[i] = A.out.throttle[i]; else if (lever > 40) P.thr[i] = 1; }
    else if (hold_ias > 0) for (i = 0; i < 4; i++) P.thr[i] = pl_clamp(P.thr[i] + (.02 * (hold_ias - P.ias) - .10 * P.ax_path / PL_KT) * dt, 0, .9);
    {
        double rate = (P.o_elev * 30 - seen.last) / dt;
        seen.last = P.o_elev * 30; seen.elevator = fmax(seen.elevator, fabs(rate));
        if (fabs(rate) > 2) { if (rate * seen.last_rate < 0) seen.reversals++; seen.last_rate = rate; }
    }
    plant_frame(&P, dt); t += dt;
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
    CHECK(seen.pitch_h < 14.5 && seen.nzl > (turb > 0 ? .75 : .95) && seen.nzh < (turb > 0 ? 1.5 : 1.3) && seen.ql > -1, "after lift-off %.0f t: pitch %.1f, %.2f..%.2f g, q %.1f", mass, seen.pitch_h, seen.nzl, seen.nzh, seen.ql);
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
    autopilot = 1; afs_init(&A); afs_plan_clear(&PL);
    pl_substep(&P, 1e-6); sense(1 / fps); afs_step(&A, &S, &PL);
    A.sel_spd = ias; A.sel_hdg = hdg; A.fcu_alt = alt; A.spd_managed = 0;
    event(AFS_EV_ATHR); event(AFS_EV_AP1); event(AFS_EV_HDG_PULL); event(AFS_EV_ALT_HOLD);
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
typedef struct { double fps, mass, cg, north, east, turb, side, loc_offset, loc_angle, slope; int runway; unsigned seed; double sink, lateral, rollout, loc_n; int ls; double brake; } Landing;
static double light_s;             /* AUTOLAND light */
static void autoland(const Landing *l)
{
    double v = 136 + (l->mass - 390) * .16 + (l->turb > 0 || l->north < 0 ? 5 : 0), down = 0, wide = 0, sink = 0, line = l->ls < 0 ? l->loc_offset : 0; int was;
    fresh(l->fps, l->mass, l->cg, v, 3000, 32, l->seed); P.gear = 1; P.turb = l->turb; P.wind_n = l->north * PL_KT; P.wind_e = l->east * PL_KT;
    ils.plan_gone = 0; memset(&held, 0, sizeof(held));
    ils.on = 1; ils.loc_offset = l->loc_offset; ils.loc_angle = l->loc_angle; ils.loc_n = l->loc_n; ils.runway = l->runway; ils.ls = l->ls;
    P.N = -3000 * PL_FT / tan(3 * PL_D2R) - 5500; P.E = l->side + l->loc_offset + (P.N - (l->loc_n > 0 ? l->loc_n : LOC_N)) * tan(l->loc_angle * PL_D2R); plant_trim(&P, v, 3000 * PL_FT, 0, l->side > 0 ? -25 : 25);
    engage(v, 3000, l->side > 0 ? 335 : 25); event(AFS_EV_APPR); event(AFS_EV_AP2);
    light_s = 0;
    while (t < 500 && !(P.touched && P.gs < 40)) {
        light_s += A.autoland_light / fps;
        P.gnd = P.N > 0 ? l->slope / 100 * pl_clamp(P.N, 0, 3600) : 0;
        ils.plan_gone = P.touched && t > down + 30;   /* the FMS clears its plan then (phase DONE) */
        was = P.touched; frame();
        if (P.touched) { if (!was) { down = t; sink = -P.td_vs + l->slope / 100 * P.gs * PL_KT / PL_FT * 60; look(); } P.gnd_spoiler = fmin(1, P.gnd_spoiler + 1 / fps); P.mu_brake = t > down + 3 ? (l->brake > 0 ? l->brake : .2) : 0; wide = fmax(wide, fabs(P.E - line)); }
    }
    if (verbose) printf("autoland %.0f fps %.0f t wind %+.0f/%+.0f gusts %.1f: %.0f fpm, %+.1f m, %.0f m, pitch %.1f, bank %+.1f, roll-out %.1f m, nose %.1f deg/s\n",
                        l->fps, l->mass, l->north, l->east, l->turb, -sink, P.td_lat, P.td_n, P.td_pitch, P.td_bank, wide, seen.ql);
    CHECK(P.touched, "no touchdown");
    CHECK(sink < l->sink && sink > 20 && fabs(P.td_lat - line) < l->lateral && P.td_n > 250 && P.td_n < 1100 && P.td_pitch < 11 && fabs(P.td_bank) < 5,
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
    unsigned k;
    verbose = argc > 1 && !strcmp(argv[1], "-v");
    if (argc > 1 && !strcmp(argv[1], "-ils")) {   /* from stdin: name, antenna past the threshold (m), beside the centreline (m, + right), beam - runway (deg) */
        char name[64]; Landing l = { 25, 390, 99.1, 0, 0, 0, 900, 0, 0, 0, 1, 1, 300, 5, 10, 0, 1, 0 };
        while (scanf("%63s %lf %lf %lf", name, &l.loc_n, &l.loc_offset, &l.loc_angle) == 4) {
            const int before = failures;
            l.side = l.loc_offset > 0 ? 900 : -900;
            autoland(&l);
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
    for (k = 0; k < sizeof landing / sizeof landing[0]; ++k) autoland(&landing[k]);
    if (failures) { printf("flight bench: %d of %d checks failed\n", failures, checks); return 1; }
    printf("flight bench: %d checks passed (by hand, take-off, cruise modes, %u automatic landings)\n", checks, (unsigned)(sizeof landing / sizeof landing[0]));
    return 0;
}
