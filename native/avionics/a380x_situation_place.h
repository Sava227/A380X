/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_situation_place.h: attitude and velocity of the aircraft, independent of X-Plane's local axes.
 * X-Plane's x/y/z axes belong to a reference point that is somewhere else after a new start, up to 1 degree of tilt away.
 * Saved are the attitude against the earth below the aircraft and the velocity through the AIR (north, east, down): with
 * another wind the airspeed is the saved one and the ground speed changes, never the other way round. No X-Plane in here. */
#ifndef A380X_SITUATION_PLACE_H
#define A380X_SITUATION_PLACE_H
#include <math.h>

typedef struct { double n[3], e[3], d[3]; } SitAxes;            /* north, east, down of the place in X-Plane's x, y, z */
typedef struct { double psi, theta, phi, air[3]; } SitMotion;   /* degrees; m/s north, east, down */
typedef void (*SitToLocal)(double lat, double lon, double elev_m, double *x, double *y, double *z);   /* XPLMWorldToLocal */
#define SIT_RAD (3.14159265358979323846 / 180.0)

static inline double sit_dot(const double a[3], const double b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static inline void sit_unit(double a[3])
{
    double l = sqrt(sit_dot(a, a));
    int i;
    for (i = 0; i < 3; ++i) a[i] /= l;
}
static inline void sit_axes(SitAxes *a, SitToLocal to_local, double lat, double lon, double elev_m)
{
    double p[3], up[3], no[3], k;
    int i, pole = lat > 89.0;                                    /* there: measured from the south */
    to_local(lat, lon, elev_m, p, p + 1, p + 2);
    to_local(lat, lon, elev_m + 1000.0, up, up + 1, up + 2);
    to_local(lat + (pole ? -0.01 : 0.01), lon, elev_m, no, no + 1, no + 2);
    for (i = 0; i < 3; ++i) { a->d[i] = p[i] - up[i]; a->n[i] = pole ? p[i] - no[i] : no[i] - p[i]; }
    sit_unit(a->d);
    k = sit_dot(a->n, a->d);
    for (i = 0; i < 3; ++i) a->n[i] -= k * a->d[i];
    sit_unit(a->n);
    a->e[0] = a->d[1] * a->n[2] - a->d[2] * a->n[1];
    a->e[1] = a->d[2] * a->n[0] - a->d[0] * a->n[2];
    a->e[2] = a->d[0] * a->n[1] - a->d[1] * a->n[0];
}
/* body axes forward, right, down of an attitude, as north / east / down */
static inline void sit_body(double psi, double theta, double phi, double b[3][3])
{
    double sp = sin(psi * SIT_RAD), cp = cos(psi * SIT_RAD), st = sin(theta * SIT_RAD), ct = cos(theta * SIT_RAD);
    double sf = sin(phi * SIT_RAD), cf = cos(phi * SIT_RAD);
    b[0][0] = ct * cp;                b[0][1] = ct * sp;                b[0][2] = -st;
    b[1][0] = sf * st * cp - cf * sp; b[1][1] = sf * st * sp + cf * cp; b[1][2] = sf * ct;
    b[2][0] = cf * st * cp + sf * sp; b[2][1] = cf * st * sp - sf * cp; b[2][2] = cf * ct;
}
static inline void sit_angles(double b[3][3], double *psi, double *theta, double *phi)
{
    *psi = atan2(b[0][1], b[0][0]) / SIT_RAD;
    if (*psi < 0.0) *psi += 360.0;
    *theta = asin(b[0][2] > 1.0 ? -1.0 : b[0][2] < -1.0 ? 1.0 : -b[0][2]) / SIT_RAD;
    *phi = atan2(b[1][2], b[2][2]) / SIT_RAD;
}
/* psi, theta, phi, v: sim/flightmodel/position/psi, theta, phi, local_vx/vy/vz; wind: from (deg true), m/s */
static inline void sit_motion_save(SitMotion *m, const SitAxes *a, double psi, double theta, double phi, const double v[3],
                                   double wind_from, double wind_ms)
{
    double b[3][3], t[3][3];
    int i;
    sit_body(psi, theta, phi, b);
    for (i = 0; i < 3; ++i) {
        double xyz[3];
        xyz[0] = b[i][1]; xyz[1] = -b[i][2]; xyz[2] = -b[i][0];
        t[i][0] = sit_dot(xyz, a->n); t[i][1] = sit_dot(xyz, a->e); t[i][2] = sit_dot(xyz, a->d);
    }
    sit_angles(t, &m->psi, &m->theta, &m->phi);
    m->air[0] = sit_dot(v, a->n) + wind_ms * cos(wind_from * SIT_RAD);
    m->air[1] = sit_dot(v, a->e) + wind_ms * sin(wind_from * SIT_RAD);
    m->air[2] = sit_dot(v, a->d);
}
/* q: sim/flightmodel/position/q[4]; X-Plane goes on from q and the velocity when override_planepath is released */
static inline void sit_motion_load(const SitMotion *m, const SitAxes *a, double *psi, double *theta, double *phi, double v[3],
                                   double q[4], double wind_from, double wind_ms)
{
    double b[3][3], l[3][3], g[3], sp, cp, st, ct, sf, cf;
    int i, k;
    sit_body(m->psi, m->theta, m->phi, b);
    for (i = 0; i < 3; ++i) {
        double xyz[3];
        for (k = 0; k < 3; ++k) xyz[k] = b[i][0] * a->n[k] + b[i][1] * a->e[k] + b[i][2] * a->d[k];
        l[i][0] = -xyz[2]; l[i][1] = xyz[0]; l[i][2] = -xyz[1];
    }
    sit_angles(l, psi, theta, phi);
    g[0] = m->air[0] - wind_ms * cos(wind_from * SIT_RAD);
    g[1] = m->air[1] - wind_ms * sin(wind_from * SIT_RAD);
    g[2] = m->air[2];
    for (k = 0; k < 3; ++k) v[k] = g[0] * a->n[k] + g[1] * a->e[k] + g[2] * a->d[k];
    sp = sin(*psi * SIT_RAD / 2); cp = cos(*psi * SIT_RAD / 2);
    st = sin(*theta * SIT_RAD / 2); ct = cos(*theta * SIT_RAD / 2);
    sf = sin(*phi * SIT_RAD / 2); cf = cos(*phi * SIT_RAD / 2);
    q[0] = cp * ct * cf + sp * st * sf;
    q[1] = cp * ct * sf - sp * st * cf;
    q[2] = cp * st * cf + sp * ct * sf;
    q[3] = -cp * st * sf + sp * ct * cf;
}
/* metres between two places; good to a few per cent, which is all it is used for */
static inline double sit_distance_m(double lat1, double lon1, double lat2, double lon2)
{
    double x = remainder(lon2 - lon1, 360.0) * cos(0.5 * (lat1 + lat2) * SIT_RAD), y = lat2 - lat1;
    return 111195.0 * sqrt(x * x + y * y);
}
#endif
