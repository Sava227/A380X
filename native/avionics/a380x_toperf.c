/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380 take-off speeds (a380x_toperf.h). */
#include "a380x_toperf.h"
#include "a380x_fms_speeds.h"
#include "a380x_wb.h"
#include <math.h>

#define G 9.80665
#define KT 0.514444
#define THRUST_N (4 * 310e3)   /* 4 x Trent 970 static take-off thrust (70 000 lbf) */
#define ROLL_EFF 0.80          /* mean thrust over the roll (speed lapse) less drag; calibrated below */
#define MU_ROLL 0.02           /* rolling friction */
#define MU_STOP_DRY 0.36       /* max braking deceleration in g, no reverse credit */
#define MU_STOP_WET 0.22
#define VMCA_KT 123.0          /* assumed: FBW's A380 VMCL (no A380 VMCA / VMCG is published) */
#define VMCG_KT 118.0
#define DVR_KT 10.0            /* VR to V2 (A380 line figure: 500 t, VR 140 / V2 150) */
#define FLEX_MAX_C 75
#define FLEX_MIN_THRUST 0.75   /* at most 25 % less than the full take-off thrust (FAA AC 25-13) */
#define SEG2_LAPSE 0.75        /* thrust at V2 (M 0.2) / static: FBW engines.cfg n1_and_mach_on_thrust_table, N1 80..85 */
#define SEG2_GRADIENT 0.030    /* 25.121(b), four engines */

typedef struct {
    double tas, hw, a_aeo, a_oei, a_stop;   /* TAS / CAS, wind credit kt, accelerations m/s2 */
} Env;

/* Ground speed (m/s) at a CAS with the factored wind. */
static double gs(const Env *e, double cas) { return fmax(cas * e->tas - e->hw, 0.0) * KT; }
static double run(const Env *e, double a, double v0, double v1)
{
    double g0 = gs(e, v0), g1 = gs(e, v1);
    return (g1 * g1 - g0 * g0) / (2.0 * a);
}
/* Accelerate-stop: engine failure recognised at V1, 2 s at V1 (25.109), full braking. */
static double asd(const Env *e, double v1) { return run(e, e->a_aeo, 0, v1) + 2.0 * gs(e, v1) + gs(e, v1) * gs(e, v1) / (2.0 * e->a_stop); }
/* Continued with one engine out from V1: to VR, 3 s rotation, 6 s to 35 ft at V2. */
static double tod_oei(const Env *e, double v1, double vr, double v2)
{
    return run(e, e->a_aeo, 0, v1) + run(e, e->a_oei, v1, vr) + 3.0 * gs(e, vr) + 6.0 * gs(e, v2);
}
/* All engines, factored 1.15 (25.113): to VR, 3 s rotation, 4 s to 35 ft at V2 + 10. */
static double tod_aeo(const Env *e, double vr, double v2)
{
    return 1.15 * (run(e, e->a_aeo, 0, vr) + 3.0 * gs(e, vr) + 4.0 * gs(e, v2 + 10.0));
}

static int one_conf(const A380XToIn *in, const Env *e, double vmc_scale, int conf, A380XToOut *o)
{
    static const int APPR[4] = {0, A380X_APPR_CONF_1F, A380X_APPR_CONF_2, A380X_APPR_CONF_3};
    double cg = isfinite(in->cg_pct) ? in->cg_pct : 35.0;
    double vs = a380x_speeds_vls_appr(APPR[conf], cg, in->tow_kg) / 1.23;
    double vmca = VMCA_KT * vmc_scale, vmcg = VMCG_KT * vmc_scale;
    double v2 = ceil(fmax(1.13 * vs, 1.10 * vmca)), vr = ceil(fmax(v2 - DVR_KT, 1.05 * vmca)), lo = vmcg, hi = vr, v1;
    int k;
    /* Balanced V1: ASD rises and the continued distance falls with V1. */
    if (asd(e, lo) >= tod_oei(e, lo, vr, v2)) v1 = lo;
    else if (asd(e, hi) <= tod_oei(e, hi, vr, v2)) v1 = hi;
    else {
        for (k = 0; k < 40; ++k) {
            double mid = 0.5 * (lo + hi);
            if (asd(e, mid) < tod_oei(e, mid, vr, v2)) lo = mid; else hi = mid;
        }
        v1 = floor(0.5 * (lo + hi));
    }
    o->conf = conf; o->v1 = (int)v1; o->vr = (int)vr; o->v2 = (int)v2;
    o->required_m = fmax(fmax(asd(e, v1), tod_oei(e, v1, vr, v2)), tod_aeo(e, vr, v2));
    o->ok = o->required_m <= in->rwy_length_m;
    return o->ok;
}

/* Accelerations for a fraction of the full take-off thrust; *vmc: VMC scale, sqrt of the FULL thrust ratio;
 * *thrust_weight: all engines, static. */
static int environment(const A380XToIn *in, double ratio, Env *e, double *vmc, double *thrust_weight)
{
    double qnh = isfinite(in->qnh_hpa) ? in->qnh_hpa : 1013.25, slope = isfinite(in->slope_pct) ? in->slope_pct / 100.0 : 0.0;
    double pa = in->elevation_ft + (1013.25 - qnh) * 27.0, delta, t_isa, t, sigma, thrust, w;
    if (!(in->tow_kg > 100e3) || !isfinite(in->elevation_ft) || !(in->rwy_length_m > 0)) return 0;
    delta = pow(1.0 - 6.8756e-6 * pa, 5.2559);
    t_isa = 288.15 - 0.0019812 * pa;
    t = isfinite(in->oat_c) ? in->oat_c + 273.15 : t_isa;
    sigma = delta * 288.15 / t;
    /* Flat rated to ISA + 15; about 1 %/K above it. */
    thrust = THRUST_N * delta * (t > t_isa + 15.0 ? fmax(0.6, 1.0 - 0.01 * (t - t_isa - 15.0)) : 1.0);
    *vmc = sqrt(thrust / THRUST_N);   /* VMC follows the thrust of the failed engine */
    thrust *= ratio;
    w = in->tow_kg * G;
    e->tas = 1.0 / sqrt(sigma);
    e->hw = isfinite(in->headwind_kt) ? (in->headwind_kt > 0 ? 0.5 : 1.5) * in->headwind_kt : 0.0;
    e->a_aeo = G * (ROLL_EFF * thrust / w - MU_ROLL - slope);
    e->a_oei = G * (ROLL_EFF * 0.75 * thrust / w - MU_ROLL - slope);
    e->a_stop = G * ((in->wet ? MU_STOP_WET : MU_STOP_DRY) + slope);
    *thrust_weight = thrust / w;
    return e->a_oei > 0.05 && e->a_stop > 0.5;
}

int a380x_toperf_compute(const A380XToIn *in, A380XToOut *o)
{
    double vmc, tw;
    Env e;
    int conf;
    if (!o || !in || !environment(in, 1.0, &e, &vmc, &tw)) return 0;
    for (conf = in->conf >= 1 && in->conf <= 3 ? in->conf : 1; conf <= 3; ++conf)
        if (one_conf(in, &e, vmc, conf, o) || in->conf) break;
    if (conf > 3) one_conf(in, &e, vmc, 3, o);   /* none fits: CONF 3 (shortest), ok = 0 */
    o->ths_for_pct = round((isfinite(in->cg_pct) ? in->cg_pct : 35.0) * 10.0) / 10.0;
    o->ths_deg = a380x_wb_ths_deg(o->ths_for_pct);
    return 1;
}

int a380x_toperf_flex(const A380XToIn *in, A380XToOut *o, double (*thrust_ratio)(void *ctx, int flex_c), void *ctx)
{
    /* V2 / gear-up lift-to-drag ratio (trimmed, one engine windmilling): assumed, no A380 low-speed polar is public. */
    static const double LD_V2[4] = {0, 13.0, 12.0, 11.0};
    int flex, conf;
    if (!in || !o || !thrust_ratio || !o->ok || o->conf < 1 || o->conf > 3) return 0;
    conf = o->conf;
    for (flex = FLEX_MAX_C; flex > 0 && !(isfinite(in->oat_c) && flex <= in->oat_c); --flex) {
        double r = thrust_ratio(ctx, flex), vmc, tw;
        A380XToOut t = *o;
        Env e;
        if (!isfinite(r) || r < FLEX_MIN_THRUST) continue;
        if (r > 0.995) break;   /* as good as full thrust: no FLEX */
        if (!environment(in, r, &e, &vmc, &tw)) continue;
        if (0.75 * SEG2_LAPSE * tw - 1.0 / LD_V2[conf] < SEG2_GRADIENT) continue;
        if (!one_conf(in, &e, vmc, conf, &t)) continue;
        *o = t;
        return flex;
    }
    return 0;
}
