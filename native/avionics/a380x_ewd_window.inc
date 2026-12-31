/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The Engine / Warning Display in a window of its own (docs/EWD_DEVELOPMENT.md). The other screens are X-Plane cockpit
 * devices, which bring their pop-up along; this one is drawn straight into the panel. The window is made when it is opened
 * for the first time. Closed it costs nothing; open, the display is drawn once more in every frame.
 * Unity-build include of a380x_avionics.c after the E/WD renderer and the SD adapter (its menu, the cancelled warnings).
 */
#include "a380x_monitor.h"
#ifndef A380X_EWD_WINDOW_INC
#define A380X_EWD_WINDOW_INC

static struct { XPLMWindowID window; XPLMCommandRef popup, popout; XPLMDataRef vr; } ewdw;

/* Screen pixels for one unit of the window (2 on a Retina screen): the width of a line does not follow the scale by itself. */
static float ewdw_pixels(void)
{
    GLint view[4] = {0, 0, 0, 0};
    GLfloat projection[16] = {0}, model[16] = {0};
    float pixels;
    glGetIntegerv(GL_VIEWPORT, view);
    glGetFloatv(GL_PROJECTION_MATRIX, projection);
    glGetFloatv(GL_MODELVIEW_MATRIX, model);
    pixels = fabsf(projection[0] * model[0]) * (float)view[2] * 0.5f;
    return pixels >= 0.5f && pixels <= 8.0f ? pixels : 1.0f;
}

static void ewdw_draw(XPLMWindowID window, void *refcon)
{
    int l, t, r, b;
    float w, h, scale;
    GLboolean cull = glIsEnabled(GL_CULL_FACE);
    (void)refcon;
    XPLMGetWindowGeometry(window, &l, &t, &r, &b);
    w = (float)(r - l); h = (float)(t - b);
    glDisable(GL_CULL_FACE);   /* as in draw_panel(): our quads and fans run the other way round */
    XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0);
    glColor4f(0.0f, 0.0f, 0.0f, 1.0f);
    glBegin(GL_QUADS);
    glVertex2i(l, b); glVertex2i(r, b); glVertex2i(r, t); glVertex2i(l, t);
    glEnd();
    scale = fminf(w / 768.0f, h / 1024.0f);   /* the whole picture in the middle, whatever shape the window was pulled to */
    if (plugin_enabled && scale > 0.0f) {
        EwdData shown;
        sda_filter_ewd(&shown, &ewd);
        ewd_brightness = sda.ewd_brightness;
        ewd_line_scale = scale * ewdw_pixels();
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);   /* the window stays opaque at the soft edges of the letters */
        glPushMatrix();
        glTranslatef((float)l + (w - scale * 768.0f) * 0.5f, (float)b + (h - scale * 1024.0f) * 0.5f, 0.0f);
        glScalef(scale, scale, 1.0f);
        gb_scope_begin();
        draw_ewd(&shown, 0.0f, 0.0f);
        cds_overlay(A380X_ELN_DU_EWD, 0.0f, 0.0f, 768.0f, 1024.0f);
        gb_scope_end();
        glPopMatrix();
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        ewd_line_scale = 1.0f;
    }
    glLineWidth(1.0f);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    if (cull) glEnable(GL_CULL_FACE);
}

/* The display has nothing to touch. A click brings the window to the front and does not reach the cockpit behind it. */
static int ewdw_click(XPLMWindowID window, int x, int y, XPLMMouseStatus status, void *refcon)
{
    (void)x; (void)y; (void)refcon;
    if (status == xplm_MouseDown && !XPLMIsWindowInFront(window)) XPLMBringWindowToFront(window);
    return 1;
}
static int ewdw_wheel(XPLMWindowID window, int x, int y, int wheel, int clicks, void *refcon)
{
    (void)window; (void)x; (void)y; (void)wheel; (void)clicks; (void)refcon;
    return 1;
}
static XPLMCursorStatus ewdw_cursor(XPLMWindowID window, int x, int y, void *refcon)
{
    (void)window; (void)x; (void)y; (void)refcon;
    return xplm_CursorArrow;
}
static void ewdw_key(XPLMWindowID window, char key, XPLMKeyFlags flags, char virtual_key, void *refcon, int losing_focus)
{
    (void)window; (void)key; (void)flags; (void)virtual_key; (void)refcon; (void)losing_focus;   /* it never asks for the keyboard */
}

static int ewdw_create(void)
{
    XPLMCreateWindow_t w;
    int l, t, r, b, height;
    a380x_monitor_bounds(&l, &t, &r, &b);
    height = (t - b) * 4 / 5;
    memset(&w, 0, sizeof(w));
    w.structSize = sizeof(w);
    w.left = l + 40; w.right = w.left + height * 3 / 4;
    w.top = t - 60; w.bottom = w.top - height;
    w.drawWindowFunc = ewdw_draw;
    w.handleMouseClickFunc = ewdw_click;
    w.handleRightClickFunc = ewdw_click;
    w.handleMouseWheelFunc = ewdw_wheel;
    w.handleCursorFunc = ewdw_cursor;
    w.handleKeyFunc = ewdw_key;
    w.decorateAsFloatingWindow = xplm_WindowDecorationRoundRectangle;
    w.layer = xplm_WindowLayerFloatingWindows;
    ewdw.window = XPLMCreateWindowEx(&w);
    if (!ewdw.window) { XPLMDebugString("A380X E/WD: X-Plane gave no window for the pop-up\n"); return 0; }
    XPLMSetWindowResizingLimits(ewdw.window, 192, 256, 3072, 4096);   /* more than 80 % of an 8K screen */
    XPLMSetWindowTitle(ewdw.window, "A380X Engine / Warning Display");
    return 1;
}

/* It may have been outside X-Plane or in the headset: inside again, where it can be seen, size and place as the PFD's pop-up. */
static void ewdw_inside(void)
{
    XPLMSetWindowPositioningMode(ewdw.window, xplm_WindowPositionFree, -1);
    a380x_fit_popup(ewdw.window, 0, XPLMGetWindowGeometry, XPLMSetWindowGeometry);
}

/* out: a window of the operating system, for a second screen. In virtual reality only a window of the headset can be seen. */
static void ewdw_open(int out)
{
    int vr = ewdw.vr && XPLMGetDatai(ewdw.vr);
    if (!ewdw.window && !ewdw_create()) return;
    if (!XPLMGetWindowIsVisible(ewdw.window)) {
        ewdw_inside();
        XPLMSetWindowIsVisible(ewdw.window, 1);
    }
    if (vr || out) XPLMSetWindowPositioningMode(ewdw.window, vr ? xplm_WindowVR : xplm_WindowPopOut, -1);
    XPLMBringWindowToFront(ewdw.window);
}

static int ewdw_visible(void) { return ewdw.window && XPLMGetWindowIsVisible(ewdw.window); }
static void ewdw_hide(void) { if (ewdw.window) XPLMSetWindowIsVisible(ewdw.window, 0); }

/* X-Plane enters or leaves virtual reality: an open window goes along, otherwise nobody would see it. */
static void ewdw_vr(int entered)
{
    if (!ewdw_visible()) return;
    if (entered) XPLMSetWindowPositioningMode(ewdw.window, xplm_WindowVR, -1);
    else ewdw_inside();
}

static int ewdw_command(XPLMCommandRef command, XPLMCommandPhase phase, void *refcon)
{
    (void)refcon;
    if (phase != xplm_CommandBegin || !plugin_enabled) return 1;
    if (command == ewdw.popup && ewdw_visible()) ewdw_hide();
    else ewdw_open(command == ewdw.popout);
    return 1;
}

static void ewdw_shutdown(void)
{
    if (ewdw.popup) XPLMUnregisterCommandHandler(ewdw.popup, ewdw_command, 1, NULL);
    if (ewdw.popout) XPLMUnregisterCommandHandler(ewdw.popout, ewdw_command, 1, NULL);
    if (ewdw.window) XPLMDestroyWindow(ewdw.window);
    memset(&ewdw, 0, sizeof(ewdw));
}

static void ewdw_init(void)
{
    ewdw.vr = XPLMFindDataRef("sim/graphics/VR/enabled");
    ewdw.popup = XPLMCreateCommand("a380x/xp12/ewd/popup", "ECAM E/WD - open or close its window");
    ewdw.popout = XPLMCreateCommand("a380x/xp12/ewd/popout", "ECAM E/WD - open its window outside X-Plane, for a second screen");
    if (ewdw.popup) XPLMRegisterCommandHandler(ewdw.popup, ewdw_command, 1, NULL);
    if (ewdw.popout) XPLMRegisterCommandHandler(ewdw.popout, ewdw_command, 1, NULL);
    if (sda.menu && ewdw.popup) XPLMAppendMenuItemWithCommand(sda.menu, "Pop up Engine / Warning Display", ewdw.popup);
    if (sda.menu && ewdw.popout) XPLMAppendMenuItemWithCommand(sda.menu, "Pop out Engine / Warning Display (second screen)", ewdw.popout);
}
#endif
