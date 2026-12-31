/* SPDX-License-Identifier: GPL-3.0-or-later
 * Production web-EFB adapter (a380x_efb.c + a380x_efb_web.inc + a380x_efb_device.inc) against a
 * mocked XPLM with the X-Plane 12.1 cockpit-device API: device creation, touch (tap, drag,
 * positionless release), web / native-fallback drawing, slides and the door veto, radios, failures,
 * sounds, presets, the requests of FlyByWire's page (cabin, fuel, ground, tug, flight, text, settings,
 * power, checklists) and the JSON frame (cold & dark, NaN inputs, size cap), reload and cleanup. No simulator, GL context or browser.
 *
 *   test_efb_adapter [folder]     run the checks; their files go into the folder (default $TMPDIR) and are removed again
 *   test_efb_adapter --contracts  "C/D/V/R" lines: commands, datarefs, devices, raw sim inputs
 *   test_efb_adapter --session <folder>   the adapter behind a pipe for the real page (tools/efb_session.m)
 */
#include <assert.h>
#include <ctype.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#define XPLM200 1
#define XPLM210 1
#define XPLM300 1
#define XPLM301 1
#define XPLM400 1
#define XPLM410 1
#include "a380x_efb.c"
#undef XPLMFindDataRef      /* a380x_live_refs.h: X-Plane's own from here on */
#include "a380x_failures.c"
#include "a380x_hide.inc"         /* the cabin row's other end; the aircraft's file is the text of mock/aircraft */
#include "a380x_head_shake.inc"   /* the head shake row's other end; another plugin runs when a session says "text mock/plugin <signature>" */
#include "a380x_throttle_cal.inc"   /* the calibration page's other end; its levers are the mock's joystick axes */
#define XPLMWorldToLocal trip_world_to_local   /* its own map: the stand around the parked aircraft has another one (test_jetway_stand.h) */
#include "test_flight_report_trip.h"   /* the flight report's other end, with an aircraft that flies when a session says "flight ..." */
#undef XPLMWorldToLocal

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); ++failures; } } while (0)
#include "test_situation_stand_in.h"   /* Presets > Situations and the ISCS window's page: their files are in the session's folder */

/* ---- Data ------------------------------------------------------------------------------------- */
typedef struct {
    char name[160];
    double value;
    int ints[32];
    float floats[32];
    int owned;                       /* registered by the plugin (accessor) */
    XPLMGetDatai_f read_int;
    XPLMGetDatavi_f read_ints;
    XPLMGetDataf_f read_float;
    XPLMGetDatavf_f read_floats;
    XPLMDataTypeID type;             /* as registered; 0: a value of X-Plane or another module, any type */
    void *refcon;
    int registered;
    char text[160];
} MockData;
static MockData mock_data[1024];
static int mock_data_count;
static char requested[1024][160];
static int requested_count;

static MockData *data_named(const char *name)
{
    int i;
    for (i = 0; i < mock_data_count; ++i) if (!strcmp(mock_data[i].name, name)) return &mock_data[i];
    assert(mock_data_count < ARRAY_LEN(mock_data));
    snprintf(mock_data[mock_data_count].name, sizeof(mock_data[0].name), "%s", name);
    return &mock_data[mock_data_count++];
}
static void note_request(const char *name)
{
    int i;
    if (strncmp(name, "sim/", 4)) return;
    for (i = 0; i < requested_count; ++i) if (!strcmp(requested[i], name)) return;
    snprintf(requested[requested_count++], sizeof(requested[0]), "%s", name);
}
XPLMDataRef XPLMFindDataRef(const char *name)
{
    int i;
    note_request(name);
    if (!strncmp(name, "a380x/", 6) || !strncmp(name, "opensam/", 8)) {
        for (i = 0; i < mock_data_count; ++i)
            if (!strcmp(mock_data[i].name, name) && (mock_data[i].registered || !mock_data[i].owned)) return &mock_data[i];
        return NULL;
    }
    return data_named(name);
}
int XPLMIsDataRefGood(XPLMDataRef ref) { return ref != NULL; }
static void trip_ref(const char *name, int index, double value)
{
    MockData *d = data_named(name);
    if (index < 0) d->value = value; else { d->floats[index] = (float)value; d->ints[index] = (int)value; }
}
static MockData *foreign(const char *name) { MockData *d = data_named(name); d->owned = 0; d->registered = 1; return d; }
float XPLMGetDataf(XPLMDataRef ref) { MockData *d = ref; return d->read_float ? d->read_float(d->refcon) : (float)d->value; }
XPLMDataTypeID XPLMGetDataRefTypes(XPLMDataRef ref) { return ((MockData *)ref)->type ? ((MockData *)ref)->type : xplmType_Double; }
double XPLMGetDatad(XPLMDataRef ref) { return ((MockData *)ref)->value; }
static char temp_dir[600];
static char mock_prefs[1024];                       /* "" = no preferences folder: default GPWS voice, nothing saved */
void XPLMGetPrefsPath(char *out) { strcpy(out, mock_prefs); }
/* X-Plane's folder of a session is the one with the offline answers: the charts are in its Output/A380X charts */
void XPLMGetSystemPath(char *out)
{
    const char *dir = getenv("A380X_NET_OFFLINE");
    snprintf(out, 512, "%s%s", mock_prefs[0] && dir ? dir : "", mock_prefs[0] && dir ? "/" : "");
}
int XPLMGetDatai(XPLMDataRef ref)
{
    MockData *d = ref;
    return d->read_int ? d->read_int(d->refcon) : (int)d->value;
}
int XPLMGetDatab(XPLMDataRef ref, void *values, int offset, int max)
{
    int n = (int)strlen(((MockData *)ref)->text) - offset;
    if (!values) return n;
    if (n > max) n = max;
    if (n > 0) memcpy(values, ((MockData *)ref)->text + offset, (size_t)n);
    return n > 0 ? n : 0;
}
void XPLMSetDataf(XPLMDataRef ref, float value) { ((MockData *)ref)->value = value; }
void XPLMSetDatai(XPLMDataRef ref, int value) { ((MockData *)ref)->value = value; }
int XPLMGetDatavi(XPLMDataRef ref, int *out, int offset, int count)
{
    MockData *d = ref;
    if (d->read_ints) return d->read_ints(d->refcon, out, offset, count);
    if (!out) return 32;
    if (offset + count > 32) count = 32 - offset;
    memcpy(out, d->ints + offset, (size_t)count * sizeof(*out));
    return count;
}
int XPLMGetDatavf(XPLMDataRef ref, float *out, int offset, int count)
{
    if (!out) return 32;
    if (offset + count > 32) count = 32 - offset;
    memcpy(out, ((MockData *)ref)->floats + offset, (size_t)count * sizeof(*out));
    return count;
}
void XPLMSetDatavi(XPLMDataRef ref, int *values, int offset, int count)
{
    assert(offset >= 0 && offset + count <= 32);
    memcpy(((MockData *)ref)->ints + offset, values, (size_t)count * sizeof(*values));
}
void XPLMSetDatavf(XPLMDataRef ref, float *values, int offset, int count)
{
    assert(offset >= 0 && offset + count <= 32);
    memcpy(((MockData *)ref)->floats + offset, values, (size_t)count * sizeof(*values));
}
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type, int writable,
    XPLMGetDatai_f ri, XPLMSetDatai_f wi, XPLMGetDataf_f rf, XPLMSetDataf_f wf,
    XPLMGetDatad_f rd, XPLMSetDatad_f wd, XPLMGetDatavi_f riv, XPLMSetDatavi_f wiv,
    XPLMGetDatavf_f rfv, XPLMSetDatavf_f wfv, XPLMGetDatab_f rb, XPLMSetDatab_f wb, void *rr, void *wr)
{
    MockData *d = data_named(name);
    (void)writable; (void)wi; (void)wf; (void)rd; (void)wd; (void)wiv; (void)wfv; (void)rb; (void)wb; (void)wr;
    assert(!d->registered);
    d->owned = d->registered = 1; d->read_int = ri; d->read_ints = riv; d->read_float = rf; d->read_floats = rfv; d->type = type; d->refcon = rr;
    return d;
}
void XPLMUnregisterDataAccessor(XPLMDataRef ref) { MockData *d = ref; assert(d->registered && d->owned); d->registered = 0; }
void XPLMDebugString(const char *text) { (void)text; }
void XPLMCountAircraft(int *total, int *active, XPLMPluginID *who) { *total = *active = 1; *who = 0; }
void XPLMReadCameraPosition(XPLMCameraPosition_t *camera) { camera->zoom = 1.0f; }
static int mock_cycle;
int XPLMGetCycleNumber(void) { return mock_cycle; }
float XPLMGetElapsedTime(void) { return (float)data_named("sim/time/total_running_time_sec")->value; }
/* flyPad ANNOUNCEMENTS audio (a380x_efb_announce.inc): the plugin's folder has no recordings unless a check or a session
 * names one; a recording "plays" for its length, and its callback comes at the end or when it is stopped */
static char mock_plugin_dir[1024] = "/nonexistent/A380XAvionics";
static XPLMPluginID stand_plugin(const char *signature);      /* test_jetway_stand.h */
static int stand_enabled(XPLMPluginID id);
static const char *stand_opensam(XPLMPluginID id);
XPLMPluginID XPLMGetMyID(void) { return 3; }
XPLMPluginID XPLMFindPluginBySignature(const char *signature) { return !strcmp(data_named("mock/plugin")->text, signature) ? 9 : stand_plugin(signature); }
int XPLMIsPluginEnabled(XPLMPluginID id) { return id == 9 || stand_enabled(id); }
int XPLMIsCameraBeingControlled(XPLMCameraControlDuration *duration) { (void)duration; return 0; }
void XPLMGetPluginInfo(XPLMPluginID id, char *name, char *path, char *signature, char *description)
{
    (void)name; (void)signature; (void)description;
    if (path && stand_opensam(id)) snprintf(path, 1024, "%.900s/openSAM/mac_x64/openSAM.xpl", stand_opensam(id));
    else if (path) snprintf(path, 1024, "%.900s/mac_x64/A380XAvionics.xpl", mock_plugin_dir);
}
static struct { double left; XPLMPCMComplete_f done; void *refcon; } mock_audio;
static int mock_audio_plays;
static void mock_audio_end(void) { XPLMPCMComplete_f done = mock_audio.done; mock_audio.done = NULL; if (done) done(mock_audio.refcon, FMOD_OK); }
static void mock_audio_run(double dt) { if (mock_audio.done && (mock_audio.left -= dt) <= 0.0) mock_audio_end(); }
FMOD_CHANNEL *XPLMPlayPCMOnBus(void *data, uint32_t size, FMOD_SOUND_FORMAT format, int rate, int channels, int loop,
                               XPLMAudioBus bus, XPLMPCMComplete_f callback, void *refcon)
{
    (void)data; (void)format; (void)loop; (void)bus;
    ++mock_audio_plays;
    mock_audio.left = size / (2.0 * channels * rate); mock_audio.done = callback; mock_audio.refcon = refcon;
    return (FMOD_CHANNEL *)&mock_audio;
}
FMOD_RESULT XPLMStopAudio(FMOD_CHANNEL *c) { (void)c; mock_audio_end(); return FMOD_OK; }
FMOD_RESULT XPLMSetAudioVolume(FMOD_CHANNEL *c, float v) { (void)c; (void)v; return FMOD_OK; }
void XPLMGetVersions(int *xp, int *xplm, XPLMHostApplicationID *host) { *xp = 12400; *xplm = 411; *host = xplm_Host_XPlane; }

/* ---- Commands --------------------------------------------------------------------------------- */
typedef struct { XPLMCommandCallback_f callback; int before; void *refcon; } MockHandler;
typedef struct { char name[160]; int calls, blocked; MockHandler handlers[4]; int handler_count; } MockCommand;
static MockCommand mock_commands[320];
static int mock_command_count;

XPLMCommandRef XPLMCreateCommand(const char *name, const char *description)
{
    MockCommand *entry;
    (void)description;
    assert(mock_command_count < ARRAY_LEN(mock_commands));
    entry = &mock_commands[mock_command_count++];
    snprintf(entry->name, sizeof(entry->name), "%s", name);
    return entry;
}
XPLMCommandRef XPLMFindCommand(const char *name)
{
    int i;
    for (i = 0; i < mock_command_count; ++i) if (!strcmp(mock_commands[i].name, name)) return &mock_commands[i];
    return !strncmp(name, "sim/", 4) ? XPLMCreateCommand(name, "") : NULL;
}
void XPLMRegisterCommandHandler(XPLMCommandRef ref, XPLMCommandCallback_f cb, int before, void *refcon)
{
    MockCommand *c = ref;
    assert(c->handler_count < 4);
    c->handlers[c->handler_count++] = (MockHandler){cb, before, refcon};
}
void XPLMUnregisterCommandHandler(XPLMCommandRef ref, XPLMCommandCallback_f cb, int before, void *refcon)
{
    MockCommand *c = ref;
    int i;
    for (i = 0; i < c->handler_count; ++i)
        if (c->handlers[i].callback == cb && c->handlers[i].before == before && c->handlers[i].refcon == refcon) {
            c->handlers[i] = c->handlers[--c->handler_count];
            return;
        }
    assert(!"unregistering an unknown handler");
}
static int mock_door_travel;   /* a session, the jet bridges: the doors need their time (other checks: they jump) */
static void door_set(int door, float ratio)
{
    data_named("sim/cockpit2/switches/door_open")->ints[door] = ratio > 0.0f;
    data_named("sim/flightmodel2/misc/door_open_ratio")->floats[door] = ratio;
}
static void mock_doors(double dt)   /* 8 s for a cabin door, 20 s for a cargo door */
{
    int i;
    for (i = 0; i < 20 && mock_door_travel; ++i) {
        float *ratio = &data_named("sim/flightmodel2/misc/door_open_ratio")->floats[i], step = (float)(dt / (i < 17 ? 8.0 : 20.0));
        *ratio = data_named("sim/cockpit2/switches/door_open")->ints[i] ? fminf(1.0f, *ratio + step) : fmaxf(0.0f, *ratio - step);
    }
}
static int run_handlers(MockCommand *c, XPLMCommandPhase phase)
{
    int i;
    for (i = 0; i < c->handler_count; ++i)
        if (c->handlers[i].before && !c->handlers[i].callback(c, phase, c->handlers[i].refcon)) return 0;
    return 1;
}
void XPLMCommandOnce(XPLMCommandRef ref)
{
    MockCommand *c = ref;
    int door, allowed;
    ++c->calls;
    allowed = run_handlers(c, xplm_CommandBegin);
    run_handlers(c, xplm_CommandEnd);
    if (!allowed) { ++c->blocked; return; }
    if (sscanf(c->name, "sim/flight_controls/door_toggle_%d", &door) == 1) {
        int *wanted = &data_named("sim/cockpit2/switches/door_open")->ints[door - 1];
        *wanted = !*wanted;
        if (!mock_door_travel) door_set(door - 1, *wanted ? 1.0f : 0.0f);
    } else if (!strcmp(c->name, "sim/flight_controls/brakes_toggle_max")) {
        MockData *brake = data_named("sim/flightmodel/controls/parkbrake");
        brake->value = brake->value > 0.5 ? 0 : 1;
    } else if (!strncmp(c->name, "sim/operation/pause_o", 21)) {
        data_named("sim/time/paused")->value = !strcmp(c->name, "sim/operation/pause_on");
    } else if (!strcmp(c->name, "sim/flight_controls/toggle_chocks")) {
        MockData *chocks = data_named("sim/flightmodel2/gear/is_chocked");
        int k;
        for (k = 0; k < 10; ++k) chocks->ints[k] = !chocks->ints[k];
    } else if (!strcmp(c->name, "sim/operation/fix_all_systems")) {
        int k;
        for (k = 0; k < mock_data_count; ++k) if (!strncmp(mock_data[k].name, "sim/operation/failures/rel_", 27)) mock_data[k].value = 0;
    }
}
static MockCommand *command(const char *name) { return XPLMFindCommand(name); }
static int all_calls(void)
{
    int i, calls = 0;
    for (i = 0; i < mock_command_count; ++i) calls += mock_commands[i].calls;
    return calls;
}
static void press(const char *name)
{
    MockCommand *c = command(name);
    int i;
    assert(c && c->handler_count);
    for (i = 0; i < c->handler_count; ++i) c->handlers[i].callback(c, xplm_CommandBegin, c->handlers[i].refcon);
    for (i = 0; i < c->handler_count; ++i) c->handlers[i].callback(c, xplm_CommandEnd, c->handlers[i].refcon);
}

/* ---- Window / menu (the ISCS host) ------------------------------------------------------------ */
static XPLMCreateWindow_t mock_window;
static int menu_token;
void XPLMGetAllMonitorBoundsGlobal(XPLMReceiveMonitorBoundsGlobal_f f, void *refcon) { (void)f; (void)refcon; }   /* X-Plane in a window */
void XPLMGetMouseLocationGlobal(int *x, int *y) { *x = *y = 0; }
void XPLMGetScreenBoundsGlobal(int *l, int *t, int *r, int *b) { *l = 0; *t = 1080; *r = 1920; *b = 0; }
XPLMWindowID XPLMCreateWindowEx(XPLMCreateWindow_t *params) { mock_window = *params; return &mock_window; }
void XPLMGetWindowGeometry(XPLMWindowID id, int *l, int *t, int *r, int *b)
{ XPLMCreateWindow_t *w = id; *l = w->left; *t = w->top; *r = w->right; *b = w->bottom; }
void XPLMSetWindowIsVisible(XPLMWindowID id, int visible) { ((XPLMCreateWindow_t *)id)->visible = visible; }
int XPLMGetWindowIsVisible(XPLMWindowID id) { return ((XPLMCreateWindow_t *)id)->visible; }
void XPLMBringWindowToFront(XPLMWindowID id) { (void)id; }
void XPLMDestroyWindow(XPLMWindowID id) { (void)id; }
void XPLMSetWindowPositioningMode(XPLMWindowID id, XPLMWindowPositioningMode mode, int monitor) { (void)id; (void)mode; (void)monitor; }
void XPLMSetWindowGravity(XPLMWindowID id, float l, float t, float r, float b) { (void)id; (void)l; (void)t; (void)r; (void)b; }
void XPLMSetWindowResizingLimits(XPLMWindowID id, int a, int b, int c, int d) { (void)id; (void)a; (void)b; (void)c; (void)d; }
void XPLMSetWindowTitle(XPLMWindowID id, const char *title) { (void)id; (void)title; }
int XPLMAppendMenuItem(XPLMMenuID id, const char *name, void *ref, int ignored) { (void)id; (void)name; (void)ref; (void)ignored; return 0; }
XPLMMenuID XPLMCreateMenu(const char *name, XPLMMenuID parent, int item, XPLMMenuHandler_f handler, void *ref)
{ (void)name; (void)parent; (void)item; (void)handler; (void)ref; return &menu_token; }
void XPLMDestroyMenu(XPLMMenuID id) { (void)id; }

/* ---- GL / text -------------------------------------------------------------------------------- */
static int vertex_count, label_count, clears;
static char last_label[192];
void glColor3f(GLfloat r, GLfloat g, GLfloat b) { (void)r; (void)g; (void)b; }
void glLineWidth(GLfloat width) { (void)width; }
void glBegin(GLenum mode) { (void)mode; }
void glVertex2f(GLfloat x, GLfloat y) { assert(isfinite(x) && isfinite(y)); assert(x >= -1 && x <= 1441 && y >= -1 && y <= 1017); ++vertex_count; }
void glEnd(void) {}
void glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { (void)r; (void)g; (void)b; (void)a; }
void glClear(GLbitfield mask) { (void)mask; ++clears; }
GLboolean glIsEnabled(GLenum cap) { (void)cap; return GL_FALSE; }
void glDisable(GLenum cap) { (void)cap; }
void glEnable(GLenum cap) { (void)cap; }
void XPLMSetGraphicsState(int a, int b, int c, int d, int e, int f, int g) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; }
float XPLMMeasureString(XPLMFontID font, const char *value, int length) { (void)font; (void)value; return length * 6.0f; }
void XPLMDrawString(float *rgb, int x, int y, const char *value, int *wrap, XPLMFontID font)
{ (void)rgb; (void)x; (void)y; (void)wrap; (void)font; ++label_count; snprintf(last_label, sizeof(last_label), "%s", value); }

/* ---- Cockpit-device API (resolved through XPLMFindSymbol) ------------------------------------- */
typedef struct { XPLMCreateAvionics_t params; char id[64]; int bound, popup, redraws, destroyed; } MockDevice;
static MockDevice devices[10];
static int device_count;
static XPLMAvionicsID av_create(XPLMCreateAvionics_t *p)
{
    MockDevice *d;
    assert(device_count < ARRAY_LEN(devices) && p->structSize == (int)sizeof(*p));
    d = &devices[device_count++];
    d->params = *p;
    snprintf(d->id, sizeof(d->id), "%s", p->deviceID);
    return d;
}
static void av_destroy(XPLMAvionicsID id) { ((MockDevice *)id)->destroyed = 1; }
static void av_needs(XPLMAvionicsID id) { ((MockDevice *)id)->redraws++; }
static int av_bound(XPLMAvionicsID id) { return ((MockDevice *)id)->bound; }
static int av_popup_visible(XPLMAvionicsID id) { return ((MockDevice *)id)->popup; }
static void av_set_popup(XPLMAvionicsID id, int visible) { ((MockDevice *)id)->popup = visible; }
static int mock_over[3];   /* device number + 1, x, y */
static int av_over(XPLMAvionicsID id, int *x, int *y)
{
    if ((MockDevice *)id - devices != mock_over[0] - 1) return 0;
    *x = mock_over[1]; *y = mock_over[2];
    return 1;
}
/* X-Plane's own METAR of an airport (XPLM400): "" without real weather */
static char mock_metar_text[150];
static char mock_metar_asked[16];
static void mock_metar(const char *airport, void *out)
{
    snprintf(mock_metar_asked, sizeof(mock_metar_asked), "%s", airport);
    memset(out, 0, 150);
    memcpy(out, mock_metar_text, strlen(mock_metar_text));
}
/* key sniffer */
static XPLMKeySniffer_f mock_sniffer;
int XPLMRegisterKeySniffer(XPLMKeySniffer_f cb, int before, void *refcon) { (void)refcon; mock_sniffer = before ? NULL : cb; return 1; }
int XPLMUnregisterKeySniffer(XPLMKeySniffer_f cb, int before, void *refcon) { (void)before; (void)refcon; if (cb == mock_sniffer) mock_sniffer = NULL; return 1; }
void *XPLMFindSymbol(const char *name)
{
    if (!strcmp(name, "XPLMCreateAvionicsEx")) return (void *)av_create;
    if (!strcmp(name, "XPLMDestroyAvionics")) return (void *)av_destroy;
    if (!strcmp(name, "XPLMAvionicsNeedsDrawing")) return (void *)av_needs;
    if (!strcmp(name, "XPLMIsAvionicsBound")) return (void *)av_bound;
    if (!strcmp(name, "XPLMIsAvionicsPopupVisible")) return (void *)av_popup_visible;
    if (!strcmp(name, "XPLMSetAvionicsPopupVisible")) return (void *)av_set_popup;
    if (!strcmp(name, "XPLMIsCursorOverAvionics")) return (void *)av_over;
    if (!strcmp(name, "XPLMGetMETARForAirport")) return (void *)mock_metar;
    return NULL;
}

static char spoken[200];                    /* X-Plane's message line */
void XPLMSpeakString(const char *text) { snprintf(spoken, sizeof(spoken), "%s", text); }
static int ap_in_nav;                       /* an autopilot follows the flight plan */
int a380x_fms_ap_in_nav(void) { return ap_in_nav; }
static const char *fms_refusal;             /* the FMS takes no plan from the tablet now */
const char *a380x_fms_uplink_refusal(void) { return fms_refusal; }
/* The FMS (another translation unit): an airport's runways, here the file <A380X_NET_OFFLINE>/airport_<ICAO> */
int a380x_fms_airport_text(const char *icao, char *out, size_t cap)
{
    const char *dir = getenv("A380X_NET_OFFLINE");
    char path[1200];
    size_t n = 0;
    FILE *f;
    snprintf(path, sizeof(path), "%s/airport_%s", dir ? dir : ".", icao);
    if ((f = fopen(path, "r"))) { n = fread(out, 1, cap - 1, f); fclose(f); }
    out[n] = 0;
    return (int)n;
}

#include "test_jetway_stand.h"
void XPLMGetNthAircraftModel(int i, char *file, char *path) { (void)i; snprintf(file, 256, "%s", data_named("mock/aircraft")->text); snprintf(path, 512, "%s/plane.acf", stand.folder); }

/* ---- Web host --------------------------------------------------------------------------------- */
static int web_live[2], web_draws[2];
static int host_live(int tablet) { return web_live[tablet]; }
static int host_draw(int tablet, float w, float h) { assert(w == 1440 && h == 1000); ++web_draws[tablet]; return 1; }
static const A380XEfbWebHost host = {host_live, host_draw};

/* ---- JSON validator --------------------------------------------------------------------------- */
static const char *json_value(const char *s);
static const char *json_ws(const char *s) { while (*s == ' ' || *s == '\n' || *s == '\t' || *s == '\r') ++s; return s; }
static const char *json_string(const char *s)
{
    if (*s != '"') return NULL;
    for (++s; *s && *s != '"'; ++s) {
        if ((unsigned char)*s < 32) return NULL;
        if (*s == '\\') { ++s; if (!*s) return NULL; }
    }
    return *s == '"' ? s + 1 : NULL;
}
static const char *json_number(const char *s)
{
    const char *start = s;
    if (*s == '-') ++s;
    if (!(*s >= '0' && *s <= '9')) return NULL;
    while (*s >= '0' && *s <= '9') ++s;
    if (*s == '.') { ++s; if (!(*s >= '0' && *s <= '9')) return NULL; while (*s >= '0' && *s <= '9') ++s; }
    return s > start ? s : NULL;
}
static const char *json_value(const char *s)
{
    s = json_ws(s);
    if (*s == '{' || *s == '[') {
        char close = *s == '{' ? '}' : ']';
        s = json_ws(s + 1);
        if (*s == close) return s + 1;
        for (;;) {
            if (close == '}') {
                if (!(s = json_string(s))) return NULL;
                s = json_ws(s);
                if (*s++ != ':') return NULL;
            }
            if (!(s = json_value(s))) return NULL;
            s = json_ws(s);
            if (*s == ',') { s = json_ws(s + 1); continue; }
            return *s == close ? s + 1 : NULL;
        }
    }
    if (*s == '"') return json_string(s);
    if (!strncmp(s, "true", 4)) return s + 4;
    if (!strncmp(s, "false", 5)) return s + 5;
    if (!strncmp(s, "null", 4)) return s + 4;
    return json_number(s);
}
static int json_ok(const char *text) { const char *end = json_value(text); return end && *json_ws(end) == 0; }

static char frame[98304];                            /* XPKIT_EFB_CAP */
static long frame_size;
static long tablet_frame(int tablet)
{
    frame_size = a380x_efb_frame_json(tablet, frame, sizeof(frame));
    return frame_size;
}
static int frame_has(const char *text) { return tablet_frame(0) > 0 && strstr(frame, text) != NULL; }
/* "nan" or "inf" as a word, as printf writes it ("flightinfo" is none) */
static int frame_has_no_number(void)
{
    static const char *const words[2] = {"nan", "inf"};
    int i;
    for (i = 0; i < 2; ++i) {
        const char *p = frame;
        while ((p = strstr(p, words[i])) != NULL) { if (p == frame || !isalpha((unsigned char)p[-1])) return 1; p += 3; }
    }
    return 0;
}
static unsigned long next_id = 1;
static void web(int tablet, const char *action)
{
    char text[160];
    snprintf(text, sizeof(text), "%lu %s", next_id++, action);
    a380x_efb_web_action(tablet, text);
}

/* ---- Scenario --------------------------------------------------------------------------------- */
static MockData *dref(const char *name) { return data_named(name); }
static void aircraft_parked(void)
{
    int i;
    float ratios[9] = {0.30f, 0.078f, 0.22f, 0.22f, 0.078f, 0.023f, 0.023f, 0.058f, 0.0f};
    float fuel[9] = {30000, 15000, 50000, 20000, 15000, 5000, 5000, 10000, 0};
    powered = 1; battery_level = 82; battery_simulation = 1; brightness = 85; metric_units = 1;
    dref("sim/flightmodel/failures/onground_any")->value = 1;
    for (i = 0; i < 4; ++i) dref("sim/flightmodel2/engines/engine_is_burning_fuel")->ints[i] = 0;
    for (i = 0; i < 20; ++i) door_set(i, 0);
    dref("sim/cockpit2/electrical/GPU_generator_on")->value = 1;
    dref("sim/time/zulu_time_sec")->value = 45240 + 30;
    dref("sim/time/local_time_sec")->value = 52440;
    dref("sim/cockpit2/gauges/indicators/altitude_ft_pilot")->value = 83;
    dref("sim/cockpit2/gauges/indicators/ground_speed_kt")->value = 0;
    dref("sim/flightmodel/weight/m_fixed")->value = 0;
    dref("sim/flightmodel/weight/m_fuel_total")->value = 150000;
    dref("sim/flightmodel/weight/m_total")->value = 150000 + 276800;
    memcpy(dref("sim/aircraft/overflow/acf_tank_rat")->floats, ratios, sizeof(ratios));
    memcpy(dref("sim/flightmodel/weight/m_fuel")->floats, fuel, sizeof(fuel));
    dref("sim/weather/aircraft/qnh_pas")->value = 101325;
    dref("sim/weather/aircraft/wind_now_direction_degt")->value = 250;
    dref("sim/weather/aircraft/wind_now_speed_msc")->value = 8 / 1.943844;
    dref("sim/weather/aircraft/temperature_ambient_deg_c")->value = 14;
    dref("sim/flightmodel/position/latitude")->value = 51.4706;
    dref("sim/flightmodel/position/longitude")->value = -0.4619;
    dref("sim/cockpit2/radios/actuators/com1_frequency_hz_833")->value = 121900;
    dref("sim/cockpit2/radios/actuators/com1_standby_frequency_hz_833")->value = 118505;
    dref("sim/cockpit2/radios/actuators/com2_frequency_hz_833")->value = 121500;
    dref("sim/cockpit2/radios/actuators/com2_standby_frequency_hz_833")->value = 123450;
    dref("sim/cockpit2/radios/actuators/transponder_code")->value = 4621;
    dref("sim/cockpit2/radios/actuators/transponder_mode")->value = 1;
    dref("sim/flightmodel/controls/parkbrake")->value = 1;
    {
        static const double volumes[EFB_SOUNDS] = {0.8, 0.9, 0.75, 0.7, 0.6, 0.65, 0.7, 0.55, 1.0, 0.85};
        for (i = 0; i < EFB_SOUNDS; ++i) dref(efb_sound_refs_names[i])->value = volumes[i];
    }
}

/* ---- Tests ------------------------------------------------------------------------------------ */
static void test_registration(void)
{
    int i;
    CHECK(device_count == 2);
    CHECK(!strcmp(devices[0].id, "a380x.xp12.efb.captain") && !strcmp(devices[1].id, "a380x.xp12.efb.first_officer"));
    for (i = 0; i < 2; ++i) {
        XPLMCreateAvionics_t *p = &devices[i].params;
        CHECK(p->screenWidth == 1440 && p->screenHeight == 1000 && p->drawOnDemand == 1);
        CHECK(p->drawCallback && p->screenTouchCallback && p->brightnessCallback && p->screenRightTouchCallback && p->refcon == &tablets[i]);
    }
    CHECK(XPLMFindDataRef("a380x/xp12/efb/slide_armed") && XPLMFindDataRef("a380x/xp12/efb/devices_active"));
    CHECK(XPLMGetDatai(XPLMFindDataRef("a380x/xp12/efb/devices_active")) == 1);
    CHECK(command("a380x/xp12/efb/slides_arm_all") && command("a380x/xp12/efb/captain/popup") && command("a380x/xp12/efb/page/atc"));
    for (i = 1; i <= 20; ++i) {
        char name[64];
        snprintf(name, sizeof(name), "sim/flight_controls/door_toggle_%d", i);
        CHECK(command(name)->handler_count == (i <= 16));   /* passenger doors only: cargo / cockpit have no slides */
    }
}

/* flyPad ANNOUNCEMENTS: the purser's call, the evacuation with and without EMERGENCY OPS, PA buttons (no recordings
 * are installed here: the status says so, the logic still runs). */
static void test_announcements(void)
{
    MockData *doors = refs.doors;
    unsigned long rejected;
    int i;
    aircraft_parked();
    web(0, "slides arm");
    CHECK(a380x_efb_slides_armed(slide_armed) == 16 && !emergency_ops);
    web(0, "purser evacuate");
    CHECK(strstr(status_message, "Call the purser first") && doors->floats[0] == 0);
    web(0, "purser call");
    CHECK((strstr(status_message, "Yes?") || strstr(status_message, "All ears")) && strstr(status_message, "not installed"));
    CHECK(frame_has("\"line\":true"));
    web(0, "purser evacuate");     /* EMERGENCY OPS off: the purser asks, nothing opens */
    CHECK(strstr(status_message, "emergency slides") && doors->floats[0] == 0 && frame_has("\"asked\":true"));
    web(0, "emerops 1");
    web(0, "purser yes");          /* now it evacuates: every door with an armed slide opens, no other */
    CHECK(doors->floats[0] == 1 && doors->floats[15] == 1 && doors->floats[16] == 0 && doors->floats[17] == 0);
    CHECK(strstr(status_message, "EVACUATION: 16 doors"));
    web(0, "doors close");
    web(0, "slides disarm");
    web(0, "purser evacuate");
    CHECK(a380x_efb_doors_open(doors->floats) == 0 && strstr(status_message, "no slide is armed"));
    web(0, "emerops 0");
    /* The purser says that the boarding is complete only when it is */
    web(0, "purser boarding");
    CHECK(strstr(status_message, "Captain, boarding is complete"));
    fp_cabin.want[2] = 7;
    web(0, "purser boarding");
    CHECK(strstr(status_message, "Boarding is not complete yet") && frame_has("\"said\":\"Boarding is not complete yet\""));
    fp_cabin.seat[2] = 7; fp_cabin.boarding = 1;
    web(0, "purser boarding");
    CHECK(strstr(status_message, "Boarding is not complete yet"));
    fp_cabin.boarding = 0;
    web(0, "purser boarding");
    CHECK(strstr(status_message, "Captain, boarding is complete"));
    fp_cabin.seat[2] = fp_cabin.want[2] = 0;
    web(0, "purser thanks");
    CHECK(frame_has("\"line\":false,\"lineLeft\":0"));
    /* the line closes 60 s after the last word and takes the open question with it */
    web(0, "slides arm");
    web(0, "purser call");
    CHECK(frame_has("\"line\":true,\"lineLeft\":60"));
    web(0, "purser evacuate");
    a380x_efb_update(4.0f);
    CHECK(frame_has("\"lineLeft\":56,\"asked\":true"));
    for (i = 0; i < 15; ++i) a380x_efb_update(4.0f);
    CHECK(frame_has("\"line\":false,\"lineLeft\":0,\"asked\":false"));
    web(0, "emerops 1");
    web(0, "purser call");
    web(0, "purser yes");
    CHECK(a380x_efb_doors_open(doors->floats) == 0);
    web(0, "emerops 0");
    web(0, "pa medical");
    CHECK(strstr(status_message, "pa_medical_emergency.wav not installed"));
    CHECK(frame_has("\"absent\":[\"cruise\",\"flightinfo\"") && frame_has("\"missing\":23"));
    rejected = efb_actions_rejected;
    web(0, "pa r_yes");            /* the purser's replies are not PA buttons */
    web(0, "purser shout");
    CHECK(efb_actions_rejected == rejected + 2);
    web(0, "slides disarm");
}

/* A test recording: 8 kHz mono; every sample is the second it was "spoken" in. seconds 0: a file that is no recording. */
static void recording(const char *name, double seconds)
{
    unsigned char head[44] = "RIFF....WAVEfmt \x10\0\0\0\x01\0\x01\0\x40\x1f\0\0\x80\x3e\0\0\x02\0\x10\0data";
    uint32_t n = (uint32_t)(seconds * 8000.0), i, bytes = 2 * n;
    char path[1400];
    FILE *f;
    snprintf(path, sizeof(path), "%s/sounds/announcements/%s", mock_plugin_dir, name);
    if (!(f = fopen(path, "wb"))) { CHECK(!"the check folder is writable"); return; }
    for (i = 0; i < 4; ++i) { head[40 + i] = (unsigned char)(bytes >> 8 * i); head[4 + i] = (unsigned char)((bytes + 36) >> 8 * i); }
    fwrite(head, 1, n ? 44 : 20, f);
    for (i = 0; i < n; ++i) { unsigned char s[2] = {(unsigned char)(i / 8000), 0}; fwrite(s, 1, 2, f); }
    fclose(f);
}
/* Recordings on this installation: what is not there is known before the first tap; one plays at a time; the second tap
 * and the end stop it; two announcements come out of the one recording that holds both. */
static void test_recordings(void)
{
    static const char *const files[3] = {"pa_welcome_aboard.wav", "pa_doors_closing.wav", "pa_medical_emergency.wav"};
    static const char *const folders[3] = {"", "/sounds", "/sounds/announcements"};
    const EfbAnnClip *doors = &efb_ann.clip[a380x_ann_find("doors")], *cruise = &efb_ann.clip[a380x_ann_find("cruise")];
    char path[1400];
    int i, plays = mock_audio_plays;
    snprintf(mock_plugin_dir, sizeof(mock_plugin_dir), "%.800s/A380XAvionics-check-%d", temp_dir, (int)getpid());
    for (i = 0; i < 3; ++i) { snprintf(path, sizeof(path), "%s%s", mock_plugin_dir, folders[i]); mkdir(path, 0755); }
    recording(files[0], 2.0); recording(files[1], 20.5); recording(files[2], 0.0);
    efb_ann_shutdown();
    CHECK(frame_has("\"absent\":[\"flightinfo\",\"landingprep\",\"finalappr\",\"diversion\",\"boarding\"") && frame_has("\"missing\":19"));
    web(0, "pa medical");          /* there, but no recording */
    CHECK(strstr(status_message, "not installed") && mock_audio_plays == plays && frame_has("\"diversion\",\"medical\",\"boarding\""));
    web(0, "pa welcome");
    CHECK(mock_audio_plays == plays + 1 && frame_has("\"playing\":\"welcome\",\"remain\":2"));
    a380x_efb_update(1.5f); mock_audio_run(1.5);
    CHECK(frame_has("\"playing\":\"welcome\",\"remain\":1"));
    a380x_efb_update(0.5f); mock_audio_run(0.5);
    CHECK(frame_has("\"playing\":\"\",\"remain\":0"));
    web(0, "pa doors");
    CHECK(frame_has("\"playing\":\"doors\",\"remain\":10") && doors->data[2 * 8000 * 5] == 5 && doors->data[2 * 8000 * 6] == 16);
    web(1, "pa cruise");           /* the other tablet: the new one replaces the old one */
    CHECK(mock_audio_plays == plays + 3 && frame_has("\"playing\":\"cruise\",\"remain\":20"));
    CHECK(cruise->data[2 * 8000 * 3] == 3 && cruise->data[2 * 8000 * 4] == 5);
    web(0, "pa cruise");
    CHECK(mock_audio_plays == plays + 3 && frame_has("\"playing\":\"\""));
    web(0, "pa welcome"); web(1, "pastop");
    CHECK(mock_audio_plays == plays + 4 && frame_has("\"playing\":\"\""));
    web(0, "pa welcome"); a380x_efb_sound_gone();      /* X-Plane takes its sound system down, or the plugin is switched off */
    CHECK(mock_audio_plays == plays + 5 && !mock_audio.done && frame_has("\"playing\":\"\""));
    for (i = 0; i < 3; ++i) { snprintf(path, sizeof(path), "%s/sounds/announcements/%s", mock_plugin_dir, files[i]); unlink(path); }
    for (i = 2; i >= 0; --i) { snprintf(path, sizeof(path), "%s%s", mock_plugin_dir, folders[i]); rmdir(path); }
    snprintf(mock_plugin_dir, sizeof(mock_plugin_dir), "/nonexistent/A380XAvionics");
    efb_ann_shutdown();
}

static void test_slides_and_doors(void)
{
    MockData *doors = refs.doors;
    int armed[16];
    aircraft_parked();
    web(0, "slide M1L 1");
    CHECK(slide_armed[0] == 1 && frame_has("\"slides\":[1,0,0"));
    /* EMERGENCY OPS off: the door handles / door_toggle keep an armed door closed too. */
    CHECK(!emergency_ops && frame_has("\"emerOps\":false"));
    XPLMCommandOnce(command("sim/flight_controls/door_toggle_1"));
    CHECK(doors->floats[0] == 0 && command("sim/flight_controls/door_toggle_1")->blocked == 1 &&
          strstr(status_message, "M1L slide armed: door stays closed"));
    /* EMERGENCY OPS on (flyPad button or command): the armed door opens and its slide deploys (A380XDoors). */
    web(0, "emerops 1");
    CHECK(emergency_ops && XPLMGetDatai(XPLMFindDataRef("a380x/xp12/efb/emergency_ops")) == 1 && frame_has("\"emerOps\":true"));
    XPLMCommandOnce(command("sim/flight_controls/door_toggle_1"));
    CHECK(doors->floats[0] == 1 && command("sim/flight_controls/door_toggle_1")->blocked == 1 &&
          strstr(status_message, "EMERGENCY OPS: M1L opened with its slide armed"));
    XPLMCommandOnce(command("sim/flight_controls/door_toggle_1"));   /* close it again */
    CHECK(doors->floats[0] == 0);
    web(0, "fp dooropen 0");                                           /* the flyPad's own door button too */
    CHECK(doors->floats[0] == 1 && slide_armed[0]);
    web(0, "fp doorclose 0");
    CHECK(doors->floats[0] == 0);
    press("a380x/xp12/efb/emergency_ops_toggle");
    CHECK(!emergency_ops && XPLMGetDatai(XPLMFindDataRef("a380x/xp12/efb/emergency_ops")) == 0 &&
          strstr(status_message, "EMERGENCY OPS off"));
    web(0, "slide M1L 1");
    web(0, "fp dooropen 0");    /* the cabin crew disarms the slide first */
    CHECK(doors->floats[0] == 1 && !slide_armed[0] && frame_has("\"want\":[1,0,0") && strstr(status_message, "M1L slide disarmed, door opening"));
    web(1, "slide M1L 1");
    CHECK(!slide_armed[0] && strstr(status_message, "Close M1L before arming"));
    web(1, "slide FWD 1");
    CHECK(strstr(status_message, "FWD has no escape slide"));
    web(0, "slides arm");
    CHECK(a380x_efb_slides_armed(slide_armed) == 15 && !slide_armed[0] && strstr(status_message, "1 open door left disarmed (close it first)"));
    CHECK(XPLMGetDatai(XPLMFindDataRef("a380x/xp12/efb/slides_armed_count")) == 15);
    CHECK(XPLMGetDatavi(XPLMFindDataRef("a380x/xp12/efb/slide_armed"), armed, 0, 16) == 16 && armed[1] == 1 && armed[0] == 0);
    CHECK(XPLMGetDatavi(XPLMFindDataRef("a380x/xp12/efb/slide_armed"), NULL, 0, 0) == 16);
    door_set(3, 0.4f);          /* opened through a path the EFB could not veto */
    a380x_efb_update(0.1f);
    CHECK(!slide_armed[3] && strstr(status_message, "1 slide disarmed: door opened"));
    door_set(3, 0);
    web(0, "doors open");       /* armed doors stay closed; cargo and cockpit open */
    CHECK(doors->floats[17] == 1 && doors->floats[16] == 1 && doors->floats[3] == 1 && doors->floats[1] == 0);
    CHECK(strstr(status_message, "with armed slides stayed closed") != NULL);
    web(0, "doors close");
    CHECK(a380x_efb_doors_open(doors->floats) == 0);
    /* FlyByWire's rule: doors open only while the aircraft stands and no tug is attached; closing always works */
    web(0, "slides disarm");
    web(0, "fp dooropen 0");
    dref("sim/cockpit2/gauges/indicators/ground_speed_kt")->value = 6;
    web(0, "fp dooropen 1");
    CHECK(doors->floats[1] == 0 && strstr(status_message, "only while the aircraft stands") && frame_has("\"refused\":true"));
    web(0, "doors open");
    CHECK(a380x_efb_doors_open(doors->floats) == 1 && strstr(status_message, "only while the aircraft stands"));
    web(0, "fp doorclose 0");
    CHECK(a380x_efb_doors_open(doors->floats) == 0);
    dref("sim/cockpit2/gauges/indicators/ground_speed_kt")->value = 0;
    fp_push.stage = 2;
    web(0, "fp dooropen 1");
    web(0, "doors open");
    CHECK(a380x_efb_doors_open(doors->floats) == 0 && strstr(status_message, "no tug is attached"));
    fp_push.stage = 0;
    web(0, "slides arm");
    press("a380x/xp12/efb/slides_disarm_all");
    CHECK(a380x_efb_slides_armed(slide_armed) == 0);
    press("a380x/xp12/efb/slides_arm_all");
    CHECK(a380x_efb_slides_armed(slide_armed) == 16);
    toggle_all_doors();         /* the legacy ALL DOORS button and ISCS keep armed doors closed */
    CHECK(doors->floats[0] == 0 && doors->floats[17] == 1 && strstr(status_message, "16 with armed slides stayed closed"));
    toggle_all_doors();
    web(0, "slides disarm");
    dref("sim/flightmodel/failures/onground_any")->value = 0;
    web(0, "fp dooropen 2");
    CHECK(doors->floats[2] == 0 && strstr(status_message, "ground-only"));
    dref("sim/flightmodel/failures/onground_any")->value = 1;
}

static void test_radios_failures_sounds(void)
{
    unsigned long rejected = efb_actions_rejected;
    aircraft_parked();
    web(0, "radio stby1 121.9");
    CHECK(dref("sim/cockpit2/radios/actuators/com1_standby_frequency_hz_833")->value == 121900);
    web(0, "radio stby2 99.000");
    CHECK(dref("sim/cockpit2/radios/actuators/com2_standby_frequency_hz_833")->value == 123450 && strstr(status_message, "118.000-136.990"));
    web(0, "radio stby2 132.105");
    CHECK(dref("sim/cockpit2/radios/actuators/com2_standby_frequency_hz_833")->value == 132105);
    web(0, "radio squawk 7700");
    CHECK(dref("sim/cockpit2/radios/actuators/transponder_code")->value == 7700);
    web(0, "radio squawk 7800");
    CHECK(dref("sim/cockpit2/radios/actuators/transponder_code")->value == 7700);
    web(0, "radio mode 7");
    CHECK(dref("sim/cockpit2/radios/actuators/transponder_mode")->value == 7);
    web(0, "radio mode 2");
    CHECK(dref("sim/cockpit2/radios/actuators/transponder_mode")->value == 7 && efb_actions_rejected == rejected + 1);
    {   /* with the FMS module: the values of the MFD's SURV page, which makes X-Plane's mode of them */
        MockData *mode = dref("sim/cockpit2/radios/actuators/transponder_mode");
        MockData *on = foreign("a380x/xp12/surv/xpdr_auto"), *alt = foreign("a380x/xp12/surv/alt_rptg_request");
        MockData *tcas = foreign("a380x/xp12/surv/tcas_alert_level");
        fp_names_wait = 0; fp_names_update();
        mode->value = 5;                      /* GND: on the ground, whatever is selected */
        on->value = 1; alt->value = 0; tcas->value = 1;
        CHECK(frame_has("\"mode\":2,"));
        web(0, "radio mode 7");
        CHECK(on->value == 1 && alt->value == 1 && tcas->value == 2 && mode->value == 5 && frame_has("\"mode\":7,"));
        web(0, "radio mode 6");
        CHECK(tcas->value == 1 && frame_has("\"mode\":6,"));
        web(0, "radio mode 3");
        CHECK(tcas->value == 0 && frame_has("\"mode\":3,"));
        web(0, "radio mode 1");
        CHECK(on->value == 0 && alt->value == 1 && mode->value == 5 && frame_has("\"mode\":1,"));
        action_atc(3);                        /* the key for it */
        CHECK(on->value == 1 && tcas->value == 2 && mode->value == 5);
        fp_natives[FPN_XPDR_AUTO] = fp_natives[FPN_XPDR_ALT] = fp_natives[FPN_TCAS] = NULL;
        on->registered = alt->registered = tcas->registered = 0;
    }
    web(0, "radio swap1");
    CHECK(command("sim/radios/com1_standy_flip")->calls == 1);
    {   /* failures by their id: X-Plane's, ours (an element of an array too), and those that only this table holds */
        MockData *leak = foreign("a380x/xp12/hyd/fail/leak");
        const A380XFailureFlight flight = {1.0f, 250.0f, 30000.0f, 1};
        int k;
        leak->type = xplmType_IntArray;
        flr.bound = 0;                        /* our own datarefs appear after the flyPad here */
        web(0, "fail 72500 1");
        CHECK(dref("sim/operation/failures/rel_engfai0")->value == 6 && frame_has("[72500,2]") && a380x_failed(72500));
        web(0, "fail 34507 1"); web(0, "fail 29001 1"); web(0, "fail 31500 1");
        CHECK(leak->ints[0] == 0 && leak->ints[1] == 1 && a380x_failed(31500) && frame_has("[29001,2]") && frame_has("[29000,0]"));
        web(0, "fail 31500 0");
        CHECK(!a380x_failed(31500) && strstr(status_message, "repaired"));
        web(0, "fail_arm 24020 1 60");
        CHECK(frame_has("[24020,1]") && dref("sim/operation/failures/rel_genera0")->value == 0);
        for (k = 0; k < 61; ++k) a380x_failures_update(1.0f, &flight);
        CHECK(frame_has("[24020,2]") && dref("sim/operation/failures/rel_genera0")->value == 6);
        web(0, "fail_clear");
        CHECK(dref("sim/operation/failures/rel_engfai0")->value == 0 && dref("sim/operation/failures/rel_pitot2")->value == 0
              && leak->ints[1] == 0 && frame_has("[72500,0]") && frame_has("[24020,0]"));
        web(0, "fail_random 5"); CHECK(frame_has("\"failure_hours\":5"));
        web(0, "fail_random 0"); CHECK(frame_has("\"failure_hours\":0"));
        web(0, "fail 99998 1");               /* no such failure */
        CHECK(efb_actions_rejected == rejected + 2);
        leak->registered = 0; flr.bound = 0; memset(flr.ref, 0, sizeof(flr.ref));
    }
    web(0, "vol master 55");
    CHECK(fabs(dref("sim/operation/sound/master_volume_ratio")->value - 0.55) < 1e-6 && frame_has("[\"master\",55]"));
    web(0, "vol radios 101");
    CHECK(efb_actions_rejected == rejected + 3);
    web(0, "vol restore");
    CHECK(fabs(dref("sim/operation/sound/master_volume_ratio")->value - 0.8) < 1e-6);
}

/* The answer to the page's requests, pages opened from outside, and a complete, valid frame whatever X-Plane says. */
static void test_frame(void)
{
    MockData *altitude = refs.altitude;
    char small[100];
    unsigned long rejected = efb_actions_rejected;
    aircraft_parked();
    a380x_efb_web_action(1, "900 fp expedite 0");
    CHECK(tablets[1].ack == 900 && tablet_frame(1) > 0 && strstr(frame, "\"ack\":900"));
    a380x_efb_web_action(1, "800 fp expedite 0");   /* an older id never lowers the ack */
    CHECK(tablets[1].ack == 900 && efb_actions_rejected == rejected);
    a380x_efb_web_action(1, "902 nav home");        /* no such request */
    a380x_efb_web_action(1, "garbage");
    CHECK(efb_actions_rejected == rejected + 2);
    press("a380x/xp12/efb/page/atc");               /* both tablets follow the commands */
    CHECK(active_page == PAGE_ATC && frame_has("\"nav\":["));
    press("a380x/xp12/efb/next_page");
    CHECK(active_page == PAGE_FAILURES);
    /* A complete, valid frame: realistic, NaN inputs, cold & dark, unpowered. */
    CHECK(tablet_frame(0) > 2000 && frame_size < 16384 && json_ok(frame));
    CHECK(strstr(frame, "\"tanks\":[[\"L OUTR\",5000,") && strstr(frame, "\"cg\":null"));
    altitude->value = NAN;
    dref("sim/flightmodel/weight/m_fuel_total")->value = NAN;
    dref("sim/flightmodel2/misc/door_open_ratio")->floats[4] = NAN;
    CHECK(tablet_frame(0) > 0 && json_ok(frame) && !frame_has_no_number());
    CHECK(strstr(frame, "\"altFt\":null") && strstr(frame, "\"fob\":null"));
    aircraft_parked();
    dref("sim/cockpit2/electrical/GPU_generator_on")->value = 0;
    dref("sim/cockpit2/electrical/battery_on")->ints[0] = dref("sim/cockpit2/electrical/battery_on")->ints[1] = 0;
    battery_level = 0;                         /* cold & dark, empty tablet battery */
    a380x_efb_update(1.0f);
    CHECK(!powered && tablet_frame(0) > 0 && json_ok(frame) && strstr(frame, "\"aircraftPower\":false"));
    aircraft_parked();
    powered = 0;                               /* standby: the page keeps getting its values */
    CHECK(tablet_frame(1) > 0 && json_ok(frame));
    powered = 1;
    CHECK(a380x_efb_frame_json(0, small, sizeof(small)) == -1 && small[0] == 0);
    CHECK(a380x_efb_frame_json(2, frame, sizeof(frame)) == -1);
    {   /* the date in UTC, from X-Plane's local one: local day (351 = 18 December), local and UTC hour, longitude */
        static const struct { int day, local, zulu; double lon; const char *want; } at[] = {
            {351, 14, 14, -0.5, "18,\"month\":12"}, {351, 2, 17, 139.8, "17,\"month\":12"}, {351, 20, 4, -118.4, "19,\"month\":12"},
            {351, 20, 6, -157.9, "19,\"month\":12"}, {351, 6, 18, 178.4, "17,\"month\":12"}, {351, 15, 3, 178.4, "18,\"month\":12"},   /* Honolulu, Fiji */
            {351, 6, 17, 174.8, "17,\"month\":12"}, {351, 15, 2, 174.8, "18,\"month\":12"}, {0, 6, 17, 174.8, "31,\"month\":12"}};      /* Auckland */
        double zulu = dref("sim/time/zulu_time_sec")->value, local = dref("sim/time/local_time_sec")->value;
        double lon = dref("sim/flightmodel/position/longitude")->value, day = dref("sim/time/local_date_days")->value;
        char want[64];
        int i;
        for (i = 0; i < ARRAY_LEN(at); ++i) {
            dref("sim/time/local_date_days")->value = at[i].day;
            dref("sim/time/local_time_sec")->value = at[i].local * 3600;
            dref("sim/time/zulu_time_sec")->value = at[i].zulu * 3600;
            dref("sim/flightmodel/position/longitude")->value = at[i].lon;
            snprintf(want, sizeof(want), "\"day\":%s", at[i].want);
            CHECK(tablet_frame(0) > 0 && strstr(frame, want));
        }
        dref("sim/time/zulu_time_sec")->value = zulu; dref("sim/time/local_time_sec")->value = local;
        dref("sim/flightmodel/position/longitude")->value = lon; dref("sim/time/local_date_days")->value = day;
    }
}

static void test_touch_and_devices(void)
{
    XPLMCreateAvionics_t *p0 = &devices[0].params, *p1 = &devices[1].params;
    int redraws;
    aircraft_parked();
    /* Native fallback (no web renderer): a press maps to the legacy atlas, here the FAULTS tab. */
    a380x_efb_set_web_host(NULL);
    active_page = PAGE_DASHBOARD;
    p0->screenTouchCallback((614 - 152) * 2, (963 - 516) * 2, xplm_MouseDown, p0->refcon);
    p0->screenTouchCallback(-16, -16, xplm_MouseUp, p0->refcon);
    CHECK(active_page == PAGE_FAILURES && tablets[0].touch_serial == 0);
    vertex_count = label_count = 0;
    p0->drawCallback(p0->refcon);
    CHECK(tablets[0].fallback_draws == 1 && vertex_count > 20 && label_count > 10);
    /* Web renderer live: ordered events, page coordinates (y down), positionless release. */
    a380x_efb_set_web_host(&host);
    web_live[0] = web_live[1] = 1;
    p0->screenTouchCallback(300, 500, xplm_MouseDown, p0->refcon);
    p0->screenTouchCallback(320, 500, xplm_MouseDrag, p0->refcon);
    p0->screenTouchCallback(0, 0, xplm_MouseDrag, p0->refcon);
    p0->screenTouchCallback(-16, -16, xplm_MouseUp, p0->refcon);
    CHECK(tablets[0].touch_serial == 4);
    CHECK(tablet_frame(0) > 0 && strstr(frame, "\"events\":[[1,1,300,499],[2,0,320,499],[3,0,320,499],[4,2,320,499]]"));
    CHECK(tablets[1].touch_serial == 0);
    p0->drawCallback(p0->refcon);
    CHECK(web_draws[0] == 1);
    CHECK(fabsf(p0->brightnessCallback(1, 1, 1, p0->refcon) - brightness / 100.0f) < 1e-6);
    CHECK(p0->screenRightTouchCallback(1, 1, xplm_MouseDown, p0->refcon) == 0);   /* camera look */
    /* The mouse over the tablet: position (from the cursor callback or asked for), wheel, and typed keys. */
    CHECK(p0->screenCursorCallback(100, 900, p0->refcon) == xplm_CursorDefault);
    a380x_efb_update(0.06f);
    CHECK(tablet_frame(0) > 0 && strstr(frame, "\"hover\":[100,99]"));
    mock_over[0] = 1; mock_over[1] = 110; mock_over[2] = 800;
    a380x_efb_update(0.06f);
    CHECK(tablet_frame(0) > 0 && strstr(frame, "\"hover\":[110,199]"));
    CHECK(tablet_frame(1) > 0 && !strstr(frame, "\"hover\""));
    CHECK(p0->screenScrollCallback(110, 800, 1, 2, p0->refcon) == 0 && tablets[0].touch_serial == 4);   /* sideways: no */
    CHECK(p0->screenScrollCallback(110, 800, 0, -2, p0->refcon) == 1);
    CHECK(tablet_frame(0) > 0 && strstr(frame, "[5,5,110,199,-2]"));
    CHECK(mock_sniffer && mock_sniffer('7', xplm_DownFlag, (char)XPLM_VK_7, NULL) == 1);   /* no field active: X-Plane's key */
    web(0, "fp typing 1");
    CHECK(mock_sniffer('7', xplm_DownFlag, (char)XPLM_VK_7, NULL) == 0);
    CHECK(tablet_frame(0) > 0 && strstr(frame, "[6,6,0,0,55]"));
    CHECK(mock_sniffer('7', xplm_UpFlag, (char)XPLM_VK_7, NULL) == 0 && mock_sniffer('7', xplm_UpFlag, (char)XPLM_VK_7, NULL) == 1);
    CHECK(mock_sniffer('v', xplm_DownFlag | xplm_ControlFlag, (char)XPLM_VK_V, NULL) == 1);
    CHECK(mock_sniffer(0, xplm_DownFlag, (char)XPLM_VK_F5, NULL) == 1);
    CHECK(mock_sniffer(8, xplm_DownFlag, (char)XPLM_VK_BACK, NULL) == 0);
    CHECK(tablet_frame(0) > 0 && strstr(frame, "[7,6,0,0,8]"));
    mock_over[0] = 0;
    a380x_efb_update(0.06f);   /* the wheel had told where the mouse was */
    a380x_efb_update(0.06f);
    CHECK(tablet_frame(0) > 0 && !strstr(frame, "\"hover\""));
    CHECK(mock_sniffer('7', xplm_DownFlag, (char)XPLM_VK_7, NULL) == 1);   /* mouse elsewhere: X-Plane's key */
    web(0, "fp typing 0");
    CHECK(!tablets[0].typing);
    /* Blank tablet (without FlyByWire's page, which has its own power states): a tap wakes it; it never becomes a page event. */
    web_live[0] = web_live[1] = 0;
    powered = 0;
    CHECK(p1->brightnessCallback(1, 1, 1, p1->refcon) == 0);
    clears = vertex_count = 0;
    p1->drawCallback(p1->refcon);
    CHECK(clears == 1 && vertex_count == 0 && web_draws[1] == 0);
    p1->screenTouchCallback(700, 400, xplm_MouseDown, p1->refcon);
    CHECK(powered == 1 && tablets[1].touch_serial == 0);
    web_live[0] = web_live[1] = 1;
    powered = 0;
    CHECK(p1->brightnessCallback(1, 1, 1, p1->refcon) > 0.1f);   /* a live page is never blanked from here */
    powered = 1;
    /* Redraw scheduling: renderer transitions and the 4 Hz native fallback. */
    devices[0].bound = devices[1].bound = 1;
    a380x_efb_update(0.05f);
    redraws = devices[0].redraws;
    web_live[0] = 0;
    a380x_efb_update(0.05f);
    CHECK(devices[0].redraws == redraws + 1);
    a380x_efb_update(0.3f);
    CHECK(devices[0].redraws == redraws + 2);
    a380x_efb_needs_drawing(1);
    CHECK(devices[1].redraws > 0);
    /* Bound devices retire the panel-atlas tablet; unbound ones keep it. */
    CHECK(!a380x_efb_atlas_needed() && XPLMGetDatai(XPLMFindDataRef("a380x/xp12/efb/captain/device_bound")) == 1);
    vertex_count = 0;
    a380x_efb_draw();
    CHECK(vertex_count == 0);
    devices[1].bound = 0;
    a380x_efb_update(0.05f);
    vertex_count = 0;
    a380x_efb_draw();
    CHECK(a380x_efb_atlas_needed() && vertex_count > 20);
    press("a380x/xp12/efb/first_officer/popup");
    CHECK(devices[1].popup == 1 && devices[0].popup == 0);
    web_live[0] = web_live[1] = 0;
}

/* A part of the plugin outside a380x_efb.c: its object in the frame, its actions, its messages */
static int part_value;
static void part_json(A380XEfbJson *j, int tablet) { a380x_efbj_int(j, "value", part_value); a380x_efbj_int(j, "tablet", tablet); }
static int part_action(int tablet, const A380XEfbAction *a)
{
    if (a->argc != 2 || strcmp(a->arg[0], "set")) return 0;
    if (!strcmp(a->arg[1], "9")) { a380x_efb_tell(A380X_EFB_REFUSAL, "Nine is taken"); return 1; }
    part_value = 100 * tablet + atoi(a->arg[1]);
    a380x_efb_tell(A380X_EFB_STATUS, "Set");
    return 1;
}
static int part_long;
static void long_json(A380XEfbJson *j, int tablet)
{
    (void)tablet;
    a380x_efbj_array(j, "list");
    for (int i = 0; i < part_long; ++i) a380x_efbj_string(j, NULL, "a line of thirty characters...");
    a380x_efbj_end(j, ']');
}
static void test_parts(void)
{
    static const A380XEfbPart part = {"demo", part_json, part_action}, other = {"demo", part_json, NULL};
    static char json[65536];
    unsigned serial, notes, rejected;
    CHECK(a380x_efb_add_part(&part) && a380x_efb_add_part(&part) && !a380x_efb_add_part(&other));   /* a key belongs to one part */
    serial = a380x_efb_change_serial();
    a380x_efb_web_action(1, "900001 demo set 7");
    CHECK(part_value == 107 && a380x_efb_change_serial() != serial);
    CHECK(a380x_efb_frame_json(1, json, sizeof(json)) > 0 && strstr(json, "\"demo\":{\"value\":107,\"tablet\":1}"));
    notes = note_serial;
    a380x_efb_web_action(0, "900002 demo set 9");
    CHECK(part_value == 107 && note_serial == notes + 1 && !strcmp(status_message, "Nine is taken"));
    rejected = efb_actions_rejected;
    a380x_efb_web_action(0, "900003 demo what");
    CHECK(efb_actions_rejected == rejected + 1);
    serial = a380x_efb_change_serial();
    a380x_efb_touch();
    CHECK(a380x_efb_change_serial() != serial);
    {   /* a part that writes more than a frame holds: the frame goes out without the parts, and with them when it is short again */
        static const A380XEfbPart long_part = {"long", long_json, NULL};
        const int had = efb_part_count;
        CHECK(a380x_efb_add_part(&long_part));
        part_long = 3; CHECK(a380x_efb_frame_json(0, json, sizeof(json)) > 0 && strstr(json, "\"long\":{") && strstr(json, "\"demo\":{") && json_ok(json));
        part_long = 3000; CHECK(a380x_efb_frame_json(0, json, sizeof(json)) > 0 && !strstr(json, "\"long\":{") && !strstr(json, "\"demo\":{") && strstr(json, "\"store\":{") && json_ok(json));
        part_long = 3; CHECK(a380x_efb_frame_json(0, json, sizeof(json)) > 0 && strstr(json, "\"long\":{") && json_ok(json));
        efb_part_count = had;
    }
    --efb_part_count;
}

static void test_presets(void)
{
    MockData *network, *done, *active;
    aircraft_parked();
    memset(slide_armed, 0, sizeof(slide_armed));
    web(0, "fp preset 3");                         /* no network: only presets 1, 2, 4 exist */
    CHECK(strstr(status_message, "needs the native A380 electrical network"));
    web(0, "fp preset 4");
    CHECK(a380x_efb_slides_armed(slide_armed) == 16);
    web(0, "fp preset 1");
    CHECK(a380x_efb_slides_armed(slide_armed) == 0);
    network = foreign("a380x/xp12/elec/network_active"); network->value = 1;
    done = foreign("a380x/xp12/elec/preset/done"); done->value = 2;
    active = foreign("a380x/xp12/elec/preset/active"); active->value = 0;
    a380x_efb_update(0.1f);
    door_set(4, 1);
    active->value = 3;
    a380x_efb_update(0.1f);                     /* still running: nothing yet */
    CHECK(a380x_efb_slides_armed(slide_armed) == 0);
    active->value = 0; done->value = 3;
    a380x_efb_update(0.1f);                     /* Ready for pushback complete: closed doors armed */
    CHECK(a380x_efb_slides_armed(slide_armed) == 15 && !slide_armed[4]);
    CHECK(frame_has("\"presets\":{\"active\":0,"));
    done->value = 2;
    a380x_efb_update(0.1f);                     /* Turnaround complete: disarmed */
    CHECK(a380x_efb_slides_armed(slide_armed) == 0);
    CHECK(!a380x_efb_turnaround()); turn.t.phase = TA_WAIT; CHECK(a380x_efb_turnaround());      /* the later presets wait for its end */
    turn.t.phase = TA_ENDED; CHECK(!a380x_efb_turnaround()); turn.t.phase = TA_OFF;
    network->value = 0;
    door_set(4, 0);
    {   /* Ground > Services: the ram air turbine goes back into its bay while the aircraft stands */
        MockData *state, *can;
        int calls = 0;
        XPLMCreateCommand("a380x/xp12/elec/rat_stow", "");
        CHECK(frame_has("\"rat\":0"));              /* no turbine, no button */
        state = foreign("a380x/xp12/elec/rat/state"); can = foreign("a380x/xp12/elec/rat/can_stow");
        state->value = 2; can->value = 0;
        CHECK(frame_has("\"rat\":2"));
        web(0, "service rat");
        CHECK(command("a380x/xp12/elec/rat_stow")->calls == calls && strstr(status_message, "while the aircraft stands"));
        can->value = 1;
        web(0, "service rat");
        CHECK(command("a380x/xp12/elec/rat_stow")->calls == calls + 1);
        state->value = can->value = 0;
        web(0, "service rat");
        CHECK(command("a380x/xp12/elec/rat_stow")->calls == calls + 1);
    }
}

/* Home > ADIRS > Quick align: refused (with the reason) unless the native ADIRS reports a stopped
 * aircraft with IRs aligning in NAV; then a380x/xp12/adirs/align_now and the aligned IRs named. */
static MockData *adirs_aligning[3], *adirs_status;
static int mock_align_now(XPLMCommandRef c, XPLMCommandPhase phase, void *refcon)
{
    int i;
    (void)c; (void)refcon;
    if (phase != xplm_CommandBegin) return 1;
    for (i = 0; i < 3; ++i) adirs_aligning[i]->value = 0;
    adirs_status->value = 6;
    return 1;
}
static void test_adirs_quick_align(void)
{
    char name[64];
    MockCommand *align;
    int i;
    web(0, "adirsalign");
    CHECK(strstr(status_message, "Cannot align: ADIRS unavailable"));
    CHECK(tablet_frame(0) > 0 && json_ok(frame) && strstr(frame, "\"adirs\":{\"status\":null,\"ir\":[[null,null,null,null,null,null],"));
    adirs_status = foreign("a380x/xp12/adirs/quick_align_status");
    for (i = 0; i < 3; ++i) {
        snprintf(name, sizeof(name), "a380x/xp12/adirs/ir%d_mode", i + 1); foreign(name)->value = 1;
        snprintf(name, sizeof(name), "a380x/xp12/adirs/ir%d_aligning", i + 1); adirs_aligning[i] = foreign(name);
        adirs_aligning[i]->value = 1;
        snprintf(name, sizeof(name), "a380x/xp12/adirs/ir%d_alignment_remaining", i + 1); foreign(name)->value = 300.4;
    }
    align = XPLMCreateCommand("a380x/xp12/adirs/align_now", "");
    XPLMRegisterCommandHandler(align, mock_align_now, 1, NULL);
    adirs_status->value = 1;
    ((MockData *)refs.ground_speed)->value = 4.2;
    web(0, "adirsalign");
    CHECK(align->calls == 0 && strstr(status_message, "Cannot align: the aircraft is moving (4 kt)"));
    CHECK(tablet_frame(0) > 0 && json_ok(frame) && strstr(frame, "\"adirs\":{\"status\":1,\"ir\":[[1,1,301,null,null,null],"));
    adirs_status->value = 4;
    web(0, "adirsalign");
    CHECK(align->calls == 0 && strstr(status_message, "set the IR 1, 2 and 3 selectors to NAV"));
    adirs_status->value = 0;
    ((MockData *)refs.ground_speed)->value = 0;
    web(0, "adirsalign");
    CHECK(align->calls == 1 && strstr(status_message, "Quick align: IR 1, 2, 3 aligned in NAV"));
    web(0, "adirsalign");
    CHECK(align->calls == 1 && strstr(status_message, "The IRs in NAV are already aligned"));
    XPLMUnregisterCommandHandler(align, mock_align_now, 1, NULL);
}

/* ---- FlyByWire's page (a380x_efb_flypad.inc) ---------------------------------------------------- */
#define NEAR(a, b, d) (fabs((double)(a) - (double)(b)) <= (d))
static double fuel_on_board(void)
{
    double kg = 0.0;
    int i;
    for (i = 0; i < 9; ++i) kg += dref("sim/flightmodel/weight/m_fuel")->floats[i];
    return kg;
}
static void fly(double seconds)   /* the flight loop, with the totals X-Plane keeps itself */
{
    int i, steps = (int)ceil(seconds * 20.0 - 1e-6);
    for (i = 0; i < steps; ++i) {
        dref("sim/flightmodel/weight/m_fuel_total")->value = fuel_on_board();
        dref("sim/time/total_flight_time_sec")->value += 0.05;
        mock_doors(0.05);
        stand_step(0.05);
        a380x_efb_update(0.05f);
    }
}
static void engines_run(int on) { int i; for (i = 0; i < 4; ++i) dref("sim/flightmodel2/engines/engine_is_burning_fuel")->ints[i] = on; }
static void page_ready(void)
{
    aircraft_parked();
    dref("sim/time/paused")->value = 0;
    dref("sim/time/sim_speed")->value = 1;
    dref("sim/aircraft/weight/acf_m_empty")->value = 276800;
    a380x_efb_plane_loaded();
    fly(1.5);
}

static void test_page_cabin(void)
{
    MockData *payload = refs.payload;
    char action[64];
    double pax_kg, hold[3], before;
    int cabin[7], i, people;
    page_ready();
    web(0, "store CONFIG_BOARDING_RATE=INSTANT");
    web(0, "fp paxkg 84"); web(0, "fp bagkg 20");
    web(0, "seat 0 3"); web(0, "hold 0 1000.5");
    CHECK(payload->value == 0 && frame_has("\"des\":[3,0,") && frame_has("\"cargoDes\":[1000.50,0.00,0.00]"));
    web(0, "fp board 1");
    CHECK(NEAR(payload->value, 2 * 84 + 1000.5, 0.1) && frame_has("\"act\":[3,0,") && frame_has("\"boarding\":false"));
    CHECK(a380x_efb_payload_split(cabin, &pax_kg, hold) == 1 && cabin[0] == 2 && pax_kg == 84 && NEAR(hold[0], 1000.5, 0.01));
    /* Real: one passenger per open boarding door, a step every 5 s; nobody moves while X-Plane is paused */
    web(0, "store CONFIG_BOARDING_RATE=REAL");
    web(0, "seat 1 1023"); web(0, "fp board 1");
    before = payload->value;
    dref("sim/time/paused")->value = 1;
    fly(6.0);
    CHECK(payload->value == before);
    dref("sim/time/paused")->value = 0;
    fly(5.1);
    CHECK(NEAR(payload->value, before + 84, 0.1));
    door_set(0, 1); door_set(2, 1); door_set(10, 1);
    fly(5.0);
    CHECK(NEAR(payload->value, before + 4 * 84, 0.1));
    web(0, "seat 2 1");                                   /* the plan cannot change while people are boarding */
    CHECK(frame_has("\"des\":[3,1023,0,"));
    dref("sim/flightmodel2/engines/engine_is_burning_fuel")->ints[1] = 1;
    fly(0.1);
    CHECK(!fp_cabin.boarding && strstr(status_message, "Boarding stopped"));
    web(0, "fp board 1");
    CHECK(!fp_cabin.boarding && strstr(status_message, "engines off") && frame_has("\"refused\":true"));
    /* "Instant" also with running engines and in flight */
    web(0, "store CONFIG_BOARDING_RATE=INSTANT");
    engines_run(1); dref("sim/flightmodel/failures/onground_any")->value = 0;
    web(0, "fp board 1");
    CHECK(NEAR(payload->value, 12 * 84 + 1000.5, 0.1));
    aircraft_parked();                                    /* X-Plane's payload is 0 now: its own window emptied the cabin */
    fly(0.1);
    CHECK(a380x_efb_payload_split(cabin, &pax_kg, hold) == 0 && frame_has("\"act\":[0,0,") && frame_has("\"des\":[0,0,"));
    payload->value = 200 * 104 + 500;
    fly(0.1);
    a380x_efb_payload_split(cabin, &pax_kg, hold);
    for (people = i = 0; i < 7; ++i) people += cabin[i];
    CHECK(people >= 200 && people <= 205 && NEAR(people * 84 + hold[0] + hold[1] + hold[2], 21300, 1.0));
    /* more than X-Plane carries: said once */
    for (i = 0; i < FP_STATIONS; ++i) { snprintf(action, sizeof(action), "seat %d %llu", i, (unsigned long long)fp_station_mask(i)); web(0, action); }
    web(0, "fp paxkg 200"); web(0, "hold 0 28577"); web(0, "fp board 1");
    CHECK(payload->value == MAX_PAYLOAD_KG && strstr(status_message, "kg of payload at most"));
    {
        char want[96];
        snprintf(want, sizeof(want), "X-Plane carries %.0f kg of payload at most: %.0f kg stay", (double)MAX_PAYLOAD_KG, fp_payload_kg(&fp_cabin) - MAX_PAYLOAD_KG);
        CHECK(strstr(status_message, want) != NULL);
    }
    web(0, "fp paxkg 84");
    CHECK(payload->value < MAX_PAYLOAD_KG);
    for (i = 0; i < FP_STATIONS; ++i) { snprintf(action, sizeof(action), "seat %d 0", i); web(0, action); }
    web(0, "hold 0 0"); web(0, "hold 1 0"); web(0, "hold 2 0"); web(0, "fp board 1");
    CHECK(payload->value == 0);
    for (i = 0; i < 20; ++i) door_set(i, 0);
}

static void test_page_fuel(void)
{
    double was;
    page_ready();
    web(0, "store REFUEL_RATE_SETTING=2"); web(0, "fp fuel 120000"); web(0, "fp refuel 1");
    CHECK(NEAR(fuel_on_board(), 120000, 1) && !refuel_active);
    web(0, "fp fuel 900000");
    CHECK(fuel_target_kg <= MAX_FUEL_KG);
    web(0, "store REFUEL_RATE_SETTING=0"); web(0, "fp fuel 120300"); web(0, "fp refuel 1");
    fly(0.05);
    CHECK(a380x_efb_refuelling() == 1 && frame_has("\"refuelling\":true"));
    fly(1.95);
    CHECK(NEAR(fuel_on_board(), 120000 + 2 * 48.625, 3));
    was = fuel_on_board();
    dref("sim/time/paused")->value = 1; fly(2.0);
    CHECK(fuel_on_board() == was && refuel_active);
    dref("sim/time/paused")->value = 0; fly(6.0);
    CHECK(NEAR(fuel_on_board(), 120300, 1) && !refuel_active && a380x_efb_refuelling() == 0 && strstr(status_message, "Refuel complete: 120300 kg"));
    metric_units = 0;
    CHECK(!strcmp(efb_mass(120300), "265216 lb"));
    metric_units = 1;
    web(0, "store REFUEL_RATE_SETTING=1"); web(0, "fp fuel 100000"); web(0, "fp refuel 1"); fly(1.0);
    CHECK(a380x_efb_refuelling() == -1 && NEAR(fuel_on_board(), 120300 - 243.1, 15));
    web(0, "fp refuel 0"); was = fuel_on_board(); fly(1.0);
    CHECK(!refuel_active && fuel_on_board() == was);
    engines_run(1);
    web(0, "fp refuel 1");
    CHECK(!refuel_active && strstr(status_message, "Refuelling needs"));
    web(0, "store REFUEL_RATE_SETTING=2"); dref("sim/flightmodel/failures/onground_any")->value = 0;
    web(0, "fp refuel 1");
    CHECK(NEAR(fuel_on_board(), 100000, 1));
    engines_run(0);
}

static double ground(const char *which, int service)      /* as A380XGround reads it */
{
    float v[GS_SERVICES];
    MockData *d = data_named(!strcmp(which, "in") ? "a380x/xp12/ground/in" : "a380x/xp12/ground/out");
    return d->read_floats && d->read_floats(d->refcon, v, 0, GS_SERVICES) == GS_SERVICES ? v[service] : NAN;
}
static void test_page_ground(void)
{
    int calls, truck;
    page_ready();
    dref("sim/cockpit2/electrical/GPU_generator_on")->value = 0; fly(60.0);
    /* the jet bridges: X-Plane tells nothing about them, and without its airport data nobody knows whether one comes: called, and no door opens by itself */
    calls = command("sim/ground_ops/jetway")->calls;
    web(0, "fp svcjet 1"); fly(0.1);
    CHECK(command("sim/ground_ops/jetway")->calls == calls + 1 && frame_has("\"svc\":[1,0,0,0,0,0,0,0,0]"));
    fly(100.0);
    CHECK(frame_has("\"svc\":[1,0,0,0,0,0,0,0,0]") && efb_door_ratio(0) == 0.0f && frame_has("\"stage\":5") && frame_has("open the doors yourself"));
    web(0, "fp dooropen 0"); fly(0.5);
    CHECK(efb_door_ratio(0) == 1.0f);
    web(0, "fp svcstairs 1");                             /* both stand at M1L */
    CHECK(frame_has("\"svc\":[1,0,") && strstr(status_message, "detach it first"));
    web(1, "fp svcjet 1"); fly(0.5);                      /* both tablets may ask for the same */
    CHECK(command("sim/ground_ops/jetway")->calls == calls + 1);
    web(0, "fp svcjet 0"); fly(0.5);
    CHECK(command("sim/ground_ops/jetway")->calls == calls + 2 && efb_door_ratio(0) == 0.0f && frame_has("\"svc\":[3,0,"));
    fly(65.0);
    CHECK(frame_has("\"svc\":[0,0,0,0,0,0,0,0,0]"));
    /* our own vehicles, never X-Plane's; the cargo doors open before the loaders come, the cabin doors when the trucks stand */
    truck = command("sim/ground_ops/service_plane")->calls;
    web(0, "fp svcbags 1"); web(0, "fp svccater 1");
    web(0, "slide M5R 1");
    fly(1.0);
    CHECK(efb_door_ratio(17) == 1.0f && efb_door_ratio(18) == 1.0f && efb_door_ratio(19) == 1.0f && efb_door_ratio(9) == 0.0f);
    CHECK(ground("in", GS_BAGS) > 0 && ground("in", GS_BAGS) < 0.1 && ground("out", GS_BAGS) == 0 && ground("in", GS_STAIRS) == 0);
    fly(60.0);
    CHECK(command("sim/ground_ops/service_plane")->calls == truck && ground("in", GS_BAGS) == 1 && ground("in", GS_CATER) == 1);
    CHECK(efb_door_ratio(17) == 1.0f && efb_door_ratio(9) == 1.0f && efb_door_ratio(3) == 1.0f && efb_door_ratio(11) == 1.0f && !slide_armed[9]);   /* its slide was disarmed first */
    web(0, "fp svcbags 0"); fly(1.0);
    CHECK(efb_door_ratio(17) == 1.0f && ground("out", GS_BAGS) > 0);                    /* the loaders leave before their doors close */
    web(0, "fp svcbags 1"); fly(5.0);
    CHECK(ground("out", GS_BAGS) == 0 && ground("in", GS_BAGS) == 1);
    dref("sim/cockpit2/gauges/indicators/ground_speed_kt")->value = 6;
    fly(0.1);
    CHECK(efb_door_ratio(17) == 0.0f && efb_door_ratio(9) == 0.0f);                      /* the aircraft moves: all leave */
    dref("sim/cockpit2/gauges/indicators/ground_speed_kt")->value = 0;
    fly(1.0);
    CHECK(efb_door_ratio(17) == 0.0f && ground("out", GS_BAGS) > 0);                    /* it stands again: the leaving loaders open nothing */
    fly(60.0);
    /* called back while the trucks are far away: the doors wait for them */
    web(0, "fp svccater 1"); fly(40.0); CHECK(efb_door_ratio(9) == 1.0f);
    web(0, "fp svccater 0"); fly(30.0); CHECK(efb_door_ratio(9) == 0.0f);
    web(0, "fp svccater 1"); fly(0.5); CHECK(efb_door_ratio(9) == 0.0f && ground("out", GS_CATER) > 0);
    fly(60.0); CHECK(efb_door_ratio(9) == 1.0f && ground("out", GS_CATER) == 0);
    web(0, "fp svccater 0"); fly(60.0);
    /* EMERGENCY OPS on: a service does not open a door whose slide would deploy */
    web(0, "slide M1L 1"); web(0, "emerops 1"); web(0, "fp svcstairs 1"); fly(60.0);
    CHECK(efb_door_ratio(0) == 0.0f && slide_armed[0] && strstr(status_message, "the door stays closed"));
    web(0, "emerops 0"); web(0, "fp svcstairs 0"); web(0, "slide M1L 0"); fly(60.0);
    /* the next flight begins as after loading the aircraft: slides disarmed, EMERGENCY OPS off */
    web(0, "slide M1L 1"); web(0, "slide U1L 1"); web(0, "emerops 1");
    a380x_efb_plane_loaded();
    CHECK(!slide_armed[0] && !slide_armed[10] && !emergency_ops);
    /* the fuel truck leaves: refuelling stops */
    web(0, "store REFUEL_RATE_SETTING=0"); web(0, "fp svcfuel 1"); web(0, "fp fuel 171000"); web(0, "fp refuel 1"); fly(0.1);
    CHECK(refuel_active);
    web(0, "fp svcfuel 0");
    CHECK(!refuel_active && strstr(status_message, "the fuel truck leaves"));
    fly(60.0);
    /* doors by the state they shall have */
    web(0, "slide U1L 1");
    web(0, "fp dooropen 10"); web(1, "fp dooropen 10");
    CHECK(efb_door_ratio(10) == 1.0f && !slide_armed[10] && strstr(status_message, "U1L slide disarmed"));
    web(0, "fp doorclose 10"); web(1, "fp doorclose 10");
    CHECK(efb_door_ratio(10) == 0.0f);
    calls = (int)efb_actions_rejected;
    web(0, "fp dooropen 20"); web(0, "fp nonsense 1"); web(0, "fp fuel -5"); web(0, "fp fuel 1e5");
    CHECK((int)efb_actions_rejected == calls + 4);
    dref("sim/flightmodel/failures/onground_any")->value = 0;
    web(0, "fp dooropen 10");
    CHECK(efb_door_ratio(10) == 0.0f && strstr(status_message, "ground-only"));
    web(0, "fp svcjet 1"); fly(0.1);
    CHECK(frame_has("\"svc\":[0,0,0,0,0,0,0,0,0]") && strstr(status_message, "parked on the ground"));
    dref("sim/flightmodel/failures/onground_any")->value = 1;
    /* beacon on: the stand is cleared, only power and air stay */
    web(0, "fp svcstairs 1"); web(0, "fp svcasu 1"); fly(40.0);
    CHECK(frame_has("\"svc\":[0,2,0,0,0,0,2,0,0]") && efb_door_ratio(2) == 1.0f && dref("sim/cockpit2/bleedair/actuators/gpu_bleed")->value == 1);
    dref("sim/cockpit2/switches/beacon_on")->value = 1; fly(1.0);
    CHECK(frame_has("\"svc\":[0,3,0,0,0,0,2,0,0]") && efb_door_ratio(0) == 0.0f && efb_door_ratio(2) == 0.0f);
    dref("sim/cockpit2/switches/beacon_on")->value = 0; fly(50.0);
    web(0, "fp svcasu 0"); fly(30.0);
    CHECK(dref("sim/cockpit2/bleedair/actuators/gpu_bleed")->value == 0);
    /* chocks and cones */
    data_named("sim/flightmodel2/gear/is_chocked")->ints[1] = 1; fly(0.1);
    CHECK(ground("in", GS_CHOCKS) == 1);
    data_named("sim/flightmodel2/gear/is_chocked")->ints[1] = 0; fly(0.1);
    CHECK(ground("in", GS_CHOCKS) == 0);
    /* ground power: the carts come first, then it is plugged in; by a preset they stand there at once */
    calls = command("sim/ground_ops/toggle_gpu_request")->calls;
    web(0, "service gpu");
    CHECK(frame_has("\"svc\":[0,0,0,0,0,1,0,0,0]") && command("sim/ground_ops/toggle_gpu_request")->calls == calls);
    fly(25.0);
    CHECK(command("sim/ground_ops/toggle_gpu_request")->calls == calls + 1 && frame_has("\"svc\":[0,0,0,0,0,2,0,0,0]"));
    dref("sim/cockpit2/electrical/GPU_generator_on")->value = 1; fly(1.0);
    web(0, "service gpu");
    CHECK(command("sim/ground_ops/toggle_gpu_request")->calls == calls + 2 && frame_has("\"svc\":[0,0,0,0,0,3,0,0,0]"));
    dref("sim/cockpit2/electrical/GPU_generator_on")->value = 0; fly(30.0);
    CHECK(ground("in", GS_GPU) == 0);
    dref("sim/cockpit2/electrical/GPU_generator_on")->value = 1; fly(0.1);
    CHECK(ground("in", GS_GPU) == 1 && command("sim/ground_ops/toggle_gpu_request")->calls == calls + 2);
    dref("sim/cockpit2/electrical/GPU_generator_on")->value = 0; fly(0.1);
    CHECK(frame_has("\"svc\":[0,0,0,0,0,3,0,0,0]"));
    fly(30.0);
}

static double published(const char *name) { XPLMDataRef ref = XPLMFindDataRef(name); return ref ? fp_value(ref) : NAN; }
/* The jet bridges with the tablet's own doors, slides, stairs, tug and passengers; a380x_jetway.inc alone: test_part_jetway_adapter.c */
static double upper(const char *name)
{
    char full[80];
    MockData *d;
    snprintf(full, sizeof(full), "a380x/xp12/ground/upper/%s", name); d = data_named(full);
    return d->read_float ? (double)d->read_float(d->refcon) : d->read_int ? d->read_int(d->refcon) : NAN;
}
static void test_jet_bridges(void)
{
    MockCommand *toggle = command("sim/ground_ops/jetway"), *dock, *undock;
    MockData *beacon = dref("sim/cockpit2/switches/beacon_on"), *lat = dref("sim/flightmodel/position/latitude");
    char seats[24];
    int calls, i;
    mock_door_travel = 1;
    /* X-Plane alone, a bridge at each lower door, ours at the upper deck */
    page_ready();
    dref("sim/cockpit2/electrical/GPU_generator_on")->value = 0;
    stand_make(STAND_TWO_BRIDGES, 0, 1); fly(10.0);
    CHECK(frame_has("\"jet\":{\"by\":2,\"stage\":0,\"door\":[1,1,1],\"none\":0,\"text\":\"\",\"upper\":1,\"samfix\":0}"));
    web(0, "slides arm"); web(0, "slide M1L 1"); web(0, "slide M2L 1"); web(0, "slide U1L 1");
    CHECK(slide_armed[0] && slide_armed[2] && slide_armed[10]);
    calls = toggle->calls;
    web(0, "jet call"); fly(0.1);
    CHECK(toggle->calls == calls + 1 && frame_has("\"stage\":5,\"door\":[5,5,") && !slide_armed[0] && !slide_armed[2] && !slide_armed[10]);
    fly(20.0);
    CHECK(efb_door_ratio(0) == 0.0f && efb_door_ratio(2) == 0.0f && efb_door_ratio(10) == 0.0f && upper("show") == 1.0 && upper("lamps") == 1.0);
    web(1, "fp svcstairs 1");
    CHECK(fp_service_stage(&fp_services, GS_STAIRS) == FP_SVC_AWAY && strstr(status_message, "detach it first"));
    fly(100.0);
    CHECK(efb_door_ratio(0) == 1.0f && efb_door_ratio(2) == 1.0f && efb_door_ratio(10) == 1.0f && upper("way") == 2.0 && upper("canopy") == 1.0 && upper("lamps") == 0.0);
    CHECK(fp_boarding_doors() == (1u << 0 | 1u << 1 | 1u << 4) && frame_has("\"door\":[5,5,3]"));                      /* both decks board */
    web(0, "store CONFIG_BOARDING_RATE=REAL"); for (i = 0; i < 16; ++i) { snprintf(seats, sizeof(seats), "seat %d 1023", i); web(0, seats); }
    web(0, "fp board 1"); fly(5.1);
    CHECK(fp_pax(fp_cabin.seat) == 3);
    web(0, "fp board 0");
    web(1, "jet send"); fly(2.0);
    CHECK(toggle->calls == calls + 1 && efb_door_ratio(0) < 1.0f && frame_has("\"stage\":4,\"door\":["));                /* the doors first */
    web(0, "fp svcstairs 1");                             /* nothing to detach any more, only to wait for */
    CHECK(!fp_services.on[GS_STAIRS] && strstr(status_message, "still leaving") && !strstr(status_message, "detach it first"));
    fly(70.0);
    CHECK(toggle->calls == calls + 2 && efb_door_ratio(0) == 0.0f && efb_door_ratio(10) == 0.0f && upper("way") == 0.0);
    fly(60.0);
    CHECK(frame_has("\"stage\":0,\"door\":[1,1,1]") && fp_service_stage(&fp_services, GS_JETWAY) == FP_SVC_AWAY);
    /* the commands of a key or a button do the same, and the switch is one setting for both tablets */
    press("a380x/xp12/jetway/upper_deck_toggle"); fly(0.5);
    CHECK(!strcmp(a380x_efb_setting("CONFIG_A380X_UPPER_BRIDGE", ""), "0") && frame_has("\"door\":[1,1,0]") && frame_has("\"upper\":0") && upper("show") == 0.0);
    press("a380x/xp12/jetway/call_or_send"); fly(90.0);
    CHECK(toggle->calls == calls + 3 && efb_door_ratio(0) == 1.0f && efb_door_ratio(2) == 1.0f && efb_door_ratio(10) == 0.0f);
    press("a380x/xp12/jetway/call_or_send"); fly(80.0);
    CHECK(toggle->calls == calls + 4 && efb_door_ratio(0) == 0.0f && fp_service_stage(&fp_services, GS_JETWAY) == FP_SVC_AWAY);
    web(1, "jet upper 1"); fly(2.0);
    CHECK(!strcmp(a380x_efb_setting("CONFIG_A380X_UPPER_BRIDGE", ""), "1") && frame_has("\"door\":[1,1,1]"));
    i = (int)efb_actions_rejected;
    web(0, "jet"); web(0, "jet fly"); web(0, "jet upper"); web(0, "jet upper 2"); web(0, "jet call 1");
    CHECK((int)efb_actions_rejected == i + 5 && toggle->calls == calls + 4);
    web(0, "jet samfix");
    CHECK(strstr(status_message, "needs no correction"));

    /* openSAM: it moves them, X-Plane's toggle is never pressed, and every door waits for its own bridge */
    stand_make(STAND_TWO_BRIDGES, 2, 1); dock = command("openSAM/dock_jwy"); undock = command("openSAM/undock_jwy");
    beacon->value = 1; fly(10.0);
    CHECK(frame_has("\"by\":1") && frame_has("\"samfix\":1"));
    calls = toggle->calls;
    web(0, "fp svcjet 1"); fly(5.0);
    CHECK(!dock->calls && frame_has("\"stage\":1") && frame_has("Beacon off first") && frame_has("\"svc\":[1,"));
    beacon->value = 0; fly(9.0);
    CHECK(!dock->calls);
    fly(15.0);
    CHECK(dock->calls == 1 && frame_has("\"stage\":2,\"door\":[2,2,"));
    fly(25.0);
    CHECK(stand.os.docked[0] && stand.os.docked[1] && efb_door_ratio(0) > 0.0f && efb_door_ratio(2) > 0.0f);
    fly(45.0);
    CHECK(frame_has("\"stage\":3,\"door\":[3,3,3]") && frame_has("\"svc\":[2,") && fp_boarding_doors() == (1u << 0 | 1u << 1 | 1u << 4));
    /* the tug: it takes the aircraft only when the doors are shut and the bridges are away */
    web(0, "fp pushsys 1"); web(0, "fp pushstate 0"); fly(5.0);
    CHECK(fp_push.stage == 1 && frame_has("\"stage\":4") && !undock->calls);
    fly(35.0);
    CHECK(fp_push.stage == 1 && ground("in", GS_TUG) == 1.0 && frame_has("\"stage\":4") && undock->calls == 1);
    fly(40.0);
    CHECK(fp_push.stage == 2 && !stand.os.docked[0] && efb_door_ratio(0) == 0.0f && efb_door_ratio(10) == 0.0f && frame_has("\"stage\":0"));
    web(0, "fp svcjet 1"); fly(0.5);
    CHECK(dock->calls == 1 && strstr(status_message, "tug is here"));
    web(0, "fp pushstate 3"); web(0, "fp pushsys 0"); fly(40.0);
    /* beside bridges it comes from the right: not before the baggage trains have left there */
    web(0, "fp svcbags 1"); fly(60.0);
    web(0, "fp pushsys 1"); web(0, "fp pushstate 0"); fly(30.0);
    CHECK(fp_push.stage == 1 && ground("in", GS_BAGS) > 0.0 && ground("in", GS_TUG) == 0.0);
    fly(60.0);
    CHECK(fp_push.stage == 2 && ground("in", GS_BAGS) == 0.0);
    web(0, "fp pushstate 3"); web(0, "fp pushsys 0"); fly(40.0);
    jetway.room.no_stairs = 1; web(0, "fp svcstairs 1");
    CHECK(!fp_services.on[GS_STAIRS] && strstr(status_message, "No room for the stairs"));
    jetway.room.no_stairs = 0; web(0, "fp svcstairs 1");
    CHECK(fp_services.on[GS_STAIRS]);
    web(0, "fp svcstairs 0"); fly(50.0);
    /* EMERGENCY OPS: the slides stay armed, the doors shut */
    web(0, "slide M1L 1"); web(0, "slide M2L 1"); web(0, "slide U1L 1"); web(0, "emerops 1");
    web(0, "jet call"); fly(100.0);
    CHECK(dock->calls == 2 && slide_armed[0] && slide_armed[2] && slide_armed[10] && efb_door_ratio(0) == 0.0f && efb_door_ratio(10) == 0.0f && frame_has("EMERGENCY OPS is on"));
    web(0, "emerops 0"); web(0, "jet send"); fly(80.0);
    CHECK(undock->calls == 2 && frame_has("\"stage\":0"));
    /* the aircraft rolls while they are at the doors */
    web(0, "jet call"); fly(100.0);
    CHECK(efb_door_ratio(0) == 1.0f && efb_door_ratio(10) == 1.0f);
    lat->value += 3.0 / STAND_M; fly(0.5);
    CHECK(upper("show") == 0.0 && frame_has("The aircraft moved"));
    fly(9.0);
    CHECK(efb_door_ratio(0) == 0.0f && efb_door_ratio(2) == 0.0f && efb_door_ratio(10) == 0.0f && stand.os.state == OS_UNDOCKING);
    lat->value -= 3.0 / STAND_M; fly(50.0);
    /* its list: corrected once, on the pilot's press; the old one stays beside it */
    web(1, "jet samfix"); fly(0.5);
    CHECK(frame_has("\"samfix\":2") && strstr(status_message, "load the aircraft again"));
    {
        char path[1200];
        snprintf(path, sizeof(path), "%.900s/openSAM/planes.cfg.before-A380X", stand.folder);
        CHECK(!access(path, R_OK));
    }
    a380x_efb_plane_loaded(); fly(20.0);
    CHECK(frame_has("\"samfix\":2"));                                      /* a new flight: openSAM still has the old list */
    a380x_efb_plane_loaded(); a380x_efb_aircraft_loaded(); fly(20.0);
    CHECK(frame_has("\"samfix\":0") && frame_has("\"door\":[1,1,1]"));
    CHECK(toggle->calls == calls);

    /* nothing at the stand, no A380XGround, its textures not found: said in one sentence */
    stand_make(STAND_NO_BRIDGE, 1, 1); fly(20.0);
    CHECK(frame_has("\"door\":[0,0,0],\"none\":0,\"text\":\"No jet bridge at this stand\""));
    stand_make(STAND_TWO_BRIDGES, 1, -1); fly(20.0);
    CHECK(frame_has("\"door\":[1,1,0],\"none\":0,\"text\":\"No upper deck bridge: the ground equipment plugin is not running\""));
    stand_make(STAND_TWO_BRIDGES, 1, 2); fly(20.0);
    CHECK(frame_has("\"door\":[1,1,0],\"none\":0,\"text\":\"No upper deck bridge: X-Plane's jetway textures were not found\""));
    web(0, "jet call"); fly(90.0);
    CHECK(efb_door_ratio(0) == 1.0f && efb_door_ratio(2) == 1.0f && efb_door_ratio(10) == 0.0f && frame_has("\"stage\":3,\"door\":[3,3,0]"));
    web(0, "jet send"); fly(80.0);
    stand_make(STAND_NO_DATA, 0, -1); fly(5.0);
    mock_door_travel = 0;
}
static void test_page_push(void)
{
    MockData *vx = dref("sim/flightmodel/position/local_vx"), *vz = dref("sim/flightmodel/position/local_vz");
    page_ready();
    dref("sim/cockpit2/electrical/GPU_generator_on")->value = 0; fly(30.0);
    a380x_efb_set_web_host(&host);
    web_live[0] = web_live[1] = 1;
    dref("sim/flightmodel/position/psi")->value = 0;
    web(0, "fp pushstate 0");
    CHECK(fp_push.stage == 0 && strstr(status_message, "pushback system on first"));
    dref("sim/aircraft/overflow/pushback_attached")->value = 1;
    web(0, "fp pushsys 1");
    CHECK(!fp_push.enabled && strstr(status_message, "X-Plane's own pushback"));
    dref("sim/aircraft/overflow/pushback_attached")->value = 0;
    web(0, "fp pushsys 1"); web(0, "fp svcjet 1"); fly(62.0); web(0, "fp pushstate 0"); fly(0.5);
    CHECK(fp_push.stage == 1 && frame_has("\"attached\":true,\"disc\":false,\"state\":0") && frame_has("\"svc\":[3,"));
    web(0, "fp pushspd 0");                               /* not attached yet: no command */
    CHECK(fp_push.spd == 0 && published("a380x/xp12/pushback/nw_strg_disc") == 0);
    fly(12.0);
    CHECK(fp_push.stage == 1 && ground("in", GS_TUG) > 0.4 && ground("in", GS_TUG) < 0.6);
    fly(13.0);
    CHECK(ground("in", GS_TUG) == 1 && fp_push.stage == 1);      /* X-Plane does not tell when its bridges are away: they get a minute */
    fly(38.0);
    CHECK(fp_push.stage == 2 && published("a380x/xp12/pushback/nw_strg_disc") == 1 && published("a380x/xp12/pushback/steer_deg") == 0);
    /* the tablet's switch, and a brake that key B set only partly */
    CHECK(frame_has("\"parkBrake\":1"));
    web(0, "fp parkbrk 0"); fly(1.1);
    CHECK(dref("sim/flightmodel/controls/parkbrake")->value == 0 && frame_has("\"parkBrake\":0"));
    dref("sim/flightmodel/controls/parkbrake")->value = 0.3f; fly(1.1);
    CHECK(frame_has("\"parkBrake\":1") && checklist_condition_met(CHECK_PARKING_BRAKE));
    web(0, "fp parkbrk 1");
    CHECK(dref("sim/flightmodel/controls/parkbrake")->value == 1);   /* asked for: the handle all the way */
    web(0, "fp parkbrk 0"); fly(1.1);
    CHECK(dref("sim/flightmodel/controls/parkbrake")->value == 0 && frame_has("\"parkBrake\":0") && !checklist_condition_met(CHECK_PARKING_BRAKE));
    dref("sim/flightmodel/controls/parkbrake")->value = 0.3f;
    web(0, "fp pushspd 0");                               /* 0 = -100 %: back */
    fly(3.0);
    CHECK(vz->value == 0 && strstr(status_message, "Release the parking brake"));
    dref("sim/flightmodel/controls/parkbrake")->value = 1;
    web(0, "fp parkbrk 0");
    CHECK(dref("sim/flightmodel/controls/parkbrake")->value == 0);
    fly(20.0);
    CHECK(NEAR(vz->value, 4.572, 0.01) && NEAR(vx->value, 0, 0.01));   /* nose north: it rolls south, 15 ft/s */
    web(0, "fp pushhdg 150"); fly(8.0);
    CHECK(published("a380x/xp12/pushback/steer_deg") > 30 && dref("sim/flightmodel/position/Rrad")->value < -0.01);
    web_live[0] = web_live[1] = 0;                        /* nobody at the tablets any more: it stops */
    fly(12.0);
    CHECK(fp_push.spd == 0 && NEAR(hypot(vx->value, vz->value), 0, 0.02) && fp_push.stage == 2);
    web_live[0] = web_live[1] = 1;
    web(0, "fp pushspd 200"); fly(3.0);
    web(0, "fp pushstate 3");
    CHECK(fp_push.stage == 2);                            /* it stops the aircraft before it leaves */
    fly(2.0);
    CHECK(fp_push.stage == 2 && published("a380x/xp12/pushback/steer_deg") > 5 && published("a380x/xp12/pushback/steer_deg") < 20);
    fly(1.5);                                             /* the nose wheels straight first, so that nothing snaps back */
    CHECK(fp_push.stage == 3 && published("a380x/xp12/pushback/steer_deg") == 0);
    fly(3.2);
    CHECK(fp_push.stage == 0 && published("a380x/xp12/pushback/nw_strg_disc") == 0 && fp_push.enabled);
    CHECK(ground("out", GS_TUG) > 0 && ground("out", GS_TUG) < 0.3);      /* it still drives away */
    fly(25.0);
    CHECK(ground("in", GS_TUG) == 0);
    /* ground power and the air starter may stay while the tug comes; they leave before it moves or turns */
    const int power = command("sim/ground_ops/toggle_gpu_request")->calls;
    web(0, "fp svcgpu 1"); web(0, "fp svcasu 1"); fly(30.0);
    CHECK(command("sim/ground_ops/toggle_gpu_request")->calls == power + 1);
    dref("sim/cockpit2/electrical/GPU_generator_on")->value = 1; fly(0.1);
    web(0, "fp pushstate 0"); fly(26.0);
    CHECK(fp_push.stage == 2 && ground("in", GS_GPU) == 1 && ground("in", GS_ASU) == 1 && ground("out", GS_GPU) == 0);
    web(0, "fp pushhdg 150"); fly(2.0);                   /* steering alone does not cut the power, but nothing turns */
    CHECK(published("a380x/xp12/pushback/steer_deg") == 0 && ground("out", GS_GPU) == 0);
    web(0, "fp pushspd 0"); fly(1.0);
    CHECK(command("sim/ground_ops/toggle_gpu_request")->calls == power + 2 && strstr(status_message, "leave first"));
    dref("sim/cockpit2/electrical/GPU_generator_on")->value = 0;
    fly(10.0);
    CHECK(hypot(vx->value, vz->value) < 0.01 && published("a380x/xp12/pushback/steer_deg") == 0 && ground("out", GS_GPU) > 0.4);
    fly(5.0);
    CHECK(hypot(vx->value, vz->value) > 0.1 && published("a380x/xp12/pushback/steer_deg") > 5);
    web(0, "fp pushstate 3"); fly(40.0);
    CHECK(fp_push.stage == 0 && ground("in", GS_TUG) == 0 && ground("in", GS_GPU) == 0 && ground("in", GS_ASU) == 0);
    web(0, "fp pushsys 0");
    CHECK(!fp_push.enabled);
    a380x_efb_set_web_host(NULL);
    web_live[0] = web_live[1] = 0;
}

static void test_page_flight(void)
{
    MockData *paused = dref("sim/time/paused");
    page_ready();
    foreign("a380x/xp12/fms/flight_phase")->value = 3;
    foreign("a380x/xp12/fms/dist_to_dest_nm")->value = 400;
    foreign("a380x/xp12/fms/tod_dist_nm")->value = 270;
    foreign("a380x/xp12/fms/dest_efob_kg")->value = 21480;
    foreign("a380x/xp12/fms/dtg_active_nm")->value = 37.4;
    foreign("a380x/xp12/fcu/selected_fpa")->value = -3.04;
    foreign("a380x/xp12/fcu/trk_fpa")->value = 1;
    fly(3.5);
    CHECK(frame_has("\"destFob\":21500,\"wpDist\":37.4,\"fpa\":-3.0,\"trkFpa\":true,\"todArmed\":false"));
    web(0, "store PAUSE_AT_TOD=ENABLED"); web(0, "store PAUSE_AT_TOD_DISTANCE=20");
    CHECK(frame_has("\"todArmed\":true"));
    data_named("a380x/xp12/fms/tod_dist_nm")->value = 21;
    fly(0.2);
    CHECK(paused->value == 0);
    data_named("a380x/xp12/fms/tod_dist_nm")->value = 19.8;
    fly(0.2);
    CHECK(paused->value == 1 && strstr(status_message, "Paused before the calculated top of descent") && frame_has("\"todArmed\":false"));
    paused->value = 0;
    fly(0.5);
    CHECK(paused->value == 0);                            /* once per flight */
    data_named("a380x/xp12/fms/flight_phase")->value = 0;
    fly(0.1);
    CHECK(frame_has("\"todArmed\":false"));                 /* armed from the climb on */
    data_named("a380x/xp12/fms/tod_dist_nm")->value = 270;
    data_named("a380x/xp12/fms/flight_phase")->value = 2;
    fly(11.0);
    CHECK(frame_has("\"todArmed\":true"));
    web(0, "store PAUSE_AT_TOD=DISABLED"); web(0, "store PAUSE_AT_TOD_DISTANCE=10");
    CHECK(frame_has("\"todArmed\":false"));
    /* X-Plane's speed; a pause is not ended by it */
    web(0, "fp simrate 1"); web(0, "fp simrate 1");
    CHECK(dref("sim/time/sim_speed")->value == 4 && frame_has("\"rate\":4"));
    paused->value = 1; web(0, "fp simrate 0");
    CHECK(dref("sim/time/sim_speed")->value == 4 && strstr(status_message, "paused"));
    paused->value = 0; web(0, "fp simrate 0"); web(0, "fp simrate 0"); web(0, "fp simrate 0");
    CHECK(dref("sim/time/sim_speed")->value == 1);
    web(0, "fp com1 121900"); web(0, "fp com1s 132105");
    CHECK(refs.com1 && ((MockData *)refs.com1)->value == 121900 && ((MockData *)refs.com1_standby)->value == 132105);
}

static size_t unbase64(const char *in, char *out)
{
    static const char a[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t n = 0;
    unsigned v = 0;
    int bits = 0;
    for (; *in && *in != '"' && *in != '='; ++in) {
        v = v << 6 | (unsigned)(strchr(a, *in) - a);
        if ((bits += 6) >= 8) out[n++] = (char)(v >> (bits -= 8) & 255);
    }
    return n;
}
static void test_page_text(void)
{
    static char text[11000], got[12000];
    char path[700], action[64], *at;
    size_t size = 0, total = 0;
    int i, pieces = 0;
    FILE *f;
    page_ready();
    snprintf(mock_metar_text, sizeof(mock_metar_text), "EGLL 181250Z 25008KT 9999 BKN030 14/08 Q1013");
    web(0, "net m1 xpmetar/EGLL");
    CHECK(!strcmp(mock_metar_asked, "EGLL") && frame_has("\"blob\":{\"id\":\"m1\",\"state\":\"ready\",\"size\":44,\"off\":0,\"data\":\"RUdMT"));
    web(0, "blob m1 44");
    CHECK(frame_has("\"blob\":{\"id\":\"m1\",\"state\":\"ready\"}"));
    tablet_frame(1);
    CHECK(!strstr(frame, "\"blob\""));                    /* only the tablet that asked */
    mock_metar_text[0] = 0;
    web(0, "net m2 xpmetar/ZZZZ");
    CHECK(frame_has("\"state\":\"failed\",\"error\":\"No METAR available\""));
    i = (int)efb_actions_rejected;
    web(0, "net m3 ../../secret"); web(0, "net m3 file://x"); web(0, "net m3 api/v1/other"); web(0, "net m3 metar//EGLL");
    CHECK((int)efb_actions_rejected == i + 4);
    web(0, "blob zz 0");
    CHECK(frame_has("\"id\":\"zz\",\"state\":\"failed\",\"error\":\"The request was lost"));
    web(0, "net s1 simbrief-last");
    CHECK(frame_has("\"id\":\"s1\",\"state\":\"failed\""));
    /* a long text goes over in pieces that fit what the frame has left */
    for (i = 0; i < (int)sizeof(text) - 1; ++i) text[i] = (char)(32 + i * 7 % 90);
    snprintf(path, sizeof(path), "%s/airport_TEST", temp_dir);
    CHECK((f = fopen(path, "wb")) != NULL);
    if (!f) return;
    fwrite(text, 1, sizeof(text) - 1, f);
    fclose(f);
    web(0, "net a1 airport/TEST");
    while (total < sizeof(text) - 1 && ++pieces < 40) {
        long n = a380x_efb_frame_json(0, frame, 14000);
        CHECK(n > 0 && n < 14000 && json_ok(frame));
        if (n <= 0 || !(at = strstr(frame, "\"data\":\""))) break;
        size = unbase64(at + 8, got + total);
        CHECK(size > 0);
        total += size;
        snprintf(action, sizeof(action), "blob a1 %lu", (unsigned long)total);
        web(0, action);
    }
    CHECK(total == sizeof(text) - 1 && !memcmp(got, text, total) && pieces > 1);
}

/* SimBrief for two tablets: the offline answers are the files <temp_dir>/www.simbrief.com_api_... */
static void simbrief_answer(const char *id, const char *status, const char *from, const char *to)
{
    char path[900];
    int i, digits = 1;
    FILE *f;
    for (i = 0; id[i]; ++i) digits &= isdigit((unsigned char)id[i]) != 0;
    snprintf(path, sizeof(path), "%s/www.simbrief.com_api_xml.fetcher.php_%s_%s_json_1_client_a380x-xp12", temp_dir, digits ? "userid" : "username", id);
    CHECK((f = fopen(path, "wb")) != NULL);
    if (!f) return;
    fprintf(f, "{\"fetch\":{\"userid\":\"%s\",\"status\":\"%s\"}", id, status);
    if (from) fprintf(f, ",\"general\":{\"icao_airline\":\"A\",\"flight_number\":\"1\"},\"origin\":{\"icao_code\":\"%s\",\"pos_lat\":\"51\",\"pos_long\":\"0\"},"
        "\"destination\":{\"icao_code\":\"%s\",\"pos_lat\":\"50\",\"pos_long\":\"8\"},\"navlog\":{\"fix\":[]}", from, to);
    fputs("}", f);
    fclose(f);
}
static void simbrief_frames(int n)
{
    while (n-- > 0) { usleep(2000); a380x_simbrief_poll(); a380x_efb_update(0.02f); }
}
static int blob_says(int tablet, const char *id, const char *state, const char *text)   /* the piece of the answer in this tablet's frame */
{
    static char got[30000];
    char want[80], *at;
    tablet_frame(tablet);
    snprintf(want, sizeof(want), "\"blob\":{\"id\":\"%s\",\"state\":\"%s\"", id, state);
    if (!strstr(frame, want)) return 0;
    if (!text) return 1;
    if (!(at = strstr(frame, "\"data\":\""))) return strstr(frame, text) != NULL;
    got[unbase64(at + 8, got)] = 0;
    return strstr(got, text) != NULL;
}
static void test_page_simbrief(void)
{
    unsigned rev;
    int i;
    page_ready();
    simbrief_answer("111", "Success", "EGLL", "EDDF");
    simbrief_answer("222", "Success", "EDDF", "KJFK");
    simbrief_answer("333", "Error: No flight plan on file for the specified user", NULL, NULL);
    /* the settings ask whether an ID is right: no plan is taken in, also not when the user has one or had none yet */
    rev = a380x_simbrief_revision();
    web(0, "net c1 sbcheck/333"); simbrief_frames(20);
    CHECK(blob_says(0, "c1", "ready", "No flight plan on file") && a380x_simbrief_status() == A380X_SB_IDLE);
    web(0, "blob c1 1000000");
    web(0, "net c2 sbcheck/222"); simbrief_frames(20);
    CHECK(blob_says(0, "c2", "ready", "\"Success\"") && !a380x_simbrief_ofp() && a380x_simbrief_revision() == rev);
    web(0, "blob c2 1000000");
    web(0, "net c3 sbcheck/444"); simbrief_frames(20);
    CHECK(blob_says(0, "c3", "failed", "No connection"));
    /* an import; a later check leaves its plan alone */
    web(0, "net i1 simbrief/111"); simbrief_frames(20);
    CHECK(blob_says(0, "i1", "ready", "EGLL") && a380x_simbrief_revision() == rev + 1 && a380x_simbrief_status() == A380X_SB_DONE);
    web(0, "blob i1 1000000");
    web(0, "net c4 sbcheck/222"); simbrief_frames(20);
    CHECK(blob_says(0, "c4", "ready", "KJFK") && a380x_simbrief_ofp() && !strcmp(a380x_simbrief_ofp()->origin, "EGLL"));
    CHECK(a380x_simbrief_revision() == rev + 1 && a380x_simbrief_status() == A380X_SB_DONE);
    web(0, "blob c4 1000000");
    /* both tablets at once with different users: each gets its own plan, whichever asks first */
    for (i = 0; i < 2; ++i) {
        web(i, "net t1 simbrief/111"); web(!i, "net t2 simbrief/222"); simbrief_frames(60);
        CHECK(blob_says(i, "t1", "ready", "EGLL") && blob_says(!i, "t2", "ready", "KJFK"));
        CHECK(a380x_simbrief_revision() == rev + 3 + 2 * (unsigned)i);       /* two requests, not more */
        web(i, "blob t1 1000000"); web(!i, "blob t2 1000000");
    }
    /* the same user on both: one request */
    web(0, "net s1 simbrief/111"); web(1, "net s2 simbrief/111"); simbrief_frames(40);
    CHECK(blob_says(0, "s1", "ready", "EGLL") && blob_says(1, "s2", "ready", "EGLL") && a380x_simbrief_revision() == rev + 6);
    web(0, "blob s1 1000000"); web(1, "blob s2 1000000");
    /* "Load into FMS": the FMS says why not */
    a380x_simbrief_take_uplink();
    fms_refusal = "The FMS has a flight plan already";
    web(0, "simbrief fms");
    CHECK(!a380x_simbrief_take_uplink() && !strcmp(status_message, fms_refusal) && frame_has("\"refused\":true"));
    fms_refusal = NULL;
    web(0, "simbrief fms");
    CHECK(a380x_simbrief_take_uplink());
    a380x_simbrief_shutdown();
    a380x_simbrief_init("");
}

#include "test_turnaround_tablet.h"
#include "test_turnaround_pilot.h"

/* A replay shows another moment of the flight: the aircraft at the gate is still being loaded when it ends. */
static void test_replay(void)
{
    MockData *replay = dref("sim/time/is_in_replay"), *speed = dref("sim/cockpit2/gauges/indicators/ground_speed_kt");
    MockData *ground = dref("sim/flightmodel/failures/onground_any");
    const int calls = command("sim/ground_ops/jetway")->calls;
    char seats[20];
    double fuel;
    int i;
    page_ready();
    web(0, "fp svcjet 1"); web(0, "slide M5R 1");
    web(0, "store CONFIG_BOARDING_RATE=REAL"); for (i = 1; i < 6; ++i) { snprintf(seats, sizeof(seats), "seat %d 1023", i); web(0, seats); }
    web(0, "fp board 1"); web(0, "store REFUEL_RATE_SETTING=0"); web(0, "fp fuel 171000"); web(0, "fp refuel 1");
    fly(1.0);
    fuel = fuel_on_board();
    CHECK(fp_cabin.boarding && refuel_active);
    replay->value = 1; ground->value = 0; speed->value = 140; engines_run(1); door_set(9, 1);
    fly(60.0);
    CHECK(fp_cabin.boarding && refuel_active && fuel_on_board() == fuel && slide_armed[9]);
    replay->value = 0; ground->value = 1; speed->value = 0; engines_run(0); door_set(9, 0);
    fly(60.0);
    CHECK(fp_cabin.boarding && refuel_active && fuel_on_board() > fuel && command("sim/ground_ops/jetway")->calls == calls + 1);
    CHECK(frame_has("\"svc\":[1,0,0,0,0,") && frame_has("\"stage\":5"));
    web(0, "fp svcjet 0"); web(0, "fp refuel 0"); web(0, "fp board 0"); web(0, "slide M5R 0"); fly(0.5);
    CHECK(command("sim/ground_ops/jetway")->calls == calls + 2);
    fly(60.0);
}

static void test_page_settings(void)
{
    char action[128], want[64];
    unsigned long rejected;
    unsigned rev;
    int i, count;
    page_ready();
    rev = a380x_efb_settings_revision();
    web(0, "store CONFIG_USING_METRIC_UNIT=false");
    CHECK(!metric_units && a380x_efb_settings_revision() != rev && !strcmp(a380x_efb_setting("CONFIG_USING_METRIC_UNIT", ""), "false"));
    web(0, "store CONFIG_USING_METRIC_UNIT=true");
    CHECK(metric_units && !strcmp(a380x_efb_setting("CONFIG_NOT_SAVED", "own"), "own"));
    web(0, "store CONFIG_ALIGN_TIME=FAST");
    CHECK(fp_align_time == 2);
    web(0, "store CONFIG_OVERRIDE_SIMBRIEF_USERID=123456");
    CHECK(!strcmp(a380x_simbrief_pilot_id(), "123456"));
    /* all settings are in every frame until the page has confirmed them */
    CHECK(frame_has("\"values\":{") && frame_has("\"CONFIG_ALIGN_TIME\":\"FAST\""));
    snprintf(action, sizeof(action), "fp storerev %u", a380x_efb_settings_revision());
    web(0, action);
    CHECK(!frame_has("\"values\":{"));
    tablet_frame(1);
    CHECK(strstr(frame, "\"CONFIG_ALIGN_TIME\":\"FAST\""));
    CHECK(a380x_efb_set_setting("ISIS_METRIC_ALTITUDE", "1") && frame_has("\"ISIS_METRIC_ALTITUDE\":\"1\""));
    /* the two tablets share small values; a message goes to the tablet that caused it */
    web(1, "lv XP_CL_1 9");
    CHECK(frame_has("\"XP_CL_1\":9"));
    web(1, "fp dooropen 0"); dref("sim/flightmodel/failures/onground_any")->value = 0; web(1, "fp doorclose 0");
    CHECK(frame_has("\"mine\":false,\"refused\":true,\"text\":\"Door controls are ground-only\""));
    tablet_frame(1);
    CHECK(strstr(frame, "\"mine\":true,\"refused\":true"));
    aircraft_parked();
    /* page commands: the order is the one of src/shell.tsx */
    {
        static const char *const pages[] = {"dashboard", "dispatch", "ground", "performance", "navigation", "atc", "failures", "checklists", "presets", "settings"};
        for (i = 0; i < 10; ++i) {
            count = efb_nav_count;
            snprintf(action, sizeof(action), "a380x/xp12/efb/page/%s", pages[i]);
            press(action);
            snprintf(want, sizeof(want), "\"nav\":[%d,%d]", count + 1, i);
            CHECK(frame_has(want));
        }
    }
    /* as much as the store takes: the frame still fits (XPKIT_EFB_CAP), what is too much is refused and said */
    rejected = efb_actions_rejected;
    for (i = 0; i < 400 && !strstr(status_message, "settings are full"); ++i) {
        snprintf(action, sizeof(action), "store TEST_KEY_%d=%s %s", i, "%22a%20value%20of%20a%20", "usual%20length%20for%20this%20page%22");
        web(0, action);
    }
    CHECK(i > 60 && i < 400 && efb_actions_rejected == rejected);
    CHECK((frame_size = a380x_efb_frame_json(0, frame, 98304)) > 0 && json_ok(frame));
    {   /* and with it 40 KB of the parts: flights saved, logbook, services, checks */
        static const A380XEfbPart long_part = {"long", long_json, NULL};
        const int had = efb_part_count;
        part_long = 1200;
        CHECK(a380x_efb_add_part(&long_part) && a380x_efb_frame_json(0, frame, 98304) > frame_size + 38000 && strstr(frame, "\"long\":{") && json_ok(frame));
        efb_part_count = had;
    }
    printf("flyPad frame with a full settings store (%d): %ld bytes\n", fp_store.count, frame_size);
    CHECK(!strcmp(a380x_efb_setting("CONFIG_ALIGN_TIME", ""), "FAST"));
    for (i = fp_store.count - 1; i >= 0; --i) if (!strncmp(fp_store.e[i].key, "TEST_KEY_", 9)) fp_store_drop(&fp_store, i);
}

/* The power button of the tablet: the page switches itself on or off; both follow when only one is lit. */
static void test_page_power(void)
{
    page_ready();
    a380x_efb_set_web_host(&host);
    web_live[0] = web_live[1] = 1;
    fly(0.1);
    efb_power_toggle();
    CHECK(efb_want_on == 1 && powered);
    CHECK(frame_has("\"on\":0}"));
    web(0, "fp screen 1");
    CHECK(frame_has("\"on\":1}"));           /* a page that is started again switches itself on */
    CHECK(tablet_frame(1) > 0 && strstr(frame, "\"on\":0}"));
    efb_power_toggle();
    CHECK(efb_want_on == 0);
    tablet_frame(0);
    CHECK(strstr(frame, "\"want\":[2,0]") || efb_want_count > 2);
    web(0, "fp screen 0");
    a380x_efb_set_web_host(NULL);
    web_live[0] = web_live[1] = 0;
}

/* What is kept in X-Plane's preferences folder: settings, light presets, the fuel of the last flight per livery */
static void new_flight(double xplane_kg)
{
    float share[9] = {0.2f, 0.1f, 0.2f, 0.2f, 0.1f, 0.05f, 0.05f, 0.1f, 0.0f};
    int i;
    for (i = 0; i < 9; ++i) dref("sim/flightmodel/weight/m_fuel")->floats[i] = (float)(share[i] * xplane_kg);
    dref("sim/time/total_flight_time_sec")->value = 0;
}
static void livery(const char *name, int index)
{
    snprintf(dref("sim/aircraft/view/acf_livery_path")->text, 160, "Aircraft/A380X-XP12/liveries/%s/", name);
    dref("sim/aircraft/view/acf_livery_index")->value = index;
}
static void test_page_files(void)
{
    MockData *knobs = dref("sim/cockpit2/switches/instrument_brightness_ratio");
    const float *tanks = dref("sim/flightmodel/weight/m_fuel")->floats;
    char old[700], part[720];
    FILE *f;
    int i;
    for (i = 0; i < 4; ++i) {   /* of an earlier run */
        static const char *const files[] = {"efb", "flypad", "fuel", "simbrief"};
        snprintf(old, sizeof(old), "%s/A380X-XP12_%s.prf", temp_dir, files[i]);
        remove(old);
    }
    /* a file that cannot be written completely (a full disk): the old one stays */
    CHECK((f = a380x_prefs_begin(old, part, sizeof(part))) && fputs("pilot_id 777\n", f) >= 0 && a380x_prefs_end(f, old, part));
    CHECK((f = a380x_prefs_begin(old, part, sizeof(part))) && fputs("pilot_id 888\n", f) >= 0);
    close(fileno(f));
    CHECK(!a380x_prefs_end(f, old, part) && access(part, F_OK) != 0);
    snprintf(mock_prefs, sizeof(mock_prefs), "%s/X-Plane.prf", temp_dir);
    CHECK(a380x_efb_init());
    a380x_simbrief_init(old);                             /* the FMS reads it after the tablets have started */
    aircraft_parked();
    livery("Emirates A6-EUI", 1);
    new_flight(150000);
    fly(2.0);
    CHECK(!strcmp(a380x_efb_setting("CONFIG_OVERRIDE_SIMBRIEF_USERID", ""), "777"));   /* the ID from before this page */
    CHECK(NEAR(fuel_on_board(), 150000, 1));              /* nothing kept yet: X-Plane's load */
    web(0, "store EFB_UI_THEME=%22dark%22");
    for (i = 0; i < 32; ++i) knobs->floats[i] = i / 40.0f;
    web(0, "fp lightsave 3");
    for (i = 0; i < 32; ++i) knobs->floats[i] = 0;
    web(0, "fp lightload 3");
    for (i = 0; i < 32; ++i) CHECK(NEAR(knobs->floats[i], i / 40.0f, 0.006));
    web(0, "fp lightload 4");                             /* never saved: half of everything, as FlyByWire's */
    CHECK(knobs->floats[0] == 0.5f && knobs->floats[31] == 0.5f);
    /* a flight: the fuel burnt in the air is kept after landing, when an engine is off */
    engines_run(1); dref("sim/flightmodel/failures/onground_any")->value = 0;
    for (i = 0; i < 9; ++i) dref("sim/flightmodel/weight/m_fuel")->floats[i] = (float)(1000 * (i + 1));
    fly(12.0);
    CHECK(fp_fuel_book.row[0].tank[0] != 1000);
    dref("sim/flightmodel/failures/onground_any")->value = 1;
    fly(12.0);
    CHECK(fp_fuel_book.row[0].tank[0] != 1000);           /* all four still run */
    engines_run(0);
    fly(12.0);
    CHECK(fp_fuel_book.row[0].tank[0] == 1000 && fp_fuel_book.row[0].tank[8] == 9000 && !strcmp(fp_fuel_book.row[0].livery, "Emirates A6-EUI"));
    a380x_efb_shutdown();
    /* the next day: X-Plane loads what it loaded before */
    new_flight(150000);
    CHECK(a380x_efb_init());
    aircraft_parked(); new_flight(150000);
    fly(0.5);
    CHECK(NEAR(fuel_on_board(), 150000, 1));
    fly(1.0);
    CHECK(NEAR(fuel_on_board(), 45000, 1) && tanks[2] == 3000 && strstr(status_message, "after the last flight: 45000 kg"));
    CHECK(!strcmp(a380x_efb_setting("EFB_UI_THEME", ""), "%22dark%22"));
    /* the settings cannot be written for a while: said once, kept, and written later */
    snprintf(mock_prefs, sizeof(mock_prefs), "%s/nowhere/X-Plane.prf", temp_dir);
    web(0, "store EFB_UI_THEME=%22blue%22");
    fly(2.0);
    CHECK(fp_store.dirty && strstr(status_message, "cannot be saved"));
    set_status("ok");
    fly(31.0);
    CHECK(fp_store.dirty && !strcmp(status_message, "ok"));
    snprintf(mock_prefs, sizeof(mock_prefs), "%s/X-Plane.prf", temp_dir);
    fly(31.0);
    CHECK(!fp_store.dirty);
    /* the pilot chose another amount in X-Plane: that one counts, and it is the new reference */
    new_flight(90000);
    fly(2.0);
    CHECK(NEAR(fuel_on_board(), 90000, 1));
    for (i = 0; i < 9; ++i) dref("sim/flightmodel/weight/m_fuel")->floats[i] = 2000;
    fly(11.0);
    new_flight(90000); engines_run(1);
    fly(2.0);
    CHECK(NEAR(fuel_on_board(), 90000, 1));               /* a start with running engines: X-Plane's */
    engines_run(0); new_flight(90000);
    for (i = 0; i < 9; ++i) CHECK(tanks[i] != 2000);
    fly(2.0);
    CHECK(NEAR(fuel_on_board(), 18000, 1));
    /* loaded again at the gate during the flight: its fuel stays, and the next flight still knows what X-Plane loads */
    dref("sim/time/total_flight_time_sec")->value = 4000;
    for (i = 0; i < 9; ++i) dref("sim/flightmodel/weight/m_fuel")->floats[i] = 1500;
    a380x_efb_plane_loaded();
    fly(2.0);
    CHECK(NEAR(fuel_on_board(), 13500, 1) && fp_fuel_book.row[0].given == 90000);
    a380x_efb_shutdown();
    CHECK(a380x_efb_init());
    a380x_efb_plane_loaded();
    aircraft_parked();
    for (i = 0; i < 9; ++i) dref("sim/flightmodel/weight/m_fuel")->floats[i] = 1500;
    fly(12.0);
    CHECK(NEAR(fuel_on_board(), 13500, 1) && fp_fuel_book.row[0].given == 90000);
    new_flight(90000);
    fly(2.0);
    CHECK(NEAR(fuel_on_board(), 13500, 1));
    /* another livery is another aircraft; the switch on the Realism page */
    livery("Thai HS-TUA", 2); new_flight(90000);
    fly(2.0);
    CHECK(NEAR(fuel_on_board(), 90000, 1));
    livery("Emirates A6-EUI", 1); new_flight(90000);
    web(0, "store CONFIG_KEEP_FUEL=0");
    fly(2.0);
    CHECK(NEAR(fuel_on_board(), 90000, 1));
    a380x_efb_shutdown();
    mock_prefs[0] = 0;
}

/* FlyByWire's "Pause at T/D" with the FMS's distance from the aircraft to the top of descent: once per flight, in
 * climb or cruise, the chosen distance before it; never without a T/D in the flight plan. */
static void frames(int n) { while (n-- > 0) a380x_efb_update(0.02f); }
static void test_pause_at_td(void)
{
    MockData *phase = foreign("a380x/xp12/fms/flight_phase"), *tod = foreign("a380x/xp12/fms/tod_dist_nm");
    MockData *paused = dref("sim/time/paused");
    MockCommand *pause = command("sim/operation/pause_on");
    int calls = pause->calls;
    aircraft_parked();
    paused->value = 0;
    phase->value = 0;
    tod->value = NAN;
    frames(61);                                 /* the names of other modules are looked up once a second */
    web(0, "store PAUSE_AT_TOD=ENABLED");
    CHECK(isnan(fp_tod_nm()) && frame_has("\"todArmed\":false"));
    phase->value = 3;                           /* cruise without a T/D */
    frames(2);
    CHECK(frame_has("\"todArmed\":true"));
    tod->value = 412.4;
    frames(2);
    CHECK(pause->calls == calls && NEAR(fp_tod_nm(), 412.4, 0.01));
    tod->value = 10.4;                          /* 10 NM is FlyByWire's default */
    frames(2);
    CHECK(pause->calls == calls);
    tod->value = 9.9;
    frames(2);
    CHECK(pause->calls == calls + 1 && paused->value == 1 && strstr(status_message, "Paused before the calculated top of descent. System time was "));
    CHECK(!strcmp(spoken, status_message));
    CHECK(frame_has("\"todArmed\":false"));
    paused->value = 0;
    tod->value = -1.0;
    frames(2);
    phase->value = 4;
    tod->value = -40.0;
    frames(2);
    CHECK(pause->calls == calls + 1 && NEAR(fp_tod_nm(), -40, 0.01));
    phase->value = 7;                           /* the next flight, from a level off in the climb, another distance */
    frames(501);                                /* the 10 s after a pause */
    web(1, "store PAUSE_AT_TOD_DISTANCE=35");
    phase->value = 2;
    tod->value = 35.5;
    frames(2);
    CHECK(pause->calls == calls + 1 && frame_has("\"todArmed\":true"));
    tod->value = 34.6;
    frames(2);
    CHECK(pause->calls == calls + 2 && strstr(status_message, "Paused before the calculated top of descent"));
    paused->value = 0;
    phase->value = 7;
    frames(2);
    web(0, "store PAUSE_AT_TOD=DISABLED");
    phase->value = 3;
    tod->value = 5;
    frames(2);
    CHECK(pause->calls == calls + 2 && frame_has("\"todArmed\":false"));
    phase->value = 0;
}

/* Its autopilot protection: above the transition altitude, when the autopilot stops following the flight plan */
static void test_pause_autopilot(void)
{
    MockData *phase = foreign("a380x/xp12/fms/flight_phase"), *tod = foreign("a380x/xp12/fms/tod_dist_nm");
    MockData *transition = foreign("a380x/xp12/fms/trans_alt_ft"), *valid = foreign("a380x/xp12/fms/trans_alt_valid");
    MockData *paused = dref("sim/time/paused"), *altitude = dref("sim/cockpit2/gauges/indicators/altitude_ft_pilot"), *replay = dref("sim/time/is_in_replay");
    MockCommand *pause = command("sim/operation/pause_on");
    const double level = altitude->value;
    int calls;
    aircraft_parked();
    paused->value = 0;
    phase->value = 0;
    tod->value = 900;
    transition->value = 5000;
    valid->value = 1;
    ap_in_nav = 0;
    frames(561);
    web(0, "store PAUSE_AT_TOD=ENABLED");
    phase->value = 2;
    calls = pause->calls;
    altitude->value = 4000;                     /* below: not guarded */
    ap_in_nav = 1; frames(5); ap_in_nav = 0; frames(5);
    CHECK(pause->calls == calls);
    altitude->value = 35000;                    /* above, without the autopilot yet */
    phase->value = 3;
    frames(5);
    ap_in_nav = 1; frames(50);
    CHECK(pause->calls == calls && frame_has("\"todArmed\":true"));
    ap_in_nav = 0; frames(1);
    CHECK(pause->calls == calls + 1 && paused->value == 1 && frame_has("\"todArmed\":false") &&
          strstr(spoken, "Autopilot or lateral guidance disengaged before the calculated top of descent. System time was "));
    frames(501);                                /* it is armed again, and waits for the autopilot */
    CHECK(pause->calls == calls + 1 && paused->value == 1 && frame_has("\"todArmed\":true"));
    paused->value = 0;
    frames(50);
    CHECK(pause->calls == calls + 1);
    ap_in_nav = 1; frames(5);
    replay->value = 1; ap_in_nav = 0; frames(5); ap_in_nav = 1; replay->value = 0; frames(5);
    CHECK(pause->calls == calls + 1);           /* a replay is nobody's flight */
    valid->value = 0; ap_in_nav = 0; frames(5);
    CHECK(pause->calls == calls + 1);           /* no transition altitude, as FlyByWire */
    valid->value = 1; ap_in_nav = 1; frames(5); ap_in_nav = 0; frames(5);
    CHECK(pause->calls == calls + 2);
    paused->value = 0;
    frames(501);
    ap_in_nav = 1; frames(5);
    web(0, "store PAUSE_AT_TOD=DISABLED"); ap_in_nav = 0; frames(5);
    web(0, "store PAUSE_AT_TOD=ENABLED"); frames(5);
    CHECK(pause->calls == calls + 2);           /* switched on again later: nothing from before */
    ap_in_nav = 1; frames(5);
    phase->value = 4; ap_in_nav = 0; frames(5);
    CHECK(pause->calls == calls + 2);           /* in descent the pilot is there */
    web(0, "store PAUSE_AT_TOD=DISABLED");
    phase->value = valid->value = 0;
    altitude->value = level;
    frames(501);
}

/* FlyByWire's checklists: one progress for both tablets, the checklist key, a new flight */
static void test_flypad_checklists(void)
{
    static const char key[] = "a380x/xp12/efb/action_3";
    MockData *flight = dref("sim/time/total_flight_time_sec"), *replay = dref("sim/time/is_in_replay");
    unsigned ticked = checklist_bits[0];
    flight->value = 500; replay->value = 0;
    a380x_efb_update(0.1f);
    web(0, "lv XP_CL_1 9 0"); web(1, "lv XP_CL_1 6 1");        /* each tablet changes its own bits */
    web(1, "lv XP_OTHER 5");
    web(0, "lv XP_CL_1 -1 0"); web(0, "lv XP_CL_1 1 x"); web(0, "lv XP_CL_1 1 2 3"); web(0, "lv XP_CL_1");
    CHECK(frame_has("\"XP_CL_1\":14.000") && frame_has("\"XP_OTHER\":5.000"));
    {   /* SEAT BELTS is ticked by the lit signs, not by the lever: at AUTO they are dark at the gate and in cruise */
        static const struct { int lever; float n1, slats, gear[5]; int lit; } belts[] = {
            {0, 90, 23, {1, 1, 1, 1, 1}, 0}, {2, 0, 0, {0}, 1}, {-1, 90, 23, {1, 1, 1, 1, 1}, 0}, {5, 0, 0, {0}, 1},
            {1, 0, 23, {1, 1, 1, 1, 1}, 0}, {1, 19, 0, {1, 1, 1, 1, 1}, 1}, {1, 85, 0, {0}, 0}, {1, 90, 20, {0}, 1},
            {1, 40, 0, {0, 1, 0, 1, 0}, 1}, {1, 40, 0, {0, 0, 1, 0, 1}, 1}, {1, 40, 0, {1, 1, 1, 0, 0}, 0}, {1, 40, 0, {1, 0.9f, 0.9f, 1, 1}, 0}};
        MockData *lever = dref("sim/cockpit2/switches/fasten_seat_belts"), *n1 = dref("sim/cockpit2/engine/indicators/N1_percent");
        MockData *gear = dref("sim/flightmodel2/gear/deploy_ratio"), *slats, was[3] = {*lever, *n1, *gear};
        size_t i;
        lever->value = 1; n1->floats[2] = 40;                   /* no FLAPS module: the gear alone decides */
        memset(gear->floats, 0, 5 * sizeof(float));
        CHECK(frame_has("\"sw\":[0,"));
        gear->floats[1] = gear->floats[3] = 1;
        CHECK(frame_has("\"sw\":[1,"));
        n1->floats[2] = 0;
        slats = foreign("a380x/xp12/flaps/slat_angle_deg");
        for (i = 0; i < sizeof(belts) / sizeof(belts[0]); ++i) {
            lever->value = belts[i].lever; n1->floats[i % 4] = belts[i].n1;   /* each engine in turn */
            slats->value = belts[i].slats;
            memcpy(gear->floats, belts[i].gear, sizeof(belts[i].gear));
            CHECK(frame_has(belts[i].lit ? "\"sw\":[1," : "\"sw\":[0,"));
            n1->floats[i % 4] = 0;
        }
        *lever = was[0]; *n1 = was[1]; *gear = was[2]; slats->value = 0;
    }

    press(key);                                                 /* FlyByWire's page does not run */
    a380x_efb_set_web_host(&host);
    web_live[0] = web_live[1] = 1;
    a380x_efb_update(0.1f);
    press(key);                                                 /* both tablets are off */
    CHECK(tablets[0].check == 0 && tablets[1].check == 0);
    web(1, "fp screen 1"); press(key);
    CHECK(tablets[0].check == 0 && tablets[1].check == 1);
    web(0, "fp screen 1"); press(key);                          /* no tablet shows the checklists: the captain's */
    CHECK(tablets[0].check == 1 && tablets[1].check == 1);
    web(1, "fp checklists 1"); press(key);
    CHECK(tablets[0].check == 1 && tablets[1].check == 2);
    web(0, "fp checklists 1"); press(key);                      /* both: the captain's */
    CHECK(tablets[0].check == 2 && tablets[1].check == 2);
    web(0, "fp screen 0"); press(key);
    CHECK(tablets[0].check == 2 && tablets[1].check == 3);
    {   /* the other keys belong to the simple page: nothing happens while FlyByWire's is shown */
        static const char *const other[5] = {"a380x/xp12/efb/action_1", "a380x/xp12/efb/action_2", "a380x/xp12/efb/action_4",
                                             "a380x/xp12/efb/action_5", "a380x/xp12/efb/action_6"};
        int calls = all_calls(), page, i, was = (int)active_page;
        char message[sizeof(status_message)];
        snprintf(message, sizeof(message), "%s", status_message);
        for (page = 0; page < PAGE_COUNT; ++page) {
            active_page = (EfbPage)page;
            for (i = 0; i < 5; ++i) press(other[i]);
        }
        active_page = (EfbPage)was;
        CHECK(all_calls() == calls && !strcmp(message, status_message) && tablets[0].check == 2 && tablets[1].check == 3);
    }
    CHECK(tablet_frame(1) > 0 && strstr(frame, "\"check\":3"));
    web_live[0] = web_live[1] = 0;
    a380x_efb_update(0.1f);                                     /* the page starts again: nothing known about it */
    CHECK(!tablets[1].checklists && !tablets[1].screen_on && checklist_bits[0] == ticked);
    a380x_efb_set_web_host(NULL);
    a380x_efb_set_web_host(NULL);

    flight->value = 620;
    a380x_efb_update(0.1f);
    replay->value = 1; flight->value = 100;
    a380x_efb_update(0.1f);
    replay->value = 0; flight->value = 621;
    a380x_efb_update(0.1f);
    CHECK(frame_has("\"XP_CL_1\":14.000"));
    flight->value = 0;                                          /* a new flight with the same aircraft */
    a380x_efb_update(0.1f);
    CHECK(frame_has("\"XP_CL_1\":0.000") && frame_has("\"XP_OTHER\":5.000"));
    web(0, "lv XP_CL_1 2 0");
    a380x_efb_plane_loaded();
    CHECK(frame_has("\"XP_CL_1\":0.000") && frame_has("\"XP_OTHER\":5.000"));
}

static void test_reload(void)
{
    int i;
    a380x_efb_shutdown();
    CHECK(devices[0].destroyed && devices[1].destroyed);
    for (i = 1; i <= 16; ++i) {
        char name[64];
        snprintf(name, sizeof(name), "sim/flight_controls/door_toggle_%d", i);
        CHECK(command(name)->handler_count == 0);
    }
    CHECK(XPLMFindDataRef("a380x/xp12/efb/slide_armed") == NULL);
    CHECK(a380x_efb_init());
    CHECK(device_count == 4 && command("sim/flight_controls/door_toggle_1")->handler_count == 1);
    CHECK(command("a380x/xp12/efb/slides_arm_all")->handler_count == 1);   /* persistent command, new handler */
    a380x_efb_shutdown();
    for (i = 0; i < mock_command_count; ++i) CHECK(mock_commands[i].handler_count == 0);
}

static void print_contracts(void)
{
    int i;
    for (i = 0; i < command_count; ++i) printf("C %s\n", commands[i].name);
    for (i = 0; i < (int)(sizeof(efb_window_commands) / sizeof(efb_window_commands[0])); ++i) printf("C %s\n", efb_window_commands[i].name);
    for (i = 0; i < mock_data_count; ++i) if (mock_data[i].owned && mock_data[i].registered) printf("D %s\n", mock_data[i].name);
    for (i = 0; i < device_count; ++i) printf("V %s\n", devices[i].id);
    for (i = 0; i < requested_count; ++i) printf("R %s\n", requested[i]);
}

#define CHECK_SESSION
#include "test_check_stand_in.h"   /* the Aircraft Check's other end: "set mock/check/trouble -1 1" gives it something to say */

/* The real adapter behind a pipe, for running the real tablet page against it (tools/efb_session.m):
 * one command per line on stdin, exactly one line of answer on stdout.
 *   frame <tablet>                      the tablet's JSON frame (as the display helper receives it)
 *   action <tablet> <id> <verb> [args]  what the page posts
 *   touch <tablet> down|move|up <x> <y> a touch of the cockpit screen, page coordinates (y down)
 *   mouse <tablet> <x> <y>              the mouse over the tablet, page coordinates (-1 -1: elsewhere)
 *   wheel <tablet> <x> <y> <clicks>     the mouse wheel
 *   key <character code | {name}>       a key pressed and released: "taken" by the tablet or "free" for X-Plane
 *   tick <seconds>                      the flight loop, in steps of 1/30 s
 *   set <dataref> <index|-1> <value>    X-Plane's side: a dataref (index -1: the scalar)
 *   get <dataref> <index|-1>
 *   text <dataref> <text>               a dataref that holds text
 *   press <command>                     a command of the tablet, as a key would run it
 *   metar <text>                        X-Plane's METAR for any airport ("" = none)
 *   stand <bridges> <openSAM> <A380XGround>   another stand around the aircraft (test_jetway_stand.h): bridges -1 X-Plane has no data, 0, 1 for M1L,
 *                                       2 for both lower doors; openSAM 0 not there, 1, 2 with the wrong second door; A380XGround -1 not there, else its status
 *   refused                             how many actions of the page the plugin did not accept
 *   setting <key> [<value>]             a saved setting: its text, or changed elsewhere in the cockpit (a380x_efb_set_setting)
 *   recordings <folder>                 the plugin's folder: its sounds/announcements play (mute, for their length)
 *   flight new | fill <n> | out|air|landed|in [<ft/min> <g> <m> <m> <n>]   another flight, the logbook, a whole flight: trip_command
 *   status                              the last status line */
static void session(void)
{
    char line[1024], name[200], word[16];
    int tablet, x, y, index;
    double value;
    setvbuf(stdout, NULL, _IOLBF, 0);
    aircraft_parked();
    mock_door_travel = 1;
    data_named("sim/aircraft/weight/acf_m_empty")->value = 276800;
    data_named("sim/time/sim_speed")->value = 1;
    data_named("sim/time/local_date_days")->value = 351;        /* 18 December */
    snprintf(name, sizeof(name), "%.*s", (int)(strrchr(mock_prefs, '/') - mock_prefs), mock_prefs);
    sit_test_begins(name, 1);
    a380x_efb_set_web_host(&host);
    web_live[0] = web_live[1] = 1;
    check_begin();
    fps_session_begins();
    while (fgets(line, sizeof(line), stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        if (sscanf(line, "frame %d", &tablet) == 1 && tablet >= 0 && tablet < 2) {
            long size = a380x_efb_frame_json(tablet, frame, 98304);   /* XPKIT_EFB_CAP */
            puts(size > 0 ? frame : "null");
        } else if (!strncmp(line, "action ", 7) && (line[7] == '0' || line[7] == '1') && line[8] == ' ') {
            a380x_efb_web_action(line[7] - '0', line + 9);
            puts("ok");
        } else if (sscanf(line, "touch %d %15s %d %d", &tablet, word, &x, &y) == 4 && tablet >= 0 && tablet < device_count) {
            XPLMCreateAvionics_t *p = &devices[tablet].params;
            int phase = !strcmp(word, "down") ? xplm_MouseDown : !strcmp(word, "move") ? xplm_MouseDrag : xplm_MouseUp;
            p->screenTouchCallback(x, 999 - y, phase, p->refcon);
            puts("ok");
        } else if (sscanf(line, "mouse %d %d %d", &tablet, &x, &y) == 3 && tablet >= 0 && tablet < device_count) {
            mock_over[0] = x < 0 ? 0 : tablet + 1; mock_over[1] = x; mock_over[2] = 999 - y;
            puts("ok");
        } else if (sscanf(line, "wheel %d %d %d %d", &tablet, &x, &y, &index) == 4 && tablet >= 0 && tablet < device_count) {
            XPLMCreateAvionics_t *p = &devices[tablet].params;
            puts(p->screenScrollCallback(x, 999 - y, 0, index, p->refcon) ? "ok" : "error");
        } else if (!strncmp(line, "key ", 4)) {
            static const struct { const char *name; char ch; unsigned char vk; } special[] = {
                {"{back}", 8, XPLM_VK_BACK}, {"{enter}", 13, XPLM_VK_RETURN}, {"{esc}", 27, XPLM_VK_ESCAPE}, {"{del}", 127, XPLM_VK_DELETE},
                {"{left}", 28, XPLM_VK_LEFT}, {"{right}", 29, XPLM_VK_RIGHT}, {"{home}", 0, XPLM_VK_HOME}, {"{end}", 0, XPLM_VK_END}};
            int code = atoi(line + 4), taken, k;
            char ch = (char)code, vk = (char)(isalnum(code) ? toupper(code) : 0);   /* the codes of "." and "-" are Delete and Insert */
            for (k = 0; k < 8; ++k) if (!strcmp(line + 4, special[k].name)) { ch = special[k].ch; vk = (char)special[k].vk; }
            taken = mock_sniffer && !mock_sniffer(ch, xplm_DownFlag, vk, NULL);
            if (mock_sniffer) mock_sniffer(ch, xplm_UpFlag, vk, NULL);
            puts(taken ? "taken" : "free");
        } else if (sscanf(line, "tick %lf", &value) == 1 && value >= 0 && value <= 3600) {
            int steps = (int)ceil(value * 30.0), i;
            for (i = 0; i < steps; ++i) {
                /* what X-Plane itself keeps up to date: the masses, the clocks */
                MockData *tanks = data_named("sim/flightmodel/weight/m_fuel");
                double fuel = 0.0, dt = value / steps;
                int t;
                for (t = 0; t < 9; ++t) fuel += tanks->floats[t];
                data_named("sim/flightmodel/weight/m_fuel_total")->value = fuel;
                data_named("sim/flightmodel/weight/m_total")->value = data_named("sim/aircraft/weight/acf_m_empty")->value
                    + data_named("sim/flightmodel/weight/m_fixed")->value + fuel;
                data_named("sim/time/zulu_time_sec")->value += dt;
                data_named("sim/time/local_time_sec")->value += dt;
                data_named("sim/time/total_running_time_sec")->value += dt;
                mock_doors(dt);
                stand_step(dt);
                if (fp_push.stage == 2) {    /* the aircraft moves with the velocity the tug gives it */
                    double vx = data_named("sim/flightmodel/position/local_vx")->value, vz = data_named("sim/flightmodel/position/local_vz")->value;
                    double turn = data_named("sim/flightmodel/position/Rrad")->value * dt / FP_RAD;
                    MockData *lat = data_named("sim/flightmodel/position/latitude");
                    lat->value -= vz * dt / 111120.0;
                    data_named("sim/flightmodel/position/longitude")->value += vx * dt / (111120.0 * cos(lat->value * FP_RAD));
                    data_named("sim/flightmodel/position/psi")->value = fmod(data_named("sim/flightmodel/position/psi")->value + turn + 360.0, 360.0);
                    data_named("sim/flightmodel/position/true_psi")->value = data_named("sim/flightmodel/position/psi")->value;
                    data_named("sim/cockpit2/gauges/indicators/ground_speed_kt")->value = hypot(vx, vz) * 1.943844;
                }
                a380x_simbrief_poll();
                hsh_update(dt, 0.0, 0.0, 0.0);
                tcal_update(dt);
                data_named("sim/time/total_flight_time_sec")->value += dt;
                frpa_update(0);
                check_frame(dt);
                a380x_efb_update((float)dt);
                mock_audio_run(dt);
                sit_test_frame(dt);
                fps_session(dt);
            }
            puts("ok");
        } else if (sscanf(line, "set %199s %d %lf", name, &index, &value) == 3 && index >= -1 && index < 32) {
            MockData *d = data_named(name);
            if (!strcmp(name, "sim/flightmodel2/misc/door_open_ratio") && index >= 0 && index < 20) door_set(index, (float)value);
            else if (index < 0) d->value = value;
            else { d->floats[index] = (float)value; d->ints[index] = (int)value; }
            puts("ok");
        } else if (sscanf(line, "get %199s %d", name, &index) == 2 && index >= -1 && index < 32) {
            MockData *d = data_named(name);
            printf("%.6f\n", index < 0 ? d->value : (double)d->floats[index]);
        } else if (!strncmp(line, "text ", 5) && sscanf(line + 5, "%199s %n", name, &index) == 1) {
            snprintf(data_named(name)->text, sizeof(mock_data[0].text), "%s", line + 5 + index);
            puts("ok");
        } else if (!strncmp(line, "press ", 6)) {
            press(line + 6);
            puts("ok");
        } else if (!strncmp(line, "metar", 5)) {
            snprintf(mock_metar_text, sizeof(mock_metar_text), "%s", line[5] == ' ' ? line + 6 : "");
            puts("ok");
        } else if (sscanf(line, "stand %d %d %d", &index, &x, &y) == 3 && index >= -1 && index <= 2 && x >= 0 && x <= 2 && y >= -1 && y <= 4) {
            stand_make(index, x, y);
            puts("ok");
        } else if (!strcmp(line, "refused")) printf("%lu\n", efb_actions_rejected);
        else if (index = (int)strlen(line), sscanf(line, "setting %199s %n", name, &index) == 1) {
            if (line[index]) puts(a380x_efb_set_setting(name, line + index) ? "ok" : "error");
            else puts(a380x_efb_setting(name, "(not saved)"));
        } else if (!strncmp(line, "recordings ", 11)) {
            snprintf(mock_plugin_dir, sizeof(mock_plugin_dir), "%s", line + 11);
            efb_ann_shutdown();
            puts("ok");
        } else if (!strncmp(line, "flight ", 7)) {
            MockData *tanks = data_named("sim/flightmodel/weight/m_fuel"), *all = data_named("sim/flightmodel/weight/m_fuel_total");
            double before = all->value;
            puts(trip_command(line + 7) ? "ok" : "error");
            for (index = 0; index < 9 && before > 0; ++index) tanks->floats[index] *= (float)(all->value / before);
        } else if (!strcmp(line, "status")) puts(status_message);
        else puts("error");
    }
    fpst_shutdown();
    chk_shutdown();
}

/* Several features speak in one frame: the page's message holds all of it, and a mere status does not take its place. */
static void test_messages(void)
{
    const unsigned shown = fp_note;
    char line[40];
    a380x_efb_tell(A380X_EFB_NOTICE, "The slides are disarmed"); a380x_efb_tell(A380X_EFB_STATUS, "No room for a bridge");
    a380x_efb_update(0.05f); CHECK(fp_note == shown + 1 && !strcmp(fp_note_text, "The slides are disarmed") && !fp_note_kind);
    a380x_efb_tell(A380X_EFB_REFUSAL, "Nine is taken"); a380x_efb_tell(A380X_EFB_NOTICE, "Refuel complete"); a380x_efb_tell(A380X_EFB_NOTICE, "Refuel complete");
    a380x_efb_update(0.05f); CHECK(fp_note == shown + 2 && !strcmp(fp_note_text, "Nine is taken. Refuel complete") && fp_note_kind);
    /* no room for all: the newest ones, whole */
    for (int i = 0; i < 12; ++i) { snprintf(line, sizeof(line), "Sentence number %d of this frame", i); a380x_efb_tell(A380X_EFB_NOTICE, line); }
    a380x_efb_update(0.05f); CHECK(!strncmp(fp_note_text, "Sentence", 8) && strstr(fp_note_text, "number 11 of this frame") && !fp_note_kind);
    a380x_efb_update(0.05f); CHECK(fp_note == shown + 3);
    a380x_efb_tell(A380X_EFB_NOTICE, "Press Repair in the A380X Installer."); a380x_efb_tell(A380X_EFB_NOTICE, "Version 1 and 2 are mixed");
    a380x_efb_update(0.05f); CHECK(!strcmp(fp_note_text, "Press Repair in the A380X Installer. Version 1 and 2 are mixed"));
}

int main(int argc, char **argv)
{
    if (argc > 2 && !strcmp(argv[1], "--session")) {
        snprintf(mock_prefs, sizeof(mock_prefs), "%s/X-Plane.prf", argv[2]);
        snprintf(stand.folder, sizeof(stand.folder), "%s", argv[2]);
    }
    if (!a380x_efb_init()) { fputs("init failed\n", stderr); return 1; }
    if (argc > 1 && !strcmp(argv[1], "--session")) { tcal_init(); hide_init(); hsh_init(); frpa_init(); session(); frpa_shutdown(); hsh_shutdown(); hide_shutdown(); a380x_efb_shutdown(); return 0; }
    if (argc > 1 && !strcmp(argv[1], "--contracts")) {
        aircraft_parked();
        tablet_frame(0);
        a380x_efb_update(0.1f);
        print_contracts();
        return 0;
    }
    /* a folder for what the checks write: the first argument, or the current one */
    snprintf(temp_dir, sizeof(temp_dir), "%s", argc > 1 ? argv[1] : ".");
    snprintf(stand.folder, sizeof(stand.folder), "%s", temp_dir);
    setenv("A380X_NET_OFFLINE", temp_dir, 1);
    test_registration();
    test_slides_and_doors();
    test_announcements();
    test_recordings();
    test_radios_failures_sounds();
    test_frame();
    test_touch_and_devices();
    test_parts();
    test_presets();
    test_adirs_quick_align();
    test_page_cabin();
    test_page_fuel();
    test_page_ground();
    test_jet_bridges();
    test_page_push();
    test_page_flight();
    test_page_text();
    test_page_simbrief();
    test_turnaround_pilot();
    test_turnaround();
    test_replay();
    test_page_settings();
    test_page_power();
    test_pause_at_td();
    test_pause_autopilot();
    test_flypad_checklists();
    test_reload();
    test_page_files();
    test_messages();
    if (failures) { fprintf(stderr, "%d EFB adapter check(s) failed\n", failures); return 1; }
    printf("EFB adapter: two 1440x1000 cockpit devices, ordered touch with positionless release, web/native "
           "drawing, slides with door veto, radios, failures, sounds, presets, cabin, fuel, ground, tug, settings, checklists, "
           "frames (cold & dark, standby, NaN, cap) and reload passed (frame %ld bytes)\n", frame_size);
    return 0;
}
