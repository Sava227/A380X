/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_monitor.h: windows open on one monitor, whatever lies beside it. */
#include <stdio.h>
#define GL_QUADS 7                     /* the bezel in the same header draws; nothing is drawn here */
static void glBegin(int m) { (void)m; }
static void glEnd(void) {}
static void glVertex2f(float x, float y) { (void)x; (void)y; }
static void glColor4f(float r, float g, float b, float a) { (void)r; (void)g; (void)b; (void)a; }
#include "a380x_avionics_popup.h"

static int mouse_x, mouse_y, monitors[3][4], n_monitors, frame[4], failed, checks, geometry[4];
#define CHECK(c) do { ++checks; if (!(c)) { failed = 1; printf("line %d: %s\n", __LINE__, #c); } } while (0)

void XPLMGetMouseLocationGlobal(int *x, int *y) { *x = mouse_x; *y = mouse_y; }
void XPLMGetScreenBoundsGlobal(int *l, int *t, int *r, int *b) { *l = frame[0]; *t = frame[1]; *r = frame[2]; *b = frame[3]; }
void XPLMGetAllMonitorBoundsGlobal(XPLMReceiveMonitorBoundsGlobal_f f, void *refcon)
{ for (int i = 0; i < n_monitors; ++i) f(i, monitors[i][0], monitors[i][1], monitors[i][2], monitors[i][3], refcon); }
void XPLMSetGraphicsState(int a, int b, int c, int d, int e, int f, int g) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; }
static void get(XPLMAvionicsID id, int *l, int *t, int *r, int *b) { (void)id; *l = geometry[0]; *t = geometry[1]; *r = geometry[2]; *b = geometry[3]; }
static void set(XPLMAvionicsID id, int l, int t, int r, int b) { (void)id; geometry[0] = l; geometry[1] = t; geometry[2] = r; geometry[3] = b; }
static int shows(int l, int t, int r, int b) { int a[4]; a380x_monitor_bounds(a, a + 1, a + 2, a + 3); return a[0] == l && a[1] == t && a[2] == r && a[3] == b; }
static void put(int *to, int l, int t, int r, int b) { to[0] = l; to[1] = t; to[2] = r; to[3] = b; }

int main(void)
{
    int some = 0; XPLMAvionicsID id = &some;
    put(frame, 0, 1440, 4480, 0);                                   /* a large monitor and, right of it, a smaller one that stands lower */
    CHECK(shows(0, 1440, 4480, 0));                                 /* X-Plane in a window: it names no monitor */
    put(monitors[0], 0, 1440, 2560, 0); put(monitors[1], 2560, 1080, 4480, 0); n_monitors = 2;
    mouse_x = 300; mouse_y = 200; CHECK(shows(0, 1440, 2560, 0));
    mouse_x = 2560; CHECK(shows(2560, 1080, 4480, 0));               /* the first column of the second one */
    mouse_y = 1200; CHECK(shows(0, 1440, 2560, 0));                  /* in the gap above it: the first one */
    mouse_x = -50; CHECK(shows(0, 1440, 2560, 0));                   /* on another program's screen */
    put(monitors[2], -10, 10, 0, 0); n_monitors = 3; mouse_x = -5; mouse_y = 5; CHECK(shows(0, 1440, 2560, 0));   /* no monitor is that small */
    n_monitors = 2;

    /* a pop-up that has no place yet: whole on the monitor with the mouse, each side at its edge */
    mouse_x = 3000; mouse_y = 500;
    put(geometry, 0, 0, 0, 0); a380x_fit_popup(id, 0, get, set); CHECK(geometry[0] == 2600 && geometry[1] == 1020 && geometry[1] - geometry[3] == 864 && geometry[3] > 0);
    put(geometry, 0, 0, 0, 0); a380x_fit_popup(id, 1, get, set); CHECK(geometry[2] == 4440 && geometry[0] > 2560);
    /* one that the pilot has put somewhere stays there, also on the other monitor and across both */
    put(geometry, 100, 900, 700, 100); a380x_fit_popup(id, 1, get, set); CHECK(geometry[0] == 100 && geometry[1] == 900 && geometry[3] == 100);
    put(geometry, 2300, 1000, 2900, 200); a380x_fit_popup(id, 0, get, set); CHECK(geometry[0] == 2300 && geometry[1] == 1000);
    /* its monitor is gone: back to where it can be seen */
    put(frame, 0, 1440, 2560, 0); n_monitors = 1; mouse_x = 10;
    put(geometry, 3000, 1000, 3600, 200); a380x_fit_popup(id, 0, get, set); CHECK(geometry[0] == 40 && geometry[2] <= 2560);
    printf("windows on one monitor of several: %d checks %s\n", checks, failed ? "FAILED" : "passed");
    return failed;
}
