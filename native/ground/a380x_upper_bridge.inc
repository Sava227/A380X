/* SPDX-License-Identifier: GPL-3.0-or-later
 * The jet bridge to the upper deck door U1L, included by A380XGround.c. It decides nothing: A380XAvionics publishes a plan (upper_bridge.h), the place on the earth it
 * was made for, and how far the bridge has come; here it becomes a pose on the terrain. The pose is a function of these values, not of the time, so pause, simulation
 * rate, a low frame rate, a jump in time and the way back need nothing here. Only the floor of the cab follows the sill, which moves while the aircraft is loaded.
 *
 * The object wears X-Plane's own jetway textures. They belong to Laminar Research and are never part of this aircraft: the first time a bridge is asked for, they are
 * copied from the pilot's own X-Plane into objects/ground/, a piece in each frame. */
#include "upper_bridge.h"
#include <stdlib.h>

/* What the object moves with (tools/ground/make_upper_bridge.py) */
enum { JV_FLOOR, JV_PITCH, JV_LENGTH, JV_CAB, JV_LEGS, JV_STEER, JV_WHEEL_L, JV_WHEEL_R, JV_STAIRS, JV_CANOPY, JV_LAMPS, JV_COUNT };
static const char *const jv_names[JV_COUNT + 1] = {
    "a380x/xp12/ground/j/floor",     /* floor at the tower above the ground there, metres */
    "a380x/xp12/ground/j/pitch",     /* tunnel, degrees, + cab end up */
    "a380x/xp12/ground/j/length",    /* tower to the cab's pivot along the tunnel, metres */
    "a380x/xp12/ground/j/cab",       /* cab against the tunnel, degrees, + right */
    "a380x/xp12/ground/j/legs",      /* floor above the ground at the legs, square to the tunnel, metres */
    "a380x/xp12/ground/j/steer",     /* drive against the tunnel, degrees, + right */
    "a380x/xp12/ground/j/wheel_l", "a380x/xp12/ground/j/wheel_r",      /* degrees, + towards the cab */
    "a380x/xp12/ground/j/stairs",    /* degrees below the tunnel, 0 = folded beside it */
    "a380x/xp12/ground/j/canopy",    /* 0 folded, 1 on the skin */
    "a380x/xp12/ground/j/lamps",     /* 1 = beacons */
    NULL
};
static XPLMDataRef jv_refs[JV_COUNT];

enum { U_PLAN, U_LAT, U_LON, U_PSI, U_SHOW, U_WAY, U_CANOPY, U_LAMPS, U_COUNT };
static const char *const up_names[U_COUNT] = {
    "a380x/xp12/ground/upper/plan", "a380x/xp12/ground/upper/anchor_lat", "a380x/xp12/ground/upper/anchor_lon", "a380x/xp12/ground/upper/anchor_psi",
    "a380x/xp12/ground/upper/show", "a380x/xp12/ground/upper/way", "a380x/xp12/ground/upper/canopy", "a380x/xp12/ground/upper/lamps"
};
enum { UP_LOADING, UP_READY, UP_NO_TEXTURE, UP_NOT_COPIED, UP_NO_OBJECT };      /* a380x/xp12/ground/upper/status */
enum { UP_NOT_ASKED, UP_ON_DISK, UP_COMES, UP_THERE, UP_MISSING };              /* an object: only looked at; textures first; X-Plane loads it; loaded; never */
static const double up_sill[3] = {3.377, 3.885, 14.197};                        /* middle of the sill of U1L in the frame of the aircraft's objects */
enum { TG_TOWER, TG_FOOT, TG_STAIRS, TG_DOOR, TG_COUNT };                       /* where the ground is probed: tower, wheels, foot of the stairs, wheels when docked */

static struct {
    XPLMDataRef refs[U_COUNT], status_ref, sill_ref;
    float look;                      /* seconds until missing datarefs are looked for again */
    int status, serial, valid, fresh, here, object;      /* fresh: a new plan or new coordinates; here: the aircraft stands about where it should; object: the one the plan needs */
    float sill_m;
    UbPlan plan;
    UbDrive drive;
    double lat, lon, alt, psi;       /* the anchor on the earth .. */
    UbAnchor at;                     /* .. and in local coordinates */
    double sill;                     /* height of the sill the cab stands at, above the ground at the tower: follows the aircraft's slowly */
    float origin[2];                 /* of the local coordinates */
    struct { double x, z, y, age; } ground[TG_COUNT];
    XPLMObjectRef objects[8];        /* s0..s3, l0..l3 */
    int asked[8];                    /* UP_NOT_ASKED .. */
    XPLMInstanceRef instance;
    int shown;                       /* the object of the instance */
    XPLMDrawInfo_t info;
    float data[JV_COUNT];
} up;

/* ---- X-Plane's textures ---------------------------------------------------------------------------------------------------------------- */
#define UP_PIECE 131072
static const char *const up_files[3] = {"ALB.dds", "LIT.dds", "NML.png"};
static struct { int colour, file, failed, good; FILE *from, *with, *to; char target[1400], part[1408]; } copy;      /* colour 1, 2, 0 = nothing asked for; with = the copy that is there */

#if IBM
static int wide(const char *path, wchar_t *out, int n) { return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, out, n) > 0 || MultiByteToWideChar(CP_ACP, 0, path, -1, out, n) > 0; }
static FILE *file_open(const char *path, const char *mode)
{
    wchar_t p[1408], m[8];
    return wide(path, p, 1408) && wide(mode, m, 8) ? _wfopen(p, m) : NULL;
}
static void file_remove(const char *path) { wchar_t p[1408]; if (wide(path, p, 1408)) _wremove(p); }
static int file_replace(const char *from, const char *to)
{
    wchar_t a[1408], b[1408];
    return wide(from, a, 1408) && wide(to, b, 1408) && MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING);
}
#else
static FILE *file_open(const char *path, const char *mode) { return fopen(path, mode); }
static void file_remove(const char *path) { remove(path); }
static int file_replace(const char *from, const char *to) { return rename(from, to) == 0; }
#endif

static void up_log(const char *file, const char *what)
{
    XPLMDebugString("A380X ground equipment: no bridge to the upper deck: ");
    XPLMDebugString(file); XPLMDebugString(what); XPLMDebugString("\n");
}
static void copy_stop(void)
{
    if (copy.from) fclose(copy.from);
    if (copy.with) fclose(copy.with);
    if (copy.to) { fclose(copy.to); file_remove(copy.part); }        /* never leave half a file behind */
    copy.from = copy.with = copy.to = NULL;
}
/* A picture, not an empty or cut off file? Leaves the file at its start */
static int picture(FILE *f, int file)
{
    unsigned char b[4] = {0};
    long size;
    if (!f || fseek(f, 0, SEEK_END) || (size = ftell(f)) < 1024 || fseek(f, 0, SEEK_SET) || fread(b, 1, 4, f) != 4 || fseek(f, 0, SEEK_SET)) return 0;
    return !memcmp(b, file == 2 ? "\x89PNG" : "DDS ", 4);
}
/* The next piece. 1: all three textures of this colour are there; 0: go on in the next frame; copy.failed says why it cannot be */
static int copy_step(void)
{
    static unsigned char a[UP_PIECE], b[UP_PIECE];
    char name[40], source[1400];
    size_t n;
    if (copy.file == 3) return 1;
    snprintf(name, sizeof(name), "jetway_%d_%s", copy.colour, up_files[copy.file]);
    if (!copy.from) {
        if (snprintf(source, sizeof(source), "%sResources/default scenery/airport scenery/textures/%s", system_folder, name) < (int)sizeof(source) &&
            snprintf(copy.target, sizeof(copy.target), "%s%s%s", system_folder, folder, name) < (int)sizeof(copy.target)) copy.from = file_open(source, "rb");
        if (!picture(copy.from, copy.file)) {
            copy_stop(); copy.failed = UP_NO_TEXTURE;
            up_log(name, " is missing or damaged in X-Plane's folder Resources/default scenery/airport scenery/textures");
            return 0;
        }
        snprintf(copy.part, sizeof(copy.part), "%s.tmp", copy.target);
        copy.with = file_open(copy.target, "rb");
        copy.good = picture(copy.with, copy.file);
        if (!copy.with) copy.to = file_open(copy.part, "wb");
    }
    n = fread(a, 1, sizeof(a), copy.from);
    if (copy.with) {                                                 /* the same as the copy that is there? Then it is not written again */
        if (fread(b, 1, sizeof(b), copy.with) == n && !memcmp(a, b, n)) {
            if (n < sizeof(a)) { copy_stop(); ++copy.file; }
            return 0;
        }
        fclose(copy.with); copy.with = NULL;                         /* X-Plane was updated, or it is damaged: from the start again, beside the old one */
        rewind(copy.from);
        copy.to = file_open(copy.part, "wb");
        if (copy.to) return 0;
    }
    if (copy.to && !ferror(copy.from) && fwrite(a, 1, n, copy.to) == n) {
        int closed;
        if (n == sizeof(a)) return 0;
        closed = !fclose(copy.to); copy.to = NULL;
        if (closed && file_replace(copy.part, copy.target)) { copy_stop(); ++copy.file; return 0; }
        file_remove(copy.part);
    }
    copy_stop();
    if (copy.good) { ++copy.file; return 0; }                        /* the old copy still serves */
    copy.failed = UP_NOT_COPIED;
    up_log(name, " could not be copied into the aircraft's folder objects/ground (disk full or write-protected?)");
    return 0;
}

/* ---- The object -------------------------------------------------------------------------------------------------------------------------- */
static void up_hide(void)
{
    if (up.instance) XPLMDestroyInstance(up.instance);
    up.instance = NULL;
}
static void up_file(int k, char *out, size_t n) { snprintf(out, n, "%sa380x_upper_bridge_%c%d.obj", folder, k < 4 ? 's' : 'l', k & 3); }
static void up_loaded(XPLMObjectRef object, void *refcon)
{
    int k = (int)(intptr_t)refcon;
    char name[1200];
    up.objects[k] = object;
    up.asked[k] = object ? UP_THERE : UP_MISSING;
    if (object) return;
    up_file(k, name, sizeof(name));
    up_log(name, " is missing or damaged");
}
/* The textures first, then the object: X-Plane reads both at once. 1 = something is still to be done */
static int up_prepare(int k)
{
    int colour = (k & 2) / 2 + 1;
    char name[1200], path[2300];
    FILE *f;
    switch (up.asked[k]) {
    case UP_THERE: up.status = UP_READY; return 0;
    case UP_MISSING: up.status = UP_NO_OBJECT; return 0;
    case UP_COMES: up.status = UP_LOADING; return 1;
    case UP_NOT_ASKED:                                              /* only a folder with our own object in it is ours to write into */
        up_file(k, name, sizeof(name));
        snprintf(path, sizeof(path), "%s%s", system_folder, name);
        f = file_open(path, "rb");
        if (f) { fclose(f); up.asked[k] = UP_ON_DISK; } else { up.asked[k] = UP_MISSING; up_log(name, " is missing or damaged"); }
        return 1;
    }
    if (copy.colour != colour) { copy_stop(); memset(&copy, 0, sizeof(copy)); copy.colour = colour; }
    up.status = copy.failed;                                        /* 0 = loading */
    if (copy.failed) return 0;
    if (copy_step()) { up.asked[k] = UP_COMES; up_file(k, name, sizeof(name)); XPLMLoadObjectAsync(name, up_loaded, (void *)(intptr_t)k); }
    return 1;
}
/* A new flight, another scenery: everything is looked for again; what is loaded stays loaded */
static void up_reset(void)
{
    int i;
    up_hide(); copy_stop(); memset(&copy, 0, sizeof(copy)); memset(up.refs, 0, sizeof(up.refs));
    for (i = 0; i < 8; ++i) if (up.asked[i] == UP_MISSING) up.asked[i] = UP_NOT_ASKED;
    up.serial = up.valid = up.status = 0; up.look = 0.0f; up.sill_m = NAN;
}

/* ---- Where -------------------------------------------------------------------------------------------------------------------------------- */
/* Height of the ground. Asked for again where the point has moved, and once a second: scenery loads late. The ground under the docked wheels is the measure: what is
 * far above or below it is a roof or a bridge that a scenery made solid */
static double up_ground(int i, double x, double z, double dt)
{
    XPLMProbeInfo_t info;
    double y, apron = i == TG_DOOR ? aircraft.at.y - 5.44 : up.ground[TG_DOOR].y;
    up.ground[i].age += dt;
    if (up.ground[i].age < 1.0 && ub_dist(x - up.ground[i].x, z - up.ground[i].z) < 0.005) return up.ground[i].y;
    memset(&info, 0, sizeof(info));
    info.structSize = sizeof(info);
    y = probe && XPLMProbeTerrainXYZ(probe, (float)x, (float)aircraft.at.y, (float)z, &info) == xplm_ProbeHitTerrain ? (double)info.locationY : up.fresh ? apron : up.ground[i].y;
    if ((i != TG_DOOR || up.here) && fabs(y - apron) > 2.5) y = apron;
    up.ground[i].x = x; up.ground[i].z = z; up.ground[i].age = 0.0;
    return up.ground[i].y = y;
}
/* The anchor in local coordinates: at the height of the ground there, because away from the origin of these coordinates x and z depend on the height */
static void up_anchor(int first)
{
    XPLMProbeInfo_t info;
    double x, y, z, xn, yn, zn, la, lo;
    int i;
    if (first) XPLMLocalToWorld(aircraft.at.x, aircraft.at.y - 5.44, aircraft.at.z, &la, &lo, &up.alt);
    for (i = 0; i < (first ? 2 : 1); ++i) {
        XPLMWorldToLocal(up.lat, up.lon, up.alt, &x, &y, &z);
        memset(&info, 0, sizeof(info)); info.structSize = sizeof(info);
        if (first && !i && probe && XPLMProbeTerrainXYZ(probe, (float)x, (float)y, (float)z, &info) == xplm_ProbeHitTerrain) XPLMLocalToWorld(x, info.locationY, z, &la, &lo, &up.alt);
    }
    XPLMWorldToLocal(up.lat + 0.001, up.lon, up.alt, &xn, &yn, &zn);
    up.at = ub_anchor(x, z, xn, zn, up.psi);
    for (i = 0; i < TG_COUNT; ++i) up.ground[i].age = 1e9;
}
/* A point of the bridge: s metres from the tower along the tunnel, t metres to the right of it */
static void up_point(const UbPose *q, double s, double t, double *x, double *z)
{
    double sh = sin(q->h * UB_RAD), ch = cos(q->h * UB_RAD);
    ub_to_local(&up.at, q->x - s * sh - t * ch, q->z + s * ch - t * sh, x, z);
}

/* ---- One frame ----------------------------------------------------------------------------------------------------------------------------- */
static double up_value(int i, double lo, double hi) { double v = (double)XPLMGetDataf(up.refs[i]); return isfinite(v) ? ub_clamp(v, lo, hi) : lo; }
/* 1 = call again in the next frame */
static int up_frame(double dt, int replay)
{
    float f[UB_PLAN_FLOATS] = {0}, data[JV_COUNT];
    XPLMDrawInfo_t info;
    UbPose q;
    UbObject v;
    double u, canopy, follow, turn, l, r, x, z, base, gf, gs, gd, live, usual;      /* base: the ground at the tower; the other heights are above it */
    int i, k, busy;
    if (!up.refs[U_PLAN]) {
        up_hide();
        if ((up.look -= (float)dt) > 0.0f) return 0;
        for (up.look = 2.0f, i = 0; i < U_COUNT; ++i) up.refs[i] = XPLMFindDataRef(up_names[i]);
        for (i = 0; i < U_COUNT; ++i) if (!up.refs[i]) { memset(up.refs, 0, sizeof(up.refs)); return 0; }
    }
    if (XPLMGetDatavf(up.refs[U_PLAN], f, 0, 1) != 1) { up_hide(); memset(up.refs, 0, sizeof(up.refs)); return 0; }
    if (!(f[0] >= 1.0f)) { up_hide(); up.serial = up.valid = 0; up.sill_m = NAN; return 0; }
    if ((int)f[0] != up.serial) {
        up.valid = XPLMGetDatavf(up.refs[U_PLAN], f, 0, UB_PLAN_FLOATS) == UB_PLAN_FLOATS && ub_plan_unpack(f, &up.plan);
        up.lat = XPLMGetDatad(up.refs[U_LAT]); up.lon = XPLMGetDatad(up.refs[U_LON]); up.psi = XPLMGetDatad(up.refs[U_PSI]);
        up.valid = up.valid && isfinite(up.lat) && isfinite(up.lon) && isfinite(up.psi) && fabs(up.lat) <= 90.0 && fabs(up.lon) <= 360.0;
        up.serial = (int)f[0]; up.fresh = 1;
        if (up.valid) { up.object = up.plan.size * 4 + up.plan.style; ub_drive(&up.plan, &ub_std, &up.drive); up_anchor(1); }
        else { up.status = UP_NO_OBJECT; up_log("the plan of A380XAvionics", " cannot be read (parts of two versions of the aircraft?)"); }
    }
    if (!up.valid) { up_hide(); return 0; }
    if (up.origin[0] != origin[0] || up.origin[1] != origin[1]) { up_anchor(0); up.fresh = 1; }
    memcpy(up.origin, origin, sizeof(origin));
    k = up.object; busy = up_prepare(k);
    if (up.instance && up.shown != k) up_hide();
    /* the sill, also while nothing is drawn. An aircraft that is not there yet will have it at the usual height */
    up.here = ub_dist(aircraft.at.x - up.at.x, aircraft.at.z - up.at.z) < 5.0;
    q = ub_way(&up.plan, &ub_std, 2.0); ub_object(&q, 0.0, 0.0, 0.0, &v);
    up_point(&q, v.foot, 0.0, &x, &z); gd = up_ground(TG_DOOR, x, z, dt);
    ub_to_local(&up.at, q.x, q.z, &x, &z); base = up_ground(TG_TOWER, x, z, dt); gd -= base;
    usual = gd + up.plan.floor_c + UB_SILL_DROP;
    live = up.here ? ub_clamp(point_height(up_sill) - base, usual - 0.9, usual + 1.0) : usual;      /* as far as the legs reach */
    up.sill_m = up.here ? (float)(point_height(up_sill) - base - gd) : NAN;
    if (up.fresh || !up.instance) up.sill = live;
    follow = live - up.sill;                                        /* 0.1 m/s: loading and fuelling are slower, and gusts are not followed at once */
    up.sill += ub_clamp(follow, -0.1 * dt, 0.1 * dt);
    up.fresh = 0;
    if (replay || !XPLMGetDatai(up.refs[U_SHOW]) || up.asked[k] != UP_THERE) { up_hide(); return busy; }
    /* the pose: as planned above the ground under its wheels, at the door as high as the sill needs it */
    u = up_value(U_WAY, 0.0, 2.0); canopy = up_value(U_CANOPY, 0.0, 1.0);
    q = ub_way(&up.plan, &ub_std, u); ub_object(&q, 0.0, 0.0, 0.0, &v);
    up_point(&q, v.foot, 0.0, &x, &z); gf = up_ground(TG_FOOT, x, z, dt) - base;
    up_point(&q, q.len - UB_STAIRS_FOOT, UB_STAIRS_SIDE, &x, &z); gs = up_ground(TG_STAIRS, x, z, dt) - base;
    q.floor_c += ub_lerp(gf, up.sill - UB_SILL_DROP - up.plan.floor_c, ub_ramp(u, 0.6, 1.0));
    ub_object(&q, gf, gs, up.plan.stairs ? ub_smooth(canopy) : 0.0, &v);      /* the stairs go down while the canopy goes out */
    ub_wheels(&up.drive, u, &turn, &l, &r);
    memset(data, 0, sizeof(data));
    data[JV_FLOOR] = (float)v.floor; data[JV_PITCH] = (float)v.pitch; data[JV_LENGTH] = (float)v.length; data[JV_CAB] = (float)v.cab; data[JV_LEGS] = (float)v.legs;
    data[JV_STEER] = (float)ub_wrap(turn - q.h);
    data[JV_WHEEL_L] = (float)fmod(l / UB_WHEEL / UB_RAD, 360.0); data[JV_WHEEL_R] = (float)fmod(r / UB_WHEEL / UB_RAD, 360.0);
    data[JV_STAIRS] = (float)v.stairs; data[JV_CANOPY] = (float)canopy; data[JV_LAMPS] = XPLMGetDatai(up.refs[U_LAMPS]) ? 1.0f : 0.0f;
    {   /* what of it is heard, and where: the drive under the tunnel, the cab */
        double drive[3] = {0.0, base + gf, 0.0}, cab[3] = {0.0, base + q.floor_c, 0.0};
        up_point(&q, v.foot, 0.0, &drive[0], &drive[2]); up_point(&q, q.len, 0.0, &cab[0], &cab[2]);
        gys_bridge(u, l, r, v.legs, canopy, data[JV_LAMPS] > 0.0f, drive, cab, dt);
    }
    ub_to_local(&up.at, q.x, q.z, &x, &z);
    memset(&info, 0, sizeof(info));
    info.structSize = sizeof(info);
    info.x = (float)x; info.y = (float)base; info.z = (float)z; info.heading = (float)ub_wrap(up.at.psi + q.h);
    if (!up.instance) {
        up.instance = XPLMCreateInstance(up.objects[k], (const char **)jv_names);
        if (!up.instance) return 0;
        up.shown = k;
    } else if (!memcmp(&info, &up.info, sizeof(info)) && !memcmp(data, up.data, sizeof(data))) return busy || fabs(follow) > 0.001 || data[JV_LAMPS] > 0.0f;      /* it stands still */
    up.info = info; memcpy(up.data, data, sizeof(data));
    XPLMInstanceSetPosition(up.instance, &info, data);
    return 1;
}
static int up_status_read(void *refcon) { (void)refcon; return up.status; }
static float up_sill_read(void *refcon) { (void)refcon; return up.sill_m; }
static void up_start(void)                                          /* before the first object loads, or the instances would not get their values */
{
    int i;
    for (i = 0; i < JV_COUNT; ++i) jv_refs[i] = XPLMRegisterDataAccessor(jv_names[i], xplmType_Float, 0, NULL, NULL, iv_read, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    up.status_ref = XPLMRegisterDataAccessor("a380x/xp12/ground/upper/status", xplmType_Int, 0, up_status_read, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    up.sill_ref = XPLMRegisterDataAccessor("a380x/xp12/ground/upper/sill_m", xplmType_Float, 0, NULL, NULL, up_sill_read, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    up.sill_m = NAN;
}
static void up_stop(void)
{
    int i;
    up_reset();
    for (i = 0; i < 8; ++i) if (up.objects[i]) XPLMUnloadObject(up.objects[i]);
    for (i = 0; i < JV_COUNT; ++i) { if (jv_refs[i]) XPLMUnregisterDataAccessor(jv_refs[i]); jv_refs[i] = NULL; }
    if (up.status_ref) XPLMUnregisterDataAccessor(up.status_ref);
    if (up.sill_ref) XPLMUnregisterDataAccessor(up.sill_ref);
    memset(&up, 0, sizeof(up));
}
