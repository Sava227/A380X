/* SPDX-License-Identifier: GPL-3.0-or-later
 * X-Plane side of a380x_hide.h, included by a380x_avionics.c: hide_init() in XPluginStart after a380x_efb_init(), because the objects need
 * the names while they are loaded; hide_shutdown() with the others. There is no flight loop: the values are worked out when X-Plane asks
 * for the first of them in a picture, so that they belong to that picture's view as far as anything can. */
#include <ctype.h>
#include "XPLMCamera.h"
#include "XPLMPlanes.h"
#include "XPLMProcessing.h"
#include "a380x_hide.h"

#define HIDE_NO_CABIN_FILE "A380X-XP12_NoCabin.acf"     /* tools/make_no_cabin_acf.py */
#define HIDE_COCKPIT_VIEW 1026                          /* sim/graphics/view/view_type: 3-D cockpit */
#define HIDE_LOOK_S 2.0f

static struct {
    XPLMDataRef own[HIDE_GROUPS], far_ref, stand_ref;                   /* published */
    XPLMDataRef at[3], attitude[3], head[3], view, external, fov, width, door[2], replay, cg;
    XPLMDataRef slide, shade, taxi, other[20][3];                       /* looked up again and again: they may come later or go */
    HidePose pose;
    HideIn in;
    HideOut out;
    HideMode mode, trial;                                               /* as the flyPad has it; as the frame rate test wants it */
    int trying, tried;                                                  /* the test has said so in this picture */
    int fresh, cycle, cut_from[3], others, no_cabin;
    float time, looked;
    unsigned revision;
} hid;

static double hide_value(XPLMDataRef r) { return r ? (double)XPLMGetDataf(r) : NAN; }
/* The first n letters are the same, small or capital: some unpackers change them, and the disks do not mind */
static int hide_same(const char *a, const char *b, size_t n)
{
    size_t i;
    for (i = 0; i < n; ++i) {
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return 0;
        if (!a[i]) break;
    }
    return 1;
}
static HideMode hide_mode(void)
{
    const char *v = a380x_efb_setting("XP_CABIN", "AUTO");
    return hid.no_cabin ? HIDE_NO_CABIN : !strcmp(v, "ALWAYS") ? HIDE_NEVER : !strcmp(v, "INSIDE") ? HIDE_UNLESS_INSIDE : HIDE_AUTO;
}
/* Every two seconds: which aircraft files are loaded, and what other plugins publish */
static void hide_look(float now)
{
    static const char axis[3] = {'x', 'y', 'z'};
    char file[256] = {0}, path[1024] = {0}, name[64];
    int i, k, all = 0, active = 0;
    XPLMPluginID who = 0;
    if (hid.fresh && now >= hid.looked && now - hid.looked < HIDE_LOOK_S) return;
    hid.looked = now;
    hid.slide = XPLMFindDataRef("a380x/xp12/doors/slide_ratio");
    hid.shade = XPLMFindDataRef("a380x/xp12/cabin/shade_ratio");
    hid.taxi = XPLMFindDataRef("a380x/xp12/etacs/camera_shown");
    XPLMGetNthAircraftModel(0, file, path);
    hid.no_cabin = hide_same(file, HIDE_NO_CABIN_FILE, sizeof(file));
    hid.mode = hide_mode();
    XPLMCountAircraft(&all, &active, &who);
    for (i = 1, hid.others = 0; i < active && i < 20; ++i) {
        file[0] = path[0] = 0;
        XPLMGetNthAircraftModel(i, file, path);
        if (!hide_same(file, "A380X-XP12", 10)) continue;
        for (k = 0; k < 3; ++k) {
            snprintf(name, sizeof(name), "sim/multiplayer/position/plane%d_%c", i, axis[k]);
            hid.other[hid.others][k] = XPLMFindDataRef(name);
        }
        ++hid.others;
    }
}
static double hide_nearest_other(const double cam[3])
{
    double d, nearest = INFINITY;
    int i, k;
    for (i = 0; i < hid.others; ++i) {
        for (k = 0, d = 0.0; k < 3; ++k) d += pow((hid.other[i][k] ? XPLMGetDatad(hid.other[i][k]) : NAN) - cam[k], 2);
        nearest = fmin(nearest, fmax(0.0, sqrt(d) - 36.0));             /* its last window is 36 m from its middle; unknown: right here */
    }
    return nearest;
}
static void hide_update(void)
{
    HideIn *in = &hid.in;
    HidePose pose;
    XPLMCameraPosition_t c;
    float now, shade[256], door[20];
    double cam[3], head[3];
    int i, k, n, cycle = XPLMGetCycleNumber(), cut[3];
    if (hid.fresh && cycle == hid.cycle) return;
    now = XPLMGetElapsedTime();
    hide_look(now);
    if (a380x_efb_settings_revision() != hid.revision) { hid.revision = a380x_efb_settings_revision(); hid.mode = hide_mode(); }
    in->mode = hid.trying && (unsigned)(cycle - hid.tried) <= 2u && hid.mode != HIDE_NO_CABIN ? hid.trial : hid.mode;
    for (i = 0; i < 3; ++i) pose.at[i] = hid.at[i] ? XPLMGetDatad(hid.at[i]) : NAN;
    pose.phi = hide_value(hid.attitude[0]); pose.theta = hide_value(hid.attitude[1]); pose.psi = hide_value(hid.attitude[2]);
    memset(&c, 0, sizeof(c));
    XPLMReadCameraPosition(&c);
    cam[0] = c.x; cam[1] = c.y; cam[2] = c.z;
    cut[0] = hid.view ? XPLMGetDatai(hid.view) : 0; cut[1] = hid.external ? XPLMGetDatai(hid.external) : 0; cut[2] = XPLMIsCameraBeingControlled(NULL);
    /* X-Plane's texts do not say that the aircraft's place moves with a replay. In the cockpit the head shows it, from outside nothing does:
     * a replay counts as a change of the view in each picture, so that nothing goes because of the distance */
    in->cut = !hid.fresh || memcmp(cut, hid.cut_from, sizeof(cut)) || !hid.replay || XPLMGetDatai(hid.replay);
    head[0] = -hide_value(hid.head[0]); head[1] = hide_value(hid.head[1]) + 0.853; head[2] = 4.877 - hide_value(hid.head[2]);
    hide_cameras(in, cam, &pose, hid.fresh && cycle == hid.cycle + 1 ? &hid.pose : &pose, cut[0] == HIDE_COCKPIT_VIEW ? head : NULL, cut[2],
                 hide_value(hid.cg));
    in->zoom = hide_zoom(hide_value(hid.fov), hid.width ? XPLMGetDatai(hid.width) : 0, c.zoom);
    in->other = hide_nearest_other(cam);
    for (i = 0; i < 20; ++i) in->door[i] = hid.door[0] || hid.door[1] ? 0 : 1;                   /* unknown: open */
    for (i = 0; i < 16; ++i) in->slide[i] = 1;                          /* unknown: out */
    /* door_open_ratio belongs to the aircraft X-Plane works on just now, which may be another A380X; the one for the sounds is always ours */
    for (k = 0; k < 2; ++k) if (hid.door[k]) {
        for (i = 0; i < 20; ++i) door[i] = 1;
        XPLMGetDatavf(hid.door[k], door, 0, 20);
        for (i = 0; i < 20; ++i) if (!(door[i] <= in->door[i])) in->door[i] = isnan(door[i]) ? 1 : door[i];
    }
    if (hid.slide) XPLMGetDatavf(hid.slide, in->slide, 0, 16);
    n = hid.shade ? XPLMGetDatavf(hid.shade, shade, 0, 256) : 0;        /* without the plugin that moves them the shades are up */
    in->shades_up = hide_shut(shade, 0, (n < 256 ? n : 256) - 1, HIDE_SHADE);
    in->taxi_camera = hid.taxi && XPLMGetDataf(hid.taxi) != 0.0f;
    in->dt = hid.fresh ? now - hid.time : 0.0;
    hid.time = now; hid.cycle = cycle; hid.fresh = 1; hid.pose = pose;
    memcpy(hid.cut_from, cut, sizeof(cut));
    hide_step(in, &hid.out);
}
/* The frame rate test (a380x_fps_test.inc) has the cabin drawn as with another setting. It says so again in every frame: whatever ends the
 * test, two pictures later the pilot's own setting counts, also when this plugin is switched off and only X-Plane still asks */
static void hide_trial(HideMode mode) { hid.trial = mode; hid.trying = 1; hid.tried = XPLMGetCycleNumber(); }
/* The aircraft has a cabin, and X-Plane asks in every picture whether to draw it */
static int hide_asked(void) { return hid.fresh && (unsigned)(XPLMGetCycleNumber() - hid.cycle) <= 2u && hid.mode != HIDE_NO_CABIN; }
static float hide_read(void *which) { hide_update(); return (float)hid.out.hide[(int)(intptr_t)which]; }
static float hide_read_stand_in(void *ref) { (void)ref; hide_update(); return (float)hid.out.stand_in; }
static int hide_read_far(void *ref, float *out, int first, int max)
{
    int i;
    (void)ref;
    if (!out) return HIDE_FAR;
    hide_update();
    for (i = 0; i < max && first >= 0 && first + i < HIDE_FAR; ++i) out[i] = (float)hid.out.distant[first + i];
    return i;
}
static void hide_json(A380XEfbJson *j, int tablet) { (void)tablet; hide_look(XPLMGetElapsedTime()); a380x_efbj_bool(j, "noCabin", hid.no_cabin); }
static int hide_action(int tablet, const A380XEfbAction *a) { (void)tablet; (void)a; return 0; }
static const A380XEfbPart hide_part = {"hide", hide_json, hide_action};

static void hide_shutdown(void)
{
    int i;
    for (i = 0; i < HIDE_GROUPS; ++i) if (hid.own[i]) XPLMUnregisterDataAccessor(hid.own[i]);
    if (hid.far_ref) XPLMUnregisterDataAccessor(hid.far_ref);
    if (hid.stand_ref) XPLMUnregisterDataAccessor(hid.stand_ref);
    memset(&hid, 0, sizeof(hid));
}
/* 0: X-Plane does not take the names. Then the objects find none of them, and everything is drawn as without this plugin */
static int hide_init(void)
{
    static const char *const names[] = {"sim/flightmodel/position/local_x", "sim/flightmodel/position/local_y", "sim/flightmodel/position/local_z",
        "sim/flightmodel/position/phi", "sim/flightmodel/position/theta", "sim/flightmodel/position/psi", "sim/graphics/view/pilots_head_x",
        "sim/graphics/view/pilots_head_y", "sim/graphics/view/pilots_head_z", "sim/graphics/view/view_type", "sim/graphics/view/view_is_external",
        "sim/graphics/view/field_of_view_deg", "sim/graphics/view/window_width", "sim/flightmodel2/misc/door_open_ratio",
        "sim/operation/sound/users_door_open_ratio", "sim/time/is_in_replay", "sim/flightmodel2/misc/cg_offset_z"};
    XPLMDataRef *const refs[] = {&hid.at[0], &hid.at[1], &hid.at[2], &hid.attitude[0], &hid.attitude[1], &hid.attitude[2], &hid.head[0], &hid.head[1],
                                 &hid.head[2], &hid.view, &hid.external, &hid.fov, &hid.width, &hid.door[0], &hid.door[1], &hid.replay, &hid.cg};
    char line[200];
    int i, ok = 1;
    memset(&hid, 0, sizeof(hid));
    for (i = 0; i < (int)(sizeof(refs) / sizeof(*refs)); ++i) {
        *refs[i] = XPLMFindDataRef(names[i]);
        if (*refs[i]) continue;
        snprintf(line, sizeof(line), "A380X hide: X-Plane has no %s: more is drawn than necessary\n", names[i]);
        XPLMDebugString(line);
    }
    for (i = 0; i < HIDE_GROUPS; ++i) {
        hid.own[i] = XPLMRegisterDataAccessor(hide_names[i], xplmType_Float, 0, NULL, NULL, hide_read, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
                                              NULL, NULL, (void *)(intptr_t)i, NULL);
        ok = ok && hid.own[i];
    }
    hid.far_ref = XPLMRegisterDataAccessor("a380x/xp12/hide/far", xplmType_FloatArray, 0, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, hide_read_far,
                                           NULL, NULL, NULL, NULL, NULL);
    hid.stand_ref = XPLMRegisterDataAccessor("a380x/xp12/hide/stand_in", xplmType_Float, 0, NULL, NULL, hide_read_stand_in, NULL, NULL, NULL, NULL, NULL,
                                             NULL, NULL, NULL, NULL, NULL, NULL);
    if (!ok || !hid.far_ref || !hid.stand_ref) { hide_shutdown(); return 0; }
    a380x_efb_add_part(&hide_part);
    return 1;
}
