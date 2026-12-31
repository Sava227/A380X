/* SPDX-License-Identifier: GPL-3.0-or-later
 * The monitor on which a window of the cockpit opens. XPLMGetScreenBoundsGlobal is the frame around all monitors that
 * X-Plane fills: with two of them its middle is the seam, and its height can be more than one of them shows. So a new
 * window takes the monitor with the mouse, because the pilot has just pressed something there, else X-Plane's first one.
 * When X-Plane runs in a window it names no monitor; the frame is that window then. */
#ifndef A380X_MONITOR_H
#define A380X_MONITOR_H
#include "XPLMDisplay.h"

typedef struct { int mouse_x, mouse_y, found, left, top, right, bottom; } A380XMonitor;

static inline void a380x_monitor_seen(int index, int left, int top, int right, int bottom, void *refcon)
{
    A380XMonitor *m = (A380XMonitor *)refcon;
    const int here = m->mouse_x >= left && m->mouse_x < right && m->mouse_y >= bottom && m->mouse_y < top;
    (void)index;
    if (right - left < 200 || top - bottom < 200 || (m->found && !here)) return;
    m->found = 1; m->left = left; m->top = top; m->right = right; m->bottom = bottom;
}

static inline void a380x_monitor_bounds(int *left, int *top, int *right, int *bottom)
{
    A380XMonitor m = {0, 0, 0, 0, 0, 0, 0};
    XPLMGetMouseLocationGlobal(&m.mouse_x, &m.mouse_y);
    XPLMGetAllMonitorBoundsGlobal(a380x_monitor_seen, &m);
    if (m.found) { *left = m.left; *top = m.top; *right = m.right; *bottom = m.bottom; }
    else XPLMGetScreenBoundsGlobal(left, top, right, bottom);
}

#endif
