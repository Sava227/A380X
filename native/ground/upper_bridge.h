/* SPDX-License-Identifier: GPL-3.0-or-later
 * The A380's third jet bridge, our own, to the upper deck door U1L: which tower of the airport it stands on, its pose at the door and
 * parked, the way between them, when it is where, and what it must not touch. Pure C without X-Plane, no allocation, no global state.
 * A380XAvionics plans and times it (ub_choose, ub_replan, ub_schedule, ub_plan_pack), A380XGround draws it (ub_plan_unpack, ub_way,
 * ub_drive, ub_object). docs/GROUND_EQUIPMENT.md, "Upper bridge".
 *
 * Frame of a plan: metres, x + LEFT of the aircraft's middle line, z + forward along the apron, heights above the apron. The aircraft stands
 * 0.77 degrees nose down, so a point of its objects at the height H above the apron has z = z(object) + 0.0134 H here; what stands on the
 * ground keeps its z. Headings: degrees clockwise from the nose; a tunnel with the heading h points along (-sin h, cos h), 90 = to the right.
 * s = metres along a tunnel from its tower, t = metres to the right of it as seen towards the aircraft (the aft side). */
#ifndef UPPER_BRIDGE_H
#define UPPER_BRIDGE_H
#include <math.h>
#include <string.h>

#define UB_RAD 0.017453292519943295
/* The search compares millions of shapes: plain code instead of the library's careful functions makes it faster */
static inline double ub_min(double a, double b) { return a < b ? a : b; }
static inline double ub_max(double a, double b) { return a > b ? a : b; }
static inline double ub_dist(double x, double z) { return sqrt(x * x + z * z); }
static inline double ub_wrap(double a) { a = fmod(a + 180.0, 360.0); return a < 0.0 ? a + 180.0 : a - 180.0; }
static inline double ub_clamp(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline double ub_lerp(double a, double b, double u) { return a + (b - a) * u; }
static inline double ub_smooth(double u) { u = ub_clamp(u, 0.0, 1.0); return u * u * (3.0 - 2.0 * u); }
static inline double ub_ramp(double u, double a, double b) { return ub_smooth((u - a) / (b - a)); }         /* 0 before a, 1 after b, soft in between */

/* ---- The aircraft's place ---------------------------------------------------------------------------------------------------------------- */
#define UB_NOSE_Z 30.24          /* its nose wheel: stands on the point of a stand (apt.dat row 1300) */
#define UB_REF_Z 4.95            /* X-Plane's reference point of it, straight down on the apron */
/* The reference point in X-Plane's local coordinates (x east, z south) and the heading against the local north */
typedef struct { double x, z, psi; } UbAnchor;
/* from two places in local coordinates: the reference point, and one some way to the true north of it (away from its origin X-Plane's grid is turned a little) */
static inline UbAnchor ub_anchor(double x, double z, double north_x, double north_z, double true_psi)
{
    UbAnchor a;
    a.x = x; a.z = z; a.psi = true_psi + atan2(north_x - x, z - north_z) / UB_RAD;
    return a;
}
static inline void ub_from_local(const UbAnchor *a, double px, double pz, double *x, double *z)
{
    double s = sin(a->psi * UB_RAD), c = cos(a->psi * UB_RAD), e = px - a->x, n = a->z - pz;
    *x = n * s - e * c; *z = UB_REF_Z + n * c + e * s;
}
static inline void ub_to_local(const UbAnchor *a, double x, double z, double *px, double *pz)
{
    double s = sin(a->psi * UB_RAD), c = cos(a->psi * UB_RAD), ahead = z - UB_REF_Z;
    *px = a->x + s * ahead - c * x; *pz = a->z - c * ahead - s * x;
}

/* ---- Convex prisms ----------------------------------------------------------------------------------------------------------------------- */
#define UB_NV 8
/* n corners (n = 1: a circle of radius r) from y0 to y1; bx bz br = a circle round it all, for a quick first test */
typedef struct { int n, tag; double x[UB_NV], z[UB_NV], r, y0, y1, bx, bz, br; } UbShape;
enum { UT_TOWER = 1, UT_TUNNEL, UT_LEGS, UT_CORE, UT_LANDING, UT_STAIRS, UT_CAB, UT_RAIL, UT_FUSELAGE = 20, UT_WING, UT_ENGINE2, UT_ENGINE1, UT_WALL };
static inline const char *ub_part(int tag)
{
    static const char *const ours[] = {"-", "tower", "tunnel", "legs", "back of the cab", "side door", "stairs", "cab", "roof rail"},
        *const theirs[] = {"fuselage", "wing", "inner engine", "outer engine", "wall"};
    return tag > 0 && tag <= UT_RAIL ? ours[tag] : tag >= UT_FUSELAGE && tag <= UT_WALL ? theirs[tag - UT_FUSELAGE] : ours[0];
}

static inline double ub_seg(double px, double pz, double ax, double az, double bx, double bz)
{
    double dx = bx - ax, dz = bz - az, l = dx * dx + dz * dz, u = l > 0.0 ? ub_clamp(((px - ax) * dx + (pz - az) * dz) / l, 0.0, 1.0) : 0.0;
    return ub_dist(px - ax - u * dx, pz - az - u * dz);
}
/* Distance of two convex shapes seen from above; negative = they overlap by that much. Any value from `enough` up only means: at least that far apart */
static inline double ub_plan_gap(const UbShape *a, const UbShape *b, double enough)
{
    double best = -1e9, d = 1e9, r = a->r + b->r;
    int k, i, j;
    if (a->n == 1 && b->n == 1) return ub_dist(a->x[0] - b->x[0], a->z[0] - b->z[0]) - r;
    for (k = 0; k < 2; ++k) {                       /* an edge of one of them that has the whole other one before it? */
        const UbShape *p = k ? b : a, *q = k ? a : b;
        if (p->n < 3) continue;
        for (i = 0; i < p->n; ++i) {
            int i1 = (i + 1) % p->n;
            double nx = p->z[i1] - p->z[i], nz = p->x[i] - p->x[i1], l = ub_dist(nx, nz), hi = -1e9, lo = 1e9;
            if (l < 1e-9) continue;
            nx /= l; nz /= l;
            for (j = 0; j < p->n; ++j) hi = ub_max(hi, (p->x[j] - p->x[i]) * nx + (p->z[j] - p->z[i]) * nz);
            if (hi > 1e-6) { nx = -nx; nz = -nz; }
            for (j = 0; j < q->n; ++j) lo = ub_min(lo, (q->x[j] - p->x[i]) * nx + (q->z[j] - p->z[i]) * nz);
            best = ub_max(best, lo);
            if (best - r >= enough) return best - r;
        }
    }
    if (best <= 0.0) return best - r;
    for (k = 0; k < 2; ++k) {                       /* apart: the nearest corner and edge */
        const UbShape *p = k ? b : a, *q = k ? a : b;
        for (i = 0; i < p->n; ++i)
            for (j = 0; j < (q->n > 2 ? q->n : 1); ++j) d = ub_min(d, ub_seg(p->x[i], p->z[i], q->x[j], q->z[j], q->x[(j + 1) % q->n], q->z[(j + 1) % q->n]));
    }
    return d - r;
}
/* Free height between them; negative = they share some height */
static inline double ub_height_gap(const UbShape *a, const UbShape *b) { return ub_max(a->y0 - b->y1, b->y0 - a->y1); }
/* Distance in space: beside each other, above each other, or both */
static inline double ub_shape_gap(const UbShape *a, const UbShape *b, double enough)
{
    double v = ub_height_gap(a, b), d;
    if (v >= enough) return v;
    d = ub_plan_gap(a, b, enough);
    return d > 0.0 && v > 0.0 ? ub_dist(d, v) : ub_max(d, v);
}
static inline void ub_bound(UbShape *o)
{
    int i;
    o->bx = o->bz = o->br = 0.0;
    for (i = 0; i < o->n; ++i) { o->bx += o->x[i] / o->n; o->bz += o->z[i] / o->n; }
    for (i = 0; i < o->n; ++i) o->br = ub_max(o->br, ub_dist(o->x[i] - o->bx, o->z[i] - o->bz));
    o->br += o->r;
}
/* A quick first test: certainly at least `limit` between them? */
static inline int ub_apart(const UbShape *a, const UbShape *b, double limit)
{
    double dx = a->bx - b->bx, dz = a->bz - b->bz, r = limit + a->br + b->br;
    return r <= 0.0 || dx * dx + dz * dz >= r * r;
}
/* A box on the line that starts at (x, z) with the heading h */
static inline void ub_box(UbShape *o, double x, double z, double h, double s0, double s1, double t0, double t1, double y0, double y1, int tag)
{
    double c = cos(h * UB_RAD), s = sin(h * UB_RAD);
    const double S[4] = {s0, s1, s1, s0}, T[4] = {t0, t0, t1, t1};
    int i;
    o->n = 4; o->r = 0.0; o->y0 = y0; o->y1 = y1; o->tag = tag;
    for (i = 0; i < 4; ++i) { o->x[i] = x - S[i] * s - T[i] * c; o->z[i] = z + S[i] * c - T[i] * s; }
    ub_bound(o);
}
static inline void ub_disc(UbShape *o, double x, double z, double r, double y0, double y1, int tag)
{
    o->n = 1; o->x[0] = x; o->z[0] = z; o->r = r; o->y0 = y0; o->y1 = y1; o->tag = tag; o->bx = x; o->bz = z; o->br = r;
}
/* A circle round a whole set */
static inline void ub_round(const UbShape *a, int n, double *x, double *z, double *r)
{
    double x0 = 1e9, x1 = -1e9, z0 = 1e9, z1 = -1e9;
    int i;
    for (i = 0; i < n; ++i) { x0 = ub_min(x0, a[i].bx - a[i].br); x1 = ub_max(x1, a[i].bx + a[i].br); z0 = ub_min(z0, a[i].bz - a[i].br); z1 = ub_max(z1, a[i].bz + a[i].br); }
    *x = (x0 + x1) / 2.0; *z = (z0 + z1) / 2.0; *r = ub_dist(x1 - x0, z1 - z0) / 2.0;
}

/* ---- The aircraft, left side ------------------------------------------------------------------------------------------------------------- */
#define UB_AIRCRAFT 8
#define UB_REAR -999.0
enum { UB_STANDS, UB_ROLLS_IN, UB_NOT_OVER_ENGINES };
/* as it stands; everything it passes while it rolls straight in (90 m, all heights); as it stands, but the cab may not even pass over its engines */
static inline int ub_aircraft(UbShape *o, int how)
{
    static const struct { int n, tag; double y0, y1, rear, p[7][2]; } A[UB_AIRCRAFT] = {
        {7, UT_FUSELAGE, 1.8, 12.7, -30, {{0, UB_REAR}, {3.62, UB_REAR}, {3.62, 24.7}, {3.05, 29.1}, {2.0, 33.1}, {0.8, 35.3}, {0, 35.5}}},
        {4, UT_WING, 1.2, 5.85, -26, {{3.5, UB_REAR}, {3.5, 16.72}, {6.0, 14.32}, {6.0, UB_REAR}}},
        {4, UT_WING, 2.0, 6.15, -26, {{6.0, UB_REAR}, {6.0, 14.32}, {9.0, 11.78}, {9.0, UB_REAR}}},
        {4, UT_WING, 3.2, 6.60, -26, {{9.0, UB_REAR}, {9.0, 11.78}, {13.0, 8.48}, {13.0, UB_REAR}}},
        {4, UT_WING, 3.2, 7.30, -26, {{13.0, UB_REAR}, {13.0, 8.48}, {22.0, 1.78}, {22.0, UB_REAR}}},
        {5, UT_WING, 4.0, 9.0, -30, {{22.0, UB_REAR}, {22.0, 1.88}, {36.0, -8.5}, {39.95, -12.1}, {39.95, UB_REAR}}},
        {6, UT_ENGINE2, 1.3, 6.5, 5, {{12.88, UB_REAR}, {12.88, 12.0}, {13.5, 12.95}, {16.35, 12.95}, {16.92, 12.0}, {16.92, UB_REAR}}},
        {6, UT_ENGINE1, 2.1, 7.3, -4, {{23.78, UB_REAR}, {23.78, 4.1}, {24.3, 4.95}, {27.3, 4.95}, {27.82, 4.1}, {27.82, UB_REAR}}}};
    int i, j;
    memset(o, 0, UB_AIRCRAFT * sizeof *o);
    for (i = 0; i < UB_AIRCRAFT; ++i) {
        o[i].n = A[i].n; o[i].tag = A[i].tag;
        o[i].y0 = how == UB_ROLLS_IN ? 0.0 : A[i].y0;
        o[i].y1 = how == UB_ROLLS_IN || (how == UB_NOT_OVER_ENGINES && i > 4) ? 30.0 : A[i].y1;      /* the outer wing counts with the engines */
        for (j = 0; j < A[i].n; ++j) { o[i].x[j] = A[i].p[j][0]; o[i].z[j] = A[i].p[j][1] == UB_REAR ? (how == UB_ROLLS_IN ? -90.0 : A[i].rear) : A[i].p[j][1]; }
        ub_bound(o + i);
    }
    return UB_AIRCRAFT;
}

/* ---- Bridges of the airport: X-Plane's animated objects, apt.dat row 1500 ---------------------------------------------------------------- */
typedef struct {
    double x, z;                 /* tower */
    double h, len, cab;          /* parked: tunnel heading, tower to cab pivot, cab heading */
    int style, size;             /* 0 light, 1 light with glass, 2 dark, 3 dark with glass; 0..3, + 10 = the bridge of the second door */
    int fixed;                   /* 0 it moves (row 1500); 1 a fixed bridge of the scenery; 2 the same one level up, X-Plane's own A380 bridge */
} UbTower;
#define UB_TOWERS 16
#define UB_AB_FLOOR 4.0          /* floor at the tower */
#define UB_AB_CAB 2.80           /* cab pivot to the edge of the cab's floor */
static const double ub_ab_min[4] = {11, 14, 17, 20}, ub_ab_max[4] = {23, 29, 38, 47}, ub_ab_leg[4] = {3.0, 4.5, 6.0, 7.5},
    ub_ab_unit[4] = {8.1, 10.1, 12.1, 12.1};      /* by size: length; metres behind the cab pivot: legs, rear end of the air unit under the floor */
static inline double ub_ab_length(const UbTower *k) { int s = k->size % 10 & 3; return k->fixed ? k->len : ub_clamp(k->len, ub_ab_min[s], ub_ab_max[s]); }
typedef struct { double x, z, cab, floor; } UbDock;      /* where its cab pivot stands at a door, the cab's heading, its floor */
#define UB_AB_SHAPES 20
/* lift = how much higher it may stand than it should (openSAM: up to 0.4 m, X-Plane: unknown). Unlike ours all of it tilts with the tunnel, 6 degrees where that is short:
 * the heads of its legs and the rail on its roof lean back, its feet stand farther forward */
static inline int ub_ab_shapes(const UbTower *k, double h, double len, double cab, double floor_c, double lift, UbShape *o)
{
    double x = k->x - len * sin(h * UB_RAD), z = k->z + len * cos(h * UB_RAD), st = ub_ab_leg[k->size % 10 & 3], e = len - 1.2, f = floor_c;
    double f0 = k->fixed == 2 ? 2.0 * UB_AB_FLOOR : UB_AB_FLOOR;
    double fold = 0.055 * ub_clamp(ub_wrap(cab - h) - 3.0, 0.0, 32.0);        /* a folding wall comes out on its left when the cab turns that way: 1.5 m at 35 degrees */
#define UB_F(s) (f0 + (floor_c - f0) * (s) / len)
    double lean = ub_max((floor_c - f0) / (len - 1.3 + UB_AB_CAB * cos((cab - h) * UB_RAD)), 0.0), low = f - UB_AB_CAB * lean;      /* low: the floor at the cab pivot */
    double fl = UB_F(len - st), foot = len - st + fl * lean, unit = ub_max(len - ub_ab_unit[k->size % 10 & 3], 1.8), side = 3.9 * lean * sin((cab - h) * UB_RAD);
    double left = fold + ub_max(-side, 0.0), right = ub_max(side, 0.0);
    double hinge = f - 4.45 * lean, foot_s = len - (k->fixed == 2 ? 11.6 : 2.60 + 0.14 * (f - UB_AB_FLOOR) + sqrt(ub_max(49.0 - hinge * hinge, 0.0)));     /* its stairs, 7 m long; X-Plane's A380 bridge: 9.9 m */
    int n = 0, i;
    ub_disc(o + n++, k->x, k->z, 1.45, 0.0, f0 + 2.95, UT_TOWER);
    ub_box(o + n++, k->x, k->z, h, 0.0, 1.8, -1.2, 1.2, f0 - 0.6, UB_F(1.8) + 2.95 + lift, UT_TUNNEL);
    for (i = 0; i < 4; ++i) {
        double a = 1.8 + (e - 1.8) * i / 4.0, b = 1.8 + (e - 1.8) * (i + 1) / 4.0;
        ub_box(o + n++, k->x, k->z, h, a, b, -1.04, 1.04, ub_min(UB_F(a), UB_F(b)) - 0.65 - UB_AB_CAB * lean, ub_max(UB_F(a), UB_F(b)) + 2.95 + lift, UT_TUNNEL);
    }
    ub_box(o + n++, k->x, k->z, h, len - st - 0.22 - 3.74 * lean, len - st + 0.22, -1.39, 1.39, fl, fl + 3.74 + lift, UT_LEGS);
    ub_box(o + n++, k->x, k->z, h, len - st - 0.22, foot + 0.22, -1.39, 1.39, 0.0, fl, UT_LEGS);
    ub_disc(o + n++, k->x - foot * sin(h * UB_RAD), k->z + foot * cos(h * UB_RAD), 1.5, 0.0, 1.5, UT_LEGS);                /* wheels, whichever way they are steered */
    ub_disc(o + n++, x + 1.4 * lean * sin(h * UB_RAD), z - 1.4 * lean * cos(h * UB_RAD), 1.5 + 1.4 * lean, low - 1.25, f + 2.95 + lift, UT_CORE);
    ub_box(o + n++, k->x, k->z, h, len - 2.42 - 4.12 * lean, len - 1.58, 0.78, 1.62, f, f + 4.12 + lift, UT_RAIL);        /* round the way to its roof */
    ub_box(o + n++, k->x, k->z, h, len - 1.70, len, 1.0, 1.62, low - 0.5, f + 2.8 + lift, UT_LANDING);
    ub_box(o + n++, k->x, k->z, h, len - 1.72, len + 0.05, 1.4, 2.33, low - 0.25, f + 1.2 + lift, UT_LANDING);
    ub_box(o + n++, k->x, k->z, h, foot_s, len - 1.45, 1.55, 2.33, 0.0, f + 1.1 + lift, UT_STAIRS);                     /* down to the ground .. */
    ub_box(o + n++, k->x, k->z, h, len - 8.80, len - 7.30, 1.55, 2.33, UB_F(len - 8.8) - 0.3, f + 1.1 + lift, UT_STAIRS); /* .. or folded up */
    ub_box(o + n++, k->x, k->z, h, unit, len - st, -1.03, 1.03, UB_F(unit) - 2.0, fl - 0.3, UT_TUNNEL);
    ub_box(o + n++, k->x, k->z, h, len - st - 1.4, len - st + 1.0, -0.75, 0.75, fl - 2.75 - 2.8 * lean, fl - 0.3, UT_TUNNEL);
    ub_box(o + n++, x, z, cab, 0.0, 1.5, -1.45 - left, 1.45 + right, low - 0.2, f + 3.36 + ub_min(fold, 0.6) + lift, UT_CAB);
    ub_box(o + n++, x, z, cab, 1.5, 3.37, -1.68 - left, 1.68 + right, low - 0.1, f + 3.9 + lift, UT_CAB);
#undef UB_F
    return n;
}
/* Its pose with the cab pivot at `d`; 0 = out of reach */
static inline int ub_ab_dock(const UbTower *k, const UbDock *d, double *h, double *len)
{
    double dx = d->x - k->x, dz = d->z - k->z;
    int s = k->size % 10 & 3;
    *len = ub_dist(dx, dz); *h = atan2(-dx, dz) / UB_RAD;
    return *len >= ub_ab_min[s] - 0.5 && *len <= ub_ab_max[s] + 0.5 && *h > 30.0 && *h < 178.0;
}

/* ---- Our bridge: a380x_upper_bridge_{s,l}{0..3}.obj (tools/ground/make_upper_bridge.py has the same numbers) ------------------------------- */
#define UB_AXIS 1.30             /* the tunnel tilts about a line this far ahead of the tower's axis */
#define UB_REACH 2.75            /* cab pivot to the front edge of the cab's floor */
#define UB_LEG 1.85              /* legs behind the cab pivot */
#define UB_STAIRS 11.90          /* length of the stairs; their hinge: 0.50 behind the cab pivot, 1.90 to the right, 0.02 below the floor */
#define UB_ROLLER 0.12           /* radius of the rollers at their foot */
#define UB_WHEEL 0.46            /* drive wheels: radius .. */
#define UB_TRACK 0.62            /* .. and distance from the middle */
#define UB_SILL_DROP 0.10        /* the cab's floor stands this far below the door's sill: the leaf passes over it */
typedef struct { double section, min, max; } UbSize;
static const UbSize ub_sizes[2] = {{10.5, 13.1, 30.8}, {15.9, 18.5, 47.0}};      /* s, l: one section of the tunnel; shortest, longest (tower to cab pivot) */
enum { UB_FOLDED, UB_DOWN, UB_SWINGING };                                         /* its stairs; swinging = all they pass between the two */
typedef struct {
    double x, z;                 /* tower */
    double h, len, cab;          /* tunnel heading, tower to cab pivot seen from above, cab heading */
    double floor_t, floor_c;     /* floor at the tower, floor of the cab */
    int size, stairs;
} UbPose;
#define UB_STEPS 10
#define UB_SHAPES (19 + UB_STEPS)
static inline int ub_up_shapes(const UbPose *p, UbShape *o)
{
    double L = p->len, x = p->x - L * sin(p->h * UB_RAD), z = p->z + L * cos(p->h * UB_RAD), f = p->floor_c, q = ub_sizes[p->size].section, E = L - UB_AXIS;
    double lean = (p->floor_c - p->floor_t) / E, foot = L - UB_LEG + lean * f, m = UB_AXIS + (E - 0.70) / 2.0;
    int n = 0, i;
#define UB_F(s) (p->floor_t + lean * ub_max((s) - UB_AXIS, 0.0))
#define UB_TUNNEL(a, b, half, lo, hi) ub_box(o + n++, p->x, p->z, p->h, a, b, -(half), half, ub_min(UB_F(a), UB_F(b)) + (lo), ub_max(UB_F(a), UB_F(b)) + (hi), UT_TUNNEL)
    ub_disc(o + n++, p->x, p->z, 1.42, p->floor_t - 3.4, p->floor_t + 3.4, UT_TOWER);
    ub_box(o + n++, p->x, p->z, p->h, 0.0, 1.42, -1.22, 1.22, p->floor_t + 0.36, p->floor_t + 3.34, UT_TOWER);
    UB_TUNNEL(1.45, m - q / 2.0, 0.86, 0.48, 3.12);                                                /* inner section, as far as it is seen */
    UB_TUNNEL(m - q / 2.0, ub_max(L - 0.95 - q, m - q / 2.0 + 0.1), 0.94, 0.40, 3.16);               /* middle section, and the frame round its rear end */
    UB_TUNNEL(m - q / 2.0, m - q / 2.0 + 0.32, 0.99, 0.38, 3.18);
    for (i = 0; i < 3; ++i) UB_TUNNEL(ub_lerp(L - 0.95 - q, L - 0.95, i / 3.0), ub_lerp(L - 0.95 - q, L - 0.95, (i + 1) / 3.0), 1.04, 0.25, 3.38);
    UB_TUNNEL(L - 0.95 - q, L - 0.63 - q, 1.09, 0.20, 3.40);
    ub_box(o + n++, p->x, p->z, p->h, L - UB_LEG - 0.22, L - UB_LEG + 0.22, -1.42, 1.42, f - 1.7, UB_F(L - UB_LEG) + 3.80, UT_LEGS);      /* sleeves */
    ub_box(o + n++, p->x, p->z, p->h, L - 1.75, L - 0.90, -1.42, 1.42, f + 1.8, f + 3.74, UT_CORE);                                       /* its roof behind the drum */
    ub_box(o + n++, p->x, p->z, p->h, ub_min(foot, L - UB_LEG) - 0.18, ub_max(foot, L - UB_LEG) + 0.18, -1.36, 1.36, 0.9, f - 1.3, UT_LEGS);  /* columns */
    ub_box(o + n++, p->x, p->z, p->h, foot - 0.20, foot + 0.20, -1.44, 1.44, 0.8, 1.4, UT_LEGS);
    ub_disc(o + n++, p->x - foot * sin(p->h * UB_RAD), p->z + foot * cos(p->h * UB_RAD), 1.10, 0.0, 1.3, UT_LEGS);                        /* drive, any way it is turned */
    ub_disc(o + n++, x + 1.8 * lean * sin(p->h * UB_RAD), z - 1.8 * lean * cos(p->h * UB_RAD), 1.58 + 1.8 * fabs(lean), f - 0.24, f + 3.72, UT_CORE);      /* the drum leans with the tunnel */
    ub_box(o + n++, p->x, p->z, p->h, L - 0.74 - ub_max(3.1 * lean, 0.0), L + 0.74 - ub_min(3.1 * lean, 0.0), 0.95, 1.66, f - 0.24, f + 3.10, UT_LANDING);
    ub_box(o + n++, p->x, p->z, p->h, L - 0.62, L + 0.64, 1.5, 2.34, f - 0.30, f + 1.12, UT_LANDING);
    if (p->stairs == UB_FOLDED) ub_box(o + n++, p->x, p->z, p->h, L - 0.65 - UB_STAIRS, L - 0.5, 1.40, 2.40, f - 0.35, UB_F(L - UB_STAIRS) + 1.25, UT_STAIRS);
    else {
        double yh = f - 0.02, sa = ub_clamp((yh - UB_ROLLER) / UB_STAIRS, 0.0, 0.999), run = UB_STAIRS * sqrt(1.0 - sa * sa) + 0.15;
        double end = p->stairs == UB_DOWN ? run : UB_STAIRS + 0.15;
        for (i = 0; i < UB_STEPS; ++i) {
            double a = end * i / UB_STEPS, b = end * (i + 1) / UB_STEPS, tip = ub_min(a, UB_STAIRS);
            double lo = b <= run ? yh * (1.0 - b / run) : a >= run ? yh - sqrt(UB_STAIRS * UB_STAIRS - tip * tip) : 0.0;      /* beyond their foot: the circle it runs on */
            ub_box(o + n++, p->x, p->z, p->h, L - 0.5 - b, L - 0.5 - a, 1.42, 2.40, ub_max(lo - 0.2, 0.0),
                   p->stairs == UB_DOWN ? yh * (1.0 - a / run) + 1.25 : UB_F(L - UB_STAIRS) + 1.25, UT_STAIRS);
        }
    }
    ub_box(o + n++, x, z, p->cab, 0.0, 2.0, -1.58, 1.18, f - 0.14, f + 3.80, UT_CAB);            /* the turning cab */
    ub_box(o + n++, x, z, p->cab, 1.76, 3.55, -2.54, 0.84, f - 0.22, f + 3.10, UT_CAB);           /* its floor, the bay beside it and the folded canopy (0.6 m farther when it is on the skin) */
#undef UB_TUNNEL
#undef UB_F
    return n;
}
/* What the object moves with, in metres and degrees. Heights, the ground's too, above the ground at the tower: the object stands there with the
 * heading of the tunnel, level. ground_f = under the drive, ground_s = at the foot of the stairs; down 0 = stairs folded .. 1 = on the ground */
typedef struct { double floor, pitch, length, cab, legs, stairs, foot; } UbObject;      /* foot = tower to the middle between the drive wheels */
static inline void ub_object(const UbPose *q, double ground_f, double ground_s, double down, UbObject *v)
{
    double E = q->len - UB_AXIS, p = atan2(q->floor_c - q->floor_t, E), s = E / cos(p) - UB_LEG;
    double hinge = q->floor_c - 0.02 * cos(p) - 0.50 * sin(p), a = asin(ub_clamp((hinge - ground_s - UB_ROLLER) / UB_STAIRS, -0.999, 0.999));
    v->floor = q->floor_t; v->pitch = p / UB_RAD; v->length = UB_AXIS + E / cos(p); v->cab = ub_wrap(q->cab - q->h);
    v->legs = (q->floor_t + s * sin(p) - ground_f) / cos(p);
    v->stairs = (a - p) / UB_RAD * down;
    v->foot = UB_AXIS + s * cos(p) + v->legs * sin(p);
}
#define UB_STAIRS_FOOT 9.2       /* the foot of the stairs, on level ground: metres behind the cab pivot .. */
#define UB_STAIRS_SIDE 1.90      /* .. and to the right of the tunnel's middle */

/* ---- Plan and options -------------------------------------------------------------------------------------------------------------------- */
typedef struct {
    double m2z;                  /* z of the cab pivot of the airport's bridge at M2L: the door (18.72) + how far forward of it the bridge docks (0.60) */
    double lift;                 /* the airport's docked bridges may stand this much too high */
    double gap, over;            /* free room beside another bridge or a wall, and above or below it. Set by ub_choose() */
    double air;                  /* free room to the aircraft; only cab and fuselage at the door are left out */
    double taxi;                 /* the parked bridge to everything the aircraft passes while it rolls in. Set by ub_choose() */
    double ftmin, ftmax;         /* floor at our tower above the apron, tried in steps of 0.4 */
    double slope;                /* steepest tunnel */
    double align;                /* the last metres straight to the door */
    double cx, cz, floor_c;      /* docked: cab pivot, floor of the cab (sill - 0.10: 8.16 loaded .. 8.25 empty) */
    double hmin, hmax;           /* docked: tunnel heading */
    double amax, xmax;           /* parked: at most so many degrees aft of the docked heading; cab not farther left than this (the neighbour's wing) */
    int blind;                   /* 1: fixed lower bridges and walls of the scenery do not count. Set by ub_choose() */
    int who;                     /* who moves the airport's bridges: UB_ANYBODY .. */
} UbOpt;
enum { UB_ANYBODY, UB_OPENSAM, UB_XPLANE };          /* not known; openSAM; X-Plane alone */
static const UbOpt ub_std = {19.32, 0.25, 0.50, 0.25, 0.50, 5.0, 8.6, 10.2, 1.0 / 12.0, 2.0, 6.20, 14.02, 8.20, 84.0, 172.0, 100.0, 44.0, 0, UB_ANYBODY};
/* Why there is no upper bridge; the higher, the nearer to success */
enum { UB_OK, UB_NO_BRIDGE, UB_NO_REACH, UB_STEEP, UB_NO_DOCK, UB_NO_PARK, UB_NO_WAY };
static inline const char *ub_reason(int reason)      /* for a log */
{
    static const char *const text[] = {"found", "no jet bridge at this stand", "no tower within reach of the door", "the tunnel would be too steep", "no room at the door",
                                       "no room to park beside the other bridges", "no free way to the door"};
    return reason >= UB_OK && reason <= UB_NO_WAY ? text[reason] : "?";
}
enum { UB_PARKED = 1, UB_AT_M1L = 2, UB_AT_M2L = 4 };      /* where a bridge of the airport may be once they have been called; without UB_PARKED it surely leaves its place */
typedef struct {
    int reason, tower, size, style;              /* UB_OK or why not; index of the tower; 0 s, 1 l; the tower's style 0..3: size and style name the object */
    int tier;                                    /* 0: 0.5 m free, 1: 0.25 m free, 2: 0.25 m, but it goes through fixed things of the scenery */
    int after;                                   /* 1: its way is only free once the airport's bridges have left their parked places */
    int over;                                    /* 1: the cab passes over the front of an engine (floor 8.2, engine up to 6.5) */
    int stairs;                                  /* 1: let the stairs down when docked, 0: leave them folded (engine or bridge in the way) */
    int swing, turn;                             /* order of swinging and extending; cab turned early or late */
    double x, z, floor_t, floor_c;
    double h0, l0, c0, hw, lw, h1, l1, c1, h2, l2, c2;      /* heading, length, cab heading: parked, turning point, `align` before the door, docked */
    double s_air, s_dock, s_park, s_way;                    /* metres more than wanted: docked to aircraft / bridges, parked, on the way */
    double s_taxi;                                          /* metres between the parked bridge and an aircraft that taxies in */
    double cost;
    int why_a, why_b, why_k, role[UB_TOWERS];               /* in the way: our part, its part (ub_part), whose: - 1 aircraft, - 2 wall, else tower * 10 + state; what each bridge may do */
} UbPlan;

/* ---- The way ----------------------------------------------------------------------------------------------------------------------------- */
static inline UbPose ub_pose(const UbPlan *p, const UbOpt *o, double h, double l, double c)
{
    UbPose q;
    q.x = p->x; q.z = p->z; q.h = h; q.len = l; q.cab = h + ub_clamp(c - h, -88.0, 20.0);      /* as far as the cab can turn */
    q.floor_t = p->floor_t; q.size = p->size; q.stairs = UB_FOLDED;                            /* it never moves with its stairs down */
    q.floor_c = ub_max(p->floor_c, p->floor_t - (l - UB_AXIS) * o->slope);                       /* short = the cab stays higher, so that the tunnel is never too steep */
    return q;
}
/* v 0..1: from the parked place to the turning point (hw, lw) a little aft of the final line and forward to the point before the door; the parts
 * overlap, so nothing stops in between. 1..2: straight to the door */
static inline UbPose ub_path(const UbPlan *p, const UbOpt *o, double v)
{
    static const double A[3][4] = {{0.0, 0.72, 0.0, 0.72}, {0.0, 0.42, 0.22, 0.72}, {0.22, 0.72, 0.0, 0.42}};      /* swing from, to; extend from, to */
    if (v <= 1.0) {
        const double *t = A[p->swing];
        double f = ub_ramp(v, 0.60, 1.0);
        return ub_pose(p, o, p->h0 + (p->hw - p->h0) * ub_ramp(v, t[0], t[1]) + (p->h1 - p->hw) * f, p->l0 + (p->lw - p->l0) * ub_ramp(v, t[2], t[3]) + (p->l1 - p->lw) * f,
                       ub_lerp(p->c0, p->c1, p->turn ? ub_ramp(v, 0.62, 1.0) : ub_ramp(v, 0.25, 0.85)));
    } else {
        double dx = o->cx + o->align * (2.0 - ub_min(v, 2.0)) - p->x, dz = o->cz - p->z;
        return ub_pose(p, o, atan2(-dx, dz) / UB_RAD, ub_dist(dx, dz), p->c2);
    }
}
/* The bridge at u: 0 = parked, 1 = `align` metres before the door, 2 = at the door. In two short parts it stands and only its drive turns on the spot: to
 * where it sets off, and square to the fuselage before the last metres */
#define UB_SET_OFF 0.05          /* 0 .. 0.05 */
#define UB_LINE_UP 0.05          /* 0.95 .. 1 */
static inline double ub_moving(double u) { return u <= 1.0 ? ub_clamp((u - UB_SET_OFF) / (1.0 - UB_SET_OFF - UB_LINE_UP), 0.0, 1.0) : u; }
static inline UbPose ub_way(const UbPlan *p, const UbOpt *o, double u) { return ub_path(p, o, ub_moving(u)); }

/* The drive under the legs rolls without slipping, forwards or backwards, and turns on the spot where the way has a corner. All of it is a function of
 * the way, not of the time, so it is right at any frame rate, after a jump in time, and backwards. */
#define UB_NODES 1000            /* way = 2 i / UB_NODES */
typedef struct { float turn[UB_NODES + 1], left[UB_NODES + 1], right[UB_NODES + 1]; } UbDrive;      /* where it looks (heading), metres its wheels have rolled */
static inline void ub_foot(const UbPose *q, double *x, double *z)
{
    UbObject v;
    ub_object(q, 0.0, 0.0, 0.0, &v);
    *x = q->x - v.foot * sin(q->h * UB_RAD); *z = q->z + v.foot * cos(q->h * UB_RAD);
}
static inline void ub_drive(const UbPlan *p, const UbOpt *o, UbDrive *d)
{
    enum { OFF = (int)(UB_SET_OFF * UB_NODES / 2.0 + 0.5), LINE = UB_NODES / 2 - (int)(UB_LINE_UP * UB_NODES / 2.0 + 0.5), LAST = UB_NODES / 2 };
    double lo = 1e9, hi = -1e9, off = 0.0, x0 = 0.0, z0 = 0.0, best = 1e9, half = 0.0;
    int i, part;
    for (part = 0; part < 2; ++part) {               /* the two moving parts: along the way, or against it, whichever is nearer to where it looked last */
        int from = part ? LAST : OFF, to = part ? UB_NODES : LINE;
        double now = part ? d->turn[LINE] : p->h0;
        for (i = from; i <= to; ++i) {
            UbPose a = ub_way(p, o, 2.0 * (i > from ? i - 1 : i) / UB_NODES), b = ub_way(p, o, 2.0 * (i < to ? i + 1 : i) / UB_NODES);
            double xa, za, xb, zb, steer;
            ub_foot(&a, &xa, &za); ub_foot(&b, &xb, &zb);
            if (ub_dist(xb - xa, zb - za) > 1e-7) now += remainder(atan2(-(xb - xa), zb - za) / UB_RAD - now, 180.0);
            d->turn[i] = (float)now;
            if (part) continue;
            steer = now - ub_way(p, o, 2.0 * i / UB_NODES).h; lo = ub_min(lo, steer); hi = ub_max(hi, steer); if (i == from) off = steer;
        }
        if (part) break;
        for (i = -1; i <= 1; ++i) {                   /* the other end first is as good: little to turn before it sets off, and never far from the tunnel's line */
            double v = fabs(off + 180.0 * i) + ub_max(fabs(lo + 180.0 * i), fabs(hi + 180.0 * i));
            if (v < best - 1e-6) { best = v; half = 180.0 * i; }
        }
        for (i = from; i <= to; ++i) d->turn[i] += (float)half;
    }
    for (i = 0; i < OFF; ++i) d->turn[i] = (float)ub_lerp(p->h0, d->turn[OFF], (double)i / OFF);
    for (i = LINE + 1; i < LAST; ++i) d->turn[i] = (float)ub_lerp(d->turn[LINE], d->turn[LAST], (double)(i - LINE) / (LAST - LINE));
    d->left[0] = d->right[0] = 0.0f;
    for (i = 0; i <= UB_NODES; ++i) {
        UbPose q = ub_way(p, o, 2.0 * i / UB_NODES);
        double x, z, mean, roll, spin;
        ub_foot(&q, &x, &z);
        if (i) {
            mean = (d->turn[i] + d->turn[i - 1]) / 2.0 * UB_RAD; spin = (d->turn[i] - d->turn[i - 1]) * UB_RAD * UB_TRACK;
            roll = (z - z0) * cos(mean) - (x - x0) * sin(mean);
            d->left[i] = (float)(d->left[i - 1] + roll + spin); d->right[i] = (float)(d->right[i - 1] + roll - spin);
        }
        x0 = x; z0 = z;
    }
}
/* *turn = heading of the drive; *left, *right = metres its wheels have rolled since the parked place */
static inline void ub_wheels(const UbDrive *d, double way, double *turn, double *left, double *right)
{
    double n = ub_clamp(way, 0.0, 2.0) * UB_NODES / 2.0;
    int i = n < UB_NODES - 1 ? (int)n : UB_NODES - 1;
    n -= i;
    *turn = ub_lerp(d->turn[i], d->turn[i + 1], n); *left = ub_lerp(d->left[i], d->left[i + 1], n); *right = ub_lerp(d->right[i], d->right[i + 1], n);
}

/* ---- The time ---------------------------------------------------------------------------------------------------------------------------- */
/* The drive turns, the cab runs to the point before the door at an even speed (so that it takes about 25 s, but never more than 1 m/s), slower round corners
 * where the drive needs its time to turn; the drive turns again, the last metres go slowly, then the canopy comes to the skin. To leave, let the seconds run
 * backwards from `all` to 0. */
#define UB_TURN_RATE 20.0        /* degrees a second: the drive .. */
#define UB_CAB_RATE 6.0          /* .. and the cab */
#define UB_ACCEL 0.35            /* metres a second, each second */
#define UB_LAST_S 8.0
#define UB_CANOPY_S 5.0
enum { UB_FIRST = (int)(UB_SET_OFF * UB_NODES / 2.0 + 0.5), UB_SAMPLES = UB_NODES / 2 - (int)(UB_LINE_UP * UB_NODES / 2.0 + 0.5) - UB_FIRST };      /* nodes of UbDrive under way */
typedef struct {
    double run[UB_SAMPLES + 1], speed;      /* seconds under way at ub_path(i / UB_SAMPLES); metres a second */
    double off, line, door, all;            /* seconds at which it sets off, stands before the door, stands at the door, has its canopy on the skin */
} UbTimes;
static inline double ub_schedule(const UbPlan *p, const UbOpt *o, UbTimes *t)      /* returns t->door */
{
    UbDrive d;
    double ds[UB_SAMPLES + 1], turn[UB_SAMPLES + 1], v[UB_SAMPLES + 1], x0 = 0.0, z0 = 0.0, fx0 = 0.0, fz0 = 0.0, c0 = 0.0, way = 0.0;
    int i;
    ub_drive(p, o, &d);
    for (i = 0; i <= UB_SAMPLES; ++i) {
        UbPose q = ub_path(p, o, (double)i / UB_SAMPLES);
        double x = q.x - q.len * sin(q.h * UB_RAD), z = q.z + q.len * cos(q.h * UB_RAD), fx, fz;
        ub_foot(&q, &fx, &fz);
        if (i) {
            ds[i] = ub_max(ub_dist(x - x0, z - z0), ub_dist(fx - fx0, fz - fz0)); way += ds[i];
            turn[i] = ub_max(fabs((double)d.turn[UB_FIRST + i] - d.turn[UB_FIRST + i - 1]) / UB_TURN_RATE, fabs(q.cab - c0) / UB_CAB_RATE);
        }
        x0 = x; z0 = z; fx0 = fx; fz0 = fz; c0 = q.cab;
    }
    t->speed = ub_clamp(way / 25.0, 0.5, 1.0);
    /* the speed at each place: what the turning allows, and no harder start or stop than UB_ACCEL before and after it */
    v[0] = v[UB_SAMPLES] = 0.0;
    for (i = 1; i < UB_SAMPLES; ++i) v[i] = ub_min(t->speed, ub_min(ds[i] / ub_max(turn[i], 1e-9), ds[i + 1] / ub_max(turn[i + 1], 1e-9)));
    for (i = 1; i < UB_SAMPLES; ++i) v[i] = ub_min(v[i], sqrt(v[i - 1] * v[i - 1] + 2.0 * UB_ACCEL * ds[i]));
    for (i = UB_SAMPLES - 1; i > 0; --i) v[i] = ub_min(v[i], sqrt(v[i + 1] * v[i + 1] + 2.0 * UB_ACCEL * ds[i + 1]));
    t->run[0] = 0.0;
    for (i = 1; i <= UB_SAMPLES; ++i) t->run[i] = t->run[i - 1] + ub_max(turn[i], ds[i] / ub_max((v[i - 1] + v[i]) / 2.0, sqrt(UB_ACCEL * ds[i]) / 2.0 + 1e-9));
    t->off = fabs((double)d.turn[UB_FIRST] - d.turn[0]) / UB_TURN_RATE;
    t->line = t->off + t->run[UB_SAMPLES];
    t->door = t->line + fabs((double)d.turn[UB_NODES / 2] - d.turn[UB_FIRST + UB_SAMPLES]) / UB_TURN_RATE + UB_LAST_S;
    t->all = t->door + UB_CANOPY_S;
    return t->door;
}
/* u after `sec` seconds */
static inline double ub_progress(const UbTimes *t, double sec)
{
    double r = sec - t->off, stands = t->door - UB_LAST_S;
    int lo = 0, hi = UB_SAMPLES;
    if (sec <= 0.0) return 0.0;
    if (r <= 0.0) return UB_SET_OFF * ub_smooth(sec / t->off);
    if (sec >= stands) return 1.0 + ub_smooth((sec - stands) / UB_LAST_S);
    if (sec >= t->line) return 1.0 - UB_LINE_UP + UB_LINE_UP * ub_smooth((sec - t->line) / (stands - t->line));
    while (hi - lo > 1) { int m = (lo + hi) / 2; if (t->run[m] <= r) lo = m; else hi = m; }
    r = t->run[hi] > t->run[lo] ? ub_clamp((r - t->run[lo]) / (t->run[hi] - t->run[lo]), 0.0, 1.0) : 1.0;
    return UB_SET_OFF + (1.0 - UB_SET_OFF - UB_LINE_UP) * (lo + r) / UB_SAMPLES;
}
/* and its canopy: 0 folded .. 1 on the skin */
static inline double ub_canopy(const UbTimes *t, double sec) { return ub_clamp((sec - t->door) / UB_CANOPY_S, 0.0, 1.0); }

/* ---- What the airport's bridges may do ----------------------------------------------------------------------------------------------------- */
static inline void ub_docks(const UbOpt *o, UbDock *d)
{
    d[0].x = 3.052 + UB_AB_CAB * sin(98.9 * UB_RAD); d[0].z = 28.92 - UB_AB_CAB * cos(98.9 * UB_RAD); d[0].cab = 98.9; d[0].floor = 5.15;      /* M1L */
    d[1].x = 3.579 + UB_AB_CAB; d[1].z = o->m2z; d[1].cab = 90.0; d[1].floor = 5.30;                                                            /* M2L */
}
/* Several bridges may start at one tower: LTFM has two at each, for aircraft on either side of it, and a fixed one may stand where a moving one does. This is the one
 * that stands for the tower: one that moves, the first of them */
static inline int ub_same(const UbTower *k, int n, int i)
{
    int j, one = i;
    for (j = 0; j < n && k[i].fixed != 2; ++j)
        if (k[j].fixed != 2 && ub_dist(k[j].x - k[i].x, k[j].z - k[i].z) < 1.0 && (k[j].fixed < k[one].fixed || (k[j].fixed == k[one].fixed && j < one))) one = j;
    return one;
}
/* A bridge for one door: tunnel heading and length there. How far may the tunnel turn from where it parks, the cab from the tunnel, how much longer than its size says? */
typedef struct { double lo, hi, cab_lo, cab_hi, more; } UbLimits;
static inline int ub_reaches(const UbTower *k, double x, double z, const UbLimits *m)
{
    double dx = x - k->x, dz = z - k->z, h = atan2(-dx, dz) / UB_RAD, l = ub_dist(dx, dz), turn = ub_wrap(h - k->h), cab = ub_wrap(90.0 - h);
    int s = k->size % 10 & 3;
    return !k->fixed && k->x > -1.0 && turn >= m->lo && turn <= m->hi && cab >= m->cab_lo && cab <= m->cab_hi && l >= ub_ab_min[s] - ub_min(m->more, 0.5) && l <= ub_ab_max[s] + m->more;
}
/* Do the lines a-b and c-d cross, a tenth longer at each end? */
static inline int ub_cross(const double *a, const double *b, const double *c, const double *d)
{
    double ux = b[0] - a[0], uz = b[1] - a[1], vx = d[0] - c[0], vz = d[1] - c[1], wx = c[0] - a[0], wz = c[1] - a[1], area = ux * vz - uz * vx, i, j;
    if (fabs(area) < 0.2) return 0;
    i = (wx * vz - wz * vx) / area; j = (wx * uz - wz * ux) / area;
    return i >= -0.1 && i <= 1.1 && j >= -0.1 && j <= 1.1;
}
/* openSAM's choice: of the bridges that reach a door the two that stand farthest forward, of two side by side the nearer one; changed over where their tunnels would cross;
 * without one whose tunnel, 3 m wide, would touch the next bridge where that is parked. go[door] = its index, -1 = none. shift: the aircraft stands so much farther left, forward.
 * It looks 60 m east, west, north and south of the aircraft, whichever way that points: what is farther away than `sight` is left out here */
#define UB_SIGHT 60.0            /* nearer than this it sees every bridge, .. */
#define UB_SIGHT_MOST 84.9       /* .. farther than this none */
static inline void ub_opensam_seen(const UbTower *k, int n, const UbDock *d, double shift_x, double shift_z, double sight, int *go)
{
    static const UbLimits lim = {-90.0, 45.0, -90.0, 70.0, 0.0};
    const double at[2][2] = {{3.052 + UB_AB_CAB + shift_x, 28.93 + shift_z}, {d[1].x + shift_x, d[1].z + shift_z}};      /* its cabs stand square to the aircraft */
    double from[UB_TOWERS][2], to[UB_TOWERS][2];
    int c[UB_TOWERS], m = 0, pass, i, j, e, door = 0;
    go[0] = go[1] = -1;
    if (n > UB_TOWERS) n = UB_TOWERS;
    for (pass = 0; pass < 2; ++pass) for (i = 0; i < n; ++i) {
        double h = ub_wrap(k[i].h);
        if ((h >= -130.0 && h <= 20.0) || ub_dist(k[i].x - shift_x, k[i].z - UB_REF_Z - shift_z) > sight) continue;
        if (!ub_reaches(k + i, at[pass][0], at[pass][1], &lim) || (pass && ub_reaches(k + i, at[0][0], at[0][1], &lim))) continue;
        for (j = 0; j < m && (k[c[j]].z > k[i].z + 0.5 || (k[c[j]].z >= k[i].z - 0.5 && k[c[j]].x <= k[i].x)); ++j) {}
        for (e = m++; e > j; --e) c[e] = c[e - 1];
        c[j] = i; from[i][0] = k[i].x; from[i][1] = k[i].z;
        to[i][0] = k[i].x - ub_ab_length(k + i) * sin(h * UB_RAD); to[i][1] = k[i].z + ub_ab_length(k + i) * cos(h * UB_RAD);      /* where it parks */
    }
    if (m > 1 && ub_cross(from[c[0]], at[0], from[c[1]], at[1])) { i = c[0]; c[0] = c[1]; c[1] = i; }
    for (i = 0; i < m && i < 4 && door < 2; ++i) {
        const double *f = from[c[i]], *t = at[door], l = ub_dist(t[0] - f[0], t[1] - f[1]), sx = -1.5 * (t[1] - f[1]) / l, sz = 1.5 * (t[0] - f[0]) / l;
        int touches = 0;
        if (!ub_reaches(k + c[i], t[0], t[1], &lim)) continue;
        for (j = i + 1; j < m && j < 4; ++j) if (ub_reaches(k + c[j], t[0], t[1], &lim)) {
            const double *g = from[c[j]], *p = to[c[j]], q = ub_dist(p[0] - g[0], p[1] - g[1]), rx = -1.5 * (p[1] - g[1]) / q, rz = 1.5 * (p[0] - g[0]) / q;
            const double b[4][2] = {{g[0] + rx, g[1] + rz}, {p[0] + rx, p[1] + rz}, {g[0] - rx, g[1] - rz}, {p[0] - rx, p[1] - rz}};
            for (e = -1; e < 2; e += 2) {
                const double a0[2] = {f[0] + e * sx, f[1] + e * sz}, a1[2] = {t[0] + e * sx, t[1] + e * sz};
                touches |= ub_cross(a0, a1, b[0], b[1]) || ub_cross(a0, a1, b[0], b[2]) || ub_cross(a0, a1, b[1], b[3]);
            }
        }
        if (!touches) go[door++] = c[i];
    }
}
static inline void ub_opensam(const UbTower *k, int n, const UbDock *d, double shift_x, double shift_z, int *go) { ub_opensam_seen(k, n, d, shift_x, shift_z, UB_SIGHT_MOST, go); }
/* What each bridge does once they are called. openSAM: as above, also with the aircraft half a metre beside its place, also if it does not see the far ones. X-Plane alone: each serves only the door
 * it was made for (size below 10: the first); of two for one door nobody knows which it takes, nor what it does at the limits of their joints */
static inline void ub_roles(const UbTower *k, int n, const UbDock *d, int who, int *role)
{
    static const double beside[5][2] = {{0.0, 0.0}, {0.5, 0.0}, {-0.5, 0.0}, {0.0, 0.5}, {0.0, -0.5}};
    static const UbLimits most = {-55.0, 45.0, -95.0, 35.0, 3.0}, sure = {-45.0, 35.0, -90.0, 30.0, 2.0};
    int i, j, go[2], can[2] = {0, 0};
    if (n > UB_TOWERS) n = UB_TOWERS;
    for (i = 0; i < n; ++i) role[i] = k[i].fixed ? UB_PARKED : 0;
    if (who != UB_XPLANE) for (j = 0; j < 10; ++j) {
        ub_opensam_seen(k, n, d, beside[j % 5][0], beside[j % 5][1], j < 5 ? UB_SIGHT_MOST : UB_SIGHT, go);
        for (i = 0; i < n; ++i) role[i] |= i == go[0] ? UB_AT_M1L : i == go[1] ? UB_AT_M2L : UB_PARKED;
    }
    if (who == UB_OPENSAM) return;
    for (i = 0; i < n; ++i) can[k[i].size >= 10] += ub_reaches(k + i, d[k[i].size >= 10].x, d[k[i].size >= 10].z, &most);
    for (i = 0; i < n; ++i) {
        const UbDock *e = d + (k[i].size >= 10);
        int may = ub_reaches(k + i, e->x, e->z, &most);
        if (may) role[i] |= k[i].size >= 10 ? UB_AT_M2L : UB_AT_M1L;
        if (!may || can[k[i].size >= 10] > 1 || !ub_reaches(k + i, e->x, e->z, &sure)) role[i] |= UB_PARKED;
    }
}
/* A bridge of the airport on its way: v 0 = parked .. 1 = at the door. Its real way is not known; line 0: all joints together, 1: the cab on a straight line */
static inline int ub_ab_way(const UbTower *k, const UbDock *d, double v, int line, double lift, UbShape *o)
{
    double h, l, h0 = k->h, h1, l1, len = ub_ab_length(k);
    ub_ab_dock(k, d, &h1, &l1);
    if (line) {
        double x = ub_lerp(-len * sin(h0 * UB_RAD), d->x - k->x, v), z = ub_lerp(len * cos(h0 * UB_RAD), d->z - k->z, v);
        h = atan2(-x, z) / UB_RAD; l = ub_dist(x, z);
    } else { h = h0 + ub_wrap(h1 - h0) * v; l = ub_lerp(len, l1, v); }
    return ub_ab_shapes(k, h, l, k->cab + ub_wrap(d->cab - k->cab) * v, ub_lerp(UB_AB_FLOOR, d->floor, v), lift * v, o);
}
typedef struct { UbShape s[UB_AB_SHAPES]; int n, tower, at, state; double cx, cz, cr; } UbState;      /* a bridge where it parks or stands at a door; at: ub_same() */
#define UB_STATES (UB_TOWERS * 3)
static inline int ub_states(const UbTower *k, int n, const UbDock *d, const int *role, const UbOpt *o, UbState *s)
{
    int i, j, m = 0;
    for (i = 0; i < n; ++i) if (!(o->blind && k[i].fixed == 1)) {
        s[m].tower = i; s[m].at = ub_same(k, n, i); s[m].state = UB_PARKED;
        s[m].n = ub_ab_shapes(k + i, k[i].h, ub_ab_length(k + i), k[i].cab, k[i].fixed == 2 ? 2.0 * UB_AB_FLOOR : UB_AB_FLOOR, 0.0, s[m].s);
        for (++m, j = 0; j < 2; ++j) if (role[i] & (j ? UB_AT_M2L : UB_AT_M1L)) {
            s[m].tower = i; s[m].at = s[m - 1].at; s[m].state = j ? UB_AT_M2L : UB_AT_M1L;
            s[m].n = ub_ab_way(k + i, d + j, 1.0, 0, o->lift, s[m].s); ++m;
        }
    }
    for (i = 0; i < m; ++i) ub_round(s[i].s, s[i].n, &s[i].cx, &s[i].cz, &s[i].cr);
    return m;
}

/* ---- Slack: free room less the room wanted ------------------------------------------------------------------------------------------------- */
/* Two shapes are clear of each other if there is room beside OR above. Any value from `limit` up only means: at least that much */
static inline double ub_slack(const UbShape *a, const UbShape *b, double gap, double over, double limit)
{
    double v = ub_height_gap(a, b) - over;
    return v >= limit ? v : ub_max(ub_plan_gap(a, b, limit + gap) - gap, v);
}
/* Ours against one of the airport's bridges; own: it stands at our tower. Our tower is left out there and beside the next tower. The thin rail on the
 * roof of the airport's cab may end in the underside of our tunnel: no tunnel can pass over it everywhere */
static inline double ub_state_slack(const UbShape *a, int n, const UbState *st, int own, const UbOpt *o, double limit, int *wa, int *wb)
{
    int i, j;
    for (i = 0; i < n; ++i) for (j = 0; j < st->n; ++j) {
        double g;
        if (ub_apart(a + i, st->s + j, limit + o->gap) || (a[i].tag == UT_TOWER && (own || j == 0)) || (a[i].tag == UT_TUNNEL && st->s[j].tag == UT_RAIL)) continue;
        g = ub_slack(a + i, st->s + j, o->gap, o->over, limit);
        if (g < limit) { limit = g; *wa = a[i].tag; *wb = st->s[j].tag; }
    }
    return limit;
}
/* One pose of ours against the whole way of the airport's bridges, on both kinds of way, looked at in `steps` places: 1 = never in their way */
#define UB_THEIRS 12             /* while the search looks at many places .. */
#define UB_THEIRS_FINE 120       /* .. and at the one it takes: their cabs go at most 0.2 m from one to the next */
static inline int ub_clear_of_ways(const UbShape *a, int na, const UbTower *k, int n, const UbDock *d, const int *role, int own, const UbOpt *o, int steps)
{
    UbState s;
    double x, z, r;
    int i, j, v, line, at, wa, wb;
    ub_round(a, na, &x, &z, &r);
    for (i = 0; i < n; ++i) for (at = ub_same(k, n, i), j = 0; j < 2; ++j) if (role[i] & (j ? UB_AT_M2L : UB_AT_M1L)) for (line = 0; line < 2; ++line) for (v = 0; v <= steps; ++v) {
        s.n = ub_ab_way(k + i, d + j, (double)v / steps, line, o->lift, s.s);
        ub_round(s.s, s.n, &s.cx, &s.cz, &s.cr);
        if (ub_dist(x - s.cx, z - s.cz) - r - s.cr < o->gap && ub_state_slack(a, na, &s, at == own, o, 0.0, &wa, &wb) < 0.0) return 0;
    }
    return 1;
}
/* Ours against walls and fixed bridges of the scenery. Our tower stands where the airport's stands, it does not count */
static inline double ub_wall_slack(const UbShape *a, int n, const UbShape *q, int nq, const UbOpt *o, double limit, int *wa, int *wb)
{
    int i, j;
    for (i = 0; i < n; ++i) if (a[i].tag != UT_TOWER) for (j = 0; j < nq; ++j) {
        double g;
        if (ub_apart(a + i, q + j, limit + o->gap)) continue;
        g = ub_slack(a + i, q + j, o->gap, o->over, limit);
        if (g < limit) { limit = g; *wa = a[i].tag; *wb = q[j].tag; }
    }
    return limit;
}
/* Metres by which ours stands in walls and fixed lower bridges of the scenery; 0 = in none */
static inline double ub_depth(const UbShape *a, int na, const UbTower *k, int n, int own, const UbShape *wall, int nw, const UbOpt *o)
{
    UbOpt bare = *o;
    UbState s;
    double w;
    int i, x, y;
    bare.gap = bare.over = 0.0;
    w = ub_wall_slack(a, na, wall, nw, &bare, 0.0, &x, &y);
    for (i = 0; i < n; ++i) if (k[i].fixed == 1) {
        s.n = ub_ab_shapes(k + i, k[i].h, k[i].len, k[i].cab, UB_AB_FLOOR, 0.0, s.s);
        w = ub_state_slack(a, na, &s, ub_same(k, n, i) == own, &bare, w, &x, &y);
    }
    return -w;
}
/* Ours against the aircraft, in space. docking: the cab may come to the fuselage */
static inline double ub_air_slack(const UbShape *a, int n, const UbShape *ac, double want, int docking, double limit, int *wa, int *wb)
{
    int i, j;
    for (i = 0; i < n; ++i) for (j = 0; j < UB_AIRCRAFT; ++j) {
        double g;
        if (ub_apart(a + i, ac + j, limit + want) || (docking && ac[j].tag == UT_FUSELAGE && (a[i].tag == UT_CAB || a[i].tag == UT_CORE || a[i].tag == UT_LANDING))) continue;
        g = ub_shape_gap(a + i, ac + j, limit + want) - want;
        if (g < limit) { limit = g; *wa = a[i].tag; *wb = ac[j].tag; }
    }
    return limit;
}
/* What stands round our bridge: the airport's bridges in every place they may have, walls, the aircraft */
typedef struct { const UbState *st; int m; const UbShape *wall; int nw; const UbShape *air; } UbRound;
/* The smallest slack in one place of the way; docking: the cab may come to the fuselage */
static inline double ub_place_slack(const UbPose *q, const UbPlan *p, const UbOpt *o, const UbRound *r, int docking, double w, int *wa, int *wb, int *wk)
{
    UbShape a[UB_SHAPES];
    double v, cx, cz, cr;
    int j, x = 0, y = 0, na = ub_up_shapes(q, a);
    ub_round(a, na, &cx, &cz, &cr);
    v = ub_air_slack(a, na, r->air, o->air, docking, w, &x, &y);
    if (v < w) { w = v; *wa = x; *wb = y; *wk = -1; }
    if (r->nw && w >= 0.0) { v = ub_wall_slack(a, na, r->wall, r->nw, o, w, &x, &y); if (v < w) { w = v; *wa = x; *wb = y; *wk = -2; } }
    for (j = 0; j < r->m && w >= 0.0; ++j) {
        const UbState *s = r->st + j;
        if (p->after && s->state == UB_PARKED && !(p->role[s->tower] & UB_PARKED)) continue;      /* it has left this place by then */
        if (ub_dist(cx - s->cx, cz - s->cz) - cr - s->cr - o->gap >= w) continue;
        v = ub_state_slack(a, na, s, s->at == p->tower, o, w, &x, &y);
        if (v < w) { w = v; *wa = x; *wb = y; *wk = s->tower * 10 + s->state; }
    }
    return w;
}
#define UB_CHECKS 40             /* so many places on the way are looked at while the search tries many ways */
/* The smallest slack on the way between v0 and v1 (ub_path), from the door backwards, every fourth place first; stops as soon as it is negative */
static inline double ub_way_slack(const UbPlan *p, const UbOpt *o, const UbRound *r, double v0, double v1, int *wa, int *wb, int *wk)
{
    double w = 1e9;
    int pass, i;
    for (pass = 0; pass < 2; ++pass) for (i = UB_CHECKS; i >= 0 && w >= 0.0; --i) {
        double v = 2.0 * i / UB_CHECKS;
        UbPose q;
        if ((i % 4 == 0) == pass || v < v0 - 1e-9 || v > v1 + 1e-9) continue;
        q = ub_path(p, o, v); w = ub_place_slack(&q, p, o, r, v > 0.95, w, wa, wb, wk);
    }
    return w;
}
/* The one it takes is looked at once more from end to end: no part of the bridge moves farther than this from one place to the next */
#define UB_FINE 0.10
static inline double ub_step(const UbPlan *p, const UbOpt *o, double v, UbPose *q)      /* from *q at v to the place before it: returns that v, 0 = parked */
{
    double x = q->x - q->len * sin(q->h * UB_RAD), z = q->z + q->len * cos(q->h * UB_RAD), dv = 0.02;
    UbPose n;
    for (;; dv /= 2.0) {
        n = ub_path(p, o, ub_max(v - dv, 0.0));
        if (dv < 1e-4 || ub_dist(n.x - n.len * sin(n.h * UB_RAD) - x, n.z + n.len * cos(n.h * UB_RAD) - z) + 4.4 * UB_RAD * fabs(n.cab - q->cab) <= UB_FINE) break;      /* 4.4 m: from its pivot to the corner of the cab */
    }
    *q = n;
    return ub_max(v - dv, 0.0);
}
static inline double ub_way_fine(const UbPlan *p, const UbOpt *o, const UbRound *r, int *wa, int *wb, int *wk)
{
    double v = 2.0, w = 1e9;
    UbPose q = ub_path(p, o, v);
    for (;;) {
        w = ub_place_slack(&q, p, o, r, v > 0.95, w, wa, wb, wk);
        if (w < 0.0 || v <= 0.0) return w;
        v = ub_step(p, o, v, &q);
    }
}

/* ---- The search -------------------------------------------------------------------------------------------------------------------------------- */
#define UB_HEADS 20              /* parked places: headings .. */
#define UB_HEAD_STEP 5.0         /* .. so many degrees apart, from the docked one aft .. */
#define UB_PLACES (UB_HEADS * 3) /* .. with three lengths, 3 m apart */
#define UB_BENDS 12              /* turning points: 3 headings x 2 lengths x cab early / late .. */
#define UB_BEST 4                /* .. of which so many are tried with each parked place */
#define UB_CANDS (UB_TOWERS * 2 * 3)
static inline void ub_bend(UbPlan *p, int b)
{
    p->hw = p->h1 + 2.5 * (b / 4); p->lw = ub_max(p->l1 - ((b >> 1 & 1) ? 5.0 : 2.5), ub_sizes[p->size].min); p->turn = b & 1;
}
/* About 0.3 MB of the caller's memory */
typedef struct {
    UbState st[UB_STATES];
    UbShape ac[UB_AIRCRAFT], sweep[UB_AIRCRAFT], tall[UB_AIRCRAFT];
    UbPlan cand[UB_CANDS];
    signed char place[UB_CANDS][UB_PLACES];
    float park[UB_CANDS][UB_PLACES][2];
} UbWork;
/* What keeps it from the door, as good as the search came to it */
static inline void ub_fail(UbPlan *best, int reason) { if (best->reason < reason) best->reason = reason; }

/* Which tower, which pose, which way, with one set of options. The candidates are sorted by cost, the first one with a free way is taken. Three rounds: 0 nothing
 * in the way at all, 1 only after the airport's bridges have left their parked places, 2 the cab passes over the front of an engine.
 * keep: not 0 = our bridge stands there already, only the way from its parked place is looked for */
static inline int ub_plan(const UbTower *k, int n, const UbShape *wall, int nw, const UbOpt *o, const UbPlan *keep, UbWork *w, UbPlan *best)
{
    UbShape a[UB_SHAPES];
    UbDock d[2];
    UbPlan p;
    UbState *st = w->st;
    UbRound all;
    int i, j, e, na, x = 0, y = 0, z = 0, nc = 0, round, b, most = keep ? UB_BENDS : UB_BEST;
    memset(&p, 0, sizeof p); memset(best, 0, sizeof *best);
    if (n > UB_TOWERS) n = UB_TOWERS;
    best->reason = n > 0 ? UB_NO_REACH : UB_NO_BRIDGE; best->tower = -1;
    if (n <= 0) return best->reason;
    ub_docks(o, d); ub_roles(k, n, d, o->who, p.role); memcpy(best->role, p.role, sizeof p.role);
    ub_aircraft(w->ac, UB_STANDS); ub_aircraft(w->sweep, UB_ROLLS_IN); ub_aircraft(w->tall, UB_NOT_OVER_ENGINES);
    all.st = st; all.m = ub_states(k, n, d, p.role, o, st); all.wall = wall; all.nw = o->blind ? 0 : nw; all.air = w->ac;
    /* 1. docked: every tower, both lengths, up to three floors */
    for (i = 0; i < n; ++i) for (e = 0; e < 2; ++e) {
        double dx, dz, ft, top = keep ? keep->floor_t : o->ftmax;
        int found = 0;
        if (keep ? i != keep->tower || e != keep->size : k[i].x < 10.0 || k[i].fixed == 2 || (o->blind && k[i].fixed) || ub_same(k, n, i) != i) continue;
        p.tower = i; p.x = keep ? keep->x : k[i].x; p.z = keep ? keep->z : k[i].z; p.size = e; p.style = keep ? keep->style : k[i].style & 3; p.c2 = p.c1 = 90.0; p.floor_c = o->floor_c;
        dx = o->cx - p.x; dz = o->cz - p.z; p.l2 = ub_dist(dx, dz); p.h2 = atan2(-dx, dz) / UB_RAD;
        dx += o->align; p.l1 = ub_dist(dx, dz); p.h1 = atan2(-dx, dz) / UB_RAD;
        if (p.l1 < ub_sizes[e].min || p.l2 > ub_sizes[e].max || p.h2 < o->hmin || p.h2 > o->hmax) continue;
        ub_fail(best, UB_STEEP);
        for (ft = keep ? top : o->ftmin; ft <= top + 0.001 && found < 3 && ft - o->floor_c <= (p.l2 - UB_AXIS) * o->slope; ft += 0.4) {
            double any = -1.0, dock = -1.0, air = -1.0;
            int wa = 0, wb = 0, wk = -1;
            UbPose q;
            ub_fail(best, UB_NO_DOCK);
            p.floor_t = ft; q = ub_pose(&p, o, p.h2, p.l2, p.c2);
            for (p.stairs = 1; p.stairs >= 0; --p.stairs) {
                q.stairs = p.stairs ? UB_SWINGING : UB_FOLDED; na = ub_up_shapes(&q, a); wk = -1;
                air = ub_air_slack(a, na, w->ac, o->air, 1, 1e9, &wa, &wb); any = dock = 1e9;
                for (j = 0; j < all.m && air >= 0.0; ++j) {
                    double g = ub_state_slack(a, na, st + j, st[j].at == i, o, 1e9, &x, &y);
                    any = ub_min(any, g);
                    if (!(st[j].state == UB_PARKED && !(p.role[st[j].tower] & UB_PARKED)) && g < dock) { dock = g; wa = x; wb = y; wk = st[j].tower * 10 + st[j].state; }
                }
                if (air >= 0.0 && dock >= 0.0) { double g = ub_wall_slack(a, na, wall, all.nw, o, dock, &x, &y); if (g < dock) { dock = g; wa = x; wb = y; wk = -2; } }
                if (air >= 0.0 && dock >= 0.0) break;
            }
            if (air < 0.0 || dock < 0.0) { if (best->reason == UB_NO_DOCK) { best->why_a = wa; best->why_b = wb; best->why_k = wk; } continue; }
            ub_fail(best, UB_NO_PARK); ++found;
            p.after = any < 0.0; p.s_air = air; p.s_dock = dock; p.why_a = wa; p.why_b = wb; p.why_k = wk;
            p.cost = 0.10 * fabs(p.h2 - 115.0) + 0.15 * p.l2 + (p.stairs ? 0.0 : 4.0) + 1.0 * (ft - o->ftmin) - 4.0 * ub_min(ub_min(dock, air), 0.8);
            if (p.l1 < ub_sizes[e].min + 0.8 || p.l2 > ub_sizes[e].max - 0.8) p.cost += 6.0;      /* no pilot stops exactly on the point: keep some reach in hand */
            if (o->blind) p.cost += 5.0 * ub_depth(a, na, k, n, i, wall, nw, o);
            for (j = nc++; j > 0 && w->cand[j - 1].cost > p.cost; --j) w->cand[j] = w->cand[j - 1];
            w->cand[j] = p;
        }
    }
    memset(w->place, 0, sizeof w->place);                                 /* 0 not looked at yet, -1 not free, 1 free, 2 also when looked at closely */
    /* 2. the way */
    for (round = 0; round < 3; ++round) for (i = 0; i < nc; ++i) {
        double bs[UB_BENDS], left[UB_PLACES];
        int bn[UB_BENDS], nb = 0, tries;
        UbPlan r;
        p = w->cand[i]; e = p.size; p.over = round == 2; all.air = round == 2 ? w->ac : w->tall;
        if (round == 0 && p.after) continue;
        if (round) p.after = 1;
        r = p; ub_bend(&r, 0); r.h0 = r.hw; r.l0 = r.lw; r.c0 = r.hw;
        if (ub_way_slack(&r, o, &all, 1.0, 2.0, &best->why_a, &best->why_b, &best->why_k) < 0.0) { ub_fail(best, UB_NO_WAY); continue; }
        for (b = 0; b < UB_BENDS; ++b) {                                  /* the last part does not depend on the parked place: keep the roomiest */
            double v;
            ub_bend(&r, b); r.h0 = r.hw; r.l0 = r.lw; r.c0 = r.hw - 10.0;
            v = ub_way_slack(&r, o, &all, 0.75, 1.0, &x, &y, &z);
            if (v < 0.0) { if (!nb && best->reason != UB_NO_PARK) { best->why_a = x; best->why_b = y; best->why_k = z; } continue; }
            v = ub_min(v, 0.5) - 0.02 * (b / 4);
            for (j = nb < most ? nb++ : most; j > 0 && bs[j - 1] < v; --j) if (j < most) { bs[j] = bs[j - 1]; bn[j] = bn[j - 1]; }
            if (j < most) { bs[j] = v; bn[j] = b; }
        }
        if (!nb) { ub_fail(best, UB_NO_WAY); continue; }
        for (j = 0; j < UB_PLACES; ++j) {
            double h = p.h2 + UB_HEAD_STEP * (j / 3), l = ub_sizes[e].min + 3.0 * (j % 3);
            left[j] = 0.05 * UB_HEAD_STEP * (j / 3) + 0.2 * fabs(l - p.l2);
            if (o->blind && !keep) { UbPose q = ub_pose(&p, o, h, l, h - 20.0); left[j] += 5.0 * ub_depth(a, ub_up_shapes(&q, a), k, n, p.tower, wall, nw, o); }
        }
        for (tries = 0; tries < (keep ? 1 : UB_PLACES); ++tries) {        /* the parked places, the nearest first */
            int at = 0, s;
            signed char *ok = 0;
            r = p;
            if (keep) { r.h0 = keep->h0; r.l0 = keep->l0; r.c0 = keep->c0; r.s_park = keep->s_park; r.s_taxi = keep->s_taxi; }
            else {
                for (j = 1; j < UB_PLACES; ++j) if (left[j] < left[at]) at = j;
                r.cost += left[at]; left[at] = 1e9; ok = &w->place[i][at];
                r.h0 = p.h2 + UB_HEAD_STEP * (at / 3); r.l0 = ub_sizes[e].min + 3.0 * (at % 3); r.c0 = r.h0 - 20.0;
                if (!*ok) {
                    double px = p.x - r.l0 * sin(r.h0 * UB_RAD), pz = p.z + r.l0 * cos(r.h0 * UB_RAD), tx, g = 1e9;
                    UbPose q = ub_pose(&p, o, r.h0, r.l0, r.c0);
                    *ok = -1;
                    if (r.h0 > p.h2 + o->amax || r.l0 > ub_sizes[e].max || px > o->xmax || ub_dist(px - o->cx, pz - o->cz) < 5.0) continue;
                    na = ub_up_shapes(&q, a); tx = ub_air_slack(a, na, w->sweep, o->taxi, 0, 1e9, &x, &y);
                    for (j = 0; j < all.m && g >= 0.0 && tx >= 0.0; ++j) g = ub_state_slack(a, na, st + j, st[j].at == p.tower, o, g, &x, &y);
                    if (g >= 0.0 && tx >= 0.0) g = ub_wall_slack(a, na, wall, all.nw, o, g, &x, &y);
                    if (g >= 0.0 && tx >= 0.0 && ub_clear_of_ways(a, na, k, n, d, p.role, p.tower, o, UB_THEIRS)) { *ok = 1; w->park[i][at][0] = (float)g; w->park[i][at][1] = (float)tx; }
                }
                if (*ok < 0) continue;
                r.s_park = w->park[i][at][0]; r.s_taxi = w->park[i][at][1];
            }
            ub_fail(best, UB_NO_WAY);
            for (b = 0; b < nb && (!ok || *ok > 0); ++b) for (s = 0; s < 3; ++s) {
                double v;
                ub_bend(&r, bn[b]); r.swing = s;
                v = ub_way_slack(&r, o, &all, 0.0, 1.0, &x, &y, &z);
                if (v >= 0.0) v = ub_way_fine(&r, o, &all, &x, &y, &z);
                if (v < 0.0) { best->why_a = x; best->why_b = y; best->why_k = z; continue; }
                if (ok && *ok == 1) {
                    UbPose q = ub_path(&r, o, 0.0);
                    *ok = ub_clear_of_ways(a, ub_up_shapes(&q, a), k, n, d, p.role, p.tower, o, UB_THEIRS_FINE) ? 2 : -1;
                    if (*ok < 0) break;
                }
                r.s_way = v; r.reason = UB_OK;
                *best = r;
                return UB_OK;
            }
        }
    }
    return best->reason;
}
/* The rule: 0.5 m of room and 5 m to the taxiing aircraft; else 0.25 m and 3.5 m, then 2.5 m; else (allow_touch) 0.25 m and 3.5 m, but through fixed lower bridges and
 * walls of the scenery, as little as possible. keep: as in ub_plan(); then the aircraft may stand a little beside its place: 0.3 m to it are enough instead of 0.5, and in
 * the end 0.1 m to the other bridges: it touches nothing, and the pilot has seen it stand there for him */
static inline int ub_tiers(const UbTower *k, int n, const UbShape *wall, int nw, const UbOpt *base, int allow_touch, const UbPlan *keep, UbWork *w, UbPlan *p)
{
    static const struct { double gap, over, taxi; int tier; } step[4] = {{0.50, 0.25, 5.0, 0}, {0.25, 0.15, 3.5, 1}, {0.25, 0.15, 2.5, 1}, {0.25, 0.15, 3.5, 2}};
    int t, i, fixed = nw;
    UbOpt o = *base;
    for (i = 0; i < n && i < UB_TOWERS; ++i) fixed += k[i].fixed == 1;
    for (t = 0; t < 4; ++t) {
        if (t == 2 && !keep && p->reason < UB_NO_PARK) continue;          /* less room to the taxiing aircraft cannot help */
        if (t == 3 && (!allow_touch || !fixed)) break;
        o.gap = step[t].gap; o.over = step[t].over; o.taxi = step[t].taxi; o.blind = step[t].tier == 2;
        if (t && keep) o.air = 0.30;
        if (t > 1 && keep) o.gap = o.over = 0.10;
        if (ub_plan(k, n, wall, nw, &o, keep, w, p) == UB_OK) { p->tier = step[t].tier; p->s_taxi += keep ? 0.0 : o.taxi; return UB_OK; }
    }
    return p->reason;
}
static inline int ub_choose(const UbTower *k, int n, const UbShape *wall, int nw, const UbOpt *base, int allow_touch, UbWork *w, UbPlan *p)
{
    return ub_tiers(k, n, wall, nw, base, allow_touch, 0, w, p);
}
/* Our bridge stands at the parked place of `shown`, planned for an aircraft at `from`; the aircraft has stopped at `to` (both in the same local coordinates).
 * k, wall: seen from where it stands now. The way to its door from the same tower and the same parked place, for the anchor `to`; if there is none, the bridge
 * stays where it is and `shown` with its anchor stays valid */
static inline int ub_replan(const UbTower *k, int n, const UbShape *wall, int nw, const UbOpt *base, int allow_touch, const UbPlan *shown, const UbAnchor *from,
                            const UbAnchor *to, UbWork *w, UbPlan *p)
{
    UbPlan keep = *shown;
    double px, pz, turned = ub_wrap(to->psi - from->psi);
    int i;
    if (n > UB_TOWERS) n = UB_TOWERS;
    ub_to_local(from, shown->x, shown->z, &px, &pz); ub_from_local(to, px, pz, &keep.x, &keep.z);
    keep.h0 -= turned; keep.c0 -= turned; keep.tower = -1;
    for (i = 0; i < n && keep.tower < 0; ++i) if (k[i].fixed != 2 && ub_dist(k[i].x - keep.x, k[i].z - keep.z) < 1.0) keep.tower = ub_same(k, n, i);
    return ub_tiers(k, n, wall, nw, base, allow_touch, &keep, w, p);
}
/* May ours move while the airport's bridges move, whatever their speed and order? Its whole way against their whole way */
static inline int ub_together(const UbTower *k, int n, const UbOpt *base, const UbPlan *p)
{
    UbShape a[UB_SHAPES];
    UbDock d[2];
    UbOpt o = *base;
    double v = 2.0;
    UbPose q;
    if (p->after) return 0;
    if (n > UB_TOWERS) n = UB_TOWERS;
    o.gap = p->tier ? 0.25 : 0.50; o.over = p->tier ? 0.15 : 0.25;
    ub_docks(&o, d);
    for (q = ub_path(p, &o, v), q.stairs = p->stairs ? UB_SWINGING : UB_FOLDED;; v = ub_step(p, &o, v, &q)) {
        if (!ub_clear_of_ways(a, ub_up_shapes(&q, a), k, n, d, p->role, p->tower, &o, UB_THEIRS_FINE / 2)) return 0;
        if (v <= 0.0) return 1;
    }
}

/* ---- The plan between the two plugins: a380x/xp12/ground/upper/plan --------------------------------------------------------------------------- */
#define UB_PLAN_FLOATS 32
/* f[0] = serial number (1, 2, ..; 0 = no plan), then what the way and the object need. Floats are fine enough: 0.01 mm and 0.0001 degrees */
static inline void ub_plan_pack(const UbPlan *p, int serial, float *f)
{
    const double v[UB_PLAN_FLOATS] = {serial, p->size, p->style, p->swing, p->turn, p->stairs, p->x, p->z, p->floor_t, p->floor_c, p->h0, p->l0, p->c0, p->hw, p->lw,
                                      p->h1, p->l1, p->c1, p->h2, p->l2, p->c2};
    int i;
    for (i = 0; i < UB_PLAN_FLOATS; ++i) f[i] = (float)v[i];
}
/* The serial number; 0 = no plan, or not one that can be drawn */
static inline int ub_plan_unpack(const float *f, UbPlan *p)
{
    double l[4];
    int i;
    memset(p, 0, sizeof *p);
    for (i = 0; i < UB_PLAN_FLOATS; ++i) if (!(fabsf(f[i]) < 1e7f)) return 0;                  /* also: not a number */
    if (f[0] < 1.0f || f[1] < 0.0f || f[1] > 1.0f || f[2] < 0.0f || f[2] > 3.0f || f[3] < 0.0f || f[3] > 2.0f) return 0;
    p->size = (int)f[1]; p->style = (int)f[2]; p->swing = (int)f[3]; p->turn = f[4] != 0.0f; p->stairs = f[5] != 0.0f;
    p->x = f[6]; p->z = f[7]; p->floor_t = f[8]; p->floor_c = f[9];
    p->h0 = f[10]; p->l0 = f[11]; p->c0 = f[12]; p->hw = f[13]; p->lw = f[14]; p->h1 = f[15]; p->l1 = f[16]; p->c1 = f[17]; p->h2 = f[18]; p->l2 = f[19]; p->c2 = f[20];
    l[0] = p->l0; l[1] = p->lw; l[2] = p->l1; l[3] = p->l2;
    for (i = 0; i < 4; ++i) if (l[i] < ub_sizes[p->size].min - 0.1 || l[i] > ub_sizes[p->size].max + 0.1) return 0;
    return p->floor_t > 6.0 && p->floor_t < 12.0 && p->floor_c > 6.0 && p->floor_c < 10.0 ? (int)f[0] : 0;
}
#endif
