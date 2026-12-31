/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_situation_start.h: the text for XPLMInitFlight, X-Plane 12.4 (developer.x-plane.com, "Flight Initialization API"):
 * a flight with the aircraft that is loaded, at the saved place, with the saved weights, time and weather. No X-Plane in here.
 * Numbers are written without printf's %f: a computer with a decimal comma would spoil the JSON. */
#ifndef A380X_SITUATION_START_H
#define A380X_SITUATION_START_H
#include "a380x_situation_file.h"
#include "a380x_situation_place.h"

enum { SIT_START_ROOM = 9000 };
/* What X-Plane can refuse is left out at the next try (sit_start_next), so one key it does not know costs only that part:
 * fuel, weights and failures are written once more by the load itself, the time is compared and corrected. */
typedef struct {
    int livery, weather, extras;      /* 1: with the paint of now, the weather set by hand, weights + time + failures */
} SitStartWith;
typedef struct {
    const char *aircraft, *livery;    /* sim/aircraft/view/acf_relative_path, acf_livery_path: those of now */
    int on_ground;
    double lat, lon, elev;
    const SitMotion *place;
    const unsigned char *values;      /* the section VALUES of the file */
    size_t n;
} SitStart;

typedef struct { char *p; size_t size, i; int bad; } SitJson;
static inline void sj(SitJson *j, const char *t)
{
    size_t n = strlen(t);
    if (j->bad || n >= j->size - j->i) { j->bad = 1; return; }
    memcpy(j->p + j->i, t, n + 1);
    j->i += n;
}
static inline void sj_key(SitJson *j, const char *key)
{
    char c = j->i ? j->p[j->i - 1] : '{';
    if (c != '{' && c != '[') sj(j, ",");
    if (key) { sj(j, "\""); sj(j, key); sj(j, "\":"); }
}
static inline void sj_open(SitJson *j, const char *key, const char *c) { sj_key(j, key); sj(j, c); }
static inline void sj_num(SitJson *j, const char *key, double v)
{
    char t[48];
    long long i = isfinite(v) && fabs(v) < 1e9 ? llround(fabs(v) * 1e9) : 0;
    snprintf(t, sizeof t, "%s%lld.%09lld", v < 0 && i ? "-" : "", i / 1000000000LL, i % 1000000000LL);
    sj_key(j, key); sj(j, t);
}
static inline void sj_int(SitJson *j, const char *key, int v) { char t[16]; snprintf(t, sizeof t, "%d", v); sj_key(j, key); sj(j, t); }
static inline void sj_text(SitJson *j, const char *key, const char *t)
{
    char c[3] = "\\";
    sj_open(j, key, "\"");
    for (; *t; ++t) if ((unsigned char)*t >= 32) {
        c[1] = *t; c[2] = 0;
        sj(j, *t == '"' || *t == '\\' ? c : c + 1);
    }
    sj(j, "\"");
}
static inline double sit_start_f(const SitStart *s, const char *name, int k)   /* one number of a saved value; 0: not there */
{
    SitNamed v;
    return sit_value_find(s->values, s->n, name, &v) ? sit_value_num(&v, (uint32_t)k, 0.0) : 0.0;
}
static inline int sit_start_i(const SitStart *s, const char *name, int k, int fallback)
{
    SitNamed v;
    return sit_value_find(s->values, s->n, name, &v) ? (int)lround(fmax(-1e9, fmin(1e9, sit_value_num(&v, (uint32_t)k, fallback)))) : fallback;
}
static inline double sj_ratio(double v) { return fmin(1.0, fmax(0.0, v)); }

#define SIT_WX "sim/weather/region/"
/* 1: the pilot had set the weather by hand (weather_source: 0 preset, 1 real, 2 control pad, 3 plugin) */
static inline int sit_start_own_weather(const SitStart *s)
{
    SitNamed v;
    return lround(sit_value_d(s->values, s->n, "weather/source", 1)) != 1 && sit_value_find(s->values, s->n, SIT_WX "visibility_reported_sm", &v);
}
static inline void sj_clouds(SitJson *j, const SitStart *s)
{
    static const char *const cloud[] = {"cirrus", "stratus", "cumulus", "cumulunimbus"};   /* spelled as X-Plane does */
    int i, k;
    sj_open(j, "clouds", "[");
    for (i = 0; i < 3; ++i) {
        double cover = sit_start_f(s, SIT_WX "cloud_coverage_percent", i);
        double base = sit_start_f(s, SIT_WX "cloud_base_msl_m", i), top = sit_start_f(s, SIT_WX "cloud_tops_msl_m", i);
        if (cover <= 0.01 || top <= base) continue;
        k = (int)lround(sit_start_f(s, SIT_WX "cloud_type", i));
        sj_open(j, NULL, "{");
        sj_text(j, "type", cloud[k < 0 ? 0 : k > 3 ? 3 : k]);
        sj_num(j, "cover_ratio", sj_ratio(cover));
        sj_num(j, "bases_in_feet_msl", 3.28084 * base);
        sj_num(j, "tops_in_feet_msl", 3.28084 * top);
        sj(j, "}");
    }
    sj(j, "]");
}
static inline void sj_winds(SitJson *j, const SitStart *s)
{
    double low = -1.0;
    int i;
    sj_open(j, "wind", "[");
    for (i = 0; i < 13; ++i) {
        double h = sit_start_f(s, SIT_WX "wind_altitude_msl_m", i);
        if (h <= low) break;                                     /* layers that are not used repeat the last height */
        low = h;
        sj_open(j, NULL, "{");
        sj_num(j, "altitude_in_feet_msl", 3.28084 * h);
        sj_num(j, "speed_in_knots", 1.943844 * sit_start_f(s, SIT_WX "wind_speed_msc", i));
        sj_num(j, "direction_in_degrees_true", sit_start_f(s, SIT_WX "wind_direction_degt", i));
        sj_num(j, "gust_increase_in_knots", 1.943844 * sit_start_f(s, SIT_WX "shear_speed_msc", i));
        sj_num(j, "shear_in_degrees", sit_start_f(s, SIT_WX "shear_direction_degt", i));
        sj_num(j, "turbulence_ratio", sj_ratio(0.1 * sit_start_f(s, SIT_WX "turbulence", i)));
        sj(j, "}");
    }
    sj(j, "]");
}
static inline void sj_weather(SitJson *j, const SitStart *s)
{
    static const char *const ground[] = {
        "dry", "lightly_wet", "medium_wet", "very_wet", "lightly_puddly", "medium_puddly", "very_puddly", "lightly_snowy",
        "medium_snowy", "very_snowy", "lightly_icy", "medium_icy", "very_icy", "lightly_snowy_and_icy", "medium_snowy_and_icy",
        "very_snowy_and_icy"};                                   /* in the order of runway_friction 0..15 */
    static const char *const change[] = {
        "rapidly_improving", "improving", "gradually_improving", "static", "gradually_deteriorating", "deteriorating",
        "rapidly_deteriorating"};
    int k;
    sj_open(j, "weather", "{");
    sj_open(j, "definition", "{");
    sj_num(j, "latitude_in_degrees", s->lat);
    sj_num(j, "longitude_in_degrees", s->lon);
    sj_num(j, "elevation_in_meters", 0.0);                       /* temperature and pressure are those of sea level */
    sj_num(j, "visibility_in_kilometers", 1.609344 * sit_start_f(s, SIT_WX "visibility_reported_sm", 0));
    sj_num(j, "temperature_in_degrees_celsius", sit_start_f(s, SIT_WX "sealevel_temperature_c", 0));
    sj_num(j, "altimeter_setting_in_hpa", 0.01 * sit_start_f(s, SIT_WX "sealevel_pressure_pas", 0));
    sj_num(j, "precipitation_ratio", sj_ratio(sit_start_f(s, SIT_WX "rain_percent", 0)));
    sj_clouds(j, s);
    sj_winds(j, s);
    sj(j, "}");
    sj_num(j, "vertical_speed_in_thermal_in_feet_per_minute", 196.8504 * sit_start_f(s, SIT_WX "thermal_rate_ms", 0));
    sj_num(j, "wave_height_in_meters", sit_start_f(s, SIT_WX "wave_amplitude", 0));
    sj_num(j, "wave_direction_in_degrees", sit_start_f(s, SIT_WX "wave_dir", 0));
    k = (int)lround(sit_start_f(s, SIT_WX "runway_friction", 0));
    sj_text(j, "terrain_state", ground[k < 0 ? 0 : k > 15 ? 15 : k]);
    sj_num(j, "variation_across_region_percentage", 100.0 * sj_ratio(sit_start_f(s, SIT_WX "variability_pct", 0)));
    k = sit_start_i(s, SIT_WX "change_mode", 0, 3);
    sj_text(j, "evolution_over_time_enum", change[k < 0 || k > 6 ? 3 : k]);
    sj(j, "}");
}
static inline void sj_aircraft(SitJson *j, const SitStart *s, int with_livery)
{
    char paint[256];
    const char *e = strstr(s->livery, "liveries/");              /* ".../liveries/<name>/" */
    size_t n;
    sj_open(j, "aircraft", "{");
    sj_text(j, "path", s->aircraft);
    if (with_livery && e) {
        snprintf(paint, sizeof paint, "%s", e + 9);
        n = strlen(paint);
        if (n && paint[n - 1] == '/') paint[--n] = 0;
        if (n && !strchr(paint, '/')) sj_text(j, "livery", paint);
    }
    sj(j, "}");
}
static inline void sj_weights(SitJson *j, const SitStart *s)
{
    SitNamed v;
    int i;
    if (!sit_value_find(s->values, s->n, "sim/flightmodel/weight/m_stations", &v) || v.count < 9 ||
        !sit_value_find(s->values, s->n, "sim/flightmodel/weight/m_fuel", &v) || v.count < 9) return;
    sj_open(j, "weight", "{");
    sj_open(j, "payload_weight_in_kilograms", "[");
    for (i = 0; i < 9; ++i) sj_num(j, NULL, fmax(0.0, sit_start_f(s, "sim/flightmodel/weight/m_stations", i)));
    sj(j, "]");
    sj_open(j, "fueltank_weight_in_kilograms", "[");
    for (i = 0; i < 9; ++i) sj_num(j, NULL, fmax(0.0, sit_start_f(s, "sim/flightmodel/weight/m_fuel", i)));
    sj(j, "]}");
}
/* 1: the text is complete */
static inline int sit_start_text(char *out, size_t size, const SitStart *s, const SitStartWith *w)
{
    SitJson j;
    int i, running = 0;
    memset(&j, 0, sizeof j);
    j.p = out; j.size = size;
    for (i = 0; i < 4; ++i) running |= sit_start_i(s, "sim/flightmodel/engine/ENGN_running", i, 0) != 0;
    sj(&j, "{");
    sj_aircraft(&j, s, w->livery);
    sj_open(&j, s->on_ground ? "lle_ground_start" : "lle_air_start", "{");
    sj_num(&j, "latitude", s->lat);
    sj_num(&j, "longitude", s->lon);
    if (!s->on_ground) {
        sj_num(&j, "elevation_in_meters", s->elev);
        sj_num(&j, "speed_in_meters_per_second", sqrt(sit_dot(s->place->air, s->place->air)));
        sj_num(&j, "pitch_in_degrees", s->place->theta);
    }
    sj_num(&j, "heading_true", s->place->psi);
    sj(&j, "}");
    if (w->extras) sj_weights(&j, s);
    sj_open(&j, "engine_status", "{");
    sj_open(&j, "all_engines", "{");
    sj_key(&j, "running");
    sj(&j, running ? "true}}" : "false}}");
    if (w->extras) {
        sj_open(&j, "failures", "{");
        sj_key(&j, "fix_everything");
        sj(&j, "true}");
        sj_open(&j, "gmt_time", "{");
        sj_int(&j, "day_of_year", (int)lround(sit_value_d(s->values, s->n, "time/day", 0)));
        sj_num(&j, "time_in_24_hours", sit_value_d(s->values, s->n, "time/second", 43200) / 3600.0);
        sj(&j, "}");
    }
    if (w->weather && sit_start_own_weather(s)) sj_weather(&j, s); else sj_text(&j, "weather", "use_real_weather");
    sj(&j, "}");
    return !j.bad;
}
/* After X-Plane's refusal (XPLMPlanes.h: 1 invalid, 2 aircraft, 3 livery, 4 airport ...): 1: try again with less */
static inline int sit_start_next(SitStartWith *w, const SitStart *s, int answer)
{
    if (answer == 3 && w->livery) { w->livery = 0; return 1; }
    if (answer != 1) return 0;
    if (w->weather && sit_start_own_weather(s)) { w->weather = 0; return 1; }
    if (w->extras) { w->extras = 0; return 1; }
    if (w->livery) { w->livery = 0; return 1; }
    return 0;
}
#endif
