/* SPDX-License-Identifier: GPL-3.0-or-later
 * The looks of the turning engines (a380x_engine_looks.h) for a380x_fan_blur.obj, a380x_fans.obj and a380x_engine_vapour.obj:
 * publishes, read-only, engines 1..4, a380x/xp12/eng/
 *   fan_blur[4], fan_mark_level[4], fan_mark_deg[4]   and shows the blades at an angle that never seems to run backwards
 *   intake_mist[4], start_vapour[4]                   0..1 for the two particle emitters
 * Speed, wind and pause come from a380x_eng_fan.inc, files from etacs_open (a380x_etacs.inc), both included before this. While the plugin
 * does not turn the fans all values are 0: the objects then show blades and sharp spinner, as they did before. The other way round, with
 * objects that never ask for the veil, blades and spinner turn in the large steps of the mark. Unity-build include of a380x_avionics.c.
 */
#include "a380x_engine_looks.h"

enum { ELK_N1, ELK_EGT, ELK_BURNING, ELK_TEMP, ELK_HUMIDITY, ELK_RAIN, ELK_TAS, ELK_AGL, ELK_REFS };
enum { ELK_BLUR, ELK_LEVEL, ELK_MARK, ELK_MIST, ELK_VAPOUR, ELK_OUT };
static struct {
    A380XFanLook fan[A380X_LOOK_ENGINES];
    A380XStartVapour start[A380X_LOOK_ENGINES];
    float out[ELK_OUT][A380X_LOOK_ENGINES], settle;              /* settle: seconds a new flight still needs to come to rest */
    XPLMDataRef in[ELK_REFS], shown[ELK_OUT], livery_index, livery_path;
    int weather;                                                 /* all values the two vapours need are there */
    int objects;                                                 /* this aircraft's objects ask for the veil: blades may stay behind the fan */
    int livery, sharp;                                           /* sharp: this livery has no smeared mark of its own */
} elk;

static int elk_get(void *ref, float *values, int offset, int max)
{
    const float *from = ref;
    int n = 0;
    if (from == elk.out[ELK_BLUR]) elk.objects = 1;
    if (!values) return A380X_LOOK_ENGINES;
    for (int i = offset; i >= 0 && i < A380X_LOOK_ENGINES && n < max; ++i) values[n++] = from[i];
    return n;
}

/* The fans are not ours: plain blades. Also when the plugin is switched off, the objects go on reading. */
static void elk_release(void)
{
    memset(elk.fan, 0, sizeof(elk.fan));
    memset(elk.out, 0, sizeof(elk.out));
    for (int i = 0; i < A380X_LOOK_ENGINES; ++i) elk.fan[i].blade_deg = elk.fan[i].mark_deg = 97.f * (float)i;   /* no two fans stand alike */
}

/* Another flight or aircraft: running engines are lit within the first moments, which is no start. */
static void elk_new_flight(void)
{
    elk.settle = 5.f;
    elk.livery = -2;                                             /* look at its files again */
}

/* A livery with its own paint for the fans but without the smeared mark (tools/build_engine_looks.py --liveries) keeps its sharp spinner: the
 * smeared one of the aircraft's own paint would show another mark, in other colours. */
static void elk_livery(void)
{
    static const char *const files[4] = {"image-034.png", "image-034.dds", "a380x_fan_blur.png", "a380x_fan_blur.dds"};
    char root[1024] = "", own[512] = "", path[1700];
    int n = elk.livery_path ? XPLMGetDatab(elk.livery_path, own, 0, (int)sizeof(own) - 1) : 0, there[4] = {0};
    own[n > 0 ? n : 0] = 0;
    elk.sharp = 0;
    if (!own[0]) return;                                         /* the aircraft's own paint */
    XPLMGetSystemPath(root);
    for (int k = 0; k < 4; ++k) {
        snprintf(path, sizeof(path), "%s%stextures/exterior/wings/%s", root, own, files[k]);
        FILE *f = etacs_open(path);
        if (f) { there[k] = 1; fclose(f); }
    }
    elk.sharp = (there[0] || there[1]) && !there[2] && !there[3];
    if (elk.sharp) XPLMDebugString("A380X ENG LOOKS: this livery paints the fans but has no a380x_fan_blur.png; the mark on its spinners stays sharp\n");
}

static void elk_init(void)
{
    static const char *const in[ELK_REFS] = {"sim/flightmodel2/engines/N1_percent", "sim/flightmodel2/engines/EGT_deg_cel",
        "sim/flightmodel2/engines/engine_is_burning_fuel", "sim/weather/aircraft/temperature_ambient_deg_c",
        "sim/weather/aircraft/relative_humidity_sealevel_percent", "sim/weather/aircraft/precipitation_on_aircraft_ratio",
        "sim/flightmodel/position/true_airspeed", "sim/flightmodel/position/y_agl"};
    static const char *const out[ELK_OUT] = {"a380x/xp12/eng/fan_blur", "a380x/xp12/eng/fan_mark_level", "a380x/xp12/eng/fan_mark_deg",
        "a380x/xp12/eng/intake_mist", "a380x/xp12/eng/start_vapour"};
    memset(&elk, 0, sizeof(elk));
    elk_release();
    elk_new_flight();
    elk.livery_index = XPLMFindDataRef("sim/aircraft/view/acf_livery_index");
    elk.livery_path = XPLMFindDataRef("sim/aircraft/view/acf_livery_path");
    elk.weather = 1;
    for (int r = 0; r < ELK_REFS; ++r) {
        elk.in[r] = XPLMFindDataRef(in[r]);
        if (!elk.in[r]) elk.weather = 0;
    }
    if (!elk.weather) XPLMDebugString("A380X ENG LOOKS: engine or weather datarefs missing; no vapour at the engines\n");
    for (int k = 0; k < ELK_OUT; ++k)
        elk.shown[k] = XPLMRegisterDataAccessor(out[k], xplmType_FloatArray, 0, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
                                                elk_get, NULL, NULL, NULL, elk.out[k], NULL);
}

static void elk_vapours(float dt)
{
    float n1[A380X_LOOK_ENGINES] = {0}, egt[A380X_LOOK_ENGINES] = {0};
    int burning[A380X_LOOK_ENGINES] = {0};
    if (!elk.weather) return;
    if (elk.settle > 0.f) {
        elk.settle -= dt;
        memset(elk.start, 0, sizeof(elk.start));
        memset(elk.out[ELK_MIST], 0, sizeof(elk.out[ELK_MIST]));
        memset(elk.out[ELK_VAPOUR], 0, sizeof(elk.out[ELK_VAPOUR]));
        return;
    }
    XPLMGetDatavf(elk.in[ELK_N1], n1, 0, A380X_LOOK_ENGINES);
    XPLMGetDatavf(elk.in[ELK_EGT], egt, 0, A380X_LOOK_ENGINES);
    XPLMGetDatavi(elk.in[ELK_BURNING], burning, 0, A380X_LOOK_ENGINES);
    float temp = XPLMGetDataf(elk.in[ELK_TEMP]), tas = XPLMGetDataf(elk.in[ELK_TAS]);
    float left = fan.refs[FAN_WIND_MS] ? XPLMGetDataf(fan.refs[FAN_WIND_MS]) : 0.f, right = left;       /* wind from there; from where is not known: from both */
    if (fan.refs[FAN_WIND_DIR] && fan.refs[FAN_PSI]) {
        left *= sinf((XPLMGetDataf(fan.refs[FAN_PSI]) - XPLMGetDataf(fan.refs[FAN_WIND_DIR])) * (float)(M_PI / 180.0));
        right = -left;
    }
    int rain = XPLMGetDataf(elk.in[ELK_RAIN]) > 0.02f;
    /* X-Plane gives the humidity at sea level: good for a take-off, not for the climb; rain is where the aircraft is */
    float low = rain ? 1.f : a380x_look_clamp((900.f - XPLMGetDataf(elk.in[ELK_AGL])) / 450.f, 0.f, 1.f);
    float humidity = rain ? 100.f : XPLMGetDataf(elk.in[ELK_HUMIDITY]);
    for (int i = 0; i < A380X_LOOK_ENGINES; ++i) {
        elk.out[ELK_MIST][i] = burning[i] ? low * a380x_intake_mist(n1[i], temp, humidity, tas) : 0.f;
        elk.out[ELK_VAPOUR][i] = a380x_start_vapour(&elk.start[i], burning[i] != 0, n1[i], egt[i], temp, i < 2 ? left : right, dt);
    }
}

/* After fan_update: its speeds are this picture's. */
static void elk_update(float dt)
{
    float blade[A380X_LOOK_ENGINES];
    if (!fan.overridden) { elk_release(); return; }
    if (elk.livery_index && elk.livery != XPLMGetDatai(elk.livery_index)) { elk.livery = XPLMGetDatai(elk.livery_index); elk_livery(); }
    if (fan.refs[FAN_PAUSED] && XPLMGetDatai(fan.refs[FAN_PAUSED])) return;
    for (int i = 0; i < A380X_LOOK_ENGINES; ++i) {
        A380XFanLook *f = &elk.fan[i];
        float mark = A380X_LOOK_MARK_STEP - 0.7f * (float)i;     /* a little less for each further engine, or all four would turn in step */
        a380x_fan_look_update(f, fan.fan[i].rpm, elk.objects && !elk.sharp ? A380X_LOOK_BLADE_STEP - 0.1f * (float)i : mark, mark, dt);
        blade[i] = f->blade_deg;
        elk.out[ELK_BLUR][i] = (float)f->blur;
        elk.out[ELK_LEVEL][i] = elk.sharp ? 0.f : (float)f->level;
        elk.out[ELK_MARK][i] = f->mark_deg;
    }
    XPLMSetDatavf(fan.refs[FAN_ANGLE], blade, 0, A380X_LOOK_ENGINES);
    elk_vapours(dt);
}

static void elk_shutdown(void)
{
    for (int k = 0; k < ELK_OUT; ++k) if (elk.shown[k]) XPLMUnregisterDataAccessor(elk.shown[k]);
    memset(&elk, 0, sizeof(elk));
}
