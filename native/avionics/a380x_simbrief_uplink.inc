/* SPDX-License-Identifier: GPL-3.0-or-later
 * SimBrief company F-PLN (MFD INIT CPNY F-PLN REQUEST / RECEIVED CPNY F-PLN INSERT* / CLEAR*), after FBW
 * FlightManagementComputer.cpnyFplnRequest / insertCpnyFpln and SimBriefUplinkAdapter (procedures not
 * uplinked, as FBW's A380: the crew selects SID / STAR / approach). Included after a380x_fms_adapter.inc.
 *
 * REQUEST fetches the latest OFP (a380x_simbrief_net.c); a valid one (origin and destination in the navigation
 * database) queues COMPANY F-PLN RECEIVED WAITING FOR INSERTION. INSERT* builds into the requested plan:
 *   FROM / TO / ALTN (the FMS INIT entries), the en-route chunks (waypoints, lat/lon points, airways with their
 *   termination fixes, the nearest of same-named fixes), the STEP ALTs of general.stepclimb_string, then (after
 *   the ACTIVE TMPY is inserted) FLT NBR, CI, CRZ FL, TRANS ALT / FL, TROPO, PAX, TAXI, RTE RSV, ALTN, FINAL
 *   and BLOCK fuel, and the winds (CLB / DES profiles, 4 CRZ levels per waypoint, SAT at CRZ FL, ALTN) through
 *   the WIND page draft. ZFW / ZFWCG stay crew entries (the aircraft's loaded weight, not the OFP estimate).
 * The flyPad "Load into FMS" (a380x_simbrief_post_uplink) offers the current OFP the same way, to ACTIVE.
 *
 * CPNY WIND REQUEST (INIT and WIND pages) fetches the latest OFP for its winds only: COMPANY WIND DATA RECEIVED
 * WAITING FOR INSERTION when it is for the plan's FROM / TO, else RECEIVED COMPANY WIND DATA NOT VALID. INSERT*
 * replaces the plan's winds; once airborne the climb winds stay (FBW PendingWindUplinkParser).
 */
#include "a380x_simbrief_net.h"
#include "a380x_mfd_page_init.h"   /* A380XMfdCpnyFplnHooks */

static int sbu_req_plan = -1, sbu_available, sbu_fetching;
static int sbu_wind_plan = -1, sbu_wind_ready, sbu_wind_fetching;   /* CPNY WIND REQUEST; one fetch at a time */

static void sbu_msg(MfdMsgId id) { mfd_msg_add(&fmsa_fms.msgs, id, NULL, NULL, NULL, NULL, NULL); }

static void sbu_log(const char *fmt, ...)
{
    char line[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    XPLMDebugString(line);
}

static void sbu_clear(void)
{
    sbu_available = 0;
    sbu_req_plan = -1;
    mfd_msg_remove_id(&fmsa_fms.msgs, MFD_MSG_COM_FPLN_RECEIVED);
}

/* An OFP arrived for sbu_req_plan: valid when both airports are in the database. */
static void sbu_received(void)
{
    const A380XOfp *o = a380x_simbrief_ofp();
    mfd_msg_remove_id(&fmsa_fms.msgs, MFD_MSG_RECEIVED_CPNY_FPLN_NOT_VALID);
    if (!o || !fmsa_nav || !a380x_nav_airport(fmsa_nav, o->origin) || !a380x_nav_airport(fmsa_nav, o->dest)) {
        sbu_msg(MFD_MSG_RECEIVED_CPNY_FPLN_NOT_VALID);
        sbu_log("A380X SimBrief: company F-PLN %s-%s not valid (airport not in the navigation database)\n",
                o ? o->origin : "?", o ? o->dest : "?");
        sbu_req_plan = -1;
        sbu_available = 0;
        return;
    }
    sbu_available = 1;
    sbu_msg(MFD_MSG_COM_FPLN_RECEIVED);
}

/* ---- Build ------------------------------------------------------------------------------------------------ */
static int sbu_cur(int plan)
{
    return plan == A380X_PLAN_ACTIVE && a380x_fpln_has_tmpy(fmsa_fpln) ? A380X_PLAN_TEMPORARY : plan;
}

/* FBW setInsertHeadToEndOfEnroute: the last origin..en-route element, before a trailing discontinuity. */
static int sbu_head(int plan)
{
    const A380XFplnPlan *p = a380x_fpln_plan(fmsa_fpln, sbu_cur(plan));
    int i, h = 0;
    if (!p) return -1;
    for (i = 0; i < p->pri.count; ++i) if (p->pri.el[i].segment <= A380X_SEG_ENROUTE) h = i;
    if (h > 0 && a380x_fpln_is_disco(&p->pri.el[h])) --h;
    return h;
}

/* Same-named fixes, nearest to the OFP position first. */
static int sbu_fixes(const char *ident, double lat, double lon, A380XNavFix *out, int max)
{
    int n = a380x_nav_find(fmsa_nav, ident, A380X_NAVMASK_PLACE, out, max);
    if (n > max) n = max;
    if (n > 1 && isfinite(lat) && isfinite(lon)) a380x_nav_sort_nearest(out, n, lat, lon);
    return n > 0 ? n : 0;
}

static int sbu_waypoint(int plan, const char *ident, double lat, double lon)
{
    A380XNavFix f[8];
    int h = sbu_head(plan);
    if (h < 0 || sbu_fixes(ident, lat, lon, f, 8) == 0) {
        sbu_log("A380X SimBrief: %s not in the navigation database, left out\n", ident);
        return 0;
    }
    return a380x_fpln_next_waypoint(fmsa_fpln, plan, 0, h, &f[0]) == 0;
}

static void sbu_route(int plan, const A380XOfp *o, int *placed, int *missed)
{
    static A380XOfpChunk ch[A380X_OFP_MAX_FIXES * 2];
    int n = a380x_ofp_route_chunks(o, ch, (int)(sizeof ch / sizeof ch[0])), i, pending = 0;
    for (i = 0; i < n; ++i) {
        const A380XOfpChunk *c = &ch[i];
        int ok = 1;
        switch (c->kind) {
        case A380X_OFP_PROCEDURE: continue;                  /* doUplinkProcedures false (FBW A380) */
        case A380X_OFP_SID_TRANS:
        case A380X_OFP_WAYPOINT: ok = sbu_waypoint(plan, c->ident, c->lat, c->lon); break;
        case A380X_OFP_LATLON: {
            A380XNavFix f;
            int h = sbu_head(plan);
            ok = h >= 0 && a380x_nav_make_latlon(c->lat, c->lon, c->ident, &f) &&
                 a380x_fpln_next_waypoint(fmsa_fpln, plan, 0, h, &f) == 0;
            break;
        }
        case A380X_OFP_AIRWAY: {
            const A380XFplnPlan *p = a380x_fpln_plan(fmsa_fpln, sbu_cur(plan));
            int h = sbu_head(plan);
            if (!pending) {
                if (!p || h < 0 || a380x_fpln_is_disco(&p->pri.el[h]) || a380x_fpln_airway_start(fmsa_fpln, plan, 0, h)) {
                    ok = 0;   /* the airway's entry fix was not found: its termination goes in as a fix */
                    break;
                }
                pending = 1;
            }
            if (a380x_fpln_airway_via(fmsa_fpln, plan, c->ident)) {
                sbu_log("A380X SimBrief: airway %s not found, entry cancelled\n", c->ident);
                a380x_fpln_airway_cancel(fmsa_fpln, plan);
                pending = 0;
                ok = 0;
            }
            break;
        }
        case A380X_OFP_AWY_TERM: {
            A380XNavFix f[8];
            int k, m = sbu_fixes(c->ident, c->lat, c->lon, f, 8), done = 0;
            if (pending) {
                for (k = 0; k < m && !done; ++k) done = a380x_fpln_airway_to_fix(fmsa_fpln, plan, &f[k], 0) == 0;
                if (done) done = a380x_fpln_airway_finalise(fmsa_fpln, plan) == 0;
                if (!done) a380x_fpln_airway_cancel(fmsa_fpln, plan);
                pending = 0;
            }
            if (!done) done = m > 0 && sbu_head(plan) >= 0 &&
                              a380x_fpln_next_waypoint(fmsa_fpln, plan, 0, sbu_head(plan), &f[0]) == 0;
            ok = done;
            break;
        }
        }
        if (ok) ++*placed; else ++*missed;
    }
    if (pending) a380x_fpln_airway_cancel(fmsa_fpln, plan);
}

static int sbu_steps(int plan, const A380XOfp *o)
{
    int s, i, n = 0;
    for (s = 0; s < o->nsteps; ++s) {
        const A380XFplnPlan *p = a380x_fpln_plan(fmsa_fpln, sbu_cur(plan));
        for (i = 1; p && i < p->pri.count; ++i)
            if (p->pri.el[i].segment == A380X_SEG_ENROUTE && !strcmp(p->pri.el[i].ident, o->step[s].ident)) break;
        if (p && i < p->pri.count && a380x_fpln_add_cruise_step(fmsa_fpln, plan, i, o->step[s].alt_ft) == 0) ++n;
        else sbu_log("A380X SimBrief: step to FL%03.0f at %s not on the route\n", o->step[s].alt_ft / 100.0, o->step[s].ident);
    }
    return n;
}

/* Loaded ZFW / ZFWCG (a380x_perf_adapter.inc perf_zfw; set by the plugin, NULL in the uplink test). */
static int (*sbu_zfw_source)(double *kg, double *cg);

static void sbu_set(int plan, A380XFmsField f, double v)
{
    MfdFmsError err;
    memset(&err, 0, sizeof err);
    if (isfinite(v) && v >= 0.0) a380x_fms_enter(&fmsa_fms, plan, f, v, &err);
}

static void sbu_perf(int plan, const A380XOfp *o)
{
    MfdFmsError err;
    char flt[16];
    memset(&err, 0, sizeof err);
    snprintf(flt, sizeof flt, "%s", o->callsign[0] ? o->callsign : o->flight_number);
    if (flt[0]) { flt[10] = 0; a380x_fms_enter_text(&fmsa_fms, plan, A380X_FMS_T_FLT_NBR, flt, &err); }
    if (o->ci >= 0) sbu_set(plan, A380X_FMS_F_CI, o->ci);
    if (o->crz_ft > 0) sbu_set(plan, A380X_FMS_F_CRZ_FL, floor(o->crz_ft / 100.0 + 0.5));
    if (o->origin_trans_alt_ft > 0) sbu_set(plan, A380X_FMS_F_TRANS_ALT, o->origin_trans_alt_ft);
    if (o->dest_trans_level_ft > 0) sbu_set(plan, A380X_FMS_F_TRANS_FL, floor(o->dest_trans_level_ft / 100.0 + 0.5));
    if (o->tropo_ft > 0) sbu_set(plan, A380X_FMS_F_TROPO, floor(o->tropo_ft / 10.0 + 0.5) * 10.0);
    sbu_set(plan, A380X_FMS_F_PAX, o->pax);
    sbu_set(plan, A380X_FMS_F_TAXI, o->taxi);
    sbu_set(plan, A380X_FMS_F_RTE_RSV, o->cont);
    if (o->altn[0]) sbu_set(plan, A380X_FMS_F_ALTN_FUEL, o->altn_fuel);
    sbu_set(plan, A380X_FMS_F_FINAL_FUEL, o->final_fuel);
    if (!a380x_fms_engines_were_started(&fmsa_fms)) sbu_set(plan, A380X_FMS_F_BLOCK, o->block);
    {   /* ZFW / ZFWCG of the loaded aircraft (weight & balance), not the OFP's estimate */
        double kg, cg;
        if (sbu_zfw_source && sbu_zfw_source(&kg, &cg)) {
            sbu_set(plan, A380X_FMS_F_ZFW, kg);
            sbu_set(plan, A380X_FMS_F_ZFWCG, cg);
        }
    }
}

/* CLB (clb = 0: the plan's own stay) / DES profiles, CRZ levels per waypoint, SAT and ALTN wind (the WIND page
 * draft, then inserted). */
static int sbu_winds(int plan, const A380XOfp *o, int clb)
{
    A380XFplnWindEntry keep[A380X_FPLN_WIND_LEVELS];
    A380XFlightPlans *fp = fmsa_fpln;
    const A380XFplnPlan *p = a380x_fpln_plan(fp, plan);
    A380XOfpWind w[A380X_FPLN_WIND_LEVELS], x;
    float lv[4];
    int n, i, k, nl, fix = 0, legs = 0;
    if (!p || !o->nfix) return 0;
    a380x_fpln_wind_draft_begin(fp, plan);
    if (!fp->wind_draft.active || fp->wind_draft.plan != plan) return 0;
    memcpy(keep, fp->wind_draft.w.clb, sizeof keep);
    memset(&fp->wind_draft.w, 0, sizeof fp->wind_draft.w);
    if (!clb) memcpy(fp->wind_draft.w.clb, keep, sizeof keep);
    n = clb ? a380x_ofp_climb_winds(o, w, A380X_FPLN_WIND_LEVELS) : 0;
    for (i = 0; i < n; ++i) {
        fp->wind_draft.w.clb[i].valid = 1;
        fp->wind_draft.w.clb[i].alt_ft = w[i].alt_ft;
        fp->wind_draft.w.clb[i].dir_true = w[i].dir_true;
        fp->wind_draft.w.clb[i].spd_kt = w[i].spd_kt;
    }
    n = a380x_ofp_descent_winds(o, w, A380X_FPLN_WIND_LEVELS);
    for (i = 0; i < n; ++i) {
        fp->wind_draft.w.des[i].valid = 1;
        fp->wind_draft.w.des[i].alt_ft = w[i].alt_ft;
        fp->wind_draft.w.des[i].dir_true = w[i].dir_true;
        fp->wind_draft.w.des[i].spd_kt = w[i].spd_kt;
    }
    nl = a380x_ofp_cruise_levels(o, lv, 4);
    for (k = 0; k < nl; ++k) { fp->wind_draft.w.crz_level_valid[k] = 1; fp->wind_draft.w.crz_level_ft[k] = lv[k]; }
    if (o->crz_ft > 0) { fp->wind_draft.w.sat_level_valid = 1; fp->wind_draft.w.sat_level_ft = o->crz_ft; }
    if (o->altn[0] && isfinite(o->altn_wind_dir) && isfinite(o->altn_wind_spd)) {
        fp->wind_draft.w.altn_valid = 1;
        fp->wind_draft.w.altn_dir_true = o->altn_wind_dir;
        fp->wind_draft.w.altn_spd_kt = o->altn_wind_spd;
    }
    for (i = 0; i < p->pri.count && i < A380X_FPLN_MAX_ELEMENTS; ++i) {
        int f;
        for (k = 0; k < 4; ++k) fp->wind_draft.leg[i][k].entered = 0;
        fp->wind_draft.sat_e[i] = 0;
        if (p->pri.el[i].segment != A380X_SEG_ENROUTE || !p->pri.el[i].ident[0]) continue;
        for (f = fix; f < o->nfix && strcmp(o->fix[f].ident, p->pri.el[i].ident); ++f) {}
        if (f >= o->nfix || o->fix[f].stage != A380X_OFP_CRZ) continue;
        fix = f + 1;   /* the navlog follows the route: repeated idents match in order */
        for (k = 0; k < nl; ++k)
            if (a380x_ofp_wind_at(&o->fix[f], lv[k], &x)) {
                fp->wind_draft.leg[i][k].entered = 1;
                fp->wind_draft.leg[i][k].dir_true = x.dir_true;
                fp->wind_draft.leg[i][k].spd_kt = x.spd_kt;
                if (!fp->wind_draft.w.crz_level_owner[k][0])
                    snprintf(fp->wind_draft.w.crz_level_owner[k], sizeof fp->wind_draft.w.crz_level_owner[k], "%s", p->pri.el[i].ident);
            }
        if (o->crz_ft > 0 && a380x_ofp_wind_at(&o->fix[f], o->crz_ft, &x)) { fp->wind_draft.sat_e[i] = 1; fp->wind_draft.sat_c[i] = x.oat_c; }
        ++legs;
    }
    a380x_fpln_wind_draft_insert(fp);
    return legs;
}

static void sbu_wind_clear(void)
{
    sbu_wind_plan = -1;
    sbu_wind_ready = sbu_wind_fetching = 0;
    mfd_msg_remove_id(&fmsa_fms.msgs, MFD_MSG_COM_WIND_RECEIVED);
    mfd_msg_remove_id(&fmsa_fms.msgs, MFD_MSG_COM_WIND_RECEIVED_SEC);
}

static void sbu_insert(int plan)
{
    const A380XOfp *o = a380x_simbrief_ofp();
    MfdFmsError err;
    int placed = 0, missed = 0, steps, legs;
    if (!o || !fmsa_fpln) return;
    memset(&err, 0, sizeof err);
    a380x_fms_enter_text(&fmsa_fms, plan, A380X_FMS_T_FROM, o->origin, &err);
    memset(&err, 0, sizeof err);
    if (!a380x_fms_enter_text(&fmsa_fms, plan, A380X_FMS_T_TO, o->dest, &err) || !a380x_fpln_plan(fmsa_fpln, plan)) {
        sbu_msg(MFD_MSG_RECEIVED_CPNY_FPLN_NOT_VALID);
        sbu_log("A380X SimBrief: city pair %s-%s refused by the FMS\n", o->origin, o->dest);
        return;
    }
    if (o->altn[0]) { memset(&err, 0, sizeof err); a380x_fms_enter_text(&fmsa_fms, plan, A380X_FMS_T_ALTN, o->altn, &err); }
    sbu_route(plan, o, &placed, &missed);
    steps = sbu_steps(plan, o);
    {   /* Nothing of a route built on the ground is flown: the active leg is the first leg after the origin. The
         * store keeps the active leg on the element it pointed at (the discontinuity after the origin), and every
         * waypoint went in before it, which left "FROM <last en-route fix>" with the whole route sequenced. */
        A380XFplnPlan *e = &fmsa_fpln->plan[sbu_cur(plan)];
        if (e->exists && e->pri.count > 1) e->active_leg_index = 1;
    }
    /* the route went into a TMPY (ACTIVE edits do): insert it like FBW's direct uplink insertion. The flight plan
     * store's own insert (the FMS bridge hook); the FMS TMPY data appears only at its next update. */
    if (plan == A380X_PLAN_ACTIVE && a380x_fpln_has_tmpy(fmsa_fpln) && fmsa_fms.fpln.tmpy_insert)
        fmsa_fms.fpln.tmpy_insert(fmsa_fms.fpln.plans);
    sbu_perf(plan, o);
    legs = sbu_winds(plan, o, 1);
    if (sbu_wind_ready && sbu_wind_plan == plan) sbu_wind_clear();   /* its winds came with the F-PLN */
    sbu_log("A380X SimBrief: company F-PLN %s-%s inserted into plan %d: %d route items placed, %d left out, "
            "%d/%d step climbs, winds on %d waypoints\n", o->origin, o->dest, plan, placed, missed, steps, o->nsteps, legs);
}

/* ---- CPNY WIND REQUEST ------------------------------------------------------------------------------------- */
/* The winds of an OFP fit a plan with the same city pair (the cruise winds then go by waypoint ident). */
static int sbu_wind_fits(void)
{
    const A380XOfp *o = a380x_simbrief_ofp();
    const A380XFplnPlan *p = fmsa_fpln && sbu_wind_plan >= 0 ? a380x_fpln_plan(fmsa_fpln, sbu_wind_plan) : NULL;
    if (o && p && !strcmp(o->origin, p->pri.origin_icao) && !strcmp(o->dest, p->pri.dest_icao)) return 1;
    sbu_log("A380X SimBrief: company winds %s-%s are not for the F-PLN %s-%s\n", o ? o->origin : "?", o ? o->dest : "?",
            p ? p->pri.origin_icao : "?", p ? p->pri.dest_icao : "?");
    sbu_wind_clear();
    sbu_msg(MFD_MSG_RECEIVED_COM_WIND_NOT_VALID);
    return 0;
}
static void sbu_wind_received(void)
{
    char sec[4];
    mfd_msg_remove_id(&fmsa_fms.msgs, MFD_MSG_RECEIVED_COM_WIND_NOT_VALID);
    if (!sbu_wind_fits()) return;
    sbu_wind_ready = 1;
    if (sbu_wind_plan < A380X_PLAN_SEC1) { sbu_msg(MFD_MSG_COM_WIND_RECEIVED); return; }
    sec[0] = (char)('1' + sbu_wind_plan - A380X_PLAN_SEC1);
    sec[1] = 0;
    mfd_msg_add(&fmsa_fms.msgs, MFD_MSG_COM_WIND_RECEIVED_SEC, sec, NULL, NULL, NULL, NULL);
}
static int sbu_wind_hk_available(void *c) { (void)c; return sbu_wind_ready; }
static int sbu_wind_hk_in_progress(void *c) { (void)c; return sbu_wind_fetching; }
static int sbu_wind_hk_requested_for(void *c) { (void)c; return sbu_wind_plan; }
static void sbu_wind_hk_request(void *c, int plan)
{
    (void)c;
    if (sbu_wind_plan >= 0) return;
    if (!a380x_simbrief_pilot_id()[0]) { sbu_msg(MFD_MSG_SIMBRIEF_NO_USER); return; }
    if (sbu_fetching || !a380x_simbrief_fetch()) { sbu_msg(MFD_MSG_COM_DATALINK_NOT_AVAIL); return; }
    sbu_wind_plan = plan;
    sbu_wind_fetching = 1;
}
static void sbu_wind_hk_insert(void *c, int plan)
{
    int legs;
    (void)c;
    if (!sbu_wind_ready || plan != sbu_wind_plan || !sbu_wind_fits()) return;   /* the plan may have changed since */
    if ((plan == A380X_PLAN_ACTIVE && a380x_fpln_has_tmpy(fmsa_fpln)) ||
        (fmsa_fpln->wind_draft.active && fmsa_fpln->wind_draft.plan != plan)) { sbu_msg(MFD_MSG_NOT_ALLOWED); return; }
    legs = sbu_winds(plan, a380x_simbrief_ofp(), plan != A380X_PLAN_ACTIVE || a380x_fms_phase(&fmsa_fms) <= A380X_FMS_PHASE_TAKEOFF);
    sbu_log("A380X SimBrief: company winds inserted into plan %d, cruise winds on %d waypoints\n", plan, legs);
    sbu_wind_clear();
}
static void sbu_wind_hk_clear(void *c) { (void)c; sbu_wind_clear(); }

/* ---- MFD hooks ------------------------------------------------------------------------------------------- */
static int sbu_hk_available(void *c) { (void)c; return sbu_available; }
static int sbu_hk_in_progress(void *c) { (void)c; return sbu_fetching; }
static int sbu_hk_requested_for(void *c) { (void)c; return sbu_req_plan; }
static void sbu_hk_request(void *c, int plan)
{
    (void)c;
    if (sbu_fetching || sbu_req_plan >= 0) return;
    if (!a380x_simbrief_pilot_id()[0]) { sbu_msg(MFD_MSG_SIMBRIEF_NO_USER); return; }
    if (!a380x_simbrief_fetch()) { sbu_msg(MFD_MSG_COM_DATALINK_NOT_AVAIL); return; }
    sbu_req_plan = plan;
    sbu_fetching = 1;
}
static void sbu_hk_insert(void *c, int plan)
{
    (void)c;
    if (sbu_available) sbu_insert(sbu_req_plan >= 0 ? sbu_req_plan : plan);
    sbu_clear();
}
static void sbu_hk_clear(void *c) { (void)c; sbu_clear(); }

static void sbu_init(void)
{
    A380XMfdCpnyFplnHooks h;
    char prefs[1024], path[1200], *cut;
    prefs[0] = path[0] = 0;
    XPLMGetPrefsPath(prefs);
    cut = strrchr(prefs, '/');
    if (!cut) cut = strrchr(prefs, '\\');
    if (cut) { cut[1] = 0; snprintf(path, sizeof path, "%sA380X-XP12_simbrief.prf", prefs); }
    a380x_simbrief_init(path);
    memset(&h, 0, sizeof h);
    h.available = sbu_hk_available;
    h.in_progress = sbu_hk_in_progress;
    h.requested_for = sbu_hk_requested_for;
    h.request = sbu_hk_request;
    h.insert = sbu_hk_insert;
    h.clear = sbu_hk_clear;
    a380x_mfd_cpny_fpln_set_hooks(&h);
    h.available = sbu_wind_hk_available;
    h.in_progress = sbu_wind_hk_in_progress;
    h.requested_for = sbu_wind_hk_requested_for;
    h.request = sbu_wind_hk_request;
    h.insert = sbu_wind_hk_insert;
    h.clear = sbu_wind_hk_clear;
    a380x_mfd_cpny_wind_set_hooks(&h);
    sbu_req_plan = sbu_wind_plan = -1;
    sbu_available = sbu_fetching = sbu_wind_ready = sbu_wind_fetching = 0;
}

static void sbu_shutdown(void)
{
    a380x_mfd_cpny_fpln_set_hooks(NULL);
    a380x_mfd_cpny_wind_set_hooks(NULL);
    a380x_simbrief_shutdown();
    sbu_req_plan = sbu_wind_plan = -1;
    sbu_available = sbu_fetching = sbu_wind_ready = sbu_wind_fetching = 0;
}

/* Flight loop, after fmsa_update. */
static void sbu_update(void)
{
    A380XSimbriefStatus st = a380x_simbrief_poll();
    if ((sbu_fetching || sbu_wind_fetching) && st != A380X_SB_BUSY) {
        int wind = sbu_wind_fetching;
        sbu_fetching = sbu_wind_fetching = 0;
        if (st == A380X_SB_DONE) {
            if (wind) sbu_wind_received();
            else sbu_received();
        } else {
            sbu_log("A380X SimBrief: %s\n", a380x_simbrief_message());
            sbu_msg(MFD_MSG_COM_DATALINK_NOT_AVAIL);
            if (wind) sbu_wind_plan = -1;
            else sbu_req_plan = -1;
        }
    }
    if (a380x_simbrief_take_uplink() && !sbu_fetching && !sbu_available && a380x_simbrief_ofp()) {
        const char *why = a380x_fms_uplink_refusal();    /* the tablet has asked too and told the pilot */
        if (why) sbu_log("A380X SimBrief: flyPad uplink refused: %s\n", why);
        else { sbu_req_plan = A380X_PLAN_ACTIVE; sbu_received(); }
    }
}
