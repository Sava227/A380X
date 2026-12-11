/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380 brake to vacate (BTV) and runway overrun warning / protection (ROW/ROP): XPLM-free core.
 *
 * Translation of FlyByWire's A380X sources (FBW revision pinned in docs/ATTRIBUTION.md):
 *  - PRIM side, fbw-a380x/src/systems/systems-host/PseudoPRIM/BrakeToVacate.ts: the BTV runway (OANS selection, else
 *    the FMS landing runway, else the runway predicted between 500 and 300 ft RA, fbw-common/src/systems/oans/
 *    RopsRunwayPrediction.ts), the exit (OANS selection or the BTV STOP DISTANCE entry), the requested stopping
 *    distance (threshold to exit minus the 400 m touchdown zone), and below 600 ft RA the live remaining distances to
 *    the exit and to the runway end. Cleared when BTV disarms on the ground.
 *  - BCU side, fbw-a380x/src/wasm/systems/a380_systems/src/hydraulic/autobrakes.rs: BrakingDistanceCalculator (dry /
 *    wet / current-deceleration stopping distances), BtvDecelScheduler (ARMED -> ROT optimisation -> DECEL -> END OF
 *    BRAKING, the deceleration request with its safety margin, EXIT MISSED, ROT and turnaround estimates) and
 *    AutobrakeRunwayOverrunProtection (ROP maximum braking, the ROW/ROP status word).
 * Distances use great-circle geometry instead of FBW's airport-local projection (same result over a runway).
 * docs/AUTOBRAKE.md.
 */
#ifndef A380X_BTV_H
#define A380X_BTV_H
#include <math.h>
#include <stdio.h>
#include <string.h>

#define A380X_BTV_TDZ_M 400.0                 /* BTV_MIN_TOUCHDOWN_ZONE_DISTANCE */
#define A380X_BTV_EARTH_M 6371000.0
#define A380X_BTV_KT 0.514444444

/* An ARINC 429-style value: valid = normal operation. */
typedef struct { int valid; double value; } A380XBtvWord;

/* ---- geometry ------------------------------------------------------------------------------------- */
static inline double a380x_btv_rad(double d) { return d * 0.017453292519943295; }
static inline double a380x_btv_dist_m(double lat1, double lon1, double lat2, double lon2)
{
    double p1 = a380x_btv_rad(lat1), p2 = a380x_btv_rad(lat2), dp = p2 - p1, dl = a380x_btv_rad(lon2 - lon1);
    double h = sin(dp / 2) * sin(dp / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
    return 2.0 * A380X_BTV_EARTH_M * atan2(sqrt(h), sqrt(1.0 - h > 0.0 ? 1.0 - h : 0.0));
}
static inline double a380x_btv_bearing(double lat1, double lon1, double lat2, double lon2)
{
    double p1 = a380x_btv_rad(lat1), p2 = a380x_btv_rad(lat2), dl = a380x_btv_rad(lon2 - lon1);
    double b = atan2(sin(dl) * cos(p2), cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl)) * 57.29577951308232;
    return fmod(b + 360.0, 360.0);
}
static inline void a380x_btv_place(double lat, double lon, double brg, double dist_m, double *out_lat, double *out_lon)
{
    double p1 = a380x_btv_rad(lat), l1 = a380x_btv_rad(lon), b = a380x_btv_rad(brg), d = dist_m / A380X_BTV_EARTH_M;
    double p2 = asin(sin(p1) * cos(d) + cos(p1) * sin(d) * cos(b));
    double l2 = l1 + atan2(sin(b) * sin(d) * cos(p1), cos(d) - sin(p1) * sin(p2));
    *out_lat = p2 * 57.29577951308232;
    *out_lon = fmod(l2 * 57.29577951308232 + 540.0, 360.0) - 180.0;
}
static inline double a380x_btv_angle_diff(double a, double b) { double d = fmod(a - b + 540.0, 360.0) - 180.0; return fabs(d); }

/* ---- PRIM: brake to vacate ---------------------------------------------------------------------------- */
/* A runway as BTV uses it: landing threshold, opposite threshold (end of the landing distance), true bearing. */
typedef struct {
    int valid;
    char ident[12];               /* airport + designator, "EGLL27R" (FBW's runway ident) */
    double thr_lat, thr_lon, end_lat, end_lon, bearing_true, length_m;
} A380XBtvRunway;

typedef struct {
    double dt;
    const A380XBtvRunway *oans_runway;      /* OANS selection, NULL none */
    const A380XBtvRunway *fms_runway;       /* FMS landing runway, NULL none */
    const A380XBtvRunway *predicted_runway; /* RopsRunwayPrediction this step (adapter: a380x_btv_predict_runway) */
    int exit_set; char exit_name[16]; double exit_lat, exit_lon;   /* OANS exit selection */
    double manual_stop_m;                   /* OANS BTV STOP DISTANCE (<= 0 none) */
    int ra_valid; double ra_ft;             /* radio altitude (median / mean of the valid RAs) */
    int fws_phase;                          /* FWS flight phase 1..12 */
    double vs_max_fpm;                      /* highest valid IR vertical speed */
    int ppos_valid; double lat, lon;
    int on_ground;                          /* LGCIU */
    int autobrake_mode, autobrake_active;   /* A380X_AB_* (1 = BTV), braking demanded */
} A380XBtvPrimInputs;

typedef struct {
    A380XBtvRunway runway;
    int runway_is_oans;                     /* the runway came from the OANS (prioritised) */
    char oans_ident[12], fms_ident[12];     /* last sources seen (a new selection is an edge) */
    int exit_valid; char exit_name[16]; double exit_lat, exit_lon;
    double last_manual_stop_m, last_exit_lat, last_exit_lon;
    A380XBtvWord req_stop, rwy_length, rwy_bearing, rem_exit, rem_end;   /* the L:A32NX_OANS_* words */
    int appr_different_runway;              /* L:A32NX_BTV_APPR_DIFFERENT_RUNWAY */
    char nd_message[40];                    /* ndBtvMessage: "BTV 27R/A6", "BTV 27R/MANUAL", "RWY27R" */
    int btv_active_on_ground_last;
    double since_update;
} A380XBtvPrim;

static inline void a380x_btv_prim_clear(A380XBtvPrim *p)
{
    memset(&p->runway, 0, sizeof(p->runway));
    p->runway_is_oans = 0;
    p->exit_valid = 0; p->exit_name[0] = 0;
    p->req_stop.valid = p->rwy_length.valid = p->rwy_bearing.valid = p->rem_exit.valid = p->rem_end.valid = 0;
    p->req_stop.value = p->rem_exit.value = p->rem_end.value = 0.0;
    p->appr_different_runway = 0;
    p->nd_message[0] = 0;
}
static inline void a380x_btv_prim_init(A380XBtvPrim *p) { memset(p, 0, sizeof(*p)); a380x_btv_prim_clear(p); }

static inline void a380x_btv_set_runway(A380XBtvPrim *p, const A380XBtvRunway *r, int from_oans)
{
    int same = p->runway.valid && !strcmp(p->runway.ident, r->ident);
    p->runway = *r;
    p->runway_is_oans = from_oans;
    p->rwy_length.valid = p->rwy_bearing.valid = 1;
    p->rwy_length.value = r->length_m;
    p->rwy_bearing.value = r->bearing_true;
    p->rem_end.valid = p->rem_exit.valid = 1;
    p->rem_end.value = p->rem_exit.value = r->length_m - A380X_BTV_TDZ_M;
    p->appr_different_runway = 0;
    if (!same) {   /* a new runway: no exit yet, and the next exit / manual distance is taken even if unchanged */
        p->exit_valid = 0; p->exit_name[0] = 0; p->req_stop.valid = 0; p->nd_message[0] = 0;
        p->last_exit_lat = p->last_exit_lon = 0.0; p->last_manual_stop_m = 0.0;
    }
}
/* Exit at a position (OANS) or at a distance from the threshold (manual entry, exit "N/A"). */
static inline void a380x_btv_set_exit(A380XBtvPrim *p, const char *name, double lat, double lon, int manual)
{
    char rwy[8];
    if (!p->runway.valid) return;
    p->exit_valid = 1;
    snprintf(p->exit_name, sizeof(p->exit_name), "%s", name);
    p->exit_lat = lat; p->exit_lon = lon;
    p->req_stop.valid = 1;
    p->req_stop.value = a380x_btv_dist_m(p->runway.thr_lat, p->runway.thr_lon, lat, lon) - A380X_BTV_TDZ_M;
    snprintf(rwy, sizeof(rwy), "%s", strlen(p->runway.ident) > 4 ? p->runway.ident + 4 : "");
    snprintf(p->nd_message, sizeof(p->nd_message), "BTV %s/%s", rwy, manual ? "MANUAL" : name);
}

/* RopsRunwayPrediction: of the candidate runways (airports within 5 NM), the one whose threshold is nearest to the
 * touchdown point predicted on a 3 degree path, within 2 NM of it and aligned within 30 degrees. */
static inline int a380x_btv_predict_runway(const A380XBtvRunway *candidates, int n, double lat, double lon, double true_heading,
                                    double ra_ft)
{
    double to_touchdown_m = ra_ft * 0.3048 / tan(a380x_btv_rad(3.0)), tlat, tlon, best = 10.0 * 1852.0;
    int i, pick = -1;
    a380x_btv_place(lat, lon, true_heading, to_touchdown_m, &tlat, &tlon);
    for (i = 0; i < n; ++i) {
        double d;
        if (!candidates[i].valid) continue;
        d = a380x_btv_dist_m(tlat, tlon, candidates[i].thr_lat, candidates[i].thr_lon);
        if (d < best && d < 2.0 * 1852.0 && a380x_btv_angle_diff(candidates[i].bearing_true, true_heading) < 30.0) {
            best = d; pick = i;
        }
    }
    return pick;
}

/* The landing-runway prediction window: 500..300 ft RA, FWS phases 9..11, not climbing. */
static inline int a380x_btv_prediction_window(const A380XBtvPrimInputs *in)
{
    return in->ra_valid && in->ra_ft >= 300.0 && in->ra_ft <= 500.0 && in->fws_phase >= 9 && in->fws_phase <= 11
        && in->vs_max_fpm <= 400.0 && in->ppos_valid;
}

static inline void a380x_btv_prim_step(A380XBtvPrim *p, const A380XBtvPrimInputs *in)
{
    const A380XBtvRunway *want = in->oans_runway && in->oans_runway->valid ? in->oans_runway
                               : in->fms_runway && in->fms_runway->valid ? in->fms_runway : NULL;
    const char *oans = in->oans_runway && in->oans_runway->valid ? in->oans_runway->ident : "";
    const char *fms = in->fms_runway && in->fms_runway->valid ? in->fms_runway->ident : "";
    int btv_active_on_ground;
    /* runway source changed (OANS prioritised over the FMS) */
    if (strcmp(oans, p->oans_ident) || strcmp(fms, p->fms_ident)) {
        snprintf(p->oans_ident, sizeof(p->oans_ident), "%s", oans);
        snprintf(p->fms_ident, sizeof(p->fms_ident), "%s", fms);
        if (want) a380x_btv_set_runway(p, want, want == in->oans_runway);
        else a380x_btv_prim_clear(p);
    }
    /* exit: OANS selection (new position), else a new manual stop distance */
    if (in->exit_set && p->runway.valid && (in->exit_lat != p->last_exit_lat || in->exit_lon != p->last_exit_lon)
        && !(in->exit_lat == 0.0 && in->exit_lon == 0.0)) {
        p->last_exit_lat = in->exit_lat; p->last_exit_lon = in->exit_lon;
        a380x_btv_set_exit(p, in->exit_name, in->exit_lat, in->exit_lon, 0);
    }
    if (!in->exit_set) p->last_exit_lat = p->last_exit_lon = 0.0;
    if (in->manual_stop_m != p->last_manual_stop_m) {
        p->last_manual_stop_m = in->manual_stop_m;
        if (in->manual_stop_m > A380X_BTV_TDZ_M && p->runway.valid) {
            double lat, lon;
            a380x_btv_place(p->runway.thr_lat, p->runway.thr_lon, p->runway.bearing_true, in->manual_stop_m, &lat, &lon);
            a380x_btv_set_exit(p, "N/A", lat, lon, 1);
        }
    }
    /* 200 ms update rate, as FBW's UpdateThrottler */
    p->since_update += in->dt;
    if (p->since_update < 0.2) return;
    p->since_update = 0.0;
    /* landing runway detection between 500 and 300 ft RA: a predicted runway other than the BTV one replaces it
     * (until 350 ft RA when one is already set) and reverts BTV to HI (BTV_APPR_DIFFERENT_RUNWAY) */
    if (!a380x_btv_prediction_window(in)) p->appr_different_runway = 0;
    else if (in->predicted_runway && in->predicted_runway->valid) {
        int set = p->runway.valid;
        if (!set || (in->ra_ft < 350.0 && strcmp(p->oans_ident, in->predicted_runway->ident) && strcmp(p->runway.ident, in->predicted_runway->ident))) {
            a380x_btv_set_runway(p, in->predicted_runway, 0);
            p->appr_different_runway = 1;
            snprintf(p->nd_message, sizeof(p->nd_message), "RWY%s", in->predicted_runway->ident + (strlen(in->predicted_runway->ident) > 4 ? 4 : 0));
        }
    }
    /* remaining distances: below 600 ft RA, FWS phases 9..11, not climbing */
    if (!(in->ra_valid && in->ra_ft <= 600.0) || in->fws_phase < 9 || in->fws_phase > 11 || in->vs_max_fpm > 400.0
        || !p->runway.valid || !in->ppos_valid) {
        p->rem_exit.valid = p->rem_end.valid = 0;
        p->rem_exit.value = p->rem_end.value = 0.0;
    } else {
        double end_from_tdz = p->runway.length_m - A380X_BTV_TDZ_M;
        double end = a380x_btv_dist_m(in->lat, in->lon, p->runway.end_lat, p->runway.end_lon);
        p->rem_end.valid = 1;
        p->rem_end.value = floor((end < end_from_tdz ? end : end_from_tdz) * 10.0 + 0.5) / 10.0;
        if (p->exit_valid) {
            double exit_from_tdz = a380x_btv_dist_m(p->runway.thr_lat, p->runway.thr_lon, p->exit_lat, p->exit_lon) - A380X_BTV_TDZ_M;
            double exit = a380x_btv_dist_m(in->lat, in->lon, p->exit_lat, p->exit_lon);
            p->rem_exit.valid = 1;
            p->rem_exit.value = floor((exit < exit_from_tdz ? exit : exit_from_tdz) * 10.0 + 0.5) / 10.0;
        }
    }
    /* BTV disarmed on the ground after braking: clear the selection */
    btv_active_on_ground = in->autobrake_active && in->on_ground && in->autobrake_mode == 1;
    if (p->btv_active_on_ground_last && !btv_active_on_ground) a380x_btv_prim_clear(p);
    p->btv_active_on_ground_last = btv_active_on_ground;
}

/* ---- BCU: braking distance calculator ------------------------------------------------------------------ */
#define A380X_BTV_EST_MAX_DRY (-2.8)
#define A380X_BTV_EST_MAX_WET (-1.8)

typedef struct { double dry_m, wet_m, current_m, max_m; } A380XBtvDistances;

static inline double a380x_btv_lpf(double out, double in, double dt, double tau) { return dt > 0.0 ? out + (in - out) * dt / (dt + tau) : out; }
static inline double a380x_btv_stop_for(double v, double decel)
{
    double d;
    if (!(decel < -0.2)) return 0.0;
    d = v * v / (2.0 * fabs(decel));
    return d < 0.0 ? 0.0 : d > 5000.0 ? 5000.0 : d;
}
/* speed in m/s (ground speed), height above ground in ft, VAPP in kt, the deceleration used for the stop bar */
static inline void a380x_btv_distances_step(A380XBtvDistances *d, double dt, double ground_speed, double height_ft, double vapp_kt,
                                     double long_accel, double decel)
{
    double predicted = height_ft < 500.0 ? ground_speed : (vapp_kt > 100.0 ? vapp_kt : 100.0) * A380X_BTV_KT;
    if (ground_speed > 15.0) {
        d->wet_m = a380x_btv_lpf(d->wet_m, predicted * 5.0 + a380x_btv_stop_for(predicted, A380X_BTV_EST_MAX_WET), dt, 0.8);
        d->dry_m = a380x_btv_lpf(d->dry_m, predicted * 5.0 + a380x_btv_stop_for(predicted, A380X_BTV_EST_MAX_DRY), dt, 0.8);
    } else d->wet_m = d->dry_m = 0.0;
    if (long_accel < -0.2 && ground_speed > 15.0) {
        d->current_m = a380x_btv_lpf(d->current_m, a380x_btv_stop_for(ground_speed, decel), dt, 0.5);
        d->max_m = a380x_btv_lpf(d->max_m, a380x_btv_stop_for(ground_speed, A380X_BTV_EST_MAX_DRY), dt, 0.5);
    } else d->current_m = d->max_m = 0.0;
}
/* OANS_BTV_STOP_BAR_DISTANCE_ESTIMATED: shown at the front of the aircraft */
static inline double a380x_btv_stop_bar_m(const A380XBtvDistances *d) { return d->current_m + 40.0; }

/* ---- BCU: runway overrun warning / protection ------------------------------------------------------------ */
typedef struct {
    int operative, actively_braking;
    int max_braking_warning, set_max_reverse, keep_max_reverse, too_short_wet, too_short_dry;   /* status word bits 11..15 */
} A380XRop;

static inline double a380x_rop_rwy_end(const A380XBtvWord *end) { return end->valid ? end->value : 5000.0; }

static inline void a380x_rop_step(A380XRop *r, const A380XBtvWord *rwy_end, double ground_speed, int any_autobrake_active,
                           const A380XBtvDistances *d, int on_ground, int row_rop_lost, const double tla_deg[4])
{
    int full_rev, overrun, i, not_idle = 0;
    r->operative = !row_rop_lost && rwy_end->valid && ground_speed > 10.28;
    if (!r->operative) {
        if (!rwy_end->valid || !any_autobrake_active) r->actively_braking = 0;
        r->max_braking_warning = r->set_max_reverse = r->keep_max_reverse = r->too_short_wet = r->too_short_dry = 0;
        return;
    }
    full_rev = tla_deg[1] <= -20.0 && tla_deg[2] <= -20.0;
    if (any_autobrake_active) { if (d->max_m >= rwy_end->value) r->actively_braking = 1; }
    else r->actively_braking = 0;
    overrun = on_ground && d->max_m >= rwy_end->value;
    for (i = 0; i < 4; ++i) not_idle = not_idle || tla_deg[i] > 2.0;
    r->max_braking_warning = !not_idle && !any_autobrake_active && overrun;
    r->set_max_reverse = !full_rev && overrun && ground_speed / A380X_BTV_KT >= 80.0;
    r->keep_max_reverse = overrun && full_rev && ground_speed / A380X_BTV_KT <= 80.0;
    r->too_short_wet = !on_ground && d->wet_m >= rwy_end->value;
    r->too_short_dry = !on_ground && d->dry_m >= rwy_end->value;
}

/* ---- BCU: BTV deceleration scheduler --------------------------------------------------------------------- */
enum { A380X_BTV_DISABLED = 0, A380X_BTV_ARMED, A380X_BTV_ROT_OPTIMIZATION, A380X_BTV_DECEL, A380X_BTV_END_OF_BRAKING };
#define A380X_BTV_ROT_DECEL (-0.2)
#define A380X_BTV_DECEL_RATIO 0.98
#define A380X_BTV_MAX_DRY (-3.0)
#define A380X_BTV_MAX_WET (-2.0)
#define A380X_BTV_MIN_RWY_M 1500.0
#define A380X_BTV_OFFSET_M 65.5
#define A380X_BTV_RELEASE_M 50.0
#define A380X_BTV_RELEASE_MS 5.15
#define A380X_BTV_RELEASE_SAFETY 0.9
#define A380X_BTV_MARGIN_MAX 1.4
#define A380X_BTV_MARGIN_MIN 1.15
#define A380X_BTV_MARGIN_SHAPE 0.4
#define A380X_BTV_EXIT_MISSED_S 5.0
#define A380X_BTV_END_MARGIN_M 300.0

typedef struct {
    int state, lost, exit_missed;
    double rolling_m, decel_request, end_of_decel, desired_decel, actual_decel, final_remaining, remaining_at_decel;
    double dry_m, wet_m, rwy_end_m, exit_missed_time;
    A380XBtvWord rwy_length, req_stop, to_exit;
} A380XBtvScheduler;

static inline void a380x_btv_sched_disarm(A380XBtvScheduler *s)
{
    s->state = A380X_BTV_DISABLED;
    s->decel_request = s->end_of_decel = 5.0;
    s->final_remaining = s->remaining_at_decel = 0.0;
    s->desired_decel = A380X_BTV_MAX_DRY;
}
static inline void a380x_btv_sched_init(A380XBtvScheduler *s) { memset(s, 0, sizeof(*s)); a380x_btv_sched_disarm(s); }

static inline int a380x_btv_sched_authorized(const A380XBtvScheduler *s)
{
    return !s->lost && s->rwy_length.valid && s->rwy_length.value >= A380X_BTV_MIN_RWY_M && s->req_stop.valid
        && s->rwy_length.value > s->dry_m;
}
static inline void a380x_btv_sched_enable(A380XBtvScheduler *s)
{
    if (s->state == A380X_BTV_DISABLED && a380x_btv_sched_authorized(s)) s->state = A380X_BTV_ARMED;
}
static inline int a380x_btv_sched_armed(const A380XBtvScheduler *s) { return s->state != A380X_BTV_DISABLED; }

static inline double a380x_btv_sched_remaining(const A380XBtvScheduler *s)
{
    double raw = s->to_exit.valid ? s->to_exit.value : s->req_stop.value - s->rolling_m;   /* OANS, else fallback */
    double end = s->rwy_end_m - A380X_BTV_END_MARGIN_M, d = raw - A380X_BTV_OFFSET_M;
    if (end < 0.0) end = 0.0;
    return d < 0.0 ? 0.0 : d > end ? end : d;
}
static inline double a380x_btv_sched_margin(const A380XBtvScheduler *s)
{
    if (s->state == A380X_BTV_DECEL || s->state == A380X_BTV_END_OF_BRAKING) {
        double ratio = s->remaining_at_decel > 0.0 ? a380x_btv_sched_remaining(s) / s->remaining_at_decel : 0.0;
        double m = 1.0 + sqrt(ratio > 0.0 ? ratio : 0.0) * A380X_BTV_MARGIN_SHAPE;
        return m < A380X_BTV_MARGIN_MIN ? A380X_BTV_MARGIN_MIN : m > A380X_BTV_MARGIN_MAX ? A380X_BTV_MARGIN_MAX : m;
    }
    return A380X_BTV_MARGIN_MAX;
}
/* The deceleration target the BCU governor tracks (m/s^2; 5 = none). */
static inline double a380x_btv_sched_decel(const A380XBtvScheduler *s)
{
    switch (s->state) {
    case A380X_BTV_DECEL: return s->decel_request;
    case A380X_BTV_END_OF_BRAKING: return s->end_of_decel;
    case A380X_BTV_ROT_OPTIMIZATION: return A380X_BTV_ROT_DECEL;
    default: return 5.0;
    }
}
static inline double a380x_btv_sched_predicted_decel(const A380XBtvScheduler *s)
{
    switch (s->state) {
    case A380X_BTV_ROT_OPTIMIZATION: return s->decel_request;
    case A380X_BTV_DECEL: case A380X_BTV_END_OF_BRAKING: return s->actual_decel;
    default: return 0.0;
    }
}
/* One step, after the governor (FBW order). ground_speed m/s, long_accel m/s^2. */
static inline void a380x_btv_sched_step(A380XBtvScheduler *s, double dt, double ground_speed, double long_accel, int spoilers,
                                 const A380XBtvDistances *d, const A380XBtvWord *rwy_end)
{
    s->rwy_end_m = a380x_rop_rwy_end(rwy_end);
    s->wet_m = d->wet_m; s->dry_m = d->dry_m;
    s->actual_decel = long_accel;
    if (s->state >= A380X_BTV_ROT_OPTIMIZATION) s->rolling_m += ground_speed * dt; else s->rolling_m = 0.0;
    /* deceleration request */
    if (s->state >= A380X_BTV_ROT_OPTIMIZATION) {
        double release = A380X_BTV_RELEASE_MS * A380X_BTV_RELEASE_SAFETY, dv = ground_speed - release, raw, corrected;
        s->final_remaining = a380x_btv_sched_remaining(s);
        raw = -dv * dv / (2.0 * (s->final_remaining > 0.01 ? s->final_remaining : 0.01));
        corrected = raw * a380x_btv_sched_margin(s);
        if (s->exit_missed_time < A380X_BTV_EXIT_MISSED_S)
            s->exit_missed = corrected < A380X_BTV_MAX_DRY && dv > A380X_BTV_RELEASE_MS;
        s->decel_request = corrected < s->desired_decel ? s->desired_decel : corrected > 5.0 ? 5.0 : corrected;
    } else {
        s->decel_request = 5.0;
        s->exit_missed = 0;
    }
    s->exit_missed_time = s->exit_missed ? s->exit_missed_time + dt : 0.0;
    /* state */
    switch (s->state) {
    case A380X_BTV_ARMED:
        if (spoilers) {
            s->desired_decel = a380x_btv_sched_remaining(s) < s->wet_m ? A380X_BTV_MAX_DRY : A380X_BTV_MAX_WET;
            s->state = A380X_BTV_ROT_OPTIMIZATION;
        } else if (!a380x_btv_sched_authorized(s)) s->state = A380X_BTV_DISABLED;
        break;
    case A380X_BTV_ROT_OPTIMIZATION:
        if (s->decel_request < s->desired_decel * A380X_BTV_DECEL_RATIO) {
            s->remaining_at_decel = a380x_btv_sched_remaining(s);
            s->end_of_decel = s->decel_request;
            s->state = A380X_BTV_DECEL;
        }
        break;
    case A380X_BTV_DECEL:
        if (s->final_remaining < A380X_BTV_RELEASE_M || ground_speed <= A380X_BTV_RELEASE_MS) {
            s->end_of_decel = s->decel_request;
            s->state = A380X_BTV_END_OF_BRAKING;
        }
        break;
    case A380X_BTV_END_OF_BRAKING:
        if (ground_speed <= A380X_BTV_RELEASE_MS) a380x_btv_sched_disarm(s);
        break;
    default: break;
    }
}
static inline int a380x_btv_exit_missed(const A380XBtvScheduler *s) { return s->exit_missed_time >= A380X_BTV_EXIT_MISSED_S; }
/* BTV_ROT (s) and the turnaround estimates (min, max reverse / idle reverse); 0 = no computed data. */
static inline int a380x_btv_rot_s(const A380XBtvScheduler *s)
{
    double t;
    if (!s->req_stop.valid) return 0;
    t = s->req_stop.value * 0.0335;
    return (int)(t < 30.0 ? 30.0 : t > 200.0 ? 200.0 : t);
}
static inline void a380x_btv_turnaround_min(const A380XBtvScheduler *s, int *max_reverse, int *idle_reverse)
{
    double rot = a380x_btv_rot_s(s), m;
    *max_reverse = *idle_reverse = 0;
    if (!s->req_stop.valid || rot <= 0.0) return;
    m = 0.00495 * rot * rot - 1.2244 * rot + 204.0;
    m = m < 10.0 ? 10.0 : m > 500.0 ? 500.0 : m;
    if (a380x_btv_sched_remaining(s) < s->wet_m) m *= 1.1;
    *max_reverse = (int)m;
    m *= 1.15;
    *idle_reverse = (int)(m < 10.0 ? 10.0 : m > 500.0 ? 500.0 : m);
}

#endif
