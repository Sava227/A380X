/* SPDX-License-Identifier: GPL-3.0-or-later
 * OpenGL errors, a state that is not given back, drawing outside of drawing, a screen that back-face culling empties.
 * FINDS GL error: gauges: invalid enum
 * FINDS GL state changed: gauges: scissor test
 * FINDS GL state changed: gauges: modelview stack
 * FINDS wrong moment: XPLMDrawString
 * FINDS hidden by culling: a380x.xp12.trim.rudder
 * FINDS bad argument: XPLMCreateWindowEx
 * FINDS left behind: an avionics device
 * FINDS left behind: a window
 * FINDS left behind: a drawing function
 * FINDS left behind: textures
 * SCRIPT picture screens screens
 */
#include "plugin.h"
#define GL_SILENCE_DEPRECATION
#include <OpenGL/gl.h>
static int panel(XPLMDrawingPhase phase, int before, void *ref) { (void)phase; (void)before; (void)ref; glEnable(0x1234); glEnable(GL_SCISSOR_TEST); glPushMatrix(); return 1; }
static void screen(void *ref) { (void)ref; glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT); XPLMSetGraphicsState(0, 0, 0, 0, 0, 0, 0); glColor3f(1, 0.6f, 0); glBegin(GL_QUADS); glVertex2f(50, 20); glVertex2f(90, 20); glVertex2f(90, 80); glVertex2f(50, 80); glEnd(); }
static void window(XPLMWindowID w, void *ref) { (void)w; (void)ref; }
static void begin(void)
{
    XPLMCreateAvionics_t d = {.structSize = sizeof d, .screenWidth = 384, .screenHeight = 136, .bezelWidth = 384, .bezelHeight = 136, .drawCallback = screen, .deviceID = "a380x.xp12.trim.rudder", .deviceName = "a screen"};
    XPLMCreateWindow_t w = {.structSize = sizeof w, .left = 100, .top = 400, .right = 400, .bottom = 200, .visible = 1, .drawWindowFunc = window}; int t;
    XPLMCreateAvionicsEx(&d); XPLMCreateWindowEx(&w); XPLMRegisterDrawCallback(panel, xplm_Phase_Gauges, 0, NULL);
    XPLMGenerateTextureNumbers(&t, 1); XPLMBindTexture2d(t, 0); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
}
static void each_frame(int n) { float white[3] = {1, 1, 1}; if (n == 5) XPLMDrawString(white, 10, 10, "text", NULL, xplmFont_Basic); }
static void finish(void) { }
