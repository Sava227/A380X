/* SPDX-License-Identifier: GPL-3.0-or-later
 * The frame rate test in a make-believe X-Plane (a380x_fps_test.inc with the real a380x_hide.inc and a380x_screen_rate.inc): its frames take
 * longer when it draws the cabin and when the display helper paints. What the page and Log.txt are told, when the test does not begin, and
 * that every way of ending gives both settings back. */
/* with: a380x_efb_core.c */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "XPLMCamera.h"
#include "XPLMDataAccess.h"
#include "XPLMDisplay.h"
#include "XPLMPlanes.h"
#include "XPLMProcessing.h"
#include "XPLMUtilities.h"
#include "test_flypad_settings.h"

static int errors, checks;
#define CHECK(expr) do { ++checks; if (!(expr)) { ++errors; fprintf(stderr, "line %d: %s\n", __LINE__, #expr); } } while (0)

/* ---- X-Plane ---- */
static struct { char name[80]; double v; } value[80];
static int values, reads, cycle, asks = 1, opened;
static char said[4000];
static const char *model;
static double now, zoom;                                        /* its own clock, in seconds */
static struct { char name[40]; XPLMGetDataf_f f; void *ref; } own[8];
static int owns;
static double *sim(const char *name)
{
    int i;
    for (i = 0; i < values && strcmp(value[i].name, name); ++i) { }
    if (i == values) { assert(values < 80); snprintf(value[values++].name, sizeof value->name, "%s", name); value[i].v = 0; }
    return &value[i].v;
}
XPLMDataRef XPLMFindDataRef(const char *n) { return sim(n); }
int XPLMGetDatai(XPLMDataRef r) { ++reads; return (int)*(double *)r; }
float XPLMGetDataf(XPLMDataRef r) { ++reads; return (float)*(double *)r; }
double XPLMGetDatad(XPLMDataRef r) { ++reads; return *(double *)r; }
int XPLMGetDatavf(XPLMDataRef r, float *o, int f, int m) { (void)r; (void)f; ++reads; if (o) memset(o, 0, (size_t)m * sizeof *o); return m; }
int XPLMGetCycleNumber(void) { return cycle; }
float XPLMGetElapsedTime(void) { return (float)now; }
void XPLMDebugString(const char *s) { snprintf(said + strlen(said), sizeof said - strlen(said), "%s", s); }
void XPLMReadCameraPosition(XPLMCameraPosition_t *c)
{
    memset(c, 0, sizeof *c); ++reads;
    /* the aircraft stands level at 0, 0, 0 and points north: the camera is where the head is */
    c->x = (float)*sim("sim/graphics/view/pilots_head_x"); c->y = (float)*sim("sim/graphics/view/pilots_head_y"); c->z = (float)*sim("sim/graphics/view/pilots_head_z"); c->zoom = (float)zoom;
}
int XPLMIsCameraBeingControlled(XPLMCameraControlDuration *d) { (void)d; return 0; }
void XPLMCountAircraft(int *all, int *active, XPLMPluginID *who) { *all = 20; *active = 1; *who = 0; }
void XPLMGetNthAircraftModel(int i, char *f, char *p) { (void)i; strcpy(f, model); strcpy(p, model); }
void XPLMUnregisterDataAccessor(XPLMDataRef r) { (void)r; --opened; }
XPLMDataRef XPLMRegisterDataAccessor(const char *n, XPLMDataTypeID t, int w, XPLMGetDatai_f a, XPLMSetDatai_f b, XPLMGetDataf_f f, XPLMSetDataf_f c, XPLMGetDatad_f d,
    XPLMSetDatad_f e, XPLMGetDatavi_f g, XPLMSetDatavi_f h, XPLMGetDatavf_f vf, XPLMSetDatavf_f i, XPLMGetDatab_f j, XPLMSetDatab_f k, void *r, void *s)
{
    (void)t; (void)w; (void)a; (void)b; (void)c; (void)d; (void)e; (void)g; (void)h; (void)vf; (void)i; (void)j; (void)k; (void)s;
    snprintf(own[owns].name, sizeof own->name, "%s", n); own[owns].f = f; own[owns].ref = r; ++opened;
    return &own[owns++];
}

/* ---- the rest of the aircraft ---- */
static const A380XEfbPart *part;
static int touched;
int a380x_efb_add_part(const A380XEfbPart *p) { if (!strcmp(p->key, "fps")) part = p; return 1; }
void a380x_efb_touch(void) { ++touched; }
enum { CS_LOCAL_X, CS_LOCAL_Y, CS_LOCAL_Z, CS_VIEW_EXTERNAL, CS_VIEW_X, CS_VIEW_Y, CS_VIEW_Z, CS_RAW_COUNT };
static XPLMDataRef cockpit_sound_raw[CS_RAW_COUNT];
static double cockpit_sound_value(int r) { return *(double *)cockpit_sound_raw[r]; }
static struct { int loaded, (*is_popup_visible)(XPLMAvionicsID), (*is_popped_out)(XPLMAvionicsID); } mfda_av;
#define A380X_XPKIT 1
enum { XPKIT_WEB_NONE, XPKIT_WEB_RUNNING, XPKIT_WEB_RESTARTING };
static int xpkit_web, xpkit_native_selected;
#define FPST_NOW() now
#include "a380x_hide.inc"
#include "a380x_screen_rate.inc"
#include "a380x_fps_test.inc"

/* ---- a frame ---- */
static double rest_ms, cabin_ms, paint_ms, noise, card;         /* card: the graphics card's share of a frame */
static double painted, last_ms;
static int loading, lit, runs, drawn, paints;
static uint64_t seed = 88172645463325252ull;
static double chance(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return (double)(seed >> 11) / 9007199254740992.0; }
static double bell(void) { return sqrt(-2.0 * log(1.0 - chance())) * cos(6.283185307179586 * chance()); }
static float hidden(void) { for (int i = 0; i < owns; ++i) if (!strcmp(own[i].name, "a380x/xp12/hide/cabin")) return own[i].f(own[i].ref); return 0; }
static void frame(void)
{
    int paint = 0;
    ++cycle;
    if (runs) {                                                  /* the plugin's flight loop; when it is off, X-Plane still draws */
        fpst_update(loading, lit);
        screen_rate_update();
        paint = xpkit_web == XPKIT_WEB_RUNNING && lit && screen_due(now, painted, 1.0 / 75);
        if (paint) painted = now;
    }
    drawn = !asks || hidden() == 0; paints += paint;
    last_ms = (rest_ms + (drawn ? cabin_ms : 0) + (paint ? paint_ms : 0)) * exp(noise * bell());
    *sim("sim/time/gpu_time_per_frame_sec_approx") = card * last_ms / 1000.0;
    now += last_ms / 1000.0;
}
static void frames(int n) { while (n-- > 0) frame(); }
static void seconds(double s) { for (s += now; now < s;) frame(); }

static void load(void)                                           /* the aircraft stands, the captain looks ahead */
{
    static const char *const eyes[] = {"sim/flightmodel/position/local_x", "sim/flightmodel/position/local_y", "sim/flightmodel/position/local_z", "sim/graphics/view/view_is_external",
                                       "sim/graphics/view/view_x", "sim/graphics/view/view_y", "sim/graphics/view/view_z"};
    values = owns = opened = touched = 0; said[0] = 0; part = NULL; now = 7000.0 + chance(); zoom = 1; model = "A380X-XP12.acf"; painted = 0; asks = runs = lit = 1; loading = 0;
    rest_ms = 27.5; cabin_ms = 6.5; paint_ms = 4.0; noise = 0.02; card = 0.94;
    xpkit_web = XPKIT_WEB_RUNNING; xpkit_native_selected = 0; flypad_entries = flypad_saves = 0; ++flypad_revision; memset(&screen_rate, 0, sizeof screen_rate);
    for (int i = 0; i < CS_RAW_COUNT; ++i) cockpit_sound_raw[i] = sim(eyes[i]);
    *sim("sim/graphics/view/view_type") = FPST_COCKPIT; *sim("sim/flightmodel/failures/onground_any") = 1; *sim("sim/graphics/view/field_of_view_deg") = 60; *sim("sim/graphics/view/window_width") = 1920;
    *sim("sim/graphics/view/pilots_head_x") = -0.53; *sim("sim/graphics/view/pilots_head_y") = 3.2 - 0.853; *sim("sim/graphics/view/pilots_head_z") = 4.877 - 32.0; *sim("sim/graphics/view/pilots_head_psi") = 359;
    CHECK(hide_init()); fpst_init();
    CHECK(part && !screen_away(NULL));
}
static void unload(void) { fpst_shutdown(); hide_shutdown(); CHECK(!opened); }

/* ---- the page ---- */
static const char *page(void)
{
    static char text[1200];
    A380XEfbJson j;
    a380x_efbj_init(&j, text, sizeof text);
    a380x_efbj_object(&j, NULL);
    part->json(&j, 0);
    a380x_efbj_end(&j, '}');
    CHECK(a380x_efbj_finish(&j) > 0);
    return text;
}
static int shows(const char *what) { return strstr(page(), what) != NULL; }
static double number(const char *row, const char *key)          /* of the row "pair":n */
{
    char name[40];
    const char *s = strstr(page(), row);
    snprintf(name, sizeof name, "\"%s\":", key);
    s = s ? strstr(s, name) : NULL;
    return s ? atof(s + strlen(name)) : NAN;
}
/* a number or a range, as what was measured allows: rounded to whole percent, and right */
static int says(const char *row, double truth)
{
    const double from = number(row, "from"), to = number(row, "to");
    char name[60];
    snprintf(name, sizeof name, "{%s,\"says\":\"number\"", row);
    if (!shows(name)) { snprintf(name, sizeof name, "{%s,\"says\":\"range\"", row); return shows(name) && from <= to && from <= truth * 100.0 + 0.6 && to >= truth * 100.0 - 0.6 ? 1 : 0; }
    return from == to && fabs(from - truth * 100.0) <= 1.5 ? 2 : 0;
}
static int press(const char *what) { A380XEfbAction a; memset(&a, 0, sizeof a); a.argc = 1; snprintf(a.arg[0], sizeof a.arg[0], "%s", what); return part->action(0, &a); }

/* ---- what the pilot has set, as the simulator notices it ---- */
static const char *const cabins[] = {NULL, "AUTO", "ALWAYS", "INSIDE"}, *const rates[] = {NULL, "MAX", "30", "20", "15"};
static void set(int cabin, int rate) { if (cabins[cabin]) flypad_save("XP_CABIN", cabins[cabin]); if (rates[rate]) flypad_save("CONFIG_A380X_DISPLAY_RATE", rates[rate]); }
static int as_set(int cabin, int rate)
{
    const double period = rate < 2 ? 0.0 : 1.0 / atoi(rates[rate]);
    return drawn == (cabin == 2) && fabs(screen_rate.period - period) < 1e-9;
}

static void test_complete(void)
{
    int numbers = 0, unsure = 0;
    char *line;
    load(); seconds(1);
    CHECK(shows("\"why\":\"\",\"lead\":0,\"left\":0,\"now\":-1,\"rows\":[],\"limit\":\"\",\"held\":0,\"card\":0") && !strncmp(fpst_line(), "not run", 7));
    CHECK(!press("begin") && !press("") && press("stop") && !fpst.test.on && !said[0]);
    for (int cabin = 0; cabin < 4; ++cabin) for (int rate = 0; rate < 5; ++rate) {
        double begin, truth, fps;
        int seen = 0, last = -1, wrong = 0;
        load(); set(cabin, rate); seconds(1); CHECK(as_set(cabin, rate));
        flypad_saves = 0; touched = 0; begin = now;
        CHECK(press("start") && fpst.test.on && shows("\"why\":\"\",\"lead\":5,\"left\":44,\"now\":-1"));
        while (frame(), fpst.test.on) {
            const int side = fps_side(&fpst.test, fpst.test.pair), step = fpst.test.pair * 4 + fpst.test.step, other = !fpst.test.pair;
            if (step != last) { seen |= 1 << step; last = step; }
            wrong += fps_leading(&fpst.test) ? !shows("\"now\":-1") || shows("\"lead\":0") : !shows("\"lead\":0") || number("\"why\"", "now") != step / 4 * 2 + side;
            if (fps_leading(&fpst.test) || fpst.test.in < 0.5) continue;
            /* the pair that is tried, and the other one as the pilot has it */
            wrong += fpst.test.pair == FPS_CABIN ? drawn != (side == FPS_ALL) : fabs(screen_rate.period - (side == FPS_ALL ? 0.0 : 0.05)) > 1e-9;
            wrong += other == FPS_CABIN ? drawn != (cabin == 2) : fabs(screen_rate.period - (rate < 2 ? 0.0 : 1.0 / atoi(rates[rate]))) > 1e-9;
        }
        CHECK(seen == 255 && !wrong && now - begin > 43.5 && now - begin < 45.5 && touched >= 44 && touched < 60);
        frames(3); CHECK(as_set(cabin, rate) && !flypad_saves);
        /* the cabin: with the pilot's own rate of the screens */
        fps = 1000.0 / (rest_ms + paint_ms);
        if (rate < 2) {
            truth = (rest_ms + cabin_ms + paint_ms) / (rest_ms + paint_ms) - 1.0;
            CHECK(says("\"pair\":0", truth) && fabs(number("\"pair\":0", "less") / fps - 1.0) < 0.01);
            numbers += says("\"pair\":0", truth) == 2;
        }
        /* 20 pictures instead of one in each frame */
        truth = drawn ? cabin_ms : 0.0;
        truth = (rest_ms + truth + paint_ms) / ((rest_ms + truth) / (1.0 - 0.020 * paint_ms)) - 1.0;
        if (shows("{\"pair\":1,\"says\":\"uncertain\"")) ++unsure; else CHECK(says("\"pair\":1", truth));
        CHECK(shows("\"limit\":\"card\",\"held\":0,\"card\":94") && shows("\"why\":\"\",\"lead\":0,\"left\":0,\"now\":-1"));
        line = strstr(said, "A380X frame rate test: cabin Always 2");
        CHECK(line && strstr(line, "; screens Full ") && strstr(line, "; graphics card 94 % of a frame\n") && !strstr(line + 10, "A380X") && !strstr(line, "ended"));
        CHECK(line && !strncmp(line + strlen("A380X frame rate test: "), fpst_line(), strlen(fpst_line())));
        reads = 0; fpst_update(loading, lit); CHECK(!reads);      /* idle it asks X-Plane nothing */
        unload();
    }
    CHECK(numbers >= 6 && unsure <= 2);                           /* of 8, and of 20 with a gain of 3 to 8 %: a quiet scene is worth a number */
}

/* Every way of ending, in every step: the reason is said, and both settings are the pilot's again */
enum { END_STOP, END_CABIN, END_RATE, END_VIEW, END_OUTSIDE, END_VR, END_PAUSE, END_REPLAY, END_LOADING, END_FLIGHT, END_DISABLED, END_TAXI, END_BANK, END_CLIMB, END_LOW, END_LOOK, END_HEAD, END_ZOOM,
       END_STOOD, END_DARK, END_HELPER, END_NATIVE, END_FROZEN, END_UNLOADED, ENDS };
static const char *const reasons[ENDS] = {"Stopped", "Setting", "Setting", "View", "View", "Vr", "Paused", "Replay", "Loading", "Flight", "Stopped", "Moving", "Moving", "Moving", "Moving", "Moved", "Moved", "Moved",
       "Stood", "Setting", "Setting", "Setting", NULL, NULL};
static void end_it(int how)
{
    switch (how) {
    case END_STOP: CHECK(press("stop")); break;
    case END_CABIN: flypad_save("XP_CABIN", "ALWAYS"); break;
    case END_RATE: flypad_save("CONFIG_A380X_DISPLAY_RATE", "30"); break;
    case END_VIEW: *sim("sim/graphics/view/view_type") = 1000; break;
    case END_OUTSIDE: *sim("sim/graphics/view/view_type") = 1017; *sim("sim/graphics/view/view_is_external") = 1; break;
    case END_VR: *sim("sim/graphics/VR/enabled") = 1; break;
    case END_PAUSE: *sim("sim/time/paused") = 1; break;
    case END_REPLAY: *sim("sim/time/is_in_replay") = 1; break;
    case END_LOADING: loading = 1; break;
    case END_FLIGHT: fpst_new_flight(); break;
    case END_DISABLED: fpst_disable(); runs = 0; break;
    case END_TAXI: *sim("sim/flightmodel/position/groundspeed") = 3; break;
    case END_BANK: *sim("sim/flightmodel/position/phi") = -12; break;
    case END_CLIMB: *sim("sim/flightmodel/position/vh_ind_fpm") = -1500; break;
    case END_LOW: *sim("sim/flightmodel/position/y_agl") = 700; break;
    case END_LOOK: *sim("sim/graphics/view/pilots_head_psi") = 6; break;
    case END_HEAD: *sim("sim/graphics/view/pilots_head_x") += 0.3; break;
    case END_ZOOM: zoom = 1.2; break;
    case END_STOOD: now += 3; break;
    case END_DARK: lit = 0; break;
    case END_HELPER: xpkit_web = XPKIT_WEB_RESTARTING; break;
    case END_NATIVE: xpkit_native_selected = 1; break;
    case END_FROZEN: runs = 0; break;                             /* nobody calls the plugin any more */
    default: fpst_shutdown(); break;
    }
}
static int airborne(int how) { return how == END_BANK || how == END_CLIMB || how == END_LOW; }
static void test_endings(void)
{
    for (int how = 0; how < ENDS; ++how) for (int step = -1; step < 8; ++step) for (int late = 0; late < 2; ++late) {
        const int cabin = how == END_CABIN ? 1 : 1 + (step + 1) % 3, rate = how == END_RATE ? 1 : (step + 1 + how) % 5;
        int after;
        load(); noise = 0; set(cabin, rate);
        if (airborne(how)) { *sim("sim/flightmodel/failures/onground_any") = 0; *sim("sim/flightmodel/position/y_agl") = 2000; *sim("sim/flightmodel/position/groundspeed") = 140; *sim("sim/flightmodel/position/phi") = 2; }
        seconds(1); CHECK(press("start") && fpst.test.on); flypad_saves = 0;
        if (step >= 0) seconds(late ? 8.3 + 5.0 * step : 5.3 + 5.0 * step - (step ? 1.0 : 0.0)); else seconds(late ? 4.5 : 0.1);
        CHECK(fpst.test.on && fpst.test.pair * 4 + fpst.test.step == (step < 0 ? 0 : step) && fps_leading(&fpst.test) == (step < 0));
        if (step < 0 && (how == END_LOOK || how == END_HEAD || how == END_ZOOM)) {        /* he still looks for his place: that is what the time is for */
            end_it(how); seconds(1.5); CHECK(fpst.test.on && !said[0]); press("stop"); unload(); continue;
        }
        end_it(how); if (how == END_STOOD) { CHECK(fpst.test.on); }
        frame(); CHECK(!fpst.test.on || how == END_FROZEN);
        for (after = 0; after < 9; ++after) frame();
        if (how == END_UNLOADED) { CHECK(as_set(cabin, rate)); hide_shutdown(); continue; }
        if (how == END_VIEW || how == END_OUTSIDE || how == END_FROZEN || how == END_DISABLED) CHECK(hid.in.mode == (cabin == 2 ? HIDE_NEVER : cabin == 3 ? HIDE_UNLESS_INSIDE : HIDE_AUTO));
        if (how == END_FROZEN) { CHECK(drawn == (cabin == 2)); unload(); continue; }
        /* the plugin that is switched off draws no screens; back again, it has the pilot's rate from the first frame */
        if (how == END_DISABLED) { runs = 1; frame(); CHECK(!fpst.test.on); }
        if (how == END_CABIN) CHECK(as_set(2, rate)); else if (how == END_RATE) CHECK(as_set(cabin, 2)); else if (how != END_VIEW && how != END_OUTSIDE) CHECK(as_set(cabin, rate));
        CHECK(!flypad_saves && !strcmp(fpst.why, reasons[how]) && shows(reasons[how]) && shows("\"left\":0,\"now\":-1"));
        CHECK(strstr(said, "; ended early: ") && !strcmp(strstr(said, "; ended early: ") + 15 + strlen(reasons[how]), "\n") && strstr(fpst_line(), reasons[how]));
        CHECK(shows("\"pair\":0") == (step >= 4) && !shows("\"pair\":1") && strstr(said, step >= 4 ? "test: cabin Always 2" : "test: nothing measured; "));       /* what was finished stays */
        CHECK(shows(step >= 4 ? "\"limit\":\"card\"" : "\"limit\":\"\",\"held\":0"));                    /* and nothing is said about what was not */
        unload();
    }
}
/* The head shakes a little, the scene drifts, X-Plane loads something, the pilot changes another setting: it goes on */
static void test_goes_on(void)
{
    load(); seconds(1); press("start"); seconds(6);
    for (int i = 0; fpst.test.on && i < 5000; ++i) {
        *sim("sim/graphics/view/pilots_head_psi") = fmod(360.0 + 359.0 + 1.2 * sin(i), 360.0); *sim("sim/graphics/view/pilots_head_y") = 3.2 - 0.853 + 0.025 * cos(i);
        if (i == 100) flypad_save("EFB_UI_THEME", "light");
        if (i == 200) now += 0.7;
        if (i == 300) *sim("sim/graphics/scenery/async_scenery_load_in_progress") = 1;
        frame();
    }
    CHECK(!fpst.test.on && !*fpst.why && shows("\"pair\":0") && shows("\"pair\":1") && !shows("uncertain") && number("\"pair\":0", "from") <= 20.6 && number("\"pair\":0", "to") >= 20.6);
    /* a second one while it runs changes nothing, and a new one begins with empty rows */
    CHECK(!strcmp(fpst.why, "")); *sim("sim/graphics/scenery/async_scenery_load_in_progress") = 0;
    CHECK(press("start") && fpst.test.on && shows("\"rows\":[]")); seconds(10); { const double in = fpst.test.in; CHECK(press("start") && fpst.test.in == in); }
    unload();
}

static void test_cannot_begin(void)
{
    static const struct { const char *name; double v; const char *why; } no[] = {
        {"sim/graphics/view/view_type", 1020, "View"}, {"sim/graphics/VR/enabled", 1, "Vr"}, {"sim/time/paused", 1, "Paused"}, {"sim/time/is_in_replay", 1, "Replay"},
        {"sim/graphics/scenery/async_scenery_load_in_progress", 1, "Loading"}, {"sim/flightmodel/position/groundspeed", 0.7, "Moving"}, {"sim/flightmodel/position/groundspeed", NAN, "Moving"},
        {"sim/flightmodel/failures/onground_any", 0, "Moving"}};
    load(); noise = 0; seconds(1); press("start"); seconds(50); CHECK(!fpst.test.on && shows("\"pair\":0") && shows("\"pair\":1")); said[0] = 0;
    for (size_t k = 0; k < sizeof no / sizeof *no; ++k) {
        const double before = *sim(no[k].name);
        *sim(no[k].name) = no[k].v; frame(); touched = 0;
        CHECK(press("start") && !fpst.test.on && !strcmp(fpst.why, no[k].why) && touched && shows("\"pair\":0") && shows("\"pair\":1"));       /* the last result is still there */
        *sim(no[k].name) = before; frame();
    }
    loading = 1; frame(); CHECK(press("start") && !fpst.test.on && !strcmp(fpst.why, "Loading")); loading = 0; frame();
    CHECK(!said[0]); CHECK(press("start") && fpst.test.on && !*fpst.why); frame(); unload();
    /* in the air: straight, level and high enough */
    for (int k = 0; k < 6; ++k) {
        static const double air[][4] = {{1000, 0, 0, 1}, {900, 0, 0, 0}, {1000, 4, 0, 1}, {1000, 6, 0, 0}, {1000, 0, -400, 1}, {1000, 0, 600, 0}};      /* metres, degrees, feet a minute: may it begin? */
        load(); *sim("sim/flightmodel/failures/onground_any") = 0; *sim("sim/flightmodel/position/groundspeed") = 140;
        *sim("sim/flightmodel/position/y_agl") = air[k][0]; *sim("sim/flightmodel/position/phi") = air[k][1]; *sim("sim/flightmodel/position/vh_ind_fpm") = air[k][2];
        seconds(1); CHECK(press("start") && fpst.test.on == (air[k][3] > 0) && !strcmp(fpst.why, air[k][3] > 0 ? "" : "Moving")); unload();
    }
}

static void test_one_pair(void)
{
    /* the PFD and ND are off: the cabin alone, and the page says so */
    load(); lit = 0; seconds(1); CHECK(press("start") && shows("\"left\":24")); seconds(25); lit = 1; seconds(1);
    CHECK(!fpst.test.on && !*fpst.why && shows("{\"pair\":0,\"says\":\"number\"") && shows("{\"pair\":1,\"says\":\"off\"") && !strstr(said, "screens")); unload();
    /* the simple displays of the plugin: the cabin alone */
    load(); xpkit_web = XPKIT_WEB_NONE; seconds(1); CHECK(press("start") && shows("\"left\":24")); seconds(25); CHECK(!fpst.test.on && shows("\"pair\":0") && !shows("\"pair\":1")); unload();
    /* the aircraft without a cabin, or one whose objects do not ask: the screens alone */
    for (int k = 0; k < 2; ++k) {
        load(); if (k) asks = 0; else model = "A380X-XP12_NoCabin.acf";
        seconds(1); CHECK(press("start") && shows("\"left\":24")); seconds(25); CHECK(!fpst.test.on && !shows("\"pair\":0") && shows("\"pair\":1") && strstr(said, "test: screens Full ")); unload();
        load(); if (k) asks = 0; else model = "A380X-XP12_NoCabin.acf";
        lit = 0; seconds(1); CHECK(press("start") && !fpst.test.on && !strcmp(fpst.why, "Nothing") && !said[0]); unload();
    }
    /* the cockpit door stands open: Automatic draws the cabin as well */
    load(); seconds(1); *sim("sim/graphics/view/pilots_head_z") = 4.877 - 30.0; press("start"); seconds(50);
    CHECK(shows("{\"pair\":0,\"says\":\"alike\"") && shows("\"pair\":1") && strstr(said, "Automatic drew the cabin as well")); unload();
    /* the monitor holds the frame rate */
    load(); noise = 0; cabin_ms = paint_ms = 0; rest_ms = 1000.0 / 60; card = 0.4; seconds(1); press("start"); seconds(50);
    CHECK(shows("{\"pair\":0,\"says\":\"same\"") && shows("{\"pair\":1,\"says\":\"same\"") && shows("\"limit\":\"held\",\"held\":60,\"card\":40") && strstr(said, "held at 60")); unload();
    /* no value of the graphics card, and one that cannot be true */
    for (int k = 0; k < 2; ++k) { load(); card = k ? 3.0 : 0.0; seconds(1); press("start"); seconds(50); CHECK(shows("\"limit\":\"\",\"held\":0,\"card\":0") && shows("\"pair\":0") && !strstr(said, "graphics card")); unload(); }
}

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    test_complete();
    test_endings();
    test_goes_on();
    test_cannot_begin();
    test_one_pair();
    if (errors) { printf("%d of %d checks failed\n", errors, checks); return 1; }
    printf("frame rate test, X-Plane's side: %d checks passed, %d reasons to end\n", checks, ENDS);
    return 0;
}
