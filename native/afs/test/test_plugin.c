/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380XAFS X-Plane boundary test: afs_plugin.c against a mock XPLM (no simulator). Checks every override lease
 * (taken only while needed, restored to the value found), X-Plane's AP kept off without a self-disconnect, the
 * command paths (FCU commands not consumed, X-Plane AP commands consumed), both flight-plan sources and their
 * sequencing, the state wire, the in-flight gains (datarefs, gains.ini save / default / reload), and that the ILS found with
 * few searches is the one that a search in every second would find.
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
    XPLMGetDatai_f ri; XPLMSetDatai_f wi; XPLMGetDataf_f rf; XPLMSetDataf_f wf; XPLMGetDatab_f rb; XPLMSetDatab_f wb;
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
void XPLMSetDatab(XPLMDataRef r, void *in, int off, int n) { MRef *m = (MRef *)r; if (m->wb) m->wb(m->wctx, in, off, n); }
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type, int writable,
    XPLMGetDatai_f ri, XPLMSetDatai_f wi, XPLMGetDataf_f rf, XPLMSetDataf_f wf,
    XPLMGetDatad_f rd_, XPLMSetDatad_f wd, XPLMGetDatavi_f ria, XPLMSetDatavi_f wia,
    XPLMGetDatavf_f rfa, XPLMSetDatavf_f wfa, XPLMGetDatab_f rb, XPLMSetDatab_f wb,
    void *rctx, void *wctx)
{
    MRef *m;
    (void)rd_; (void)wd; (void)ria; (void)wia; (void)rfa; (void)wfa;
    assert(!mfind(name));
    m = mraw(name, type, 0);
    m->accessor = 1;
    m->ri = ri; m->wi = writable ? wi : NULL; m->rf = rf; m->wf = writable ? wf : NULL; m->rb = rb; m->wb = writable ? wb : NULL;
    m->rctx = rctx; m->wctx = wctx;
    if (writable) assert(wi || wf || wb);
    return (XPLMDataRef)m;
}
void XPLMUnregisterDataAccessor(XPLMDataRef r) { ((MRef *)r)->active = 0; }

/* ---------------------------------------------------------------------------------------------- */
/* Mock commands                                                                                    */
/* ---------------------------------------------------------------------------------------------- */
typedef struct { XPLMCommandCallback_f f; void *ctx; int live; } MHandler;
typedef struct { char name[128], text[128]; MHandler h[8]; int nh, sent, reached_xplane; } MCmd;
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
XPLMCommandRef XPLMCreateCommand(const char *n, const char *desc)
{
    MCmd *c = cmake(n);
    if (!c->text[0]) snprintf(c->text, sizeof(c->text), "%s", desc);     /* the first plugin names it */
    return (XPLMCommandRef)c;
}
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
/* a runway 09/27 of 3.5 km on the 47 N parallel, threshold 09 at 8.45 E; both ends with one frequency */
static int g_loc_freq, g_one_end;
static const struct { XPLMNavType type; float lon, hdg; } k_nav[4] = {
    { xplm_Nav_ILS, 8.500f, 90.0f }, { xplm_Nav_GlideSlope, 8.454f, 300090.0f }, { xplm_Nav_ILS, 8.446f, 270.0f }, { xplm_Nav_GlideSlope, 8.492f, 300270.0f } };
/* or a country of runways with an ILS at one end or both (ils_country) */
static struct { XPLMNavType type; int freq; float lat, lon, hdg; } g_nav[2000];
static int g_navs, g_searches;
XPLMNavRef XPLMFindNavAid(const char *a, const char *b, float *la, float *lo, int *f, XPLMNavType t)
{
    int k, best = XPLM_NAV_NOT_FOUND;
    double nearest = 1e9;
    (void)a; (void)b;
    ++g_searches;
    for (k = 0; k < g_navs; ++k) {
        double d;
        if (g_nav[k].freq != *f || !(t & g_nav[k].type) || (d = afs_gc_dist_nm(*la, *lo, g_nav[k].lat, g_nav[k].lon)) >= nearest) continue;
        nearest = d; best = k;
    }
    if (g_navs) return best;
    for (k = 0; k < (g_one_end ? 2 : 4); ++k)
        if (g_loc_freq && *f == g_loc_freq && (t & k_nav[k].type) && (best < 0 || fabsf(k_nav[k].lon - *lo) < fabsf(k_nav[best].lon - *lo))) best = k;
    return best;
}
void XPLMGetNavAidInfo(XPLMNavRef r, XPLMNavType *t, float *la, float *lo, float *h, int *f, float *hd, char *id,
                       char *nm, char *rg)
{
    (void)t; (void)id; (void)nm; (void)rg;
    if (g_navs) { if (la) *la = g_nav[r].lat; if (lo) *lo = g_nav[r].lon; if (h) *h = 100; if (f) *f = g_nav[r].freq; if (hd) *hd = g_nav[r].hdg; return; }
    if (la) *la = 47.0f; if (lo) *lo = k_nav[r].lon; if (h) *h = 0; if (f) *f = g_loc_freq; if (hd) *hd = k_nav[r].hdg;
}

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
        "nav1_display_horizontal", "nav1_display_vertical", "override_", "heading_mode", "altitude_mode" };
    unsigned k;
    for (k = 0; k < sizeof(ints) / sizeof(ints[0]); ++k) if (strstr(n, ints[k])) return 1;
    return 0;
}
static void world_init(void)
{
    int k;
    for (k = 0; k < DR_COUNT; ++k) {
        const char *n = k_dr_names[k];
        if (!strcmp(n, A380X_AFS_LAW_DATAREF)) continue;   /* A380XAvionics is not there yet */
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
    setf("sim/flightmodel/position/true_theta", 2.5f);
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
    for (k = 0; k < n; ++k) {
        g_now += 0.05;
        setf("sim/time/total_flight_time_sec", (float)g_now);   /* the laws run on X-Plane's simulated time */
        assert(g_cb); g_cb(0.05f, 0.05f, k, NULL);
    }
}
/* The same while the simulator is paused: only the wall clock runs. */
static void paused_frames(int n)
{
    int k;
    seti("sim/time/paused", 1);
    for (k = 0; k < n; ++k) { g_now += 0.05; g_cb(0.05f, 0.05f, k, NULL); }
    seti("sim/time/paused", 0);
}
static int note_serial(void) { return XPLMGetDatai((XPLMDataRef)M(A380X_AFS_NOTICE_SERIAL_DATAREF)); }
static const char *note(void)
{
    static char t[AFS_NOTE_LEN];
    XPLMGetDatab((XPLMDataRef)M(A380X_AFS_NOTICE_DATAREF), t, 0, (int)sizeof(t));
    return t;
}
static void levers(float tla) { int k; for (k = 1; k <= 4; ++k) { char n[64]; snprintf(n, sizeof(n), "a380x/xp12/thrust/tla_%d", k); setf(n, tla); } }
static float fcu_value(int i) { return XPLMGetDataf((XPLMDataRef)M(a380x_afs_set_name(i))); }
static void set_fcu(int i, float v)
{
    MRef *m = M(a380x_afs_set_name(i));
    m->wf(m->wctx, v);          /* X-Plane passes any number, also NaN */
}
static float dbg(const char *n) { char full[128]; snprintf(full, sizeof(full), "a380x/afs/debug/%s", n); return XPLMGetDataf((XPLMDataRef)M(full)); }

/* ---------------------------------------------------------------------------------------------- */
/* The ILS with few searches (ils_outdated) against a search in every second                        */
/* ---------------------------------------------------------------------------------------------- */
#define ILS_FREQ "sim/cockpit2/radios/actuators/nav1_frequency_hz"
#define ILS_RECEIVED "sim/cockpit2/radios/indicators/nav1_display_horizontal"
static unsigned g_seed = 5;
static double rnd(double a, double b) { g_seed = g_seed * 1103515245u + 12345u; return a + (b - a) * (double)(g_seed >> 8 & 0xffff) / 65536.0; }
static void ils_country(void)
{
    int k;
    for (k = 0; k < 330; ++k) {   /* 13 channels: one frequency comes again every 150 nm or so; half of the runways have an ILS at both ends, most of them on one frequency */
        const double lat = rnd(40, 54), lon = rnd(0, 20), crs = rnd(0, 180);
        const int freq = 10810 + 20 * (int)rnd(0, 13), two = k & 1, same = rnd(0, 1) < 0.7;
        int end;
        for (end = 0; end <= two; ++end) {
            const double c = crs + 180.0 * end;
            const int f = end && !same ? 10810 + 20 * (int)rnd(0, 13) : freq;
            double tla, tlo, la, lo;
            afs_gc_dest(lat, lon, c + 180.0, 0.9, &tla, &tlo);   /* the threshold; 1.8 nm of runway */
            afs_gc_dest(tla, tlo, c, 1.95, &la, &lo);
            g_nav[g_navs].type = xplm_Nav_ILS; g_nav[g_navs].freq = f; g_nav[g_navs].lat = (float)la; g_nav[g_navs].lon = (float)lo; g_nav[g_navs++].hdg = (float)c;
            afs_gc_dest(tla, tlo, c, 0.17, &la, &lo);
            g_nav[g_navs].type = xplm_Nav_GlideSlope; g_nav[g_navs].freq = f; g_nav[g_navs].lat = (float)la; g_nav[g_navs].lon = (float)lo; g_nav[g_navs++].hdg = (float)(300000.0 + c);
        }
    }
}
typedef struct { int freq, loc, gs, near_plan; double t, v[7], lat, lon, hdg; AfsRunway rwy; } IlsFound;
static IlsFound ils_get(void)
{
    IlsFound f = { g_ils_freq, g_have_loc, g_have_gs, g_ils_near_plan, g_ils_t, { g_loc_lat, g_loc_lon, g_loc_crs, g_gs_lat, g_gs_lon, g_gs_elev_ft, g_gs_angle },
                   g_ils_lat, g_ils_lon, g_ils_hdg, g_ils_rwy };
    return f;
}
static void ils_put(const IlsFound *f)
{
    g_ils_freq = f->freq; g_have_loc = f->loc; g_have_gs = f->gs; g_ils_near_plan = f->near_plan; g_ils_t = f->t;
    g_loc_lat = f->v[0]; g_loc_lon = f->v[1]; g_loc_crs = f->v[2]; g_gs_lat = f->v[3]; g_gs_lon = f->v[4]; g_gs_elev_ft = f->v[5]; g_gs_angle = f->v[6];
    g_ils_lat = f->lat; g_ils_lon = f->lon; g_ils_hdg = f->hdg; g_ils_rwy = f->rwy;
}
/* 0: the plugin's rule, 1: one search every 10 s as it was until December 2026. Searches; seconds with another ILS than a new
 * search finds, the longest run of them */
static int g_ils_n[2], g_ils_late[2], g_ils_run[2], g_ils_worst[2], g_ils_seen;
static void ils_second(double lat, double lon, double hdg, double ft)
{
    static IlsFound tens = { .freq = -1 };
    IlsFound own;
    AfsSensors s[3];
    int k, n = g_searches;
    const int freq = (int)rd(DR_NAV1_FREQ, 0);
    double nearest = 1e9;
    for (k = 0; k < g_navs; ++k) if (g_nav[k].freq == freq) nearest = fmin(nearest, afs_gc_dist_nm(lat, lon, g_nav[k].lat, g_nav[k].lon));
    seti(ILS_RECEIVED, nearest < 25.0);
    memset(s, 0, sizeof(s));
    for (k = 0; k < 3; ++k) { s[k].lat = lat; s[k].lon = lon; s[k].hdg_true = hdg; s[k].elev_ft = ft; }
    g_now += 1.0;
    read_ils(&s[0], g_now); g_ils_n[0] += g_searches - n; own = ils_get();
    n = g_searches;
    ils_put(&tens);
    if (freq != g_ils_freq || g_now - g_ils_t > 10.0) { find_ils(freq, lat, lon, hdg, g_now); tens = ils_get(); }
    g_ils_n[1] += g_searches - n;
    { double t = g_ils_t; g_ils_t = g_now; g_ils_rwy = g_rwy; read_ils(&s[1], g_now); g_ils_t = t; }
    find_ils(freq, lat, lon, hdg, g_now); read_ils(&s[2], g_now);
    ils_put(&own);
    for (k = 0; k < 2; ++k) {
        const AfsSensors *a = &s[k], *b = &s[2];
        const int same = a->loc_valid == b->loc_valid && a->gs_valid == b->gs_valid && (!b->gs_valid || a->gs_dev_ft == b->gs_dev_ft) &&
                         (!b->loc_valid || (a->loc_lat == b->loc_lat && a->loc_lon == b->loc_lon && a->loc_xtk_m == b->loc_xtk_m));
        g_ils_late[k] += !same; g_ils_run[k] = same ? 0 : g_ils_run[k] + 1;
        if (g_ils_run[k] > g_ils_worst[k]) g_ils_worst[k] = g_ils_run[k];
    }
    g_ils_seen += s[2].loc_valid;
}
static void test_ils_search(void)
{
    const AfsRunway plan = g_rwy;
    int flight, t, k, seconds = 0, n;
    ils_country();
    seti("sim/cockpit2/radios/indicators/nav1_display_vertical", 1);
    /* all over the country: about an ILS and past it, a new frequency now and then, without and with a runway in the flight plan */
    for (flight = 0; flight < 80; ++flight) {
        const double kt = flight % 3 ? rnd(140, 250) : rnd(400, 500);
        const int own = 2 * (int)rnd(0, g_navs / 2);
        double lat, lon, hdg = rnd(0, 360), to = hdg;
        afs_gc_dest(g_nav[own].lat, g_nav[own].lon, rnd(0, 360), rnd(3, 60), &lat, &lon);
        memset(&g_rwy, 0, sizeof(g_rwy));
        if (flight % 4 == 1) {
            g_rwy.valid = 1; g_rwy.course = g_nav[own].hdg; g_rwy.length_m = 3333.0;
            afs_gc_dest(g_nav[own].lat, g_nav[own].lon, g_rwy.course + 180.0, 1.95, &g_rwy.lat, &g_rwy.lon);
        }
        for (t = 0; t < 1500; ++t, ++seconds) {
            if (t % 750 == 0) seti(ILS_FREQ, t ? 10810 + 20 * (int)rnd(0, 13) : g_nav[own].freq);
            if (t % 100 == 0) to = hdg + (t % 200 ? rnd(-180, 180) : afs_wrap180(afs_gc_brg(lat, lon, g_nav[own].lat, g_nav[own].lon) + rnd(-20, 20) - hdg));
            hdg += fmax(-2.0, fmin(2.0, to - hdg));
            afs_gc_dest(lat, lon, hdg, kt / 3600.0, &lat, &lon);
            ils_second(lat, lon, afs_wrap360(hdg), 3000.0);
        }
    }
    printf("ILS searches in %.0f h of flight: %d instead of %d; another ILS than a new search finds for %d (%d) of %d s, at most %d (%d) s at a time\n",
           seconds / 3600.0, g_ils_n[0], g_ils_n[1], g_ils_late[0], g_ils_late[1], g_ils_seen, g_ils_worst[0], g_ils_worst[1]);
    CHECK(g_ils_seen > seconds / 20, "a localizer in reach for %d s only", g_ils_seen);
    CHECK(g_ils_late[0] <= g_ils_late[1] * 1.2 && g_ils_worst[0] <= 15, "late for %d s, %d s at a time", g_ils_late[0], g_ils_worst[0]);
    CHECK(g_ils_n[0] < g_ils_n[1] / 2, "%d searches", g_ils_n[0]);
    for (flight = 0; flight < 40; ++flight) {   /* automatic landings: the runway of the flight plan, from 60 nm to the end of the roll-out */
        const int own = 2 * (int)rnd(0, g_navs / 2);
        double lat, lon, d;
        memset(&g_rwy, 0, sizeof(g_rwy));
        g_rwy.valid = 1; g_rwy.course = g_nav[own].hdg; g_rwy.length_m = 3333.0;
        afs_gc_dest(g_nav[own].lat, g_nav[own].lon, g_rwy.course + 180.0, 1.95, &g_rwy.lat, &g_rwy.lon);
        seti(ILS_FREQ, g_nav[own].freq);
        g_ils_late[0] = 0; n = -1;
        for (d = 60.0; d > -1.6; d -= 0.04) {
            afs_gc_dest(g_rwy.lat, g_rwy.lon, g_rwy.course + (d > 0 ? 180.0 : 0.0), fabs(d), &lat, &lon);
            ils_second(lat, lon, afs_wrap360(g_rwy.course), fmax(50.0, d * 318.0));
            if (n < 0 && d < 39.0) n = g_ils_n[0];
        }
        CHECK(!g_ils_late[0] && g_ils_n[0] == n, "automatic landing %d: %d s with another ILS, %d searches on the approach", flight, g_ils_late[0], g_ils_n[0] - n);
    }
    memset(&g_rwy, 0, sizeof(g_rwy));
    for (k = 0; k + 2 < g_navs; k += 2) {   /* a runway with one frequency for both ends, and no other one with it for 80 nm */
        int m, alone = g_nav[k].freq == g_nav[k + 2].freq && fabs(afs_wrap180(g_nav[k].hdg - g_nav[k + 2].hdg)) > 179.0;
        for (m = 0; m < g_navs; ++m) alone &= g_nav[m].freq != g_nav[k].freq || afs_gc_dist_nm(g_nav[k].lat, g_nav[k].lon, g_nav[m].lat, g_nav[m].lon) > 80.0 || (m >= k && m < k + 4);
        if (alone) break;
    }
    {   /* parked in the middle of it, then turned round */
        const double lat = (g_nav[k].lat + g_nav[k + 2].lat) / 2.0, lon = (g_nav[k].lon + g_nav[k + 2].lon) / 2.0;
        seti(ILS_FREQ, g_nav[k].freq);
        for (t = 0; t < 12; ++t) ils_second(lat, lon, g_nav[k].hdg, 100.0);
        n = g_ils_n[0];
        for (t = 0; t < 600; ++t) ils_second(lat, lon, g_nav[k].hdg, 100.0);
        CHECK(g_ils_n[0] == n && fabs(afs_wrap180(g_loc_crs - g_nav[k].hdg)) < 0.1, "parked for 10 minutes: %d searches, course %.0f", g_ils_n[0] - n, g_loc_crs);
        for (t = 0; t < 12; ++t) ils_second(lat, lon, g_nav[k + 2].hdg, 100.0);
        CHECK(g_ils_n[0] > n && fabs(afs_wrap180(g_loc_crs - g_nav[k + 2].hdg)) < 0.1, "turned round on the runway: course %.0f", g_loc_crs);
    }
    seti(ILS_FREQ, 11320); n = g_ils_n[0];
    for (t = 0; t < 600; ++t) ils_second(47.0 + t * 0.002, 8.0, 0.0, 30000.0);
    CHECK(g_ils_n[0] == n && !g_have_loc, "a VOR: %d searches", g_ils_n[0] - n);
    seti(ILS_FREQ, g_nav[4].freq); ils_second(NAN, NAN, 10.0, 100.0);   /* tuned before there is a position */
    for (t = 0; t < 12; ++t) ils_second(g_nav[4].lat, g_nav[4].lon, g_nav[4].hdg, 100.0);
    CHECK(!g_ils_run[0] && g_have_loc, "found once there is a position");
    seti(ILS_RECEIVED, 0); seti("sim/cockpit2/radios/indicators/nav1_display_vertical", 0);
    seti(ILS_FREQ, 0); g_navs = 0; g_rwy = plan;
}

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

    /* ---- is the tuned localizer the flight plan runway's own? (centreline() in afs_fg.c) ---- */
    g_nw.h.rwy_valid = 1; g_nw.h.rwy_lat = 47.0; g_nw.h.rwy_lon = 8.45; g_nw.h.rwy_course_true = 90.0f; g_nw.h.rwy_length_m = 3500.0f;
    for (k = 0; k < 3; ++k) {
        static const float mhz[3] = { 110.90f, 109.30f, 0.0f };
        g_loc_freq = 11090; seti("sim/cockpit2/radios/actuators/nav1_frequency_hz", g_loc_freq);
        g_nw.h.rwy_ls_mhz[2] = mhz[k]; ++g_nw.h.serial; ++g_nw.h.plan_version;
        frames(3);
        CHECK(fabsf(dbg("rwy_xtk_m")) < 120.0f /* 34 km on the parallel */ && dbg("rwy_ls") == (k == 0 ? 1.0f : k == 1 ? -1.0f : 0.0f), "runway's LS %.2f, tuned 110.90: %g", mhz[k], dbg("rwy_ls"));
    }
    seti("sim/cockpit2/radios/indicators/nav1_display_horizontal", 1); seti("sim/cockpit2/radios/indicators/nav1_display_vertical", 1);
    /* both ends on one frequency (EGLL, KJFK): this end's localizer and glide slope, whatever runway the flight plan has */
    for (k = 0; k < 4; ++k) {
        static float alone;
        g_one_end = k == 0;
        g_nw.h.rwy_valid = k != 2; if (k == 3) { g_nw.h.rwy_lat = 40.6; g_nw.h.rwy_lon = -73.8; }   /* the plan's, the same, none, KJFK */
        ++g_nw.h.serial; ++g_nw.h.plan_version;
        seti("sim/cockpit2/radios/actuators/nav1_frequency_hz", 0); frames(2);   /* tuned again: a new search */
        seti("sim/cockpit2/radios/actuators/nav1_frequency_hz", g_loc_freq); frames(3);
        if (k == 0) alone = dbg("gs_dev_ft");
        CHECK(dbg("loc_valid") == 1.0f && fabsf(dbg("gs_dev_ft") - alone) < 5.0f && fabsf(alone) > 100.0f, "shared ILS frequency, case %d: localizer %g, glide slope %.0f ft, alone %.0f ft", k, dbg("loc_valid"), dbg("gs_dev_ft"), alone);
    }
    seti("sim/cockpit2/radios/indicators/nav1_display_horizontal", 0); seti("sim/cockpit2/radios/indicators/nav1_display_vertical", 0);
    g_loc_freq = 0; seti("sim/cockpit2/radios/actuators/nav1_frequency_hz", 0); g_nw.h.rwy_valid = 0; g_nw.h.rwy_ls_mhz[2] = 0; ++g_nw.h.serial; ++g_nw.h.plan_version;
    frames(3);

    test_ils_search();
    frames(3);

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

    /* ---- the flight law of A380XAvionics takes the orders: no yoke lease, the sidesticks stay where they are (p.4) ---- */
    {
        MRef *ready = mraw(A380X_AFS_LAW_DATAREF, xplmType_Int, 0);
        ready->i = 1;
        frames(50);   /* late datarefs are looked up every 2 s */
        writes0 = M("sim/joystick/yoke_pitch_ratio")->writes;
        press("a380x/xp12/fcu/ap1_toggle");
        frames(10);
        XPLMGetDatab((XPLMDataRef)M(A380X_AFS_STATE_DATAREF), &sw, 0, (int)sizeof(sw));
        CHECK(dbg("ap1") == 1.0f && sw.ap_controls && sw.law_orders, "AP1 through the flight law (ap_controls %d, law_orders %d)",
              sw.ap_controls, sw.law_orders);
        CHECK(M("sim/operation/override/override_joystick_pitch")->i == 0 && M("sim/operation/override/override_joystick_roll")->i == 0
              && M("sim/joystick/yoke_pitch_ratio")->writes == writes0, "no yoke lease, sidestick not moved");
        CHECK(isfinite(sw.law_nz) && fabsf(sw.law_nz) <= 0.25f && isfinite(sw.law_bank_deg) && fabsf(sw.law_bank_deg) <= 33.0f
              && sw.law_nz_rate > 0 && sw.law_roll_rate > 0 && sw.law_roll_acc > 0,
              "orders on the wire: nz %+.3f bank %.1f", (double)sw.law_nz, (double)sw.law_bank_deg);
        ready->i = 0;
        frames(5);
        CHECK(dbg("ap1") == 1.0f, "a quarter of a second without the law does not drop the AP");
        frames(20);
        CHECK(dbg("ap1") == 0.0f, "the AP disconnects when the law is gone");
        press("a380x/xp12/fcu/ap1_toggle");
        frames(4);
        CHECK(dbg("ap1") == 0.0f, "no AP without the law");
        ready->i = 1; frames(4);
        press("a380x/xp12/fcu/ap1_toggle"); frames(10);
        CHECK(dbg("ap1") == 1.0f, "AP1 again");
        press("a380x/xp12/fcu/ap1_toggle"); frames(10);
        press("sim/autopilot/servos_off_any"); frames(4);   /* silence the warning */
        ready->active = 0; g_dr[DR_LAW_READY] = NULL;       /* the rest of the test is without A380XAvionics again */
        frames(50);
    }

    /* ---- A/THR: throttle lease only while active, restored to the value found ---- */
    thr_writes0 = M("sim/flightmodel/engine/ENGN_thro_use")->writes;
    press("a380x/xp12/fcu/athr_toggle");
    frames(4);
    CHECK(dbg("athr_active") == 1.0f, "A/THR active with the levers in CL (manual p.15)");
    CHECK(M("sim/operation/override/override_throttles")->i == 1, "override_throttles taken");
    CHECK(M("sim/flightmodel/engine/ENGN_thro_use")->writes > thr_writes0, "throttles written");
    for (k = 0; k < 4; ++k) CHECK(M("sim/flightmodel/engine/ENGN_thro_use")->fa[k] <= 0.9f + 1e-4f, "throttle %d within the CL ceiling", k);
    for (k = 0; k < 4; ++k) CHECK(fabsf(M("sim/flightmodel/engine/ENGN_thro_use")->fa[k] - 0.6f) < 0.05f, "throttle %d goes on from what the engine got (a380x_spool.h)", k);
    CHECK(M("sim/flightmodel/engine/ENGN_thro_use")->fa[0] != M("sim/flightmodel/engine/ENGN_thro_use")->fa[1], "four engines, not one");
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

    /* The avionics plugin holds the override (1), A/THR takes it over, and the avionics gives its own up meanwhile (switched off and on in Plugin
     * Admin). Nothing to hand back then: a 1 that belongs to nobody would leave the levers dead until the aircraft is loaded again. */
    seti("sim/operation/override/override_throttles", 1);
    press("a380x/xp12/fcu/athr_toggle");
    frames(2);
    CHECK(dbg("athr_active") == 1.0f && g_l_thr.held && g_l_thr.prev == 1, "A/THR over the avionics plugin's override");
    seti("sim/operation/override/override_throttles", 0);
    press("sim/autopilot/autothrottle_off");
    frames(2);
    CHECK(!g_l_thr.held && M("sim/operation/override/override_throttles")->i == 0, "an override given up meanwhile is not taken up again (%d)", M("sim/operation/override/override_throttles")->i);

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
        press("a380x/afs/gains_default");
        fp = fopen(ini, "w");
        if (fp) { fprintf(fp, "# A380X AFS gains\nathr_kv            = 0.123\n"); fclose(fp); }
        press("a380x/afs/gains_reload");
        CHECK(fabs(XPLMGetDataf(kv) - def) < 1e-6, "a gains.ini of an older plugin (no version) is not used");
        fp = fopen(ini, "w");
        if (fp) { fprintf(fp, "version = %d\nathr_kv = 0.123\n", AFS_GAINS_VERSION + 1); fclose(fp); }
        press("a380x/afs/gains_reload");
        CHECK(fabs(XPLMGetDataf(kv) - def) < 1e-6, "nor one of another version");
        remove(ini);
    }

    /* ---- a situation file (docs/SITUATIONS.md): the autopilot goes on as it was when the block was read ---- */
    {
        XPLMDataRef r = XPLMFindDataRef(A380X_AFS_SITUATION_DATAREF);
        unsigned char *block, junk[64];
        int n, modes;
        if (dbg("ap1") == 1.0f) { press("a380x/xp12/fcu/ap1_toggle"); frames(10); press("sim/autopilot/servos_off_any"); frames(4); }
        press("a380x/xp12/fcu/ap1_toggle"); press("a380x/xp12/fcu/athr_toggle"); frames(4);
        CHECK(dbg("ap1") == 1.0f && dbg("athr") == 1.0f && r, "AP1 and A/THR on, the block is there");
        modes = (int)g_afs.thr * 100 + (int)g_afs.vert;
        n = XPLMGetDatab(r, NULL, 0, 0);
        block = malloc((size_t)n + 1);
        CHECK(n > 1000 && n < 100000 && XPLMGetDatab(r, block, 0, n) == n, "a block of %d bytes", n);
        press("a380x/xp12/fcu/ap1_toggle"); press("a380x/xp12/fcu/athr_toggle"); frames(4);
        press("sim/autopilot/servos_off_any"); frames(4);
        CHECK(dbg("ap1") == 0.0f && dbg("athr") == 0.0f, "both off");
        for (k = 0; k < (int)sizeof junk; ++k) junk[k] = (unsigned char)(k * 37);
        XPLMSetDatab(r, junk, 0, sizeof junk);
        CHECK(!XPLMGetDatai(r), "something else does not fit");
        XPLMSetDatab(r, block, 0, n / 2);
        CHECK(!XPLMGetDatai(r), "half a block does not fit");
        frames(4);
        CHECK(dbg("ap1") == 0.0f && dbg("athr") == 0.0f, "and changes nothing");
        XPLMSetDatab(r, block, 0, n);
        CHECK(XPLMGetDatai(r) == 1 && dbg("ap1") == 0.0f, "the block fits, and is used in the next frame");
        frames(4);
        CHECK(dbg("ap1") == 1.0f && dbg("athr") == 1.0f && (int)g_afs.thr * 100 + (int)g_afs.vert == modes, "AP1 and A/THR as saved");
        free(block);
        press("a380x/xp12/fcu/ap1_toggle"); press("a380x/xp12/fcu/athr_toggle"); frames(4);
        press("sim/autopilot/servos_off_any"); frames(4);
    }

    /* ---- the A380's buses: on the ram air turbine AP 1 lives, AP 2 does not ---- */
    if (dbg("ap1") == 1.0f) { press("a380x/xp12/fcu/ap1_toggle"); frames(10); press("sim/autopilot/servos_off_any"); frames(4); }
    {
        const char *net = "a380x/xp12/elec/network_active", *b1 = "a380x/xp12/elec/bus/dc_ess_inflt_powered", *b2 = "a380x/xp12/elec/bus/dc2_powered";
        setf(net, 1.0f); setf(b1, 1.0f); setf(b2, 1.0f); seti(net, 1); seti(b1, 1); seti(b2, 1);
        frames(20);
        press("a380x/xp12/fcu/ap2_toggle"); frames(4);
        CHECK(dbg("ap2") == 1.0f, "AP2 engages with DC 2 alive");
        setf(b2, 0.0f); seti(b2, 0); frames(4); setf(b2, 1.0f); seti(b2, 1); frames(20);
        CHECK(dbg("ap2") == 1.0f, "a switch-over of the bus does not disconnect it");
        setf(b2, 0.0f); seti(b2, 0); frames(20);
        CHECK(dbg("ap2") == 0.0f, "AP2 disconnects without DC 2");
        press("a380x/xp12/fcu/ap2_toggle"); frames(4);
        CHECK(dbg("ap2") == 0.0f, "AP2 does not engage without DC 2");
        press("a380x/xp12/fcu/ap1_toggle"); frames(20);
        CHECK(dbg("ap1") == 1.0f, "AP1 flies on the essential bus");
        setf(b1, 0.0f); seti(b1, 0); frames(20);
        CHECK(dbg("ap1") == 0.0f, "no bus at all: AP1 disconnects, engines running or not");
        setf(net, 0.0f); seti(net, 0); frames(20);
        press("sim/autopilot/servos_off_any"); frames(4);
    }

    /* ---- sentences for the pilot ---- */
    CHECK(sizeof(sw) == 388 && A380X_AFS_WIRE_VERSION == 2, "the wire is the one of the plugins in use (%d bytes, version %u)", (int)sizeof(sw), A380X_AFS_WIRE_VERSION);
    CHECK(XPLMGetDatab((XPLMDataRef)M(A380X_AFS_NOTICE_DATAREF), NULL, 0, 0) == AFS_NOTE_LEN && !M(A380X_AFS_NOTICE_SERIAL_DATAREF)->wi, "notice: %d bytes, the serial read-only", AFS_NOTE_LEN);
    frames(200);
    {
        int n0 = note_serial();
        setfa("sim/joystick/joystick_axis_values", 0, 0.78f);
        press("a380x/xp12/fcu/ap1_toggle"); frames(1);
        CHECK(note_serial() == n0 + 1 && !strncmp(note(), "AP1 not engaged: the sidestick is 56 % off centre.", 50), "refused with the reason, in the next frame: %s", note());
        CHECK(logged("A380X AFS: AP1 not engaged: the sidestick is 56 % off centre."), "and in Log.txt");
        for (k = 0; k < 40; ++k) { press("a380x/xp12/fcu/ap1_toggle"); frames(1); }
        CHECK(note_serial() == n0 + 1, "forty presses in two seconds: told once (%d)", note_serial() - n0);
        paused_frames(90);
        press("a380x/xp12/fcu/ap1_toggle"); paused_frames(1);
        CHECK(note_serial() == n0 + 2, "told again after five seconds, also while the simulator is paused (%d)", note_serial() - n0);
        setfa("sim/joystick/joystick_axis_values", 0, 0.5f);
        frames(100);
        /* two sentences in one frame: both can be read */
        press("a380x/xp12/fcu/ap1_toggle"); press("a380x/xp12/fcu/athr_toggle"); frames(20);
        CHECK(dbg("ap1") == 1.0f && dbg("athr_active") == 1.0f && note_serial() == n0 + 2, "engaged without a word");
        levers(0.0f); setfa("sim/joystick/joystick_axis_values", 0, 0.9f); frames(1);
        CHECK(note_serial() == n0 + 3 && !strncmp(note(), "Autothrust disconnected: the thrust levers are at IDLE.", 55), "first: %s", note());
        frames(30);
        CHECK(note_serial() == n0 + 3, "the second one waits");
        frames(15);
        CHECK(note_serial() == n0 + 4 && !strncmp(note(), "AP1 disconnected: the sidestick was moved, 80 % off centre.", 59), "then: %s", note());
        levers(25.0f); setfa("sim/joystick/joystick_axis_values", 0, 0.5f); frames(100);
        n0 = note_serial();
        /* the autopilot drops out while a refusal has just been told and another one waits: nobody waits for that news */
        press("a380x/xp12/fcu/ap1_toggle"); press("a380x/xp12/fcu/athr_toggle"); frames(20);
        press("a380x/xp12/fcu/loc_toggle"); press("a380x/xp12/fcu/speed_push"); frames(1);
        CHECK(note_serial() == n0 + 1 && !strncmp(note(), "LOC is armed, but no localizer is received yet.", 47), "a button that waits for something: %s", note());
        frames(2); setfa("sim/joystick/joystick_axis_values", 0, 0.9f); frames(1);
        CHECK(note_serial() == n0 + 2 && !strncmp(note(), "AP1 disconnected: the sidestick was moved, 80 % off centre.", 59), "disconnected 0.1 s later: told in the same frame (%s)", note());
        levers(0.0f); frames(30);
        CHECK(note_serial() == n0 + 2, "the next one leaves time to read it");
        frames(15);
        CHECK(note_serial() == n0 + 3 && !strncmp(note(), "Autothrust disconnected: the thrust levers are at IDLE.", 55), "then what dropped out as well: %s", note());
        frames(45);
        CHECK(note_serial() == n0 + 4 && !strncmp(note(), "Managed speed is not available", 30), "and the refusal at last: %s", note());
        press("a380x/xp12/fcu/loc_toggle");
        levers(25.0f); setfa("sim/joystick/joystick_axis_values", 0, 0.5f); frames(100);
        n0 = note_serial();
        press("a380x/xp12/fcu/ap1_toggle"); frames(5); press("a380x/xp12/fcu/ap1_toggle"); frames(5);
        press("a380x/xp12/fcu/ap1_toggle"); frames(5); press("sim/autopilot/servos_off_any"); frames(50);
        CHECK(note_serial() == n0, "the pilot's own disconnects are silent: %s", note_serial() == n0 ? "" : note());
    }

    /* ---- knobs and values ---- */
    set_fcu(A380X_AFS_SET_HEADING, 10.0f); frames(1);
    for (k = 0; k < 200; ++k) press("a380x/xp12/fcu/heading_up");
    frames(1);
    CHECK(fcu_value(A380X_AFS_SET_HEADING) == 210.0f, "200 clicks in one frame turn the heading by 200 degrees (%g)", fcu_value(A380X_AFS_SET_HEADING));
    for (k = 0; k < 30; ++k) press("a380x/xp12/fcu/heading_down");
    for (k = 0; k < 10; ++k) press("a380x/xp12/fcu/heading_up");
    frames(1);
    CHECK(fcu_value(A380X_AFS_SET_HEADING) == 190.0f, "30 back and 10 forth (%g)", fcu_value(A380X_AFS_SET_HEADING));
    set_fcu(A380X_AFS_SET_ALTITUDE, 7300.0f);
    press("a380x/xp12/fcu/altitude_up"); press("a380x/xp12/fcu/altitude_up"); press("a380x/xp12/fcu/altitude_up"); frames(1);
    CHECK(fcu_value(A380X_AFS_SET_ALTITUDE) == 10000.0f, "a value, then three clicks of 1000 ft in the same frame (%g)", fcu_value(A380X_AFS_SET_ALTITUDE));
    set_fcu(A380X_AFS_SET_ALTITUDE, NAN); set_fcu(A380X_AFS_SET_VS, INFINITY); frames(1);
    CHECK(fcu_value(A380X_AFS_SET_ALTITUDE) == 10000.0f, "no number: ignored");
    set_fcu(A380X_AFS_SET_ALTITUDE, 1e9f); set_fcu(A380X_AFS_SET_VS, -1e9f); set_fcu(A380X_AFS_SET_SPEED, 287.4f); frames(1);
    CHECK(fcu_value(A380X_AFS_SET_ALTITUDE) == 45000.0f && fcu_value(A380X_AFS_SET_VS) == -6000.0f && fcu_value(A380X_AFS_SET_SPEED) == 287.0f, "kept within the windows (%g ft, %g fpm, %g kt)", fcu_value(A380X_AFS_SET_ALTITUDE), fcu_value(A380X_AFS_SET_VS), fcu_value(A380X_AFS_SET_SPEED));
    set_fcu(A380X_AFS_SET_MACH, 0.83f); set_fcu(A380X_AFS_SET_FPA, -2.5f); frames(1);
    CHECK(fabsf(fcu_value(A380X_AFS_SET_MACH) - 0.83f) < 1e-5f && fcu_value(A380X_AFS_SET_FPA) == -2.5f, "Mach .83, flight path angle -2.5");

    {   /* the names that other add-ons and panels use */
        static const struct { const char *name; float value; int which; } typed[] = {
            {"a380x/afs/fcu/speed_kt", 262.0f, A380X_AFS_SET_SPEED}, {"a380x/afs/fcu/mach", 0.81f, A380X_AFS_SET_MACH},
            {"a380x/afs/fcu/heading_deg", 123.0f, A380X_AFS_SET_HEADING}, {"a380x/afs/fcu/altitude_ft", 12300.0f, A380X_AFS_SET_ALTITUDE},
            {"a380x/afs/fcu/vs_fpm", -700.0f, A380X_AFS_SET_VS}, {"a380x/afs/fcu/fpa_deg", -1.5f, A380X_AFS_SET_FPA}};
        for (k = 0; k < (int)(sizeof(typed) / sizeof(typed[0])); ++k) {
            CHECK(!strcmp(a380x_afs_set_name(typed[k].which), typed[k].name), "%s is where it was", typed[k].name);
            M(typed[k].name)->wf(M(typed[k].name)->wctx, typed[k].value); frames(1);
            CHECK(fabsf(fcu_value(typed[k].which) - typed[k].value) < 1e-4f, "%s = %g", typed[k].name, typed[k].value);
        }
        press("a380x/xp12/fcu/heading_up"); frames(1);
        CHECK(fcu_value(A380X_AFS_SET_HEADING) == 124.0f, "the heading knob turns the heading (%g)", fcu_value(A380X_AFS_SET_HEADING));
    }

    /* ---- one AP button, an A/THR switch ---- */
    press("a380x/xp12/fcu/ap2_toggle"); frames(2);
    press("sim/autopilot/servos_toggle"); frames(2);
    CHECK(dbg("ap1") == 0.0f && dbg("ap2") == 0.0f, "a panel's AP button switches AP2 off too, instead of changing to AP1");
    press("sim/autopilot/autothrottle_on"); press("sim/autopilot/autothrottle_arm"); press("sim/autopilot/autothrottle_on"); frames(2);
    CHECK(dbg("athr") == 1.0f, "autothrottle_on and _arm in one frame: on");
    press("sim/autopilot/autothrottle_toggle"); frames(2);
    CHECK(dbg("athr") == 0.0f, "autothrottle_toggle: off");

    /* ---- the mode numbers behind the lights of panels ---- */
    {
        MRef *lat = M(AFS_W_XP_HEADING_MODE), *vert = M(AFS_W_XP_ALTITUDE_MODE);
        int w;
        press("a380x/xp12/fcu/heading_pull"); press("a380x/xp12/fcu/altitude_hold"); frames(2);
        CHECK(lat->i == 1 && vert->i == 6, "heading and altitude hold (%d, %d)", lat->i, vert->i);
        set_fcu(A380X_AFS_SET_VS, 500.0f); press("a380x/xp12/fcu/vertical_speed_pull"); frames(2);
        CHECK(vert->i == 4, "vertical speed (%d)", vert->i);
        w = lat->writes + vert->writes;
        vert->i = 5; frames(40);
        CHECK(vert->i == 5 && lat->writes + vert->writes == w, "written at a change only: X-Plane may keep its own number");
        set_fcu(A380X_AFS_SET_ALTITUDE, 20000.0f); press("a380x/xp12/fcu/altitude_pull"); frames(2);
        CHECK(vert->i == 5, "open climb (%d)", vert->i);
    }

    {   /* every mode of ours as X-Plane's number (DataRefs.txt) */
        static const struct { AfsLat mode; int number; } lateral[] = {
            {AFS_LAT_NONE, 0}, {AFS_LAT_HDG, 1}, {AFS_LAT_TRK, 1}, {AFS_LAT_NAV, 2}, {AFS_LAT_LOC_CPT, 2}, {AFS_LAT_LOC, 2}, {AFS_LAT_ROLLOUT, 2}};
        static const struct { AfsVert mode; int number; } vertical[] = {
            {AFS_VERT_NONE, 3}, {AFS_VERT_SRS, 3}, {AFS_VERT_VS, 4}, {AFS_VERT_FPA, 4}, {AFS_VERT_OP_CLB, 5}, {AFS_VERT_OP_DES, 5},
            {AFS_VERT_CLB, 5}, {AFS_VERT_DES, 5}, {AFS_VERT_ALT_CPT, 6}, {AFS_VERT_ALT, 6}, {AFS_VERT_GS_CPT, 8}, {AFS_VERT_GS, 8}, {AFS_VERT_FLARE, 8}};
        for (k = 0; k < (int)(sizeof(lateral) / sizeof(lateral[0])); ++k)
            CHECK(xp_heading_mode(lateral[k].mode) == lateral[k].number, "lateral mode %d is X-Plane's %d", lateral[k].mode, lateral[k].number);
        for (k = 0; k < (int)(sizeof(vertical) / sizeof(vertical[0])); ++k)
            CHECK(xp_altitude_mode(vertical[k].mode) == vertical[k].number, "vertical mode %d is X-Plane's %d", vertical[k].mode, vertical[k].number);
    }

    /* ---- names in X-Plane's joystick settings ---- */
    for (k = 0; k < g_cn; ++k) if (!strncmp(g_c[k].name, "a380x/", 6))
        CHECK(strlen(g_c[k].text) > 12 && !strchr(g_c[k].text, '_') && strncmp(g_c[k].text, "a380x/", 6), "%s is called \"%s\"", g_c[k].name, g_c[k].text);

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
    CHECK(M(AFS_W_XP_HEADING_MODE)->i == 0 && M(AFS_W_XP_ALTITUDE_MODE)->i == 3, "and X-Plane's autopilot modes (%d, %d)", M(AFS_W_XP_HEADING_MODE)->i, M(AFS_W_XP_ALTITUDE_MODE)->i);
    CHECK(live_handlers(cfind("a380x/xp12/fcu/ap1_toggle")) == 0 && live_handlers(cfind("sim/autopilot/servos_off_any")) == 0,
          "command handlers removed");
    seti("sim/operation/override/override_autopilot", 1);   /* another plugin owns X-Plane's AP override */
    k = M(AFS_W_XP_HEADING_MODE)->writes + M(AFS_W_XP_ALTITUDE_MODE)->writes;
    XPluginEnable();
    frames(4);
    press("a380x/xp12/fcu/heading_pull"); frames(4);
    XPluginDisable();
    CHECK(M("sim/operation/override/override_autopilot")->i == 1, "a foreign override_autopilot stays set");
    CHECK(M(AFS_W_XP_HEADING_MODE)->writes + M(AFS_W_XP_ALTITUDE_MODE)->writes == k, "and its owner's modes are left alone");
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
