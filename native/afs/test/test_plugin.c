/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380XAFS X-Plane boundary test: afs_plugin.c against a mock XPLM (no simulator). Checks every override lease
 * (taken only while needed, restored to the value found), X-Plane's AP kept off without a self-disconnect, the
 * command paths (FCU commands not consumed, X-Plane AP commands consumed), both flight-plan sources and their
 * sequencing, the state wire, and the in-flight gains (datarefs, gains.ini save / default / reload).
 * Usage: test_plugin <writable directory>   (the fake plugin folder for gains.ini) */
#include "../afs_plugin.c"
#include <assert.h>
#include <stdarg.h>

static int g_fail, g_checks;
#define CHECK(cond, ...) do { ++g_checks; if (!(cond)) { ++g_fail; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---------------------------------------------------------------------------------------------- */
/* Mock datarefs                                                                                    */
/* ---------------------------------------------------------------------------------------------- */
typedef struct {
    char name[128];
    int active, accessor;
    XPLMDataTypeID type;
    int i; float f; double d;
    float fa[512]; int ia[512]; int n;
    XPLMGetDatai_f ri; XPLMSetDatai_f wi; XPLMGetDataf_f rf; XPLMSetDataf_f wf; XPLMGetDatab_f rb;
    void *rctx, *wctx;
    int writes;
} MRef;
static MRef g_m[700];
static int g_mn;

static MRef *mfind(const char *n)
{
    int k;
    for (k = 0; k < g_mn; ++k) if (g_m[k].active && !strcmp(g_m[k].name, n)) return &g_m[k];
    return NULL;
}
static MRef *mraw(const char *n, XPLMDataTypeID t, int count)
{
    MRef *r = &g_m[g_mn++];
    assert(g_mn < (int)(sizeof(g_m) / sizeof(g_m[0])));
    memset(r, 0, sizeof(*r));
    snprintf(r->name, sizeof(r->name), "%s", n);
    r->active = 1; r->type = t; r->n = count;
    return r;
}
static MRef *M(const char *n) { MRef *r = mfind(n); if (!r) { printf("no mock dataref %s\n", n); exit(2); } return r; }
static void seti(const char *n, int v) { M(n)->i = v; }
static void setf(const char *n, float v) { M(n)->f = v; M(n)->d = v; }
static void setd(const char *n, double v) { M(n)->d = v; M(n)->f = (float)v; }
static void setfa(const char *n, int k, float v) { M(n)->fa[k] = v; }
static void setia(const char *n, int k, int v) { M(n)->ia[k] = v; }

XPLMDataRef XPLMFindDataRef(const char *n) { return (XPLMDataRef)mfind(n); }
XPLMDataTypeID XPLMGetDataRefTypes(XPLMDataRef r) { return ((MRef *)r)->type; }
int XPLMGetDatai(XPLMDataRef r) { MRef *m = (MRef *)r; return m->ri ? m->ri(m->rctx) : m->i; }
void XPLMSetDatai(XPLMDataRef r, int v) { MRef *m = (MRef *)r; ++m->writes; if (m->wi) m->wi(m->wctx, v); else m->i = v; }
float XPLMGetDataf(XPLMDataRef r) { MRef *m = (MRef *)r; return m->rf ? m->rf(m->rctx) : m->f; }
void XPLMSetDataf(XPLMDataRef r, float v)
{
    MRef *m = (MRef *)r;
    assert(isfinite(v));
    ++m->writes;
    if (m->wf) m->wf(m->wctx, v); else m->f = v;
}
double XPLMGetDatad(XPLMDataRef r) { return ((MRef *)r)->d; }
int XPLMGetDatavi(XPLMDataRef r, int *out, int off, int max)
{
    MRef *m = (MRef *)r;
    int k;
    if (!out) return m->n;
    for (k = 0; k < max && off + k < m->n; ++k) out[k] = m->ia[off + k];
    return k;
}
int XPLMGetDatavf(XPLMDataRef r, float *out, int off, int max)
{
    MRef *m = (MRef *)r;
    int k;
    if (!out) return m->n;
    for (k = 0; k < max && off + k < m->n; ++k) out[k] = m->fa[off + k];
    return k;
}
void XPLMSetDatavf(XPLMDataRef r, float *in, int off, int count)
{
    MRef *m = (MRef *)r;
    int k;
    ++m->writes;
    for (k = 0; k < count && off + k < 512; ++k) { assert(isfinite(in[k])); m->fa[off + k] = in[k]; }
}
int XPLMGetDatab(XPLMDataRef r, void *out, int off, int max)
{
    MRef *m = (MRef *)r;
    return m->rb ? m->rb(m->rctx, out, off, max) : 0;
}
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type, int writable,
    XPLMGetDatai_f ri, XPLMSetDatai_f wi, XPLMGetDataf_f rf, XPLMSetDataf_f wf,
    XPLMGetDatad_f rd_, XPLMSetDatad_f wd, XPLMGetDatavi_f ria, XPLMSetDatavi_f wia,
    XPLMGetDatavf_f rfa, XPLMSetDatavf_f wfa, XPLMGetDatab_f rb, XPLMSetDatab_f wb,
    void *rctx, void *wctx)
{
    MRef *m;
    (void)rd_; (void)wd; (void)ria; (void)wia; (void)rfa; (void)wfa; (void)wb;
    assert(!mfind(name));
    m = mraw(name, type, 0);
    m->accessor = 1;
    m->ri = ri; m->wi = writable ? wi : NULL; m->rf = rf; m->wf = writable ? wf : NULL; m->rb = rb;
    m->rctx = rctx; m->wctx = wctx;
    if (writable) assert(wi || wf);
    return (XPLMDataRef)m;
}
void XPLMUnregisterDataAccessor(XPLMDataRef r) { ((MRef *)r)->active = 0; }

/* ---------------------------------------------------------------------------------------------- */
/* Mock commands                                                                                    */
/* ---------------------------------------------------------------------------------------------- */
typedef struct { XPLMCommandCallback_f f; void *ctx; int live; } MHandler;
typedef struct { char name[128]; MHandler h[8]; int nh, sent, reached_xplane; } MCmd;
static MCmd g_c[128];
static int g_cn;

static MCmd *cfind(const char *n)
{
    int k;
    for (k = 0; k < g_cn; ++k) if (!strcmp(g_c[k].name, n)) return &g_c[k];
    return NULL;
}
static MCmd *cmake(const char *n)
{
    MCmd *c = cfind(n);
    if (c) return c;
    c = &g_c[g_cn++];
    assert(g_cn < 128);
    memset(c, 0, sizeof(*c));
    snprintf(c->name, sizeof(c->name), "%s", n);
    return c;
}
XPLMCommandRef XPLMCreateCommand(const char *n, const char *desc) { (void)desc; return (XPLMCommandRef)cmake(n); }
/* X-Plane's own commands always exist; aircraft commands only once created */
XPLMCommandRef XPLMFindCommand(const char *n) { return (XPLMCommandRef)(strncmp(n, "sim/", 4) ? cfind(n) : cmake(n)); }
void XPLMRegisterCommandHandler(XPLMCommandRef r, XPLMCommandCallback_f f, int before, void *ctx)
{
    MCmd *c = (MCmd *)r;
    assert(before == 1 && c->nh < 8);
    c->h[c->nh].f = f; c->h[c->nh].ctx = ctx; c->h[c->nh].live = 1; ++c->nh;
}
void XPLMUnregisterCommandHandler(XPLMCommandRef r, XPLMCommandCallback_f f, int before, void *ctx)
{
    MCmd *c = (MCmd *)r;
    int k;
    assert(before == 1);
    for (k = 0; k < c->nh; ++k) if (c->h[k].live && c->h[k].f == f && c->h[k].ctx == ctx) { c->h[k].live = 0; return; }
    assert(!"unregistering a handler that is not registered");
}
static int live_handlers(MCmd *c) { int k, n = 0; for (k = 0; k < c->nh; ++k) n += c->h[k].live; return n; }
static void xplane_default(MCmd *c);
static void phase(MCmd *c, XPLMCommandPhase ph)
{
    int k;
    for (k = 0; k < c->nh; ++k)
        if (c->h[k].live && !c->h[k].f((XPLMCommandRef)c, ph, c->h[k].ctx)) return;   /* consumed */
    if (ph == xplm_CommandBegin) { ++c->reached_xplane; xplane_default(c); }
}
void XPLMCommandOnce(XPLMCommandRef r)
{
    MCmd *c = (MCmd *)r;
    ++c->sent;
    phase(c, xplm_CommandBegin);
    phase(c, xplm_CommandEnd);
}
static void press(const char *n) { MCmd *c = cfind(n); if (!c) { printf("no command %s\n", n); exit(2); } XPLMCommandOnce((XPLMCommandRef)c); }

/* ---------------------------------------------------------------------------------------------- */
/* Mock processing, navigation, plugins, utilities                                                 */
/* ---------------------------------------------------------------------------------------------- */
static double g_now = 100.0;
static XPLMFlightLoop_f g_cb;
static int g_scheduled, g_destroyed;
static char g_plugin_path[1024];
static char g_log[200][300];
static int g_logn;

float XPLMGetElapsedTime(void) { return (float)g_now; }
XPLMFlightLoopID XPLMCreateFlightLoop(XPLMCreateFlightLoop_t *p)
{
    assert(p->structSize == (int)sizeof(*p) && p->callbackFunc && p->phase == xplm_FlightLoop_Phase_BeforeFlightModel);
    g_cb = p->callbackFunc;
    return (XPLMFlightLoopID)(intptr_t)1;
}
void XPLMDestroyFlightLoop(XPLMFlightLoopID id) { assert(id); g_destroyed = 1; g_cb = NULL; }
void XPLMScheduleFlightLoop(XPLMFlightLoopID id, float interval, int relative) { (void)id; (void)relative; g_scheduled = interval != 0.0f; }
void XPLMDebugString(const char *s)
{
    if (getenv("AFS_TEST_VERBOSE")) fputs(s, stdout);
    snprintf(g_log[g_logn % 200], sizeof(g_log[0]), "%s", s);
    ++g_logn;
}
static int logged(const char *needle)
{
    int k, n = g_logn < 200 ? g_logn : 200;
    for (k = 0; k < n; ++k) if (strstr(g_log[k], needle)) return 1;
    return 0;
}
void XPLMEnableFeature(const char *n, int e) { (void)n; (void)e; }
XPLMPluginID XPLMGetMyID(void) { return 77; }
void XPLMGetPluginInfo(XPLMPluginID id, char *name, char *path, char *sig, char *desc)
{
    (void)id; (void)name; (void)sig; (void)desc;
    if (path) strcpy(path, g_plugin_path);
}
XPLMPluginID XPLMFindPluginBySignature(const char *s) { (void)s; return XPLM_NO_PLUGIN_ID; }
void XPLMSendMessageToPlugin(XPLMPluginID p, int m, void *v) { (void)p; (void)m; (void)v; }
XPLMNavRef XPLMFindNavAid(const char *a, const char *b, float *la, float *lo, int *f, XPLMNavType t)
{ (void)a; (void)b; (void)la; (void)lo; (void)f; (void)t; return XPLM_NAV_NOT_FOUND; }
void XPLMGetNavAidInfo(XPLMNavRef r, XPLMNavType *t, float *la, float *lo, float *h, int *f, float *hd, char *id,
                       char *nm, char *rg)
{ (void)r; (void)t; (void)la; (void)lo; (void)h; (void)f; (void)hd; (void)id; (void)nm; (void)rg; }

/* X-Plane FMS: three fixes on the 47 N parallel, the aircraft at 8.00 E flying east */
static const float k_fms_lon[3] = { 7.5f, 7.9f, 8.5f };
static int g_fms_dest = 1, g_fms_dest_sets;
int XPLMCountFMSEntries(void) { return 3; }
int XPLMGetDestinationFMSEntry(void) { return g_fms_dest; }
void XPLMSetDestinationFMSEntry(int i) { g_fms_dest = i; ++g_fms_dest_sets; }
void XPLMGetFMSEntryInfo(int i, XPLMNavType *t, char *id, XPLMNavRef *r, int *alt, float *la, float *lo)
{
    if (t) *t = xplm_Nav_Fix;
    if (id) snprintf(id, 32, "FIX%d", i);
    if (r) *r = XPLM_NAV_NOT_FOUND;
    if (alt) *alt = 10000;
    if (la) *la = 47.0f;
    if (lo) *lo = k_fms_lon[i];
}

/* What X-Plane itself does when a command is not consumed (only what the test needs). */
static void xplane_default(MCmd *c)
{
    if (!strcmp(c->name, "sim/autopilot/servos_off_any")) { seti("sim/cockpit2/autopilot/servos_on", 0); seti("sim/cockpit2/autopilot/servos2_on", 0); }
    if (!strcmp(c->name, "sim/autopilot/autothrottle_hard_off")) seti("sim/cockpit2/autopilot/autothrottle_on", 0);
}

/* ---------------------------------------------------------------------------------------------- */
/* The A380XAvionics side of the flight-plan wire                                                   */
/* ---------------------------------------------------------------------------------------------- */
static A380XAfsFplnWire g_nw;
static int g_nw_valid, g_seq_writes, g_seq_last = -1;
static size_t nw_len(void) { return sizeof(A380XAfsFplnHeader) + (size_t)g_nw.h.count * sizeof(A380XAfsWireLeg); }
static int nw_read(void *ctx, void *out, int off, int max)
{
    size_t len = nw_len();
    (void)ctx;
    if (!g_nw_valid) return 0;
    if (!out) return (int)len;
    if (off < 0 || (size_t)off >= len) return 0;
    if ((size_t)max > len - (size_t)off) max = (int)(len - (size_t)off);
    memcpy(out, (const char *)&g_nw + off, (size_t)max);
    return max;
}
static int nw_seq_get(void *ctx) { (void)ctx; return g_nw.h.active_leg; }
static void nw_seq_set(void *ctx, int v)
{
    (void)ctx;
    ++g_seq_writes; g_seq_last = v;
    if (v > g_nw.h.active_leg && v < g_nw.h.count) { g_nw.h.active_leg = v; ++g_nw.h.serial; }   /* the FMS acknowledges */
}
static void nw_leg(int k, int type, double lon)
{
    A380XAfsWireLeg *l = &g_nw.leg[k];
    memset(l, 0, sizeof(*l));
    l->fix_lat = 47.0; l->fix_lon = lon;
    l->navaid_lat = l->navaid_lon = l->arc_lat = l->arc_lon = NAN;
    l->term_lat = 47.0; l->term_lon = lon;
    l->start_lat = l->start_lon = NAN;
    l->type = type;
    l->segment = A380X_AFS_SEG_ENROUTE;
    l->course_deg = l->theta_deg = l->rho_nm = l->arc_radius_nm = l->length_nm = l->length_min = NAN;
    l->vertical_angle_deg = l->rnp_nm = l->path_true_crs = l->cum_dist_nm = NAN;
    l->leg_dist_nm = k ? (float)((lon - (k == 1 ? 7.5 : 7.9)) * 60.0 * cos(47.0 * AFS_D2R)) : NAN;
    l->alt1_ft = l->alt2_ft = l->speed = l->hold_inbound_mag = l->hold_dist_nm = l->hold_time_min = NAN;
    l->navaid_station_var = NAN;
    snprintf(l->ident, sizeof(l->ident), "WPT%d", k);
}
static void native_side_up(void)
{
    MRef *f, *s;
    memset(&g_nw, 0, sizeof(g_nw));
    g_nw.h.magic = A380X_AFS_FPLN_MAGIC;
    g_nw.h.wire_version = A380X_AFS_WIRE_VERSION;
    g_nw.h.header_size = sizeof(A380XAfsFplnHeader);
    g_nw.h.leg_size = sizeof(A380XAfsWireLeg);
    g_nw.h.serial = 1;
    g_nw.h.plan_version = 5;
    g_nw.h.plan_exists = 1;
    g_nw.h.count = 4;
    g_nw.h.active_leg = 1;
    g_nw.h.first_missed = 4;
    g_nw.h.destination_leg = -1;
    g_nw.h.landing_elev_ft = g_nw.h.flex_temp_c = g_nw.h.dh_ft = g_nw.h.mda_ft = g_nw.h.gross_weight_kg = NAN;
    g_nw.h.origin_elev_ft = g_nw.h.dest_elev_ft = NAN;
    g_nw.h.dest_lat = g_nw.h.dest_lon = NAN;
    nw_leg(0, A380X_AFS_LEG_IF, 7.5);
    nw_leg(1, A380X_AFS_LEG_TF, 7.9);   /* passed: the aircraft is at 8.00 E flying east */
    nw_leg(2, A380X_AFS_LEG_TF, 8.5);
    nw_leg(3, A380X_AFS_LEG_TF, 9.0);
    g_nw_valid = 1;
    f = mraw(A380X_AFS_FPLN_DATAREF, xplmType_Data, 0); f->accessor = 1; f->rb = nw_read;
    s = mraw(A380X_AFS_SEQ_DATAREF, xplmType_Int, 0); s->accessor = 1; s->ri = nw_seq_get; s->wi = nw_seq_set;
}

/* ---------------------------------------------------------------------------------------------- */
/* The aircraft: X-Plane datarefs the plugin reads, airborne at 10000 ft, 250 kt, heading east      */
/* ---------------------------------------------------------------------------------------------- */
static int is_int_ref(const char *n)
{
    static const char *const ints[] = { "onground_any", "gear_handle_down", "paused", "is_in_replay", "servos_on",
        "servos2_on", "autothrottle_on", "avionics_power_on", "acf_num_engines", "nav1_frequency_hz",
        "nav1_display_horizontal", "nav1_display_vertical", "override_" };
    unsigned k;
    for (k = 0; k < sizeof(ints) / sizeof(ints[0]); ++k) if (strstr(n, ints[k])) return 1;
    return 0;
}
static void world_init(void)
{
    int k;
    for (k = 0; k < DR_COUNT; ++k) {
        const char *n = k_dr_names[k];
        if (strstr(n, "ENGN_running") || strstr(n, "joystick_axis_assignments")) mraw(n, xplmType_IntArray, strstr(n, "joystick") ? 500 : 16);
        else if (strstr(n, "ENGN_") || strstr(n, "bus_volts") || strstr(n, "throttle_ratio") || strstr(n, "joystick_axis_"))
            mraw(n, xplmType_FloatArray, strstr(n, "joystick") ? 500 : strstr(n, "bus_volts") ? 6 : 16);
        else if (strstr(n, "position/latitude") || strstr(n, "position/longitude") || strstr(n, "position/elevation"))
            mraw(n, xplmType_Double, 0);
        else mraw(n, is_int_ref(n) ? xplmType_Int : xplmType_Float, 0);
    }
    for (k = 0; k < W_COUNT; ++k) if (!mfind(k_w_names[k])) mraw(k_w_names[k], is_int_ref(k_w_names[k]) ? xplmType_Int : xplmType_Float, 0);
    setf("sim/cockpit2/gauges/indicators/airspeed_kts_pilot", 250.0f);
    setf("sim/cockpit2/gauges/indicators/mach_pilot", 0.45f);
    setf("sim/flightmodel/position/true_airspeed", 150.0f);
    setf("sim/cockpit2/gauges/indicators/altitude_ft_pilot", 10000.0f);
    setf("sim/cockpit2/gauges/indicators/radio_altimeter_height_ft_pilot", 2500.0f);
    setf("sim/flightmodel/position/theta", 2.5f);
    setf("sim/flightmodel/position/psi", 90.0f);
    setf("sim/flightmodel/position/true_psi", 90.0f);
    setf("sim/flightmodel/position/mag_psi", 88.0f);
    setf("sim/flightmodel/position/local_vx", 150.0f);
    setd("sim/flightmodel/position/latitude", 47.0);
    setd("sim/flightmodel/position/longitude", 8.0);
    setd("sim/flightmodel/position/elevation", 3048.0);
    setf("sim/flightmodel2/misc/AoA_angle_degrees", 3.0f);
    setf("sim/flightmodel/forces/g_nrml", 1.0f);
    setf("sim/flightmodel/weight/m_total", 450000.0f);
    seti("sim/cockpit2/controls/gear_handle_down", 0);
    setf("sim/time/sim_speed_actual", 1.0f);
    seti("sim/aircraft/engine/acf_num_engines", 4);
    seti("sim/cockpit2/switches/avionics_power_on", 1);
    setfa("sim/cockpit2/electrical/bus_volts", 0, 28.0f);
    for (k = 0; k < 4; ++k) {
        char n[64];
        setia("sim/flightmodel/engine/ENGN_running", k, 1);
        setfa("sim/flightmodel/engine/ENGN_N1_", k, 80.0f);
        setfa("sim/flightmodel/engine/ENGN_thro_use", k, 0.6f);
        snprintf(n, sizeof(n), "a380x/xp12/thrust/tla_%d", k + 1); setf(n, 25.0f);              /* CL detent */
        snprintf(n, sizeof(n), "a380x/xp12/thrust/engine_command_%d", k + 1); setf(n, 0.9f);    /* CL ceiling */
    }
    for (k = 0; k < 500; ++k) { setfa("sim/joystick/joystick_axis_maximum", k, 1.0f); setfa("sim/joystick/joystick_axis_values", k, 0.5f); }
    setia("sim/joystick/joystick_axis_assignments", 0, 1);   /* a centred physical pitch axis */
    setia("sim/joystick/joystick_axis_assignments", 1, 2);   /* roll */
}

static void frames(int n)
{
    int k;
    for (k = 0; k < n; ++k) { g_now += 0.05; assert(g_cb); g_cb(0.05f, 0.05f, k, NULL); }
}
static float dbg(const char *n) { char full[128]; snprintf(full, sizeof(full), "a380x/afs/debug/%s", n); return XPLMGetDataf((XPLMDataRef)M(full)); }

/* ---------------------------------------------------------------------------------------------- */
int main(int argc, char **argv)
{
    char name[256], sig[256], desc[256], ini[1200];
    MCmd *servos_off;
    int k, n_gain_refs = 0, writes0, thr_writes0;
    A380XAfsStateWire sw;
    uint32_t hb0;
    if (argc < 2) { printf("usage: test_plugin <writable directory>\n"); return 2; }
    snprintf(g_plugin_path, sizeof(g_plugin_path), "%s/mac_x64/A380XAFS.xpl", argv[1]);
    snprintf(ini, sizeof(ini), "%s/%s", argv[1], AFS_GAINS_FILE);
    remove(ini);
    world_init();

    /* ---- start: own datarefs and commands ---- */
    CHECK(XPluginStart(name, sig, desc) == 1, "XPluginStart");
    CHECK(!strcmp(sig, A380X_AFS_PLUGIN_SIGNATURE), "signature %s", sig);
    CHECK(mfind(A380X_AFS_STATE_DATAREF) != NULL, "state wire registered");
    CHECK(mfind("a380x/afs/fpln_source") && M("a380x/afs/fpln_source")->wi, "fpln_source writable");
    for (k = 0; k < g_mn; ++k) if (g_m[k].active && !strncmp(g_m[k].name, "a380x/afs/gain/", 15)) ++n_gain_refs;
    CHECK(n_gain_refs == afs_gains_count(), "%d gain datarefs for %d gains", n_gain_refs, afs_gains_count());
    CHECK(cfind("a380x/afs/gains_save") && cfind("a380x/afs/reset"), "own commands");

    /* ---- enable: X-Plane FMS fallback (no native wire yet), X-Plane's AP lease ---- */
    seti("sim/operation/override/override_autopilot", 0);
    CHECK(XPluginEnable() == 1 && g_scheduled, "XPluginEnable schedules the flight loop");
    CHECK(live_handlers(cfind("a380x/xp12/fcu/ap1_toggle")) == 1, "FCU command handler");
    CHECK(live_handlers(cfind("sim/autopilot/servos_off_any")) == 1, "X-Plane AP command handler");
    frames(40);
    CHECK(XPLMGetDatai(XPLMFindDataRef("sim/operation/override/override_autopilot")) == 1, "override_autopilot taken");
    CHECK(M("sim/operation/override/override_joystick_pitch")->i == 0 && M("sim/operation/override/override_throttles")->i == 0,
          "no control lease without AP / A-THR");
    CHECK(XPLMGetDatai(XPLMFindDataRef("a380x/afs/fpln_source_active")) == AFS_FPLN_XPLANE, "X-Plane FMS source in AUTO");
    CHECK(g_fms_dest == 2 && g_fms_dest_sets >= 1, "X-Plane FMS sequenced past the passed fix (destination entry %d)", g_fms_dest);

    /* ---- the state wire ---- */
    CHECK(XPLMGetDatab((XPLMDataRef)M(A380X_AFS_STATE_DATAREF), NULL, 0, 0) == (int)sizeof(A380XAfsStateWire), "state size");
    XPLMGetDatab((XPLMDataRef)M(A380X_AFS_STATE_DATAREF), &sw, 0, (int)sizeof(sw));
    hb0 = sw.heartbeat;
    CHECK(sw.magic == A380X_AFS_STATE_MAGIC && sw.wire_version == A380X_AFS_WIRE_VERSION && sw.state_size == sizeof(sw)
          && sw.initialized && sw.fd1, "state wire header (FD on at power-up, manual p.14)");
    frames(1);
    XPLMGetDatab((XPLMDataRef)M(A380X_AFS_STATE_DATAREF), &sw, 0, (int)sizeof(sw));
    CHECK(sw.heartbeat == hb0 + 1, "heartbeat +1 per frame");

    /* ---- the native FMS wire (A380XAvionics): preferred in AUTO, sequenced through sequence_to ---- */
    native_side_up();
    frames(50);   /* the plugin looks for late datarefs every 2 s */
    CHECK(XPLMGetDatai(XPLMFindDataRef("a380x/afs/fpln_source_active")) == AFS_FPLN_NATIVE, "native wire preferred in AUTO");
    CHECK(g_seq_writes >= 1 && g_seq_last == 2 && g_nw.h.active_leg == 2, "native sequencing request %d (writes %d)",
          g_seq_last, g_seq_writes);
    CHECK(g_seq_writes <= 3, "sequencing not repeated once acknowledged (%d writes)", g_seq_writes);
    g_nw.h.magic = 0;   /* a refused wire (other version): back to X-Plane's FMS */
    frames(2);
    CHECK(XPLMGetDatai(XPLMFindDataRef("a380x/afs/fpln_source_active")) == AFS_FPLN_XPLANE, "refused wire -> X-Plane FMS");
    g_nw.h.magic = A380X_AFS_FPLN_MAGIC;
    XPLMSetDatai(XPLMFindDataRef("a380x/afs/fpln_source"), AFS_FPLN_NATIVE);
    frames(2);
    CHECK(XPLMGetDatai(XPLMFindDataRef("a380x/afs/fpln_source_active")) == AFS_FPLN_NATIVE, "source forced NATIVE");
    XPLMSetDatai(XPLMFindDataRef("a380x/afs/fpln_source"), AFS_FPLN_AUTO);

    /* ---- AP1: sidestick lease while engaged; the stock AP is switched off without a self-disconnect ---- */
    frames(120);   /* > 5 s airborne (manual p.14) */
    writes0 = M("sim/joystick/yoke_pitch_ratio")->writes;
    press("a380x/xp12/fcu/ap1_toggle");
    frames(4);
    CHECK(dbg("ap1") == 1.0f, "AP1 engaged");
    CHECK(cfind("a380x/xp12/fcu/ap1_toggle")->reached_xplane == 1, "FCU commands are not consumed (A380XAvionics animates)");
    CHECK(M("sim/operation/override/override_joystick_pitch")->i == 1 && M("sim/operation/override/override_joystick_roll")->i == 1,
          "pitch / roll overrides held while the AP flies");
    CHECK(M("sim/joystick/yoke_pitch_ratio")->writes > writes0, "virtual sidestick written");
    servos_off = cfind("sim/autopilot/servos_off_any");
    k = servos_off->sent;
    seti("sim/cockpit2/autopilot/servos_on", 1);   /* someone engages X-Plane's own AP */
    frames(2);
    CHECK(servos_off->sent > k && M("sim/cockpit2/autopilot/servos_on")->i == 0, "X-Plane's AP switched off");
    CHECK(dbg("ap1") == 1.0f, "the plugin's own servos_off_any is not an instinctive disconnect");
    k = cfind("sim/autopilot/servos_toggle")->reached_xplane;
    press("sim/autopilot/servos_toggle");          /* the stock AP button = AP1 pb (consumed) */
    frames(2);
    CHECK(dbg("ap1") == 0.0f && cfind("sim/autopilot/servos_toggle")->reached_xplane == k, "stock AP button consumed as the AP1 pb");
    frames(2);
    CHECK(M("sim/operation/override/override_joystick_pitch")->i == 0 && M("sim/operation/override/override_joystick_roll")->i == 0
          && M("sim/joystick/yoke_pitch_ratio")->f == 0.0f, "sidestick lease released and centred");
    press("a380x/xp12/fcu/ap1_toggle");
    frames(2);
    setfa("sim/joystick/joystick_axis_values", 0, 0.95f);   /* the pilot pulls the stick hard: takeover */
    frames(6);
    CHECK(dbg("ap1") == 0.0f, "sidestick takeover disconnects the AP");
    setfa("sim/joystick/joystick_axis_values", 0, 0.5f);
    frames(2);

    /* ---- A/THR: throttle lease only while active, restored to the value found ---- */
    thr_writes0 = M("sim/flightmodel/engine/ENGN_thro_use")->writes;
    press("a380x/xp12/fcu/athr_toggle");
    frames(4);
    CHECK(dbg("athr_active") == 1.0f, "A/THR active with the levers in CL (manual p.15)");
    CHECK(M("sim/operation/override/override_throttles")->i == 1, "override_throttles taken");
    CHECK(M("sim/flightmodel/engine/ENGN_thro_use")->writes > thr_writes0, "throttles written");
    for (k = 0; k < 4; ++k) CHECK(M("sim/flightmodel/engine/ENGN_thro_use")->fa[k] <= 0.9f + 1e-4f, "throttle %d within the CL ceiling", k);
    press("sim/autopilot/autothrottle_off");   /* the stock A/T disconnect = instinctive pb */
    frames(2);
    CHECK(dbg("athr") == 0.0f && M("sim/operation/override/override_throttles")->i == 0, "instinctive disconnect: lease restored to 0");
    seti("sim/operation/override/override_throttles", 1);   /* the thrust-lever module holds the throttles */
    press("a380x/xp12/fcu/athr_toggle");
    frames(4);
    CHECK(dbg("athr_active") == 1.0f && M("sim/operation/override/override_throttles")->i == 1, "A/THR over a held override");
    press("a380x/xp12/fcu/athr_toggle");   /* FCU pb while active: THR LK, the thrust stays frozen */
    frames(2);
    XPLMGetDatab((XPLMDataRef)M(A380X_AFS_STATE_DATAREF), &sw, 0, (int)sizeof(sw));
    CHECK(dbg("athr") == 0.0f && sw.fma_a3 == AFS_A3_THR_LK && g_l_thr.held, "FCU pb disconnect: THR LK holds the thrust");
    for (k = 0; k < 4; ++k) { char n[64]; snprintf(n, sizeof(n), "a380x/xp12/thrust/tla_%d", k + 1); setf(n, 27.0f); }
    frames(2);
    XPLMGetDatab((XPLMDataRef)M(A380X_AFS_STATE_DATAREF), &sw, 0, (int)sizeof(sw));
    CHECK(sw.fma_a3 != AFS_A3_THR_LK && !g_l_thr.held && M("sim/operation/override/override_throttles")->i == 1,
          "lever moved: THR LK released, the other owner's override value (1) restored");
    for (k = 0; k < 4; ++k) { char n[64]; snprintf(n, sizeof(n), "a380x/xp12/thrust/tla_%d", k + 1); setf(n, 25.0f); }
    seti("sim/operation/override/override_throttles", 0);
    press("a380x/xp12/fcu/athr_toggle");
    frames(2);
    for (k = 0; k < 4; ++k) { char n[64]; snprintf(n, sizeof(n), "a380x/xp12/thrust/tla_%d", k + 1); setf(n, 0.0f); }
    frames(2);
    CHECK(dbg("athr") == 0.0f && !g_l_thr.held && M("sim/operation/override/override_throttles")->i == 0,
          "all levers at idle: A/THR off (manual p.15), lease restored to 0");
    for (k = 0; k < 4; ++k) { char n[64]; snprintf(n, sizeof(n), "a380x/xp12/thrust/tla_%d", k + 1); setf(n, 25.0f); }

    /* ---- gains in flight: dataref, save, defaults, reload ---- */
    {
        XPLMDataRef kv = XPLMFindDataRef("a380x/afs/gain/athr_kv");
        double def = *afs_gain_ptr(&g_afs.g, afs_gain_index("athr_kv"));
        FILE *fp;
        CHECK(kv != NULL, "gain dataref athr_kv");
        XPLMSetDataf(kv, 0.123f);
        CHECK(fabsf(XPLMGetDataf(kv) - 0.123f) < 1e-6f, "gain written in flight");
        XPLMSetDataf(kv, 1e9f);
        CHECK(XPLMGetDataf(kv) <= afs_gain_max(afs_gain_index("athr_kv")) + 1e-6, "gain clamped to its limit");
        XPLMSetDataf(kv, 0.123f);
        press("a380x/afs/gains_save");
        fp = fopen(ini, "r");
        CHECK(fp != NULL, "gains.ini written next to the platform folder (%s)", ini);
        if (fp) fclose(fp);
        press("a380x/afs/gains_default");
        CHECK(fabs(XPLMGetDataf(kv) - def) < 1e-6, "defaults restored");
        press("a380x/afs/gains_reload");
        CHECK(fabsf(XPLMGetDataf(kv) - 0.123f) < 1e-6f, "gains.ini read back");
        remove(ini);
    }

    /* ---- disable: every override back to the value found; stop: nothing left registered ---- */
    press("a380x/xp12/fcu/ap1_toggle");
    press("a380x/xp12/fcu/athr_toggle");
    frames(4);
    CHECK(M("sim/operation/override/override_joystick_pitch")->i == 1 && M("sim/operation/override/override_throttles")->i == 1,
          "AP and A/THR leases held before disable");
    XPluginDisable();
    CHECK(M("sim/operation/override/override_joystick_pitch")->i == 0 && M("sim/operation/override/override_joystick_roll")->i == 0
          && M("sim/operation/override/override_throttles")->i == 0 && M("sim/operation/override/override_autopilot")->i == 0,
          "disable restores every override");
    CHECK(live_handlers(cfind("a380x/xp12/fcu/ap1_toggle")) == 0 && live_handlers(cfind("sim/autopilot/servos_off_any")) == 0,
          "command handlers removed");
    seti("sim/operation/override/override_autopilot", 1);   /* another plugin owns X-Plane's AP override */
    XPluginEnable();
    frames(4);
    XPluginDisable();
    CHECK(M("sim/operation/override/override_autopilot")->i == 1, "a foreign override_autopilot stays set");
    XPluginStop();
    {
        int left = 0;
        for (k = 0; k < g_mn; ++k) if (g_m[k].active && g_m[k].accessor && !strncmp(g_m[k].name, "a380x/afs/", 10) &&
                                       strncmp(g_m[k].name, "a380x/afs/wire/fpln", 19) && strncmp(g_m[k].name, "a380x/afs/wire/seq", 18)) ++left;
        CHECK(left == 0, "%d own datarefs left after stop", left);
    }
    CHECK(g_destroyed, "flight loop destroyed");
    CHECK(logged("A380X AFS: "), "log lines go to Log.txt with the prefix");

    printf("afs plugin boundary test: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
