/* SPDX-License-Identifier: GPL-3.0-or-later
 * Brake to vacate: the X-Plane side of the PRIM BTV function (a380x_btv.h) between the OANS on the ND pages
 * (xp-kit: shared protocol v10 nd_btv, written by a380x_xpkit_adapter.inc through btva_oans_select), the native FMS
 * (landing runway, VAPP, the navigation database for runway geometry and the 500..300 ft runway prediction) and
 * the BCU autobrake (a380x_center_right.inc calls btva_autobrake_inputs every step). The ND pages get the BTV words
 * back as FBW's L:vars through the "btv" object of the ND state (btva_nd_json). docs/AUTOBRAKE.md.
 * Unity-build include of a380x_avionics.c after the FMS and FWS adapters.
 */
#ifndef A380X_BTV_ADAPTER_INC
#define A380X_BTV_ADAPTER_INC
#include "a380x_btv.h"

static struct {
    A380XBtvPrim prim;
    A380XBtvRunway oans_rwy, fms_rwy, predicted;
    char oans_ident[16], oans_exit[16], fms_key[24];
    double oans_exit_lat, oans_exit_lon, oans_manual_m;
    unsigned clear_generation;
    int had_runway;
    double predict_timer;
    XPLMDataRef lat, lon, psi, vs, gs, agl, tla[4];
    int bound;
} btva;

static void btva_bind(void)
{
    static const char *const tla[4] = {"a380x/xp12/thrust/tla_1", "a380x/xp12/thrust/tla_2", "a380x/xp12/thrust/tla_3",
                                       "a380x/xp12/thrust/tla_4"};
    int i;
    if (btva.bound) return;
    btva.lat = XPLMFindDataRef("sim/flightmodel/position/latitude");
    btva.lon = XPLMFindDataRef("sim/flightmodel/position/longitude");
    btva.psi = XPLMFindDataRef("sim/flightmodel/position/true_psi");
    btva.vs = XPLMFindDataRef("sim/flightmodel/position/vh_ind_fpm");
    btva.gs = XPLMFindDataRef("sim/flightmodel/position/groundspeed");
    btva.agl = XPLMFindDataRef("sim/flightmodel/position/y_agl");
    for (i = 0; i < 4; ++i) btva.tla[i] = XPLMFindDataRef(tla[i]);
    btva.bound = btva.lat && btva.lon && btva.psi && btva.vs && btva.gs && btva.agl;
}
static double btva_get(XPLMDataRef r)
{
    double v;
    if (!r) return NAN;
    v = (XPLMGetDataRefTypes(r) & xplmType_Double) ? XPLMGetDatad(r) : (double)XPLMGetDataf(r);
    return isfinite(v) ? v : NAN;
}

/* "27R" -> "09L" */
static void btva_opposite(const A380XNavRunway *r, char *out, size_t size)
{
    int n = (r->number + 17) % 36 + 1;
    char side = r->side == 'L' ? 'R' : r->side == 'R' ? 'L' : r->side;
    if (side) snprintf(out, size, "%02d%c", n, side); else snprintf(out, size, "%02d", n);
}
/* BTV runway from the navigation database: landing threshold, the physical end (the opposite runway's start, else
 * this runway's start + length along its true bearing), true bearing, the distance between them. */
static int btva_runway(const char *icao, const char *designator, A380XBtvRunway *out)
{
    const A380XNavAirport *apt;
    const A380XNavRunway *r, *opp;
    char other[8];
    memset(out, 0, sizeof(*out));
    if (!fmsa_nav || !icao || !icao[0] || !designator || !designator[0]) return 0;
    apt = a380x_nav_airport(fmsa_nav, icao);
    if (!apt || !(r = a380x_nav_runway(apt, designator)) || !isfinite(r->thr_lat) || !isfinite(r->thr_lon)) return 0;
    btva_opposite(r, other, sizeof(other));
    opp = a380x_nav_runway(apt, other);
    if (opp && isfinite(opp->start_lat) && isfinite(opp->start_lon)) {
        out->end_lat = opp->start_lat; out->end_lon = opp->start_lon;
    } else if (isfinite(r->true_brg) && isfinite(r->length_ft) && isfinite(r->start_lat) && isfinite(r->start_lon)) {
        a380x_btv_place(r->start_lat, r->start_lon, r->true_brg, r->length_ft * 0.3048, &out->end_lat, &out->end_lon);
    } else return 0;
    out->bearing_true = a380x_btv_bearing(r->thr_lat, r->thr_lon, out->end_lat, out->end_lon);
    out->length_m = a380x_btv_dist_m(r->thr_lat, r->thr_lon, out->end_lat, out->end_lon);
    if (!(out->length_m > 100.0)) return 0;
    out->valid = 1;
    out->thr_lat = r->thr_lat; out->thr_lon = r->thr_lon;
    snprintf(out->ident, sizeof(out->ident), "%.7s%.3s", icao, r->designator);
    return 1;
}
/* The OANS ident: airport + threshold ("EGLL27R", "K1G427"): the designator is the trailing 2 digits + L/R/C. */
static int btva_runway_from_ident(const char *ident, A380XBtvRunway *out)
{
    char icao[8], designator[4];
    size_t n = strlen(ident), d;
    memset(out, 0, sizeof(*out));
    if (n < 5 || n > 11) return 0;
    d = (ident[n - 1] == 'L' || ident[n - 1] == 'R' || ident[n - 1] == 'C') ? n - 3 : n - 2;
    if (d < 3 || d > 7 || ident[d] < '0' || ident[d] > '9' || ident[d + 1] < '0' || ident[d + 1] > '9') return 0;
    snprintf(icao, sizeof(icao), "%.*s", (int)d, ident);
    snprintf(designator, sizeof(designator), "%s", ident + d);
    return btva_runway(icao, designator, out);
}

/* From a380x_xpkit_adapter.inc: an ND page's OANS selection changed (the last page to change wins). */
static inline void btva_oans_select(const char *runway, const char *exit, double lat, double lon, double manual_m)
{
    if (strcmp(runway, btva.oans_ident)) {
        snprintf(btva.oans_ident, sizeof(btva.oans_ident), "%s", runway);
        if (!runway[0] || !btva_runway_from_ident(runway, &btva.oans_rwy)) memset(&btva.oans_rwy, 0, sizeof(btva.oans_rwy));
    }
    snprintf(btva.oans_exit, sizeof(btva.oans_exit), "%s", exit);
    btva.oans_exit_lat = lat; btva.oans_exit_lon = lon;
    btva.oans_manual_m = manual_m;
}

static void btva_fms_runway(void)
{
    const A380XFplnPlan *plan = fmsa_fpln ? a380x_fpln_plan(fmsa_fpln, A380X_PLAN_ACTIVE) : NULL;
    char key[24];
    snprintf(key, sizeof(key), "%s/%s", plan ? plan->pri.dest_icao : "", plan ? plan->pri.dest_rwy : "");
    if (!strcmp(key, btva.fms_key)) return;
    snprintf(btva.fms_key, sizeof(btva.fms_key), "%s", key);
    if (!plan || !btva_runway(plan->pri.dest_icao, plan->pri.dest_rwy, &btva.fms_rwy)) memset(&btva.fms_rwy, 0, sizeof(btva.fms_rwy));
}

/* RopsRunwayPrediction candidates: the runways of the airports within 5 NM (at most 5 airports), every 0.5 s. */
static int btva_predict(double lat, double lon, double heading, double ra_ft)
{
    A380XNavFix airports[5];
    A380XBtvRunway candidates[48];
    int n = 0, i, k, count, pick;
    if (!fmsa_nav) return 0;
    count = a380x_nav_nearby(fmsa_nav, lat, lon, 5.0, A380X_NAVMASK(A380X_NAV_AIRPORT), airports, 5);
    for (i = 0; i < count && i < 5; ++i) {
        const A380XNavAirport *apt = a380x_nav_airport(fmsa_nav, airports[i].ident);
        if (!apt) continue;
        for (k = 0; k < apt->runway_count && n < 48; ++k)
            if (btva_runway(airports[i].ident, apt->runways[k].designator, &candidates[n])) ++n;
    }
    pick = a380x_btv_predict_runway(candidates, n, lat, lon, heading, ra_ft);
    if (pick < 0) return 0;
    btva.predicted = candidates[pick];
    return 1;
}

/* One PRIM step and the BCU's BTV inputs (called by the autobrake step, dt 0 from a click). */
static void btva_autobrake_inputs(A380XAutobrakeInputs *in, double dt, int autobrake_mode, int autobrake_active)
{
    A380XBtvPrimInputs p;
    const A380XFmsOutputs *fms = a380x_fms_outputs(&fmsa_fms);
    double lat, lon, ra = refs.side[0].radio_altitude_value;
    int i, have_prediction = 0;
    btva_bind();
    memset(&p, 0, sizeof(p));
    lat = btva_get(btva.lat); lon = btva_get(btva.lon);
    p.dt = dt;
    btva_fms_runway();
    p.oans_runway = btva.oans_rwy.valid ? &btva.oans_rwy : NULL;
    p.fms_runway = btva.fms_rwy.valid ? &btva.fms_rwy : NULL;
    p.exit_set = btva.oans_exit[0] && !(btva.oans_exit_lat == 0.0 && btva.oans_exit_lon == 0.0);
    snprintf(p.exit_name, sizeof(p.exit_name), "%s", btva.oans_exit);
    p.exit_lat = btva.oans_exit_lat; p.exit_lon = btva.oans_exit_lon;
    p.manual_stop_m = btva.oans_manual_m;
    p.ra_valid = refs.side[0].radio_altitude_valid && isfinite(ra);
    p.ra_ft = p.ra_valid ? ra : 0.0;
    p.fws_phase = published.flight_phase;
    p.vs_max_fpm = isfinite(btva_get(btva.vs)) ? btva_get(btva.vs) : 0.0;
    p.ppos_valid = isfinite(lat) && isfinite(lon);
    p.lat = p.ppos_valid ? lat : 0.0; p.lon = p.ppos_valid ? lon : 0.0;
    p.on_ground = in->main_compressed;
    p.autobrake_mode = autobrake_mode; p.autobrake_active = autobrake_active;
    btva.predict_timer += dt;
    if (p.ppos_valid && a380x_btv_prediction_window(&p) && btva.predict_timer >= 0.5) {
        btva.predict_timer = 0.0;
        have_prediction = btva_predict(lat, lon, btva_get(btva.psi), p.ra_ft);
    }
    p.predicted_runway = have_prediction ? &btva.predicted : NULL;
    a380x_btv_prim_step(&btva.prim, &p);
    if (btva.had_runway && !btva.prim.runway.valid) {
        ++btva.clear_generation;   /* the OANS pages drop their selection */
        btva.oans_ident[0] = btva.oans_exit[0] = 0;
        memset(&btva.oans_rwy, 0, sizeof(btva.oans_rwy));
        btva.oans_exit_lat = btva.oans_exit_lon = btva.oans_manual_m = 0.0;
    }
    btva.had_runway = btva.prim.runway.valid;
    /* BCU inputs: the PRIM's words, ground speed, height, VAPP, thrust levers */
    in->rwy_length = btva.prim.rwy_length;
    in->req_stop = btva.prim.req_stop;
    in->to_exit = btva.prim.rem_exit;
    in->to_rwy_end = btva.prim.rem_end;
    in->appr_different_runway = btva.prim.appr_different_runway;
    in->ground_speed = isfinite(btva_get(btva.gs)) ? btva_get(btva.gs) : 0.0;
    in->height_ft = isfinite(btva_get(btva.agl)) ? btva_get(btva.agl) * 3.28084 : 0.0;
    in->vapp_kt = fms && isfinite(fms->approach_vapp_knots) ? fms->approach_vapp_knots : 0.0;
    for (i = 0; i < 4; ++i) { double t = btva_get(btva.tla[i]); in->tla_deg[i] = isfinite(t) ? t : 0.0; }
}

#endif
