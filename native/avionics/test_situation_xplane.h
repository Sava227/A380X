/* SPDX-License-Identifier: GPL-3.0-or-later
 * A make-believe X-Plane that runs whole plugins (test_situation_plugin.c): values with their types, commands, flight loops,
 * messages between plugins, windows and menus that do nothing. No picture, no sound. What is not here is an empty function,
 * which build.py writes from the SDK's headers. */
#include "XPLMDataAccess.h"
#include "XPLMDisplay.h"
#include "XPLMGraphics.h"
#include "XPLMMenus.h"
#include "XPLMNavigation.h"
#include "XPLMPlanes.h"
#include "XPLMPlugin.h"
#include "XPLMProcessing.h"
#include "XPLMScenery.h"
#include "XPLMUtilities.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- values ---- */
typedef struct {
    XPLMGetDatai_f gi; XPLMSetDatai_f si; XPLMGetDataf_f gf; XPLMSetDataf_f sf; XPLMGetDatad_f gd; XPLMSetDatad_f sd;
    XPLMGetDatavi_f gvi; XPLMSetDatavi_f svi; XPLMGetDatavf_f gvf; XPLMSetDatavf_f svf; XPLMGetDatab_f gb; XPLMSetDatab_f sb;
    void *rr, *wr;
} XpAccess;
typedef struct {
    char name[128];
    int type, n, room, writable, alive;
    XpAccess *own;                                    /* a plugin's value: asked for with its functions */
    union { double *d; float *f; int *i; unsigned char *b; void *p; } v;
} XpRef;
enum { XP_REFS = 1 << 15, XP_ANY = xplmType_Int | xplmType_Float | xplmType_Double | xplmType_FloatArray | xplmType_IntArray };
static XpRef *xp_ref[XP_REFS];
static int xp_types_known, xp_plugin = 1;             /* with DataRefs.txt: a name that is not in it does not exist */
static unsigned long xp_writes;

static XpRef **xp_slot(const char *name)
{
    uint32_t h = 2166136261u;
    const char *p;
    for (p = name; *p; ++p) h = (h ^ (unsigned char)*p) * 16777619u;
    for (h &= XP_REFS - 1; xp_ref[h] && strcmp(xp_ref[h]->name, name); h = (h + 1) & (XP_REFS - 1)) ;
    return &xp_ref[h];
}
static XpRef *xp_add(const char *name, const char *type, int writable)   /* type as in DataRefs.txt; NULL: any */
{
    XpRef **s = xp_slot(name), *r = *s;
    const char *b = type ? strchr(type, '[') : NULL;
    if (r && r->alive) return r;
    if (!r) r = *s = (XpRef *)calloc(1, sizeof *r);
    snprintf(r->name, sizeof r->name, "%s", name);
    r->writable = writable; r->alive = 1;
    r->n = !type ? 64 : b ? atoi(b + 1) : 1;
    if (r->n < 1) r->n = 1;
    r->room = !type || strncmp(type, "byte", 4) ? r->n : r->n < 1024 ? 1024 : r->n;
    r->type = !type ? XP_ANY : !strncmp(type, "byte", 4) ? xplmType_Data : !strncmp(type, "double", 6) ? xplmType_Double
              : !strncmp(type, "float", 5) ? (b ? xplmType_FloatArray : xplmType_Float) : (b ? xplmType_IntArray : xplmType_Int);
    if (!r->v.p) r->v.p = calloc((size_t)r->room + 1, 8);
    return r;
}
static void xp_types(const char *path)                /* DataRefs.txt: name, type, writable, ... */
{
    FILE *f = fopen(path, "r");
    char line[4000], name[200], type[40], w[8];
    if (!f) return;
    while (fgets(line, sizeof line, f)) if (sscanf(line, "%199[^\t]\t%39[^\t]\t%7s", name, type, w) == 3 && !strncmp(name, "sim/", 4))
        xp_add(name, type, w[0] == 'y');
    fclose(f);
    xp_types_known = 1;
}
XPLMDataRef XPLMFindDataRef(const char *name)
{
    XpRef *r = *xp_slot(name);
    if (r && r->alive) return r;
    return !xp_types_known && !strncmp(name, "sim/", 4) ? xp_add(name, NULL, 1) : NULL;
}
XPLMDataTypeID XPLMGetDataRefTypes(XPLMDataRef ref) { return ref ? ((XpRef *)ref)->type : 0; }
int XPLMCanWriteDataRef(XPLMDataRef ref) { return ref ? ((XpRef *)ref)->writable : 0; }
int XPLMIsDataRefGood(XPLMDataRef ref) { return ref && ((XpRef *)ref)->alive; }
static double xp_get(const XpRef *r, int k)
{
    return r->type == XP_ANY || r->type == xplmType_Double ? r->v.d[k] : r->type & (xplmType_Float | xplmType_FloatArray) ? (double)r->v.f[k]
           : r->type == xplmType_Data ? r->v.b[k] : r->v.i[k];
}
static void xp_set(XpRef *r, int k, double v)
{
    if (k < 0 || k >= r->room) return;
    if (r->type == XP_ANY || r->type == xplmType_Double) r->v.d[k] = v;
    else if (r->type & (xplmType_Float | xplmType_FloatArray)) r->v.f[k] = (float)v;
    else if (r->type == xplmType_Data) r->v.b[k] = (unsigned char)v;
    else r->v.i[k] = (int)v;
}
#define XP_READ(type_, own_, zero) XpRef *r = (XpRef *)ref; \
    if (!r || !r->alive || !(r->type & (type_))) return zero; \
    if (r->own) return r->own->own_ ? r->own->own_(r->own->rr) : zero; \
    return
#define XP_WRITE(type_, own_, ...) XpRef *r = (XpRef *)ref; \
    if (!r || !r->alive || !r->writable || !(r->type & (type_))) return; \
    ++xp_writes; \
    if (r->own) { if (r->own->own_) r->own->own_(r->own->wr, __VA_ARGS__); return; }
int XPLMGetDatai(XPLMDataRef ref) { XP_READ(xplmType_Int, gi, 0) (int)xp_get(r, 0); }
float XPLMGetDataf(XPLMDataRef ref) { XP_READ(xplmType_Float, gf, 0.0f) (float)xp_get(r, 0); }
double XPLMGetDatad(XPLMDataRef ref) { XP_READ(xplmType_Double, gd, 0.0) xp_get(r, 0); }
void XPLMSetDatai(XPLMDataRef ref, int v) { XP_WRITE(xplmType_Int, si, v) xp_set(r, 0, v); }
void XPLMSetDataf(XPLMDataRef ref, float v) { XP_WRITE(xplmType_Float, sf, v) xp_set(r, 0, (double)v); }
void XPLMSetDatad(XPLMDataRef ref, double v) { XP_WRITE(xplmType_Double, sd, v) xp_set(r, 0, v); }
#define XP_ARRAY(T, type_, own_) { XpRef *r = (XpRef *)ref; int k; \
    if (!r || !r->alive || !(r->type & (type_))) return 0; \
    if (r->own) return r->own->own_ ? r->own->own_(r->own->rr, out, at, n) : 0; \
    if (!out) return r->n; \
    if (at < 0 || at >= r->n) return 0; \
    if (n > r->n - at) n = r->n - at; \
    for (k = 0; k < n; ++k) out[k] = (T)xp_get(r, at + k); \
    return n > 0 ? n : 0; }
int XPLMGetDatavi(XPLMDataRef ref, int *out, int at, int n) XP_ARRAY(int, xplmType_IntArray, gvi)
int XPLMGetDatavf(XPLMDataRef ref, float *out, int at, int n) XP_ARRAY(float, xplmType_FloatArray, gvf)
int XPLMGetDatab(XPLMDataRef ref, void *o, int at, int n) { unsigned char *out = (unsigned char *)o; XP_ARRAY(unsigned char, xplmType_Data, gb) }
void XPLMSetDatavi(XPLMDataRef ref, int *v, int at, int n)
{
    int k;
    XP_WRITE(xplmType_IntArray, svi, v, at, n) for (k = 0; k < n && at + k < r->n; ++k) xp_set(r, at + k, v[k]);
}
void XPLMSetDatavf(XPLMDataRef ref, float *v, int at, int n)
{
    int k;
    XP_WRITE(xplmType_FloatArray, svf, v, at, n) for (k = 0; k < n && at + k < r->n; ++k) xp_set(r, at + k, (double)v[k]);
}
void XPLMSetDatab(XPLMDataRef ref, void *v, int at, int n)
{
    int k;
    XP_WRITE(xplmType_Data, sb, v, at, n) for (k = 0; k < n && at + k < r->room; ++k) r->v.b[at + k] = ((unsigned char *)v)[k];
}
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type, int writable, XPLMGetDatai_f gi, XPLMSetDatai_f si, XPLMGetDataf_f gf, XPLMSetDataf_f sf,
    XPLMGetDatad_f gd, XPLMSetDatad_f sd, XPLMGetDatavi_f gvi, XPLMSetDatavi_f svi, XPLMGetDatavf_f gvf, XPLMSetDatavf_f svf, XPLMGetDatab_f gb,
    XPLMSetDatab_f sb, void *rr, void *wr)
{
    const XpAccess a = {gi, si, gf, sf, gd, sd, gvi, svi, gvf, svf, gb, sb, rr, wr};
    XpRef *r = *xp_slot(name);
    if (r && r->alive) return NULL;
    r = xp_add(name, "int", writable);
    r->type = type;
    if (!r->own) r->own = (XpAccess *)calloc(1, sizeof a);
    *r->own = a;
    return r;
}
void XPLMUnregisterDataAccessor(XPLMDataRef ref) { if (ref) ((XpRef *)ref)->alive = 0; }
static XpRef *xp_named(const char *name)              /* the test's own access; a wrong name ends it */
{
    XpRef *r = (XpRef *)XPLMFindDataRef(name);
    if (!r) { printf("no value %s\n", name); exit(2); }
    return r;
}
static double g(const char *name, int k)              /* a value of several types: the finest one */
{
    XpRef *r = xp_named(name);
    float f = 0.0f;
    int i = 0;
    if (!r->own) return xp_get(r, k);
    if (r->type & xplmType_Double) return XPLMGetDatad(r);
    if (r->type & xplmType_Float) return (double)XPLMGetDataf(r);
    if (r->type & xplmType_FloatArray) { XPLMGetDatavf(r, &f, k, 1); return (double)f; }
    if (r->type & xplmType_IntArray) { XPLMGetDatavi(r, &i, k, 1); return i; }
    return XPLMGetDatai(r);
}
static void s(const char *name, int k, double v)
{
    XpRef *r = xp_named(name);
    float f = (float)v;
    int i = (int)v;
    if (!r->own) xp_set(r, k, v);
    else if (r->type & xplmType_Double) XPLMSetDatad(r, v);
    else if (r->type & xplmType_Float) XPLMSetDataf(r, f);
    else if (r->type & xplmType_FloatArray) XPLMSetDatavf(r, &f, k, 1);
    else if (r->type & xplmType_IntArray) XPLMSetDatavi(r, &i, k, 1);
    else XPLMSetDatai(r, i);
}
static void s_all(const char *name, int n, double v) { int k; for (k = 0; k < n; ++k) s(name, k, v); }
static void s_text(const char *name, const char *text)
{
    XpRef *r = xp_named(name);
    if (r->type == XP_ANY) r->type = xplmType_Data;
    snprintf((char *)r->v.b, (size_t)r->room, "%s", text);
    r->n = (int)strlen(text) + 1;
}

/* ---- commands ---- */
typedef struct { char name[128]; int calls; struct { XPLMCommandCallback_f f; void *ref; } h[8]; int hs; } XpCommand;
static XpCommand xp_command[4096];
static int xp_commands;
static void (*xp_did)(const char *name);              /* what X-Plane itself does with it */
XPLMCommandRef XPLMFindCommand(const char *name)
{
    int i;
    for (i = 0; i < xp_commands; ++i) if (!strcmp(xp_command[i].name, name)) return &xp_command[i];
    return strncmp(name, "sim/", 4) ? NULL : XPLMCreateCommand(name, "");
}
XPLMCommandRef XPLMCreateCommand(const char *name, const char *text)
{
    int i;
    (void)text;
    for (i = 0; i < xp_commands; ++i) if (!strcmp(xp_command[i].name, name)) return &xp_command[i];
    if (xp_commands == 4096) { puts("too many commands"); exit(2); }
    snprintf(xp_command[xp_commands].name, sizeof xp_command[0].name, "%s", name);
    return &xp_command[xp_commands++];
}
void XPLMRegisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f f, int before, void *ref)
{
    XpCommand *k = (XpCommand *)c;
    (void)before;
    if (k->hs == 8) { printf("too many handlers of %s\n", k->name); exit(2); }
    k->h[k->hs].f = f; k->h[k->hs++].ref = ref;
}
void XPLMUnregisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f f, int before, void *ref)
{
    XpCommand *k = (XpCommand *)c;
    int i;
    (void)before;
    for (i = 0; k && i < k->hs; ++i) if (k->h[i].f == f && k->h[i].ref == ref) { k->h[i] = k->h[--k->hs]; return; }
}
static void xp_phase(XPLMCommandRef c, XPLMCommandPhase p)
{
    XpCommand *k = (XpCommand *)c;
    int i;
    for (i = 0; i < k->hs; ++i) if (!k->h[i].f(c, p, k->h[i].ref)) return;
    if (p == xplm_CommandBegin && xp_did) xp_did(k->name);
}
void XPLMCommandBegin(XPLMCommandRef c) { if (c) { ++((XpCommand *)c)->calls; xp_phase(c, xplm_CommandBegin); } }
void XPLMCommandEnd(XPLMCommandRef c) { if (c) xp_phase(c, xplm_CommandEnd); }
void XPLMCommandOnce(XPLMCommandRef c) { XPLMCommandBegin(c); XPLMCommandEnd(c); }
static void press(const char *name)
{
    int i;
    for (i = 0; i < xp_commands && strcmp(xp_command[i].name, name); ++i) ;
    if (i == xp_commands) { printf("no command %s\n", name); exit(2); }
    XPLMCommandOnce(&xp_command[i]);
}

/* ---- flight loops ---- */
static struct { XPLMFlightLoop_f f; void *ref; float next; double last; int on, plugin; } xp_loop[64];
static double xp_elapsed = 12.0;
static int xp_cycle;
static int xp_loop_add(XPLMFlightLoop_f f, float next, void *ref)
{
    int i;
    for (i = 0; i < 64; ++i) if (!xp_loop[i].f) {
        xp_loop[i].f = f; xp_loop[i].ref = ref; xp_loop[i].next = next; xp_loop[i].last = xp_elapsed; xp_loop[i].on = next != 0.0f; xp_loop[i].plugin = xp_plugin;
        return i;
    }
    puts("too many flight loops"); exit(2);
}
void XPLMRegisterFlightLoopCallback(XPLMFlightLoop_f f, float next, void *ref) { xp_loop_add(f, next, ref); }
void XPLMUnregisterFlightLoopCallback(XPLMFlightLoop_f f, void *ref)
{
    int i;
    for (i = 0; i < 64; ++i) if (xp_loop[i].f == f && xp_loop[i].ref == ref) xp_loop[i].f = NULL;
}
XPLMFlightLoopID XPLMCreateFlightLoop(XPLMCreateFlightLoop_t *p) { return (XPLMFlightLoopID)(intptr_t)(1 + xp_loop_add(p->callbackFunc, 0.0f, p->refcon)); }
void XPLMDestroyFlightLoop(XPLMFlightLoopID id) { if (id) xp_loop[(intptr_t)id - 1].f = NULL; }
void XPLMScheduleFlightLoop(XPLMFlightLoopID id, float next, int from_now)
{
    int i = (int)(intptr_t)id - 1;
    if (from_now) xp_loop[i].last = xp_elapsed;
    xp_loop[i].next = next; xp_loop[i].on = next != 0.0f;
}
float XPLMGetElapsedTime(void) { return (float)xp_elapsed; }
int XPLMGetCycleNumber(void) { return xp_cycle; }
static void xp_run(double dt)                         /* everything the plugins do in one frame */
{
    int i;
    xp_elapsed += dt; ++xp_cycle;
    for (i = 0; i < 64; ++i) {
        float r;
        if (!xp_loop[i].f || !xp_loop[i].on || (xp_loop[i].next > 0.0f && xp_elapsed - xp_loop[i].last < xp_loop[i].next)) continue;
        xp_plugin = xp_loop[i].plugin;
        { const double since = xp_elapsed - xp_loop[i].last; xp_loop[i].last = xp_elapsed; r = xp_loop[i].f((float)since, (float)dt, xp_cycle, xp_loop[i].ref); }
        xp_loop[i].next = r; xp_loop[i].on = r != 0.0f;
    }
    xp_plugin = 1;
}

/* ---- plugins, folders, log ---- */
enum { XP_AVIONICS = 1, XP_AUTOPILOT, XP_FLYBYWIRE };
static const char *const xp_signature[] = {"", "org.a380x.xp12.fbw-avionics.v1", "a380x.afs", "org.a380x.xp12.fbw-wasm"};
static int xp_there[4] = {0, 1, 1, 0};
static char xp_root[1024], xp_log[1 << 16];
static size_t xp_log_n;
static void (*xp_message)(XPLMPluginID to, int message, void *param);
XPLMPluginID XPLMGetMyID(void) { return xp_plugin; }
XPLMPluginID XPLMFindPluginBySignature(const char *t)
{
    int i;
    for (i = 1; i < 4; ++i) if (xp_there[i] && !strcmp(t, xp_signature[i])) return i;
    return XPLM_NO_PLUGIN_ID;
}
int XPLMIsPluginEnabled(XPLMPluginID id) { return id > 0 && id < 4 && xp_there[id]; }
void XPLMSendMessageToPlugin(XPLMPluginID to, int message, void *param) { if (xp_message) xp_message(to, message, param); }
void XPLMGetPluginInfo(XPLMPluginID id, char *name, char *path, char *signature, char *text)
{
    if (name) strcpy(name, "test");
    if (path) snprintf(path, 1024, "%sAircraft/A380X/plugins/%s/mac_x64/a.xpl", xp_root, id == XP_AUTOPILOT ? "A380XAFS" : "A380XAvionics");
    if (signature) strcpy(signature, id > 0 && id < 4 ? xp_signature[id] : "");
    if (text) *text = 0;
}
void XPLMGetSystemPath(char *out) { strcpy(out, xp_root); }
void XPLMGetPrefsPath(char *out) { snprintf(out, 1024, "%sOutput/preferences/X-Plane.prf", xp_root); }
void XPLMGetNthAircraftModel(int i, char *file, char *path)
{
    strcpy(file, i ? "" : "A380X.acf");
    snprintf(path, 512, i ? "" : "%sAircraft/A380X/A380X.acf", xp_root);
}
void XPLMGetVersions(int *xp, int *xplm, XPLMHostApplicationID *host) { *xp = 12400; *xplm = 430; *host = xplm_Host_XPlane; }
void XPLMDebugString(const char *t)                   /* the last 32 to 64 kB */
{
    const size_t n = strlen(t);
    if (xp_log_n + n + 1 > sizeof xp_log) {
        memmove(xp_log, xp_log + sizeof xp_log / 2, sizeof xp_log / 2);
        xp_log_n = xp_log_n > sizeof xp_log / 2 ? xp_log_n - sizeof xp_log / 2 : 0;
    }
    if (n < sizeof xp_log / 2) { memcpy(xp_log + xp_log_n, t, n + 1); xp_log_n += n; }
}

/* ---- things that have to be there ---- */
static int xp_menu_items;
XPLMMenuID XPLMFindAircraftMenu(void) { return (XPLMMenuID)&xp_menu_items; }
XPLMMenuID XPLMFindPluginsMenu(void) { return (XPLMMenuID)&xp_menu_items; }
XPLMMenuID XPLMCreateMenu(const char *t, XPLMMenuID m, int i, XPLMMenuHandler_f f, void *ref)
{
    (void)t; (void)m; (void)i; (void)f; (void)ref;
    return (XPLMMenuID)&xp_menu_items;
}
int XPLMAppendMenuItem(XPLMMenuID m, const char *t, void *ref, int o) { (void)m; (void)t; (void)ref; (void)o; return xp_menu_items++; }
int XPLMAppendMenuItemWithCommand(XPLMMenuID m, const char *t, XPLMCommandRef c) { (void)m; (void)t; (void)c; return xp_menu_items++; }
XPLMWindowID XPLMCreateWindowEx(XPLMCreateWindow_t *p) { (void)p; return (XPLMWindowID)&xp_menu_items; }
void XPLMGetAllMonitorBoundsGlobal(XPLMReceiveMonitorBoundsGlobal_f f, void *refcon) { (void)f; (void)refcon; }   /* X-Plane in a window */
void XPLMGetScreenBoundsGlobal(int *l, int *t, int *r, int *b) { if (l) *l = 0; if (t) *t = 1080; if (r) *r = 1920; if (b) *b = 0; }
void XPLMGetWindowGeometry(XPLMWindowID w, int *l, int *t, int *r, int *b) { (void)w; if (l) *l = 100; if (t) *t = 700; if (r) *r = 800; if (b) *b = 100; }
void XPLMGetMouseLocationGlobal(int *x, int *y) { if (x) *x = 0; if (y) *y = 0; }
int XPLMRegisterDrawCallback(XPLMDrawCallback_f f, XPLMDrawingPhase p, int before, void *ref) { (void)f; (void)p; (void)before; (void)ref; return 1; }
int XPLMUnregisterDrawCallback(XPLMDrawCallback_f f, XPLMDrawingPhase p, int before, void *ref) { (void)f; (void)p; (void)before; (void)ref; return 1; }
int XPLMRegisterKeySniffer(XPLMKeySniffer_f f, int before, void *ref) { (void)f; (void)before; (void)ref; return 1; }
void XPLMGenerateTextureNumbers(int *t, int n) { static int next = 100; while (n-- > 0) *t++ = next++; }
XPLMNavRef XPLMGetFirstNavAid(void) { return XPLM_NAV_NOT_FOUND; }
XPLMNavRef XPLMGetNextNavAid(XPLMNavRef r) { (void)r; return XPLM_NAV_NOT_FOUND; }
/* XXTS: of test_data */
static const struct { const char *id; float lat, lon, elev_m; } xp_airport[] = {{"EGLL", 51.4775f, -0.4614f, 25.0f}, {"XXTS", 51.2f, -0.9f, 100.0f}};
XPLMNavRef XPLMFindNavAid(const char *name, const char *id, float *lat, float *lon, int *f, XPLMNavType t)
{
    int i;
    (void)name; (void)lat; (void)lon; (void)f;
    for (i = 0; t == xplm_Nav_Airport && id && i < 2; ++i) if (!strcmp(id, xp_airport[i].id)) return i + 1;
    return XPLM_NAV_NOT_FOUND;
}
void XPLMGetNavAidInfo(XPLMNavRef r, XPLMNavType *t, float *lat, float *lon, float *elev, int *f, float *hdg, char *id, char *name, char *reg)
{
    if (r < 1 || r > 2) return;
    if (t) *t = xplm_Nav_Airport;
    if (lat) *lat = xp_airport[r - 1].lat;
    if (lon) *lon = xp_airport[r - 1].lon;
    if (elev) *elev = xp_airport[r - 1].elev_m;
    if (f) *f = 0;
    if (hdg) *hdg = 0.0f;
    if (id) strcpy(id, xp_airport[r - 1].id);
    if (name) strcpy(name, "TEST FIELD");
    if (reg) *reg = 0;
}
float XPLMGetMagneticVariation(double lat, double lon) { (void)lat; (void)lon; return 0.0f; }
XPLMProbeRef XPLMCreateProbe(XPLMProbeType t) { (void)t; return (XPLMProbeRef)&xp_menu_items; }
XPLMProbeResult XPLMProbeTerrainXYZ(XPLMProbeRef p, float x, float y, float z, XPLMProbeInfo_t *o)
{
    (void)p; (void)y;
    o->locationX = x; o->locationY = 0.0f; o->locationZ = z; o->normalX = o->normalZ = 0.0f; o->normalY = 1.0f; o->is_wet = 0;
    return xplm_ProbeHitTerrain;
}
