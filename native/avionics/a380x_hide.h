/* SPDX-License-Identifier: GPL-3.0-or-later
 * What need not be drawn, because nobody can see it from where the camera is (docs/NO_CABIN.md). The aircraft file names these values
 * in _obj_hide_dataref (tools/hide_objects.py); X-Plane leaves out an object whose value is not 0.
 * No X-Plane calls in here (test_part_hide.c). Every doubt means: draw it. */
#ifndef A380X_HIDE_H
#define A380X_HIDE_H
#include <math.h>
#include <string.h>

enum { HIDE_CABIN, HIDE_LININGS, HIDE_CARGO, HIDE_SLIDES, HIDE_GROUPS };
static const char *const hide_names[HIDE_GROUPS] = {
    "a380x/xp12/hide/cabin",            /* floors, walls, galleys, stairs, seats */
    "a380x/xp12/hide/door_linings",     /* inner sides of the passenger doors */
    "a380x/xp12/hide/cargo",            /* holds and their doors' inner sides */
    "a380x/xp12/hide/slides"            /* escape slides: 2,068 animations, also while they are packed */
};
#define HIDE_FAR 7                      /* a380x/xp12/hide/far[n]: parts of the cockpit, too small to be seen from so many metres */
static const double hide_far_m[HIDE_FAR] = {30, 50, 80, 120, 180, 260, 400};
#define HIDE_CABIN_M 120.0              /* a window is 4 pixels wide from here: the painted stand-in looks the same */
#define HIDE_COVER_S 4.0                /* its rings come and go one after the other, so that no eye catches the change */
#define HIDE_SHUT 0.001f                /* door ratio */
#define HIDE_SLIDE 0.004f               /* the slides' own ANIM_hide ends here */
#define HIDE_SHADE 0.01f                /* a window shade that far down cannot be seen from outside */
#define HIDE_PICTURES 3                 /* so many pictures in a row must agree before something goes; it comes back at once */
#define HIDE_PLACES 3
#define HIDE_PIXELS 1662.8              /* pixels per unit of width at distance 1: 1920 pixels across 60 degrees */

/* flyPad, XP_CABIN: AUTO, ALWAYS, INSIDE; the last one is the aircraft file that has no cabin */
typedef enum { HIDE_AUTO, HIDE_NEVER, HIDE_UNLESS_INSIDE, HIDE_NO_CABIN } HideMode;
typedef struct { double at[3], phi, theta, psi; } HidePose;                 /* X-Plane's local coordinates, degrees */
typedef struct {
    double p[HIDE_PLACES][3];           /* where the camera may be in the frame of the objects: hide_cameras() */
    double zoom;                        /* how much bigger than HIDE_PIXELS, at least 1 (hide_zoom) */
    double other;                       /* metres to the nearest other aircraft of this type: it shares our values. INFINITY: none */
    float door[20];                     /* sim/flightmodel2/misc/door_open_ratio: 0-15 passengers, 16 cockpit, 17-19 cargo */
    float slide[16];                    /* a380x/xp12/doors/slide_ratio */
    int shades_up;                      /* no window shade is down */
    int taxi_camera;                    /* a second eye, under the belly and on the fin */
    int cut;                            /* X-Plane changed the view since the last picture, or shows a replay */
    double dt;                          /* seconds since then */
    HideMode mode;
} HideIn;
typedef struct {                        /* start with all 0: everything is drawn */
    int hide[HIDE_GROUPS], distant[HIDE_FAR];
    double stand_in;                    /* a380x/xp12/hide/stand_in: this share of its rings is drawn */
    int calm, slow, covered;            /* pictures since a cut; the stand-in goes slowly; it was complete one picture ago */
    int row[HIDE_GROUPS], row_distant[HIDE_FAR];
} HideOut;

/* Local coordinates -> frame of the objects: nose +z, up +y, left +x (the .acf attaches them at z 115.11 ft, turned by 180 degrees) */
static void hide_to_objects(const double cam[3], const HidePose *a, double p[3])
{
    const double r = 3.14159265358979323846 / 180.0;
    double dx = cam[0] - a->at[0], dy = cam[1] - a->at[1], dz = cam[2] - a->at[2];
    double sp = sin(a->psi * r), cp = cos(a->psi * r), st = sin(a->theta * r), ct = cos(a->theta * r), sf = sin(a->phi * r), cf = cos(a->phi * r);
    double right = cp * dx + sp * dz, aft = cp * dz - sp * dx, up = ct * dy + st * aft;
    aft = ct * aft - st * dy;
    p[0] = -(cf * right - sf * up);
    p[1] = sf * right + cf * up + 0.853;
    p[2] = 4.877 - aft;
}
/* 10 cm inside of the skin, 28 cm in front of the door, 24 cm above the floor and 5 cm under the ceiling at least: outside the windows,
 * close to the door and with the head in the floor or in the ceiling the cabin has to be there */
static int hide_in_cockpit(const double p[3])
{
    double x = p[0] / 1.86, y = (p[1] - 1.75) / 2.31, z = (p[2] - 30.95) / 2.16;
    return p[1] > 2.2 && p[2] > 31.0 && p[1] < 3.88 - 0.42 * (p[2] - 31.0) && x * x + y * y + z * z < 1.0;
}
/* Nobody says whether the camera was already moved for this picture when X-Plane asks; the aircraft flies 8 m in between. So the camera is
 * worked out against where the aircraft is now and where it was a picture ago, and something only goes when both agree. In the cockpit
 * X-Plane also tells where the pilot's head is in the aircraft (head, or NULL): that shows which of the two is right. When the head is
 * at neither place, nothing is known.
 * A plugin that moves the camera (driven: X-Camera) leaves the head on the seat: it proves nothing. Then a camera that is in the cockpit now,
 * and was ahead of it a picture ago, is in the cockpit (or a few metres in front of the nose, where nobody misses anything). The other way
 * round it may stand in the aisle, so both places stay.
 * Nobody says either whether the aircraft's place moves with its centre of gravity (cg: metres off the usual place, up to 1.7). So the head has
 * to be in the cockpit as well, and without a head that proves something the camera may be that much further aft: behind the door. */
static void hide_cameras(HideIn *in, const double cam[3], const HidePose *now, const HidePose *before, const double *head, int driven, double cg)
{
    double d[3] = {0, 0, 0};
    int i;
    hide_to_objects(cam, now, in->p[0]);
    hide_to_objects(cam, before, in->p[1]);
    if (driven && hide_in_cockpit(in->p[0]) && in->p[1][2] > in->p[0][2]) memcpy(in->p[1], in->p[0], sizeof(in->p[0]));
    if (driven || !head) {
        memcpy(in->p[2], in->p[0], sizeof(in->p[0]));
        in->p[2][2] -= isnan(cg) ? 2.0 : fabs(cg);
        return;
    }
    memcpy(in->p[2], head, sizeof(in->p[2]));
    for (i = 0; i < 3; ++i) {
        d[0] += pow(in->p[0][i] - head[i], 2); d[1] += pow(in->p[1][i] - head[i], 2); d[2] += pow(in->p[0][i] - in->p[1][i], 2);
    }
    if (!(fmin(d[0], d[1]) < 3.0 * 3.0)) in->p[0][0] = NAN;
    if (d[2] < 0.25 * 0.25 || !(fmin(d[0], d[1]) < 1.0)) return;
    if (d[0] < d[1]) memcpy(in->p[1], in->p[0], sizeof(in->p[0])); else memcpy(in->p[0], in->p[1], sizeof(in->p[0]));
}
static double hide_zoom(double fov, double width, double zoom)              /* NaN when one of them cannot be true */
{
    if (!(fov > 1.0 && fov < 179.0 && width > 0.0 && zoom > 0.0)) return NAN;
    return fmax(1.0, width / 2.0 / tan(fov * 3.14159265358979323846 / 360.0) / HIDE_PIXELS) * fmax(1.0, zoom);
}
/* Under 1: between the main deck and the roof, inside of the skin; up to HIDE_WALLS: in the walls or just outside of them */
#define HIDE_WALLS 1.4
static double hide_in_cabin(const double p[3])
{
    double x = p[0] / 3.28, y = (p[1] - 2.5) / 3.62, z = p[2] > 21.0 ? (p[2] - 21.0) / 11.4 : p[2] < -12.0 ? (p[2] + 12.0) / 15.2 : 0.0;
    return p[1] > 1.0 && p[2] <= 31.0 ? x * x + y * y + z * z : 99.0;
}
static double hide_gap(double v, double lo, double hi) { return v < lo ? lo - v : v > hi ? v - hi : 0.0; }
static double hide_to_skin(const double p[3])                               /* a box around the fuselage: never too far */
{
    return sqrt(pow(hide_gap(p[0], -3.6, 3.6), 2) + pow(hide_gap(p[1], -2.6, 6.4), 2) + pow(hide_gap(p[2], -28.0, 34.5), 2));
}
static int hide_shut(const float *ratio, int first, int last, float limit)
{
    int i;
    for (i = first; i <= last; ++i) if (!(ratio[i] <= limit)) return 0;
    return 1;
}
static int hide_row(int *n, int want)                                       /* 1 when it was wanted for some pictures in a row */
{
    *n = !want ? 0 : *n < HIDE_PICTURES ? *n + 1 : *n;
    return *n >= HIDE_PICTURES;
}
static void hide_step(const HideIn *in, HideOut *o)
{
    int c, i, shut, seated, inside = 1, walk = 0, away, want, slow;
    double skin = 1e9, nose = 1e9, other = in->other / in->zoom, move = fmin(in->dt, 0.1) / HIDE_COVER_S;
    for (c = 0, want = in->mode != HIDE_NEVER && in->zoom >= 1.0 && other >= 0.0 && in->dt >= 0.0; c < 3 * HIDE_PLACES; ++c) want = want && isfinite(in->p[c / 3][c % 3]);
    if (!want) { memset(o, 0, sizeof(*o)); return; }
    for (c = 0; c < HIDE_PLACES; ++c) {
        const double *p = in->p[c];
        inside = inside && hide_in_cockpit(p);
        walk = walk || hide_in_cabin(p) < HIDE_WALLS || (p[2] > 30.6 && p[2] < 34.5 && fabs(p[0]) < 2.6 && p[1] > 1.6 && p[1] < 4.9 &&
                                                         !hide_shut(in->door, 16, 16, HIDE_SHUT));
        skin = fmin(skin, hide_to_skin(p) / in->zoom);
        nose = fmin(nose, (sqrt(p[0] * p[0] + pow(p[1] - 2.9, 2) + pow(p[2] - 32.0, 2)) - 2.5) / in->zoom);
    }
    o->calm = in->cut ? 0 : o->calm < HIDE_PICTURES ? o->calm + 1 : o->calm;
    seated = inside && hide_shut(in->door, 16, 16, HIDE_SHUT);              /* behind the shut cockpit door */
    shut = hide_shut(in->door, 0, 15, HIDE_SHUT);
    /* From far away: 10 % nearer before it comes back. Open doors and lowered shades look different from the stand-in at any distance */
    away = o->calm >= HIDE_PICTURES && shut && in->shades_up && fmin(skin, other) > HIDE_CABIN_M * (o->slow ? 0.9 : 1.0);
    slow = in->mode == HIDE_AUTO && !seated;
    want = in->mode == HIDE_AUTO ? away || (seated && other > HIDE_CABIN_M) : !walk;        /* who walks in finds the cabin in each mode */
    if (!want) {
        hide_row(&o->row[HIDE_CABIN], 0);
        if (in->cut) o->slow = 0;
        /* The cabin comes back at once, the stand-in goes from the next picture on: slowly, but the faster the nearer the camera is */
        if (!o->hide[HIDE_CABIN]) o->stand_in = o->slow ? fmax(0.0, o->stand_in - move * fmax(1.0, pow(0.9 * HIDE_CABIN_M / fmax(skin, 1.0), 3))) : 0.0;
        if (o->stand_in <= 0.0) o->slow = 0;
    } else {
        if (hide_row(&o->row[HIDE_CABIN], 1)) o->stand_in = slow ? fmin(1.0, o->stand_in + move) : 1.0;
        o->slow = slow;
    }
    o->hide[HIDE_CABIN] = want && o->covered && o->stand_in >= 1.0;          /* the stand-in is there one picture earlier: never a hole */
    o->covered = o->stand_in >= 1.0;
    o->hide[HIDE_LININGS] = shut && (o->hide[HIDE_CABIN] || in->mode == HIDE_NO_CABIN);
    /* Seen from outside through the wheel wells, also with all doors shut, by the camera under the belly, and in the rear cabin, where the
     * frame of a cargo door comes up through the carpet */
    o->hide[HIDE_CARGO] = hide_row(&o->row[HIDE_CARGO], inside && !in->taxi_camera && hide_shut(in->door, 17, 19, HIDE_SHUT) && other > HIDE_CABIN_M);
    o->hide[HIDE_SLIDES] = hide_shut(in->slide, 0, 15, HIDE_SLIDE);
    for (i = 0; i < HIDE_FAR; ++i)
        o->distant[i] = hide_row(&o->row_distant[i], o->calm >= HIDE_PICTURES && fmin(nose, other) > hide_far_m[i] * (o->distant[i] ? 0.9 : 1.0));
}
#endif
