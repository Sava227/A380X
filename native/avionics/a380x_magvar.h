/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_magvar.h - the magnetic variation, east positive: true direction = magnetic direction + variation.
 *
 * X-Plane has a value (sim/flightmodel/position/magnetic_variation) and a call (XPLMGetMagneticVariation) for it, but none of
 * its texts says which side they count as positive, and the wrong one turns the compass rose against the map by twice the
 * variation. So the variation here is what X-Plane's two headings differ by, as in the autopilot (native/afs/afs_plugin.c), and
 * the sign of the call for other places is read at San Francisco, where the compass points 13 degrees east of true north:
 * recorded in X-Plane there on 1 and 5 December 2026, true heading - magnetic heading = 12.95 to 12.98. */
#ifndef A380X_MAGVAR_H
#define A380X_MAGVAR_H
#include <math.h>
#include "XPLMDataAccess.h"
#include "XPLMScenery.h"

static struct { XPLMDataRef true_psi, mag_psi, psi, hpath; int sign; } a380x_magvar;   /* found once; sign 0: not known yet */

/* Where the aircraft is */
static inline float a380x_magvar_here(void)
{
    double d;
    if (!a380x_magvar.true_psi) a380x_magvar.true_psi = XPLMFindDataRef("sim/flightmodel/position/true_psi");
    if (!a380x_magvar.mag_psi) a380x_magvar.mag_psi = XPLMFindDataRef("sim/flightmodel/position/mag_psi");
    if (!a380x_magvar.true_psi || !a380x_magvar.mag_psi) return 0.0f;
    d = fmod((double)XPLMGetDataf(a380x_magvar.true_psi) - (double)XPLMGetDataf(a380x_magvar.mag_psi) + 180.0, 360.0);
    return isfinite(d) ? (float)(d < 0.0 ? d + 180.0 : d - 180.0) : 0.0f;
}
/* The way over the ground. X-Plane's hpath counts from its local axes, as psi does; away from the scenery's reference point they lean
 * against north, by a degree for a degree of longitude in high latitudes. true_psi and mag_psi do not. 0..360, NAN without the values. */
static inline float a380x_track_here(int magnetic)
{
    const float variation = a380x_magvar_here();
    double d;
    if (!a380x_magvar.psi) a380x_magvar.psi = XPLMFindDataRef("sim/flightmodel/position/psi");
    if (!a380x_magvar.hpath) a380x_magvar.hpath = XPLMFindDataRef("sim/flightmodel/position/hpath");
    if (!a380x_magvar.psi || !a380x_magvar.hpath || !a380x_magvar.true_psi) return NAN;
    d = fmod((double)XPLMGetDataf(a380x_magvar.hpath) - (double)XPLMGetDataf(a380x_magvar.psi) + (double)XPLMGetDataf(a380x_magvar.true_psi) - (magnetic ? variation : 0.0f), 360.0);
    return (float)(d < 0.0 ? d + 360.0 : d);
}
/* At any other place */
static inline float a380x_magvar_at(double lat, double lon)
{
    if (!a380x_magvar.sign) {
        const float v = XPLMGetMagneticVariation(37.62, -122.38);
        a380x_magvar.sign = v > 5.0f ? 1 : v < -5.0f ? -1 : 0;
    }
    return a380x_magvar.sign < 0 ? -XPLMGetMagneticVariation(lat, lon) : XPLMGetMagneticVariation(lat, lon);
}
#endif
