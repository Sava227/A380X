/* SPDX-License-Identifier: GPL-3.0-or-later
 * THS angle and the automatic take-off pitch trim.
 *  - fctl_ths_deg: the THS in degrees, + nose up, as the PFD and the SD F/CTL page show it (X-Plane's trim ratio x
 *    the ACF stabiliser travel, acf_hstb_trim_up / _dn). The FWS uses it too, so its PITCH TRIM checks and the
 *    "THS FOR" display always agree.
 *  - Take-off trim: on ground, an engine running, before take-off thrust, the THS is driven to the setting for the
 *    take-off CG at 0.5 deg/s. The CG is the FMS T.O "THS FOR" (MFD PERF T.O; CPNY T.O REQUEST fills it), else the
 *    W&B take-off CG. FBW PitchTrimUtils.cgToPitchTrim (a380x_wb_ths_deg) gives the angle, so the PITCH TRIM /
 *    FMS / CG DISAGREE check is met. A pitch trim switch input (the THS moved by something else) hands the THS
 *    back to the crew until the target changes by 0.1 deg.
 *    shortcut: the crew sets the THS with the pitch trim switches on the A380; testers expected it to trim itself
 *    (2026-12-17), as the A350 does.
 * Unity-build include of a380x_avionics.c after the FMS, perf (W&B) and FCTL code.
 */
#ifndef A380X_TO_TRIM_INC
#define A380X_TO_TRIM_INC

static int fctl_ths_deg(double *deg)
{
    double trim, up, dn;
    if (!fctl.raw[FCTLR_TRIM]) return 0;
    trim = fctl_rawf(FCTLR_TRIM);
    up = fctl_rawf(FCTLR_TRIM_UP); dn = fctl_rawf(FCTLR_TRIM_DN);
    if (!(up > 0.5)) up = 12.0;
    if (!(dn > 0.5)) dn = 12.0;
    if (!isfinite(trim)) return 0;
    *deg = trim * (trim >= 0 ? up : dn);
    return 1;
}

/* T.O CG the automatic trim accepts, %MAC: FBW's A380 envelope in flight (28..44, take-off 29..43); a THS FOR more
 * than TOT_CG_AGREE from the loaded aircraft's CG is a typing error (the FWS CG DISAGREE check already warns at 1 %). */
#define TOT_CG_MIN 28.0
#define TOT_CG_MAX 44.0
#define TOT_CG_AGREE 3.0
#define TOT_MAX_GS_KT 30.0   /* never on the take-off roll or the landing roll-out */

static struct {
    double target, last_set, rejected;
    int have_target, ours, pilot, done;
} tot;

static int tot_cg_ok(double cg) { return isfinite(cg) && cg >= TOT_CG_MIN && cg <= TOT_CG_MAX; }

/* The CG to trim for: the crew's THS FOR while it is plausible and agrees with the loaded aircraft, else the loaded
 * aircraft's own CG; nothing plausible: NAN, the THS stays with the crew. */
static double tot_takeoff_cg(double ths_for, double loaded)
{
    if (tot_cg_ok(ths_for) && (!tot_cg_ok(loaded) || fabs(ths_for - loaded) <= TOT_CG_AGREE)) return ths_for;
    return tot_cg_ok(loaded) ? loaded : NAN;
}

static void fctl_takeoff_trim(double dt, int running_engines, int takeoff_power, double ground_speed_kt)
{
    const A380XFmsOutputs *o = &fmsa_fms.out;
    double cg, ths_for, loaded = NAN, target, deg, up, dn, step, trim;
    if (!fctl.ready || !fctl.raw[FCTLR_TRIM] || !(dt > 0.0) || wasm_owned(A380X_WASM_OWNS_PITCH_TRIM)) return;
    if (fctl_rawi(FCTLR_PAUSED) || fctl_rawi(FCTLR_REPLAY)) return;
    if (!fctl_rawi(FCTLR_ON_GROUND) || takeoff_power || running_engines < 1 || !(ground_speed_kt <= TOT_MAX_GS_KT) ||
        !fctl_ths_deg(&deg)) {
        tot.ours = 0;
        if (!fctl_rawi(FCTLR_ON_GROUND)) { memset(&tot, 0, sizeof(tot)); }   /* next flight starts afresh */
        return;
    }
    ths_for = o->valid && isfinite(o->to_ths_for_pct) && o->to_ths_for_pct > 0.0 ? o->to_ths_for_pct : NAN;
    if (!perf_gw_cg(&loaded)) loaded = NAN;
    cg = tot_takeoff_cg(ths_for, loaded);
    if (isfinite(ths_for) && cg != ths_for && tot.rejected != ths_for) {
        tot.rejected = ths_for;
        if (isfinite(loaded)) afs_log("T.O pitch trim: THS FOR %.1f %% not used, the loaded aircraft's CG is %.1f %%", ths_for, loaded);
        else afs_log("T.O pitch trim: THS FOR %.1f %% not used, the loaded aircraft's CG is not known", ths_for);
    }
    if (!isfinite(cg)) { tot.ours = 0; return; }
    target = a380x_wb_ths_deg(cg);
    if (!tot.have_target || fabs(target - tot.target) > 0.1) {
        tot.target = target; tot.have_target = 1; tot.pilot = tot.done = 0;
    }
    if (tot.ours && fabs(deg - tot.last_set) > 0.15) {
        tot.pilot = 1;
        afs_log("T.O pitch trim: THS moved by the crew (%.1f %s): automatic setting off until the T.O CG changes",
                fabs(deg), deg >= 0 ? "UP" : "DN");
    }
    if (tot.pilot) { tot.ours = 0; return; }
    if (fabs(target - deg) < 0.05) {
        if (!tot.done) afs_log("T.O pitch trim: THS %.1f %s for the T.O CG %.1f %%", fabs(target), target >= 0 ? "UP" : "DN", cg);
        tot.done = 1;
        /* keep watching once set: a later trim switch input is the crew's, never driven back */
        tot.last_set = deg; tot.ours = 1;
        return;
    }
    step = a380x_fctl_clamp(target - deg, -0.5 * dt, 0.5 * dt);
    deg += step;
    up = fctl_rawf(FCTLR_TRIM_UP); dn = fctl_rawf(FCTLR_TRIM_DN);
    if (!(up > 0.5)) up = 12.0;
    if (!(dn > 0.5)) dn = 12.0;
    trim = a380x_fctl_clamp(deg >= 0 ? deg / up : deg / dn, -1.0, 1.0);
    XPLMSetDataf(fctl.raw[FCTLR_TRIM], (float)trim);
    tot.last_set = trim * (trim >= 0 ? up : dn);
    tot.ours = 1;
}
#endif
