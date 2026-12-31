/* SPDX-License-Identifier: GPL-3.0-or-later
 * The rules of a380x_hide.h with a pilot's eye: seats, cabin, doors, walk around, zoom, tower, flight, stutters, other aircraft. */
#include <stdio.h>
#include <stdlib.h>
#include "a380x_hide.h"

static int errors, checks;
#define CHECK(expr) do { ++checks; if (!(expr)) { ++errors; fprintf(stderr, "line %d: %s\n", __LINE__, #expr); } } while (0)

static HideIn here(double x, double y, double z)                        /* aircraft shut, camera at rest */
{
    HideIn in;
    int c;
    memset(&in, 0, sizeof(in));
    for (c = 0; c < HIDE_PLACES; ++c) { in.p[c][0] = x; in.p[c][1] = y; in.p[c][2] = z; }
    in.zoom = 1.0; in.shades_up = 1; in.other = INFINITY; in.dt = 1.0 / 30.0;
    return in;
}
static HideOut after(HideIn in, int pictures)
{
    HideOut o;
    memset(&o, 0, sizeof(o));
    while (pictures-- > 0) hide_step(&in, &o);
    return o;
}
static HideOut settled(HideIn in) { return after(in, 200); }
static int all_drawn(const HideOut *o)
{
    int i, n = o->stand_in != 0.0;
    for (i = 0; i < HIDE_GROUPS; ++i) n += o->hide[i] != 0;
    for (i = 0; i < HIDE_FAR; ++i) n += o->distant[i] != 0;
    return !n;
}
static void go(HideIn *in, double x, double y, double z) { int c; for (c = 0; c < HIDE_PLACES; ++c) { in->p[c][0] = x; in->p[c][1] = y; in->p[c][2] = z; } }

static void in_the_cockpit(void)
{
    static const double seats[][3] = {{0.53, 3.2, 32.01}, {-0.53, 3.2, 32.01}, {0.53, 3.35, 31.9}, {0.7, 3.1, 32.1}, {0, 3.3, 31.8}, {0, 3.0, 32.3}, {1.1, 3.1, 31.4},
                                      {-1.2, 3.0, 31.2}, {0, 3.5, 31.2}, {0.5, 2.6, 32.6}, {1.2, 2.6, 31.8}, {0, 2.3, 32.9}, {0.3, 3.7, 31.3}};
    static const double edges[][3] = {{0.55, 3.0, 30.95}, {0.55, 3.0, 30.75}, {1.6, 3.3, 32.0}, {0, 4.4, 32.0}, {0, 3.4, 33.2}, {0.53, 1.7, 32.0}, {0.39, 2.1, 32.1}, {2.6, 3.0, 32.0}};
    HideIn in = here(0.53, 3.2, 32.01);
    HideOut o;
    size_t i;
    o = after(in, 1); CHECK(!o.hide[HIDE_CABIN] && !o.hide[HIDE_CARGO] && !o.hide[HIDE_LININGS] && o.stand_in == 0.0 && o.hide[HIDE_SLIDES]);
    o = after(in, 2); CHECK(!o.hide[HIDE_CABIN] && !o.hide[HIDE_CARGO] && o.stand_in == 0.0);
    o = after(in, 3); CHECK(!o.hide[HIDE_CABIN] && !o.hide[HIDE_LININGS] && o.hide[HIDE_CARGO] && o.stand_in == 1.0);      /* first the stand-in, */
    o = after(in, 4); CHECK(o.hide[HIDE_CABIN] && o.hide[HIDE_LININGS] && o.stand_in == 1.0);                              /* then the cabin goes */
    for (i = 0; i < sizeof(seats) / sizeof(*seats); ++i) { o = settled(here(seats[i][0], seats[i][1], seats[i][2])); CHECK(o.hide[HIDE_CABIN] && !o.distant[0]); }
    for (i = 0; i < sizeof(edges) / sizeof(*edges); ++i) { o = settled(here(edges[i][0], edges[i][1], edges[i][2])); CHECK(!o.hide[HIDE_CABIN] && o.stand_in == 0.0 && !o.distant[0]); }
    /* The cockpit door: at its first move the cabin is there in the same picture, one picture later the stand-in is gone; it goes again when the door is shut */
    o = settled(in);
    in.door[16] = 0.0009f; hide_step(&in, &o); CHECK(o.hide[HIDE_CABIN]);
    in.door[16] = 0.0015f; hide_step(&in, &o); CHECK(!o.hide[HIDE_CABIN] && !o.hide[HIDE_LININGS] && o.stand_in == 1.0 && o.hide[HIDE_CARGO]);
    hide_step(&in, &o); CHECK(!o.hide[HIDE_CABIN] && o.stand_in == 0.0);
    in.door[16] = 1.0f; o = settled(in); CHECK(!o.hide[HIDE_CABIN]);
    in.door[16] = NAN; o = settled(in); CHECK(!o.hide[HIDE_CABIN]);
    /* Cargo doors, the taxi camera: the holds are there. A passenger door does not matter to who sits in front, its inner side does */
    for (i = 17; i < 20; ++i) { in = here(0.53, 3.2, 32.01); in.door[i] = 0.01f; o = settled(in); CHECK(!o.hide[HIDE_CARGO] && o.hide[HIDE_CABIN]); }
    in = here(0.53, 3.2, 32.01); in.taxi_camera = 1; o = settled(in); CHECK(!o.hide[HIDE_CARGO] && o.hide[HIDE_CABIN]);
    for (i = 0; i < 16; ++i) { in = here(0.53, 3.2, 32.01); in.door[i] = 0.01f; o = settled(in); CHECK(o.hide[HIDE_CABIN] && !o.hide[HIDE_LININGS]); }
}
/* The camera may be at one of three places: something goes only when it may go for all of them, whichever is the doubtful one */
static void doubtful_places(void)
{
    static const struct { double at[3], doubt[3]; HideMode mode; } t[] = {
        {{0.53, 3.2, 32.01}, {0.53, 3.2, 26.0}, HIDE_AUTO},                     /* in the seat or in the cabin */
        {{0.53, 3.2, 32.01}, {8.0, 3.2, 32.01}, HIDE_AUTO},                     /* or outside */
        {{0.0, 3.0, 200.0}, {0.0, 3.0, 45.0}, HIDE_AUTO},                       /* far away or near */
        {{0.0, 3.0, 60.0}, {0.0, 2.6, 5.0}, HIDE_UNLESS_INSIDE}};               /* outside or in the cabin */
    size_t i;
    int which;
    for (i = 0; i < sizeof(t) / sizeof(*t); ++i) for (which = 0; which < HIDE_PLACES; ++which) {
        HideIn in = here(t[i].at[0], t[i].at[1], t[i].at[2]);
        HideOut o;
        in.mode = t[i].mode;
        o = settled(in); CHECK(o.hide[HIDE_CABIN]);
        memcpy(in.p[which], t[i].doubt, sizeof(in.p[which]));
        o = settled(in); CHECK(!o.hide[HIDE_CABIN] && o.stand_in == 0.0 && !o.hide[HIDE_CARGO] && !o.distant[0]);
    }
}
static void walk(void)
{
    /* seat, cockpit door, main deck to the rear, up the stairs, upper deck to the front: with the door open and shut (one can walk through it) */
    static const double way[][3] = {{0.53, 3.2, 32.0}, {0.55, 3.6, 31.4}, {0.55, 3.6, 29.5}, {0.5, 2.7, 27.0}, {0.6, 2.7, 10.0}, {0.6, 2.7, -15.0}, {0.2, 2.8, -18.0}, {0.2, 5.0, -18.0},
                                    {0.5, 5.1, 0.0}, {0.5, 5.1, 22.0}, {3.1, 2.4, 5.0}, {2.6, 4.9, 5.0}};
    int open, i, k, mode;
    for (mode = HIDE_AUTO; mode <= HIDE_UNLESS_INSIDE; ++mode) for (open = 0; open < 2; ++open) {
        HideIn in = here(way[0][0], way[0][1], way[0][2]);
        HideOut o = settled(in);
        in.mode = (HideMode)mode; in.door[16] = (float)open;
        for (i = 0; i < 9; ++i) for (k = 0; k <= 200; ++k) {
            double t = k / 200.0, z = way[i][2] + (way[i + 1][2] - way[i][2]) * t;
            int was = o.hide[HIDE_CABIN];
            go(&in, way[i][0] + (way[i + 1][0] - way[i][0]) * t, way[i][1] + (way[i + 1][1] - way[i][1]) * t, z);
            hide_step(&in, &o);
            if (z < 31.0 || open || mode == HIDE_NEVER) CHECK(!o.hide[HIDE_CABIN] && (o.stand_in == 0.0 || was));
        }
        for (i = 10; i < 12; ++i) { go(&in, way[i][0], way[i][1], way[i][2]); o = settled(in); CHECK(!o.hide[HIDE_CABIN]); }                      /* at a window */
        go(&in, 0.6, 2.7, 10.0); o = settled(in); CHECK(!o.hide[HIDE_CARGO]);                                               /* its frames reach into the cabin */
        go(&in, 0.55, 3.4, 31.6); for (i = 0; i < 5; ++i) hide_step(&in, &o);
        CHECK(o.hide[HIDE_CABIN] == (!open && mode != HIDE_NEVER));                                                         /* back in the cockpit */
    }
    CHECK(!settled(here(0, 0.0, 5)).hide[HIDE_CARGO] && !settled(here(0, 0.0, 5)).hide[HIDE_CABIN]);                        /* in a hold */
}
static void around(void)
{
    static const double from[][3] = {{8, -3, 6}, {-9, -3.5, 0}, {5, -4, 18}, {60, 3, 5}, {0, 40, 0}, {0, 3, 70}, {-20, 2, -45}, {3.7, 3, 10}, {0, -4, 12}, {4.2, -1.5, 4}};
    HideIn in;
    HideOut o;
    double d;
    size_t i;
    int n, was;
    for (i = 0; i < sizeof(from) / sizeof(*from); ++i) {
        o = settled(here(from[i][0], from[i][1], from[i][2]));
        CHECK(!o.hide[HIDE_CABIN] && !o.hide[HIDE_LININGS] && !o.hide[HIDE_CARGO] && o.stand_in == 0.0);                    /* windows, wheel wells */
    }
    /* The free camera leaves through the captain's side window, flies out to 300 m and comes back, 10 m/s */
    in = here(0.53, 3.2, 32.0); o = settled(in); was = 0;
    for (n = 0; n <= 900; ++n) {
        double before = o.stand_in;
        d = n / 3.0; go(&in, 0.53 + d, 3.2, 32.0); hide_step(&in, &o);
        if (d > 1.0 && d < 122.0) CHECK(!o.hide[HIDE_CABIN] && !o.hide[HIDE_CARGO] && o.stand_in == 0.0);
        if (d > 125.0) CHECK(o.stand_in - before <= 1.0 / 119.0 && o.stand_in >= before);                                  /* no sudden change */
        CHECK(!o.hide[HIDE_CABIN] || before == 1.0);
        was |= o.stand_in > 0.4 && o.stand_in < 0.6;
        for (i = 0; i < HIDE_FAR; ++i) if (d < hide_far_m[i]) CHECK(!o.distant[i]);
        for (i = 0; i < HIDE_FAR; ++i) if (d > hide_far_m[i] + 4.5) CHECK(o.distant[i]);
    }
    CHECK(was && o.hide[HIDE_CABIN] && o.hide[HIDE_LININGS] && o.distant[5] && !o.distant[6]);
    for (n = 900; n >= 0; --n) {
        double before = o.stand_in;
        d = n / 3.0; go(&in, 0.53 + d, 3.2, 32.0); hide_step(&in, &o);
        if (d > 113.0) CHECK(o.hide[HIDE_CABIN]);                                                                          /* 10 % nearer than where it went */
        if (d < 110.0 && d > 1.0) CHECK(!o.hide[HIDE_CABIN] && !o.hide[HIDE_LININGS] && before - o.stand_in <= pow(fmax(1.0, 108.0 / fmax(1.0, d - 3.07)), 3) / 119.0);
    }
    CHECK(o.stand_in == 0.0);
    /* An open door or a shade that is down looks different from the stand-in: no distance is far enough */
    for (n = 0; n < 16; ++n) { in = here(300, 3, 5); in.door[n] = 0.01f; o = settled(in); CHECK(!o.hide[HIDE_CABIN] && !o.hide[HIDE_LININGS] && o.stand_in == 0.0); }
    in = here(300, 3, 5); in.shades_up = 0; o = settled(in); CHECK(!o.hide[HIDE_CABIN]);
    /* Tower and telephoto lens: what counts is how big it looks */
    in = here(600, 3, 5); in.zoom = 4.0; o = settled(in); CHECK(o.hide[HIDE_CABIN] && o.distant[3] && !o.distant[4]);
    in.zoom = 6.0; o = settled(in); CHECK(!o.hide[HIDE_CABIN] && o.distant[2] && !o.distant[3]);
    /* Slides: their own animation shows them from the same value on */
    for (n = 0; n < 16; ++n) {
        in = here(0.53, 3.2, 32.0); in.slide[n] = 0.004f; o = settled(in); CHECK(o.hide[HIDE_SLIDES]);
        in.slide[n] = 0.0041f; hide_step(&in, &o); CHECK(!o.hide[HIDE_SLIDES]);
    }
}
/* A camera that comes fast, or is suddenly here (a jump within one view): painted windows must not stand around it for seconds */
static void arrivals(void)
{
    static const double speeds[] = {10, 40, 150};
    HideIn in;
    HideOut o;
    double d;
    int i, n;
    for (i = 0; i < 3; ++i) {
        in = here(303.6, 3, 5); o = settled(in); CHECK(o.hide[HIDE_CABIN]);
        for (d = 300; d > 2; d -= speeds[i] / 30) { go(&in, 3.6 + d, 3, 5); hide_step(&in, &o); if (d < 30) CHECK(o.stand_in < 0.05); if (d < 12) CHECK(o.stand_in == 0.0); }
    }
    in = here(300, 3, 5); o = settled(in); go(&in, 0.6, 2.7, 10); for (n = 0; n < 3; ++n) hide_step(&in, &o);
    CHECK(!o.hide[HIDE_CABIN] && o.stand_in == 0.0);                                                                       /* in the cabin */
}
/* X-Plane reads the switch of the cabin and the share of the stand-in at different moments: when one of them is a picture old, there is no hole */
static void a_picture_old(void)
{
    HideIn in = here(0.53, 3.2, 32.0);
    HideOut o;
    int n, was = 0;
    double share = 0;
    memset(&o, 0, sizeof(o)); srand(23);
    for (n = 0; n < 20000; ++n) {
        if (!(rand() % 30)) go(&in, 0.53, 3.2, 32.0);
        if (!(rand() % 60)) go(&in, 0.6, 2.7, 10.0);
        if (!(rand() % 60)) go(&in, 12, 3, 5);
        if (!(rand() % 200)) in.mode = in.mode == HIDE_AUTO ? HIDE_UNLESS_INSIDE : HIDE_AUTO;
        in.door[16] = rand() % 50 ? 0.0f : 1.0f; in.cut = !(rand() % 30);
        hide_step(&in, &o);
        CHECK((!was || o.stand_in == 1.0) && (!o.hide[HIDE_CABIN] || share == 1.0));
        was = o.hide[HIDE_CABIN]; share = o.stand_in;
    }
}
static void choices(void)
{
    HideIn in = here(0.53, 3.2, 32.0);
    HideOut o;
    /* Always: nothing ever goes, not even packed slides */
    in.mode = HIDE_NEVER; o = settled(in); CHECK(all_drawn(&o)); go(&in, 500, 3, 5); o = settled(in); CHECK(all_drawn(&o));
    /* Only Inside: the stand-in at once and at each distance, also with doors open; the inner sides of open doors stay */
    in = here(9, 3, 5); in.mode = HIDE_UNLESS_INSIDE; o = after(in, 4); CHECK(o.hide[HIDE_CABIN] && o.stand_in == 1.0 && o.hide[HIDE_LININGS] && !o.hide[HIDE_CARGO]);
    in.door[2] = 1.0f; o = after(in, 4); CHECK(o.hide[HIDE_CABIN] && !o.hide[HIDE_LININGS]);
    in.cut = 1; o = settled(in); CHECK(o.hide[HIDE_CABIN]);
    in = here(0.53, 3.2, 32.0); in.mode = HIDE_UNLESS_INSIDE; o = settled(in); CHECK(o.hide[HIDE_CABIN]);
    in.door[16] = 0.5f; o = settled(in); CHECK(!o.hide[HIDE_CABIN]); go(&in, 1.6, 3.2, 32.0); o = settled(in); CHECK(!o.hide[HIDE_CABIN]);
    in = here(0, 2.5, 0); in.mode = HIDE_UNLESS_INSIDE; o = settled(in); CHECK(!o.hide[HIDE_CABIN]);
    /* The aircraft file without a cabin: only the inner sides of the doors depend on it */
    in = here(0, 2.5, 0); in.mode = HIDE_NO_CABIN; o = settled(in); CHECK(o.hide[HIDE_LININGS]);
    in.door[7] = 0.01f; o = settled(in); CHECK(!o.hide[HIDE_LININGS]);
    in = here(12, 3, 5); in.mode = HIDE_NO_CABIN; o = settled(in); CHECK(o.hide[HIDE_LININGS] && !o.hide[HIDE_CARGO] && !o.distant[0]);
    /* From Automatic to Only Inside and back while the camera stands outside */
    in = here(30, 3, 5); o = settled(in); in.mode = HIDE_UNLESS_INSIDE; for (int i = 0; i < 4; ++i) hide_step(&in, &o);
    CHECK(o.hide[HIDE_CABIN]); in.mode = HIDE_AUTO; hide_step(&in, &o); CHECK(!o.hide[HIDE_CABIN]); hide_step(&in, &o); CHECK(o.stand_in == 0.0);
}
static void doubts(void)
{
    double *at[12];
    HideIn in;
    HideOut o;
    int i, n;
    for (n = 0; n < 12; ++n) for (i = 0; i < 2; ++i) {                      /* one value unknown: everything is there in the same picture */
        in = here(i ? 500 : 0.53, 3.2, 32.0); o = settled(in); CHECK(o.hide[HIDE_CABIN]);
        { int c; for (c = 0; c < 9; ++c) at[c] = &in.p[c / 3][c % 3]; }
        at[9] = &in.zoom; at[10] = &in.other; at[11] = &in.dt;
        *at[n] = NAN; hide_step(&in, &o); CHECK(all_drawn(&o));
    }
    in = here(500, 3, 5); in.zoom = 0.5; o = settled(in); CHECK(all_drawn(&o));
    /* Another A380X of ours stands beside us, or beside the camera: it shares our values */
    in = here(0.53, 3.2, 32.0); in.other = 60; o = settled(in); CHECK(!o.hide[HIDE_CABIN] && !o.hide[HIDE_CARGO] && o.stand_in == 0.0);
    in.other = 200; o = settled(in); CHECK(o.hide[HIDE_CABIN] && o.hide[HIDE_CARGO]);
    in = here(500, 3, 5); in.other = 60; o = settled(in); CHECK(!o.hide[HIDE_CABIN] && o.distant[1] && !o.distant[2]);
    in.other = 700; o = settled(in); CHECK(o.hide[HIDE_CABIN] && o.distant[6]); in.zoom = 8; o = settled(in); CHECK(!o.hide[HIDE_CABIN]);
    /* Another view: for three pictures everything is drawn; then the stand-in comes slowly again */
    in = here(500, 3, 5); o = settled(in); in.cut = 1; hide_step(&in, &o); in.cut = 0;
    CHECK(!o.hide[HIDE_CABIN]); for (i = 0; i < HIDE_FAR; ++i) CHECK(!o.distant[i]);
    hide_step(&in, &o); CHECK(o.stand_in == 0.0); hide_step(&in, &o); CHECK(!o.hide[HIDE_CABIN] && !o.distant[0]);
    for (n = 0; n < 5; ++n) hide_step(&in, &o);
    CHECK(!o.hide[HIDE_CABIN] && o.distant[0] && o.stand_in > 0.0 && o.stand_in < 0.1);
    for (n = 0; n < 130; ++n) hide_step(&in, &o);
    CHECK(o.hide[HIDE_CABIN]);
    in = here(0.53, 3.2, 32.0); o = settled(in); in.cut = 1; hide_step(&in, &o); CHECK(o.hide[HIDE_CABIN]);                 /* still behind the shut door */
    /* A frame of two seconds does not make the stand-in jump */
    in = here(500, 3, 5); o = after(in, 8); in.dt = 2.0; { double before = o.stand_in; hide_step(&in, &o); CHECK(o.stand_in - before < 0.03); }
    /* Whatever happens: never a cabin without a stand-in, and all_drawn when Always */
    memset(&o, 0, sizeof(o)); srand(380); in = here(0, 0, 0);
    for (n = 0; n < 60000; ++n) {
        if (!(rand() % 40)) go(&in, rand() % 600 - 300, rand() % 60 - 8, rand() % 600 - 300);
        if (!(rand() % 40)) go(&in, 0.53, 3.2, 32.0);
        if (!(rand() % 200)) in.mode = (HideMode)(rand() % 3);
        in.door[16] = rand() % 100 ? 0.0f : 1.0f; in.door[3] = rand() % 300 ? 0.0f : 1.0f; in.cut = !(rand() % 90); in.dt = rand() % 100 / 1000.0;
        double before = o.stand_in;
        hide_step(&in, &o);
        CHECK(!o.hide[HIDE_CABIN] || (o.stand_in == 1.0 && before == 1.0)); CHECK(!o.hide[HIDE_LININGS] || o.hide[HIDE_CABIN]);
        if (in.mode == HIDE_NEVER) CHECK(all_drawn(&o));
        for (i = 1; i < HIDE_FAR; ++i) CHECK(o.distant[i - 1] >= o.distant[i]);
    }
}
/* The skin of the nose and of the cabin, measured in a380x_fuse1-3.obj: half width at height y in the slice z. The ceiling of the cockpit
 * with the overhead panel: slice z, lowest height 0.8 m to both sides of the middle */
static void skin(void)
{
    static const double nose_y[] = {2.0, 2.4, 2.8, 3.4, 3.8, 4.2}, nose[][7] = {{31.0, 2.35, 2.22, 2.07, 1.74, 1.46, 1.11}, {31.5, 2.17, 2.03, 0, 1.45, 1.12, 0.66},
        {32.0, 1.97, 1.81, 0, 1.10, 0.64, 0}, {32.5, 1.74, 1.56, 0, 0.51, 0, 0}, {33.0, 1.47, 1.24, 0.80, 0, 0, 0}, {33.5, 1.15, 0.83, 0, 0, 0, 0}};
    static const double body_y[] = {1.5, 2.5, 3.5, 4.5, 5.5, 6.0}, body[][7] = {{-25, 1.89, 2.07, 2.05, 2.07, 1.51, 0.48}, {-22, 2.57, 2.73, 2.71, 2.59, 2.00, 1.39}, {-16, 3.35, 3.47, 3.39, 3.10, 2.53, 2.00},
        {0, 3.47, 3.57, 3.46, 3.17, 2.59, 2.10}, {20, 3.51, 3.58, 3.48, 3.18, 2.60, 2.11}, {26, 3.27, 3.26, 3.08, 2.68, 1.95, 1.27}, {29, 2.88, 2.73, 2.39, 1.80, 0.43, 0}, {30.7, 2.48, 2.21, 1.70, 0.79, 0, 0}};
    static const double ceiling[][2] = {{31.0, 3.93}, {31.2, 3.90}, {31.4, 3.85}, {31.6, 3.76}, {31.8, 3.65}, {32.0, 3.58}, {32.2, 3.49}, {32.4, 3.39}, {32.6, 3.29}};
    size_t i, k;
    for (i = 0; i < 9; ++i) for (k = 0; k < 9; ++k) { double p[3] = {0.2 * (double)k - 0.8, ceiling[i][1] - 0.045, ceiling[i][0]}; CHECK(!hide_in_cockpit(p)); }
    for (i = 0; i < 6; ++i) for (k = 0; k < 6; ++k) if (nose[i][k + 1] > 0) {
        double p[3] = {nose[i][k + 1] - 0.08, nose_y[k], nose[i][0]};
        CHECK(!hide_in_cockpit(p)); p[0] = -p[0]; CHECK(!hide_in_cockpit(p));
    }
    for (i = 0; i < 8; ++i) for (k = 0; k < 6; ++k) if (body[i][k + 1] > 0) {
        double p[3] = {body[i][k + 1] - 0.02, body_y[k], body[i][0]};
        CHECK(hide_in_cabin(p) > 1.0); p[0] = -p[0]; CHECK(hide_in_cabin(p) > 1.0); p[0] *= 0.8; CHECK(hide_in_cabin(p) < HIDE_WALLS || body_y[k] > 5.5 || body[i][0] < -24 || body[i][0] > 28);
    }
    { double p[3] = {0, 0.95, 5}; CHECK(hide_in_cabin(p) > HIDE_WALLS); p[1] = 2.6; CHECK(hide_in_cabin(p) < 1.0); p[0] = 5; CHECK(fabs(hide_to_skin(p) - 1.4) < 1e-9);
      p[0] = 0; p[2] = 40; CHECK(fabs(hide_to_skin(p) - 5.5) < 1e-9); p[1] = -5; CHECK(fabs(hide_to_skin(p) - hypot(5.5, 2.4)) < 1e-9); }
}
static void rotate(double v[3], double phi, double theta, double psi)       /* X-Plane: Ry(-psi) * Rx(theta) * Rz(-phi), as in a380x_cockpit_lever.inc */
{
    const double r = 3.14159265358979323846 / 180;
    double x = cos(phi * r) * v[0] + sin(phi * r) * v[1], y = -sin(phi * r) * v[0] + cos(phi * r) * v[1], z = v[2];
    double y2 = cos(theta * r) * y - sin(theta * r) * z, z2 = sin(theta * r) * y + cos(theta * r) * z;
    v[0] = cos(psi * r) * x - sin(psi * r) * z2; v[1] = y2; v[2] = sin(psi * r) * x + cos(psi * r) * z2;
}
static void frame(void)
{
    HidePose a = {{1234.5, 678.9, -4321.0}, 0, 0, 0}, zero = {{0, 0, 0}, 0, 0, 0};
    double p[3], cam[3];
    int i;
    for (a.phi = -60; a.phi <= 60; a.phi += 30) for (a.theta = -30; a.theta <= 30; a.theta += 15) for (a.psi = 0; a.psi < 360; a.psi += 45) {
        double v[3] = {-0.53, 2.347, -27.13};                               /* the captain's eye from the reference point: right, up, aft */
        rotate(v, a.phi, a.theta, a.psi);
        for (i = 0; i < 3; ++i) cam[i] = a.at[i] + v[i];
        hide_to_objects(cam, &a, p); CHECK(fabs(p[0] - 0.53) < 1e-6 && fabs(p[1] - 3.2) < 1e-6 && fabs(p[2] - 32.007) < 1e-6);
    }
    cam[0] = 0; cam[1] = 0; cam[2] = -10; hide_to_objects(cam, &zero, p); CHECK(fabs(p[2] - 14.877) < 1e-9);               /* north of an aircraft that heads north: ahead */
    cam[0] = 10; cam[2] = 0; hide_to_objects(cam, &zero, p); CHECK(fabs(p[0] + 10) < 1e-9);                               /* east of it: on its right */
    /* The pilot's head: it confirms the camera, chooses between two places, or says that nothing fits (a replay from somewhere else) */
    for (i = 0; i < 6; ++i) {
        static const struct { double now, before, head; int driven; double p0, p1; } t[] = {        /* metres ahead of the captain's eye */
            {0, 0.1, 0.05, 0, 0, 0.1}, {8, 0, 0.1, 0, 0, 0}, {0, -8, 0.1, 0, 0, 0}, {2, 6, 0, 0, 2, 6}, {40, 48, 0, 0, NAN, 48}, {40, 48, 0, 1, 40, 48}};
        HidePose now = {{0, 0, 0}, 0, 0, 0}, before = now;
        HideIn in = here(0, 0, 0);
        double head[3] = {0.53, 3.2, 32.0 + t[i].head};
        cam[0] = -0.53; cam[1] = 2.347; cam[2] = -27.123;
        now.at[2] = t[i].now; before.at[2] = t[i].before;
        hide_cameras(&in, cam, &now, &before, head, t[i].driven, 0.7);
        CHECK(fabs(in.p[2][2] - 32.0 - (t[i].driven ? t[i].now - 0.7 : t[i].head)) < 1e-6);
        CHECK(isnan(t[i].p0) ? isnan(in.p[0][0]) : fabs(in.p[0][2] - 32.0 - t[i].p0) < 1e-6); CHECK(fabs(in.p[1][2] - 32.0 - t[i].p1) < 1e-6);
    }
    CHECK(fabs(hide_zoom(60, 1920, 1) - 1) < 1e-4 && hide_zoom(90, 1920, 1) == 1.0 && hide_zoom(60, 1280, 1) == 1.0 && hide_zoom(60, 1920, 0.5) == hide_zoom(60, 1920, 1));
    CHECK(fabs(hide_zoom(60, 3840, 1) - 2) < 1e-3 && fabs(hide_zoom(60, 1920, 7) - 7) < 1e-3 && fabs(hide_zoom(20, 1920, 1) - 3.274) < 1e-3);
    CHECK(isnan(hide_zoom(0, 1920, 1)) && isnan(hide_zoom(180, 1920, 1)) && isnan(hide_zoom(NAN, 1920, 1)) && isnan(hide_zoom(60, 0, 1)) && isnan(hide_zoom(60, 1920, 0)) && isnan(hide_zoom(60, 1920, NAN)));
}
/* A flight seen by the captain and by a camera that flies along. X-Plane may ask for the values at three moments of a picture: after it has moved
 * aircraft and camera, between the two, or before both. dt: long pictures now and then; the origin of the coordinates jumps once. */
static const double eye[3] = {-0.53, 2.347, -27.13}, chase[3] = {-55, 14, 20};       /* metres to the right, up and aft of the reference point */
static double cg_aft;                   /* the load has moved the centre of gravity so many metres aft, */
static int place_moves;                 /* and the place that X-Plane gives for the aircraft is where that is now */
static HidePose told(HidePose a)
{
    double v[3] = {0, 0, place_moves ? cg_aft : 0};
    int i;
    rotate(v, a.phi, a.theta, a.psi);
    for (i = 0; i < 3; ++i) a.at[i] += v[i];
    return a;
}
static int flight(int moment, double speed, const double body[3], int know_head, int driven, int *hidden, int *far_hidden)
{
    HidePose a = {{0, 3000, 0}, 0, 3, 60}, before = told(a);
    double cam[3] = {0, 0, 0}, head[3] = {0.53, 3.2, 32.007}, v[3];
    HideIn in = here(0, 0, 0);
    HideOut o;
    int n, i, bad = 0;
    memset(&o, 0, sizeof(o));
    for (n = 0; n < 400; ++n) {
        double dt = n % 50 == 49 ? 0.5 : 1.0 / 30, jump = n == 200 ? 50000.0 : 0.0;
        HidePose next = a;
        next.at[0] += speed * dt * 0.8660254 - jump; next.at[2] -= speed * dt * 0.5; next.phi = 20 * sin(n * 0.05); next.psi += dt;
        for (i = 0; i < 3; ++i) v[i] = body[i];
        rotate(v, next.phi, next.theta, next.psi);
        if (moment < 2) a = next;
        if (moment < 1) for (i = 0; i < 3; ++i) cam[i] = a.at[i] + v[i];
        if (n > 0) {
            HidePose now = told(a);
            hide_cameras(&in, cam, &now, &before, know_head ? head : NULL, driven, cg_aft);
            in.dt = dt; in.cut = 0;
            hide_step(&in, &o);
            before = now;
            if (n > 10) { *hidden += o.hide[HIDE_CABIN]; for (i = 0; i < HIDE_FAR; ++i) *far_hidden += o.distant[i]; bad += o.hide[HIDE_CABIN] && o.stand_in < 1; }
        } else before = told(a);
        if (moment == 2) a = next;
        for (i = 0; i < 3; ++i) cam[i] = a.at[i] + v[i];
    }
    return bad;
}
static void flights(void)
{
    static const double speeds[] = {0, 8, 40, 80, 250};
    int moment, k, hidden, far_hidden;
    for (moment = 0; moment < 3; ++moment) for (k = 0; k < 5; ++k) {
        hidden = far_hidden = 0; CHECK(!flight(moment, speeds[k], eye, 1, 0, &hidden, &far_hidden));
        CHECK(hidden >= 380 && !far_hidden);                                /* on his seat the captain never pays for the cabin, and has his whole cockpit */
        if (hidden < 380) fprintf(stderr, "  moment %d, %.0f m/s: %d of 389 pictures\n", moment, speeds[k], hidden);
        hidden = far_hidden = 0; flight(moment, speeds[k], chase, 0, 0, &hidden, &far_hidden);
        CHECK(!hidden && far_hidden <= 2 * 389);                            /* 50 m away the windows are full of life; 70 m from the cockpit only two far groups go */
    }
    hidden = far_hidden = 0; flight(1, 250, eye, 0, 0, &hidden, &far_hidden); CHECK(!far_hidden);        /* no word about the head: rather the cabin than a hole */
}
/* A plugin moves the camera (X-Camera), and the head stays on the captain's seat. In the aisle, just as far behind him as the aircraft flies in
 * one picture, the camera looks as if it was at his head: the cabin around it must stay. At the other seat it may go, unless X-Plane asks
 * between moving the aircraft and moving the camera: that looks the same as the aisle */
static void camera_plugin(void)
{
    static const double speeds[] = {8, 40, 80, 130, 250};
    int moment, k, side, hidden, far_hidden;
    for (moment = 0; moment < 3; ++moment) for (k = 0; k < 5; ++k) for (side = -1; side <= 1; ++side) {
        const double aisle[3] = {-0.53 + 0.3 * side, 2.0, eye[2] + speeds[k] / 30}, copilot[3] = {0.53, 2.347, -27.13};
        if (aisle[2] > -26.0) { hidden = far_hidden = 0; flight(moment, speeds[k], aisle, 1, 1, &hidden, &far_hidden); CHECK(!hidden); }
        hidden = far_hidden = 0; flight(moment, speeds[k], copilot, 1, 1, &hidden, &far_hidden); CHECK((moment == 1 || hidden >= 380) && !far_hidden);
    }
}
/* The load moves the centre of gravity, perhaps with the aircraft's place. Close behind the shut cockpit door the cabin has to stay in both cases:
 * for the pilot who walks there, for the free camera and for X-Camera. On his seat the pilot never pays for that doubt, and with X-Camera only
 * when the centre of gravity is more than a metre off */
static void loads(void)
{
    static const double speeds[] = {0, 40, 250};
    int moment, k, who, hidden, far_hidden, moves;
    for (cg_aft = -1.6; cg_aft < 1.7; cg_aft += 0.4) for (moves = 0; moves < 2; ++moves) for (moment = 0; moment < 3; ++moment) for (k = 0; k < 3; ++k) {
        const double door[3] = {-0.55, 2.45, -25.9}, aisle[3] = {-0.5, 2.0, -24.6};               /* 30.8 and 29.5 */
        place_moves = moves;
        for (who = 0; who < 2; ++who) {
            hidden = far_hidden = 0; flight(moment, speeds[k], who ? door : aisle, 0, 0, &hidden, &far_hidden); CHECK(!hidden);
            hidden = far_hidden = 0; flight(moment, speeds[k], who ? door : aisle, 1, 1, &hidden, &far_hidden); CHECK(!hidden);
        }
        hidden = far_hidden = 0; flight(moment, speeds[k], eye, 1, 0, &hidden, &far_hidden); CHECK((moves || hidden >= 380) && !far_hidden);
        hidden = far_hidden = 0; flight(moment, speeds[k], eye, 1, 1, &hidden, &far_hidden); CHECK((moves || moment == 1 || fabs(cg_aft) > 1.0 || hidden >= 380) && !far_hidden);
    }
    cg_aft = 0; place_moves = 0;
}

int main(void)
{
    in_the_cockpit(); doubtful_places(); walk(); around(); arrivals(); a_picture_old(); choices(); doubts(); skin(); frame(); flights(); camera_plugin(); loads();
    if (errors) { fprintf(stderr, "%d of %d checks failed\n", errors, checks); return 1; }
    printf("hide: %d checks passed\n", checks);
    return 0;
}
