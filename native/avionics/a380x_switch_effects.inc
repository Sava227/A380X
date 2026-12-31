/* SPDX-License-Identifier: GPL-3.0-or-later
 * What the switches of the AIR, CABIN PRESS, CARGO, FUEL and FIRE panels do (docs/SWITCH_EFFECTS.md): the X-Plane side
 * of a380x_air.h, a380x_fuel_panel.h and a380x_fire_panel.h.
 *
 * Reads the overhead pushbuttons (a380x_ovhd_lamps.inc) and knobs (a380x_cockpit_feedback.inc), engines, APU, power and
 * weather ten times a second and publishes a380x/xp12/air/, /fuel/ and /fire/lamp/ for the SD pages, the ECAM, the
 * overhead lamps, the cockpit objects and FlyByWire's mapping (native/wasm/xplane/systems.lua).
 * X-Plane itself is only touched when the pilot asks for it: fuel moves in MAN, EMER and JETTISON, a transfer tank whose
 * pumps are all switched off keeps its fuel, and an engine with its FIRE pushbutton released gets no more fuel. Where
 * FlyByWire runs the fuel system the last file moves the fuel instead (a380x/wasm/owns).
 *
 * Unity-build include of a380x_avionics.c, after a380x_hyd.inc and before a380x_cockpit_feedback.inc. */
#include "a380x_wasm_stub.h"   /* a380x/wasm/owns: no-ops when built without the plugin (adapter tests) */
#include "a380x_air.h"
#include "a380x_fuel_panel.h"
#include "a380x_fire_panel.h"
#define SWFX_STEP_S 0.1
#define SWFX_FIRST_LOOKS 50        /* five seconds */

enum { SW_PAUSED, SW_REPLAY, SW_SPEED, SW_ONGROUND, SW_OAT, SW_TAT, SW_BARO, SW_N2, SW_RUNNING, SW_STARTER, SW_FF, SW_MIXTURE,
       SW_BLEED, SW_APU_BLEED, SW_GPU_BLEED, SW_PACK_L, SW_PACK_R, SW_CAB_ALT, SW_CAB_VS, SW_CAB_DP, SW_OUTFLOW,
       SW_AUTO_ALT, SW_AUTO_VS, SW_FUEL, SW_TANK_PUMP, SW_FEED_PUMP, SW_APU_MASTER, SW_APU_AVAIL, SW_MIX_OVERRIDE, SW_ENGN_MIXT,
       SW_FIRES, SW_APU_FIRE, SW_FIRE_PB, SW_APU_FIRE_PB, SW_FIRE_TEST, SW_SMOKE_TEST, SW_CKPT, SW_CABIN, SW_FWD, SW_BULK, SW_FLOW,
       SW_XBLEED, SW_ALT_TRGT, SW_VS_TRGT, SW_REFS };
static const char *const swfx_names[SW_REFS] = {
    "sim/time/paused", "sim/time/is_in_replay", "sim/time/sim_speed_actual", "sim/flightmodel/failures/onground_any",
    "sim/weather/aircraft/temperature_ambient_deg_c", "sim/weather/aircraft/temperature_leadingedge_deg_c",
    "sim/weather/aircraft/barometer_current_pas", "sim/cockpit2/engine/indicators/N2_percent", "sim/flightmodel/engine/ENGN_running",
    "sim/flightmodel2/engines/starter_is_running", "sim/cockpit2/engine/indicators/fuel_flow_kg_sec",
    "sim/cockpit2/engine/actuators/mixture_ratio", "sim/cockpit2/bleedair/actuators/engine_bleed_sov",
    "sim/cockpit2/bleedair/actuators/apu_bleed", "sim/cockpit2/bleedair/actuators/gpu_bleed",
    "sim/cockpit2/bleedair/actuators/pack_left", "sim/cockpit2/bleedair/actuators/pack_right",
    "sim/cockpit2/pressurization/indicators/cabin_altitude_ft", "sim/cockpit2/pressurization/indicators/cabin_vvi_fpm",
    "sim/cockpit2/pressurization/indicators/pressure_diffential_psi", "sim/cockpit2/pressurization/indicators/outflow_valve",
    "sim/cockpit2/pressurization/actuators/cabin_altitude_ft", "sim/cockpit2/pressurization/actuators/cabin_vvi_fpm",
    "sim/flightmodel/weight/m_fuel",
    "sim/cockpit2/fuel/fuel_tank_pump_on", "sim/cockpit2/engine/actuators/fuel_pump_on", "a380x/xp12/apu/master_on",
    "a380x/xp12/apu/avail", "sim/operation/override/override_mixture", "sim/flightmodel/engine/ENGN_mixt",
    "sim/cockpit/warnings/annunciators/engine_fires", "sim/operation/failures/rel_apu_fire", "a380x/xp12/engine/fire_pushbutton",
    "a380x/xp12/fire/apu_pb", "a380x/xp12/fire/test_pressed", "a380x/xp12/cockpit/cargo_smoke_test_pressed",
    "a380x/xp12/cockpit/cockpit_temp", "a380x/xp12/cockpit/fwd_cabin_temp", "a380x/xp12/cockpit/fwd_cargo_temp",
    "a380x/xp12/cockpit/bulk_temp", "a380x/xp12/cockpit/pack_flow", "a380x/xp12/cockpit/xbleed", "a380x/xp12/cockpit/ldg_elev",
    "a380x/xp12/cockpit/man_vs_ctl"};

#define SWFX_MAX_VARS 48
typedef struct { int *i; float *f; int n, writable; } SwfxVar;

/* What a saved situation has to bring back: temperatures, valves, bottles, targets. Plain data. */
static struct {
    A380XAir air;
    A380XCabinPress press;
    A380XFuelPanel fuel;
    A380XFirePanel fire;
    double inner_kg[2], main_kg[2], mid_kg[2];
    unsigned char tank_closed[8];   /* X-Plane tanks whose pump we switched off */
    int looks;                      /* steps since the flight began, up to SWFX_FIRST_LOOKS */
} swfx_s;

static struct {
    int ready, fresh, mixture_ours, said_cut, pub_count, knobs_valid;
    unsigned char cut[4];                                /* engines whose mixture we hold at 0 */
    double due_s, dt_s, click_s[2];
    float knob_was[2];
    int clicks[2];
    XPLMDataRef refs[SW_REFS], pub[SWFX_MAX_VARS];
    SwfxVar vars[SWFX_MAX_VARS];
    /* published */
    float prv[4], hpv[4], xbv[3], apu_valve, psi[4], precooler_c[4], pack_valve[4], pack_flow[4], pack_out_c[2], hot_air[2], ram;
    float zone_c[A380X_AIR_ZONES], extract, outflow, cabin_ft, cabin_fpm, cabin_psi, alt_target_ft, vs_target_fpm;
    int ags, tcs, vcs, manual, jettison, cargo_smoke[3];
    float valve[A380X_FUEL_VALVES], tank_kg[A380X_FUEL_TANKS], transfer_kgs[A380X_FUEL_TANKS];
    int pump_running[A380X_FUEL_PUMPS], pump_on[A380X_FUEL_PUMPS];
    float fbw_tank_kg[A380X_FUEL_TANKS];                 /* written by systems.lua while FlyByWire has the fuel */
    float red[A380X_FIRE_UNITS];
} swfx;

/* ------------------------------------------------------------------ dataref accessors */
static int swfx_geti(void *r) { return ((const SwfxVar *)r)->i[0]; }
static float swfx_getf(void *r) { return ((const SwfxVar *)r)->f[0]; }
static int swfx_getvi(void *r, int *out, int off, int max)
{
    const SwfxVar *v = (const SwfxVar *)r;
    int i, n;
    if (!out) return v->n;
    if (off < 0 || off >= v->n || max <= 0) return 0;
    n = v->n - off < max ? v->n - off : max;
    for (i = 0; i < n; ++i) out[i] = v->i[off + i];
    return n;
}
static int swfx_getvf(void *r, float *out, int off, int max)
{
    const SwfxVar *v = (const SwfxVar *)r;
    int i, n;
    if (!out) return v->n;
    if (off < 0 || off >= v->n || max <= 0) return 0;
    n = v->n - off < max ? v->n - off : max;
    for (i = 0; i < n; ++i) out[i] = v->f[off + i];
    return n;
}
static void swfx_setvf(void *r, float *in, int off, int max)
{
    SwfxVar *v = (SwfxVar *)r;
    int i;
    if (!v->writable || !in || off < 0) return;
    for (i = 0; i < max && off + i < v->n; ++i) if (isfinite(in[i])) v->f[off + i] = in[i];
}
static int swfx_reg(const char *name, int *i, float *f, int n, int writable)
{
    SwfxVar *v;
    XPLMDataRef ref;
    if (swfx.pub_count >= SWFX_MAX_VARS) return 0;
    v = &swfx.vars[swfx.pub_count];
    v->i = i; v->f = f; v->n = n; v->writable = writable;
    if (f) ref = XPLMRegisterDataAccessor(name, n == 1 ? xplmType_Float : xplmType_FloatArray, writable, NULL, NULL, n == 1 ? swfx_getf : NULL, NULL,
                                          NULL, NULL, NULL, NULL, n == 1 ? NULL : swfx_getvf, writable && n > 1 ? swfx_setvf : NULL, NULL, NULL, v, v);
    else ref = XPLMRegisterDataAccessor(name, n == 1 ? xplmType_Int : xplmType_IntArray, 0, n == 1 ? swfx_geti : NULL, NULL, NULL, NULL,
                                        NULL, NULL, n == 1 ? NULL : swfx_getvi, NULL, NULL, NULL, NULL, NULL, v, NULL);
    if (!ref) return 0;
    swfx.pub[swfx.pub_count++] = ref;
    return 1;
}

/* ------------------------------------------------------------------ X-Plane values */
static XPLMDataRef swfx_ref(int r)               /* our own names are registered later than this module */
{
    if (!swfx.refs[r]) swfx.refs[r] = XPLMFindDataRef(swfx_names[r]);
    return swfx.refs[r];
}
static double swfx_f(int r, double fallback)
{
    XPLMDataTypeID type = swfx_ref(r) ? XPLMGetDataRefTypes(swfx.refs[r]) : xplmType_Unknown;
    float v = type & xplmType_Float ? XPLMGetDataf(swfx.refs[r]) : type & xplmType_Int ? (float)XPLMGetDatai(swfx.refs[r]) : NAN;
    return isfinite(v) ? v : fallback;
}
static int swfx_i(int r, int fallback) { return (int)lround(swfx_f(r, fallback)); }
static void swfx_vi(int r, int *out, int n) { memset(out, 0, sizeof(int) * (size_t)n); if (swfx_ref(r)) XPLMGetDatavi(swfx.refs[r], out, 0, n); }
static void swfx_vf(int r, double *out, int n)
{
    float v[8] = {0};
    int i;
    if (swfx_ref(r)) XPLMGetDatavf(swfx.refs[r], v, 0, n);
    for (i = 0; i < n; ++i) out[i] = isfinite(v[i]) ? v[i] : 0.0;
}
static int swfx_pb(int pb) { return ovhd.ready ? ovhd_in.pb[pb] : a380x_ovhd_pb_default(pb); }

/* Both TRGT knobs turn endlessly: only the steps count, five times as much when they come quickly. */
static void swfx_knobs(double wall_dt)
{
    int k;
    for (k = 0; k < 2; ++k) {
        float v = (float)swfx_f(k ? SW_VS_TRGT : SW_ALT_TRGT, 0.0), d = v - swfx.knob_was[k];
        int n;
        swfx.click_s[k] += wall_dt;
        if (d > 0.5f) d -= 1.0f;
        if (d < -0.5f) d += 1.0f;
        n = (int)lroundf(d * 20.0f);
        swfx.knob_was[k] = v;
        if (!swfx.knobs_valid || n == 0 || n > 5 || n < -5) continue;      /* a larger change is a loaded situation */
        swfx.clicks[k] += (swfx.click_s[k] < 0.25 || n > 1 || n < -1) ? 5 * n : n;
        swfx.click_s[k] = 0.0;
    }
    swfx.knobs_valid = 1;
}

/* ------------------------------------------------------------------ engines without fuel */
static void swfx_mixture_release(void)
{
    if (swfx.mixture_ours && swfx_ref(SW_MIX_OVERRIDE)) XPLMSetDatai(swfx.refs[SW_MIX_OVERRIDE], 0);
    swfx.mixture_ours = 0;
    memset(swfx.cut, 0, sizeof(swfx.cut));
}
/* Everything of X-Plane's that we hold: the mixture, and the pumps of tanks that were kept shut. */
static void swfx_release(void)
{
    int t, on = 1;
    swfx_mixture_release();
    memset(swfx.red, 0, sizeof(swfx.red));       /* dark like every other light, until the next step */
    for (t = 0; t < 8; ++t) if (swfx_s.tank_closed[t]) {
        if (swfx_ref(SW_TANK_PUMP)) XPLMSetDatavi(swfx.refs[SW_TANK_PUMP], &on, t, 1);
        swfx_s.tank_closed[t] = 0;
    }
}
/* A FIRE pushbutton closes the LP valve. X-Plane has none: with ENG MASTER still ON the engine is stopped through its
 * mixture, the other engines keep what their MASTER says, and X-Plane gets it back as soon as nobody needs it. Such an engine stays
 * cut until its line has fuel again: X-Plane does not say whether the handle it shows (our MASTER) follows a mixture that we set. */
static void swfx_mixture(const double master[4])
{
    float mix[4];
    int i, need = 0;
    for (i = 0; i < 4; ++i) {
        swfx.cut[i] = swfx_s.fire.no_fuel[i] && (swfx.cut[i] || master[i] > 0.0);
        need |= swfx.cut[i];
        mix[i] = swfx.cut[i] ? 0.0f : (float)master[i];
    }
    if (!need) { swfx_mixture_release(); return; }
    if (!swfx_ref(SW_MIX_OVERRIDE) || !swfx_ref(SW_ENGN_MIXT) || !XPLMCanWriteDataRef(swfx.refs[SW_ENGN_MIXT])) {
        if (!swfx.said_cut) XPLMDebugString("A380X FIRE: X-Plane does not let its mixture be set; an engine runs on after its FIRE pushbutton\n");
        swfx.said_cut = 1;
        return;
    }
    if (!swfx.mixture_ours) XPLMSetDatai(swfx.refs[SW_MIX_OVERRIDE], 1);
    swfx.mixture_ours = 1;
    XPLMSetDatavf(swfx.refs[SW_ENGN_MIXT], mix, 0, 4);
}

/* ------------------------------------------------------------------ fuel */
static void swfx_fuel(A380XFuelIn *in, double dt)
{
    static const unsigned char pb[A380X_FUEL_PUMPS] = {
        A380X_OVHD_PB_FEED1_MAIN, A380X_OVHD_PB_FEED1_STBY, A380X_OVHD_PB_FEED2_MAIN, A380X_OVHD_PB_FEED2_STBY,
        A380X_OVHD_PB_FEED3_MAIN, A380X_OVHD_PB_FEED3_STBY, A380X_OVHD_PB_FEED4_MAIN, A380X_OVHD_PB_FEED4_STBY,
        A380X_OVHD_PB_OUTER_TK_LEFT, A380X_OVHD_PB_MID_TK_LEFT_FWD, A380X_OVHD_PB_MID_TK_LEFT_AFT, A380X_OVHD_PB_INR_TK_LEFT_FWD,
        A380X_OVHD_PB_INR_TK_LEFT_AFT, A380X_OVHD_PB_OUTER_TK_RIGHT, A380X_OVHD_PB_MID_TK_RIGHT_FWD, A380X_OVHD_PB_MID_TK_RIGHT_AFT,
        A380X_OVHD_PB_INR_TK_RIGHT_FWD, A380X_OVHD_PB_INR_TK_RIGHT_AFT, A380X_OVHD_PB_TRIM_TK_LEFT, A380X_OVHD_PB_TRIM_TK_RIGHT};
    static const unsigned char bus[5] = {A380X_ELN_AC_ESS, A380X_ELN_AC1, A380X_ELN_AC2, A380X_ELN_AC3, A380X_ELN_AC4};
    static const unsigned char pumped[4][2] = {{0, A380X_FT_MID_L}, {5, A380X_FT_OUTR_L}, {6, A380X_FT_OUTR_R}, {7, A380X_FT_TRIM}};
    double xp_kg[8];
    int feed[4], i, fbw = wasm_owned(A380X_WASM_OWNS_FUEL);
    double fbw_kg = 0.0;
    swfx_vi(SW_FEED_PUMP, feed, 4);
    for (i = 0; i < A380X_FUEL_PUMPS; ++i) {      /* the main feed pumps' pushbuttons are X-Plane's engine fuel pumps */
        in->pump_pb[i] = (unsigned char)(i < 8 && !(i & 1) ? feed[i / 2] != 0 : swfx_pb(pb[i]) != 0);
        in->pump_fail[i] = ovhd_in.fault[pb[i]] != 0;
    }
    for (i = 0; i < 5; ++i) in->ac[i] = (unsigned char)a380x_power_bus(bus[i], 1);
    for (i = 0; i < 4; ++i) in->xfeed_pb[i] = (unsigned char)swfx_pb(A380X_OVHD_PB_XFEED1 + i);
    in->man_pb[0] = (unsigned char)swfx_pb(A380X_OVHD_PB_OUTER_TK_XFR);
    in->man_pb[1] = (unsigned char)swfx_pb(A380X_OVHD_PB_MID_TK_XFR);
    in->man_pb[2] = (unsigned char)swfx_pb(A380X_OVHD_PB_INR_TK_XFR);
    in->man_pb[3] = (unsigned char)swfx_pb(A380X_OVHD_PB_TRIM_TK_XFR);
    in->emer_pb = (unsigned char)swfx_pb(A380X_OVHD_PB_EMER_OUTR_XFR);
    in->jettison_pb = (unsigned char)(swfx_pb(A380X_OVHD_PB_JETTISON_ARM) && swfx_pb(A380X_OVHD_PB_JETTISON_ACTIVE));
    swfx_vf(SW_FUEL, xp_kg, 8);
    for (i = 0; i < A380X_FUEL_TANKS; ++i) fbw_kg += swfx.fbw_tank_kg[i];
    if (fbw && fbw_kg > 0.0) for (i = 0; i < A380X_FUEL_TANKS; ++i) in->tank_kg[i] = swfx.fbw_tank_kg[i];
    else a380x_fuel_split(xp_kg, swfx_s.inner_kg, swfx_s.main_kg, swfx_s.mid_kg, swfx_s.fuel.hold, !swfx_s.fuel.valid, dt, in->tank_kg);
    a380x_fuel_panel_update(&swfx_s.fuel, in);

    if (!fbw && dt > 0.0 && swfx_ref(SW_FUEL)) {
        double add[8] = {0};
        for (i = 0; i < A380X_FUEL_TANKS; ++i) add[a380x_fuel_xp_tank[i]] += swfx_s.fuel.flow_kgs[i] * dt;
        for (i = 0; i < 8; ++i) if (fabs(add[i]) > 1e-6) {
            float kg = (float)fmax(0.0, xp_kg[i] + add[i]);
            XPLMSetDatavf(swfx.refs[SW_FUEL], &kg, i, 1);
        }
    }
    if (swfx_ref(SW_TANK_PUMP)) for (i = 0; i < 4; ++i) {
        int t = pumped[i][0], on = 0;
        int shut = !fbw && (t ? swfx_s.fuel.hold[pumped[i][1]] : a380x_fuel_mid_held(swfx_s.fuel.hold, swfx_s.mid_kg));
        XPLMGetDatavi(swfx.refs[SW_TANK_PUMP], &on, t, 1);
        if (shut && on) { on = 0; XPLMSetDatavi(swfx.refs[SW_TANK_PUMP], &on, t, 1); swfx_s.tank_closed[t] = 1; }
        else if (!shut && swfx_s.tank_closed[t]) { on = 1; XPLMSetDatavi(swfx.refs[SW_TANK_PUMP], &on, t, 1); swfx_s.tank_closed[t] = 0; }
    }
    for (i = 0; i < A380X_FUEL_VALVES; ++i) swfx.valve[i] = (float)swfx_s.fuel.valve[i];
    for (i = 0; i < A380X_FUEL_PUMPS; ++i) { swfx.pump_running[i] = swfx_s.fuel.running[i]; swfx.pump_on[i] = in->pump_pb[i]; }
    for (i = 0; i < A380X_FUEL_TANKS; ++i) { swfx.tank_kg[i] = (float)in->tank_kg[i]; swfx.transfer_kgs[i] = (float)swfx_s.fuel.flow_kgs[i]; }
    swfx.jettison = swfx_s.fuel.jettison;
}

/* ------------------------------------------------------------------ bleed, air conditioning, cabin pressure */
/* For the ECAM: the cabin and the APU bleed valve as the pages show them, FlyByWire's where it runs the systems. */
static int swfx_fbw_word(const char *name, double *value)
{
    double raw;
    int ok = 0;
    if (wasm_display_value(name, &raw)) wasm_display_word(raw, value, &ok);
    return ok;
}
static int swfx_cabin(float *ft, float *psi)
{
    double v;
    if (!swfx.ready || !isfinite(swfx.cabin_ft)) return 0;
    *ft = swfx.cabin_ft; *psi = swfx.cabin_psi;
    if (swfx_fbw_word("L:A32NX_PRESS_CABIN_ALTITUDE_B1", &v)) *ft = (float)v;
    if (swfx_fbw_word("L:A32NX_PRESS_CABIN_DELTA_PRESSURE_B1", &v)) *psi = (float)v;
    return 1;
}
static int swfx_apu_bleed_open(void)
{
    double v;
    return wasm_display_value("L:A32NX_APU_BLEED_AIR_VALVE_OPEN", &v) ? v > 0.5 : swfx.apu_valve > 0.5f;
}
static void swfx_air(A380XAirIn *in, double dt)
{
    A380XCabinPressIn press;
    double v;
    int i, k;
    in->dt = dt;
    in->ac = (unsigned char)a380x_power_any(A380X_ELN_BIT(A380X_ELN_AC1) | A380X_ELN_BIT(A380X_ELN_AC2) | A380X_ELN_BIT(A380X_ELN_AC3) | A380X_ELN_BIT(A380X_ELN_AC4), 1);
    in->oat_c = swfx_f(SW_OAT, 15.0);
    in->tat_c = swfx_f(SW_TAT, in->oat_c);
    in->dp_psi = swfx_f(SW_CAB_DP, 0.0);
    swfx_vf(SW_N2, in->n3_pct, 4);
    in->apu_avail = swfx_i(SW_APU_AVAIL, 0) != 0;
    in->apu_bleed_pb = swfx_i(SW_APU_BLEED, 0) != 0;
    in->apu_bleed_fail = (unsigned char)a380x_failed(36502);
    in->ground_air = swfx_i(SW_GPU_BLEED, 0) != 0;
    in->xbleed = swfx_i(SW_XBLEED, A380X_AIR_XBLEED_AUTO);
    in->flow = (int)lround(3.0 * swfx_f(SW_FLOW, 2.0 / 3.0));
    for (k = 0; k < 2; ++k) {
        in->pack_pb[k] = swfx_i(k ? SW_PACK_R : SW_PACK_L, 1) != 0;
        in->pack_fail[k] = (unsigned char)a380x_failed(21501 + k);
        in->hot_air_pb[k] = (unsigned char)swfx_pb(A380X_OVHD_PB_HOT_AIR1 + k);
        in->hot_air_fail[k] = (unsigned char)a380x_failed(21005 + k);
        in->cargo_fan_fail[k] = (unsigned char)a380x_failed(k ? 21010 : 21008);
        in->isol_fail[k] = (unsigned char)a380x_failed(k ? 21009 : 21007);
        in->bleed_fail[2 * k] = in->bleed_fail[2 * k + 1] = (unsigned char)a380x_failed(36500 + k);
    }
    for (k = 0; k < 4; ++k) in->cab_fan_fail[k] = (unsigned char)a380x_failed(21001 + k);
    in->isol_pb[0] = (unsigned char)swfx_pb(A380X_OVHD_PB_CARGO_FWD_ISOL);
    in->isol_pb[1] = (unsigned char)swfx_pb(A380X_OVHD_PB_CARGO_BULK_ISOL);
    in->heater_pb = (unsigned char)swfx_pb(A380X_OVHD_PB_CARGO_HEATER);
    in->heater_fail = (unsigned char)a380x_failed(21011);
    in->cab_fans_pb = (unsigned char)swfx_pb(A380X_OVHD_PB_CAB_FANS);
    in->ram_air_pb = (unsigned char)swfx_pb(A380X_OVHD_PB_RAM_AIR);
    in->extract_pb = (unsigned char)swfx_pb(A380X_OVHD_PB_CAB_AIR_EXTRACT);
    in->ditching_pb = (unsigned char)swfx_pb(A380X_OVHD_PB_DITCHING);
    in->ckpt_knob = swfx_f(SW_CKPT, 0.5); in->cabin_knob = swfx_f(SW_CABIN, 0.5);
    in->fwd_knob = swfx_f(SW_FWD, 0.5); in->bulk_knob = swfx_f(SW_BULK, 3.0 / 7.0);

    memset(&press, 0, sizeof(press));
    press.dt = dt;
    press.auto_ft = press.shown_ft = swfx_f(SW_CAB_ALT, NAN);
    press.auto_fpm = press.shown_fpm = swfx_f(SW_CAB_VS, 0.0);
    v = swfx_f(SW_BARO, NAN);
    press.aircraft_ft = v > 1000.0 ? a380x_cabin_ft(v / 6894.757) : NAN;
    press.on_ground = in->on_ground;
    press.man_alt = (unsigned char)swfx_pb(A380X_OVHD_PB_PRESS_MAN_ALT);
    press.man_vs = (unsigned char)swfx_pb(A380X_OVHD_PB_PRESS_MAN_VS);
    press.extract = in->extract_pb && !in->ditching_pb;
    press.inflow = swfx_s.air.ags != 0;
    press.burst = (unsigned char)(a380x_failed(21000) || a380x_failed(21500));
    press.alt_clicks = swfx.clicks[0]; press.vs_clicks = swfx.clicks[1];
    swfx.clicks[0] = swfx.clicks[1] = 0;
    if (swfx_s.press.manual) { press.shown_ft = swfx_s.press.cabin_ft; press.shown_fpm = swfx_s.press.cabin_fpm; in->dp_psi = swfx.cabin_psi; }
    if (swfx_fbw_word("L:A32NX_PRESS_CABIN_ALTITUDE_B1", &v)) press.shown_ft = v;
    if (swfx_fbw_word("L:A32NX_PRESS_CABIN_VS_B1", &v)) press.shown_fpm = v;
    a380x_air_update(&swfx_s.air, in);
    a380x_cabin_press_update(&swfx_s.press, &press);

    for (i = 0; i < 4; ++i) {
        swfx.prv[i] = (float)swfx_s.air.prv[i]; swfx.hpv[i] = (float)swfx_s.air.hpv[i];
        swfx.psi[i] = (float)swfx_s.air.psi[i]; swfx.precooler_c[i] = (float)swfx_s.air.precooler_c[i];
        swfx.pack_valve[i] = (float)swfx_s.air.pack_valve[i / 2][i % 2]; swfx.pack_flow[i] = (float)swfx_s.air.flow[i / 2][i % 2];
    }
    for (i = 0; i < 3; ++i) swfx.xbv[i] = (float)swfx_s.air.xbv[i];
    for (i = 0; i < 2; ++i) { swfx.pack_out_c[i] = (float)swfx_s.air.pack_out_c[i]; swfx.hot_air[i] = (float)swfx_s.air.hot_air[i]; }
    for (i = 0; i < A380X_AIR_ZONES; ++i) swfx.zone_c[i] = (float)swfx_s.air.zone_c[i];
    swfx.apu_valve = (float)swfx_s.air.apu_valve; swfx.ram = (float)swfx_s.air.ram; swfx.extract = (float)swfx_s.air.extract;
    swfx.ags = swfx_s.air.ags; swfx.tcs = swfx_s.air.tcs; swfx.vcs = swfx_s.air.vcs;
    swfx.manual = swfx_s.press.manual;
    swfx.cabin_ft = (float)(swfx.manual ? swfx_s.press.cabin_ft : press.auto_ft);
    swfx.cabin_fpm = (float)(swfx.manual ? swfx_s.press.cabin_fpm : press.auto_fpm);
    swfx.cabin_psi = (float)(swfx.manual ? a380x_cabin_psi(swfx.cabin_ft) - a380x_cabin_psi(press.aircraft_ft) : swfx_f(SW_CAB_DP, 0.0));
    swfx.outflow = (float)(in->ditching_pb ? 0.0 : swfx.manual ? swfx_s.press.valve : swfx_f(SW_OUTFLOW, 0.0));
    swfx.alt_target_ft = (float)(press.man_alt ? swfx_s.press.alt_ft : swfx_f(SW_AUTO_ALT, 0.0));
    swfx.vs_target_fpm = (float)(press.man_vs ? swfx_s.press.vs_fpm : swfx.manual ? swfx_s.press.asked_fpm : swfx_f(SW_AUTO_VS, 0.0));
}

/* ------------------------------------------------------------------ fire and smoke */
static const char *const swfx_unit[A380X_FIRE_UNITS] = {"eng1", "eng2", "eng3", "eng4", "apu"};
static const unsigned char swfx_agent_pb[A380X_FIRE_AGENTS] = {
    A380X_OVHD_PB_FIRE_ENG1_AGENT1, A380X_OVHD_PB_FIRE_ENG1_AGENT2, A380X_OVHD_PB_FIRE_ENG2_AGENT1, A380X_OVHD_PB_FIRE_ENG2_AGENT2,
    A380X_OVHD_PB_FIRE_ENG3_AGENT1, A380X_OVHD_PB_FIRE_ENG3_AGENT2, A380X_OVHD_PB_FIRE_ENG4_AGENT1, A380X_OVHD_PB_FIRE_ENG4_AGENT2,
    A380X_OVHD_PB_FIRE_APU_AGENT};
static void swfx_fire(A380XFireIn *in)
{
    int fires[4], i, test_all = ovhd_in.ann_lt == A380X_OVHD_ANN_TEST;
    swfx_vi(SW_FIRES, fires, 4);
    in->power = (unsigned char)a380x_power_any(A380X_OVHD_ANY_DC, 1);
    in->test = swfx_f(SW_FIRE_TEST, 0.0) > 0.5;
    in->cargo_test = swfx_f(SW_SMOKE_TEST, 0.0) > 0.5;
    for (i = 0; i < 4; ++i) in->fire[i] = fires[i] != 0;
    in->fire[4] = swfx_i(SW_APU_FIRE, 0) == 6;
    for (i = 0; i < 3; ++i) swfx.cargo_smoke[i] = in->power && a380x_failed(26501 + i);
    in->cargo_smoke[0] = (unsigned char)swfx.cargo_smoke[0];
    in->cargo_smoke[1] = (unsigned char)(swfx.cargo_smoke[1] || swfx.cargo_smoke[2]);
    for (i = 0; i < A380X_FIRE_AGENTS; ++i) in->agent_pb[i] = (unsigned char)swfx_pb(swfx_agent_pb[i]);
    for (i = 0; i < 2; ++i) in->cargo_pb[i] = (unsigned char)swfx_pb(A380X_OVHD_PB_CARGO_SMOKE_FWD + i);
    a380x_fire_panel_update(&swfx_s.fire, in, &swfx_s.fuel.valve[1]);
    for (i = 0; i < A380X_FIRE_UNITS; ++i)
        swfx.red[i] = !in->power || !(swfx_s.fire.red[i] || test_all) ? 0.0f : ovhd_in.ann_lt == A380X_OVHD_ANN_DIM ? A380X_OVHD_DIM_LEVEL : 1.0f;
    if (!ovhd.ready) return;
    for (i = 0; i < A380X_FIRE_AGENTS; ++i) {     /* a pushbutton that was not armed springs back, a used one stays in */
        ovhd_in.pb[swfx_agent_pb[i]] = (unsigned char)a380x_fire_agent_pb(&swfx_s.fire, i);
        ovhd_in.lit[swfx_agent_pb[i]] = swfx_s.fire.squib[i];
        ovhd_in.sys_on[swfx_agent_pb[i]] = swfx_s.fire.disch[i];
    }
    for (i = 0; i < 2; ++i) {
        ovhd_in.pb[A380X_OVHD_PB_CARGO_SMOKE_FWD + i] = swfx_s.fire.cargo_used[i];
        ovhd_in.lit[A380X_OVHD_PB_CARGO_SMOKE_FWD + i] = swfx_s.fire.smoke[i];
        ovhd_in.lit[A380X_OVHD_PB_CARGO_BTL1 + i] = swfx_s.fire.bottle[i];
    }
}

/* ------------------------------------------------------------------ lifecycle */
static void swfx_update(double wall_dt)
{
    A380XAirIn air;
    A380XFuelIn fuel;
    A380XFireIn fire;
    double master[4], burn[4];
    int fire_pb[4], v[4], i;
    if (!swfx.ready || !(wall_dt >= 0.0)) return;
    /* a picture that took longer than a second was loading, or the computer slept: the flight stood still meanwhile */
    if (!swfx_i(SW_PAUSED, 0) && !swfx_i(SW_REPLAY, 0)) swfx.dt_s += fmin(wall_dt, 1.0) * fmax(0.0, swfx_f(SW_SPEED, 1.0));
    swfx_knobs(wall_dt);
    memset(&air, 0, sizeof(air)); memset(&fuel, 0, sizeof(fuel)); memset(&fire, 0, sizeof(fire));
    swfx_vi(SW_FIRE_PB, fire_pb, 4);
    for (i = 0; i < 4; ++i) air.fire_pb[i] = fuel.fire_pb[i] = fire.released[i] = fire_pb[i] != 0;
    air.apu_fire_pb = fuel.apu_fire_pb = fire.released[4] = swfx_f(SW_APU_FIRE_PB, 0.0) > 0.5;
    swfx.due_s -= wall_dt;
    if (swfx.due_s > 0.0 && !swfx.fresh) {        /* between two steps only the lamps and pushbuttons, they have to answer at once */
        swfx_fire(&fire);
        return;
    }
    swfx.due_s = SWFX_STEP_S;
    air.on_ground = fuel.on_ground = swfx_i(SW_ONGROUND, 0) != 0;
    air.dc = (unsigned char)a380x_power_any(A380X_ELN_BIT(A380X_ELN_DC_ESS) | A380X_ELN_BIT(A380X_ELN_DC1) | A380X_ELN_BIT(A380X_ELN_DC2), 1);
    swfx_vf(SW_MIXTURE, master, 4);
    swfx_vf(SW_FF, burn, 4);
    swfx_vi(SW_RUNNING, v, 4); for (i = 0; i < 4; ++i) air.running[i] = v[i] != 0;
    swfx_vi(SW_STARTER, v, 4); for (i = 0; i < 4; ++i) air.starting[i] = v[i] != 0;
    swfx_vi(SW_BLEED, v, 4);
    for (i = 0; i < 4; ++i) {
        air.bleed_pb[i] = v[i] != 0;
        fuel.master[i] = master[i] >= 0.5;
        fuel.burn_kgs[i] = fire.burn_kgs[i] = fmax(0.0, burn[i]);
    }
    fuel.apu_master = swfx_i(SW_APU_MASTER, 0) != 0;
    fuel.dt = fire.dt = swfx.dt_s;
    /* weather and engines may come a moment after the flight: until then no temperature is kept */
    if (swfx_s.looks < SWFX_FIRST_LOOKS) { ++swfx_s.looks; swfx_s.air.valid = 0; }
    swfx_air(&air, swfx.dt_s);
    swfx_fuel(&fuel, swfx.dt_s);
    swfx_fire(&fire);
    swfx_mixture(master);
    if (ovhd.ready) {
        for (i = 0; i < 4; ++i) ovhd_in.lit[A380X_OVHD_PB_XFEED1 + i] = swfx.valve[46 + i] > 0.1f;
        ovhd_in.lit[A380X_OVHD_PB_JETTISON_ACTIVE] = swfx.valve[57] > 0.1f;
    }
    swfx.dt_s = 0.0;
    swfx.fresh = 0;
}

static void swfx_fill_bottles(void)
{
    int i;
    a380x_fire_panel_refill(&swfx_s.fire);
    for (i = 0; i < A380X_FIRE_AGENTS; ++i) ovhd_in.pb[swfx_agent_pb[i]] = 0;
    ovhd_in.pb[A380X_OVHD_PB_CARGO_SMOKE_FWD] = ovhd_in.pb[A380X_OVHD_PB_CARGO_SMOKE_AFT] = 0;
}
/* A new flight: temperatures as the weather and the engines say, full bottles, closed valves, X-Plane's own again. The panels
 * stay as they were left, but nothing of that may stop its engines or take its fuel: FIRE pushbuttons in, JETTISON off. */
static void swfx_new_flight(void)
{
    char name[64];
    int i;
    if (!swfx.ready) return;
    swfx_release();
    memset(&swfx_s, 0, sizeof(swfx_s));
    swfx_fill_bottles();
    for (i = 0; i < 2 * A380X_FIRE_UNITS; ++i) {
        XPLMDataRef ref;
        snprintf(name, sizeof(name), "a380x/xp12/fire/%s_%s", swfx_unit[i / 2], i & 1 ? "guard" : "pb");
        ref = XPLMFindDataRef(name);
        if (ref) XPLMSetDataf(ref, 0.0f);
    }
    ovhd_in.pb[A380X_OVHD_PB_JETTISON_ARM] = ovhd_in.pb[A380X_OVHD_PB_JETTISON_ACTIVE] = 0;
    memset(swfx.fbw_tank_kg, 0, sizeof(swfx.fbw_tank_kg));
    swfx.fresh = 1;
    swfx.knobs_valid = 0;
}
/* "Repair all" on the flyPad also fills the bottles (0: everything was repaired). */
static void swfx_repaired(int id) { if (id == 0) swfx_fill_bottles(); else hyda_repaired(id); }

static void swfx_shutdown(void)
{
    int i;
    swfx_release();
    for (i = 0; i < swfx.pub_count; ++i) XPLMUnregisterDataAccessor(swfx.pub[i]);
    memset(&swfx, 0, sizeof(swfx));
}

static int swfx_init(void)
{
    char name[64];
    int i, ok = 1;
    memset(&swfx, 0, sizeof(swfx));
    memset(&swfx_s, 0, sizeof(swfx_s));
#define SWFX_REG(n_, ip, fp, n, w) ok &= swfx_reg("a380x/xp12/" n_, ip, fp, n, w)
    SWFX_REG("air/prv_open", NULL, swfx.prv, 4, 0);
    SWFX_REG("air/hpv_open", NULL, swfx.hpv, 4, 0);
    SWFX_REG("air/crossbleed_open", NULL, swfx.xbv, 3, 0);
    SWFX_REG("air/apu_bleed_open", NULL, &swfx.apu_valve, 1, 0);
    SWFX_REG("air/duct_psi", NULL, swfx.psi, 4, 0);
    SWFX_REG("air/precooler_c", NULL, swfx.precooler_c, 4, 0);
    SWFX_REG("air/pack_valve_open", NULL, swfx.pack_valve, 4, 0);
    SWFX_REG("air/pack_flow", NULL, swfx.pack_flow, 4, 0);
    SWFX_REG("air/pack_outlet_c", NULL, swfx.pack_out_c, 2, 0);
    SWFX_REG("air/hot_air_open", NULL, swfx.hot_air, 2, 0);
    SWFX_REG("air/ram_air_open", NULL, &swfx.ram, 1, 0);
    SWFX_REG("air/zone_c", NULL, swfx.zone_c, A380X_AIR_ZONES, 0);
    SWFX_REG("air/ags_word", &swfx.ags, NULL, 1, 0);
    SWFX_REG("air/tcs_word", &swfx.tcs, NULL, 1, 0);
    SWFX_REG("air/vcs_word", &swfx.vcs, NULL, 1, 0);
    SWFX_REG("air/extract_open", NULL, &swfx.extract, 1, 0);
    SWFX_REG("air/outflow_open", NULL, &swfx.outflow, 1, 0);
    SWFX_REG("air/cabin_manual", &swfx.manual, NULL, 1, 0);
    SWFX_REG("air/cabin_altitude_ft", NULL, &swfx.cabin_ft, 1, 0);
    SWFX_REG("air/cabin_vs_fpm", NULL, &swfx.cabin_fpm, 1, 0);
    SWFX_REG("air/cabin_diff_psi", NULL, &swfx.cabin_psi, 1, 0);
    SWFX_REG("air/cabin_alt_target_ft", NULL, &swfx.alt_target_ft, 1, 0);
    SWFX_REG("air/cabin_vs_target_fpm", NULL, &swfx.vs_target_fpm, 1, 0);
    SWFX_REG("fuel/valve_open", NULL, swfx.valve, A380X_FUEL_VALVES, 0);
    SWFX_REG("fuel/pump_running", swfx.pump_running, NULL, A380X_FUEL_PUMPS, 0);
    SWFX_REG("fuel/pump_on", swfx.pump_on, NULL, A380X_FUEL_PUMPS, 0);
    SWFX_REG("fuel/tank_kg", NULL, swfx.tank_kg, A380X_FUEL_TANKS, 0);
    SWFX_REG("fuel/transfer_kgs", NULL, swfx.transfer_kgs, A380X_FUEL_TANKS, 0);
    SWFX_REG("fuel/fbw_tank_kg", NULL, swfx.fbw_tank_kg, A380X_FUEL_TANKS, 1);
    SWFX_REG("fuel/jettison", &swfx.jettison, NULL, 1, 0);
    SWFX_REG("fire/cargo_smoke", swfx.cargo_smoke, NULL, 3, 0);
#undef SWFX_REG
    for (i = 0; i < A380X_FIRE_UNITS; ++i) {
        snprintf(name, sizeof(name), "a380x/xp12/fire/lamp/%s", swfx_unit[i]);
        ok &= swfx_reg(name, NULL, &swfx.red[i], 1, 0);
    }
    if (!ok) { swfx_shutdown(); return 0; }
    swfx.fresh = swfx.ready = 1;
    return 1;
}
