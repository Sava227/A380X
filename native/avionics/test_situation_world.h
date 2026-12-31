/* SPDX-License-Identifier: GPL-3.0-or-later
 * The world of the make-believe X-Plane (test_situation_xplane.h): a round earth with a moving reference point, an aircraft that
 * keeps its height and turns as the autopilot wants, XPLMInitFlight and everything that X-Plane may do in it. For test_situation_plugin.c and
 * test_situation_restart.c. */
#ifndef TEST_SITUATION_WORLD_H
#define TEST_SITUATION_WORLD_H
#include "test_situation_xplane.h"
#include "a380x_situation_place.h"
#include "a380x_situation_start.h"
#include <sys/stat.h>
#include <unistd.h>
#include <xlocale.h>
#define POS "sim/flightmodel/position/"
#define ENG "sim/flightmodel/engine/"

/* ---- the earth: X-Plane's x east, y up, z south of a reference point that moves with the scenery ---- */
static double ref_lat = 51.0, ref_lon = 0.0;
static const double earth_r = 6378145.0;
static void earth_axes(double e[3], double u[3], double n[3])
{
    const double a = ref_lat * SIT_RAD, o = ref_lon * SIT_RAD;
    e[0] = -sin(o); e[1] = cos(o); e[2] = 0.0;
    u[0] = cos(a) * cos(o); u[1] = cos(a) * sin(o); u[2] = sin(a);
    n[0] = -sin(a) * cos(o); n[1] = -sin(a) * sin(o); n[2] = cos(a);
}
void XPLMWorldToLocal(double lat, double lon, double h, double *x, double *y, double *z)
{
    const double a = lat * SIT_RAD, o = lon * SIT_RAD, r = earth_r + h;
    double p[3], e[3], u[3], n[3];
    int i;
    earth_axes(e, u, n);
    p[0] = r * cos(a) * cos(o); p[1] = r * cos(a) * sin(o); p[2] = r * sin(a);
    for (i = 0; i < 3; ++i) p[i] -= earth_r * u[i];
    *x = sit_dot(p, e); *y = sit_dot(p, u); *z = -sit_dot(p, n);
}
void XPLMLocalToWorld(double x, double y, double z, double *lat, double *lon, double *h)
{
    double p[3], e[3], u[3], n[3], r;
    int i;
    earth_axes(e, u, n);
    for (i = 0; i < 3; ++i) p[i] = earth_r * u[i] + x * e[i] + y * u[i] - z * n[i];
    r = sqrt(sit_dot(p, p));
    *lat = asin(p[2] / r) / SIT_RAD; *lon = atan2(p[1], p[0]) / SIT_RAD; *h = r - earth_r;
}

/* ---- X-Plane ---- */
static void tell_all(int message, void *param);      /* of the test: all plugins get it */
static void load_again(void);                         /* of the test: X-Plane loads the user's aircraft, its plugins stop and start */
static struct {
    double wind_from, wind_ms, t, flap, n1[4], cruise_n1, elevator_deg;
    int run[4], ground, takeoff, busy, begins;           /* busy: frames until the scenery is there; begins: until the messages of a new flight */
    int refuse, elsewhere, pauses;                       /* refuse: what XPLMInitFlight answers, -1: this X-Plane has none */
    const char *dislikes;                                /* a start with that key in its text is answered with 1, with "livery" 3 */
    int again, again_in, shift;                          /* again: the start loads the aircraft and its plugins again, 1 from inside, 2 after it,
                                                          * 3 from inside, before the aircraft stands at its new place */
    int strange;                                         /* what is not known of an aircraft that is held: 1 its load factor is none, 2 its airspeed stands,
                                                          * 4 its controls do not move */
} w;
static int held(int what) { return w.strange & what && g("sim/operation/override/override_planepath", 0) > 0; }
static void did(const char *name)
{
    if (!strcmp(name, "sim/operation/pause_on")) { ++w.pauses; s("sim/time/paused", 0, 1); }
    if (!strcmp(name, "sim/operation/pause_off")) { ++w.pauses; s("sim/time/paused", 0, 0); }
}
static void place(double lat, double lon, double h)
{
    double x, y, z;
    XPLMWorldToLocal(lat, lon, h, &x, &y, &z);
    s(POS "local_x", 0, x); s(POS "local_y", 0, y); s(POS "local_z", 0, z);
    s(POS "latitude", 0, lat); s(POS "longitude", 0, lon); s(POS "elevation", 0, h);
}
static void show(void)   /* what X-Plane derives from the state */
{
    static const char *const side[] = {"pilot", "copilot"};
    double x = g(POS "local_x", 0), y = g(POS "local_y", 0), z = g(POS "local_z", 0), lat, lon, h, v[3], air[3], no, ea, tas, ias, gs, n1;
    char name[100];
    SitAxes a;
    SitMotion m;                                               /* against the earth below the aircraft */
    int i;
    XPLMLocalToWorld(x, y, z, &lat, &lon, &h);
    s("sim/graphics/view/view_x", 0, x); s("sim/graphics/view/view_y", 0, y); s("sim/graphics/view/view_z", 0, z);      /* the pilot sits in the cockpit */
    s(POS "latitude", 0, lat); s(POS "longitude", 0, lon); s(POS "elevation", 0, h); s(POS "y_agl", 0, w.ground ? 0 : h);
    sit_axes(&a, XPLMWorldToLocal, lat, lon, h);
    v[0] = g(POS "local_vx", 0); v[1] = g(POS "local_vy", 0); v[2] = g(POS "local_vz", 0);
    no = sit_dot(v, a.n); ea = sit_dot(v, a.e); gs = hypot(no, ea);
    sit_motion_save(&m, &a, g(POS "psi", 0), g(POS "theta", 0), g(POS "phi", 0), v, 0.0, 0.0);
    air[0] = no + w.wind_ms * cos(w.wind_from * SIT_RAD); air[1] = ea + w.wind_ms * sin(w.wind_from * SIT_RAD); air[2] = sit_dot(v, a.d);
    tas = sqrt(sit_dot(air, air)) * 1.94384; ias = tas * (w.ground ? 1.0 : exp(-h / 19000.0));
    s("sim/weather/aircraft/wind_now_direction_degt", 0, w.wind_from); s("sim/weather/aircraft/wind_now_speed_msc", 0, w.wind_ms);
    if (held(2)) { ias = g(POS "indicated_airspeed", 0); tas = g(POS "true_airspeed", 0) * 1.94384; }
    s(POS "groundspeed", 0, gs); s(POS "indicated_airspeed", 0, ias); s(POS "true_airspeed", 0, tas / 1.94384); s(POS "true_psi", 0, m.psi);
    s(POS "mag_psi", 0, m.psi); s(POS "hpath", 0, gs > 1 ? atan2(ea, no) / SIT_RAD : m.psi); s(POS "true_theta", 0, m.theta); s(POS "true_phi", 0, m.phi);
    /* incidence and load factor of a level turn */
    s(POS "alpha", 0, m.theta + (tas > 50 ? asin(air[2] * 1.94384 / tas) / SIT_RAD : 0));
    s("sim/flightmodel/forces/g_nrml", 0, held(1) ? 0.0 : cos(m.theta * SIT_RAD) / cos(m.phi * SIT_RAD));
    s("sim/flightmodel/misc/machno", 0, tas / 580.0); s("sim/flightmodel/failures/onground_any", 0, w.ground);
    for (i = 0; i < 2; ++i) {
#define SIDE(text, value) snprintf(name, sizeof name, "sim/cockpit2/gauges/indicators/" text, side[i]); s(name, 0, value)
        SIDE("airspeed_kts_%s", ias); SIDE("altitude_ft_%s", h * 3.28084); SIDE("vvi_fpm_%s", 0); SIDE("mach_%s", tas / 580.0); SIDE("pitch_AHARS_deg_%s", m.theta);
        SIDE("roll_AHARS_deg_%s", m.phi); SIDE("heading_AHARS_deg_mag_%s", m.psi); SIDE("radio_altimeter_height_ft_%s", w.ground ? 0 : fmin(h * 3.28084, 9000));
    }
    s_all("sim/flightmodel2/gear/on_ground", 5, w.ground);
    for (i = 0; i < 4; ++i) {
        n1 = w.n1[i];
        s(ENG "ENGN_N1_", i, n1); s(ENG "ENGN_N2_", i, n1 > 0 ? 40 + 0.6 * n1 : 0); s(ENG "ENGN_running", i, w.run[i]); s(ENG "ENGN_EGT_c", i, 15 + 5 * n1);
        s("sim/cockpit2/engine/indicators/N1_percent", i, n1); s("sim/cockpit2/engine/indicators/N2_percent", i, n1 > 0 ? 40 + 0.6 * n1 : 0);
        s("sim/flightmodel2/engines/engine_is_burning_fuel", i, w.run[i]);
        s("sim/cockpit2/engine/indicators/oil_pressure_psi", i, n1 > 15 ? 80 : 0); s("sim/cockpit2/engine/indicators/oil_temperature_deg_C", i, 80);
        s("sim/cockpit2/engine/indicators/oil_quantity_ratio", i, 0.8);
        s("sim/cockpit2/engine/indicators/fuel_flow_kg_sec", i, 0.009 * n1); s("sim/cockpit2/electrical/generator_volts", i, n1 > 15 ? 115 : 0);
    }
    for (i = 0; i < 5; ++i) s("sim/flightmodel2/gear/deploy_ratio", i, g("sim/aircraft/parts/acf_gear_deploy", i));
    s("sim/flightmodel/controls/flaprat", 0, w.flap); s("sim/flightmodel/controls/slatrat", 0, w.flap);
}
static void shift(void)   /* the scenery moves on: X-Plane puts its reference point elsewhere and turns everything with it */
{
    double lat, lon, h, v[3], q[4], psi, theta, phi;
    SitAxes a;
    SitMotion m;
    XPLMLocalToWorld(g(POS "local_x", 0), g(POS "local_y", 0), g(POS "local_z", 0), &lat, &lon, &h);
    sit_axes(&a, XPLMWorldToLocal, lat, lon, h);
    v[0] = g(POS "local_vx", 0); v[1] = g(POS "local_vy", 0); v[2] = g(POS "local_vz", 0);
    sit_motion_save(&m, &a, g(POS "psi", 0), g(POS "theta", 0), g(POS "phi", 0), v, 0.0, 0.0);
    ref_lat += 1.0; ref_lon -= 1.0;
    sit_axes(&a, XPLMWorldToLocal, lat, lon, h);
    sit_motion_load(&m, &a, &psi, &theta, &phi, v, q, 0.0, 0.0);
    place(lat, lon, h);
    s(POS "psi", 0, psi); s(POS "theta", 0, theta); s(POS "phi", 0, phi);
    s(POS "local_vx", 0, v[0]); s(POS "local_vy", 0, v[1]); s(POS "local_vz", 0, v[2]);
    show();
}
static double to(double now, double target, double step) { return target > now ? fmin(target, now + step) : fmax(target, now - step); }
static void bank_and_turn(double dt)   /* the bank follows the autopilot's order, the flight path follows the bank, both against the true vertical */
{
    static const char *const speed[] = {POS "local_vx", POS "local_vy", POS "local_vz"}, *const angle[] = {POS "psi", POS "theta", POS "phi"};
    double lat, lon, h, v[3], p[3], q[4], was, turn, rate, north;
    SitAxes a;
    SitMotion m;
    int i;
    XPLMLocalToWorld(g(POS "local_x", 0), g(POS "local_y", 0), g(POS "local_z", 0), &lat, &lon, &h);
    sit_axes(&a, XPLMWorldToLocal, lat, lon, h);
    for (i = 0; i < 3; ++i) { v[i] = g(speed[i], 0); p[i] = g(angle[i], 0); }
    sit_motion_save(&m, &a, p[0], p[1], p[2], v, 0.0, 0.0);
    was = m.phi; north = m.air[0];
    if (g("a380x/xp12/fcu/ap1_active", 0) > 0 || g("a380x/xp12/fcu/ap2_active", 0) > 0) m.phi = to(was, g("a380x/afs/debug/bank_cmd_deg", 0), 5.0 * dt);
    turn = hypot(north, m.air[1]) > 50.0 ? 9.81 * tan(m.phi * SIT_RAD) / hypot(north, m.air[1]) * dt : 0.0;
    m.psi += turn / SIT_RAD; m.air[0] = north * cos(turn) - m.air[1] * sin(turn); m.air[1] = m.air[1] * cos(turn) + north * sin(turn);
    sit_motion_load(&m, &a, p, p + 1, p + 2, v, q, 0.0, 0.0);
    for (i = 0; i < 3; ++i) { s(speed[i], 0, v[i]); s(angle[i], 0, p[i]); }
    rate = turn / SIT_RAD / dt * cos(m.theta * SIT_RAD);
    s(POS "P", 0, (m.phi - was) / dt); s(POS "Q", 0, rate * sin(m.phi * SIT_RAD)); s(POS "R", 0, rate * cos(m.phi * SIT_RAD));
}
static void frame(double dt)   /* the plugins before the flight model, then the flight model */
{
    double x, y, z, lat, lon, h;
    SitAxes a;
    int i;
    s("sim/graphics/scenery/async_scenery_load_in_progress", 0, w.busy > 0);
    if (w.busy) --w.busy;
    if (w.begins && !--w.begins) tell_all(XPLM_MSG_AIRPORT_LOADED, NULL);
    if (w.again_in && !--w.again_in) load_again();
    if (w.shift && !--w.shift) shift();
    xp_run(dt);
    s("sim/time/total_running_time_sec", 0, xp_elapsed);
    if (g("sim/time/paused", 0) > 0) { show(); return; }
    if (g("sim/time/is_in_replay", 0) > 0) {                   /* the flight model rests; the engines of the recorded flight are shown */
        for (i = 0; i < 4; ++i) s(ENG "ENGN_N1_", i, w.cruise_n1);
        return;
    }
    w.t += dt;
    s("sim/time/total_flight_time_sec", 0, w.t); s("sim/time/zulu_time_sec", 0, fmod(g("sim/time/zulu_time_sec", 0) + dt, 86400.0));
    if (!g("sim/operation/override/override_planepath", 0)) {      /* at its height, at the speed it has */
        if (!w.ground) bank_and_turn(dt);
        x = g(POS "local_x", 0) + dt * g(POS "local_vx", 0); y = g(POS "local_y", 0) + dt * g(POS "local_vy", 0);
        z = g(POS "local_z", 0) + dt * g(POS "local_vz", 0);
        XPLMLocalToWorld(g(POS "local_x", 0), g(POS "local_y", 0), g(POS "local_z", 0), &lat, &lon, &h);
        sit_axes(&a, XPLMWorldToLocal, lat, lon, h);
        XPLMLocalToWorld(x, y, z, &lat, &lon, &x);
        place(lat, lon, h);
    }
    for (i = 0; i < 3 && !held(4); ++i) {                      /* yoke and artificial stability, at the speed of the aircraft file */
        static const char *const sum[] = {"sim/joystick/FC_ptch", "sim/joystick/FC_roll", "sim/joystick/FC_hdng"};
        static const char *const hand[] = {"sim/joystick/yoke_pitch_ratio", "sim/joystick/yoke_roll_ratio", "sim/joystick/yoke_heading_ratio"};
        static const char *const law[] = {"sim/joystick/artstab_pitch_ratio", "sim/joystick/artstab_roll_ratio", "sim/joystick/artstab_heading_ratio"};
        s(sum[i], 0, to(g(sum[i], 0), fmax(-1.0, fmin(1.0, g(hand[i], 0) + g(law[i], 0))), 2.0 * dt));
    }
    for (i = 8; i < 10; ++i) s("sim/flightmodel2/wing/elevator1_deg", i, -w.elevator_deg * g("sim/joystick/FC_ptch", 0));
    for (i = 0; i < 4; ++i) {
        if (!g("sim/operation/override/override_throttles", 0)) s(ENG "ENGN_thro_use", i, g("sim/cockpit2/engine/actuators/throttle_ratio", i));
        w.n1[i] = to(w.n1[i], w.run[i] ? (w.ground && !w.takeoff ? 20.0 : w.cruise_n1) : 0.0, 9.0 * dt);
        if (w.run[i]) s("sim/flightmodel/weight/m_fuel", i, fmax(0.0, g("sim/flightmodel/weight/m_fuel", i) - 0.009 * w.n1[i] * dt));
    }
    for (i = 0; i < 5; ++i)
        s("sim/aircraft/parts/acf_gear_deploy", i, to(g("sim/aircraft/parts/acf_gear_deploy", i),
                                                      g("sim/cockpit2/controls/gear_handle_down", 0) > 0 ? 1.0 : 0.0, 0.1 * dt));
    w.flap = to(g("sim/flightmodel/controls/flaprat", 0), g("sim/cockpit2/controls/flap_handle_request_ratio", 0), 0.05 * dt);
    show();
}
static void frames(double seconds) { int i; for (i = 0; i < (int)lround(seconds * 20.0); ++i) frame(0.05); }

static const char *json_number(const char *t, const char *key, double *out)
{
    char k[80];
    const char *p;
    snprintf(k, sizeof k, "\"%s\":", key);
    p = strstr(t, k);
    if (p) *out = strtod_l(p + strlen(k), NULL, LC_C_LOCALE);      /* as X-Plane does it, also in a country with a decimal comma */
    return p;
}
/* A flight begins: everything in the cockpit stands as X-Plane leaves it after a start, at the place of the text. */
static void begin(double lat, double lon, double h, double psi, double tas_ms, int ground, int running)
{
    static const char *const zero[] = {POS "phi", POS "P", POS "Q", POS "R", "sim/flightmodel2/misc/has_crashed",
        "sim/cockpit2/controls/flap_handle_request_ratio", "sim/cockpit2/controls/speedbrake_ratio"};
    SitAxes a;
    double ahead[3];
    int i;
    ref_lat = floor(lat) + 0.5; ref_lon = floor(lon) + 0.5; w.shift = 200;
    w.t = 0.0; w.ground = ground; w.flap = 0.0; s_all("sim/aircraft/parts/acf_gear_deploy", 5, 1); w.busy = 80; w.begins = 5;
    for (i = 0; i < 7; ++i) s(zero[i], 0, 0);
    s(POS "theta", 0, ground ? 0 : 3); s("sim/cockpit2/controls/gear_handle_down", 0, 1);
    for (i = 0; i < 4; ++i) { w.run[i] = running; w.n1[i] = running ? 10 : 0; }
    s_all("sim/cockpit2/electrical/battery_on", 4, 1); s_all("sim/cockpit2/electrical/generator_on", 4, running);
    if (ground) h = 25.0;                                      /* the terrain */
    place(lat, lon, h);
    sit_axes(&a, XPLMWorldToLocal, lat, lon, h);
    for (i = 0; i < 3; ++i) {
        ahead[i] = cos(psi * SIT_RAD) * a.n[i] + sin(psi * SIT_RAD) * a.e[i];
        s(i == 0 ? POS "local_vx" : i == 1 ? POS "local_vy" : POS "local_vz", 0, tas_ms * ahead[i]);
    }
    s(POS "psi", 0, fmod(atan2(ahead[0], -ahead[2]) / SIT_RAD + 360.0, 360.0));      /* against the local axes */
    show();
}
static char asked[SIT_START_ROOM];
static int starts;
static XPLMError_f hears;                             /* the plugin listens to X-Plane's error reports: only while a start is refused */
void XPLMSetErrorCallback(XPLMError_f f) { hears = f; }
static int init_flight(const char *text)              /* XPLMInitFlight */
{
    double lat = 0, lon = 0, h = 0, speed = 0, psi = 0, day, hour;
    snprintf(asked, sizeof asked, "%s", text);
    if (w.refuse || (w.dislikes && strstr(text, w.dislikes))) {
        if (hears) hears("no such thing");
        return w.refuse ? w.refuse : strcmp(w.dislikes, "\"livery\"") ? 1 : 3;
    }
    ++starts;
    json_number(text, "latitude", &lat); json_number(text, "longitude", &lon); json_number(text, "heading_true", &psi);
    json_number(text, "elevation_in_meters", &h); json_number(text, "speed_in_meters_per_second", &speed);
    if (json_number(text, "day_of_year", &day) && json_number(text, "time_in_24_hours", &hour)) {
        s("sim/time/zulu_date_days", 0, day); s("sim/time/zulu_time_sec", 0, 3600.0 * hour);
    }
    if (w.elsewhere) lat += 3.0;
    if (w.again == 3) load_again();
    begin(lat, lon, h, psi, speed, strstr(text, "lle_ground_start") != NULL, strstr(text, "\"running\":true") != NULL);
    if (w.again == 1) load_again();
    if (w.again == 2) w.again_in = 3;
    return 0;
}
void *XPLMFindSymbol(const char *name) { return !strcmp(name, "XPLMInitFlight") && w.refuse >= 0 ? (void *)init_flight : NULL; }

static void link_to(const char *from, const char *name)
{
    char path[1200], *p;
    snprintf(path, sizeof path, "%s%s", xp_root, name);
    for (p = path + strlen(xp_root); (p = strchr(p, '/')) != NULL; ++p) { *p = 0; mkdir(path, 0777); *p = '/'; }
    symlink(from, path);
}
/* X-Plane has started with our aircraft, cold at a gate of Heathrow; the plugins come next. */
static void world_begins(const char *folder, const char *navdata, const char *datarefs)
{
    static const int gears[] = {3, 5, 5, 5, 5};
    char path[1200];
    int i;
    snprintf(xp_root, sizeof xp_root, "%s/", folder);
    if (datarefs) xp_types(datarefs);
    snprintf(path, sizeof path, "%s/custom", navdata); link_to(path, "Custom Data");
    snprintf(path, sizeof path, "%s/default", navdata); link_to(path, "Resources/default data");
    snprintf(path, sizeof path, "%s/../../sounds", navdata); link_to(path, "Aircraft/A380X/plugins/A380XAvionics/sounds");
    snprintf(path, sizeof path, "%s/Output", folder); mkdir(path, 0777);
    /* the crash memory has no file: sessions run side by side here */
    snprintf(path, sizeof path, "%s/Output/A380X-XP12_session.bin", folder); mkdir(path, 0777);
    s_text("sim/aircraft/view/acf_relative_path", "Aircraft/A380X/A380X.acf"); s_text("sim/aircraft/view/acf_livery_path", "Aircraft/A380X/liveries/Sky Blue/");
    s("sim/aircraft/engine/acf_num_engines", 0, 4); s("sim/time/sim_speed", 0, 1); s("sim/weather/region/weather_source", 0, 1);
    for (i = 0; i < 5; ++i) s("sim/aircraft/parts/acf_gear_type", i, gears[i]);
    for (i = 0; i < 9; ++i) { s("sim/flightmodel/weight/m_fuel", i, 9000); s("sim/flightmodel/weight/m_stations", i, 5000); }
    s("sim/flightmodel/weight/m_total", 0, 400000); s("sim/time/zulu_date_days", 0, 100); s("sim/time/zulu_time_sec", 0, 30000);
    s_all("sim/cockpit2/gauges/actuators/barometer_setting_in_hg_pilot", 1, 29.92); s_all("sim/cockpit2/gauges/actuators/barometer_setting_in_hg_copilot", 1, 29.92);
    xp_did = did; w.cruise_n1 = 84.0;
    begin(51.4706, -0.4619, 25.0, 90.0, 0.0, 1, 0);
}
#endif
