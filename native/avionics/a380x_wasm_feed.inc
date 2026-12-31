/* SPDX-License-Identifier: GPL-3.0-or-later
 * What FlyByWire's fbw.wasm reads from its FMS (FlyByWireInterface.cpp: the FMGC / FG / FM L:vars, normally
 * written by FlyByWire's JavaScript flight management, which X-Plane doesn't run), from A380XAvionics' native
 * FMS and FMGC (fms_feed, a380x_fmgc_guidance.c): flight phase, lateral path (cross-track, track angle error,
 * bank feed-forward), vertical path, managed speed, V2, VAPP, cruise altitude, thrust reduction / acceleration
 * altitudes. Sent every frame while the link is up (a380x_wasm_owns.inc), whatever FlyByWire owns, so its
 * autopilot is ready when it takes over. Unity-build include after a380x_fms_adapter.inc. */

/* FlyByWire's ARINC 429 simvar encoding (Arinc429Word::toSimVar): float bits | SSM << 32. */
static double wasm_arinc(double value, int valid)
{
    float f = (float)(isfinite(value) ? value : 0.0);
    uint32_t bits;
    memcpy(&bits, &f, sizeof(bits));
    return (double)((uint64_t)bits | ((uint64_t)(valid ? 3u : 0u) << 32));   /* 3 normal operation, 0 failure */
}

static void wasm_fms_feed(void)
{
    const A380XFmsFeed *f = &fms_feed;
    int lateral, vertical;
    if (!wasm_link_up()) return;
    lateral = f->valid && f->route_valid;
    vertical = f->valid && f->path_valid;
    wasm_send_lvar("A32NX_FMGC_FLIGHT_PHASE", f->phase_valid ? (double)f->phase : 0.0);
    wasm_send_lvar("A32NX_FM_LATERAL_FLIGHTPLAN_AVAIL", lateral);
    wasm_send_lvar("A32NX_FM1_NAV_CAPTURE_CONDITION", lateral && f->nav_capture);
    /* FBW HPATH convention (a380x_fmgc_guidance.h: fbw_xtk_nm / fbw_tae_deg / bank_ff_deg) */
    wasm_send_lvar("A32NX_FG_CROSS_TRACK_ERROR", lateral ? f->route_xtk_nm : 0.0);
    wasm_send_lvar("A32NX_FG_TRACK_ANGLE_ERROR", lateral ? f->route_track_error_deg : 0.0);
    wasm_send_lvar("A32NX_FG_PHI_COMMAND", lateral ? f->route_bank_deg : 0.0);
    wasm_send_lvar("A32NX_FG_PHI_LIMIT", 30.0);
    wasm_send_lvar("A32NX_FM_VERTICAL_PROFILE_AVAIL", vertical);
    /* fmgc_des_submode: 0 none, 2 VPATH_THRUST (idle / decel segment), 3 VPATH_SPEED (geometric) */
    wasm_send_lvar("A32NX_FG_REQUESTED_VERTICAL_MODE", vertical ? (f->path_idle ? 2.0 : 3.0) : 0.0);
    wasm_send_lvar("A32NX_FG_TARGET_ALTITUDE", vertical ? f->path_altitude_ft : 0.0);
    wasm_send_lvar("A32NX_FG_TARGET_VERTICAL_SPEED", vertical ? f->path_vs_fpm : 0.0);
    wasm_send_lvar("A32NX_FG_ALTITUDE_CONSTRAINT", f->valid && f->vertical_valid && f->altitude_is_constraint ? f->managed_altitude_ft : 0.0);
    wasm_send_lvar("A32NX_FG_FINAL_CAN_ENGAGE", 0.0);
    wasm_send_lvar("A32NX_FG_RNAV_APP_SELECTED", 0.0);
    wasm_send_lvar("A32NX_SPEEDS_MANAGED_PFD", f->valid && f->managed_speed_valid ? f->managed_speed_knots : 0.0);
    wasm_send_lvar("AIRLINER_V2_SPEED", f->valid ? f->v2_knots : 0.0);
    wasm_send_lvar("A32NX_SPEEDS_VAPP", fmsa_initialized ? fmsa_perf(A380X_FMS_F_VAPP) : 0.0);
    wasm_send_lvar("A32NX_AIRLINER_CRUISE_ALTITUDE", f->valid ? f->cruise_altitude_ft : 0.0);
    wasm_send_lvar("A32NX_AIRLINER_TO_FLEX_TEMP", fmsa_initialized ? fmsa_perf(A380X_FMS_F_FLEX_TEMP) : 0.0);
    if (fmsa_initialized) {
        double thr_red = fmsa_perf(A380X_FMS_F_THR_RED), acc = fmsa_perf(A380X_FMS_F_ACC);
        double ga_thr_red = fmsa_perf(A380X_FMS_F_GA_THR_RED), ga_acc = fmsa_perf(A380X_FMS_F_GA_ACC);
        const A380XFmsOutputs *o = a380x_fms_outputs(&fmsa_fms);
        const int elevation = f->valid && o->landing_elevation_valid && isfinite(o->landing_elevation_ft);
        /* where its cabin pressure goes to in the descent; without it that is sea level, too much pressure for a high airport */
        wasm_send_lvar("A32NX_FM1_LANDING_ELEVATION", wasm_arinc(elevation ? o->landing_elevation_ft : 0.0, elevation));
        wasm_send_lvar("A32NX_FM1_THR_RED_ALT", wasm_arinc(thr_red, thr_red > 0.0));
        wasm_send_lvar("A32NX_FM1_ACC_ALT", wasm_arinc(acc, acc > 0.0));
        wasm_send_lvar("A32NX_FM1_MISSED_THR_RED_ALT", wasm_arinc(ga_thr_red, ga_thr_red > 0.0));
        wasm_send_lvar("A32NX_FM1_MISSED_ACC_ALT", wasm_arinc(ga_acc, ga_acc > 0.0));
    }
}
