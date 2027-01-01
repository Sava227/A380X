/* SPDX-License-Identifier: GPL-3.0-or-later
 * Windows: pictures of the displays straight from the graphics card.
 *
 * The display host captures its pages as Direct3D 11 textures. Without this file they are read back into main memory, copied twice
 * and sent to the graphics card again with glTexSubImage2D, up to four pictures of 7 to 10 MB for every frame of the simulator, on
 * X-Plane's main thread. Here the host copies each picture into one of XPKIT_SLOTS shared textures instead, and OpenGL samples the same
 * memory (GL_EXT_memory_object_win32). The keyed mutex of each texture orders the two on the graphics card.
 *
 * Agreement, in the v9 fields of a380x_xpkit_shared.h (their layout is unchanged, so an older host or plugin simply keeps to the pixels):
 *   surface_id[view][0]      host: the number of its present set of textures, 0 none. It is part of their names.
 *   surface_id[view][1], [2] host: the graphics card they are on (LUID). OpenGL on another one cannot sample them.
 *   surface_mode[view]       plugin: the number of the set it has opened and proven. Only then does the host use the textures.
 *   surface_front[view]      host: XPKIT_SLOT0 + slot, or XPKIT_SURFACE_PIXELS for a picture in the pixel arrays. Both may alternate.
 * Every texture is made with a known pattern. A set whose pattern does not come back is never used.
 *
 * Needs <GL/gl.h>, a current OpenGL context in every function but xpkit_slots_wanted, and xpkit_shared / xpkit_shared_name.
 */
#define XPKIT_GL_RGBA8 0x8058
#define XPKIT_GL_CLAMP_TO_EDGE 0x812F
#define XPKIT_GL_SWIZZLE_R 0x8E42
#define XPKIT_GL_SWIZZLE_B 0x8E44
#define XPKIT_GL_SWIZZLE_A 0x8E45
#define XPKIT_GL_DEDICATED 0x9581
#define XPKIT_GL_D3D11_IMAGE 0x958B
#define XPKIT_GL_DEVICE_LUID 0x9599
typedef void (APIENTRY *XpKitGlNames)(GLsizei, GLuint *);
typedef void (APIENTRY *XpKitGlDelete)(GLsizei, const GLuint *);
typedef void (APIENTRY *XpKitGlParameter)(GLuint, GLenum, const GLint *);
typedef void (APIENTRY *XpKitGlImport)(GLuint, unsigned long long, GLenum, const void *);
typedef void (APIENTRY *XpKitGlStorage)(GLenum, GLsizei, GLenum, GLsizei, GLsizei, GLuint, unsigned long long);
typedef GLboolean (APIENTRY *XpKitGlAcquire)(GLuint, unsigned long long, GLuint);
typedef GLboolean (APIENTRY *XpKitGlReleaseKey)(GLuint, unsigned long long);
typedef void (APIENTRY *XpKitGlBytes)(GLenum, GLubyte *);
typedef void (APIENTRY *XpKitGlRead)(GLuint, GLint, GLint, GLint, GLint, GLsizei, GLsizei, GLsizei, GLenum, GLenum, GLsizei, void *);
static struct {
    int state;                                    /* 0 not asked yet, 1 this OpenGL can, -1 it cannot */
    XpKitGlNames create;
    XpKitGlDelete destroy;
    XpKitGlParameter parameter;
    XpKitGlImport import;
    XpKitGlStorage storage;
    XpKitGlAcquire acquire;
    XpKitGlReleaseKey release;
    XpKitGlBytes bytes;
    XpKitGlRead read;
} xpkit_slot_gl;
typedef struct { unsigned set, refused; GLuint memory[XPKIT_SLOTS], texture[XPKIT_SLOTS]; } XpKitSlots;
static XpKitSlots xpkit_slots[XPKIT_SLOT_VIEWS];

static void *xpkit_slot_proc(const char *name)
{
    union { PROC proc; void *pointer; } p;
    p.proc = wglGetProcAddress(name);
    return p.pointer;
}
static int xpkit_slot_gl_ready(void)
{
    if (!xpkit_slot_gl.state) {
        union { void *p; XpKitGlNames create; XpKitGlDelete destroy; XpKitGlParameter parameter; XpKitGlImport import; XpKitGlStorage storage;
                XpKitGlAcquire acquire; XpKitGlReleaseKey release; XpKitGlBytes bytes; XpKitGlRead read; } f;
        int all = 1;
#define XPKIT_SLOT_LOAD(field, name) (f.p = xpkit_slot_proc(name), all &= f.p != NULL, xpkit_slot_gl.field = f.field)
        XPKIT_SLOT_LOAD(create, "glCreateMemoryObjectsEXT");
        XPKIT_SLOT_LOAD(destroy, "glDeleteMemoryObjectsEXT");
        XPKIT_SLOT_LOAD(parameter, "glMemoryObjectParameterivEXT");
        XPKIT_SLOT_LOAD(import, "glImportMemoryWin32NameEXT");
        XPKIT_SLOT_LOAD(storage, "glTexStorageMem2DEXT");
        XPKIT_SLOT_LOAD(acquire, "glAcquireKeyedMutexWin32EXT");
        XPKIT_SLOT_LOAD(release, "glReleaseKeyedMutexWin32EXT");
        XPKIT_SLOT_LOAD(bytes, "glGetUnsignedBytevEXT");
        XPKIT_SLOT_LOAD(read, "glGetTextureSubImage");
#undef XPKIT_SLOT_LOAD
        xpkit_slot_gl.state = all ? 1 : -1;
    }
    return xpkit_slot_gl.state > 0;
}
/* X-Plane's graphics card: low and high half of its LUID. 0: not known (no OpenGL context now, or this OpenGL cannot say). */
static int xpkit_slots_card(uint32_t card[2])
{
    GLubyte luid[8] = {0};
    card[0] = card[1] = 0;
    if (!wglGetCurrentContext() || !xpkit_slot_gl_ready()) return 0;
    for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; ++i) {}
    xpkit_slot_gl.bytes(XPKIT_GL_DEVICE_LUID, luid);
    if (glGetError() != GL_NO_ERROR) return 0;
    memcpy(card, luid, 8);
    return card[0] || card[1];
}
static void xpkit_slots_close(XpKitSlots *s)
{
    for (int i = 0; i < XPKIT_SLOTS; ++i) {
        if (s->texture[i]) glDeleteTextures(1, &s->texture[i]);
        if (s->memory[i]) xpkit_slot_gl.destroy(1, &s->memory[i]);
        s->texture[i] = s->memory[i] = 0;
    }
    s->set = 0;
}
/* The pattern of a new texture: 1 as it is, 2 red and blue the other way round, 0 something else. */
static int xpkit_slot_pattern(GLuint texture, int width, int height)
{
    unsigned char a[4] = {0}, b[4] = {0};
    static const unsigned char top[3] = XPKIT_SLOT_TOP, bottom[3] = XPKIT_SLOT_BOTTOM;
    xpkit_slot_gl.read(texture, 0, 3, 3, 0, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, 4, a);
    xpkit_slot_gl.read(texture, 0, width - 4, height - 4, 0, 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, 4, b);
    if (!memcmp(a, top, 3) && !memcmp(b, bottom, 3)) return 1;
    return a[0] == top[2] && a[1] == top[1] && a[2] == top[0] && b[0] == bottom[2] && b[1] == bottom[1] && b[2] == bottom[0] ? 2 : 0;
}
/* Open the host's set <set> of a view. NULL: done; otherwise why not. */
static const char *xpkit_slots_open(XpKitSlots *s, int view, unsigned set)
{
    const int width = xpkit_view_width(view), height = xpkit_view_height(view);
    const GLint yes = 1;
    uint32_t card[2], ours[2];
    const char *why = NULL;
    int names[XPKIT_SLOTS];
    const int count = XPKIT_SLOT_COUNT(view);
    if (!xpkit_slot_gl_ready()) return "this graphics driver cannot share pictures between Direct3D and OpenGL";
    card[0] = atomic_load(&xpkit_shared->surface_id[view][1]);
    card[1] = atomic_load(&xpkit_shared->surface_id[view][2]);
    if (!xpkit_slots_card(ours) || memcmp(ours, card, 8)) {
        /* Its card was not known when this helper was started: it is now. Once; the supervision starts the next one. */
        if ((ours[0] || ours[1]) && !xpkit_windows_told) { xpkit_windows_told = 1; xpkit_windows_kill(); }
        return "the displays are drawn by another graphics card than X-Plane";
    }
    XPLMGenerateTextureNumbers(names, count);
    for (int i = 0; i < count; ++i) s->texture[i] = (GLuint)names[i];
    xpkit_slot_gl.create(count, s->memory);
    for (int i = 0; i < count && !why; ++i) {
        wchar_t name[192];
        int pattern = 0;
        if (swprintf(name, 192, XPKIT_SLOT_NAME, xpkit_shared_name, set, view, i) < 0) { why = "name too long"; break; }
        xpkit_slot_gl.parameter(s->memory[i], XPKIT_GL_DEDICATED, &yes);
        xpkit_slot_gl.import(s->memory[i], (unsigned long long)width * (unsigned long long)height * 8, XPKIT_GL_D3D11_IMAGE, name);
        if (glGetError() != GL_NO_ERROR) { why = "the shared pictures could not be opened"; break; }
        XPLMBindTexture2d((int)s->texture[i], 0);
        xpkit_slot_gl.storage(GL_TEXTURE_2D, 1, XPKIT_GL_RGBA8, width, height, s->memory[i], 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, XPKIT_GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, XPKIT_GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, XPKIT_GL_SWIZZLE_A, GL_ONE);           /* opaque, as the pixels */
        if (glGetError() != GL_NO_ERROR) { why = "OpenGL does not take the shared pictures as textures"; break; }
        if (xpkit_slot_gl.acquire(s->memory[i], 0, 50)) {
            pattern = xpkit_slot_pattern(s->texture[i], width, height);
            xpkit_slot_gl.release(s->memory[i], 0);
        }
        if (glGetError() != GL_NO_ERROR || !pattern) { why = "the shared pictures do not look as they should"; break; }
        if (pattern == 2) {
            glTexParameteri(GL_TEXTURE_2D, XPKIT_GL_SWIZZLE_R, GL_BLUE);
            glTexParameteri(GL_TEXTURE_2D, XPKIT_GL_SWIZZLE_B, GL_RED);
        }
    }
    if (why) { xpkit_slots_close(s); return why; }
    s->set = set;
    return NULL;
}
/* The texture of a front value, 0 if it is none of an opened set. Lock it around the drawing; unlock only what was locked. */
static GLuint xpkit_slot_texture(int view, unsigned front)
{
    return view >= 0 && view < XPKIT_SLOT_VIEWS && xpkit_slots[view].set && front >= XPKIT_SLOT0 && front < XPKIT_SLOT0 + XPKIT_SLOT_COUNT(view) ?
           xpkit_slots[view].texture[front - XPKIT_SLOT0] : 0;
}
static int xpkit_slot_lock(int view, unsigned front) { return xpkit_slot_gl.acquire(xpkit_slots[view].memory[front - XPKIT_SLOT0], 0, 4); }
static void xpkit_slot_unlock(int view, unsigned front) { xpkit_slot_gl.release(xpkit_slots[view].memory[front - XPKIT_SLOT0], 0); }
/* The first lock or unlock of a frame makes the main thread wait for the driver's thread. So all displays do it together, at the first
 * draw of a frame: the picture that was shown is unlocked when the next one is locked, and one that is still the newest stays locked.
 * The host writes only into the others, first into the one that is free longest. It may want to read the one that is shown (fetch()
 * waits 0.3 s for it): every XPKIT_SLOT_REST all are free from the start of a simulator frame to its first draw, and so they are
 * when nothing is drawn. */
#define XPKIT_SLOT_REST 0.2   /* s */
static unsigned xpkit_slot_held[XPKIT_SLOT_VIEWS];      /* front value, 0: none */
static unsigned char xpkit_slot_drawn[XPKIT_SLOT_VIEWS];
static unsigned xpkit_slots_taken;                       /* the frame they were locked for */
static int xpkit_slot_hold(int view, unsigned front)
{
    if (xpkit_slot_held[view] == front) return 1;
    if (xpkit_slot_held[view]) xpkit_slot_unlock(view, xpkit_slot_held[view]);
    xpkit_slot_held[view] = xpkit_slot_lock(view, front) ? front : 0;
    return xpkit_slot_held[view] != 0;
}
static void xpkit_slots_release(int all)   /* 0: only of the displays that were not drawn in the last frame */
{
    for (int v = 0; v < XPKIT_SLOT_VIEWS; ++v) {
        if (!xpkit_slot_held[v] || (!all && xpkit_slot_drawn[v])) continue;
        xpkit_slot_unlock(v, xpkit_slot_held[v]);
        xpkit_slot_held[v] = 0;
    }
}
static int xpkit_slots_idle;                             /* simulator frames since the last draw */
static void xpkit_slots_frame(double now)                /* start of a simulator frame, with an OpenGL context */
{
    static double rested;
    if (++xpkit_slots_idle < 2 && now - rested < XPKIT_SLOT_REST) return;
    rested = now;
    xpkit_slots_release(1);
}
/* Top of every PFD/ND device draw: open a new set of the host, once. */
static void xpkit_slots_check(int view)
{
    XpKitSlots *s;
    unsigned set;
    const char *why;
    char line[240];
    static const char *const names[XPKIT_SLOT_VIEWS] = {"PFD-L", "PFD-R", "ND-L", "ND-R", "MFD-L", "MFD-R", "SD", "EFB-L", "EFB-R"};
    if (!xpkit_shared || view < 0 || view >= XPKIT_SLOT_VIEWS) return;
    s = &xpkit_slots[view];
    set = atomic_load_explicit(&xpkit_shared->surface_id[view][0], memory_order_acquire);
    if (!set || set == s->set || set == s->refused) return;
    if (xpkit_slot_held[view]) { xpkit_slot_unlock(view, xpkit_slot_held[view]); xpkit_slot_held[view] = 0; }
    xpkit_slots_close(s);
    if (xpkit_kind[view] == 3) { xpkit_kind[view] = 0; xpkit_uploaded[view] = 0; }   /* what it showed is gone */
    why = xpkit_slots_open(s, view, set);
    if (why) s->refused = set;
    else atomic_store_explicit(&xpkit_shared->surface_mode[view], set, memory_order_release);
    snprintf(line, sizeof(line), "A380X xp-kit: %s pictures %s%s%s\n", names[view],
             why ? "through main memory (" : "shared on the graphics card", why ? why : "", why ? ")" : "");
    XPLMDebugString(line);
}
/* With the other textures of the plugin (shutdown). */
static void xpkit_slots_shutdown(void)
{
    xpkit_slots_release(1);
    for (int v = 0; v < XPKIT_SLOT_VIEWS; ++v) { if (xpkit_slots[v].set) xpkit_slots_close(&xpkit_slots[v]); xpkit_slots[v].refused = 0; }
}
