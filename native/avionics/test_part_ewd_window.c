/* SPDX-License-Identifier: GPL-3.0-or-later
 * The window of the Engine / Warning Display (a380x_ewd_window.inc) with the real drawing of test_ewd_render.c: the same
 * picture as in the panel at any size and shape, the lines as wide as they should be on a screen with fine pixels, and what
 * happens on its commands, in virtual reality, without the plugin and at the end. X-Plane is a small model. */
#define main ewd_render_main
#include "test_ewd_render.c"
#undef main
#include "XPLMDataAccess.h"
#include "XPLMDisplay.h"
#include "XPLMGraphics.h"
#include "XPLMMenus.h"
#include "XPLMUtilities.h"
#include "a380x_elec.h"

static int checks, errors;
#define CHECK(c) do { ++checks; if (!(c)) { ++errors; fprintf(stderr, "line %d: %s\n", __LINE__, #c); } } while (0)

/* ---- X-Plane: one window, two commands, one menu ---- */
static struct { XPLMCreateWindow_t p; int alive, made, visible, mode, front, limits, max_w, max_h, no_window; char title[64]; } win;
static struct { int l, t, r, b; } screen = {0, 1440, 2560, 0};
XPLMWindowID XPLMCreateWindowEx(XPLMCreateWindow_t *p)
{
    if (win.no_window) return NULL;
    assert(!win.alive && p->structSize == sizeof(*p));
    win.p = *p; win.alive = 1; win.visible = p->visible; win.mode = xplm_WindowPositionFree; ++win.made;
    return &win;
}
void XPLMDestroyWindow(XPLMWindowID w) { assert(w == &win && win.alive); win.alive = win.visible = 0; }
void XPLMGetWindowGeometry(XPLMWindowID w, int *l, int *t, int *r, int *b)
{ assert(w == &win && win.alive); *l = win.p.left; *t = win.p.top; *r = win.p.right; *b = win.p.bottom; }
void XPLMSetWindowGeometry(XPLMWindowID w, int l, int t, int r, int b)
{ assert(w == &win && win.alive && r > l && t > b && win.mode == xplm_WindowPositionFree); win.p.left = l; win.p.top = t; win.p.right = r; win.p.bottom = b; }
void XPLMGetAllMonitorBoundsGlobal(XPLMReceiveMonitorBoundsGlobal_f f, void *refcon) { (void)f; (void)refcon; }   /* X-Plane in a window */
void XPLMGetMouseLocationGlobal(int *x, int *y) { *x = *y = 0; }
void XPLMGetScreenBoundsGlobal(int *l, int *t, int *r, int *b) { *l = screen.l; *t = screen.t; *r = screen.r; *b = screen.b; }
void XPLMSetWindowPositioningMode(XPLMWindowID w, XPLMWindowPositioningMode m, int monitor)
{
    assert(w == &win && win.alive && monitor == -1);
    if (win.mode == xplm_WindowVR && m != xplm_WindowVR) { win.p.left -= 9000; win.p.right -= 9000; }   /* the SDK does not say where it is after the headset */
    win.mode = m;
}
void XPLMSetWindowResizingLimits(XPLMWindowID w, int a, int b, int c, int d)
{ assert(w == &win && a < c && b < d); win.limits = a * 4 == b * 3 && c * 4 == d * 3; win.max_w = c; win.max_h = d; }
void XPLMSetWindowTitle(XPLMWindowID w, const char *s) { assert(w == &win); snprintf(win.title, sizeof(win.title), "%s", s); }
void XPLMSetWindowIsVisible(XPLMWindowID w, int v) { assert(w == &win && win.alive); win.visible = v; }
int XPLMGetWindowIsVisible(XPLMWindowID w) { assert(w == &win && win.alive); return win.visible; }
void XPLMBringWindowToFront(XPLMWindowID w) { assert(w == &win && win.visible); ++win.front; }
int XPLMIsWindowInFront(XPLMWindowID w) { assert(w == &win); return win.front > 0; }

static struct Command { char name[64], text[96]; XPLMCommandCallback_f f; } cmd[4];
static int commands, no_commands, vr, has_vr = 1, menu_items;
static char logged[256], menu_text[2][64];
XPLMCommandRef XPLMCreateCommand(const char *name, const char *text)
{
    int i = 0;
    if (no_commands) return NULL;
    while (i < commands && strcmp(cmd[i].name, name)) ++i;          /* a command outlives the plugin that made it */
    if (i == commands) { assert(commands < 4); snprintf(cmd[commands].name, 64, "%s", name); snprintf(cmd[commands++].text, 96, "%s", text); }
    return &cmd[i];
}
void XPLMRegisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f f, int before, void *ref) { struct Command *k = c; assert(!k->f && before == 1 && !ref); k->f = f; }
void XPLMUnregisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f f, int before, void *ref) { struct Command *k = c; assert(k->f == f && before == 1 && !ref); k->f = NULL; }
int XPLMAppendMenuItemWithCommand(XPLMMenuID m, const char *s, XPLMCommandRef c) { assert(m && c); snprintf(menu_text[menu_items & 1], 64, "%s", s); return menu_items++; }
XPLMDataRef XPLMFindDataRef(const char *name) { assert(!strcmp(name, "sim/graphics/VR/enabled")); return has_vr ? &vr : NULL; }
int XPLMGetDatai(XPLMDataRef r) { return *(int *)r; }
void XPLMDebugString(const char *s) { snprintf(logged, sizeof(logged), "%s", s); }
void XPLMSetGraphicsState(int fog, int tex, int light, int alpha, int blend, int depth, int write) { assert(!fog && !tex && !light && !alpha && blend && !depth && !write); }
static void run(const char *name) { XPLMCommandRef c = XPLMCreateCommand(name, ""); struct Command *k = c; if (k->f) { k->f(c, xplm_CommandBegin, NULL); k->f(c, xplm_CommandContinue, NULL); k->f(c, xplm_CommandEnd, NULL); } }
#define POPUP "a380x/xp12/ewd/popup"
#define POPOUT "a380x/xp12/ewd/popout"

/* ---- OpenGL: what the window itself asks of it (the display's own calls are caught in test_ewd_render.c) ---- */
typedef unsigned char GLboolean;
typedef unsigned int GLenum;
typedef int GLint;
typedef float GLfloat;
enum { GL_FALSE, GL_TRUE, GL_QUADS = 7, GL_CULL_FACE = 0x0B44, GL_VIEWPORT = 0x0BA2, GL_MODELVIEW_MATRIX = 0x0BA6, GL_PROJECTION_MATRIX = 0x0BA7 };
static struct { int cull, depth, scopes, open_scope, alpha_kept, quads, corners, bx[4], by[4], view; float x, y, scale, color[4], projection, model; } gl = {.cull = 1};
static GLboolean glIsEnabled(GLenum c) { assert(c == GL_CULL_FACE); return (GLboolean)gl.cull; }
static void glEnable(GLenum c) { assert(c == GL_CULL_FACE); gl.cull = 1; }
static void glDisable(GLenum c) { assert(c == GL_CULL_FACE); gl.cull = 0; }
static void glColor4f(float r, float g, float b, float a) { gl.color[0] = r; gl.color[1] = g; gl.color[2] = b; gl.color[3] = a; }
static void glColorMask(int r, int g, int b, int a) { assert(r && g && b); gl.alpha_kept = !a; }
static void glPushMatrix(void) { assert(!gl.depth); ++gl.depth; gl.x = gl.y = 0; gl.scale = 1; }
static void glPopMatrix(void) { assert(gl.depth == 1); --gl.depth; }
static void glTranslatef(float x, float y, float z) { assert(gl.depth && z == 0); gl.x += gl.scale * x; gl.y += gl.scale * y; }
static void glScalef(float x, float y, float z) { assert(gl.depth && x == y && z == 1); gl.scale *= x; }
static void glGetIntegerv(GLenum n, GLint *v) { assert(n == GL_VIEWPORT); v[0] = v[1] = 0; v[2] = gl.view; v[3] = gl.view; }
static void glGetFloatv(GLenum n, GLfloat *v) { v[0] = n == GL_PROJECTION_MATRIX ? gl.projection : gl.model; }
static void gb_scope_begin(void) { assert(!gl.open_scope && gl.depth == 1 && gl.alpha_kept && !gl.cull); gl.open_scope = 1; ++gl.scopes; }
static void gb_scope_end(void) { assert(gl.open_scope); gl.open_scope = 0; }
static void quad_begin(GLenum mode) { assert(mode == GL_QUADS && !gl.color[0] && !gl.color[1] && !gl.color[2] && gl.color[3] == 1); gl.corners = 0; }
static void quad_corner(int x, int y) { assert(gl.corners < 4); gl.bx[gl.corners] = x; gl.by[gl.corners++] = y; }
static void quad_end(void) { assert(gl.corners == 4 && !gl.open_scope); ++gl.quads; }

/* ---- what the plugin has before the window ---- */
#include "a380x_avionics_popup.h"
static int plugin_enabled = 1, boots;
static struct { XPLMMenuID menu; float ewd_brightness; } sda = {(XPLMMenuID)&screen, 1};
static EwdData ewd;
static void sda_filter_ewd(EwdData *out, const EwdData *in) { *out = *in; if (out->warning_count > 2) --out->warning_count; }   /* the last one was cancelled */
static int cds_overlay(int du, float x, float y, float w, float h) { assert(du == A380X_ELN_DU_EWD && !x && !y && w == 768 && h == 1024 && gl.open_scope); ++boots; return 0; }
#define glBegin(mode) quad_begin(mode)
#define glEnd() quad_end()
#define glVertex2i(x, y) quad_corner(x, y)
#include "a380x_ewd_window.inc"
#undef glBegin
#undef glEnd

/* The window's picture against the panel's: the same things in the same order, only the lines follow scale and pixels. */
static Capture panel[sizeof(captures) / sizeof(captures[0])];
static CapturedPolygon panel_polygons[sizeof(polygons) / sizeof(polygons[0])];
static void same_picture(const EwdData *data, float brightness, float wide)
{
    static EwdData shown;
    size_t i, n;
    int quads = gl.quads, scopes = gl.scopes, overlays = boots;
    float w = (float)(win.p.right - win.p.left), h = (float)(win.p.top - win.p.bottom), scale;
    sda_filter_ewd(&shown, data);
    ewd_brightness = brightness;
    render(&shown);
    n = capture_count;
    memcpy(panel, captures, n * sizeof(panel[0]));
    memcpy(panel_polygons, polygons, sizeof(polygons));
    ewd = *data; sda.ewd_brightness = brightness; ewd_brightness = -1;
    capture_count = polygon_count = 0;
    win.p.drawWindowFunc(&win, NULL);
    CHECK(capture_count == n && n > 1);
    for (i = 0; i < n && i < capture_count; ++i) {
        int same = panel[i].kind != CAPTURE_LINE || fabsf(panel[i].width * wide - captures[i].width) < .001f;
        panel[i].width = captures[i].width = 0;                       /* only a line has one */
        same &= !memcmp(&panel[i], &captures[i], sizeof(panel[i]));
        CHECK(same);
        if (!same) break;
    }
    CHECK(!memcmp(panel_polygons, polygons, polygon_count * sizeof(polygons[0])));
    /* the whole window black, once; then the whole display, as large as it can be, in the middle */
    CHECK(gl.quads == quads + 1 && gl.scopes == scopes + 1 && boots == overlays + 1);
    CHECK(gl.bx[0] == win.p.left && gl.by[0] == win.p.bottom && gl.bx[1] == win.p.right && gl.by[1] == win.p.bottom);
    CHECK(gl.bx[2] == win.p.right && gl.by[2] == win.p.top && gl.bx[3] == win.p.left && gl.by[3] == win.p.top);
    scale = fminf(w / 768, h / 1024);
    CHECK(fabsf(gl.scale - scale) < 1e-5f && (fabsf(scale * 768 - w) < .01f || fabsf(scale * 1024 - h) < .01f));
    CHECK(fabsf(gl.x - (float)win.p.left - (w - scale * 768) / 2) < .01f && fabsf(gl.y - (float)win.p.bottom - (h - scale * 1024) / 2) < .01f);
    /* and everything as it was found */
    CHECK(gl.cull == 1 && !gl.depth && !gl.open_scope && !gl.alpha_kept && line_width == 1 && ewd_line_scale == 1);
    CHECK(gl.color[0] == 1 && gl.color[1] == 1 && gl.color[2] == 1 && gl.color[3] == 1);
}
static void size_of_window(int l, int b, int w, int h) { win.p.left = l; win.p.bottom = b; win.p.right = l + w; win.p.top = b + h; }

int main(void)
{
    EwdData pictures[4] = {inactive_data(), normal_data(), warning_data(), procedure_data()}, dark;
    int i, l, t, r, b, quads;
    gl.view = 2560; gl.projection = 2.0f / 2560; gl.model = 1;

    /* nothing before it is asked for; both commands and both menu entries */
    ewdw_init();
    CHECK(!win.made && commands == 2 && cmd[0].f && cmd[1].f && menu_items == 2 && !logged[0]);
    CHECK(strstr(cmd[0].text, "E/WD") && strstr(cmd[1].text, "second screen") && strlen(cmd[1].text) < 90);
    CHECK(!strcmp(menu_text[0], "Pop up Engine / Warning Display") && strstr(menu_text[1], "Pop out"));
    ewdw_hide(); ewdw_vr(1);
    CHECK(!win.made);

    /* open: 80 % of the screen high, 3:4, on the screen; close; open: where and as large as the pilot left it */
    run(POPUP);
    CHECK(win.made == 1 && win.visible && win.mode == xplm_WindowPositionFree && win.front == 1 && win.limits);
    CHECK(win.p.top - win.p.bottom == 1152 && win.p.right - win.p.left == 864 && win.p.left == 40 && win.p.top == 1380);
    CHECK(strstr(win.title, "Warning Display") && win.p.decorateAsFloatingWindow == xplm_WindowDecorationRoundRectangle);
    run(POPUP);
    CHECK(!win.visible && win.alive);
    size_of_window(700, 300, 600, 800);
    run(POPUP);
    CHECK(win.visible && win.made == 1 && win.p.left == 700 && win.p.bottom == 300 && win.p.right == 1300 && win.p.top == 1100);
    run(POPUP);
    size_of_window(5000, 300, 600, 800);          /* the second screen is gone */
    run(POPUP);
    XPLMGetWindowGeometry(&win, &l, &t, &r, &b);
    CHECK(l >= screen.l && r <= screen.r && b >= screen.b && t <= screen.t && (r - l) * 4 == (t - b) * 3);

    /* the picture: half, whole and large, wide and high windows, on a screen with fine pixels, dimmed */
    for (i = 0; i < 4; ++i) {
        size_of_window(100, 50, 384, 512); same_picture(&pictures[i], 1, .5f);
        size_of_window(-1300, -40, 768, 1024); same_picture(&pictures[i], 1, 1);
        size_of_window(3, 7, 1536, 2048); same_picture(&pictures[i], .45f, 2);
        size_of_window(100, 50, 1200, 512); same_picture(&pictures[i], 1, .5f);
        size_of_window(100, 50, 384, 1300); same_picture(&pictures[i], 1, .5f);
        gl.view = 5120; same_picture(&pictures[i], 1, 1);
        gl.projection = NAN; same_picture(&pictures[i], 1, .5f);      /* no useful answer: one pixel for one unit */
        gl.projection = 0; same_picture(&pictures[i], 1, .5f);
        gl.view = 2560; gl.projection = 2.0f / 2560;
    }
    /* not powered, and without the plugin: a black window, no display drawn over it */
    dark = pictures[1]; dark.powered = 0; ewd = dark; capture_count = 0;
    win.p.drawWindowFunc(&win, NULL);
    CHECK(capture_count == 1 && captures[0].kind == CAPTURE_RECT && same_color(captures[0].color, (Color){0, 0, 0}));
    ewd = pictures[1]; capture_count = 0; quads = gl.quads; plugin_enabled = 0;
    win.p.drawWindowFunc(&win, NULL);
    CHECK(capture_count == 0 && gl.quads == quads + 1 && gl.cull == 1);
    run(POPUP);
    CHECK(win.visible);
    plugin_enabled = 1;
    size_of_window(0, 0, 0, 0); capture_count = 0;
    win.p.drawWindowFunc(&win, NULL);
    CHECK(capture_count == 0);
    size_of_window(100, 50, 384, 512);
    gl.cull = 0; win.p.drawWindowFunc(&win, NULL); CHECK(!gl.cull); gl.cull = 1;

    /* clicks and the wheel stay in the window; a click brings it to the front */
    win.front = 0;
    CHECK(win.p.handleMouseClickFunc(&win, 200, 200, xplm_MouseDown, NULL) == 1 && win.front == 1);
    CHECK(win.p.handleMouseClickFunc(&win, 200, 200, xplm_MouseDrag, NULL) == 1 && win.p.handleMouseClickFunc(&win, 200, 200, xplm_MouseUp, NULL) == 1 && win.front == 1);
    CHECK(win.p.handleRightClickFunc(&win, 200, 200, xplm_MouseUp, NULL) == 1 && win.p.handleMouseWheelFunc(&win, 200, 200, 0, 1, NULL) == 1);
    CHECK(win.p.handleCursorFunc(&win, 200, 200, NULL) == xplm_CursorArrow);
    win.p.handleKeyFunc(&win, 'a', 0, 0, NULL, 0);

    /* outside X-Plane, from the open window and from none; the pop-up command closes it and opens it inside again */
    run(POPOUT); CHECK(win.visible && win.mode == xplm_WindowPopOut);
    run(POPOUT); CHECK(win.visible && win.mode == xplm_WindowPopOut);
    run(POPUP); CHECK(!win.visible);
    run(POPOUT); CHECK(win.visible && win.mode == xplm_WindowPopOut);
    win.visible = 0;                              /* closed with the button of the operating system */
    run(POPUP); CHECK(win.visible && win.mode == xplm_WindowPositionFree);

    /* virtual reality: an open window goes along and comes back; opened there it is in the headset at once */
    ewdw_vr(1); CHECK(win.mode == xplm_WindowVR);
    vr = 1;
    run(POPUP); CHECK(!win.visible);
    run(POPUP); CHECK(win.visible && win.mode == xplm_WindowVR);
    run(POPOUT); CHECK(win.visible && win.mode == xplm_WindowVR);
    ewdw_vr(0); vr = 0; CHECK(win.mode == xplm_WindowPositionFree);
    XPLMGetWindowGeometry(&win, &l, &t, &r, &b);
    CHECK(l >= screen.l && r <= screen.r && b >= screen.b && t <= screen.t && (r - l) * 4 == (t - b) * 3);    /* and is on the screen again */
    ewdw_hide(); ewdw_vr(1); CHECK(!win.visible && win.mode == xplm_WindowPositionFree);

    /* the end, and the plugin loaded again with the next aircraft */
    ewdw_shutdown();
    CHECK(!win.alive && !cmd[0].f && !cmd[1].f && !ewdw.window);
    has_vr = 0; menu_items = 0; sda.menu = NULL;
    ewdw_init();
    CHECK(commands == 2 && cmd[0].f && !menu_items);
    run(POPOUT); CHECK(win.made == 2 && win.visible && win.mode == xplm_WindowPopOut);
    ewdw_shutdown();
    CHECK(!win.alive);

    /* 5K and 8K screens: the window that opens is as large as its own limits allow */
    for (i = 0; i < 2; ++i) {
        screen.r = i ? 7680 : 5120; screen.t = i ? 4320 : 2880;
        ewdw_init(); run(POPUP);
        CHECK(win.p.top - win.p.bottom == screen.t * 4 / 5 && win.p.top - win.p.bottom <= win.max_h && win.p.right - win.p.left <= win.max_w);
        ewdw_shutdown();
    }
    screen.r = 2560; screen.t = 1440;

    /* X-Plane gives no window, or no commands: one line in the log, nothing else happens */
    ewdw_init();
    win.no_window = 1; run(POPUP); CHECK(!ewdw.window && strstr(logged, "E/WD"));
    win.no_window = 0; run(POPUP); CHECK(win.visible);
    ewdw_shutdown();
    no_commands = 1; sda.menu = (XPLMMenuID)&screen;
    ewdw_init(); ewdw_shutdown();
    CHECK(!menu_items && !win.alive);

    printf("E/WD window: %d checks, %d failed\n", checks, errors);
    return errors != 0;
}
