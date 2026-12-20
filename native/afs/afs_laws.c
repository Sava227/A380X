/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380XAFS control laws.
 *
 * Manual p.4: "the AFS controls the aircraft trajectory via the flight control system using the same
 * actuators"; the sidesticks do not move during AFS operation. The AP therefore gives its orders to the
 * flight law of A380XAvionics itself (state wire, law_*): a load-factor increment in pitch and a bank angle
 * in roll. The law moves to them smoothly (law_nz_rate, law_roll_rate, law_roll_acc) and keeps its
 * protections. Where only a sidestick is read (FlyByWire's law in A380XWasm) the same orders go through a
 * virtual sidestick (X-Plane's yoke ratios with the joystick override).
 *
 *   pitch:  FPA order -> flight-path rate (fpa_k) -> load-factor increment = V/g * rate (+ integral)
 *   roll:   bank order
 *   speed on elevator: acceleration target spd_kv * (Vt - V); FPA order = FPA + (a - a_target) / g
 *   A/THR:  acceleration target athr_kv * (Vt - V); the throttle integrates athr_wc / G * (a_target - a),
 *           G = the thrust-to-weight gain of a unit of throttle (athr_t0_kn, athr_lapse, mass): the thrust
 *           loop has the same bandwidth at every weight / altitude, an integrator (no steady error, no
 *           throttle trim needed) between idle and the lever ceiling (manual p.12: "A/THR does not
 *           manage a throttle displacement but a thrust value": the ceiling is the FADEC's thrust for
 *           the lever position). */
#include <math.h>
#include <string.h>
#include "afs_core.h"

void afs_laws_reset(AfsLaws *l)
{
    memset(l, 0, sizeof(*l));
}

/* The angle of attack the aircraft has by its own motion: attitude minus flight path. */
static double afs_inertial_aoa(const AfsSensors *s)
{
    return (s->pitch - s->fpa) / fmax(cos(s->roll * AFS_D2R), 0.5);
}

/* Speed and speed rate for the speed loops (A/THR and speed on elevator): a complementary filter of the
 * IAS with the inertial acceleration along the air path. Gusts move the IAS but not the inertial
 * acceleration: the loops see them only through the slow IAS correction (spd_cf_tau), so the thrust
 * and the pitch do not chase turbulence; a steady wind change is still followed. */
void afs_laws_sense(AfsLaws *l, const AfsSensors *s, const AfsGains *g)
{
    double dt = s->dt, raw, gd, ratio = afs_clamp(s->ias / fmax(s->tas, 60.0), 0.2, 1.1);
    if (!l->init) {
        l->ias_prev = s->ias;
        l->ias_f = s->ias;
        l->gdot_prev_fpa = s->fpa;
        l->alpha_f = l->aoa = s->aoa;
        l->aoa_wind = s->aoa - afs_inertial_aoa(s);
        l->accel = l->athr_accel = 0.0;
        l->init = 1;
        return;
    }
    if (dt <= 0.0) return;
    if (s->accel_valid && isfinite(s->accel_inertial)) {
        double a_in = afs_clamp(s->accel_inertial, -15.0, 15.0) * ratio;
        double corr = (s->ias - l->ias_f) / fmax(g->spd_cf_tau, 0.5);
        l->ias_f += (a_in + corr) * dt;
        raw = a_in + corr;
    } else {
        raw = afs_clamp((s->ias - l->ias_prev) / dt, -15.0, 15.0);
        l->ias_f = afs_lag(l->ias_f, s->ias, 1.0, dt);
    }
    if (fabs(l->ias_f - s->ias) > 30.0) l->ias_f = s->ias;   /* sensor jump / reposition */
    l->ias_prev = s->ias;
    l->accel = afs_lag(l->accel, raw, g->accel_tau, dt);
    l->athr_accel = afs_lag(l->athr_accel, raw, g->athr_accel_tau, dt);
    gd = afs_clamp((s->fpa - l->gdot_prev_fpa) / dt, -10.0, 10.0);
    l->gdot_prev_fpa = s->fpa;
    l->gdot = afs_lag(l->gdot, gd, 0.3, dt);
    l->alpha_f = afs_lag(l->alpha_f, s->aoa, 2.0, dt);
    l->aoa_wind = afs_lag(l->aoa_wind, s->aoa - afs_inertial_aoa(s), g->aoa_wind_tau, dt);
    l->aoa = afs_inertial_aoa(s) + l->aoa_wind;
    /* A runway that rises or falls: the radio altimeter sees another sink rate than the inertial system. */
    if (l->ra_init && s->ra < 120.0 && s->ra > 0.0)
        l->ra_vs = afs_lag(l->ra_vs, afs_clamp((s->ra - l->ra_prev) / dt - s->vs / 60.0, -20.0, 20.0), 1.2, dt);
    else l->ra_vs = 0.0;
    l->ra_prev = s->ra;
    l->ra_init = 1;
}

double afs_stick_for(double ratio, const AfsGains *g)
{
    double a = fabs(ratio), u, c = afs_clamp(g->law_cubic, 0.0, 1.0), db = afs_clamp(g->law_deadband, 0.0, 0.5);
    int k;
    if (!isfinite(ratio) || a < 1e-6) return 0.0;
    if (a >= 1.0) return ratio > 0 ? 1.0 : -1.0;
    u = a;
    for (k = 0; k < 12; ++k) {   /* (1 - c) u + c u^3 = a */
        double f = (1.0 - c) * u + c * u * u * u - a, df = (1.0 - c) + 3.0 * c * u * u;
        if (df < 1e-6) break;
        u = afs_clamp(u - f / df, 0.0, 1.0);
    }
    u = db + (1.0 - db) * u;
    return ratio > 0 ? u : -u;
}

double afs_law_nz(AfsLaws *l, const AfsSensors *s, double fpa_cmd, double k, double ki, double int_max, double nz_lim)
{
    double v = fmax(s->tas, 80.0) * AFS_KT;
    double e = afs_clamp(afs_wrap180(fpa_cmd - s->fpa), -20.0, 20.0);
    double gdot_max = nz_lim * AFS_G / v * AFS_R2D, want = k * e + l->gdot_ff;
    double dnz = v / AFS_G * afs_clamp(want, -gdot_max, gdot_max) * AFS_D2R;
    if (s->dt > 0.0 && (fabs(want) <= gdot_max || want * e < 0.0))
        l->fpa_int = afs_clamp(l->fpa_int + v / AFS_G * ki * e * AFS_D2R * s->dt, -int_max, int_max);
    l->nz = dnz + l->fpa_int;
    return l->nz;
}

double afs_law_stick_nz(const AfsGains *g, double nz)
{
    if (fabs(nz) < 0.002) return 0.0;
    return afs_stick_for(nz >= 0 ? nz / fmax(g->law_nz_aft, 0.1) : nz / fmax(g->law_nz_fwd, 0.1), g);
}

double afs_law_roll(const AfsSensors *s, const AfsGains *g, double bank_cmd)
{
    double e = afs_clamp(bank_cmd - s->roll, -60.0, 60.0);
    double p = afs_clamp(g->bank_k * e, -g->roll_rate_max, g->roll_rate_max);
    if (fabs(p) < 0.05) return 0.0;
    return afs_stick_for(p / fmax(g->law_roll_rate, 1.0), g);
}

double afs_law_vs_to_fpa(double vs_fpm, double gs_kt)
{
    return atan2(vs_fpm / 60.0 * AFS_FT, fmax(gs_kt, 60.0) * AFS_KT) * AFS_R2D;
}

double afs_law_speed_fpa(const AfsLaws *l, const AfsSensors *s, const AfsGains *g, double v_target)
{
    double a_cmd = afs_clamp(g->spd_kv * (v_target - l->ias_f), -g->spd_acc_max, g->spd_acc_max);
    double k = AFS_G_KTS * afs_clamp(s->ias / fmax(s->tas, 60.0), 0.3, 1.1);   /* d(IAS rate)/d(FPA) per rad */
    return s->fpa + (l->accel - a_cmd) / k * AFS_R2D;
}

double afs_law_alt_hold_vs(const AfsSensors *s, const AfsGains *g, double alt_target)
{
    return afs_clamp(g->alt_k * (alt_target - s->alt) * 60.0, -1000.0, 1000.0);
}

/* ALT*: v(h) = sqrt(c^2 + 2 a h) - c, c = a / k: vertical deceleration a * v / (v + c) (never above
 * alt_cap_g, exponential with alt_cap_k at the end), continuous with the vertical speed at capture start. */
double afs_law_alt_capture_vs(const AfsSensors *s, const AfsGains *g, double alt_target, double vs_start)
{
    double dh = alt_target - s->alt, h = fabs(dh);
    double a = g->alt_cap_g * AFS_G / AFS_FT, c = a / fmax(g->alt_cap_k, 0.01);
    double v = (sqrt(c * c + 2.0 * a * h) - c) * 60.0;
    if (isfinite(vs_start) && fabs(vs_start) > 100.0) v = fmin(v, fabs(vs_start) + 100.0);
    return dh >= 0 ? v : -v;
}

int afs_law_alt_capture_starts(const AfsSensors *s, const AfsGains *g, double alt_target)
{
    double dh = alt_target - s->alt, h = fabs(dh), vs = s->vs;
    double a = g->alt_cap_g * AFS_G / AFS_FT, c = a / fmax(g->alt_cap_k, 0.01);
    double v = (sqrt(c * c + 2.0 * a * h) - c) * 60.0;
    if (h < 20.0) return 1;
    if (dh * vs <= 0.0) return 0;            /* moving away from (or level, away from) the target */
    return fabs(vs) >= v;
}

double afs_law_track_bank(const AfsSensors *s, double trk_tau, double trk_cmd, double bank_ff, double bank_lim)
{
    double trk = (s->gs > 40.0 && !s->on_ground) ? s->trk_true : s->hdg_true;
    double err = afs_wrap180(trk_cmd - trk) * AFS_D2R;
    double v = fmax(s->gs, 100.0) * AFS_KT;
    double bank = bank_ff + atan(v * err / (AFS_G * fmax(trk_tau, 1.0))) * AFS_R2D;
    return afs_clamp(bank, -bank_lim, bank_lim);
}

double afs_law_heading_bank(const AfsSensors *s, const AfsGains *g, double hdg_cmd, double bank_lim)
{
    double err = afs_wrap180(hdg_cmd - s->hdg_true) * AFS_D2R;
    double v = fmax(s->tas, 100.0) * AFS_KT;
    double bank = atan(v * err / (AFS_G * fmax(g->trk_tau, 1.0))) * AFS_R2D;
    return afs_clamp(bank, -bank_lim, bank_lim);
}

double afs_law_nav_track(const AfsSensors *s, const AfsGains *g, double path_trk, double xtk_nm, double tlook)
{
    double lnm = fmax(s->gs, 100.0) / 3600.0 * tlook;
    double corr = afs_clamp(atan2(xtk_nm, lnm) * AFS_R2D, -g->xtk_icpt_max, g->xtk_icpt_max);
    return afs_wrap360(path_trk - corr);
}

double afs_law_athr_speed(AfsLaws *l, const AfsSensors *s, const AfsGains *g, double v_target,
                          double floor, double ceiling)
{
    double a_cmd = afs_clamp(g->athr_kv * (v_target - l->ias_f), -g->athr_acc_max, g->athr_acc_max);
    double ratio = afs_clamp(s->ias / fmax(s->tas, 60.0), 0.2, 1.1);
    double sigma = ratio * ratio;
    double thrust = g->athr_t0_kn * 1000.0 * pow(sigma, g->athr_lapse);
    double gain = thrust / fmax(s->mass_kg, 150000.0) / AFS_KT * ratio;   /* kt/s of IAS per unit throttle */
    double k = g->athr_wc / fmax(gain, 0.2);
    double rate = afs_clamp(k * (a_cmd - l->athr_accel), -g->athr_rate, g->athr_rate);
    if (ceiling < floor) ceiling = floor;
    l->throttle = afs_clamp(l->throttle + rate * s->dt, floor, ceiling);
    return l->throttle;
}

double afs_law_athr_fixed(AfsLaws *l, const AfsSensors *s, const AfsGains *g, double value, double rate)
{
    (void)g;
    l->throttle = afs_rate_limit(l->throttle, value, rate, s->dt);
    return l->throttle;
}
