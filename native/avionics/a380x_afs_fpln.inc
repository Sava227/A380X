/* SPDX-License-Identifier: GPL-3.0-or-later
 * The native FMS's ACTIVE flight plan and FM performance values for A380XAFS (native/afs/a380x_afs_wire.h):
 *   a380x/afs/wire/fpln         byte[]  header + legs, rebuilt after the FMS cycle (afsf_publish, 4 Hz and on every
 *                                       plan version / TO-leg change); `serial` changes whenever the bytes change.
 *   a380x/afs/wire/sequence_to  int     read: the TO leg; written by A380XAFS: "make leg N the TO leg". Applied in
 *                                       this plugin's flight loop before the FMS cycle (afsf_apply_sequence), through
 *                                       a380x_fpln_sequence_to (forward only, legs only), while the AFS state is fresh.
 * While A380XAFS runs it is the only leg sequencer: the native FMGC stops sequencing (external_sequencer).
 * Unity-build include of a380x_avionics.c after a380x_fms_adapter.inc. */

static struct {
    XPLMDataRef fpln_ref, seq_ref;
    A380XAfsFplnWire wire, built;
    size_t length;              /* valid bytes in `wire` */
    uint32_t serial, version;
    int active, pending, registered;
    float timer;
    unsigned long sequenced, refused;
    int refused_leg, refused_from;      /* said once in the log */
} afsf;

static int afsf_read_fpln(void *refcon, void *out, int offset, int max)
{
    (void)refcon;
    if (!out) return (int)afsf.length;
    if (offset < 0 || max <= 0 || (size_t)offset >= afsf.length) return 0;
    if ((size_t)max > afsf.length - (size_t)offset) max = (int)(afsf.length - (size_t)offset);
    memcpy(out, (const char *)&afsf.wire + offset, (size_t)max);
    return max;
}

static int afsf_get_seq(void *refcon)
{
    const A380XFplnPlan *p = fmsa_fpln ? a380x_fpln_plan(fmsa_fpln, A380X_PLAN_ACTIVE) : NULL;
    (void)refcon;
    return p ? p->active_leg_index : -1;
}

static void afsf_set_seq(void *refcon, int value) { (void)refcon; afsf.pending = value; }

static void afsf_init(void)
{
    memset(&afsf, 0, sizeof(afsf));
    afsf.pending = -1;
    if (XPLMFindDataRef(A380X_AFS_FPLN_DATAREF) || XPLMFindDataRef(A380X_AFS_SEQ_DATAREF)) {
        XPLMDebugString("A380X: a380x/afs/wire/* already registered by another plugin; the AFS flight-plan wire is off\n");
        return;
    }
    afsf.fpln_ref = XPLMRegisterDataAccessor(A380X_AFS_FPLN_DATAREF, xplmType_Data, 0, NULL, NULL, NULL, NULL, NULL, NULL,
                                             NULL, NULL, NULL, NULL, afsf_read_fpln, NULL, NULL, NULL);
    afsf.seq_ref = XPLMRegisterDataAccessor(A380X_AFS_SEQ_DATAREF, xplmType_Int, 1, afsf_get_seq, afsf_set_seq, NULL, NULL,
                                            NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    afsf.registered = afsf.fpln_ref && afsf.seq_ref;
}

static void afsf_shutdown(void)
{
    if (afsf.fpln_ref) XPLMUnregisterDataAccessor(afsf.fpln_ref);
    if (afsf.seq_ref) XPLMUnregisterDataAccessor(afsf.seq_ref);
    memset(&afsf, 0, sizeof(afsf));
    afsf.pending = -1;
}

/* Before fmsa_update: A380XAFS's sequencing request. */
static void afsf_apply_sequence(void)
{
    int idx = afsf.pending, before;
    const A380XFplnPlan *p;
    afsf.pending = -1;
    if (idx < 0 || !afsl_active() || !fmsa_fpln) return;
    p = a380x_fpln_plan(fmsa_fpln, A380X_PLAN_ACTIVE);
    if (!p) return;
    before = p->active_leg_index;
    if (idx == before) return;                       /* already the TO leg (repeated request) */
    if (a380x_fpln_sequence_to(fmsa_fpln, idx)) {
        char line[120];
        ++afsf.sequenced;
        snprintf(line, sizeof(line), "A380X: A380XAFS sequenced the ACTIVE plan: TO leg %d -> %d\n", before, idx);
        XPLMDebugString(line);
    } else if (++afsf.refused, idx != afsf.refused_leg || before != afsf.refused_from) {
        char line[140];
        afsf.refused_leg = idx; afsf.refused_from = before;
        snprintf(line, sizeof(line), "A380X: A380XAFS sequencing to leg %d refused (TO leg %d, %d elements)\n",
                 idx, before, p->pri.count);
        XPLMDebugString(line);
    }
}

static float afsf_f(double v) { return isfinite(v) ? (float)v : NAN; }
static float afsf_pos(double v) { return isfinite(v) && v > 0.0 ? (float)v : 0.0f; }
static void afsf_ident(char *dst, size_t n, const char *src)
{
    size_t k = 0;
    memset(dst, 0, n);
    if (!src) return;
    while (k + 1 < n && src[k]) { dst[k] = src[k]; ++k; }
}

/* A380XFplnAltCstr.desc '@' '+' '-' 'B' (and the approach codes) are the wire's alt_desc. */
static void afsf_leg(A380XAfsWireLeg *w, const A380XFplnLeg *l)
{
    A380XFplnAltCstr a = a380x_fpln_eff_alt(l);
    A380XFplnSpdCstr s = a380x_fpln_eff_spd(l);
    const A380XFplnHold *h = l->hold_modified.valid ? &l->hold_modified : &l->hold_default;
    memset(w, 0, sizeof(*w));
    w->fix_lat = l->fix.lat; w->fix_lon = l->fix.lon;
    w->navaid_lat = l->navaid.lat; w->navaid_lon = l->navaid.lon;
    w->arc_lat = l->arc_center.lat; w->arc_lon = l->arc_center.lon;
    w->term_lat = l->term_lat; w->term_lon = l->term_lon;
    w->start_lat = l->start_lat; w->start_lon = l->start_lon;
    w->flags = l->flags;
    w->type = (int32_t)l->type;
    w->segment = (int32_t)l->segment;
    w->turn = (int32_t)l->turn;
    w->course_true = l->course_true;
    w->alt_desc = (unsigned char)a.desc;
    w->spd_desc = (unsigned char)s.desc;
    w->hold_valid = h->valid;
    w->hold_turn = (int32_t)h->turn;
    w->course_deg = afsf_f(l->course_deg);
    w->magvar_deg = isfinite(l->magvar_deg) ? l->magvar_deg : 0.0f;
    w->theta_deg = afsf_f(l->theta_deg);
    w->rho_nm = afsf_f(l->rho_nm);
    w->arc_radius_nm = afsf_f(l->arc_radius_nm);
    w->length_nm = afsf_f(l->length_nm);
    w->length_min = afsf_f(l->length_min);
    w->vertical_angle_deg = afsf_f(l->vertical_angle_deg);
    w->rnp_nm = afsf_f(l->rnp_nm);
    w->path_true_crs = afsf_f(l->path_true_crs);
    w->leg_dist_nm = (l->flags & A380X_LEGF_CALC_VALID) ? afsf_f(l->leg_dist_nm) : NAN;
    w->cum_dist_nm = (l->flags & A380X_LEGF_CALC_VALID) ? afsf_f(l->cum_dist_nm) : NAN;
    w->alt1_ft = a.desc ? afsf_f(a.alt1_ft) : NAN;
    w->alt2_ft = a.desc ? afsf_f(a.alt2_ft) : NAN;
    w->speed = s.desc ? afsf_f(s.speed) : NAN;
    w->hold_inbound_mag = h->valid ? afsf_f(h->inbound_crs_mag) : NAN;
    w->hold_dist_nm = h->valid ? afsf_f(h->dist_nm) : NAN;
    w->hold_time_min = h->valid ? afsf_f(h->time_min) : NAN;
    w->navaid_station_var = afsf_f(l->navaid.station_var);
    afsf_ident(w->ident, sizeof(w->ident), l->ident);
    afsf_ident(w->navaid_ident, sizeof(w->navaid_ident), l->navaid.ident);
}

/* The landing runway from the navigation data: its threshold and true course. The course of a localizer there is
 * rounded and can be 0.2 deg off the runway, which is 12 m at the touchdown point. */
static void afsf_runway(A380XAfsFplnHeader *h, const A380XFplnRoute *r)
{
    const A380XNavAirport *apt = NULL;
    const A380XNavRunway *rw = NULL;
    h->rwy_lat = h->rwy_lon = NAN;
    h->rwy_course_true = h->rwy_length_m = h->rwy_elev_ft = NAN;
    if (!r || !fmsa_fpln || !fmsa_fpln->nav || !r->dest_icao[0] || !r->dest_rwy[0]) return;
    apt = a380x_nav_airport(fmsa_fpln->nav, r->dest_icao);
    if (apt) rw = a380x_nav_runway(apt, r->dest_rwy);
    if (!rw || !isfinite(rw->thr_lat) || !isfinite(rw->thr_lon) || !isfinite(rw->true_brg)) return;
    h->rwy_valid = 1;
    h->rwy_lat = rw->thr_lat; h->rwy_lon = rw->thr_lon;
    h->rwy_course_true = rw->true_brg;
    h->rwy_length_m = isfinite(rw->length_ft) ? (float)(rw->length_ft * 0.3048) : NAN;
    h->rwy_elev_ft = rw->thr_elev_ft;
    h->rwy_ls_mhz[0] = rw->ls_freq_mhz;
    h->rwy_ls_mhz[1] = rw->ls_other_mhz[0]; h->rwy_ls_mhz[2] = rw->ls_other_mhz[1];
}

static void afsf_build(A380XAfsFplnWire *b, const A380XFplnPlan *p, const A380XFmsOutputs *o)
{
    A380XAfsFplnHeader *h = &b->h;
    const A380XFplnRoute *r = p ? &p->pri : NULL;
    int i, n = r ? r->count : 0;
    if (n > A380X_AFS_WIRE_MAX_LEGS) n = A380X_AFS_WIRE_MAX_LEGS;
    memset(h, 0, sizeof(*h));
    h->magic = A380X_AFS_FPLN_MAGIC;
    h->wire_version = A380X_AFS_WIRE_VERSION;
    h->header_size = sizeof(A380XAfsFplnHeader);
    h->leg_size = sizeof(A380XAfsWireLeg);
    h->plan_exists = p != NULL && n > 0;
    h->plan_version = p ? p->version : 0u;
    h->active_leg = p ? p->active_leg_index : -1;
    h->count = n;
    h->first_missed = r ? r->first_missed_appr_index : -1;
    h->destination_leg = r ? r->destination_leg_index : -1;
    h->last_enroute = r ? r->last_enroute_index : -1;
    if (o && o->valid) {
        h->fm_valid = 1;
        h->flight_phase = o->flight_phase;
        /* The FMGC's managed speed (descent / approach laws, a380x_fms_adapter.inc fmsa_fmgc_feed). */
        h->managed_speed_valid = fms_feed.managed_speed_valid;
        h->managed_speed_kt = afsf_pos(fms_feed.managed_speed_knots);
        h->managed_is_mach = fms_feed.managed_speed_is_mach;
        h->managed_mach = afsf_pos(fms_feed.managed_mach);
        h->engine_out = o->engine_out;
        h->to_flaps = o->to_flaps;
        h->to_power = o->to_power_setting;
        h->v1_kt = afsf_pos(o->v1_knots); h->vr_kt = afsf_pos(o->vr_knots); h->v2_kt = afsf_pos(o->v2_knots);
        h->vapp_kt = afsf_pos(o->approach_vapp_knots); h->vls_kt = afsf_pos(o->vls_knots); h->vs_kt = afsf_pos(o->vs_knots);
        h->f_kt = afsf_pos(o->f_speed_knots); h->s_kt = afsf_pos(o->s_speed_knots); h->gd_kt = afsf_pos(o->green_dot_knots);
        h->vmax_kt = afsf_pos(o->vmax_knots); h->vfe_next_kt = afsf_pos(o->vfe_next_knots);
        h->thr_red_valid = o->thr_red_alt_valid; h->thr_red_alt_ft = afsf_f(o->thr_red_alt_ft);
        h->acc_valid = o->acc_alt_valid; h->acc_alt_ft = afsf_f(o->acc_alt_ft);
        h->eo_acc_valid = o->eo_acc_alt_valid; h->eo_acc_alt_ft = afsf_f(o->eo_acc_alt_ft);
        h->missed_thr_red_valid = o->missed_thr_red_alt_valid; h->missed_thr_red_alt_ft = afsf_f(o->missed_thr_red_alt_ft);
        h->missed_acc_valid = o->missed_acc_alt_valid; h->missed_acc_alt_ft = afsf_f(o->missed_acc_alt_ft);
        h->landing_conf3 = o->landing_conf3;
        h->cruise_alt_ft = o->cruise_altitude_ft > 0.0 ? (float)o->cruise_altitude_ft : 0.0f;
        h->trans_alt_ft = o->trans_alt_valid ? afsf_f(o->trans_alt_ft) : 0.0f;
        h->trans_level_ft = o->trans_level_valid ? afsf_f(o->trans_level_fl * 100.0) : 0.0f;
        h->landing_elev_ft = o->landing_elevation_valid ? afsf_f(o->landing_elevation_ft) : NAN;
        h->flex_temp_c = o->to_flex_temp_c > 0.0 ? (float)o->to_flex_temp_c : NAN;
        h->dh_ft = afsf_f(o->dh_ft); h->mda_ft = afsf_f(o->mda_ft);
        h->gross_weight_kg = afsf_f(o->gross_weight_kg);
        h->dest_lat = o->dest_pos_valid ? o->dest_lat_deg : NAN;
        h->dest_lon = o->dest_pos_valid ? o->dest_lon_deg : NAN;
    } else {
        h->landing_elev_ft = h->flex_temp_c = h->dh_ft = h->mda_ft = h->gross_weight_kg = NAN;
        h->dest_lat = h->dest_lon = NAN;
    }
    h->origin_elev_ft = r ? afsf_f(r->origin_elev_ft) : NAN;
    h->dest_elev_ft = r ? afsf_f(r->dest_elev_ft) : NAN;
    h->spare_f[0] = 0.0f;
    afsf_runway(h, r);
    if (r) {
        afsf_ident(h->origin, sizeof(h->origin), r->origin_icao);
        afsf_ident(h->dest, sizeof(h->dest), r->dest_icao);
        afsf_ident(h->origin_rwy, sizeof(h->origin_rwy), r->origin_rwy);
        afsf_ident(h->dest_rwy, sizeof(h->dest_rwy), r->dest_rwy);
        afsf_ident(h->approach, sizeof(h->approach), r->approach);
        afsf_ident(h->sid, sizeof(h->sid), r->sid);
        afsf_ident(h->star, sizeof(h->star), r->star);
    }
    for (i = 0; i < n; ++i) afsf_leg(&b->leg[i], &r->el[i]);
}

/* After fmsa_update: rebuild the wire (4 Hz, and at once on a plan version or TO-leg change). */
static void afsf_publish(float dt)
{
    const A380XFplnPlan *p;
    const A380XFmsOutputs *o;
    size_t len;
    if (!afsf.registered) return;
    if (!isfinite(dt) || dt < 0.0f) dt = 0.0f;
    p = (fmsa_initialized && fmsa_fpln) ? a380x_fpln_plan(fmsa_fpln, A380X_PLAN_ACTIVE) : NULL;
    o = fmsa_initialized ? a380x_fms_outputs(&fmsa_fms) : NULL;
    if (p && !p->exists) p = NULL;
    afsf.timer += dt;
    if (afsf.timer < 0.25f && afsf.length && (p ? p->version : 0u) == afsf.version
        && (p ? p->active_leg_index : -1) == afsf.active) return;
    afsf.timer = 0.0f;
    afsf.version = p ? p->version : 0u;
    afsf.active = p ? p->active_leg_index : -1;
    memset(&afsf.built, 0, sizeof(afsf.built));
    afsf_build(&afsf.built, p, o);
    len = sizeof(A380XAfsFplnHeader) + (size_t)afsf.built.h.count * sizeof(A380XAfsWireLeg);
    afsf.built.h.serial = afsf.serial;
    if (len != afsf.length || memcmp(&afsf.built, &afsf.wire, len) != 0) {
        afsf.built.h.serial = ++afsf.serial;
        memcpy(&afsf.wire, &afsf.built, len);
        afsf.length = len;
    }
}
