/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380XAFS lateral flight-plan guidance (FM lateral steering, manual p.18/20: "FM sequencing", "lateral
 * steering orders" to the FG).
 *
 * The TO leg's path is built from its ARINC 424 path terminator:
 *   IF/TF      great circle from the previous fix (or the leg start) to the fix
 *   CF         the course line into the fix
 *   DF         a turn from the present track (25 deg nominal bank) and the tangent line to the fix
 *              (also DIR TO: the native FMS makes a T-P + DF)
 *   FA/FC/FD/FM course line out of the fix;   CA/CD/CI/CR course line from where the leg began
 *   VA/VD/VI/VM/VR  heading                    AF  DME arc               RF  constant-radius arc
 *   HA/HF/HM   holding pattern with direct / teardrop / parallel entry
 * Fly-by transitions: the next leg becomes TO at R*tan(dTrack/2) (+ roll-in lead) before the fix and an arc
 * tangent to both legs is flown (R = GS^2 / (g tan(bank_turn))). Fly-over (overfly flag), course reversals
 * over 135 deg and legs without a defined initial track: the next leg becomes TO at the fix.
 * Terminations: altitude (CA/FA/VA/HA), DME distance (CD/FD/VD), distance from fix (FC), radial (CR/VR),
 * intercept of the next leg (CI/VI), manual (FM/VM/HM: the pilot ends them).
 * TODO (manual silent): the 25 deg nominal turn bank, the 135 deg fly-by limit, the 10 nm automatic-
 * sequencing limit outside NAV, hold outbound timing without wind correction, PI legs (not flown). */
#include <math.h>
#include <string.h>
#include "afs_core.h"

double afs_turn_radius_nm(double gs_kt, double bank_deg)
{
    double v = fmax(isfinite(gs_kt) ? gs_kt : 0.0, 100.0) * AFS_KT;
    double b = afs_clamp(bank_deg, 5.0, 45.0) * AFS_D2R;
    return v * v / (AFS_G * tan(b)) / AFS_NM;
}

int afs_thrust_uneven(const AfsSensors *s, const AfsPlan *p)
{
    double most = 0.0, least = 1.0;
    int i, out = 0, n = s->n_eng < 1 ? 1 : s->n_eng > 4 ? 4 : s->n_eng;
    for (i = 0; i < n; ++i) {
        double t = s->eng_running[i] ? s->thr_use[i] : 0.0;
        out += !s->eng_running[i];
        most = fmax(most, t);
        least = fmin(least, t);
    }
    return (p->fm_valid && p->engine_out) || (out > 0 && out < n) || (most > 0.2 && least < 0.5 * most);
}

/* Bank limit of the normal modes: smaller at high altitude, where 25 deg leaves little margin to buffet. With an engine out
 * 15 deg up to 10 kt below the manoeuvring speed (green dot, with slats 20 kt above VLS), all of it from 3 kt below (Airbus):
 * with the rudder at its stop the ailerons hardly end a steeper turn toward the dead engine. */
double afs_bank_limit(const AfsSensors *s, const AfsPlan *p, const AfsGains *g)
{
    double w = afs_clamp((s->alt - 20000.0) / 8000.0, 0.0, 1.0), lim = g->bank_max + w * (fmin(g->bank_max_cruise, g->bank_max) - g->bank_max);
    if (!s->on_ground && afs_thrust_uneven(s, p)) {
        double man = s->flap_handle > 0.05 ? (p->vls > 0.0 ? p->vls + 20.0 : 999.0) : p->gd;
        lim = fmin(lim, 15.0 + 10.0 * afs_clamp((s->ias - man + 10.0) / 7.0, 0.0, 1.0));
    }
    return lim;
}

/* Turns and holds are planned with a bank that can be flown here, with a margin for the tracking. */
static double turn_bank(const AfsSensors *s, const AfsPlan *p, const AfsGains *g) { return fmin(g->bank_turn, 0.9 * afs_bank_limit(s, p, g)); }

void afs_path_eval(const AfsPath *path, double lat, double lon, AfsPathEval *e)
{
    memset(e, 0, sizeof(*e));
    e->dtg_nm = NAN;
    switch (path->kind) {
    case AFS_PATH_LINE: {
        double xtk, atk, crs, total = afs_gc_dist_nm(path->a_lat, path->a_lon, path->b_lat, path->b_lon);
        afs_gc_xtk(path->a_lat, path->a_lon, path->b_lat, path->b_lon, lat, lon, &xtk, &atk, &crs);
        e->xtk_nm = xtk;
        e->trk = crs;
        e->dtg_nm = total - atk;
        break;
    }
    case AFS_PATH_ARC: {
        double x, y, d, radial;
        afs_to_local(path->c_lat, path->c_lon, lat, lon, &x, &y);
        d = hypot(x, y);
        radial = atan2(x, y) * AFS_R2D;
        e->trk = afs_wrap360(radial + path->dir * 90.0);
        e->xtk_nm = path->dir * (path->radius_nm - d);
        e->curv_dir = path->dir;
        e->radius_nm = path->radius_nm;
        if (path->end_fix) {
            double ex, ey, togo;
            afs_to_local(path->c_lat, path->c_lon, path->end_lat, path->end_lon, &ex, &ey);
            togo = afs_wrap360((atan2(ex, ey) * AFS_R2D - radial) * path->dir);
            if (togo > 340.0) togo -= 360.0;   /* just passed the end */
            e->dtg_nm = togo * AFS_D2R * path->radius_nm;
        }
        break;
    }
    case AFS_PATH_HEADING:
    case AFS_PATH_TRACK:
        e->trk = path->crs;
        break;
    default:
        break;
    }
}

/* ---------------------------------------------------------------------------------------------- */
static void set_line(AfsPath *pa, double alat, double alon, double blat, double blon, int end_fix)
{
    memset(pa, 0, sizeof(*pa));
    pa->kind = AFS_PATH_LINE;
    pa->a_lat = alat; pa->a_lon = alon; pa->b_lat = blat; pa->b_lon = blon;
    pa->end_fix = end_fix;
    pa->end_lat = blat; pa->end_lon = blon;
}

/* Course line into (to_point) or out of a point. */
static void line_course(AfsPath *pa, double lat, double lon, double crs, int to_point)
{
    double olat, olon;
    if (to_point) {
        afs_gc_dest(lat, lon, crs + 180.0, 60.0, &olat, &olon);
        set_line(pa, olat, olon, lat, lon, 1);
    } else {
        afs_gc_dest(lat, lon, crs, 300.0, &olat, &olon);
        set_line(pa, lat, lon, olat, olon, 0);
    }
}

static void set_arc(AfsPath *pa, double clat, double clon, double r, int dir, int end_fix, double elat, double elon)
{
    memset(pa, 0, sizeof(*pa));
    pa->kind = AFS_PATH_ARC;
    pa->c_lat = clat; pa->c_lon = clon; pa->radius_nm = r; pa->dir = dir >= 0 ? 1 : -1;
    pa->end_fix = end_fix; pa->end_lat = elat; pa->end_lon = elon;
}

static int prev_end_point(const AfsPlan *p, int i, double *lat, double *lon)
{
    const AfsLeg *l;
    if (i <= 0 || i > p->count) return 0;
    l = &p->leg[i - 1];
    if (afs_leg_is_disco(l)) return 0;
    if (afs_leg_ends_at_fix(l)) { *lat = l->fix_lat; *lon = l->fix_lon; return 1; }
    if (l->type == A380X_AFS_LEG_HA || l->type == A380X_AFS_LEG_HF || l->type == A380X_AFS_LEG_HM) {
        if (l->has_fix) { *lat = l->fix_lat; *lon = l->fix_lon; return 1; }
    }
    return 0;
}

static double ac_track(const AfsSensors *s)
{
    return (s->gs > 40.0 && !s->on_ground) ? s->trk_true : s->hdg_true;
}

static void set_leg(AfsLnav *ln, int idx, const AfsSensors *s)
{
    ln->leg = idx;
    ln->act_lat = s->lat; ln->act_lon = s->lon; ln->act_trk = ac_track(s);
    ln->transition = 0;
    ln->df_built = 0; ln->df_on_line = 0;
    ln->radial_side = 0;
    ln->hold_phase = AFS_HP_TO_FIX; ln->hold_entry = 0; ln->hold_exit = 0; ln->hold_t = 0.0;
    ln->hold_r = 0.0; ln->hold_l = 0.0;
}

void afs_lnav_reset(AfsLnav *ln)
{
    memset(ln, 0, sizeof(*ln));
    ln->leg = -1;
    ln->requested = -1;
}

/* DF / DIR TO: turn from the present track toward the fix, then the tangent line (manual p.18: FM
 * lateral steering; the geometry is the usual FMS one, TODO: A380 turn bank). */
static void build_df(AfsLnav *ln, const AfsPlan *p, const AfsLeg *l, const AfsSensors *s, const AfsGains *g)
{
    double r = afs_turn_radius_nm(s->gs, turn_bank(s, p, g));
    double fx, fy, chi0 = ac_track(s), beta, delta, cx, cy, d, tf, al, tt, tx, ty, clat, clon, tlat, tlon;
    int dir;
    ln->df_built = 1;
    ln->df_on_line = 0;
    afs_to_local(s->lat, s->lon, l->fix_lat, l->fix_lon, &fx, &fy);
    beta = atan2(fx, fy) * AFS_R2D;
    delta = afs_wrap180(beta - chi0);
    dir = l->turn == 1 ? -1 : l->turn == 2 ? 1 : (delta >= 0 ? 1 : -1);
    if ((l->turn == 0 && fabs(delta) < 3.0) || s->on_ground) {
        set_line(&ln->df_line, s->lat, s->lon, l->fix_lat, l->fix_lon, 1);
        ln->df_on_line = 1;
        return;
    }
    cx = dir * r * cos(chi0 * AFS_D2R);
    cy = -dir * r * sin(chi0 * AFS_D2R);
    d = hypot(fx - cx, fy - cy);
    if (d < r * 1.02) {   /* the fix is inside the turn circle: home on it (TODO: Airbus extends the path) */
        set_line(&ln->df_line, s->lat, s->lon, l->fix_lat, l->fix_lon, 1);
        ln->df_on_line = 1;
        return;
    }
    tf = atan2(fx - cx, fy - cy);
    al = acos(r / d);
    tt = tf - dir * al;
    tx = cx + r * sin(tt);
    ty = cy + r * cos(tt);
    afs_from_local(s->lat, s->lon, cx, cy, &clat, &clon);
    afs_from_local(s->lat, s->lon, tx, ty, &tlat, &tlon);
    set_arc(&ln->df_arc, clat, clon, r, dir, 1, tlat, tlon);
    set_line(&ln->df_line, tlat, tlon, l->fix_lat, l->fix_lon, 1);
}

/* Path of leg i. 1 = path, 2 = holding leg (hold_update), 3 = skip (PI), 0 = cannot be flown. */
static int build_path(AfsLnav *ln, const AfsPlan *p, int i, const AfsSensors *s, const AfsGains *g, AfsPath *pa)
{
    const AfsLeg *l = &p->leg[i];
    double plat, plon;
    memset(pa, 0, sizeof(*pa));
    switch (l->type) {
    case A380X_AFS_LEG_IF:
    case A380X_AFS_LEG_TF:
        if (!l->has_fix) return 0;
        if (l->type == A380X_AFS_LEG_TF && l->has_start &&
            afs_gc_dist_nm(l->start_lat, l->start_lon, l->fix_lat, l->fix_lon) > 0.05) {
            plat = l->start_lat; plon = l->start_lon;
        } else if (!prev_end_point(p, i, &plat, &plon) ||
                   afs_gc_dist_nm(plat, plon, l->fix_lat, l->fix_lon) < 0.05) {
            plat = ln->act_lat; plon = ln->act_lon;
        }
        if (afs_gc_dist_nm(plat, plon, l->fix_lat, l->fix_lon) < 0.05)
            line_course(pa, l->fix_lat, l->fix_lon, ln->act_trk, 1);
        else
            set_line(pa, plat, plon, l->fix_lat, l->fix_lon, 1);
        return 1;
    case A380X_AFS_LEG_CF:
        if (!l->has_fix) return 0;
        if (l->has_course) { line_course(pa, l->fix_lat, l->fix_lon, l->course, 1); return 1; }
        if (prev_end_point(p, i, &plat, &plon)) set_line(pa, plat, plon, l->fix_lat, l->fix_lon, 1);
        else set_line(pa, ln->act_lat, ln->act_lon, l->fix_lat, l->fix_lon, 1);
        return 1;
    case A380X_AFS_LEG_DF:
        if (!l->has_fix) return 0;
        if (!ln->df_built) build_df(ln, p, l, s, g);
        *pa = ln->df_on_line ? ln->df_line : ln->df_arc;
        return 1;
    case A380X_AFS_LEG_FA: case A380X_AFS_LEG_FC: case A380X_AFS_LEG_FD: case A380X_AFS_LEG_FM:
        if (!l->has_course) return 0;
        if (l->has_fix) line_course(pa, l->fix_lat, l->fix_lon, l->course, 0);
        else line_course(pa, ln->act_lat, ln->act_lon, l->course, 0);
        return 1;
    case A380X_AFS_LEG_CA: case A380X_AFS_LEG_CD: case A380X_AFS_LEG_CI: case A380X_AFS_LEG_CR:
        if (!l->has_course) return 0;
        line_course(pa, ln->act_lat, ln->act_lon, l->course, 0);
        return 1;
    case A380X_AFS_LEG_VA: case A380X_AFS_LEG_VD: case A380X_AFS_LEG_VI: case A380X_AFS_LEG_VM:
    case A380X_AFS_LEG_VR:
        if (!l->has_course) return 0;
        pa->kind = AFS_PATH_HEADING;
        pa->crs = l->course;
        return 1;
    case A380X_AFS_LEG_AF: {
        double r, b_fix, b_ac;
        int dir;
        if (!l->has_fix || !l->has_nav) return 0;
        r = isfinite(l->rho_nm) && l->rho_nm > 0.5 ? l->rho_nm : afs_gc_dist_nm(l->nav_lat, l->nav_lon, l->fix_lat, l->fix_lon);
        b_fix = afs_gc_brg(l->nav_lat, l->nav_lon, l->fix_lat, l->fix_lon);
        b_ac = afs_gc_brg(l->nav_lat, l->nav_lon, ln->act_lat, ln->act_lon);
        dir = l->turn == 1 ? -1 : l->turn == 2 ? 1 : (afs_wrap180(b_fix - b_ac) >= 0 ? 1 : -1);
        set_arc(pa, l->nav_lat, l->nav_lon, r, dir, 1, l->fix_lat, l->fix_lon);
        return 1;
    }
    case A380X_AFS_LEG_RF: {
        double r, b_fix, b_start;
        int dir;
        if (!l->has_fix || !l->has_arc) return 0;
        r = isfinite(l->arc_radius_nm) && l->arc_radius_nm > 0.1 ? l->arc_radius_nm
                                                                 : afs_gc_dist_nm(l->arc_lat, l->arc_lon, l->fix_lat, l->fix_lon);
        if (l->turn == 1) dir = -1;
        else if (l->turn == 2) dir = 1;
        else {
            if (!prev_end_point(p, i, &plat, &plon)) { plat = ln->act_lat; plon = ln->act_lon; }
            b_fix = afs_gc_brg(l->arc_lat, l->arc_lon, l->fix_lat, l->fix_lon);
            b_start = afs_gc_brg(l->arc_lat, l->arc_lon, plat, plon);
            dir = afs_wrap180(b_fix - b_start) >= 0 ? 1 : -1;
        }
        set_arc(pa, l->arc_lat, l->arc_lon, r, dir, 1, l->fix_lat, l->fix_lon);
        return 1;
    }
    case A380X_AFS_LEG_HA: case A380X_AFS_LEG_HF: case A380X_AFS_LEG_HM:
        return l->has_fix ? 2 : 0;
    case A380X_AFS_LEG_PI:
        return 3;
    default:
        return 0;
    }
}

/* Initial track of leg j when it starts at (flat, flon); 0 = not defined (no fly-by transition). */
static int next_leg_track(const AfsPlan *p, int j, double flat, double flon, double *trk)
{
    const AfsLeg *n;
    if (j < 0 || j >= p->count) return 0;
    n = &p->leg[j];
    if (afs_leg_is_disco(n)) return 0;
    switch (n->type) {
    case A380X_AFS_LEG_TF: case A380X_AFS_LEG_DF: case A380X_AFS_LEG_IF:
        if (!n->has_fix || afs_gc_dist_nm(flat, flon, n->fix_lat, n->fix_lon) < 0.1) return 0;
        *trk = afs_gc_brg(flat, flon, n->fix_lat, n->fix_lon);
        return 1;
    case A380X_AFS_LEG_CF:
        if (n->has_course) { *trk = n->course; return 1; }
        if (!n->has_fix || afs_gc_dist_nm(flat, flon, n->fix_lat, n->fix_lon) < 0.1) return 0;
        *trk = afs_gc_brg(flat, flon, n->fix_lat, n->fix_lon);
        return 1;
    case A380X_AFS_LEG_FA: case A380X_AFS_LEG_FC: case A380X_AFS_LEG_FD: case A380X_AFS_LEG_FM:
    case A380X_AFS_LEG_CA: case A380X_AFS_LEG_CD: case A380X_AFS_LEG_CI: case A380X_AFS_LEG_CR:
    case A380X_AFS_LEG_VA: case A380X_AFS_LEG_VD: case A380X_AFS_LEG_VI: case A380X_AFS_LEG_VM:
    case A380X_AFS_LEG_VR:
        if (!n->has_course) return 0;
        *trk = n->course;
        return 1;
    default:
        return 0;
    }
}

/* Track at the end of a path. */
static double path_end_track(const AfsPath *pa)
{
    if (pa->kind == AFS_PATH_LINE)
        return afs_wrap360(afs_gc_brg(pa->b_lat, pa->b_lon, pa->a_lat, pa->a_lon) + 180.0);
    if (pa->kind == AFS_PATH_ARC) {
        double r = afs_gc_brg(pa->c_lat, pa->c_lon, pa->end_lat, pa->end_lon);
        return afs_wrap360(r + pa->dir * 90.0);
    }
    return pa->crs;
}

static int leg_is_fix_terminated(int type)
{
    return type == A380X_AFS_LEG_IF || type == A380X_AFS_LEG_TF || type == A380X_AFS_LEG_CF ||
           type == A380X_AFS_LEG_DF || type == A380X_AFS_LEG_AF || type == A380X_AFS_LEG_RF;
}

/* Non-fix terminations. */
static int leg_terminated(AfsLnav *ln, const AfsLeg *l, const AfsSensors *s)
{
    switch (l->type) {
    case A380X_AFS_LEG_CA: case A380X_AFS_LEG_FA: case A380X_AFS_LEG_VA:
        if (!l->alt_desc || !isfinite(l->alt1)) return 1;
        return l->alt_desc == '-' ? s->alt <= l->alt1 + 20.0 : s->alt >= l->alt1 - 20.0;
    case A380X_AFS_LEG_CD: case A380X_AFS_LEG_FD: case A380X_AFS_LEG_VD: {
        double dist = isfinite(l->length_nm) ? l->length_nm : l->rho_nm;
        double rlat, rlon;
        if (!isfinite(dist)) return 1;
        if (l->has_nav) { rlat = l->nav_lat; rlon = l->nav_lon; }
        else if (l->has_fix) { rlat = l->fix_lat; rlon = l->fix_lon; }
        else return 1;
        return afs_gc_dist_nm(rlat, rlon, s->lat, s->lon) >= dist;
    }
    case A380X_AFS_LEG_FC: {
        double xtk, atk;
        if (!isfinite(l->length_nm) || !l->has_fix || !l->has_course) return 1;
        {
            double blat, blon;
            afs_gc_dest(l->fix_lat, l->fix_lon, l->course, 300.0, &blat, &blon);
            afs_gc_xtk(l->fix_lat, l->fix_lon, blat, blon, s->lat, s->lon, &xtk, &atk, NULL);
        }
        return atk >= l->length_nm;
    }
    case A380X_AFS_LEG_CR: case A380X_AFS_LEG_VR: {
        double b, d;
        int side;
        if (!l->has_nav || !l->has_theta) return 1;
        b = afs_gc_brg(l->nav_lat, l->nav_lon, s->lat, s->lon);
        d = afs_wrap180(b - l->theta);
        side = d >= 0 ? 1 : -1;
        if (ln->radial_side == 0) { ln->radial_side = side; return 0; }
        return side != ln->radial_side && fabs(d) < 90.0;
    }
    default:
        return 0;
    }
}

/* Holding pattern (HA/HF/HM): a racetrack of two 180 deg arcs (radius R at bank_turn) and two straight
 * legs, built at the fix when the hold is entered; the path law flies it, so the wind is corrected by
 * the cross-track feedback. Entries (direct / teardrop / parallel) by the arrival track relative to the
 * inbound course (the usual 70 / 110 deg sectors). Straight-leg length: the hold distance, or the time
 * (1 min at or below 14000 ft, 1.5 min above) at the true airspeed. TODO (manual silent): no wind
 * correction of the outbound timing; the A380 FMS hold geometry is not in the manual.
 * Returns 1 when the hold is left (sequence the next leg). */
static void hold_points(const AfsLeg *l, double c, int dir, double r, double len, double *c1x, double *c1y,
                        double *p1x, double *p1y, double *p2x, double *p2y, double *c2x, double *c2y,
                        double *p3x, double *p3y)
{
    double ux = sin(c * AFS_D2R), uy = cos(c * AFS_D2R);          /* inbound direction */
    double nx = dir * cos(c * AFS_D2R), ny = -dir * sin(c * AFS_D2R); /* toward the holding side */
    (void)l;
    *c1x = r * nx; *c1y = r * ny;
    *p1x = 2.0 * r * nx; *p1y = 2.0 * r * ny;
    *p2x = *p1x - len * ux; *p2y = *p1y - len * uy;
    *c2x = *p2x - r * nx; *c2y = *p2y - r * ny;
    *p3x = -len * ux; *p3y = -len * uy;
}

static int hold_update(AfsLnav *ln, const AfsPlan *p, int i, const AfsSensors *s, const AfsGains *g,
                       AfsPath *pa, AfsLnavOut *o)
{
    const AfsLeg *l = &p->leg[i];
    double c = l->hold_valid ? l->hold_inbound : (l->has_course ? l->course : ln->act_trk);
    int dir = l->hold_turn == 1 ? -1 : 1;
    double leg_s = isfinite(l->hold_time_min) && l->hold_time_min > 0 ? l->hold_time_min * 60.0
                 : (s->alt <= 14000.0 ? 60.0 : 90.0);
    double plat, plon, trk = ac_track(s), lead = fmax(s->gs, 100.0) / 3600.0 * (turn_bank(s, p, g) / fmax(g->roll_rate_max, 1.0)) * 0.5;
    double c1x, c1y, p1x, p1y, p2x, p2y, c2x, c2y, p3x, p3y, la, lo, la2, lo2;
    AfsPathEval e;
    o->in_hold = 1;
    if (ln->hold_r <= 0.0) ln->hold_r = afs_turn_radius_nm(s->gs, turn_bank(s, p, g));
    if (ln->hold_l <= 0.0)
        ln->hold_l = (isfinite(l->hold_dist_nm) && l->hold_dist_nm > 0 && !(isfinite(l->hold_time_min) && l->hold_time_min > 0))
                   ? l->hold_dist_nm : fmax(s->tas, 120.0) / 3600.0 * leg_s;
    hold_points(l, c, dir, ln->hold_r, ln->hold_l, &c1x, &c1y, &p1x, &p1y, &p2x, &p2y, &c2x, &c2y, &p3x, &p3y);
    switch (ln->hold_phase) {
    case AFS_HP_TO_FIX:
    default:
        if (!prev_end_point(p, i, &plat, &plon) || afs_gc_dist_nm(plat, plon, l->fix_lat, l->fix_lon) < 0.05) {
            plat = ln->act_lat; plon = ln->act_lon;
        }
        if (afs_gc_dist_nm(plat, plon, l->fix_lat, l->fix_lon) < 0.05) line_course(pa, l->fix_lat, l->fix_lon, trk, 1);
        else set_line(pa, plat, plon, l->fix_lat, l->fix_lon, 1);
        afs_path_eval(pa, s->lat, s->lon, &e);
        if (e.dtg_nm <= 0.0) {
            double th = dir > 0 ? afs_wrap360(trk - c) : afs_wrap360(c - trk);
            ln->hold_entry = (th > 110.0 && th <= 180.0) ? AFS_HOLD_ENTRY_PARALLEL
                           : (th > 180.0 && th < 250.0) ? AFS_HOLD_ENTRY_TEARDROP : AFS_HOLD_ENTRY_DIRECT;
            ln->hold_t = 0.0;
            ln->hold_r = afs_turn_radius_nm(s->gs, turn_bank(s, p, g));
            ln->hold_l = 0.0;
            ln->hold_phase = ln->hold_entry == AFS_HOLD_ENTRY_DIRECT ? AFS_HP_OUTBOUND_TURN : AFS_HP_ENTRY_OUT;
        }
        return 0;
    case AFS_HP_ENTRY_OUT: {
        double et = ln->hold_entry == AFS_HOLD_ENTRY_TEARDROP ? c + 180.0 - dir * 30.0 : c + 180.0;
        line_course(pa, l->fix_lat, l->fix_lon, afs_wrap360(et), 0);
        ln->hold_t += s->dt;
        if (ln->hold_t >= leg_s) ln->hold_phase = AFS_HP_ENTRY_TURN;
        return 0;
    }
    case AFS_HP_ENTRY_TURN:
        line_course(pa, l->fix_lat, l->fix_lon, c, 1);
        o->turn_force = ln->hold_entry == AFS_HOLD_ENTRY_TEARDROP ? dir : -dir;
        o->turn_bank = turn_bank(s, p, g);
        if (fabs(afs_wrap180(trk - c)) < 60.0) ln->hold_phase = AFS_HP_INBOUND;
        return 0;
    case AFS_HP_OUTBOUND_TURN:
        afs_from_local(l->fix_lat, l->fix_lon, c1x, c1y, &la, &lo);
        afs_from_local(l->fix_lat, l->fix_lon, p1x, p1y, &la2, &lo2);
        set_arc(pa, la, lo, ln->hold_r, dir, 1, la2, lo2);
        afs_path_eval(pa, s->lat, s->lon, &e);
        if (e.dtg_nm <= lead) ln->hold_phase = AFS_HP_OUTBOUND;
        return 0;
    case AFS_HP_OUTBOUND:
        afs_from_local(l->fix_lat, l->fix_lon, p1x, p1y, &la, &lo);
        afs_from_local(l->fix_lat, l->fix_lon, p2x, p2y, &la2, &lo2);
        set_line(pa, la, lo, la2, lo2, 1);
        afs_path_eval(pa, s->lat, s->lon, &e);
        if (e.dtg_nm <= lead) ln->hold_phase = AFS_HP_INBOUND_TURN;
        return 0;
    case AFS_HP_INBOUND_TURN:
        afs_from_local(l->fix_lat, l->fix_lon, c2x, c2y, &la, &lo);
        afs_from_local(l->fix_lat, l->fix_lon, p3x, p3y, &la2, &lo2);
        set_arc(pa, la, lo, ln->hold_r, dir, 1, la2, lo2);
        afs_path_eval(pa, s->lat, s->lon, &e);
        if (e.dtg_nm <= lead) ln->hold_phase = AFS_HP_INBOUND;
        return 0;
    case AFS_HP_INBOUND:
        line_course(pa, l->fix_lat, l->fix_lon, c, 1);
        afs_path_eval(pa, s->lat, s->lon, &e);
        if (e.dtg_nm <= lead) {
            int leave = l->type == A380X_AFS_LEG_HF || (l->flags & A380X_AFS_LEGF_HOLD_IMM_EXIT) || ln->hold_exit;
            if (l->type == A380X_AFS_LEG_HA)
                leave = !l->alt_desc || !isfinite(l->alt1) ||
                        (l->alt_desc == '-' ? s->alt <= l->alt1 + 100.0 : s->alt >= l->alt1 - 100.0);
            if (leave) return 1;
            ln->hold_phase = AFS_HP_OUTBOUND_TURN;
        }
        return 0;
    }
}

static void request(AfsLnav *ln, AfsLnavOut *o, int idx, const AfsSensors *s)
{
    o->sequence_to = idx;
    ln->requested = idx;
    ln->requested_t = s->time;
    set_leg(ln, idx, s);
}

void afs_lnav_force(AfsLnav *ln, int idx, const AfsSensors *s, AfsLnavOut *o)
{
    request(ln, o, idx, s);
}

void afs_lnav_update(AfsLnav *ln, const AfsPlan *p, const AfsSensors *s, const AfsGains *g,
                     int nav_active, AfsLnavOut *o)
{
    AfsPath pa, fly;
    AfsPathEval e, el;
    const AfsLeg *l;
    int i, kind, guard, terminated = 0;
    double r, gs_nms = fmax(s->gs, 60.0) / 3600.0;

    memset(o, 0, sizeof(*o));
    o->sequence_to = -1;
    o->to_leg = -1;
    o->dtg_nm = NAN;
    if (!p->valid || p->count <= 0 || p->active < 0) {
        o->end_of_route = 1;
        ln->leg = -1;
        ln->requested = -1;
        ln->nav_prev = nav_active;
        return;
    }
    /* Follow the plan source: our own request acknowledged, or a change by the pilot (DIR TO, edits). */
    if (ln->requested >= 0) {
        if (p->active == ln->requested) ln->requested = -1;
        else if (s->time - ln->requested_t > 3.0 || s->time < ln->requested_t) ln->requested = -1;
    }
    if (ln->requested < 0 && p->active != ln->leg) set_leg(ln, p->active, s);
    if (p->version != ln->plan_version) {   /* the route changed: rebuild what was computed once */
        ln->plan_version = p->version;
        ln->df_built = 0;
    }
    ln->plan_serial = p->serial;
    if (s->on_ground) { ln->act_lat = s->lat; ln->act_lon = s->lon; ln->act_trk = ac_track(s); ln->df_built = 0; }
    if (nav_active && !ln->nav_prev) {      /* NAV engages: anchor track legs and DF turns here */
        int t = ln->leg >= 0 && ln->leg < p->count ? p->leg[ln->leg].type : 0;
        if (t == A380X_AFS_LEG_CA || t == A380X_AFS_LEG_CD || t == A380X_AFS_LEG_CI || t == A380X_AFS_LEG_CR ||
            t == A380X_AFS_LEG_DF) {
            ln->act_lat = s->lat; ln->act_lon = s->lon; ln->act_trk = ac_track(s);
            ln->df_built = 0;
        }
    }
    ln->nav_prev = nav_active;

    for (guard = 0; guard < 4; ++guard) {
        i = ln->leg;
        if (i < 0 || i >= p->count) { o->end_of_route = 1; return; }
        l = &p->leg[i];
        o->to_leg = i;
        if (afs_leg_is_disco(l)) { o->end_of_route = 1; return; }
        if (l->type == A380X_AFS_LEG_HA || l->type == A380X_AFS_LEG_HF || l->type == A380X_AFS_LEG_HM) {
            if (!l->has_fix) { o->end_of_route = 1; return; }
            if (hold_update(ln, p, i, s, g, &pa, o)) {
                o->in_hold = 0;
                o->turn_force = 0;
                if (i + 1 < p->count) { request(ln, o, i + 1, s); continue; }
                o->end_of_route = 1;
                return;
            }
            kind = 1;
        } else {
            kind = build_path(ln, p, i, s, g, &pa);
        }
        if (kind == 3) {   /* PI: not flown (TODO), the inbound leg after it is captured instead */
            if (i + 1 < p->count) { request(ln, o, i + 1, s); continue; }
            o->end_of_route = 1;
            return;
        }
        if (kind == 0) { o->end_of_route = 1; return; }
        break;
    }
    if (guard >= 4) { o->end_of_route = 1; return; }

    /* DF: arc then line */
    if (l->type == A380X_AFS_LEG_DF && !ln->df_on_line) {
        afs_path_eval(&ln->df_arc, s->lat, s->lon, &e);
        if (e.dtg_nm <= 0.0 ||
            fabs(afs_wrap180(afs_gc_brg(s->lat, s->lon, l->fix_lat, l->fix_lon) - ac_track(s))) < 2.0) {
            ln->df_on_line = 1;
            pa = ln->df_line;
        }
    }
    fly = pa;
    if (ln->transition) {
        afs_path_eval(&ln->tr_arc, s->lat, s->lon, &e);
        if (e.dtg_nm <= 0.0 || fabs(e.xtk_nm) > 2.0) ln->transition = 0;
        else fly = ln->tr_arc;
    }
    afs_path_eval(&fly, s->lat, s->lon, &e);
    afs_path_eval(&pa, s->lat, s->lon, &el);

    o->valid = 1;
    o->in_transition = ln->transition;
    o->xtk_nm = fly.kind == AFS_PATH_HEADING || fly.kind == AFS_PATH_TRACK ? 0.0 : e.xtk_nm;
    o->path_trk = e.trk;
    o->bank_ff = e.curv_dir != 0.0 && e.radius_nm > 0.05
               ? e.curv_dir * atan(pow(fmax(s->gs, 60.0) * AFS_KT, 2) / (AFS_G * e.radius_nm * AFS_NM)) * AFS_R2D : 0.0;
    if (fly.kind == AFS_PATH_HEADING) {
        o->heading_guidance = 1;
        o->desired_hdg = fly.crs;
        o->desired_trk = fly.crs;
    } else {
        double lnm = fmax(s->gs, 100.0) / 3600.0 * g->xtk_tlook;
        double corr = afs_clamp(atan2(o->xtk_nm, lnm) * AFS_R2D, -g->xtk_icpt_max, g->xtk_icpt_max);
        o->desired_trk = afs_wrap360(e.trk - corr);
    }
    o->dtg_nm = pa.end_fix ? el.dtg_nm : NAN;
    r = afs_turn_radius_nm(s->gs, turn_bank(s, p, g));
    {   /* capture zone (NAV engagement from HDG/TRK, manual p.22: managed lateral guidance) */
        double dchi = afs_wrap180(e.trk - ac_track(s));
        double reach = r * (1.0 - cos(fmin(fabs(dchi), 90.0) * AFS_D2R)) + 0.3;
        int converging = o->xtk_nm * dchi > 0.0 && fabs(dchi) < 120.0;
        o->capture_zone = fly.kind == AFS_PATH_HEADING || fly.kind == AFS_PATH_TRACK || fabs(o->xtk_nm) < 1.0 ||
                          (fabs(o->xtk_nm) < 30.0 && converging && fabs(o->xtk_nm) <= reach) ||
                          (l->type == A380X_AFS_LEG_DF);
    }

    /* ---- termination / sequencing ---- */
    if (o->in_hold) return;   /* hold_update sequences */
    if (leg_is_fix_terminated(l->type) && pa.end_fix) {
        double chi1 = path_end_track(&pa), chi2 = 0.0, dchi = 0.0, d_ant = 0.0, d_seq = 0.0;
        int j = i + 1, flyby = 0;
        if (j < p->count && !(l->flags & A380X_AFS_LEGF_OVERFLY) && nav_active &&
            next_leg_track(p, j, pa.end_lat, pa.end_lon, &chi2)) {
            dchi = afs_wrap180(chi2 - chi1);
            if (fabs(dchi) >= 1.0 && fabs(dchi) <= 135.0) {
                flyby = 1;
                d_ant = r * tan(fabs(dchi) * 0.5 * AFS_D2R);
                d_seq = d_ant + gs_nms * (turn_bank(s, p, g) / fmax(g->roll_rate_max, 1.0)) * 0.5;
            }
        }
        if (isfinite(el.dtg_nm) && el.dtg_nm <= d_seq && (nav_active || fabs(el.xtk_nm) < 10.0)) {
            terminated = 1;
            if (j < p->count) {
                int dir = dchi >= 0 ? 1 : -1;
                double flat = pa.end_lat, flon = pa.end_lon, tx, ty, cx, cy, ex, ey, clat, clon, elat, elon;
                request(ln, o, j, s);
                if (flyby && p->leg[j].type != A380X_AFS_LEG_DF) {
                    /* arc tangent to both legs: start d_ant before the fix, end d_ant after it */
                    tx = -d_ant * sin(chi1 * AFS_D2R);
                    ty = -d_ant * cos(chi1 * AFS_D2R);
                    cx = tx + dir * r * cos(chi1 * AFS_D2R);
                    cy = ty - dir * r * sin(chi1 * AFS_D2R);
                    ex = d_ant * sin(chi2 * AFS_D2R);
                    ey = d_ant * cos(chi2 * AFS_D2R);
                    afs_from_local(flat, flon, cx, cy, &clat, &clon);
                    afs_from_local(flat, flon, ex, ey, &elat, &elon);
                    set_arc(&ln->tr_arc, clat, clon, r, dir, 1, elat, elon);
                    ln->tr_out_trk = chi2;
                    ln->transition = 1;
                    /* track legs after the turn start where the turn ends */
                    ln->act_lat = elat; ln->act_lon = elon; ln->act_trk = chi2;
                }
            } else {
                o->end_of_route = 1;
            }
        }
    } else if (l->type == A380X_AFS_LEG_CI || l->type == A380X_AFS_LEG_VI) {
        int j = i + 1;
        if (j < p->count && !afs_leg_is_disco(&p->leg[j])) {
            AfsLnav probe = *ln;
            AfsPath np;
            AfsPathEval ne;
            probe.leg = j;
            probe.df_built = 0;
            probe.act_lat = s->lat; probe.act_lon = s->lon; probe.act_trk = ac_track(s);
            if (build_path(&probe, p, j, s, g, &np) == 1 && np.kind != AFS_PATH_HEADING && np.kind != AFS_PATH_TRACK) {
                double dchi;
                afs_path_eval(&np, s->lat, s->lon, &ne);
                dchi = afs_wrap180(ne.trk - ac_track(s));
                if (fabs(ne.xtk_nm) < 0.2 ||
                    (ne.xtk_nm * dchi > 0.0 && fabs(ne.xtk_nm) <= r * (1.0 - cos(fmin(fabs(dchi), 90.0) * AFS_D2R)) + 0.1)) {
                    terminated = 1;
                    request(ln, o, j, s);
                }
            } else {
                terminated = 1;
                request(ln, o, j, s);
            }
        }
    } else if (leg_terminated(ln, l, s)) {
        terminated = 1;
        if (i + 1 < p->count) request(ln, o, i + 1, s);
        else o->end_of_route = 1;
    }
    (void)terminated;
}
