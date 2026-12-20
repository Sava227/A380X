/* SPDX-License-Identifier: GPL-3.0-or-later
 * The production plugin against a mocked XPLM: loading, poses on a turned and sloping apron, origin shift, replay, tug, clean-up. */
#include "A380XGround.c"
static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); ++failures; } } while (0)
#define NEAR(a, b, e) (fabs((double)(a) - (double)(b)) <= (e))
static double m_x = 1000, m_y = 105.44, m_z = -2000, m_lat = 50, m_shift, m_slope;   /* the ground is at 100 m, rising to the east */
static float m_in[GS_SERVICES], m_out[GS_SERVICES], m_psi, m_theta, m_phi, m_steer;
static int m_replay, m_there = 1, m_accessors, m_instances, m_objects, m_moves;
static XPLMFlightLoop_f m_loop;
static struct { XPLMObjectLoaded_f done; void *refcon; char path[300]; } m_load[40];
static int m_loads;
typedef struct { int used, type; XPLMDrawInfo_t at; float data[IV_COUNT]; } MockInstance;
static MockInstance m_instance[64];
XPLMDataRef XPLMFindDataRef(const char *n) { int i; for (i = 0; i < R_COUNT; ++i) if (!strcmp(n, ref_names[i])) return (i > 2 || m_there) ? (XPLMDataRef)(intptr_t)(i + 1) : NULL; return NULL; }
int XPLMGetDatavf(XPLMDataRef r, float *v, int o, int c) { float *s = (intptr_t)r - 1 == R_IN ? m_in : m_out; if (!v) return GS_SERVICES; memcpy(v, s + o, sizeof(float) * (size_t)c); return c; }
double XPLMGetDatad(XPLMDataRef r) { switch ((int)(intptr_t)r - 1) { case R_X: return m_x - m_shift; case R_Y: return m_y; case R_Z: return m_z; } return 0; }
float XPLMGetDataf(XPLMDataRef r) { switch ((int)(intptr_t)r - 1) { case R_PSI: case R_TRUE_PSI: return m_psi; case R_THETA: return m_theta; case R_PHI: return m_phi; case R_STEER: return m_steer; case R_LAT0: return (float)m_lat; } return 0; }
int XPLMGetDatai(XPLMDataRef r) { return (intptr_t)r - 1 == R_REPLAY ? m_replay : 0; }
XPLMDataRef XPLMRegisterDataAccessor(const char *n, XPLMDataTypeID t, int w, XPLMGetDatai_f a, XPLMSetDatai_f b, XPLMGetDataf_f c, XPLMSetDataf_f d, XPLMGetDatad_f e, XPLMSetDatad_f f, XPLMGetDatavi_f g, XPLMSetDatavi_f h, XPLMGetDatavf_f i, XPLMSetDatavf_f j, XPLMGetDatab_f k, XPLMSetDatab_f l, void *m, void *o)
{ (void)n;(void)t;(void)w;(void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h;(void)i;(void)j;(void)k;(void)l;(void)m;(void)o; CHECK(!m_loads); return (XPLMDataRef)(intptr_t)(100 + ++m_accessors); }
void XPLMUnregisterDataAccessor(XPLMDataRef r) { (void)r; --m_accessors; }
void XPLMWorldToLocal(double lat, double lon, double alt, double *x, double *y, double *z) { *x = lat - m_shift; *y = alt; *z = lon; }
void XPLMLocalToWorld(double x, double y, double z, double *lat, double *lon, double *alt) { *lat = x + m_shift; *lon = z; *alt = y; }
XPLMProbeRef XPLMCreateProbe(XPLMProbeType t) { (void)t; return (XPLMProbeRef)1; }
void XPLMDestroyProbe(XPLMProbeRef p) { (void)p; }
XPLMProbeResult XPLMProbeTerrainXYZ(XPLMProbeRef p, float x, float y, float z, XPLMProbeInfo_t *o)
{ (void)p; (void)y; o->locationX = x; o->locationZ = z; o->locationY = (float)(100 + m_slope * (x + m_shift - 1000)); o->normalX = (float)-sin(atan(m_slope)); o->normalY = (float)cos(atan(m_slope)); o->normalZ = 0; return xplm_ProbeHitTerrain; }
void XPLMLoadObjectAsync(const char *path, XPLMObjectLoaded_f f, void *r) { m_load[m_loads].done = f; m_load[m_loads].refcon = r; snprintf(m_load[m_loads].path, 300, "%s", path); ++m_loads; }
void XPLMUnloadObject(XPLMObjectRef o) { (void)o; --m_objects; }
XPLMInstanceRef XPLMCreateInstance(XPLMObjectRef o, const char **n) { int i; CHECK(o && n && n[IV_COUNT] == NULL); for (i = 0; m_instance[i].used; ++i) {} m_instance[i].used = 1; m_instance[i].type = (int)(intptr_t)o - 1; ++m_instances; return &m_instance[i]; }
void XPLMDestroyInstance(XPLMInstanceRef r) { ((MockInstance *)r)->used = 0; --m_instances; }
void XPLMInstanceSetPosition(XPLMInstanceRef r, const XPLMDrawInfo_t *at, const float *data) { MockInstance *i = r; i->at = *at; memcpy(i->data, data, sizeof(i->data)); ++m_moves; }
XPLMFlightLoopID XPLMCreateFlightLoop(XPLMCreateFlightLoop_t *p) { CHECK(p->structSize == sizeof(*p) && p->phase == xplm_FlightLoop_Phase_AfterFlightModel); m_loop = p->callbackFunc; return (XPLMFlightLoopID)1; }
void XPLMScheduleFlightLoop(XPLMFlightLoopID l, float t, int rel) { CHECK(l && t > 0 && rel); }
void XPLMDestroyFlightLoop(XPLMFlightLoopID l) { CHECK(l); m_loop = NULL; }
void XPLMDebugString(const char *s) { if (!strstr(s, "ready")) fputs(s, stdout); }
void XPLMEnableFeature(const char *f, int e) { (void)f; (void)e; }
XPLMPluginID XPLMGetMyID(void) { return 1; }
void XPLMGetPluginInfo(XPLMPluginID id, char *n, char *p, char *s, char *d) { (void)id; (void)n; (void)s; (void)d; strcpy(p, "/Games/X-Plane 12/Aircraft/A380X/plugins/A380XGround/mac_x64/A380XGround.xpl"); }
void XPLMGetSystemPath(char *p) { strcpy(p, "/Games/X-Plane 12/"); }
static void frames(int n) { while (n--) m_loop(0.02f, 0, 0, NULL); }
static void loads(void) { int i; for (i = 0; i < m_loads; ++i) if (m_load[i].done) { ++m_objects; m_load[i].done((XPLMObjectRef)(intptr_t)(1 + (intptr_t)m_load[i].refcon), m_load[i].refcon); m_load[i].done = NULL; } }
static MockInstance *one(int type, int nth) { int i; for (i = 0; i < 64; ++i) if (m_instance[i].used && m_instance[i].type == type && !nth--) return &m_instance[i]; return NULL; }
int main(void)
{
    char a[256], b[256], c[256];
    MockInstance *v;
    double x, z;
    int i;
    CHECK(XPluginStart(a, b, c) && m_accessors == IV_COUNT && XPluginEnable());
    frames(3);
    CHECK(!m_loads && !m_instances);
    /* stairs: loaded in the background, drawn when they are there; nose to the east (90 deg) */
    m_psi = 90; m_in[GS_STAIRS] = 0.5f; frames(1);
    CHECK(m_loads == 1 && !strcmp(m_load[0].path, "Aircraft/A380X/objects/ground/a380x_gse_stairs.obj") && !m_instances);
    loads(); frames(1);
    CHECK(m_instances == 2 && NEAR(one(GV_STAIRS, 0)->at.y, 100, 0.01));
    m_in[GS_STAIRS] = 1; frames(200);
    v = one(GV_STAIRS, 1);                        /* M2L: 13.77 m ahead of the reference point, its edge 3.44 m to the left (north) */
    x = m_x + 18.65 - REF_Z; z = m_z - (3.44 + 5.53);
    CHECK(NEAR(v->at.x, x, 0.01) && NEAR(v->at.z, z, 0.01) && NEAR(v->at.heading, 180, 0.01) && v->data[IV_BRIDGE] == 1 && v->data[IV_LAMPS] == 0);
    CHECK(NEAR(v->data[IV_LIFT], 5.44 + 1.001 - REF_Y - 0.02, 0.01));
    /* the aircraft settles: the platform follows, the truck stays */
    m_y -= 0.1; frames(200);
    CHECK(NEAR(v->data[IV_LIFT], 5.34 + 1.001 - REF_Y - 0.02, 0.01) && NEAR(v->at.x, x, 0.01));
    /* apron rises to the east: the stairs look south, so they lean to the right (west, down) */
    m_slope = 0.02; frames(100);
    CHECK(NEAR(v->at.roll, atan(0.02) / GS_RAD, 0.01) && NEAR(v->at.pitch, 0, 0.01) && NEAR(v->at.y, 100 + 0.02 * (x - 1000), 0.01));
    m_slope = 0; m_y += 0.1; frames(100);
    /* X-Plane moves its origin by 5 km: nothing moves on the earth */
    m_shift = 5000; m_lat = 51; frames(1);
    CHECK(NEAR(v->at.x, x - 5000, 0.01) && NEAR(v->at.z, z, 0.01) && m_instances == 2);
    /* a replay shows none, afterwards they are there again */
    m_replay = 1; frames(1); CHECK(!m_instances);
    m_replay = 0; frames(1); CHECK(m_instances == 2);
    /* the aircraft is put on another stand */
    m_x += 400; frames(1); CHECK(!m_instances);
    m_x -= 400; frames(1); CHECK(m_instances == 2);
    /* a new flight at another stand with the same aircraft: what A380XAvionics still has there (chocks, power) stands there at once */
    m_x += 400; XPluginReceiveMessage(0, XPLM_MSG_AIRPORT_LOADED, NULL); CHECK(!m_instances); frames(200); CHECK(m_instances == 2);
    m_x -= 400; XPluginReceiveMessage(0, XPLM_MSG_AIRPORT_LOADED, NULL); frames(200); CHECK(m_instances == 2);
    /* they drive away: gone at the end */
    m_out[GS_STAIRS] = 0.8f; frames(1); CHECK(m_instances > 0 && one(GV_STAIRS, 0)->data[IV_LAMPS] == 1);
    m_in[GS_STAIRS] = m_out[GS_STAIRS] = 0; frames(1); CHECK(!m_instances);
    /* two objects carry two sets of cable and hose: the far GPU and the right dispenser show the other one */
    m_in[GS_GPU] = m_in[GS_FUEL] = 1; frames(1); loads(); frames(1);
    CHECK(one(GV_GPU, 0)->data[IV_BRIDGE] == 1 && one(GV_GPU, 1)->data[IV_BRIDGE] == -1 && one(GV_DISPENSER, 0)->data[IV_BRIDGE] == 1 && one(GV_DISPENSER, 1)->data[IV_BRIDGE] == -1);
    frames(200); i = m_moves; frames(50); CHECK(m_moves == i);             /* what stands still costs X-Plane nothing */
    m_in[GS_GPU] = m_in[GS_FUEL] = 0; frames(1); CHECK(!m_instances);
    /* tug: holds the gear, moves with the aircraft, turns with the nose wheels, drives away from where it let go */
    m_in[GS_TUG] = 1; frames(1); loads(); frames(1);
    v = one(GV_TUG, 0);
    CHECK(v && NEAR(v->at.x, m_x - m_shift + 30.24 - REF_Z, 0.01) && NEAR(v->at.heading, 90, 0.01));
    m_x -= 60; m_steer = 30; frames(1);
    CHECK(NEAR(v->at.x, m_x - m_shift + 30.24 - REF_Z, 0.01) && NEAR(v->at.z, m_z, 0.01) && NEAR(v->at.heading, 120, 0.01));
    x = v->at.x; m_out[GS_TUG] = 0.02f; m_steer = 0; frames(1);
    CHECK(NEAR(v->at.x, x, 0.01) && NEAR(v->at.heading, 120, 0.01));
    m_x += 100; frames(1); CHECK(NEAR(v->at.x, x, 0.01));
    /* A380XAvionics reloads: nothing stays behind */
    m_there = 0; XPluginReceiveMessage(0, XPLM_MSG_PLANE_LOADED, NULL); frames(1); CHECK(!m_instances);
    m_there = 1; frames(2);
    XPluginDisable(); XPluginStop();
    CHECK(!m_instances && !m_objects && !m_accessors && !m_loop);
    if (failures) return 1;
    puts("ground equipment plugin: loading, poses, slope, origin shift, replay, tug and clean-up passed");
    return 0;
}
