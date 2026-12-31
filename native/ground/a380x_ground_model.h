/* SPDX-License-Identifier: GPL-3.0-or-later
 * The A380's turnaround: which ground vehicle goes where, when, and the doors that go with it. Pure C without X-Plane:
 * A380XAvionics uses the services (times, doors), A380XGround the vehicles (poses).
 *
 * Frame of the aircraft's objects: metres, x + LEFT, y up, z + forward. Headings in degrees, clockwise from the nose.
 * Frame of a vehicle's object: origin on the ground in the middle of its rear axle, it looks along -Z, + X is its right side.
 * Progress of a service: in 0..1 = the arrival, out 0..1 = the departure. in 0 = away; in 1, out 0 = at the aircraft. */
#ifndef A380X_GROUND_MODEL_H
#define A380X_GROUND_MODEL_H
#include <math.h>

/* ---- Services -------------------------------------------------------------------------------------------------- */
/* The first five are FlyByWire's Services page (indices of the page's "svc" list) */
enum { GS_JETWAY, GS_STAIRS, GS_BAGS, GS_CATER, GS_FUEL, GS_GPU, GS_ASU, GS_ACU, GS_WATER, GS_PAGE_SERVICES,
       GS_TUG = GS_PAGE_SERVICES, GS_CHOCKS, GS_SERVICES };
typedef struct {
    double in_s, out_s;          /* whole arrival and departure, seconds */
    double open_s, close_s;      /* its doors: from open_s after the call to close_s after the release */
    double hold_s;               /* the vehicles wait at the aircraft while the doors close */
    unsigned doors;              /* bit n = door_open_ratio[n] */
} GsService;
#define GS_DOOR(n) (1u << (n))
static const GsService gs_services[GS_SERVICES] = {
    /* jet bridge: X-Plane's own, part of the airport */
    {15.0, 10.0, 15.0, 0.0, 0.0, GS_DOOR(0)},
    /* stairs: M1L, M2L */
    {24.0, 39.0, 24.0, 0.0, 8.5, GS_DOOR(0) | GS_DOOR(2)},
    /* cargo: FWD, AFT, BULK. Their doors need 20 s and swing where the loaders stand: they open before and close after them */
    {48.0, 41.0, 0.0, 22.5, 0.0, GS_DOOR(17) | GS_DOOR(18) | GS_DOOR(19)},
    /* catering: M2R, M5R, U1R */
    {32.0, 46.0, 32.0, 0.0, 8.5, GS_DOOR(3) | GS_DOOR(9) | GS_DOOR(11)},
    {29.0, 27.0, 0.0, 0.0, 0.0, 0},       /* fuel */
    {23.0, 24.0, 0.0, 0.0, 0.0, 0},       /* ground power */
    {20.0, 23.0, 0.0, 0.0, 0.0, 0},       /* air starter */
    {21.0, 27.0, 0.0, 0.0, 0.0, 0},       /* air conditioning */
    {26.0, 28.0, 0.0, 0.0, 0.0, 0},       /* water and lavatory */
    {24.0, 22.0, 0.0, 0.0, 0.0, 0},       /* tug */
    {1.0, 1.0, 0.0, 0.0, 0.0, 0},         /* chocks and cones: there or not */
};
static inline double gs_limit(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }
/* Do the doors of a service have to be open? */
static inline int gs_doors_open(const GsService *s, int on, double in, double out)
{
    if (!s->doors || in <= 0.0) return 0;
    if (in < 1.0) return in * s->in_s >= s->open_s;
    if (on) return s->close_s > 0.0 || out * s->out_s <= s->hold_s;     /* called back: not before the vehicle stands there again */
    return out * s->out_s < s->close_s;
}

/* Ground power and the air starter may stay when the tug comes, an engine may need them. But they stand within reach of its
 * front when it turns: it moves when they have done this share of their departure (from then on 2 m and more apart). */
#define GS_GPU_CLEAR 0.57
#define GS_ASU_CLEAR 0.27
static inline int gs_tug_free(const double *in, const double *out)
{
    return (in[GS_GPU] <= 0.0 || out[GS_GPU] >= GS_GPU_CLEAR) && (in[GS_ASU] <= 0.0 || out[GS_ASU] >= GS_ASU_CLEAR);
}

/* Beside jet bridges the tug comes from the right, where these leave: it is called when they are away */
static inline int gs_tug_may_come(const double *in, int place) { return !(place & 1) || (in[GS_BAGS] <= 0.0 && in[GS_CATER] <= 0.0 && in[GS_ACU] <= 0.0); }

/* ---- Ways ------------------------------------------------------------------------------------------------------- */
#define GS_RAD 0.017453292519943295
typedef struct { double x, z, a; } GsPose;                  /* a = heading */
typedef struct { double len, curve; int dir; } GsSeg;       /* metres; 1/m, + steered to the right; + 1 forwards, - 1 backwards */
#define GS_WAY 5
#define GS_F(m) {m, 0.0, 1}
#define GS_B(m) {m, 0.0, -1}
#define GS_FR(r, deg) {(r) * (deg) * GS_RAD, 1.0 / (r), 1}   /* forwards, steered right, radius r */
#define GS_FL(r, deg) {(r) * (deg) * GS_RAD, -1.0 / (r), 1}
#define GS_BR(r, deg) {(r) * (deg) * GS_RAD, 1.0 / (r), -1}  /* backwards, steered right: the nose swings to the left */
#define GS_BL(r, deg) {(r) * (deg) * GS_RAD, -1.0 / (r), -1}

static inline GsPose gs_roll(GsPose p, double metres, double curve)
{
    double a = p.a * GS_RAD, da = curve * metres;
    if (fabs(curve) < 1e-9) { p.x -= sin(a) * metres; p.z += cos(a) * metres; return p; }
    p.x += (cos(a + da) - cos(a)) / curve;
    p.z += (sin(a + da) - sin(a)) / curve;
    p.a += da / GS_RAD;
    return p;
}
static inline double gs_length(const GsSeg *way) { double m = 0.0; int i; for (i = 0; i < GS_WAY; ++i) m += way[i].len; return m; }
/* Where a vehicle is that still has `rest` metres to go to `end`; before the way begins it comes straight on.
 * *curve: steering there, *rolled: metres its wheels roll until the end, + forwards. */
static inline GsPose gs_before(GsPose end, const GsSeg *way, double rest, double *curve, double *rolled)
{
    int i;
    *curve = *rolled = 0.0;
    for (i = GS_WAY - 1; i >= 0 && rest > 0.0; --i) {
        double m = rest < way[i].len ? rest : way[i].len;
        if (m <= 0.0) continue;
        end = gs_roll(end, -m * way[i].dir, way[i].curve);
        *curve = way[i].curve; *rolled += m * way[i].dir; rest -= m;
    }
    if (rest > 0.0) { end = gs_roll(end, -rest, 0.0); *curve = 0.0; *rolled += rest; }
    return end;
}
static inline GsPose gs_after(GsPose start, const GsSeg *way, double done, double *curve, double *rolled)
{
    int i;
    *curve = *rolled = 0.0;
    for (i = 0; i < GS_WAY && done > 0.0; ++i) {
        double m = done < way[i].len ? done : way[i].len;
        if (m <= 0.0) continue;
        start = gs_roll(start, m * way[i].dir, way[i].curve);
        *curve = way[i].curve; *rolled += m * way[i].dir; done -= m;
    }
    return start;
}
/* Drive on a way of `way` metres that ends at the aircraft: 3.2 m/s, the last 4 m at 1 m/s. Away from it: the same backwards. */
#define GS_SPEED 3.2
#define GS_ACCEL 0.9
#define GS_CREEP 1.0
#define GS_NEAR 4.0
static inline double gs_top_speed(double way)
{
    double v = sqrt(fmax((2.0 * GS_ACCEL * (way - GS_NEAR) + GS_CREEP * GS_CREEP) / 2.0, GS_CREEP * GS_CREEP));
    return v < GS_SPEED ? v : GS_SPEED;
}
static inline double gs_drive_s(double way)
{
    double v = gs_top_speed(way), fast = way - GS_NEAR - (2.0 * v * v - GS_CREEP * GS_CREEP) / (2.0 * GS_ACCEL);
    if (way <= 0.0) return 0.0;
    return v / GS_ACCEL + fmax(fast, 0.0) / v + (v - GS_CREEP) / GS_ACCEL + (GS_NEAR - GS_CREEP * GS_CREEP / (2.0 * GS_ACCEL)) / GS_CREEP + GS_CREEP / GS_ACCEL;
}
static inline double gs_driven(double way, double t)
{
    double v = gs_top_speed(way), fast = fmax(way - GS_NEAR - (2.0 * v * v - GS_CREEP * GS_CREEP) / (2.0 * GS_ACCEL), 0.0), m = 0.0, d;
    if (way <= 0.0 || t <= 0.0) return 0.0;
    d = v / GS_ACCEL; if (t < d) return 0.5 * GS_ACCEL * t * t;
    m += 0.5 * v * d; t -= d;
    d = fast / v; if (t < d) return m + v * t;
    m += fast; t -= d;
    d = (v - GS_CREEP) / GS_ACCEL; if (t < d) return m + v * t - 0.5 * GS_ACCEL * t * t;
    m += 0.5 * (v + GS_CREEP) * d; t -= d;
    d = (GS_NEAR - GS_CREEP * GS_CREEP / (2.0 * GS_ACCEL)) / GS_CREEP; if (t < d) return m + GS_CREEP * t;
    m += GS_CREEP * d; t -= d;
    d = GS_CREEP / GS_ACCEL; if (t < d) return m + GS_CREEP * t - 0.5 * GS_ACCEL * t * t;
    return way;
}

/* ---- Vehicles ---------------------------------------------------------------------------------------------------- */
/* Jet bridges stand where some vehicles have their usual place or way. Those have a second one: two rows of the table. */
enum { GS_USUAL, GS_BESIDE, GS_ALWAYS };                 /* a row for stands without bridges, for stands with bridges, for both */
/* bridge_room.h looks which places are free at a stand and puts the answer into one number for each service, a380x/xp12/ground/place: bit 0 = the places
 * beside bridges; then two bits for each row of the service, in the order of the table */
enum { GS_DRIVES, GS_APPEARS, GS_UNSEEN };               /* its way is free; a bridge is in its way: it is just there when its time is over; a bridge is at its very place */
static inline int gs_seen(int place, int row) { return place >> (1 + 2 * row) & 3; }
enum { GV_STAIRS, GV_CATERING, GV_CATERING_UPPER, GV_LOADER, GV_BELT, GV_TRACTOR, GV_DOLLY, GV_DISPENSER, GV_GPU, GV_ASU, GV_ACU,
       GV_WATER, GV_LAVATORY, GV_TUG, GV_CHOCKS_NOSE, GV_CHOCKS_WING, GV_CHOCKS_BODY, GV_CONE, GV_TYPES };
typedef struct {
    const char *object;                  /* objects/ground/a380x_gse_<object>.obj */
    double wheelbase, wheel;             /* m; wheel radius */
    double reach;                        /* rear axle to the docking edge, platform up and bridge out */
    double rest, top;                    /* height of the platform above the ground when down, and the highest it reaches */
    double left, right, front, rear, high;      /* its outline on the way, without mirrors: metres from the middle of the rear axle; height */
} GsType;
static const GsType gs_types[GV_TYPES] = {
    {"stairs",         4.0, 0.40, 5.53, 3.2, 6.2,  1.15, 1.15, 5.53, 3.51, 4.50},
    {"catering",       4.4, 0.45, 6.6, 1.10, 6.4,  1.26, 1.26, 5.83, 2.70, 3.60},
    {"catering_upper", 5.6, 0.50, 9.8, 1.30, 8.8,  1.26, 1.26, 6.93, 4.00, 3.80},
    {"loader",         5.2, 0.27, 8.2, 0.80, 3.9,  1.98, 1.81, 8.20, 2.21, 2.80},      /* left: its driver stands there */
    {"belt_loader",    3.0, 0.33, 6.3, 1.30, 4.4,  1.00, 1.00, 5.20, 2.05, 2.10},      /* the end of its belt, 0.5 m to both sides, reaches 1.7 m farther */
    {"tractor",        1.8, 0.33, 0.0, 0.0, 0.0,  0.74, 0.74, 2.46, 0.95, 2.10},
    {"dolly",          2.2, 0.20, 0.0, 0.0, 0.0,  0.84, 1.23, 2.30, 0.46, 2.10},      /* its tow bar reaches 1.1 m farther, to what draws it */
    {"dispenser",      3.6, 0.42, 0.0, 2.2, 4.9,  1.17, 1.17, 5.23, 1.86, 3.30},
    {"gpu",            3.0, 0.40, 0.0, 0.0, 0.0,  1.10, 1.10, 4.13, 1.21, 2.40},
    {"asu",            3.6, 0.45, 0.0, 0.0, 0.0,  1.18, 1.18, 4.93, 1.71, 2.75},
    {"acu",            3.8, 0.45, 0.0, 0.0, 0.0,  1.18, 1.18, 5.13, 1.91, 2.60},
    {"water",          3.4, 0.40, 0.0, 0.0, 0.0,  1.10, 1.10, 4.73, 1.61, 2.50},
    {"lavatory",       3.4, 0.40, 0.0, 1.0, 3.0,  1.10, 1.10, 4.73, 1.81, 2.95},
    {"tug",            5.6, 0.60, 0.0, 0.0, 0.0,  2.10, 2.10, 8.52, 1.82, 2.50},      /* rear: the open arms of its cradle */
    {"chocks_nose",    0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0}, {"chocks_wing", 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {"chocks_body",    0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0}, {"cone", 0.0, 0.0, 0.0, 0.0, 0.0, 0.24, 0.24, 0.24, 0.24, 0.80},
};
typedef struct {
    int type, service;
    double x, z, a;                      /* docking edge (types with a reach) or rear axle, heading at the aircraft */
    double sill[3];                      /* the point of the aircraft whose height the platform takes ... */
    double below;                        /* ... less this */
    double raise_s;                      /* platform up, then its bridge out: seconds; away from the aircraft the same */
    double in_at, out_at;                /* it starts to drive: seconds after the call; after doors and platform when it leaves */
    double trail;                        /* trailer: metres behind its tractor, on the tractor's way */
    GsSeg in[GS_WAY], out[GS_WAY];
    int place;                           /* GS_USUAL .. */
} GsVehicle;
static inline int gs_in_use(const GsVehicle *v, int place) { return v->place == GS_ALWAYS || v->place == (place & 1); }
#define GS_FWD_TRAIN {GS_F(8), GS_FL(5, 90), GS_F(9), GS_FR(4, 180), GS_F(11.2)}, {GS_F(3), GS_FR(6, 85), GS_F(24)}
#define GS_AFT_TRAIN {GS_F(36), GS_FL(4, 180), GS_F(7.4)}, {GS_F(44)}
#define GS_PLACED_AT(type, x, z, place) {type, GS_CHOCKS, x, z, 0.0, {0}, 0, 0, 0, 0, 0, {GS_F(0)}, {GS_F(0)}, place}
#define GS_PLACED(type, x, z) GS_PLACED_AT(type, x, z, GS_ALWAYS)
static const GsVehicle gs_vehicles[] = {
    /* passenger stairs, left side */
    {GV_STAIRS, GS_STAIRS, 3.01, 28.83, 98.9, {3.05, 1.001, 28.85}, 0.02, 5, 3, 2, 0, {GS_F(7), GS_FL(11, 60), GS_F(10)}, {GS_B(9), GS_BR(9, 80), GS_F(18)}, GS_ALWAYS},
    {GV_STAIRS, GS_STAIRS, 3.44, 18.65, 90.0, {3.58, 1.001, 18.65}, 0.02, 5, 3.9, 3, 0, {GS_F(2), GS_FL(11, 70), GS_F(13)}, {GS_B(11), GS_BR(9, 90), GS_F(26)}, GS_ALWAYS},
    /* catering, right side: M2R, upper deck U1R, M5R */
    {GV_CATERING, GS_CATER, -3.56, 18.75, -90.0, {-3.58, 1.001, 18.65}, 0.02, 8, 6, 7, 0, {GS_F(8), GS_FR(11, 70), GS_F(15)}, {GS_B(11), GS_BL(9, 90), GS_F(26)}, GS_ALWAYS},
    {GV_CATERING_UPPER, GS_CATER, -3.50, 15.05, -90.0, {-3.38, 3.885, 14.20}, 0.02, 12, 0, 0, 0, {GS_F(10), GS_FR(11, 70), GS_F(12)}, {GS_B(16), GS_BL(9, 90), GS_F(28)}, GS_ALWAYS},
    {GV_CATERING, GS_CATER, -3.18, -18.55, -80.3, {-3.33, 1.001, -18.59}, 0.02, 8, 2, 8, 0, {GS_F(16), GS_FL(8, 80.3), GS_F(9)}, {GS_B(12), GS_BR(8, 90), GS_F(24)}, GS_ALWAYS},
    /* cargo, right side: FWD and AFT loaders, belt loader at the bulk door, dolly trains behind the loaders */
    {GV_LOADER, GS_BAGS, -2.03, 23.45, -90.0, {-1.60, -1.262, 23.45}, 0.02, 5, 12, 9, 0, {GS_F(8), GS_FR(11, 70), GS_F(12)}, {GS_B(12), GS_BL(9, 90), GS_F(22)}, GS_ALWAYS},
    {GV_LOADER, GS_BAGS, -2.09, -13.03, -90.0, {-1.60, -1.268, -13.03}, 0.02, 5, 9, 11, 0, {GS_F(20), GS_FL(9, 70), GS_F(14)}, {GS_B(14), GS_BR(9, 90), GS_F(26)}, GS_ALWAYS},
    {GV_BELT, GS_BAGS, -2.13, -16.15, -90.0, {-2.20, -0.739, -16.05}, 0.05, 4, 15, 4, 0, {GS_F(20), GS_FL(7, 70), GS_F(14)}, {GS_B(14), GS_BR(7, 90), GS_F(26)}, GS_ALWAYS},
    {GV_TRACTOR, GS_BAGS, -14.6, 33.2, 0.0, {0}, 0, 0, 19, 0, 0.0, GS_FWD_TRAIN, GS_ALWAYS},
    {GV_DOLLY, GS_BAGS, -14.6, 33.2, 0.0, {0}, 0, 0, 19, 0, 3.6, GS_FWD_TRAIN, GS_ALWAYS},
    {GV_DOLLY, GS_BAGS, -14.6, 33.2, 0.0, {0}, 0, 0, 19, 0, 7.1, GS_FWD_TRAIN, GS_ALWAYS},
    {GV_DOLLY, GS_BAGS, -14.6, 33.2, 0.0, {0}, 0, 0, 19, 0, 10.6, GS_FWD_TRAIN, GS_ALWAYS},
    {GV_TRACTOR, GS_BAGS, -14.6, -15.4, 180.0, {0}, 0, 0, 24, 0, 0.0, GS_AFT_TRAIN, GS_ALWAYS},
    {GV_DOLLY, GS_BAGS, -14.6, -15.4, 180.0, {0}, 0, 0, 24, 0, 3.6, GS_AFT_TRAIN, GS_ALWAYS},
    {GV_DOLLY, GS_BAGS, -14.6, -15.4, 180.0, {0}, 0, 0, 24, 0, 7.1, GS_AFT_TRAIN, GS_ALWAYS},
    /* hydrant dispensers at both wing couplings: from behind. The left one leaves backwards: jet bridges and the air conditioning stand before it */
    {GV_DISPENSER, GS_FUEL, 19.8, 3.0, 0.0, {18.82, 1.78, 3.00}, 1.75, 6, 0, 0, 0, {GS_F(44)}, {GS_B(8), GS_BL(8, 50), GS_B(16)}, GS_ALWAYS},
    {GV_DISPENSER, GS_FUEL, -19.8, 3.0, 0.0, {-18.82, 1.78, 3.00}, 1.75, 6, 0, 2, 0, {GS_F(44)}, {GS_F(7), GS_FR(8, 75), GS_F(20)}, GS_ALWAYS},
    /* two ground power units right of the nose */
    {GV_GPU, GS_GPU, -4.6, 33.4, 180.0, {0}, 0, 2, 6, 4, 0, {GS_F(14), GS_FL(6, 90), GS_F(4)}, {GS_B(4), GS_BR(5, 90), GS_F(22)}, GS_ALWAYS},
    {GV_GPU, GS_GPU, -7.5, 33.4, 180.0, {0}, 0, 2, 1, 0, 0, {GS_F(14), GS_FL(6, 90), GS_F(4)}, {GS_B(4), GS_BR(5, 90), GS_F(20)}, GS_ALWAYS},
    /* air starter and air conditioning, left of the forward fuselage; beside bridges the starter between the forward loader and the ground power units,
     * the air conditioning close along the fuselage, under the cabs */
    {GV_ASU, GS_ASU, 8.4, 23.6, 90.0, {0}, 0, 3, 0, 1.5, 0, {GS_F(4), GS_FL(10, 65), GS_F(13)}, {GS_B(12), GS_BR(8, 80), GS_F(16)}, GS_USUAL},
    {GV_ASU, GS_ASU, -11.0, 27.9, 0.0, {0}, 0, 3, 0, 4, 0, {GS_F(15), GS_BL(5, 90), GS_B(4)}, {GS_F(9), GS_FR(8, 60), GS_F(14)}, GS_BESIDE},
    {GV_ACU, GS_ACU, 8.9, 15.3, 90.0, {0}, 0, 3, 0, 0, 0, {GS_F(4), GS_FL(10, 65), GS_F(17)}, {GS_B(16), GS_BR(8, 90), GS_F(26)}, GS_USUAL},
    {GV_ACU, GS_ACU, 3.3, 23.0, 180.0, {0}, 0, 3, 0, 6.5, 0, {GS_F(13.5), GS_FL(6, 70), GS_F(6), GS_FL(8, 20), GS_F(6)}, {GS_B(6), GS_BL(8, 20), GS_B(6), GS_BL(6, 70), GS_B(13.5)}, GS_BESIDE},
    /* water at the rear of the belly fairing, lavatory truck at the rear fuselage */
    {GV_WATER, GS_WATER, 7.8, -10.2, 90.0, {0}, 0, 3, 2, 5.8, 0, {GS_F(24), GS_FR(8, 90), GS_F(8)}, {GS_B(8), GS_BL(8, 80), GS_F(22)}, GS_ALWAYS},
    {GV_LAVATORY, GS_WATER, 4.7, -21.6, 55.0, {0.28, -0.63, -18.20}, 1.6, 4, 4, 0, 0, {GS_F(20), GS_FR(8, 55), GS_F(7)}, {GS_B(8), GS_BL(8, 60), GS_FR(9, 65), GS_F(16)}, GS_ALWAYS},
    /* tug: past the nose, then backwards onto the nose gear (its origin is the cradle); beside bridges it comes from the right */
    {GV_TUG, GS_TUG, 0.0, 30.24, 0.0, {0}, 0, 3, 0, 0, 0, {GS_F(34), GS_BR(6, 90), GS_B(4)}, {GS_F(5), GS_FL(8, 75), GS_F(22)}, GS_USUAL},
    {GV_TUG, GS_TUG, 0.0, 30.24, 0.0, {0}, 0, 3, 0, 0, 0, {GS_B(26), GS_BR(6, 90), GS_B(4)}, {GS_F(5), GS_FR(8, 75), GS_F(22)}, GS_BESIDE},
    /* chocks at the five gears (origin: middle of the gear's tyres), cones */
    GS_PLACED(GV_CHOCKS_NOSE, 0.0, 30.24), GS_PLACED(GV_CHOCKS_WING, 6.165, 1.77), GS_PLACED(GV_CHOCKS_WING, -6.165, 1.77),
    GS_PLACED(GV_CHOCKS_BODY, 2.63, -1.87), GS_PLACED(GV_CHOCKS_BODY, -2.63, -1.87),
    GS_PLACED(GV_CONE, 41.2, -15.5), GS_PLACED(GV_CONE, -41.2, -15.5), GS_PLACED(GV_CONE, 25.8, 6.4), GS_PLACED(GV_CONE, -25.8, 6.4),
    GS_PLACED(GV_CONE, 25.8, -5.2), GS_PLACED(GV_CONE, -25.8, -5.2), GS_PLACED(GV_CONE, 17.9, 11.6), GS_PLACED(GV_CONE, -17.9, 11.6),
    GS_PLACED(GV_CONE, 0.0, -38.9),
    GS_PLACED_AT(GV_CONE, 3.4, 35.6, GS_USUAL),      /* beside bridges the air conditioning drives there */
};
#define GS_VEHICLES ((int)(sizeof(gs_vehicles) / sizeof(gs_vehicles[0])))

/* Four objects carry two sets of hose or cable: + 1 the one to their right (near GPU), - 1 the one to their left (far GPU, starter and conditioning
 * beside bridges) */
static inline double gs_hook(const GsVehicle *v)
{
    return (v->type == GV_DISPENSER && v->x < 0.0) || (v->type == GV_GPU && v->x < -6.0) || (v->place == GS_BESIDE && v->type != GV_TUG) ? -1.0 : 1.0;
}
typedef struct { GsPose pose; double raise, curve, rolled; int driving; } GsView;
/* The vehicle at this moment of its service; 0 = not there */
static inline int gs_view(const GsVehicle *v, double in, double out, GsView *w)
{
    const GsService *s = &gs_services[v->service];
    const GsType *type = &gs_types[v->type];
    double reach = type->reach, way, t;
    GsPose dock = {v->x + sin(v->a * GS_RAD) * reach, v->z - cos(v->a * GS_RAD) * reach, v->a};
    if (in <= 0.0) return 0;
    w->curve = w->rolled = 0.0;
    if (in < 1.0) {
        double rest;
        way = gs_length(v->in);
        t = in * s->in_s - v->in_at;
        if (t <= 0.0 && way > 0.0) return 0;
        rest = way - gs_driven(way, t);
        w->pose = gs_before(dock, v->in, rest + v->trail, &w->curve, &w->rolled);
        w->rolled = -w->rolled;
        w->raise = v->raise_s > 0.0 ? gs_limit((t - gs_drive_s(way)) / v->raise_s, 0.0, 1.0) : 1.0;
        w->driving = t > 0.0 && rest > 1e-6;
        return 1;
    }
    way = gs_length(v->out);
    t = out * s->out_s - s->hold_s;
    w->raise = v->raise_s > 0.0 ? 1.0 - gs_limit(t / v->raise_s, 0.0, 1.0) : 1.0;
    t = gs_drive_s(way) - (t - v->raise_s - v->out_at);      /* the way out is the way in backwards: slow at the aircraft */
    {
        double done = way - gs_driven(way, t);
        if (way > 0.0 && t <= 0.0) return 0;
        w->pose = done < v->trail ? gs_before(dock, v->in, v->trail - done, &w->curve, &w->rolled)
                                  : gs_after(dock, v->out, done - v->trail, &w->curve, &w->rolled);
        if (done < v->trail) w->rolled = -w->rolled;
        w->driving = done > 1e-6;
    }
    return 1;
}
#endif
