/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380XAFS flight plan: the native FMS wire (a380x/afs/wire/fpln) into AfsPlan. The X-Plane FMS
 * source is read by the plugin (afs_plugin.c), as TF legs into the same AfsPlan. */
#include <math.h>
#include <string.h>
#include "afs_core.h"

static int fin(double v) { return isfinite(v) ? 1 : 0; }
static double nz0(double v) { return isfinite(v) && v > 0 ? v : 0.0; }

void afs_plan_clear(AfsPlan *p)
{
    memset(p, 0, sizeof(*p));
    p->active = -1;
    p->first_missed = -1;
    p->destination = -1;
}

int afs_leg_is_disco(const AfsLeg *l)
{
    return (l->flags & A380X_AFS_LEGF_DISCONTINUITY) != 0 || l->type == A380X_AFS_LEG_NONE;
}

/* Legs whose termination is a database fix the aircraft flies to (fly-by / fly-over transitions). */
int afs_leg_ends_at_fix(const AfsLeg *l)
{
    switch (l->type) {
    case A380X_AFS_LEG_IF: case A380X_AFS_LEG_TF: case A380X_AFS_LEG_CF: case A380X_AFS_LEG_DF:
    case A380X_AFS_LEG_AF: case A380X_AFS_LEG_RF:
        return l->has_fix;
    default:
        return 0;
    }
}

int afs_plan_from_wire(AfsPlan *p, const void *buf, size_t len)
{
    const A380XAfsFplnWire *w = (const A380XAfsFplnWire *)buf;
    const A380XAfsFplnHeader *h = &w->h;
    int i, n;
    if (!buf || len < sizeof(A380XAfsFplnHeader)) return 0;
    if (h->magic != A380X_AFS_FPLN_MAGIC || h->wire_version != A380X_AFS_WIRE_VERSION ||
        h->header_size != sizeof(A380XAfsFplnHeader) || h->leg_size != sizeof(A380XAfsWireLeg))
        return 0;
    n = h->count;
    if (n < 0) n = 0;
    if (n > AFS_MAX_LEGS) n = AFS_MAX_LEGS;
    if (len < sizeof(A380XAfsFplnHeader) + (size_t)n * sizeof(A380XAfsWireLeg)) return 0;

    afs_plan_clear(p);
    p->source = AFS_FPLN_NATIVE;
    p->serial = h->serial;
    p->version = h->plan_version;
    p->valid = h->plan_exists && n > 0;
    p->count = n;
    p->active = h->active_leg >= 0 && h->active_leg < n ? h->active_leg : -1;
    p->first_missed = h->first_missed >= 0 && h->first_missed < n ? h->first_missed : -1;
    p->destination = h->destination_leg >= 0 && h->destination_leg < n ? h->destination_leg : -1;

    p->fm_valid = h->fm_valid;
    p->flight_phase = h->flight_phase;
    p->managed_valid = h->managed_speed_valid && fin(h->managed_speed_kt) && h->managed_speed_kt > 60;
    p->managed_kt = p->managed_valid ? h->managed_speed_kt : 0.0;
    p->managed_is_mach = p->managed_valid && h->managed_is_mach && fin(h->managed_mach) && h->managed_mach > 0.2;
    p->managed_mach = p->managed_is_mach ? h->managed_mach : 0.0;
    p->engine_out = h->engine_out;
    p->to_power = h->to_power;
    p->v2 = nz0(h->v2_kt);
    p->vapp = nz0(h->vapp_kt);
    p->vls = nz0(h->vls_kt);
    p->vmax = nz0(h->vmax_kt);
    p->vfe_next = nz0(h->vfe_next_kt);
    p->gd = nz0(h->gd_kt);
    p->thr_red_valid = h->thr_red_valid && fin(h->thr_red_alt_ft);
    p->thr_red_alt = p->thr_red_valid ? h->thr_red_alt_ft : 0.0;
    p->acc_valid = h->acc_valid && fin(h->acc_alt_ft);
    p->acc_alt = p->acc_valid ? h->acc_alt_ft : 0.0;
    p->eo_acc_alt = fin(h->eo_acc_alt_ft) ? h->eo_acc_alt_ft : 0.0;
    p->missed_thr_red_valid = h->missed_thr_red_valid && fin(h->missed_thr_red_alt_ft);
    p->missed_thr_red_alt = p->missed_thr_red_valid ? h->missed_thr_red_alt_ft : 0.0;
    p->missed_acc_valid = h->missed_acc_valid && fin(h->missed_acc_alt_ft);
    p->missed_acc_alt = p->missed_acc_valid ? h->missed_acc_alt_ft : 0.0;
    p->cruise_alt = fin(h->cruise_alt_ft) && h->cruise_alt_ft > 0 ? h->cruise_alt_ft : 0.0;
    p->trans_alt = nz0(h->trans_alt_ft);
    p->dest_elev = fin(h->landing_elev_ft) ? h->landing_elev_ft : (fin(h->dest_elev_ft) ? h->dest_elev_ft : 0.0);
    p->flex_temp = fin(h->flex_temp_c) ? h->flex_temp_c : 0.0;
    p->rwy_valid = h->rwy_valid && fin(h->rwy_lat) && fin(h->rwy_lon) && fin(h->rwy_course_true) &&
                   fabs(h->rwy_lat) <= 90.0 && fabs(h->rwy_lon) <= 180.0;
    p->rwy_lat = p->rwy_valid ? h->rwy_lat : 0.0;
    p->rwy_lon = p->rwy_valid ? h->rwy_lon : 0.0;
    p->rwy_course = p->rwy_valid ? afs_wrap360(h->rwy_course_true) : 0.0;
    p->rwy_length_m = p->rwy_valid && fin(h->rwy_length_m) ? h->rwy_length_m : 0.0;
    for (i = 0; i < 3; ++i) p->rwy_ls_freq[i] = p->rwy_valid && fin(h->rwy_ls_mhz[i]) && h->rwy_ls_mhz[i] > 100.0f ? (int)lround(h->rwy_ls_mhz[i] * 100.0) : 0;

    for (i = 0; i < n; ++i) {
        const A380XAfsWireLeg *s = &w->leg[i];
        AfsLeg *l = &p->leg[i];
        double var = fin(s->magvar_deg) ? s->magvar_deg : 0.0;
        memset(l, 0, sizeof(*l));
        l->type = s->type;
        l->flags = s->flags;
        l->segment = s->segment;
        l->turn = s->turn;
        memcpy(l->ident, s->ident, sizeof(l->ident));
        l->ident[sizeof(l->ident) - 1] = 0;
        l->has_fix = fin(s->fix_lat) && fin(s->fix_lon);
        l->fix_lat = s->fix_lat; l->fix_lon = s->fix_lon;
        l->has_nav = fin(s->navaid_lat) && fin(s->navaid_lon);
        l->nav_lat = s->navaid_lat; l->nav_lon = s->navaid_lon;
        l->has_arc = fin(s->arc_lat) && fin(s->arc_lon);
        l->arc_lat = s->arc_lat; l->arc_lon = s->arc_lon;
        l->has_start = fin(s->start_lat) && fin(s->start_lon);
        l->start_lat = s->start_lat; l->start_lon = s->start_lon;
        l->has_term = fin(s->term_lat) && fin(s->term_lon) && !(s->flags & A380X_AFS_LEGF_EST_GEOMETRY);
        l->term_lat = s->term_lat; l->term_lon = s->term_lon;
        l->magvar = var;
        l->has_course = fin(s->course_deg);
        l->course = l->has_course ? afs_wrap360(s->course_deg + (s->course_true ? 0.0 : var)) : 0.0;
        /* Radials are magnetic with the station declination when known (TODO: confirm per database). */
        l->has_theta = fin(s->theta_deg);
        l->theta = l->has_theta ? afs_wrap360(s->theta_deg + (fin(s->navaid_station_var) ? s->navaid_station_var : var)) : 0.0;
        l->rho_nm = fin(s->rho_nm) ? s->rho_nm : NAN;
        l->arc_radius_nm = fin(s->arc_radius_nm) ? s->arc_radius_nm : NAN;
        l->length_nm = fin(s->length_nm) ? s->length_nm : NAN;
        l->length_min = fin(s->length_min) ? s->length_min : NAN;
        l->vpa = fin(s->vertical_angle_deg) ? s->vertical_angle_deg : NAN;
        l->alt_desc = s->alt_desc;
        l->alt1 = fin(s->alt1_ft) ? s->alt1_ft : NAN;
        l->alt2 = fin(s->alt2_ft) ? s->alt2_ft : NAN;
        if (l->alt_desc && !fin(l->alt1)) l->alt_desc = 0;
        l->spd_desc = s->spd_desc;
        l->speed = fin(s->speed) ? s->speed : NAN;
        if (l->spd_desc && !(fin(l->speed) && l->speed > 0)) l->spd_desc = 0;
        l->hold_valid = s->hold_valid && fin(s->hold_inbound_mag);
        l->hold_turn = s->hold_turn;
        l->hold_inbound = l->hold_valid ? afs_wrap360(s->hold_inbound_mag + var) : 0.0;
        l->hold_dist_nm = fin(s->hold_dist_nm) ? s->hold_dist_nm : NAN;
        l->hold_time_min = fin(s->hold_time_min) ? s->hold_time_min : NAN;
        l->leg_dist_nm = fin(s->leg_dist_nm) ? s->leg_dist_nm : NAN;
    }
    return 1;
}
