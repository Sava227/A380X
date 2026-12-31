/* SPDX-License-Identifier: GPL-3.0-or-later
 * ETACS, the External and Taxiing Aid Camera System: one X-Plane camera instrument (EFIS_camera in the 3-D panel)
 * looks in turn from the belly and from the fin; each picture is copied out of the panel once it shows the right
 * view. Pure C, no XPLM: poses, the sequence, what the displays show, and where a point on the ground is in a picture.
 * docs/TAXI_CAMERA.md tells the whole story. */
#ifndef A380X_ETACS_H
#define A380X_ETACS_H
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

enum { ETACS_BELLY, ETACS_FIN, ETACS_VIEWS };
enum { ETACS_OFF, ETACS_WAIT, ETACS_PICTURE, ETACS_PAUSED, ETACS_FAILED };

#define ETACS_PX 640                      /* the instrument: 640 x 640 panel pixels (cockpit/EFIS/camera.txt) */
#define ETACS_LEFT 192                    /* its place in the 2048 x 2048 panel, free of every cockpit surface: the same */
#define ETACS_BOTTOM 552                  /* numbers as ETACS_CAMERA_RECT in tools/avionics_panel_layout.py */
#define ETACS_FOV 79.4                    /* degrees; the picture is square, so it is the same across and up */

/* X-Plane's camera datarefs: metres from the ACF's default CG, x right, y up, z aft; pitch in degrees, - = down.
 * rows: the part of the picture that is shown, its middle. */
typedef struct { double x, y, z, pitch; int rows; } A380XEtacsPose;
static const A380XEtacsPose etacs_pose[ETACS_VIEWS] = {
    {0., -2.563, -17.123, -17.1, 174},            /* belly, behind the nose gear, looking forward */
    {0., 14.147,  32.227, -34.6, 442},            /* leading edge of the fin */
};
/* The taxi aids, painted on the ground under the aircraft (the same axes): two squares 5 m beside the nose wheels' axle,
 * and two brackets along the edges of a 23 m taxiway beside the wing gear, their feet 2.4 m inward. */
static const double etacs_ground_y = -5.443, etacs_square[2] = {5., -25.363};
static const double etacs_bracket[3][2] = {{11.5, 4.377}, {11.5, 11.377}, {9.1, 11.377}};

/* PFD units (768 wide, y down from the top) of the two panes; the SD shows the same panes lower and flatter. */
typedef struct { double top, height; } A380XEtacsPane;
static const A380XEtacsPane etacs_pfd_pane[ETACS_VIEWS] = {{0., 209.}, {231., 531.}}, etacs_sd_pane[ETACS_VIEWS] = {{92., 154.}, {260., 369.}};

/* A point (x right, y up, z aft from the default CG) in a view's pane: 0..768 across, 0..1 down. 0: behind the camera. */
static inline int a380x_etacs_project(int view, const double p[3], double *x, double *down)
{
    const A380XEtacsPose *c = &etacs_pose[view];
    double t = c->pitch * M_PI / 180., f = 384. / tan(ETACS_FOV * M_PI / 360.), dy = p[1] - c->y, fwd = c->z - p[2];
    double depth = fwd * cos(t) + dy * sin(t), up = dy * cos(t) - fwd * sin(t);
    if (depth < 0.5) return 0;
    *x = 384. + f * (p[0] - c->x) / depth;
    *down = 0.5 - f * up / depth / etacs_pfd_pane[view].height;
    return 1;
}

typedef struct {
    int visible;                          /* the instrument is drawn: this is what costs frames */
    int view, passes;                     /* where the camera looks; frames with a panel since it was told so */
    int have[ETACS_VIEWS];
    double age[ETACS_VIEWS];              /* of each view's picture */
    double waited, dry, idle;             /* s: without pictures although the panel is drawn; without a panel; nobody looks */
    unsigned pictures;                    /* counts up with every new picture: redraw the displays */
} A380XEtacs;

/* A pilot's PFD: on the ground below 60 kt only. Above that the selection is dropped, so that the PFD never comes and
 * goes during a take-off or a landing roll. */
static inline int a380x_etacs_pfd_selected(int selected, int on_ground, double gs_kt)
{
    return selected && on_ground && isfinite(gs_kt) && gs_kt <= 60.;
}
/* Both pictures are there and fresh. */
static inline int a380x_etacs_live(const A380XEtacs *e)
{
    return e->visible && e->have[0] && e->have[1] && e->age[0] <= 2. && e->age[1] <= 2. && e->dry <= 2.;
}
/* Every frame, before X-Plane draws; while e->visible is set afterwards, the pose of e->view has to be written.
 * wanted: a display shows the cameras. drawn: the 3-D panel was drawn since the last call. */
static inline void a380x_etacs_frame(A380XEtacs *e, int wanted, int drawn, double dt)
{
    if (!(dt > 0.)) dt = 0.;
    if (dt > 0.5) dt = 0.5;
    if (!e->visible) { if (wanted) e->visible = 1; return; }
    e->idle = wanted ? 0. : e->idle + dt;
    if (e->idle > 2.) {                                       /* a short look elsewhere does not restart the camera */
        unsigned n = e->pictures;
        memset(e, 0, sizeof *e);
        e->pictures = n;
        return;
    }
    if (drawn) { ++e->passes; e->dry = 0.; }
    else if ((e->dry += dt) > 0.5) e->passes = 0;             /* the first pictures after a gap may be old ones */
    for (int v = 0; v < ETACS_VIEWS; ++v) e->age[v] += fmin(dt, 0.1);          /* a slow computer makes no old picture */
    if (a380x_etacs_live(e)) e->waited = 0.;
    else if (drawn) e->waited += dt;
}
/* In the panel callback: does the panel show e->view now? hold: 1 a new pose is seen in the frame that it was written
 * for, 2 one frame later, 3 two frames later (1..6). */
static inline int a380x_etacs_ready(const A380XEtacs *e, int hold) { return e->visible && e->passes >= hold; }
/* The picture was copied: the camera turns to the other view. */
static inline void a380x_etacs_taken(A380XEtacs *e)
{
    e->have[e->view] = 1; e->age[e->view] = 0.; ++e->pictures;
    e->view = !e->view; e->passes = 0;
}
/* What the displays show. Only WAIT and PICTURE may cover a PFD: a wait ends after 20 s, and at once when the panel is
 * not drawn (an external view), because no picture can come then. */
static inline int a380x_etacs_state(const A380XEtacs *e, int available)
{
    if (!available) return ETACS_FAILED;
    if (!e->visible) return ETACS_OFF;
    if (a380x_etacs_live(e)) return ETACS_PICTURE;
    if (e->waited > 20.) return ETACS_FAILED;
    return (e->have[0] && e->have[1]) || e->dry > 2. ? ETACS_PAUSED : ETACS_WAIT;
}

/* Is there a picture in a pass of the panel (1 day texture, 2 lit texture)? A few rows of pixels tell: the world varies
 * along a row. Where no camera draws, the panel's background is even along each of them, and dark (Panel.png has the frame
 * of a retired screen there: 4, 10, 18); so every row has to be bright before an even picture counts, as in thick fog. */
typedef struct { double mean, var; } A380XEtacsLook;          /* of red + green + blue, 0..765: the darkest row, the liveliest row */
static inline A380XEtacsLook a380x_etacs_look(const unsigned char *rgba, int n, int rows)
{
    A380XEtacsLook l = {0., 0.};
    for (int r = 0; r < rows; ++r) {
        double s = 0., q = 0.;
        for (int i = 0; i < n; ++i, rgba += 4) { double c = rgba[0] + rgba[1] + rgba[2]; s += c; q += c * c; }
        l.mean = r ? fmin(l.mean, s / n) : s / n; l.var = fmax(l.var, q / n - s / n * (s / n));
    }
    return l;
}
static inline int a380x_etacs_seen(A380XEtacsLook l) { return l.var > 0.5 || l.mean > 60.; }
/* The pass to copy from: the one with the picture; of two pictures the clearer one, but stay with a good one. 0: none. */
static inline int a380x_etacs_pass(int now, A380XEtacsLook day, A380XEtacsLook lit)
{
    if (!a380x_etacs_seen(day) || !a380x_etacs_seen(lit)) return a380x_etacs_seen(day) ? 1 : a380x_etacs_seen(lit) ? 2 : 0;
    if (day.var > 4. * lit.var + 1.) return 1;
    if (lit.var > 4. * day.var + 1.) return 2;
    return now ? now : day.mean > lit.mean ? 1 : 2;
}
/* A rectangle of the panel (x to the right, y up) in pixels of the frame buffer: left, bottom, width, height, from the
 * matrices that X-Plane gives during the callback (column major) and its viewport (left, bottom, right, top).
 * flip: its first row is the top one. 0: no such rectangle inside the viewport. */
static inline int a380x_etacs_window(const float mv[16], const float pr[16], const int vp[4], double x0, double y0, double x1, double y1, int out[4], int *flip)
{
    double w[2][2];
    for (int k = 0; k < 2; ++k) {
        double p[4] = {k ? x1 : x0, k ? y1 : y0, 0., 1.}, e[4], c[4];
        for (int r = 0; r < 4; ++r) e[r] = mv[r] * p[0] + mv[4 + r] * p[1] + mv[8 + r] * p[2] + mv[12 + r] * p[3];
        for (int r = 0; r < 4; ++r) c[r] = pr[r] * e[0] + pr[4 + r] * e[1] + pr[8 + r] * e[2] + pr[12 + r] * e[3];
        if (!isfinite(c[0]) || !isfinite(c[1]) || !isfinite(c[3]) || fabs(c[3]) < 1e-9) return 0;
        for (int i = 0; i < 2; ++i) {
            w[k][i] = vp[i] + (c[i] / c[3] * 0.5 + 0.5) * (vp[2 + i] - vp[i]);
            if (w[k][i] < fmin(vp[i], vp[2 + i]) - 0.5 || w[k][i] > fmax(vp[i], vp[2 + i]) + 0.5) return 0;
        }
    }
    *flip = w[1][1] < w[0][1];
    out[0] = (int)lround(fmin(w[0][0], w[1][0])); out[1] = (int)lround(fmin(w[0][1], w[1][1]));
    out[2] = (int)lround(fabs(w[1][0] - w[0][0])); out[3] = (int)lround(fabs(w[1][1] - w[0][1]));
    return out[2] >= 64 && out[2] <= 4096 && out[3] >= 16 && out[3] <= 4096;
}

/* Has this aircraft file the camera instrument, in a group that shows it for us? One from before December 2026 has not. */
static inline int a380x_etacs_in_acf(FILE *f)
{
    char line[512];
    int panel = 0, shown = 0, camera = 0;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "PANEL_3D_BEGIN", 14)) panel = 1;
        else if (!strncmp(line, "PANEL_3D_END", 12)) break;
        else if (panel) {
            shown |= strstr(line, "a380x/xp12/etacs/camera_shown") != NULL;
            camera |= strstr(line, "EFIS_camera ") != NULL;
        }
    }
    return shown && camera;
}
/* Our own aircraft over a view (tools/etacs_overlay.py): "A3OV", width, height, number of pictures, x and y of their
 * place in the view's pane in PFD units (all 32 bit, little endian); then the pictures one below the other, their rows
 * from the top, RGBA with the colours already multiplied by alpha. The caller frees them; NULL: damaged. */
typedef struct { int w, h, count, x, y; } A380XEtacsOverlay;
static inline unsigned char *a380x_etacs_overlay_read(FILE *f, A380XEtacsOverlay *o)
{
    unsigned char head[24], *pixels = NULL;
    int *const value[5] = {&o->w, &o->h, &o->count, &o->x, &o->y};
    if (fread(head, 1, 24, f) != 24 || memcmp(head, "A3OV", 4)) return NULL;
    for (int i = 0; i < 5; ++i) {
        const unsigned char *b = head + 4 + 4 * i;
        if (b[2] || b[3]) return NULL;                        /* 65536 and more */
        *value[i] = b[0] | b[1] << 8;
    }
    if (o->w && o->h && o->count && o->x + o->w <= 768 && o->y + o->h <= 1024 && o->h * o->count <= 8192) {
        size_t n = (size_t)o->w * (size_t)(o->h * o->count) * 4;
        pixels = malloc(n);
        if (pixels && (fread(pixels, 1, n, f) != n || fgetc(f) != EOF)) { free(pixels); pixels = NULL; }
    }
    return pixels;
}
/* The picture nearest to a value; the first and the last picture show these values, the others lie evenly between. */
static inline int a380x_etacs_nearest(double value, double first, double last, int count)
{
    if (!isfinite(value)) value = 0.;
    return (int)lround(fmax(0., fmin(1., (value - first) / (last - first))) * (count - 1));
}
#endif
