/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * What the A380's TCAS shows on the NDs and PFDs, decided from X-Plane's own TCAS (which finds the advisories) and its
 * list of the aircraft around. No X-Plane calls here; a380x_tcas.inc reads the values and publishes the result.
 *
 * Rules: FlyByWire A380X LegacyTcasComputer.ts / TcasConstants.ts (GPL-3.0): at most 8 aircraft, within 60 NM ahead, 30 to the
 * sides and 20 behind; +/-2700 ft, ABV up to +9900, BLW down to -9900; proximate = within 6 NM and 1200 ft; an aircraft
 * slower than 30 kt, or lower than 360 ft above the ground while we are low ourselves, stands on it; no RA near the ground
 * (1000 ft, here 900 descending and 1100 climbing so that the message does not flicker) nor during a terrain warning.
 */
#ifndef A380X_TCAS_H
#define A380X_TCAS_H
#include <math.h>
#include <string.h>

#define TCAS_SLOTS 64          /* X-Plane's list; slot 0 is this aircraft */
#define TCAS_SHOWN_MAX 8       /* symbols on one ND: the worst threats first, then the nearest */
#define TCAS_VS_LIMIT 6000.0   /* the end of the PFD's vertical speed scale */
#define TCAS_AHEAD_NM 60.0
#define TCAS_SIDE_NM 30.0
#define TCAS_BEHIND_NM 20.0
#define TCAS_SLOW_KT 30.0
#define TCAS_JUMP_KT 2000.0    /* faster than this between two readings: put elsewhere, or another aircraft */
#define TCAS_STILL_S 10.0      /* some add-ons move their aircraft only every few seconds */

typedef struct {
    int used;                  /* the slot holds an aircraft */
    int id;                    /* Mode S address, 0 = the add-on gives none */
    double lat, lon, alt_ft;   /* true altitude, the same kind as TcasIn.alt_ft; 0 = the add-on gives none */
    double vs_fpm, speed_kt;   /* X-Plane's, 0 = it does not know; after tcas_track() NAN = not known yet */
    int on_ground, threat;     /* X-Plane: -1 not tracked, 0 other, 1 proximate, 2 TA, 3 and 4 RA */
} TcasAircraft;

typedef struct { int used, id; double lat, lon, alt_ft, age_s, vs_fpm, speed_kt; } TcasTrack;   /* age: since it last moved */

typedef struct {
    int fault;                 /* no power, no transponder, no heading, no altitude or no radio altitude */
    int standby;               /* MFD SURV: XPDR STBY or no altitude reporting: X-Plane's TCAS rests then */
    int level;                 /* MFD SURV: 0 STBY, 1 TA ONLY, 2 TA/RA */
    int alt_select;            /* MFD SURV: 0 normal, 1 ABV, 2 BLW */
    int on_ground, terrain;    /* terrain: PULL UP */
    int ra_valid;
    double ra_ft, vs_fpm, lat, lon, alt_ft, heading_deg;   /* true heading */
    int advisory;              /* X-Plane: 0 none, 1 traffic, 2 resolution */
    float band[6];             /* X-Plane: red low, green, red high (from, to) in ft/min; from == to: not shown */
} TcasIn;

typedef struct { int slot, relative, vs, level; double lat, lon, nm; } TcasShown;   /* relative in hundreds of ft */

typedef struct {
    int mode, ta_only, fault;                        /* ND: TCAS STBY (mode 0), TA ONLY, amber TCAS */
    int state;                                       /* PFD and ECAM: 0 none, 1 TA, 2 RA */
    double red_low, red_high, green_low, green_high; /* PFD vertical speed scale; equal: nothing drawn */
    int low;                                         /* RAs inhibited near the ground, with hysteresis */
    int count;
    TcasShown shown[TCAS_SHOWN_MAX];
} Tcas;

static inline double tcas_limit(double v)
{
    return !isfinite(v) ? 0.0 : v > TCAS_VS_LIMIT ? TCAS_VS_LIMIT : v < -TCAS_VS_LIMIT ? -TCAS_VS_LIMIT : v;
}

/* From a to b on the sphere: distance in NM; *bearing in radians. */
static inline double tcas_way(double lat_a, double lon_a, double lat_b, double lon_b, double *bearing)
{
    const double d = 0.017453292519943295;
    double a = lat_a * d, b = lat_b * d, l = (lon_b - lon_a) * d;
    double east = cos(b) * sin(l), north = cos(a) * sin(b) - sin(a) * cos(b) * cos(l);
    if (bearing) *bearing = atan2(east, north);
    return 3440.065 * atan2(hypot(east, north), sin(a) * sin(b) + cos(a) * cos(b) * cos(l));
}

/* 0 when X-Plane's two ends say "not shown". */
static inline int tcas_band(const float *b, double *low, double *high)
{
    double a = tcas_limit(b[0]), c = tcas_limit(b[1]);
    if (!isfinite(b[0]) || !isfinite(b[1]) || a == c) return 0;
    *low = a < c ? a : c;
    *high = a < c ? c : a;
    return 1;
}

static inline double tcas_outside(double v, double low, double high)
{
    return v < low ? low - v : v > high ? v - high : 0.0;
}

/* Every publication: the messages and the advisory. */
static inline void tcas_modes(Tcas *t, const TcasIn *in)
{
    double lo[2], hi[2];
    int below, above;
    if (!in->ra_valid) t->low = in->on_ground;
    else if (in->on_ground || in->ra_ft < 900.0) t->low = 1;
    else if (in->ra_ft > 1100.0) t->low = 0;
    t->fault = in->fault != 0;
    t->mode = in->fault || in->standby || in->level <= 0 ? 0 : in->level >= 2 ? 2 : 1;
    t->ta_only = t->mode == 1 || (t->mode == 2 && (t->low || in->terrain));
    t->state = !t->mode || in->advisory <= 0 ? 0 : in->advisory >= 2 && !t->ta_only ? 2 : 1;
    t->red_low = t->red_high = t->green_low = t->green_high = 0.0;
    if (t->state != 2) return;
    /* FlyByWire's PFD has one red zone: of two, the one the needle is in or next to. */
    below = tcas_band(in->band, &lo[0], &hi[0]);
    above = tcas_band(in->band + 4, &lo[1], &hi[1]);
    if (below && above) {
        if (tcas_outside(tcas_limit(in->vs_fpm), lo[0], hi[0]) <= tcas_outside(tcas_limit(in->vs_fpm), lo[1], hi[1])) above = 0;
        else below = 0;
    }
    if (below) { t->red_low = lo[0]; t->red_high = hi[0]; }
    else if (above) { t->red_low = lo[1]; t->red_high = hi[1]; }
    if (!tcas_band(in->band + 2, &t->green_low, &t->green_high)) t->green_low = t->green_high = 0.0;
}

/* The TCAS as ECAM knows it, in the words of tcas_modes(): X-Plane's transponder mode (up to 3 altitude reporting only, 5 on the
 * ground whatever is selected, 6 TA only, 7 TA/RA) and MFD SURV (altitude reporting, TCAS level). */
static inline int tcas_ecam_mode(int xpdr_mode, int alt_rptg, int level)
{
    return xpdr_mode <= 3 || !alt_rptg ? 0 : xpdr_mode == 6 ? 1 : level;
}

/* Once a second, before tcas_traffic(): add-ons that move their aircraft but leave X-Plane's speeds at zero. Speed and
 * vertical speed then come from two readings, dt simulated seconds apart. An aircraft is found again by its Mode S
 * address, without one by its slot. After a jump (new flight, replay, another aircraft in the slot) nothing is known until
 * the next reading. */
static inline void tcas_track(TcasTrack *track, TcasAircraft *list, int n, double dt)
{
    TcasTrack old[TCAS_SLOTS];
    int i, k;
    memcpy(old, track, sizeof(old));
    memset(track, 0, sizeof(old));
    if (!(dt > 0.0)) dt = 0.0;
    for (i = 1; i < n && i < TCAS_SLOTS; ++i) {
        TcasAircraft *a = &list[i];
        TcasTrack *t = &track[i];
        const TcasTrack *o = old[i].used && old[i].id == a->id ? &old[i] : NULL;
        if (!a->used) continue;
        for (k = 1; a->id && !o && k < TCAS_SLOTS; ++k) if (old[k].used && old[k].id == a->id) o = &old[k];
        *t = (TcasTrack){1, a->id, a->lat, a->lon, a->alt_ft, 0.0, NAN, NAN};
        if (o) {
            double age = o->age_s + dt, nm = tcas_way(o->lat, o->lon, a->lat, a->lon, NULL);
            int still = a->lat == o->lat && a->lon == o->lon && a->alt_ft == o->alt_ft;
            if (still || age <= 0.0) {
                t->age_s = age;
                t->speed_kt = age > TCAS_STILL_S ? 0.0 : o->speed_kt;
                t->vs_fpm = age > TCAS_STILL_S ? 0.0 : o->vs_fpm;
            } else if (nm / age * 3600.0 < TCAS_JUMP_KT) {
                t->speed_kt = nm / age * 3600.0;
                t->vs_fpm = (a->alt_ft - o->alt_ft) / age * 60.0;
            }
        }
        if (!isfinite(a->speed_kt) || a->speed_kt == 0.0) a->speed_kt = t->speed_kt;
        if (!isfinite(a->vs_fpm) || a->vs_fpm == 0.0) a->vs_fpm = t->vs_fpm;
    }
}

static inline int tcas_before(const TcasShown *a, const TcasShown *b)
{
    return a->level != b->level ? a->level > b->level : a->nm < b->nm;
}

/* Once a second: the aircraft to draw, worst first. What X-Plane calls TA or RA is always among them. */
static inline void tcas_traffic(Tcas *t, const TcasIn *in, const TcasAircraft *list, int n)
{
    static const double window[3][2] = {{-2700.0, 2700.0}, {-2700.0, 9900.0}, {-9900.0, 2700.0}};
    int select = in->alt_select >= 0 && in->alt_select <= 2 ? in->alt_select : 0, i, k;
    t->count = 0;
    if (!t->mode) return;
    for (i = 1; i < n && i < TCAS_SLOTS; ++i) {
        const TcasAircraft *a = &list[i];
        TcasShown s;
        double feet = a->alt_ft - in->alt_ft, bearing, ahead, side;
        if (!a->used || !isfinite(feet)) continue;
        s.nm = tcas_way(in->lat, in->lon, a->lat, a->lon, &bearing);
        /* the same place as ours: our own flight in an add-on's data */
        if (!isfinite(s.nm) || (s.nm < 0.01 && fabs(feet) < 100.0)) continue;
        s.level = a->threat >= 3 && !t->ta_only ? 3 : a->threat >= 2 ? 2 : s.nm < 6.0 && fabs(feet) < 1200.0 ? 1 : 0;
        if (s.level < 2) {
            if (fabs(a->alt_ft) < 1.0) continue;                               /* no height given */
            if (a->on_ground || !(a->speed_kt >= TCAS_SLOW_KT)) continue;      /* also: not known yet */
            if (in->ra_valid && in->ra_ft < 1750.0 && a->alt_ft < in->alt_ft - in->ra_ft + 360.0) continue;
            if (feet < window[select][0] || feet > window[select][1]) continue;
            bearing -= in->heading_deg * 0.017453292519943295;
            ahead = s.nm * cos(bearing);
            ahead /= ahead > 0.0 ? TCAS_AHEAD_NM : TCAS_BEHIND_NM;
            side = s.nm * sin(bearing) / TCAS_SIDE_NM;
            if (!(ahead * ahead + side * side <= 1.0)) continue;
        }
        s.slot = i;
        s.lat = a->lat;
        s.lon = a->lon;
        s.relative = (int)lround(fmax(-99.0, fmin(99.0, feet / 100.0)));
        s.vs = (int)lround(tcas_limit(a->vs_fpm));
        if (t->count == TCAS_SHOWN_MAX && !tcas_before(&s, &t->shown[TCAS_SHOWN_MAX - 1])) continue;
        for (k = t->count < TCAS_SHOWN_MAX ? t->count++ : TCAS_SHOWN_MAX - 1; k > 0 && tcas_before(&s, &t->shown[k - 1]); --k)
            t->shown[k] = t->shown[k - 1];
        t->shown[k] = s;
    }
}
#endif
