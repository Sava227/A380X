/* SPDX-License-Identifier: GPL-3.0-or-later
 * Stand-in of X-Plane's plugin library, part 2: drawing into an invisible OpenGL context of the old kind that
 * X-Plane gives to plugins, avionics devices, windows, keys, mouse, and pictures of all of it as files. */
#define GL_SILENCE_DEPRECATION 1
#include "bench.h"
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl.h>
#include <OpenGL/glext.h>
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#define API(T, name, ...) __attribute__((visibility("default"))) T name(__VA_ARGS__)
#define WHO(fn) const int who = who_calls(fn, __builtin_return_address(0)); (void)who
static int who_calls(const char *fn, const void *address)
{
    int who = plug_of_address(address);
    if (!who) who = cur_plug;
    if (!pthread_main_np()) fault(who, "wrong thread", fn, "X-Plane's library is not made for calls from a plugin's own thread");
    ++plug[who].calls;
    return who;
}
enum { SCREEN_W = 1728, SCREEN_H = 1080 };   /* the simulator's window, in its own units */
typedef struct { GLuint tex, fbo; int w, h; } Canvas;
typedef struct { bool used, need, bound, popup, popped, focus; int who, l, t, r, b; float rheo; double level; long draws; XPLMCreateAvionics_t p; char id[80], name[128]; Canvas c; } Device;
typedef struct { bool used, visible, legacy; int who, l, t, r, b, mode; long front; XPLMCreateWindow_t p; char title[128]; } Window;
typedef struct { bool used; int who, phase, before; XPLMDrawCallback_f f; void *ref; } Draw;
typedef struct { bool used; int who, before; XPLMKeySniffer_f f; void *ref; } Sniffer;
static CGLContextObj context; static Canvas panel, screen; int gl_draw_every = 1; float ambient_light = 1;
static Device devices[64]; static Window windows[64]; static Draw draws[64]; static Sniffer sniffers[32]; static long front_count; static Window *focus;
static struct { int who; GLuint name; } textures[8192]; static int ntextures;
static GLuint texture_new(void) { GLuint t; int i; glGenTextures(1, &t); for (i = 0; i < ntextures; ++i) if (textures[i].name == t) textures[i--] = textures[--ntextures]; return t; }   /* a name comes again: whoever had it has deleted it */
static int mouse_x, mouse_y; static Device *mouse_on; static int mouse_dx, mouse_dy;

/* ---- the context ---- */
static bool canvas(Canvas *c, int w, int h)
{
    c->w = w; c->h = h;
    c->tex = texture_new(); glBindTexture(GL_TEXTURE_2D, c->tex); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, NULL);
    glGenFramebuffersEXT(1, &c->fbo); glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, c->fbo); glFramebufferTexture2DEXT(GL_FRAMEBUFFER_EXT, GL_COLOR_ATTACHMENT0_EXT, GL_TEXTURE_2D, c->tex, 0);
    if (glCheckFramebufferStatusEXT(GL_FRAMEBUFFER_EXT) != GL_FRAMEBUFFER_COMPLETE_EXT) return false;
    glViewport(0, 0, w, h); glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    return true;
}
static void canvas_free(Canvas *c) { if (c->fbo) glDeleteFramebuffersEXT(1, &c->fbo); if (c->tex) glDeleteTextures(1, &c->tex); memset(c, 0, sizeof *c); }
bool gl_start(int panel_w, int panel_h)
{
    CGLPixelFormatAttribute a[] = {kCGLPFAAccelerated, kCGLPFAAllowOfflineRenderers, kCGLPFAColorSize, 24, kCGLPFAAlphaSize, 8, kCGLPFADepthSize, 24, kCGLPFAStencilSize, 8, 0};
    CGLPixelFormatObj f = NULL; GLint n = 0;
    if (CGLChoosePixelFormat(a, &f, &n) || !f || CGLCreateContext(f, NULL, &context)) return false;
    CGLDestroyPixelFormat(f); CGLSetCurrentContext(context);
    return canvas(&panel, panel_w, panel_h) && canvas(&screen, SCREEN_W, SCREEN_H);
}
/* What a plugin must hand back as it was: the SDK's drawing article and the comments of XPLMSetGraphicsState. */
static const struct { GLenum e; const char *name; } kept[] = {
    {GL_FRAMEBUFFER_BINDING_EXT, "frame buffer"}, {GL_CURRENT_PROGRAM, "shader program"}, {GL_ARRAY_BUFFER_BINDING, "vertex buffer"}, {GL_ELEMENT_ARRAY_BUFFER_BINDING, "index buffer"},
    {GL_PIXEL_UNPACK_BUFFER_BINDING, "pixel unpack buffer"}, {GL_PIXEL_PACK_BUFFER_BINDING, "pixel pack buffer"}, {GL_MATRIX_MODE, "matrix mode"}, {GL_MODELVIEW_STACK_DEPTH, "modelview stack"},
    {GL_PROJECTION_STACK_DEPTH, "projection stack"}, {GL_TEXTURE_STACK_DEPTH, "texture stack"}, {GL_ATTRIB_STACK_DEPTH, "attribute stack"}, {GL_CLIENT_ATTRIB_STACK_DEPTH, "client attribute stack"},
    {GL_SCISSOR_TEST, "scissor test"}, {GL_STENCIL_TEST, "stencil test"}, {GL_CULL_FACE, "culling"}, {GL_UNPACK_ALIGNMENT, "unpack alignment"}, {GL_UNPACK_ROW_LENGTH, "unpack row length"},
    {GL_UNPACK_SKIP_ROWS, "unpack skip rows"}, {GL_UNPACK_SKIP_PIXELS, "unpack skip pixels"}, {GL_VERTEX_ARRAY, "vertex array"}, {GL_COLOR_ARRAY, "colour array"}, {GL_TEXTURE_COORD_ARRAY, "texture coordinate array"},
    {GL_LINE_STIPPLE, "line stipple"}, {GL_COLOR_LOGIC_OP, "logic operation"}, {GL_BLEND_EQUATION, "blend equation"}, {GL_ACTIVE_TEXTURE, "active texture unit"}};
static void state(GLint *v) { int i; for (i = 0; i < COUNT(kept); ++i) { v[i] = 0; glGetIntegerv(kept[i].e, &v[i]); } }
static const char *gl_name(GLenum e) { return e == GL_INVALID_ENUM ? "invalid enum" : e == GL_INVALID_VALUE ? "invalid value" : e == GL_INVALID_OPERATION ? "invalid operation" : e == GL_STACK_OVERFLOW ? "stack overflow" : e == GL_STACK_UNDERFLOW ? "stack underflow" : e == GL_OUT_OF_MEMORY ? "out of memory" : e == GL_INVALID_FRAMEBUFFER_OPERATION_EXT ? "invalid frame buffer operation" : "unknown error"; }
static bool culling = true;   /* the aircraft's authors saw it in X-Plane: clockwise fronts, back faces culled (draw_panel in a380x_avionics.c) */
static void prepare(const Canvas *c, double l, double r, double b, double t)
{   /* as X-Plane enters: texture, blending, colour and line width are whatever they were */
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, c->fbo); glUseProgram(0); glBindBuffer(GL_ARRAY_BUFFER, 0); glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glViewport(0, 0, c->w, c->h); glDisable(GL_SCISSOR_TEST); glDisable(GL_STENCIL_TEST); glDisable(GL_DEPTH_TEST); glDisable(GL_LIGHTING); glDisable(GL_FOG);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(l, r, b, t, -1, 1); glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glFrontFace(GL_CW); if (culling) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE); glEnable(GL_TEXTURE_2D); glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); glColor4f(0.5f, 0.2f, 0.9f, 0.7f); glLineWidth(3);
}
static GLint before_[COUNT(kept)];
static void draw_begin(void) { GLenum e; while ((e = glGetError())) fault(0, "GL error", "bench", "%s before a plugin draws", gl_name(e)); state(before_); drawing = 1; }
static void draw_end(int who, const char *what)
{
    GLint now[COUNT(kept)]; GLenum e; int i, n = 0; char t[160];
    drawing = 0;
    while ((e = glGetError()) && n++ < 8) { snprintf(t, sizeof t, "%s: %s", what, gl_name(e)); fault(who, "GL error", t, "glGetError after the drawing function: 0x%04x", e); }
    state(now);
    for (i = 0; i < COUNT(kept); ++i) if (now[i] != before_[i]) { snprintf(t, sizeof t, "%s: %s", what, kept[i].name); fault(who, "GL state changed", t, "was %d, is %d after drawing", before_[i], now[i]); }
    for (i = now[7]; i > before_[7]; --i) { glMatrixMode(GL_MODELVIEW); glPopMatrix(); }
    for (i = now[8]; i > before_[8]; --i) { glMatrixMode(GL_PROJECTION); glPopMatrix(); }
    for (i = now[10]; i > before_[10]; --i) glPopAttrib();
    while (glGetError()) { }
}
static void run_draws(int phase, const char *what)
{
    int i, b;
    for (b = 1; b >= 0; --b) for (i = 0; i < COUNT(draws); ++i) if (draws[i].used && draws[i].phase == phase && draws[i].before == b && plug[draws[i].who].enabled) { Visit v; int who = draws[i].who; draw_begin(); v = visit(who, what); draws[i].f(phase, b, draws[i].ref); leave(v); draw_end(who, what); }
}
void draw_panel_frame(void)
{
    prepare(&panel, 0, panel.w, 0, panel.h); glClearColor(0, 0, 0, 0); glClear(GL_COLOR_BUFFER_BIT);
    run_draws(xplm_Phase_Panel, "panel"); prepare(&panel, 0, panel.w, 0, panel.h); run_draws(xplm_Phase_Gauges, "gauges");
}
void draw_devices_frame(void)
{
    int i;
    for (i = 0; i < COUNT(devices); ++i) {
        Device *d = &devices[i]; Visit v; char t[128]; int who = d->who;
        if (!d->used || !plug[who].enabled || !(d->bound || d->popup)) continue;
        if (d->p.brightnessCallback) {
            float b; snprintf(t, sizeof t, "brightness of %s", d->id); v = visit(who, t); b = d->p.brightnessCallback(d->rheo, ambient_light, d->bound ? (float)world_bus_ratio() : -1, d->p.refcon); leave(v);
            if (!isfinite(b) || b < 0) fault(who, "not a number", t, "%f", (double)b);
            d->level = (double)b;
        }
        if (d->p.drawOnDemand && !d->need) continue;
        d->need = false; ++d->draws; snprintf(t, sizeof t, "screen %s", d->id);
        prepare(&d->c, 0, d->c.w, 0, d->c.h); draw_begin(); v = visit(who, t); d->p.drawCallback(d->p.refcon); leave(v); draw_end(who, t);
        if (d->popup && d->p.bezelDrawCallback) { snprintf(t, sizeof t, "frame of %s", d->id); prepare(&screen, 0, d->p.bezelWidth, 0, d->p.bezelHeight); draw_begin(); v = visit(who, t); d->p.bezelDrawCallback(ambient_light, ambient_light, ambient_light, d->p.refcon); leave(v); draw_end(who, t); }
    }
}
void draw_windows_frame(void)
{
    int i;
    prepare(&screen, 0, SCREEN_W, 0, SCREEN_H); glClearColor(0.25f, 0.3f, 0.35f, 1); glClear(GL_COLOR_BUFFER_BIT); run_draws(xplm_Phase_Window, "windows");
    for (i = 0; i < COUNT(windows); ++i) if (windows[i].used && windows[i].visible && windows[i].p.drawWindowFunc && plug[windows[i].who].enabled) { Visit v; int who = windows[i].who; prepare(&screen, 0, SCREEN_W, 0, SCREEN_H); draw_begin(); v = visit(who, "a window"); windows[i].p.drawWindowFunc((XPLMWindowID)&windows[i], windows[i].p.refcon); leave(v); draw_end(who, "a window"); }
    prepare(&screen, 0, SCREEN_W, 0, SCREEN_H); run_draws(xplm_Phase_LastCockpit, "last drawing");
}
void gl_end_frame(void) { if (frame_no % 8) glFlush(); else glFinish(); }
API(int, XPLMRegisterDrawCallback, XPLMDrawCallback_f f, XPLMDrawingPhase phase, int before, void *ref)
{
    int i; WHO("XPLMRegisterDrawCallback");
    if (!f) return 0;
    if (phase < xplm_Phase_Modern3D) { fault(who, "bad argument", "XPLMRegisterDrawCallback", "phase %d is not called any more", phase); return 0; }
    for (i = 0; i < COUNT(draws); ++i) if (draws[i].used && draws[i].f == f && draws[i].phase == phase && draws[i].before == before && draws[i].ref == ref) { fault(who, "made twice", "XPLMRegisterDrawCallback", "phase %d", phase); return 0; }
    for (i = 0; i < COUNT(draws); ++i) if (!draws[i].used) { draws[i] = (Draw){true, who, phase, before != 0, f, ref}; return 1; }
    return 0;
}
API(int, XPLMUnregisterDrawCallback, XPLMDrawCallback_f f, XPLMDrawingPhase phase, int before, void *ref)
{
    int i; WHO("XPLMUnregisterDrawCallback");
    for (i = 0; i < COUNT(draws); ++i) if (draws[i].used && draws[i].f == f && draws[i].phase == phase && draws[i].before == (before != 0) && draws[i].ref == ref) { draws[i].used = false; return 1; }
    fault(who, "dead handle", "XPLMUnregisterDrawCallback", "phase %d is not registered", phase); return 0;
}
static void toggle(GLenum e, int on) { if (on) glEnable(e); else glDisable(e); }
static bool can_draw(int who, const char *fn) { if (drawing) return true; fault(who, "wrong moment", fn, "drawing outside of a drawing function"); return false; }
API(void, XPLMSetGraphicsState, int fog, int units, int light, int alpha_test, int blend, int depth_test, int depth_write)
{
    WHO("XPLMSetGraphicsState"); if (!can_draw(who, "XPLMSetGraphicsState")) return;
    toggle(GL_FOG, fog); glActiveTexture(GL_TEXTURE0); toggle(GL_TEXTURE_2D, units > 0); toggle(GL_LIGHTING, light); toggle(GL_ALPHA_TEST, alpha_test); toggle(GL_BLEND, blend); toggle(GL_DEPTH_TEST, depth_test); glDepthMask(depth_write ? GL_TRUE : GL_FALSE);
}
API(void, XPLMBindTexture2d, int name, int unit) { WHO("XPLMBindTexture2d"); if (unit < 0 || unit > 3) { fault(who, "bad argument", "XPLMBindTexture2d", "texture unit %d", unit); return; } glActiveTexture(GL_TEXTURE0 + (GLenum)unit); glBindTexture(GL_TEXTURE_2D, (GLuint)name); glActiveTexture(GL_TEXTURE0); }
API(void, XPLMGenerateTextureNumbers, int *out, int n) { int i; GLuint t; WHO("XPLMGenerateTextureNumbers"); for (i = 0; i < n; ++i) { t = texture_new(); out[i] = (int)t; if (ntextures < COUNT(textures)) { textures[ntextures].who = who; textures[ntextures++].name = t; } } }
API(int, XPLMGetTexture, XPLMTextureID id) { WHO("XPLMGetTexture"); (void)id; return 0; }
API(void, XPLMDrawTranslucentDarkBox, int l, int t, int r, int b)
{
    WHO("XPLMDrawTranslucentDarkBox"); if (!can_draw(who, "XPLMDrawTranslucentDarkBox")) return;
    { GLboolean cull = glIsEnabled(GL_CULL_FACE); glDisable(GL_TEXTURE_2D); glDisable(GL_CULL_FACE); glColor4f(0, 0, 0, 0.6f); glBegin(GL_QUADS); glVertex2i(l, b); glVertex2i(r, b); glVertex2i(r, t); glVertex2i(l, t); glEnd(); if (cull) glEnable(GL_CULL_FACE); }
}
/* X-Plane's font is not ours to copy: a line in the text's length shows where it stands. */
API(void, XPLMDrawString, float *rgb, int x, int y, const char *s, int *wrap, XPLMFontID font)
{
    int n; WHO("XPLMDrawString"); (void)wrap; if (!can_draw(who, "XPLMDrawString") || !s) return;
    n = (int)strlen(s) * (font == xplmFont_Proportional ? 7 : 6);
    { GLboolean cull = glIsEnabled(GL_CULL_FACE); glDisable(GL_TEXTURE_2D); glDisable(GL_CULL_FACE); if (rgb) glColor3fv(rgb); glBegin(GL_QUADS); glVertex2i(x, y + 2); glVertex2i(x + n, y + 2); glVertex2i(x + n, y + 6); glVertex2i(x, y + 6); glEnd(); if (cull) glEnable(GL_CULL_FACE); glEnable(GL_TEXTURE_2D); }
}
API(void, XPLMDrawNumber, float *rgb, int x, int y, double v, int digits, int decimals, int sign, XPLMFontID font) { char b[64]; WHO("XPLMDrawNumber"); (void)digits; (void)sign; snprintf(b, sizeof b, "%.*f", decimals, v); XPLMDrawString(rgb, x, y, b, NULL, font); }
API(void, XPLMGetFontDimensions, XPLMFontID font, int *w, int *h, int *digits) { WHO("XPLMGetFontDimensions"); if (w) *w = font == xplmFont_Proportional ? 7 : 6; if (h) *h = 10; if (digits) *digits = 0; }
API(float, XPLMMeasureString, XPLMFontID font, const char *s, int n) { WHO("XPLMMeasureString"); (void)s; return (float)(n * (font == xplmFont_Proportional ? 7 : 6)); }

/* ---- avionics devices ---- */
static Device *device_at(int who, const char *fn, XPLMAvionicsID h) { Device *d = h; if (d >= devices && d < devices + COUNT(devices) && d->used) return d; fault(who, "dead handle", fn, "this device does not exist (any more)"); return NULL; }
static char bound[64][80]; static int nbound;
void device_bind(const char *id) { int i; for (i = 0; i < nbound; ++i) if (!strcmp(bound[i], id)) return; if (nbound < COUNT(bound)) snprintf(bound[nbound++], sizeof bound[0], "%s", id); }
static bool is_bound(const char *id) { int i; for (i = 0; i < nbound; ++i) if (!strcmp(bound[i], id)) return true; return false; }
API(XPLMAvionicsID, XPLMCreateAvionicsEx, XPLMCreateAvionics_t *p)
{
    int i; Device *d; WHO("XPLMCreateAvionicsEx");
    if (!p || p->structSize != (int)sizeof *p) { fault(who, "bad argument", "XPLMCreateAvionicsEx", "structSize is %d instead of %d", p ? p->structSize : 0, (int)sizeof *p); return NULL; }
    if (!p->deviceID || !*p->deviceID || strlen(p->deviceID) > 64 || strchr(p->deviceID, ' ') || !p->drawCallback || p->screenWidth < 1 || p->screenHeight < 1 || p->screenWidth > 8192 || p->screenHeight > 8192) { fault(who, "bad argument", "XPLMCreateAvionicsEx", "name, size or drawing function of %s", p->deviceID ? p->deviceID : "NULL"); return NULL; }
    if (p->bezelWidth < p->screenWidth + p->screenOffsetX || p->bezelHeight < p->screenHeight + p->screenOffsetY) fault(who, "bad argument", p->deviceID, "the screen of %d x %d does not fit into its frame of %d x %d", p->screenWidth, p->screenHeight, p->bezelWidth, p->bezelHeight);
    for (i = 0; i < COUNT(devices); ++i) if (devices[i].used && !strcmp(devices[i].id, p->deviceID)) { fault(who, "made twice", p->deviceID, "the device belongs to %s already", plug_name(devices[i].who)); return NULL; }
    for (i = 0; i < COUNT(devices); ++i) if (!devices[i].used) break;
    if (i == COUNT(devices)) return NULL;
    d = &devices[i]; memset(d, 0, sizeof *d); d->used = d->need = true; d->who = who; d->p = *p; d->rheo = 0.75f; d->level = 1; d->t = p->bezelHeight; d->r = p->bezelWidth;
    snprintf(d->id, sizeof d->id, "%s", p->deviceID); snprintf(d->name, sizeof d->name, "%s", p->deviceName ? p->deviceName : ""); d->bound = is_bound(d->id);
    if (!canvas(&d->c, p->screenWidth, p->screenHeight)) fault(0, "GL error", "bench", "no canvas for %s", d->id);
    return d;
}
static void device_free(Device *d) { if (d == mouse_on) mouse_on = NULL; canvas_free(&d->c); d->used = false; }
API(void, XPLMDestroyAvionics, XPLMAvionicsID h) { Device *d; WHO("XPLMDestroyAvionics"); if ((d = device_at(who, "XPLMDestroyAvionics", h))) { if (drawing) fault(who, "wrong moment", "XPLMDestroyAvionics", "while drawing"); device_free(d); } }
#define ON_DEVICE(fn, none) Device *d; WHO(fn); if (!(d = device_at(who, fn, h))) return none
API(int, XPLMIsAvionicsBound, XPLMAvionicsID h) { ON_DEVICE("XPLMIsAvionicsBound", 0); return d->bound; }
API(void, XPLMSetAvionicsBrightnessRheo, XPLMAvionicsID h, float v) { ON_DEVICE("XPLMSetAvionicsBrightnessRheo", ); d->rheo = v; }
API(float, XPLMGetAvionicsBrightnessRheo, XPLMAvionicsID h) { ON_DEVICE("XPLMGetAvionicsBrightnessRheo", 0); return d->rheo; }
API(float, XPLMGetAvionicsBusVoltsRatio, XPLMAvionicsID h) { ON_DEVICE("XPLMGetAvionicsBusVoltsRatio", 0); return d->bound ? (float)world_bus_ratio() : -1; }
API(int, XPLMIsCursorOverAvionics, XPLMAvionicsID h, int *x, int *y) { ON_DEVICE("XPLMIsCursorOverAvionics", 0); if (d != mouse_on) return 0; if (x) *x = mouse_dx; if (y) *y = mouse_dy; return 1; }
API(void, XPLMAvionicsNeedsDrawing, XPLMAvionicsID h) { ON_DEVICE("XPLMAvionicsNeedsDrawing", ); d->need = true; }
API(void, XPLMSetAvionicsPopupVisible, XPLMAvionicsID h, int on) { ON_DEVICE("XPLMSetAvionicsPopupVisible", ); if (on && !d->popup) d->need = true; d->popup = on != 0; if (!on) d->focus = d->popped = false; }
API(int, XPLMIsAvionicsPopupVisible, XPLMAvionicsID h) { ON_DEVICE("XPLMIsAvionicsPopupVisible", 0); return d->popup; }
API(void, XPLMPopOutAvionics, XPLMAvionicsID h) { ON_DEVICE("XPLMPopOutAvionics", ); d->popup = d->popped = true; }
API(int, XPLMIsAvionicsPoppedOut, XPLMAvionicsID h) { ON_DEVICE("XPLMIsAvionicsPoppedOut", 0); return d->popped; }
API(void, XPLMTakeAvionicsKeyboardFocus, XPLMAvionicsID h) { ON_DEVICE("XPLMTakeAvionicsKeyboardFocus", ); if (d->popup) d->focus = true; }
API(int, XPLMHasAvionicsKeyboardFocus, XPLMAvionicsID h) { ON_DEVICE("XPLMHasAvionicsKeyboardFocus", 0); return d->focus; }
API(void, XPLMGetAvionicsGeometry, XPLMAvionicsID h, int *l, int *t, int *r, int *b) { ON_DEVICE("XPLMGetAvionicsGeometry", ); if (l) *l = d->l; if (t) *t = d->t; if (r) *r = d->r; if (b) *b = d->b; }
API(void, XPLMSetAvionicsGeometry, XPLMAvionicsID h, int l, int t, int r, int b) { ON_DEVICE("XPLMSetAvionicsGeometry", ); d->l = l; d->t = t; d->r = r; d->b = b; }
API(void, XPLMGetAvionicsGeometryOS, XPLMAvionicsID h, int *l, int *t, int *r, int *b) { ON_DEVICE("XPLMGetAvionicsGeometryOS", ); if (l) *l = d->l; if (t) *t = d->t; if (r) *r = d->r; if (b) *b = d->b; }
API(void, XPLMSetAvionicsGeometryOS, XPLMAvionicsID h, int l, int t, int r, int b) { ON_DEVICE("XPLMSetAvionicsGeometryOS", ); d->l = l; d->t = t; d->r = r; d->b = b; }
static Device *nth(int n) { int i; for (i = 0; i < COUNT(devices); ++i) if (devices[i].used && !n--) return &devices[i]; return NULL; }
static Device *named(const char *id) { int i; for (i = 0; i < COUNT(devices); ++i) if (devices[i].used && !strcmp(devices[i].id, id)) return &devices[i]; return NULL; }
int device_count(void) { int i, n = 0; for (i = 0; i < COUNT(devices); ++i) n += devices[i].used; return n; }
const char *device_id(int i) { Device *d = nth(i); return d ? d->id : ""; }
void device_size(int i, int *w, int *h) { Device *d = nth(i); *w = d ? d->c.w : 0; *h = d ? d->c.h : 0; }
int device_owner(int i) { Device *d = nth(i); return d ? d->who : 0; }
void device_popup(int i, int on) { Device *d = nth(i); if (d) { d->popup = on != 0; d->need = true; } }

/* ---- fingers and keys: a touch goes down, stays for some frames and is lifted ---- */
static struct { bool on; Device *d; int x, y, button; long until; } finger;
static void finger_tell(int status)
{
    XPLMAvionicsMouse_f f; Visit v; char t[120];
    if (!finger.d->used || !plug[finger.d->who].enabled) return;
    f = finger.button ? finger.d->p.screenRightTouchCallback : finger.d->p.screenTouchCallback;
    if (!f) return;
    snprintf(t, sizeof t, "touch on %s", finger.d->id); v = visit(finger.d->who, t); f(finger.x, finger.y, status, finger.d->p.refcon); leave(v);
}
bool touch(const char *id, int x, int y, int button)
{
    Device *d = named(id);
    if (!d || finger.on) return false;
    mouse_on = d; mouse_dx = x; mouse_dy = y; finger.on = true; finger.d = d; finger.x = x; finger.y = y; finger.button = button; finger.until = frame_no + 3;
    finger_tell(xplm_MouseDown);
    return true;
}
void touch_run(void)
{
    int i;
    if (finger.on) { if (frame_no < finger.until) finger_tell(xplm_MouseDrag); else { finger_tell(xplm_MouseUp); finger.on = false; } }
    for (i = 0; i < COUNT(devices); ++i) if (&devices[i] == mouse_on && mouse_on->used && plug[mouse_on->who].enabled && mouse_on->p.screenCursorCallback) { Visit v = visit(mouse_on->who, "mouse pointer over a screen"); mouse_on->p.screenCursorCallback(mouse_dx, mouse_dy, mouse_on->p.refcon); leave(v); }
}
bool wheel(const char *id, int x, int y, int clicks)
{
    Device *d = named(id); Visit v; char t[120];
    if (!d || !d->p.screenScrollCallback || !plug[d->who].enabled) return false;
    snprintf(t, sizeof t, "wheel on %s", d->id); v = visit(d->who, t); d->p.screenScrollCallback(x, y, 0, clicks, d->p.refcon); leave(v);
    return true;
}
static bool sniff(int before, int c, int flags, int vkey) { int i; for (i = 0; i < COUNT(sniffers); ++i) if (sniffers[i].used && sniffers[i].before == before && plug[sniffers[i].who].enabled) { Visit v = visit(sniffers[i].who, "key sniffer"); int go = sniffers[i].f((char)c, flags, (char)vkey, sniffers[i].ref); leave(v); if (!go) return false; } return true; }
void type_key(int c, int flags, int vkey)
{
    int i, up;
    for (up = 0; up < 2; ++up) {
        const int f = flags | (up ? xplm_UpFlag : xplm_DownFlag);
        if (!sniff(1, c, f, vkey)) continue;
        for (i = 0; i < COUNT(devices); ++i) if (devices[i].used && devices[i].focus && devices[i].popup && devices[i].p.keyboardCallback && plug[devices[i].who].enabled) { Visit v = visit(devices[i].who, "key for a screen"); int eaten = devices[i].p.keyboardCallback((char)c, f, (char)vkey, devices[i].p.refcon, 0); leave(v); if (eaten) break; }
        if (i < COUNT(devices)) continue;
        if (focus && focus->used && plug[focus->who].enabled) { if (focus->p.handleKeyFunc) { Visit v = visit(focus->who, "key for a window"); focus->p.handleKeyFunc((XPLMWindowID)focus, (char)c, f, (char)vkey, focus->p.refcon, 0); leave(v); } continue; }
        sniff(0, c, f, vkey);
    }
}
API(int, XPLMRegisterKeySniffer, XPLMKeySniffer_f f, int before, void *ref) { int i; WHO("XPLMRegisterKeySniffer"); for (i = 0; i < COUNT(sniffers); ++i) if (!sniffers[i].used) { sniffers[i] = (Sniffer){true, who, before != 0, f, ref}; return 1; } return 0; }
API(int, XPLMUnregisterKeySniffer, XPLMKeySniffer_f f, int before, void *ref) { int i; WHO("XPLMUnregisterKeySniffer"); for (i = 0; i < COUNT(sniffers); ++i) if (sniffers[i].used && sniffers[i].f == f && sniffers[i].before == (before != 0) && sniffers[i].ref == ref) { sniffers[i].used = false; return 1; } fault(who, "dead handle", "XPLMUnregisterKeySniffer", "this key sniffer is not registered"); return 0; }

/* ---- windows ---- */
static Window *window_at(int who, const char *fn, XPLMWindowID h) { Window *w = (Window *)h; if (w >= windows && w < windows + COUNT(windows) && w->used) return w; fault(who, "dead handle", fn, "this window does not exist (any more)"); return NULL; }
API(XPLMWindowID, XPLMCreateWindowEx, XPLMCreateWindow_t *p)
{
    int i; Window *w; WHO("XPLMCreateWindowEx");
    if (!p || p->structSize != (int)sizeof *p) { fault(who, "bad argument", "XPLMCreateWindowEx", "structSize is %d instead of %d", p ? p->structSize : 0, (int)sizeof *p); return NULL; }
    if (!p->drawWindowFunc || !p->handleMouseClickFunc || !p->handleKeyFunc || !p->handleCursorFunc || !p->handleMouseWheelFunc) fault(who, "bad argument", "XPLMCreateWindowEx", "the SDK asks for all functions of a window");
    for (i = 0; i < COUNT(windows); ++i) if (!windows[i].used) break;
    if (i == COUNT(windows)) return NULL;
    w = &windows[i]; memset(w, 0, sizeof *w); w->used = true; w->who = who; w->p = *p; w->visible = p->visible != 0; w->l = p->left; w->t = p->top; w->r = p->right; w->b = p->bottom; w->front = ++front_count;
    if (w->t < w->b || w->r < w->l) fault(who, "bad argument", "XPLMCreateWindowEx", "the window is %d %d %d %d (left top right bottom)", w->l, w->t, w->r, w->b);
    return (XPLMWindowID)w;
}
#define ON_WINDOW(fn, none) Window *w; WHO(fn); if (!(w = window_at(who, fn, h))) return none
/* The keys go to another window or, with NULL, to X-Plane; the window that had them is told. */
static void focus_to(Window *w)
{
    Window *old = focus; focus = w;
    if (old && old != w && old->used && old->p.handleKeyFunc && plug[old->who].enabled) { Visit v = visit(old->who, "a window loses the keys"); old->p.handleKeyFunc((XPLMWindowID)w, 0, 0, 0, old->p.refcon, 1); leave(v); }
}
void window_no_keys(void) { focus_to(NULL); }   /* the pilot clicks beside all windows */
API(void, XPLMDestroyWindow, XPLMWindowID h) { ON_WINDOW("XPLMDestroyWindow", ); if (focus == w) focus_to(NULL); w->used = false; }   /* the SDK: the keys are taken away before the window goes */
API(void, XPLMGetScreenSize, int *w, int *h) { WHO("XPLMGetScreenSize"); if (w) *w = SCREEN_W; if (h) *h = SCREEN_H; }
API(void, XPLMGetScreenBoundsGlobal, int *l, int *t, int *r, int *b) { WHO("XPLMGetScreenBoundsGlobal"); if (l) *l = 0; if (t) *t = SCREEN_H; if (r) *r = SCREEN_W; if (b) *b = 0; }
API(void, XPLMGetAllMonitorBoundsGlobal, XPLMReceiveMonitorBoundsGlobal_f f, void *ref) { WHO("XPLMGetAllMonitorBoundsGlobal"); f(0, 0, SCREEN_H, SCREEN_W, 0, ref); }
API(void, XPLMGetAllMonitorBoundsOS, XPLMReceiveMonitorBoundsOS_f f, void *ref) { WHO("XPLMGetAllMonitorBoundsOS"); f(0, 0, SCREEN_H, SCREEN_W, 0, ref); }
API(void, XPLMGetMouseLocation, int *x, int *y) { WHO("XPLMGetMouseLocation"); if (x) *x = mouse_x; if (y) *y = mouse_y; }
API(void, XPLMGetMouseLocationGlobal, int *x, int *y) { WHO("XPLMGetMouseLocationGlobal"); if (x) *x = mouse_x; if (y) *y = mouse_y; }
API(void, XPLMGetWindowGeometry, XPLMWindowID h, int *l, int *t, int *r, int *b) { ON_WINDOW("XPLMGetWindowGeometry", ); if (l) *l = w->l; if (t) *t = w->t; if (r) *r = w->r; if (b) *b = w->b; }
API(void, XPLMSetWindowGeometry, XPLMWindowID h, int l, int t, int r, int b) { ON_WINDOW("XPLMSetWindowGeometry", ); w->l = l; w->t = t; w->r = r; w->b = b; }
API(int, XPLMGetWindowIsVisible, XPLMWindowID h) { ON_WINDOW("XPLMGetWindowIsVisible", 0); return w->visible; }
API(void, XPLMSetWindowIsVisible, XPLMWindowID h, int on) { ON_WINDOW("XPLMSetWindowIsVisible", ); w->visible = on != 0; if (!on && focus == w) focus_to(NULL); }
API(int, XPLMWindowIsPoppedOut, XPLMWindowID h) { ON_WINDOW("XPLMWindowIsPoppedOut", 0); return w->mode == xplm_WindowPopOut; }
API(int, XPLMWindowIsInVR, XPLMWindowID h) { ON_WINDOW("XPLMWindowIsInVR", 0); return w->mode == xplm_WindowVR; }
API(void, XPLMSetWindowGravity, XPLMWindowID h, float l, float t, float r, float b) { ON_WINDOW("XPLMSetWindowGravity", ); (void)w; if (l < 0 || l > 1 || t < 0 || t > 1 || r < 0 || r > 1 || b < 0 || b > 1) fault(who, "bad argument", "XPLMSetWindowGravity", "beyond 0 to 1"); }
API(void, XPLMSetWindowResizingLimits, XPLMWindowID h, int a, int b, int c, int d) { ON_WINDOW("XPLMSetWindowResizingLimits", ); (void)w; if (a > c || b > d) fault(who, "bad argument", "XPLMSetWindowResizingLimits", "the smallest size %d x %d is above the largest %d x %d", a, b, c, d); }
API(void, XPLMSetWindowPositioningMode, XPLMWindowID h, XPLMWindowPositioningMode m, int monitor) { ON_WINDOW("XPLMSetWindowPositioningMode", ); (void)monitor; w->mode = m; }
API(void, XPLMSetWindowTitle, XPLMWindowID h, const char *s) { ON_WINDOW("XPLMSetWindowTitle", ); snprintf(w->title, sizeof w->title, "%s", s ? s : ""); }
API(void *, XPLMGetWindowRefCon, XPLMWindowID h) { ON_WINDOW("XPLMGetWindowRefCon", NULL); return w->p.refcon; }
API(void, XPLMSetWindowRefCon, XPLMWindowID h, void *ref) { ON_WINDOW("XPLMSetWindowRefCon", ); w->p.refcon = ref; }
API(void, XPLMTakeKeyboardFocus, XPLMWindowID h)
{
    Window *w = NULL; WHO("XPLMTakeKeyboardFocus");
    if (h && !(w = window_at(who, "XPLMTakeKeyboardFocus", h))) return;
    if (w && !w->visible) return;
    focus_to(w);
}
API(int, XPLMHasKeyboardFocus, XPLMWindowID h) { WHO("XPLMHasKeyboardFocus"); return h ? (void *)focus == h : focus == NULL; }
API(void, XPLMBringWindowToFront, XPLMWindowID h) { ON_WINDOW("XPLMBringWindowToFront", ); w->front = ++front_count; }
API(int, XPLMIsWindowInFront, XPLMWindowID h) { int i; ON_WINDOW("XPLMIsWindowInFront", 0); if (!w->visible) return 0; for (i = 0; i < COUNT(windows); ++i) if (windows[i].used && windows[i].visible && windows[i].front > w->front) return 0; return 1; }
static Window *visible_window(int n) { int i; for (i = 0; i < COUNT(windows); ++i) if (windows[i].used && windows[i].visible && plug[windows[i].who].enabled && !n--) return &windows[i]; return NULL; }
int window_count(void) { int n = 0; while (visible_window(n)) ++n; return n; }
void window_click(unsigned r1, unsigned r2)
{
    int n = window_count(), x, y, k; Window *w; Visit v;
    if (!n) return;
    w = visible_window((int)(r1 % (unsigned)n)); x = w->l + (int)(r2 % 997 * (unsigned)abs(w->r - w->l) / 997); y = w->b + (int)(r2 / 997 % 997 * (unsigned)abs(w->t - w->b) / 997); mouse_x = x; mouse_y = y;
    if (w->p.handleCursorFunc) { v = visit(w->who, "mouse pointer over a window"); w->p.handleCursorFunc((XPLMWindowID)w, x, y, w->p.refcon); leave(v); }
    if (r1 / 7 % 4 == 0) { if (w->p.handleMouseWheelFunc) { v = visit(w->who, "wheel over a window"); w->p.handleMouseWheelFunc((XPLMWindowID)w, x, y, 0, r1 / 31 % 2 ? 1 : -1, w->p.refcon); leave(v); } return; }
    for (k = xplm_MouseDown; k <= xplm_MouseUp && w->used; ++k) { XPLMHandleMouseClick_f f = r1 / 7 % 4 == 1 ? w->p.handleRightClickFunc : w->p.handleMouseClickFunc; if (!f) break; v = visit(w->who, "click into a window"); f((XPLMWindowID)w, x, y, k, w->p.refcon); leave(v); }
}

/* ---- pictures ---- */
static bool png(const char *path, int w, int h, const unsigned char *bgra)
{
    CGColorSpaceRef s = CGColorSpaceCreateWithName(kCGColorSpaceSRGB); bool ok = false; unsigned char *flip = malloc((size_t)w * (size_t)h * 4); int y; CGContextRef c;
    for (y = 0; y < h; ++y) memcpy(flip + (size_t)y * (size_t)w * 4, bgra + (size_t)(h - 1 - y) * (size_t)w * 4, (size_t)w * 4);
    c = CGBitmapContextCreate(flip, (size_t)w, (size_t)h, 8, (size_t)w * 4, s, (CGBitmapInfo)kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little);
    if (c) {
        CGImageRef i = CGBitmapContextCreateImage(c); CFURLRef u = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)strlen(path), false); CGImageDestinationRef d = CGImageDestinationCreateWithURL(u, CFSTR("public.png"), 1, NULL);
        if (d) { CGImageDestinationAddImage(d, i, NULL); ok = CGImageDestinationFinalize(d); CFRelease(d); }
        CFRelease(u); CGImageRelease(i); CGContextRelease(c);
    }
    CGColorSpaceRelease(s); free(flip);
    return ok;
}
static void paint(const Canvas *c, double x, double y, double w, double h, double level)
{
    glEnable(GL_TEXTURE_2D); glDisable(GL_CULL_FACE); glDisable(GL_BLEND); glBindTexture(GL_TEXTURE_2D, c->tex); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR); glGenerateMipmapEXT(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE); glColor4d(level, level, level, 1);
    glBegin(GL_QUADS); glTexCoord2f(0, 0); glVertex2d(x, y); glTexCoord2f(1, 0); glVertex2d(x + w, y); glTexCoord2f(1, 1); glVertex2d(x + w, y + h); glTexCoord2f(0, 1); glVertex2d(x, y + h); glEnd();
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glColor4f(1, 1, 1, 1); glEnable(GL_BLEND);
}
static bool save(Canvas *c, const char *path) { unsigned char *p = malloc((size_t)c->w * (size_t)c->h * 4); bool ok; glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, c->fbo); glPixelStorei(GL_PACK_ALIGNMENT, 4); glReadPixels(0, 0, c->w, c->h, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, p); ok = png(path, c->w, c->h, p); free(p); return ok; }
static bool sheet_of(const Canvas *c, double scale, double level, const char *path) { Canvas s = {0}; bool ok; if (!canvas(&s, (int)(c->w * scale), (int)(c->h * scale))) return false; prepare(&s, 0, s.w, 0, s.h); paint(c, 0, 0, s.w, s.h, level); ok = save(&s, path); canvas_free(&s); return ok; }
bool picture_panel(const char *path, double scale) { return sheet_of(&panel, scale, 1, path); }
bool picture_windows(const char *path) { return sheet_of(&screen, 1, 1, path); }
bool picture_device(const char *id, const char *path) { Device *d = named(id); return d && sheet_of(&d->c, 1, 1, path); }
/* All screens beside each other in the order of their making, as bright as the pilot sees them. */
static int colours(const Canvas *c)   /* 0: one colour everywhere */
{
    size_t i, n = (size_t)c->w * (size_t)c->h; unsigned *p = malloc(n * 4); int many = 0;
    glBindFramebufferEXT(GL_FRAMEBUFFER_EXT, c->fbo); glPixelStorei(GL_PACK_ALIGNMENT, 4); glReadPixels(0, 0, c->w, c->h, GL_RGBA, GL_UNSIGNED_BYTE, p);
    for (i = 1; i < n && many < 1000; ++i) many += p[i] != p[0];
    free(p); return many;
}
static void again(Device *d) { Visit v; prepare(&d->c, 0, d->c.w, 0, d->c.h); drawing = 1; v = visit(d->who, d->id); d->p.drawCallback(d->p.refcon); leave(v); drawing = 0; while (glGetError()) { } }
static void hidden_by_culling(void)
{
    int i;
    for (i = 0; i < COUNT(devices); ++i) {
        Device *d = &devices[i]; int lost;
        if (!d->used || !plug[d->who].enabled || !d->bound || colours(&d->c)) continue;
        culling = false; again(d); lost = colours(&d->c); culling = true; again(d);
        if (lost) fault(d->who, "hidden by culling", d->id, "one colour everywhere, but not without GL_CULL_FACE");
    }
}
bool picture_devices(const char *path, int height)
{
    enum { WIDE = 2400, GAP = 8 }; Canvas s = {0}; int i, pass, x, y, w, rows = 1; bool ok;
    for (pass = 0; pass < 2; ++pass) {
        x = GAP; y = 0;
        if (pass) { if (!canvas(&s, WIDE, rows * (height + GAP) + GAP)) return false; prepare(&s, 0, s.w, 0, s.h); glClearColor(0.2f, 0.22f, 0.25f, 1); glClear(GL_COLOR_BUFFER_BIT); }
        for (i = 0; i < COUNT(devices); ++i) {
            Device *d = &devices[i]; if (!d->used) continue;
            w = d->c.w * height / d->c.h; if (x + w + GAP > WIDE) { x = GAP; ++y; }
            if (pass) paint(&d->c, x, s.h - (y + 1) * (height + GAP), w, height, 0.15 + 0.85 * fmin(1, d->p.brightnessCallback ? d->level / fmax(0.05, (double)ambient_light) : 1));
            x += w + GAP;
        }
        rows = y + 1;
    }
    ok = save(&s, path); canvas_free(&s); hidden_by_culling();
    return ok;
}

/* ---- what a plugin did not give back ---- */
void draw_left_behind(int who)
{
    int i, n = 0;
    for (i = 0; i < COUNT(devices); ++i) if (devices[i].used && devices[i].who == who) { fault(who, "left behind", "an avionics device", "%s: the SDK asks to destroy it before the plugin is unloaded", devices[i].id); device_free(&devices[i]); }
    for (i = 0; i < COUNT(windows); ++i) if (windows[i].used && windows[i].who == who) { fault(who, "left behind", "a window", "%s", windows[i].title); if (focus == &windows[i]) focus = NULL; windows[i].used = false; }
    for (i = 0; i < COUNT(draws); ++i) if (draws[i].used && draws[i].who == who) { fault(who, "left behind", "a drawing function", "phase %d", draws[i].phase); draws[i].used = false; }
    for (i = 0; i < COUNT(sniffers); ++i) if (sniffers[i].used && sniffers[i].who == who) { fault(who, "left behind", "a key sniffer", " "); sniffers[i].used = false; }
    for (i = 0; i < ntextures; ++i) if (textures[i].who == who) { if (glIsTexture(textures[i].name)) { ++n; glDeleteTextures(1, &textures[i].name); } textures[i] = textures[--ntextures]; --i; }
    if (n) fault(who, "left behind", "textures", "%d textures: each reload of the aircraft costs their memory again", n);
}
