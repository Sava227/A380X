/* SPDX-License-Identifier: GPL-3.0-or-later
 * Face culling off for one of our 2D drawings, and back to what X-Plane had.
 * Windows: glIsEnabled() makes X-Plane's main thread wait until the graphics driver's own thread has caught up, at the start of every
 * screen. The attribute stack does the same without an answer. */
#ifndef A380X_GL_STATE_H
#define A380X_GL_STATE_H
#if IBM
static inline GLboolean a380x_cull_save(void) { glPushAttrib(GL_POLYGON_BIT); return GL_TRUE; }
static inline void a380x_cull_restore(GLboolean was) { (void)was; glPopAttrib(); }
#else
#define a380x_cull_save() glIsEnabled(GL_CULL_FACE)
#define a380x_cull_restore(was) do { if (was) glEnable(GL_CULL_FACE); } while (0)
#endif
#endif
