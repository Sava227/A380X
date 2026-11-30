/* SPDX-License-Identifier: GPL-3.0-or-later
 * SimBrief OFP model: see a380x_simbrief.h. */
#include "a380x_simbrief.h"
#include "a380x_json.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KG_PER_LB 0.45359237

static void scopy(char *dst, size_t n, const char *src)
{
    if (!n) return;
    snprintf(dst, n, "%s", src ? src : "");
}

static double num_at(const A380XJson *j, int node, const char *path)
{
    return a380x_json_num(j, a380x_json_path(j, node, path), NAN);
}

static float mass(const A380XJson *j, int node, const char *path, int lbs)
{
    double v = num_at(j, node, path);
    return (float)(lbs && isfinite(v) ? v * KG_PER_LB : v);
}

static void parse_steps(A380XOfp *o, const char *s)
{
    char buf[512], *tok[64];
    int n = 0, i;
    scopy(buf, sizeof buf, s);
    for (char *p = strtok(buf, "/ "); p && n < 64; p = strtok(NULL, "/ ")) tok[n++] = p;
    for (i = 0; i + 1 < n && o->nsteps < A380X_OFP_STEPS; i += 2) {
        char *end;
        double fl = strtod(tok[i + 1], &end);
        if (end == tok[i + 1] || *end || !(fl > 0)) continue;
        if (i == 0 && !strcmp(tok[i], o->origin)) continue;     /* the origin and the initial level */
        if (o->nsteps && fabs(o->step[o->nsteps - 1].alt_ft - fl * 100.0) < 1.0) continue;
        scopy(o->step[o->nsteps].ident, A380X_OFP_IDENT, tok[i]);
        o->step[o->nsteps].alt_ft = (float)(fl * 100.0);
        ++o->nsteps;
    }
}

static void parse_fix(const A380XJson *j, int node, A380XOfpFix *f)
{
    const char *stage = a380x_json_str(j, a380x_json_get(j, node, "stage"));
    int levels = a380x_json_path(j, node, "wind_data.level"), k, n = a380x_json_items(j, levels);
    memset(f, 0, sizeof *f);
    scopy(f->ident, sizeof f->ident, a380x_json_str(j, a380x_json_get(j, node, "ident")));
    scopy(f->type, sizeof f->type, a380x_json_str(j, a380x_json_get(j, node, "type")));
    scopy(f->via, sizeof f->via, a380x_json_str(j, a380x_json_get(j, node, "via_airway")));
    f->sid_star = !strcmp(a380x_json_str(j, a380x_json_get(j, node, "is_sid_star")), "1");
    f->stage = !strcmp(stage, "CLB") ? A380X_OFP_CLB : !strcmp(stage, "DSC") ? A380X_OFP_DSC : A380X_OFP_CRZ;
    f->lat = num_at(j, node, "pos_lat");
    f->lon = num_at(j, node, "pos_long");
    f->alt_ft = (float)num_at(j, node, "altitude_feet");
    f->oat_c = (float)num_at(j, node, "oat");
    for (k = 0; k < n && f->nlev < A380X_OFP_LEVELS; ++k) {
        int l = a380x_json_item(j, levels, k), m;
        A380XOfpWind w;
        w.alt_ft = (float)num_at(j, l, "altitude");
        w.dir_true = (float)num_at(j, l, "wind_dir");
        w.spd_kt = (float)num_at(j, l, "wind_spd");
        w.oat_c = (float)num_at(j, l, "oat");
        if (!isfinite(w.alt_ft) || !isfinite(w.dir_true) || !isfinite(w.spd_kt)) continue;
        for (m = f->nlev; m > 0 && f->lev[m - 1].alt_ft > w.alt_ft; --m) f->lev[m] = f->lev[m - 1];   /* ascending */
        f->lev[m] = w;
        ++f->nlev;
    }
}

int a380x_ofp_parse(const char *text, size_t len, A380XOfp *o, char *err, size_t errn)
{
    A380XJson j;
    int general, origin, dest, altn, navlog, i, n;
    const char *status;
    memset(o, 0, sizeof *o);
    if (err && errn) err[0] = 0;
    if (!a380x_json_parse(&j, text, len)) {
        a380x_json_free(&j);
        if (err) scopy(err, errn, "SimBrief reply is not valid JSON");
        return 0;
    }
    status = a380x_json_str(&j, a380x_json_path(&j, 0, "fetch.status"));
    general = a380x_json_get(&j, 0, "general");
    origin = a380x_json_get(&j, 0, "origin");
    dest = a380x_json_get(&j, 0, "destination");
    if (!strncmp(status, "Error", 5) || general < 0 || origin < 0 || dest < 0) {
        if (err) scopy(err, errn, status[0] ? status : "SimBrief reply has no flight plan");
        a380x_json_free(&j);
        return 0;
    }
    o->lbs = !strcmp(a380x_json_str(&j, a380x_json_path(&j, 0, "params.units")), "lbs");
    scopy(o->airline, sizeof o->airline, a380x_json_str(&j, a380x_json_get(&j, general, "icao_airline")));
    scopy(o->flight_number, sizeof o->flight_number, a380x_json_str(&j, a380x_json_get(&j, general, "flight_number")));
    scopy(o->callsign, sizeof o->callsign, a380x_json_str(&j, a380x_json_path(&j, 0, "atc.callsign")));
    scopy(o->aircraft, sizeof o->aircraft, a380x_json_str(&j, a380x_json_path(&j, 0, "aircraft.icaocode")));
    scopy(o->reg, sizeof o->reg, a380x_json_str(&j, a380x_json_path(&j, 0, "aircraft.reg")));
    scopy(o->origin, sizeof o->origin, a380x_json_str(&j, a380x_json_get(&j, origin, "icao_code")));
    scopy(o->origin_rwy, sizeof o->origin_rwy, a380x_json_str(&j, a380x_json_get(&j, origin, "plan_rwy")));
    scopy(o->origin_name, sizeof o->origin_name, a380x_json_str(&j, a380x_json_get(&j, origin, "name")));
    scopy(o->dest, sizeof o->dest, a380x_json_str(&j, a380x_json_get(&j, dest, "icao_code")));
    scopy(o->dest_rwy, sizeof o->dest_rwy, a380x_json_str(&j, a380x_json_get(&j, dest, "plan_rwy")));
    scopy(o->dest_name, sizeof o->dest_name, a380x_json_str(&j, a380x_json_get(&j, dest, "name")));
    o->origin_trans_alt_ft = (float)num_at(&j, origin, "trans_alt");
    o->dest_trans_level_ft = (float)num_at(&j, dest, "trans_level");
    altn = a380x_json_item(&j, a380x_json_get(&j, 0, "alternate"), 0);
    scopy(o->altn, sizeof o->altn, a380x_json_str(&j, a380x_json_get(&j, altn, "icao_code")));
    o->altn_crz_ft = (float)num_at(&j, altn, "cruise_altitude");
    o->altn_wind_dir = (float)num_at(&j, altn, "avg_wind_dir");
    o->altn_wind_spd = (float)num_at(&j, altn, "avg_wind_spd");
    o->ci = (int)a380x_json_num(&j, a380x_json_get(&j, general, "costindex"), -1);
    o->crz_ft = (float)num_at(&j, general, "initial_altitude");
    o->tropo_ft = (float)num_at(&j, general, "avg_tropopause");
    o->air_nm = (float)num_at(&j, general, "air_distance");
    scopy(o->route, sizeof o->route, a380x_json_str(&j, a380x_json_get(&j, general, "route")));
    o->ete_s = num_at(&j, 0, "times.est_time_enroute");
    o->sched_out = num_at(&j, 0, "times.sched_out");
    o->est_out = num_at(&j, 0, "times.est_out");
    o->generated = num_at(&j, 0, "params.time_generated");
    o->taxi = mass(&j, 0, "fuel.taxi", o->lbs);
    o->trip = mass(&j, 0, "fuel.enroute_burn", o->lbs);
    o->cont = mass(&j, 0, "fuel.contingency", o->lbs);
    o->altn_fuel = mass(&j, 0, "fuel.alternate_burn", o->lbs);
    o->final_fuel = mass(&j, 0, "fuel.reserve", o->lbs);
    o->extra = mass(&j, 0, "fuel.extra", o->lbs);
    o->block = mass(&j, 0, "fuel.plan_ramp", o->lbs);
    o->tow_fuel = mass(&j, 0, "fuel.plan_takeoff", o->lbs);
    o->ldg_fuel = mass(&j, 0, "fuel.plan_landing", o->lbs);
    o->pax = (int)a380x_json_num(&j, a380x_json_path(&j, 0, "weights.pax_count_actual"),
                                 a380x_json_num(&j, a380x_json_path(&j, 0, "weights.pax_count"), 0));
    o->bags = (int)a380x_json_num(&j, a380x_json_path(&j, 0, "weights.bag_count_actual"), 0);
    o->cargo = mass(&j, 0, "weights.cargo", o->lbs);
    o->freight = mass(&j, 0, "weights.freight_added", o->lbs);
    o->payload = mass(&j, 0, "weights.payload", o->lbs);
    o->zfw = mass(&j, 0, "weights.est_zfw", o->lbs);
    o->tow = mass(&j, 0, "weights.est_tow", o->lbs);
    o->ldw = mass(&j, 0, "weights.est_ldw", o->lbs);
    o->oew = mass(&j, 0, "weights.oew", o->lbs);
    o->pax_wt = mass(&j, 0, "weights.pax_weight", o->lbs);
    o->bag_wt = mass(&j, 0, "weights.bag_weight", o->lbs);
    o->max_zfw = mass(&j, 0, "weights.max_zfw", o->lbs);
    o->max_tow = mass(&j, 0, "weights.max_tow", o->lbs);
    o->max_ldw = mass(&j, 0, "weights.max_ldw", o->lbs);
    parse_steps(o, a380x_json_str(&j, a380x_json_get(&j, general, "stepclimb_string")));
    navlog = a380x_json_path(&j, 0, "navlog.fix");
    n = a380x_json_items(&j, navlog);
    if (n > A380X_OFP_MAX_FIXES) n = A380X_OFP_MAX_FIXES;
    if (n > 0 && (o->fix = (A380XOfpFix *)calloc((size_t)n, sizeof *o->fix)) != NULL)
        for (i = 0; i < n; ++i) parse_fix(&j, a380x_json_item(&j, navlog, i), &o->fix[o->nfix++]);
    a380x_json_free(&j);
    if (!o->origin[0] || !o->dest[0]) {
        if (err) scopy(err, errn, "SimBrief flight plan has no origin / destination");
        a380x_ofp_free(o);
        return 0;
    }
    return 1;
}

void a380x_ofp_free(A380XOfp *o)
{
    if (!o) return;
    free(o->fix);
    o->fix = NULL;
    o->nfix = 0;
}

/* ---- Route (FBW SimBriefUplinkAdapter.generateRouteInstructionsFromNavlog) ------------------------ */
static int nat_track(const char *via)
{
    return strlen(via) == 4 && !strncmp(via, "NAT", 3) && via[3] >= 'A' && via[3] <= 'Z';
}

static void push(A380XOfpChunk *out, int max, int *n, A380XOfpChunkKind kind, const char *ident, double lat, double lon)
{
    if (*n >= max) return;
    out[*n].kind = kind;
    scopy(out[*n].ident, sizeof out[*n].ident, ident);
    out[*n].lat = lat;
    out[*n].lon = lon;
    ++*n;
}

int a380x_ofp_route_chunks(const A380XOfp *o, A380XOfpChunk *out, int max)
{
    int i, n = 0;
    if (!o || !out || max <= 0) return 0;
    for (i = 0; i < o->nfix; ++i) {
        const A380XOfpFix *f = &o->fix[i], *prev = i > 0 ? &o->fix[i - 1] : NULL;
        const A380XOfpChunk *last;
        if (!strcmp(f->ident, "TOC") || !strcmp(f->ident, "TOD") || !strcmp(f->type, "apt")) continue;
        last = n ? &out[n - 1] : NULL;
        if (f->sid_star) {
            if (!last || last->kind != A380X_OFP_PROCEDURE) push(out, max, &n, A380X_OFP_PROCEDURE, f->via, NAN, NAN);
        } else if (last && last->kind == A380X_OFP_PROCEDURE && !strcmp(last->ident, f->via)) {
            push(out, max, &n, A380X_OFP_SID_TRANS, f->ident, f->lat, f->lon);
        } else if (!strcmp(f->via, "DCT") || !strcmp(f->via, "DCT*") || nat_track(f->via) || n == 0) {
            if (!strcmp(f->type, "ltlg")) push(out, max, &n, A380X_OFP_LATLON, f->ident, f->lat, f->lon);
            else push(out, max, &n, A380X_OFP_WAYPOINT, f->ident, f->lat, f->lon);
        } else if (!(last && last->kind == A380X_OFP_AIRWAY && !strcmp(last->ident, f->via))) {
            if (prev && last && last->kind == A380X_OFP_AIRWAY && strcmp(f->via, prev->via))
                push(out, max, &n, A380X_OFP_AWY_TERM, prev->ident, prev->lat, prev->lon);
            push(out, max, &n, A380X_OFP_AIRWAY, f->via, f->lat, f->lon);
        }
        if (n && out[n - 1].kind == A380X_OFP_AIRWAY && (i + 1 >= o->nfix || strcmp(o->fix[i + 1].via, f->via)))
            push(out, max, &n, A380X_OFP_AWY_TERM, f->ident, f->lat, f->lon);
    }
    return n;
}

/* ---- Winds (FBW SimBriefConnector) ------------------------------------------------------------------ */
int a380x_ofp_wind_at(const A380XOfpFix *f, float alt_ft, A380XOfpWind *out)
{
    int i;
    if (!f || !out || f->nlev <= 0 || !isfinite(alt_ft)) return 0;
    if (alt_ft <= f->lev[0].alt_ft) { *out = f->lev[0]; out->alt_ft = alt_ft; return 1; }
    if (alt_ft >= f->lev[f->nlev - 1].alt_ft) { *out = f->lev[f->nlev - 1]; out->alt_ft = alt_ft; return 1; }
    for (i = 0; i + 1 < f->nlev; ++i) {
        const A380XOfpWind *a = &f->lev[i], *b = &f->lev[i + 1];
        if (alt_ft >= a->alt_ft && alt_ft <= b->alt_ft && b->alt_ft > a->alt_ft) {
            double t = (alt_ft - a->alt_ft) / (b->alt_ft - a->alt_ft), r = 3.14159265358979323846 / 180.0;
            double x = (1 - t) * a->spd_kt * sin(a->dir_true * r) + t * b->spd_kt * sin(b->dir_true * r);
            double y = (1 - t) * a->spd_kt * cos(a->dir_true * r) + t * b->spd_kt * cos(b->dir_true * r);
            double dir = atan2(x, y) / r;
            out->alt_ft = alt_ft;
            out->spd_kt = (float)sqrt(x * x + y * y);
            out->dir_true = (float)(dir < 0 ? dir + 360.0 : dir);
            out->oat_c = (float)((1 - t) * a->oat_c + t * b->oat_c);
            return 1;
        }
    }
    return 0;
}

/* Keep `max` of `n` entries, evenly spaced, first and last included. */
static int thin(A380XOfpWind *w, int n, int max)
{
    int k;
    if (n <= max || max <= 0) return n < max ? n : max;
    if (max == 1) return 1;
    for (k = 0; k < max; ++k) w[k] = w[(int)lround((double)k * (n - 1) / (max - 1))];
    return max;
}

int a380x_ofp_climb_winds(const A380XOfp *o, A380XOfpWind *out, int max)
{
    A380XOfpWind all[64];
    int n = 0, i, k;
    float last = 0;
    if (!o || !out) return 0;
    for (i = 0; i < o->nfix && n < 64; ++i) {
        const A380XOfpFix *f = &o->fix[i];
        float alt = f->alt_ft;
        if (f->stage != A380X_OFP_CLB || f->nlev <= 0) continue;
        if (i == 0)   /* backfill from the ground up to the first climb fix */
            for (k = 0; last < alt && k < f->nlev && n < 64; ++k) {
                all[n++] = f->lev[k];
                last = (float)(lround(f->lev[k].alt_ft / 100.0) * 100);
            }
        for (k = 0; k < f->nlev && n < 64; ++k) {
            float dp = 0, dt = 0;
            int idx;
            if (k > 0 && k < f->nlev - 1) { dp = fabsf(alt - f->lev[k - 1].alt_ft); dt = fabsf(alt - f->lev[k].alt_ft); }
            if (!(f->lev[k].alt_ft > last && last <= alt)) continue;
            idx = dp > dt ? k : k - 1;
            if (idx < 0 || !(f->lev[idx].alt_ft > last)) continue;
            all[n++] = f->lev[idx];
            last = f->lev[idx].alt_ft;
        }
    }
    for (i = 1; i < n; ++i)   /* descending altitude */
        for (k = i; k > 0 && all[k].alt_ft > all[k - 1].alt_ft; --k) { A380XOfpWind t = all[k]; all[k] = all[k - 1]; all[k - 1] = t; }
    n = thin(all, n, max);
    memcpy(out, all, (size_t)n * sizeof *out);
    return n;
}

int a380x_ofp_descent_winds(const A380XOfp *o, A380XOfpWind *out, int max)
{
    A380XOfpWind all[64];
    int n = 0, i, k;
    float last = 45000;
    if (!o || !out) return 0;
    for (i = 0; i < o->nfix && n < 64; ++i) {
        const A380XOfpFix *f = &o->fix[i];
        float alt = f->alt_ft;
        if ((strcmp(f->ident, "TOD") && f->stage != A380X_OFP_DSC) || f->nlev <= 0) continue;
        for (k = f->nlev - 1; k >= 0 && n < 64; --k) {
            float dn = 0, dt = 0;
            int idx;
            if (k > 0) { dn = fabsf(alt - f->lev[k - 1].alt_ft); dt = fabsf(alt - f->lev[k].alt_ft); }
            if (!(f->lev[k].alt_ft >= last && last > alt)) continue;
            idx = dn > dt ? k : k - 1;
            if (idx < 0 || !(f->lev[idx].alt_ft < last)) continue;
            all[n++] = f->lev[idx];
            last = f->lev[idx].alt_ft;
        }
    }
    n = thin(all, n, max);
    memcpy(out, all, (size_t)n * sizeof *out);
    return n;
}

int a380x_ofp_cruise_levels(const A380XOfp *o, float *alt_ft, int max)
{
    float all[A380X_OFP_STEPS + 1];
    int n = 0, i, k;
    if (!o || !alt_ft || max <= 0) return 0;
    if (o->crz_ft > 0) all[n++] = o->crz_ft;
    for (i = 0; i < o->nsteps; ++i) {
        for (k = 0; k < n && fabsf(all[k] - o->step[i].alt_ft) > 1.0f; ++k) {}
        if (k == n) all[n++] = o->step[i].alt_ft;
    }
    /* more levels than the FMS holds: spread over the cruise, first and last kept */
    for (k = 0; k < (n < max ? n : max); ++k)
        alt_ft[k] = n <= max ? all[k] : max == 1 ? all[0] : all[(int)lround((double)k * (n - 1) / (max - 1))];
    return n < max ? n : max;
}
