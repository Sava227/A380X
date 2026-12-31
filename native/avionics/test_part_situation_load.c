/* SPDX-License-Identifier: GPL-3.0-or-later
 * The order of a load, when an automatic file is due, the text for X-Plane's start and the motion of the aircraft in other local
 * axes and another wind (docs/SITUATIONS.md). */
#include "a380x_situation_load.h"
#include "a380x_situation_start.h"
#include <locale.h>
static int bad;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); ++bad; } } while (0)

/* ---- the order; everything by time: when the start reports, when the scenery is there, power, engines, airspeed ---- */
typedef struct { double start_s, here_s, scenery_s, power_s, engines_s, ias_s, pause_from, pause_to, again_s, leave_s; } Times;
static const Times quick = {0.5, 1, 4, 8, 12, 0, 999, 999, 999, 999};
typedef struct { double took; int seen, uses, holds; } Run;
static Run load(SitLoad *l, int moving, int cockpit, Times w)
{
    Run r = {-1, 0, 0, 0};
    SitLoadIn in;
    double now = 0, let_go = -1, used = -1;
    int o, spawned = 0, again = 0;
    sit_load_begin(l, moving, cockpit);
    for (; now < 400; now += 0.05) {
        memset(&in, 0, sizeof in);
        in.dt = 0.05;
        in.again = (!spawned && now >= w.start_s) || (!again && now >= w.again_s);
        if (now >= w.start_s) spawned = 1;
        if (now >= w.again_s) again = 1;
        in.here = now >= w.here_s && now < w.leave_s; in.scenery_busy = now < w.scenery_s;
        in.paused = now >= w.pause_from && now < w.pause_to;
        in.power = now > w.power_s; in.engines = now > w.engines_s; in.surfaces = in.map = 1; in.ias_error_kt = now > w.ias_s ? 2 : -240;
        o = sit_load_step(l, &in);
        r.seen |= o;
        if (o & SIT_DO_START) { CHECK(!r.uses && o == SIT_DO_START); sit_load_started(l, 1); continue; }
        if (o & SIT_DO_GIVE_UP) { CHECK(o == SIT_DO_GIVE_UP && l->phase == SIT_IDLE && !sit_load_step(l, &in)); r.took = now; return r; }
        CHECK(o & SIT_DO_GUARD);                                        /* guarded in every frame to the last */
        if (o & SIT_DO_HOLD) { ++r.holds; CHECK(moving && !cockpit && in.here); }
        if (moving && !cockpit && in.here && used >= 0 && l->phase == SIT_SETTLE) CHECK(o & SIT_DO_HOLD);   /* never loose before it is let go */
        if (o & SIT_DO_USE) { CHECK(cockpit || in.here); used = now; let_go = -1; ++r.uses; }
        if (o & SIT_DO_LET_GO) { CHECK(used >= 0); let_go = now; }
        if (o & SIT_DO_USE_AGAIN) { CHECK(used >= 0 && (cockpit || !moving || let_go >= 0)); ++r.uses; }
        if (o & SIT_DO_END) { CHECK(o & SIT_DO_USE_AGAIN && l->phase == SIT_IDLE && !sit_load_step(l, &in)); r.took = now; return r; }
    }
    return r;
}
static void order(void)
{
    SitLoad l;
    SitLoadIn in;
    Times t = quick;
    Run r = load(&l, 1, 0, t);
    CHECK(r.took > 12 && r.took < 12.5 && r.uses == 2 && !l.late && !l.why && !(r.seen & SIT_DO_SPOOL) && r.seen & SIT_DO_RUN);
    t.power_s = 5; t.engines_s = 0; t.ias_s = 999;
    r = load(&l, 0, 0, t); CHECK(r.took > 7 && r.took < 7.5 && r.uses == 2 && !r.holds);           /* on the ground: 3 s at least, the wheels hold it */
    r = load(&l, 1, 1, t); CHECK(r.took < 0.3 && r.uses == 2 && !r.holds && r.seen & SIT_DO_CLOSE && !(r.seen & (SIT_DO_START | SIT_DO_LET_GO | SIT_DO_RUN)));
    t = quick; t.power_s = t.engines_s = t.ias_s = 999;
    /* nothing comes up: 40 s and 2 s for the airspeed */
    r = load(&l, 1, 0, t); CHECK(r.took > 46 && r.took < 46.6 && l.late && r.seen & SIT_DO_SPOOL && r.uses == 2);
    t = quick; t.scenery_s = 999; t.power_s = t.engines_s = 0;
    r = load(&l, 1, 0, t); CHECK(r.took > 63 && r.took < 64.2 && r.uses == 2);                     /* the scenery never reports */
    t = quick; t.pause_from = 9; t.pause_to = 109;
    r = load(&l, 1, 0, t); CHECK(r.took > 109 && r.took < 113 && r.uses == 2 && !l.late);          /* paused: it waits */
    /* X-Plane behaves differently: every way ends by itself, and the file was not used at a wrong place */
    t = quick; t.here_s = 999;
    r = load(&l, 1, 0, t); CHECK(l.why == SIT_NOT_THERE && !r.uses && !r.holds && r.took < 22);    /* started somewhere else */
    t.start_s = 999;
    r = load(&l, 1, 0, t); CHECK(l.why == SIT_NOT_THERE && !r.uses && !r.holds && r.took < 61);    /* "it begins", and then nothing */
    t = quick; t.start_s = 999; t.here_s = 0; t.scenery_s = 0;
    r = load(&l, 1, 0, t); CHECK(r.uses == 2 && r.took > 60);                                      /* no message, but the aircraft is there */
    t = quick; t.leave_s = 6;
    r = load(&l, 1, 0, t); CHECK(l.why == SIT_OTHER_FLIGHT && r.uses == 1 && r.took < 8.2);        /* the pilot begins another flight */
    t = quick; t.leave_s = 6; t.again_s = 6; t.pause_from = 7; t.pause_to = 107;
    r = load(&l, 1, 0, t); CHECK(l.why == SIT_OTHER_FLIGHT && r.uses == 1 && r.took < 8.2);        /* ... and pauses it: known all the same */
    t = quick; t.again_s = 7;
    r = load(&l, 1, 0, t); CHECK(!l.why && r.uses == 3 && r.took < 13);                            /* X-Plane begins it twice: used at the new one as well */
    sit_load_begin(&l, 1, 0); memset(&in, 0, sizeof in);
    CHECK(sit_load_step(&l, &in) == SIT_DO_START); sit_load_started(&l, 0); CHECK(!sit_load_step(&l, &in));   /* refused: over at once */
    /* the start has loaded the plugin again: it goes on where it was */
    sit_load_resume(&l, 1); in.dt = 0.05; in.here = in.power = in.surfaces = in.engines = in.map = 1;
    { int i, seen = 0; for (i = 0; i < 200 && l.phase != SIT_IDLE; ++i) seen |= sit_load_step(&l, &in);
      CHECK(seen & SIT_DO_END && !(seen & SIT_DO_START) && i < 90); }
    /* again and again: it is given up */
    sit_load_begin(&l, 1, 0); in.again = 1;
    { int i, seen = 0;
      for (i = 0; i < 20000 && (l.phase != SIT_IDLE || !i); ++i) { int o = sit_load_step(&l, &in); if (o & SIT_DO_START) sit_load_started(&l, 1); seen |= o; }
      CHECK(seen & SIT_DO_GIVE_UP && l.why == SIT_TOO_LONG && i < 3700); }
}
/* The pilot, X-Plane and other plugins do anything at any moment: pauses, replays, other flights, things that come up and are lost again. */
static void anything(void)
{
    enum { ALWAYS = SIT_DO_HOLD | SIT_DO_USE | SIT_DO_SPOOL | SIT_DO_LET_GO | SIT_DO_USE_AGAIN, NO_PAUSE = SIT_DO_SPOOL | SIT_DO_LET_GO | SIT_DO_USE_AGAIN };
    int k, i, o, held, used, gone, ends = 0, over = 0;
    double t;
    srand(11);
    for (k = 0; k < 4000; ++k) {
        const int moving = rand() % 4 != 0, cockpit = !(rand() % 9);
        SitLoad l;
        SitLoadIn in;
        int *const say[] = {&in.paused, &in.replay, &in.here, &in.here, &in.here, &in.scenery_busy, &in.power, &in.surfaces, &in.engines, &in.map};
        memset(&in, 0, sizeof in); in.dt = 0.05; in.here = in.map = in.surfaces = 1;
        sit_load_begin(&l, moving, cockpit);
        for (i = held = used = gone = 0, t = 0.0; l.phase != SIT_IDLE && i < 100000; ++i) {
            if (!(rand() % 60)) { int *const v = say[rand() % 10]; *v = v == &in.here ? rand() % 9 != 0 : !*v; }
            in.again = i == 5 || !(rand() % 2000); in.ias_error_kt = rand() % 3 ? 0 : 200;
            o = sit_load_step(&l, &in);
            if (o & SIT_DO_START) { sit_load_started(&l, 1); continue; }
            if (!in.paused && !in.replay) t += in.dt;
            held = (o & SIT_DO_HOLD) != 0;                              /* as sit_load_frame does it */
            CHECK(!held || (moving && !cockpit && in.here && !in.replay && !(o & SIT_DO_LET_GO)));
            CHECK(!(o & ALWAYS) || (!in.replay && (in.here || cockpit)));
            CHECK(!(o & NO_PAUSE) || !in.paused || cockpit);
            if (o & SIT_DO_USE) { used = 1; gone = 0; }
            if (o & SIT_DO_LET_GO) { CHECK(used && moving); gone = 1; }
            if (o & SIT_DO_USE_AGAIN) { CHECK(used && (gone || !moving || cockpit)); ++ends; }
        }
        CHECK(l.phase == SIT_IDLE && !held && t <= SIT_LOAD_MAX_S + 1.0);
        over += l.why != 0;
        if (bad > 9) return;
    }
    CHECK(ends > 1000 && over > 1000 && ends + over == k);                                         /* both ways out, often */
}
static void automatic(void)
{
    SitAuto a = {0};
    int i, n = 0, ground = 0;
    for (i = 0; i < 3600; ++i) n += sit_auto_due(&a, 1, 5, 1, 35000, 450, 1) == SIT_AUTO_FLIGHT;
    CHECK(n == 12);
    for (i = 0; i < 3600; ++i) CHECK(!sit_auto_due(&a, 1, 5, 0, 0, 0, 0));                      /* at the gate, FMS empty: nothing */
    for (i = 0; i < 3600; ++i) ground += sit_auto_due(&a, 1, 5, 0, 0, 5, 1) == SIT_AUTO_GROUND;
    CHECK(ground == 12);
    for (i = 0; i < 600; ++i) CHECK(!sit_auto_due(&a, 1, 5, 0, 0, 140, 1) && !sit_auto_due(&a, 0, 5, 1, 200, 160, 1));   /* the roll, just airborne */
    CHECK(sit_auto_due(&a, 1, 5, 1, 600, 180, 1) == SIT_AUTO_FLIGHT && !sit_auto_due(&a, 999, 0, 1, 9000, 300, 1));
    /* a time that runs backwards counts as none */
    CHECK(sit_auto_due(&a, 0, 5, 1, 9000, 300, 1) == SIT_AUTO_FLIGHT && !sit_auto_due(&a, -50, 5, 1, 9000, 300, 1));
}

/* ---- the text for the start ---- */
static const char *space(const char *p) { while (*p == ' ' || *p == '\n') ++p; return p; }
static const char *value(const char *p)   /* behind one JSON value; NULL: it is none */
{
    char close;
    p = space(p);
    if (*p == '{' || *p == '[') {
        close = *p == '{' ? '}' : ']';
        for (p = space(p + 1); *p != close;) {
            if (close == '}') { if (*p != '"' || !(p = value(p)) || *(p = space(p)) != ':') return NULL; ++p; }
            if (!(p = value(p))) return NULL;
            p = space(p);
            if (*p == ',') { p = space(p + 1); if (*p == close) return NULL; } else if (*p != close) return NULL;
        }
        return p + 1;
    }
    if (*p == '"') { for (++p; *p && *p != '"'; ++p) { if ((unsigned char)*p < 32) return NULL; if (*p == '\\' && !*++p) return NULL; } return *p ? p + 1 : NULL; }
    if (!strncmp(p, "true", 4)) return p + 4;
    if (!strncmp(p, "false", 5)) return p + 5;
    { const char *q = p;
      if (*q == '-') ++q;
      if (*q < '0' || *q > '9') return NULL;
      while (*q >= '0' && *q <= '9') ++q;
      if (*q == '.') { ++q; if (*q < '0' || *q > '9') return NULL; while (*q >= '0' && *q <= '9') ++q; }
      return q; }
}
static int json(const char *t) { const char *e = value(t); return e && !*space(e); }
static void start(void)
{
    static char t[SIT_START_ROOM];
    SitMotion m = {123.5, 2.25, 0.5, {-120.0, 160.0, 1.0}};
    float station[9] = {30000, 20000}, fuel[9] = {1000.5f, 2000, 3000}, cloud[3] = {0.5f, 0, 0}, base[3] = {500, 0, 0}, top[3] = {900, 0, 0}, type[3] = {2, 0, 0};
    float wind_h[13] = {100, 1000, 9000, 9000}, wind_v[13] = {5, 10, 40}, wind_d[13] = {270, 280, 300}, sm[1] = {10}, wild[9] = {NAN, INFINITY, -5};
    int32_t running[16] = {1, 1, 1, 1}, off[16] = {0};
    float also[16] = {1, 1, 1, 1};
    SitBuf b = {0}, c = {0};
    SitStart s;
    SitStartWith w = {1, 1, 1};
    sit_value_put(&b, "sim/flightmodel/weight/m_stations", 'f', 9, station); sit_value_put(&b, "sim/flightmodel/weight/m_fuel", 'f', 9, fuel);
    sit_value_put(&b, "sim/flightmodel/engine/ENGN_running", 'i', 16, running);
    sit_value_put_d(&b, "time/day", 356); sit_value_put_d(&b, "time/second", 43200 + 1800);
    memset(&s, 0, sizeof s);
    s.aircraft = "Aircraft/A380 \"new\"/A380.acf"; s.livery = "Aircraft/A380/liveries/Sky Blue/"; s.lat = -33.946111; s.lon = 151.177222; s.elev = 10058.4;
    s.place = &m; s.values = b.p; s.n = b.n;
    CHECK(setlocale(LC_ALL, "de_DE.UTF-8") && (localeconv)()->decimal_point[0] == ',');              /* a computer with a decimal comma */
    CHECK(sit_start_text(t, sizeof t, &s, &w) && json(t));
    CHECK(strstr(t, "\"path\":\"Aircraft/A380 \\\"new\\\"/A380.acf\"") && strstr(t, "\"livery\":\"Sky Blue\"")
        && strstr(t, "\"lle_air_start\":{\"latitude\":-33.946111000,\"longitude\":151.177222000"));
    CHECK(strstr(t, "\"elevation_in_meters\":10058.400000000,\"speed_in_meters_per_second\":200.002") && strstr(t, "\"pitch_in_degrees\":2.25")
        && strstr(t, "\"heading_true\":123.5"));
    CHECK(strstr(t, "\"fueltank_weight_in_kilograms\":[1000.5") && strstr(t, "\"running\":true") && strstr(t, "\"day_of_year\":356")
        && strstr(t, "\"time_in_24_hours\":12.5"));
    CHECK(strstr(t, "\"weather\":\"use_real_weather\"") && !sit_start_own_weather(&s));
    sit_value_put(&c, "sim/flightmodel/engine/ENGN_running", 'f', 16, also); s.values = c.p; s.n = c.n;   /* an X-Plane that has them in another type */
    CHECK(sit_start_text(t, sizeof t, &s, &w) && json(t) && strstr(t, "\"running\":true")); s.values = b.p; s.n = b.n; free(c.p);
    s.on_ground = 1; CHECK(sit_start_text(t, sizeof t, &s, &w) && json(t) && strstr(t, "\"lle_ground_start\"") && !strstr(t, "elevation"));
    CHECK(!sit_start_text(t, 300, &s, &w));                                                        /* no room: never half a text */
    /* what X-Plane refuses is left out at the next try, and it comes to an end */
    CHECK(sit_start_next(&w, &s, 3) && !w.livery && !sit_start_next(&w, &s, 3) && sit_start_text(t, sizeof t, &s, &w) && json(t) && !strstr(t, "Sky Blue"));
    w.livery = 1; CHECK(sit_start_next(&w, &s, 1) && !w.extras && w.livery && sit_start_text(t, sizeof t, &s, &w) && json(t) && !strstr(t, "weight")
        && !strstr(t, "gmt_time"));
    CHECK(sit_start_next(&w, &s, 1) && !w.livery && !sit_start_next(&w, &s, 1) && !sit_start_next(&w, &s, 2) && !sit_start_next(&w, &s, 4));
    /* the weather set by hand */
    b.n = 0; w.livery = w.weather = w.extras = 1;
    sit_value_put_d(&b, "weather/source", 0); sit_value_put(&b, SIT_WX "visibility_reported_sm", 'f', 1, sm);
    sit_value_put(&b, SIT_WX "cloud_coverage_percent", 'f', 3, cloud); sit_value_put(&b, SIT_WX "cloud_base_msl_m", 'f', 3, base);
    sit_value_put(&b, SIT_WX "cloud_tops_msl_m", 'f', 3, top); sit_value_put(&b, SIT_WX "cloud_type", 'f', 3, type);
    sit_value_put(&b, SIT_WX "wind_altitude_msl_m", 'f', 13, wind_h); sit_value_put(&b, SIT_WX "wind_speed_msc", 'f', 13, wind_v);
    sit_value_put(&b, SIT_WX "wind_direction_degt", 'f', 13, wind_d);
    sit_value_put(&b, "sim/flightmodel/weight/m_stations", 'f', 9, wild); sit_value_put(&b, "sim/flightmodel/weight/m_fuel", 'f', 9, wild);
    sit_value_put(&b, "sim/flightmodel/engine/ENGN_running", 'i', 16, off);
    s.values = b.p; s.n = b.n;
    CHECK(sit_start_own_weather(&s) && sit_start_text(t, sizeof t, &s, &w) && json(t) && strstr(t, "\"type\":\"cumulus\"") && strstr(t, "\"running\":false"));
    CHECK(strstr(t, "\"payload_weight_in_kilograms\":[0.000000000,0.000000000,0.000000000,"));     /* no number that is none, nothing negative */
    /* layers that are not used repeat the last */
    { const char *p = strstr(t, "\"wind\":["); int n = 0; for (; p && (p = strstr(p, "speed_in_knots")) != NULL; ++p) ++n; CHECK(n == 3); }
    CHECK(sit_start_next(&w, &s, 1) && !w.weather && sit_start_text(t, sizeof t, &s, &w) && json(t) && strstr(t, "use_real_weather"));
    setlocale(LC_ALL, "C");
    free(b.p);
}

/* ---- the motion: a new flight has other local axes and another wind; seen from the earth and through the air nothing changes ---- */
static double la0, lo0;
static void earth(double la, double lo, double h, double o[3])
{
    const double r = 6371000.0 + h;
    o[0] = r * cos(la * SIT_RAD) * cos(lo * SIT_RAD); o[1] = r * cos(la * SIT_RAD) * sin(lo * SIT_RAD); o[2] = r * sin(la * SIT_RAD);
}
static void to_local(double la, double lo, double h, double *x, double *y, double *z)
{
    const double sa = sin(la0 * SIT_RAD), ca = cos(la0 * SIT_RAD), so = sin(lo0 * SIT_RAD), co = cos(lo0 * SIT_RAD);
    double p[3], o[3], d[3];
    int i;
    earth(la, lo, h, p); earth(la0, lo0, 0, o);
    for (i = 0; i < 3; ++i) d[i] = p[i] - o[i];
    *x = -so * d[0] + co * d[1]; *y = ca * co * d[0] + ca * so * d[1] + sa * d[2]; *z = sa * co * d[0] + sa * so * d[1] - ca * d[2];
}
static double rnd(double a, double b) { return a + (b - a) * rand() / (double)RAND_MAX; }
static double turn(double a) { return fabs(remainder(a, 360.0)); }
static void motion(void)
{
    double same = 0, other = 0, quat = 0, naive = 0;
    int k, i;
    srand(7);
    for (k = 0; k < 20000; ++k) {
        const double la = k < 50 ? rnd(89.2, 89.999) : rnd(-85, 85), lo = rnd(-179, 179), h = rnd(0, 13000), psi = rnd(0, 360), th = rnd(-20, 25), ph = rnd(-60, 60);
        const double wf = rnd(0, 360), ws = rnd(0, 90), wf2 = rnd(0, 360), ws2 = rnd(0, 90);
        double v[3], v2[3], q[4], p2, t2, f2;
        SitAxes a, b;
        SitMotion m, n;
        la0 = la > 89.0 ? 89.0 : la + rnd(-.9, .9); lo0 = lo + rnd(-.9, .9); sit_axes(&a, to_local, la, lo, h);
        for (i = 0; i < 3; ++i) v[i] = rnd(-250, 250);
        v[1] = rnd(-25, 25); sit_motion_save(&m, &a, psi, th, ph, v, wf, ws);
        sit_motion_load(&m, &a, &p2, &t2, &f2, v2, q, wf, ws);
        same = fmax(same, fmax(turn(p2 - psi), fmax(fabs(t2 - th), fabs(f2 - ph))));
        for (i = 0; i < 3; ++i) same = fmax(same, fabs(v2[i] - v[i]));
        quat = fmax(quat, fabs(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3] - 1.0));
        la0 = la > 89.0 ? 89.0 : la + rnd(-.9, .9); lo0 = lo + rnd(-.9, .9); sit_axes(&b, to_local, la, lo, h);
        sit_motion_load(&m, &b, &p2, &t2, &f2, v2, q, wf2, ws2); sit_motion_save(&n, &b, p2, t2, f2, v2, wf2, ws2);
        other = fmax(other, fmax(turn(n.psi - m.psi), fmax(fabs(n.theta - m.theta), fabs(n.phi - m.phi))));
        for (i = 0; i < 3; ++i) other = fmax(other, fabs(n.air[i] - m.air[i]));
        if (la < 85.0) naive = fmax(naive, fabs(t2 - th));
    }
    CHECK(same < 1e-6 && other < 1e-6 && quat < 1e-12);
    CHECK(naive > 0.5);                                            /* why it is done: the pitch angle itself would be wrong by so much */
    CHECK(fabs(sit_distance_m(51.0, 179.99, 51.0, -179.99) - 1400) < 10 && fabs(sit_distance_m(51.0, 0, 51.18, 0) - 20015) < 10);
}
int main(void)
{
    order(); anything(); automatic(); start(); motion();
    printf("situation load: order, X-Plane behaving differently, anything at any moment, automatic files, text of the start, motion: %s\n", bad ? "FAILED" : "passed");
    return bad != 0;
}
