/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * RWY AHEAD: taxiing towards a runway, 7 seconds before the nose is over it. The rule is FlyByWire's
 * (OansBrakeToVacateSelection.ts updateRwyAheadAdvisory, GPL-3.0): on the ground, 1 to 40 kt, a box from the nose to
 * 7 s ahead and 30 m to each side; a runway that the box touches and that the aircraft is not already on. Three things
 * are different here: a runway that the aircraft is just leaving does not count (its corner is in the box for up to 10 s
 * on a rapid exit); where runways meet, the one that comes first is named; each is shown for at most 30 s and then not
 * again before the way ahead was clear or another one came first. No X-Plane calls.
 */
#ifndef A380X_RWY_AHEAD_H
#define A380X_RWY_AHEAD_H
#include <math.h>
#include <stdio.h>
#include <string.h>

#define RWYA_NOSE_M 30.2       /* X-Plane's position is the aircraft file's centre of gravity; FlyByWire's 36.5 count from the middle */
#define RWYA_SIDE_M 30.0
#define RWYA_SECONDS 7.0
#define RWYA_SHOWN_S 30.0
#define RWYA_KNOT 0.514444

typedef struct { double x, y; } RwyaPoint;                                  /* metres east and north of any near point */
typedef struct { RwyaPoint a, b; double width; const char *ida, *idb; } RwyaStrip;   /* the two ends of the centreline */
typedef struct { char text[16], name[16]; double since; int done; } RwyAhead;   /* text "09L - 27R", empty = nothing; name: also when its time is over */

/* A line across the nose, RWYA_SIDE_M to each side, is pushed ahead: between which distances does it overlap the runway, seen
 * in one direction? place = the runway's middle from the nose, step = the way of the line for each metre ahead, gap = half of
 * both together. */
static inline void rwya_overlap(double place, double step, double gap, double *from, double *to)
{
    double a, b;
    if (fabs(step) < 1e-9) { if (!(fabs(place) <= gap)) *to = -INFINITY; return; }
    a = (place - gap) / step; b = (place + gap) / step;
    *from = fmax(*from, fmin(a, b)); *to = fmin(*to, fmax(a, b));
}

/* How far ahead of the nose the runway begins for that line (below 0: it has been reached), INFINITY = it is never touched.
 * c = the runway's middle from the nose; u and v = unit vectors of the way ahead and along the runway; h, w = half its size. */
static inline double rwya_begins(RwyaPoint c, RwyaPoint u, RwyaPoint v, double h, double w)
{
    double from = -INFINITY, to = INFINITY, k = u.x * v.x + u.y * v.y, s = u.x * v.y - u.y * v.x;
    rwya_overlap(c.x * u.x + c.y * u.y, 1.0, h * fabs(k) + w * fabs(s), &from, &to);
    rwya_overlap(c.x * u.y - c.y * u.x, 0.0, h * fabs(s) + w * fabs(k) + RWYA_SIDE_M, &from, &to);
    rwya_overlap(c.x * v.x + c.y * v.y, k, h + RWYA_SIDE_M * fabs(s), &from, &to);
    rwya_overlap(c.x * v.y - c.y * v.x, s, w + RWYA_SIDE_M * fabs(k), &from, &to);
    return from <= to && to >= 0.0 ? from : INFINITY;
}

/* The lower number first, as on the airport charts. */
static inline void rwya_name(const RwyaStrip *r, char *out, size_t size)
{
    int swap = strcmp(r->ida, r->idb) > 0;
    snprintf(out, size, "%.4s - %.4s", swap ? r->idb : r->ida, swap ? r->ida : r->idb);
}

/* now in s; heading true; valid = position, heading and ground speed are good. Returns 1 while RWY AHEAD applies. */
static inline int rwya_update(RwyAhead *s, double now, int valid, int on_ground, RwyaPoint at, double heading_deg,
                              double speed_kt, const RwyaStrip *strip, int n)
{
    const RwyaStrip *hit = NULL;
    double h = heading_deg * 0.017453292519943295, first = speed_kt * RWYA_KNOT * RWYA_SECONDS;
    RwyaPoint u = {sin(h), cos(h)};
    char name[16];
    int i;
    if (valid && on_ground && speed_kt >= 1.0 && speed_kt <= 40.0) {
        for (i = 0; i < n; ++i) {
            const RwyaStrip *r = &strip[i];
            double x = r->b.x - r->a.x, y = r->b.y - r->a.y, len = sqrt(x * x + y * y), along, across, begins;
            RwyaPoint v, mid;
            if (!(len > 100.0) || !(r->width > 0.0)) continue;
            v.x = x / len; v.y = y / len;
            mid.x = (r->a.x + r->b.x) * 0.5 - at.x; mid.y = (r->a.y + r->b.y) * 0.5 - at.y;
            along = mid.x * v.x + mid.y * v.y;
            across = mid.x * v.y - mid.y * v.x;
            if (fabs(across) > r->width * 0.5 ? across * (u.x * v.y - u.y * v.x) < 0.0 : fabs(along) <= len * 0.5)
                continue;   /* beside it on the way out, or on it already */
            mid.x -= u.x * RWYA_NOSE_M; mid.y -= u.y * RWYA_NOSE_M;
            begins = rwya_begins(mid, u, v, len * 0.5, r->width * 0.5);
            if (hit ? begins < first : begins <= first) { hit = r; first = begins; }
        }
    }
    if (!hit) { s->text[0] = s->name[0] = 0; return 0; }
    rwya_name(hit, name, sizeof(name));
    if (strcmp(name, s->name)) { memcpy(s->name, name, sizeof(name)); s->since = now; s->done = 0; }
    if (now - s->since > RWYA_SHOWN_S || now < s->since) s->done = 1;
    snprintf(s->text, sizeof(s->text), "%s", s->done ? "" : name);
    return !s->done;
}
#endif
