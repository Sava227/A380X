/* SPDX-License-Identifier: GPL-3.0-or-later
 * A380X ground equipment: our own vehicles, chocks and cones around the parked aircraft, drawn as X-Plane instances.
 *
 * It decides nothing. A380XAvionics (a380x_efb_flypad.inc) publishes how far each service has come or gone,
 *   a380x/xp12/ground/in[11]   0 away ... 1 at the aircraft        a380x/xp12/ground/out[11]   0 ... 1 of the departure
 *   a380x/xp12/ground/place[11]   which of two places it takes and what is seen of it beside jet bridges (gs_seen); without it: the usual ones
 * and a380x_ground_model.h makes a pose of it. Pause, simulation rate, cancel and recall therefore need no state here.
 *
 * The vehicles stand on the ground, not on the aircraft: a service keeps the aircraft's place of the moment it was called
 * (its anchor). Only the tug follows the nose gear once it holds it. Nothing is drawn in a replay (the anchors are not
 * recorded) or when the aircraft was taken somewhere else.
 *
 * The objects (objects/ground/a380x_gse_*.obj) load in the background when their service is called for the first time.
 * The jet bridge to the upper deck: a380x_upper_bridge.inc. What all of them sound like: a380x_ground_sound.inc. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "XPLMDataAccess.h"
#include "XPLMGraphics.h"
#include "XPLMInstance.h"
#include "XPLMPlugin.h"
#include "XPLMProcessing.h"
#include "XPLMScenery.h"
#include "XPLMUtilities.h"
#include "../a380x_version.h"
#include "a380x_ground_model.h"
#if IBM
#include <windows.h>
#endif

#define REF_Y 0.853   /* X-Plane's reference point of the aircraft in the frame of its objects (acf _cgY, _cgZ) */
#define REF_Z 4.877

/* What an object can move with; registered before the first object loads, or the instances would not get their values */
enum { IV_LIFT, IV_BRIDGE, IV_STEER, IV_WHEEL, IV_LAMPS, IV_COUNT };
static const char *const iv_names[IV_COUNT + 1] = {
    "a380x/xp12/ground/v/lift",      /* platform above the ground, metres */
    "a380x/xp12/ground/v/bridge",    /* bridge plate, hose or cable: 0 away, 1 at the aircraft (- 1: gs_hook) */
    "a380x/xp12/ground/v/steer",     /* front wheels, degrees, + right */
    "a380x/xp12/ground/v/wheel",     /* wheels turned, degrees, + forwards */
    "a380x/xp12/ground/v/lamps",     /* 1 = driving lights and beacon */
    NULL
};
static XPLMDataRef iv_refs[IV_COUNT];
static float iv_read(void *refcon) { (void)refcon; return 0.0f; }

enum { R_IN, R_OUT, R_PLACE, R_STEER, R_X, R_Y, R_Z, R_PSI, R_TRUE_PSI, R_THETA, R_PHI, R_LAT0, R_LON0, R_REPLAY, R_COUNT };
static const char *const ref_names[R_COUNT] = {
    "a380x/xp12/ground/in", "a380x/xp12/ground/out", "a380x/xp12/ground/place", "a380x/xp12/pushback/steer_deg",
    "sim/flightmodel/position/local_x", "sim/flightmodel/position/local_y", "sim/flightmodel/position/local_z",
    "sim/flightmodel/position/psi", "sim/flightmodel/position/true_psi", "sim/flightmodel/position/theta", "sim/flightmodel/position/phi",
    "sim/flightmodel/position/lat_ref", "sim/flightmodel/position/lon_ref", "sim/time/is_in_replay"
};
static XPLMDataRef refs[R_COUNT];

typedef struct { double x, y, z, psi; } Place;                       /* local coordinates; psi from the local north */
typedef struct { int set; Place at; double lat, lon, alt, north; } Anchor;   /* north = true heading less psi */
static Anchor anchors[GS_SERVICES];
static struct { Place at; double theta, phi, north; } aircraft;
static float origin[2];

static XPLMObjectRef objects[GV_TYPES];
static int asked[GV_TYPES];                                          /* 1 loading, 2 there, 3 missing */
static struct { XPLMInstanceRef instance; double x, z, ground, pitch, roll, age, lift, steer; XPLMDrawInfo_t at; float data[IV_COUNT]; } drawn[sizeof(gs_vehicles) / sizeof(gs_vehicles[0])];
static XPLMProbeRef probe;
static XPLMFlightLoopID loop[2];                                     /* before the flight model, and after it */
static int tug_holds;                                                /* the nose gear, in this frame */
static char folder[1024], system_folder[1024];                       /* objects/ground/, from the X-Plane folder; the X-Plane folder */

static double ref_float(int i) { double v = refs[i] ? (double)XPLMGetDataf(refs[i]) : 0.0; return isfinite(v) ? v : 0.0; }

/* ---- Objects ------------------------------------------------------------------------------------------------------ */
static void object_loaded(XPLMObjectRef object, void *refcon)
{
    int type = (int)(intptr_t)refcon;
    char line[200];
    objects[type] = object;
    asked[type] = object ? 2 : 3;
    if (object) return;
    snprintf(line, sizeof(line), "A380X ground equipment: objects/ground/a380x_gse_%s.obj is missing or damaged\n", gs_types[type].object);
    XPLMDebugString(line);
}
static void object_ask(int type)
{
    char path[1200];
    if (asked[type]) return;
    asked[type] = 1;
    snprintf(path, sizeof(path), "%sa380x_gse_%s.obj", folder, gs_types[type].object);
    XPLMLoadObjectAsync(path, object_loaded, (void *)(intptr_t)type);
}
static void hide(int i)
{
    if (drawn[i].instance) XPLMDestroyInstance(drawn[i].instance);
    memset(&drawn[i], 0, sizeof(drawn[i]));
}
static void hide_all(void) { int i; for (i = 0; i < GS_VEHICLES; ++i) hide(i); }

/* ---- Where ---------------------------------------------------------------------------------------------------------- */
/* A pose in the frame of an aircraft that stands at `f` */
static void to_local(const Place *f, GsPose p, double *x, double *z, double *heading)
{
    double h = f->psi * GS_RAD, ahead = p.z - REF_Z;
    *x = f->x + sin(h) * ahead - cos(h) * p.x;
    *z = f->z - cos(h) * ahead - sin(h) * p.x;
    *heading = f->psi + p.a;
}
/* Height of a point of the aircraft as it stands now: roll about z, then pitch about x (as in A380XDoors.c) */
static double point_height(const double p[3])
{
    double x = -p[0], y = p[1] - REF_Y, z = REF_Z - p[2], ph = aircraft.phi * GS_RAD, th = aircraft.theta * GS_RAD;
    return aircraft.at.y + (y * cos(ph) - x * sin(ph)) * cos(th) - z * sin(th);
}
static void anchor_set(Anchor *a, Place at)
{
    a->at = at;
    a->north = aircraft.north;
    XPLMLocalToWorld(at.x, at.y, at.z, &a->lat, &a->lon, &a->alt);
    a->set = 1;
}
/* X-Plane moved the origin of its local coordinates: the places on the earth stay */
static void anchors_follow_origin(void)
{
    float now[2] = {(float)ref_float(R_LAT0), (float)ref_float(R_LON0)};
    int i;
    if (now[0] == origin[0] && now[1] == origin[1]) return;
    origin[0] = now[0]; origin[1] = now[1];
    for (i = 0; i < GS_SERVICES; ++i) if (anchors[i].set) {
        XPLMWorldToLocal(anchors[i].lat, anchors[i].lon, anchors[i].alt, &anchors[i].at.x, &anchors[i].at.y, &anchors[i].at.z);
        anchors[i].at.psi += anchors[i].north - aircraft.north;
        anchors[i].north = aircraft.north;
    }
    for (i = 0; i < GS_VEHICLES; ++i) drawn[i].age = 1e9;
}
/* The tug holds the nose gear: it stands as the nose wheels do. Its frame is the aircraft's, turned about the gear. */
static Place tug_frame(double steer)
{
    static const GsPose gear = {0.0, 30.24, 0.0};
    Place f = aircraft.at;
    double x, z, heading;
    to_local(&f, gear, &x, &z, &heading);
    f.psi += steer;
    f.x = x - sin(f.psi * GS_RAD) * (gear.z - REF_Z);
    f.z = z + cos(f.psi * GS_RAD) * (gear.z - REF_Z);
    return f;
}
static void ground_at(int i, double x, double z, double heading, double dt)
{
    XPLMProbeInfo_t info;
    double h = heading * GS_RAD;
    drawn[i].age += dt;
    if (drawn[i].age < 1.0 && hypot(x - drawn[i].x, z - drawn[i].z) < 0.01) return;
    drawn[i].x = x; drawn[i].z = z; drawn[i].age = 0.0;
    memset(&info, 0, sizeof(info));
    info.structSize = sizeof(info);
    if (!probe || XPLMProbeTerrainXYZ(probe, (float)x, (float)aircraft.at.y, (float)z, &info) != xplm_ProbeHitTerrain) {
        if (!drawn[i].instance) drawn[i].ground = aircraft.at.y - 5.44;      /* height of the reference point on its wheels */
        return;
    }
    drawn[i].ground = info.locationY;
    if (info.normalY < 0.5f) { drawn[i].pitch = drawn[i].roll = 0.0; return; }
    drawn[i].pitch = gs_limit(atan2(-(info.normalX * sin(h) - info.normalZ * cos(h)), info.normalY) / GS_RAD, -5.0, 5.0);
    drawn[i].roll = gs_limit(atan2(info.normalX * cos(h) + info.normalZ * sin(h), info.normalY) / GS_RAD, -5.0, 5.0);
}

#include "a380x_ground_sound.inc"

/* ---- One vehicle ------------------------------------------------------------------------------------------------------ */
static void show(int i, double in, double out, double dt)
{
    const GsVehicle *v = &gs_vehicles[i];
    const GsType *type = &gs_types[v->type];
    const Place *f = &anchors[v->service].at;
    XPLMDrawInfo_t info;
    GsView w;
    double x, z, heading, soft = gs_limit(dt / 0.5, 0.0, 1.0), fresh = drawn[i].instance == NULL;
    float data[IV_COUNT];
    if (!gs_view(v, in, out, &w) || asked[v->type] == 3) { hide(i); return; }
    if (asked[v->type] != 2) return;
    to_local(f, w.pose, &x, &z, &heading);
    if (fresh) drawn[i].age = 1e9;
    ground_at(i, x, z, heading, dt);
    if (fresh) {
        drawn[i].instance = XPLMCreateInstance(objects[v->type], (const char **)iv_names);
        if (!drawn[i].instance) return;
    }
    memset(data, 0, sizeof(data));
    if (v->sill[0] != 0.0) {          /* the platform follows the sill: the aircraft settles while it is loaded */
        double edge = drawn[i].ground + type->reach * tan(drawn[i].pitch * GS_RAD);
        double target = gs_limit(point_height(v->sill) - v->below - edge, type->rest, type->top);
        drawn[i].lift += (target - drawn[i].lift) * (fresh || drawn[i].lift <= 0.0 ? 1.0 : soft);
        data[IV_LIFT] = (float)(type->rest + (drawn[i].lift - type->rest) * gs_limit(w.raise / 0.75, 0.0, 1.0));
    }
    data[IV_BRIDGE] = (float)(gs_hook(v) * gs_limit(w.raise * 4.0 - 3.0, 0.0, 1.0));
    {
        double steer = atan(type->wheelbase * w.curve) / GS_RAD;
        drawn[i].steer += (steer - drawn[i].steer) * (fresh ? 1.0 : soft);
    }
    data[IV_STEER] = (float)drawn[i].steer;
    data[IV_WHEEL] = type->wheel > 0.0 ? (float)fmod(w.rolled / type->wheel / GS_RAD, 360.0) : 0.0f;
    data[IV_LAMPS] = (float)(w.driving || (w.raise > 0.0 && w.raise < 1.0) || v->service == GS_TUG);
    memset(&info, 0, sizeof(info));
    info.structSize = sizeof(info);
    info.x = (float)x; info.y = (float)drawn[i].ground; info.z = (float)z;
    info.pitch = (float)drawn[i].pitch; info.heading = (float)heading; info.roll = (float)drawn[i].roll;
    gys_vehicle(i, &w, in, out, x, drawn[i].ground, z, dt);
    if (!fresh && !memcmp(&info, &drawn[i].at, sizeof(info)) && !memcmp(data, drawn[i].data, sizeof(data))) return;      /* it stands still */
    drawn[i].at = info; memcpy(drawn[i].data, data, sizeof(data));
    XPLMInstanceSetPosition(drawn[i].instance, &info, data);
}

static void aircraft_read(void)
{
    aircraft.at.x = refs[R_X] ? XPLMGetDatad(refs[R_X]) : 0.0;
    aircraft.at.y = refs[R_Y] ? XPLMGetDatad(refs[R_Y]) : 0.0;
    aircraft.at.z = refs[R_Z] ? XPLMGetDatad(refs[R_Z]) : 0.0;
    aircraft.at.psi = ref_float(R_PSI); aircraft.theta = ref_float(R_THETA); aircraft.phi = ref_float(R_PHI);
    aircraft.north = ref_float(R_TRUE_PSI) - aircraft.at.psi;
}
/* After the flight model: the tug stands where the nose gear is in this frame, not where it was in the last one. X-Plane forbids making anything at this
 * moment (XPLMProcessing.h: it may crash), so whatever loads, comes, goes or sounds is done in flight_loop(), before the flight model. */
static float tug_follows(float since, float elapsed, int counter, void *refcon)
{
    int i;
    (void)since; (void)elapsed; (void)counter; (void)refcon;
    if (!tug_holds) return 0.2f;
    aircraft_read();
    anchor_set(&anchors[GS_TUG], tug_frame(ref_float(R_STEER)));
    for (i = 0; i < GS_VEHICLES; ++i) if (gs_vehicles[i].service == GS_TUG && drawn[i].instance) {
        XPLMDrawInfo_t info = drawn[i].at;
        GsView w;
        double x, z, heading;
        if (!gs_view(&gs_vehicles[i], 1.0, 0.0, &w)) continue;
        to_local(&anchors[GS_TUG].at, w.pose, &x, &z, &heading);
        info.x = (float)x; info.z = (float)z; info.heading = (float)heading;
        if (!memcmp(&info, &drawn[i].at, sizeof(info))) continue;
        drawn[i].at = info;
        XPLMInstanceSetPosition(drawn[i].instance, &info, drawn[i].data);
    }
    return -1.0f;
}

/* 1 = call again in the next frame */
static int vehicles_frame(double dt, int replay)
{
    float in[GS_SERVICES], out[GS_SERVICES];
    int place[GS_SERVICES] = {0}, row[GS_SERVICES] = {0}, i, any = 0;
    memset(in, 0, sizeof(in)); memset(out, 0, sizeof(out)); tug_holds = 0;
    if (!refs[R_IN] || !refs[R_OUT] || XPLMGetDatavf(refs[R_IN], in, 0, GS_SERVICES) != GS_SERVICES ||
        XPLMGetDatavf(refs[R_OUT], out, 0, GS_SERVICES) != GS_SERVICES) { hide_all(); refs[R_IN] = refs[R_OUT] = NULL; return 0; }
    for (i = 0; i < GS_SERVICES; ++i) {
        Anchor *a = &anchors[i];
        if (!(in[i] > 0.0f)) { a->set = 0; continue; }
        any = 1;
        if (i == GS_TUG && in[i] >= 1.0f && !(out[i] > 0.0f)) { anchor_set(a, tug_frame(ref_float(R_STEER))); tug_holds = !replay; }
        else if (!a->set) anchor_set(a, aircraft.at);
        /* the aircraft was put somewhere else while it was being served */
        else if (!(out[i] > 0.0f) && hypot(a->at.x - aircraft.at.x, a->at.z - aircraft.at.z) > 3.0 && i != GS_TUG) in[i] = 0.0f;
    }
    if (!any || replay) { hide_all(); return any; }
    if (refs[R_PLACE] && XPLMGetDatavi(refs[R_PLACE], place, 0, GS_SERVICES) != GS_SERVICES) { memset(place, 0, sizeof(place)); refs[R_PLACE] = NULL; }
    for (i = 0; i < GS_VEHICLES; ++i) {
        const GsVehicle *v = &gs_vehicles[i];
        int s = v->service, seen = gs_seen(place[s], row[s]++), drives = in[s] < 1.0f || (out[s] > 0.0f && s != GS_TUG);      /* the tug leaves far from the bridges */
        if (!(in[s] > 0.0f) || !gs_in_use(v, place[s]) || seen == GS_UNSEEN) { hide(i); continue; }
        object_ask(v->type);
        if (seen == GS_APPEARS && drives) hide(i);
        else show(i, in[s], out[s], dt);
    }
    return 1;
}

#include "a380x_upper_bridge.inc"

static float flight_loop(float since, float elapsed, int counter, void *refcon)
{
    int i, replay, vehicles, bridge, sounds;
    (void)elapsed; (void)counter; (void)refcon;
    for (i = 0; i < R_COUNT; ++i) if (!refs[i]) refs[i] = XPLMFindDataRef(ref_names[i]);
    aircraft_read();
    anchors_follow_origin();
    replay = refs[R_REPLAY] && XPLMGetDatai(refs[R_REPLAY]);
    vehicles = vehicles_frame(since, replay); bridge = up_frame(since, replay); sounds = gys_frame(since, replay);
    return vehicles || bridge || sounds ? -1.0f : 0.2f;
}

/* ---- Plugin -------------------------------------------------------------------------------------------------------------- */
static int folder_find(void)
{
    char file[1024] = "";
    size_t n;
    int i;
    XPLMGetPluginInfo(XPLMGetMyID(), NULL, file, NULL, NULL);
    XPLMGetSystemPath(system_folder);
    for (i = 0; i < 4; ++i) {      /* A380XGround.xpl, mac_x64, A380XGround, plugins */
        char *a = strrchr(file, '/'), *b = strrchr(file, '\\');
        if (b && (!a || b > a)) a = b;
        if (!a) return 0;
        *a = 0;
    }
    n = strlen(system_folder);
    if (!n || strncmp(file, system_folder, n)) return 0;                     /* objects load from below the X-Plane folder only */
    return snprintf(folder, sizeof(folder), "%s/objects/ground/", file + n) < (int)sizeof(folder);
}
PLUGIN_API int XPluginStart(char *name, char *signature, char *description)
{
    int i;
    strcpy(name, "A380X Ground Equipment");
    strcpy(signature, "org.a380x.xp12.ground");
    strcpy(description, "Ground vehicles, chocks, cones and the upper jet bridge at the parked A380.");
    a380x_version_start("A380XGround", description, XPLMDebugString);
    XPLMEnableFeature("XPLM_USE_NATIVE_PATHS", 1);
    if (!folder_find()) { XPLMDebugString("A380X ground equipment: the aircraft's folder was not found\n"); return 0; }
    for (i = 0; i < IV_COUNT; ++i)
        iv_refs[i] = XPLMRegisterDataAccessor(iv_names[i], xplmType_Float, 0, NULL, NULL, iv_read, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    up_start();
    {
        XPLMCreateFlightLoop_t make = {sizeof(make), xplm_FlightLoop_Phase_BeforeFlightModel, flight_loop, NULL};
        loop[0] = XPLMCreateFlightLoop(&make);
        make.phase = xplm_FlightLoop_Phase_AfterFlightModel; make.callbackFunc = tug_follows;
        loop[1] = XPLMCreateFlightLoop(&make);
        for (i = 0; i < 2; ++i) XPLMScheduleFlightLoop(loop[i], 1.0f, 1);
    }
    XPLMDebugString("A380X ground equipment: ready\n");
    return 1;
}
PLUGIN_API void XPluginStop(void)
{
    int i;
    for (i = 0; i < 2; ++i) { if (loop[i]) XPLMDestroyFlightLoop(loop[i]); loop[i] = NULL; }
    gys_stop(); hide_all(); up_stop();
    for (i = 0; i < GV_TYPES; ++i) { if (objects[i]) XPLMUnloadObject(objects[i]); objects[i] = NULL; asked[i] = 0; }
    if (probe) { XPLMDestroyProbe(probe); probe = NULL; }
    for (i = 0; i < IV_COUNT; ++i) { if (iv_refs[i]) XPLMUnregisterDataAccessor(iv_refs[i]); iv_refs[i] = NULL; }
}
PLUGIN_API int XPluginEnable(void) { if (!probe) probe = XPLMCreateProbe(xplm_ProbeY); return 1; }
PLUGIN_API void XPluginDisable(void) { gys_silence(); hide_all(); up_hide(); copy_stop(); }
PLUGIN_API void XPluginReceiveMessage(XPLMPluginID from, int message, void *param)
{
    (void)from;
    gys_message(message, param);
    if ((message == XPLM_MSG_PLANE_LOADED && param == NULL) || message == XPLM_MSG_AIRPORT_LOADED) {     /* a new flight with the same aircraft sends only the second */
        gys_reset(); hide_all(); up_reset(); memset(anchors, 0, sizeof(anchors)); memset(refs, 0, sizeof(refs)); tug_holds = 0; }
}
