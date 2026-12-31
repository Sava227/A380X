/* SPDX-License-Identifier: GPL-3.0-or-later
 * Lines of the FlyByWire displays that come from the flight plan and from the runways around: the green title of the ND,
 * the FM messages at its lower edge, the RNP, RWY AHEAD on ND and PFD, SET HOLD SPD on the PFD (xp-kit-nd/messages-layer.js,
 * docs/ND_TERRAIN.md "Messages"). Unity-build include of a380x_xpkit_adapter.inc, before a380x_xpkit_nd_data.inc. */
#include "a380x_rwy_ahead.h"
static void xpkit_string(XpKitJson *j, const char *text);   /* a380x_xpkit_nd_data.inc */

static struct { RwyAhead rwy; double at, rnp; int ahead; char title[24]; } ndl;

/* FlyByWire GuidanceController.ts updateEfisApproachMessage: the SID while it is flown, the approach from the descent on
 * and in cruise within 250 NM of the destination. At most 14 characters: "RNAV25R-Y(RNP)". */
static void ndl_title(char *out, size_t size)
{
    const A380XFplnPlan *p = fmsa_fpln ? a380x_fpln_plan(fmsa_fpln, A380X_PLAN_ACTIVE) : NULL;
    int phase = a380x_fms_phase(&fmsa_fms), a = p ? p->active_leg_index : -1;
    out[0] = 0;
    if (!p) return;
    if (phase < A380X_FMS_PHASE_CRUISE) {
        if (a >= 0 && a < p->pri.count && p->pri.el[a].segment <= A380X_SEG_SID_TRANS) snprintf(out, size, "%.14s", p->pri.sid);
        return;
    }
    if (!p->pri.dest_rwy[0] || !p->pri.approach[0]) return;
    if (phase == A380X_FMS_PHASE_CRUISE) {
        double nm = fmsa_hk_distance_to_destination(fmsa_fpln, A380X_PLAN_ACTIVE);
        if (!isfinite(nm) || nm >= 250.0) return;
    }
    {
        char name[24];
        const A380XNavAirport *apt = a380x_nav_airport(fmsa_fpln->nav, p->pri.dest_icao);
        const A380XNavProcedure *pr = apt ? a380x_nav_procedure(apt, A380X_PROC_APPROACH, p->pri.approach) : NULL;
        int rnav;
        a380x_fpln_approach_name(fmsa_fpln, &p->pri, name, sizeof(name));
        /* The MFD writes RNV, the ND the whole word (FlyByWire ApproachUtils.ts longApproachName). */
        rnav = !strncmp(name, "RNV", 3);
        snprintf(out, size, "%s%.10s", rnav ? "RNAV" : "", rnav ? name + 3 : name);
        if (pr && pr->rnp_ar && strlen(out) <= 9) snprintf(out + strlen(out), size - strlen(out), "(RNP)");
    }
}

/* The airport is the one the runway functions have loaded (a380x_xwb_btv_adapter.inc). */
static void ndl_rwy_ahead(double now)
{
    RwyaStrip strip[XWB_MAX_ENDS / 2];
    const XwbAirport *apt = &btva.apt;
    RwyaPoint at = {0, 0};
    double lat, lon, gs, heading;
    int n = 0, r;
    if (!guidance_inputs.on_ground || !btva.lat || !btva.lon || !btva.gs || !btva.tpsi || apt->n_rwys <= 0) {
        ndl.ahead = rwya_update(&ndl.rwy, now, 0, 0, at, 0, 0, NULL, 0); return;
    }
    lat = XPLMGetDatad(btva.lat); lon = XPLMGetDatad(btva.lon); gs = XPLMGetDataf(btva.gs) * 1.94384449; heading = XPLMGetDataf(btva.tpsi);
    for (r = 0; r < apt->n_rwys && r < XWB_MAX_ENDS / 2; ++r) {
        RwyaStrip *s = &strip[n];
        xwb_to_xy(apt->rwy[r][0].lat, apt->rwy[r][0].lon, lat, lon, &s->a.x, &s->a.y);
        xwb_to_xy(apt->rwy[r][1].lat, apt->rwy[r][1].lon, lat, lon, &s->b.x, &s->b.y);
        s->ida = apt->rwy[r][0].id; s->idb = apt->rwy[r][1].id; s->width = apt->rwy_width[r];
        if (fabs(s->a.x) < 20000.0 && fabs(s->a.y) < 20000.0) ++n;
    }
    ndl.ahead = rwya_update(&ndl.rwy, now, isfinite(lat) && isfinite(lon) && isfinite(heading) && isfinite(gs), 1, at, heading, gs, strip, n);
}

/* Five times a second. */
static void ndl_refresh(double now)
{
    double step = now - ndl.at;
    if (step >= 0.0 && step < 0.2) return;
    ndl.at = now;
    if (tcasa.ref[TCR_PAUSED] && XPLMGetDatai(tcasa.ref[TCR_PAUSED])) ndl.rwy.since += step;   /* its 30 s do not run then */
    ndl_rwy_ahead(now);
    ndl_title(ndl.title, sizeof(ndl.title));
    ndl.rnp = !fmsa_initialized ? 0.0 : isfinite(fmsa_rnp_pilot) ? fmsa_rnp_pilot : fmsa_rnp_default();
    ndl.rnp = round(ndl.rnp * 1e4) / 1e4;   /* a leg's 0.3 is a float, a little more than the 0.3 the page compares it with */
}

static int ndl_is_rwy_ahead(void) { return ndl.ahead; }   /* bit 11 of L:A32NX_OANS_WORD_1 */

/* state.nav.title and state.nav.rwyAhead */
static void ndl_nd_json(XpKitJson *j)
{
    xpkit_append(j, ",\"title\":"); xpkit_string(j, ndl.title);
    xpkit_append(j, ",\"rwyAhead\":"); xpkit_string(j, ndl.rwy.text);
}

static void ndl_numbers(XpKitJson *j)
{
    const A380XFmsOutputs *o = fmsa_initialized ? a380x_fms_outputs(&fmsa_fms) : NULL;
    xpkit_number(j, "L:A32NX_EFIS_L_ND_FM_MESSAGE_FLAGS", o ? (double)o->nd_fm_message_flags[0] : 0);
    xpkit_number(j, "L:A32NX_EFIS_R_ND_FM_MESSAGE_FLAGS", o ? (double)o->nd_fm_message_flags[1] : 0);
    xpkit_number(j, "L:A32NX_PFD_MSG_SET_HOLD_SPEED", fmsa_msg_hold);
    /* From 0.3 NM down the ND gives the cross-track error in hundredths (CrossTrackError.tsx). */
    xpkit_number(j, "L:A32NX_FMGC_L_RNP", ndl.rnp);
    xpkit_number(j, "L:A32NX_FMGC_R_RNP", ndl.rnp);
}
