/* SPDX-License-Identifier: GPL-3.0-or-later
 * The production plugin against a mocked XPLM: loading, poses on a turned and sloping apron, origin shift, replay, tug, clean-up; the upper deck bridge with
 * real files in a folder of its own (first argument). */
#include "A380XGround.c"
#include <sys/stat.h>
static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); ++failures; } } while (0)
#define NEAR(a, b, e) (fabs((double)(a) - (double)(b)) <= (e))
static double m_x = 1000, m_y = 105.44, m_z = -2000, m_lat = 50, m_shift, m_slope;   /* the ground is at 100 m, rising to the east */
static float m_in[GS_SERVICES], m_out[GS_SERVICES], m_psi, m_theta, m_phi, m_steer;
static int m_place[GS_SERVICES], m_places;                     /* a380x/xp12/ground/place, and whether there is such a dataref */
static int m_replay, m_there = 1, m_accessors, m_instances, m_objects, m_moves, m_created, m_bad_object;
static XPLMFlightLoop_f m_loop, m_follows;                  /* before and after the flight model */
static int m_after;                                           /* the second one runs: XPLMProcessing.h forbids making anything there */
static double m_step;                                         /* metres to the east that the flight model moves the aircraft in each frame */
static float m_next;                                          /* what the loop returned last */
static char m_root[600];                                      /* the X-Plane folder of this test */
/* the upper bridge as A380XAvionics publishes it */
static float m_plan[UB_PLAN_FLOATS], m_way, m_canopy;
static double m_anchor[3], m_turn;                            /* latitude, longitude, true heading; the local axes against true north */
static int m_upper, m_show, m_lamps;
static XPLMGetDatai_f m_status;
static XPLMGetDataf_f m_sill;
static struct { XPLMObjectLoaded_f done; void *refcon; char path[300]; } m_load[40];
static int m_loads;
static double m_roof_x = 1e9, m_roof_z;                       /* a solid roof */
static float m_listen[GYR_COUNT];                             /* where the listener is, for test_ground_sound.c; without m_listens there are no such datarefs .. */
static int m_listens;
static void *(*m_symbol)(const char *);                       /* .. and without this one no sound functions, as in an old X-Plane */
void *XPLMFindSymbol(const char *name) { return m_symbol ? m_symbol(name) : NULL; }
typedef struct { int used, type; XPLMDrawInfo_t at; float data[JV_COUNT]; } MockInstance;       /* type: GV_.., or 100 + object of the upper bridge */
static MockInstance m_instance[64];
XPLMDataRef XPLMFindDataRef(const char *n) { int i; for (i = 0; m_listens && i < GYR_COUNT; ++i) if (!strcmp(n, gyr_names[i])) return (XPLMDataRef)(intptr_t)(200 + i); for (i = 0; m_upper && i < U_COUNT; ++i) if (!strcmp(n, up_names[i])) return (XPLMDataRef)(intptr_t)(50 + i); for (i = 0; i < R_COUNT; ++i) if (!strcmp(n, ref_names[i])) return (i == R_PLACE ? m_places : i > R_STEER || m_there) ? (XPLMDataRef)(intptr_t)(i + 1) : NULL; return NULL; }
int XPLMGetDatavf(XPLMDataRef r, float *v, int o, int c) { if ((intptr_t)r == 200 + GYR_DOORS) { CHECK(!o && c == 2); v[0] = m_listen[GYR_DOORS]; v[1] = 0.0f; return c; } if ((intptr_t)r == 50 + U_PLAN) { if (!m_upper) return 0; memcpy(v, m_plan + o, sizeof(float) * (size_t)c); return c; } float *s = (intptr_t)r - 1 == R_IN ? m_in : m_out; if (!v) return GS_SERVICES; memcpy(v, s + o, sizeof(float) * (size_t)c); return c; }
double XPLMGetDatad(XPLMDataRef r) { switch ((int)(intptr_t)r - 1) { case R_X: return m_x - m_shift; case R_Y: return m_y; case R_Z: return m_z; } switch ((int)(intptr_t)r - 50) { case U_LAT: return m_anchor[0]; case U_LON: return m_anchor[1]; case U_PSI: return m_anchor[2]; } return 0; }
int XPLMGetDatavi(XPLMDataRef r, int *v, int o, int c) { CHECK((intptr_t)r - 1 == R_PLACE); if (!m_places) return 0; memcpy(v, m_place + o, sizeof(int) * (size_t)c); return c; }
float XPLMGetDataf(XPLMDataRef r) { if ((intptr_t)r >= 200) return m_listen[(intptr_t)r - 200]; switch ((int)(intptr_t)r - 1) { case R_PSI: return m_psi; case R_TRUE_PSI: return (float)(m_psi - m_turn); case R_THETA: return m_theta; case R_PHI: return m_phi; case R_STEER: return m_steer; case R_LAT0: return (float)m_lat; } switch ((int)(intptr_t)r - 50) { case U_WAY: return m_way; case U_CANOPY: return m_canopy; } return 0; }
int XPLMGetDatai(XPLMDataRef r) { if ((intptr_t)r >= 200) return (int)m_listen[(intptr_t)r - 200]; switch ((int)(intptr_t)r - 50) { case U_SHOW: return m_show; case U_LAMPS: return m_lamps; } return (intptr_t)r - 1 == R_REPLAY ? m_replay : 0; }
XPLMDataRef XPLMRegisterDataAccessor(const char *n, XPLMDataTypeID t, int w, XPLMGetDatai_f a, XPLMSetDatai_f b, XPLMGetDataf_f c, XPLMSetDataf_f d, XPLMGetDatad_f e, XPLMSetDatad_f f, XPLMGetDatavi_f g, XPLMSetDatavi_f h, XPLMGetDatavf_f i, XPLMSetDatavf_f j, XPLMGetDatab_f k, XPLMSetDatab_f l, void *m, void *o)
{ if (strstr(n, "upper/status")) { CHECK(t == xplmType_Int && a); m_status = a; } else if (strstr(n, "upper/sill_m")) { CHECK(t == xplmType_Float && c); m_sill = c; } else CHECK(t == xplmType_Float && c && c(o) == 0.0f);
  (void)w;(void)b;(void)d;(void)e;(void)f;(void)g;(void)h;(void)i;(void)j;(void)k;(void)l;(void)m;(void)o; CHECK(!m_loads); return (XPLMDataRef)(intptr_t)(100 + ++m_accessors); }
void XPLMUnregisterDataAccessor(XPLMDataRef r) { (void)r; --m_accessors; }
/* x east, z south, turned by m_turn. m_round = 1: seen from the origin of these coordinates the ground falls away, and x and z grow with the height, as on the round earth */
#define M_DEG 111000.0
static double m_round;
static double curve(double x, double z) { return m_round * (x * x + z * z) / 1.27e7; }
void XPLMWorldToLocal(double lat, double lon, double alt, double *x, double *y, double *z)
{ double e = lon * M_DEG - m_shift, n = lat * M_DEG, s = sin(m_turn * GS_RAD), c = cos(m_turn * GS_RAD), k = 1.0 + m_round * alt / 6.37e6; *x = (e * c + n * s) * k; *z = (e * s - n * c) * k; *y = alt - curve(*x, *z); }
void XPLMLocalToWorld(double x, double y, double z, double *lat, double *lon, double *alt)
{ double s = sin(m_turn * GS_RAD), c = cos(m_turn * GS_RAD), k; *alt = y + curve(x, z); k = 1.0 + m_round * *alt / 6.37e6; *lon = ((x * c + z * s) / k + m_shift) / M_DEG; *lat = (x * s - z * c) / k / M_DEG; }
static double ground(double x, double z) { return 100 - curve(x, z) + m_slope * (x + m_shift - 1000); }
XPLMProbeRef XPLMCreateProbe(XPLMProbeType t) { (void)t; return (XPLMProbeRef)1; }
void XPLMDestroyProbe(XPLMProbeRef p) { (void)p; }
XPLMProbeResult XPLMProbeTerrainXYZ(XPLMProbeRef p, float x, float y, float z, XPLMProbeInfo_t *o)
{ (void)p; (void)y; o->locationX = x; o->locationZ = z; o->locationY = (float)(ground(x, z) + (hypot(x - m_roof_x, z - m_roof_z) < 2.0 ? 7.0 : 0.0)); o->normalX = (float)-sin(atan(m_slope)); o->normalY = (float)cos(atan(m_slope)); o->normalZ = 0; return xplm_ProbeHitTerrain; }
void XPLMLoadObjectAsync(const char *path, XPLMObjectLoaded_f f, void *r) { CHECK(!m_after); m_load[m_loads].done = f; m_load[m_loads].refcon = r; snprintf(m_load[m_loads].path, 300, "%s", path); ++m_loads; }
void XPLMUnloadObject(XPLMObjectRef o) { (void)o; CHECK(!m_after); --m_objects; }
XPLMInstanceRef XPLMCreateInstance(XPLMObjectRef o, const char **n) { int i; CHECK(!m_after); CHECK(o && n && ((intptr_t)o > 100 ? n == (const char **)jv_names && n[JV_COUNT] == NULL && n[JV_COUNT - 1] : n == (const char **)iv_names && n[IV_COUNT] == NULL)); ++m_created; for (i = 0; m_instance[i].used; ++i) {} m_instance[i].used = 1; m_instance[i].type = (int)(intptr_t)o - 1; ++m_instances; return &m_instance[i]; }
void XPLMDestroyInstance(XPLMInstanceRef r) { CHECK(!m_after); ((MockInstance *)r)->used = 0; --m_instances; }
void XPLMInstanceSetPosition(XPLMInstanceRef r, const XPLMDrawInfo_t *at, const float *data) { MockInstance *i = r; i->at = *at; memcpy(i->data, data, sizeof(float) * (i->type >= 100 ? JV_COUNT : IV_COUNT)); ++m_moves; }
XPLMFlightLoopID XPLMCreateFlightLoop(XPLMCreateFlightLoop_t *p) { const int after = p->phase == xplm_FlightLoop_Phase_AfterFlightModel; CHECK(p->structSize == sizeof(*p)); *(after ? &m_follows : &m_loop) = p->callbackFunc; return (XPLMFlightLoopID)(intptr_t)(1 + after); }
void XPLMScheduleFlightLoop(XPLMFlightLoopID l, float t, int rel) { CHECK(l && t > 0 && rel); }
void XPLMDestroyFlightLoop(XPLMFlightLoopID l) { CHECK(l); *((intptr_t)l == 1 ? &m_loop : &m_follows) = NULL; }
static char m_log[4000];
void XPLMDebugString(const char *s) { if (strlen(m_log) + strlen(s) + 1 < sizeof(m_log)) strcat(m_log, s); }
void XPLMEnableFeature(const char *f, int e) { (void)f; (void)e; }
XPLMPluginID XPLMGetMyID(void) { return 1; }
void XPLMGetPluginInfo(XPLMPluginID id, char *n, char *p, char *s, char *d) { (void)id; (void)n; (void)s; (void)d; snprintf(p, 1024, "%sAircraft/A380X/plugins/A380XGround/mac_x64/A380XGround.xpl", m_root); }
void XPLMGetSystemPath(char *p) { strcpy(p, m_root); }
static void follows(void) { m_after = 1; if (m_follows) m_follows(0.02f, 0, 0, NULL); m_after = 0; }
static void frames(int n) { while (n--) { if (m_loop) m_next = m_loop(0.02f, 0, 0, NULL); m_x += m_step; follows(); } }
static void loads(void) { int i; for (i = 0; i < m_loads; ++i) if (m_load[i].done) { int bridge = strstr(m_load[i].path, "upper_bridge") != NULL; m_objects += !(bridge && m_bad_object); m_load[i].done(bridge && m_bad_object ? NULL : (XPLMObjectRef)(intptr_t)(1 + 100 * bridge + (intptr_t)m_load[i].refcon), m_load[i].refcon); m_load[i].done = NULL; } }
static MockInstance *one(int type, int nth) { int i; for (i = 0; i < 64; ++i) if (m_instance[i].used && m_instance[i].type == type && !nth--) return &m_instance[i]; return NULL; }
/* ---- The upper deck bridge -------------------------------------------------------------------------------------------------------------------- */
static const char *const m_textures = "Resources/default scenery/airport scenery/textures/", *const m_ground = "Aircraft/A380X/objects/ground/";
static const char *const m_picture[6] = {"jetway_1_ALB.dds", "jetway_1_LIT.dds", "jetway_1_NML.png", "jetway_2_ALB.dds", "jetway_2_LIT.dds", "jetway_2_NML.png"};
static const long m_size[6] = {300000, 2 * UP_PIECE, 5000, 1398, UP_PIECE, UP_PIECE + 1};        /* also exactly one and two pieces */
static char *path_of(const char *dir, const char *name) { static char p[2][1200]; static int i; i ^= 1; snprintf(p[i], sizeof(p[i]), "%s%s%s", m_root, dir, name); return p[i]; }
static void file_make(const char *dir, const char *name, long size, int seed)
{
    FILE *f = fopen(path_of(dir, name), "wb");
    long i;
    CHECK(f != NULL);
    if (!f) return;
    fputs(strstr(name, ".png") ? "\x89PNG" : strstr(name, ".dds") ? "DDS " : "I\n80", f);
    for (i = 4; i < size; ++i) fputc((int)(i * 31 + i / 977 + seed) & 255, f);
    fclose(f);
}
static long file_size(const char *dir, const char *name) { struct stat s; return stat(path_of(dir, name), &s) ? -1 : (long)s.st_size; }
static ino_t file_node(const char *dir, const char *name) { struct stat s; return stat(path_of(dir, name), &s) ? 0 : s.st_ino; }
static int files_equal(const char *name)
{
    FILE *a = fopen(path_of(m_textures, name), "rb"), *b = fopen(path_of(m_ground, name), "rb");
    int x = 0, y = 0, same = a && b;
    while (same && x != EOF) { x = fgetc(a); y = fgetc(b); same = x == y; }
    if (a) fclose(a);
    if (b) fclose(b);
    return same;
}
static int parts_left(void)      /* half files in the aircraft's folder */
{
    int i, n = 0;
    char name[60];
    for (i = 0; i < 6; ++i) { snprintf(name, sizeof(name), "%s.tmp", m_picture[i]); n += file_size(m_ground, name) >= 0; }
    return n;
}
static void copies_remove(void) { int i; for (i = 0; i < 6; ++i) remove(path_of(m_ground, m_picture[i])); }
static void files_make(void)
{
    const char *const dirs[] = {"", "Resources", "Resources/default scenery", "Resources/default scenery/airport scenery", m_textures, "Aircraft", "Aircraft/A380X", "Aircraft/A380X/objects", m_ground};
    char up1[600];
    int i;
    snprintf(up1, sizeof(up1), "%s", m_root); up1[strlen(up1) - 1] = 0; *strrchr(up1, '/') = 0; mkdir(up1, 0755);
    for (i = 0; i < 9; ++i) mkdir(path_of(dirs[i], ""), 0755);
    chmod(path_of(m_ground, ""), 0755);
    copies_remove();
    for (i = 0; i < 6; ++i) file_make(m_textures, m_picture[i], m_size[i], i);
    file_make(m_ground, "a380x_upper_bridge_s0.obj", 100, 0); file_make(m_ground, "a380x_upper_bridge_l3.obj", 100, 0); file_make(m_ground, "a380x_upper_bridge_s1.obj", 100, 0);
}
static void files_remove(void)
{
    const char *const gone[] = {"Aircraft/A380X/objects/ground/a380x_upper_bridge_s0.obj", "Aircraft/A380X/objects/ground/a380x_upper_bridge_s1.obj", "Aircraft/A380X/objects/ground/a380x_upper_bridge_l3.obj", "Aircraft/A380X/objects/ground",
        "Aircraft/A380X/objects", "Aircraft/A380X", "Aircraft", "Resources/default scenery/airport scenery/textures", "Resources/default scenery/airport scenery", "Resources/default scenery", "Resources", ""};
    int i;
    copies_remove();
    for (i = 0; i < 6; ++i) remove(path_of(m_textures, m_picture[i]));
    for (i = 0; i < 12; ++i) remove(path_of(gone[i], ""));
    CHECK(file_size("", "") < 0);
}
static int status(void) { return m_status(NULL); }
/* X-Plane moves the origin of its local coordinates by `shift` metres to the east and turns their north; the aircraft stays where it is on the earth */
static void axes(double shift, double turn, double lat_ref)
{
    double la, lo, al, x, y, z;
    XPLMLocalToWorld(m_x - m_shift, m_y, m_z, &la, &lo, &al);
    m_psi += (float)(turn - m_turn); m_shift = shift; m_turn = turn; m_lat = lat_ref;
    XPLMWorldToLocal(la, lo, al, &x, &y, &z);
    m_x = x + shift; m_y = y; m_z = z;
}
static void anchor_here(void) { double alt; XPLMLocalToWorld(m_x - m_shift, m_y - 5.44, m_z, &m_anchor[0], &m_anchor[1], &alt); m_anchor[2] = m_psi - m_turn; }
static MockInstance *bridge(int object) { int i; for (i = 0; i < 64; ++i) if (m_instance[i].used && m_instance[i].type == 100 + object) return &m_instance[i]; return NULL; }
/* the parts of the object in the world, from its data alone: does it stand on the ground, is its floor at the sill? */
static void stands(const MockInstance *v, double *cab_x, double *cab_z, double *floor, double *wheel, double *roller)
{
    const float *d = v->data;
    double h = v->at.heading * GS_RAD, p = d[JV_PITCH] * GS_RAD, E = (d[JV_LENGTH] - UB_AXIS), along, s = E - UB_LEG, up0, a, sx, sy;
    along = UB_AXIS + E * cos(p); *floor = v->at.y + d[JV_FLOOR] + E * sin(p);
    *cab_x = v->at.x + sin(h) * along; *cab_z = v->at.z - cos(h) * along;
    along = UB_AXIS + s * cos(p) + d[JV_LEGS] * sin(p); up0 = v->at.y + d[JV_FLOOR] + s * sin(p) - d[JV_LEGS] * cos(p);
    *wheel = up0 - ground(v->at.x + sin(h) * along, v->at.z - cos(h) * along);
    a = p + d[JV_STAIRS] * GS_RAD;                                                    /* the stairs hang from the hinge towards the tower */
    sx = UB_AXIS + E * cos(p) - 0.50 * cos(p) + 0.02 * sin(p); sy = *floor - 0.50 * sin(p) - 0.02 * cos(p);
    along = sx - UB_STAIRS * cos(a);
    *roller = sy - UB_STAIRS * sin(a) - UB_ROLLER - ground(v->at.x + sin(h) * along + cos(h) * UB_STAIRS_SIDE, v->at.z - cos(h) * along + sin(h) * UB_STAIRS_SIDE);
}
static void upper_bridge(void)
{
    static UbWork work;
    static UbDrive drive;
    static const UbTower tower = {24.0, 30.0, 160.0, 15.0, 130.0, 0, 1, 0};
    UbTower other = tower;
    UbPlan p, again;
    UbPose q;
    MockInstance *v, was;
    UbAnchor from, to;
    double x, z, fl, wh, ro, lx, lz, deck;
    int i, n, moves, before = failures;
    ino_t node;
    UbOpt opt = ub_std;
    opt.who = UB_XPLANE;
    m_x = 1000; m_z = -2000; m_psi = 200; m_slope = 0; m_turn = 0; m_shift = 0; m_lat = 50; m_steer = 0; memset(m_in, 0, sizeof(m_in)); memset(m_out, 0, sizeof(m_out));
    XPluginReceiveMessage(0, XPLM_MSG_AIRPORT_LOADED, NULL); m_log[0] = 0;
    CHECK(ub_choose(&tower, 1, 0, 0, &opt, 0, &work, &p) == UB_OK && p.size == 0);
    /* an A380XAvionics without it, and one without a plan: nothing happens */
    frames(300); CHECK(status() == 0 && isnan(m_sill(NULL)) && !m_instances);
    m_upper = 1; frames(300); CHECK(status() == 0 && !m_instances && file_size(m_ground, m_picture[0]) < 0 && m_next > 0.1f);
    /* a plan: the textures are copied, a piece in each frame, then the object is asked for */
    n = m_loads; anchor_here(); ub_plan_pack(&p, 5, m_plan); frames(3);
    CHECK(status() == 0 && file_size(m_ground, "jetway_1_ALB.dds.tmp") >= 0 && file_size(m_ground, m_picture[0]) < 0 && m_next < 0);
    frames(20);
    CHECK(files_equal(m_picture[0]) && files_equal(m_picture[1]) && files_equal(m_picture[2]) && file_size(m_ground, m_picture[3]) < 0 && !parts_left());
    CHECK(m_loads == n + 1 && !strcmp(m_load[n].path, "Aircraft/A380X/objects/ground/a380x_upper_bridge_s0.obj") && status() == 0);
    loads(); frames(2); CHECK(status() == 1 && !m_instances && !m_log[0]);
    deck = 5.44 + 3.885 - REF_Y; CHECK(NEAR(m_sill(NULL), deck, 0.001));                 /* level: the reference point 5.44 m up */
    /* it stands at its parked place: tower and heading as planned, on its wheels */
    m_show = 1; frames(1); v = bridge(0);
    CHECK(v && m_instances == 1);
    if (!v) return;
    q = ub_way(&p, &ub_std, 0.0);
    lx = 24.0; lz = 30.0 - UB_REF_Z;                                                     /* nose to 200 degrees: ahead = (sin, -cos), left = (-cos, -sin) */
    CHECK(NEAR(v->at.x, m_x + sin(200 * GS_RAD) * lz - cos(200 * GS_RAD) * lx, 0.002) && NEAR(v->at.z, m_z - cos(200 * GS_RAD) * lz - sin(200 * GS_RAD) * lx, 0.002) && NEAR(v->at.y, 100, 0.001));
    CHECK(NEAR(ub_wrap(v->at.heading - 200 - p.h0), 0, 0.001) && v->at.pitch == 0 && v->at.roll == 0 && NEAR(v->data[JV_FLOOR], p.floor_t, 1e-4) && v->data[JV_STEER] == 0 && v->data[JV_STAIRS] == 0 && v->data[JV_LAMPS] == 0);
    stands(v, &x, &z, &fl, &wh, &ro);
    CHECK(NEAR(fl, 100 + q.floor_c, 0.001) && NEAR(wh, 0, 0.001));
    /* what stands still costs nothing: no new pose, five looks a second */
    frames(3); moves = m_moves; frames(60); CHECK(m_moves == moves && m_next > 0.1f);
    /* the whole way: on its wheels all the time, no jump; at the door its floor 0.10 m below the sill, its cab 2.82 m off it, square to it */
    m_lamps = 1; was = *v; ub_drive(&p, &ub_std, &drive);
    for (i = 0; i <= 2000; ++i) {
        double turn, left, right;
        m_way = (float)i / 1000; frames(1);
        q = ub_way(&p, &ub_std, m_way); stands(v, &x, &z, &fl, &wh, &ro);
        CHECK(NEAR(wh, 0, 0.0015) && fabs(ub_wrap(v->data[JV_STEER] - was.data[JV_STEER])) < 5.0 && fabs(v->data[JV_LENGTH] - was.data[JV_LENGTH]) < 0.12 && fabs(v->data[JV_PITCH] - was.data[JV_PITCH]) < 0.15);
        CHECK(fabs(ub_wrap(v->data[JV_WHEEL_L] - was.data[JV_WHEEL_L])) < 15.0 && fabs(ub_wrap(v->data[JV_WHEEL_R] - was.data[JV_WHEEL_R])) < 15.0 && fabs(ub_wrap(v->at.heading - was.at.heading)) < 0.4);
        ub_wheels(&drive, m_way, &turn, &left, &right);                                  /* wheels of 0.46 m; within 2 mm, the plan came as floats */
        CHECK(NEAR(ub_wrap(v->data[JV_WHEEL_L] - left / 0.46 / GS_RAD), 0, 0.3) && NEAR(ub_wrap(v->data[JV_WHEEL_R] - right / 0.46 / GS_RAD), 0, 0.3));
        if (failures > before) { fprintf(stderr, "    at way %.3f\n", m_way); return; }
        was = *v;
    }
    CHECK(m_next < 0 && v->data[JV_LAMPS] == 1 && v->data[JV_STAIRS] == 0 && NEAR(ub_wrap(v->at.heading + v->data[JV_CAB] - 290), 0, 0.001));
    lx = ub_std.cx; lz = ub_std.cz - UB_REF_Z;
    CHECK(NEAR(x, m_x + sin(200 * GS_RAD) * lz - cos(200 * GS_RAD) * lx, 0.002) && NEAR(z, m_z - cos(200 * GS_RAD) * lz - sin(200 * GS_RAD) * lx, 0.002) && NEAR(fl, 100 + deck - 0.10, 0.001));
    m_canopy = 0.5f; frames(1); CHECK(v->data[JV_CANOPY] == 0.5f && v->data[JV_STAIRS] > 10 && v->data[JV_STAIRS] < 40);
    m_canopy = 1; m_lamps = 0; frames(1); stands(v, &x, &z, &fl, &wh, &ro);
    CHECK(p.stairs == 1 && NEAR(ro, 0, 0.002) && v->data[JV_STAIRS] > 40);
    /* the aircraft is loaded: the floor follows, slowly, and the wheels stay on the ground */
    m_y -= 0.12; frames(1); stands(v, &x, &z, &fl, &wh, &ro); CHECK(NEAR(fl, 100 + deck - 0.10 - 0.002, 0.0005) && m_next < 0);
    frames(80); stands(v, &x, &z, &fl, &wh, &ro); CHECK(NEAR(fl, 100 + deck - 0.22, 0.001) && NEAR(wh, 0, 0.001) && NEAR(ro, 0, 0.002) && NEAR(m_sill(NULL), deck - 0.12, 0.001));
    m_y += 0.12; frames(80); CHECK(m_next > 0.1f);
    /* a sloping apron: tower lower or higher than the wheels, everything still touches the ground, the floor still at the sill */
    m_slope = 0.02; frames(200); stands(v, &x, &z, &fl, &wh, &ro);
    CHECK(NEAR(wh, 0, 0.002) && NEAR(ro, 0, 0.004) && NEAR(fl, 100 + deck - 0.10, 0.001) && NEAR(v->at.y, 100 + 0.02 * (v->at.x - 1000), 0.002) && fabs(v->at.y - 100) > 0.1);
    m_slope = 0; frames(200);
    /* a solid roof at the tower: the bridge does not climb it */
    m_roof_x = v->at.x; m_roof_z = v->at.z; frames(60); CHECK(NEAR(v->at.y, 100, 0.001)); m_roof_x = 1e9; frames(60);
    /* X-Plane moves and turns its local axes: the same place on the earth, nothing else changes */
    m_round = 1; anchor_here(); m_plan[0] = 6; frames(100); was = *v;
    { double la, lo, la2, lo2, al;
      XPLMLocalToWorld(was.at.x, was.at.y, was.at.z, &la, &lo, &al);
      axes(30000, 1.5, 51); frames(1);
      XPLMLocalToWorld(v->at.x, v->at.y, v->at.z, &la2, &lo2, &al);
      CHECK(NEAR(la * M_DEG, la2 * M_DEG, 0.01) && NEAR(lo * M_DEG, lo2 * M_DEG, 0.01) && NEAR(al, 100, 0.01) && NEAR(ub_wrap(v->at.heading - was.at.heading), 1.5, 0.001) && m_instances == 1);
      stands(v, &x, &z, &fl, &wh, &ro);
      CHECK(NEAR(v->data[JV_LENGTH], was.data[JV_LENGTH], 0.002) && NEAR(v->data[JV_CAB], was.data[JV_CAB], 0.001) && NEAR(wh, 0, 0.004) && NEAR(ro, 0, 0.004) && NEAR(fl, m_y + 3.885 - REF_Y - 0.10, 0.004)); }
    axes(0, 0, 50); m_round = 0; m_x = 1000; m_y = 105.44; m_z = -2000; m_psi = 200; anchor_here(); m_plan[0] = 7; frames(100); CHECK(NEAR(v->at.x, was.at.x, 0.002) && NEAR(v->at.z, was.at.z, 0.002) && m_next > 0.1f);
    /* a replay shows none, afterwards it is there again */
    m_replay = 1; frames(1); CHECK(!m_instances); m_replay = 0; frames(1); CHECK(m_instances == 1); v = bridge(0);
    /* it goes back, the aircraft leaves: the bridge stays where it is */
    m_canopy = 0; m_way = 0; frames(3); was = *v; m_x += 100; m_psi += 40; frames(100);
    CHECK(m_instances == 1 && NEAR(v->at.x, was.at.x, 0.001) && NEAR(v->at.heading, was.at.heading, 0.001) && NEAR(v->data[JV_LENGTH], was.data[JV_LENGTH], 0.001) && isnan(m_sill(NULL)));
    m_x -= 100; m_psi -= 40;
    /* the aircraft stops 0.5 m beside its place: planned again from where the bridge stands. The same instance, nothing moves */
    from = ub_anchor(m_x, m_z, m_x, m_z - 100, m_psi); m_x += 0.4; m_z -= 0.3; m_psi += 1.5f; frames(3);
    to = ub_anchor(m_x, m_z, m_x, m_z - 100, m_psi); ub_to_local(&from, tower.x, tower.z, &x, &z); ub_from_local(&to, x, z, &other.x, &other.z); other.h -= 1.5; other.cab -= 1.5;
    CHECK(ub_replan(&other, 1, 0, 0, &opt, 0, &p, &from, &to, &work, &again) == UB_OK);
    was = *v; n = m_created; anchor_here(); ub_plan_pack(&again, 8, m_plan); frames(3);
    CHECK(m_created == n && NEAR(v->at.x, was.at.x, 0.002) && NEAR(v->at.z, was.at.z, 0.002) && NEAR(ub_wrap(v->at.heading - was.at.heading), 0, 0.001));
    for (i = 0; i < JV_COUNT; ++i) CHECK(NEAR(ub_wrap(v->data[i] - was.data[i]), 0, 0.002));
    m_way = 2; frames(3); q = ub_way(&again, &ub_std, 2.0); stands(v, &x, &z, &fl, &wh, &ro);
    ub_to_local(&to, ub_std.cx, ub_std.cz, &lx, &lz); CHECK(NEAR(x, lx, 0.002) && NEAR(z, lz, 0.002) && NEAR(fl, 100 + deck - 0.10, 0.002));
    m_way = 0;
    /* values that are none: it stays at the start of its way; a plan that is none: nothing is drawn */
    m_way = NAN; m_canopy = NAN; frames(1); CHECK(m_instances == 1 && v->data[JV_CANOPY] == 0 && isfinite(v->at.x) && isfinite(v->data[JV_LENGTH])); m_way = m_canopy = 0;
    m_log[0] = 0; m_plan[0] = 9; m_plan[11] = NAN; frames(20); CHECK(!m_instances && status() == 4 && m_next > 0.1f && strstr(m_log, "cannot be read") && !strstr(strstr(m_log, "cannot") + 1, "cannot"));
    m_anchor[0] = NAN; ub_plan_pack(&again, 10, m_plan); frames(2); CHECK(!m_instances);
    anchor_here(); ub_plan_pack(&again, 11, m_plan); frames(2); CHECK(m_instances == 1 && status() == 1);
    m_show = 0; frames(1); CHECK(!m_instances && status() == 1); m_show = 1;
    /* the dark bridge, another size: its own two pictures. A new flight in between, the plugin off and on in the middle of a copy: no half file stays behind */
    p.size = 1; p.style = 3; p.l0 = 20; p.lw = 24; ub_plan_pack(&p, 12, m_plan); anchor_here(); frames(2);
    CHECK(status() == 0 && !m_instances);
    frames(1); CHECK(parts_left() == 1); XPluginDisable(); CHECK(!parts_left() && file_size(m_ground, m_picture[4]) < 0); XPluginEnable(); frames(20); loads(); frames(2);
    CHECK(status() == 1 && bridge(7) && files_equal(m_picture[3]) && files_equal(m_picture[4]) && files_equal(m_picture[5]) && !parts_left());
    /* the next flight, the next session: a good copy is not written again */
    node = file_node(m_ground, m_picture[3]);
    XPluginReceiveMessage(0, XPLM_MSG_AIRPORT_LOADED, NULL); CHECK(!m_instances && status() == 0); frames(3); CHECK(m_instances == 1 && status() == 1);
    XPluginDisable(); XPluginStop(); CHECK(!m_instances && !m_objects && !m_accessors);
    { char a[256], b[256], c[256]; m_loads = 0; CHECK(XPluginStart(a, b, c) && XPluginEnable()); }
    frames(30); loads(); frames(2); CHECK(status() == 1 && bridge(7) && file_node(m_ground, m_picture[3]) == node);
#define AGAIN(k, serial_) do { p.size = (k) / 4; p.style = (k) % 4; p.l0 = p.size ? 20 : 15; ub_plan_pack(&p, serial_, m_plan); XPluginDisable(); XPluginStop(); { char a_[256], b_[256], c_[256]; m_loads = 0; m_log[0] = 0; CHECK(XPluginStart(a_, b_, c_) && XPluginEnable()); } frames(30); loads(); frames(2); } while (0)
    /* X-Plane was updated: the new picture comes; the last byte counts too */
    file_make(m_textures, m_picture[3], m_size[3], 77); { FILE *f = fopen(path_of(m_textures, m_picture[4]), "ab"); fputc(1, f); fclose(f); }
    AGAIN(7, 13); CHECK(status() == 1 && files_equal(m_picture[3]) && files_equal(m_picture[4]) && file_node(m_ground, m_picture[3]) != node && !parts_left());
    /* no write access: the old picture serves; without one it is said */
    file_make(m_textures, m_picture[3], m_size[3], 78); chmod(path_of(m_ground, ""), 0555);
    AGAIN(7, 14); CHECK(status() == 1 && !files_equal(m_picture[3]) && file_size(m_ground, m_picture[3]) == m_size[3]);
    chmod(path_of(m_ground, ""), 0755); copies_remove(); chmod(path_of(m_ground, ""), 0555);
    AGAIN(7, 15); CHECK(status() == 3 && !m_instances && !m_loads && strstr(m_log, "could not be copied") && !parts_left()); n = (int)strlen(m_log); frames(200); CHECK((int)strlen(m_log) == n && m_next > 0.1f);
    chmod(path_of(m_ground, ""), 0755);
    XPluginReceiveMessage(0, XPLM_MSG_AIRPORT_LOADED, NULL); frames(30); loads(); frames(2); CHECK(status() == 1);        /* tried again at the next flight */
    /* X-Plane's file is missing, empty, or no picture */
    copies_remove(); remove(path_of(m_textures, m_picture[1])); AGAIN(0, 16); CHECK(status() == 2 && !m_instances && !m_loads && strstr(m_log, "jetway_1_LIT.dds is missing or damaged") && file_size(m_ground, m_picture[1]) < 0 && !parts_left());
    file_make(m_textures, m_picture[1], 900, 0); AGAIN(0, 17); CHECK(status() == 2);
    file_make(m_textures, m_picture[1], m_size[1], 0); { FILE *f = fopen(path_of(m_textures, m_picture[1]), "r+b"); fputs("<htm", f); fclose(f); } AGAIN(0, 18); CHECK(status() == 2);
    file_make(m_textures, m_picture[1], m_size[1], 1);
    /* our object is missing: nothing is written into the folder; or damaged */
    copies_remove(); AGAIN(4, 19); CHECK(status() == 4 && strstr(m_log, "a380x_upper_bridge_l0.obj is missing or damaged") && file_size(m_ground, m_picture[0]) < 0 && !m_loads);
    p.size = 0; p.l0 = 15; ub_plan_pack(&p, 20, m_plan); frames(30); loads(); frames(2); CHECK(status() == 1 && m_instances == 1);      /* another one is not affected */
    file_make(m_ground, "a380x_upper_bridge_l0.obj", 100, 0); p.size = 1; p.l0 = 20; ub_plan_pack(&p, 23, m_plan); frames(30); CHECK(status() == 4 && !m_instances);
    XPluginReceiveMessage(0, XPLM_MSG_AIRPORT_LOADED, NULL); frames(30); loads(); frames(2); CHECK(status() == 1 && bridge(4)); remove(path_of(m_ground, "a380x_upper_bridge_l0.obj"));      /* looked for again at the next flight */
    m_bad_object = 1; AGAIN(1, 21); CHECK(status() == 4 && !m_instances && strstr(m_log, "a380x_upper_bridge_s1.obj is missing or damaged")); m_bad_object = 0;
    /* A380XAvionics goes: nothing stays behind */
    AGAIN(0, 22); CHECK(m_instances == 1); m_upper = 0; frames(1); CHECK(!m_instances); m_upper = 1; frames(200); CHECK(m_instances == 1);
    /* together with the vehicles; both gone at the end */
    m_in[GS_STAIRS] = 1; frames(1); loads(); frames(2); CHECK(m_instances == 3); m_in[GS_STAIRS] = 0; frames(1); CHECK(m_instances == 1 && m_next > 0);
}
/* A vehicle's own frame in that of the aircraft, which looks to the east */
static int stands_at(const MockInstance *v, double x, double z, double a) { return v && NEAR(v->at.x, m_x - m_shift + z - REF_Z, 0.01) && NEAR(v->at.z, m_z - x, 0.01) && NEAR(v->at.heading, 90 + a, 0.01); }
static void vehicles_beside_bridges(void)
{
    /* a380x/xp12/ground/place is not there: the usual places */
    m_in[GS_ASU] = m_in[GS_ACU] = 1; frames(1); loads(); frames(2);
    CHECK(m_instances == 2 && stands_at(one(GV_ASU, 0), 8.4, 23.6, 90) && stands_at(one(GV_ACU, 0), 8.9, 15.3, 90) && one(GV_ASU, 0)->data[IV_BRIDGE] == 1 && one(GV_ACU, 0)->data[IV_BRIDGE] == 1);
    /* the second ones, with the other hoses */
    m_places = 1; m_place[GS_ASU] = m_place[GS_ACU] = 1; frames(2);
    CHECK(m_instances == 2 && stands_at(one(GV_ASU, 0), -11.0, 27.9, 0) && stands_at(one(GV_ACU, 0), 3.3, 23.0, 180) && one(GV_ASU, 0)->data[IV_BRIDGE] == -1 && one(GV_ACU, 0)->data[IV_BRIDGE] == -1);
    /* a bridge in its way: not seen to drive, but there. The bits are those of its second row */
    m_place[GS_ACU] = 1 | GS_APPEARS << 3; m_in[GS_ACU] = 0.9f; frames(2); CHECK(m_instances == 1 && !one(GV_ACU, 0) && one(GV_ASU, 0));
    m_in[GS_ACU] = 1; frames(1); CHECK(stands_at(one(GV_ACU, 0), 3.3, 23.0, 180));
    m_out[GS_ACU] = 0.01f; frames(1); CHECK(!one(GV_ACU, 0) && one(GV_ASU, 0));
    m_out[GS_ACU] = 0; m_place[GS_ACU] = 1 | GS_APPEARS << 1; m_in[GS_ACU] = 0.9f; frames(1); CHECK(one(GV_ACU, 0) != NULL);      /* those of the other row change nothing */
    m_in[GS_ASU] = m_in[GS_ACU] = 0; frames(1); CHECK(!m_instances);
    /* a bridge at the place of the left dispenser: only the right one is seen */
    m_place[GS_FUEL] = 1 | GS_UNSEEN << 1; m_in[GS_FUEL] = 1; frames(2); CHECK(m_instances == 1 && stands_at(one(GV_DISPENSER, 0), -19.8, 3.0, 0));
    m_in[GS_FUEL] = 0; frames(1); CHECK(!m_instances);
    /* the tug is not seen to come, but it drives away: that is somewhere else */
    m_place[GS_TUG] = 1 | GS_APPEARS << 3; m_in[GS_TUG] = 0.9f; frames(1); loads(); frames(1); CHECK(!m_instances);
    m_in[GS_TUG] = 1; frames(1); CHECK(stands_at(one(GV_TUG, 0), 0, 30.24, 0) && one(GV_TUG, 0)->data[IV_BRIDGE] == 1);      /* its arms close the same way as ever */
    m_out[GS_TUG] = 0.5f; frames(1); CHECK(one(GV_TUG, 0) != NULL);
    m_in[GS_TUG] = m_out[GS_TUG] = 0; frames(1); CHECK(!m_instances);
    /* the other plugin goes and comes again without it */
    m_places = 0; m_in[GS_ASU] = 1; frames(1); CHECK(stands_at(one(GV_ASU, 0), 8.4, 23.6, 90));
    m_in[GS_ASU] = 0; frames(1); CHECK(!m_instances);
}
int main(int argc, char **argv)
{
    char a[256], b[256], c[256];
    MockInstance *v;
    double x, z;
    int i;
    snprintf(m_root, sizeof(m_root), "%s/X-Plane 12/", argc > 1 ? argv[1] : "/tmp/a380x_ground_test");
    files_make();
    CHECK(XPluginStart(a, b, c) && m_accessors == IV_COUNT + JV_COUNT + 2 && XPluginEnable());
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
    vehicles_beside_bridges();
    /* tug: holds the gear, moves with the aircraft, turns with the nose wheels, drives away from where it let go */
    m_in[GS_TUG] = 1; frames(1); loads(); frames(1);
    v = one(GV_TUG, 0);
    CHECK(v && NEAR(v->at.x, m_x - m_shift + 30.24 - REF_Z, 0.01) && NEAR(v->at.heading, 90, 0.01));
    m_x -= 60; m_steer = 30; frames(1);
    CHECK(NEAR(v->at.x, m_x - m_shift + 30.24 - REF_Z, 0.01) && NEAR(v->at.z, m_z, 0.01) && NEAR(v->at.heading, 120, 0.01));
    m_step = -0.05; frames(20); m_step = 0.0; CHECK(NEAR(v->at.x, m_x - m_shift + 30.24 - REF_Z, 0.001) && NEAR(v->at.heading, 120, 0.01));      /* pushed back: never a frame behind the gear */
    x = v->at.x; m_out[GS_TUG] = 0.02f; m_steer = 0; frames(1);
    CHECK(NEAR(v->at.x, x, 0.01) && NEAR(v->at.heading, 120, 0.01));
    m_x += 100; frames(1); CHECK(NEAR(v->at.x, x, 0.01));
    /* A380XAvionics reloads: nothing stays behind */
    m_there = 0; XPluginReceiveMessage(0, XPLM_MSG_PLANE_LOADED, NULL); frames(1); CHECK(!m_instances);
    m_there = 1; frames(2);
    upper_bridge();
    XPluginDisable(); XPluginStop();
    CHECK(!m_instances && !m_objects && !m_accessors && !m_loop && !m_follows);
    files_remove();
    if (failures) return 1;
    puts("ground equipment plugin: loading, poses, slope, origin shift, replay, tug, clean-up and the upper deck bridge passed");
    return 0;
}
