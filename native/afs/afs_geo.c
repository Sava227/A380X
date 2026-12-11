/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380XAFS geometry (spherical Earth, mean radius) and the gains table. */
#include <math.h>
#include <string.h>
#include "afs_core.h"

#define EARTH_NM 3440.065

double afs_wrap180(double d)
{
    if (!isfinite(d)) return 0.0;
    d = fmod(d + 180.0, 360.0);
    if (d < 0) d += 360.0;
    return d - 180.0;
}

double afs_wrap360(double d)
{
    if (!isfinite(d)) return 0.0;
    d = fmod(d, 360.0);
    return d < 0 ? d + 360.0 : d;
}

double afs_clamp(double v, double lo, double hi)
{
    if (!isfinite(v)) return lo > 0 ? lo : (hi < 0 ? hi : 0.0);
    return v < lo ? lo : v > hi ? hi : v;
}

double afs_lag(double y, double x, double tau, double dt)
{
    if (!isfinite(y)) return x;
    if (tau <= 1e-6 || dt <= 0) return dt > 0 ? x : y;
    return y + (x - y) * (1.0 - exp(-dt / tau));
}

double afs_rate_limit(double y, double target, double rate, double dt)
{
    double step = rate * dt;
    if (!isfinite(y)) return target;
    if (target > y + step) return y + step;
    if (target < y - step) return y - step;
    return target;
}

double afs_gc_dist_nm(double lat1, double lon1, double lat2, double lon2)
{
    double p1 = lat1 * AFS_D2R, p2 = lat2 * AFS_D2R, dp = p2 - p1, dl = (lon2 - lon1) * AFS_D2R;
    double h = sin(dp / 2) * sin(dp / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
    return 2.0 * asin(fmin(1.0, sqrt(h))) * EARTH_NM;
}

double afs_gc_brg(double lat1, double lon1, double lat2, double lon2)
{
    double p1 = lat1 * AFS_D2R, p2 = lat2 * AFS_D2R, dl = (lon2 - lon1) * AFS_D2R;
    double y = sin(dl) * cos(p2), x = cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl);
    return afs_wrap360(atan2(y, x) * AFS_R2D);
}

void afs_gc_dest(double lat, double lon, double brg, double dist_nm, double *lat2, double *lon2)
{
    double d = dist_nm / EARTH_NM, t = brg * AFS_D2R, p1 = lat * AFS_D2R, l1 = lon * AFS_D2R;
    double p2 = asin(sin(p1) * cos(d) + cos(p1) * sin(d) * cos(t));
    double l2 = l1 + atan2(sin(t) * sin(d) * cos(p1), cos(d) - sin(p1) * sin(p2));
    *lat2 = p2 * AFS_R2D;
    *lon2 = afs_wrap180(l2 * AFS_R2D);
}

void afs_gc_xtk(double alat, double alon, double blat, double blon, double plat, double plon,
                double *xtk_nm, double *atk_nm, double *crs_at_p)
{
    double d13 = afs_gc_dist_nm(alat, alon, plat, plon) / EARTH_NM;
    double t13 = afs_gc_brg(alat, alon, plat, plon) * AFS_D2R;
    double t12 = afs_gc_brg(alat, alon, blat, blon) * AFS_D2R;
    double xt = asin(afs_clamp(sin(d13) * sin(t13 - t12), -1.0, 1.0));
    double c = cos(xt), at;
    if (fabs(c) < 1e-12) c = 1e-12;
    at = acos(afs_clamp(cos(d13) / c, -1.0, 1.0));
    if (cos(t13 - t12) < 0) at = -at;
    if (xtk_nm) *xtk_nm = xt * EARTH_NM;
    if (atk_nm) *atk_nm = at * EARTH_NM;
    if (crs_at_p) {
        /* course of A->B at the along-track point */
        double lat_p, lon_p;
        afs_gc_dest(alat, alon, t12 * AFS_R2D, at * EARTH_NM, &lat_p, &lon_p);
        if (afs_gc_dist_nm(lat_p, lon_p, blat, blon) > 0.05)
            *crs_at_p = afs_gc_brg(lat_p, lon_p, blat, blon);
        else   /* at/after B: the final course of A->B */
            *crs_at_p = afs_wrap360(afs_gc_brg(blat, blon, alat, alon) + 180.0);
    }
}

void afs_to_local(double lat0, double lon0, double lat, double lon, double *x_nm, double *y_nm)
{
    double dl = afs_wrap180(lon - lon0);
    *x_nm = dl * 60.0 * cos(0.5 * (lat + lat0) * AFS_D2R);
    *y_nm = (lat - lat0) * 60.0;
}

void afs_from_local(double lat0, double lon0, double x_nm, double y_nm, double *lat, double *lon)
{
    double la = lat0 + y_nm / 60.0;
    double c = cos(0.5 * (la + lat0) * AFS_D2R);
    *lat = la;
    *lon = afs_wrap180(lon0 + (fabs(c) > 1e-9 ? x_nm / (60.0 * c) : 0.0));
}

/* ---------------------------------------------------------------------------------------------- */
/* gains table                                                                                     */
/* ---------------------------------------------------------------------------------------------- */
typedef struct { const char *name; double def, lo, hi; const char *desc; size_t off; } GainInfo;
static const GainInfo gain_info[] = {
#define AFS_G_INFO(n, d, lo, hi, desc) { #n, d, lo, hi, desc, offsetof(AfsGains, n) },
    AFS_GAINS(AFS_G_INFO)
#undef AFS_G_INFO
};
#define GAIN_N ((int)(sizeof(gain_info) / sizeof(gain_info[0])))

void afs_gains_default(AfsGains *g)
{
    int i;
    for (i = 0; i < GAIN_N; ++i) *(double *)((char *)g + gain_info[i].off) = gain_info[i].def;
}
int afs_gains_count(void) { return GAIN_N; }
const char *afs_gain_name(int i) { return i >= 0 && i < GAIN_N ? gain_info[i].name : ""; }
const char *afs_gain_desc(int i) { return i >= 0 && i < GAIN_N ? gain_info[i].desc : ""; }
double afs_gain_min(int i) { return i >= 0 && i < GAIN_N ? gain_info[i].lo : 0.0; }
double afs_gain_max(int i) { return i >= 0 && i < GAIN_N ? gain_info[i].hi : 0.0; }
double *afs_gain_ptr(AfsGains *g, int i) { return i >= 0 && i < GAIN_N ? (double *)((char *)g + gain_info[i].off) : NULL; }
int afs_gain_index(const char *name)
{
    int i;
    for (i = 0; i < GAIN_N; ++i) if (strcmp(name, gain_info[i].name) == 0) return i;
    return -1;
}
void afs_gains_clamp(AfsGains *g)
{
    int i;
    for (i = 0; i < GAIN_N; ++i) {
        double *v = afs_gain_ptr(g, i);
        if (!isfinite(*v)) *v = gain_info[i].def;
        *v = afs_clamp(*v, gain_info[i].lo, gain_info[i].hi);
    }
}
