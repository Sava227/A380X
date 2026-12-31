/* SPDX-License-Identifier: GPL-3.0-or-later
 * X-Plane adapter of the A380 flight-control laws and steering (core: a380x_fctl.h,
 * docs/FLIGHT_CONTROLS.md).
 *
 * Flight laws. The pilot's yoke ratios (sim/joystick/yoke_*_ratio: joystick, mouse or keyboard, as
 * X-Plane reads them) are the sidestick. The law's surface orders reach X-Plane's flight model
 * through the artificial-stability channel: sim/operation/override/override_artstab with
 * sim/joystick/artstab_*_ratio = order - pilot input, so X-Plane's sums (sim/joystick/FC_*) = yoke + artstab = the
 * law's order and no pilot input path is taken away. This needs an aircraft file without X-Plane's own Airbus law;
 * whether X-Plane follows is checked in every frame (fctl_check_way).
 *
 * The autopilot. A380XAFS publishes a load factor, a bank angle and a sideslip (a380x/afs/wire/state, law_*);
 * this law flies them, and the sidestick and the pedals in the cockpit do not move (ATA 22 p.4).
 * a380x/xp12/fbw/afs_orders = 1 tells A380XAFS that it may. Without A380XAFS the AP of this plugin keeps its own path
 * (override_joystick_pitch/roll, a380x_fcu_adapter.inc): the corrections are then zero and the law tracks it.
 * Auto-trim moves sim/cockpit2/controls/elevator_trim within the installed ACF's stabiliser range; A380XTrim's own
 * auto-trim covers that second AP (a380x/xp12/fcu/servo_active) and its manual trim follows a380x/xp12/fbw/normal_law.
 *
 * Tuning: every gain of a380x_law.h is a writable dataref a380x/xp12/fbw/gain/<name>; a380x_flight_rec.inc records
 * the flight.
 *
 * Steering. sim/operation/override/override_wheel_steer with sim/flightmodel2/gear/tire_steer_command_deg
 * on the nose gear (most forward gear) and the body gears (inboard main gears, behind the wing gears). X-Plane turns
 * the wheels to the command; what is written into tire_steer_actual_deg it takes back before the tyres roll.
 * The tiller: a hardware axis assigned to X-Plane's "Nosewheel tiller" (joy_mapped_axis_value[37]) or
 * the held commands a380x/xp12/steering/tiller_left / tiller_right; with the flyPad setting "Separate Tiller
 * from Rudder Inputs" they alone give the large angles. While the flyPad's tug is attached (a380x/xp12/pushback/
 * nw_strg_disc) the nose wheels follow the tug (pushback/steer_deg). Stands down while BetterPushback
 * is connected (bp/connected, bp/started) or another plugin owns the steering override.
 *
 * A.FLOOR: the law's α floor reaches the A/THR through fctl_link (a380x_fcu_thrust.inc); the speed
 * brake retraction uses the high-AoA protection (SPB_ALPHA_PROTECTION).
 *
 * Unity-build include of a380x_avionics.c after a380x_fcu_adapter.inc, a380x_pfd_inputs.inc and
 * a380x_flaps.inc.
 */
#include "a380x_wasm_stub.h"   /* a380x/wasm/owns: no-ops when built without the plugin (adapter tests) */
#include "a380x_elec_power.h"
#include "a380x_fctl.h"
#include "../afs/a380x_motion.h"
#include "a380x_efb.h"
#include "XPLMScenery.h"
#include "XPLMPlanes.h"
#ifndef A380X_HAVE_XPAP   /* built without the FCU adapter (unit tests): no X-Plane AP bridge */
__attribute__((unused)) static int xpap_servos_active(void) { return 0; }
#endif

#ifndef A380X_AFS_LINK_INC   /* built without the link to A380XAFS */
#include "../afs/a380x_afs_wire.h"
static int afsl_active(void) { return 0; }
static const A380XAfsStateWire *afsl_state(void) { static A380XAfsStateWire none; return &none; }
#endif
#include "a380x_flight_rec.inc"

#define FCTL_NAME(suffix) "a380x/xp12/fbw/" suffix
#define STEER_NAME(suffix) "a380x/xp12/steering/" suffix
#define FCTL_JOY_TILLER 37   /* X-Plane joy_use_tiller */

enum { FCTLR_YOKE_P, FCTLR_YOKE_R, FCTLR_YOKE_H, FCTLR_ART_P, FCTLR_ART_R, FCTLR_ART_H, FCTLR_OVR_ART, FCTLR_OVR_STEER, FCTLR_STEER,
       FCTLR_JOY_AVAIL, FCTLR_JOY_VALUE, FCTLR_IAS, FCTLR_TAS, FCTLR_GS, FCTLR_MACH, FCTLR_VS, FCTLR_THETA, FCTLR_PHI, FCTLR_ALPHA,
       FCTLR_Q, FCTLR_P, FCTLR_R, FCTLR_NZ, FCTLR_ON_GROUND, FCTLR_PAUSED, FCTLR_REPLAY, FCTLR_TRIM, FCTLR_TRIM_UP, FCTLR_TRIM_DN,
       FCTLR_GEAR_X, FCTLR_GEAR_Z, FCTLR_GEAR_TYPE, FCTLR_VMO, FCTLR_MMO, FCTLR_FLIGHT_TIME, FCTLR_FC_P, FCTLR_FC_P_RIGHT, FCTLR_FO_P, FCTLR_OVR_SURF, FCTLR_OVR_ALL,
       FCTLR_TAIL_X, FCTLR_TAIL_Y, FCTLR_TAIL_Z, FCTLR_TAIL_HDG, FCTLR_CONTACTS, FCTLR_BETA, FCTLR_FO_H, FCTLR_FC_H, FCTLR_AUTO_TRIM_EQ, FCTLR_XP_DIRECT,
       FCTLR_MASS, FCTLR_FUEL, FCTLR_GEAR_M, FCTLR_ELEVATOR, FCTLR_AILERON, FCTLR_RUDDER, FCTLR_LOC_DEV, FCTLR_GS_DEV,
       FCTLR_STEER_CMD, FCTLR_FC_R, FCTLR_FC_R_RIGHT, FCTLR_TRUE_THETA, FCTLR_TRUE_PHI, FCTLR_VX, FCTLR_VY, FCTLR_VZ, FCTLR_COUNT };
static const char *const fctl_raw_names[FCTLR_COUNT] = {
    "sim/joystick/yoke_pitch_ratio", "sim/joystick/yoke_roll_ratio", "sim/joystick/yoke_heading_ratio",
    "sim/joystick/artstab_pitch_ratio", "sim/joystick/artstab_roll_ratio", "sim/joystick/artstab_heading_ratio",
    "sim/operation/override/override_artstab", "sim/operation/override/override_wheel_steer",
    "sim/flightmodel2/gear/tire_steer_actual_deg",
    "sim/joystick/joy_mapped_axis_avail", "sim/joystick/joy_mapped_axis_value",
    "sim/flightmodel/position/indicated_airspeed", "sim/flightmodel/position/true_airspeed",
    "sim/flightmodel/position/groundspeed", "sim/flightmodel/misc/machno", "sim/flightmodel/position/vh_ind_fpm",
    "sim/flightmodel/position/theta", "sim/flightmodel/position/phi", "sim/flightmodel/position/alpha",
    "sim/flightmodel/position/Q", "sim/flightmodel/position/P", "sim/flightmodel/position/R",
    "sim/flightmodel/forces/g_nrml", "sim/flightmodel/failures/onground_any",
    "sim/time/paused", "sim/time/is_in_replay", "sim/cockpit2/controls/elevator_trim",
    "sim/aircraft/controls/acf_hstb_trim_up", "sim/aircraft/controls/acf_hstb_trim_dn",
    "sim/aircraft/parts/acf_gear_xnodef", "sim/aircraft/parts/acf_gear_znodef", "sim/aircraft/parts/acf_gear_type",
    "sim/aircraft/view/acf_Vno", "sim/aircraft/view/acf_Mmo",
    "sim/time/total_flight_time_sec",
    "sim/joystick/FC_ptch", "sim/joystick/FC_ptch_rgt", "sim/joystick/yoke_pitch_ratio_copilot",
    "sim/operation/override/override_control_surfaces", "sim/operation/override/override_flightcontrol",
    "sim/flightmodel/position/local_x", "sim/flightmodel/position/local_y", "sim/flightmodel/position/local_z",
    "sim/flightmodel/position/psi", "sim/flightmodel2/gear/on_ground",
    "sim/flightmodel/position/beta", "sim/joystick/yoke_heading_ratio_copilot", "sim/joystick/FC_hdng",
    "sim/aircraft/overflow/acf_auto_trimEQ", "sim/operation/failures/rel_airbus_direct",
    "sim/flightmodel/weight/m_total", "sim/flightmodel/weight/m_fuel_total", "sim/flightmodel/forces/M_gear",
    "sim/flightmodel2/wing/elevator1_deg", "sim/flightmodel2/wing/aileron1_deg", "sim/flightmodel2/wing/rudder1_deg",
    "sim/cockpit2/radios/indicators/nav1_hdef_dots_pilot", "sim/cockpit2/radios/indicators/nav1_vdef_dots_pilot",
    "sim/flightmodel2/gear/tire_steer_command_deg", "sim/joystick/FC_roll", "sim/joystick/FC_roll_rgt",
    "sim/flightmodel/position/true_theta", "sim/flightmodel/position/true_phi",
    "sim/flightmodel/position/local_vx", "sim/flightmodel/position/local_vy", "sim/flightmodel/position/local_vz",
};

enum { FCTLC_TOGGLE, FCTLC_STEER_TOGGLE, FCTLC_TILLER_LEFT, FCTLC_TILLER_RIGHT, FCTLC_COUNT };
static const char *const fctl_command_names[FCTLC_COUNT] = {
    FCTL_NAME("toggle"), STEER_NAME("toggle"), STEER_NAME("tiller_left"), STEER_NAME("tiller_right"),
};
static const char *const fctl_command_descriptions[FCTLC_COUNT] = {
    "Fly-by-wire laws on/off (off: X-Plane's direct controls)",
    "A380 nosewheel / body-wheel steering on/off (off: X-Plane's own steering)",
    "Nosewheel tiller left (hold)", "Nosewheel tiller right (hold)",
};

enum { FCTLD_ENABLED, FCTLD_NORMAL, FCTLD_LAW, FCTLD_MODE, FCTLD_PROT, FCTLD_TRIM, FCTLD_STEER_ACTIVE, FCTLD_AFS_ORDERS, FCTLD_AFS_FLIES,   /* ints first */
       FCTLD_FIRST_FLOAT, FCTLD_NZ = FCTLD_FIRST_FLOAT, FCTLD_Q, FCTLD_P, FCTLD_ALPHA_PROT, FCTLD_ALPHA_MAX, FCTLD_NOSE, FCTLD_BODY, FCTLD_TILLER,
       FCTLD_COUNT };
static const char *const fctl_dataref_names[FCTLD_COUNT] = {
    FCTL_NAME("enabled"), FCTL_NAME("normal_law"), FCTL_NAME("law"), FCTL_NAME("mode"), FCTL_NAME("protections"),
    FCTL_NAME("auto_trim"), STEER_NAME("active"), FCTL_NAME("afs_orders"), FCTL_NAME("afs_flies"),
    FCTL_NAME("nz_command"), FCTL_NAME("pitch_rate_command"), FCTL_NAME("roll_rate_command"),
    FCTL_NAME("alpha_prot"), FCTL_NAME("alpha_max"), STEER_NAME("nose_deg"), STEER_NAME("body_deg"),
    STEER_NAME("tiller"),
};

/* The gains of a380x_law.h as datarefs. */
#define FCTL_GAIN_NAME(n, v, lo, hi, d) FCTL_NAME("gain/" #n),
#define FCTL_GAIN_LOW(n, v, lo, hi, d) lo,
#define FCTL_GAIN_HIGH(n, v, lo, hi, d) hi,
static const char *const fctl_gain_names[] = { A380X_LAW_GAINS(FCTL_GAIN_NAME) };
static const double fctl_gain_low[] = { A380X_LAW_GAINS(FCTL_GAIN_LOW) }, fctl_gain_high[] = { A380X_LAW_GAINS(FCTL_GAIN_HIGH) };
#define FCTL_GAIN_COUNT ((int)(sizeof(fctl_gain_names) / sizeof(fctl_gain_names[0])))

/* How the orders reach X-Plane's controls (fctl_check_way). */
enum { FCTL_WAY_ARTSTAB, FCTL_WAY_SUMS, FCTL_WAY_NONE };

static struct {
    int ready, laws_on, steer_on, own_artstab, own_steer, gears_known, nose, body[4], body_count;
    XPLMDataRef raw[FCTLR_COUNT], bp_started, bp_connected, tug_attached, tug_steer;
    XPLMDataRef ref[FCTLD_COUNT], gain_ref[sizeof(A380XLawTuning) / sizeof(double)], recorder_ref;
    XPLMCommandRef command[FCTLC_COUNT];
    XPLMProbeRef tail_probe;
    int main_gears[10], main_gear_count;
    int tail_history;
    double tail_gap, tail_closing;
    A380XTailPoint tail_origin;
    int tiller_key[2];
    double tiller_key_value;
    int separate_tiller, setting_read;
    unsigned setting_revision;
    A380XFctlTug tug;
    A380XMotion motion;
    double frame_s; int fast_told;      /* s of flight in one frame, smoothed; the pilot knows that the time runs too fast for the frame rate */
    int channel_free;             /* nobody else writes the surfaces or the artificial-stability channel */
    int was_rotating, was_free;
    int way, way_proved;          /* FCTL_WAY_*; X-Plane has been seen to follow */
    int file_law;                 /* the aircraft file has X-Plane's own Airbus law */
    int asked_valid;
    double asked[2], held[2];     /* pitch, roll: the order written last and the pilot's input it was built on */
    double was[2], put[2], asked_dt;   /* the sum before and after that order was written, and the frame X-Plane then flew */
    double miss_s, follow_s, park_s, rest_s, rest_for;
    double way_stick, way_order, way_got, way_want;   /* sums: stick and order at the control's speed; their share in the elevator, 1 s mean */
    double wheel_asked, wheel_deg, wheel_miss_s;   /* nose wheels: order of the last frame, angle reached */
    int wheel_told;
    A380XFctlState core;
    A380XFctlInputs in;
    A380XFctlOutputs out;
    int last_law, last_mode, last_prot, last_afs;
    int own_xp_fbw, saved_auto_trim, saved_xp_direct;
} fctl;

static float fctl_rawf(int k) { return fctl.raw[k] ? XPLMGetDataf(fctl.raw[k]) : 0.0f; }
static int fctl_rawi(int k) { return fctl.raw[k] ? XPLMGetDatai(fctl.raw[k]) : 0; }

static int fctl_get_int(void *refcon)
{
    switch ((int)(intptr_t)refcon) {
    case FCTLD_ENABLED: return fctl.ready;
    case FCTLD_NORMAL: return fctl.out.law == A380X_FCTL_LAW_NORMAL;
    case FCTLD_LAW: return fctl.out.law;
    case FCTLD_MODE: return fctl.out.mode;
    case FCTLD_PROT: return fctl.out.protections;
    case FCTLD_TRIM: return fctl.out.auto_trim;
    case FCTLD_STEER_ACTIVE: return fctl.own_steer;
    case FCTLD_AFS_ORDERS: return fctl.ready && fctl.laws_on && fctl.channel_free && fctl.out.law == A380X_FCTL_LAW_NORMAL;
    case FCTLD_AFS_FLIES: return fctl.out.afs;
    default: return 0;
    }
}
static float fctl_get_float(void *refcon)
{
    switch ((int)(intptr_t)refcon) {
    case FCTLD_NZ: return (float)fctl.out.nz_cmd;
    case FCTLD_Q: return (float)fctl.out.q_cmd;
    case FCTLD_P: return (float)fctl.out.p_cmd;
    case FCTLD_ALPHA_PROT: return (float)fctl.out.alpha_prot;
    case FCTLD_ALPHA_MAX: return (float)fctl.out.alpha_max;
    case FCTLD_NOSE: return (float)fctl.out.nose_deg;
    case FCTLD_BODY: return (float)fctl.out.body_deg;
    case FCTLD_TILLER: return (float)fctl.in.tiller;
    default: return 0.0f;
    }
}
static double fctl_get_double(void *refcon) { return fctl_get_float(refcon); }
static float fctl_get_gain(void *refcon) { return (float)((const double *)&a380x_law_tuning)[(int)(intptr_t)refcon]; }
static void fctl_set_gain(void *refcon, float value)
{
    int i = (int)(intptr_t)refcon;
    if (!isfinite(value)) return;
    ((double *)&a380x_law_tuning)[i] = a380x_fctl_clamp(value, fctl_gain_low[i], fctl_gain_high[i]);
    afs_log("FBW gain %s = %g", fctl_gain_names[i], ((const double *)&a380x_law_tuning)[i]);
}
static int fctl_get_recorder(void *refcon) { (void)refcon; return frec.on; }
static void fctl_set_recorder(void *refcon, int value)
{
    (void)refcon;
    frec.on = value != 0; frec.failed = 0;
    if (!frec.on) frec_close();
}

/* ---- How the orders reach X-Plane's controls ----
 *
 * X-Plane adds the pilot's yoke and the artificial stability, and the surfaces follow the sum (FC_ptch, FC_roll,
 * FC_hdng). The aircraft file has neither X-Plane's own Airbus law nor its auto-trim (Plane Maker: _airbus_FBW 0,
 * _auto_trim_EQ 0), so artstab_*_ratio = order - pilot is the whole way, on the ground and in the air.
 *
 * With X-Plane's Airbus law in the file (every version up to 2026-12-23 had it) that channel is not free: on the
 * ground X-Plane filters it out, in the air X-Plane adds its own corrections to it (the two laws then drove a 1.3 s,
 * 0..2.5 g pitch cycle), and with that law put to rest by its failure (rel_airbus_direct = 6) X-Plane ignores the
 * channel altogether: a flight recorded on 2026-12-23 shows elevator = 30 deg x stick with the law's order at -1.
 * Such a file is still flown: X-Plane's law rests and the orders go into the sums themselves.
 *
 * Nothing of this is taken on trust. The sum of every frame is compared with the order of the frame before, and on the
 * parked aircraft a small extra order (about 1 deg of elevator for a moment) shows it before the take-off. When X-Plane
 * does not follow, the next way is tried; when none is left the law is DIRECT and says so, and no autopilot engages.
 * After 30 s, a minute, two ... it is tried again from the start: whatever was in the way may be gone. */
static int fctl_file_has_xp_law(void)
{
    char name[256] = "", path[1024] = "", line[512];
    int value = 0;
    FILE *f;
    XPLMGetNthAircraftModel(0, name, path);
    f = path[0] ? fopen(path, "r") : NULL;
    if (!f) return 0;
    while (fgets(line, sizeof(line), f)) if (sscanf(line, "P acf/_airbus_FBW %d", &value) == 1) break;
    fclose(f);
    return value != 0;
}
/* From the start: a new aircraft, a new flight, or the crew has switched the laws on. */
static void fctl_restart_way(void)
{
    fctl.way = fctl.file_law ? FCTL_WAY_SUMS : FCTL_WAY_ARTSTAB;
    fctl.way_proved = fctl.asked_valid = 0;
    fctl.miss_s = fctl.follow_s = fctl.park_s = fctl.rest_s = 0.0;
    fctl.rest_for = 30.0; fctl.way_want = -1.0;
}
static void fctl_first_way(void)
{
    fctl.file_law = fctl_file_has_xp_law() || fctl_rawi(FCTLR_AUTO_TRIM_EQ);   /* the file, or when it cannot be read X-Plane's value of its auto-trim */
    fctl_restart_way();
    if (fctl.file_law) afs_log("FBW: this aircraft file has X-Plane's own Airbus law (_airbus_FBW); it rests in flight. Please update the aircraft");
}
static void fctl_check_way(double dt)
{
    static const int sum[2] = {FCTLR_FC_P, FCTLR_FC_R}, yoke[2] = {FCTLR_YOKE_P, FCTLR_YOKE_R};
    static const char *const name[] = {"artificial stability", "flight-control sums"};
    int k, judged = 0, missed = 0;
    if (!(dt > 0.0)) return;
    if (fctl.way == FCTL_WAY_NONE && (fctl.rest_s += dt) > fctl.rest_for) {
        fctl.rest_s = fctl.miss_s = fctl.follow_s = 0.0;
        fctl.rest_for = fmin(480.0, 2.0 * fctl.rest_for);
        fctl.way = fctl.file_law ? FCTL_WAY_SUMS : FCTL_WAY_ARTSTAB;
        afs_log("FBW: trying the law's orders again");
    }
    if (!fctl.asked_valid) return;
    fctl.asked_valid = 0;
    /* X-Plane moves the sum at 1 / _elev_def_time = 2 per second. Where would it be with the order, where with the stick
     * alone? A miss is a sum at the second place; when both places are the same the frame says nothing. */
    for (k = 0; k < 2; ++k) {
        const double rate = a380x_fctl_tuning.rotation.actuator_reversion_per_s, add = fctl.asked[k] - fctl.held[k];
        double reached, stick[2]; int j, heard = 0, deaf = 0;
        if (!fctl.raw[sum[k]] || fabs(add) < 0.03) continue;
        reached = fctl_rawf(sum[k]); stick[0] = fctl.held[k]; stick[1] = a380x_fctl_clamp(fctl_rawf(yoke[k]), -1.0, 1.0);
        if (!isfinite(reached) || !isfinite(stick[1])) continue;
        for (j = 0; j < 2; ++j) {
            const double with = a380x_fctl_rate(fctl.put[k], a380x_fctl_clamp(stick[j] + (fctl.way == FCTL_WAY_ARTSTAB ? add : 0.0), -1.0, 1.0), rate, fctl.asked_dt);
            const double without = a380x_fctl_rate(fctl.was[k], stick[j], rate, fctl.asked_dt), apart = with - without;
            if (fabs(apart) <= 0.5 * fmin(fabs(add), rate * fctl.asked_dt)) continue;
            if ((reached - without) * apart < 0.4 * apart * apart) ++deaf; else heard = 1;
        }
        if (!heard && deaf < 2) continue;
        judged = 1;
        if (!heard) missed = 1;
    }
    /* A sum that this plugin has written itself reads back as written. What counts is the elevator: how much of
     * (order - stick) is in (elevator - stick), over about a second. */
    if (fctl.way == FCTL_WAY_SUMS && fctl.raw[FCTLR_ELEVATOR]) {
        float e[2]; const double rate = a380x_fctl_tuning.rotation.actuator_reversion_per_s, f = fmin(1.0, dt / 1.0);
        if (XPLMGetDatavf(fctl.raw[FCTLR_ELEVATOR], e, 8, 2) == 2 && isfinite(e[0]) && isfinite(e[1])) {
            const double at = -0.5 * (e[0] + e[1]) / A380X_LAW_ELEVATOR_DEG; double d;
            if (fctl.way_want < 0.0) { fctl.way_stick = fctl.way_order = at; fctl.way_got = fctl.way_want = 0.0; }   /* this way begins now */
            fctl.way_stick = a380x_fctl_rate(fctl.way_stick, fctl.held[0], rate, dt);
            fctl.way_order = a380x_fctl_rate(fctl.way_order, fctl.asked[0], rate, dt);
            d = fctl.way_order - fctl.way_stick;
            fctl.way_got += ((at - fctl.way_stick) * d - fctl.way_got) * f; fctl.way_want += (d * d - fctl.way_want) * f;
            if (fctl.way_want > 0.03 * 0.03) { judged = 1; if (fctl.way_got < 0.4 * fctl.way_want) missed = 1; }
        }
    }
    if (!judged) return;
    if (!missed) {
        fctl.miss_s = fmax(0.0, fctl.miss_s - dt);
        if (!fctl.way_proved && (fctl.follow_s += dt) > 0.15) {
            fctl.way_proved = 1; fctl.rest_for = 30.0;
            afs_log("FBW: X-Plane's controls follow the law's orders (%s)", name[fctl.way]);
        }
        return;
    }
    fctl.follow_s = 0.0;
    if ((fctl.miss_s += dt) < (fctl.way_proved ? 2.0 : 0.5)) return;
    fctl.miss_s = 0.0; fctl.way_proved = 0;
    afs_log("FBW: X-Plane's controls do NOT follow the law's orders (%s): %s", name[fctl.way],
            fctl.way == FCTL_WAY_ARTSTAB ? "trying the flight-control sums" : "DIRECT LAW, no autopilot");
    ++fctl.way; fctl.way_want = -1.0;
}
/* The orders of this frame. `extra`: the small test order on the parked aircraft. */
static void fctl_write_orders(const A380XFctlInputs *in, const A380XFctlOutputs *o, double extra)
{
    static const int art[3] = {FCTLR_ART_P, FCTLR_ART_R, FCTLR_ART_H};
    static const int sum[3][2] = {{FCTLR_FC_P, FCTLR_FC_P_RIGHT}, {FCTLR_FC_R, FCTLR_FC_R_RIGHT}, {FCTLR_FC_H, FCTLR_FC_H}};
    const double hand[3] = {in->stick_pitch, in->stick_roll, in->pedals};
    const double add[3] = {o->artstab_pitch + extra, o->artstab_roll, o->artstab_yaw};
    int k, side;
    for (k = 0; k < 3; ++k) {
        const double pilot = a380x_fctl_clamp(a380x_fctl_finite(hand[k], 0.0), -1.0, 1.0);
        XPLMSetDataf(fctl.raw[art[k]], fctl.way == FCTL_WAY_ARTSTAB ? (float)add[k] : 0.0f);
        if (k < 2) fctl.was[k] = fctl.put[k] = a380x_fctl_finite(fctl_rawf(sum[k][0]), 0.0);
        if (fctl.way == FCTL_WAY_SUMS && fabs(add[k]) > 0.002 && in->dt > 0.0) {
            /* X-Plane's Airbus law moves a sum back toward the pilot's input, 0.1005 in a step of 0.05025 s (12.4.4,
             * parked). That bounded step is added beforehand. */
            const double back = a380x_fctl_tuning.rotation.actuator_reversion_per_s * in->dt;
            const float v = (float)a380x_fctl_clamp(pilot + add[k] + copysign(back, add[k]), -1.0, 1.0);
            for (side = 0; side < 2; ++side) if (fctl.raw[sum[k][side]]) XPLMSetDataf(fctl.raw[sum[k][side]], v);
            if (k < 2) fctl.put[k] = v;
        }
        if (k < 2) { fctl.asked[k] = a380x_fctl_clamp(pilot + add[k], -1.0, 1.0); fctl.held[k] = pilot; }
    }
    fctl.asked_valid = 1; fctl.asked_dt = in->dt;
}

/* X-Plane's own Airbus law (only when the aircraft file has it): at rest while this law flies. */
static void fctl_release_xp_fbw(void)
{
    if (!fctl.own_xp_fbw) return;
    if (fctl.raw[FCTLR_AUTO_TRIM_EQ]) XPLMSetDatai(fctl.raw[FCTLR_AUTO_TRIM_EQ], fctl.saved_auto_trim);
    if (fctl.raw[FCTLR_XP_DIRECT]) XPLMSetDatai(fctl.raw[FCTLR_XP_DIRECT], fctl.saved_xp_direct);
    fctl.own_xp_fbw = 0;
}
/* PRIM 1-3 or SEC 1-3: all three OFF, failed (overhead pushbuttons, a380x/xp12/ovhd/fail/...) or, in flight, without
 * power: on the RAT and the batteries only PRIM 1 and SEC 1 live (manual ATA 24, emergency network). */
static int fctl_computers_lost(int first)
{
    static const int supply[3] = {A380X_ELN_DC_ESS, A380X_ELN_DC2, A380X_ELN_DC1};
    int k, lost = 0, flying = fctl_rawi(FCTLR_ON_GROUND) == 0;
    for (k = 0; k < 3; ++k)
        lost += !ovhd_in.pb[first + k] || ovhd_in.fault[first + k] || (flying && !a380x_power_bus(supply[k], 1));
    return lost == 3;
}

static int fctl_hold_xp_fbw(void)
{
    if (!fctl.raw[FCTLR_AUTO_TRIM_EQ] || !fctl.raw[FCTLR_XP_DIRECT]) return 0;
    if (!fctl.own_xp_fbw) {
        fctl.saved_auto_trim = XPLMGetDatai(fctl.raw[FCTLR_AUTO_TRIM_EQ]);
        fctl.saved_xp_direct = XPLMGetDatai(fctl.raw[FCTLR_XP_DIRECT]);
        fctl.own_xp_fbw = 1;
    }
    if (XPLMGetDatai(fctl.raw[FCTLR_AUTO_TRIM_EQ])) XPLMSetDatai(fctl.raw[FCTLR_AUTO_TRIM_EQ], 0);
    if (XPLMGetDatai(fctl.raw[FCTLR_XP_DIRECT]) != 6) XPLMSetDatai(fctl.raw[FCTLR_XP_DIRECT], 6);
    return 1;
}

static void fctl_release_artstab(void)
{
    fctl_release_xp_fbw();
    fctl.asked_valid = 0;
    if (!fctl.own_artstab) return;
    if (fctl.raw[FCTLR_ART_P]) XPLMSetDataf(fctl.raw[FCTLR_ART_P], 0.0f);
    if (fctl.raw[FCTLR_ART_R]) XPLMSetDataf(fctl.raw[FCTLR_ART_R], 0.0f);
    if (fctl.raw[FCTLR_ART_H]) XPLMSetDataf(fctl.raw[FCTLR_ART_H], 0.0f);
    if (fctl.raw[FCTLR_OVR_ART]) XPLMSetDatai(fctl.raw[FCTLR_OVR_ART], 0);
    fctl.own_artstab = 0;
}
static void fctl_release_steering(void)
{
    if (!fctl.own_steer) return;
    if (fctl.raw[FCTLR_OVR_STEER]) XPLMSetDatai(fctl.raw[FCTLR_OVR_STEER], 0);
    fctl.own_steer = 0;
}
/* Plugin disable, aircraft reload, shutdown: X-Plane's own controls and steering. */
static void fctl_release_controls(void)
{
    fctl_release_artstab();
    fctl_release_steering();
    fctl.tiller_key[0] = fctl.tiller_key[1] = 0; fctl.tiller_key_value = 0;
    memset(&fctl.tug, 0, sizeof(fctl.tug));
    memset(&fctl.motion, 0, sizeof(fctl.motion));
    fctl.tail_history = fctl.was_rotating = 0;
    fctl.wheel_asked = fctl.wheel_miss_s = 0.0;
    a380x_fctl_init(&fctl.core);
    memset(&fctl.out, 0, sizeof(fctl.out));
    frec_close();
    fctl_link.alpha_floor = fctl_link.alpha_prot = 0;
}

static int fctl_command_handler(XPLMCommandRef command, XPLMCommandPhase phase, void *refcon)
{
    int k = (int)(intptr_t)refcon;
    (void)command;
    if (!fctl.ready) return 1;
    if (k == FCTLC_TILLER_LEFT || k == FCTLC_TILLER_RIGHT) {
        fctl.tiller_key[k - FCTLC_TILLER_LEFT] = phase != xplm_CommandEnd;
        return 0;
    }
    if (phase != xplm_CommandBegin) return 0;
    if (k == FCTLC_TOGGLE) {
        fctl.laws_on = !fctl.laws_on;
        if (!fctl.laws_on) fctl_release_artstab(); else fctl_restart_way();
        /* also sent by A380XWasm when FlyByWire's own law takes over (and logs so itself) */
        afs_log("FBW laws %s (a380x/xp12/fbw/toggle)",
                fctl.laws_on ? "ON" : "OFF in A380XAvionics (A380XWasm's FlyByWire law if loaded, else X-Plane direct controls)");
    } else if (k == FCTLC_STEER_TOGGLE) {
        fctl.steer_on = !fctl.steer_on;
        if (!fctl.steer_on) fctl_release_steering();
        afs_log("A380 steering %s", fctl.steer_on ? "ON" : "OFF (X-Plane's own steering)");
    }
    return 0;
}

/* Nose gear = the most forward gear; body gears = the main gears inboard of the wing gears. */
static void fctl_find_gears(void)
{
    float x[10] = {0}, z[10] = {0};
    int type[10] = {0}, n = 0, i;
    double zmin = 1e9, xmax = 0;
    fctl.gears_known = 0; fctl.nose = -1; fctl.body_count = fctl.main_gear_count = 0;
    if (!fctl.raw[FCTLR_GEAR_X] || !fctl.raw[FCTLR_GEAR_Z] || !fctl.raw[FCTLR_GEAR_TYPE]) return;
    XPLMGetDatavf(fctl.raw[FCTLR_GEAR_X], x, 0, 10);
    XPLMGetDatavf(fctl.raw[FCTLR_GEAR_Z], z, 0, 10);
    n = XPLMGetDatavi(fctl.raw[FCTLR_GEAR_TYPE], type, 0, 10);
    for (i = 0; i < n && i < 10; ++i) if (type[i] != 0) {
        if (z[i] < zmin) { zmin = z[i]; fctl.nose = i; }
        if (fabs(x[i]) > xmax) xmax = fabs(x[i]);
    }
    if (fctl.nose < 0) return;
    for (i = 0; i < n && i < 10; ++i) {
        if (type[i] == 0 || i == fctl.nose || !(z[i] > 0)) continue;
        fctl.main_gears[fctl.main_gear_count++] = i;
        if (fabs(x[i]) < 0.7 * xmax && fctl.body_count < 4)
            fctl.body[fctl.body_count++] = i;
    }
    fctl.gears_known = 1;
}

static void fctl_contact_sample(A380XFctlInputs *in)
{
    int contacts[10], n, k, main = 0, nose;
    if (!fctl.raw[FCTLR_CONTACTS] || fctl.nose < 0 || fctl.main_gear_count == 0) return;
    n = XPLMGetDatavi(fctl.raw[FCTLR_CONTACTS], contacts, 0, 10);
    if (n <= fctl.nose) return;
    nose = contacts[fctl.nose];
    if (nose != 0 && nose != 1) return;
    for (k = 0; k < fctl.main_gear_count; ++k) {
        const int idx = fctl.main_gears[k];
        if (idx >= n || (contacts[idx] != 0 && contacts[idx] != 1)) return;
        main |= contacts[idx];
    }
    if ((main || nose) != in->on_ground) return;
    in->gear_contacts_valid = 1; in->main_on_ground = main; in->nose_on_ground = nose;
}

/* Vertical speed now (vh_ind_fpm is a second late). X-Plane's local vertical is that of the scenery's reference point:
 * local_x / local_z metres away the true one is tilted by that distance over the earth's radius. */
static double fctl_vertical_fpm(void)
{
    const double x = fctl.raw[FCTLR_TAIL_X] ? XPLMGetDatad(fctl.raw[FCTLR_TAIL_X]) : 0.0,
                 z = fctl.raw[FCTLR_TAIL_Z] ? XPLMGetDatad(fctl.raw[FCTLR_TAIL_Z]) : 0.0;
    return (fctl_rawf(FCTLR_VY) + (fctl_rawf(FCTLR_VX) * x + fctl_rawf(FCTLR_VZ) * z) / 6371000.0) * 196.8504;
}

/* Terrain and gear samples describe the last completed physics step. Absent
 * or discontinuous geometry does not become zero clearance or a hard stop. */
static void fctl_tail_sample(A380XFctlInputs *in)
{
    int k;
    A380XTailPose pose;
    A380XTailPoint origin;
    double gap = HUGE_VAL, dt = in->rotation_dt;
    if (!fctl.tail_probe || !(dt > 0 && dt <= .15) || !in->on_ground ||
        !in->takeoff_power || !in->enabled || !in->powered || !in->adr_valid ||
        !in->ir_valid || in->ap_pitch_roll || !(in->ias_kt >= 80) ||
        !in->gear_contacts_valid || !in->main_on_ground || !fctl.raw[FCTLR_TAIL_HDG] ||
        !fctl.raw[FCTLR_TAIL_X] || !fctl.raw[FCTLR_TAIL_Y] || !fctl.raw[FCTLR_TAIL_Z])
        goto invalid;
    origin = (A380XTailPoint){XPLMGetDatad(fctl.raw[FCTLR_TAIL_X]),
        XPLMGetDatad(fctl.raw[FCTLR_TAIL_Y]), XPLMGetDatad(fctl.raw[FCTLR_TAIL_Z])};
    if (!a380x_tail_pose(&pose, origin, fctl_rawf(FCTLR_THETA), fctl_rawf(FCTLR_PHI), fctl_rawf(FCTLR_TAIL_HDG)))   /* local axes, as the probe */
        goto invalid;
    for (k = 0; k < A380X_TAIL_POINTS; ++k) {
        const A380XTailPoint p = a380x_tail_world(&pose, a380x_tail_points[k]);
        XPLMProbeInfo_t hit = {.structSize = sizeof(hit)};
        if (XPLMProbeTerrainXYZ(fctl.tail_probe, (float)p.x, (float)(p.y + 15), (float)p.z, &hit)
            != xplm_ProbeHitTerrain || hit.is_wet || !isfinite(hit.locationY))
            goto invalid;
        gap = fmin(gap, p.y - hit.locationY);
    }
    if (gap < -2 || gap > 20) goto invalid;
    if (fctl.tail_history &&
        fabs(origin.x-fctl.tail_origin.x) <= 2 + 150 * dt &&
        fabs(origin.z-fctl.tail_origin.z) <= 2 + 150 * dt &&
        fabs(origin.y-fctl.tail_origin.y) <= 1 + 15 * dt &&
        fabs(fctl.tail_gap-gap) <= .30 + 5 * dt) {
        const double measured = a380x_fctl_clamp((fctl.tail_gap-gap)/dt,-6,6);
        fctl.tail_closing = a380x_fctl_lag(fctl.tail_closing, measured, .12, dt);
        in->tail_geometry_valid = !in->nose_on_ground;
        in->tail_clearance_m = gap;
        in->tail_closing_m_s = fctl.tail_closing;
    } else fctl.tail_closing = 0;
    fctl.tail_history = 1;
    fctl.tail_gap = gap; fctl.tail_origin = origin;
    return;
invalid:
    fctl.tail_history = 0;
}

static void fctl_plane_loaded(void)
{
    fctl_release_controls();
    fctl_find_gears();
    fctl_first_way();
    fctl.wheel_told = 0;
}

static void fctl_log_changes(void)
{
    static const char *const law[] = {"OFF", "NORMAL", "DIRECT"}, *const mode[] = {"ground", "flight", "flare"};
    int changed = fctl.out.protections & ~fctl.last_prot;
    if (fctl.out.law != fctl.last_law || (fctl.out.law && fctl.out.mode != fctl.last_mode))
        afs_log("FBW %s law, %s mode", law[fctl.out.law % 3], mode[fctl.out.mode % 3]);
    if (fctl.out.afs != fctl.last_afs) afs_log(fctl.out.afs ? "FBW flies the autopilot's orders (sidestick still)" : "FBW follows the sidestick");
    if (changed & A380X_FCTL_PROT_ALPHA) afs_log("FBW high angle-of-attack protection (alpha %.1f, prot %.1f)",
                                                 fctl.in.alpha_deg, fctl.out.alpha_prot);
    if (changed & A380X_FCTL_PROT_HIGH_SPEED) afs_log("FBW high speed protection (IAS %.0f, M %.3f)", fctl.in.ias_kt, fctl.in.mach);
    if (changed & A380X_FCTL_PROT_ALPHA_FLOOR) afs_log("FBW ALPHA FLOOR request");
    fctl.last_afs = fctl.out.afs;
    fctl.last_law = fctl.out.law; fctl.last_mode = fctl.out.mode; fctl.last_prot = fctl.out.protections;
}

/* FlyByWire's realism setting "Separate Tiller from Rudder Inputs", looked up again when a flyPad setting changes. */
static void fctl_read_setting(void)
{
    unsigned revision = a380x_efb_settings_revision();
    const char *value;
    int on;
    if (fctl.setting_read && revision == fctl.setting_revision) return;
    value = a380x_efb_setting("REALISTIC_TILLER_ENABLED", "0");
    on = !strcmp(value, "1") || !strcmp(value, "true");
    if (on != fctl.separate_tiller)
        afs_log("Nose wheel steering: %s", on ? "the tiller alone gives the large angles (tiller axis, or the commands "
                "a380x/xp12/steering/tiller_left and tiller_right)" : "pedals and tiller");
    fctl.separate_tiller = on;
    fctl.setting_revision = revision;
    fctl.setting_read = 1;
}

/* One row of the flight recorder (a380x_flight_rec.inc). */
static void fctl_record(double clock, double since)
{
    const A380XAfsStateWire *w = afsl_state();
    const A380XFctlInputs *in = &fctl.in;
    const A380XFctlOutputs *o = &fctl.out;
    float v[FREC_COUNT], e[2] = {0.0f, 0.0f}, a[8] = {0}, d[2] = {0.0f, 0.0f};
    if (!frec.on || !(in->dt > 0.0)) return;
    if (fctl.raw[FCTLR_ELEVATOR]) XPLMGetDatavf(fctl.raw[FCTLR_ELEVATOR], e, 8, 2);
    if (fctl.raw[FCTLR_AILERON]) XPLMGetDatavf(fctl.raw[FCTLR_AILERON], a, 0, 8);
    if (fctl.raw[FCTLR_RUDDER]) XPLMGetDatavf(fctl.raw[FCTLR_RUDDER], d, 10, 2);
    memset(v, 0, sizeof(v));
#define R(name, value) v[FREC_##name] = (float)(value)
    R(time, clock); R(dt, in->dt); R(on_ground, in->on_ground + 2 * in->main_on_ground + 4 * in->nose_on_ground);
    R(law, o->law); R(mode, o->mode); R(prot, o->protections); R(afs, o->afs); R(ap, guidance.ap1 + 2 * guidance.ap2);
    R(ias, in->ias_kt); R(tas, in->tas_kt); R(gs, in->gs_kt); R(mach, in->mach); R(vs, in->vs_fpm); R(ra, in->ra_ft);
    R(theta, in->pitch_deg); R(phi, in->roll_deg); R(alpha, in->alpha_deg); R(beta, in->beta_deg);
    R(p, in->p_dps); R(q, in->q_dps); R(r, in->r_dps); R(nz, in->nz);
    R(stick_p, in->stick_pitch); R(stick_r, in->stick_roll); R(pedals, in->pedals);
    R(order_p, o->pitch); R(order_r, o->roll); R(order_y, o->yaw);
    R(elevator, -0.5f * (e[0] + e[1]));
    for (int k = 0; k < 8; k += 2) {   /* the aileron pair that moved most */
        if (fabsf(a[k]) > fabsf(v[FREC_aileron_l])) v[FREC_aileron_l] = a[k];
        if (fabsf(a[k + 1]) > fabsf(v[FREC_aileron_r])) v[FREC_aileron_r] = a[k + 1];
    }
    R(rudder, d[0]); R(trim, fctl_rawf(FCTLR_TRIM)); R(mass, in->mass_kg); R(flaps, in->flap_index); R(gear_m, in->gear_moment_nm);
    R(nz_cmd, o->nz_cmd); R(q_cmd, o->q_cmd); R(phi_cmd, fctl.core.fly.phi); R(beta_cmd, o->beta_cmd);
    R(afs_nz, w->law_nz); R(afs_bank, w->law_bank_deg); R(afs_beta, w->law_beta_deg); R(afs_pedals, w->law_pedals);
    R(afs_b1, w->fma_b1); R(afs_c1, w->fma_c1);
    R(afs_land, w->land_active + 2 * w->flare_active + 4 * w->rollout_active + 8 * w->align_active + 16 * w->retard_active);
    R(ils_dev_lat, fctl_rawf(FCTLR_LOC_DEV)); R(ils_dev_vert, fctl_rawf(FCTLR_GS_DEV));
    R(sum_p, fctl_rawf(FCTLR_FC_P)); R(sum_r, fctl_rawf(FCTLR_FC_R)); R(sum_y, fctl_rawf(FCTLR_FC_H)); R(way, fctl.way);
    R(nose_order, o->nose_deg); R(nose_wheel, fctl.wheel_deg);
#undef R
    frec_write(v, since);
}

/* After update_guidance (the AP decided and wrote its yoke orders) and before the next physics step. */
/* The time runs so much faster than ours that one frame holds more flight than the laws can fly well (a380x_motion.h). */
static void fctl_long_frames(void)
{
    fctl.frame_s += (fctl.motion.flown - fctl.frame_s) * 0.1;
    if (fctl.frame_s < 0.5 * A380X_MOTION_LONGEST) fctl.fast_told = 0;
    if (fctl.frame_s <= A380X_MOTION_LONGEST || fctl.fast_told) return;
    fctl.fast_told = 1;
    afs_log("FBW: time acceleration too high for this frame rate, %.1f s of flight in each frame: the aircraft may swing", fctl.frame_s);
    a380x_efb_tell(A380X_EFB_NOTICE, "Time runs too fast for this frame rate. Choose a lower time acceleration, or the aircraft may swing");
}
static void fctl_update(float dt, int takeoff_power, int thrust_uneven)
{
    A380XFctlInputs *in = &fctl.in;
    float value[81] = {0};
    int avail[81] = {0};
    const A380XAfsStateWire *afs = afsl_state();
    int replay, paused, bp, foreign_art, foreign_steer, k, rotation_channel, adr_source = -1;
    if (!fctl.ready || !plugin_enabled) return;
    /* A380XWasm switches these laws off when it takes the controls. It cannot switch them on again: it looks at
     * a380x/xp12/fbw/enabled, which says that the laws exist (always 1), not that they run. */
    if (wasm_gave(A380X_WASM_OWNS_FLIGHT_CONTROLS) && !fctl.laws_on) {
        fctl.laws_on = 1;
        afs_log("FBW laws ON (A380XWasm gave the flight controls back)");
    }
    if (!fctl.gears_known) fctl_find_gears();
    replay = fctl_rawi(FCTLR_REPLAY) != 0; paused = fctl_rawi(FCTLR_PAUSED) != 0;
    if (replay) {
        fctl_release_artstab(); fctl_release_steering();
        a380x_fctl_init(&fctl.core);
        fctl.out.rotation_active = fctl.out.flying = fctl.out.afs = 0;
        fctl.out.beta_active = 0;
        fctl.tug.active = 0;
        memset(&fctl.motion, 0, sizeof(fctl.motion));
        fctl.tail_history = fctl.was_rotating = fctl.channel_free = 0;
        return;
    }
    fctl_read_setting();
    if (!fctl.bp_started) fctl.bp_started = XPLMFindDataRef("bp/started");
    if (!fctl.bp_connected) fctl.bp_connected = XPLMFindDataRef("bp/connected");
    bp = (fctl.bp_started && XPLMGetDatai(fctl.bp_started)) || (fctl.bp_connected && XPLMGetDatai(fctl.bp_connected));
    if (!fctl.tug_attached) fctl.tug_attached = XPLMFindDataRef("a380x/xp12/pushback/nw_strg_disc");
    if (!fctl.tug_steer) fctl.tug_steer = XPLMFindDataRef("a380x/xp12/pushback/steer_deg");

    memset(in, 0, sizeof(*in));
    /* The SDK's flight-loop argument is wall time; the laws run on the simulated time of the frame, which is
     * shorter when X-Plane cannot keep up (a380x_motion.h). */
    in->dt = in->rotation_dt = a380x_motion_dt(&fctl.motion, dt, fctl.raw[FCTLR_FLIGHT_TIME] ? fctl_rawf(FCTLR_FLIGHT_TIME) : NAN, !paused);
    in->rotation_clock_valid = fctl.raw[FCTLR_FLIGHT_TIME] != NULL;
    fctl_long_frames();
    in->enabled = fctl.laws_on;
    in->powered = guidance_inputs.powered;
    /* PRIM availability is not tied to what either PFD elects to display.
     * ADR1 retains the nominal input path. On failure, select one independent
     * valid ADR and keep its IAS, Mach and alpha together. The simulator models
     * three ADRs, not a fourth independent ISIS input or an ADR voter. */
    for (k = 0; k < 3; ++k) {
        const AdirsSample *a = &adirs_sample[k];
        if (adr_source < 0 && adirs.unit[k].adr_valid &&
            isfinite(a->ias) && isfinite(a->mach) && isfinite(a->alpha))
            adr_source = k;
        if (adirs.unit[k].attitude_valid) in->ir_valid = 1;
    }
    in->adr_valid = adr_source >= 0;
    if (fctl_computers_lost(A380X_OVHD_PB_PRIM1)) {          /* no PRIM: direct law from the SECs; no SEC either: backup */
        in->adr_valid = 0;
        if (fctl_computers_lost(A380X_OVHD_PB_SEC1)) in->powered = 0;
    }
    in->on_ground = fctl_rawi(FCTLR_ON_GROUND) != 0;
    in->go_around_power = takeoff_power;
    fctl_contact_sample(in);
    foreign_art = fctl.raw[FCTLR_OVR_ART] && XPLMGetDatai(fctl.raw[FCTLR_OVR_ART]) && !fctl.own_artstab;
    /* Yield to a second pilot or surface controller; never take a joystick, stock AP or surface override. */
    fctl.channel_free = !foreign_art && !fctl_rawi(FCTLR_OVR_SURF) && !fctl_rawi(FCTLR_OVR_ALL);
    if (fctl.channel_free) fctl_check_way(in->dt);
    else fctl.asked_valid = 0;
    if (fctl.channel_free != fctl.was_free) {
        fctl.was_free = fctl.channel_free;
        afs_log(fctl.channel_free ? "FBW: the flight controls are free again" : "FBW: another add-on holds the flight controls (override_artstab or override_control_surfaces): DIRECT LAW, no autopilot");
    }
    if (!fctl.channel_free || fctl.way == FCTL_WAY_NONE) in->adr_valid = 0;        /* X-Plane takes no orders: the stick moves the surfaces, direct law */
    rotation_channel = fctl.channel_free
        && fctl.raw[FCTLR_FC_P] && fctl.raw[FCTLR_FC_P_RIGHT] && fctl.raw[FCTLR_FO_P]
        && in->rotation_clock_valid && fabsf(fctl_rawf(FCTLR_FO_P)) < 0.025f;
    in->takeoff_power = takeoff_power && rotation_channel;
    in->thrust_uneven = takeoff_power && thrust_uneven;
    if (!rotation_channel) fctl.core.rotation_active = 0;
    /* At lift-off the flight law starts from the order the controls really have. */
    if (rotation_channel && fctl.was_rotating && in->dt > 0 && (!in->on_ground || !in->takeoff_power))
        fctl.core.last_pitch = a380x_fctl_clamp(a380x_fctl_finite(fctl_rawf(FCTLR_FC_P), fctl.core.last_pitch), -1.0, 1.0);
    /* The AP flies (native guidance via the yoke override, or X-Plane's servos): the law's corrections are 0. */
    in->ap_pitch_roll = ((guidance.ap1 || guidance.ap2) && (fcu.own_pitch || fcu.own_roll)) || xpap_servos_active();
    in->ap_yaw = fcu.own_yaw;
    in->beta_deg = fctl_rawf(FCTLR_BETA);
    in->yaw_channel_valid = fctl.channel_free && fctl.raw[FCTLR_BETA] != NULL;
    in->ap_pitch = guidance.pitch_servo; in->ap_roll = guidance.roll_servo;
    in->stick_pitch = fctl_rawf(FCTLR_YOKE_P); in->stick_roll = fctl_rawf(FCTLR_YOKE_R); in->pedals = fctl_rawf(FCTLR_YOKE_H);
    if (fctl.raw[FCTLR_JOY_AVAIL] && fctl.raw[FCTLR_JOY_VALUE]) {   /* int[81] / float[81], indexed by joy use */
        XPLMGetDatavi(fctl.raw[FCTLR_JOY_AVAIL], avail, 0, 81);
        XPLMGetDatavf(fctl.raw[FCTLR_JOY_VALUE], value, 0, 81);
    }
    in->tiller_hardware = avail[FCTL_JOY_TILLER] != 0 && isfinite(value[FCTL_JOY_TILLER]);
    in->separate_tiller = fctl.separate_tiller;
    {   /* keyboard tiller: moves while held, springs back to centre */
        double target = (double)fctl.tiller_key[1] - (double)fctl.tiller_key[0];
        double rate = target != 0.0 ? 1.5 : 3.0;
        fctl.tiller_key_value = a380x_fctl_rate(fctl.tiller_key_value, target, rate, in->dt);
    }
    in->tiller = a380x_fctl_clamp((in->tiller_hardware ? value[FCTL_JOY_TILLER] : 0.0) + fctl.tiller_key_value, -1.0, 1.0);
    {   /* The tiller to FlyByWire's nose wheel steering (AXIS_STEERING_SET is inverted: -16384 = full right). It heeds
         * the tiller only with the setting on, and the pedals then steer 6 deg. */
        static double sent = 9.0;
        static int sent_separate = -1;
        if (!wasm_link_up()) { sent = 9.0; sent_separate = -1; }
        else {
            if (fctl.separate_tiller != sent_separate) {
                wasm_send_lvar("A32NX_REALISTIC_TILLER_ENABLED", (double)fctl.separate_tiller);
                sent_separate = fctl.separate_tiller;
            }
            if (fabs(in->tiller - sent) > 0.002) {
                wasm_send_event("AXIS_STEERING_SET", (uint32_t)(int32_t)lround(-in->tiller * 16384.0), 0u);
                sent = in->tiller;
            }
        }
    }
    in->ias_kt = fctl_rawf(FCTLR_IAS); in->tas_kt = fctl_rawf(FCTLR_TAS) * 1.9438444924;
    in->gs_kt = fctl_rawf(FCTLR_GS) * 1.9438444924; in->mach = fctl_rawf(FCTLR_MACH); in->vs_fpm = fctl_vertical_fpm();
    in->pitch_deg = fctl_rawf(FCTLR_TRUE_THETA); in->roll_deg = fctl_rawf(FCTLR_TRUE_PHI); in->alpha_deg = fctl_rawf(FCTLR_ALPHA);
    if (adr_source > 0 || (adr_source == 0 &&
        (!isfinite(in->ias_kt) || !isfinite(in->mach) || !isfinite(in->alpha_deg)))) {
        in->ias_kt = adirs_sample[adr_source].ias;
        in->mach = adirs_sample[adr_source].mach;
        in->alpha_deg = adirs_sample[adr_source].alpha;
    }
    in->ir_valid = in->ir_valid && isfinite(in->pitch_deg) && isfinite(in->roll_deg);
    in->q_dps = fctl_rawf(FCTLR_Q); in->p_dps = fctl_rawf(FCTLR_P); in->r_dps = fctl_rawf(FCTLR_R); in->nz = fctl_rawf(FCTLR_NZ);
    a380x_motion_rates(&fctl.motion, in->pitch_deg, in->roll_deg, fctl_rawf(FCTLR_TAIL_HDG), in->dt, &in->p_dps, &in->q_dps, &in->r_dps);
    in->mass_kg = fctl_rawf(FCTLR_MASS); in->fuel_kg = fctl_rawf(FCTLR_FUEL); in->gear_moment_nm = fctl_rawf(FCTLR_GEAR_M);
    {   /* where the elevators are now: the law starts there (+ trailing edge down in X-Plane) */
        float e[2] = {0.0f, 0.0f}, r[2] = {0.0f, 0.0f};
        if (fctl.raw[FCTLR_ELEVATOR] && XPLMGetDatavf(fctl.raw[FCTLR_ELEVATOR], e, 8, 2) == 2 && isfinite(e[0]) && isfinite(e[1])) {
            in->surfaces_valid = 1;
            in->elevator_deg = a380x_fctl_clamp(-0.5 * (e[0] + e[1]), -A380X_LAW_ELEVATOR_DEG, A380X_LAW_ELEVATOR_DEG);
            in->aileron_deg = fctl.core.last_roll * A380X_LAW_AILERON_DEG;
            in->rudder_deg = fctl.core.last_yaw * A380X_LAW_RUDDER_DEG;
            /* the rudder itself (+ trailing edge right); the law believes it only close to its own last order */
            if (fctl.raw[FCTLR_RUDDER] && XPLMGetDatavf(fctl.raw[FCTLR_RUDDER], r, 10, 2) == 2 && isfinite(r[0]))
                in->rudder_deg = a380x_fctl_clamp(r[0], -A380X_LAW_RUDDER_DEG, A380X_LAW_RUDDER_DEG);
        }
    }
    if (afsl_active() && afs->ap_controls && afs->law_orders && fctl.channel_free) {
        in->afs = 1;
        in->afs_nz = afs->law_nz; in->afs_nz_rate = afs->law_nz_rate;
        in->afs_bank = afs->law_bank_deg; in->afs_roll_rate = afs->law_roll_rate; in->afs_roll_acc = afs->law_roll_acc;
        in->afs_align = afs->law_align; in->afs_beta = afs->law_beta_deg;
        in->afs_flare = afs->law_flare; in->afs_derotate = afs->law_derotate;
        in->afs_yaw = afs->law_yaw && isfinite(afs->law_pedals); in->afs_pedals = afs->law_pedals;
    }
    in->ra_valid = refs.side[0].radio_altitude_valid; in->ra_ft = refs.side[0].radio_altitude_value;
    in->flap_index = pfd_aircraft.flap_handle_index;
    in->vmo_kt = fctl_rawf(FCTLR_VMO); in->mmo = fctl_rawf(FCTLR_MMO);
    fctl_tail_sample(in);
    {
        int rotating = fctl.out.rotation_active, tail_limited = fctl.out.rotation_tail_limited;
        a380x_fctl_step(&fctl.core, in, &fctl.out);
        if (!rotating && fctl.out.rotation_active) afs_log("FBW takeoff rotation pitch-rate law ACTIVE");
        if (rotating && !fctl.out.rotation_active) afs_log("FBW takeoff rotation pitch-rate law EXIT");
        fctl.was_rotating = fctl.out.rotation_active;
        if (!tail_limited && fctl.out.rotation_tail_limited)
            afs_log("FBW takeoff tail clearance limit (gap %.2f m, closure %.2f m/s)",
                    in->tail_clearance_m, in->tail_closing_m_s);
    }
    fctl_link.alpha_floor = fctl.out.alpha_floor;
    fctl_link.alpha_prot = (fctl.out.protections & A380X_FCTL_PROT_ALPHA) != 0;
    fctl_link.ready = 1;

    /* ---- flight laws through the artificial-stability channel ---- */
    if (fctl.out.active && !foreign_art) {
        if (!fctl.own_artstab || !XPLMGetDatai(fctl.raw[FCTLR_OVR_ART])) { XPLMSetDatai(fctl.raw[FCTLR_OVR_ART], 1); fctl.own_artstab = 1; }
        if (fctl.file_law && fctl.out.flying) (void)fctl_hold_xp_fbw();
        else fctl_release_xp_fbw();
        /* Not yet seen to work, parked or in the air: the small test order, two seconds after the law has come on. Without
         * an order nobody would notice that nothing follows. */
        if (fctl.way_proved || (in->on_ground && in->gs_kt > 3.0)) fctl.park_s = 0.0;
        else fctl.park_s += in->dt;
        fctl_write_orders(in, &fctl.out, fctl.park_s > 2.0 ? 0.04 : 0.0);
    } else fctl_release_artstab();
    /* Auto-trim within the ACF stabiliser range (+ nose up = trim up limit); FlyByWire's THS when it owns pitch trim. */
    if (fctl.out.auto_trim && fctl.raw[FCTLR_TRIM] && in->dt > 0 && !wasm_owned(A380X_WASM_OWNS_PITCH_TRIM)) {
        double up = fctl_rawf(FCTLR_TRIM_UP), dn = fctl_rawf(FCTLR_TRIM_DN), trim = fctl_rawf(FCTLR_TRIM);
        double range = fctl.out.trim_rate_deg_s >= 0 ? up : dn;
        if (!(range > 0.5)) range = 12.0;
        trim = a380x_fctl_clamp(trim + fctl.out.trim_rate_deg_s * in->dt / range, -1.0, 1.0);
        XPLMSetDataf(fctl.raw[FCTLR_TRIM], (float)trim);
    }

    /* ---- steering ---- */
    foreign_steer = fctl.raw[FCTLR_OVR_STEER] && XPLMGetDatai(fctl.raw[FCTLR_OVR_STEER]) && !fctl.own_steer;
    if (wasm_owned(A380X_WASM_OWNS_STEERING)) {
        /* FlyByWire's BSCU and nose wheel actuator steer (A380XWasm): A32NX_NOSE_WHEEL_POSITION is 0..1 over
         * -70..+70 deg (+ right); the body gears follow the nose as the C law's (opposite, beyond 20 deg, < 20 kt).
         * Written through this same override, whatever the C law does. */
        double pos = wasm_get_lvar("A32NX_NOSE_WHEEL_POSITION", 0.5), nose, body = 0.0;
        if (!isfinite(pos)) pos = 0.5;
        nose = a380x_fctl_clamp((pos - 0.5) * 140.0, -70.0, 70.0);
        if (in->afs_yaw) nose = fctl.out.nose_deg;   /* ROLL OUT: the autopilot's order, which FlyByWire does not know */
        if (in->on_ground && in->gs_kt < 20.0 && fabs(nose) > 20.0)
            body = -(nose > 0 ? 1.0 : -1.0) * fmin(15.0, (fabs(nose) - 20.0) * 15.0 / 50.0);
        fctl.out.nose_deg = nose; fctl.out.body_deg = body; fctl.out.steering = 1;
    }
    if (!fctl.steer_on) fctl.out.steering = 0;
    if (fctl.gears_known && !bp && !foreign_steer && fctl.raw[FCTLR_STEER]) {
        float steer[10] = {0};
        int n = XPLMGetDatavf(fctl.raw[FCTLR_STEER], steer, 0, 10);
        a380x_fctl_tug(&fctl.tug, in->on_ground && fctl.tug_attached && XPLMGetDatai(fctl.tug_attached),
                       fctl.tug_steer ? XPLMGetDataf(fctl.tug_steer) : 0.0, steer[fctl.nose],
                       fctl.body_count ? steer[fctl.body[0]] : 0.0, in->dt, &fctl.out);
        fctl.wheel_deg = n > fctl.nose ? steer[fctl.nose] : 0.0;
        if (fctl.own_steer && fabs(fctl.wheel_asked) > 5.0 && fabs(fctl.wheel_deg - fctl.wheel_asked) > 0.5 * fabs(fctl.wheel_asked)) {
            if ((fctl.wheel_miss_s += in->dt) > 3.0 && !fctl.wheel_told) {
                fctl.wheel_told = 1;
                afs_log("Steering: the nose wheels do not follow (%.0f deg ordered, %.0f deg reached)", fctl.wheel_asked, fctl.wheel_deg);
            }
        } else fctl.wheel_miss_s = 0.0;
        fctl.wheel_asked = 0.0;
        if (fctl.out.steering) {
            if (!fctl.own_steer || !XPLMGetDatai(fctl.raw[FCTLR_OVR_STEER])) { XPLMSetDatai(fctl.raw[FCTLR_OVR_STEER], 1); fctl.own_steer = 1; }
            for (k = 0; k < n && k < 10; ++k) steer[k] = 0.0f;
            steer[fctl.nose] = (float)fctl.out.nose_deg;
            for (k = 0; k < fctl.body_count; ++k) steer[fctl.body[k]] = (float)fctl.out.body_deg;
            XPLMSetDatavf(fctl.raw[fctl.raw[FCTLR_STEER_CMD] ? FCTLR_STEER_CMD : FCTLR_STEER], steer, 0, n > 0 && n <= 10 ? n : 10);
            fctl.wheel_asked = fctl.out.nose_deg;
        } else fctl_release_steering();
    } else {
        fctl.tug.active = 0;
        fctl_release_steering();
    }
    fctl_log_changes();
    {   /* the flight and the runway in full, taxiing five times a second */
        static double taxi, clock;
        taxi += in->dt; clock += in->dt;
        if (!in->on_ground || in->gs_kt > 30.0 || (in->gs_kt > (frec.f ? 0.5 : 5.0) && taxi > 0.2)) { fctl_record(clock, taxi); taxi = 0.0; }
    }
}

static void fctl_shutdown(void)
{
    int i;
    if (fctl.ready) fctl_release_controls();
    if (fctl.tail_probe) { XPLMDestroyProbe(fctl.tail_probe); fctl.tail_probe = NULL; }
    for (i = 0; i < FCTLC_COUNT; ++i) if (fctl.command[i]) {
        XPLMUnregisterCommandHandler(fctl.command[i], fctl_command_handler, 1, (void *)(intptr_t)i);
        fctl.command[i] = NULL;
    }
    for (i = 0; i < FCTLD_COUNT; ++i) if (fctl.ref[i]) { XPLMUnregisterDataAccessor(fctl.ref[i]); fctl.ref[i] = NULL; }
    for (i = 0; i < FCTL_GAIN_COUNT; ++i) if (fctl.gain_ref[i]) { XPLMUnregisterDataAccessor(fctl.gain_ref[i]); fctl.gain_ref[i] = NULL; }
    if (fctl.recorder_ref) { XPLMUnregisterDataAccessor(fctl.recorder_ref); fctl.recorder_ref = NULL; }
    frec_close();
    fctl.ready = 0;
    memset(&fctl_link, 0, sizeof(fctl_link));
}

static int fctl_init(void)
{
    int i;
    memset(&fctl, 0, sizeof(fctl));
    /* The experimental FlyWithLua FBW bridge publishes the same names: never run both. */
    for (i = 0; i < FCTLD_COUNT; ++i) if (XPLMFindDataRef(fctl_dataref_names[i])) {
        XPLMDebugString("A380X FBW: another flight-control module is loaded (a380x/xp12/fbw/*); native laws not started\n");
        return 0;
    }
    for (i = 0; i < FCTLR_COUNT; ++i) {
        fctl.raw[i] = XPLMFindDataRef(fctl_raw_names[i]);
        if (!fctl.raw[i] && (i < FCTLR_GEAR_X || i >= FCTLR_TRUE_THETA)) { XPLMDebugString("A380X FBW: missing X-Plane dataref; laws not started\n"); return 0; }
    }
    for (i = 0; i < FCTLD_COUNT; ++i) {
        void *refcon = (void *)(intptr_t)i;
        fctl.ref[i] = i < FCTLD_FIRST_FLOAT
            ? XPLMRegisterDataAccessor(fctl_dataref_names[i], xplmType_Int, 0, fctl_get_int, NULL, NULL, NULL,
                  NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, refcon, NULL)
            : XPLMRegisterDataAccessor(fctl_dataref_names[i], xplmType_Float | xplmType_Double, 0, NULL, NULL,
                  fctl_get_float, NULL, fctl_get_double, NULL, NULL, NULL, NULL, NULL, NULL, NULL, refcon, NULL);
        if (!fctl.ref[i]) { fctl_shutdown(); return 0; }
    }
    for (i = 0; i < FCTL_GAIN_COUNT; ++i)
        fctl.gain_ref[i] = XPLMRegisterDataAccessor(fctl_gain_names[i], xplmType_Float, 1, NULL, NULL, fctl_get_gain, fctl_set_gain,
            NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, (void *)(intptr_t)i, (void *)(intptr_t)i);
    fctl.recorder_ref = XPLMRegisterDataAccessor(FCTL_NAME("recorder"), xplmType_Int, 1, fctl_get_recorder, fctl_set_recorder,
        NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    for (i = 0; i < FCTLC_COUNT; ++i) {
        fctl.command[i] = XPLMCreateCommand(fctl_command_names[i], fctl_command_descriptions[i]);
        if (!fctl.command[i]) { fctl_shutdown(); return 0; }
        XPLMRegisterCommandHandler(fctl.command[i], fctl_command_handler, 1, (void *)(intptr_t)i);
    }
    a380x_fctl_init(&fctl.core);
    fctl.laws_on = fctl.steer_on = fctl.was_free = 1;
    fctl.ready = 1;
    fctl_find_gears();
    fctl_first_way();
    fctl.tail_probe = XPLMCreateProbe(xplm_ProbeY);
    XPLMDebugString("A380X FBW: native normal law (load factor, bank and sideslip; autopilot orders; protections) and "
                    "nosewheel/body-wheel steering ready\n");
    return 1;
}
