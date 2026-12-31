/* SPDX-License-Identifier: GPL-3.0-or-later
 * X-Plane side of a380x_tcas.h: reads X-Plane's own TCAS and its list of aircraft (AI, network and traffic add-ons all
 * use it) and publishes the messages, the aircraft and the PFD's vertical speed zones for the web displays
 * (xp-kit-nd/traffic-layer.js, docs/ND_TERRAIN.md "Traffic"). An advisory switches TRAF on; nothing else is changed.
 * Unity-build include of a380x_xpkit_adapter.inc, before a380x_xpkit_nd_data.inc. */
#include "a380x_tcas.h"
#include "a380x_elec_power.h"

enum { TCR_LAT, TCR_LON, TCR_ELE, TCR_DISTANCE, TCR_VS, TCR_SPEED, TCR_FLOATS,
       TCR_ID = TCR_FLOATS, TCR_THREAT, TCR_GROUND, TCR_LISTS,
       TCR_ADVISORY = TCR_LISTS, TCR_BANDS, TCR_OWN_LAT, TCR_OWN_LON, TCR_OWN_ELE, TCR_OWN_HEADING, TCR_PAUSED, TCR_REPLAY, TCR_RATE, TCR_COUNT };
static const char *const tcr_names[TCR_COUNT] = {
    "sim/cockpit2/tcas/targets/position/lat", "sim/cockpit2/tcas/targets/position/lon", "sim/cockpit2/tcas/targets/position/ele",
    "sim/cockpit2/tcas/indicators/relative_distance_mtrs",
    "sim/cockpit2/tcas/targets/position/vertical_speed", "sim/cockpit2/tcas/targets/position/V_msc",
    "sim/cockpit2/tcas/targets/modeS_id", "sim/cockpit2/tcas/targets/threat", "sim/cockpit2/tcas/targets/position/weight_on_wheels",
    "sim/cockpit2/tcas/indicators/tcas_active_advisory", "sim/cockpit2/tcas/indicators/tcas_vs_bands",
    "sim/flightmodel/position/latitude", "sim/flightmodel/position/longitude", "sim/flightmodel/position/elevation",
    "sim/flightmodel/position/true_psi", "sim/time/paused", "sim/time/is_in_replay", "sim/time/sim_speed_actual"};
static struct {
    XPLMDataRef ref[TCR_COUNT];
    int bound, n;
    double read_at;
    Tcas t;
    TcasAircraft list[TCAS_SLOTS];
    TcasTrack track[TCAS_SLOTS];
} tcasa;

/* X-Plane's list; dt = simulated seconds since the last reading. Only the positions are needed: what else an older X-Plane or
 * an add-on does not give counts as zero (a380x_tcas.h). */
static void tcas_read_list(double dt)
{
    static float f[TCR_FLOATS][TCAS_SLOTS];
    static int k[TCR_LISTS - TCR_ID][TCAS_SLOTS];
    int i, r, n = TCAS_SLOTS;
    memset(f, 0, sizeof(f));
    memset(k, 0, sizeof(k));
    for (r = 0; r < TCR_FLOATS; ++r) {
        int got = tcasa.ref[r] ? XPLMGetDatavf(tcasa.ref[r], f[r], 0, TCAS_SLOTS) : 0;
        if (r <= TCR_ELE && got < n) n = got;
    }
    for (r = TCR_ID; r < TCR_LISTS; ++r)
        if (tcasa.ref[r]) (void)XPLMGetDatavi(tcasa.ref[r], k[r - TCR_ID], 0, TCAS_SLOTS);
    for (i = 0; i < n; ++i) {
        TcasAircraft *a = &tcasa.list[i];
        a->lat = f[TCR_LAT][i]; a->lon = f[TCR_LON][i]; a->alt_ft = f[TCR_ELE][i] * 3.280839895;
        a->vs_fpm = f[TCR_VS][i]; a->speed_kt = f[TCR_SPEED][i] * 1.94384449;
        a->id = k[0][i]; a->threat = k[TCR_THREAT - TCR_ID][i]; a->on_ground = k[TCR_GROUND - TCR_ID][i] != 0;
        /* An empty slot has neither a distance nor a Mode S address. */
        a->used = (f[TCR_DISTANCE][i] != 0.0f || a->id != 0) && isfinite(a->lat) && isfinite(a->lon) && isfinite(a->alt_ft) &&
                  (a->lat != 0.0 || a->lon != 0.0);
    }
    tcasa.n = n;
    tcas_track(tcasa.track, tcasa.list, n, dt);
}

static void tcas_bind(void)
{
    int i;
    for (i = 0; i < TCR_COUNT; ++i) tcasa.ref[i] = XPLMFindDataRef(tcr_names[i]);
    if (!tcasa.ref[TCR_LAT] || !tcasa.ref[TCR_LON] || !tcasa.ref[TCR_ELE] || !tcasa.ref[TCR_ADVISORY])
        XPLMDebugString("A380X TCAS: this X-Plane has no list of aircraft or no advisories; the ND and PFD show none.\n");
    tcasa.bound = 1;
}

/* FlyByWire updateStatusFaults: the TCAS of the side chosen on MFD SURV (SYS 1 or 2) needs AC ESS or AC 2, the heading and
 * altitude that ATT HDG and AIR DATA route to that side, and a radio altimeter. Here the transponder as well: X-Plane has one
 * for both. */
static int tcas_failed(void)
{
    int side = survh_state[SURV_XPDR_TCAS_SYS] == 2;
    return !mfda_powered || !a380x_power_any(A380X_ELN_BIT(A380X_ELN_AC_ESS) | A380X_ELN_BIT(A380X_ELN_AC2), 1) || sys_xpdr_failed() ||
           !adirs.unit[adirs.ir_source[side]].heading_valid || !adirs.unit[adirs.adr_source[side]].adr_valid ||
           (!refs.side[0].radio_altitude_valid && !refs.side[1].radio_altitude_valid);
}

/* The start of an advisory selects TRAF on both EFIS panels (FlyByWire A380FcuComputer, traf_auto_activate); the pilot can
 * switch it off again. What is seen in a replay leaves the cockpit alone. */
static void tcas_select_traf(void)
{
    if (tcasa.ref[TCR_REPLAY] && XPLMGetDatai(tcasa.ref[TCR_REPLAY])) return;
    for (int side = 0; side < 2; ++side)
        if (efis[side].powered && !efis[side].traf) { efis[side].traf = 1; efis_sync_side(side); }
}

/* Every frame; the list of aircraft once a second, as the real one. */
static void tcas_refresh(double now)
{
    TcasIn in;
    int before = tcasa.t.state;
    int ra = !refs.side[0].radio_altitude_valid;   /* the first officer's when the captain's has failed */
    if (!tcasa.bound) tcas_bind();
    memset(&in, 0, sizeof(in));
    in.fault = tcas_failed();
    in.standby = !survh_state[SURV_XPDR_AUTO] || !survh_state[SURV_ALT_RPTG];
    in.level = survh_state[SURV_TCAS_LEVEL];
    in.alt_select = survh_state[SURV_TCAS_ALT_SELECT];
    in.on_ground = guidance_inputs.on_ground;
    in.terrain = nd_data.taws_warning || nd_data.gpws_pull_up;
    in.ra_valid = refs.side[ra].radio_altitude_valid && isfinite(refs.side[ra].radio_altitude_value);
    in.ra_ft = in.ra_valid ? refs.side[ra].radio_altitude_value : 0;
    in.vs_fpm = guidance_inputs.vertical_speed_fpm;
    in.advisory = tcasa.ref[TCR_ADVISORY] ? XPLMGetDatai(tcasa.ref[TCR_ADVISORY]) : 0;
    if (in.advisory >= 2 && tcasa.ref[TCR_BANDS]) (void)XPLMGetDatavf(tcasa.ref[TCR_BANDS], in.band, 0, 6);
    tcas_modes(&tcasa.t, &in);
    fwsa_tcas_ra = tcasa.t.state == 2;
    if (tcasa.t.state && !before) tcas_select_traf();
    if (now < tcasa.read_at + 1.0 && now >= tcasa.read_at) return;
    in.lat = tcasa.ref[TCR_OWN_LAT] ? XPLMGetDatad(tcasa.ref[TCR_OWN_LAT]) : NAN;
    in.lon = tcasa.ref[TCR_OWN_LON] ? XPLMGetDatad(tcasa.ref[TCR_OWN_LON]) : NAN;
    in.alt_ft = tcasa.ref[TCR_OWN_ELE] ? XPLMGetDatad(tcasa.ref[TCR_OWN_ELE]) * 3.280839895 : NAN;
    in.heading_deg = tcasa.ref[TCR_OWN_HEADING] ? XPLMGetDataf(tcasa.ref[TCR_OWN_HEADING]) : NAN;
    /* While paused the aircraft stand still, but the selectors on MFD SURV still work. */
    if (!tcasa.n || !tcasa.ref[TCR_PAUSED] || !XPLMGetDatai(tcasa.ref[TCR_PAUSED])) {
        double rate = tcasa.ref[TCR_RATE] ? XPLMGetDataf(tcasa.ref[TCR_RATE]) : 1.0;
        tcas_read_list((now - tcasa.read_at) * (rate > 0.0 ? rate : 1.0));
    }
    tcasa.read_at = now;
    tcas_traffic(&tcasa.t, &in, tcasa.list, tcasa.n);
}

/* state.nav.tcas; the worst threat last, so that it is drawn on top */
static void tcas_nd_json(XpKitJson *j)
{
    const Tcas *t = &tcasa.t;
    xpkit_append(j, ",\"tcas\":{\"mode\":%d,\"ta\":%d,\"fault\":%d,\"on\":[%d,%d],\"list\":[", t->mode, t->ta_only, t->fault,
                 efis[0].traf != 0, efis[1].traf != 0);
    for (int i = t->mode ? t->count : 0; i-- > 0;) {
        const TcasShown *s = &t->shown[i];
        xpkit_append(j, "[%d,%.6f,%.6f,%d,%d,%d]%s", s->slot, s->lat, s->lon, s->relative, s->vs, s->level, i ? "," : "");
    }
    xpkit_append(j, "]}");
}

/* The PFD's vertical speed scale. The page shows its zones only for a "corrective" advisory (its other branch never makes
 * them visible), so that is always said during a resolution advisory; equal ends draw no zone. */
static void tcas_pfd_numbers(XpKitJson *j)
{
    const Tcas *t = &tcasa.t;
    xpkit_number(j, "L:A32NX_TCAS_STATE", t->state);
    xpkit_number(j, "L:A32NX_TCAS_FAULT", t->fault);
    xpkit_number(j, "L:A32NX_TCAS_RA_CORRECTIVE", t->state == 2);
    xpkit_number(j, "L:A32NX_TCAS_VSPEED_RED:1", t->red_low);
    xpkit_number(j, "L:A32NX_TCAS_VSPEED_RED:2", t->red_high);
    xpkit_number(j, "L:A32NX_TCAS_VSPEED_GREEN:1", t->green_low);
    xpkit_number(j, "L:A32NX_TCAS_VSPEED_GREEN:2", t->green_high);
}
