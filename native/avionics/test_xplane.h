/* SPDX-License-Identifier: GPL-3.0-or-later
 * A small X-Plane for tests of the parts that talk to it: datarefs (its own appear when somebody looks for them, plugins register
 * theirs), commands with any number of handlers, held buttons, time and Log.txt. Several plugins can live in it side by side. */
#ifndef TEST_XPLANE_H
#define TEST_XPLANE_H
#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "XPLMDataAccess.h"
#include "XPLMPlugin.h"
#include "XPLMProcessing.h"
#include "XPLMUtilities.h"

#define XP_REFS 1600
#define XP_COMMANDS 700
#define XP_VALUES 512

typedef struct {
    char name[112];
    int live, plugin, writable, count, writes;
    XPLMDataTypeID types;
    double one, *v;                 /* X-Plane's own value(s) */
    XPLMGetDatai_f geti; XPLMSetDatai_f seti; XPLMGetDataf_f getf; XPLMSetDataf_f setf;
    XPLMGetDatab_f getb;
    void *read, *write;
} XpRef;
typedef struct {
    char name[112], text[160];
    struct { XPLMCommandCallback_f call; void *refcon; } handler[8];
    int handlers, held, sent, reached;      /* reached: how often X-Plane itself got it */
} XpCommand;

static XpRef xp_refs[XP_REFS];
static XpCommand xp_commands[XP_COMMANDS];
static int xp_ref_count, xp_command_count;
static double xp_now = 100.0;
static char xp_log[65536];
static const char *xp_missing;              /* a dataref or command that this X-Plane does not have */
static void (*xp_on_command)(XpCommand *c); /* what X-Plane does with a command that reaches it */
static double (*xp_stores)(const char *name, double was, double now);   /* what it makes of a value that is written */
static struct { const char *signature; int enabled; } xp_plugins[4];    /* id = index + 1 */
static XPLMFlightLoop_f xp_loops[4];
static int xp_loop_count;
static char xp_spoken[8][300];              /* the last sentences in the simulator window */
static int xp_spoken_count;

/* ---- for the tests ---- */
static XpRef *xp(const char *name)
{
    XpRef *r = (XpRef *)XPLMFindDataRef(name);
    if (!r) { printf("no dataref %s\n", name); exit(2); }
    return r;
}
static double xp_get(const char *name) { XpRef *r = xp(name); return r->getf ? r->getf(r->read) : r->geti ? r->geti(r->read) : r->v[0]; }
static void xp_set(const char *name, double v) { XpRef *r = xp(name); assert(!r->plugin); r->v[0] = v; }
static void xp_grow(XpRef *r, int count)
{
    double *v;
    int i;
    assert(count <= XP_VALUES);
    if (count <= r->count) return;
    v = (double *)calloc(XP_VALUES, sizeof(double));
    assert(v);
    for (i = 0; i < r->count; ++i) v[i] = r->v[i];
    if (r->v != &r->one) free(r->v);
    r->v = v; r->count = count;
}
static inline void xp_set_at(const char *name, int i, double v) { XpRef *r = xp(name); xp_grow(r, i + 1); r->v[i] = v; }
static inline double xp_get_at(const char *name, int i) { XpRef *r = xp(name); xp_grow(r, i + 1); return r->v[i]; }
static inline int xp_logged(const char *text) { return strstr(xp_log, text) != NULL; }
static XpCommand *xp_command(const char *name)
{
    XpCommand *c = (XpCommand *)XPLMFindCommand(name);
    if (!c) { printf("no command %s\n", name); exit(2); }
    return c;
}
static inline void xp_press(const char *name) { XPLMCommandOnce((XPLMCommandRef)xp_command(name)); }
static void xp_phase(XpCommand *c, XPLMCommandPhase phase)
{
    int i, n = c->handlers;
    for (i = 0; i < n; ++i) if (!c->handler[i].call((XPLMCommandRef)c, phase, c->handler[i].refcon)) return;
    if (phase == xplm_CommandBegin) { ++c->reached; if (xp_on_command) xp_on_command(c); }
}
/* A picture: time goes on, and every button that is held says so. */
static inline void xp_frame(double dt)
{
    int i;
    xp_now += dt;
    for (i = 0; i < xp_command_count; ++i) if (xp_commands[i].held) xp_phase(&xp_commands[i], xplm_CommandContinue);
}
static inline int xp_handlers(void) { int i, n = 0; for (i = 0; i < xp_command_count; ++i) n += xp_commands[i].handlers; return n; }
static inline int xp_held(void) { int i, n = 0; for (i = 0; i < xp_command_count; ++i) n += xp_commands[i].held; return n; }
static inline int xp_registered(void) { int i, n = 0; for (i = 0; i < xp_ref_count; ++i) n += xp_refs[i].live && xp_refs[i].plugin; return n; }
/* An empty world again (X-Plane keeps commands, but not here: each test starts with nothing). */
static inline void xp_restart(void)
{
    int i;
    for (i = 0; i < xp_ref_count; ++i) if (xp_refs[i].v != &xp_refs[i].one) free(xp_refs[i].v);
    memset(xp_refs, 0, sizeof(xp_refs)); memset(xp_commands, 0, sizeof(xp_commands));
    xp_ref_count = xp_command_count = 0; xp_now = 100.0; xp_log[0] = 0; xp_missing = NULL; xp_on_command = NULL; xp_stores = NULL;
}

/* ---- datarefs ---- */
static XpRef *xp_new_ref(const char *name)
{
    XpRef *r = &xp_refs[xp_ref_count++];
    assert(xp_ref_count <= XP_REFS && strlen(name) < sizeof(r->name));
    snprintf(r->name, sizeof(r->name), "%s", name);
    r->live = 1; r->count = 1; r->v = &r->one;
    r->types = xplmType_Int | xplmType_Float | xplmType_Double | xplmType_FloatArray | xplmType_IntArray | xplmType_Data;
    return r;
}
XPLMDataRef XPLMFindDataRef(const char *name)
{
    int i;
    if (xp_missing && !strcmp(name, xp_missing)) return NULL;
    for (i = 0; i < xp_ref_count; ++i) if (xp_refs[i].live && !strcmp(xp_refs[i].name, name)) return &xp_refs[i];
    return strncmp(name, "sim/", 4) ? NULL : xp_new_ref(name);
}
XPLMDataTypeID XPLMGetDataRefTypes(XPLMDataRef ref) { return ((XpRef *)ref)->types; }
int XPLMGetDatai(XPLMDataRef ref)
{
    XpRef *r = (XpRef *)ref;
    assert(r && r->live);
    return r->geti ? r->geti(r->read) : (int)r->v[0];
}
float XPLMGetDataf(XPLMDataRef ref)
{
    XpRef *r = (XpRef *)ref;
    assert(r && r->live);
    return r->getf ? r->getf(r->read) : (float)r->v[0];
}
double XPLMGetDatad(XPLMDataRef ref) { return ((XpRef *)ref)->v[0]; }
static void xp_write(XpRef *r, double v)
{
    assert(r && r->live && isfinite(v) && !(r->plugin && !r->writable));
    ++r->writes;
    r->v[0] = xp_stores ? xp_stores(r->name, r->v[0], v) : v;
}
void XPLMSetDatai(XPLMDataRef ref, int v) { XpRef *r = (XpRef *)ref; if (r->seti) { ++r->writes; r->seti(r->write, v); } else xp_write(r, v); }
void XPLMSetDataf(XPLMDataRef ref, float v) { XpRef *r = (XpRef *)ref; if (r->setf) { ++r->writes; r->setf(r->write, v); } else xp_write(r, v); }
void XPLMSetDatad(XPLMDataRef ref, double v) { xp_write((XpRef *)ref, v); }
#define XP_ARRAY(kind, type) \
    int XPLMGetData##kind(XPLMDataRef ref, type *out, int from, int count) \
    { \
        XpRef *r = (XpRef *)ref; int i; \
        if (!out) return r->count > 1 ? r->count : 16; \
        if (count <= 0) return 0; \
        xp_grow(r, from + count); \
        for (i = 0; i < count; ++i) out[i] = (type)r->v[from + i]; \
        return count; \
    } \
    void XPLMSetData##kind(XPLMDataRef ref, type *in, int from, int count) \
    { \
        XpRef *r = (XpRef *)ref; int i; \
        assert(r->live && !r->plugin); \
        xp_grow(r, from + count); ++r->writes; \
        for (i = 0; i < count; ++i) { assert(isfinite((double)in[i])); r->v[from + i] = in[i]; } \
    }
XP_ARRAY(vf, float)
XP_ARRAY(vi, int)
int XPLMGetDatab(XPLMDataRef ref, void *out, int from, int max)
{
    XpRef *r = (XpRef *)ref;
    if (r->getb) return r->getb(r->read, out, from, max);
    if (out && max > 0) memset(out, 0, (size_t)max);
    return max;
}
void XPLMSetDatab(XPLMDataRef ref, void *in, int from, int count) { (void)in; (void)from; (void)count; ++((XpRef *)ref)->writes; }
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID types, int writable,
    XPLMGetDatai_f geti, XPLMSetDatai_f seti, XPLMGetDataf_f getf, XPLMSetDataf_f setf, XPLMGetDatad_f getd, XPLMSetDatad_f setd,
    XPLMGetDatavi_f getvi, XPLMSetDatavi_f setvi, XPLMGetDatavf_f getvf, XPLMSetDatavf_f setvf, XPLMGetDatab_f getb, XPLMSetDatab_f setb,
    void *read, void *write)
{
    XpRef *r;
    (void)getd; (void)setd; (void)getvi; (void)setvi; (void)getvf; (void)setvf; (void)setb;
    assert(!XPLMFindDataRef(name) && (writable || (!seti && !setf)));
    r = xp_new_ref(name);
    r->plugin = 1; r->writable = writable; r->types = types;
    r->geti = geti; r->seti = seti; r->getf = getf; r->setf = setf; r->getb = getb; r->read = read; r->write = write;
    return r;
}
void XPLMUnregisterDataAccessor(XPLMDataRef ref) { XpRef *r = (XpRef *)ref; assert(r->live && r->plugin); r->live = 0; }

/* ---- commands ---- */
XPLMCommandRef XPLMFindCommand(const char *name)
{
    int i;
    if (xp_missing && !strcmp(name, xp_missing)) return NULL;
    for (i = 0; i < xp_command_count; ++i) if (!strcmp(xp_commands[i].name, name)) return &xp_commands[i];
    return strncmp(name, "sim/", 4) ? NULL : XPLMCreateCommand(name, "X-Plane's own");
}
XPLMCommandRef XPLMCreateCommand(const char *name, const char *text)
{
    XpCommand *c;
    int i;
    for (i = 0; i < xp_command_count; ++i) if (!strcmp(xp_commands[i].name, name)) return &xp_commands[i];   /* the first one names it */
    c = &xp_commands[xp_command_count++];
    assert(xp_command_count <= XP_COMMANDS && strlen(name) < sizeof(c->name) && strlen(text) < sizeof(c->text));
    assert(*text);
    snprintf(c->name, sizeof(c->name), "%s", name);
    snprintf(c->text, sizeof(c->text), "%s", text);
    return c;
}
void XPLMRegisterCommandHandler(XPLMCommandRef command, XPLMCommandCallback_f call, int before, void *refcon)
{
    XpCommand *c = (XpCommand *)command;
    assert(c && call && before == 1 && c->handlers < 8);
    c->handler[c->handlers].call = call;
    c->handler[c->handlers++].refcon = refcon;
}
void XPLMUnregisterCommandHandler(XPLMCommandRef command, XPLMCommandCallback_f call, int before, void *refcon)
{
    XpCommand *c = (XpCommand *)command;
    int i;
    assert(before == 1);
    for (i = 0; i < c->handlers && (c->handler[i].call != call || c->handler[i].refcon != refcon); ++i) { }
    assert(i < c->handlers);
    for (--c->handlers; i < c->handlers; ++i) c->handler[i] = c->handler[i + 1];
}
void XPLMCommandBegin(XPLMCommandRef command) { XpCommand *c = (XpCommand *)command; assert(c); ++c->sent; ++c->held; xp_phase(c, xplm_CommandBegin); }
void XPLMCommandEnd(XPLMCommandRef command) { XpCommand *c = (XpCommand *)command; assert(c && c->held > 0); --c->held; xp_phase(c, xplm_CommandEnd); }
void XPLMCommandOnce(XPLMCommandRef command) { XPLMCommandBegin(command); XPLMCommandEnd(command); }

/* ---- the rest ---- */
float XPLMGetElapsedTime(void) { return (float)xp_now; }
void XPLMDebugString(const char *text)
{
    size_t n = strlen(xp_log);
    if (getenv("XP_TEST_LOG")) fputs(text, stdout);
    if (n + strlen(text) + 1 > sizeof(xp_log)) n = 0;
    snprintf(xp_log + n, sizeof(xp_log) - n, "%s", text);
}
void XPLMGetSystemPath(char *out) { out[0] = 0; }
void XPLMSpeakString(const char *text) { snprintf(xp_spoken[xp_spoken_count++ % 8], sizeof(xp_spoken[0]), "%s", text); }
XPLMFlightLoopID XPLMCreateFlightLoop(XPLMCreateFlightLoop_t *p)
{
    assert(xp_loop_count < 4 && p->callbackFunc);
    xp_loops[xp_loop_count++] = p->callbackFunc;
    return (XPLMFlightLoopID)&xp_loops[xp_loop_count - 1];
}
void XPLMDestroyFlightLoop(XPLMFlightLoopID id) { *(XPLMFlightLoop_f *)id = NULL; }
void XPLMScheduleFlightLoop(XPLMFlightLoopID id, float interval, int relative) { (void)id; (void)interval; (void)relative; }
void XPLMEnableFeature(const char *name, int on) { (void)name; (void)on; }
XPLMPluginID XPLMGetMyID(void) { return 1; }
XPLMPluginID XPLMFindPluginBySignature(const char *signature)
{
    int i;
    for (i = 0; i < 4; ++i) if (xp_plugins[i].signature && !strcmp(xp_plugins[i].signature, signature)) return i + 1;
    return XPLM_NO_PLUGIN_ID;
}
int XPLMIsPluginEnabled(XPLMPluginID id) { return id > 0 && id <= 4 && xp_plugins[id - 1].enabled; }
void XPLMGetPluginInfo(XPLMPluginID id, char *name, char *path, char *signature, char *text)
{
    (void)id;
    if (name) name[0] = 0;
    if (path) path[0] = 0;
    if (signature) signature[0] = 0;
    if (text) text[0] = 0;
}
void XPLMSendMessageToPlugin(XPLMPluginID id, int message, void *param) { (void)id; (void)message; (void)param; }
#endif
