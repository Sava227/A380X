/* SPDX-License-Identifier: GPL-3.0-or-later
 * X-Plane side of the hide switches (a380x_hide.inc) with a mock of X-Plane and of the tablets. */
/* with: a380x_efb_core.c */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "XPLMCamera.h"
#include "XPLMDataAccess.h"
#include "XPLMPlanes.h"
#include "XPLMProcessing.h"
#include "XPLMUtilities.h"
#include "a380x_efb.h"
#include "a380x_hide.inc"

static int errors, checks;
#define CHECK(expr) do { ++checks; if (!(expr)) { ++errors; fprintf(stderr, "line %d: %s\n", __LINE__, #expr); } } while (0)

typedef struct { const char *name; double v; float a[256]; int size, there; } Ref;
#define X(n) {"sim/flightmodel/position/" n, 0, {0}, 1, 1}
#define V(n) {"sim/graphics/view/" n, 0, {0}, 1, 1}
enum { LX, LY, LZ, PHI, THETA, PSI, HX, HY, HZ, VIEW, EXTERNAL, FOV, WIDTH, DOOR, REPLAY, USERS_DOOR, CG, OF_XPLANE, SLIDE = OF_XPLANE, SHADE, TAXI, P1X, P1Y, P1Z, P2X, P2Y, P2Z, REFS };
static Ref refs[REFS] = {X("local_x"), X("local_y"), X("local_z"), X("phi"), X("theta"), X("psi"), V("pilots_head_x"), V("pilots_head_y"), V("pilots_head_z"),
    V("view_type"), V("view_is_external"), V("field_of_view_deg"), V("window_width"), {"sim/flightmodel2/misc/door_open_ratio", 0, {0}, 20, 1},
    {"sim/time/is_in_replay", 0, {0}, 1, 1}, {"sim/operation/sound/users_door_open_ratio", 0, {0}, 20, 1}, {"sim/flightmodel2/misc/cg_offset_z", 0, {0}, 1, 1},
    {"a380x/xp12/doors/slide_ratio", 0, {0}, 16, 1}, {"a380x/xp12/cabin/shade_ratio", 0, {0}, 199, 1}, {"a380x/xp12/etacs/camera_shown", 0, {0}, 1, 1},
    {"sim/multiplayer/position/plane1_x", 0, {0}, 1, 1}, {"sim/multiplayer/position/plane1_y", 0, {0}, 1, 1}, {"sim/multiplayer/position/plane1_z", 0, {0}, 1, 1},
    {"sim/multiplayer/position/plane2_x", 0, {0}, 1, 1}, {"sim/multiplayer/position/plane2_y", 0, {0}, 1, 1}, {"sim/multiplayer/position/plane2_z", 0, {0}, 1, 1}};
static struct { char name[64]; XPLMGetDataf_f f; XPLMGetDatavf_f vf; void *ref; int writable, open; } own[8];
static XPLMCameraPosition_t camera;
static int owns, opened, fail_at, cycle, reads, driven, planes = 1;
static float clock_now;
static const char *setting, *models[4] = {"A380X-XP12.acf", "Baron_58.acf", "Baron_58.acf", ""};
static unsigned revision;
static const A380XEfbPart *part;
static char said[2000];

XPLMDataRef XPLMFindDataRef(const char *n) { int i; for (i = 0; i < REFS; ++i) if (refs[i].there && !strcmp(refs[i].name, n)) return &refs[i]; return NULL; }
int XPLMGetDatai(XPLMDataRef r) { ++reads; return (int)((Ref *)r)->v; }
float XPLMGetDataf(XPLMDataRef r) { ++reads; return (float)((Ref *)r)->v; }
double XPLMGetDatad(XPLMDataRef r) { ++reads; return ((Ref *)r)->v; }
int XPLMGetDatavf(XPLMDataRef r, float *o, int f, int m)
{
    Ref *s = r;
    ++reads;
    if (!o) return s->size;
    if (m > s->size - f) m = s->size - f;
    memcpy(o, s->a + f, (size_t)m * sizeof(*o));
    return m;
}
int XPLMGetCycleNumber(void) { return cycle; }
float XPLMGetElapsedTime(void) { return clock_now; }
void XPLMDebugString(const char *s) { snprintf(said + strlen(said), sizeof(said) - strlen(said), "%s", s); }
void XPLMReadCameraPosition(XPLMCameraPosition_t *c) { *c = camera; }
int XPLMIsCameraBeingControlled(XPLMCameraControlDuration *d) { CHECK(!d); return driven; }
void XPLMCountAircraft(int *all, int *active, XPLMPluginID *who) { *all = 20; *active = planes; *who = 0; }
void XPLMGetNthAircraftModel(int i, char *f, char *p) { CHECK(i >= 0 && i < planes); strcpy(f, models[i]); sprintf(p, "/x/%s", models[i]); }
void XPLMUnregisterDataAccessor(XPLMDataRef r) { int i; for (i = 0; i < 8; ++i) if (r == &own[i]) { CHECK(own[i].open); own[i].open = 0; --opened; } }
XPLMDataRef XPLMRegisterDataAccessor(const char *n, XPLMDataTypeID t, int w, XPLMGetDatai_f a, XPLMSetDatai_f b, XPLMGetDataf_f f, XPLMSetDataf_f c, XPLMGetDatad_f d,
    XPLMSetDatad_f e, XPLMGetDatavi_f g, XPLMSetDatavi_f h, XPLMGetDatavf_f vf, XPLMSetDatavf_f i, XPLMGetDatab_f j, XPLMSetDatab_f k, void *r, void *s)
{
    CHECK(!a && !b && !c && !d && !e && !g && !h && !i && !j && !k && !s && t == (vf ? xplmType_FloatArray : xplmType_Float) && !f == !!vf);
    if (owns + 1 == fail_at) return NULL;
    snprintf(own[owns].name, sizeof(own[owns].name), "%s", n);
    own[owns].f = f; own[owns].vf = vf; own[owns].ref = r; own[owns].writable = w; own[owns].open = 1; ++opened;
    return &own[owns++];
}
const char *a380x_efb_setting(const char *k, const char *d) { CHECK(!strcmp(k, "XP_CABIN")); return setting ? setting : d; }
unsigned a380x_efb_settings_revision(void) { return revision; }
int a380x_efb_add_part(const A380XEfbPart *p) { part = p; return 1; }

static float get(const char *n)
{
    char name[64];
    int i;
    snprintf(name, sizeof(name), "a380x/xp12/hide/%s", n);
    for (i = 0; i < owns; ++i) if (!strcmp(own[i].name, name) && own[i].f) return own[i].f(own[i].ref);
    CHECK(!"no such name");
    return -1;
}
static float far_group(int n) { float v = -1; int i; for (i = 0; i < owns; ++i) if (own[i].vf) CHECK(own[i].vf(own[i].ref, &v, n, 1) == 1); return v; }
static void fresh(void) { owns = opened = 0; said[0] = 0; part = NULL; clock_now = 100; }
/* The camera at a place of the aircraft, which stands far from the origin, heads east and points its nose 5 degrees up */
static void look_from(double left, double up, double forward)
{
    double right = -left, y = up - 0.853, aft = 4.877 - forward, c = cos(5 * 3.14159265358979 / 180), s = sin(5 * 3.14159265358979 / 180);
    double y2 = c * y - s * aft, aft2 = s * y + c * aft;
    camera.x = (float)(refs[LX].v - aft2); camera.y = (float)(refs[LY].v + y2); camera.z = (float)(refs[LZ].v + right);
    refs[HX].v = right; refs[HY].v = y; refs[HZ].v = aft;
}
/* What if the aircraft's place is its centre of gravity, which the load moves so many metres aft? Nothing X-Plane tells says so or denies it */
static void place_moves(double aft) { refs[LX].v -= aft * cos(5 * 3.14159265358979 / 180); refs[LY].v -= aft * sin(5 * 3.14159265358979 / 180); }
static void pictures(int n) { while (n-- > 0) { ++cycle; clock_now += 0.05f; get("cabin"); } }
static const char *page(void)
{
    static char text[100];
    A380XEfbJson j;
    a380x_efbj_init(&j, text, sizeof(text));
    a380x_efbj_object(&j, NULL);
    part->json(&j, 0);
    a380x_efbj_end(&j, '}');
    a380x_efbj_finish(&j);
    return text;
}
static void aircraft(void)
{
    refs[LX].v = 5000; refs[LY].v = 300; refs[LZ].v = -7000; refs[PHI].v = 0; refs[THETA].v = 5; refs[PSI].v = 90;
    refs[VIEW].v = HIDE_COCKPIT_VIEW; refs[FOV].v = 60; refs[WIDTH].v = 1920; camera.zoom = 1;
}

int main(int argc, char **argv)
{
    static const char *const names[] = {"cabin", "door_linings", "cargo", "slides"};
    float f[HIDE_FAR + 2];
    int i, k;
    (void)argc; (void)argv;
    aircraft(); fresh();
    CHECK(hide_init() && opened == HIDE_GROUPS + 2 && part && !strcmp(part->key, "hide") && !part->action(0, NULL) && !said[0]);
    for (i = 0; i < owns; ++i) CHECK(!own[i].writable && !strncmp(own[i].name, "a380x/xp12/hide/", 16));
    /* The captain in his seat */
    look_from(0.53, 3.2, 32.0); pictures(1); CHECK(get("cabin") == 0 && get("slides") == 1 && get("stand_in") == 0);
    pictures(4); for (i = 0; i < 4; ++i) CHECK(get(names[i]) == 1);
    CHECK(get("stand_in") == 1 && far_group(0) == 0);
    ++cycle; get("cabin"); i = reads; get("cabin"); get("cargo"); get("stand_in"); far_group(3); CHECK(reads == i);                /* once for each picture */
    refs[DOOR].a[16] = 0.01f; CHECK(get("cabin") == 1); pictures(1); CHECK(get("cabin") == 0); pictures(1); CHECK(get("stand_in") == 0); /* he opens the door */
    refs[DOOR].a[16] = 0; refs[DOOR].a[17] = 1; pictures(6); CHECK(get("cabin") == 1 && get("cargo") == 0); refs[DOOR].a[17] = 0;
    refs[TAXI].v = 1; pictures(6); CHECK(get("cargo") == 0); refs[TAXI].v = 0; pictures(6); CHECK(get("cargo") == 1);
    /* In flight the aircraft is 8 m further in each picture. Whether the camera is so as well or not yet: the pilot's head tells */
    for (k = 0; k < 2; ++k) for (i = 0; i < 12; ++i) {
        if (k) look_from(0.53, 3.2, 32.0);
        refs[LX].v += 8;
        if (!k) look_from(0.53, 3.2, 32.0);
        pictures(1); CHECK(get("cabin") == 1 && get("cargo") == 1 && far_group(0) == 0);
    }
    /* The load moves the centre of gravity: who stands close behind the shut cockpit door keeps the cabin around him, whatever that does to the
     * aircraft's place and whoever moves the camera. The pilot on his seat never pays for this doubt */
    for (k = 0; k < 2; ++k) for (i = -16; i <= 16; i += 4) {
        static const double behind[] = {30.8, 30.3, 29.4};
        const double cg = 0.1 * i;
        int c;
        for (c = 0; c < 9; ++c) {
            refs[VIEW].v = c % 3 ? 1028 : HIDE_COCKPIT_VIEW; driven = c % 3 == 0; setting = c % 3 == 2 ? "INSIDE" : NULL; ++revision;
            look_from(0.55, 3.3, behind[c / 3]); refs[HZ].v = -27.13; refs[CG].v = cg; if (k) place_moves(cg);
            pictures(8); CHECK(get("cabin") == 0 && get("cargo") == 0); if (k) place_moves(-cg);
        }
        driven = 0; setting = NULL; ++revision; refs[VIEW].v = HIDE_COCKPIT_VIEW; look_from(0.55, 3.3, 30.7); if (k) place_moves(cg);
        pictures(8); CHECK(get("cabin") == 0); if (k) place_moves(-cg);
        look_from(0.53, 3.2, 32.0); if (k) place_moves(cg); pictures(8); CHECK(get("cabin") == 1 || k); if (k) place_moves(-cg);
        driven = 1; pictures(8); CHECK(get("cabin") == 1 || fabs(cg) > 0.9); driven = 0;
    }
    refs[CG].v = NAN; driven = 1; pictures(8); CHECK(get("cabin") == 0); driven = 0; pictures(8); CHECK(get("cabin") == 1); refs[CG].v = 0;
    /* From outside; the array in parts */
    refs[VIEW].v = 1031; refs[EXTERNAL].v = 1; look_from(60, 3, 5); pictures(1); CHECK(get("cabin") == 0 && get("cargo") == 0); pictures(1); CHECK(get("stand_in") == 0);
    pictures(100); CHECK(get("cabin") == 0 && far_group(1) == 1 && far_group(2) == 0);
    look_from(300, 3, 5); pictures(20); CHECK(get("cabin") == 0 && get("stand_in") > 0.1f && get("stand_in") < 0.3f); pictures(80); CHECK(get("cabin") == 1 && get("stand_in") == 1);
    for (k = 0; k < owns && !own[k].vf; ++k) { }
    f[0] = f[1] = f[2] = 7; CHECK(own[k].vf(NULL, NULL, 0, 0) == HIDE_FAR && own[k].vf(NULL, f, 5, 9) == 2 && f[0] == 1 && f[1] == 0 && f[2] == 7);
    CHECK(own[k].vf(NULL, f, HIDE_FAR, 3) == 0 && own[k].vf(NULL, f, -1, 3) == 0 && own[k].vf(NULL, f, 0, 0) == 0);
    camera.zoom = 5; pictures(1); CHECK(get("cabin") == 0); camera.zoom = 1; pictures(100); CHECK(get("cabin") == 1);
    refs[FOV].v = 15; pictures(1); CHECK(get("cabin") == 0); refs[FOV].v = 60; pictures(100); CHECK(get("cabin") == 1);
    refs[WIDTH].v = 7680; pictures(1); CHECK(get("cabin") == 0); refs[WIDTH].v = 1920; pictures(100); CHECK(get("cabin") == 1);
    /* Another view, however X-Plane or a camera plugin says it */
    refs[VIEW].v = 1020; pictures(1); CHECK(get("cabin") == 0 && far_group(0) == 0); pictures(100); CHECK(get("cabin") == 1);
    refs[EXTERNAL].v = 0; pictures(1); CHECK(get("cabin") == 0 && far_group(0) == 0); pictures(100); CHECK(get("cabin") == 1);
    driven = 1; pictures(1); CHECK(get("cabin") == 0 && far_group(0) == 0); pictures(100); CHECK(get("cabin") == 1); driven = 0;
    /* A replay from outside: does the aircraft's place move with it? Nothing shows it, so nothing goes because of the distance */
    refs[REPLAY].v = 1; pictures(1); CHECK(get("cabin") == 0 && far_group(0) == 0 && get("slides") == 1);
    pictures(150); CHECK(get("cabin") == 0 && get("stand_in") == 0 && far_group(0) == 0);
    refs[VIEW].v = HIDE_COCKPIT_VIEW; look_from(0.53, 3.2, 32.0); pictures(10); CHECK(get("cabin") == 1 && get("cargo") == 1);     /* the head shows it */
    refs[VIEW].v = 1020; look_from(300, 3, 5); refs[REPLAY].v = 0; pictures(100); CHECK(get("cabin") == 1 && far_group(0) == 1);
    /* A replay whose aircraft is not where its values say: the seat must not lose its cockpit. A camera plugin may go where it wants */
    refs[VIEW].v = HIDE_COCKPIT_VIEW; look_from(0.53, 3.2, 32.0); pictures(10); CHECK(get("cabin") == 1 && far_group(0) == 0);
    camera.x += 800; pictures(150); CHECK(get("cabin") == 0 && far_group(0) == 0 && get("cargo") == 0 && get("stand_in") == 0);
    driven = 1; pictures(150); CHECK(get("cabin") == 1 && far_group(6) == 1); driven = 0; refs[VIEW].v = 1031; look_from(300, 3, 5);
    /* Shades and slides belong to another plugin, which may start later */
    pictures(100); refs[SHADE].a[198] = 1; pictures(1); CHECK(get("cabin") == 0); refs[SHADE].a[198] = 0; pictures(100); CHECK(get("cabin") == 1);
    refs[SHADE].a[0] = NAN; pictures(1); CHECK(get("cabin") == 0); refs[SHADE].a[0] = 0.01f; pictures(100); CHECK(get("cabin") == 1); refs[SHADE].a[0] = 0;
    refs[SLIDE].a[9] = 0.2f; pictures(1); CHECK(get("slides") == 0); refs[SLIDE].a[9] = 0;
    refs[SLIDE].there = 0; pictures(50); CHECK(get("slides") == 0); refs[SLIDE].there = 1; pictures(50); CHECK(get("slides") == 1);
    refs[SHADE].there = 0; refs[SHADE].a[3] = 1; pictures(150); CHECK(get("cabin") == 1); refs[SHADE].there = 1; pictures(50); CHECK(get("cabin") == 0); refs[SHADE].a[3] = 0;
    /* Other aircraft: only ours share the values, and only near ones matter */
    pictures(120); planes = 3; for (i = P1X; i <= P2Z; ++i) refs[i].v = (i - P1X) % 3 == 0 ? camera.x + 30 : (i - P1X) % 3 == 1 ? camera.y : camera.z;
    pictures(50); CHECK(get("cabin") == 1);
    models[2] = "A380X-XP12_NoCabin.acf"; pictures(50); CHECK(get("cabin") == 0 && far_group(0) == 0);
    refs[P2X].v += 400; pictures(150); CHECK(get("cabin") == 1); refs[P2X].v -= 400; refs[P2Y].there = 0; pictures(50); CHECK(get("cabin") == 0); refs[P2Y].there = 1;
    models[2] = "a380x-xp12.ACF"; refs[P2X].v = camera.x + 30; pictures(150); CHECK(get("cabin") == 0);                            /* renamed by an unpacker */
    planes = 1; pictures(150); CHECK(get("cabin") == 1); models[2] = "Baron_58.acf";
    /* While X-Plane works on the other A380X, door_open_ratio is that one's: our open door is only in the values for the sounds */
    refs[VIEW].v = HIDE_COCKPIT_VIEW; look_from(0.53, 3.2, 32.0); pictures(10); CHECK(get("cabin") == 1 && get("cargo") == 1);
    refs[USERS_DOOR].a[16] = 1; pictures(1); CHECK(get("cabin") == 0 && get("cargo") == 1); refs[USERS_DOOR].a[16] = 0; refs[USERS_DOOR].a[18] = NAN; pictures(10); CHECK(get("cabin") == 1 && get("cargo") == 0);
    refs[USERS_DOOR].a[18] = 0; refs[DOOR].a[16] = NAN; pictures(10); CHECK(get("cabin") == 0); refs[DOOR].a[16] = 0; refs[VIEW].v = 1031; look_from(300, 3, 5); pictures(100); CHECK(get("cabin") == 1);
    /* The pilot's choice acts in the next picture */
    setting = "ALWAYS"; ++revision; pictures(1); CHECK(get("cabin") == 0 && get("slides") == 0 && far_group(0) == 0);
    look_from(20, 3, 5); setting = "INSIDE"; ++revision; pictures(5); CHECK(get("cabin") == 1 && get("stand_in") == 1); look_from(0, 2.6, 5); pictures(1); CHECK(get("cabin") == 0);
    setting = "nonsense"; ++revision; look_from(0.53, 3.2, 32.0); pictures(5); CHECK(get("cabin") == 1); look_from(20, 3, 5); pictures(5); CHECK(get("cabin") == 0); setting = NULL; ++revision;
    /* The frame rate test borrows it: for this picture and the next two, unless it asks again */
    look_from(0.53, 3.2, 32.0); pictures(5); CHECK(get("cabin") == 1 && hide_asked());
    hide_trial(HIDE_NEVER); pictures(1); CHECK(get("cabin") == 0 && get("cargo") == 0); pictures(1); CHECK(hid.in.mode == HIDE_NEVER); pictures(1); CHECK(hid.in.mode == HIDE_AUTO); pictures(4); CHECK(get("cabin") == 1);
    setting = "ALWAYS"; ++revision; for (i = 0; i < 6; ++i) { hide_trial(HIDE_AUTO); pictures(1); } CHECK(get("cabin") == 1); pictures(3); CHECK(get("cabin") == 0 && hid.in.mode == HIDE_NEVER);
    hide_trial(HIDE_AUTO); cycle -= 1000; hid.fresh = 0; pictures(5); CHECK(get("cabin") == 0 && hid.in.mode == HIDE_NEVER);                 /* X-Plane counts its pictures anew: nothing is lent for ever */
    cycle += 10; CHECK(!hide_asked()); setting = NULL; ++revision; pictures(1); CHECK(hide_asked()); look_from(20, 3, 5); pictures(5); CHECK(get("cabin") == 0);
    /* The aircraft file without a cabin */
    CHECK(!strcmp(page(), "{\"noCabin\":false}")); models[0] = "A380X-XP12_NoCabin.acf"; pictures(50); CHECK(!strcmp(page(), "{\"noCabin\":true}") && get("door_linings") == 1);
    hide_trial(HIDE_NEVER); pictures(1); CHECK(get("door_linings") == 1 && hid.in.mode == HIDE_NO_CABIN && !hide_asked());
    models[0] = "a380x-xp12_nocabin.ACF"; pictures(50); CHECK(!strcmp(page(), "{\"noCabin\":true}")); models[0] = "A380X-XP12_NoCabin2.acf"; pictures(50); CHECK(!strcmp(page(), "{\"noCabin\":false}"));
    models[0] = "A380X-XP12_NoCabin.acf"; pictures(50); setting = "ALWAYS"; ++revision; pictures(1); CHECK(get("door_linings") == 1); refs[DOOR].a[4] = 1; pictures(1); CHECK(get("door_linings") == 0); refs[DOOR].a[4] = 0;
    models[0] = "A380X-XP12.acf"; setting = NULL; ++revision; clock_now += 5; CHECK(!strcmp(page(), "{\"noCabin\":false}"));
    hide_shutdown(); CHECK(!opened);
    /* X-Plane without one of these datarefs: one line in Log.txt, and nothing wrong disappears */
    for (i = 0; i < OF_XPLANE; ++i) {
        refs[i].there = 0; aircraft(); fresh(); refs[EXTERNAL].v = 1; refs[VIEW].v = 1031;
        CHECK(hide_init() && strstr(said, refs[i].name) && strchr(said, '\n') == said + strlen(said) - 1);
        look_from(300, 3, 5); pictures(150);
        if (i <= PSI || i == FOV || i == WIDTH) CHECK(get("cabin") == 0 && get("stand_in") == 0 && get("slides") == 0 && far_group(0) == 0);
        else if (i == REPLAY) CHECK(get("cabin") == 0 && get("stand_in") == 0 && get("slides") == 1 && far_group(0) == 0);
        else CHECK(get("cabin") == 1 && far_group(0) == 1);
        refs[EXTERNAL].v = 0; refs[VIEW].v = HIDE_COCKPIT_VIEW; look_from(0.53, 3.2, 32.0); pictures(10);
        CHECK(get("cabin") == (i == VIEW || i >= EXTERNAL) - (i == FOV || i == WIDTH));   /* without the head's place nothing confirms the seat */
        hide_shutdown(); CHECK(!opened); refs[i].there = 1;
    }
    refs[DOOR].there = refs[USERS_DOOR].there = 0; aircraft(); fresh(); CHECK(hide_init()); look_from(0.53, 3.2, 32.0); pictures(10);
    CHECK(get("cabin") == 0 && get("cargo") == 0 && get("slides") == 1); hide_shutdown(); refs[DOOR].there = refs[USERS_DOOR].there = 1;          /* no word about any door: all may be open */
    /* X-Plane does not take a name: nothing stays registered, the tablets know nothing of it */
    for (i = 1; i <= HIDE_GROUPS + 2; ++i) { fresh(); fail_at = i; CHECK(!hide_init() && !opened && !part); }
    if (errors) { fprintf(stderr, "%d of %d checks failed\n", errors, checks); return 1; }
    printf("hide, X-Plane side: %d checks passed\n", checks);
    return 0;
}
