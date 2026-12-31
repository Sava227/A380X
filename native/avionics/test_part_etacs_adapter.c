/* SPDX-License-Identifier: GPL-3.0-or-later
 * The taxi camera's X-Plane side (a380x_etacs.inc) against mocks of XPLM and OpenGL: X-Plane's camera instrument is a
 * pinhole camera at the pose that the plugin wrote, over a painted taxiway, a few frames late and in either pass of the
 * panel; the displays are a software canvas. Who sees the cameras and when, which pixels are copied, where they appear,
 * and above all: the attitude of a PFD is untouched unless there is a live picture or a short wait on the ground.
 * Argument 1: an empty folder. Argument 2 (optional): the folder etacs/ beside this file, to write preview pictures. */
/* with: a380x_mfd_draw.c */
#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "XPLMDataAccess.h"
#include "XPLMGraphics.h"
#include "XPLMPlanes.h"
#include "XPLMPlugin.h"
#include "XPLMUtilities.h"
#include "a380x_mfd_draw.h"
#include "test_flypad_settings.h"

#define ARRAY_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))
static int checks;
#define CHECK(c) do { ++checks; if (!(c)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); abort(); } } while (0)

/* ---- X-Plane: datarefs, log, aircraft file ---------------------------------------------------------------------------- */
typedef struct {
    char name[80];
    int there, writable, sets, i[4];
    float f[16];
    XPLMGetDatai_f geti; XPLMSetDatai_f seti; XPLMGetDataf_f getf; XPLMSetDataf_f setf;
    void *refcon;
} Ref;
static Ref ref_table[48];
static int ref_count, questions;                       /* questions: how often the plugin read a dataref */
static int plugin_enabled = 1;                         /* 0: XPLM answers 0 for every dataref of ours (XPLMDataAccess.h) */
static Ref *ref(const char *name)
{
    int i;
    for (i = 0; i < ref_count; ++i) if (!strcmp(ref_table[i].name, name)) return &ref_table[i];
    assert(ref_count < ARRAY_LEN(ref_table));
    snprintf(ref_table[ref_count].name, sizeof(ref_table[0].name), "%s", name);
    return &ref_table[ref_count++];
}
XPLMDataRef XPLMFindDataRef(const char *name) { Ref *r = ref(name); return r->there ? r : NULL; }
int XPLMCanWriteDataRef(XPLMDataRef r) { return ((Ref *)r)->writable; }
int XPLMGetDatai(XPLMDataRef h) { Ref *r = h; ++questions; return !r->geti ? r->i[0] : plugin_enabled ? r->geti(r->refcon) : 0; }
float XPLMGetDataf(XPLMDataRef h) { Ref *r = h; ++questions; return !r->getf ? r->f[0] : plugin_enabled ? r->getf(r->refcon) : 0; }
void XPLMSetDatai(XPLMDataRef h, int v) { Ref *r = h; assert(r && r->writable); ++r->sets; if (r->seti) r->seti(r->refcon, v); else r->i[0] = v; }
void XPLMSetDataf(XPLMDataRef h, float v) { Ref *r = h; assert(r && r->writable); ++r->sets; if (r->setf) r->setf(r->refcon, v); else r->f[0] = v; }
int XPLMGetDatavf(XPLMDataRef h, float *v, int from, int n) { Ref *r = h; ++questions; assert(from == 0 && n <= 16); memcpy(v, r->f, (size_t)n * sizeof(*v)); return n; }
int XPLMGetDatavi(XPLMDataRef h, int *v, int from, int n) { Ref *r = h; ++questions; assert(from == 0 && n <= 4); memcpy(v, r->i, (size_t)n * sizeof(*v)); return n; }
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID types, int writable, XPLMGetDatai_f geti, XPLMSetDatai_f seti,
    XPLMGetDataf_f getf, XPLMSetDataf_f setf, XPLMGetDatad_f gd, XPLMSetDatad_f sd, XPLMGetDatavi_f gvi, XPLMSetDatavi_f svi,
    XPLMGetDatavf_f gvf, XPLMSetDatavf_f svf, XPLMGetDatab_f gb_, XPLMSetDatab_f sb, void *readref, void *writeref)
{
    Ref *r = ref(name);
    (void)gd; (void)sd; (void)gvi; (void)svi; (void)gvf; (void)svf; (void)gb_; (void)sb; (void)writeref;
    assert(!r->there && types == (xplmType_Int | xplmType_Float) && geti && getf && !writable == !seti && !writable == !setf);
    r->there = 1; r->writable = writable; r->geti = geti; r->seti = seti; r->getf = getf; r->setf = setf; r->refcon = readref;
    return r;
}
void XPLMUnregisterDataAccessor(XPLMDataRef h) { Ref *r = h; assert(r->there); r->there = 0; r->geti = NULL; r->getf = NULL; }
static int out(const char *name)                       /* one of our own datarefs; both types say the same */
{
    char full[80];
    snprintf(full, sizeof(full), "a380x/xp12/etacs/%s", name);
    XPLMDataRef r = XPLMFindDataRef(full);
    assert(r && (int)lroundf(XPLMGetDataf(r)) == XPLMGetDatai(r));
    return XPLMGetDatai(r);
}
static void set_out(const char *name, float value)
{
    char full[80];
    snprintf(full, sizeof(full), "a380x/xp12/etacs/%s", name);
    if (value == floorf(value)) XPLMSetDatai(XPLMFindDataRef(full), (int)value);
    else XPLMSetDataf(XPLMFindDataRef(full), value);
}
static char log_text[4096];
static int log_lines;
void XPLMDebugString(const char *s)
{
    assert(strlen(s) && s[strlen(s) - 1] == '\n' && !strncmp(s, "A380X ETACS: ", 13));
    snprintf(log_text, sizeof(log_text), "%s", s);
    ++log_lines;
}
static char folder[600], acf_path[700];
void XPLMGetNthAircraftModel(int index, char *name, char *path) { assert(index == 0); strcpy(name, "A380X-XP12.acf"); strcpy(path, acf_path); }
XPLMPluginID XPLMGetMyID(void) { return 7; }
void XPLMGetPluginInfo(XPLMPluginID id, char *name, char *path, char *signature, char *description)
{
    (void)signature; (void)description;
    assert(id == 7 && !name);
    sprintf(path, "%s/A380XAvionics/mac_x64/A380XAvionics.xpl", folder);
}
static void write_file(const char *path, const void *bytes, size_t n) { FILE *f = fopen(path, "wb"); assert(f && fwrite(bytes, 1, n, f) == n && !fclose(f)); }
static void write_acf(int with_camera)
{
    char text[600];
    snprintf(text, sizeof(text), "A\n1200 Version\nPANEL_3D_BEGIN\nGROUP A380 NATIVE AVIONIC\n  LOCKED\n  HIDE\nEND_GROUP\n%sPANEL_3D_END\n", with_camera ?
             "GROUP A380 ETACS CAMERA\n  SHOW_EQUAL 1.000000 a380x/xp12/etacs/camera_shown\n  GROUP_OPEN\n  EFIS_camera camera.png\n    POS 512.000000 872.000000\n\nEND_GROUP\n" : "");
    write_file(acf_path, text, strlen(text));
}

/* ---- X-Plane's camera instrument: what it saw `lag` frames ago, 640 x 640 pixels ------------------------------------- */
typedef struct { double x, y, z, sin, cos, f; } Pose;
static Pose poses[8];                                  /* the newest first */
static int lag = 2, picture_pass = 2, night, dead;     /* night: no light at all outside; dead: the instrument draws nothing */
static double off_x, off_z;                            /* the aircraft beside and along the painted taxiway */
static Pose pose_of(double x, double y, double z, double pitch, double fov)
{
    return (Pose){x, y, z, sin(pitch * M_PI / 180), cos(pitch * M_PI / 180), 320 / tan(fov * M_PI / 360)};
}
static void ground(double x, double z, unsigned char c[4])   /* a 23 m taxiway with a centre line, cross lines every 7.5 m, grass */
{
    static const unsigned char grass[3] = {92, 104, 70}, asphalt[3] = {104, 106, 112}, line[3] = {214, 164, 60}, joint[3] = {80, 82, 92};
    const double ax = fabs(x - off_x), az = fabs(fmod(fabs(z - off_z) + 3.75, 7.5) - 3.75);
    memcpy(c, ax > 11.5 ? grass : ax < .1 || fabs(ax - 11.2) < .15 ? line : az < .06 ? joint : asphalt, 3);
}
static void camera_pixel(double px, double py, unsigned char c[4])      /* px, py from the top left */
{
    const Pose *p = &poses[lag];
    const double up = (320 - py) / p->f, dy = up * p->cos + p->sin, fwd = p->cos - up * p->sin;
    memset(c, 0, 4);
    if (night) return;
    if (dy >= -1e-3) { c[0] = 150; c[1] = 180; c[2] = 220; return; }
    const double s = (-5.443 - p->y) / dy;
    ground(p->x + s * (px - 320) / p->f, p->z - s * fwd, c);
}

/* ---- OpenGL: the panel's frame buffer (computed on demand), textures, a canvas --------------------------------------- */
typedef unsigned int GLuint;
typedef int GLint;
typedef int GLsizei;
typedef unsigned char GLubyte;
typedef unsigned char GLboolean;
#define GL_TRUE 1
#define GL_FALSE 0
#define GL_QUADS 7
#define GL_TRIANGLE_FAN 6
#define GL_TEXTURE_2D 0x0DE1
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_LINEAR 0x2601
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_RGBA 0x1908
#define GL_ALPHA 0x1906
#define GL_UNSIGNED_BYTE 0x1401
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_SCISSOR_TEST 0x0C11
#define GL_ONE 1
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define CANVAS 1024
static float canvas[CANVAS][CANVAS][4];                /* [y up][x] */
static struct { int width, height, format, alive; unsigned char *data; } textures[32];
static int texture_count, bound, texturing, blending, premultiplied, alpha_mask = 1, depth;
static int gl_calls, reads, copies, copied[4], panel_down, panel_scale = 1, panel_pass, pack_buffer = 1;
static float color[4] = {1, 1, 1, 1}, matrix[4] = {1, 1, 0, 0}, stack[8][4], next_uv[2], vertex[64][4];
static int vertices, primitive;
static float rows_of[32][2];                           /* of each texture: the first and the last row of its last use */

static void panel_pixel(int x, int y, unsigned char c[4])                /* window coordinates of the frame buffer, y up */
{
    static const unsigned char edge[4] = {38, 73, 92, 255}, bed[4] = {4, 10, 18, 255};
    double px = (x + .5) * panel_scale, py = (y + .5) * panel_scale;
    if (panel_down) py = 2048 - py;
    memset(c, 0, 4);
    /* The aircraft's Panel.png has the frame of the retired flyPad target there: what is left when no camera draws over it. */
    if (panel_pass == 1 && px >= 152 && px < 872 && py >= 516 && py < 1016) memcpy(c, px < 155 || px >= 869 || py < 519 || py >= 1013 ? edge : bed, 4);
    if (dead || panel_pass != picture_pass || px < 192 || px >= 832 || py < 552 || py >= 1192) return;
    camera_pixel(px - 192, 1192 - py, c);
}
void XPLMGenerateTextureNumbers(int *ids, int count) { ++gl_calls; while (count-- > 0) { *ids++ = ++texture_count; assert(texture_count < 32); textures[texture_count].alive = 1; } }
void XPLMBindTexture2d(int id, int unit) { ++gl_calls; assert(unit == 0 && id > 0 && textures[id].alive); bound = id; }
void XPLMSetGraphicsState(int fog, int tex, int light, int alpha_test, int blend, int depth_test, int depth_write)
{ ++gl_calls; assert(!fog && !light && !alpha_test && !depth_test && !depth_write && tex < 2); texturing = tex; blending = blend; }
static void glReadPixels(int x, int y, int w, int h, int format, int type, unsigned char *out_)
{
    ++gl_calls; ++reads;
    assert(!pack_buffer && h == 1 && format == GL_RGBA && type == GL_UNSIGNED_BYTE && w <= 640);
    for (int i = 0; i < w; ++i) panel_pixel(x + i, y, out_ + 4 * i);
}
static void glCopyTexSubImage2D(int target, int level, int tx, int ty, int x, int y, int w, int h)
{
    ++gl_calls; ++copies;
    assert(target == GL_TEXTURE_2D && !level && !tx && !ty && w == textures[bound].width && h == textures[bound].height && textures[bound].format == GL_RGBA);
    copied[0] = x; copied[1] = y; copied[2] = w; copied[3] = h;
    for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i) panel_pixel(x + i, y + j, textures[bound].data + 4 * ((size_t)j * (size_t)w + (size_t)i));
}
static void glTexImage2D(int target, int level, int internal, int w, int h, int border, int format, int type, const void *data)
{
    size_t bytes = (size_t)w * (size_t)h * (format == GL_ALPHA ? 1 : 4);
    ++gl_calls;
    assert(target == GL_TEXTURE_2D && !level && internal == format && !border && type == GL_UNSIGNED_BYTE);
    free(textures[bound].data);
    textures[bound].data = calloc(bytes, 1); textures[bound].width = w; textures[bound].height = h; textures[bound].format = format;
    if (data) memcpy(textures[bound].data, data, bytes);
}
static void glDeleteTextures(int n, const GLuint *ids) { ++gl_calls; while (n-- > 0) { assert(textures[*ids].alive); textures[*ids].alive = 0; free(textures[*ids].data); textures[*ids].data = NULL; ++ids; } }
static void glGetIntegerv(int name, GLint *v) { ++gl_calls; assert(name == GL_UNPACK_ALIGNMENT); *v = 4; }
static void glPixelStorei(int name, int v) { ++gl_calls; assert(name == GL_UNPACK_ALIGNMENT && (v == 1 || v == 4)); }
static void glTexParameteri(int target, int name, int v) { ++gl_calls; assert(target == GL_TEXTURE_2D && name && v); }
static void glEnable(int c) { (void)c; assert(0); }                      /* the scissor of mfd_gl_draw is not used here */
static void glDisable(int c) { (void)c; assert(0); }
static void glScissor(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; assert(0); }
static void glBlendFunc(int s, int d) { ++gl_calls; assert(d == GL_ONE_MINUS_SRC_ALPHA && (s == GL_ONE || s == GL_SRC_ALPHA)); premultiplied = s == GL_ONE; }
static void glColorMask(int r, int g, int b, int a) { ++gl_calls; assert(r && g && b); alpha_mask = a; }
static void glPushMatrix(void) { ++gl_calls; assert(depth < 8); memcpy(stack[depth++], matrix, sizeof(matrix)); }
static void glPopMatrix(void) { ++gl_calls; assert(depth > 0); memcpy(matrix, stack[--depth], sizeof(matrix)); }
static void glTranslatef(float x, float y, float z) { ++gl_calls; assert(z == 0); matrix[2] += x * matrix[0]; matrix[3] += y * matrix[1]; }
static void glScalef(float x, float y, float z) { ++gl_calls; assert(z == 1); matrix[0] *= x; matrix[1] *= y; }
static void glColor4f(float r, float g, float b, float a) { ++gl_calls; color[0] = r; color[1] = g; color[2] = b; color[3] = a; }
static void glColor4ub(GLubyte r, GLubyte g, GLubyte b, GLubyte a) { glColor4f(r / 255.f, g / 255.f, b / 255.f, a / 255.f); }
static void glTexCoord2f(float u, float v) { next_uv[0] = u; next_uv[1] = v; }
static void fill(const float p[][4], int n)            /* a convex polygon; textures by the affine map of its first corners */
{
    const float ax = p[1][0] - p[0][0], ay = p[1][1] - p[0][1], bx = p[n - 1][0] - p[0][0], by = p[n - 1][1] - p[0][1], det = ax * by - ay * bx;
    const int w = textures[bound].width, h = textures[bound].height;
    float lo = 1e9f, hi = -1e9f;
    if (texturing) { rows_of[bound][0] = fminf(p[0][3], p[n - 1][3]) * (float)h; rows_of[bound][1] = fmaxf(p[0][3], p[n - 1][3]) * (float)h; }
    for (int i = 0; i < n; ++i) { lo = fminf(lo, p[i][1]); hi = fmaxf(hi, p[i][1]); }
    for (int y = (int)fmaxf(0, floorf(lo)); y < CANVAS && (float)y <= hi; ++y) {
        const float cy = (float)y + .5f;
        float from = 1e9f, to = -1e9f;
        for (int i = 0; i < n; ++i) {                  /* where the row crosses the edges */
            const float *a = p[i], *b = p[(i + 1) % n];
            if ((a[1] <= cy) == (b[1] <= cy)) continue;
            const float x = a[0] + (cy - a[1]) * (b[0] - a[0]) / (b[1] - a[1]);
            from = fminf(from, x); to = fmaxf(to, x);
        }
        for (int x = (int)fmaxf(0, ceilf(from - .5f)); x < CANVAS && (float)x + .5f < to; ++x) {
            float src[4], *dst = canvas[y][x];
            memcpy(src, color, sizeof(src));
            if (texturing) {
                const float cx = (float)x + .5f, s = ((cx - p[0][0]) * by - (cy - p[0][1]) * bx) / det, t = (ax * (cy - p[0][1]) - ay * (cx - p[0][0])) / det;
                const float u = p[0][2] + s * (p[1][2] - p[0][2]) + t * (p[n - 1][2] - p[0][2]), v = p[0][3] + s * (p[1][3] - p[0][3]) + t * (p[n - 1][3] - p[0][3]);
                const int tx = (int)fminf((float)(w - 1), fmaxf(0, floorf(u * (float)w))), ty = (int)fminf((float)(h - 1), fmaxf(0, floorf(v * (float)h)));
                const unsigned char *texel = textures[bound].data + (textures[bound].format == GL_ALPHA ? 1 : 4) * (ty * w + tx);
                if (textures[bound].format == GL_ALPHA) src[3] *= *texel / 255.f;
                else for (int k = 0; k < 4; ++k) src[k] *= texel[k] / 255.f;
            }
            for (int k = 0; k < 3; ++k) dst[k] = blending ? src[k] * (premultiplied ? 1 : src[3]) + dst[k] * (1 - src[3]) : src[k];
            if (alpha_mask) dst[3] = src[3];
        }
    }
}
static void glBegin(int mode) { ++gl_calls; assert((mode == GL_QUADS || mode == GL_TRIANGLE_FAN) && (!texturing || (textures[bound].alive && textures[bound].data))); primitive = mode; vertices = 0; }
static void glVertex2f(float x, float y)
{
    assert(vertices < 64);
    vertex[vertices][0] = x * matrix[0] + matrix[2]; vertex[vertices][1] = y * matrix[1] + matrix[3];
    vertex[vertices][2] = next_uv[0]; vertex[vertices][3] = next_uv[1];
    if (++vertices == 4 && primitive == GL_QUADS) { fill((const float (*)[4])vertex, 4); vertices = 0; }
}
static void glEnd(void) { if (primitive == GL_TRIANGLE_FAN) fill((const float (*)[4])vertex, vertices); else assert(!vertices); }
static struct { int ready; } gb;                                         /* the batching of a380x_gl_batch.h, as far as it is used */
static int gb_probe(void) { return 1; }
static void gb_bind_buffer(int target, int buffer) { assert(target == 0x88EB && !buffer); pack_buffer = 0; }

/* ---- the parts of the plugin around it -------------------------------------------------------------------------------- */
enum { DU_CHANNELS_PER_SIDE = 3, DU_PFD = 0 };
static float ground_speed_knots, gear_values[5];
static struct { XPLMDataRef on_ground; struct { int display_valid, navigation_valid; } side[2]; } refs;
static struct { int taxi_requested; } efis[2];
static struct { float level; } du_channels[6];
enum { FLP_R_FLAP_ANIM };
static double flaps;
static double flp_value(int which) { assert(which == FLP_R_FLAP_ANIM); return flaps; }
#include "a380x_mfd_render.inc"
#include "a380x_etacs.inc"

/* ---- the scenes ------------------------------------------------------------------------------------------------------- */
static int passes_drawn = 3, video;                    /* which passes X-Plane draws; the SD shows VIDEO */
static float fps = 30;
static void frame(int panel)                           /* one of X-Plane's frames, with or without the 3-D panel */
{
    static const char *const names[7] = {"X", "Y", "Z", "pitch", "heading", "roll", ""};
    double v[7];
    char name[80];
    etacs_update(1 / fps, video);
    for (int i = 0; i < 7; ++i) {
        snprintf(name, sizeof(name), i < 6 ? "sim/cockpit2/camera/camera_offset_%s" : "sim/cockpit2/camera/camera_field_of_view%s", names[i]);
        v[i] = ref(name)->f[0];
    }
    memmove(poses + 1, poses, sizeof(poses) - sizeof(*poses));
    assert((v[4] == 0 && v[5] == 0) || v[4] == 77);    /* 77: nobody wrote a pose yet */
    poses[0] = pose_of(v[0], v[1], v[2], v[3], v[6]);
    for (int pass = 1; panel && pass <= 2; ++pass) if (passes_drawn & pass) {
        ref("sim/graphics/view/panel_render_type")->i[0] = panel_pass = pass;
        pack_buffer = 1;
        etacs_capture();
    }
}
static void run(double seconds, int panel) { for (int n = (int)(seconds * fps + .5); n > 0; --n) frame(panel); }

static void matrices(int down, int scale)              /* how X-Plane sets up the panel's frame buffer */
{
    float *mv = ref("sim/graphics/view/modelview_matrix")->f, *pr = ref("sim/graphics/view/projection_matrix")->f;
    int *vp = ref("sim/graphics/view/viewport")->i;
    memset(mv, 0, 16 * sizeof(*mv)); memset(pr, 0, 16 * sizeof(*pr));
    mv[0] = mv[5] = mv[10] = mv[15] = 1; pr[0] = 2 / 2048.f; pr[5] = (down ? -2 : 2) / 2048.f; pr[10] = -1; pr[12] = -1; pr[13] = down ? 1 : -1; pr[15] = 1;
    vp[0] = vp[1] = 0; vp[2] = vp[3] = 2048 / scale;
    panel_down = down; panel_scale = scale;
}
static void start(void)                                /* X-Plane and the aircraft by day, parked, everything on, a fresh plugin */
{
    static const char *const numbers[] = {"sim/cockpit2/camera/camera_offset_X", "sim/cockpit2/camera/camera_offset_Y", "sim/cockpit2/camera/camera_offset_Z",
        "sim/cockpit2/camera/camera_offset_pitch", "sim/cockpit2/camera/camera_offset_heading", "sim/cockpit2/camera/camera_offset_roll",
        "sim/cockpit2/camera/camera_field_of_view", "sim/cockpit2/switches/camera_power_on"};
    static const char *const others[] = {"sim/graphics/view/panel_render_type", "sim/graphics/view/modelview_matrix", "sim/graphics/view/projection_matrix",
        "sim/graphics/view/viewport", "sim/graphics/misc/outside_light_level_r", "sim/flightmodel2/gear/tire_steer_actual_deg", "sim/flightmodel/failures/onground_any"};
    for (int i = 0; i < ARRAY_LEN(numbers); ++i) { Ref *r = ref(numbers[i]); r->there = r->writable = 1; r->sets = 0; r->f[0] = 77; r->i[0] = 0; }
    for (int i = 0; i < ARRAY_LEN(others); ++i) { Ref *r = ref(others[i]); r->there = 1; r->writable = 0; }
    ref("sim/graphics/misc/outside_light_level_r")->f[0] = 1; ref("sim/flightmodel2/gear/tire_steer_actual_deg")->f[0] = 0; flaps = 0;
    refs.on_ground = XPLMFindDataRef("sim/flightmodel/failures/onground_any"); ref("sim/flightmodel/failures/onground_any")->i[0] = 1;
    matrices(0, 1);
    lag = 2; picture_pass = 2; night = dead = 0; passes_drawn = 3; video = 0; fps = 30; off_x = off_z = 0;
    plugin_enabled = 1; ground_speed_knots = 12.4f; gear_values[0] = 1;
    memset(efis, 0, sizeof(efis));
    for (int s = 0; s < 2; ++s) { refs.side[s].display_valid = refs.side[s].navigation_valid = 1; du_channels[s * DU_CHANNELS_PER_SIDE].level = .8f; }
    flypad_save("CONFIG_TAXI_CAMERA", "1");
    write_acf(1);
    etacs_init();
    log_lines = gl_calls = reads = copies = 0; log_text[0] = 0;
}
static void stop(void)
{
    etacs_shutdown(); mfd_gl_shutdown();
    for (int i = 1; i <= texture_count; ++i) assert(!textures[i].alive);
    for (int i = 0; i < ref_count; ++i) assert(strncmp(ref_table[i].name, "a380x/", 6) || !ref_table[i].there);
    texture_count = 0; gb.ready = 0;
    assert(!depth && alpha_mask);
}

/* A display with a page on it: every pixel has its own colour. */
static float page_pixels[CANVAS][CANVAS][4];
static void page(void)
{
    if (page_pixels[0][0][3] == 0)
        for (int y = 0; y < CANVAS; ++y) for (int x = 0; x < CANVAS; ++x) for (int k = 0; k < 4; ++k)
            page_pixels[y][x][k] = k == 3 ? 1 : (float)((x * (7 + 4 * k) + y * (13 + 2 * k)) % 200 + 30) / 255.f;
    memcpy(canvas, page_pixels, sizeof(canvas));
}
/* How many pixels of the page changed in a part of the display (y down). The screen itself stays opaque everywhere. */
static int changed_in(int x0, int y0, int x1, int y1)
{
    int n = 0;
    for (int y = 1024 - y1; y < 1024 - y0; ++y) for (int x = x0; x < x1; ++x) { n += memcmp(canvas[y][x], page_pixels[y][x], 3 * sizeof(float)) != 0; assert(canvas[y][x][3] == 1); }
    return n;
}
static int changed(int y0, int y1) { return changed_in(0, y0, 768, y1); }
static void draw_pfd_page(int side) { page(); etacs_draw_pfd(side, 0, 0, 768, 1024); assert(!depth && alpha_mask && !premultiplied); }
static void draw_sd_page(void) { page(); etacs_draw_sd(); assert(!depth && alpha_mask && !premultiplied); }
static int is(double x, double y, int r, int g, int b)                   /* the pixel under a point of the display (y down) */
{
    const float *c = canvas[1023 - (int)floor(y)][(int)floor(x)];
    return fabsf(c[0] * 255 - (float)r) < 2 && fabsf(c[1] * 255 - (float)g) < 2 && fabsf(c[2] * 255 - (float)b) < 2;
}
static int count(int x0, int y0, int x1, int y1, int r, int g, int b) { int n = 0; for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) n += is(x, y, r, g, b); return n; }
#define MAGENTA 0xff, 0x94, 0xff
#define AMBER 0xe6, 0x80, 0x00
#define GREEN 0, 255, 0
#define WHITE 255, 255, 255
#define BLACK 0, 0, 0
#define BAR 0x27, 0x25, 0x25
static void picture_file(const char *name)
{
    char path[700];
    snprintf(path, sizeof(path), "%s/%s.ppm", folder, name);
    FILE *f = fopen(path, "wb");
    assert(f);
    fprintf(f, "P6\n768 1024\n255\n");
    for (int y = 1023; y >= 0; --y) for (int x = 0; x < 768; ++x) for (int k = 0; k < 3; ++k) fputc((int)lroundf(fminf(1, canvas[y][x][k]) * 255), f);
    fclose(f);
}

/* The rule of the feature: whatever the state, the upper part of the PFD is touched for a live picture or a short wait only.
 * `seconds` of frames, a PFD drawn after every one. Returns the states that were seen, as bits. */
static unsigned watch(double seconds, int panel)
{
    unsigned seen = 0;
    double covered = 0;
    for (int n = (int)(seconds * fps + .5); n > 0; --n) {
        int state;
        frame(panel);
        state = out("state");
        seen |= 1u << state;
        covered += (state == ETACS_WAIT) / fps;
        if (n % 10 && n > 3) continue;                 /* three pictures per second are enough for the eye of a test */
        draw_pfd_page(0);
        if (state == ETACS_PICTURE) CHECK(changed(0, 762) > 700 * 700);
        else if (state == ETACS_WAIT) CHECK(changed(0, 762) == 762 * 768);
        else CHECK(!changed(0, 762));
        CHECK(state == ETACS_FAILED ? changed(762, 1024) > 500 && changed(762, 1024) < 5000 && !changed(799, 1024) : !changed(762, 1024));
    }
    CHECK(covered < 20.1);
    return seen;
}
#define ONLY(state) (1u << (state))

static void test_who_sees_it(void)
{
    start();
    CHECK(!out("camera_shown") && out("state") == ETACS_OFF && out("hold_frames") == 3 && out("pass") == 0 && out("overlay") == 1);
    run(3, 1);
    /* Nobody looks: nothing is written, nothing is read back or copied. */
    CHECK(!out("camera_shown") && !ref("sim/cockpit2/camera/camera_offset_X")->sets && !gl_calls && !log_lines && etacs.installed == -1);
    draw_pfd_page(0); CHECK(!changed(0, 1024));
    questions = 0; etacs_capture(); CHECK(!questions); frame(0); CHECK(questions == 1);      /* only: are we on the ground? */
    /* TAXI on the captain's panel. */
    efis[0].taxi_requested = 1;
    frame(1);
    CHECK(out("camera_shown") && out("state") == ETACS_WAIT && ref("sim/cockpit2/switches/camera_power_on")->i[0] == 1);
    CHECK(fabsf(ref("sim/cockpit2/camera/camera_offset_X")->f[0]) < 1e-6 && fabsf(ref("sim/cockpit2/camera/camera_offset_Y")->f[0] + 2.563f) < 1e-4 &&
          fabsf(ref("sim/cockpit2/camera/camera_offset_Z")->f[0] + 17.123f) < 1e-4 && fabsf(ref("sim/cockpit2/camera/camera_offset_pitch")->f[0] + 17.1f) < 1e-4 &&
          !ref("sim/cockpit2/camera/camera_offset_heading")->f[0] && !ref("sim/cockpit2/camera/camera_offset_roll")->f[0] && fabsf(ref("sim/cockpit2/camera/camera_field_of_view")->f[0] - 79.4f) < 1e-4);
    CHECK(watch(1, 1) == (ONLY(ETACS_WAIT) | ONLY(ETACS_PICTURE)) && log_lines == 1 && strstr(log_text, "panel pass 2, 640 x 442 pixels") );
    draw_pfd_page(1); CHECK(!changed(0, 1024));                           /* the first officer's PFD is his own */
    int fin = 0;
    for (int i = 0; i < 20; ++i) { frame(1); fin += fabsf(ref("sim/cockpit2/camera/camera_offset_Y")->f[0] - 14.147f) < 1e-4 && fabsf(ref("sim/cockpit2/camera/camera_offset_pitch")->f[0] + 34.6f) < 1e-4 && fabsf(ref("sim/cockpit2/camera/camera_offset_Z")->f[0] - 32.227f) < 1e-4; }
    CHECK(fin >= 8 && fin <= 12);                                         /* half of the time it looks from the fin */
    /* 60 kt: the selection falls, also on the other side, and does not come back by itself. */
    efis[1].taxi_requested = 1; ground_speed_knots = 59; run(.2, 1);
    CHECK(efis[0].taxi_requested && efis[1].taxi_requested);
    draw_pfd_page(1); CHECK(changed(0, 762) > 500000);
    ground_speed_knots = 61; frame(1);
    CHECK(!efis[0].taxi_requested && !efis[1].taxi_requested);
    draw_pfd_page(0); CHECK(!changed(0, 1024));
    ground_speed_knots = 59; frame(1); CHECK(!efis[0].taxi_requested && out("camera_shown"));
    run(2.2, 1);
    CHECK(!out("camera_shown") && out("state") == ETACS_OFF);             /* 2 s later nothing is drawn any more */
    int calls = gl_calls, sets = ref("sim/cockpit2/camera/camera_offset_X")->sets;
    run(3, 1); CHECK(gl_calls == calls && ref("sim/cockpit2/camera/camera_offset_X")->sets == sets);
    /* In the air, and with a broken ground speed. */
    efis[0].taxi_requested = 1; ref("sim/flightmodel/failures/onground_any")->i[0] = 0; ground_speed_knots = 40; frame(1); CHECK(!efis[0].taxi_requested && !out("camera_shown"));
    ref("sim/flightmodel/failures/onground_any")->i[0] = 1; efis[1].taxi_requested = 1; ground_speed_knots = NAN; frame(1); CHECK(!efis[1].taxi_requested && !out("camera_shown"));
    ground_speed_knots = 0;
    /* A dark display unit does not keep the camera running; the selection stays. */
    efis[0].taxi_requested = 1; run(1, 1); CHECK(out("state") == ETACS_PICTURE);
    refs.side[0].display_valid = 0; run(2.2, 1); CHECK(!out("camera_shown") && efis[0].taxi_requested);
    refs.side[0].display_valid = 1; run(1, 1); CHECK(out("state") == ETACS_PICTURE);
    du_channels[0].level = 0; run(2.2, 1); CHECK(!out("camera_shown"));
    /* The SD, on the ground and in flight, with all PFDs off. */
    video = 1; run(1, 1); CHECK(out("state") == ETACS_PICTURE);
    ref("sim/flightmodel/failures/onground_any")->i[0] = 0; ground_speed_knots = 480; run(1, 1); CHECK(out("state") == ETACS_PICTURE && !efis[0].taxi_requested);
    /* The plugin is switched off in X-Plane's plugin admin: the panel hides the instrument at once. On again: a new start. */
    plugin_enabled = 0; CHECK(!out("camera_shown")); plugin_enabled = 1; etacs_plane_loaded();
    frame(1); CHECK(out("camera_shown") && out("state") == ETACS_WAIT); run(1, 1); CHECK(out("state") == ETACS_PICTURE);
    video = 0; run(2.2, 1); CHECK(!out("camera_shown") && log_lines == 2);
    stop();
}

/* A PFD that shows the page unless ...: every state, and every way into it. */
static void test_attitude_rule(void)
{
    start(); efis[0].taxi_requested = 1;
    CHECK(watch(2, 1) == (ONLY(ETACS_WAIT) | ONLY(ETACS_PICTURE)));
    CHECK(watch(5, 0) == (ONLY(ETACS_PICTURE) | ONLY(ETACS_PAUSED)));     /* external view, the PFD in its own window */
    CHECK(watch(1, 1) == (ONLY(ETACS_PAUSED) | ONLY(ETACS_PICTURE)));     /* and back */
    CHECK(watch(12, 1) == ONLY(ETACS_PICTURE));                           /* a look at the pixels every 5 s disturbs nothing */
    /* The instrument goes dark by day (its bus): noticed within 5 s, the PFD is free 2 s later, the reason after 20 s. */
    dead = 1;
    CHECK(watch(8, 1) == (ONLY(ETACS_PICTURE) | ONLY(ETACS_PAUSED)) && log_lines == 1);
    CHECK(watch(20, 1) == (ONLY(ETACS_PAUSED) | ONLY(ETACS_FAILED)) && log_lines == 2 && strstr(log_text, "no picture for 20 s"));
    CHECK(watch(10, 1) == ONLY(ETACS_FAILED) && log_lines == 2);
    dead = 0;
    CHECK(watch(3, 1) & ONLY(ETACS_PICTURE)); CHECK(watch(2, 1) == ONLY(ETACS_PICTURE) && log_lines == 2);   /* it recovers by itself */
    stop();
    /* The instrument never draws anything, on a panel of full and of half size, stored from either end. */
    for (int down = 0; down < 2; ++down) for (int scale = 1; scale <= 2; ++scale) {
        start(); matrices(down, scale); dead = 1; efis[0].taxi_requested = 1;
        CHECK(watch(19.5, 1) == ONLY(ETACS_WAIT)); CHECK(watch(1, 1) & ONLY(ETACS_FAILED)); CHECK(watch(5, 1) == ONLY(ETACS_FAILED) && log_lines == 1 && !copies);
        stop();
    }
    /* The panel is never drawn: selected by a key in an external view, the PFD in its own window. */
    start(); efis[0].taxi_requested = 1;
    CHECK(watch(1.9, 0) == ONLY(ETACS_WAIT)); run(.3, 0); CHECK(watch(60, 0) == ONLY(ETACS_PAUSED) && !log_lines);
    CHECK(watch(1, 1) & ONLY(ETACS_PICTURE));
    stop();
}

static void test_not_available(void)
{
    /* An aircraft file from before, a file that cannot be read, X-Plane without one of the datarefs, the pilot's switch. */
    start(); write_acf(0); efis[0].taxi_requested = 1;
    CHECK(watch(3, 1) == ONLY(ETACS_FAILED) && !out("camera_shown") && log_lines == 1 && strstr(log_text, "no camera instrument") && !ref("sim/cockpit2/camera/camera_offset_X")->sets && !reads && !copies);
    write_acf(1); etacs_plane_loaded();
    CHECK(watch(1, 1) & ONLY(ETACS_PICTURE));                             /* the aircraft was updated and loaded again */
    etacs_plane_loaded();
    CHECK(watch(1, 1) & ONLY(ETACS_PICTURE) && log_lines == 3);           /* and once more, with TAXI still on */
    stop();
    start(); remove(acf_path); efis[0].taxi_requested = 1; CHECK(watch(1, 1) & ONLY(ETACS_PICTURE)); stop();
    start(); ref("sim/graphics/view/viewport")->there = 0; etacs_shutdown(); etacs_init(); efis[1].taxi_requested = 1; efis[0].taxi_requested = 1;
    CHECK(watch(1, 1) == ONLY(ETACS_FAILED) && !out("camera_shown") && log_lines == 1 && strstr(log_text, "sim/graphics/view/viewport")); stop();
    start(); ref("sim/cockpit2/camera/camera_offset_Z")->writable = 0; efis[0].taxi_requested = 1;
    CHECK(watch(1, 1) == ONLY(ETACS_FAILED) && strstr(log_text, "camera_offset_Z")); stop();
    start(); ref("sim/cockpit2/switches/camera_power_on")->there = 0; ref("sim/graphics/misc/outside_light_level_r")->there = 0; etacs_shutdown(); etacs_init();
    efis[0].taxi_requested = 1; CHECK(watch(1, 1) & ONLY(ETACS_PICTURE)); stop();      /* these two are not needed */
    start(); flypad_save("CONFIG_TAXI_CAMERA", "0"); efis[0].taxi_requested = 1;
    CHECK(watch(3, 1) == ONLY(ETACS_FAILED) && !out("camera_shown") && !log_lines && !reads && efis[0].taxi_requested);
    flypad_save("CONFIG_TAXI_CAMERA", "1"); CHECK(watch(1, 1) & ONLY(ETACS_PICTURE));
    flypad_save("CONFIG_TAXI_CAMERA", "0"); CHECK(watch(3, 1) == ONLY(ETACS_FAILED) && !out("camera_shown"));
    stop();
}

/* Which pass of the panel carries the picture; day and night. */
static void test_passes(void)
{
    for (picture_pass = 1; picture_pass <= 2; ++picture_pass) for (int drawn = 1; drawn <= 3; ++drawn) {
        int p = picture_pass;
        start(); picture_pass = p; passes_drawn = drawn; efis[0].taxi_requested = 1; run(3, 1);
        CHECK(out("state") == (drawn & p ? ETACS_PICTURE : ETACS_WAIT) && etacs.live_pass == (drawn & p ? p : 0));
        stop(); picture_pass = p;
    }
    start(); picture_pass = 1; set_out("pass", 1); efis[0].taxi_requested = 1; run(1, 1); CHECK(out("state") == ETACS_PICTURE);
    set_out("pass", 2); run(1, 1); draw_pfd_page(0); CHECK(out("state") == ETACS_PICTURE && is(300, 180, BLACK));       /* as told */
    set_out("pass", 3); CHECK(out("pass") == 2); set_out("pass", -1); CHECK(out("pass") == 2); set_out("pass", 0); CHECK(!out("pass"));
    set_out("hold_frames", 0); set_out("hold_frames", 7); CHECK(out("hold_frames") == 3); set_out("hold_frames", 6); CHECK(out("hold_frames") == 6);
    run(3, 1); CHECK(out("state") == ETACS_PICTURE);
    set_out("fov", 60.5f); frame(1); CHECK(ref("sim/cockpit2/camera/camera_field_of_view")->f[0] == 60.5f); set_out("fov", 5); frame(1); CHECK(ref("sim/cockpit2/camera/camera_field_of_view")->f[0] == 60.5f);
    set_out("fov", NAN); CHECK(out("fov") == 61 && etacs.fov == 60.5f);
    stop();
    /* Night: a black picture is a picture once the camera has shown that it works, and none before. */
    start(); efis[0].taxi_requested = 1; run(2, 1); night = 1; ref("sim/graphics/misc/outside_light_level_r")->f[0] = .01f;
    CHECK(watch(30, 1) == ONLY(ETACS_PICTURE));
    efis[0].taxi_requested = 0; run(3, 1); CHECK(!out("camera_shown")); efis[0].taxi_requested = 1; run(2, 1); CHECK(out("state") == ETACS_PICTURE);
    stop();
    start(); efis[0].taxi_requested = 1; night = 1; ref("sim/graphics/misc/outside_light_level_r")->f[0] = .01f;
    CHECK(watch(25, 1) == (ONLY(ETACS_WAIT) | ONLY(ETACS_FAILED))); night = 0; run(2, 1); CHECK(out("state") == ETACS_PICTURE);   /* the first lamp */
    stop();
}

/* A camera that is late, a panel stored from the top, a panel of half the size: the right pixels at the right place. */
static void test_capture(void)
{
    for (int down = 0; down < 2; ++down) for (int scale = 1; scale <= 2; ++scale) for (int late = 0; late <= 2; ++late) {
        start(); matrices(down, scale); lag = late; efis[0].taxi_requested = 1; set_out("overlay", 0); run(1, 1);
        CHECK(out("state") == ETACS_PICTURE && etacs.area[0] == 640 / scale);
        for (int i = 0; i < 8; ++i) {                                     /* only the shown rows, from the middle of the square */
            int view = etacs.core.view, before = copies, rows = view ? 442 : 174;
            while (copies == before) { view = etacs.core.view; rows = view ? 442 : 174; frame(1); }
            CHECK(copied[0] == 192 / scale && copied[2] == 640 / scale && copied[3] == rows / scale);
            CHECK(fabs(copied[1] - (down ? 2048 - 872 - rows / 2. : 872 - rows / 2.) / scale) <= .5);
        }
        draw_pfd_page(0);
        /* Every point of the ground where the real camera would show it: a grid of the panes against the painted taxiway. */
        for (int v = 0; v < 2; ++v) {
            int same = 0, all = 0;
            for (int y = 3; y < etacs_pfd_pane[v].height - 3; y += 11) for (int x = 118; x < 766; x += 17) {
                unsigned char c[4];
                poses[lag] = pose_of(0, etacs_pose[v].y, etacs_pose[v].z, etacs_pose[v].pitch, 79.4);
                camera_pixel((x + .5) / 1.2, (640 - etacs_pose[v].rows) / 2. + (y + .5) / etacs_pfd_pane[v].height * etacs_pose[v].rows, c);
                same += is(x, etacs_pfd_pane[v].top + y, c[0], c[1], c[2]); ++all;
            }
            CHECK(same > all * (scale == 1 ? .94 : .90));                 /* lines are a pixel wide: a few samples beside them */
        }
        stop();
    }
    /* Held too short for a late camera, the two pictures are swapped: the sign to look for in the simulator. */
    start(); lag = 2; set_out("hold_frames", 1); efis[0].taxi_requested = 1; set_out("overlay", 0); run(1, 1); draw_pfd_page(0);
    CHECK(is(384, 205, 104, 106, 112) || is(384, 205, 80, 82, 92) || is(384, 205, 92, 104, 70) || is(384, 205, 214, 164, 60));
    stop();
}

/* Overlay files like those of tools/etacs_overlay.py: every picture has a colour of its own. */
static void own_files(void)
{
    static const struct { const char *name; int w, h, count, x, y; unsigned char c[4]; int step; } file[3] = {
        {"wings", 120, 50, 9, 0, 100, {10, 200, 40, 255}, 0}, {"fuselage", 200, 150, 1, 100, 100, {250, 250, 250, 255}, 0}, {"nose_gear", 50, 100, 29, 400, 0, {50, 0, 70, 255}, 1}};
    for (int f = 0; f < 3; ++f) {
        const int head[5] = {file[f].w, file[f].h, file[f].count, file[f].x, file[f].y}, row = 4 * file[f].w;
        const size_t n = 24 + (size_t)(row * file[f].h * file[f].count);
        unsigned char *bytes = calloc(n, 1), *p = bytes + 24;
        char path[700];
        memcpy(bytes, "A3OV", 4);
        for (int i = 0; i < 5; ++i) { bytes[4 + 4 * i] = (unsigned char)head[i]; bytes[5 + 4 * i] = (unsigned char)(head[i] >> 8); }
        for (int k = 0; k < file[f].count; ++k) for (int y = 0; y < file[f].h; ++y) for (int x = 0; x < file[f].w; ++x, p += 4) {
            memcpy(p, file[f].c, 4); p[file[f].step] = (unsigned char)(p[file[f].step] + k);
            if (f == 1 && y < 100) memset(p, 0, 4);                       /* the fuselage: nothing, half of it, all of it */
            if (f == 1 && y < 100 && x >= 100) { p[0] = p[1] = p[2] = 60; p[3] = 128; }
        }
        snprintf(path, sizeof(path), "%s/A380XAvionics/etacs/%s.a3ov", folder, file[f].name); write_file(path, bytes, n);
        free(bytes);
    }
}

/* What is drawn where, against the measured displays of the real aircraft. */
static void test_layout(void)
{
    double x, d;
    start(); efis[0].taxi_requested = 1; run(1, 1); draw_pfd_page(0);
    /* No overlay files: only our own aircraft is missing. The bar, the edges of the panes, the lower PFD. */
    CHECK(strstr(log_text, "own aircraft not found") && changed(0, 762) > 760 * 760 && !changed(762, 1024));
    CHECK(count(0, 209, 768, 231, BAR) == 22 * 768 && !count(200, 208, 700, 209, BAR) && !count(200, 231, 700, 232, BAR));
    /* The marks: at the places of a380x_etacs_project, squares 14 units with a dark edge, on the painted taxiway's edge. */
    for (int s = -1; s <= 1; s += 2) {
        const double q[3] = {5. * s, etacs_ground_y, 4.8768 - 30.24}, b[3] = {11.5 * s, etacs_ground_y, 4.8768 + 3};
        CHECK(a380x_etacs_project(ETACS_BELLY, q, &x, &d) && is(x, d * 209, MAGENTA));
        CHECK(count((int)x - 12, (int)(d * 209) - 12, (int)x + 13, (int)(d * 209) + 13, MAGENTA) == 14 * 14 && is(x - 8.3, d * 209, BLACK) && is(x, d * 209 + 8.3, BLACK));
        CHECK(a380x_etacs_project(ETACS_FIN, b, &x, &d) && is(x, 231 + d * 531, MAGENTA));
    }
    CHECK(count(0, 231, 768, 762, MAGENTA) > 400 && count(0, 0, 768, 209, MAGENTA) == 2 * 14 * 14);
    /* The ground speed: a black box in the corner, the word white, the number green, "XX" amber without navigation data. */
    CHECK(is(1, 1, BLACK) && is(112, 42, BLACK) && !is(114, 20, BLACK) && !is(60, 44, BLACK) && count(0, 0, 50, 43, WHITE) > 100 && count(60, 0, 113, 43, GREEN) > 100 && !count(0, 0, 113, 43, AMBER));
    refs.side[0].navigation_valid = 0; frame(1); draw_pfd_page(0); CHECK(count(60, 0, 113, 43, AMBER) > 100 && !count(60, 0, 113, 43, GREEN));
    refs.side[0].navigation_valid = 1; stop();
    /* The wait: black, with a word. */
    start(); efis[0].taxi_requested = 1; frame(1); draw_pfd_page(0);
    CHECK(out("state") == ETACS_WAIT && !changed(762, 1024) && count(260, 340, 510, 400, WHITE) > 500 && count(114, 44, 768, 340, BLACK) == 654 * 296 && count(0, 400, 768, 762, BLACK) == 768 * 362);
    stop();
    /* Our own aircraft: patches in the colours of the picture that is shown, one half transparent, each at its place; as bright
     * as the day; the flaps and the nose wheels as they are; no nose gear when it is up; everything switched off. */
    own_files();
    start(); efis[0].taxi_requested = 1; run(1, 1); draw_pfd_page(0);
    CHECK(strstr(log_text, "own aircraft drawn"));
    CHECK(is(20, 331, 10, 200, 40) && is(119, 380, 10, 200, 40) && !is(121, 331, 10, 200, 40) && !is(20, 329, 10, 200, 40) && !is(20, 382, 10, 200, 40));      /* wings: 0, 100 of the fin's pane; 120 x 50 */
    CHECK(is(100, 345, 10, 200, 40) && is(100, 431, 250, 250, 250) && !is(100, 481, 250, 250, 250));                              /* fuselage: 100, 100; 200 x 150 */
    CHECK(is(400, 60, 50, 14, 70) && is(449, 99, 50, 14, 70) && !is(451, 60, 50, 14, 70) && !is(400, 101, 50, 14, 70));           /* nose gear: 400, 0; 50 x 100, wheels straight */
    { const float *c = canvas[1023 - 390][250]; unsigned char g[4]; poses[lag] = pose_of(0, etacs_pose[1].y, etacs_pose[1].z, etacs_pose[1].pitch, 79.4);
      camera_pixel(250.5 / 1.2, 99 + 159.5 / 531 * 442, g); CHECK(fabsf(c[0] * 255 - (60 + (float)g[0] * 127 / 255)) < 3); }      /* half transparent */
    flaps = .636; draw_pfd_page(0); CHECK(is(20, 331, 15, 200, 40) && is(20, 379, 15, 200, 40));
    { const float *r = rows_of[etacs.overlay[ETACS_WINGS]]; CHECK(r[0] > 250.49f && r[1] < 299.51f && r[1] - r[0] > 48.9f); }      /* the card mixes neighbouring rows: none of picture 4 or 6 */
    flaps = 1; draw_pfd_page(0); CHECK(is(20, 331, 18, 200, 40)); flaps = 0;
    ref("sim/flightmodel2/gear/tire_steer_actual_deg")->f[0] = -70; draw_pfd_page(0); CHECK(is(400, 2, 50, 0, 70) && is(400, 99, 50, 0, 70));
    ref("sim/flightmodel2/gear/tire_steer_actual_deg")->f[0] = 33; draw_pfd_page(0); CHECK(is(400, 60, 50, 21, 70));
    ref("sim/flightmodel/failures/onground_any")->i[0] = 0; frame(0); video = 1; frame(0); draw_sd_page(); CHECK(is(400, 130, 50, 14, 70));      /* lifted off: they centre */
    CHECK(is(20, 332, 10, 200, 40) && !is(20, 328, 10, 200, 40) && is(20, 362, 10, 200, 40) && !is(20, 366, 10, 200, 40));      /* flatter there */
    ref("sim/flightmodel/failures/onground_any")->i[0] = 1; efis[0].taxi_requested = 1; frame(1); draw_pfd_page(0); CHECK(is(400, 60, 50, 21, 70));
    ref("sim/graphics/misc/outside_light_level_r")->f[0] = .5f; draw_pfd_page(0); CHECK(is(20, 331, 5, 100, 20));
    ref("sim/graphics/misc/outside_light_level_r")->f[0] = 0; draw_pfd_page(0); CHECK(is(20, 331, 0, 6, 1));
    ref("sim/graphics/misc/outside_light_level_r")->f[0] = NAN; draw_pfd_page(0); CHECK(is(20, 331, 10, 200, 40));
    gear_values[0] = .5f; draw_pfd_page(0); CHECK(!is(400, 60, 50, 21, 70) && is(20, 331, 10, 200, 40)); gear_values[0] = 1;
    set_out("overlay", 0); draw_pfd_page(0); CHECK(!is(400, 60, 50, 21, 70) && !is(20, 331, 10, 200, 40) && !is(100, 431, 250, 250, 250));
    set_out("overlay", 1);
    /* The panel-atlas PFD (320 x 416 at x 704, y 32), when the cockpit devices are not there: the same at its place. */
    page(); etacs_draw_pfd(0, 704, 32, 320, 416);
    {
        const int low = (int)floorf(448 - 762 * 416 / 1024.f);               /* the edge above the lower PFD */
        CHECK(changed_in(704, 1024 - 448, 1024, 1024 - low - 1) > 320 * 300);
        CHECK(!changed_in(0, 0, 704, 1024) && !changed_in(704, 0, 1024, 1024 - 448) && !changed_in(704, 1024 - low, 1024, 1024));
    }
    stop();
}

static void test_sd(void)
{
    start(); video = 1;
    draw_sd_page(); CHECK(count(0, 60, 768, 664, BLACK) > 700 * 500 && count(260, 330, 510, 390, WHITE) > 500);           /* before the first frame */
    run(1, 1); draw_sd_page();
    CHECK(out("state") == ETACS_PICTURE && !changed(665, 1024) && changed(0, 664) > 700 * 600);
    CHECK(count(0, 246, 768, 260, BAR) == 14 * 768 && !count(200, 245, 700, 246, BAR) && !count(200, 260, 700, 261, BAR) && count(0, 629, 768, 664, BLACK) == 35 * 768 && !count(0, 628, 768, 629, BLACK));
    CHECK(count(0, 0, 110, 36, WHITE) > 300 && !count(200, 0, 768, 54, WHITE) && count(300, 56, 480, 92, GREEN) > 100 && is(270, 60, 0x3c, 0x3c, 0x3c) && is(1, 99, BLACK) && !is(114, 120, BLACK));
    double x, d; const double q[3] = {5, etacs_ground_y, 4.8768 - 30.24}, b[3] = {11.5, etacs_ground_y, 4.8768 + 3};
    CHECK(a380x_etacs_project(ETACS_BELLY, q, &x, &d) && is(x, 92 + d * 154, MAGENTA) && a380x_etacs_project(ETACS_FIN, b, &x, &d) && is(x, 260 + d * 369, MAGENTA));
    /* In flight: no marks on a ground that is far below; the ground speed of whichever side has one. */
    ref("sim/flightmodel/failures/onground_any")->i[0] = 0; ground_speed_knots = 1234; gear_values[0] = 0; refs.side[0].navigation_valid = 0; run(1, 1); draw_sd_page();
    CHECK(out("state") == ETACS_PICTURE && !count(0, 92, 768, 629, MAGENTA) && count(47, 98, 67, 141, GREEN) > 40 && count(87, 98, 107, 141, GREEN) > 40);
    refs.side[1].navigation_valid = 0; frame(1); draw_sd_page(); CHECK(count(60, 98, 113, 141, AMBER) > 100);
    run(5, 0); draw_sd_page(); CHECK(out("state") == ETACS_PAUSED && count(150, 142, 768, 330, BLACK) == 618 * 188 && count(200, 330, 560, 390, WHITE) > 800 && !changed(665, 1024));
    stop();
    start(); write_acf(0); video = 1; run(1, 1); draw_sd_page();
    CHECK(out("state") == ETACS_FAILED && count(290, 310, 480, 350, AMBER) > 200 && !changed(665, 1024) && count(0, 50, 768, 310, BLACK) == 768 * 260 && !count(0, 0, 768, 664, GREEN));
    stop();
}

/* The displays are drawn on demand: a redraw for every new picture, and for nothing else. */
static void test_redraws(void)
{
    int n = 0, pictures;
    start();
    for (int i = 0; i < 100; ++i) { frame(1); n += etacs_changed(0) + etacs_changed(1) + etacs_changed(ETACS_SD); }
    CHECK(!n);
    efis[0].taxi_requested = 1; frame(1); CHECK(etacs_changed(0) && !etacs_changed(0) && !etacs_changed(1));
    run(1, 1); etacs_changed(0); pictures = copies;
    for (int i = 0; i < 90; ++i) { frame(1); n += etacs_changed(0); }
    CHECK(n == copies - pictures && n >= 27 && n <= 30);
    ground_speed_knots = 13.6f; frame(0); etacs_changed(0); ground_speed_knots = 14.4f; frame(0); CHECK(!etacs_changed(0)); ground_speed_knots = 14.6f; frame(0); CHECK(etacs_changed(0));
    efis[0].taxi_requested = 0; frame(1); CHECK(etacs_changed(0)); frame(1); CHECK(!etacs_changed(0));                 /* once more, without it */
    stop();
}

static void dark(void) { for (int y = 0; y < CANVAS; ++y) for (int x = 0; x < CANVAS; ++x) for (int k = 0; k < 4; ++k) canvas[y][x][k] = k == 3 ? 1 : .05f; }
static void previews(const char *overlays)             /* for the eye: the taxiway, with the finished overlay files */
{
    for (int i = 0; i < ETACS_LAYERS; ++i) {
        char from[1100], to[700];
        snprintf(from, sizeof(from), "%s/%s", overlays, etacs_layer[i].file); snprintf(to, sizeof(to), "%s/A380XAvionics/etacs/%s", folder, etacs_layer[i].file);
        FILE *a = fopen(from, "rb"), *b = fopen(to, "wb");
        assert(a && b);
        for (int c; (c = fgetc(a)) != EOF;) fputc(c, b);
        fclose(a); fclose(b);
    }
    start(); efis[0].taxi_requested = 1; video = 1; run(1, 1);
    dark(); etacs_draw_pfd(0, 0, 0, 768, 1024); picture_file("pfd");
    dark(); etacs_draw_sd(); picture_file("sd");
    off_x = 3; off_z = 2; flaps = 1; ref("sim/flightmodel2/gear/tire_steer_actual_deg")->f[0] = 45; run(1, 1);      /* 3 m left of the line, turning right */
    dark(); etacs_draw_pfd(0, 0, 0, 768, 1024); picture_file("pfd-turn");
    stop();
}

int main(int argc, char **argv)
{
    char path[700];
    (void)mfd_gl_cursor;                               /* the renderer's only function that the camera does not use */
    if (argc < 2) { fprintf(stderr, "usage: %s <empty folder> [<folder with the overlay files>]\n", argv[0]); return 2; }
    snprintf(folder, sizeof(folder), "%s", argv[1]); snprintf(acf_path, sizeof(acf_path), "%s/test.acf", folder);
    snprintf(path, sizeof(path), "%s/A380XAvionics", folder); mkdir(path, 0755);
    snprintf(path, sizeof(path), "%s/A380XAvionics/etacs", folder); mkdir(path, 0755);
    for (int i = 0; i < ETACS_LAYERS; ++i) { snprintf(path, sizeof(path), "%s/A380XAvionics/etacs/%s", folder, etacs_layer[i].file); remove(path); }
    test_who_sees_it();
    test_attitude_rule();
    test_not_available();
    test_passes();
    test_capture();
    test_layout();
    test_sd();
    test_redraws();
    if (argc > 2) previews(argv[2]);
    printf("taxi camera in X-Plane: %d checks passed\n", checks);
    return 0;
}
