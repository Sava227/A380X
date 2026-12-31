/* SPDX-License-Identifier: GPL-3.0-or-later
 * The pilot's own throttle calibration (a380x_throttle_cal.h, a380x_throttle_cal.inc): detents and angles, which axis is which
 * lever, "Detect", the Thrustmaster quadrant with X-Plane writing its handles all the time or only on motion, mouse, keys,
 * reverse buttons, the file, and every message of the flyPad page. The levers' way into X-Plane: test_thrust_adapter.c. */
/* with: a380x_efb_core.c */
#include "XPLMDataAccess.h"
#include "XPLMUtilities.h"
#include "a380x_throttle_cal.h"
#include "a380x_efb.h"
/* ---- X-Plane and the tablet ---- */
static float mock_raw[500];
static int mock_assign[500], mock_reads, touches, shown = 1;
static char mock_prefs[600], mock_log[256], told[200];
static A380XEfbTell told_kind;
static const A380XEfbPart *part;
XPLMDataRef XPLMFindDataRef(const char *name) { return strstr(name, "axis_values") ? (void *)mock_raw : strstr(name, "axis_assignments") ? (void *)mock_assign : NULL; }
int XPLMGetDatavf(XPLMDataRef r, float *v, int at, int n) { ++mock_reads; memcpy(v, (float *)r + at, sizeof(float) * (size_t)n); return n; }
int XPLMGetDatavi(XPLMDataRef r, int *v, int at, int n) { memcpy(v, (int *)r + at, sizeof(int) * (size_t)n); return n; }
void XPLMGetPrefsPath(char *path) { snprintf(path, 640, "%s/X-Plane.prf", mock_prefs); }
void XPLMDebugString(const char *text) { snprintf(mock_log, sizeof(mock_log), "%s", text); }
int a380x_efb_add_part(const A380XEfbPart *p) { part = p; return 1; }
void a380x_efb_touch(void) { ++touches; }
int a380x_efb_shown(void) { return shown; }
void a380x_efb_tell(A380XEfbTell kind, const char *text) { told_kind = kind; snprintf(told, sizeof(told), "%s", text); }
#include "a380x_throttle_cal.inc"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { printf("%d: %s\n", __LINE__, #c); ++failures; } } while (0)
#define NEAR(a, b) (fabs((a) - (b)) < 1e-6)

typedef struct { A380XThrust t; A380XThrottleHands h; A380XThrottleCal c; A380XXpLever xp[4]; double lever[4], last[4];
                 int every_frame, ground, keys, flips, prev[4]; } Sim;
/* X-Plane's side: its own axis settings write its handle, in every frame or only when the axis moves. curve: 0 none,
 * 1 its default for the Thrustmaster quadrant: lever 0 -> engine 1, lever 2 -> engine 2, lowest quarter = reverse */
static int xp_curve = 1;
static void xp_axis(Sim *s, int lever, int engine)
{
    double raw = (s->lever[lever] + 1) / 2;
    if (!isfinite(raw) || (!s->every_frame && NEAR(s->lever[lever], s->last[lever]))) return;
    if (raw < 0.2541) { s->xp[engine].reverse = 1; s->xp[engine].ratio = 1 - raw / 0.2541; }
    else { s->xp[engine].reverse = 0; s->xp[engine].ratio = (raw - 0.2541) / (1 - 0.2541); }
}
static void frame(Sim *s)
{
    A380XThrustInputs in;
    int i;
    if (xp_curve) { xp_axis(s, 0, 0); xp_axis(s, 2, 1); }
    for (i = 0; i < 4; ++i) s->last[i] = s->lever[i];
    memset(&in, 0, sizeof(in)); in.on_ground = s->ground;
    a380x_thrust_tick(&s->t, 0.05);
    tcal_frame(&s->c, &s->h, &s->t, s->lever, s->xp, s->keys);
    a380x_thrust_update(&s->t, &in, 0.05);
    for (i = 0; i < 4; ++i) if (s->t.dirty[i]) { A380XXpLever x = a380x_thrust_xp_lever(&s->t, i); x.ratio = (float)x.ratio; s->xp[i] = x; a380x_thrust_mark_written(&s->t, i, x); }
    for (i = 0; i < 4; ++i) { s->flips += (s->xp[i].reverse != s->prev[i]); s->prev[i] = s->xp[i].reverse; }
}
static void start(Sim *s, int axes, int reverse, int on, int every_frame)
{
    memset(s, 0, sizeof(*s));
    a380x_thrust_init(&s->t, NULL);
    tcal_defaults(&s->c, axes); s->c.reverse = reverse; tcal_default_bands(&s->c); s->c.on = on;
    s->every_frame = every_frame; s->ground = 1;
    s->lever[0] = s->lever[2] = -0.49; s->lever[1] = s->lever[3] = NAN;
    if (axes == 4) s->lever[1] = s->lever[3] = -0.49;
    for (int i = 0; i < 4; ++i) s->last[i] = NAN;
    frame(s);
}
#define TLA(a, b, c_, d) (NEAR(s.t.tla[0], a) && NEAR(s.t.tla[1], b) && NEAR(s.t.tla[2], c_) && NEAR(s.t.tla[3], d))

static void test_map(void)
{
    A380XThrottleCal c; char e[96]; int a, r;
    for (a = 1; a <= 4; a += a) for (r = 0; r < 2; ++r) { tcal_defaults(&c, a); c.reverse = r; tcal_default_bands(&c); CHECK(!tcal_error(&c, e, sizeof(e))); c.toga = 0; CHECK(!tcal_error(&c, e, sizeof(e))); }
    tcal_defaults(&c, 2);
    CHECK(tcal_lever_angle(&c, 0, -1) == -20 && tcal_lever_angle(&c, 0, -0.95) == -20 && tcal_lever_angle(&c, 0, -0.8) == -6 && tcal_lever_angle(&c, 0, -0.49) == 0);
    CHECK(tcal_lever_angle(&c, 0, 0) == 25 && tcal_lever_angle(&c, 0, 0.5) == 35 && tcal_lever_angle(&c, 0, 1) == 45 && NEAR(tcal_lever_angle(&c, 0, -0.25), 12.5) && NEAR(tcal_lever_angle(&c, 0, 0.75), 40));
    CHECK(NEAR(tcal_lever_angle(&c, 0, -0.65), -3) && tcal_lever_angle(&c, 0, -0.55) == 0 && tcal_lever_angle(&c, 0, -0.45) == 0);
    c.toga = 0; CHECK(tcal_lever_angle(&c, 0, 1) == 35); c.toga = 1;
    tcal_defaults(&c, 4); CHECK(tcal_lever_angle(&c, 0, -1) == 0 && tcal_lever_angle(&c, 1, -1) == -20);   /* engine 1's own lever has no reverse */
    CHECK(tcal_leader(&c, 3) == 3); c.axes = 2; CHECK(tcal_leader(&c, 1) == 0 && tcal_leader(&c, 3) == 2); c.axes = 1; CHECK(tcal_leader(&c, 3) == 0);
    tcal_defaults(&c, 2); c.band[2][TCAL_CLB][0] = -440; tcal_error(&c, e, sizeof(e)); CHECK(!strcmp(e, "Axis 2: IDLE and CLB are too close together"));
    c.band[2][TCAL_CLB][0] = -700; c.band[2][TCAL_CLB][1] = -600; tcal_error(&c, e, sizeof(e)); CHECK(!strcmp(e, "Axis 2: CLB is below IDLE; set it again or invert the axis"));
    c.band[2][TCAL_CLB][0] = 50; c.band[2][TCAL_CLB][1] = 55; tcal_error(&c, e, sizeof(e)); CHECK(!strcmp(e, "Axis 2: the range of CLB is not possible"));
    c.band[3][TCAL_CLB][0] = 900; tcal_defaults(&c, 2); c.band[3][TCAL_CLB][0] = 900; CHECK(!tcal_error(&c, e, sizeof(e)));    /* not a lever here */
}
static void test_axes(void)
{
    A380XThrottleCal c; int as[100] = {0}, ax[4];
    as[26] = 20; as[27] = 21; as[0] = 2; as[1] = 1;
    tcal_defaults(&c, 2); tcal_axes_of(&c, as, 100, ax); CHECK(ax[0] == 26 && ax[2] == 27 && ax[1] < 0 && ax[3] < 0);
    c.source[0] = 27; tcal_axes_of(&c, as, 100, ax); CHECK(ax[0] == 27 && ax[2] == 26);         /* one "Detect" puts both right */
    c.source[0] = 1; tcal_axes_of(&c, as, 100, ax); CHECK(ax[0] == -1 && ax[2] == 26); c.source[0] = 27;   /* its place is another device's pitch axis now */
    for (int foot = 6; foot <= 7; ++foot) { as[27] = foot; tcal_axes_of(&c, as, 100, ax); CHECK(ax[0] == -1); }     /* brake pedals */
    as[27] = 37; tcal_axes_of(&c, as, 100, ax); CHECK(ax[0] == -1); as[27] = 0; tcal_axes_of(&c, as, 100, ax); CHECK(ax[0] == 27);          /* nose wheel tiller; no function: the lever */
    as[27] = 23; c.source[0] = -1; tcal_axes_of(&c, as, 100, ax); CHECK(ax[0] == 26 && ax[2] == 27);   /* left on Throttle 1, right on Throttle 4 */
    tcal_defaults(&c, 1); tcal_axes_of(&c, as, 100, ax); CHECK(ax[0] == 26 && ax[2] < 0);
    as[2] = 4; tcal_axes_of(&c, as, 100, ax); CHECK(ax[0] == 2);                                  /* "Throttle" (all) first for one axis */
    tcal_defaults(&c, 4); tcal_axes_of(&c, as, 100, ax); CHECK(ax[0] == 26 && ax[1] == 27 && ax[2] == 2 && ax[3] < 0);
}
static void test_find(void)
{
    A380XThrottleCal c; A380XThrottleFind f; float raw[60]; int as[60] = {0}, ax[4], i; char e[96];
    for (i = 0; i < 60; ++i) raw[i] = -0.01f;
    raw[0] = raw[1] = 0.5f; raw[26] = raw[27] = 0.25f; as[0] = 2; as[1] = 1; as[26] = 20; as[27] = 21;
    tcal_defaults(&c, 2);
    tcal_find_start(&f, 0, raw, 60); raw[0] = 1.0f; CHECK(tcal_find_step(&f, &c, raw, as, 60, 0.05) == 0);     /* the stick does not count */
    as[3] = 6; raw[3] = 0.0f; tcal_find_start(&f, 0, raw, 60); raw[3] = 1.0f; CHECK(tcal_find_step(&f, &c, raw, as, 60, 0.05) == 0);    /* nor do the brakes */
    raw[27] = 0.5f; CHECK(tcal_find_step(&f, &c, raw, as, 60, 0.05) == 0); raw[27] = 0.7f; CHECK(tcal_find_step(&f, &c, raw, as, 60, 0.05) == 1);
    tcal_axes_of(&c, as, 60, ax); CHECK(ax[0] == 27 && ax[2] == 26 && !c.inverted[0]);
    tcal_find_start(&f, 2, raw, 60); raw[26] = 0.6f; CHECK(tcal_find_step(&f, &c, raw, as, 60, 0.05) == 1 && c.source[2] == 26 && !c.inverted[2]);
    tcal_find_start(&f, 2, raw, 60); raw[26] = 0.1f; CHECK(tcal_find_step(&f, &c, raw, as, 60, 0.05) == 1 && c.inverted[2]);
    tcal_find_start(&f, 0, raw, 60); for (i = 0; i < 399; ++i) CHECK(tcal_find_step(&f, &c, raw, as, 60, 0.05) == 0); for (i = 0; !i || i < 2; ++i) if (tcal_find_step(&f, &c, raw, as, 60, 0.05) == -1) break;
    CHECK(i < 2 && c.source[0] == 27);
    /* IDLE and CLB were set before Detect finds that this lever runs the other way: they stay where the lever was */
    tcal_defaults(&c, 2); c.band[0][TCAL_IDLE][0] = 450; c.band[0][TCAL_IDLE][1] = 550; c.band[0][TCAL_CLB][0] = -150; c.band[0][TCAL_CLB][1] = -50; CHECK(tcal_error(&c, e, sizeof(e)));
    raw[26] = 0.75f; tcal_find_start(&f, 0, raw, 60); raw[26] = 0.0f; CHECK(tcal_find_step(&f, &c, raw, as, 60, 0.05) == 1 && c.source[0] == 26 && c.inverted[0]);
    CHECK(!tcal_error(&c, e, sizeof(e)) && c.band[0][TCAL_IDLE][0] == -550 && c.band[0][TCAL_CLB][1] == 150 && c.band[0][TCAL_FLX][0] == 450);
    /* another lever has its own direction: the detents keep their numbers */
    raw[27] = 0.2f; tcal_find_start(&f, 0, raw, 60); raw[27] = 0.9f; CHECK(tcal_find_step(&f, &c, raw, as, 60, 0.05) == 1 && c.source[0] == 27 && !c.inverted[0] && c.band[0][TCAL_CLB][1] == 150);
}
static void test_quadrant(void)
{
    int every, on, k; Sim s;
    for (every = 0; every < 2; ++every) for (on = 0; on < 2; ++on) {
        start(&s, 2, 1, on, every);
        CHECK(TLA(0, 0, 0, 0));
        for (k = 0; k <= 50; ++k) { s.lever[0] = s.lever[2] = -0.49 - 0.51 * k / 50; frame(&s); }
        s.flips = 0;
        for (k = 0; k < 200; ++k) frame(&s);
        CHECK(s.flips == 0);
        if (on) CHECK(TLA(0, -20, -20, 0)); else CHECK(TLA(0, -20, 0, 0));      /* off: X-Plane has no axis for engines 3 and 4 */
        for (k = 0; k <= 50; ++k) { s.lever[0] = s.lever[2] = -1 + 0.51 * k / 50; frame(&s); }
        CHECK(TLA(0, 0, 0, 0) && !s.xp[1].reverse);
        if (on) {
            s.lever[0] = 0.01; s.lever[2] = 0.5; frame(&s); CHECK(TLA(25, 25, 35, 35) && NEAR(s.xp[3].ratio, (float)(35.0 / 45.0)));
            s.lever[0] = s.lever[2] = 0.3; frame(&s); CHECK(s.t.tla[0] > 25 && s.t.tla[0] < 35 && s.t.tla[0] == s.t.tla[3]);
            s.lever[0] = s.lever[2] = -0.9; frame(&s); CHECK(s.t.tla[1] < -6 && s.t.tla[2] < -6 && s.t.tla[0] == 0);   /* slammed: no IDLE frame */
        }
    }
    start(&s, 2, 1, 1, 0); s.ground = 0; frame(&s);
    s.lever[0] = s.lever[2] = -0.8; for (k = 0; k < 5; ++k) frame(&s);
    CHECK(TLA(0, 0, 0, 0) && !s.xp[1].reverse); s.ground = 1; frame(&s); frame(&s); CHECK(TLA(0, -6, -6, 0) && s.xp[1].reverse);
    s.ground = 0; frame(&s); frame(&s); CHECK(TLA(0, 0, 0, 0) && !s.xp[2].reverse);
}
static void test_hands(void)
{
    int k, i; Sim s;
    start(&s, 1, 0, 1, 0); xp_curve = 0;
    s.lever[0] = -1; frame(&s); CHECK(TLA(0, 0, 0, 0));
    s.lever[0] = 0.11; frame(&s); CHECK(TLA(25, 25, 25, 25));
    for (k = 0; k < 50; ++k) { for (i = 0; i < 4; ++i) { s.xp[i].ratio = 0.9; s.xp[i].reverse = i == 1; } frame(&s); CHECK(TLA(25, 25, 25, 25) && !s.xp[1].reverse); }    /* another plugin writes all the time */
    a380x_thrust_drag_lever(&s.t, 1, 35.0); frame(&s); CHECK(TLA(25, 35, 25, 25));                       /* the mouse takes lever 2 */
    for (k = 0; k < 40; ++k) { s.lever[0] = 0.11 + (k & 1 ? 0.008 : -0.008); frame(&s); } CHECK(TLA(25, 35, 25, 25));    /* noise does not take it back */
    s.lever[0] = 0.15; frame(&s); CHECK(TLA(25, 25, 25, 25));                                            /* a movement does */
    s.keys = 1; for (i = 0; i < 4; ++i) s.xp[i].ratio -= 0.05; frame(&s); s.keys = 0; CHECK(s.t.tla[0] < 25 && s.t.tla[0] > 20 && s.t.tla[0] == s.t.tla[3]);
    s.keys = 1; for (i = 0; i < 4; ++i) s.xp[i].ratio = 0.95; frame(&s); s.keys = 0; CHECK(s.t.tla[0] < 25);        /* X-Plane's axis, not the key */
    s.lever[0] = 0.56; frame(&s); CHECK(TLA(35, 35, 35, 35));
    s.lever[0] = NAN; for (k = 0; k < 5; ++k) frame(&s); CHECK(TLA(35, 35, 35, 35));                     /* unplugged: stays */
    for (i = 0; i < 4; ++i) s.xp[i].ratio = 25.0 / 45.0; frame(&s); CHECK(TLA(25, 25, 25, 25));               /* and X-Plane's own axes work again */
    for (i = 0; i < 4; ++i) s.xp[i].ratio = 35.0 / 45.0; frame(&s);
    s.lever[0] = -1; for (k = 0; k < 5; ++k) frame(&s); CHECK(TLA(35, 35, 35, 35)); s.lever[0] = -0.9; frame(&s); CHECK(s.t.tla[0] < 5);   /* back: leads when it moves */
    /* reverse by button: toggle, the lever sets how much; hold = MAX REV */
    s.lever[0] = -1; frame(&s); tcal_press_toggle(&s.c, &s.h, &s.t, 0); frame(&s); CHECK(TLA(0, -6, -6, 0));
    for (k = 0; k < 20; ++k) frame(&s); CHECK(TLA(0, -6, -6, 0));
    s.lever[0] = 1; frame(&s); CHECK(TLA(0, -20, -20, 0));
    s.lever[0] = -1; frame(&s); CHECK(TLA(0, -6, -6, 0)); tcal_press_toggle(&s.c, &s.h, &s.t, 0); frame(&s); frame(&s); CHECK(TLA(0, 0, 0, 0) && !s.xp[1].reverse);
    tcal_press_hold(&s.h, 0, 1); for (k = 0; k < 20; ++k) { frame(&s); CHECK(TLA(0, -20, -20, 0)); } tcal_press_hold(&s.h, 0, 0); frame(&s); CHECK(TLA(0, 0, 0, 0));
    s.lever[0] = 0.56; tcal_press_hold(&s.h, 0, 1); frame(&s); CHECK(TLA(35, 35, 35, 35)); tcal_press_hold(&s.h, 0, 0); frame(&s);
    s.lever[0] = 0.11; frame(&s); tcal_press_toggle(&s.c, &s.h, &s.t, 0); tcal_press_hold(&s.h, 0, 1); frame(&s); CHECK(TLA(25, 25, 25, 25)); tcal_press_hold(&s.h, 0, 0);    /* not with the levers forward */
    s.lever[0] = -1; frame(&s); s.ground = 0; frame(&s); tcal_press_toggle(&s.c, &s.h, &s.t, 0); tcal_press_hold(&s.h, 0, 1); frame(&s); CHECK(TLA(0, 0, 0, 0) && !s.xp[1].reverse);
    s.ground = 1; frame(&s); frame(&s); CHECK(TLA(0, -20, -20, 0)); tcal_press_hold(&s.h, 0, 0); frame(&s); CHECK(TLA(0, 0, 0, 0));
    /* two levers: the left button reverses engine 2 only, the right lever keeps its engines; four levers: engine 1 has its own */
    start(&s, 2, 0, 1, 0); s.lever[0] = s.lever[2] = -1; frame(&s); tcal_press_toggle(&s.c, &s.h, &s.t, 1); frame(&s); s.lever[0] = 1; s.lever[2] = 0.11; frame(&s); CHECK(TLA(0, -20, 25, 25));
    start(&s, 4, 0, 1, 0); for (i = 0; i < 4; ++i) s.lever[i] = -1; frame(&s); tcal_press_toggle(&s.c, &s.h, &s.t, 0); frame(&s); s.lever[0] = 0.11; s.lever[1] = 1; frame(&s); CHECK(TLA(25, -20, -6, 0));
    /* the same buttons without a calibration */
    start(&s, 1, 0, 0, 0); tcal_press_hold(&s.h, 0, 1); for (k = 0; k < 20; ++k) { for (i = 0; i < 4; ++i) s.xp[i].ratio = 0.0; frame(&s); CHECK(TLA(0, -20, -20, 0)); }
    tcal_press_hold(&s.h, 0, 0); frame(&s); CHECK(TLA(0, 0, 0, 0) && !s.xp[1].reverse);
    tcal_press_toggle(&s.c, &s.h, &s.t, 0); frame(&s); CHECK(TLA(0, -6, -6, 0)); for (i = 1; i < 3; ++i) s.xp[i].ratio = 0.5; frame(&s); CHECK(TLA(0, -13, -13, 0));
    tcal_press_toggle(&s.c, &s.h, &s.t, 0); frame(&s); CHECK(TLA(0, 0, 0, 0));
    xp_curve = 1;
}
/* Reverse by a button with the lever pushed forward (it sets how much): when the reversers go in again - next press, button let
 * go, a bounce, the mouse - that lever gives no thrust on any engine until it has been back at IDLE. */
static void test_reverse_ends(void)
{
    int way, axes, k, i; Sim s;
    xp_curve = 0;
    for (axes = 1; axes <= 2; ++axes) for (way = 0; way < 4; ++way) {
        start(&s, axes, 0, 1, 0); s.lever[0] = s.lever[2] = -1; frame(&s);
        if (way == 1) tcal_press_hold(&s.h, 0, 1); else tcal_press_toggle(&s.c, &s.h, &s.t, 0);
        frame(&s); s.lever[0] = s.lever[2] = 1; for (k = 0; k < 3; ++k) frame(&s); CHECK(TLA(0, -20, -20, 0));
        if (way == 0) tcal_press_toggle(&s.c, &s.h, &s.t, 0); else if (way == 1) tcal_press_hold(&s.h, 0, 0); else if (way == 2) s.ground = 0;
        else for (i = 1; i < 3; ++i) a380x_thrust_drag_reverse(&s.t, i, 0.0);
        if (way == 2) frame(&s);                         /* the frame that finds out */
        for (k = 0; k < 40; ++k) { if (k == 20) s.ground = 1; s.lever[0] = s.lever[2] = k & 1 ? 0.95 : 1; frame(&s); CHECK(TLA(0, 0, 0, 0) && !s.xp[1].reverse); }
        s.lever[0] = s.lever[2] = -1; frame(&s); s.lever[0] = s.lever[2] = 0.11; frame(&s); CHECK(TLA(25, 25, 25, 25));
    }
    /* A bounce: the button works again at once, and so does a button still held */
    start(&s, 1, 0, 1, 0); s.lever[0] = -1; frame(&s); tcal_press_toggle(&s.c, &s.h, &s.t, 0); frame(&s); s.lever[0] = 1; frame(&s); s.ground = 0; frame(&s); frame(&s); s.ground = 1; frame(&s);
    tcal_press_toggle(&s.c, &s.h, &s.t, 0); frame(&s); CHECK(TLA(0, -20, -20, 0));      /* the lever is still forward: full reverse, not only once it moves */
    start(&s, 1, 0, 1, 0); s.lever[0] = -1; frame(&s); tcal_press_hold(&s.h, 0, 1); frame(&s); s.lever[0] = 1; frame(&s); s.ground = 0; frame(&s); frame(&s); CHECK(TLA(0, 0, 0, 0)); s.ground = 1; frame(&s); frame(&s); CHECK(TLA(0, -20, -20, 0));
    /* Go around by command: thrust, and the lever takes over where it is, not in reverse and not at IDLE */
    start(&s, 1, 0, 1, 0); s.lever[0] = -1; frame(&s); tcal_press_toggle(&s.c, &s.h, &s.t, 0); frame(&s); s.lever[0] = 1; frame(&s);
    for (i = 0; i < 4; ++i) { a380x_detent_lever_set(&s.t.reverse[i], 0); a380x_detent_lever_set(&s.t.lever[i], 45); s.t.dirty[i] = 1; }
    frame(&s); CHECK(TLA(45, 45, 45, 45)); s.lever[0] = 0.56; frame(&s); CHECK(TLA(35, 35, 35, 35));
    /* Taxi thrust with a key or the mouse is no go-around: pulling the lever back, still forward from the reverse, is no take-off thrust */
    for (k = 0; k < 2; ++k) {
        start(&s, 1, 0, 1, 0); s.lever[0] = -1; frame(&s); tcal_press_toggle(&s.c, &s.h, &s.t, 0); frame(&s); s.lever[0] = 1; frame(&s); tcal_press_toggle(&s.c, &s.h, &s.t, 0); frame(&s); CHECK(TLA(0, 0, 0, 0));
        if (k) { s.keys = 1; while (s.t.tla[0] < 9) { for (i = 0; i < 4; ++i) s.xp[i].ratio += 0.006; frame(&s); } s.keys = 0; }
        else for (i = 0; i < 4; ++i) { a380x_detent_lever_set(&s.t.lever[i], 9); s.t.dirty[i] = 1; }
        frame(&s); CHECK(fabs(s.t.tla[0] - 9) < 0.4 && fabs(s.t.tla[2] - 9) < 0.4);
        for (; s.lever[0] > -0.9; s.lever[0] -= 0.05) { frame(&s); CHECK(s.t.tla[0] < 9.4 && s.t.tla[2] < 9.4); } s.lever[0] = -1; frame(&s); CHECK(TLA(0, 0, 0, 0));
        s.lever[0] = 0.11; frame(&s); CHECK(TLA(25, 25, 25, 25));
    }
    /* Stowed by a command (levers_idle) with the lever at IDLE: pushed forward it gives thrust, not reverse */
    start(&s, 1, 0, 1, 0); s.lever[0] = -1; frame(&s); tcal_press_toggle(&s.c, &s.h, &s.t, 0); frame(&s); CHECK(TLA(0, -6, -6, 0));
    for (i = 0; i < 4; ++i) { a380x_detent_lever_set(&s.t.reverse[i], 0); a380x_detent_lever_set(&s.t.lever[i], 0); s.t.dirty[i] = 1; }
    frame(&s); s.lever[0] = 0.11; frame(&s); CHECK(TLA(25, 25, 25, 25));
    /* Four levers: only the lever of the reverser waits */
    start(&s, 4, 0, 1, 0); for (i = 0; i < 4; ++i) s.lever[i] = -1; frame(&s); tcal_press_toggle(&s.c, &s.h, &s.t, 0); frame(&s); for (i = 0; i < 4; ++i) s.lever[i] = 0.11; frame(&s);
    tcal_press_toggle(&s.c, &s.h, &s.t, 0); for (k = 0; k < 5; ++k) { s.lever[1] = s.lever[2] = 0.11 + 0.05 * k; frame(&s); } CHECK(TLA(25, 0, 0, 25));
    /* The toggle stows what is out and leaves an engine with forward thrust alone */
    start(&s, 4, 0, 0, 0); tcal_press_toggle(&s.c, &s.h, &s.t, 1); frame(&s); s.xp[2].ratio = 25.0 / 45.0; frame(&s); CHECK(TLA(0, -6, 25, 0)); tcal_press_toggle(&s.c, &s.h, &s.t, 0); frame(&s); CHECK(TLA(0, 0, 25, 0));
    xp_curve = 1;
}
/* Reverse buttons: which engine a button of the quadrant belongs to; with reverse on the axis; a release that was lost */
static void test_buttons(void)
{
    int k; Sim s;
    xp_curve = 0;
    start(&s, 2, 0, 1, 0); s.lever[0] = s.lever[2] = -1; frame(&s);      /* two levers with a button each: thrust_reverse_hold_1 and _2 */
    tcal_press_hold(&s.h, 1, 1); frame(&s); CHECK(TLA(0, -20, 0, 0)); tcal_press_hold(&s.h, 2, 1); frame(&s); CHECK(TLA(0, -20, -20, 0));
    tcal_press_hold(&s.h, 1, 0); frame(&s); CHECK(TLA(0, 0, -20, 0)); tcal_press_hold(&s.h, 2, 0); frame(&s); CHECK(TLA(0, 0, 0, 0));
    tcal_press_toggle(&s.c, &s.h, &s.t, 2); frame(&s); CHECK(TLA(0, 0, -6, 0)); tcal_press_toggle(&s.c, &s.h, &s.t, 2); frame(&s); CHECK(TLA(0, 0, 0, 0));
    tcal_press_hold(&s.h, 3, 1); frame(&s); CHECK(TLA(0, -20, 0, 0)); tcal_press_hold(&s.h, 4, 1); frame(&s); CHECK(TLA(0, -20, -20, 0));     /* the same quadrant set to engines 3 and 4 */
    tcal_press_hold(&s.h, 3, 0); tcal_press_hold(&s.h, 4, 0); frame(&s); CHECK(TLA(0, 0, 0, 0));
    start(&s, 1, 0, 1, 0); s.lever[0] = -1; frame(&s); tcal_press_hold(&s.h, 1, 1); frame(&s); CHECK(TLA(0, -20, -20, 0));     /* one lever for all: its button too */
    start(&s, 4, 0, 1, 0); for (k = 0; k < 4; ++k) s.lever[k] = -1; frame(&s); tcal_press_hold(&s.h, 2, 1); frame(&s); CHECK(TLA(0, -20, 0, 0)); tcal_press_hold(&s.h, 3, 1); frame(&s); CHECK(TLA(0, -20, -20, 0));
    start(&s, 1, 0, 1, 0); s.lever[0] = -1; frame(&s); tcal_press_hold(&s.h, 0, 1); tcal_press_hold(&s.h, 0, 1); frame(&s); tcal_press_hold(&s.h, 0, 0); frame(&s); CHECK(TLA(0, 0, 0, 0));   /* two presses, one release heard */
    start(&s, 2, 1, 1, 0); tcal_press_toggle(&s.c, &s.h, &s.t, 0); frame(&s); CHECK(TLA(0, -6, -6, 0)); s.lever[0] = s.lever[2] = -1; frame(&s); CHECK(TLA(0, -20, -20, 0));   /* and the lever in its own reverse range */
    s.lever[0] = s.lever[2] = -0.49; frame(&s); CHECK(TLA(0, -6, -6, 0)); tcal_press_toggle(&s.c, &s.h, &s.t, 0); frame(&s); CHECK(TLA(0, 0, 0, 0));
    xp_curve = 1;
}
/* X-Plane moves its handle by a small step per frame while a throttle key is held, smaller than a detent is wide */
static void test_keys(void)
{
    int fps, k, i; Sim s;
    for (fps = 5; fps <= 160; fps *= 2) {
        const double step = 0.35 / fps;
        xp_curve = 0; start(&s, 1, 0, 1, 0); s.lever[0] = 0.11; frame(&s); CHECK(TLA(25, 25, 25, 25));
        s.keys = 1; for (k = 0; k < fps; ++k) { for (i = 0; i < 4; ++i) s.xp[i].ratio -= step; frame(&s); } CHECK(fabs(s.t.tla[0] - 9) < 0.2 && s.t.tla[0] == s.t.tla[3]);
        s.keys = 0; for (k = 0; k < 20; ++k) frame(&s); CHECK(fabs(s.t.tla[0] - 9) < 0.2 && NEAR(s.xp[0].ratio, s.xp[2].ratio));
        s.lever[0] = -1; frame(&s); CHECK(TLA(0, 0, 0, 0)); s.keys = 1; for (k = 0; k < fps; ++k) { s.xp[1].ratio += step; frame(&s); } CHECK(s.t.tla[0] == 0 && fabs(s.t.tla[1] - 15.6) < 0.2);      /* throttle_up_2 */
        for (i = 0; i < 4; ++i) s.xp[i].ratio = 0.9; frame(&s); CHECK(s.t.tla[0] == 0 && fabs(s.t.tla[1] - 15.6) < 0.2);      /* a jump is no key */
        s.keys = 0; frame(&s); s.lever[0] = 0.11; frame(&s); CHECK(TLA(25, 25, 25, 25));
        s.keys = 1; for (i = 0; i < 4; ++i) s.xp[i].ratio += 0.012; frame(&s); CHECK(TLA(25, 25, 25, 25)); s.keys = 0; frame(&s); CHECK(NEAR(s.xp[0].ratio, (float)(25.0 / 45.0)));      /* half a detent wide: it falls back in */
    }
    /* X-Plane's own axis writes the handles in every frame, near ours: a key does not hand the levers over to it */
    start(&s, 2, 1, 1, 1); xp_curve = 1; s.lever[0] = s.lever[2] = 0.5; for (k = 0; k < 5; ++k) frame(&s); CHECK(TLA(35, 35, 35, 35));
    s.keys = 1; for (k = 0; k < 10; ++k) { frame(&s); CHECK(TLA(35, 35, 35, 35)); }
    xp_curve = 1;
}
static void test_file(const char *path)
{
    A380XThrottleCal c, r; char whole[2048], cut[2048]; FILE *f; size_t n, i; int bad = 0;
    tcal_defaults(&c, 2); c.on = 1; c.source[0] = 27; c.inverted[2] = 1; c.band[0][TCAL_CLB][0] = -37;
    f = fopen(path, "w"); CHECK(tcal_write(&c, f)); fclose(f);
    memset(&r, 1, sizeof(r)); f = fopen(path, "r"); CHECK(tcal_read(f, &r)); rewind(f); n = fread(whole, 1, sizeof(whole) - 1, f); fclose(f); whole[n] = 0;
    CHECK(!memcmp(&c, &r, sizeof(c)));
    for (i = 0; i < n; ++i) {        /* cut anywhere: refused, except where only the last line's end is missing */
        f = fopen(path, "w"); fwrite(whole, 1, i, f); fclose(f);
        f = fopen(path, "r"); if (tcal_read(f, &r) && i < n - 1 && strncmp(whole + i, "\n", 1)) ++bad; fclose(f);
    }
    CHECK(!bad);
    snprintf(cut, sizeof(cut), "%sx\n", whole); f = fopen(path, "w"); fputs(cut, f); fclose(f); f = fopen(path, "r"); CHECK(!tcal_read(f, &r)); fclose(f);
    remove(path);
}
static void test_invert(void)
{
    A380XThrottleCal c; char e[96];
    tcal_defaults(&c, 1);                                /* CLB and FLX were set with a lever that runs the other way */
    c.band[0][TCAL_CLB][0] = 160; c.band[0][TCAL_CLB][1] = 240; c.band[0][TCAL_FLX][0] = -240; c.band[0][TCAL_FLX][1] = -160;
    CHECK(tcal_error(&c, e, sizeof(e)));
    tcal_invert(&c, 0, 1);
    CHECK(c.inverted[0] && c.band[0][TCAL_CLB][0] == -240 && c.band[0][TCAL_CLB][1] == -160 && c.band[0][TCAL_FLX][0] == 160 && c.band[0][TCAL_FLX][1] == 240);
    CHECK(c.band[0][TCAL_IDLE][0] == -1000 && c.band[0][TCAL_TOGA][1] == 1000 && !tcal_error(&c, e, sizeof(e)));   /* untouched ones stay */
}
/* ---- The page's messages ---- */
static int say(const char *text)
{
    A380XEfbAction a; char line[160];
    snprintf(line, sizeof(line), "7 thr %s", text);
    told[0] = 0;
    return a380x_efb_parse_action(line, &a) && part->action(0, &a);
}
static const char *json(int tablet)
{
    static char text[4096]; A380XEfbJson j;
    a380x_efbj_init(&j, text, sizeof(text)); a380x_efbj_object(&j, NULL); part->json(&j, tablet); a380x_efbj_end(&j, '}');
    CHECK(a380x_efbj_finish(&j) > 0);
    return text;
}
static void run(double seconds) { for (; seconds > 0.0; seconds -= 1.0 / 60.0) tcal_update(1.0 / 60.0); }
static void test_page(const char *folder)
{
    static const char *const good[] = {"axes 1", "axes 4", "axes 2", "rev 0", "rev 1", "toga 0", "toga 1", "lo 1 3 -60", "hi 3 5 1000", "inv 3 1", "inv 3 0",
                                       "find 1", "find 0", "defaults", "apply", "show 1"};
    static const char *const bad[] = {"axes 3", "axes", "axes 1 2", "rev 2", "toga -1", "lo 2 3 5", "lo 1 6 5", "lo 1 -1 5", "lo 1 3 1001", "lo 1 3 5.5", "lo 1 3 x",
                                      "lo 1 3 5 7", "lo 1 3", "inv 1 2", "inv 2 1", "find 5", "find 2", "find -1", "auto 1", "defaults 1", "on", "off", "what", "", "show", "show 1 1", "save 1"};
    char path[700]; FILE *f; int i, n;
    snprintf(mock_prefs, sizeof(mock_prefs), "%s", folder);
    snprintf(path, sizeof(path), "%s/A380X-XP12_throttle.prf", folder); remove(path);
    for (i = 0; i < 500; ++i) { mock_raw[i] = -0.01f; mock_assign[i] = 0; }
    mock_assign[26] = 20; mock_assign[27] = 21; mock_raw[26] = 0.2545f; mock_raw[27] = 0.0f;
    tcal_init();
    CHECK(part && !strcmp(part->key, "thr") && !strcmp(json(0), "{\"on\":false,\"saved\":false}"));
    n = mock_reads; told[0] = 0; run(4.9); CHECK(!told[0] && mock_reads == n);          /* nothing to do: nothing is read */
    run(0.2); CHECK(told_kind == A380X_EFB_NOTICE && !strcmp(told, "Engines 3 and 4 have no lever: Settings > Sim Options > Throttle Detents")); told[0] = 0; run(10); CHECK(!told[0]);
    /* both tablets are dark after loading: the log has it, the pilot when he has switched one on (it starts for 2.5 s), once, and only if it is still true */
    shown = 0; tcal_init(); mock_log[0] = 0; run(5.1); CHECK(!told[0] && strstr(mock_log, "no lever for engines 3 and 4")); n = mock_reads; mock_log[0] = 0; run(60); CHECK(!told[0] && mock_reads == n);
    shown = 1; run(3); CHECK(!told[0]); shown = 0; run(1); shown = 1; run(3.9); CHECK(!told[0]); run(0.2); CHECK(strstr(told, "Engines 3 and 4 have no lever") && !mock_log[0]); told[0] = 0; run(60); CHECK(!told[0]);
    shown = 0; tcal_init(); run(6); mock_assign[28] = 22; mock_raw[28] = 0; shown = 1; run(20); CHECK(!told[0]); mock_assign[28] = 0; mock_raw[28] = -0.01f;
    /* the settings of a quadrant that is not plugged in: no lever at all, so no word about engines 3 and 4 */
    mock_raw[26] = mock_raw[27] = -0.01f; tcal_init(); run(6); CHECK(!told[0] && tcal.edit.axes == 1); mock_raw[26] = 0.2545f; mock_raw[27] = 0.0f; tcal_init(); run(6); told[0] = 0;
    CHECK(say("show 1") && !strcmp(json(1), "{\"on\":false,\"saved\":false}"));         /* the other tablet does not show the page */
    CHECK(!strcmp(json(0), "{\"on\":false,\"saved\":false,\"axes\":2,\"rev\":true,\"toga\":true,\"find\":0,\"in\":[-491,-491,-1000,-1000],\"tla\":[0,0,-200,0],"
                           "\"as\":[20,20,21,21],\"inv\":[0,0,0,0],\"lim\":[[-1000,-950,-850,-750,-550,-450,-50,50,450,550,950,1000],[-1000,-950,-850,-750,-550,-450,-50,50,450,550,950,1000],"
                           "[-1000,-950,-850,-750,-550,-450,-50,50,450,550,950,1000],[-1000,-950,-850,-750,-550,-450,-50,50,450,550,950,1000]],\"err\":\"\",\"msg\":\"This calibration is not in use yet: press Save and Apply.\"}"));
    for (i = 0; i < (int)(sizeof(bad) / sizeof(bad[0])); ++i) { if (say(bad[i])) printf("accepted: %s\n", bad[i]); CHECK(!say(bad[i]) && !told[0]); }
    for (i = 0; i < (int)(sizeof(good) / sizeof(good[0])); ++i) { if (!say(good[i])) printf("refused: %s\n", good[i]); CHECK(!told[0]); }
    CHECK(tcal.used.on && tcal.edit.axes == 2 && !fopen(path, "r"));                     /* applied, not saved */
    CHECK(say("off") && !tcal.used.on && !tcal.saved && !say("on") && !fopen(path, "r") && say("apply") && tcal.used.on);     /* and back to X-Plane's settings without a file */
    CHECK(say("load") && told_kind == A380X_EFB_REFUSAL && !strcmp(told, "No throttle calibration has been saved yet"));
    tcal.engines = 1; CHECK(strstr(json(0), "\"msg\":\"The engines are running: they follow the levers while you calibrate.\"")); tcal.engines = 0;
    /* a lever found, its CLB set for both of its engines, saved */
    CHECK(say("find 3")); mock_raw[27] = 0.6f; run(0.1); CHECK(tcal.edit.source[2] == 27 && strstr(json(0), "\"find\":0") && strstr(json(0), "is not in use yet"));
    tcal.engines = 1; CHECK(strstr(json(0), "is not in use yet")); tcal.engines = 0;      /* also with running engines: he would think it is active */
    CHECK(say("lo 3 3 150") && say("hi 3 3 250") && tcal.edit.band[3][TCAL_CLB][0] == 150 && tcal.edit.band[0][TCAL_CLB][0] == -50 && tcal.used.band[3][TCAL_CLB][0] == -50);
    CHECK(say("lo 3 4 200") && strstr(json(0), "\"err\":\"Axis 2: CLB and FLX/MCT are too close together\""));
    CHECK(say("apply") && told_kind == A380X_EFB_REFUSAL && !strcmp(told, "Axis 2: CLB and FLX/MCT are too close together") && tcal.used.band[3][TCAL_CLB][0] == -50);
    CHECK(say("save") && told_kind == A380X_EFB_REFUSAL && !fopen(path, "r"));
    CHECK(say("lo 3 4 450") && say("save") && told_kind == A380X_EFB_NOTICE && tcal.used.band[3][TCAL_CLB][0] == 150 && strstr(json(0), "\"on\":true,\"saved\":true") && strstr(json(0), "\"msg\":\"\""));
    /* a lever that is not there has no position to set a detent from; saved all the same, but not with "in use" */
    mock_raw[27] = -0.01f; run(0.1); CHECK(say("lo 3 3 -50") && told_kind == A380X_EFB_REFUSAL && !strcmp(told, "Axis 2 has no lever: press Detect Axis 2") && tcal.edit.band[2][TCAL_CLB][0] == 150);
    CHECK(say("save") && told_kind == A380X_EFB_NOTICE && !strcmp(told, "The throttle calibration is saved, but axis 2 has no lever")); mock_raw[27] = 0.6f; run(0.1); CHECK(say("save") && strstr(told, "saved and in use"));
    /* the next start of X-Plane */
    tcal_init(); CHECK(tcal.used.on && tcal.saved && tcal.used.source[2] == 27 && strstr(mock_log, "is in use"));
    told[0] = 0; run(6); CHECK(!told[0]);                                                /* calibrated: no hint */
    mock_raw[27] = -0.01f; tcal_init(); told[0] = 0; run(6); CHECK(told_kind == A380X_EFB_NOTICE && strstr(told, "A throttle lever is missing") && strstr(mock_log, "plugged in elsewhere")); mock_raw[27] = 0.6f;
    CHECK(say("off") && !tcal.used.on && tcal.saved); tcal_init(); CHECK(!tcal.used.on && tcal.saved && strstr(mock_log, "switched off"));
    CHECK(say("on") && tcal.used.on); tcal_init(); CHECK(tcal.used.on);
    CHECK(say("defaults") && tcal.edit.band[2][TCAL_CLB][0] == -50 && say("load") && tcal.edit.band[2][TCAL_CLB][0] == 150);
    /* the bars: at most ten new frames per second; after five seconds without the page nothing more */
    CHECK(say("show 1")); touches = 0;
    for (i = 0; i < 120; ++i) { mock_raw[26] = 0.3f + 0.004f * (float)i; tcal_update(1.0 / 60.0); }
    CHECK(touches >= 15 && touches <= 21);
    run(0.5); touches = 0; run(2); CHECK(!touches);                                      /* the lever rests */
    CHECK(say("find 1") && tcal.find.left > 0.0); run(3.5); CHECK(!strcmp(json(0), "{\"on\":true,\"saved\":true}") && tcal.find.left <= 0.0);
    CHECK(say("show 1") && say("find 1")); for (i = 0; i < 11; ++i) { CHECK(say("show 1")); run(2); } CHECK(strstr(json(0), "\"msg\":\"No lever has moved far enough. Try again.\""));
    CHECK(say("show 0") && say("show 1") && strstr(json(0), "\"msg\":\"\""));           /* gone with the page */
    /* X-Plane's preferences folder cannot be written: used, but the pilot is told */
    snprintf(mock_prefs, sizeof(mock_prefs), "%s/missing", folder);
    CHECK(say("save") && told_kind == A380X_EFB_REFUSAL && strstr(told, "cannot be saved") && tcal.used.on);
    snprintf(mock_prefs, sizeof(mock_prefs), "%s", folder);
    CHECK((f = fopen(path, "w"))); fputs("A380X_THROTTLE 1\non 1\n", f); fclose(f);
    tcal_init(); CHECK(!tcal.used.on && !tcal.saved && strstr(mock_log, "cannot be read"));
    CHECK(say("load") && told_kind == A380X_EFB_REFUSAL && !strcmp(told, "The saved throttle calibration cannot be read"));
    /* one lever that X-Plane uses for all engines: no hint, one axis, reverse by button */
    remove(path); mock_assign[26] = 4; mock_assign[27] = 0; tcal_init(); told[0] = 0; run(6); CHECK(!told[0]);
    CHECK(say("show 1") && tcal.edit.axes == 1 && !tcal.edit.reverse && tcal.axis[0] == 26);
    CHECK(say("rev 1") && tcal.edit.band[0][TCAL_IDLE][0] == -550 && say("rev 0") && tcal.edit.band[0][TCAL_IDLE][0] == -1000);    /* untouched detents follow the switch */
    CHECK(say("hi 1 3 160") && say("rev 1") && tcal.edit.band[0][TCAL_CLB][1] == 160);   /* set ones do not */
    /* levers that run the other way, CLB set for two of them, then four: the new ones begin with the detents and the direction of their neighbour */
    tcal_defaults(&tcal.edit, 2); CHECK(say("inv 1 1") && say("inv 3 1") && say("lo 1 3 150") && say("hi 1 3 250") && say("axes 4"));
    for (i = 0; i < 4; ++i) CHECK(tcal.edit.inverted[i] == 1 && tcal.edit.band[i][TCAL_CLB][0] == (i < 2 ? 150 : -50));
    CHECK(say("inv 2 0") && say("axes 2") && tcal.edit.inverted[0] && say("axes 4") && tcal.edit.inverted[1]);      /* two again: both engines follow the left lever */
}
int main(int argc, char **argv)
{
    char path[700];
    if (argc < 2) return 2;
    snprintf(path, sizeof(path), "%s/file.prf", argv[1]);
    test_map(); test_axes(); test_find(); test_invert(); test_quadrant(); test_hands(); test_reverse_ends(); test_buttons(); test_keys(); test_file(path); test_page(argv[1]);
    printf("throttle calibration: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
