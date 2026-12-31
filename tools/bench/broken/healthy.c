/* SPDX-License-Identifier: GPL-3.0-or-later
 * A plugin without a fault: the bench must stay silent.
 * FINDS nothing
 * SCRIPT picture window windows
 * SCRIPT press bench/healthy
 * SCRIPT wait 20
 */
#include "plugin.h"
static float value; static XPLMDataRef own, speed, brakes; static XPLMCommandRef command; static XPLMWindowID window;
static float read_value(void *ref) { (void)ref; return value; }
static void write_value(void *ref, float v) { (void)ref; value = v; }
static int pressed(XPLMCommandRef c, XPLMCommandPhase phase, void *ref) { (void)c; (void)ref; if (phase == xplm_CommandBegin) value = 1; return 1; }
static void draw(XPLMWindowID w, void *ref) { int l, t, r, b; float white[3] = {1, 1, 1}; (void)ref; XPLMGetWindowGeometry(w, &l, &t, &r, &b); XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0); XPLMDrawString(white, l + 10, t - 20, "healthy", NULL, xplmFont_Basic); }
static int click(XPLMWindowID w, int x, int y, XPLMMouseStatus s, void *ref) { (void)w; (void)x; (void)y; (void)s; (void)ref; return 1; }
static int turned(XPLMWindowID w, int x, int y, int wheel, int n, void *ref) { (void)w; (void)x; (void)y; (void)wheel; (void)n; (void)ref; return 1; }
static void typed(XPLMWindowID w, char key, XPLMKeyFlags flags, char vkey, void *ref, int lost) { (void)w; (void)key; (void)flags; (void)vkey; (void)ref; (void)lost; }
static XPLMCursorStatus cursor(XPLMWindowID w, int x, int y, void *ref) { (void)w; (void)x; (void)y; (void)ref; return xplm_CursorDefault; }
static void begin(void)
{
    XPLMCreateWindow_t w = {.structSize = sizeof w, .left = 100, .top = 400, .right = 400, .bottom = 200, .visible = 1, .drawWindowFunc = draw, .handleMouseClickFunc = click, .handleRightClickFunc = click, .handleMouseWheelFunc = turned, .handleKeyFunc = typed, .handleCursorFunc = cursor, .layer = xplm_WindowLayerFloatingWindows, .decorateAsFloatingWindow = xplm_WindowDecorationRoundRectangle};
    own = XPLMRegisterDataAccessor("bench/healthy", xplmType_Float, 1, NULL, NULL, read_value, write_value, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    speed = XPLMFindDataRef("sim/flightmodel/position/indicated_airspeed"); brakes = XPLMFindDataRef("sim/cockpit2/controls/speedbrake_ratio");
    command = XPLMCreateCommand("bench/healthy", "a healthy command"); XPLMRegisterCommandHandler(command, pressed, 1, NULL); window = XPLMCreateWindowEx(&w);
}
static void each_frame(int n) { if (n % 60 == 0) XPLMSetDataf(brakes, XPLMGetDataf(speed) > 100 ? 0 : 0.25f); }
static void finish(void) { XPLMDestroyWindow(window); XPLMUnregisterCommandHandler(command, pressed, 1, NULL); XPLMUnregisterDataAccessor(own); }
