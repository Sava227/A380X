/* SPDX-License-Identifier: GPL-3.0-or-later
 * X-Plane side of FlyByWire's flyPad page (xp-kit-flypad, docs/EFB_DEVELOPMENT.md): the cabin and its boarding,
 * refuelling, ground services and doors, the pushback tug, the page's saved settings, light presets, the clock and
 * position it shows, METAR / SimBrief / airport / network text and the pilot's charts in pieces, and the actions
 * "fp", "seat", "hold", "store", "lv", "net" and "blob".
 * Included by a380x_efb.c after a380x_efb_web.inc (shares its fuel, preset, door and status helpers).
 */
#include "a380x_efb_charts.h"
#include "a380x_efb_flypad.h"
#include "a380x_wb.h"

enum {
    FPR_HDG_T, FPR_HDG_M, FPR_PITCH, FPR_VS, FPR_OEW, FPR_LOCAL_DATE, FPR_LOCAL_TIME, FPR_SPEED, FPR_RUNTIME, FPR_SUN,
    FPR_VX, FPR_VZ, FPR_YAW_RATE, FPR_PSI, FPR_RUDDER, FPR_STICK, FPR_PAUSED, FPR_INSTRUMENT_LT, FPR_PANEL_LT,
    FPR_OXYGEN, FPR_FUEL_PUMPS, FPR_RUDDER_TRIM, FPR_LIVERY, FPR_FLIGHT_TIME, FPR_REPLAY, FPR_GROUND_AIR, FPR_COUNT
};
static const char *const fp_ref_names[FPR_COUNT] = {
    "sim/flightmodel/position/true_psi", "sim/flightmodel/position/mag_psi", "sim/flightmodel/position/true_theta",
    "sim/flightmodel/position/vh_ind_fpm", "sim/aircraft/weight/acf_m_empty", "sim/time/local_date_days",
    "sim/time/local_time_sec", "sim/time/sim_speed", "sim/time/total_running_time_sec",
    "sim/graphics/scenery/sun_pitch_degrees", "sim/flightmodel/position/local_vx", "sim/flightmodel/position/local_vz",
    "sim/flightmodel/position/Rrad", "sim/flightmodel/position/psi", "sim/joystick/yoke_heading_ratio",
    "sim/joystick/yoke_pitch_ratio", "sim/time/paused", "sim/cockpit2/switches/instrument_brightness_ratio",
    "sim/cockpit2/switches/panel_brightness_ratio", "sim/cockpit2/oxygen/actuators/o2_valve_on",
    "sim/cockpit2/engine/actuators/fuel_pump_on", "sim/cockpit2/controls/rudder_trim", "sim/aircraft/view/acf_livery_index",
    "sim/time/total_flight_time_sec", "sim/time/is_in_replay", "sim/cockpit2/bleedair/actuators/gpu_bleed"
};
/* Values of other A380X modules (they register after the flyPad): shown when they exist */
enum {
    FPN_PHASE, FPN_DEST_EFOB, FPN_DIST_DEST, FPN_TOD_DIST, FPN_WP_DIST, FPN_FPA, FPN_TRK_FPA,
    FPN_TRANS_ALT, FPN_TRANS_VALID, FPN_RTO, FPN_EMER_EXIT, FPN_WING_LT, FPN_BP_STARTED, FPN_BP_CONNECTED,
    FPN_XPDR_AUTO, FPN_XPDR_ALT, FPN_TCAS, FPN_COUNT
};
static const char *const fp_native_names[FPN_COUNT] = {
    "a380x/xp12/fms/flight_phase", "a380x/xp12/fms/dest_efob_kg", "a380x/xp12/fms/dist_to_dest_nm",
    "a380x/xp12/fms/tod_dist_nm", "a380x/xp12/fms/dtg_active_nm",
    "a380x/xp12/fcu/selected_fpa", "a380x/xp12/fcu/trk_fpa", "a380x/xp12/fms/trans_alt_ft", "a380x/xp12/fms/trans_alt_valid",
    "a380x/xp12/center_right/rto_arm", "a380x/xp12/cockpit/emer_exit_lt", "a380x/xp12/cockpit/wing_lt",
    "bp/started", "bp/connected",  /* BetterPushback */
    "a380x/xp12/surv/xpdr_auto", "a380x/xp12/surv/alt_rptg_request", "a380x/xp12/surv/tcas_alert_level"
};
/* The fuel pumps of the overhead panel besides the four main feed pumps */
static const char *const fp_pump_names[] = {
    "feed1_stby", "feed2_stby", "feed3_stby", "feed4_stby", "outer_tk_left", "outer_tk_right", "mid_tk_left_fwd",
    "mid_tk_left_aft", "mid_tk_right_fwd", "mid_tk_right_aft", "inr_tk_left_fwd", "inr_tk_left_aft", "inr_tk_right_fwd",
    "inr_tk_right_aft", "trim_tk_left", "trim_tk_right"
};
#define FP_PUMPS ARRAY_LEN(fp_pump_names)
static XPLMDataRef fp_refs[FPR_COUNT], fp_natives[FPN_COUNT], fp_pumps[FP_PUMPS];
static int fp_names_wait;                   /* frames until the names that were missing are looked up again */

static FpCabin fp_cabin;
static FpServices fp_services;
static FpStore fp_store;
static FpSharedTable fp_shared;
static double fp_store_wait;
static int fp_store_failed, fp_fuel_unsaved;   /* a file could not be written: it is tried again */
static int fp_simbrief_id;                  /* 1 until the first update has looked for an ID from before this page */
static int fp_expedite, fp_align_time;       /* 0 real, 1 instant, 2 fast */
static double fp_align_s;
static unsigned fp_note_seen, fp_note;      /* messages for the page (set_refusal / set_notice in a380x_efb.c) */
static char fp_note_text[160];
static int fp_note_tablet = -1, fp_note_kind;
static int fp_cabin_own;                    /* the cabin was boarded by the flyPad (0: taken from X-Plane's payload) */
static int fp_payload_limited;              /* the pilot knows that X-Plane carries less than the plan */
static int fp_livery_index = -2;
static char fp_livery[80];
static FpFuelBook fp_fuel_book;             /* the fuel kept between flights */
static int fp_fuel_begun;                   /* this flight's fuel is settled: from now on it is saved */
static double fp_fuel_wait;
static int fp_tod_paused, fp_tod_ap;        /* Pause at T/D: done for this flight; the autopilot followed the plan */
static double fp_tod_wait;                  /* seconds until it may pause again */
static double fp_flight_s;                  /* X-Plane's time since the flight began */
static unsigned fp_service_open;             /* services whose doors were opened, one bit each */
static int fp_gpu_was, fp_beacon_was;
static char fp_version[16];

/* pushback: 0 none, 1 tug on its way, 2 attached, 3 leaving */
static struct { int enabled, stage, hdg, spd, release, brake_said, straight; double wait, quiet; FpPush move; } fp_push;   /* straight: back without the page */

/* text and pictures for the page (one request per tablet) */
#define FP_BLOB_PIECE 30000   /* bytes per frame at most; less when the frame is nearly full */
typedef struct {
    char id[24], error[120];
    char what[48];             /* SimBrief user, path at FlyByWire's API, or chart */
    int state;                 /* 0 none, 1 waiting, 2 ready, 3 failed */
    int kind;                  /* 1 SimBrief, 2 web, 3 the pilot's charts */
    int started;               /* its request runs (0: it waits for another one to end) */
    unsigned long offset;
    char *data;
    size_t size;
} FpBlob;
static FpBlob fp_blob[2];
static char fp_blob_text[(FP_BLOB_PIECE / 3 + 1) * 4 + 4];

static double fp_ref(int i, double fallback)
{
    double v = fp_refs[i] ? (double)XPLMGetDataf(fp_refs[i]) : NAN;
    return isfinite(v) ? v : fallback;
}
static int fp_ref_int(int i, int fallback) { return fp_refs[i] ? XPLMGetDatai(fp_refs[i]) : fallback; }
/* Names of other modules: looked up until they exist, once a second */
static void fp_names_update(void)
{
    int i;
    if (fp_names_wait-- > 0) return;
    fp_names_wait = 60;
    for (i = 0; i < FPN_COUNT; ++i) native_lookup(&fp_natives[i], fp_native_names[i]);
    for (i = 0; i < FP_PUMPS; ++i) if (fp_pumps[i] == NULL) {
        char name[64];
        snprintf(name, sizeof(name), "a380x/xp12/ovhd/pb/%s", fp_pump_names[i]);
        fp_pumps[i] = XPLMFindDataRef(name);
    }
}
/* X-Plane answers 0 for a type the owner did not register */
static double fp_value(XPLMDataRef ref)
{
    XPLMDataTypeID type = ref ? XPLMGetDataRefTypes(ref) : 0;
    return type & xplmType_Double ? XPLMGetDatad(ref) : type & xplmType_Float ? (double)XPLMGetDataf(ref) :
           type & xplmType_Int ? (double)XPLMGetDatai(ref) : NAN;
}
static double fp_native(int i) { return fp_value(fp_natives[i]); }
static int fp_paused(void) { return fp_ref_int(FPR_PAUSED, 0) != 0; }
static int fp_standing(void) { return on_ground() && fabs(get_float(refs.ground_speed)) < 0.5f; }
static int fp_loading_ok(void) { return fp_standing() && engines_off(); }
/* FlyByWire's rule for the door buttons (A380Services.tsx); closing works whenever the aircraft is on the ground */
static int fp_doors_may_open(void)
{
    if (fp_standing() && !fp_push.stage) return 1;
    set_refusal("Doors open only while the aircraft stands and no tug is attached");
    return 0;
}
/* The transponder as the MFD's SURV page and the RMP hold it: the FMS module makes X-Plane's mode of it (on the ground
 * that is GND whatever is selected). Without that module X-Plane's own. 1 STBY, 3 ALT, 6 TA, 7 TA/RA, 2 no altitude. */
static void fp_xpdr_set(int mode)
{
    XPLMDataRef on = fp_natives[FPN_XPDR_AUTO], alt = fp_natives[FPN_XPDR_ALT], tcas = fp_natives[FPN_TCAS];
    if (!on || !alt || !tcas) { if (refs.transponder_mode) XPLMSetDatai(refs.transponder_mode, mode); return; }
    XPLMSetDatai(on, mode != 1);
    if (mode == 1) return;
    XPLMSetDatai(alt, 1);
    XPLMSetDatai(tcas, mode == 7 ? 2 : mode == 6 ? 1 : 0);
}
static double fp_xpdr_mode(void)
{
    double on = fp_native(FPN_XPDR_AUTO), alt = fp_native(FPN_XPDR_ALT), tcas = fp_native(FPN_TCAS);
    if (isnan(on) || isnan(alt) || isnan(tcas)) return efb_ref_or_nan(refs.transponder_mode, 1);
    return on < 0.5 ? 1 : alt < 0.5 ? 2 : tcas > 1.5 ? 7 : tcas > 0.5 ? 6 : 3;
}
/* FlyByWire's simulation rate: X-Plane's speed factor; while paused the last one */
static int fp_sim_rate(void)
{
    static int last = 1;
    int rate = fp_ref_int(FPR_SPEED, 1);
    if (rate >= 1) last = rate;
    return last;
}
static int fp_replay(void) { return fp_ref_int(FPR_REPLAY, 0); }
static const char *fp_setting(const char *key, const char *fallback)
{
    const char *v = fp_store_get(&fp_store, key);
    return v && strcmp(v, "%") ? v : fallback;
}
const char *a380x_efb_setting(const char *key, const char *fallback) { return fp_setting(key, fallback); }
unsigned a380x_efb_settings_revision(void) { return fp_store.rev; }

/* ---- Files in X-Plane's preferences folder --------------------------------------------------------------- */
static int fp_prefs_path(const char *name, char *path, size_t size)
{
    size_t n;
    if (!efb_gpws_prefs_path(path, size) || (n = strlen(path)) < 7) return 0;
    return snprintf(path + n - 7, size - n + 7, "%s", name) < (int)(size - n + 7);   /* ..._efb.prf -> ..._flypad.prf */
}
static FILE *fp_file_begin(const char *name, char path[1200], char part[1210])
{
    return fp_prefs_path(name, path, 1200) ? a380x_prefs_begin(path, part, 1210) : NULL;
}
static void fp_store_load(void)
{
    char path[1200];
    FILE *f;
    memset(&fp_store, 0, sizeof(fp_store));
    if (fp_prefs_path("flypad.prf", path, sizeof(path)) && (f = fopen(path, "r"))) { fp_store_read(&fp_store, f); fclose(f); }
    fp_store.rev = efb_epoch % 9000u * 1000u + 1u;   /* a page that outlived the plugin must not know this one */
}
static void fp_store_save(void)
{
    char path[1200], part[1210];
    FILE *f;
    if (!fp_store.dirty) return;
    if ((f = fp_file_begin("flypad.prf", path, part)) != NULL) {
        fp_store_write(&fp_store, f);
        if (a380x_prefs_end(f, path, part)) { fp_store.dirty = fp_store_failed = 0; return; }
    }
    fp_store_wait = 30.0;        /* no room or no access at the moment: tried again */
    if (!fp_store_failed) set_refusal("The tablet's settings cannot be saved in X-Plane's preferences folder at the moment");
    fp_store_failed = 1;
}
/* Settings the aircraft itself follows */
static void fp_store_apply(void)
{
    const char *v = fp_setting("CONFIG_USING_METRIC_UNIT", NULL);
    if (v) metric_units = strcmp(v, "0") && strcmp(v, "false");
    v = fp_setting("REFUEL_RATE_SETTING", "0");
    refuel_rate = v[0] == '1' ? 1 : v[0] == '2' ? 2 : 0;
    v = fp_setting("CONFIG_ALIGN_TIME", "REAL");
    fp_align_time = !strcmp(v, "INSTANT") ? 1 : !strcmp(v, "FAST") ? 2 : 0;
}
static double fp_boarding_step_s(void)
{
    const char *v = fp_setting("CONFIG_BOARDING_RATE", "REAL");
    return !strcmp(v, "INSTANT") ? 0.0 : !strcmp(v, "FAST") ? 0.5 : 5.0;
}

/* Units and brightness changed on another panel: the page's settings follow. */
static void fp_set(const char *key, const char *value) { fp_store_set(&fp_store, key, value); fp_store_wait = 1.5; }
static void fp_set_metric(int on) { fp_set("CONFIG_USING_METRIC_UNIT", on ? "true" : "false"); metric_units = on != 0; }
static void fp_set_brightness(int percent)
{
    char text[8];
    brightness = percent < 5 ? 5 : percent > 100 ? 100 : percent;
    snprintf(text, sizeof(text), "%d", brightness);
    fp_set("EFB_USING_AUTOBRIGHTNESS", "0");
    fp_set("EFB_BRIGHTNESS", text);
}

/* ---- Cabin and fuel --------------------------------------------------------------------------------------- */
static void fp_payload_write(void)
{
    double kg = fp_payload_kg(&fp_cabin);
    if (kg > MAX_PAYLOAD_KG) {
        if (!fp_payload_limited) set_refusal("X-Plane carries %s of payload at most: %s stay on the ground", efb_mass(MAX_PAYLOAD_KG), efb_mass(kg - MAX_PAYLOAD_KG));
        fp_payload_limited = 1;
        kg = MAX_PAYLOAD_KG;
    } else fp_payload_limited = 0;
    if (refs.payload) XPLMSetDataf(refs.payload, (float)kg);
    load_applied_kg = (float)kg;
    fp_cabin_own = 1;
}
/* X-Plane's payload was set elsewhere (its Weight & Balance window, a saved situation): show that load.
 * Passengers with their bags first, what is left as freight; mass that fits nowhere stays in the balance only. */
static void fp_cabin_follow(double live_kg)
{
    A380XEfbLoad load;
    double each = fp_cabin.pax_kg + fp_cabin.bag_kg;
    int pax = each > 0.0 && live_kg > 0.0 ? (int)floor(live_kg / each + 0.5) : 0;
    if (pax > 484) pax = 484;
    if (pax * each > live_kg) pax = (int)floor(live_kg / each);
    a380x_efb_load_distribute(pax, live_kg > pax * each ? live_kg - pax * each : 0.0, &load);
    fp_cabin_from_classes(&fp_cabin, load.pax, load.cargo_kg);
    load_applied_kg = (float)live_kg;
    fp_cabin_own = 0;
}
static unsigned turn_doors(unsigned open);  /* a380x_turnaround.inc: who may use them, and what still has to wait */
static unsigned fp_boarding_doors(void)
{
    unsigned open = 0;
    int i;
    for (i = 0; i < FP_BOARD_DOORS; ++i) if (efb_door_ratio(fp_board_door[i]) > 0.995f) open |= 1u << i;
    return turn_doors(open);
}
/* 1 = somebody the plan names is still missing (or still has to leave): the purser's answer about the boarding */
static int fp_boarding_open(void)
{
    int i;
    for (i = 0; i < FP_STATIONS; ++i) if (fp_cabin.seat[i] != fp_cabin.want[i]) return 1;
    return fp_cabin.boarding;
}
static void fp_board(int start)
{
    if (!start) { fp_cabin.boarding = 0; return; }
    if (fp_boarding_step_s() > 0.0 && !fp_loading_ok()) {
        set_refusal("Boarding needs the aircraft parked with all engines off (or Boarding Time: Instant)");
        return;
    }
    fp_cabin.boarding = 1;
    fp_cabin.wait = 0.0;
    if (fp_boarding_step_s() <= 0.0 && fp_cabin_step(&fp_cabin, 0.0, 0.0, fp_boarding_doors())) fp_payload_write();
}
static void fp_refuel(int start)
{
    if (!start) { refuel_active = 0; return; }
    if (fuel_target_kg < 0) fuel_target_kg = get_float(refs.fuel_total);
    if (refuel_rate == 2) { fuel_write((float)fuel_target_kg); refuel_active = 0; return; }
    if (!fp_loading_ok()) {
        set_refusal("Refuelling needs the aircraft parked with all engines off (or Refuel Time: Instant)");
        return;
    }
    efb_refuel_begin();
}
/* The inputs of the load sheet (a380x_wb.c) for a cabin load with the fuel on board. `rest_kg`: payload X-Plane
 * carries beyond what the seats and holds show (only after a payload set outside the flyPad), kept in the holds. */
static void fp_balance_in(const uint64_t *seats, const double *hold, double rest_kg, A380XWbIn *in)
{
    float fuel[A380X_WB_TANKS] = {0};
    double room = 0.0;
    int i;
    memset(in, 0, sizeof(*in));
    in->oew_kg = fp_ref(FPR_OEW, 0.0);
    fp_cabin_pax(seats, in->pax);
    in->pax_kg = fp_cabin.pax_kg;
    for (i = 0; i < FP_HOLDS; ++i) { in->cargo_kg[i] = hold[i]; room += fp_hold_max_kg[i]; }
    if (rest_kg > 1.0) for (i = 0; i < FP_HOLDS; ++i) in->cargo_kg[i] += rest_kg * fp_hold_max_kg[i] / room;
    if (refs.fuel) XPLMGetDatavf(refs.fuel, fuel, 0, A380X_WB_TANKS);
    for (i = 0; i < A380X_WB_TANKS; ++i) in->fuel_kg[i] = fuel[i];
}
static double fp_rest_kg(void)
{
    double live = refs.payload ? (double)XPLMGetDataf(refs.payload) : 0.0;
    return fp_cabin.boarding || !isfinite(live) ? 0.0 : live - fp_payload_kg(&fp_cabin);
}
int a380x_efb_payload_split(int pax[7], double *pax_kg, double cargo_kg[3])
{
    A380XWbIn in;
    int i;
    fp_balance_in(fp_cabin.seat, fp_cabin.hold, fp_rest_kg(), &in);
    for (i = 0; i < A380X_WB_CABINS; ++i) pax[i] = in.pax[i];
    for (i = 0; i < A380X_WB_HOLDS; ++i) cargo_kg[i] = in.cargo_kg[i];
    *pax_kg = in.pax_kg;
    return fp_cabin_own;
}

/* ---- Light presets: the glareshield knobs (their up / down commands) and X-Plane's brightness switches ------ */
static const char *const fp_light_knobs[] = {
    "a380x/xp12/lighting/captain_flood", "a380x/xp12/lighting/integral", "a380x/xp12/lighting/lcd",
    "a380x/xp12/lighting/first_officer_flood", "a380x/xp12/cockpit/pedestal_flood_lt",
    "a380x/xp12/cockpit/reading_light_left", "a380x/xp12/cockpit/reading_light_right",
    /* new knobs go at the end: saved presets hold the values by position */
    "a380x/xp12/cockpit/pedestal_panel_lt", "a380x/xp12/cockpit/pedestal_glareshield_lt", "a380x/xp12/cockpit/pedestal_ambient_lt"
};
#define FP_KNOBS ARRAY_LEN(fp_light_knobs)
static void fp_light_key(int preset, int part, char *key, size_t size) { snprintf(key, size, "XP_LIGHTS_%d_%d", preset, part); }
static void fp_lights_save(int preset)
{
    char key[32], text[FP_STORE_VALUE] = "";
    float v[32] = {0};
    int i, part, saved;
    if (preset < 1 || preset > 8) return;
    for (i = 0; i < FP_KNOBS; ++i) {
        XPLMDataRef ref = XPLMFindDataRef(fp_light_knobs[i]);
        snprintf(text + strlen(text), sizeof(text) - strlen(text), "%s%d", i ? "_" : "", ref ? (int)lround(fp_value(ref) * 100.0) : -1);
    }
    fp_light_key(preset, 0, key, sizeof(key));
    saved = fp_store_set(&fp_store, key, text) > 0;
    for (part = 1; part <= 3; ++part) {   /* 16 + 16 instrument knobs, 4 panel knobs */
        int n = part == 3 ? 4 : 16, from = part == 2 ? 16 : 0;
        XPLMDataRef ref = fp_refs[part == 3 ? FPR_PANEL_LT : FPR_INSTRUMENT_LT];
        text[0] = 0;
        memset(v, 0, sizeof(v));
        if (ref) XPLMGetDatavf(ref, v, from, n);
        for (i = 0; i < n; ++i) snprintf(text + strlen(text), sizeof(text) - strlen(text), "%s%d", i ? "_" : "", (int)lroundf(v[i] * 100.0f));
        fp_light_key(preset, part, key, sizeof(key));
        saved &= fp_store_set(&fp_store, key, text) > 0;
    }
    if (!saved) set_refusal("The flyPad's settings are full: the light preset was not saved");
    fp_store_wait = 1.5;
}
static int fp_numbers(const char *text, int *out, int max)
{
    int n = 0;
    while (text && *text && n < max) {
        char *end;
        long v = strtol(text, &end, 10);
        if (end == text) break;
        out[n++] = (int)v;
        text = *end == '_' ? end + 1 : end;
    }
    return n;
}
/* A preset that was never saved sets every light to half, as FlyByWire's does. */
static void fp_lights_load(int preset)
{
    char key[32], name[96];
    int v[32], n, i, part, saved;
    if (preset < 1 || preset > 8) return;
    fp_light_key(preset, 0, key, sizeof(key));
    n = fp_numbers(fp_store_get(&fp_store, key), v, FP_KNOBS);
    if (!(saved = n > 0)) for (n = 0; n < FP_KNOBS; ++n) v[n] = 50;
    for (i = 0; i < n; ++i) {
        XPLMDataRef ref = XPLMFindDataRef(fp_light_knobs[i]);
        int guard, now;
        if (!ref || v[i] < 0) continue;
        for (guard = 0; guard < 24 && abs(now = (int)lround(fp_value(ref) * 100.0) - v[i]) >= 3; ++guard) {
            XPLMCommandRef step;
            snprintf(name, sizeof(name), "%s_%s", fp_light_knobs[i], now > 0 ? "down" : "up");
            if (!(step = XPLMFindCommand(name))) break;
            XPLMCommandOnce(step);
            if ((int)lround(fp_value(ref) * 100.0) - v[i] == now) break;   /* at its stop */
        }
    }
    for (part = 1; part <= 3; ++part) {
        float f[16];
        XPLMDataRef ref = fp_refs[part == 3 ? FPR_PANEL_LT : FPR_INSTRUMENT_LT];
        fp_light_key(preset, part, key, sizeof(key));
        n = fp_numbers(fp_store_get(&fp_store, key), v, part == 3 ? 4 : 16);
        if (!saved) for (n = 0; n < (part == 3 ? 4 : 16); ++n) v[n] = 50;
        for (i = 0; i < n; ++i) f[i] = v[i] / 100.0f;
        if (ref && n) XPLMSetDatavf(ref, f, part == 2 ? 16 : 0, n);
    }
}

/* ---- Doors and ground services ---------------------------------------------------------------------------------- */
/* FlyByWire's flyPad knows no slides: its door buttons disarm the slide of the door they open and say so. With
 * EMERGENCY OPS on the door opens with its slide, as everywhere else; a ground service leaves such a door shut. */
static void fp_door(int door, int open, int service)
{
    if (open && efb_slide_holds(door)) {
        if (emergency_ops && service) { set_refusal("EMERGENCY OPS is on and the %s slide is armed: the door stays closed", a380x_efb_door_name(door)); return; }
        if (!emergency_ops) {
            slide_armed[door] = 0;
            set_notice("%s slide disarmed, door opening", a380x_efb_door_name(door));
        }
    }
    efb_door_go(door, open);
}
/* A service's doors, as long as no other one still needs them */
static void fp_service_doors(int i, int open)
{
    unsigned others = 0;
    int k;
    if ((int)(fp_service_open >> i & 1u) == open) return;
    fp_service_open ^= 1u << i;
    for (k = 0; k < GS_PAGE_SERVICES; ++k) if (k != i && fp_service_open & 1u << k) others |= gs_services[k].doors;
    for (k = 0; k < A380X_EFB_DOORS; ++k) if (gs_services[i].doors & ~others & GS_DOOR(k)) { if (open) fp_door(k, 1, 1); else efb_door_go(k, 0); }
}
/* X-Plane's ground air valve: open while the air starter unit stands at the aircraft (a380x_eng_start.inc reads it) */
static void fp_ground_air(int on) { if (fp_refs[FPR_GROUND_AIR]) XPLMSetDatai(fp_refs[FPR_GROUND_AIR], on); }
static void jetway_order(int come);         /* a380x_jetway.inc */
static void jetway_update(double real, double sim);
static void jetway_reset(void);
static int jetway_tug_may_come(void);
static int jetway_before_stairs(void);
static void turn_update(double dt);         /* a380x_turnaround.inc */
static void turn_reset(void);
static void fp_service(int i, int on)
{
    if (i == GS_JETWAY) { jetway_order(on); return; }
    if (on && !fp_standing()) { set_refusal("Ground services need the aircraft parked on the ground"); return; }
    if (on && fp_push.stage) { set_refusal("The pushback tug is here: release it before calling ground services"); return; }
    if (on && i == GS_STAIRS && fp_service_stage(&fp_services, GS_JETWAY) != FP_SVC_AWAY) {
        set_refusal(fp_services.on[GS_JETWAY] ? "The jet bridge takes this door: detach it first" : "The jet bridge is still leaving: call the stairs when it is away");
        return;
    }
    if (on && i == GS_STAIRS && jetway_before_stairs()) { set_refusal("No room for the stairs at this stand: call the jet bridges"); return; }
    if (!fp_service_set(&fp_services, i, on)) return;
    if (!on && i == GS_GPU && gpu_connected()) gpu_toggle();
    if (!on && i == GS_ASU) fp_ground_air(0);
    if (!on && i == GS_FUEL && refuel_active) { refuel_active = 0; set_notice("Refuelling stopped: the fuel truck leaves"); }
    fp_service_doors(i, gs_doors_open(&gs_services[i], on, fp_services.in[i], fp_services.out[i]));
}
static void fp_services_release(unsigned keep)
{
    int i;
    for (i = 0; i < GS_PAGE_SERVICES; ++i) if (!(keep & 1u << i)) fp_service(i, 0);
}
/* Ground power also comes and goes by a preset, the start at the gate, a key or when the aircraft rolls: the carts follow */
static void fp_gpu_follow(unsigned arrived)
{
    int now = gpu_connected();
    if (arrived & 1u << GS_GPU && !now) { gpu_toggle(); now = gpu_connected(); }
    else if (now && !fp_gpu_was && !fp_services.on[GS_GPU]) fp_service_there(&fp_services, GS_GPU);
    else if (!now && fp_gpu_was) fp_service_set(&fp_services, GS_GPU, 0);
    fp_gpu_was = now;
}
static int fp_chocked(void)
{
    int chocks[10] = {0}, n = efb_extra_refs[EX_CHOCKS] ? XPLMGetDatavi(efb_extra_refs[EX_CHOCKS], chocks, 0, 10) : 0, i;
    for (i = 0; i < n; ++i) if (chocks[i]) return 1;
    return 0;
}
static void fp_services_update(double dt)
{
    unsigned arrived;
    int i, beacon = refs.beacon && XPLMGetDatai(refs.beacon) != 0;
    if (!on_ground()) {
        if (fp_services.on[GS_ASU]) fp_ground_air(0);
        memset(&fp_services, 0, sizeof(fp_services)); fp_service_open = 0;
        return;
    }
    if (!fp_standing()) fp_services_release(1u << GS_JETWAY);      /* the jet bridges have rules of their own */
    else if (beacon && !fp_beacon_was) fp_services_release(1u << GS_JETWAY | 1u << GS_GPU | 1u << GS_ASU);   /* the stand is cleared; power and air may start an engine */
    fp_beacon_was = beacon;
    arrived = fp_services_step(&fp_services, dt);
    fp_gpu_follow(arrived);
    if (arrived & 1u << GS_ASU) fp_ground_air(1);
    fp_services.in[GS_CHOCKS] = fp_services.on[GS_CHOCKS] = fp_chocked();
    for (i = GS_STAIRS; i < GS_PAGE_SERVICES; ++i)      /* the aircraft rolls: its doors close at once */
        fp_service_doors(i, fp_standing() && (fp_services.on[i] || fp_service_open >> i & 1u) &&     /* a service that leaves opens no door again */
                            gs_doors_open(&gs_services[i], fp_services.on[i], fp_services.in[i], fp_services.out[i]));
    if (arrived) efb_changed();
}

/* ---- Pushback ------------------------------------------------------------------------------------------------ */
static void fp_push_stage(int stage, double wait)
{
    fp_push.stage = stage;
    fp_push.wait = wait;
    fp_push.hdg = fp_push.spd = fp_push.release = fp_push.brake_said = 0;
    fp_push.quiet = 0.0;
    fp_push.move.speed = fp_push.move.steer_deg = 0.0;
    if (stage != 2) fp_push.straight = 0;
    fp_service_set(&fp_services, GS_TUG, stage == 2 || (stage == 1 && jetway_tug_may_come()));
    efb_changed();
}
/* X-Plane's own pushback or BetterPushback moves the aircraft: two tugs would fight each other. */
static int fp_push_foreign(void)
{
    if (efb_extra_refs[EX_PUSHBACK] && XPLMGetDatai(efb_extra_refs[EX_PUSHBACK])) { set_refusal("X-Plane's own pushback is connected: stop it first"); return 1; }
    if (fp_native(FPN_BP_STARTED) > 0.5 || fp_native(FPN_BP_CONNECTED) > 0.5) { set_refusal("BetterPushback is active: finish it first"); return 1; }
    return 0;
}
static void fp_push_system(int on)
{
    if (on && !on_ground()) { set_refusal("Pushback is ground-only"); return; }
    if (on && fp_push_foreign()) return;
    fp_push.enabled = on != 0;
    if (!on && fp_push.stage == 1) fp_push_stage(3, 3.0);
    if (!on && fp_push.stage == 2) fp_push.release = 1;
}
static void fp_push_call(int state)
{
    if (state < 3) {
        if (fp_push.stage == 2) fp_push.release = 0;
        if (fp_push.stage == 1 || fp_push.stage == 2) return;
        if (!fp_push.enabled) { set_refusal("Switch the pushback system on first"); return; }
        if (!fp_standing()) { set_refusal("The tug needs the aircraft standing on the ground"); return; }
        if (fp_push_foreign()) return;
        fp_services_release(1u << GS_GPU | 1u << GS_ASU);      /* an engine may need them: they leave when it starts to move */
        fp_push_stage(1, 0.0);
    } else if (fp_push.stage == 1) fp_push_stage(3, 3.0);
    else if (fp_push.stage == 2) fp_push.release = 1;
}
static void fp_push_update(double dt)
{
    double vx, vz, yaw;
    int brake, hold;
    if (!fp_push.stage || !(dt > 0.0)) return;
    if (!on_ground()) { fp_push_stage(0, 0.0); fp_push.enabled = 0; return; }
    if (fp_push.stage == 1) {          /* attached when it is at the nose gear and the others are gone */
        int i, away = fp_service_stage(&fp_services, GS_TUG) == FP_SVC_THERE;
        if (!fp_services.on[GS_TUG] && jetway_tug_may_come()) fp_service_set(&fp_services, GS_TUG, 1);
        for (i = 0; i < GS_PAGE_SERVICES; ++i) if (i != GS_GPU && i != GS_ASU && fp_services.in[i] > 0.0) away = 0;
        if (away) fp_push_stage(2, 0.0);
        return;
    }
    if (fp_push.stage == 3) { if ((fp_push.wait -= dt) <= 0.0) fp_push_stage(0, 0.0); return; }
    if (!fp_push.release && fp_push_foreign()) fp_push.release = 1;
    if (fp_push.straight) { fp_push.spd = -50; fp_push.hdg = 0; }
    /* nobody at the tablet that commands the tug: it stops */
    fp_push.quiet = tablets[0].web_live || tablets[1].web_live ? 0.0 : fp_push.quiet + dt;
    if (fp_push.quiet > 2.0 && fp_push.spd && !fp_push.straight) { fp_push.spd = 0; efb_changed(); }
    brake = parking_brake_set();
    /* ground power and the air starter stand within reach of its front: they leave before it moves or turns */
    hold = !gs_tug_free(fp_services.in, fp_services.out);
    if (hold && fp_push.spd && !brake && !fp_push.release && (fp_services.on[GS_GPU] || fp_services.on[GS_ASU])) {
        fp_service(GS_GPU, 0);
        fp_service(GS_ASU, 0);
        set_notice("Ground power and air leave first: the tug waits for them");
    }
    hold |= fp_push.release;
    fp_push_step(&fp_push.move, hold ? 0.0 : fp_push.spd / 100.0, hold ? 0.0 : fp_push.hdg / 100.0, brake, dt);
    /* it lets go with the nose wheels straight */
    if (fp_push.release && fabs(fp_push.move.speed) < 0.05 && fabs(fp_push.move.steer_deg) < 0.5) { fp_push_stage(3, 3.0); return; }
    if (brake && fabs(fp_push.move.speed) < 0.02) return;   /* X-Plane holds it on its brakes */
    if (!fp_refs[FPR_VX] || !fp_refs[FPR_VZ]) return;
    fp_push_motion(&fp_push.move, fp_ref(FPR_PSI, fp_ref(FPR_HDG_T, 0.0)), &vx, &vz, &yaw);
    XPLMSetDataf(fp_refs[FPR_VX], (float)vx);
    XPLMSetDataf(fp_refs[FPR_VZ], (float)vz);
    if (fp_refs[FPR_YAW_RATE]) XPLMSetDataf(fp_refs[FPR_YAW_RATE], (float)yaw);
}
/* The same services from the ISCS page and from the tablet without its web page */
static void fp_ground_key(int key)
{
    int i, any = 0;
    switch (key) {
    case FP_KEY_GPU: fp_service(GS_GPU, !fp_services.on[GS_GPU]); break;
    case FP_KEY_JETWAY: fp_service(GS_JETWAY, !fp_services.on[GS_JETWAY]); break;
    case FP_KEY_SERVICES:          /* stairs (not beside a jet bridge), cargo, catering and fuel: all come or all go */
        for (i = GS_STAIRS; i <= GS_FUEL; ++i) any |= fp_services.on[i];
        for (i = GS_STAIRS; i <= GS_FUEL; ++i) if (any || i != GS_STAIRS || !(fp_services.on[GS_JETWAY] || jetway_before_stairs())) fp_service(i, !any);
        break;
    case FP_KEY_PUSH:              /* the tug comes and pushes straight back until it is stopped */
        fp_push_system(1);
        if (fp_push.enabled) fp_push_call(0);
        fp_push.straight = fp_push.stage == 1 || fp_push.stage == 2;
        break;
    case FP_KEY_PUSH_STOP: fp_push_call(3); break;
    default: break;
    }
}
/* Rudder pedals and stick steer the tug: what the page reads from them, without the noise around the middle */
static double fp_push_axis(int ref)
{
    double v = fp_push.stage == 2 ? fp_ref(ref, 0.0) * 100.0 : 0.0;
    return fabs(v) < 5.0 ? 0.0 : efb_round(v, 2.0);
}

/* ---- Text for the page: SimBrief, FlyByWire's public API, X-Plane's METAR and runways ------------------------------ */
static void fp_blob_free(FpBlob *b) { free(b->data); memset(b, 0, sizeof(*b)); }
static void fp_blob_fail(FpBlob *b, const char *why) { b->state = 3; snprintf(b->error, sizeof(b->error), "%s", why && why[0] ? why : "Not available"); }
static void fp_blob_set(FpBlob *b, const char *data, size_t size)
{
    if (!size) { fp_blob_fail(b, NULL); return; }
    b->data = (char *)malloc(size + 1);
    if (!b->data) { fp_blob_fail(b, "Out of memory"); return; }
    memcpy(b->data, data, size);
    b->data[size] = 0;
    b->size = size;
    b->state = 2;
}
/* SimBrief: one request at a time for both tablets and the MFD. A running request for the same user is ours too;
 * another one is waited for, also when it began before this tablet had taken its answer. kind 4: only asks whether
 * SimBrief knows the ID. */
static int fp_blob_waits(const FpBlob *b) { return b->state == 1 && (b->kind == 1 || b->kind == 4) && b->started; }
static void fp_blob_simbrief(int tablet)
{
    FpBlob *b = &fp_blob[tablet];
    const int check = b->kind == 4, ours = check == a380x_simbrief_checking() && !strcmp(b->what, a380x_simbrief_fetching());
    const char *data;
    size_t size = 0;
    if (a380x_simbrief_status() == A380X_SB_BUSY) { b->started = ours; return; }
    if (!b->started || !ours) {
        if (fp_blob_waits(&fp_blob[!tablet])) return;      /* first the other tablet takes its answer */
        if ((b->started = check ? a380x_simbrief_check(b->what) : a380x_simbrief_fetch_for(b->what)) == 0) fp_blob_fail(b, a380x_simbrief_message());
        return;
    }
    data = a380x_simbrief_status() == A380X_SB_FAILED ? NULL : check ? a380x_simbrief_checked(&size) : a380x_simbrief_raw(&size);
    if (data && size) fp_blob_set(b, data, size); else fp_blob_fail(b, a380x_simbrief_message());
}
/* FlyByWire's API and the pilot's charts: one request at a time per tablet, on a worker thread. One the page has
 * given up still has to end. */
typedef struct {
    int (*get)(int slot, const char *what);
    int (*poll)(int slot, const char **data, size_t *size, const char **error);
    void (*free)(int slot);
} FpWorker;
static const FpWorker fp_web = {a380x_web_get, a380x_web_poll, a380x_web_free};
static const FpWorker fp_charts = {a380x_charts_get, a380x_charts_poll, a380x_charts_free};
static void fp_blob_worker(FpBlob *b, int slot)
{
    const FpWorker *w = b->kind == 3 ? &fp_charts : &fp_web;
    const char *data = NULL, *error = NULL;
    size_t size = 0;
    int state = w->poll(slot, &data, &size, &error);
    if (b->started) {
        if (!state) return;
        if (state > 0) fp_blob_set(b, data, size); else fp_blob_fail(b, error);
        w->free(slot);
    } else {
        if (state) w->free(slot);
        b->started = w->get(slot, b->what);
    }
}
static void fp_blob_update(void)
{
    int t;
    for (t = 0; t < 2; ++t) {
        FpBlob *b = &fp_blob[t];
        if (b->state != 1) continue;
        if (b->kind == 1 || b->kind == 4) fp_blob_simbrief(t); else fp_blob_worker(b, t);
        if (b->state != 1) efb_changed();
    }
}
/* A tablet waits for the running SimBrief request: its page shows the failure by itself. */
static int fp_simbrief_asked(void)
{
    return fp_blob_waits(&fp_blob[0]) || fp_blob_waits(&fp_blob[1]);
}
typedef struct { char buffer[150]; } FpString150;
typedef void (*FpMetarFn)(const char *, FpString150 *);
static int fp_request(int tablet, const char *id, const char *what)
{
    FpBlob *b = &fp_blob[tablet];
    if (strspn(what, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789/?=&.-_") != strlen(what) ||
        strstr(what, "..") || strstr(what, "//")) return 0;
    fp_blob_free(b);
    snprintf(b->id, sizeof(b->id), "%s", id);
    b->state = 1;
    if (!strcmp(what, "simbrief-last")) {   /* the plan the other tablet imported */
        size_t size = 0;
        const char *plan = a380x_simbrief_raw(&size);
        if (plan && size) fp_blob_set(b, plan, size); else fp_blob_fail(b, "No SimBrief plan has been read yet");
    } else if (!strncmp(what, "simbrief/", 9) || !strncmp(what, "sbcheck/", 8)) {
        b->kind = !strncmp(what, "simbrief/", 9) ? 1 : 4;
        snprintf(b->what, sizeof(b->what), "%.47s", strchr(what, '/') + 1);
        if (!b->what[0]) fp_blob_fail(b, "No SimBrief ID: enter it in Settings, 3rd Party Options");
        else fp_blob_simbrief(tablet);
    } else if (!strncmp(what, "xpmetar/", 8)) {
        FpMetarFn metar = (FpMetarFn)XPLMFindSymbol("XPLMGetMETARForAirport");
        FpString150 text;
        memset(&text, 0, sizeof(text));
        if (metar) metar(what + 8, &text);
        text.buffer[sizeof(text.buffer) - 1] = 0;
        if (text.buffer[0]) fp_blob_set(b, text.buffer, strlen(text.buffer));
        else fp_blob_fail(b, "No METAR available");
    } else if (!strncmp(what, "airport/", 8)) {
        static char text[12000];
        int size = a380x_fms_airport_text(what + 8, text, sizeof(text));
        if (size > 0) fp_blob_set(b, text, (size_t)size);
        else fp_blob_fail(b, "X-Plane's navigation data does not have this airport");
    } else if (!strncmp(what, "metar/", 6) || !strncmp(what, "taf/", 4) || !strncmp(what, "atis/", 5) || !strncmp(what, "api/v1/atc?", 11)) {
        b->kind = 2;
        snprintf(b->what, sizeof(b->what), "/%s", what);
        fp_blob_worker(b, tablet);
    } else if (!strcmp(what, "charts") || !strncmp(what, "chart/", 6)) {
        b->kind = 3;
        snprintf(b->what, sizeof(b->what), "%s", what);
        fp_blob_worker(b, tablet);
    } else { fp_blob_free(b); return 0; }
    return 1;
}

/* ---- Actions ------------------------------------------------------------------------------------------------------ */
static int fp_number(const char *text, double *out)
{
    char *end;
    if (!text[0] || strspn(text, "0123456789.-") != strlen(text)) return 0;
    *out = strtod(text, &end);
    return !*end && isfinite(*out) && fabs(*out) < 1e16;
}
static void fp_preset(int preset)
{
    int active = elec_native_int("a380x/xp12/elec/preset/active", 0);
    if (!elec_network_active()) { if (preset) efb_preset_run(preset); return; }
    if (preset && elec_native_int("a380x/xp12/elec/preset/expedited", 0) != fp_expedite) run_command("a380x/xp12/elec/preset/expedite_toggle");
    if (!preset) preset = active;                    /* 0 stops the one that runs: its command again */
    else if (preset == active) return;
    if (preset) native_preset(preset);
}
/* "fp <name> <number >= 0>"; 0 = the page asked for something that does not exist */
static int fp_variable(int tablet, const char *name, double value)
{
    static const char *const services[GS_PAGE_SERVICES] = {"svcjet", "svcstairs", "svcbags", "svccater", "svcfuel", "svcgpu", "svcasu", "svcacu", "svcwater"};
    int v = value > 2e9 ? 2000000000 : (int)value, i;
    for (i = 0; i < GS_PAGE_SERVICES; ++i) if (!strcmp(name, services[i])) { fp_service(i, v != 0); return 1; }
    if (!strcmp(name, "typing")) tablets[tablet].typing = v != 0;
    else if (!strcmp(name, "screen")) { tablets[tablet].screen_on = v != 0; if (!v) tablets[tablet].checklists = 0; }
    else if (!strcmp(name, "checklists")) tablets[tablet].checklists = v != 0;
    else if (!strcmp(name, "storerev")) tablets[tablet].store_seen = (unsigned)v;
    else if (!strcmp(name, "fuel")) fuel_target_kg = fmin(value, max_fuel_kg());
    else if (!strcmp(name, "refuel")) fp_refuel(v);
    else if (!strcmp(name, "board")) fp_board(v);
    else if (!strcmp(name, "paxkg")) { if (value < 1 || value > 300) return 0; fp_cabin.pax_kg = value; if (fp_cabin_own) fp_payload_write(); }
    else if (!strcmp(name, "bagkg")) { if (value > 250) return 0; fp_cabin.bag_kg = value; }
    else if (!strcmp(name, "preset")) { if (v > 5) return 0; fp_preset(v); }
    else if (!strcmp(name, "expedite")) {
        fp_expedite = v != 0;
        if (elec_network_active() && elec_native_int("a380x/xp12/elec/preset/expedited", 0) != fp_expedite)
            run_command("a380x/xp12/elec/preset/expedite_toggle");
    } else if (!strcmp(name, "lightload")) fp_lights_load(v);
    else if (!strcmp(name, "lightsave")) { if (v < 1 || v > 8) return 0; fp_lights_save(v); }
    else if (!strcmp(name, "parkbrk")) {
        if (refs.parking_brake && (parking_brake_set() != (v != 0) || (v && get_float(refs.parking_brake) < 0.9f))) {   /* the handle itself, as the brake key does: also from "partly set" */
            run_command(v ? "sim/flight_controls/park_brake_set" : "sim/flight_controls/park_brake_release");
            XPLMSetDataf(refs.parking_brake, v ? 1.0f : 0.0f);
        }
    } else if (!strcmp(name, "pushsys")) fp_push_system(v);
    else if (!strcmp(name, "pushstate")) { if (v > 3) return 0; fp_push_call(v); }
    else if (!strcmp(name, "pushhdg")) { if (v > 200) return 0; fp_push.straight = 0; fp_push.hdg = fp_push.stage == 2 ? v - 100 : 0; }
    else if (!strcmp(name, "pushspd")) {
        int was = fp_push.spd;
        if (v > 200) return 0;
        fp_push.straight = 0;
        fp_push.spd = fp_push.stage == 2 ? v - 100 : 0;
        if (!fp_push.spd) fp_push.brake_said = 0;
        else if (!was && !fp_push.brake_said && parking_brake_set()) {
            set_refusal("Release the parking brake: the tug cannot move the aircraft");
            fp_push.brake_said = 1;
        }
    } else if (!strcmp(name, "aligntime")) { if (v > 2) return 0; fp_align_time = v; }
    else if (!strcmp(name, "com1") || !strcmp(name, "com1s")) {
        XPLMDataRef ref = name[4] ? refs.com1_standby : refs.com1;
        if (v < 118000 || v > 136992) return 0;
        if (ref) XPLMSetDatai(ref, v);
    } else if (!strcmp(name, "simrate")) {
        int rate = fp_sim_rate();
        if (fp_paused()) { set_refusal("X-Plane is paused: the simulation rate stays as it is"); return 1; }
        rate = v ? (rate >= 8 ? 8 : rate * 2) : (rate <= 1 ? 1 : rate / 2);
        if (fp_refs[FPR_SPEED]) XPLMSetDatai(fp_refs[FPR_SPEED], rate);
    } else if (!strcmp(name, "dooropen") || !strcmp(name, "doorclose")) {
        if (v >= A380X_EFB_DOORS) return 0;
        if (!on_ground()) set_refusal("Door controls are ground-only");
        else if (name[4] != 'o' || fp_doors_may_open()) fp_door(v, name[4] == 'o', 0);
    } else return 0;
    return 1;
}
/* The page saved a setting: what the aircraft follows changes at once. */
static int fp_save_setting(const A380XEfbAction *a)
{
    char key[FP_STORE_KEY];
    int saved = fp_store_action(&fp_store, a->argc, a->arg, key);
    if (!saved) return 0;
    if (saved < 0) { set_refusal("The flyPad's settings are full: this change is not saved"); return 1; }
    if (fp_store.dirty) fp_store_wait = 1.5;
    fp_store_apply();
    if (!strcmp(key, "CONFIG_OVERRIDE_SIMBRIEF_USERID")) {
        const char *id = fp_setting(key, "");
        if (strcmp(id, a380x_simbrief_pilot_id()) && !a380x_simbrief_set_pilot_id(id)) set_refusal("This SimBrief ID is not valid");
    }
    return 1;
}
/* -1 refused, 0 not for us, 1 done */
static int fp_action(int tablet, const A380XEfbAction *a)
{
    const char *v = a->verb;
    double number = 0.0;
    int i;
    if (!strcmp(v, "fp")) return a->argc == 2 && fp_number(a->arg[1], &number) && number >= 0 && fp_variable(tablet, a->arg[0], number) ? 1 : -1;
    if (!strcmp(v, "seat") || !strcmp(v, "hold")) {
        if (a->argc != 2 || !efb_arg_int(a, 0, 0, v[0] == 's' ? FP_STATIONS - 1 : FP_HOLDS - 1, &i) ||
            !fp_number(a->arg[1], &number) || number < 0) return -1;
        if (fp_cabin.boarding) return 1;
        return (v[0] == 's' ? fp_want_seats(&fp_cabin, i, (uint64_t)number) : fp_want_hold(&fp_cabin, i, number)) ? 1 : -1;
    }
    if (!strcmp(v, "store")) return fp_save_setting(a) ? 1 : -1;
    if (!strcmp(v, "lv")) {   /* <name> <number>, or of a whole number the bits <on> <off> */
        double off = 0.0;
        if (a->argc < 2 || a->argc > 3 || !fp_number(a->arg[1], &number) || (a->argc == 3 && !fp_number(a->arg[2], &off))) return -1;
        return (a->argc == 3 ? fp_shared_bits(&fp_shared, a->arg[0], number, off) : fp_shared_set(&fp_shared, a->arg[0], number)) ? 1 : -1;
    }
    if (!strcmp(v, "net")) return a->argc == 2 && strlen(a->arg[0]) < sizeof(fp_blob[0].id) && fp_request(tablet, a->arg[0], a->arg[1]) ? 1 : -1;
    if (!strcmp(v, "blob")) {
        FpBlob *b = &fp_blob[tablet];
        if (a->argc != 2 || strlen(a->arg[0]) >= sizeof(b->id) || !fp_number(a->arg[1], &number) || number < 0 || number > 1e9) return -1;
        if (strcmp(b->id, a->arg[0])) {   /* asked again after the plugin started anew */
            fp_blob_free(b);
            snprintf(b->id, sizeof(b->id), "%s", a->arg[0]);
            fp_blob_fail(b, "The request was lost; try again");
        } else b->offset = (unsigned long)number;
        return 1;
    }
    return 0;
}
/* a380x/xp12/efb/action_3, a key for the checklists: the tablet that shows the Checklists page completes its next item
 * (the captain's when both do); if none shows it, the first one that is on opens it at the list that is due
 * (xp-kit-flypad/src/checklists-command.tsx). */
static void fp_checklist_press(void)
{
    int i = tablets[0].checklists ? 0 : tablets[1].checklists ? 1 : tablets[0].screen_on ? 0 : 1;
    if (tablets[i].screen_on) ++tablets[i].check;
}
/* Messages for the pilot appear on the tablet that asked (-1: on both). */
static void fp_note_take(int tablet)
{
    if (note_serial == fp_note_seen) return;
    fp_note_seen = note_serial;
    snprintf(fp_note_text, sizeof(fp_note_text), "%s", note_text);
    note_text[0] = 0;
    fp_note_tablet = tablet;
    fp_note_kind = note_refusal;
    ++fp_note;
}

/* ---- Frame --------------------------------------------------------------------------------------------------------------- */
/* The order is the enum Sw of xp-kit-flypad/src/vars.ts; the values are those FlyByWire's checklists compare with. */
static void fp_switches_json(A380XEfbJson *j)
{
    static const char *const battery[4] = {"a380x/xp12/elec/pb/bat1", "a380x/xp12/elec/pb/bat_ess", "a380x/xp12/elec/pb/bat2", "a380x/xp12/elec/pb/bat_apu"};
    int i, automatic = 0, pumps = 0, pump[4] = {0}, stock[2] = {0};
    double trim = fp_ref(FPR_RUDDER_TRIM, 0.0) * 30.0;   /* degrees of rudder */
    if (elec_network_active()) { for (i = 0; i < 4; ++i) if (elec_native_int(battery[i], 1)) automatic |= 1 << i; }
    else {
        if (refs.batteries) XPLMGetDatavi(refs.batteries, stock, 0, 2);
        automatic = (stock[0] ? 3 : 0) | (stock[1] ? 12 : 0);
    }
    if (fp_refs[FPR_FUEL_PUMPS]) XPLMGetDatavi(fp_refs[FPR_FUEL_PUMPS], pump, 0, 4);
    for (i = 0; i < 4; ++i) pumps |= pump[i] != 0;
    for (i = 0; i < FP_PUMPS; ++i) pumps |= fp_value(fp_pumps[i]) > 0.5;
    a380x_efbj_array(j, "sw");
    a380x_efbj_int(j, NULL, checklist_condition_met(CHECK_SEATBELTS));
    a380x_efbj_int(j, NULL, checklist_condition_met(CHECK_BEACON));
    a380x_efbj_int(j, NULL, checklist_condition_met(CHECK_GEAR_DOWN));
    a380x_efbj_int(j, NULL, checklist_condition_met(CHECK_SPOILERS_ARMED));
    a380x_efbj_int(j, NULL, automatic);
    a380x_efbj_int(j, NULL, fp_native(FPN_RTO) > 0.5);
    a380x_efbj_int(j, NULL, fp_ref_int(FPR_OXYGEN, 1) == 0);
    a380x_efbj_int(j, NULL, fp_natives[FPN_EMER_EXIT] ? 2 - (int)fp_native(FPN_EMER_EXIT) : 1);   /* ours: 0 OFF, 1 ARM, 2 ON */
    a380x_efbj_int(j, NULL, pumps);
    a380x_efbj_int(j, NULL, fp_native(FPN_WING_LT) > 0.5);
    a380x_efbj_number(j, NULL, efb_round(trim, 0.1), 1);
    a380x_efbj_end(j, ']');
}
static void fp_time_json(A380XEfbJson *j)
{
    static const int month_days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    double zulu = get_float(refs.zulu), local = fp_ref(FPR_LOCAL_TIME, zulu), sun = fp_ref(FPR_SUN, 45.0);
    int day = fp_ref_int(FPR_LOCAL_DATE, 0), month;
    time_t now = time(NULL);
    struct tm *today = localtime(&now), date;
    int year = today ? today->tm_year + 1900 : 2026;
    /* zulu date: the local date moved by the time zone (X-Plane knows no year: the computer's) */
    double zone = local - zulu;
    if (zone > 43200.0) zone -= 86400.0; else if (zone <= -43200.0) zone += 86400.0;
    if (zone <= -36000.0 && refs.longitude && get_double(refs.longitude) > 0.0) zone += 86400.0;   /* UTC+13 and +14, not -11 and -10 */
    if (local - zone < 0.0) --day; else if (local - zone >= 86400.0) ++day;
    day = ((day % 365) + 365) % 365;
    memset(&date, 0, sizeof(date));
    date.tm_year = year - 1900; date.tm_mon = 0; date.tm_mday = day + 1; date.tm_hour = 12; date.tm_isdst = -1;
    if (year % 4 == 0 && day >= 59) ++date.tm_mday;   /* local_date_days has no 29 February */
    if (mktime(&date) == (time_t)-1) date.tm_wday = 0;
    a380x_efbj_int(j, "dow", date.tm_wday);
    for (month = 0; month < 11 && day >= month_days[month]; ++month) day -= month_days[month];
    a380x_efbj_int(j, "day", day + 1);
    a380x_efbj_int(j, "month", month + 1);
    a380x_efbj_int(j, "zulu", (long)floor(zulu));
    a380x_efbj_int(j, "local", (long)floor(local));
    a380x_efbj_int(j, "abs", (long)floor(fp_ref(FPR_RUNTIME, 0.0)));
    a380x_efbj_int(j, "tod", sun > 6.0 ? 1 : sun > -6.0 ? 2 : 3);
    a380x_efbj_int(j, "rate", fp_sim_rate());
}
static void fp_cabin_json(A380XEfbJson *j)
{
    A380XWbIn in;
    A380XWbOut out[2];
    int i;
    a380x_efbj_object(j, "pax");
    a380x_efbj_array(j, "act"); for (i = 0; i < FP_STATIONS; ++i) a380x_efbj_u64(j, NULL, fp_cabin.seat[i]); a380x_efbj_end(j, ']');
    a380x_efbj_array(j, "des"); for (i = 0; i < FP_STATIONS; ++i) a380x_efbj_u64(j, NULL, fp_cabin.want[i]); a380x_efbj_end(j, ']');
    a380x_efbj_array(j, "cargo"); for (i = 0; i < FP_HOLDS; ++i) a380x_efbj_number(j, NULL, fp_cabin.hold[i], 2); a380x_efbj_end(j, ']');
    a380x_efbj_array(j, "cargoDes"); for (i = 0; i < FP_HOLDS; ++i) a380x_efbj_number(j, NULL, fp_cabin.hold_want[i], 2); a380x_efbj_end(j, ']');
    a380x_efbj_number(j, "paxKg", fp_cabin.pax_kg, 2);
    a380x_efbj_number(j, "bagKg", fp_cabin.bag_kg, 2);
    a380x_efbj_bool(j, "boarding", fp_cabin.boarding);
    a380x_efbj_end(j, '}');
    fp_balance_in(fp_cabin.seat, fp_cabin.hold, fp_rest_kg(), &in);
    a380x_wb_compute(&in, &out[0]);
    fp_balance_in(fp_cabin.want, fp_cabin.hold_want, 0.0, &in);
    a380x_wb_compute(&in, &out[1]);
    a380x_efbj_array(j, "wb");   /* ZFW, CG, GW, CG: loaded, then planned */
    for (i = 0; i < 2; ++i) {
        a380x_efbj_number(j, NULL, efb_round(out[i].zfw_kg, 1), 0); a380x_efbj_number(j, NULL, efb_round(out[i].zfw_cg_pct, 0.01), 2);
        a380x_efbj_number(j, NULL, efb_round(out[i].gw_kg, 1), 0); a380x_efbj_number(j, NULL, efb_round(out[i].gw_cg_pct, 0.01), 2);
    }
    a380x_efbj_end(j, ']');
}
static void fp_blob_json(A380XEfbJson *j, const FpBlob *b)
{
    a380x_efbj_object(j, "blob");
    a380x_efbj_string(j, "id", b->id);
    a380x_efbj_string(j, "state", b->state == 1 ? "waiting" : b->state == 2 ? "ready" : "failed");
    if (b->state == 3) a380x_efbj_string(j, "error", b->error);
    if (b->state == 2 && b->offset < b->size) {
        /* what the frame still holds: base64 is 4 characters for 3 bytes; 160 characters close the frame */
        size_t n = b->size - b->offset, room = j->cap > j->len + 160 ? (j->cap - j->len - 160) / 4 * 3 : 0;
        if (room > FP_BLOB_PIECE) room = FP_BLOB_PIECE;
        if (n > room) n = room;
        fp_base64((const unsigned char *)b->data + b->offset, n, fp_blob_text);
        a380x_efbj_int(j, "size", (long)b->size);
        a380x_efbj_int(j, "off", (long)b->offset);
        a380x_efbj_string(j, "data", fp_blob_text);
    }
    a380x_efbj_end(j, '}');
}
/* Nautical miles from the aircraft to the top of descent, negative behind it, NAN without one in the flight plan */
static double fp_tod_nm(void) { return fp_native(FPN_TOD_DIST); }
static int fp_tod_enabled(void) { return !strcmp(fp_setting("PAUSE_AT_TOD", "DISABLED"), "ENABLED"); }
static int fp_tod_armed(void)               /* in climb and cruise */
{
    const double phase = fp_native(FPN_PHASE);
    return fp_tod_enabled() && !fp_tod_paused && fp_tod_wait <= 0.0 && phase > 1.5 && phase < 3.5;
}

static void fp_json(A380XEfbJson *j, int tablet)
{
    double gs = fabs(get_float(refs.ground_speed));
    int i, engines[4] = {0};

    a380x_efbj_object(j, "fp");
    a380x_efbj_string(j, "xp", fp_version);
    a380x_efbj_string(j, "livery", fp_livery);
    a380x_efbj_string(j, "airline", fp_livery);
    a380x_efbj_array(j, "nav"); a380x_efbj_int(j, NULL, efb_nav_count); a380x_efbj_int(j, NULL, efb_nav_page); a380x_efbj_end(j, ']');
    a380x_efbj_int(j, "check", (long)tablets[tablet].check);   /* presses of the checklist key meant for this tablet */
    fp_time_json(j);

    a380x_efbj_number(j, "gs", gs < 0.3 ? 0.0 : efb_round(gs, gs < 30.0 ? 0.1 : 1.0), 1);
    a380x_efbj_number(j, "alt", efb_round(get_float(refs.altitude), 10.0), 0);
    a380x_efbj_number(j, "vs", gs < 30.0 ? 0.0 : efb_round(fp_ref(FPR_VS, 0.0), 50.0), 0);
    a380x_efbj_number(j, "lat", refs.latitude ? efb_round(get_double(refs.latitude), gs < 50.0 ? 1e-6 : 1e-4) : NAN, 6);
    a380x_efbj_number(j, "lon", refs.longitude ? efb_round(get_double(refs.longitude), gs < 50.0 ? 1e-6 : 1e-4) : NAN, 6);
    a380x_efbj_number(j, "hdgT", efb_round(fp_ref(FPR_HDG_T, 0.0), 0.1), 1);
    a380x_efbj_number(j, "hdgM", efb_round(fp_ref(FPR_HDG_M, 0.0), 0.1), 1);
    a380x_efbj_number(j, "pitch", efb_round(fp_ref(FPR_PITCH, 0.0), 0.5), 1);
    a380x_efbj_number(j, "oew", fp_ref(FPR_OEW, NAN), 0);
    if (refs.engines) XPLMGetDatavi(refs.engines, engines, 0, 4);
    a380x_efbj_array(j, "eng"); for (i = 0; i < 4; ++i) a380x_efbj_int(j, NULL, engines[i] != 0); a380x_efbj_end(j, ']');

    a380x_efbj_number(j, "phase", fp_native(FPN_PHASE), 0);
    a380x_efbj_number(j, "destFob", efb_round(fp_native(FPN_DEST_EFOB), 100.0), 0);
    a380x_efbj_number(j, "wpDist", efb_round(fp_native(FPN_WP_DIST), 0.1), 1);
    a380x_efbj_number(j, "fpa", efb_round(fp_native(FPN_FPA), 0.1), 1);
    a380x_efbj_bool(j, "trkFpa", fp_native(FPN_TRK_FPA) > 0.5);
    a380x_efbj_bool(j, "todArmed", fp_tod_armed());
    a380x_efbj_bool(j, "expedite", fp_expedite);
    a380x_efbj_int(j, "alignTime", fp_align_time);
    fp_switches_json(j);
    fp_cabin_json(j);
    a380x_efbj_array(j, "svc"); for (i = 0; i < GS_PAGE_SERVICES; ++i) a380x_efbj_int(j, NULL, fp_service_stage(&fp_services, i)); a380x_efbj_end(j, ']');

    a380x_efbj_object(j, "push");
    a380x_efbj_bool(j, "enabled", fp_push.enabled);
    a380x_efbj_bool(j, "attached", fp_push.stage == 1 || fp_push.stage == 2);
    a380x_efbj_bool(j, "disc", fp_push.stage >= 2);
    a380x_efbj_int(j, "state", fp_push.stage == 1 || fp_push.stage == 2 ? 0 : 3);
    a380x_efbj_int(j, "hdg", fp_push.hdg);
    a380x_efbj_int(j, "spd", fp_push.spd);
    a380x_efbj_number(j, "rudder", fp_push_axis(FPR_RUDDER), 0);
    a380x_efbj_number(j, "stick", fp_push_axis(FPR_STICK), 0);
    a380x_efbj_end(j, '}');

    a380x_efbj_object(j, "note");
    a380x_efbj_int(j, "n", (long)fp_note);
    a380x_efbj_bool(j, "mine", fp_note_tablet < 0 || fp_note_tablet == tablet);
    a380x_efbj_bool(j, "refused", fp_note_kind);
    a380x_efbj_string(j, "text", fp_note_text);
    a380x_efbj_end(j, '}');

    a380x_efbj_object(j, "lv");
    for (i = 0; i < fp_shared.count; ++i) a380x_efbj_number(j, fp_shared.v[i].name, fp_shared.v[i].value, 3);
    a380x_efbj_end(j, '}');

    a380x_efbj_object(j, "store");
    a380x_efbj_int(j, "rev", (long)fp_store.rev);
    if (tablets[tablet].store_seen != fp_store.rev) {   /* until the page has confirmed this revision */
        a380x_efbj_object(j, "values");
        for (i = 0; i < fp_store.count; ++i) a380x_efbj_string(j, fp_store.e[i].key, fp_store.e[i].value);
        a380x_efbj_end(j, '}');
    }
    a380x_efbj_end(j, '}');

    if (fp_blob[tablet].state) fp_blob_json(j, &fp_blob[tablet]);
    a380x_efbj_end(j, '}');
}

/* ---- Periodic work ----------------------------------------------------------------------------------------------------- */
static void fp_boarding_update(double dt)
{
    double step = fp_boarding_step_s();
    if (fp_cabin.boarding) {
        if (step > 0.0 && !fp_loading_ok()) {
            fp_cabin.boarding = 0;
            set_refusal("Boarding stopped: it needs the aircraft parked with all engines off");
            efb_changed();
        } else {
            if (fp_cabin_step(&fp_cabin, dt, step, fp_boarding_doors())) fp_payload_write();
            if (!fp_cabin.boarding) efb_changed();
        }
    }
    if (!fp_cabin.boarding && refs.payload) {
        double live = XPLMGetDataf(refs.payload);
        if (isfinite(live) && fabs(live - load_applied_kg) > 1.0) { fp_cabin_follow(live); efb_changed(); }
    }
}
/* Folder name of the livery: X-Plane's path is slow to read, so only when the livery changes */
static void fp_livery_update(void)
{
    char path[512] = "", *end, *name = path;
    XPLMDataRef ref;
    int index = fp_ref_int(FPR_LIVERY, -1), n;
    if (index == fp_livery_index) return;
    fp_livery_index = index;
    ref = XPLMFindDataRef("sim/aircraft/view/acf_livery_path");
    n = ref ? XPLMGetDatab(ref, path, 0, (int)sizeof(path) - 1) : 0;
    path[n > 0 ? n : 0] = 0;
    for (end = path + strlen(path); end > path && strchr("/\\:", end[-1]); ) *--end = 0;
    while (end > path && !strchr("/\\:", end[-1])) --end;
    name = end;                          /* ".../liveries/<name>/"; the aircraft's own paint has no such folder */
    if (name < path + 9 || strncmp(name - 9, "liveries", 8)) name = path + strlen(path);
    snprintf(fp_livery, sizeof(fp_livery), "%s", name);
    efb_changed();
}
/* The fuel of the last flight comes back with a cold aircraft on the ground (setting "Keep Fuel Between Flights"); one
 * that starts with running engines or in flight keeps X-Plane's. Saved on the ground with an engine off, as FlyByWire's. */
static void fp_fuel_new_flight(void) { fp_fuel_begun = 0; fp_fuel_wait = 1.0; }
static void fp_fuel_save(void)
{
    char path[1200], part[1210];
    float kg[FP_FUEL_TANKS] = {0};
    int running[4] = {1, 1, 1, 1};
    FILE *f;
    if (!fp_fuel_begun || refuel_active || !refs.fuel || !refs.engines || !on_ground() || fp_ref_int(FPR_REPLAY, 0)) return;
    XPLMGetDatavi(refs.engines, running, 0, 4);
    if (running[0] && running[1] && running[2] && running[3]) return;
    XPLMGetDatavf(refs.fuel, kg, 0, FP_FUEL_TANKS);
    if (fp_fuel_keep(&fp_fuel_book, fp_livery, kg)) fp_fuel_unsaved = 1;
    if (!fp_fuel_unsaved || !(f = fp_file_begin("fuel.prf", path, part))) return;
    fp_fuel_write(&fp_fuel_book, f);
    if (a380x_prefs_end(f, path, part)) fp_fuel_unsaved = 0;
}
static void fp_fuel_start(void)
{
    float kg[FP_FUEL_TANKS] = {0}, was = 0.0f, now = 0.0f;
    long tank[FP_FUEL_TANKS];
    int i;
    XPLMGetDatavf(refs.fuel, kg, 0, FP_FUEL_TANKS);
    for (i = 0; i < FP_FUEL_TANKS; ++i) was += kg[i];
    if (!isfinite(was)) return;
    if (!fp_fuel_begin(&fp_fuel_book, fp_livery, was, tank) || !on_ground() || !engines_off() ||
        !strcmp(fp_setting("CONFIG_KEEP_FUEL", "1"), "0")) return;
    for (i = 0; i < FP_FUEL_TANKS; ++i) now += kg[i] = (float)tank[i];
    if (now > max_fuel_kg() * 1.01f || fabsf(now - was) < FP_FUEL_SAME_KG) return;
    XPLMSetDatavf(refs.fuel, kg, 0, FP_FUEL_TANKS);
    set_notice("Fuel on board as after the last flight: %s", efb_mass(now));
    efb_changed();
}
static void fp_fuel_update(double dt)
{
    if ((fp_fuel_wait -= fmin(dt, 0.1)) > 0.0 || !refs.fuel || fp_ref_int(FPR_REPLAY, 0)) return;   /* 0.1: loading pauses */
    fp_fuel_wait = 10.0;
    if (fp_fuel_begun) fp_fuel_save();
    else if (fp_ref(FPR_FLIGHT_TIME, 0.0) < 10.0) fp_fuel_start();   /* else it was loaded again during its flight */
    fp_fuel_begun = 1;
}
/* FlyByWire's "Pause at T/D" (TodGuidance.ts): the simulation pauses once per flight, the chosen distance before the top
 * of descent, and above the transition altitude whenever the autopilot leaves the flight plan before that. The reason is
 * on the tablets and in X-Plane's message line: a tablet may be dark. */
static void fp_tod_pause(const char *why)
{
    char text[160];
    const time_t now = time(NULL);
    const struct tm *clock = localtime(&now);
    fp_tod_wait = 10.0;
    snprintf(text, sizeof(text), "%s before the calculated top of descent. System time was %02d:%02d:%02d.", why,
             clock ? clock->tm_hour : 0, clock ? clock->tm_min : 0, clock ? clock->tm_sec : 0);
    run_command("sim/operation/pause_on");
    XPLMSpeakString(text);
    set_notice("%s", text);
    efb_changed();
}
static void fp_pause_update(double dt)
{
    const double phase = fp_native(FPN_PHASE);
    int nav;
    if (phase < 1.5 || phase > 6.5) fp_tod_paused = fp_tod_ap = 0;   /* before take-off or after the flight: armed again */
    if (fp_tod_wait > 0.0) fp_tod_wait -= dt;
    if (!fp_tod_enabled()) fp_tod_ap = 0;
    if (!fp_tod_armed() || fp_paused() || fp_ref_int(FPR_REPLAY, 0)) return;
    if (fp_tod_nm() < atof(fp_setting("PAUSE_AT_TOD_DISTANCE", "10"))) {
        fp_tod_paused = 1;
        fp_tod_pause("Paused");
        return;
    }
    if (!(fp_native(FPN_TRANS_VALID) > 0.5 && get_float(refs.altitude) > fp_native(FPN_TRANS_ALT))) return;
    nav = a380x_fms_ap_in_nav();
    if (fp_tod_ap && !nav) fp_tod_pause("Autopilot or lateral guidance disengaged");
    fp_tod_ap = nav;
}
static void fp_align_update(float dt)   /* IR alignment time: instant, or fast after 90 s (FlyByWire's time) */
{
    int aligning = efb_ir_value(0, EFB_IR_ALIGNING) > 0.5 || efb_ir_value(1, EFB_IR_ALIGNING) > 0.5 || efb_ir_value(2, EFB_IR_ALIGNING) > 0.5;
    if (!fp_align_time || !aligning || efb_adirs_status() != 0) { fp_align_s = 0.0; return; }
    if ((fp_align_s += dt) <= (fp_align_time == 1 ? 0.5 : 90.0)) return;
    run_command("a380x/xp12/adirs/align_now");
    fp_align_s = 0.0;
}
static void fp_brightness_update(void)   /* the page's setting, or by daylight */
{
    if (strcmp(fp_setting("EFB_USING_AUTOBRIGHTNESS", "1"), "0")) {
        double level = (fp_ref(FPR_SUN, 45.0) + 8.0) / 18.0;
        brightness = (int)lround(45.0 + 55.0 * fmax(0.0, fmin(1.0, level)));
    } else {
        brightness = atoi(fp_setting("EFB_BRIGHTNESS", "100"));
        if (brightness < 5) brightness = 5;
        if (brightness > 100) brightness = 100;
    }
}
/* X-Plane keeps the aircraft and its plugins when the next flight uses the same one: only its flight time starts again. */
static void fp_flight_update(void)
{
    double flight = fp_ref(FPR_FLIGHT_TIME, 0.0);
    if (fp_ref_int(FPR_REPLAY, 0)) return;
    if (flight + 1.0 < fp_flight_s) a380x_efb_plane_loaded();
    fp_flight_s = flight;
}
static void fp_update(float dt)
{
    double sim_dt = fp_paused() ? 0.0 : dt * (double)fp_sim_rate();
    if (fp_simbrief_id) {        /* the ID entered before this page existed; the FMS reads that file after fp_init */
        fp_simbrief_id = 0;
        if (!fp_store_get(&fp_store, "CONFIG_OVERRIDE_SIMBRIEF_USERID") && a380x_simbrief_pilot_id()[0])
            fp_set("CONFIG_OVERRIDE_SIMBRIEF_USERID", a380x_simbrief_pilot_id());
    }
    fp_names_update();
    fp_flight_update();
    if (!fp_replay()) {          /* the recorded flight moves, not the one that is being loaded */
        turn_update(sim_dt);     /* first: what ends it also ends boarding and refuelling, with one message */
        fp_boarding_update(sim_dt);
        fp_services_update(sim_dt);
        fp_push_update(sim_dt);
    }
    jetway_update(dt, sim_dt);
    fp_pause_update(dt);
    fp_align_update(dt);
    fp_brightness_update();
    fp_livery_update();
    fp_fuel_update(dt);
    fp_blob_update();
    if (fp_store_wait > 0.0 && (fp_store_wait -= dt) <= 0.0) fp_store_save();
    fp_note_take(-1);
}
static void fp_reset_ground(void)
{
    fp_cabin.boarding = 0;
    if (fp_services.on[GS_ASU]) fp_ground_air(0);
    memset(&fp_services, 0, sizeof(fp_services));
    memset(&fp_push, 0, sizeof(fp_push));
    fp_tod_paused = fp_tod_ap = fp_payload_limited = fp_gpu_was = 0;
    fp_service_open = 0;
    jetway_reset();
    turn_reset();
    fp_beacon_was = refs.beacon && XPLMGetDatai(refs.beacon) != 0;
    fp_tod_wait = 0.0;
    fp_livery_index = -2;
    fp_fuel_new_flight();
    fp_shared_clear(&fp_shared, "XP_CL_");   /* the checklists (xp-kit-flypad/src/checklists-sync.ts) */
}
/* The pilot puts his charts into <X-Plane>/Output/A380X charts. */
static void fp_charts_init(void)
{
    char root[1024] = "", path[1100];
    XPLMGetSystemPath(root);
    snprintf(path, sizeof(path), "%sOutput/A380X charts", root);
    a380x_charts_init(root[0] ? path : "");
}
static void fp_init(void)
{
    char path[1200];
    int i, xp = 0, xplm = 0;
    XPLMHostApplicationID host;
    FILE *f;
    for (i = 0; i < FPR_COUNT; ++i) fp_refs[i] = optional_ref(fp_ref_names[i]);
    memset(fp_natives, 0, sizeof(fp_natives));
    memset(fp_pumps, 0, sizeof(fp_pumps));
    fp_names_wait = 0;
    XPLMGetVersions(&xp, &xplm, &host);   /* 12400 = 12.4.0, 11550 = 11.55 */
    if (xp >= 12000) snprintf(fp_version, sizeof(fp_version), "%d.%d.%d", xp / 1000, xp % 1000 / 100, xp % 100 / 10);
    else snprintf(fp_version, sizeof(fp_version), "%d.%02d", xp / 1000, xp % 1000 / 10);
    fp_cabin_init(&fp_cabin);
    memset(&fp_shared, 0, sizeof(fp_shared));
    for (i = 0; i < 2; ++i) fp_blob_free(&fp_blob[i]);
    fp_charts_init();
    fp_reset_ground();
    fp_livery[0] = 0;
    fp_flight_s = fp_ref(FPR_FLIGHT_TIME, 0.0);
    memset(&fp_fuel_book, 0, sizeof(fp_fuel_book));
    if (fp_prefs_path("fuel.prf", path, sizeof(path)) && (f = fopen(path, "r"))) { fp_fuel_read(&fp_fuel_book, f); fclose(f); }
    fp_note_seen = note_serial;
    note_text[0] = 0;
    fp_note = 0;
    fp_cabin_own = 0;
    load_applied_kg = -1;
    fp_expedite = 0;
    fp_store_load();
    fp_simbrief_id = 1;
    fp_store_failed = fp_fuel_unsaved = 0;
    fp_store_apply();
}
static void fp_shutdown(void)
{
    int i;
    if (fp_services.on[GS_ASU]) fp_ground_air(0);      /* X-Plane's valve does not stay open without the unit */
    fp_store_save();
    fp_fuel_save();
    for (i = 0; i < 2; ++i) { a380x_web_free(i); fp_blob_free(&fp_blob[i]); }
    a380x_charts_shutdown();
}

/* ---- For the other A380X modules ----------------------------------------------------------------------------------------- */
int a380x_efb_set_setting(const char *key, const char *value)
{
    if (fp_store_set(&fp_store, key, value) <= 0) return 0;
    if (fp_store.dirty) fp_store_wait = 1.5;
    fp_store_apply();
    efb_changed();
    return 1;
}
int a380x_efb_refuelling(void)
{
    return !refuel_active ? 0 : fuel_target_kg >= get_float(refs.fuel_total) ? 1 : -1;
}
void a380x_efb_plane_loaded(void)
{
    refuel_active = 0;
    fuel_target_kg = -1;
    memset(slide_armed, 0, sizeof(slide_armed));   /* as after loading the aircraft */
    emergency_ops = 0;
    fp_reset_ground();
    efb_changed();
}
