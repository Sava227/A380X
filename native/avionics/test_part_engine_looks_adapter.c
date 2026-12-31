/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_engine_looks.inc behind a380x_eng_fan.inc against a mock of X-Plane: what the objects read at idle and at power, plain blades
 * while the plugin does not turn the fans, pause, missing weather values, reads of single engines, the plugin's end; a new flight with
 * running engines, a storm, objects of an older version, liveries that paint their own fans. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "XPLMDataAccess.h"
#include "XPLMUtilities.h"
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef struct { char name[80]; float f[8]; int i[8]; XPLMGetDatavf_f read; void *from; } Ref;
static Ref refs[40];
static const char *absent, *livery, *files[4];                       /* livery: X-Plane's path; files: what its folder has */
static int ref_count, angle_writes, plugin_enabled = 1, checks;
static char log_text[2000];
#define CHECK(c) do { ++checks; assert(c); } while (0)

static Ref *ref(const char *name)
{
    int k = 0;
    while (k < ref_count && strcmp(refs[k].name, name)) ++k;
    if (k == ref_count) { assert(k < 40); snprintf(refs[ref_count++].name, sizeof refs->name, "%s", name); }
    return &refs[k];
}
XPLMDataRef XPLMFindDataRef(const char *name) { return absent && !strcmp(absent, name) ? NULL : ref(name); }
float XPLMGetDataf(XPLMDataRef r) { return ((Ref *)r)->f[0]; }
int XPLMGetDatai(XPLMDataRef r) { return ((Ref *)r)->i[0]; }
int XPLMGetDatavf(XPLMDataRef r, float *v, int at, int n)
{
    Ref *d = r;
    if (d->read) return d->read(d->from, v, at, n);
    memcpy(v, d->f + at, sizeof(float) * (size_t)n);
    return n;
}
int XPLMGetDatavi(XPLMDataRef r, int *v, int at, int n) { memcpy(v, ((Ref *)r)->i + at, sizeof(int) * (size_t)n); return n; }
int XPLMGetDatab(XPLMDataRef r, void *v, int at, int n)
{
    assert(!strcmp(((Ref *)r)->name, "sim/aircraft/view/acf_livery_path") && !at);
    snprintf(v, (size_t)n, "%s", livery ? livery : "");
    return n;
}
void XPLMGetSystemPath(char *out) { strcpy(out, "/X-Plane 12/"); }
static FILE *etacs_open(const char *path)                               /* a380x_etacs.inc */
{
    for (int k = 0; k < 4; ++k) if (files[k] && !strcmp(files[k], path)) return tmpfile();
    return NULL;
}
void XPLMSetDatavi(XPLMDataRef r, int *v, int at, int n) { memcpy(((Ref *)r)->i + at, v, sizeof(int) * (size_t)n); }
void XPLMSetDatavf(XPLMDataRef r, float *v, int at, int n)
{
    assert(!strcmp(((Ref *)r)->name, "sim/flightmodel2/engines/prop_rotation_angle_deg"));      /* nothing else is written */
    memcpy(((Ref *)r)->f + at, v, sizeof(float) * (size_t)n);
    ++angle_writes;
}
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type, int writable, XPLMGetDatai_f ri, XPLMSetDatai_f wi, XPLMGetDataf_f rf, XPLMSetDataf_f wf,
    XPLMGetDatad_f rd, XPLMSetDatad_f wd, XPLMGetDatavi_f rvi, XPLMSetDatavi_f wvi, XPLMGetDatavf_f rvf, XPLMSetDatavf_f wvf, XPLMGetDatab_f rb, XPLMSetDatab_f wb, void *r, void *w)
{
    assert(type == xplmType_FloatArray && !writable && rvf && !ri && !wi && !rf && !wf && !rd && !wd && !rvi && !wvi && !wvf && !rb && !wb && !w);
    Ref *d = ref(name);
    d->read = rvf; d->from = r;
    return d;
}
void XPLMUnregisterDataAccessor(XPLMDataRef r) { assert(((Ref *)r)->read); ((Ref *)r)->read = NULL; }
void XPLMDebugString(const char *text) { size_t n = strlen(log_text); snprintf(log_text + n, sizeof log_text - n, "%s", text); }

static int life_known;                                                  /* a380x_engine_life.inc: the N1 the E/WD shows */
static float life_values[4];
static int life_n1(float *n1) { if (life_known) memcpy(n1, life_values, sizeof life_values); return life_known; }
#include "a380x_eng_fan.inc"
#include "a380x_engine_looks.inc"

static float seen(const char *what, int engine)
{
    char name[60];
    float v = -1.f;
    snprintf(name, sizeof name, "a380x/xp12/eng/%s", what);
    CHECK(XPLMGetDatavf(ref(name), &v, engine, 1) == 1);
    return v;
}
static void n1(float a, float b)                          /* engines 1 and 2, 3 and 4 stand still */
{
    static const char *const both[2] = {"sim/flightmodel/engine/ENGN_N1_", "sim/flightmodel2/engines/N1_percent"};
    for (int k = 0; k < 2; ++k) ref(both[k])->f[0] = a, ref(both[k])->f[1] = b;
    ref("sim/flightmodel2/engines/engine_is_burning_fuel")->i[0] = a > 5.f;
    ref("sim/flightmodel2/engines/engine_is_burning_fuel")->i[1] = b > 5.f;
}
static void pictures(int n) { while (n-- > 0) { fan_update(1.f / 30.f); elk_update(1.f / 30.f); } }
static float blades(int engine) { return ref("sim/flightmodel2/engines/prop_rotation_angle_deg")->f[engine]; }
static float turned(float from, float to) { return remainderf(to - from, 360.f); }
static float most_vapour(int n) { float most = 0.f; while (n-- > 0) { pictures(1); most = fmaxf(most, seen("start_vapour", 0)); } return most; }
static void start(const char *without)
{
    memset(refs, 0, sizeof refs); ref_count = angle_writes = 0; log_text[0] = 0; absent = without; plugin_enabled = 1;
    livery = NULL; memset(files, 0, sizeof files);
    fan_init(); elk_init();
    ref("sim/weather/aircraft/temperature_ambient_deg_c")->f[0] = 12.f;
    ref("sim/weather/aircraft/relative_humidity_sealevel_percent")->f[0] = 97.f;
    ref("sim/flightmodel2/engines/EGT_deg_cel")->f[0] = 15.f;
}

int main(void)
{
    float all[8] = {0};
    start(NULL);
    CHECK(!log_text[0]);
    pictures(160);
    CHECK(seen("fan_blur", 0) == 0.f && seen("fan_mark_level", 0) == 0.f && seen("intake_mist", 0) == 0.f && seen("start_vapour", 0) == 0.f);
    n1(8.f, 0.f); pictures(30);                          /* engine 1 lights up */
    CHECK(seen("start_vapour", 0) > 0.6f && seen("start_vapour", 1) == 0.f && seen("fan_blur", 0) == 16.f && seen("fan_mark_level", 0) == 2.f);
    n1(19.5f, 97.f); pictures(300);                      /* 1 at idle, 2 at take-off, 3 and 4 stopped */
    CHECK(seen("fan_blur", 0) == 16.f && seen("fan_mark_level", 0) == 3.f && seen("start_vapour", 0) == 0.f && seen("intake_mist", 0) == 0.f);
    CHECK(seen("fan_blur", 1) == 16.f && seen("fan_mark_level", 1) == 5.f && seen("intake_mist", 1) > 0.7f);
    CHECK(seen("fan_blur", 2) == 0.f && seen("fan_mark_level", 3) == 0.f && seen("intake_mist", 2) == 0.f);
    float was = seen("fan_mark_deg", 0), blade = blades(0), other = blades(1);
    pictures(1);
    CHECK(fabsf(turned(was, seen("fan_mark_deg", 0)) - 50.f) < 0.1f && fabsf(turned(blade, blades(0)) - 3.f) < 0.1f);
    CHECK(turned(other, blades(1)) > 2.f && turned(other, blades(1)) < 2.95f);                               /* no two fans in step */
    /* reads as X-Plane and other plugins do them */
    CHECK(XPLMGetDatavf(ref("a380x/xp12/eng/fan_blur"), NULL, 0, 0) == 4 && XPLMGetDatavf(ref("a380x/xp12/eng/fan_blur"), all, 0, 8) == 4);
    CHECK(XPLMGetDatavf(ref("a380x/xp12/eng/fan_blur"), all, 4, 1) == 0 && XPLMGetDatavf(ref("a380x/xp12/eng/fan_blur"), all, -1, 1) == 0);
    /* rain makes the air damp, height above the ground dries it, speed takes the mist away */
    ref("sim/weather/aircraft/relative_humidity_sealevel_percent")->f[0] = 40.f; pictures(1); CHECK(seen("intake_mist", 1) == 0.f);
    ref("sim/weather/aircraft/precipitation_on_aircraft_ratio")->f[0] = 0.3f; pictures(1); CHECK(seen("intake_mist", 1) > 0.7f);
    ref("sim/flightmodel/position/y_agl")->f[0] = 2000.f; pictures(1); CHECK(seen("intake_mist", 1) > 0.7f);
    ref("sim/weather/aircraft/precipitation_on_aircraft_ratio")->f[0] = 0.f; ref("sim/weather/aircraft/relative_humidity_sealevel_percent")->f[0] = 97.f;
    pictures(1); CHECK(seen("intake_mist", 1) == 0.f);
    /* the E/WD's own N1 is known: the blades follow it, not X-Plane's */
    life_known = 1; life_values[0] = 0.f; life_values[1] = 97.f; for (int k = 2; k < 4; ++k) life_values[k] = 0.f;
    n1(97.f, 97.f); pictures(900);
    CHECK(fan.fan[0].rpm < 60.f && fan.fan[1].rpm > 2800.f);
    life_values[0] = 19.5f; n1(0.f, 97.f); pictures(2);
    CHECK(fabsf(fan.fan[0].rpm - 19.5f * A380X_FAN_RPM_100_N1 / 100.f) < 1.f);
    life_known = 0; n1(19.5f, 97.f); pictures(300);
    /* pause: nothing moves, nothing is written */
    ref("sim/time/paused")->i[0] = 1; was = seen("fan_mark_deg", 1); angle_writes = 0; pictures(20);
    CHECK(!angle_writes && seen("fan_mark_deg", 1) == was && seen("fan_blur", 1) == 16.f);
    ref("sim/time/paused")->i[0] = 0;
    /* a new flight without the plugin's hand on the fans: plain blades at once */
    CHECK(fabsf(seen("fan_mark_deg", 0) - seen("fan_mark_deg", 1)) > 0.5f);
    plugin_enabled = 0; angle_writes = 0; pictures(2);
    CHECK(!angle_writes && seen("fan_blur", 1) == 0.f && seen("fan_mark_level", 1) == 0.f && seen("intake_mist", 1) == 0.f);
    plugin_enabled = 1; pictures(30); CHECK(seen("fan_blur", 1) == 16.f);
    fan_release(); elk_release(); CHECK(seen("fan_blur", 1) == 0.f && seen("fan_mark_level", 1) == 0.f);       /* XPluginDisable */
    pictures(30); CHECK(seen("fan_blur", 1) == 16.f);
    elk_shutdown();
    for (int k = 0; k < ref_count; ++k) CHECK(!refs[k].read);
    /* a weather value is missing: one line in the log, no vapour, the fans as ever */
    start("sim/weather/aircraft/relative_humidity_sealevel_percent");
    n1(8.f, 97.f); pictures(60);
    CHECK(strstr(log_text, "no vapour") && strchr(log_text, '\n') == strrchr(log_text, '\n'));
    CHECK(seen("fan_blur", 1) == 16.f && seen("fan_mark_level", 1) == 5.f && seen("intake_mist", 1) == 0.f && seen("start_vapour", 0) == 0.f);
    elk_shutdown();
    /* X-Plane does not let the plugin turn the fans: nothing is touched */
    start("sim/flightmodel2/engines/prop_disc/override");
    n1(97.f, 97.f); pictures(60);
    CHECK(!angle_writes && seen("fan_blur", 1) == 0.f && seen("intake_mist", 1) == 0.f);
    elk_shutdown();
    /* a cold aircraft, then a new flight with running engines: X-Plane lights them within some pictures. That is no start; the next one is */
    start(NULL); pictures(200); elk_new_flight();
    n1(6.f, 0.f); CHECK(most_vapour(10) == 0.f); n1(19.5f, 0.f); CHECK(most_vapour(300) == 0.f);
    n1(0.f, 0.f); pictures(200); n1(8.f, 0.f); CHECK(most_vapour(60) > 0.6f);
    elk_new_flight(); pictures(1); CHECK(seen("start_vapour", 0) == 0.f);                                    /* nor does it go on elsewhere */
    /* the same start in 20 m/s of wind on heading 090: from ahead the vapour stays, from the left (north) it would blow from engine 1 through the
     * cabin, from the right away from it */
    ref("sim/weather/aircraft/wind_now_speed_msc")->f[0] = 20.f; ref("sim/flightmodel/position/psi")->f[0] = 90.f;
    static const float from[3] = {90.f, 0.f, 180.f};
    for (int k = 0; k < 3; ++k) {
        n1(0.f, 0.f); pictures(200); ref("sim/weather/aircraft/wind_now_direction_degt")->f[0] = from[k]; n1(8.f, 0.f);
        float most = most_vapour(60);
        CHECK(k == 1 ? most == 0.f : most > 0.6f);
    }
    elk_shutdown();
    start("sim/weather/aircraft/wind_now_direction_degt"); pictures(200);                                    /* from where is not known: not in a storm */
    ref("sim/weather/aircraft/wind_now_speed_msc")->f[0] = 20.f; n1(8.f, 0.f); CHECK(most_vapour(60) == 0.f);
    elk_shutdown();
    /* objects of an older version never ask for the veil: blades and mark turn together, fast */
    start(NULL); n1(97.f, 97.f); pictures(200); blade = blades(0); pictures(1);
    CHECK(fabsf(turned(blade, blades(0)) - 50.f) < 0.1f);
    CHECK(seen("fan_blur", 0) == 16.f); pictures(1); blade = blades(0); pictures(1); CHECK(fabsf(turned(blade, blades(0)) - 3.f) < 0.1f);
    /* a livery with its own fans but without the smeared mark: its sharp spinner stays and turns as fast as the mark, said once */
    livery = "Aircraft/A380X/liveries/Own Paint/"; files[0] = "/X-Plane 12/Aircraft/A380X/liveries/Own Paint/textures/exterior/wings/image-034.png";
    ref("sim/aircraft/view/acf_livery_index")->i[0] = 3; pictures(30); blade = blades(0); pictures(1);
    CHECK(seen("fan_blur", 0) == 16.f && seen("fan_mark_level", 0) == 0.f && fabsf(turned(blade, blades(0)) - 50.f) < 0.1f);
    CHECK(strstr(log_text, "a380x_fan_blur.png") && strchr(log_text, '\n') == strrchr(log_text, '\n'));
    files[1] = "/X-Plane 12/Aircraft/A380X/liveries/Own Paint/textures/exterior/wings/a380x_fan_blur.dds";  /* the painter adds it; loaded again */
    elk_new_flight(); pictures(1); CHECK(seen("fan_mark_level", 0) == 5.f);
    livery = "Aircraft/A380X/liveries/Plain Fans/"; ref("sim/aircraft/view/acf_livery_index")->i[0] = 4; pictures(1); CHECK(seen("fan_mark_level", 0) == 5.f);
    livery = NULL; ref("sim/aircraft/view/acf_livery_index")->i[0] = -1; pictures(1); CHECK(seen("fan_mark_level", 0) == 5.f);
    elk_shutdown();
    printf("engine looks adapter: all %d checks passed\n", checks);
    return 0;
}
