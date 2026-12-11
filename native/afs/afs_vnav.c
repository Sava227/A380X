/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380XAFS vertical flight-plan guidance (manual p.18: the vertical flight plan = altitude / speed / time
 * constraints; FM computes the vertical steering orders and the thrust demand for the FG).
 *
 *   Climb: the managed CLB target is limited by the lowest "at or below" / "at" constraint ahead in the
 *          departure part of the route (ALT CST when the aircraft levels there).
 *   Descent: the managed DES target is limited by the highest "at or above" / "at" floor ahead; the
 *          descent path at the present position is the lowest of (ceiling + distance x des_fpa gradient)
 *          over every "at or below" / "at" / "between" ceiling ahead and the destination (elevation +
 *          50 ft): the latest descent that meets every ceiling.
 * TODO (manual silent): the FM's own idle-path / deceleration segments are not modelled - the path
 * gradient is the des_fpa gain; time constraints are not flown. */
#include <math.h>
#include <string.h>
#include "afs_core.h"

static int climb_part(const AfsLeg *l)
{
    return l->segment <= A380X_AFS_SEG_SID_TRANS || l->segment == A380X_AFS_SEG_MISSED;
}

void afs_vnav_update(const AfsPlan *p, int to_leg, double dtg_to_leg, const AfsSensors *s,
                     const AfsGains *g, int descending, AfsVnavOut *o)
{
    int k, stop, in_missed;
    double d, grad = tan(afs_clamp(g->des_fpa, 0.5, 6.0) * AFS_D2R) * 6076.12;   /* ft per nm */
    double best_path = INFINITY;
    (void)descending;
    memset(o, 0, sizeof(*o));
    o->path_alt = NAN;
    o->dist_dest_nm = NAN;
    if (!p->valid || to_leg < 0 || to_leg >= p->count) return;
    in_missed = p->first_missed >= 0 && to_leg >= p->first_missed;
    stop = (!in_missed && p->first_missed > 0) ? p->first_missed : p->count;
    d = isfinite(dtg_to_leg) ? fmax(dtg_to_leg, 0.0) : 0.0;
    o->clb_cst_alt = INFINITY;
    o->des_cst_alt = -INFINITY;
    for (k = to_leg; k < stop; ++k) {
        const AfsLeg *l = &p->leg[k];
        int disco = afs_leg_is_disco(l);
        if (k > to_leg) d += isfinite(l->leg_dist_nm) ? l->leg_dist_nm : 0.0;
        if (disco) continue;
        if (l->alt_desc && isfinite(l->alt1)) {
            double ceiling = NAN, floor_ = NAN;
            switch (l->alt_desc) {
            case '@': ceiling = floor_ = l->alt1; break;
            case '-': ceiling = l->alt1; break;
            case '+': floor_ = l->alt1; break;
            case 'B': ceiling = l->alt1; floor_ = isfinite(l->alt2) ? l->alt2 : NAN; break;
            default: break;   /* other ARINC codes (C, G, H, I, J, V, X, Y): approach-specific, TODO */
            }
            if (climb_part(l)) {
                if (isfinite(ceiling) && ceiling < o->clb_cst_alt) { o->clb_cst_alt = ceiling; o->clb_cst = 1; }
            } else {
                if (isfinite(floor_) && floor_ > o->des_cst_alt) { o->des_cst_alt = floor_; o->des_cst = 1; }
                if (isfinite(ceiling) && ceiling + d * grad < best_path) best_path = ceiling + d * grad;
            }
        }
        if (k == p->destination || (l->flags & A380X_AFS_LEGF_DESTINATION)) {
            double thr = p->dest_elev + 50.0;
            o->dist_dest_nm = d;
            if (thr + d * grad < best_path) best_path = thr + d * grad;
        }
    }
    if (!o->clb_cst) o->clb_cst_alt = 0.0;
    if (!o->des_cst) o->des_cst_alt = 0.0;
    if (isfinite(best_path)) {
        /* Not capped at the cruise level: before the top of descent the path is above the aircraft, so
         * DES engaged early flies the "below path" sub-mode (V/S des_vs_below) until it meets the path. */
        o->path_valid = 1;
        o->path_alt = best_path;
        o->path_vs = -fmax(s->gs, 100.0) * (6076.12 / 60.0) * (grad / 6076.12);
    }
    {
        const AfsLeg *l = &p->leg[to_leg];
        if (l->spd_desc && isfinite(l->speed) && l->speed > 2.0) { o->spd_cst = 1; o->spd_cst_kt = l->speed; }
    }
}
