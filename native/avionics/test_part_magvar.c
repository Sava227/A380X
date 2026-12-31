/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_magvar.h with an X-Plane that counts east as positive, and with one that counts west as positive: the same result.
 * The headings are what X-Plane gave on real flights (FlyByWire's recorder, 1 to 19 December 2026). */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "a380x_magvar.h"

static int failed, checks;
static float true_psi, mag_psi, psi, hpath;
static int west, missing, calls, silent;
#define CHECK(c) do { ++checks; if (!(c)) { ++failed; printf("FAILED line %d: %s\n", __LINE__, #c); } } while (0)

XPLMDataRef XPLMFindDataRef(const char *name)
{
    if (missing) return NULL;
    if (!strcmp(name, "sim/flightmodel/position/true_psi")) return &true_psi;
    if (!strcmp(name, "sim/flightmodel/position/mag_psi")) return &mag_psi;
    if (!strcmp(name, "sim/flightmodel/position/psi")) return &psi;
    if (!strcmp(name, "sim/flightmodel/position/hpath")) return &hpath;
    printf("asked for %s\n", name); ++failed;                 /* never the value whose sign nobody tells */
    return NULL;
}
float XPLMGetDataf(XPLMDataRef r) { return *(float *)r; }
static float east(double lat, double lon)
{
    return lon < -100.0 ? 13.0f : lon < -60.0 ? -13.5f : lon < 0.0 ? 0.6f : lat > 58.0 ? 10.6f : 4.0f;   /* San Francisco, New York, London, Helsinki, Munich */
}
float XPLMGetMagneticVariation(double lat, double lon) { ++calls; return silent ? silent > 1 ? NAN : 0.0f : (west ? -1.0f : 1.0f) * east(lat, lon); }
static void turn(float from_true, float from_mag, double want) { true_psi = from_true; mag_psi = from_mag; CHECK(fabs(a380x_magvar_here() - want) < 1e-3); }

/* The whole way round at one place: X-Plane's local axes lean by three degrees, 35 kt come from the right at 250 kt */
static void around(double variation)
{
    const double r = 3.14159265358979 / 180, lean = 3;
    for (int h = 0; h < 360; h += 5) {
        const double north = 250 * cos(h * r) - 35 * cos((h + 90) * r), easterly = 250 * sin(h * r) - 35 * sin((h + 90) * r), way = atan2(easterly, north) / r;
        true_psi = (float)h; mag_psi = (float)fmod(h - variation + 360, 360); psi = (float)fmod(h - lean + 360, 360); hpath = (float)(way - lean);
        CHECK(fabs(remainder(a380x_magvar_here() - variation, 360)) < .01);
        CHECK(fabs(remainder(a380x_track_here(0) - way, 360)) < .01 && fabs(remainder(a380x_track_here(1) - way + variation, 360)) < .01);
        CHECK(a380x_track_here(0) >= 0 && a380x_track_here(0) <= 360 && a380x_track_here(1) >= 0 && a380x_track_here(1) <= 360);
    }
}

int main(void)
{
    missing = 1; CHECK(a380x_magvar_here() == 0.0f); missing = 0;                   /* no such value: no variation */
    turn(297.978f, 285.0f, 12.978);                                                 /* San Francisco */
    turn(5.0f, 354.4f, 10.6); turn(354.4f, 5.0f, -10.6);                            /* over north */
    turn(180.0f, 180.0f, 0.0); turn(0.3f, 359.9f, 0.4); turn(100.13f, 100.74f, -0.61);   /* Bangkok */
    turn(NAN, 10.0f, 0.0);
    /* Helsinki, two degrees west of the scenery's reference point: the local axes lean by 1.7; 5 degrees of drift to the right */
    true_psi = 358.0f; mag_psi = 347.4f; psi = 356.3f; hpath = 361.3f;
    CHECK(fabs(a380x_track_here(0) - 3.0) < 1e-3 && fabs(a380x_track_here(1) - 352.4) < 1e-3);
    hpath = 1.3f; CHECK(fabs(a380x_track_here(0) - 3.0) < 1e-3 && fabs(a380x_track_here(1) - 352.4) < 1e-3);
    /* San Francisco, New York, Yekaterinburg, Singapore, the far south, beside the magnetic poles */
    around(13); around(-13); around(16); around(0); around(-60); around(12); around(170); around(-179);
    hpath = NAN; CHECK(isnan(a380x_track_here(0)) && isnan(a380x_track_here(1))); hpath = 0;
    /* X-Plane says nothing yet: no variation instead of a wrong one, and the sign is asked for again until it is known */
    for (silent = 2; silent; --silent) { calls = 0; CHECK(!(fabs(a380x_magvar_at(40.6, -73.8)) > 0) && a380x_magvar.sign == 0 && calls == 2); }
    for (west = 0; west < 2; ++west) {
        memset(&a380x_magvar, 0, sizeof(a380x_magvar)); calls = 0;
        CHECK(a380x_magvar_at(40.6, -73.8) == -13.5f);                              /* New York: west */
        CHECK(a380x_magvar_at(60.3, 25.0) == 10.6f && a380x_magvar_at(48.4, 11.8) == 4.0f && a380x_magvar_at(37.6, -122.4) == 13.0f);
        CHECK(calls == 5);                                                          /* the sign is asked for once */
    }
    if (failed) { printf("%d of %d checks failed\n", failed, checks); return 1; }
    printf("magnetic variation: all %d checks passed\n", checks);
    return 0;
}
