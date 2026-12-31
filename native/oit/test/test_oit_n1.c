/* SPDX-License-Identifier: GPL-3.0-or-later
 * N1 of the ENGINES page: the number of the E/WD (a380x/xp12/engine/n1_percent of A380XAvionics), X-Plane's own while there is none.
 * The real oit_xplm.c on a stand-in for X-Plane that knows two datarefs. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../src/oit_xplm.c"

static const char *const known[2] = {"sim/cockpit2/engine/indicators/N1_percent", "a380x/xp12/engine/n1_percent"};
static const float value[2][4] = {{26.4f, 26.4f, 26.4f, 26.4f}, {18.6f, 18.4f, 18.5f, 18.3f}};
static int elements[2] = {4, 4}, exists[2] = {1, 1};
static int index_of(XPLMDataRef r) { return (int)((intptr_t)r - 1); }

XPLMDataRef XPLMFindDataRef(const char *name)
{
    for (int i = 0; i < 2; ++i) if (exists[i] && strcmp(name, known[i]) == 0) return (XPLMDataRef)(intptr_t)(i + 1);
    return NULL;
}
XPLMDataTypeID XPLMGetDataRefTypes(XPLMDataRef r) { (void)r; return xplmType_FloatArray; }
int XPLMGetDatavf(XPLMDataRef r, float *out, int offset, int max)
{
    int i, n = elements[index_of(r)];
    if (!out) return n;
    for (i = 0; i < max && offset + i < n; ++i) out[i] = value[index_of(r)][offset + i];
    return i;
}
int XPLMGetDatai(XPLMDataRef r) { (void)r; return 0; }
float XPLMGetDataf(XPLMDataRef r) { (void)r; return 0; }
double XPLMGetDatad(XPLMDataRef r) { (void)r; return 0; }
int XPLMGetDatavi(XPLMDataRef r, int *v, int o, int n) { (void)r; (void)v; (void)o; (void)n; return 0; }
int XPLMGetDatab(XPLMDataRef r, void *v, int o, int n) { (void)r; (void)v; (void)o; (void)n; return 0; }
float XPLMGetElapsedTime(void) { return 0; }
XPLMNavRef XPLMFindNavAid(const char *f, const char *id, float *la, float *lo, int *q, XPLMNavType t) { (void)f; (void)id; (void)la; (void)lo; (void)q; (void)t; return XPLM_NAV_NOT_FOUND; }
void XPLMGetNavAidInfo(XPLMNavRef r, XPLMNavType *t, float *la, float *lo, float *h, int *q, float *hd, char *id, char *n, char *reg) { (void)r; (void)t; (void)la; (void)lo; (void)h; (void)q; (void)hd; (void)id; (void)n; (void)reg; }
XPLMAvionicsID XPLMCreateAvionicsEx(XPLMCreateAvionics_t *p) { (void)p; return NULL; }
void XPLMDestroyAvionics(XPLMAvionicsID a) { (void)a; }
void XPLMAvionicsNeedsDrawing(XPLMAvionicsID a) { (void)a; }
int XPLMIsAvionicsPopupVisible(XPLMAvionicsID a) { (void)a; return 0; }
void XPLMSetAvionicsPopupVisible(XPLMAvionicsID a, int v) { (void)a; (void)v; }
XPLMCommandRef XPLMCreateCommand(const char *n, const char *d) { (void)n; (void)d; return NULL; }
void XPLMRegisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f f, int b, void *r) { (void)c; (void)f; (void)b; (void)r; }
void XPLMUnregisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f f, int b, void *r) { (void)c; (void)f; (void)b; (void)r; }
void XPLMRegisterFlightLoopCallback(XPLMFlightLoop_f f, float s, void *r) { (void)f; (void)s; (void)r; }
void XPLMUnregisterFlightLoopCallback(XPLMFlightLoop_f f, void *r) { (void)f; (void)r; }
void XPLMEnableFeature(const char *f, int on) { (void)f; (void)on; }
void XPLMDebugString(const char *s) { (void)s; }
OitBackend *oit_gl_backend(void) { return NULL; }
void oit_gl_release(void) {}

static void expect(int source, const char *when)
{
    snapshot();
    for (int i = 0; i < 4; ++i) if (sim.n1[i] != value[source][i]) { printf("%s: ENG %d N1 %.1f, not %.1f\n", when, i + 1, sim.n1[i], value[source][i]); assert(0); }
}

int main(void)
{
    exists[1] = 0;
    expect(0, "without A380XAvionics");
    exists[1] = 1;
    expect(1, "with the reading of the E/WD");
    elements[1] = 0;
    expect(0, "A380XAvionics gives no reading (disabled, inputs missing)");
    elements[1] = 4;
    expect(1, "the reading is back");
    laptop_auto[0] = 1;
    XPluginReceiveMessage(0, XPLM_MSG_PLANE_LOADED, (void *)1);
    assert(laptop_auto[0] == 1);           /* another aircraft appears: the terminals stay as they are */
    XPluginReceiveMessage(0, XPLM_MSG_PLANE_LOADED, NULL);
    assert(laptop_auto[0] == -1);
    puts("test_oit_n1 OK");
    return 0;
}
