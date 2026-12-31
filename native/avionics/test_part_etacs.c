/* SPDX-License-Identifier: GPL-3.0-or-later
 * The core of the taxi camera (a380x_etacs.h): the marks against the measured picture of the real aircraft, the sequence
 * of one camera with two views, what the displays show in every state, which panel pass is copied, the panel's place in
 * the frame buffer, the aircraft file and the overlay files. Argument 1: an empty folder. */
#include "a380x_etacs.h"
#include <assert.h>

static int checks;
#define CHECK(c) do { ++checks; if (!(c)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); abort(); } } while (0)
static void near_(const char *what, double got, double want, double tolerance)
{
    ++checks;
    if (!(fabs(got - want) <= tolerance)) { fprintf(stderr, "%s: %.1f, want %.1f +- %.1f\n", what, got, want, tolerance); abort(); }
}

/* PFD units, y down, against the measured figure of the accident board (NTSB A-12-50/-51, page 3). */
static void test_marks(void)
{
    static const double real[3][2] = {{542, 502}, {570, 568}, {528, 568}};      /* the right bracket */
    const double g = etacs_ground_y;
    double x, d;
    for (int s = -1; s <= 1; s += 2) {
        double p[3] = {etacs_square[0] * s, g, etacs_square[1]};
        CHECK(a380x_etacs_project(ETACS_BELLY, p, &x, &d));
        near_("square x", x, s < 0 ? 95 : 674, 30); near_("square y", etacs_pfd_pane[0].top + d * etacs_pfd_pane[0].height, 126, 8);
        for (int i = 0; i < 3; ++i) {
            double q[3] = {etacs_bracket[i][0] * s, g, etacs_bracket[i][1]};
            CHECK(a380x_etacs_project(ETACS_FIN, q, &x, &d));
            near_("bracket x", s > 0 ? x : 768 - x, real[i][0], 6); near_("bracket y", etacs_pfd_pane[1].top + d * etacs_pfd_pane[1].height, real[i][1], 6);
        }
    }
    double nose[3] = {0., 6. - 0.8534, 4.8768 - 35.19}, behind[3] = {0., g, 60.};
    CHECK(a380x_etacs_project(ETACS_FIN, nose, &x, &d));
    near_("nose of the aircraft y", etacs_pfd_pane[1].top + d * etacs_pfd_pane[1].height, 269, 14); near_("nose x", x, 384, .01);
    CHECK(!a380x_etacs_project(ETACS_FIN, behind, &x, &d));
    /* The pane has the shape of the shown rows, so nothing is stretched on the PFD. */
    for (int v = 0; v < ETACS_VIEWS; ++v) near_("rows of the picture", etacs_pose[v].rows, etacs_pfd_pane[v].height / 768 * ETACS_PX, 1);
    /* The two panes and the bars between and below them, as measured. */
    CHECK(etacs_pfd_pane[0].height == 209 && etacs_pfd_pane[1].top == 231 && etacs_pfd_pane[1].top + etacs_pfd_pane[1].height == 762);
    CHECK(etacs_sd_pane[0].top == 92 && etacs_sd_pane[0].top + etacs_sd_pane[0].height == 246 && etacs_sd_pane[1].top == 260 && etacs_sd_pane[1].top + etacs_sd_pane[1].height == 629);
}

/* A camera that shows a new pose `lag` frames late: every picture has to be of its own view while hold > lag. */
static void test_sequence(void)
{
    for (int hold = 1; hold <= 6; ++hold) for (int lag = 0; lag <= 6; ++lag) {
        A380XEtacs e;
        int hist[8] = {-1, -1, -1, -1, -1, -1, -1, -1}, bad = 0, n[2] = {0, 0};
        memset(&e, 0, sizeof e);
        for (int f = 0; f < 3000; ++f) {
            a380x_etacs_frame(&e, 1, f > 0, 1 / 30.);
            memmove(hist + 1, hist, sizeof hist - sizeof *hist); hist[0] = e.view;
            if (a380x_etacs_ready(&e, hold)) { if (hist[lag] != e.view) ++bad; ++n[e.view]; a380x_etacs_taken(&e); }
        }
        if (hold > lag) CHECK(!bad);
        if (lag > hold) CHECK(bad);                                   /* that is how a wrong number shows: views swapped */
        CHECK(n[0] >= 3000 / (2 * hold) - 2 && abs(n[0] - n[1]) <= 1 && e.pictures == (unsigned)(n[0] + n[1]));
        CHECK(a380x_etacs_state(&e, 1) == ETACS_PICTURE);
    }
}

/* frames x a380x_etacs_frame with the panel drawn or not, taking pictures or not; the states that were seen, as bits */
static unsigned run(A380XEtacs *e, int frames, double fps, int wanted, int panel, int pictures)
{
    unsigned seen = 0;
    while (frames-- > 0) {
        a380x_etacs_frame(e, wanted, panel, 1 / fps);
        if (panel && pictures && a380x_etacs_ready(e, 3)) a380x_etacs_taken(e);
        seen |= 1u << a380x_etacs_state(e, 1);
    }
    return seen;
}
#define ONLY(state) (1u << (state))

static void test_states(void)
{
    A380XEtacs e;
    memset(&e, 0, sizeof e);
    CHECK(a380x_etacs_state(&e, 1) == ETACS_OFF && a380x_etacs_state(&e, 0) == ETACS_FAILED && !a380x_etacs_ready(&e, 1));
    CHECK(run(&e, 100, 30, 0, 1, 1) == ONLY(ETACS_OFF) && !e.pictures);
    /* Pictures come: a short wait, then the picture. */
    CHECK(run(&e, 5, 30, 1, 1, 1) == ONLY(ETACS_WAIT));
    CHECK(run(&e, 5, 30, 1, 1, 1) == (ONLY(ETACS_WAIT) | ONLY(ETACS_PICTURE)));
    CHECK(run(&e, 3000, 30, 1, 1, 1) == ONLY(ETACS_PICTURE));
    /* A slow computer: 3 frames a second, still a live picture. */
    CHECK(run(&e, 300, 3, 1, 1, 1) == ONLY(ETACS_PICTURE) && run(&e, 30, 30, 1, 1, 1) == ONLY(ETACS_PICTURE));
    /* External view: the panel is not drawn, the picture stops. Back in the cockpit the first pictures are not taken at
     * once (they may be old), then it is live again. */
    CHECK(run(&e, 50, 30, 1, 0, 1) == ONLY(ETACS_PICTURE));
    CHECK(run(&e, 12, 30, 1, 0, 1) == (ONLY(ETACS_PICTURE) | ONLY(ETACS_PAUSED)));
    CHECK(run(&e, 3000, 30, 1, 0, 1) == ONLY(ETACS_PAUSED));
    CHECK(run(&e, 5, 30, 1, 1, 1) == ONLY(ETACS_PAUSED));
    run(&e, 3, 30, 1, 1, 1);
    CHECK(run(&e, 30, 30, 1, 1, 1) == ONLY(ETACS_PICTURE));
    /* Frames from before a gap do not count for the first picture after it; a few lost frames are no gap. */
    while (e.passes != 2) run(&e, 1, 30, 1, 1, 1);
    run(&e, 10, 30, 1, 0, 1); CHECK(e.passes == 2);
    run(&e, 10, 30, 1, 0, 1); CHECK(!e.passes);
    CHECK(run(&e, 30, 30, 1, 1, 1) == ONLY(ETACS_PICTURE));
    /* The panel is drawn, but the pictures stop: the PFD is free after 2 s, the reason comes after 20 s more. */
    CHECK(run(&e, 50, 30, 1, 1, 0) == ONLY(ETACS_PICTURE));
    CHECK(run(&e, 12, 30, 1, 1, 0) == (ONLY(ETACS_PICTURE) | ONLY(ETACS_PAUSED)));
    CHECK(run(&e, 590, 30, 1, 1, 0) == ONLY(ETACS_PAUSED));
    CHECK(run(&e, 12, 30, 1, 1, 0) == (ONLY(ETACS_PAUSED) | ONLY(ETACS_FAILED)));
    CHECK(run(&e, 3000, 30, 1, 1, 0) == ONLY(ETACS_FAILED));
    /* It recovers by itself. */
    run(&e, 10, 30, 1, 1, 1);
    CHECK(run(&e, 30, 30, 1, 1, 1) == ONLY(ETACS_PICTURE));
    /* A look at another page for less than 2 s keeps it running, a longer one ends it. */
    CHECK(run(&e, 59, 30, 0, 1, 1) == ONLY(ETACS_PICTURE) && e.visible);
    CHECK(run(&e, 5, 30, 1, 1, 1) == ONLY(ETACS_PICTURE));
    unsigned n = e.pictures;
    run(&e, 62, 30, 0, 1, 1);
    CHECK(!e.visible && !e.have[0] && !e.have[1] && e.view == ETACS_BELLY && e.pictures >= n);
    /* Never a picture: the wait is 20 s of drawn panel at the most ... */
    CHECK(run(&e, 598, 30, 1, 1, 0) == ONLY(ETACS_WAIT));
    CHECK(run(&e, 8, 30, 1, 1, 0) == (ONLY(ETACS_WAIT) | ONLY(ETACS_FAILED)));
    /* ... and 2 s without a panel (the PFD's own window in an external view). */
    memset(&e, 0, sizeof e);
    CHECK(run(&e, 60, 30, 1, 0, 0) == ONLY(ETACS_WAIT));
    CHECK(run(&e, 5, 30, 1, 0, 0) & ONLY(ETACS_PAUSED));
    CHECK(run(&e, 3000, 30, 1, 0, 0) == ONLY(ETACS_PAUSED));
    /* A broken clock changes nothing. */
    memset(&e, 0, sizeof e);
    a380x_etacs_frame(&e, 1, 1, NAN); a380x_etacs_frame(&e, 1, 1, NAN); a380x_etacs_frame(&e, 1, 1, -5.); a380x_etacs_frame(&e, 1, 1, 1e9);
    CHECK(e.visible && e.waited == .5 && a380x_etacs_state(&e, 1) == ETACS_WAIT);
    /* Whose PFD: on the ground, up to 60 kt. */
    CHECK(a380x_etacs_pfd_selected(1, 1, 0) && a380x_etacs_pfd_selected(1, 1, 59.9) && a380x_etacs_pfd_selected(1, 1, 60.));
    CHECK(!a380x_etacs_pfd_selected(1, 1, 60.1) && !a380x_etacs_pfd_selected(1, 0, 10) && !a380x_etacs_pfd_selected(1, 1, NAN) && !a380x_etacs_pfd_selected(0, 1, 10));
}

static A380XEtacsLook row(int base, int step)           /* 640 pixels: base, base + step, base, ... */
{
    static unsigned char p[640 * 4];
    for (int i = 0; i < 640 * 4; ++i) p[i] = (unsigned char)(base + (i / 4 % 2) * step);
    return a380x_etacs_look(p, 640, 1);
}
static A380XEtacsLook even(int a, int b, int c)         /* three rows of a panel of half the size, each of one colour */
{
    static unsigned char p[3 * 320 * 4];
    for (int i = 0; i < 3 * 320 * 4; ++i) p[i] = (unsigned char)(i < 320 * 4 ? a : i < 640 * 4 ? b : c);
    return a380x_etacs_look(p, 320, 3);
}
static void test_pass(void)
{
    A380XEtacsLook black = row(0, 0), none = {0., 0.}, dark = row(1, 1), fog = row(150, 0), day = row(90, 60), dim = row(30, 20);
    CHECK(day.mean == 360 && day.var == 8100 && black.mean == 0 && black.var == 0);
    CHECK(a380x_etacs_look(NULL, 0, 0).mean == 0 && !a380x_etacs_seen(none) && !a380x_etacs_seen(black) && a380x_etacs_seen(dark) && a380x_etacs_seen(fog));
    CHECK(a380x_etacs_pass(0, none, none) == 0 && a380x_etacs_pass(2, black, black) == 0);
    CHECK(a380x_etacs_pass(0, day, black) == 1 && a380x_etacs_pass(0, black, day) == 2 && a380x_etacs_pass(2, dark, none) == 1);
    CHECK(a380x_etacs_pass(0, day, dim) == 1 && a380x_etacs_pass(2, day, dim) == 1 && a380x_etacs_pass(1, dim, day) == 2);
    CHECK(a380x_etacs_pass(0, day, day) == 2 && a380x_etacs_pass(1, day, day) == 1 && a380x_etacs_pass(2, day, day) == 2);
    CHECK(a380x_etacs_pass(0, row(91, 60), day) == 1 && a380x_etacs_pass(0, fog, row(140, 0)) == 1);
    /* The panel's background without a camera: dark, even rows, one of them along the light edge of the old frame. It never
     * wins against a dim picture in the other pass. Fog: even rows too, but none of them is dark. */
    CHECK(!a380x_etacs_seen(even(11, 11, 0)) && !a380x_etacs_seen(even(11, 11, 68)) && even(11, 11, 68).var == 0 && even(68, 11, 40).mean == 33);
    CHECK(a380x_etacs_pass(0, even(11, 11, 0), row(1, 1)) == 2 && a380x_etacs_pass(1, even(11, 11, 0), black) == 0 && a380x_etacs_seen(even(50, 60, 40)));
}

static void test_window(void)
{
    const float unit[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    for (int down = 0; down < 2; ++down) for (int half = 0; half < 2; ++half) {     /* rows from the bottom / the top; full / half size */
        float pr[16] = {2 / 2048.f, 0, 0, 0, 0, (down ? -2 : 2) / 2048.f, 0, 0, 0, 0, -1, 0, -1, down ? 1 : -1, 0, 1};
        int vp[4] = {0, 0, half ? 1024 : 2048, half ? 1024 : 2048}, k = half ? 2 : 1, o[4], flip = -1;
        CHECK(a380x_etacs_window(unit, pr, vp, ETACS_LEFT, ETACS_BOTTOM, ETACS_LEFT + ETACS_PX, ETACS_BOTTOM + ETACS_PX, o, &flip));
        CHECK(o[0] == 192 / k && o[2] == 640 / k && o[3] == 640 / k && flip == down && o[1] == (down ? 2048 - 1192 : 552) / k);
        /* the viewport of a panel that begins somewhere else, and one that is too small for the rectangle */
        int vq[4] = {100, 50, 100 + vp[2], 50 + vp[3]};
        CHECK(a380x_etacs_window(unit, pr, vq, ETACS_LEFT, ETACS_BOTTOM, ETACS_LEFT + ETACS_PX, ETACS_BOTTOM + ETACS_PX, o, &flip) && o[0] == 100 + 192 / k);
        CHECK(!a380x_etacs_window(unit, pr, vp, 1900, 552, 2540, 1192, o, &flip));
        CHECK(!a380x_etacs_window(unit, pr, vp, 192, 552, 193, 553, o, &flip));
        pr[15] = 0; pr[12] = pr[13] = 0;
        CHECK(!a380x_etacs_window(unit, pr, vp, ETACS_LEFT, ETACS_BOTTOM, ETACS_LEFT + ETACS_PX, ETACS_BOTTOM + ETACS_PX, o, &flip));
        pr[15] = 1; pr[0] = NAN;
        CHECK(!a380x_etacs_window(unit, pr, vp, ETACS_LEFT, ETACS_BOTTOM, ETACS_LEFT + ETACS_PX, ETACS_BOTTOM + ETACS_PX, o, &flip));
    }
}

static const char *folder;
static FILE *written(const char *name, const void *bytes, size_t n)     /* a file with these bytes, open for reading */
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(bytes, 1, n, f) == n && !fclose(f));
    assert((f = fopen(path, "rb")));
    return f;
}
static int in_acf(const char *text) { FILE *f = written("test.acf", text, strlen(text)); int r = a380x_etacs_in_acf(f); fclose(f); return r; }
static unsigned char *overlay(const void *bytes, size_t n, A380XEtacsOverlay *o)
{
    FILE *f = written("test.a3ov", bytes, n);
    unsigned char *p = a380x_etacs_overlay_read(f, o);
    fclose(f);
    return p;
}
static void test_files(void)
{
#define GROUP "GROUP A380 ETACS CAMERA\n  SHOW_EQUAL 1.000000 a380x/xp12/etacs/camera_shown\n  GROUP_OPEN\n  EFIS_camera camera.png\n    POS 512.000000 872.000000\n\nEND_GROUP\n"
    CHECK(in_acf("I\n1200 Version\nACF\n\nPANEL_3D_BEGIN\nGROUP A380 NATIVE AVIONIC\n  LOCKED\n  HIDE\nEND_GROUP\n" GROUP "PANEL_3D_END\n"));
    CHECK(!in_acf("I\n1200 Version\nACF\n\nPANEL_3D_BEGIN\nGROUP A380 NATIVE AVIONIC\n  LOCKED\n  HIDE\nEND_GROUP\nPANEL_3D_END\n"));
    CHECK(!in_acf("PANEL_3D_BEGIN\nEFIS_camera camera.png\nPANEL_3D_END\n"));               /* always drawn, and not ours */
    CHECK(!in_acf("PANEL_2D_BEGIN\n" GROUP "PANEL_2D_END\nPANEL_3D_BEGIN\nPANEL_3D_END\n" GROUP) && !in_acf(""));
    /* Two pictures of 3 x 2 pixels at 700, 5 of the pane. */
    unsigned char file[24 + 2 * 3 * 2 * 4] = {'A', '3', 'O', 'V', 3, 0, 0, 0, 2, 0, 0, 0, 2, 0, 0, 0, 700 & 255, 700 >> 8, 0, 0, 5}, bad[sizeof file + 1] = {0};
    A380XEtacsOverlay o;
    for (int i = 24; i < (int)sizeof file; ++i) file[i] = (unsigned char)i;
    unsigned char *p = overlay(file, sizeof file, &o);
    CHECK(p && o.w == 3 && o.h == 2 && o.count == 2 && o.x == 700 && o.y == 5 && !memcmp(p, file + 24, 48));
    free(p);
    CHECK(!overlay(file, sizeof file - 1, &o) && !overlay(file, 24, &o) && !overlay(file, 10, &o) && !overlay(file, 0, &o));     /* cut off */
    memcpy(bad, file, sizeof file); CHECK(!overlay(bad, sizeof bad, &o));                                       /* too long */
    bad[0] = 'B'; CHECK(!overlay(bad, sizeof file, &o));
    static const struct { int at; unsigned char value; } damage[] = {{4, 0}, {8, 0}, {12, 0}, {6, 1}, {7, 1}, {23, 1},   /* nothing in it, 65539 wide ... */
        {4, 69}, {21, 4}, {13, 255}};                                                                                    /* outside the pane; a texture that no card takes */
    for (int i = 0; i < (int)(sizeof damage / sizeof *damage); ++i) { memcpy(bad, file, sizeof file); bad[damage[i].at] = damage[i].value; CHECK(!overlay(bad, sizeof file, &o)); }
    /* The picture for a value: the nearest; beyond the ends the last one; no number is straight ahead, or flaps up. */
    CHECK(a380x_etacs_nearest(0, -70, 70, 29) == 14 && a380x_etacs_nearest(NAN, -70, 70, 29) == 14 && a380x_etacs_nearest(2.4, -70, 70, 29) == 14 && a380x_etacs_nearest(2.6, -70, 70, 29) == 15);
    CHECK(a380x_etacs_nearest(-70, -70, 70, 29) == 0 && a380x_etacs_nearest(-90, -70, 70, 29) == 0 && a380x_etacs_nearest(70, -70, 70, 29) == 28 && a380x_etacs_nearest(1e9, -70, 70, 29) == 28);
    /* The flaps in 0, 1+F, 2, 3 and FULL (a380x_flaps.h): their own pictures of nine. */
    CHECK(!a380x_etacs_nearest(0, 0, 1, 9) && a380x_etacs_nearest(215.68 / 338.99, 0, 1, 9) == 5 && a380x_etacs_nearest(259.28 / 338.99, 0, 1, 9) == 6 &&
          a380x_etacs_nearest(297.59 / 338.99, 0, 1, 9) == 7 && a380x_etacs_nearest(1, 0, 1, 9) == 8 && !a380x_etacs_nearest(.6, 0, 1, 1));
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: %s <empty folder>\n", argv[0]); return 2; }
    folder = argv[1];
    test_marks();
    test_sequence();
    test_states();
    test_pass();
    test_window();
    test_files();
    printf("taxi camera core: %d checks passed\n", checks);
    return 0;
}
