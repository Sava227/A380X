/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * X-Plane boundary of the native A380X FMS (WP-J, docs/mfd-spec/07-fmc-logic.md sections 9.4 and
 * 10, docs/mfd-spec/09-port-integration.md sections 1.2 and 1.11, spec 12 section 7):
 *   - navigation database (X-Plane files, Custom Data first) and the flight-plan store, with the
 *     X-Plane navaid / magnetic-variation host callbacks;
 *   - the FMS <-> flight-plan bridge (A380XFmsPlanHooks / A380XFmsNavHooks);
 *   - A380XFmsInputs from raw simulator data and the port's own systems (ADIRS, guidance, PFD
 *     configuration, EFIS). Stock X-Plane FMS / autopilot mode datarefs are never consumed;
 *   - FMS outputs to the FWS phase V1, the PFD V1/VR/V2, the managed speed target of the native
 *     guidance (fms_feed), DH for the PFD, EWD FLEX and the a380x/xp12/fms/ datarefs;
 *   - the A380XMfdSystemsHost used by the MFD pages (DATA/STATUS, DATA/AIRPORT, SURV, FCU BKUP,
 *     POSITION);
 *   - the flyPad: its settings the FMS follows, the airports of its performance pages.
 *
 * Unity-build include of a380x_avionics.c, after a380x_mfd_adapter.inc. Statics are prefixed
 * fmsa_. Raw simulator inputs are listed with FMSA_RAW("...") and the published datarefs with
 * FMSR(...): build.py scans both for its DataRefs.txt and provider contracts.
 */
#include "a380x_magvar.h"
#include "a380x_prefs_file.h"   /* HISTORY winds */
#include "a380x_efb_core.h"
#include "a380x_elec_power.h"
#include "a380x_fmgc_guidance.h"

/* ---- Raw simulator inputs (spec 07 section 9.4, spec 06 section 12) ------------------------ */

enum {
    FMSA_IN_ZULU, FMSA_IN_LAT, FMSA_IN_LON, FMSA_IN_TAS, FMSA_IN_SAT, FMSA_IN_BARO_PAS,
    FMSA_IN_WIND_DIR, FMSA_IN_WIND_SPD, FMSA_IN_M_TOTAL, FMSA_IN_M_FUEL, FMSA_IN_N2, FMSA_IN_STARTER,
    FMSA_IN_GPS_FAIL, FMSA_IN_GPS2_FAIL, FMSA_IN_GPS_POWER, FMSA_IN_GPS2_POWER, FMSA_IN_TRUE_PSI,
    FMSA_IN_COUNT
};
#define FMSA_RAW(name) name
static const char *const fmsa_raw_names[FMSA_IN_COUNT] = {
    FMSA_RAW("sim/time/zulu_time_sec"),
    FMSA_RAW("sim/flightmodel/position/latitude"),
    FMSA_RAW("sim/flightmodel/position/longitude"),
    FMSA_RAW("sim/flightmodel/position/true_airspeed"),
    FMSA_RAW("sim/weather/aircraft/temperature_ambient_deg_c"),
    FMSA_RAW("sim/weather/aircraft/barometer_current_pas"),
    FMSA_RAW("sim/weather/aircraft/wind_now_direction_degt"),
    FMSA_RAW("sim/weather/aircraft/wind_now_speed_msc"),
    FMSA_RAW("sim/flightmodel/weight/m_total"),
    FMSA_RAW("sim/flightmodel/weight/m_fuel_total"),
    FMSA_RAW("sim/cockpit2/engine/indicators/N2_percent"),
    FMSA_RAW("sim/flightmodel2/engines/starter_is_running"),
    FMSA_RAW("sim/operation/failures/rel_gps"),
    FMSA_RAW("sim/operation/failures/rel_gps2"),
    FMSA_RAW("sim/cockpit2/radios/actuators/gps_power"),
    FMSA_RAW("sim/cockpit2/radios/actuators/gps2_power"),
    FMSA_RAW("sim/flightmodel/position/true_psi"),
};
#undef FMSA_RAW
static XPLMDataRef fmsa_raw[FMSA_IN_COUNT];

/* ---- State ---------------------------------------------------------------------------------- */

static A380XFms fmsa_fms;
static A380XNavdata *fmsa_nav;
static int perf_gw_cg(double *pct);   /* a380x_perf_adapter.inc (included after this file) */
static A380XFlightPlans *fmsa_fpln;
static A380XFplnAircraft fmsa_aircraft;
static A380XFmsInputs fmsa_in;
static A380XMfdSystemsHost fmsa_host;
static int fmsa_initialized, fmsa_nav_loaded;
static unsigned fmsa_nav_seq;
static double fmsa_fpln_timer;
static int fmsa_cold_and_dark = 1;
static char fmsa_xplane_root[512];
static unsigned fmsa_settings_rev;               /* settings of the flyPad in fmsa_fms.cfg */
/* FMGC managed guidance (LNAV/VNAV/managed speed, a380x_fmgc_guidance.c) and its MFD predictions. */
static A380XFmgc fmsa_fmgc;
static A380XFmgcInputs fmsa_fmgc_in;
static A380XFplnPredFeed fmsa_pred_feed;
static A380XFplnWptPred fmsa_leg_pred[A380X_FPLN_MAX_ELEMENTS];
static int fmsa_pred_valid;
static uint32_t fmsa_pred_version;                /* of the ACTIVE plan the predictions belong to */
static int fmsa_pred_leg = -2;                    /* and its active leg: leg_pred is indexed by element */
static int fmsa_rta_active;                       /* RTA SPD (fmsa_rta_update) */
static double fmsa_rta_mach = NAN, fmsa_rta_error_s = NAN;
/* The next cruise step (fmsa_step_check, fmsa_step_drive) */
static struct {
    double announced_ft;   /* the step STEP AHEAD was shown for, NAN: none */
    int seen;              /* checks in a row that found a step ahead */
    double set_ft;         /* the FCU altitude being set, NAN: none */
    double wait_s;         /* until the next turn or the push: this long, */
    int wait_frames;       /* and this many frames (the sim rate) */
    int turns;             /* left, for an FCU that does not answer */
    int push;              /* the altitude is there, the push is next */
    int fine;              /* 1000 ft detents were changed to 100 ft for this */
} fmsa_step = {NAN, 0, NAN, 0.0, 0, 0, 0, 0};
/* Pseudo waypoints of the ACTIVE plan for both NDs (native renderer + xp-kit state), nearest first. */
static A380XFmgcNdPwp fmsa_nd_pwp[A380X_FMGC_MAX_ND_PWP];
static int fmsa_nd_pwp_count;

/* Writable controls (spec 07 section 10.3). */
typedef struct {
    int switching_knob;
    int fmc_failed[3], fmc_reset[3];
} FmsaControls;
static FmsaControls fmsa_ctl = {1, {0, 0, 0}, {0, 0, 0}};

static double fmsa_nan(void) { return (double)NAN; }

static float fmsa_getf(int i) { return fmsa_raw[i] ? XPLMGetDataf(fmsa_raw[i]) : NAN; }
static double fmsa_getd(int i) { return fmsa_raw[i] ? XPLMGetDatad(fmsa_raw[i]) : NAN; }
static int fmsa_geti(int i) { return fmsa_raw[i] ? XPLMGetDatai(fmsa_raw[i]) : 0; }

/* ---- Navdata host (XPLMFindNavAid / XPLMGetNavAidInfo / a380x_magvar.h) ---------- */

static int fmsa_nav_airport_info(void *ctx, const char *icao, A380XNavAirportInfo *out)
{
    XPLMNavRef ref;
    float lat = 0.0f, lon = 0.0f, height_m = 0.0f, heading = 0.0f;
    int freq = 0;
    XPLMNavType type = xplm_Nav_Unknown;
    char id[32] = "", name[256] = "";
    (void)ctx;
    if (!icao || !*icao || !out) return 0;
    ref = XPLMFindNavAid(NULL, icao, NULL, NULL, NULL, xplm_Nav_Airport);
    if (ref == XPLM_NAV_NOT_FOUND) return 0;
    XPLMGetNavAidInfo(ref, &type, &lat, &lon, &height_m, &freq, &heading, id, name, NULL);
    if (type != xplm_Nav_Airport || strcmp(id, icao) != 0) return 0; /* the ident is a fragment match */
    out->lat = lat; out->lon = lon;
    out->elev_ft = height_m * 3.2808399f; /* metres in XPLMGetNavAidInfo */
    snprintf(out->name, sizeof(out->name), "%s", name);
    return 1;
}

static int fmsa_nav_magvar(void *ctx, double lat, double lon, double *out_deg)
{
    float v;
    (void)ctx;
    v = a380x_magvar_at(lat, lon);
    if (!isfinite(v)) return 0;
    *out_deg = v;
    return 1;
}

static void fmsa_nav_log(void *ctx, const char *message)
{
    (void)ctx;
    XPLMDebugString("A380X navdata: ");
    XPLMDebugString(message);
    XPLMDebugString("\n");
}

/* ---- FMS nav hook ----------------------------------------------------------------------------- */

static int fmsa_fms_airport(void *ctx, const char *icao, A380XFmsAirportInfo *out)
{
    A380XNavAirportInfo info;
    (void)ctx;
    memset(out, 0, sizeof(*out));
    if (!fmsa_nav || !icao || !*icao) return 0;
    memset(&info, 0, sizeof(info));
    if (!a380x_nav_airport_info(fmsa_nav, icao, &info)) return 0;
    out->found = 1;
    snprintf(out->ident, sizeof(out->ident), "%s", info.icao[0] ? info.icao : icao);
    out->elevation_ft = isfinite(info.elev_ft) ? (double)info.elev_ft : fmsa_nan();
    out->lat_deg = info.lat; out->lon_deg = info.lon;
    out->trans_alt_ft = isfinite(info.trans_alt_ft) ? (double)info.trans_alt_ft : fmsa_nan();
    out->trans_level_fl = isfinite(info.trans_level_ft) ? (double)info.trans_level_ft / 100.0 : fmsa_nan();
    return 1;
}

/* ---- FMS <-> flight-plan bridge (A380XFmsPlanHooks) ---------------------------------------- */

static const A380XFplnPlan *fmsa_plan(struct A380XFlightPlans *p, int plan)
{
    return p && plan >= 0 && plan < A380X_PLAN_COUNT ? a380x_fpln_plan(p, plan) : NULL;
}

static int fmsa_hk_plan_exists(struct A380XFlightPlans *p, int plan) { return fmsa_plan(p, plan) != NULL; }

static unsigned fmsa_hk_plan_version(struct A380XFlightPlans *p, int plan)
{
    const A380XFplnPlan *pl = fmsa_plan(p, plan);
    return pl ? (unsigned)pl->version : 0u;
}

static int fmsa_hk_city_pair(struct A380XFlightPlans *p, int plan, char origin[8], char dest[8], char altn[8])
{
    const A380XFplnPlan *pl = fmsa_plan(p, plan);
    origin[0] = dest[0] = altn[0] = '\0';
    if (!pl) return 0;
    snprintf(origin, 8, "%.7s", pl->pri.origin_icao);
    snprintf(dest, 8, "%.7s", pl->pri.dest_icao);
    snprintf(altn, 8, "%.7s", pl->alt.dest_icao);
    return 1;
}

static int fmsa_runway_info(struct A380XFlightPlans *p, const char *icao, const char *rwy, A380XFmsRunwayInfo *out)
{
    const A380XNavAirport *apt;
    const A380XNavRunway *r;
    memset(out, 0, sizeof(*out));
    out->threshold_elev_ft = out->length_m = out->magnetic_bearing_deg = fmsa_nan();
    out->threshold_lat_deg = out->threshold_lon_deg = fmsa_nan();
    if (!p || !p->nav || !icao[0] || !rwy[0]) return 0;
    apt = a380x_nav_airport(p->nav, icao);
    if (!apt) return 0;
    r = a380x_nav_runway(apt, rwy);
    if (!r) return 0;
    out->valid = 1;
    snprintf(out->ident, sizeof(out->ident), "%.7s", r->designator);
    if (isfinite(r->thr_elev_ft)) out->threshold_elev_ft = r->thr_elev_ft;
    if (isfinite(r->length_ft)) out->length_m = (double)r->length_ft * 0.3048;
    if (isfinite(r->mag_brg)) out->magnetic_bearing_deg = r->mag_brg;
    out->threshold_lat_deg = r->thr_lat; out->threshold_lon_deg = r->thr_lon;
    return 1;
}

static int fmsa_hk_origin_runway(struct A380XFlightPlans *p, int plan, A380XFmsRunwayInfo *out)
{
    const A380XFplnPlan *pl = fmsa_plan(p, plan);
    if (!pl) { memset(out, 0, sizeof(*out)); return 0; }
    return fmsa_runway_info(p, pl->pri.origin_icao, pl->pri.origin_rwy, out);
}

static int fmsa_hk_destination_runway(struct A380XFlightPlans *p, int plan, A380XFmsRunwayInfo *out)
{
    const A380XFplnPlan *pl = fmsa_plan(p, plan);
    if (!pl) { memset(out, 0, sizeof(*out)); return 0; }
    return fmsa_runway_info(p, pl->pri.dest_icao, pl->pri.dest_rwy, out);
}

static A380XFmsApproachType fmsa_approach_type(A380XApproachType t)
{
    switch (t) {
    case A380X_APPR_ILS: return A380X_FMS_APPR_ILS;
    case A380X_APPR_GLS: return A380X_FMS_APPR_GLS;
    case A380X_APPR_IGS: return A380X_FMS_APPR_IGS;
    case A380X_APPR_LOC: return A380X_FMS_APPR_LOC;
    case A380X_APPR_LOC_BACKCOURSE: return A380X_FMS_APPR_LOC_BC;
    case A380X_APPR_LDA: return A380X_FMS_APPR_LDA;
    case A380X_APPR_SDF: return A380X_FMS_APPR_SDF;
    case A380X_APPR_GPS: return A380X_FMS_APPR_GPS;
    case A380X_APPR_RNAV: return A380X_FMS_APPR_RNAV;
    case A380X_APPR_VOR: case A380X_APPR_VORDME: case A380X_APPR_VORTAC: case A380X_APPR_TACAN:
        return A380X_FMS_APPR_VOR;
    case A380X_APPR_NDB: case A380X_APPR_NDBDME: return A380X_FMS_APPR_NDB;
    case A380X_APPR_FMS: return A380X_FMS_APPR_FMS;
    default: return A380X_FMS_APPR_NONE;
    }
}

static int fmsa_hk_approach(struct A380XFlightPlans *p, int plan, A380XFmsApproachInfo *out)
{
    const A380XFplnPlan *pl = fmsa_plan(p, plan);
    const A380XNavAirport *apt;
    const A380XNavProcedure *pr;
    memset(out, 0, sizeof(*out));
    if (!pl || !pl->pri.approach[0] || !pl->pri.dest_icao[0]) return 0;
    out->valid = 1;
    a380x_fpln_approach_name(p, &pl->pri, out->name, sizeof(out->name));
    apt = a380x_nav_airport(p->nav, pl->pri.dest_icao);
    pr = apt ? a380x_nav_procedure(apt, A380X_PROC_APPROACH, pl->pri.approach) : NULL;
    out->type = pr ? fmsa_approach_type(pr->appr_type) : A380X_FMS_APPR_NONE;
    return 1;
}

static double fmsa_hk_distance_to_destination(struct A380XFlightPlans *p, int plan)
{
    float d;
    if (!fmsa_plan(p, plan)) return fmsa_nan();
    d = a380x_fpln_dist_to_dest(p, plan, &fmsa_aircraft);
    return isfinite(d) ? (double)d : fmsa_nan();
}

/* Managed profile queries (spec 07 sections 5.7 / 6.3): shared with the FMGC guidance and its
 * offline tests in a380x_fmgc_guidance.c (moved there unchanged from this adapter). */
static double fmsa_hk_lowest_climb_constraint(struct A380XFlightPlans *p, int plan)
{
    return a380x_fmgc_lowest_climb_constraint(p, plan);
}

static double fmsa_hk_speed_constraint(struct A380XFlightPlans *p, int phase)
{
    return a380x_fmgc_speed_constraint(p, &fmsa_aircraft, phase);
}

static int fmsa_hk_constraint_altitudes(struct A380XFlightPlans *p, double *climb_alt_ft, double *descent_alt_ft)
{
    return a380x_fmgc_constraint_altitudes(p, climb_alt_ft, descent_alt_ft);
}

static int fmsa_hk_active_legs_compatible(struct A380XFlightPlans *p, int sec_plan)
{
    const A380XFplnPlan *a = fmsa_plan(p, A380X_PLAN_ACTIVE), *s = fmsa_plan(p, sec_plan);
    int ia, is;
    if (!s) return 0;
    ia = a ? a->active_leg_index : -1;
    is = s->active_leg_index;
    if (ia < 0 && is < 0) return 1;
    if (ia != is || ia < 0 || ia >= a->pri.count || is >= s->pri.count) return 0;
    return strcmp(a->pri.el[ia].ident, s->pri.el[is].ident) == 0;
}

static int fmsa_hk_new_city_pair(struct A380XFlightPlans *p, int plan, const char *from, const char *to, const char *altn)
{
    return a380x_fpln_new_city_pair(p, plan, from, to, altn) == A380X_FPLN_OK;
}

static int fmsa_hk_set_alternate(struct A380XFlightPlans *p, int plan, const char *altn)
{
    return a380x_fpln_set_alternate(p, plan, altn) == A380X_FPLN_OK;
}

static int fmsa_hk_tmpy_insert(struct A380XFlightPlans *p) { return a380x_fpln_tmpy_insert(p, &fmsa_aircraft) == A380X_FPLN_OK; }
static int fmsa_hk_tmpy_erase(struct A380XFlightPlans *p) { return a380x_fpln_tmpy_erase(p) == A380X_FPLN_OK; }

static int fmsa_hk_sec_copy_from_active(struct A380XFlightPlans *p, int sec_plan)
{
    return a380x_fpln_sec_copy_from_active(p, sec_plan - A380X_FMS_PLAN_SEC1 + 1) == A380X_FPLN_OK;
}

static int fmsa_hk_sec_copy_from_sec(struct A380XFlightPlans *p, int src_plan, int dst_plan)
{
    return a380x_fpln_sec_copy(p, src_plan, dst_plan - A380X_FMS_PLAN_SEC1 + 1) == A380X_FPLN_OK;
}

static int fmsa_hk_sec_delete(struct A380XFlightPlans *p, int sec_plan)
{
    return a380x_fpln_sec_delete(p, sec_plan - A380X_FMS_PLAN_SEC1 + 1) == A380X_FPLN_OK;
}

static int fmsa_hk_sec_swap(struct A380XFlightPlans *p, int sec_plan)
{
    return a380x_fpln_sec_swap(p, sec_plan - A380X_FMS_PLAN_SEC1 + 1) == A380X_FPLN_OK;
}

/* Both edit the ACTIVE plan itself, as FlyByWire does: no TMPY for the pilot to insert. */
static int fmsa_hk_delete_cruise_steps(struct A380XFlightPlans *p)
{
    return a380x_fpln_drop_cruise_steps(p, -INFINITY, INFINITY);
}
static int fmsa_hk_delete_passed_cruise_steps(struct A380XFlightPlans *p, double old_alt_ft, double new_alt_ft)
{
    return a380x_fpln_drop_cruise_steps(p, fmin(old_alt_ft, new_alt_ft) - 50.0, fmax(old_alt_ft, new_alt_ft) + 50.0);
}

static void fmsa_hk_reset_all(struct A380XFlightPlans *p) { a380x_fpln_reset(p); }

static void fmsa_plan_hooks(A380XFmsPlanHooks *h)
{
    memset(h, 0, sizeof(*h));
    if (!fmsa_fpln) return;
    h->plans = fmsa_fpln;
    h->plan_exists = fmsa_hk_plan_exists;
    h->plan_version = fmsa_hk_plan_version;
    h->city_pair = fmsa_hk_city_pair;
    h->origin_runway = fmsa_hk_origin_runway;
    h->destination_runway = fmsa_hk_destination_runway;
    h->approach = fmsa_hk_approach;
    h->distance_to_destination_nm = fmsa_hk_distance_to_destination;
    h->lowest_climb_constraint_ft = fmsa_hk_lowest_climb_constraint;
    h->speed_constraint_kt = fmsa_hk_speed_constraint;
    h->constraint_altitudes = fmsa_hk_constraint_altitudes;
    h->active_legs_compatible = fmsa_hk_active_legs_compatible;
    h->new_city_pair = fmsa_hk_new_city_pair;
    h->set_alternate = fmsa_hk_set_alternate;
    h->tmpy_insert = fmsa_hk_tmpy_insert;
    h->tmpy_erase = fmsa_hk_tmpy_erase;
    h->sec_copy_from_active = fmsa_hk_sec_copy_from_active;
    h->sec_copy_from_sec = fmsa_hk_sec_copy_from_sec;
    h->sec_init = NULL; /* FBW creates only the data store; the lateral SEC is created by its first edit */
    h->sec_delete = fmsa_hk_sec_delete;
    h->sec_swap = fmsa_hk_sec_swap;
    h->delete_cruise_steps = fmsa_hk_delete_cruise_steps;
    h->delete_passed_cruise_steps = fmsa_hk_delete_passed_cruise_steps;
    h->delete_cms = a380x_fpln_delete_active_cms;
    h->delete_rta = a380x_fpln_delete_active_rta;
    h->reset_all = fmsa_hk_reset_all;
}

/* ---- Published FMS datarefs (spec 07 section 10.3) ------------------------------------------ */

enum { FMSA_T_DOUBLE = 0, FMSA_T_INT, FMSA_T_UNSIGNED, FMSA_T_CTL };

typedef struct {
    const char *name;
    int type;
    size_t offset;   /* into A380XFmsOutputs (or fmsa_ctl for FMSA_T_CTL) */
    int lo, hi;      /* writable range (FMSA_T_CTL) */
    XPLMDataRef handle;
} FmsaRef;

#define FMSR(field) {"a380x/xp12/fms/" #field, FMSA_T_DOUBLE, offsetof(A380XFmsOutputs, field), 0, 0, NULL}
#define FMSR_I(field) {"a380x/xp12/fms/" #field, FMSA_T_INT, offsetof(A380XFmsOutputs, field), 0, 0, NULL}
#define FMSR_AS(name, type, member) {"a380x/xp12/fms/" name, type, offsetof(A380XFmsOutputs, member), 0, 0, NULL}
#define FMSR_CTL(name, member, lo, hi) {"a380x/xp12/fms/" name, FMSA_T_CTL, offsetof(FmsaControls, member), lo, hi, NULL}
static FmsaRef fmsa_refs[] = {
    FMSR_I(flight_phase), FMSR(v1_knots), FMSR(vr_knots), FMSR(v2_knots), FMSR(to_flex_temp_c),
    FMSR_I(to_power_setting), FMSR_I(to_flaps), FMSR(to_ths_for_pct), FMSR_I(to_speeds_not_inserted),
    FMSR_I(vspeeds_disagree), FMSR_I(to_speeds_too_low),
    FMSR(thr_red_alt_ft), FMSR(acc_alt_ft), FMSR(eo_acc_alt_ft),
    FMSR_I(thr_red_alt_valid), FMSR_I(acc_alt_valid), FMSR_I(eo_acc_alt_valid),
    FMSR(trans_alt_ft), FMSR(trans_level_fl), FMSR_I(trans_alt_valid), FMSR_I(trans_level_valid),
    FMSR(cruise_altitude_ft), FMSR(fg_altitude_constraint_ft),
    FMSR(managed_speed_knots), FMSR_I(managed_speed_is_mach), FMSR(managed_mach), FMSR_I(managed_speed_valid),
    FMSR(presel_speed_knots), FMSR(presel_mach),
    FMSR(green_dot_knots), FMSR(f_speed_knots), FMSR(s_speed_knots), FMSR(vls_knots),
    FMSR(approach_vapp_knots), FMSR(approach_vls_knots), FMSR(approach_vref_knots),
    FMSR(approach_f_knots), FMSR(approach_s_knots), FMSR(approach_gd_knots),
    FMSR_I(landing_conf3), FMSR(approach_headwind_knots), FMSR_I(approach_headwind_valid),
    FMSR(dh_ft), FMSR(mda_ft), FMSR_I(minimums_in_range),
    FMSR(landing_elevation_ft), FMSR(dest_lat_deg), FMSR(dest_lon_deg), FMSR_I(landing_elevation_valid),
    FMSR_I(dest_pos_valid),
    FMSR(gross_weight_kg), FMSR(zfw_kg), FMSR(zfw_cg_pct),
    FMSR_I(dest_efob_below_min), FMSR_I(msg_check_speed_mode), FMSR_I(msg_set_hold_speed), FMSR_I(msg_td_reached),
    FMSR(dest_efob_kg), FMSR(dist_to_dest_nm), FMSR(tod_dist_nm), FMSR(dtg_active_nm),
    FMSR_AS("nd_fm_message_flags_l", FMSA_T_UNSIGNED, nd_fm_message_flags[0]),
    FMSR_AS("nd_fm_message_flags_r", FMSA_T_UNSIGNED, nd_fm_message_flags[1]),
    FMSR_AS("fmc_a_healthy", FMSA_T_INT, fmc_healthy[0]),
    FMSR_AS("fmc_b_healthy", FMSA_T_INT, fmc_healthy[1]),
    FMSR_AS("fmc_c_healthy", FMSA_T_INT, fmc_healthy[2]),
    FMSR_AS("fms_l_failed", FMSA_T_INT, fms_failed[0]),
    FMSR_AS("fms_r_failed", FMSA_T_INT, fms_failed[1]),
    FMSR_CTL("switching_knob", switching_knob, 0, 2),
    FMSR_CTL("fmc_a_failed", fmc_failed[0], 0, 1), FMSR_CTL("fmc_b_failed", fmc_failed[1], 0, 1),
    FMSR_CTL("fmc_c_failed", fmc_failed[2], 0, 1),
    FMSR_CTL("fmc_a_reset", fmc_reset[0], 0, 1), FMSR_CTL("fmc_b_reset", fmc_reset[1], 0, 1),
    FMSR_CTL("fmc_c_reset", fmc_reset[2], 0, 1),
};
#undef FMSR
#undef FMSR_I
#undef FMSR_AS
#undef FMSR_CTL

static double fmsa_ref_value(const FmsaRef *r)
{
    const char *base = r->type == FMSA_T_CTL ? (const char *)&fmsa_ctl : (const char *)&fmsa_fms.out;
    const char *p = base + r->offset;
    switch (r->type) {
    case FMSA_T_DOUBLE: return *(const double *)p;
    case FMSA_T_UNSIGNED: return (double)*(const unsigned *)p;
    default: return (double)*(const int *)p;
    }
}

static float fmsa_ref_getf(void *refcon) { return (float)fmsa_ref_value((const FmsaRef *)refcon); }

static int fmsa_ref_geti(void *refcon)
{
    double v = fmsa_ref_value((const FmsaRef *)refcon);
    return isfinite(v) ? (int)lround(v) : 0;
}

static void fmsa_ref_seti(void *refcon, int v)
{
    FmsaRef *r = (FmsaRef *)refcon;
    if (!r || r->type != FMSA_T_CTL) return;
    *(int *)((char *)&fmsa_ctl + r->offset) = v < r->lo ? r->lo : v > r->hi ? r->hi : v;
}

static void fmsa_ref_setf(void *refcon, float v) { fmsa_ref_seti(refcon, (int)lroundf(v)); }

static void fmsa_unregister_refs(void)
{
    int i;
    for (i = 0; i < ARRAY_LEN(fmsa_refs); ++i)
        if (fmsa_refs[i].handle) { XPLMUnregisterDataAccessor(fmsa_refs[i].handle); fmsa_refs[i].handle = NULL; }
}

static int fmsa_register_refs(void)
{
    int i;
    for (i = 0; i < ARRAY_LEN(fmsa_refs); ++i) {
        if (XPLMFindDataRef(fmsa_refs[i].name)) {
            XPLMDebugString("A380X FMS: custom dataref collision ");
            XPLMDebugString(fmsa_refs[i].name);
            XPLMDebugString("\n");
            return 0;
        }
    }
    for (i = 0; i < ARRAY_LEN(fmsa_refs); ++i) {
        FmsaRef *r = &fmsa_refs[i];
        int w = r->type == FMSA_T_CTL;
        r->handle = XPLMRegisterDataAccessor(r->name, xplmType_Int | xplmType_Float, w,
            fmsa_ref_geti, w ? fmsa_ref_seti : NULL, fmsa_ref_getf, w ? fmsa_ref_setf : NULL,
            NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, r, w ? r : NULL);
        if (!r->handle) { fmsa_unregister_refs(); return 0; }
    }
    return 1;
}

/* ---- Inputs (spec 07 section 9.4) ------------------------------------------------------------ */

static A380XFmsVerticalMode fmsa_vertical_mode(int takeoff_power, int on_ground, int phase)
{
    if (takeoff_power) { /* [PORT] no SRS in the FCU port: lever predicate (spec 07 section 2.1) */
        if (on_ground) return A380X_FMS_VM_SRS;
        if (phase == A380X_FMS_PHASE_APPROACH || phase == A380X_FMS_PHASE_GOAROUND) return A380X_FMS_VM_SRS_GA;
        if (phase <= A380X_FMS_PHASE_TAKEOFF) return A380X_FMS_VM_SRS;
    }
    switch (guidance.vertical_mode) {
    case A380X_B1_GS: case A380X_B1_F_GS: case A380X_B1_GS_STAR: case A380X_B1_F_GS_STAR: return A380X_FMS_VM_GS;
    case A380X_B1_SRS: return on_ground || phase <= A380X_FMS_PHASE_TAKEOFF ? A380X_FMS_VM_SRS : A380X_FMS_VM_SRS_GA;
    case A380X_B1_TCAS: return A380X_FMS_VM_TCAS;
    case A380X_B1_APP_DES: return A380X_FMS_VM_FINAL;
    case A380X_B1_DES: return A380X_FMS_VM_DES;
    case A380X_B1_OP_DES: return A380X_FMS_VM_OP_DES;
    case A380X_B1_CLB: return A380X_FMS_VM_CLB;
    case A380X_B1_OP_CLB: return A380X_FMS_VM_OP_CLB;
    case A380X_B1_ALT: return A380X_FMS_VM_ALT;
    case A380X_B1_ALT_STAR: return A380X_FMS_VM_ALT_STAR;
    case A380X_B1_ALT_CST: return A380X_FMS_VM_ALT_CST;
    case A380X_B1_ALT_CST_STAR: return A380X_FMS_VM_ALT_CST_STAR;
    case A380X_B1_ALT_CRZ: return A380X_FMS_VM_ALT_CRZ;
    case A380X_B1_ALT_CRZ_STAR: return A380X_FMS_VM_ALT_CRZ_STAR;
    case A380X_B1_FPA: return A380X_FMS_VM_FPA;
    case A380X_B1_VS: return A380X_FMS_VM_VS;
    default: return A380X_FMS_VM_NONE;
    }
}

static A380XFmsLateralMode fmsa_lateral_mode(void)
{
    switch (guidance.lateral_mode) {
    case A380X_C1_GA_TRK: return A380X_FMS_LM_GA_TRK;
    case A380X_C1_LOC_BC_STAR: case A380X_C1_LOC_STAR: case A380X_C1_F_LOC_STAR: return A380X_FMS_LM_LOC_CPT;
    case A380X_C1_HDG: return A380X_FMS_LM_HDG;
    case A380X_C1_RWY: return A380X_FMS_LM_RWY;
    case A380X_C1_RWY_TRK: return A380X_FMS_LM_RWY_TRK;
    case A380X_C1_TRACK: return A380X_FMS_LM_TRK;
    case A380X_C1_LOC_BC: case A380X_C1_LOC: case A380X_C1_F_LOC: return A380X_FMS_LM_LOC_TRACK;
    case A380X_C1_NAV: return A380X_FMS_LM_NAV;
    default: return A380X_FMS_LM_NONE;
    }
}

static int fmsa_mfd_on_init_fuel_perf(void)
{
    int s;
    for (s = 0; s < MFD_SIDE_COUNT; ++s) {
        const char *u = a380x_mfd_active_uri(&mfda_mfd, (MfdSide)s);
        if (!strncmp(u, "fms/active/init", 15) || !strncmp(u, "fms/active/fuel-load", 20)
            || !strncmp(u, "fms/active/perf", 15)) return 1;
    }
    return 0;
}

static void fmsa_read_inputs(int powered)
{
    A380XFmsInputs *in = &fmsa_in;
    const Side *s = &refs.side[0];
    int i, takeoff = 0, irs_nav = 0, gps1, gps2;
    float n2[4] = {0, 0, 0, 0};
    int starting[4] = {0, 0, 0, 0};
    double zulu, sat, pas, wdir, wspd, gw, fob;
    memset(in, 0, sizeof(*in));
    zulu = fmsa_getf(FMSA_IN_ZULU);
    in->utc_seconds = isfinite(zulu) ? fmod(fmod(zulu, 86400.0) + 86400.0, 86400.0) : fmsa_nan();
    for (i = 0; i < 3; ++i) {
        in->fmc_powered[i] = powered;
        in->fmc_failed[i] = fmsa_ctl.fmc_failed[i];
        in->fmc_reset[i] = fmsa_ctl.fmc_reset[i];
    }
    in->switching_knob = fmsa_ctl.switching_knob;
    for (i = 0; i < A380X_ADIRS_UNITS; ++i) if (adirs.unit[i].nav_valid) irs_nav = 1;
    gps1 = fmsa_geti(FMSA_IN_GPS_POWER) && fmsa_geti(FMSA_IN_GPS_FAIL) < 6;
    gps2 = fmsa_geti(FMSA_IN_GPS2_POWER) && fmsa_geti(FMSA_IN_GPS2_FAIL) < 6;
    in->lat_deg = fmsa_getd(FMSA_IN_LAT);
    in->lon_deg = fmsa_getd(FMSA_IN_LON);
    in->position_valid = powered && (irs_nav || gps1 || gps2) && isfinite(in->lat_deg) && isfinite(in->lon_deg);
    in->gps_primary = powered && (gps1 || gps2) && in->position_valid;
    in->irs_aligned = irs_nav;
    in->ground_speed_kt = ground_speed_knots;
    in->true_track_deg = a380x_track_here(0);
    in->magnetic_variation_deg = a380x_magvar_here();
    in->adr_valid = s->air_valid && s->altitude_valid;
    in->cas_kt = in->adr_valid ? s->ias_value : 0.0;
    in->mach = s->mach_value;
    in->tas_kt = fmsa_getf(FMSA_IN_TAS) * 1.94384449;
    in->baro_alt_ft = s->altitude_value;
    in->pressure_alt_ft = guidance_inputs.pressure_altitude_ft;
    in->vertical_speed_fpm = s->vertical_speed_value;
    sat = fmsa_getf(FMSA_IN_SAT);
    in->sat_valid = isfinite(sat);
    in->sat_c = in->sat_valid ? sat : 15.0;
    pas = fmsa_getf(FMSA_IN_BARO_PAS);
    in->static_pressure_valid = isfinite(pas) && pas > 1000.0;
    in->static_pressure_hpa = in->static_pressure_valid ? pas / 100.0 : 1013.25;
    in->radio_alt_valid = s->radio_altitude_valid;
    in->radio_alt_ft = s->radio_altitude_value;
    wdir = fmsa_getf(FMSA_IN_WIND_DIR);
    wspd = fmsa_getf(FMSA_IN_WIND_SPD);
    in->wind_valid = isfinite(wdir) && isfinite(wspd);
    in->wind_dir_true_deg = wdir;
    in->wind_speed_kt = wspd * 1.94384449;
    gw = fmsa_getf(FMSA_IN_M_TOTAL);
    fob = fmsa_getf(FMSA_IN_M_FUEL);
    in->fqms_gw_valid = isfinite(gw) && gw > 0.0;
    in->fqms_gw_kg = gw;
    in->fqms_fob_valid = isfinite(fob) && fob >= 0.0;
    in->fqms_fob_kg = fob;
    in->fqms_cg_valid = perf_gw_cg(&in->fqms_cg_pct); /* FBW loadsheet CG (a380x_perf_adapter.inc) */
    if (fmsa_raw[FMSA_IN_N2]) XPLMGetDatavf(fmsa_raw[FMSA_IN_N2], n2, 0, 4);
    if (fmsa_raw[FMSA_IN_STARTER]) XPLMGetDatavi(fmsa_raw[FMSA_IN_STARTER], starting, 0, 4);
    for (i = 0; i < 4; ++i) {
        in->n1_pct[i] = n1_values[i];
        in->n2_pct[i] = n2[i];
        in->engine_starting[i] = starting[i] != 0;
        if (throttle_values[i] >= 0.85f) ++takeoff;
    }
    in->on_ground = XPLMGetDatai(refs.on_ground) != 0;
    in->flap_lever = pfd_aircraft.flap_handle_index;
    in->spoiler_ratio = pfd_aircraft.spoiler_ratio;
    in->fcu_alt_valid = guidance.initialized;
    in->fcu_selected_alt_ft = guidance.selected_altitude_ft;
    in->fcu_speed_is_mach = guidance.mach_mode;
    in->fcu_selected_speed_kt = guidance.selected_speed_knots;
    in->fcu_selected_mach = guidance.selected_mach;
    in->speed_managed = guidance.speed_managed;
    in->vertical_mode = fmsa_vertical_mode(takeoff >= 2, in->on_ground, a380x_fms_phase(&fmsa_fms));
    in->lateral_mode = fmsa_lateral_mode();
    in->fcu_vs_fpm = guidance.selected_vs_fpm;
    in->fcu_fpa_deg = guidance.selected_fpa_deg;
    in->vnav_decel_reached = fmsa_fmgc.out.decel_reached; /* FMGC DECEL point (previous frame) */
    in->cold_and_dark_spawn = fmsa_cold_and_dark;
    in->mfd_on_active_init_fuel_perf = fmsa_mfd_on_init_fuel_perf();
    in->efis_baro_inhg[0] = efis[0].baro_inhg;
    in->efis_baro_inhg[1] = efis[1].baro_inhg;

    memset(&fmsa_aircraft, 0, sizeof(fmsa_aircraft));
    fmsa_aircraft.valid = in->position_valid;
    fmsa_aircraft.lat = in->lat_deg;
    fmsa_aircraft.lon = in->lon_deg;
    fmsa_aircraft.alt_ft = (float)in->baro_alt_ft;
    fmsa_aircraft.true_track_deg = isfinite(in->true_track_deg) ? (float)in->true_track_deg : NAN;
    fmsa_aircraft.gs_kt = (float)in->ground_speed_kt;
    fmsa_aircraft.on_ground = in->on_ground;
    fmsa_aircraft.nav_mode = in->lateral_mode == A380X_FMS_LM_NAV;
}

/* ---- Systems host for the MFD pages ---------------------------------------------------------- */

static void fmsa_host_read_status(void *ctx, A380XMfdStatusData *out)
{
    const A380XNavCycle *c = fmsa_nav ? a380x_nav_cycle(fmsa_nav) : NULL;
    A380XFmsValue pen;
    (void)ctx;
    memset(out, 0, sizeof(*out));
    snprintf(out->airframe, sizeof(out->airframe), "A380-800");
    snprintf(out->engine, sizeof(out->engine), "TRENT 972");
    if (c && c->valid && c->airac[0]) {
        mfd_navdb_serial(c->provider[0] ? c->provider : "XP", c->airac, out->navdb_serial, sizeof(out->navdb_serial));
        if (!mfd_airac_cycle_dates(c->airac, out->navdb_active, sizeof(out->navdb_active)))
            out->navdb_active[0] = '\0';
        snprintf(out->navdb_second, sizeof(out->navdb_second), "%s", out->navdb_active);
    }
    if (fmsa_fpln) {   /* PILOT STORED ELEMENTS */
        out->stored_waypoints = fmsa_fpln->pilot.n_wpt; out->stored_navaids = fmsa_fpln->pilot.n_navaid;
        out->stored_runways = fmsa_fpln->pilot.n_rwy; out->stored_routes = fmsa_fpln->pilot.n_rte;
    }
    pen = a380x_fms_get(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_FUEL_PENALTY);
    out->fuel_penalty_has = pen.has;
    out->fuel_penalty_pilot = pen.has && pen.v > 0.0;
    out->fuel_penalty_pct = pen.has ? pen.v : 0.0;
}

static int fmsa_host_set_fuel_penalty(void *ctx, int has_value, double pct, MfdFmsError *err)
{
    (void)ctx;
    return has_value ? a380x_fms_enter(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_FUEL_PENALTY, pct, err)
                     : a380x_fms_clear(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_FUEL_PENALTY, err);
}

static void fmsa_host_swap_nav_database(void *ctx)
{
    (void)ctx;
    a380x_fms_reset(&fmsa_fms); /* SWAP * CONFIRM = FMS reset (spec 03 section 5.3) */
}

static void fmsa_host_delete_all_stored(void *ctx) { (void)ctx; if (fmsa_fpln) memset(&fmsa_fpln->pilot, 0, sizeof fmsa_fpln->pilot); }

static int fmsa_host_airport_lookup(void *ctx, const char *icao, A380XMfdAirport *out)
{
    const A380XNavAirport *apt;
    int i;
    (void)ctx;
    memset(out, 0, sizeof(*out));
    if (!fmsa_nav || !icao || !*icao) return 0;
    apt = a380x_nav_airport(fmsa_nav, icao);
    if (!apt) return 0;
    snprintf(out->icao, sizeof(out->icao), "%.5s", apt->info.icao[0] ? apt->info.icao : icao);
    snprintf(out->name, sizeof(out->name), "%s", apt->info.name);
    out->lat = apt->info.lat; out->lon = apt->info.lon;
    for (i = 0; i < apt->runway_count && out->runway_count < A380X_MFD_MAX_RUNWAYS; ++i) {
        const A380XNavRunway *r = &apt->runways[i];
        A380XMfdRunway *o = &out->rwy[out->runway_count++];
        snprintf(o->ident, sizeof(o->ident), "%.5s", r->designator);
        o->lat = r->thr_lat; o->lon = r->thr_lon;
        o->elevation_ft = r->thr_elev_ft;
        o->length_m = isfinite(r->length_ft) ? r->length_ft * 0.3048f : NAN;
        o->course_deg = r->true_brg;
        snprintf(o->ls_ident, sizeof(o->ls_ident), "%.5s", r->ls_ident);
    }
    return 1;
}

#include "a380x_mfd_systems_host.inc"

/* ---- flyPad ------------------------------------------------------------------------------------ */

/* The other end of a strip: 09L <-> 27R. */
static const A380XNavRunway *fmsa_other_end(const A380XNavAirport *apt, const A380XNavRunway *r)
{
    const int number = (r->number + 17) % 36 + 1;
    const char side = r->side == 'L' ? 'R' : r->side == 'R' ? 'L' : r->side;
    int i;
    for (i = 0; i < apt->runway_count; ++i)
        if (apt->runways[i].number == number && apt->runways[i].side == side) return &apt->runways[i];
    return NULL;
}

static void fmsa_json_known(A380XEfbJson *j, const char *key, double value, int decimals)
{
    if (isfinite(value)) a380x_efbj_number(j, key, value, decimals);
}

const char *a380x_fms_uplink_refusal(void)
{
    if (a380x_fms_outputs(&fmsa_fms)->flight_phase >= A380X_FMS_PHASE_TAKEOFF) return "The FMS takes a plan from the tablet only before take-off";
    if (a380x_fms_has_active_flight_plan(&fmsa_fms)) return "The FMS has a flight plan already: load another with CPNY F-PLN REQUEST on the MFD's SEC INIT page";
    return NULL;
}
int a380x_fms_ap_in_nav(void) { return (guidance.ap1 || guidance.ap2) && guidance.lateral_mode == A380X_C1_NAV; }

/* An airport of the performance pages (contract in a380x_efb.h), the same data as on the MFD's DATA/AIRPORT page.
 * The pages calculate with the length and the heading of every strip they get, so a strip is only listed when
 * X-Plane's data has the positions of both thresholds. */
int a380x_fms_airport_text(const char *icao, char *out, size_t cap)
{
    const A380XNavAirport *apt;
    const size_t n = icao ? strspn(icao, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") : 0;
    A380XEfbJson j;
    long size;
    int i, e;
    if (out && cap) *out = '\0';
    if (!fmsa_nav || !out || n < 3 || n > 4 || icao[n]) return 0;
    apt = a380x_nav_airport(fmsa_nav, icao);
    if (!apt || !apt->runway_count) return 0;
    a380x_efbj_init(&j, out, cap);
    a380x_efbj_object(&j, NULL);
    a380x_efbj_string(&j, "icao", icao);
    a380x_efbj_string(&j, "name", apt->info.name);
    fmsa_json_known(&j, "lat", apt->info.lat, 6);
    fmsa_json_known(&j, "lon", apt->info.lon, 6);
    fmsa_json_known(&j, "elevM", apt->info.elev_ft * 0.3048, 1);
    fmsa_json_known(&j, "magVar", apt->info.magvar_deg, 2);
    a380x_efbj_array(&j, "runways");
    for (i = 0; i < apt->runway_count; ++i) {
        const A380XNavRunway *end[2] = {&apt->runways[i], fmsa_other_end(apt, &apt->runways[i])};
        if (end[0]->number > 18 || !end[1] || !isfinite(end[0]->length_ft) || !isfinite(end[0]->true_brg)) continue;
        a380x_efbj_object(&j, NULL);
        a380x_efbj_array(&j, "ends");
        for (e = 0; e < 2; ++e) a380x_efbj_string(&j, NULL, end[e]->designator);
        a380x_efbj_end(&j, ']');
        a380x_efbj_number(&j, "lengthM", end[0]->length_ft * 0.3048, 1);
        a380x_efbj_number(&j, "headingT", end[0]->true_brg, 2);
        a380x_efbj_array(&j, "elevM");
        for (e = 0; e < 2; ++e)
            a380x_efbj_number(&j, NULL, (isfinite(end[e]->thr_elev_ft) ? end[e]->thr_elev_ft : apt->info.elev_ft) * 0.3048, 1);
        a380x_efbj_end(&j, ']');
        a380x_efbj_array(&j, "displacedM");
        for (e = 0; e < 2; ++e) a380x_efbj_number(&j, NULL, isfinite(end[e]->disp_thr_ft) ? end[e]->disp_thr_ft * 0.3048 : 0.0, 1);
        a380x_efbj_end(&j, ']');
        a380x_efbj_end(&j, '}');
    }
    a380x_efbj_end(&j, ']');
    a380x_efbj_end(&j, '}');
    size = a380x_efbj_finish(&j);
    return size > 0 ? (int)size : 0;
}

/* A height above the airport (Settings > Aircraft Options): whole feet, FlyByWire's default 1500. */
static double fmsa_setting_height(const char *key, long lowest, long highest)
{
    const char *text = a380x_efb_setting(key, "1500");
    char *end;
    const long ft = strtol(text, &end, 10);
    return end != text && ft >= lowest && ft <= highest ? (double)ft : 1500.0;
}

/* The heights are the PERF T.O defaults of a departure (PERF GA: of a destination) set from now on, as in
 * FlyByWire: what the plans have and what the pilot has typed stays. */
static void fmsa_settings_read(void)
{
    A380XFmsConfig cfg = fmsa_fms.cfg;
    const char *metric = a380x_efb_setting("CONFIG_USING_METRIC_UNIT", "true");
    cfg.thr_red_agl_ft = fmsa_setting_height("CONFIG_THR_RED_ALT", 400, 5000);
    cfg.accel_agl_ft = fmsa_setting_height("CONFIG_ACCEL_ALT", 400, 10000);
    cfg.eo_accel_agl_ft = fmsa_setting_height("CONFIG_ENG_OUT_ACCEL_ALT", 400, 10000);
    cfg.metric_units = strcmp(metric, "false") && strcmp(metric, "0");   /* "1" / "0" in older settings */
    cfg.auto_step_climb = !strcmp(a380x_efb_setting("AUTO_STEP_CLIMB", "DISABLED"), "ENABLED");
    a380x_fms_set_config(&fmsa_fms, &cfg);
    fmsa_settings_rev = a380x_efb_settings_revision();
}

/* Distances and fuel along the ACTIVE plan for the flyPad (a380x_fms.h). The distance to the destination and the
 * EFOB are the ones of the MFD pages, the T/D is the one of the F-PLN page and the ND. */
static void fmsa_route_outputs(void)
{
    A380XFmsOutputs *o = &fmsa_fms.out;
    const A380XFmgcOutputs *g = a380x_fmgc_outputs(&fmsa_fmgc);
    const A380XFmsValue efob = a380x_fms_get(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_DEST_EFOB);
    const A380XFmsValue dist = a380x_fms_get(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_DEST_DIST);
    o->dest_efob_kg = o->valid && efob.has ? efob.v : fmsa_nan();
    o->dist_to_dest_nm = o->valid && dist.has ? dist.v : fmsa_nan();
    o->tod_dist_nm = o->valid && g->vnav_valid ? g->dist_to_dest_nm - g->tod_dist_nm : fmsa_nan();
    o->dtg_active_nm = o->valid && g->lnav_valid ? g->dtg_active_nm : fmsa_nan();
}

static void fmsa_host_init(void)
{
    memset(&fmsa_host, 0, sizeof(fmsa_host));
    fmsa_host.ctx = NULL;
    fmsa_host.read_status = fmsa_host_read_status;
    fmsa_host.set_fuel_penalty = fmsa_host_set_fuel_penalty;
    fmsa_host.swap_nav_database = fmsa_host_swap_nav_database;
    fmsa_host.delete_all_stored = fmsa_host_delete_all_stored;
    fmsa_host.airport_lookup = fmsa_host_airport_lookup;
    fmsa_host.command = fmsa_sys_command;
    fmsa_host.read_value = fmsa_sys_read_value;
}

/* ---- FCU knob events into the FMS (spec 07 section 2.1) ------------------------------------- */

static void fmsa_on_fcu_command(A380XFcuCommand command)
{
    if (!fmsa_initialized) return;
    switch (command) {
    case A380X_FCU_ALT_PUSH: case A380X_FCU_ALT_PULL: a380x_fms_on_fcu_alt_push_pull(&fmsa_fms); break;
    case A380X_FCU_ALT_ROTATE: a380x_fms_on_fcu_alt_turn(&fmsa_fms); break;
    case A380X_FCU_VS_ROTATE: case A380X_FCU_VS_PUSH: case A380X_FCU_VS_PULL: a380x_fms_on_fcu_vs_knob(&fmsa_fms); break;
    default: break;
    }
}

/* ---- Lifecycle -------------------------------------------------------------------------------- */

static int fmsa_engines_running(void)
{
    float n2[4] = {0, 0, 0, 0};
    int i;
    if (fmsa_raw[FMSA_IN_N2]) XPLMGetDatavf(fmsa_raw[FMSA_IN_N2], n2, 0, 4);
    for (i = 0; i < 4; ++i) if (n2[i] > 50.0f) return 1;
    return 0;
}

static void fmsa_shutdown(void)
{
    fcu_command_observer = NULL;
    sys_shutdown();
    fmsa_unregister_refs();
    if (fmsa_fpln) { a380x_fpln_destroy(fmsa_fpln); fmsa_fpln = NULL; }
    if (fmsa_nav) { a380x_nav_destroy(fmsa_nav); fmsa_nav = NULL; }
    fmsa_nav_loaded = 0;
    memset(&fms_feed, 0, sizeof(fms_feed));
    fmsa_initialized = 0;
}

/* XPluginStart, before mfda_init (the MFD gets the FMS, its queue and the systems host). */
static void fmsa_history_load(void);
static int fmsa_init(void)
{
    A380XNavdataConfig cfg;
    A380XNavdataHost host;
    A380XFmsNavHooks nav_hooks;
    A380XFmsPlanHooks plan_hooks;
    int i;
    if (fmsa_initialized) return 1;
    for (i = 0; i < FMSA_IN_COUNT; ++i) fmsa_raw[i] = XPLMFindDataRef(fmsa_raw_names[i]);
    fmsa_ctl.switching_knob = 1;
    for (i = 0; i < 3; ++i) fmsa_ctl.fmc_failed[i] = fmsa_ctl.fmc_reset[i] = 0;
    if (!fmsa_register_refs()) return 0;
    XPLMGetSystemPath(fmsa_xplane_root);
    memset(&cfg, 0, sizeof(cfg));
    cfg.xplane_root = fmsa_xplane_root;
    memset(&host, 0, sizeof(host));
    host.airport_info = fmsa_nav_airport_info;
    host.magvar = fmsa_nav_magvar;
    host.log = fmsa_nav_log;
    fmsa_nav = a380x_nav_create(&cfg, &host);
    fmsa_fpln = fmsa_nav ? a380x_fpln_create(fmsa_nav) : NULL;
    if (!fmsa_nav || !fmsa_fpln) XPLMDebugString("A380X FMS: navigation database / flight plan store unavailable\n");
    fmsa_history_load();
    memset(&nav_hooks, 0, sizeof(nav_hooks));
    nav_hooks.airport_lookup = fmsa_nav ? fmsa_fms_airport : NULL;
    fmsa_plan_hooks(&plan_hooks);
    a380x_fms_init(&fmsa_fms, NULL, &nav_hooks, &plan_hooks);
    fmsa_settings_read();
    /* Spawn type: the A380 network decides it once per load (spec 7.2); legacy check otherwise. */
    fmsa_cold_and_dark = a380x_power.available ? a380x_power.spawn_mode == A380X_ELN_SPAWN_COLD_DARK
                                               : !fmsa_engines_running();
    fmsa_host_init();
    if (!sys_init()) {
        fmsa_unregister_refs();
        if (fmsa_fpln) { a380x_fpln_destroy(fmsa_fpln); fmsa_fpln = NULL; }
        if (fmsa_nav) { a380x_nav_destroy(fmsa_nav); fmsa_nav = NULL; }
        return 0;
    }
    memset(&fms_feed, 0, sizeof(fms_feed));
    fmsa_nav_seq = 0;
    fmsa_fpln_timer = 0.0;
    a380x_fmgc_init(&fmsa_fmgc);
    fmsa_pred_valid = 0;
    fcu_command_observer = fmsa_on_fcu_command;
    fmsa_initialized = 1;
    return 1;
}

/* XPluginEnable: load the global navigation files once (~0.6 s, during aircraft load). */
static void fmsa_enable(void)
{
    char line[160];
    float t0;
    if (!fmsa_initialized || !fmsa_nav || fmsa_nav_loaded) return;
    t0 = XPLMGetElapsedTime();
    if (a380x_nav_load_global(fmsa_nav) == 0) {
        A380XNavStats st;
        const A380XNavCycle *c = a380x_nav_cycle(fmsa_nav);
        a380x_nav_stats(fmsa_nav, &st);
        snprintf(line, sizeof(line), "A380X FMS: navdata AIRAC %s loaded (%d fixes, %d navaids, %.0f ms)\n",
                 c && c->valid ? c->airac : "?", st.waypoints, st.navaids, st.global_load_ms);
        XPLMDebugString(line);
    } else {
        XPLMDebugString("A380X FMS: no X-Plane navigation data found (earth_fix.dat / earth_nav.dat)\n");
    }
    (void)t0;
    fmsa_nav_loaded = 1;
}

static double fmsa_hist_prev_alt = NAN;   /* fmsa_history_winds() */

/* XPLM_MSG_PLANE_LOADED: fresh FMS (power-up state), spawn type re-evaluated. */
static void fmsa_plane_loaded(void)
{
    if (!fmsa_initialized) return;
    if (fmsa_fpln) a380x_fpln_reset(fmsa_fpln);
    /* Spawn type: the A380 network decides it once per load (spec 7.2); legacy check otherwise. */
    fmsa_cold_and_dark = a380x_power.available ? a380x_power.spawn_mode == A380X_ELN_SPAWN_COLD_DARK
                                               : !fmsa_engines_running();
    a380x_fms_reset(&fmsa_fms);
    a380x_fmgc_init(&fmsa_fmgc);
    fmsa_pred_valid = fmsa_step.fine = fmsa_step.seen = 0;
    fmsa_step.announced_ft = fmsa_step.set_ft = fmsa_hist_prev_alt = NAN;
    fmsa_nav_seq = fmsa_fms.out.nav_request_seq;
    sys_fms_reset();
    survh_defaults(fmsa_cold_and_dark);
}
/* XPLM_MSG_AIRPORT_LOADED: looked at after 90 frames, when the aircraft has settled. On the ground the flight that was flown is over (its
 * phase let nobody enter FROM / TO while an engine ran); a plan that waits for its take-off stays, and in the air everything stays. */
static int fmsa_new_place;
static void fmsa_new_flight(void) { fmsa_new_place = 90; }

/* ---- FMGC managed guidance (a380x_fmgc_guidance.c) ------------------------------------------ */

static int fmsa_pred_current(const A380XFplnPlan *p)
{
    return p && p->version == fmsa_pred_version && p->active_leg_index == fmsa_pred_leg;
}

static double fmsa_perf(int field)
{
    A380XFmsValue v = a380x_fms_get(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, (A380XFmsField)field);
    return v.has && isfinite(v.v) ? v.v : 0.0;
}

static void fmsa_fmgc_inputs(A380XFmgcInputs *g, const A380XFmsOutputs *o)
{
    const A380XFmsInputs *in = &fmsa_in;
    double psi = fmsa_getf(FMSA_IN_TRUE_PSI);
    memset(g, 0, sizeof(*g));
    g->position_valid = in->position_valid && isfinite(in->true_track_deg);
    g->lat_deg = in->lat_deg; g->lon_deg = in->lon_deg;
    g->alt_ft = in->baro_alt_ft; g->vs_fpm = in->vertical_speed_fpm;
    g->gs_kt = in->ground_speed_kt; g->tas_kt = in->tas_kt; g->cas_kt = in->cas_kt; g->mach = in->mach;
    g->true_track_deg = in->true_track_deg;
    g->true_heading_deg = isfinite(psi) ? psi : in->true_track_deg;
    g->magvar_deg = isfinite(in->magnetic_variation_deg) ? in->magnetic_variation_deg : 0.0;
    g->on_ground = in->on_ground;
    g->radio_alt_ft = in->radio_alt_valid ? in->radio_alt_ft : 0.0;
    g->fms_valid = o->valid;
    g->phase = a380x_fms_phase(&fmsa_fms);
    g->cruise_alt_ft = o->cruise_altitude_ft;
    g->fcu_alt_ft = guidance.selected_altitude_ft;
    g->managed_speed_kt = o->managed_speed_valid ? o->managed_speed_knots : 0.0;
    g->managed_is_mach = o->managed_speed_is_mach;
    g->managed_mach = o->managed_mach;
    g->descent_speed_kt = fmsa_perf(A380X_FMS_F_DES_MANAGED_SPD);
    g->descent_mach = fmsa_perf(A380X_FMS_F_DES_MANAGED_MACH);
    g->des_limit_kt = fmsa_perf(A380X_FMS_F_DES_SPD_LIM);
    g->des_limit_alt_ft = fmsa_perf(A380X_FMS_F_DES_SPD_LIM_ALT);
    g->green_dot_kt = o->green_dot_knots; g->s_speed_kt = o->s_speed_knots; g->f_speed_kt = o->f_speed_knots;
    g->vapp_kt = o->approach_vapp_knots; g->vls_kt = o->vls_knots;
    g->flap_lever = in->flap_lever;
    g->landing_conf3 = o->landing_conf3;
    g->static_pressure_hpa = in->static_pressure_valid ? in->static_pressure_hpa : 0.0;
    g->nav_engaged = guidance.lateral_mode == A380X_C1_NAV;
    g->nav_armed = guidance.nav_armed;
    g->vertical_managed = guidance.altitude_managed;
    g->idle_speed_descent = guidance.thrust_mode == A380X_A1A2_THR_IDLE && guidance.athr_active
        && (guidance.vertical_mode == A380X_B1_OP_DES || (guidance.vertical_mode == A380X_B1_DES && guidance.des_submode == 1))
        && fabs(in->cas_kt - guidance.speed_target_knots) < 5.0;
    /* FG modes for the pseudo waypoints */
    switch (guidance.vertical_mode) {
    case A380X_B1_SRS: g->fg_vertical_mode = A380X_FMGC_VM_SRS; break;
    case A380X_B1_CLB: g->fg_vertical_mode = A380X_FMGC_VM_CLB; break;
    case A380X_B1_OP_CLB: g->fg_vertical_mode = A380X_FMGC_VM_OP_CLB; break;
    case A380X_B1_DES: g->fg_vertical_mode = A380X_FMGC_VM_DES; break;
    case A380X_B1_OP_DES: g->fg_vertical_mode = A380X_FMGC_VM_OP_DES; break;
    case A380X_B1_VS: case A380X_B1_FPA: g->fg_vertical_mode = A380X_FMGC_VM_VS_FPA; break;
    case A380X_B1_ALT: case A380X_B1_ALT_CST: case A380X_B1_ALT_CRZ: g->fg_vertical_mode = A380X_FMGC_VM_ALT; break;
    case A380X_B1_ALT_STAR: case A380X_B1_ALT_CST_STAR: case A380X_B1_ALT_CRZ_STAR:   /* capturing: the level-off ahead */
        g->fg_vertical_mode = in->vertical_speed_fpm >= 0 ? (guidance.altitude_managed ? A380X_FMGC_VM_CLB : A380X_FMGC_VM_OP_CLB)
                                                          : (guidance.altitude_managed ? A380X_FMGC_VM_DES : A380X_FMGC_VM_OP_DES);
        break;
    case A380X_B1_GS: case A380X_B1_F_GS: case A380X_B1_GS_STAR: case A380X_B1_F_GS_STAR: case A380X_B1_APP_DES:
        g->fg_vertical_mode = A380X_FMGC_VM_APPROACH; break;
    default: g->fg_vertical_mode = A380X_FMGC_VM_OTHER; break;
    }
    g->clb_armed = guidance.clb_armed;
    g->des_armed = guidance.des_armed;
    g->alt_constraint_mode = guidance.alt_constraint;
    g->speed_managed = guidance.speed_managed;
    g->des_submode = guidance.des_submode;
    g->clb_limit_kt = fmsa_perf(A380X_FMS_F_CLB_SPD_LIM);
    g->clb_limit_alt_ft = fmsa_perf(A380X_FMS_F_CLB_SPD_LIM_ALT);
    g->engine_out = a380x_fms_engine_out(&fmsa_fms) != 0;
    g->external_sequencer = afsl_active();   /* A380XAFS sequences the ACTIVE plan (a380x_afs_fpln.inc) */
    /* predictions: GW / FOB after engine start, else ZFW + BLOCK - TAXI (the FMS dashes them before) */
    {
        double gw = fmsa_perf(A380X_FMS_F_GW), fob = fmsa_perf(A380X_FMS_F_FOB);
        double zfw = fmsa_perf(A380X_FMS_F_ZFW), block = fmsa_perf(A380X_FMS_F_BLOCK), taxi = fmsa_perf(A380X_FMS_F_TAXI);
        if (gw > 0.0 && fob > 0.0) { g->pred_gw_kg = gw; g->pred_fob_kg = fob; }
        else if (zfw > 0.0 && block > 0.0) { g->pred_fob_kg = block - taxi; g->pred_gw_kg = zfw + g->pred_fob_kg; }
    }
    g->econ_mach = fmsa_perf(A380X_FMS_F_CRZ_ECON_MACH);
    g->econ_climb_kt = fmsa_perf(A380X_FMS_F_CLB_ECON_SPD);
    {
        A380XFmsValue tw = a380x_fms_get(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_TRIP_WIND);
        g->trip_wind_kt = tw.has && isfinite(tw.v) ? tw.v : NAN;
    }
    g->rta_active = fmsa_rta_active;
    g->rta_mach = fmsa_rta_mach;
    g->wind_valid = in->wind_valid;
    g->wind_dir_true_deg = in->wind_dir_true_deg;
    g->wind_kt = in->wind_speed_kt;
}

/* FMGC outputs into the guidance feed; the managed speed of DESCENT / APPROACH replaces the FMS one. */
static void fmsa_fmgc_feed(A380XFmsFeed *f, const A380XFmsOutputs *o)
{
    const A380XFmgcOutputs *g = a380x_fmgc_outputs(&fmsa_fmgc);
    f->phase_valid = 1;
    f->phase = a380x_fms_phase(&fmsa_fms);
    f->cruise_altitude_ft = o->cruise_altitude_ft > 0 ? o->cruise_altitude_ft : 0.0;
    if (g->lnav_valid && fmsa_fmgc_in.position_valid) {
        f->route_valid = 1;
        f->nav_capture = g->nav_capture;
        f->route_xtk_nm = g->fbw_xtk_nm;
        f->route_track_error_deg = g->fbw_tae_deg;
        f->route_bank_deg = g->bank_ff_deg;
        f->managed_heading_deg = g->managed_heading_mag_deg;
        f->vertical_valid = isfinite(g->managed_altitude_ft);
        f->managed_altitude_ft = g->managed_altitude_ft;
        f->altitude_is_constraint = g->managed_altitude_is_constraint;
        f->path_valid = g->vnav_valid && isfinite(g->path_alt_ft);
        f->path_altitude_ft = g->path_alt_ft;
        f->path_vs_fpm = g->path_vs_fpm;
        f->vdev_ft = g->vdev_ft;
        f->path_idle = g->path_segment == 0 || g->path_segment == 3;
        f->before_tod = g->before_tod;
    }
    if (g->speed_valid && isfinite(g->speed_kt) && g->speed_kt > 80.0) {
        f->managed_speed_valid = 1;
        f->managed_speed_knots = g->speed_kt;
        f->managed_speed_is_mach = g->speed_is_mach;
        f->managed_mach = g->speed_is_mach ? g->speed_mach : NAN;
    }
}

/* TIME MARKERs (FCOM DSC-22-FMS-20-30): an ND pseudo waypoint where the aircraft will be at the
 * marker time (current ground speed along the ACTIVE plan); at that time TIME MARKER REACHED and,
 * with the aural option, a chime (fmsa_time_marker_pulse, a380x_aurals.inc); the marker is removed. */
static int fmsa_time_marker_pulse;
/* CHECK EO SPD SETTING (FCOM DSC-22-FMS-20-110): EO, CLIMB or CRUISE, not ALT* / ALT, selected speed outside
 * green dot +/- 10 kt. */
static int fmsa_eo_spd_msg;
/* FCOM DSC-22-FMS-20-110 messages computed from the guidance / FMGC state:
 * SET HOLD SPD (selected speed, between the hold decel point and the hold fix, > 5 kt off the hold speed),
 * LATERAL DISCONTINUITY AHEAD (30 s or less before flying into a discontinuity),
 * TIME TO EXIT (holding with no EXTRA fuel left), ADJUSTING SPD DUE TO RTA (new RTA speed, cleared after 15 s). */
static int fmsa_msg_hold, fmsa_msg_disco, fmsa_msg_exit;
static double fmsa_msg_rta_timer, fmsa_msg_rta_mach = NAN;
static void fmsa_cond_msg(int cond, int *latch, MfdMsgId id)
{
    if (cond && !*latch) mfd_msg_add(&fmsa_fms.msgs, id, NULL, NULL, NULL, NULL, NULL);
    if (!cond && *latch) mfd_msg_remove_id(&fmsa_fms.msgs, id);
    *latch = cond;
}
static void fmsa_fms_messages(double dt)
{
    const A380XFmgcOutputs *g = a380x_fmgc_outputs(&fmsa_fmgc);
    const A380XFplnPlan *p = fmsa_fpln ? a380x_fpln_plan(fmsa_fpln, A380X_PLAN_ACTIVE) : NULL;
    int a = p ? p->active_leg_index : -1;
    A380XFmsValue extra = a380x_fms_get(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_EXTRA);
    fmsa_cond_msg(g->hold_decel_reached && isfinite(g->hold_speed_kt) && g->hold_leg_index >= a && !guidance.speed_managed &&
                  fabs(guidance.speed_target_knots - g->hold_speed_kt) > 5.0, &fmsa_msg_hold, MFD_MSG_SET_HOLD_SPD);
    fmsa_cond_msg(p && a >= 0 && a + 1 < p->pri.count && a380x_fpln_is_disco(&p->pri.el[a + 1]) && guidance.lateral_mode == A380X_C1_NAV &&
                  isfinite(g->dtg_active_nm) && fmsa_fmgc_in.gs_kt > 60.0 && g->dtg_active_nm / fmsa_fmgc_in.gs_kt * 3600.0 <= 30.0,
                  &fmsa_msg_disco, MFD_MSG_LAT_DISCONTINUITY_AHEAD);
    fmsa_cond_msg(p && a >= 0 && a < p->pri.count && a380x_leg_is_hx(p->pri.el[a].type) && extra.has && extra.v <= 0.0,
                  &fmsa_msg_exit, MFD_MSG_TIME_TO_EXIT);
    if (fmsa_rta_active && isfinite(fmsa_rta_mach) && (!isfinite(fmsa_msg_rta_mach) || fabs(fmsa_rta_mach - fmsa_msg_rta_mach) >= 0.01)) {
        if (fmsa_msg_rta_timer <= 0.0) mfd_msg_add(&fmsa_fms.msgs, MFD_MSG_ADJUSTING_SPD_RTA, NULL, NULL, NULL, NULL, NULL);
        fmsa_msg_rta_timer = 15.0;
        fmsa_msg_rta_mach = fmsa_rta_mach;
    }
    if (fmsa_msg_rta_timer > 0.0 && (fmsa_msg_rta_timer -= dt) <= 0.0) mfd_msg_remove_id(&fmsa_fms.msgs, MFD_MSG_ADJUSTING_SPD_RTA);
}
/* Cruise steps (FlyByWire, FmcAircraftInterface.ts checkForCruiseStep): STEP AHEAD 20 NM before the next one. With
 * "Automatic Step Climb" (flyPad, Settings > Realism) in managed flight the FMS takes it as well: it turns the FCU
 * altitude to the step and pushes the knob half a second later. The knob is turned through its commands: whichever
 * autopilot flies has them, and answers within a few frames. */
#define FMSA_STEP_AHEAD_NM 20.0

static int fmsa_step_managed(void)   /* in cruise with NAV and no selected vertical mode */
{
    const A380XB1Message vm = guidance.vertical_mode;
    return fmsa_pred_valid && a380x_fms_phase(&fmsa_fms) == A380X_FMS_PHASE_CRUISE && guidance.lateral_mode == A380X_C1_NAV &&
           vm != A380X_B1_VS && vm != A380X_B1_FPA && vm != A380X_B1_OP_CLB && vm != A380X_B1_OP_DES;
}
static void fmsa_step_knob(unsigned int command)
{
    fmsa_sys_command(NULL, MFD_CAPT, command, A380X_MFD_ACT_ONCE);
}
static void fmsa_step_stop(void)
{
    if (fmsa_step.fine) fmsa_step_knob(A380X_FCUB_C_ALT_STEP_TOGGLE);
    fmsa_step.set_ft = NAN;
    fmsa_step.fine = 0;
}
/* The step that is ahead: its altitude, NAN for none */
static double fmsa_step_ahead(void)
{
    const A380XFplnPlan *p = fmsa_fpln ? a380x_fpln_plan(fmsa_fpln, A380X_PLAN_ACTIVE) : NULL;
    const A380XFmgcOutputs *g = a380x_fmgc_outputs(&fmsa_fmgc);
    double dist, alt;
    int i;
    if (!p) return NAN;
    for (i = p->active_leg_index < 1 ? 1 : p->active_leg_index; i < p->pri.count; ++i)
        if (!a380x_fpln_is_disco(&p->pri.el[i]) && p->pri.el[i].cruise_step.valid) break;
    if (i >= p->pri.count || p->pri.el[i].cruise_step.ignored || !fmsa_leg_pred[i].valid) return NAN;
    alt = p->pri.el[i].cruise_step.to_alt_ft;
    dist = fmsa_leg_pred[i].dist_from_aircraft_nm;
    if (!(dist < FMSA_STEP_AHEAD_NM)) return NAN;
    /* FlyByWire leaves out a step that ends less than 50 NM before the T/D (CruisePathBuilder.ts): about 10 NM for 1000 ft */
    if (g->vnav_valid && dist + fabs(alt - fmsa_in.baro_alt_ft) / 100.0 > g->dist_to_dest_nm - g->tod_dist_nm - 50.0) return NAN;
    return alt;
}
/* After each new prediction (2 Hz); it takes two, because the T/D follows a change of the plan a moment later */
static void fmsa_step_check(void)
{
    double alt;
    if (!fmsa_pred_valid || a380x_fms_phase(&fmsa_fms) != A380X_FMS_PHASE_CRUISE) {
        fmsa_step.announced_ft = NAN;
        fmsa_step.seen = 0;
        return;
    }
    alt = fmsa_step_ahead();
    fmsa_step.seen = isfinite(alt) ? fmsa_step.seen + 1 : 0;
    if (fmsa_step.seen < 2 || alt == fmsa_step.announced_ft) return;
    fmsa_step.announced_ft = alt;
    mfd_msg_add(&fmsa_fms.msgs, MFD_MSG_STEP_AHEAD, NULL, NULL, NULL, NULL, NULL);
    if (!fmsa_fms.cfg.auto_step_climb || !fmsa_step_managed()) return;
    fmsa_step.set_ft = alt;
    fmsa_step.wait_s = 0.0;
    fmsa_step.wait_frames = fmsa_step.push = 0;
    fmsa_step.turns = 12;
}
static void fmsa_step_drive(double dt)
{
    const double detent = guidance.altitude_increment_1000 ? 1000.0 : 100.0;
    double diff;
    int n;
    if (!isfinite(fmsa_step.set_ft)) return;
    if (!fmsa_step_managed()) { fmsa_step_stop(); return; }   /* the pilot has selected something else */
    fmsa_step.wait_s -= dt;
    if (--fmsa_step.wait_frames > 0 || fmsa_step.wait_s > 0.0) return;
    diff = fmsa_step.set_ft - guidance.selected_altitude_ft;
    if (fabs(diff) < 50.0 && fmsa_step.push) {
        fmsa_step_stop();
        fmsa_step_knob(A380X_FCUB_C_ALTITUDE_PUSH);
        return;
    }
    fmsa_step.push = fabs(diff) < 50.0;
    fmsa_step.wait_s = fmsa_step.push ? 0.5 : 0.2;
    fmsa_step.wait_frames = 6;
    if (fmsa_step.push) return;
    if (--fmsa_step.turns < 0) { fmsa_step_stop(); return; }
    if (fabs(diff) < detent - 50.0) {   /* a level between two thousands */
        fmsa_step_knob(A380X_FCUB_C_ALT_STEP_TOGGLE);
        fmsa_step.fine = !fmsa_step.fine;
        return;
    }
    for (n = (int)fmin(20.0, floor((fabs(diff) + 50.0) / detent)); n > 0; --n)
        fmsa_step_knob(diff > 0.0 ? A380X_FCUB_C_ALTITUDE_UP : A380X_FCUB_C_ALTITUDE_DOWN);
}
static void fmsa_eo_speed_check(const A380XFmsOutputs *o)
{
    int ph = a380x_fms_phase(&fmsa_fms);
    int cond = a380x_fms_engine_out(&fmsa_fms) && (ph == A380X_FMS_PHASE_CLIMB || ph == A380X_FMS_PHASE_CRUISE) &&
               guidance.vertical_mode != A380X_B1_ALT && guidance.vertical_mode != A380X_B1_ALT_STAR &&
               !guidance.speed_managed && o->green_dot_knots > 0 && fabs(guidance.speed_target_knots - o->green_dot_knots) > 10.0;
    if (cond && !fmsa_eo_spd_msg) mfd_msg_add(&fmsa_fms.msgs, MFD_MSG_CHECK_EO_SPD_SETTING, NULL, NULL, NULL, NULL, NULL);
    fmsa_eo_spd_msg = cond;
}
/* RTA SPD (FCOM DSC-22-FMS-10-40-60): the cruise Mach is adjusted on the predicted ETA of the RTA
 * waypoint (time ~ 1 / speed), within M.78 .. M.87; AT OR BEFORE only speeds up, AT OR AFTER only slows
 * down. Not taken into account in EO, without a clock, in DESCENT / APPROACH / GO AROUND or within 40 NM of
 * the T/D. TIME ERROR AT <wpt> beyond dT1 (30 s, + 60 s per 1000 NM beyond 2000 NM), cleared below dT2 (15 s). */
static int fmsa_rta_missed;
static void fmsa_rta_update(void)
{
    const A380XFplnPlan *p = fmsa_fpln ? a380x_fpln_plan(fmsa_fpln, A380X_PLAN_ACTIVE) : NULL;
    double now = a380x_fms_inputs(&fmsa_fms)->utc_seconds, econ = fmsa_fmgc_in.econ_mach > 0.3 ? fmsa_fmgc_in.econ_mach : 0.85;
    int leg = p ? a380x_fpln_rta_leg(p) : -1, ph = fmsa_fmgc_in.phase;
    const A380XFmgcOutputs *go = a380x_fmgc_outputs(&fmsa_fmgc);
    fmsa_rta_active = 0;
    fmsa_rta_error_s = NAN;
    if (leg < 0 || !isfinite(now) || fmsa_fmgc_in.engine_out || ph >= A380X_FMS_PHASE_DESCENT ||
        (ph == A380X_FMS_PHASE_CRUISE && isfinite(go->dist_to_dest_nm) && isfinite(go->tod_dist_nm) &&
         go->dist_to_dest_nm - go->tod_dist_nm < 40.0) ||
        !fmsa_leg_pred[leg].valid) { fmsa_rta_mach = NAN; fmsa_rta_missed = 0; return; }
    {
        double tp = fmsa_leg_pred[leg].seconds_from_present, t = fmod(p->rta.utc_s - now + 86400.0 + 43200.0, 86400.0) - 43200.0;
        double err = tp - t, dist = fmsa_leg_pred[leg].dist_from_aircraft_nm;
        double dt1 = 30.0 + fmax(0.0, dist - 2000.0) * 0.06, dt2 = 15.0 + fmax(0.0, dist - 2000.0) * 0.06;
        double m = isfinite(fmsa_rta_mach) ? fmsa_rta_mach : econ;
        int adjust = p->rta.type == 0 || (p->rta.type == 1 && err > 0.0) || (p->rta.type == 2 && err < 0.0);
        if (t > 60.0 && tp > 0.0) {
            double want = adjust ? m * tp / t : econ;
            m += (fmin(0.87, fmax(0.78, want)) - m) * 0.3;
        }
        fmsa_rta_mach = m;
        fmsa_rta_active = 1;
        fmsa_rta_error_s = err;
        if ((p->rta.type == 1 && err < 0.0) || (p->rta.type == 2 && err > 0.0)) err = 0.0;
        if (!fmsa_rta_missed && fabs(err) > dt1) {
            fmsa_rta_missed = 1;
            mfd_msg_add(&fmsa_fms.msgs, MFD_MSG_TIME_ERROR_AT, p->rta.ident, NULL, NULL, NULL, NULL);
        } else if (fmsa_rta_missed && fabs(err) < dt2) fmsa_rta_missed = 0;
    }
}
/* HISTORY winds (FCOM WIND page): the measured wind when descending through the cruise FL, FL250, FL150
 * and FL050, kept for the next flight's WIND page HISTORY tab. */
static int fmsa_hist_path(char *out, size_t n)   /* <Output/preferences>/A380X-XP12_history_wind.prf */
{
    char prefs[1024], *cut;
    prefs[0] = 0;
    XPLMGetPrefsPath(prefs);
    cut = strrchr(prefs, '/');
    if (!cut) cut = strrchr(prefs, '\\');
    if (!cut) return 0;
    cut[1] = 0;
    return snprintf(out, n, "%sA380X-XP12_history_wind.prf", prefs) < (int)n;
}
static void fmsa_history_save(void)
{
    char path[1200], part[1210];
    FILE *f;
    int i;
    if (!fmsa_fpln || !fmsa_hist_path(path, sizeof path) || !(f = a380x_prefs_begin(path, part, sizeof part))) return;
    for (i = 0; i < 4; ++i) {
        const A380XFplnWindEntry *h = &fmsa_fpln->history_wind[i];
        fprintf(f, "%d %.0f %.0f %.0f\n", h->valid ? 1 : 0, h->alt_ft, h->dir_true, h->spd_kt);
    }
    a380x_prefs_end(f, path, part);
}
static void fmsa_history_load(void)
{
    char path[1200], line[64];
    FILE *f;
    int i, v;
    float alt, dir, spd;
    if (!fmsa_fpln || !fmsa_hist_path(path, sizeof path) || !(f = fopen(path, "r"))) return;
    for (i = 0; i < 4 && fgets(line, sizeof line, f); ++i) {
        A380XFplnWindEntry *h = &fmsa_fpln->history_wind[i];
        if (sscanf(line, "%d %f %f %f", &v, &alt, &dir, &spd) != 4 || v != 1 || !(alt >= 0.0f && alt <= 45000.0f) ||
            !(dir >= 0.0f && dir <= 360.0f) || !(spd >= 0.0f && spd <= 300.0f)) continue;
        h->valid = 1; h->alt_ft = alt; h->dir_true = dir; h->spd_kt = spd;
    }
    fclose(f);
}
static void fmsa_history_winds(void)
{
    double alt = fmsa_in.baro_alt_ft, crz = fmsa_fmgc_in.cruise_alt_ft;
    const double lv[4] = {crz > 0 ? crz - 200.0 : NAN, 25000.0, 15000.0, 5000.0};
    int i;
    if (fmsa_fpln && fmsa_fmgc_in.phase == A380X_FMS_PHASE_DESCENT && isfinite(fmsa_hist_prev_alt) &&
        fmsa_hist_prev_alt - alt < 1000.0 && fmsa_in.wind_valid)   /* not when the aircraft was moved on the map */
        for (i = 0; i < 4; ++i)
            if (isfinite(lv[i]) && fmsa_hist_prev_alt > lv[i] && alt <= lv[i]) {
                A380XFplnWindEntry *h = &fmsa_fpln->history_wind[i];
                h->valid = 1; h->alt_ft = (float)(i == 0 ? crz : lv[i]);
                h->dir_true = (float)fmsa_in.wind_dir_true_deg; h->spd_kt = (float)fmsa_in.wind_speed_kt;
                fmsa_history_save();
            }
    fmsa_hist_prev_alt = alt;
}
static void fmsa_time_markers(void)
{
    const A380XFplnPlan *p = fmsa_fpln ? a380x_fpln_plan(fmsa_fpln, A380X_PLAN_ACTIVE) : NULL;
    double now = a380x_fms_inputs(&fmsa_fms)->utc_seconds, gs = fmsa_fmgc_in.gs_kt;
    int i;
    if (!fmsa_fpln || !isfinite(now)) return;
    for (i = 0; i < 4; ++i) {
        double t = fmsa_fpln->time_marker_utc[i], rem, d, la, lo;
        int k;
        if (!isfinite(t)) continue;
        rem = fmod(t - now + 86400.0 + 43200.0, 86400.0) - 43200.0;   /* -12 h .. +12 h */
        if (rem <= 0.0) {
            mfd_msg_add(&fmsa_fms.msgs, MFD_MSG_TIME_MARKER_REACHED, NULL, NULL, NULL, NULL, NULL);
            if (fmsa_fpln->time_marker_aural[i]) fmsa_time_marker_pulse = 1;
            fmsa_fpln->time_marker_utc[i] = NAN;
            continue;
        }
        if (!p || !fmsa_fmgc_in.position_valid || gs < 30.0 || fmsa_nd_pwp_count >= A380X_FMGC_MAX_ND_PWP) continue;
        d = gs * rem / 3600.0;
        la = fmsa_fmgc_in.lat_deg; lo = fmsa_fmgc_in.lon_deg;
        for (k = p->active_leg_index; k >= 0 && k < p->pri.count; ++k) {
            const A380XFplnLeg *l = &p->pri.el[k];
            double seg;
            if (a380x_fpln_is_disco(l) || !isfinite(l->term_lat) || !isfinite(l->term_lon)) break;
            seg = a380x_geo_distance_nm(la, lo, l->term_lat, l->term_lon);
            if (d <= seg) {
                A380XFmgcNdPwp *w = &fmsa_nd_pwp[fmsa_nd_pwp_count++];
                memset(w, 0, sizeof *w);
                w->symbol = 256;   /* FBW NdPwpSymbolTypeFlags.PwpTimeMarker */
                w->colour = A380X_PWP_WHITE;
                w->nd = A380X_PWP_ND_PATH;
                a380x_geo_destination(la, lo, a380x_geo_bearing_deg(la, lo, l->term_lat, l->term_lon), d, &w->lat, &w->lon);
                w->dist_ahead_nm = gs * rem / 3600.0;
                w->alt_ft = w->speed_kt = NAN;
                w->leg_index = k;
                w->before_term_nm = seg - d;
                break;
            }
            d -= seg; la = l->term_lat; lo = l->term_lon;
        }
    }
}

/* Flight loop, after adirs_update and before update_guidance (spec 07 section 1.4). */
static void fmsa_update(float dt, int powered)
{
    const A380XFmsOutputs *o;
    const A380XFplnPlan *active;
    int s;
    if (!fmsa_initialized) return;
    if (a380x_efb_settings_revision() != fmsa_settings_rev) fmsa_settings_read();
    fmsa_read_inputs(powered);
    if (fmsa_new_place && !--fmsa_new_place && fmsa_in.on_ground && a380x_fms_phase(&fmsa_fms) != A380X_FMS_PHASE_PREFLIGHT) {
        fmsa_plane_loaded();
        fmsa_fms.initialized = 0;   /* the phase of a start */
    }
    a380x_fms_update(&fmsa_fms, &fmsa_in, dt);
    o = a380x_fms_outputs(&fmsa_fms);
    /* FMGC every frame: LNAV path + leg sequencing (replaces a380x_fpln_update), VNAV, speeds. */
    fmsa_fmgc_inputs(&fmsa_fmgc_in, o);
    a380x_fmgc_update(&fmsa_fmgc, o->valid ? fmsa_fpln : NULL, &fmsa_fmgc_in, dt);
    fmsa_nd_pwp_count = o->valid ? fmsa_fmgc.out.nd_pwp_count : 0;
    if (fmsa_nd_pwp_count > 0) memcpy(fmsa_nd_pwp, fmsa_fmgc.out.nd_pwp, sizeof(fmsa_nd_pwp[0]) * (size_t)fmsa_nd_pwp_count);
    if (o->valid) { fmsa_time_markers(); fmsa_history_winds(); fmsa_eo_speed_check(o); fmsa_fms_messages(dt); }
    fmsa_step_drive(dt);
    fmsa_fpln_timer += dt;
    active = fmsa_fpln ? a380x_fpln_plan(fmsa_fpln, A380X_PLAN_ACTIVE) : NULL;
    if (fmsa_fpln_timer >= 0.5 || (active && !fmsa_pred_current(active))) {   /* F-PLN predictions at 2 Hz, and at once for a new plan or leg */
        fmsa_fpln_timer = 0.0;
        a380x_fmgc_predictions(&fmsa_fmgc, fmsa_fpln, &fmsa_fmgc_in, &fmsa_pred_feed, fmsa_leg_pred);
        if (active) { fmsa_pred_version = active->version; fmsa_pred_leg = active->active_leg_index; }
        fmsa_pred_valid = o->valid && fmsa_fmgc.out.lnav_valid;
        fmsa_rta_update();
        fmsa_step_check();
        /* destination predictions: TRIP, EFOB, ETA, LW on the FMS pages (FCOM DSC-22-FMS-10-40-30) */
        if (o->valid && isfinite(fmsa_pred_feed.dest_seconds))
            a380x_fms_set_destination_prediction(&fmsa_fms, fmsa_pred_feed.dest_dist_nm, fmsa_pred_feed.dest_seconds,
                                                 isfinite(fmsa_pred_feed.dest_efob_kg) ? fmsa_pred_feed.dest_efob_kg : NAN);
        else a380x_fms_clear_destination_prediction(&fmsa_fms);
    }
    fmsa_route_outputs();

    /* PFD / guidance feed (fms_feed is declared in a380x_avionics.c before the FCU adapter). */
    memset(&fms_feed, 0, sizeof(fms_feed));
    fms_feed.valid = o->valid;
    if (o->valid) {
        fms_feed.v1_knots = o->v1_knots;
        fms_feed.vr_knots = o->vr_knots;
        fms_feed.v2_knots = o->v2_knots;
        fms_feed.thr_red_alt_ft = o->thr_red_alt_valid ? o->thr_red_alt_ft : 0;
        {
            A380XFmsValue ne = a380x_fms_get(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_NOISE);
            A380XFmsValue nend = a380x_fms_get(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_NOISE_END);
            A380XFmsValue nn1 = a380x_fms_get(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_NOISE_N1);
            int on = ne.has && ne.v != 0 && nend.has && isfinite(nend.v) && nn1.has && isfinite(nn1.v);
            fms_feed.noise_end_ft = on ? nend.v : 0;
            fms_feed.noise_n1_pct = on ? nn1.v : 0;
        }
        fms_feed.managed_speed_valid = o->managed_speed_valid;
        fms_feed.managed_speed_knots = o->managed_speed_knots;
        fms_feed.managed_speed_is_mach = o->managed_speed_is_mach;
        fms_feed.managed_mach = o->managed_mach;
        fms_feed.f_speed_knots = o->f_speed_knots;
        fms_feed.s_speed_knots = o->s_speed_knots;
        fmsa_fmgc_feed(&fms_feed, o);
        /* FMA D3 (FBW D3Cell priority NO DH, RADIO, BARO; a380x_pfd_render.inc / xp-kit FM words). */
        fms_feed.minimum_mode = (o->no_dh || o->dh_ft == 0.0) ? 3 : o->dh_ft > 0.0 ? 1 : o->mda_ft >= 0.0 ? 2 : 0;
        fms_feed.minimum_ft = fms_feed.minimum_mode == 1 ? o->dh_ft : fms_feed.minimum_mode == 2 ? o->mda_ft : 0.0;
        /* DH from the FMS (spec 07 section 10.2): radio minimum in range replaces the stock RA bug;
         * NO DH or a BARO (MDA) minimum hides it. Without FMS minimums the RA bug stays in use. */
        if (o->dh_ft > 0.0 || o->dh_ft == 0.0 || o->mda_ft >= 0.0) {
            float dh = (o->dh_ft > 0.0 && o->minimums_in_range && !(o->mda_ft >= 0.0)) ? (float)o->dh_ft : -1.0f;
            refs.side[0].decision_height_value = dh;
            refs.side[1].decision_height_value = dh;
        }
    }

    /* FMC-initiated MFD navigation applies to both sides ([PORT] quirk 15). */
    if (o->nav_request_seq != fmsa_nav_seq) {
        fmsa_nav_seq = o->nav_request_seq;
        if (o->nav_request == A380X_FMS_NAV_DATA_STATUS) sys_fms_reset(); /* FMS reset / DONE */
        for (s = 0; s < MFD_SIDE_COUNT; ++s) {
            if (o->nav_request == A380X_FMS_NAV_DATA_STATUS) a380x_mfd_navigate(&mfda_mfd, (MfdSide)s, "fms/data/status");
            else if (o->nav_request == A380X_FMS_NAV_PERF) a380x_mfd_navigate(&mfda_mfd, (MfdSide)s, "fms/active/perf");
        }
    }

    /* MFD header / title-bar inputs. */
    for (s = 0; s < MFD_SIDE_COUNT; ++s) mfda_inputs.fms_failed[s] = (unsigned char)(a380x_fms_side_failed(&fmsa_fms, s) != 0);
    mfda_inputs.fms_knob = fmsa_ctl.switching_knob;
    mfda_inputs.fmc_a_healthy = (unsigned char)(o->fmc_healthy[0] != 0);
    mfda_inputs.fmc_b_healthy = (unsigned char)(o->fmc_healthy[1] != 0);
    a380x_fms_get_text(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_T_CALLSIGN, mfda_inputs.atc_callsign,
                       sizeof(mfda_inputs.atc_callsign));
    mfda_inputs.engine_out = (unsigned char)(a380x_fms_engine_out(&fmsa_fms) != 0);
    mfda_inputs.tmpy_exists = (unsigned char)(a380x_fms_tmpy_exists(&fmsa_fms) != 0);
    mfda_inputs.offset_flying = (unsigned char)(a380x_fmgc_outputs(&fmsa_fmgc)->offset_flying != 0);
    mfda_inputs.rta_mach = fmsa_rta_active ? fmsa_rta_mach : NAN;
    mfda_inputs.rta_error_s = fmsa_rta_active ? fmsa_rta_error_s : NAN;
    mfda_inputs.rta_missed = (unsigned char)(fmsa_rta_active && fmsa_rta_missed);
    {
        A380XFmsValue pen = a380x_fms_get(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, A380X_FMS_F_FUEL_PENALTY);
        mfda_inputs.fuel_penalty_active = (unsigned char)(pen.has && pen.v > 0.0);
    }
    mfda_inputs.metric_units = (unsigned char)(fmsa_fms.cfg.metric_units != 0);
    mfda_inputs.flight_phase = a380x_fms_phase(&fmsa_fms);
    if (fmsa_fpln && a380x_fpln_has_tmpy(fmsa_fpln)) mfda_inputs.tmpy_exists = 1;
    mfda_mfd.atc_msgs = &sys_atc_queue;
    sys_update(dt, powered);
}
