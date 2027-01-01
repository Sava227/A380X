/* SPDX-License-Identifier: GPL-3.0-or-later
 * Windows, with a real graphics card: the kept drawings of a380x_gl_batch.h. Frames with gb_keep_begin() are pixel for pixel those
 * without: before it is kept, from the card, after a change of a value, and whatever state was there before; a drawing that is not a
 * function of its own state, or has a call that the batch does not model, is never kept.
 *   gcc -std=gnu11 test_gl_keep.c -lopengl32 -lgdi32
 * With -DIBM=0 the way of macOS and Linux, a buffer for each drawing, on this same card. */
#ifndef IBM
#define IBM 1
#endif
#include <windows.h>
#include <GL/gl.h>
#include <assert.h>
#include <stdio.h>
enum { W = 256, H = 256 };
static void XPLMSetGraphicsState(int f, int t, int l, int a, int b, int d, int w)
{
    (void)f; (void)l; (void)a; (void)d; (void)w;
    if (t) glEnable(GL_TEXTURE_2D); else glDisable(GL_TEXTURE_2D);
    if (b) { glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); } else glDisable(GL_BLEND);
}
static void XPLMBindTexture2d(int t, int unit) { (void)unit; glBindTexture(GL_TEXTURE_2D, (GLuint)t); }
#if !IBM   /* their OpenGL has these as functions of the library */
typedef ptrdiff_t GLsizeiptr;
#define GL_STATIC_DRAW 0x88E4
#define REAL(type, name) ((type)(void *)wglGetProcAddress(name))
static void glBindBuffer(GLenum t, GLuint b) { REAL(void (APIENTRY *)(GLenum, GLuint), "glBindBuffer")(t, b); }
static void glGenBuffers(GLsizei n, GLuint *b) { REAL(void (APIENTRY *)(GLsizei, GLuint *), "glGenBuffers")(n, b); }
static void glDeleteBuffers(GLsizei n, const GLuint *b) { REAL(void (APIENTRY *)(GLsizei, const GLuint *), "glDeleteBuffers")(n, b); }
static void glBufferData(GLenum t, GLsizeiptr n, const void *p, GLenum use) { REAL(void (APIENTRY *)(GLenum, GLsizeiptr, const void *, GLenum), "glBufferData")(t, n, p, use); }
static void glClientActiveTexture(GLenum t) { REAL(void (APIENTRY *)(GLenum), "glClientActiveTexture")(t); }
#endif
static void XPLMDrawString(float *c, int x, int y, char *s, int *w, int f) { (void)c; (void)x; (void)y; (void)s; (void)w; (void)f; }
#include "a380x_gl_batch.h"
static GLuint texture, other;
static int drawn;
static void quad(float x, float y, float w, float h)
{
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(x, y); glTexCoord2f(1, 0); glVertex2f(x + w, y); glTexCoord2f(1, 1); glVertex2f(x + w, y + h); glTexCoord2f(0, 1); glVertex2f(x, y + h);
    glEnd();
}
typedef struct { int value, bad; } Key;
static void part(const Key *k)
{
    ++drawn;
    if (k->bad != 1) XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0);
    for (int i = 0; i < 400; ++i) { glColor4f((float)(i % 7) / 7, .5f, (float)k->value / 10, .7f); quad((float)(i % 20) * 6 + 10, (float)(i / 20) * 6 + 10, 4, 4); }
    XPLMSetGraphicsState(0, 1, 0, 0, 1, 0, 0); XPLMBindTexture2d((int)texture, 0);
    glColor4f(1, 1, 0, 1); quad(140, 20, 60, (float)(40 + k->value));
    XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0);
    if (k->bad == 2) { glPushMatrix(); glTranslatef(5, 5, 0); }
    glLineWidth(3); glColor4f(0, 1, 1, 1); glBegin(GL_LINES); glVertex2f(10, 200); glVertex2f(240, (float)(210 + k->value)); glEnd();
    if (k->bad == 2) glPopMatrix();
}
static void frame(const Key *k, int keep, int before, unsigned char *out)
{
    glViewport(0, 0, W, H); glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, W, 0, H, -1, 1); glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glClearColor(.1f, .2f, .3f, 1); glClear(GL_COLOR_BUFFER_BIT);
    gb_scope_begin();
    XPLMSetGraphicsState(0, before & 1, 0, 0, before >> 1 & 1, 0, 0); XPLMBindTexture2d((int)other, 0); glLineWidth(before & 1 ? 1.f : 5.f);
    glColor4f(1, 0, 0, .5f); quad(0, 0, 256, 20);
    if (!keep || !gb_keep_begin(0, k, (int)sizeof *k)) { part(k); if (keep) gb_keep_end(); }
    XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0);
    quad(200, 200, 30, 30);                                  /* in the colour that is left over */
    gb_scope_end();
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, out);
}
int main(void)
{
    static unsigned char a[W * H * 4], b[W * H * 4], pixels[16] = {255, 255, 255, 255, 128, 128, 128, 255, 90, 90, 90, 255, 30, 30, 30, 255};
    HWND w = CreateWindowA("STATIC", "gl", WS_POPUP, 0, 0, W, H, 0, 0, 0, 0); HDC dc = GetDC(w);
    PIXELFORMATDESCRIPTOR p = {sizeof p, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, 0, 32};
    SetPixelFormat(dc, ChoosePixelFormat(dc, &p), &p); wglMakeCurrent(dc, wglCreateContext(dc));
    typedef void (APIENTRY *Gen)(GLsizei, GLuint *); typedef void (APIENTRY *Bind)(GLenum, GLuint); typedef void (APIENTRY *Store)(GLenum, GLenum, GLsizei, GLsizei);
    typedef void (APIENTRY *Attach)(GLenum, GLenum, GLenum, GLuint);
    GLuint fb, rb;                                            /* the window is hidden: a picture of our own */
    ((Gen)(void *)wglGetProcAddress("glGenFramebuffers"))(1, &fb); ((Bind)(void *)wglGetProcAddress("glBindFramebuffer"))(0x8D40, fb);
    ((Gen)(void *)wglGetProcAddress("glGenRenderbuffers"))(1, &rb); ((Bind)(void *)wglGetProcAddress("glBindRenderbuffer"))(0x8D41, rb);
    ((Store)(void *)wglGetProcAddress("glRenderbufferStorage"))(0x8D41, GL_RGBA8, W, H); ((Attach)(void *)wglGetProcAddress("glFramebufferRenderbuffer"))(0x8D40, 0x8CE0, 0x8D41, rb);
    GLuint t[2]; glGenTextures(2, t); texture = t[0]; other = t[1];
    for (int i = 0; i < 2; ++i) { glBindTexture(GL_TEXTURE_2D, t[i]); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels + 0); }
    int kept = 0, frames = 0;
    for (int bad = 0; bad < 3; ++bad) {
        kept = 0;
        for (int i = 0; i < 90; ++i, ++frames) {
            Key k = {i / 30 * 3, bad};                       /* a new value every 30 frames */
            frame(&k, 0, i % 4, a);
            int n = drawn; frame(&k, 1, i % 4, b); kept += drawn == n;
            assert(!memcmp(a, b, sizeof a) && "the same picture");
        }
        assert(bad ? !kept : kept > 55);
        assert(a[4 * (W * 60 + 150)] > 20);                  /* something is there */
        if (!bad) printf("kept in %d of 90 frames\n", kept);
    }
    assert(glGetError() == GL_NO_ERROR);
#if IBM
    assert(gb_ring.at);
    gb_ring_close();
#else
    gb_keep_close();
#endif
    assert(glGetError() == GL_NO_ERROR);
    printf("GL KEEP OK %d frames identical\n", frames);
    return 0;
}
