/* SPDX-License-Identifier: GPL-3.0-or-later
 * The aircraft and its world for the test bench. The flight model is the strip model of the flight-control tests
 * (native/afs/test/bench_airframe.h); around it stands what X-Plane does between a plugin's order and the aircraft:
 * sums of stick and artificial stability that move 2 per second, wheels, engines with starters, gear, flaps, fuel,
 * electrics, a round earth with a reference point, radio beams, day and night, pause, replay and crashes. */
#include "world.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"   /* the bench flies the model's substeps itself */
#include "../../native/afs/test/bench_airframe.h"
#pragma clang diagnostic pop
#include <ctype.h>

Hands hands; State st; double sim_speed = 1; int crashes;
/* A value by its name, looked up once per place. */
#define SLOT(name) ({ static Ref *r_; if (!r_) r_ = ref_need(name); r_; })
#define P(name, v) ref_put(SLOT(name), -1, (v))
#define PN(name, i, v) ref_put(SLOT(name), (i), (v))
#define G(name) ref_get(SLOT(name), -1)
#define GN(name, i) ref_get(SLOT(name), (i))
#define EARTH 6378145.0
#define PI M_PI

static Plant b; static Runway *ways; static int nways; static Runway here; static double lat, lon, ref_lat, ref_lon;
static struct { double n1[4], n2[4], fuel[4], egt[4], rev[4], apu, flap, slat, gear, brake, fc[3], steer[10], sbrk; bool lit[4], starter[4], turned[4], fail[4], apu_on; double tow, crash_wait; } s;
static double flap_at[12], slat_at[12];   /* where the aircraft file puts flaps (degrees) and slats (0..1) for each notch of the lever */
static struct { double from, kt, turb, qnh, dt; } air = {260, 0, 0, 101325, 0};
static struct { double zulu; int day; } clock_ = {43200, 357};
static double flight_t; static bool paused, replay; static int view = 1026; static double vh_late, last_v[3], doors[20];
static double limit(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }
static double toward(double a, double to, double step) { return a < to ? fmin(to, a + step) : fmax(to, a - step); }
static double rad(double d) { return d * PI / 180; } static double deg(double r) { return r * 180 / PI; }
static double turn360(double d) { d = fmod(d, 360); return d < 0 ? d + 360 : d; }

/* ---- X-Plane's own engine of this aircraft, as recorded on 23 December 2026 (docs/ENGINE_BEHAVIOUR.md) ----
 * N2 settles in a straight line over the throttle from idle to 100 %, N1 and the share of the thrust hang on N2 alone; the
 * fuel rises in 3.7 s at most and falls at once. The start is calculated: a starter that has the air for itself gives 2 % of
 * N2 a second, the core burns from 20 % on and comes up by itself from 40 %, in half a minute. */
static double idle_n2(void) { return 69.5 + 1.5 * limit((b.ias - 60) / 120, 0, 1); }   /* a little faster in the air */
static double n1_of(double n2) { return 100 * pow(n2 / 100, 3.6); }
static double n2_of(double n1) { return 100 * pow(n1 / 100, 1 / 3.6); }
static double thrust_share(double n2) { return n2 < 40 ? 0 : pl_recorded_thrust(n2); }
static double throttle_of(double n2) { return limit((n2 - idle_n2()) / (100 - idle_n2()), 0, 1); }
static double n2_for(double share) { double lo = idle_n2(), hi = 100; int i; for (i = 0; i < 40; ++i) { double m = (lo + hi) / 2; if (thrust_share(m) < share) lo = m; else hi = m; } return hi; }
static void engine_at(int i, double n2) { s.lit[i] = true; s.n2[i] = n2; s.n1[i] = n1_of(n2); s.fuel[i] = throttle_of(n2); }
static double starter_gives(double n2) { int i, n = 0; for (i = 0; i < 4; ++i) n += s.turned[i]; return (n > 1 ? 1 : 2) * limit(1 - (n2 - 45) / 25, 0, 1); }   /* % a second */
static void engine_runs(int i, double throttle, double dt)
{
    double idle = idle_n2(), n2 = s.n2[i], steady;
    s.fuel[i] = fmin(throttle, s.fuel[i] + dt / 3.665); steady = idle + (100 - idle) * s.fuel[i];
    if (n2 < idle - 1) n2 += dt * ((s.turned[i] ? starter_gives(n2) : 0) + (n2 >= 40 ? 0.7 * fmin(1, (idle - n2) / 4) : s.turned[i] ? 0 : -0.06 * n2));
    else n2 += (steady - n2) * fmin(1, 1.151 * pow(steady / 100, 4.064) * pow(n2 / 100, -1.946) * dt);
    s.n2[i] = n2;
}

/* ---- a round earth, seen from the scenery's reference point: x east, y up, z south ---- */
static void to_ecef(double la, double lo, double h, double o[3]) { double r = EARTH + h, c = cos(rad(la)); o[0] = r * c * cos(rad(lo)); o[1] = r * c * sin(rad(lo)); o[2] = r * sin(rad(la)); }
static void axes(double la, double lo, double e[3], double n[3], double u[3])
{
    double sa = sin(rad(la)), ca = cos(rad(la)), so = sin(rad(lo)), co = cos(rad(lo));
    e[0] = -so; e[1] = co; e[2] = 0; n[0] = -sa * co; n[1] = -sa * so; n[2] = ca; u[0] = ca * co; u[1] = ca * so; u[2] = sa;
}
static double dot(const double a[3], const double c[3]) { return a[0] * c[0] + a[1] * c[1] + a[2] * c[2]; }
void world_to_local(double la, double lo, double h, double *x, double *y, double *z)
{
    double p[3], o[3], e[3], n[3], u[3]; int k;
    to_ecef(la, lo, h, p); to_ecef(ref_lat, ref_lon, 0, o); axes(ref_lat, ref_lon, e, n, u); for (k = 0; k < 3; ++k) p[k] -= o[k];
    *x = dot(p, e); *y = dot(p, u); *z = -dot(p, n);
}
void local_to_world(double x, double y, double z, double *la, double *lo, double *h)
{
    double p[3], o[3], e[3], n[3], u[3], r; int k;
    to_ecef(ref_lat, ref_lon, 0, o); axes(ref_lat, ref_lon, e, n, u); for (k = 0; k < 3; ++k) p[k] = o[k] + x * e[k] + y * u[k] - z * n[k];
    r = sqrt(dot(p, p)); *la = deg(asin(p[2] / r)); *lo = deg(atan2(p[1], p[0])); *h = r - EARTH;
}
/* Flat around the runway in use, soft hills beyond: probes and terrain displays get something to look at. */
double world_ground(double la, double lo, int *wet)
{
    double dn = (la - here.lat) * 60, de = (lo - here.lon) * 60 * cos(rad(here.lat)), d = hypot(dn, de), k = limit((d - 9) / 20, 0, 1);
    if (wet) *wet = 0;
    return fmax(fmin(0, here.elev), here.elev + k * (220 * sin(dn * 0.31) * cos(de * 0.23) + 900 * k * pow(sin(la * 5.1) * cos(lo * 4.3), 2)));
}
double variation_sign = -1;
bool no_joystick;
/* East positive; right at San Francisco (13 E), New York (13 W), London, Munich and Singapore within two degrees */
double world_variation(double la, double lo) { return lo < -60 ? 13.2 - 0.535 * (lo + 122.4) : la < 15 && lo > 60 ? 0 : 3.5 + 0.12 * (lo - 11) + 0.02 * (la - 48); }
double world_bus_ratio(void) { return ref_get(SLOT("sim/cockpit2/electrical/bus_volts"), 0) > 20 ? 1 : 0; }

/* ---- places ---- */
static int by_airport(const void *a, const void *c) { return strcmp(((const Runway *)a)->airport, ((const Runway *)c)->airport); }
bool world_start(const char *runways, double zulu_hours)
{
    char line[256]; FILE *f = fopen(runways, "r"); int cap = 0;
    if (!f) return false;
    while (fgets(line, sizeof line, f)) {
        Runway r = {0};
        if (sscanf(line, "%7s %7s %lf %lf %lf %lf %lf %lf %lf", r.airport, r.id, &r.lat, &r.lon, &r.elev, &r.hdg, &r.len, &r.lat2, &r.lon2) != 9) continue;
        if (nways == cap) ways = realloc(ways, (size_t)(cap = cap * 2 + 1024) * sizeof *ways);
        ways[nways++] = r;
    }
    fclose(f); qsort(ways, (size_t)nways, sizeof *ways, by_airport); clock_.zulu = zulu_hours * 3600;
    plant_init(&b); b.k_elev = .75; b.k_ths = .7; b.k_ail = .95; b.cg_z_ft += 2.3; b.ail_rat2 = .45;   /* the aircraft as measured in recorded flights (flight_bench.c) */
    return nways > 0;
}
const Runway *world_in_use(void) { return &here; }
bool world_runway(const char *airport, const char *id) { int i; for (i = 0; i < nways; ++i) if (!strcmp(ways[i].airport, airport) && (!id || !*id || !strcmp(ways[i].id, id))) { here = ways[i]; ref_lat = floor(here.lat) + 0.5; ref_lon = floor(here.lon) + 0.5; b.gnd = here.elev; return true; } return false; }
static void from_runway(double along, double across) { double h = rad(here.hdg), n = along * cos(h) - across * sin(h), e = along * sin(h) + across * cos(h); lat = here.lat + deg(n / EARTH); lon = here.lon + deg(e / (EARTH * cos(rad(here.lat)))); b.N = n; b.E = e; }
static void at_runway(double *along, double *across) { double n = rad(lat - here.lat) * EARTH, e = rad(lon - here.lon) * EARTH * cos(rad(here.lat)), h = rad(here.hdg); *along = n * cos(h) + e * sin(h); *across = -n * sin(h) + e * cos(h); }
static void publish(double dt); static void engines(double dt); static void turning_note(void);
/* Other aircraft. The first comes at us at our height, so that the collision warning has something to say. */
static struct { double lat, lon, h, trk, gs, vs; } other[19]; static int others;
static void traffic(double dt)
{
    static int shown; int i, worst = 0; double side = 0;
    P("sim/cockpit2/tcas/indicators/tcas_num_acf", others + 1); PN("sim/cockpit2/tcas/targets/position/lat", 0, lat); PN("sim/cockpit2/tcas/targets/position/lon", 0, lon); PN("sim/cockpit2/tcas/targets/position/ele", 0, b.h); PN("sim/cockpit2/tcas/targets/modeS_id", 0, 0x4B0001);
    for (i = 0; i < others; ++i) {
        __typeof__(other[0]) *o = &other[i]; double a = rad(o->trk), n, e, d, up, closing, tau; int threat;
        o->lat += deg(o->gs * cos(a) * dt / EARTH); o->lon += deg(o->gs * sin(a) * dt / (EARTH * cos(rad(o->lat)))); o->h = limit(o->h + o->vs * dt, here.elev, 13000);
        n = rad(o->lat - lat) * EARTH; e = rad(o->lon - lon) * EARTH * cos(rad(lat)); d = hypot(n, e); up = o->h - b.h;
        closing = -(n * (o->gs * cos(a) - b.vn) + e * (o->gs * sin(a) - b.ve)) / fmax(d, 1); tau = closing > 1 ? d / closing : 999;
        threat = st.ground ? 0 : tau < 25 && fabs(up) < 200 ? 4 : tau < 40 && fabs(up) < 260 ? 2 : d < 11000 && fabs(up) < 366 ? 1 : 0; if (threat > worst) { worst = threat; side = up; }
        PN("sim/cockpit2/tcas/targets/modeS_id", i + 1, 0x3C0001 + i); PN("sim/cockpit2/tcas/targets/position/lat", i + 1, o->lat); PN("sim/cockpit2/tcas/targets/position/lon", i + 1, o->lon); PN("sim/cockpit2/tcas/targets/position/ele", i + 1, o->h);
        PN("sim/cockpit2/tcas/targets/position/V_msc", i + 1, hypot(o->gs, o->vs)); PN("sim/cockpit2/tcas/targets/position/vertical_speed", i + 1, o->vs * 196.85); PN("sim/cockpit2/tcas/targets/position/psi", i + 1, o->trk); PN("sim/cockpit2/tcas/targets/position/hpath", i + 1, o->trk); PN("sim/cockpit2/tcas/targets/threat", i + 1, threat);
        PN("sim/cockpit2/tcas/indicators/relative_bearing_degs", i + 1, remainder(deg(atan2(e, n)) - st.hdg, 360)); PN("sim/cockpit2/tcas/indicators/relative_distance_mtrs", i + 1, d); PN("sim/cockpit2/tcas/indicators/relative_altitude_mtrs", i + 1, up);
    }
    for (; i < shown; ++i) { PN("sim/cockpit2/tcas/targets/modeS_id", i + 1, 0); PN("sim/cockpit2/tcas/targets/threat", i + 1, -1); PN("sim/cockpit2/tcas/indicators/relative_distance_mtrs", i + 1, 0); }
    shown = others; P("sim/cockpit2/tcas/indicators/tcas_active_advisory", worst > 2 ? 2 : worst == 2); P("sim/cockpit2/tcas/indicators/tcas_alert", worst > 1); P("sim/cockpit2/tcas/indicators/tcas_message", worst > 2 ? (side < 0 ? 1 : 6) : worst == 2 ? 14 : 0);
    { static const double none[6] = {0}, climb[6] = {-6000, 1500, 1500, 2000, 0, 0}, descend[6] = {0, 0, -2000, -1500, -1500, 6000}; const double *v = worst < 3 ? none : side < 0 ? climb : descend; for (i = 0; i < 6; ++i) PN("sim/cockpit2/tcas/indicators/tcas_vs_bands", i, v[i]); }
}
void world_stand(double along, double across)
{
    from_runway(along, across); b.gnd = here.elev; b.h = here.elev + 5.3; b.vn = b.ve = b.vd = b.p = b.q = b.r = b.phi = b.theta = 0; b.psi = rad(here.hdg); b.de = b.da = b.dr = 0;
    P("sim/cockpit2/controls/gear_handle_down", 1); s.gear = b.gear = 1; b.touched = 0; st.crashed = false; flight_t = 0; { int i; for (i = 0; i < 60; ++i) { b.mu_brake = 0.3; pl_substep(&b, 0.0084); b.vn = b.ve = 0; } } publish(0);
}
void world_place(double nm, double feet, double knots, double across, bool clean)
{
    double thr[4]; int i;
    P("sim/flightmodel/controls/parkbrake", 0);   /* a flight that begins in the air */
    if (clean) { P("sim/cockpit2/controls/flap_handle_request_ratio", 0); P("sim/cockpit2/controls/gear_handle_down", 0); s.tow = s.flap = s.slat = s.gear = 0; }
    from_runway(-nm * 1852, across); b.gnd = here.elev; b.touched = 0; st.crashed = false; b.gear = s.gear; b.flap_deg = s.flap; b.slat = s.slat; b.spoiler = b.gnd_spoiler = 0;
    {   /* in the wind of now, the nose turned into it so far that the way over the ground follows the runway */
        double from = rad(air.from), c = rad(here.hdg), v = knots * PL_KT / sqrt(pl_sigma(here.elev + feet * 0.3048)), side;
        b.wind_n = -cos(from) * air.kt * PL_KT; b.wind_e = -sin(from) * air.kt * PL_KT; side = b.wind_e * cos(c) - b.wind_n * sin(c);
        plant_trim(&b, knots, here.elev + feet * 0.3048, 0, here.hdg - deg(asin(limit(side / v, -0.5, 0.5)))); memcpy(thr, b.fr, sizeof thr);
    }
    for (i = 0; i < 4; ++i) if (s.lit[i]) engine_at(i, n2_for(thr[i]));
    P("sim/cockpit2/controls/elevator_trim", limit(b.ths / (b.ths > 0 ? G("sim/aircraft/controls/acf_hstb_trim_up") : G("sim/aircraft/controls/acf_hstb_trim_dn")), -1, 1)); s.fc[0] = s.fc[1] = s.fc[2] = 0; publish(0);
}

/* ---- what the pilot, the weather and the clock do ---- */
void world_wind(double from, double knots, double turbulence) { air.from = from; air.kt = knots; air.turb = turbulence; }
void world_air(double qnh_hpa, double celsius) { air.qnh = qnh_hpa * 100; air.dt = celsius - 15; }
void world_clock(double zulu_hours, int day) { clock_.zulu = zulu_hours * 3600; if (day > 0) clock_.day = day; }
void world_view(int type) { view = type; }
void world_fail_engine(int i, bool on) { if (i < 0 || i > 3) return; if (!on && s.fail[i] && !st.ground) engine_at(i, fmax(s.n2[i], idle_n2())); s.fail[i] = on; }   /* repaired in the air: it runs again */
/* A failure of X-Plane's list that has a number at its end: 6 is "failed now". */
#define FAILED(stem, i) ({ static Ref *r_[4]; if (!r_[i]) { char n_[96]; snprintf(n_, sizeof n_, "sim/operation/failures/%s%d", stem, i); r_[i] = ref_need(n_); } ref_get(r_[i], -1) > 5.5; })
double world_sun(void)
{
    double d = rad(-23.44 * cos(rad(360.0 / 365 * (clock_.day + 10)))), h = rad(15 * (clock_.zulu / 3600 - 12) + lon);
    return deg(asin(sin(rad(lat)) * sin(d) + cos(rad(lat)) * cos(d) * cos(h)));
}
void world_weather(double la, double lo, double h, XPLMWeatherInfo_t *w)
{
    int k; double t = 15 + air.dt - 0.0065 * h; (void)la; (void)lo;
    w->temperature_alt = (float)t; w->dewpoint_alt = (float)(t - 6); w->pressure_alt = (float)(air.qnh * pow(1 - 2.25577e-5 * h, 5.25588)); w->wind_dir_alt = (float)air.from; w->wind_spd_alt = (float)(air.kt * PL_KT); w->turbulence_alt = (float)(air.turb / 10);
    w->visibility = 12000; w->pressure_sl = (float)air.qnh; w->wave_height = 0.5f; w->wave_length = 20; w->wave_speed = 2;
    for (k = 0; k < XPLM_NUM_WIND_LAYERS; ++k) w->wind_layers[k] = (XPLMWeatherInfoWinds_t){(float)(k * 1000), (float)(air.kt * PL_KT * (1 + 0.1 * k)), (float)air.from, 0, 0, (float)(air.turb / 10)};
    for (k = 0; k < XPLM_NUM_CLOUD_LAYERS; ++k) w->cloud_layers[k] = (XPLMWeatherInfoClouds_t){(float)k, 0.3f, (float)(3000 + 2000 * k), (float)(2000 + 2000 * k)};
    for (k = 0; k < XPLM_NUM_TEMPERATURE_LAYERS; ++k) { w->temp_layers[k] = (float)(15 + air.dt - 6.5 * k); w->dewp_layers[k] = (float)(9 + air.dt - 6.5 * k); }
    w->troposphere_alt = 11000; w->troposphere_temp = -56.5f; w->max_altitude_msl_ft = 10000; w->radius_nm = 30;
}

/* ---- replay: X-Plane shows its recording, the flight model rests ---- */
enum { TAPE = 6000 };
static const char *const taped[] = {"sim/cockpit2/controls/gear_handle_down", "sim/cockpit2/controls/flap_handle_request_ratio", "sim/cockpit2/controls/speedbrake_ratio", "sim/joystick/yoke_pitch_ratio", "sim/joystick/yoke_roll_ratio", "sim/joystick/yoke_heading_ratio", "sim/cockpit2/engine/actuators/throttle_ratio_all", "sim/cockpit2/controls/elevator_trim"};
static struct { Plant b; __typeof__(s) s; double lat, lon, t; float v[COUNT(taped)]; } *tape, now_;
static long tape_n, tape_at;
static void tape_take(void *to) { int i; __typeof__(*tape) *t = to; t->b = b; t->s = s; t->lat = lat; t->lon = lon; t->t = flight_t; for (i = 0; i < COUNT(taped); ++i) t->v[i] = (float)get(taped[i]); }
static void tape_show(const void *from) { int i; const __typeof__(*tape) *t = from; b = t->b; s = t->s; lat = t->lat; lon = t->lon; flight_t = t->t; for (i = 0; i < COUNT(taped); ++i) put(taped[i], (double)t->v[i]); }
void world_replay(double seconds_back) { if (replay || !tape_n) return; tape_take(&now_); replay = true; tape_at = tape_n - (long)(seconds_back / frame_dt); if (tape_at < 0) tape_at = 0; if (tape_at < tape_n - TAPE) tape_at = tape_n - TAPE; }
void world_replay_end(void) { if (replay) { replay = false; tape_show(&now_); publish(0); } }
void world_pause(bool on) { paused = on; P("sim/time/paused", on); P("sim/time/sim_speed_actual", on ? 0 : sim_speed); }

/* ---- a new flight, asked for by a plugin ---- */
static const char *member(const char *j, const char *key) { char k[64]; const char *p; snprintf(k, sizeof k, "\"%s\"", key); p = j ? strstr(j, k) : NULL; if (!p) return NULL; p += strlen(k); while (*p && (isspace((unsigned char)*p) || *p == ':')) ++p; return p; }
static double number(const char *j, const char *key, double none) { const char *p = member(j, key); return p ? atof(p) : none; }
static bool text(const char *j, const char *key, char *o, size_t n) { const char *p = member(j, key); size_t k = 0; if (!p || *p != '"') return false; for (++p; *p && *p != '"' && k + 1 < n; ++p) o[k++] = *p; o[k] = 0; return k > 0; }
static int numbers(const char *j, const char *key, double *o, int n) { const char *p = member(j, key); char *e; int k = 0; if (!p || *p != '[') return 0; for (++p; k < n; p = *e == ',' ? e + 1 : e) { double v = strtod(p, &e); if (e == p) break; o[k++] = v; } return k; }
/* Flying before anybody pressed a starter: X-Plane begins with running engines and the switches that belong to them. */
void engines_run(void) { int i; for (i = 0; i < 4; ++i) { PN("sim/cockpit2/engine/actuators/mixture_ratio", i, 1); PN("sim/cockpit2/electrical/battery_on", i, 1); engine_at(i, idle_n2()); s.egt[i] = 330; } }
/* weights, time and weather that a plugin wants for the flight; what it leaves out stays */
static void init_rest(const char *json)
{
    const char *w = member(json, "weight"), *c = member(json, "gmt_time"), *d = member(json, "definition"), *wind; double v[9]; int i, n;
    for (n = numbers(w, "payload_weight_in_kilograms", v, 9), i = 0; i < n; ++i) PN("sim/flightmodel/weight/m_stations", i, v[i]);
    for (n = numbers(w, "fueltank_weight_in_kilograms", v, 9), i = 0; i < n; ++i) PN("sim/flightmodel/weight/m_fuel", i, v[i]);
    if (c) world_clock(number(c, "time_in_24_hours", clock_.zulu / 3600), (int)number(c, "day_of_year", clock_.day));
    if (d && *d == '{') { double hpa = number(d, "altimeter_setting_in_hpa", 0); if (hpa > 850 && hpa < 1100) world_air(hpa, number(d, "temperature_in_degrees_celsius", 15)); wind = member(d, "wind"); if (wind && strstr(wind, "speed_in_knots")) world_wind(number(wind, "direction_in_degrees_true", 0), number(wind, "speed_in_knots", 0), 10 * number(wind, "turbulence_ratio", 0)); }
}
int world_init_flight(const char *json, int update)
{
    char ap[8] = "", rw[8] = ""; const char *running = member(member(json, "all_engines"), "running"); const bool run = running && !strncmp(running, "true", 4); const char *a = member(json, "lle_air_start"), *g = member(json, "lle_ground_start"), *r = member(json, "runway_start"), *q = a ? a : g;
    if (!json || (!q && !r && !update)) return xplm_Init_Invalid;
    if (update) return xplm_Init_Success;
    if (r) {
        double nm; if (!text(r, "airport_id", ap, sizeof ap)) return xplm_Init_Invalid;
        text(r, "runway", rw, sizeof rw); if (!world_runway(ap, NULL)) return xplm_Init_MissingAirport;
        if (*rw && !world_runway(ap, rw)) return xplm_Init_MissingRunway;
        nm = number(r, "final_distance_in_nautical_miles", 0); world_defaults(); init_rest(json); if (run) engines_run(); if (nm > 0) world_place(nm, nm * 318, 150, 0, false); else world_stand(60, 0);
    } else {
        double h = number(q, "heading_true", 0), v = number(q, "speed_in_meters_per_second", 0), el = number(q, "elevation_in_meters", 0), nm; int i, best = -1; double bd = 1e9;
        lat = number(q, "latitude", 0); lon = number(q, "longitude", 0); world_defaults(); init_rest(json); if (run) engines_run();
        for (i = 0; i < nways; ++i) { nm = hypot(ways[i].lat - lat, (ways[i].lon - lon) * cos(rad(lat))); if (nm < bd) { bd = nm; best = i; } }
        if (best >= 0) { double la = lat, lo = lon; world_runway(ways[best].airport, ways[best].id); lat = la; lon = lo; }
        { double al, ac; at_runway(&al, &ac); if (a) { world_place(-al / 1852, (el - here.elev) / 0.3048, fmax(120, v / PL_KT * sqrt(pl_sigma(el))), ac, false); } else { world_stand(al, ac); } } b.psi = rad(h); publish(0);
    }
    engines(0); turning_note(); b.N = b.E = 0; flight_t = 0; tape_n = 0; replay = false;
    plug_tell(-1, XPLM_MSG_AIRPORT_LOADED, NULL); plug_tell(-1, XPLM_MSG_SCENERY_LOADED, NULL);
    return xplm_Init_Success;
}

/* ---- X-Plane's own commands ---- */
static void flip(const char *name, int how) { put(name, how == 2 ? get(name) < 0.5 : how); }
static const struct { const char *prefix, *value; } switches[] = {   /* prefix + _on, _off, _toggle */
    {"sim/lights/strobe_lights", "sim/cockpit2/switches/strobe_lights_on"}, {"sim/lights/beacon_lights", "sim/cockpit2/switches/beacon_on"}, {"sim/lights/nav_lights", "sim/cockpit2/switches/navigation_lights_on"},
    {"sim/lights/taxi_lights", "sim/cockpit2/switches/taxi_light_on"}, {"sim/lights/landing_lights", "sim/cockpit2/switches/landing_lights_on"}, {"sim/bleed_air/apu", "sim/cockpit2/bleedair/actuators/apu_bleed"},
    {"sim/electrical/GPU", "sim/cockpit/electrical/gpu_on"}, {"sim/electrical/cross_tie", "sim/cockpit2/electrical/cross_tie"}};
bool world_command(const char *name, int phase)
{
    int i, n = 0; static const char *const ends[] = {"_off", "_on", "_toggle"}; const char *e;
    if (sscanf(name, "sim/starters/engage_starter_%d%n", &i, &n) == 1 && i >= 1 && i <= 4 && !name[n]) { s.starter[i - 1] = phase != xplm_CommandEnd; return true; }
    if (!strcmp(name, "sim/flight_controls/brakes_max") || !strcmp(name, "sim/flight_controls/brakes_regular")) { hands.brake_l = hands.brake_r = phase == xplm_CommandEnd ? 0 : 1; return true; }
    if (!strcmp(name, "sim/electrical/APU_start")) { P("sim/cockpit2/electrical/APU_starter_switch", phase == xplm_CommandEnd ? 1 : 2); return true; }
    if (phase != xplm_CommandBegin) return true;
    for (i = 0; i < COUNT(switches); ++i) if (!strncmp(name, switches[i].prefix, strlen(switches[i].prefix))) for (e = name + strlen(switches[i].prefix), n = 0; n < 3; ++n) if (!strcmp(e, ends[n])) { flip(switches[i].value, n); return true; }
    if (!strncmp(name, "sim/electrical/generator_", 25)) { i = atoi(name + 25) - 1; e = strrchr(name, '_'); if (i >= 0 && i < 8) for (n = 0; n < 3; ++n) if (!strcmp(e, ends[n])) { char v[80]; snprintf(v, sizeof v, "sim/cockpit2/electrical/generator_on[%d]", i); flip(v, n); return true; } }
    if (!strncmp(name, "sim/electrical/battery_", 23)) { i = atoi(name + 23) - 1; e = strrchr(name, '_'); if (i >= 0 && i < 8) for (n = 0; n < 3; ++n) if (!strcmp(e, ends[n])) { char v[80]; snprintf(v, sizeof v, "sim/cockpit2/electrical/battery_on[%d]", i); flip(v, n); return true; } }
    if (!strcmp(name, "sim/electrical/APU_on")) { P("sim/cockpit2/electrical/APU_starter_switch", 1); return true; }
    if (!strcmp(name, "sim/electrical/APU_off")) { P("sim/cockpit2/electrical/APU_starter_switch", 0); return true; }
    if (!strcmp(name, "sim/flight_controls/landing_gear_toggle")) { flip("sim/cockpit2/controls/gear_handle_down", 2); return true; }
    if (!strcmp(name, "sim/flight_controls/landing_gear_up")) { P("sim/cockpit2/controls/gear_handle_down", 0); return true; }
    if (!strcmp(name, "sim/flight_controls/landing_gear_down")) { P("sim/cockpit2/controls/gear_handle_down", 1); return true; }
    if (!strcmp(name, "sim/flight_controls/flaps_up") || !strcmp(name, "sim/flight_controls/flaps_down")) { P("sim/cockpit2/controls/flap_handle_request_ratio", limit(G("sim/cockpit2/controls/flap_handle_request_ratio") + (name[strlen(name) - 1] == 'p' ? -0.25 : 0.25), 0, 1)); return true; }
    if (!strcmp(name, "sim/flight_controls/brakes_toggle_max") || !strcmp(name, "sim/flight_controls/brakes_toggle_regular")) { P("sim/flightmodel/controls/parkbrake", G("sim/flightmodel/controls/parkbrake") > 0.5 ? 0 : 1); return true; }
    if (!strcmp(name, "sim/flight_controls/speed_brakes_up_all")) { P("sim/cockpit2/controls/speedbrake_ratio", 0); return true; }
    if (!strcmp(name, "sim/flight_controls/speed_brakes_down_all")) { P("sim/cockpit2/controls/speedbrake_ratio", 1); return true; }
    if (!strcmp(name, "sim/operation/pause_toggle")) { world_pause(!paused); return true; }
    if (!strcmp(name, "sim/replay/replay_toggle")) { if (replay) world_replay_end(); else world_replay(20); return true; }
    if (!strcmp(name, "sim/view/default_view") || !strcmp(name, "sim/view/3d_cockpit_cmnd_look")) { view = 1026; return true; }
    if (!strcmp(name, "sim/view/chase")) { view = 1017; return true; }
    if (!strcmp(name, "sim/view/circle")) { view = 1018; return true; }
    if (!strcmp(name, "sim/view/tower")) { view = 1014; return true; }
    if (!strcmp(name, "sim/view/forward_with_hud") || !strcmp(name, "sim/view/forward_with_nothing")) { view = 1023; return true; }
    return false;
}

/* ---- systems around the flight model ---- */
/* What a plugin writes into an engine that turns is where it goes on from: DataRefs.txt marks these values as writable. */
static const char *const turning[] = {"ENGN_N1_", "ENGN_N2_", "ENGN_EGT_c", "ENGN_running"};
static double turning_was[COUNT(turning)][4];
static Ref *turning_ref(int k) { static Ref *r[COUNT(turning)]; if (!r[k]) { char n[80]; snprintf(n, sizeof n, "sim/flightmodel/engine/%s", turning[k]); r[k] = ref_need(n); } return r[k]; }
static void turning_note(void) { int k, i; for (k = 0; k < COUNT(turning); ++k) for (i = 0; i < 4; ++i) turning_was[k][i] = ref_get(turning_ref(k), i); }
static void turning_take(void)
{
    int k, i; for (k = 0; k < COUNT(turning); ++k) for (i = 0; i < 4; ++i) { double v = ref_get(turning_ref(k), i); if (v == turning_was[k][i]) continue; if (k == 2) s.egt[i] = v; else if (k == 3) s.lit[i] = v > 0.5; else { s.n2[i] = k ? v : n2_of(fmax(v, 0)); s.n1[i] = k ? n1_of(fmax(v, 0)) : v; s.fuel[i] = throttle_of(s.n2[i]); } }
}
static void engines(double dt)
{
    int i; double fuel = 0, burn = 0; bool own = G("sim/operation/override/override_throttles") > 0.5; static const int feed[4] = {1, 2, 3, 4};
    for (i = 0; i < 9; ++i) fuel += GN("sim/flightmodel/weight/m_fuel", i);
    for (i = 0; i < 4; ++i) {
        double thr = own ? GN("sim/flightmodel/engine/ENGN_thro_use", i) : GN("sim/cockpit2/engine/actuators/throttle_ratio", i), mix = GN("sim/cockpit2/engine/actuators/mixture_ratio", i), wind = st.ground ? 0 : fmin(14, st.ias / 22), t = thrust_share(s.n2[i]);
        bool rev = GN("sim/cockpit2/engine/actuators/prop_mode", i) == 3 && (i == 1 || i == 2), start = s.starter[i] || GN("sim/cockpit2/engine/actuators/ignition_key", i) == 4;
        if (!own) PN("sim/flightmodel/engine/ENGN_thro_use", i, thr);
        if (mix < 0.5 || s.fail[i] || FAILED("rel_engfai", i) || fuel < 1) s.lit[i] = false;
        s.turned[i] = start && s.n2[i] < 60;   /* X-Plane's starter lets go by itself */
        if (start && !s.lit[i]) { s.n2[i] = fmax(s.n2[i], toward(s.n2[i], 45, starter_gives(s.n2[i]) * dt)); if (mix > 0.5 && s.n2[i] > 20 && !s.fail[i] && !FAILED("rel_engfai", i) && fuel > 1) s.lit[i] = true; }
        if (s.lit[i]) { engine_runs(i, limit(thr, 0, 1), dt); s.egt[i] = toward(s.egt[i], 330 + 130 * thrust_share(s.n2[i]), 60 * dt); }
        else { if (!start) s.n2[i] = toward(s.n2[i], wind, (s.n2[i] > 35 ? 1.7 : 0.3) * dt); s.egt[i] = toward(s.egt[i], 15 + air.dt, 8 * dt); }
        s.n1[i] = fmax(n1_of(s.n2[i]), fmin(wind, s.n1[i] + 4 * dt));   /* the air turns the fan of a dead engine */
        s.rev[i] = toward(s.rev[i], rev && s.lit[i] ? 1 : 0, dt / 2);
        t *= s.lit[i] ? 1 : 0.0; b.fr[i] = t * (1 - 1.35 * s.rev[i]);
        { double ff = s.lit[i] ? 0.16 + 2.55 * pow(s.n1[i] / 100, 2.84) * sqrt(pl_sigma(b.h)) : 0; burn += ff; PN("sim/cockpit2/engine/indicators/fuel_flow_kg_sec", i, ff); PN("sim/flightmodel/engine/ENGN_FF_", i, ff); if (dt > 0 && G("sim/operation/override/override_fuel_flow") < 0.5) { int k = feed[i]; double m = GN("sim/flightmodel/weight/m_fuel", k); if (m < ff * dt) k = m < 1 ? 0 : k; PN("sim/flightmodel/weight/m_fuel", k, fmax(0, GN("sim/flightmodel/weight/m_fuel", k) - ff * dt)); } }
        PN("sim/cockpit2/engine/indicators/N1_percent", i, s.n1[i]); PN("sim/flightmodel/engine/ENGN_N1_", i, s.n1[i]); PN("sim/flightmodel2/engines/N1_percent", i, s.n1[i]);
        PN("sim/cockpit2/engine/indicators/N2_percent", i, s.n2[i]); PN("sim/flightmodel/engine/ENGN_N2_", i, s.n2[i]); PN("sim/flightmodel2/engines/N2_percent", i, s.n2[i]);
        PN("sim/flightmodel/engine/ENGN_running", i, s.lit[i]); PN("sim/flightmodel2/engines/engine_is_burning_fuel", i, s.lit[i]); PN("sim/flightmodel2/engines/starter_is_running", i, start);
        PN("sim/cockpit2/engine/indicators/EGT_deg_C", i, s.egt[i]); PN("sim/flightmodel2/engines/EGT_deg_cel", i, s.egt[i]); PN("sim/flightmodel/engine/ENGN_EGT_c", i, s.egt[i]);
        PN("sim/cockpit2/engine/indicators/oil_pressure_psi", i, s.n2[i] * 1.1); PN("sim/cockpit2/engine/indicators/oil_temperature_deg_C", i, s.lit[i] ? 88 : 15); PN("sim/cockpit2/engine/indicators/oil_quantity_ratio", i, 0.92);
        PN("sim/cockpit2/annunciators/oil_pressure_low", i, s.n2[i] < 40); PN("sim/cockpit2/engine/indicators/thrust_n", i, b.fr[i] * b.thrust_max); PN("sim/flightmodel2/engines/thrust_reverser_deploy_ratio", i, s.rev[i]);
        PN("sim/cockpit2/engine/indicators/engine_speed_rpm", i, s.n1[i] * 27); PN("sim/flightmodel2/engines/engine_rotation_speed_rad_sec", i, s.n1[i] * 2.8);
    }
    P("sim/flightmodel/weight/m_fuel_total", fuel); (void)burn;
    { double m = G("sim/aircraft/weight/acf_m_empty") + G("sim/flightmodel/weight/m_fixed") + fuel; P("sim/flightmodel/weight/m_total", m); plant_load(&b, limit(m, 280000, 600000), fuel); }
}
static void electrics(double dt)
{
    int i; double sw = G("sim/cockpit2/electrical/APU_starter_switch"), v = 0; bool gen = false;
    if (sw >= 2) s.apu_on = true;
    if (sw < 1) s.apu_on = false;
    s.apu = toward(s.apu, s.apu_on ? 100 : 0, 3 * dt); P("sim/cockpit2/electrical/APU_N1_percent", s.apu); P("sim/cockpit2/electrical/APU_running", s.apu > 95); P("sim/cockpit2/bleedair/indicators/bleed_available_center", s.apu > 95 && G("sim/cockpit2/bleedair/actuators/apu_bleed") > 0.5 ? 1 : 0);
    for (i = 0; i < 4; ++i) { bool on = s.lit[i] && s.n2[i] > 50 && GN("sim/cockpit2/electrical/generator_on", i) > 0.5 && !FAILED("rel_genera", i); gen |= on; PN("sim/cockpit2/electrical/generator_amps", i, on ? 200 : 0); }
    gen |= G("sim/cockpit/electrical/gpu_on") > 0.5 || (s.apu > 95 && G("sim/cockpit2/electrical/APU_generator_on") > 0.5);
    for (i = 0; i < (int)G("sim/aircraft/electrical/num_batteries"); ++i) if (GN("sim/cockpit2/electrical/battery_on", i) > 0.5 && !FAILED("rel_batter", i)) v = 24.5;
    if (gen) v = 28;
    for (i = 0; i < 6; ++i) { PN("sim/cockpit2/electrical/bus_volts", i, v); PN("sim/cockpit2/electrical/battery_voltage_actual_volts", i, 25); }
    for (i = 0; i < 2; ++i) { double hyd = s.n2[0] > 40 || s.n2[1] > 40 || s.n2[2] > 40 || s.n2[3] > 40 ? 3000 : 0; if (i) P("sim/cockpit2/hydraulics/indicators/hydraulic_pressure_2", hyd); else P("sim/cockpit2/hydraulics/indicators/hydraulic_pressure_1", hyd); }
}
/* Cabin, bleed air, spoilers, doors: what the plugins read and nothing above gives. */
static void house(double dt)
{
    static double cabin; double alt = b.h / 0.3048, left = 0, right = 0, apu = G("sim/cockpit2/bleedair/indicators/bleed_available_center"), old = cabin, want, roll = s.fc[1]; int i;
    for (i = 0; i < 4; ++i) { double on = s.lit[i] && s.n2[i] > 50 && GN("sim/cockpit2/bleedair/actuators/engine_bleed_sov", i) > 0.5; if (i < 2) left = fmax(left, on); else right = fmax(right, on); PN("sim/cockpit2/electrical/generator_volts", i, s.lit[i] && s.n2[i] > 50 ? 115 : 0); }
    P("sim/cockpit2/bleedair/indicators/bleed_available_left", fmax(left, apu)); P("sim/cockpit2/bleedair/indicators/bleed_available_right", fmax(right, apu));
    want = (left || right || apu) && G("sim/cockpit2/bleedair/actuators/pack_left") + G("sim/cockpit2/bleedair/actuators/pack_right") > 0.5 ? fmax(here.elev / 0.3048 * (alt < 15000), limit((alt - 5000) * 0.2, 0, 6800)) : alt;
    if (dt <= 0) cabin = alt < 15000 ? alt : 6000; else cabin = toward(cabin, want, (want == alt ? 4000 : 600) / 60 * dt);
    P("sim/cockpit2/pressurization/indicators/cabin_altitude_ft", cabin); P("sim/cockpit2/pressurization/indicators/cabin_vvi_fpm", dt > 0 ? (cabin - old) / dt * 60 : 0); P("sim/cockpit2/pressurization/indicators/outflow_valve", st.ground ? 1 : 0.2);
    P("sim/cockpit2/pressurization/indicators/pressure_diffential_psi", fmax(0, 14.696 * (pow(1 - 6.8756e-6 * cabin, 5.2559) - pow(1 - 6.8756e-6 * fmin(alt, 60000), 5.2559)))); P("sim/cockpit2/pressurization/actuators/cabin_altitude_ft", want); P("sim/cockpit2/hydraulics/indicators/brake_accumulator_pressure_ratio", 1);
    P("sim/cockpit2/electrical/APU_generator_amps", s.apu > 95 ? 100 : 0); P("sim/cockpit2/electrical/APU_EGT_c", 15 + 4 * s.apu); P("sim/cockpit2/annunciators/external_power_on", G("sim/cockpit/electrical/gpu_on")); P("sim/cockpit2/hydraulics/indicators/hydraulic_pressure_3", 0);
    for (i = 0; i < 8; ++i) { double up = limit((i % 2 ? roll : -roll), 0, 1) * 25; PN("sim/flightmodel2/wing/speedbrake1_deg", i, s.sbrk * (st.ground ? 50 : 40)); PN("sim/flightmodel2/wing/spoiler1_deg", i, -up); PN("sim/flightmodel2/wing/spoiler2_deg", i, -up); }
}
static double notch(const double at[12], double lever) { int n = (int)limit(G("sim/aircraft/controls/acf_flap_detents"), 1, 11), i; double k = limit(lever, 0, 1) * n; i = (int)fmin(n - 1, k); return at[i] + (at[i + 1] - at[i]) * (k - i); }
static double fc_step(int i, double yoke, double art, double dt) { return s.fc[i] = toward(s.fc[i], limit(yoke + art, -1, 1), 2 * dt); }
static void controls(double dt)
{
    int i; bool art = G("sim/operation/override/override_artstab") > 0.5; double e, a, r, fl, sb, brake;
    if (hands.stick) {
        if (G("sim/operation/override/override_joystick") < 0.5) {
            if (G("sim/operation/override/override_joystick_pitch") < 0.5) P("sim/joystick/yoke_pitch_ratio", hands.pitch);
            if (G("sim/operation/override/override_joystick_roll") < 0.5) P("sim/joystick/yoke_roll_ratio", hands.roll);
            if (G("sim/operation/override/override_joystick_heading") < 0.5) P("sim/joystick/yoke_heading_ratio", hands.yaw);
        }
        if (G("sim/operation/override/override_toe_brakes") < 0.5) { P("sim/cockpit2/controls/left_brake_ratio", hands.brake_l); P("sim/cockpit2/controls/right_brake_ratio", hands.brake_r); }
    }
    {   /* the stick, the pedals and the tiller as devices: 0 to 1 with the middle at 0.5, or nothing plugged in (a mouse) */
        static const int use[4] = {1, 2, 3, 37}; const double at[4] = {hands.pitch, hands.roll, hands.yaw, hands.tiller};
        P("sim/joystick/has_joystick", !no_joystick);
        for (i = 0; i < 4; ++i) {
            double v = hands.stick && !no_joystick ? limit(at[i], -1, 1) : 0;
            PN("sim/joystick/joystick_axis_assignments", i, no_joystick ? 0 : use[i]); PN("sim/joystick/joystick_axis_values", i, 0.5 + 0.5 * v);
            PN("sim/joystick/joystick_axis_minimum", i, 0); PN("sim/joystick/joystick_axis_maximum", i, 1);
            PN("sim/joystick/joy_mapped_axis_avail", use[i], !no_joystick); PN("sim/joystick/joy_mapped_axis_value", use[i], v);
        }
    }
    /* X-Plane keeps what a plugin wrote into the sums and moves on from there */
    s.fc[0] = G("sim/joystick/FC_ptch"); s.fc[1] = G("sim/joystick/FC_roll"); s.fc[2] = G("sim/joystick/FC_hdng");
    e = fc_step(0, G("sim/joystick/yoke_pitch_ratio"), art ? G("sim/joystick/artstab_pitch_ratio") : 0, dt); a = fc_step(1, G("sim/joystick/yoke_roll_ratio"), art ? G("sim/joystick/artstab_roll_ratio") : 0, dt); r = fc_step(2, G("sim/joystick/yoke_heading_ratio"), art ? G("sim/joystick/artstab_heading_ratio") : 0, dt);
    P("sim/joystick/FC_ptch", e); P("sim/joystick/FC_roll", a); P("sim/joystick/FC_hdng", r); P("sim/joystick/FC_ptch_rgt", e); P("sim/joystick/FC_roll_rgt", a);
    if (G("sim/operation/override/override_control_surfaces") < 0.5) { b.o_elev = e; b.o_ail = a; b.o_rud = r; }
    { double t = G("sim/cockpit2/controls/elevator_trim"); b.ths = t > 0 ? t * G("sim/aircraft/controls/acf_hstb_trim_up") : t * G("sim/aircraft/controls/acf_hstb_trim_dn"); P("sim/flightmodel2/controls/stabilizer_deflection_degrees", b.ths); }
    /* flaps: the handle, then the surfaces after it */
    fl = G("sim/cockpit2/controls/flap_handle_request_ratio");
    s.tow = toward(s.tow, fl, dt / 37.6); s.flap = notch(flap_at, s.tow); s.slat = toward(s.slat, notch(slat_at, fl), dt / 31.7);
    b.flap_deg = s.flap; b.slat = s.slat; P("sim/cockpit2/controls/flap_handle_deploy_ratio", s.tow); P("sim/cockpit2/controls/flap_system_deploy_ratio", s.tow); P("sim/flightmodel2/controls/flap1_deploy_ratio", s.tow); P("sim/flightmodel2/controls/slat1_deploy_ratio", s.slat); P("sim/flightmodel2/controls/flap_handle_deploy_ratio", s.tow);
    for (i = 0; i < 56; ++i) PN("sim/flightmodel2/wing/flap1_deg", i, i < 8 ? s.flap : 0);
    /* gear, speed brakes */
    if (dt > 0) s.gear = toward(s.gear, G("sim/cockpit2/controls/gear_handle_down") > 0.5 ? 1 : st.ground ? s.gear : 0, dt / 14);
    b.gear = s.gear; for (i = 0; i < 10; ++i) PN("sim/flightmodel2/gear/deploy_ratio", i, i < 5 ? s.gear : 0);
    sb = G("sim/cockpit2/controls/speedbrake_ratio"); s.sbrk = toward(s.sbrk, limit(sb, 0, 1), dt * 1.4); b.spoiler = st.ground ? 0 : s.sbrk; b.gnd_spoiler = st.ground ? s.sbrk : 0; P("sim/flightmodel2/controls/speedbrake_ratio", s.sbrk);
    /* brakes and wheels: the command is written over the steering angle before the tyres roll */
    brake = fmax(G("sim/flightmodel/controls/parkbrake"), 0.5 * (limit(G("sim/cockpit2/controls/left_brake_ratio") + G("sim/flightmodel/controls/l_brake_add"), 0, 1) + limit(G("sim/cockpit2/controls/right_brake_ratio") + G("sim/flightmodel/controls/r_brake_add"), 0, 1)));
    s.brake = brake; b.mu_brake = 0.33 * limit(brake, 0, 1); P("sim/cockpit2/controls/parking_brake_ratio", G("sim/flightmodel/controls/parkbrake"));
    if (G("sim/operation/override/override_wheel_steer") < 0.5) PN("sim/flightmodel2/gear/tire_steer_command_deg", 0, 70 * limit(hands.tiller, -1, 1) + 6 * r);
    for (i = 0; i < 10; ++i) { s.steer[i] = toward(s.steer[i], limit(GN("sim/flightmodel2/gear/tire_steer_command_deg", i), -75, 75), 20 * dt); PN("sim/flightmodel2/gear/tire_steer_actual_deg", i, s.steer[i]); }
    b.nose_steer_deg = s.steer[0];
}
/* The drag of the airframe rises from Mach 0.80 on, an A380 cruises at 0.85 and has the rise near 0.87: what is too much is given back. */
static void mach_drag(double dt)
{
    double much = (b.mach > 0.8 ? 12 * pow(b.mach - 0.8, 2) : 0) - (b.mach > 0.86 ? 12 * pow(b.mach - 0.86, 2) : 0), v = sqrt(b.vn * b.vn + b.ve * b.ve + b.vd * b.vd), k;
    if (much <= 0 || v < 50) return;
    k = much * b.qbar * b.wing_area / b.mass * dt / v; b.vn += k * b.vn; b.ve += k * b.ve; b.vd += k * b.vd;
}
static void fly(double dt)
{
    double h = rad(air.from), left = dt; bool was = b.main_gnd;
    b.wind_n = -cos(h) * air.kt * PL_KT; b.wind_e = -sin(h) * air.kt * PL_KT; b.turb = air.turb; b.gnd = world_ground(lat, lon, NULL);
    if (GN("sim/operation/override/override_planepath", 0) > 0.5) return;
    while (left > 1e-9) {
        double d = fmin(left, 0.0084), fr[4]; memcpy(fr, b.fr, sizeof fr); pl_substep(&b, d); mach_drag(d); memcpy(b.fr, fr, sizeof fr); left -= d;
        /* tyres that stand still hold the aircraft; the strip model knows only rolling friction */
        if (b.on_ground && s.brake > 0.1 && hypot(b.vn, b.ve) < 0.25 && (fr[0] + fr[1] + fr[2] + fr[3]) * b.thrust_max < 0.33 * s.brake * b.mass * PL_G) { b.vn = b.ve = 0; b.r = 0; }
        lat += deg(b.vn * d / EARTH); lon += deg(b.ve * d / (EARTH * cos(rad(lat))));
    }
    b.psi = remainder(b.psi, 2 * PI);
    if (!was && b.main_gnd && b.td_vs != 0) { st.td_fpm = b.td_vs; st.td_pitch = b.td_pitch; st.td_bank = b.td_bank; at_runway(&st.td_along, &st.td_across); st.roll_across = 0; ++st.touchdowns; }
    if (b.on_ground && !st.crashed && b.gs > 10) { double al, ac; at_runway(&al, &ac); st.roll_across = fmax(st.roll_across, fabs(ac)); }
    if (!b.on_ground && b.h - b.gnd > 30) { b.touched = 0; b.td_vs = 0; }
    if (!st.crashed && (b.h - b.gnd < 2.2 || !isfinite(b.h) || !isfinite(b.p) || fabs(b.nz) > 6 || (b.on_ground && (fabs(b.phi) > 0.5 || b.td_vs > 2500)))) {
        st.crashed = true; s.crash_wait = 3; ++crashes; plug_tell(-1, XPLM_MSG_PLANE_CRASHED, NULL);
    }
}

/* ---- what X-Plane derives from the state and shows to everybody ---- */
/* The same attitude (heading, pitch, bank in radians) against the ground of another place: the axes are tilted by the way between them. */
static void turned(const double in[3], double la1, double lo1, double la2, double lo2, double out[3])
{
    double e[3], n[3], u[3], E[3], N[3], U[3], f[3], r[3], v[3], g[3]; int k; double cf = cos(in[2]), sf = sin(in[2]), ct = cos(in[1]), sn = sin(in[1]), cp = cos(in[0]), sp = sin(in[0]);
    const double bf[3] = {ct * cp, ct * sp, -sn}, br[3] = {sf * sn * cp - cf * sp, sf * sn * sp + cf * cp, sf * ct};   /* north, east, down */
    axes(la1, lo1, e, n, u); axes(la2, lo2, E, N, U);
    for (k = 0; k < 3; ++k) { f[k] = bf[0] * n[k] + bf[1] * e[k] - bf[2] * u[k]; r[k] = br[0] * n[k] + br[1] * e[k] - br[2] * u[k]; }
    v[0] = dot(f, N); v[1] = dot(f, E); v[2] = -dot(f, U); g[0] = dot(r, N); g[1] = dot(r, E); g[2] = -dot(r, U);
    out[0] = atan2(v[1], v[0]); out[1] = asin(limit(-v[2], -1, 1)); out[2] = atan2(g[2], v[0] * g[1] - v[1] * g[0]);
}
static void quaternion(const double at[3], double q[4])
{
    double a = at[0] / 2, c = at[1] / 2, l = at[2] / 2; q[0] = cos(a) * cos(c) * cos(l) + sin(a) * sin(c) * sin(l); q[1] = cos(a) * cos(c) * sin(l) - sin(a) * sin(c) * cos(l); q[2] = cos(a) * sin(c) * cos(l) + sin(a) * cos(c) * sin(l); q[3] = sin(a) * cos(c) * cos(l) - cos(a) * sin(c) * sin(l);
}
/* A plugin that moves the aircraft (override_planepath, or simply by writing): X-Plane goes on from what it wrote. */
static const char *const moving[] = {"local_x", "local_y", "local_z", "psi", "theta", "phi", "local_vx", "local_vy", "local_vz", "P", "Q", "R"};
static Ref *moving_ref[COUNT(moving)]; static double moving_was[COUNT(moving)];
static void moving_note(void) { int i; for (i = 0; i < COUNT(moving); ++i) { if (!moving_ref[i]) { char n[80]; snprintf(n, sizeof n, "sim/flightmodel/position/%s", moving[i]); moving_ref[i] = ref_need(n); } moving_was[i] = ref_get(moving_ref[i], -1); } }
static void moving_take(void)
{
    double v[COUNT(moving)]; bool by[4] = {false}; int i;
    for (i = 0; i < COUNT(moving); ++i) { v[i] = moving_ref[i] ? ref_get(moving_ref[i], -1) : 0; if (moving_ref[i] && v[i] != moving_was[i]) by[i / 3] = true; }
    if (by[0]) local_to_world(v[0], v[1], v[2], &lat, &lon, &b.h);
    if (by[1]) { double in[3] = {rad(v[3]), rad(v[4]), rad(v[5])}, o[3]; turned(in, ref_lat, ref_lon, lat, lon, o); b.psi = o[0]; b.theta = o[1]; b.phi = o[2]; }
    if (by[2]) { double e[3], n[3], u[3], E[3], N[3], U[3], w[3]; axes(lat, lon, e, n, u); axes(ref_lat, ref_lon, E, N, U); for (i = 0; i < 3; ++i) w[i] = v[6] * E[i] + v[7] * U[i] - v[8] * N[i]; b.vn = dot(w, n); b.ve = dot(w, e); b.vd = -dot(w, u); }
    if (by[3]) { b.p = rad(v[9]); b.q = rad(v[10]); b.r = rad(v[11]); }
}
static void beams(void)
{   /* localizer and glide slope on the frequency of each receiver, as dots */
    static long looked = -1000; static int freq[2]; static const Nav *loc[2], *gs[2], *dme[2], *vor[2]; int k, i; double cl = cos(rad(lat)), var = world_variation(lat, lon);
    static const char *const f[2] = {"sim/cockpit2/radios/actuators/nav1_frequency_hz", "sim/cockpit2/radios/actuators/nav2_frequency_hz"};
#define RADIO(k, name, v) do { char n_[120]; snprintf(n_, sizeof n_, "sim/cockpit2/radios/indicators/nav%d_%s", k + 1, name); put(n_, v); } while (0)
    for (k = 0; k < 2; ++k) {
        int now = (int)get(f[k]), type = 0; double hd = 0, vd = 0, to = 0; bool lh = false, lv = false; const Nav *got = NULL;
        if (now != freq[k] || frame_no - looked > 300) {
            double bl = 1, bg = 1, bd = 1, bv = 2; freq[k] = now; loc[k] = gs[k] = dme[k] = vor[k] = NULL; if (k) looked = frame_no;
            for (i = 0; i < nav_count(); ++i) { const Nav *v = &navs[i]; double d; if (v->freq != now || v->type == xplm_Nav_Fix || v->type == xplm_Nav_Airport) continue; d = hypot(v->dlat - lat, remainder(v->dlon - lon, 360) * cl);
                if (v->type & (xplm_Nav_ILS | xplm_Nav_Localizer) && d < bl) { bl = d; loc[k] = v; } if (v->type == xplm_Nav_GlideSlope && d < bg) { bg = d; gs[k] = v; } if (v->type == xplm_Nav_DME && d < bd) { bd = d; dme[k] = v; } if (v->type == xplm_Nav_VOR && d < bv) { bv = d; vor[k] = v; } }
        }
        if (loc[k]) { double n = rad(lat - loc[k]->dlat) * EARTH, e = rad(lon - loc[k]->dlon) * EARTH * cl, brg = deg(atan2(-e, -n)), a = remainder(brg - fmod((double)loc[k]->hdg, 360), 360); lh = fabs(a) < 35 && hypot(n, e) < 46000; hd = limit(a / 1.25, -2.5, 2.5) ; if (lh) got = loc[k]; }
        if (gs[k] && lh) { double n = rad(lat - gs[k]->dlat) * EARTH, e = rad(lon - gs[k]->dlon) * EARTH * cl, d = hypot(n, e), g = floor((double)gs[k]->hdg / 1000) / 100, a = deg(atan2(b.h - (double)gs[k]->h, d)); lv = d < 25000 && a > 0.4 && a < 7; vd = limit((a - g) / 0.35, -2.5, 2.5); }
        if (!got && vor[k]) { double course = GN(k ? "sim/cockpit2/radios/actuators/nav2_obs_deg_mag_pilot" : "sim/cockpit2/radios/actuators/nav1_obs_deg_mag_pilot", 0), a; got = vor[k]; type = 4; to = turn360(deg(atan2(rad(got->dlon - lon) * cl, rad(got->dlat - lat))) - var); a = remainder(to - course, 360); RADIO(k, "flag_from_to_pilot", fabs(a) < 90 ? 1 : 2); hd = limit((fabs(a) < 90 ? a : -remainder(a - 180, 360)) / 5, -2.5, 2.5); lh = true; }
        else { RADIO(k, "flag_from_to_pilot", got ? 1 : 0); if (got) { type = lv ? 40 : 8; to = turn360(deg(atan2(rad(got->dlon - lon) * cl, rad(got->dlat - lat))) - var); } }
        put_text(k ? "sim/cockpit2/radios/indicators/nav2_nav_id" : "sim/cockpit2/radios/indicators/nav1_nav_id", got ? got->id : ""); RADIO(k, "type", type); PN("sim/cockpit2/radios/indicators/nav_type", k, type); RADIO(k, "bearing_deg_mag", got ? to : 90); RADIO(k, "relative_bearing_deg", got ? turn360(to - turn360(deg(b.psi) - var)) : 90);
        RADIO(k, "hdef_dots_pilot", hd); RADIO(k, "hdef_dots_copilot", hd); RADIO(k, "vdef_dots_pilot", vd); RADIO(k, "vdef_dots_copilot", vd); RADIO(k, "display_horizontal", lh); RADIO(k, "display_vertical", lv); RADIO(k, "flag_glideslope", !lv);
        { const Nav *d = dme[k] ? dme[k] : NULL; RADIO(k, "has_dme", d != NULL); RADIO(k, "dme_distance_nm", d ? hypot(d->dlat - lat, remainder(d->dlon - lon, 360) * cl) * 60 : 0); }
    }
#undef RADIO
}
static void both(const char *stem, const char *const *who, int n, double v) { int i; char t[160]; for (i = 0; i < n; ++i) { Ref *r; snprintf(t, sizeof t, "%s%s", stem, who[i]); r = ref_find(t); if (r) ref_put(r, -1, v); } }
static void publish(double dt)
{
    static const char *const three[] = {"pilot", "copilot", "stby"}; double x, y, z, la[3], q[4], vx, vy, vz, var = world_variation(lat, lon), palt, hdg = turn360(deg(b.psi)), trk = b.gs > 1 ? turn360(b.trk) : hdg, vs = -b.vd; int i;
    double e[3], n[3], u[3], E[3], N[3], U[3], v[3];
    if (hypot(lat - ref_lat, (lon - ref_lon) * cos(rad(lat))) > 1.0) { ref_lat = floor(lat) + 0.5; ref_lon = floor(lon) + 0.5; plug_tell(-1, XPLM_MSG_SCENERY_LOADED, NULL); }
    P("sim/flightmodel/position/lat_ref", ref_lat); P("sim/flightmodel/position/lon_ref", ref_lon);
    world_to_local(lat, lon, b.h, &x, &y, &z); P("sim/flightmodel/position/local_x", x); P("sim/flightmodel/position/local_y", y); P("sim/flightmodel/position/local_z", z);
    P("sim/flightmodel/position/latitude", lat); P("sim/flightmodel/position/longitude", lon); P("sim/flightmodel/position/elevation", b.h);
    axes(lat, lon, e, n, u); axes(ref_lat, ref_lon, E, N, U); for (i = 0; i < 3; ++i) v[i] = b.vn * n[i] + b.ve * e[i] + vs * u[i];
    vx = dot(v, E); vy = dot(v, U); vz = -dot(v, N); P("sim/flightmodel/position/local_vx", vx); P("sim/flightmodel/position/local_vy", vy); P("sim/flightmodel/position/local_vz", vz);
    if (dt > 0) { P("sim/flightmodel/position/local_ax", (vx - last_v[0]) / dt); P("sim/flightmodel/position/local_ay", (vy - last_v[1]) / dt); P("sim/flightmodel/position/local_az", (vz - last_v[2]) / dt); } last_v[0] = vx; last_v[1] = vy; last_v[2] = vz;
    { const double own[3] = {b.psi, b.theta, b.phi}; turned(own, lat, lon, ref_lat, ref_lon, la); quaternion(la, q); } P("sim/flightmodel/position/theta", deg(la[1])); P("sim/flightmodel/position/psi", turn360(deg(la[0]))); P("sim/flightmodel/position/phi", deg(la[2])); for (i = 0; i < 4; ++i) PN("sim/flightmodel/position/q", i, q[i]);
    P("sim/flightmodel/position/true_theta", deg(b.theta)); P("sim/flightmodel/position/true_phi", deg(b.phi)); P("sim/flightmodel/position/true_psi", hdg); P("sim/flightmodel/position/mag_psi", turn360(hdg - var)); P("sim/flightmodel/position/magpsi", turn360(hdg - var)); P("sim/flightmodel/position/magnetic_variation", variation_sign * var);
    P("sim/flightmodel/position/P", deg(b.p)); P("sim/flightmodel/position/Q", deg(b.q)); P("sim/flightmodel/position/R", deg(b.r)); P("sim/flightmodel/position/Prad", b.p); P("sim/flightmodel/position/Qrad", b.q); P("sim/flightmodel/position/Rrad", b.r);
    st.agl = b.h - b.gnd - 5.0; P("sim/flightmodel/position/y_agl", fmax(0, b.h - b.gnd - 5.0)); P("sim/flightmodel/position/groundspeed", b.gs * PL_KT); P("sim/flightmodel/position/true_airspeed", b.tas * PL_KT);
    P("sim/flightmodel/position/indicated_airspeed", b.ias); P("sim/flightmodel/position/indicated_airspeed2", b.ias); P("sim/flightmodel/position/equivalent_airspeed", b.ias); P("sim/flightmodel/misc/machno", b.mach); P("sim/flightmodel/position/alpha", b.ias > 5 ? b.alpha : 0); P("sim/flightmodel/position/beta", b.ias > 5 ? -b.beta : 0); /* the nose right of the path is + in X-Plane */ P("sim/flightmodel/position/hpath", trk); P("sim/flightmodel/position/vpath", b.gs > 1 ? b.gamma : 0);
    if (dt > 0) vh_late += (vs - vh_late) * limit(dt / 0.9, 0, 1); P("sim/flightmodel/position/vh_ind", vh_late); P("sim/flightmodel/position/vh_ind_fpm", vh_late * 196.8504); P("sim/flightmodel/position/vh_ind_fpm2", vh_late * 196.8504);
    P("sim/flightmodel/forces/g_nrml", b.nz); P("sim/flightmodel/forces/g_side", b.ny); P("sim/flightmodel/forces/g_axil", -b.ax_path / PL_G); P("sim/flightmodel2/misc/gforce_normal", b.nz); P("sim/flightmodel2/misc/gforce_side", b.ny); P("sim/flightmodel2/misc/gforce_axil", -b.ax_path / PL_G); P("sim/flightmodel/forces/M_gear", b.gear_M);
    palt = (b.h - 8.3 * (air.qnh - 101325) / 100) / 0.3048; P("sim/flightmodel2/position/pressure_altitude", palt); P("sim/flightmodel2/position/y_agl", fmax(0, b.h - b.gnd - 5)); P("sim/flightmodel2/position/true_theta", deg(b.theta)); P("sim/flightmodel2/position/true_phi", deg(b.phi)); P("sim/flightmodel2/position/true_psi", hdg); P("sim/flightmodel2/position/mag_psi", turn360(hdg - var)); P("sim/flightmodel2/position/alpha", b.alpha); P("sim/flightmodel2/position/groundspeed", b.gs * PL_KT); P("sim/flightmodel2/position/true_airspeed", b.tas * PL_KT);
    both("sim/cockpit2/gauges/indicators/airspeed_kts_", three, 3, b.ias > 30 ? b.ias : 0); both("sim/cockpit2/gauges/indicators/calibrated_airspeed_kts_", three, 3, b.ias > 30 ? b.ias : 0); both("sim/cockpit2/gauges/indicators/mach_", three, 2, b.mach); both("sim/cockpit2/gauges/indicators/true_airspeed_kts_", three, 2, b.tas); both("sim/cockpit2/gauges/indicators/vvi_fpm_", three, 2, vh_late * 196.85);
    both("sim/cockpit2/gauges/indicators/radio_altimeter_height_ft_", three, 2, fmax(0, b.h - b.gnd - 5) / 0.3048); both("sim/cockpit2/gauges/indicators/AoA_", three, 2, b.ias > 5 ? b.alpha : 0); both("sim/cockpit2/gauges/indicators/pitch_electric_deg_", three, 3, deg(b.theta)); both("sim/cockpit2/gauges/indicators/roll_electric_deg_", three, 3, deg(b.phi)); both("sim/cockpit2/gauges/indicators/pitch_AHARS_deg_", three, 2, deg(b.theta)); both("sim/cockpit2/gauges/indicators/roll_AHARS_deg_", three, 2, deg(b.phi)); both("sim/cockpit2/gauges/indicators/heading_AHARS_deg_mag_", three, 2, turn360(hdg - var)); both("sim/cockpit2/gauges/indicators/heading_electric_deg_mag_", three, 2, turn360(hdg - var)); both("sim/cockpit2/gauges/indicators/ground_track_mag_", three, 2, turn360(trk - var));
    for (i = 0; i < 3; ++i) { char t[120]; double set; snprintf(t, sizeof t, "sim/cockpit2/gauges/actuators/barometer_setting_in_hg_%s", three[i]); set = get(t); snprintf(t, sizeof t, "sim/cockpit2/gauges/indicators/altitude_ft_%s", three[i]); put(t, palt + (set - 29.9213) * 925); }
    P("sim/cockpit2/gauges/indicators/ground_speed_kt", b.gs); P("sim/cockpit2/gauges/indicators/slip_deg", limit(-b.ny * 57, -15, 15)); P("sim/cockpit2/gauges/indicators/sideslip_degrees", b.ias > 5 ? -b.beta : 0); P("sim/cockpit2/gauges/indicators/ground_track_mag_pilot", turn360(trk - var));
    P("sim/flightmodel/failures/onground_any", b.on_ground); P("sim/flightmodel/failures/onground_all", b.main_gnd && b.nose_gnd); { double t = 0; for (i = 0; i < 5; ++i) { int on = b.gear_force[i] > 0; t += b.gear_force[i]; PN("sim/flightmodel2/gear/on_ground", i, on); PN("sim/flightmodel2/gear/tire_vertical_force_n_mtr", i, b.gear_force[i]); PN("sim/flightmodel2/gear/tire_vertical_deflection_mtr", i, on ? 0.25 : 0); PN("sim/flightmodel2/gear/tire_rotation_speed_rad_sec", i, on ? b.gs * PL_KT / 0.7 : 0); PN("sim/flightmodel2/gear/tire_radius_mtrs", i, 0.7); PN("sim/flightmodel/parts/tire_vrt_frc_veh", i, b.gear_force[i]); PN("sim/flightmodel/parts/tire_vrt_def_veh", i, on ? 0.25 : 0); } P("sim/flightmodel/forces/fnrml_gear", t); }
    for (i = 8; i < 10; ++i) PN("sim/flightmodel2/wing/elevator1_deg", i, -b.de); for (i = 10; i < 12; ++i) PN("sim/flightmodel2/wing/rudder1_deg", i, b.dr); for (i = 0; i < 8; ++i) PN("sim/flightmodel2/wing/aileron1_deg", i, (i % 2 ? -1 : 1) * b.da * pl_ail_ratio(&b, b.ias));
    { double T = 15 + air.dt - 0.0065 * fmin(b.h, 11000), p = air.qnh * pow(1 - 2.25577e-5 * fmin(b.h, 19000), 5.25588), w = air.kt * PL_KT; P("sim/weather/aircraft/temperature_ambient_deg_c", T); P("sim/weather/aircraft/temperature_leadingedge_deg_c", (T + 273.15) * (1 + 0.2 * b.mach * b.mach) - 273.15); P("sim/weather/aircraft/barometer_current_pas", p); P("sim/weather/aircraft/qnh_pas", air.qnh); P("sim/weather/barometer_sealevel_inhg", air.qnh / 3386.389); P("sim/weather/barometer_current_inhg", p / 3386.389); P("sim/weather/temperature_ambient_c", T); P("sim/weather/region/sealevel_pressure_pas", air.qnh); P("sim/weather/region/sealevel_temperature_c", 15 + air.dt);
      P("sim/cockpit2/temperature/outside_air_temp_degc", T); P("sim/cockpit2/temperature/outside_air_LE_temp_degc", (T + 273.15) * (1 + 0.2 * b.mach * b.mach) - 273.15); for (i = 0; i < 13; ++i) { PN("sim/weather/region/wind_altitude_msl_m", i, 1000 * i); PN("sim/weather/region/wind_speed_msc", i, w); PN("sim/weather/region/wind_direction_degt", i, air.from); PN("sim/weather/region/turbulence", i, air.turb); } P("sim/weather/region/visibility_reported_sm", 10); P("sim/weather/aircraft/wind_now_direction_degt", air.from); P("sim/weather/aircraft/wind_now_speed_msc", w); P("sim/weather/wind_direction_degt", air.from); P("sim/weather/wind_speed_kt", air.kt); P("sim/cockpit2/gauges/indicators/wind_heading_deg_mag", turn360(air.from - var)); P("sim/cockpit2/gauges/indicators/wind_speed_kts", air.kt); P("sim/weather/aircraft/wind_now_x_msc", -sin(rad(air.from)) * w); P("sim/weather/aircraft/wind_now_z_msc", cos(rad(air.from)) * w); P("sim/weather/aircraft/visibility_reported_sm", 10); P("sim/weather/rho", 1.225 * pl_sigma(b.h)); P("sim/weather/sigma", pl_sigma(b.h)); P("sim/weather/speed_sound_ms", pl_sound(b.h)); }
    { static const char *const temps[] = {"pilot", "copilot", "stby"}; double T = 15 + air.dt - 0.0065 * fmin(b.h, 11000); both("sim/cockpit2/gauges/indicators/SAT_", temps, 3, T); both("sim/cockpit2/gauges/indicators/TAT_", temps, 3, (T + 273.15) * (1 + 0.2 * b.mach * b.mach) - 273.15); both("sim/cockpit2/gauges/indicators/AoA_", temps, 3, b.ias > 5 ? b.alpha : 0); P("sim/flightmodel2/misc/AoA_angle_degrees", b.alpha); P("sim/flightmodel/misc/h_ind", palt); }
    P("sim/cockpit2/controls/yoke_pitch_ratio", G("sim/joystick/yoke_pitch_ratio")); P("sim/cockpit2/controls/yoke_roll_ratio", G("sim/joystick/yoke_roll_ratio")); P("sim/cockpit2/controls/yoke_heading_ratio", G("sim/joystick/yoke_heading_ratio")); P("sim/flightmodel2/controls/pitch_ratio", s.fc[0]); P("sim/flightmodel2/controls/roll_ratio", s.fc[1]); P("sim/flightmodel2/controls/heading_ratio", s.fc[2]); P("sim/flightmodel2/controls/elevator_trim", G("sim/cockpit2/controls/elevator_trim")); P("sim/flightmodel2/controls/rudder_trim", G("sim/cockpit2/controls/rudder_trim"));
    for (i = 0; i < 20; ++i) { double *d = &doors[i]; *d = toward(*d, GN("sim/cockpit2/switches/door_open", i) > 0.5, dt / 6); PN("sim/cockpit2/switches/door_open_ratio", i, *d); PN("sim/flightmodel2/misc/door_open_ratio", i, *d); }
    for (i = 1; i < 5; ++i) PN("sim/flightmodel2/gear/tire_part_brake", i, s.brake); for (i = 0; i < 4; ++i) PN("sim/flightmodel/engine/POINT_thrust", i, b.fr[i] * b.thrust_max);
    /* time, sun, view */
    P("sim/time/total_running_time_sec", wall); P("sim/time/total_flight_time_sec", flight_t); P("sim/time/zulu_time_sec", fmod(clock_.zulu, 86400)); P("sim/time/local_time_sec", fmod(clock_.zulu + 3600 * round(lon / 15) + 86400, 86400)); P("sim/time/local_date_days", clock_.day); P("sim/time/is_in_replay", replay); P("sim/time/paused", paused);
    P("sim/cockpit2/clock_timer/zulu_time_hours", floor(fmod(clock_.zulu, 86400) / 3600)); P("sim/cockpit2/clock_timer/zulu_time_minutes", floor(fmod(clock_.zulu, 3600) / 60)); P("sim/cockpit2/clock_timer/zulu_time_seconds", floor(fmod(clock_.zulu, 60)));
    P("sim/graphics/scenery/sun_pitch_degrees", world_sun()); ambient_light = (float)limit((world_sun() + 6) / 20, 0.02, 1); P("sim/operation/misc/frame_rate_period", frame_dt); P("sim/graphics/view/view_type", view); st.view_outside = view != 1026 && view != 1023; P("sim/graphics/view/view_is_external", st.view_outside);
    { double c = cos(b.psi), sn = sin(b.psi), hx = G("sim/graphics/view/pilots_head_x"), hy = G("sim/graphics/view/pilots_head_y"), hz = G("sim/graphics/view/pilots_head_z"), away = st.view_outside ? 80 : 0; P("sim/graphics/view/view_x", x + hx * c - hz * sn - away * sn); P("sim/graphics/view/view_y", y + hy + away * 0.2); P("sim/graphics/view/view_z", z + hx * sn + hz * c + away * c); P("sim/graphics/view/view_heading", hdg); P("sim/graphics/view/view_pitch", deg(b.theta)); P("sim/graphics/view/view_roll", st.view_outside ? 0 : deg(b.phi)); }
    moving_note(); beams(); traffic(dt);
    st.lat = lat; st.lon = lon; st.h = b.h; st.ias = b.ias; st.gs = b.gs; st.vs_fpm = vs * 196.8504; st.pitch = deg(b.theta); st.bank = deg(b.phi); st.hdg = hdg; st.trk = trk; st.alpha = b.alpha; st.nz = b.nz; st.mach = b.mach; st.ground = b.on_ground; st.paused = paused; st.replay = replay; memcpy(st.n1, s.n1, sizeof st.n1); at_runway(&st.along, &st.across);
}
/* What stands in the aircraft file is read from there: a figure by hand hides what the next version of the file changes. */
#define LB 0.45359237
static void file_figures(void)
{
    static const struct { const char *key, *value; double unit; } t[] = {   /* a key with a stroke at its end is an array */
        {"acf/_stab_trim_up", "sim/aircraft/controls/acf_hstb_trim_up", 1}, {"acf/_stab_trim_dn", "sim/aircraft/controls/acf_hstb_trim_dn", 1}, {"acf/_elev_trim_time", "sim/aircraft/controls/acf_elev_trim_time", 1},
        {"acf/_flap_detents", "sim/aircraft/controls/acf_flap_detents", 1}, {"acf/_flap1_dn/", "sim/aircraft/controls/acf_flap_dn", 1}, {"acf/_rudd1_lf", "sim/aircraft/controls/acf_rudd_lr", 1}, {"acf/_rudd1_rt", "sim/aircraft/controls/acf_rudd_rr", 1},
        {"acf/_m_empty", "sim/aircraft/weight/acf_m_empty", LB}, {"acf/_m_max", "sim/aircraft/weight/acf_m_max", LB}, {"acf/_m_fuel_max_tot", "sim/aircraft/weight/acf_m_fuel_tot", LB}, {"acf/_tank_rat/", "sim/aircraft/overflow/acf_tank_rat", 1},
        {"acf/_num_engn", "sim/aircraft/engine/acf_num_engines", 1}, {"acf/_num_batteries", "sim/aircraft/electrical/num_batteries", 1}, {"acf/_num_generators", "sim/aircraft/electrical/num_generators", 1}, {"acf/_battery_watt_hr_max", "sim/aircraft/electrical/battery_watt_hr_max", 1},
        {"acf/_red_hi_EGT", "sim/aircraft/limits/red_hi_EGT", 1}, {"acf/_red_hi_N1", "sim/aircraft/limits/red_hi_N1", 1}, {"acf/_red_hi_N2", "sim/aircraft/limits/red_hi_N2", 1}, {"acf/_oilT_is_C", "sim/aircraft/engine/acf_oilT_is_C", 1},
        {"acf/_Vno_kts", "sim/aircraft/view/acf_Vno", 1}, {"acf/_Vne_kts", "sim/aircraft/view/acf_Vne", 1}, {"acf/_Mmo", "sim/aircraft/view/acf_Mmo", 1}};
    static const char *const eye[3] = {"sim/aircraft/view/acf_peX", "sim/aircraft/view/acf_peY", "sim/aircraft/view/acf_peZ"}, *const head[3] = {"sim/graphics/view/pilots_head_x", "sim/graphics/view/pilots_head_y", "sim/graphics/view/pilots_head_z"};
    char line[2048], key[96], part[32]; double v; int i, k; size_t n; FILE *f;
    snprintf(line, sizeof line, "%s%s", root, aircraft); f = fopen(line, "r"); if (!f) return;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "P _gear/%d/%31s %lf", &k, part, &v) == 3 && k >= 0 && k < 5) { if (!strcmp(part, "_gear_type")) PN("sim/aircraft/parts/acf_gear_type", k, v); else if (!strcmp(part, "_gear_x")) PN("sim/aircraft/parts/acf_gear_xnodef", k, v * 0.3048); else if (!strcmp(part, "_gear_z")) PN("sim/aircraft/parts/acf_gear_znodef", k, v * 0.3048); }
        if (sscanf(line, "P %95s %lf", key, &v) != 2) continue;
        for (i = 0; i < COUNT(t); ++i) { n = strlen(t[i].key); if (t[i].key[n - 1] != '/') { if (!strcmp(key, t[i].key)) put(t[i].value, v * t[i].unit); } else if (!strncmp(key, t[i].key, n) && isdigit((unsigned char)key[n]) && atoi(key + n) < 9) ref_put(ref_need(t[i].value), atoi(key + n), v * t[i].unit); }
        if (sscanf(key, "acf/_flap1_dn/%d", &k) == 1 && k >= 0 && k < 12) flap_at[k] = v;
        if (sscanf(key, "acf/_slat1_dn/%d", &k) == 1 && k >= 0 && k < 12) slat_at[k] = v;
        if (sscanf(key, "acf/_pe_xyz/%d", &k) == 1 && k >= 0 && k < 3) { put(eye[k], v * 0.3048); put(head[k], v * 0.3048); }
    }
    fclose(f);
}
void world_defaults(void)
{   /* cold and dark on the ground */
    int i; static const double fuel[9] = {8000, 20000, 20000, 20000, 20000, 8000, 7000, 7000, 0};
    memset(&s, 0, sizeof s); s.gear = 1; for (i = 0; i < 4; ++i) s.egt[i] = 15; paused = replay = false; tape_n = 0;
    P("sim/cockpit2/controls/gear_handle_down", 1); P("sim/flightmodel/controls/parkbrake", 1); P("sim/time/sim_speed", sim_speed); P("sim/time/sim_speed_actual", sim_speed); P("sim/cockpit2/controls/speedbrake_ratio", 0); P("sim/cockpit2/controls/flap_handle_request_ratio", 0); P("sim/cockpit2/controls/elevator_trim", 0);
    file_figures(); P("sim/flightmodel/weight/m_fixed", 50000); for (i = 0; i < 9; ++i) PN("sim/flightmodel/weight/m_fuel", i, fuel[i]);
    P("sim/aircraft/gear/acf_has_abs", 1);
    for (i = 0; i < 4; ++i) { PN("sim/cockpit/electrical/battery_charge_watt_hr", i, 2000); PN("sim/cockpit2/electrical/battery_on", i, 0); PN("sim/cockpit2/electrical/generator_on", i, 1); PN("sim/cockpit2/engine/actuators/mixture_ratio", i, 0); PN("sim/cockpit2/engine/actuators/prop_mode", i, 1); PN("sim/cockpit2/engine/actuators/throttle_ratio", i, 0); PN("sim/flightmodel/engine/ENGN_thro_use", i, 0); }
    P("sim/flightmodel2/misc/cg_offset_z_mac", 35);
    both("sim/cockpit2/gauges/actuators/barometer_setting_in_hg_", (const char *const[]){"pilot", "copilot", "stby"}, 3, 29.92); P("sim/cockpit2/hydraulics/indicators/hydraulic_fluid_ratio_1", 1); P("sim/cockpit2/hydraulics/indicators/hydraulic_fluid_ratio_2", 1); P("sim/graphics/view/gloaded_internal_cam", 1); P("sim/cockpit2/electrical/APU_starter_switch", 0); P("sim/cockpit/electrical/gpu_on", 0); P("sim/graphics/view/window_width", 1728); P("sim/graphics/view/window_height", 1080); P("sim/graphics/view/panel_render_type", 0);
    P("sim/aircraft/controls/acf_min_trim_rudd", 0.3); P("sim/aircraft/controls/acf_max_trim_rudd", 0.3); P("sim/aircraft/overflow/acf_num_tanks", 9);
    put_text("sim/aircraft/view/acf_tailnum", "F-WWDD"); put_text("sim/aircraft/view/acf_ICAO", "A388"); P("sim/aircraft/view/acf_livery_index", 0); P("sim/cockpit/radios/nav1_slope_degt", 3); P("sim/cockpit/radios/nav2_slope_degt", 3); P("sim/weather/region/runway_friction", 0); for (i = 0; i < 5; ++i) { PN("sim/flightmodel/parts/tire_x_no_deflection", i, GN("sim/aircraft/parts/acf_gear_xnodef", i)); PN("sim/flightmodel/parts/tire_y_no_deflection", i, -5.3); PN("sim/flightmodel/parts/tire_z_no_deflection", i, GN("sim/aircraft/parts/acf_gear_znodef", i) - 113 * 0.3048); }
    for (i = 0; i < 4; ++i) PN("sim/cockpit2/engine/actuators/fadec_on", i, 1); P("sim/aircraft/specialcontrols/acf_autosbrkEQ", 1); P("sim/time/zulu_date_days", clock_.day); P("sim/cockpit2/EFIS/map_range", 3); P("sim/cockpit2/EFIS/map_range_nm", 40); P("sim/cockpit2/EFIS/map_range_nm_copilot", 40); P("sim/cockpit2/electrical/inverter_on", 1);
    memset(doors, 0, sizeof doors); for (i = 0; i < 20; ++i) PN("sim/cockpit2/switches/door_open", i, 0); for (i = 0; i < 10; ++i) PN("sim/flightmodel2/gear/is_chocked", i, 0); for (i = 0; i < 9; ++i) PN("sim/cockpit2/fuel/fuel_tank_pump_on", i, 0);
    { static const char *const volumes[] = {"master", "exterior", "interior", "radio", "enviro", "ui", "engine", "ground", "weather", "warning"}; char n[96]; for (i = 0; i < COUNT(volumes); ++i) { snprintf(n, sizeof n, "sim/operation/sound/%s_volume_ratio", volumes[i]); put(n, 1); } }
    for (i = 0; i < 4; ++i) PN("sim/cockpit2/hydraulics/actuators/engine_pump", i, 1); P("sim/cockpit2/switches/avionics_power_on", 1); P("sim/cockpit2/radios/actuators/gps_power", 1); P("sim/cockpit2/radios/actuators/gps2_power", 1); P("sim/cockpit2/oxygen/actuators/o2_valve_on", 0);
    P("sim/cockpit2/switches/beacon_on", 0); P("sim/cockpit2/switches/strobe_lights_on", 0); P("sim/cockpit2/switches/navigation_lights_on", 0); P("sim/cockpit2/radios/actuators/nav1_frequency_hz", 11000); P("sim/cockpit2/radios/actuators/nav2_frequency_hz", 11000); P("sim/cockpit2/radios/actuators/com1_frequency_hz_833", 121500); P("sim/cockpit2/radios/actuators/com2_frequency_hz_833", 121500); P("sim/cockpit2/radios/actuators/transponder_code", 2000);
}
void world_step(double dt)
{
    if (!tape) { tape = malloc(TAPE * sizeof *tape); memset(tape, 1, TAPE * sizeof *tape); }   /* all of it at once: it must not look like growth */
    P("sim/time/sim_speed_actual", paused ? 0 : sim_speed);
    if (paused) { controls(0); publish(0); return; }
    if (replay) { if (tape_at >= tape_n) world_replay_end(); else { tape_show(&tape[tape_at++ % TAPE]); publish(dt); return; } }
    dt *= sim_speed; flight_t += dt; clock_.zulu += dt; sim_time += dt;
    moving_take(); turning_take(); controls(dt); engines(dt); turning_note(); electrics(dt); house(dt);
    if (st.crashed) { if ((s.crash_wait -= dt) <= 0) { world_defaults(); world_stand(60, 0); plug_tell(-1, XPLM_MSG_AIRPORT_LOADED, NULL); } }
    else fly(dt);
    publish(dt); tape_take(&tape[tape_n++ % TAPE]);
}
void world_after(void) { P("sim/operation/misc/frame_rate_period", frame_dt); }
void world_traffic(int n)
{
    int i; others = (int)limit(n, 0, COUNT(other));
    for (i = 0; i < others; ++i) {
        double far = 12000 + 2500 * i, dir = st.hdg + (i ? 360.0 * i / others : 0), a = rad(dir);
        other[i].lat = lat + deg(far * cos(a) / EARTH); other[i].lon = lon + deg(far * sin(a) / (EARTH * cos(rad(lat)))); other[i].h = fmax(here.elev, b.h + (i ? (i % 5 - 2) * 350 : 30));
        other[i].trk = turn360(dir + (i ? 100 : 180)); other[i].gs = 110 + 8 * i; other[i].vs = i % 3 == 2 ? -5 : i % 3 == 1 ? 4 : 0;
    }
}
void world_quiet(FILE *f) { int i; for (i = 0; i < ref_count; ++i) if (refs[i].sim && refs[i].reads && !refs[i].given && !refs[i].writes) fprintf(f, "%s %ld\n", refs[i].name, refs[i].reads); }
