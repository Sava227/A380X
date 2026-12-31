/* SPDX-License-Identifier: GPL-3.0-or-later
 * The computed sounds of the ground vehicles and of the upper bridge, without X-Plane: the sounds themselves (seam, level, spectrum) and the rules (every vehicle of every
 * service and the bridge from the call to the departure, at several frame rates and simulation rates). `--table` prints the levels. */
#include "a380x_ground_synth.h"
#include "upper_bridge.h"
#include <stdio.h>
static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); ++failures; } } while (0)
#define CHECK_AT(c, ...) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) ", __FILE__, __LINE__, #c); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); if (++failures > 40) exit(1); } } while (0)
#define NEAR(a, b, e) (fabs((double)(a) - (double)(b)) <= (e))
static const char *const names[GY_SOUNDS] = {"diesel, 4 cylinders", "diesel, 6 cylinders", "generator", "air starter", "air conditioning", "pump", "dolly", "reverse beeper",
    "bridge drive", "bridge wheels", "bridge legs", "canopy", "bridge beeper", "bump", "brake"};
static GySound sound[GY_SOUNDS];
static GyBin bins[GY_ROOM];
static float room[GY_ROOM];

/* ---- The sounds ------------------------------------------------------------------------------------------------------------------------------ */
/* Power in a band of the spectrum `bins` holds for sound s, dB against full scale */
static double band(const GySound *s, double from, double to)
{
    double sum = 0.0;
    int i;
    for (i = 1; i < s->frames / 2; ++i) if ((double)i * s->rate / s->frames >= from && (double)i * s->rate / s->frames < to) sum += (double)bins[i].re * bins[i].re + (double)bins[i].im * bins[i].im;
    return 10.0 * log10(2.0 * sum / ((double)s->frames * s->frames) + 1e-14);
}
static void spectrum(const GySound *s) { int i; memset(bins, 0, sizeof(bins)); for (i = 0; i < s->frames; ++i) bins[i].re = (float)s->pcm[i] / 32768.0f; gy_fft(bins, s->frames); }
/* How far a line stands above what is beside it */
static double line(const GySound *s, double hz, double wide) { return band(s, hz - wide, hz + wide) - 10.0 * log10(0.5 * (pow(10.0, band(s, hz - 3 * wide, hz - wide) * 0.1) + pow(10.0, band(s, hz + wide, hz + 3 * wide) * 0.1))); }
static void sounds(int table)
{
    long bytes = 0;
    int i, k;
    for (i = 0; i < GY_SOUNDS; ++i) {
        GySound *s = &sound[i], again;
        double sum = 0.0, mean = 0.0, bend = 0.0;
        int top = 0, step = 0;
        const int16_t *x;
        CHECK(gy_make(s, i, bins, room));
        CHECK(s->frames == gy_size[i].frames && s->rate == gy_size[i].rate && s->frames <= GY_ROOM);
        bytes += 2L * s->frames; x = s->pcm;
        for (k = 0; k < s->frames; ++k) { sum += (double)x[k] * x[k]; mean += x[k]; if (abs(x[k]) > top) top = abs(x[k]); }
        for (k = 1; k < s->frames; ++k) { if (abs(x[k] - x[k - 1]) > step) step = abs(x[k] - x[k - 1]); if (k > 1 && fabs((double)x[k] - 2.0 * x[k - 1] + x[k - 2]) > bend) bend = fabs((double)x[k] - 2.0 * x[k - 1] + x[k - 2]); }
        CHECK_AT(top > 29000 && top < 31000, "%s", names[i]);                               /* loud enough for 16 bits, never cut */
        if (i < GY_LOOPS) {                                                                  /* round the end nothing is different from anywhere else, neither the step nor the bend */
            const int n = s->frames;
            CHECK_AT(abs(x[0] - x[n - 1]) <= step && fabs((double)x[1] - 2.0 * x[0] + x[n - 1]) <= bend && fabs((double)x[0] - 2.0 * x[n - 1] + x[n - 2]) <= bend, "%s", names[i]);
            CHECK_AT(fabs(mean / n) < 1.0, "%s", names[i]);
        } else CHECK_AT(abs(x[0]) < 40 && abs(x[s->frames - 1]) < 40, "%s", names[i]);       /* a single one comes from silence and goes there */
        CHECK_AT(s->level > -40.0f && s->level < -2.0f && (i >= GY_LOOPS || i == GY_REVERSE || i == GY_WARNING || s->level < 10.0 * log10(sum / s->frames) - 90.3 + 1.3), "%s %.1f", names[i], (double)s->level);
        CHECK(gy_make(&again, i, bins, room) && !memcmp(again.pcm, s->pcm, (size_t)s->frames * 2));      /* the same on every computer that computes alike */
        free(again.pcm);
        if (table) printf("%-22s %6d samples at %5d Hz, %6.1f dB(A), %6.1f dB\n", names[i], s->frames, s->rate, (double)s->level, 10.0 * log10(sum / s->frames) - 90.31);
    }
    CHECK(bytes < 1400000 && bytes + (long)sizeof(bins) + (long)sizeof(room) < 3000000);      /* what stays, and what it takes for a moment */
    /* engines: firings, and half orders between them because no cylinder is like the other */
    for (i = 0; i < 2; ++i) {
        const GyMotor *m = i ? &gy_large6 : &gy_small4;
        const double fire = gy_firings(m, sound[i].frames, sound[i].rate) / ((double)sound[i].frames / sound[i].rate);
        CHECK_AT(NEAR(fire, m->rpm / 120.0 * m->cylinders, 0.03 * fire), "%.2f", fire);
        spectrum(&sound[i]);
        for (k = 1; k <= 3; ++k) CHECK_AT(line(&sound[i], k * fire, 0.5) > 12, "%s %d %.1f", names[i], k, line(&sound[i], k * fire, 0.5));
        CHECK_AT(line(&sound[i], 1.5 * fire, 0.5) > 5 && line(&sound[i], 1.5 * fire, 0.5) < line(&sound[i], fire, 0.5) - 6, "%s %.1f", names[i], line(&sound[i], 1.5 * fire, 0.5));
        CHECK_AT(band(&sound[i], 1000, 3000) > band(&sound[i], 3000, 8000) + 4 && band(&sound[i], 1000, 3000) > band(&sound[i], 0, 1000) - 16, "%s", names[i]);      /* the knock of a diesel */
    }
    spectrum(&sound[GY_GENERATOR]); CHECK(line(&sound[GY_GENERATOR], 400, 2) > 6 && line(&sound[GY_GENERATOR], 800, 2) > 12 && line(&sound[GY_GENERATOR], 74.7, 1) > 20);
    spectrum(&sound[GY_STARTER]); CHECK(line(&sound[GY_STARTER], 1116, 3) > 12 && band(&sound[GY_STARTER], 2000, 10000) > band(&sound[GY_STARTER], 0, 300) - 3);      /* it hisses more than it rumbles */
    spectrum(&sound[GY_COOLER]); CHECK(line(&sound[GY_COOLER], 351, 3) > 8);
    spectrum(&sound[GY_PUMP]); CHECK(line(&sound[GY_PUMP], 1000, 3) > 12 && line(&sound[GY_PUMP], 500, 3) > 12);
    spectrum(&sound[GY_DOLLY]); CHECK(band(&sound[GY_DOLLY], 60, 700) > band(&sound[GY_DOLLY], 1500, 8000) + 5);
    spectrum(&sound[GY_DRIVE]); CHECK(line(&sound[GY_DRIVE], 411, 3) > 12 && line(&sound[GY_DRIVE], 822, 3) > 12 && band(&sound[GY_DRIVE], 4000, 8000) < band(&sound[GY_DRIVE], 300, 1000) - 15);
    spectrum(&sound[GY_CANOPY]); CHECK(line(&sound[GY_CANOPY], 574, 3) > 12 && line(&sound[GY_CANOPY], 880, 12) < 3 && line(&sound[GY_CANOPY], 1760, 12) < 6);      /* nothing of the beeper in it */
    spectrum(&sound[GY_WHEELS]); CHECK(band(&sound[GY_WHEELS], 25, 200) > band(&sound[GY_WHEELS], 400, 4000) + 14);
    /* beepers: on and off, nothing in the pause */
    for (i = 0, k = 0; i < 8000; ++i) k += abs(sound[GY_REVERSE].pcm[8000 + i]);
    for (i = 4800; i < 20000; ++i) k += abs(sound[GY_WARNING].pcm[i]);
    CHECK(k == 0);
    /* the measure itself: a full tone of 1000 Hz has -3 dB(A), one of 100 Hz 19.1 less */
    { static int16_t tone[16384]; int f; const double want[3] = {-3.01, -3.01 - 19.1, -3.01 + 1.0}; const int hz[3] = {1000, 100, 4000};
      for (f = 0; f < 3; ++f) { for (i = 0; i < 16384; ++i) tone[i] = (int16_t)lrint(32767.0 * sin(6.283185307179586 * hz[f] * i / 16384.0)); CHECK(NEAR(gy_ear(tone, 16384, 16384, 16384, bins, 16384), want[f], 0.15)); } }
    CHECK(NEAR(gy_far_db(7), 0, 1e-4) && NEAR(gy_far_db(70), -20, 1e-3) && NEAR(gy_far_db(0), gy_far_db(GY_SIZE_M), 0) && NEAR(gy_far_db(3.5f), 6.02, 0.01));
}

/* ---- The vehicles ---------------------------------------------------------------------------------------------------------------------------- */
typedef struct { double engine, unit, pump, beep, roll; int brakes, docks; float top_db, high; } Heard;      /* seconds each was heard; single sounds; the loudest and the highest */
/* One service of a row: `in` from a to b and `out` from c to d in real time / rate; checks what is true at every moment */
static void ride(GyVehicle *s, int row, double a, double b, double c, double d, double seconds, double dt, Heard *h)
{
    const GsVehicle *v = &gs_vehicles[row];
    const GyType *t = &gy_types[v->type];
    double at, was = 0.0;
    int first = 1;
    memset(h, 0, sizeof(*h));
    for (at = 0.0; at <= seconds + 1e-9; at += dt) {
        const double in = a + (b - a) * at / seconds, out = c + (d - c) * at / seconds;
        double speed;
        GsView w;
        GyLayer l[GY_LAYERS], once;
        int i;
        if (!gs_view(v, in, out, &w)) { s->known = 0; first = 1; continue; }
        gy_vehicle(s, v, &w, in, out, 0.0, dt, l, &once);
        speed = first ? 0.0 : (w.rolled - was) / dt; was = w.rolled;
        for (i = 0; i < GY_LAYERS; ++i) {
            CHECK_AT(isfinite(l[i].db) && isfinite(l[i].pitch), "row %d layer %d", row, i);
            if (l[i].db <= GY_SILENT) continue;
            CHECK_AT(l[i].sound >= 0 && l[i].sound < GY_LOOPS && l[i].pitch > 0.3f && l[i].pitch < 2.0f && l[i].db < 85.0f, "row %d layer %d %.1f dB pitch %.2f", row, i, (double)l[i].db, (double)l[i].pitch);
            if (l[i].db > h->top_db) h->top_db = l[i].db;
            if (l[i].pitch > h->high) h->high = l[i].pitch;
        }
        h->engine += dt * (l[0].db > 40.0f && v->type != GV_DOLLY); h->roll += dt * (l[0].db > 40.0f && v->type == GV_DOLLY);
        h->unit += dt * (l[1].db > 40.0f && l[1].sound == t->unit); h->pump += dt * (l[1].db > 40.0f && l[1].sound == GY_PUMP); h->beep += dt * (l[2].db > 40.0f);
        h->brakes += once.sound == GY_BRAKE; h->docks += once.sound == GY_BUMP;
        /* the beeper follows the wheels: never forwards, and soon when they turn backwards */
        CHECK_AT(!(l[2].db > GY_SILENT && speed > 0.05 && s->speed > 0.0f), "row %d beeps at %.2f m/s", row, speed);
        CHECK_AT(!(l[2].db <= GY_SILENT && t->motor != GY_NONE && s->speed < -0.1f && w.driving), "row %d is silent at %.2f m/s", row, speed);
        CHECK_AT(l[1].sound != t->unit || t->unit == GY_NONE || l[1].db <= GY_SILENT || s->unit > 0.0f, "row %d", row);
        first = 0;
    }
}
static double back_s(const GsSeg *way) { double m = 0.0; int i; for (i = 0; i < GS_WAY; ++i) if (way[i].dir < 0) m += way[i].len; return m; }
static void vehicles(int table)
{
    static const double pictures[3] = {1 / 50.0, 1 / 15.0, 1 / 120.0};
    int row, p;
    for (row = 0; row < GS_VEHICLES; ++row) for (p = 0; p < 3; ++p) {
        const GsVehicle *v = &gs_vehicles[row];
        const GsService *s = &gs_services[v->service];
        const GyType *t = &gy_types[v->type];
        const double dt = pictures[p], work = 40.0;
        const int platform = v->sill[0] != 0.0;
        GyVehicle state;
        Heard come, stand, go, fast, back;
        memset(&state, 0, sizeof(state));
        ride(&state, row, 0, 1, 0, 0, s->in_s, dt, &come); ride(&state, row, 1, 1, 0, 0, work, dt, &stand);
        if (!gy_sounds(v->type)) { CHECK_AT(come.top_db == 0 && stand.top_db == 0 && !come.brakes && !come.docks, "row %d", row); continue; }
        if (v->type == GV_DOLLY) {      /* small wheels: heard while they roll, and nothing else */
            ride(&state, row, 1, 1, 0, 1, s->out_s, dt, &go);
            CHECK_AT(come.roll > 8 && go.roll > 5 && stand.roll < 1.0 && come.engine + stand.engine + go.engine + come.beep + go.beep == 0, "row %d %.1f %.1f %.1f", row, come.roll, stand.roll, go.roll);
            continue;
        }
        CHECK_AT(come.engine > gs_drive_s(gs_length(v->in)) - 1.5, "row %d %.1f", row, come.engine);
        CHECK_AT((back_s(v->in) > 0.0) == (come.beep > 0.0), "row %d beeps %.1f s on %.1f m backwards", row, come.beep, back_s(v->in));
        CHECK_AT(come.brakes == t->brakes && come.docks == platform, "row %d", row);
        CHECK_AT(platform ? come.pump > 0.5 * v->raise_s && come.pump < v->raise_s + 1.5 : come.pump == 0, "row %d pump %.1f of %.1f s", row, come.pump, v->raise_s);
        /* at the aircraft: its engine idles, or it is switched off after some seconds; power and air run all the time and are the loudest */
        CHECK_AT(t->stay >= 0.0f ? stand.engine > work - 0.5 : stand.engine < GY_COAST_S + 2.0, "row %d idles %.1f s", row, stand.engine);
        CHECK_AT((t->unit != GY_NONE) == (stand.unit > work - 2.5) && come.unit == 0 && stand.pump < 1.5 && stand.beep == 0 && !stand.docks, "row %d", row);
        if (t->unit != GY_NONE) CHECK_AT(NEAR(stand.top_db, t->unit_db, 0.1), "row %d", row);
        ride(&state, row, 1, 1, 0, 1, s->out_s, dt, &go);
        CHECK_AT(go.engine > gs_drive_s(gs_length(v->out)) - 0.5 && go.unit < 2.5 && (back_s(v->out) > 0.0) == (go.beep > 0.0) && !go.docks, "row %d", row);
        /* sixteen times as fast: heard for a sixteenth of the time, but no higher and no louder */
        memset(&state, 0, sizeof(state));
        ride(&state, row, 0, 1, 0, 0, s->in_s / 16, dt, &fast);
        CHECK_AT(fast.high <= t->top + 0.02f && fast.top_db <= 82.0f, "row %d pitch %.2f %.1f dB", row, (double)fast.high, (double)fast.top_db);
        /* cancelled on the way: it drives back, so its wheels turn the other way */
        memset(&state, 0, sizeof(state));
        ride(&state, row, 0, 0.5, 0, 0, s->in_s / 2, dt, &fast); ride(&state, row, 0.5, 0, 0, 0, s->in_s / 2, dt, &back);
        CHECK_AT(back_s(v->in) > 0.0 || v->in_at > s->in_s / 2 - 2.0 || back.beep > 1.0, "row %d beeps %.1f s", row, back.beep);
        /* there at once, as after a new flight: nothing starts, what works runs */
        memset(&state, 0, sizeof(state));
        ride(&state, row, 1, 1, 0, 0, 2.0, dt, &back);
        CHECK_AT(!back.docks && !back.brakes && (back.engine > 1.0) == (t->stay >= 0.0f) && (back.unit > 1.5) == (t->unit != GY_NONE), "row %d", row);
        if (table && !p) printf("%-15s %d: arrival up to %4.1f dB(A), engine %4.1f s, backwards %4.1f s; standing %4.1f dB(A); departure %4.1f dB(A), backwards %4.1f s\n", gs_types[v->type].object, v->service,
                                (double)come.top_db, come.engine, come.beep, (double)(t->unit != GY_NONE || t->stay >= 0 ? stand.top_db : 0), (double)go.top_db, go.beep);
    }
}
static void tug(void)
{
    GyVehicle s;
    GyLayer l[GY_LAYERS], once;
    GsView w;
    int row = 0, i;
    double at;
    float idle, push;
    while (gs_vehicles[row].type != GV_TUG) ++row;
    memset(&s, 0, sizeof(s)); CHECK(gs_view(&gs_vehicles[row], 1, 0, &w));
    for (at = 0; at < 10; at += 0.02) gy_vehicle(&s, &gs_vehicles[row], &w, 1, 0, 0, 0.02, l, &once);
    idle = l[0].db; CHECK(NEAR(idle, gy_types[GV_TUG].idle_db, 0.1));
    for (at = 0; at < 10; at += 0.02) { gy_vehicle(&s, &gs_vehicles[row], &w, 1, 0, 1.3, 0.02, l, &once); CHECK(l[2].db <= GY_SILENT); }      /* no beeper with an aircraft on it */
    push = l[0].db; CHECK(push > idle + 9 && NEAR(push, gy_types[GV_TUG].top_db, 0.1) && l[0].pitch > 1.5f);
    /* a pause (dt 0) changes nothing, values that are no numbers do no harm */
    gy_vehicle(&s, &gs_vehicles[row], &w, 1, 0, 1.3, 0, l, &once); CHECK(NEAR(l[0].db, push, 0.01));
    w.rolled = NAN; gy_vehicle(&s, &gs_vehicles[row], &w, 1, 0, NAN, 0.02, l, &once); w.rolled = 0;
    for (i = 0; i < 1000; ++i) gy_vehicle(&s, &gs_vehicles[row], &w, 1, 0, 0, 0.02, l, &once);
    CHECK(NEAR(l[0].db, idle, 0.1));
}
static void tints(void)
{
    int i, k, same = 0;
    float p[GS_VEHICLES], d[GS_VEHICLES];
    for (i = 0; i < GS_VEHICLES; ++i) { gy_tint(i, &p[i], &d[i]); CHECK(p[i] >= 0.965f && p[i] <= 1.035f && fabsf(d[i]) <= 1.0f); }
    for (i = 0; i < GS_VEHICLES; ++i) for (k = 0; k < i; ++k) if (gs_vehicles[i].type == gs_vehicles[k].type && gy_sounds(gs_vehicles[i].type)) same += fabsf(p[i] - p[k]) < 0.003f;
    CHECK(same == 0);
}

/* ---- The bridge ------------------------------------------------------------------------------------------------------------------------------ */
static void bridge(int table)
{
    static UbWork work;
    static UbDrive drive;
    static UbTimes times;
    static const UbTower tower = {24.0, 30.0, 160.0, 15.0, 130.0, 0, 1, 0};
    UbOpt opt = ub_std;
    UbPlan plan;
    double rate[4] = {1.0, 1.0, 8.0, 1.0}, step[4] = {0.02, 1 / 15.0, 0.02, 0.2};
    int k;
    opt.who = UB_XPLANE;
    CHECK(ub_choose(&tower, 1, 0, 0, &opt, 0, &work, &plan) == UB_OK);
    ub_drive(&plan, &ub_std, &drive); ub_schedule(&plan, &ub_std, &times);
    for (k = 0; k < 4; ++k) {
        GyBridge s;
        double part[5] = {0}, sec, t = -4.0, drive_top = 0;
        const double sill = k & 1 ? 0.25 : 0.0;             /* the door is higher than planned: the legs have to lift the cab on the last metres */
        int bumps = 0, leg = 0, back;
        memset(&s, 0, sizeof(s));
        for (back = 0; back < 2; ++back) for (t = -4.0; t < times.all / rate[k] + 20.0; t += step[k]) {      /* 4 s before it moves; 20 s after it stands */
            double u, canopy, turn, l, r;
            int lamps, i;
            GyLayer layer[GY_LAYERS], once, cloth;
            UbPose q;
            UbObject v;
            sec = back ? times.all - t * rate[k] : t * rate[k]; sec = ub_clamp(sec, 0, times.all);
            lamps = (t > -2.0 && t <= times.all / rate[k]) && !(back && t < 0);
            u = ub_progress(&times, sec); canopy = ub_canopy(&times, sec);
            q = ub_way(&plan, &ub_std, u); q.floor_c += sill * ub_ramp(u, 0.6, 1.0); ub_object(&q, 0, 0, 0, &v); ub_wheels(&drive, u, &turn, &l, &r);
            gy_bridge(&s, u, l, r, v.legs, canopy, lamps, step[k], layer, &once); gy_canopy(&s, &cloth);
            for (i = 0; i < GY_LAYERS; ++i) CHECK_AT(isfinite(layer[i].db) && (layer[i].db <= GY_SILENT || (layer[i].db < 81 && layer[i].pitch >= 0.3f && layer[i].pitch <= 1.6f)), "bridge %d at %.1f s: %.1f dB, %.2f", i, t, (double)layer[i].db, (double)layer[i].pitch);
            for (i = 0; i < 4; ++i) part[i] += step[k] * (layer[i].db > 40.0f);
            part[4] += step[k] * (cloth.db > 40.0f);
            if (layer[0].db > drive_top) drive_top = layer[0].db;
            bumps += once.sound == GY_BUMP; leg |= layer[3].db > 57.0f;
            CHECK_AT(once.sound == GY_NONE || (u > 1.99 && !back), "bump at %.3f", u);
            CHECK_AT((layer[2].db > GY_SILENT) == (lamps && canopy <= 0), "beeper at %.1f s", t);
            if (t > times.all / rate[k] + 4.0 || t < -0.5) CHECK_AT(layer[0].db <= GY_SILENT && layer[1].db <= GY_SILENT && layer[2].db <= (t > 0 ? GY_SILENT : 99) && layer[3].db <= GY_SILENT && cloth.db <= GY_SILENT, "standing, %.1f s", t);
        }
        CHECK_AT(bumps == 1 && (k == 2 || leg == (sill > 0.0)), "%d bumps, legs %d", bumps, leg);      /* eight times as fast even millimetres are heard */
        CHECK_AT(part[0] > 1.4 * times.door / rate[k] && part[0] < 2.3 * times.all / rate[k] + 6 && part[4] > 1.6 * UB_CANOPY_S / rate[k] - 0.7 && part[4] < 2 * UB_CANOPY_S / rate[k] + 3, "drive %.1f s, canopy %.1f s", part[0], part[4]);
        if (table && k == 1) printf("bridge there and back, %.0f s each: drive %.0f s (up to %.1f dB(A)), beeper %.0f s, legs %.0f s, canopy %.0f s\n", times.all, part[0], drive_top, part[2], part[3], part[4]);
    }
}

/* ---- Who plays ------------------------------------------------------------------------------------------------------------------------------- */
static void choice(void)
{
    float ear[12];
    unsigned char plays[12] = {0}, chosen[12];
    uint32_t dice = 77;
    int i, t, n, changes = 0;
    for (i = 0; i < 12; ++i) ear[i] = -30.0f - (float)i;
    CHECK(gy_choose(ear, plays, 12, 6, chosen) == 6 && chosen[0] && chosen[5] && !chosen[6]);
    plays[7] = 1; CHECK(gy_choose(ear, plays, 12, 6, chosen) == 6 && chosen[7] && !chosen[5] && chosen[4]);                 /* -37 against -35: it stays */
    ear[7] = -40.1f; CHECK(gy_choose(ear, plays, 12, 6, chosen) == 6 && !chosen[7] && chosen[5]);
    plays[7] = 0;
    for (i = 0; i < 12; ++i) ear[i] = i < 3 ? -65.0f : -90.0f;                                                             /* too quiet to begin, loud enough to go on */
    CHECK(gy_choose(ear, plays, 12, 6, chosen) == 0); plays[1] = 1; CHECK(gy_choose(ear, plays, 12, 6, chosen) == 1 && chosen[1]);
    ear[1] = -69.0f; CHECK(gy_choose(ear, plays, 12, 6, chosen) == 0);
    /* twelve of nearly the same loudness that waver by one dB: once chosen they stay */
    memset(plays, 0, sizeof(plays));
    for (t = 0; t < 5000; ++t) {
        for (i = 0; i < 12; ++i) ear[i] = -40.0f + 2.0f * gy_random(&dice);
        n = gy_choose(ear, plays, 12, 6, chosen); CHECK(n == 6);
        for (i = 0; i < 12; ++i) { changes += plays[i] != chosen[i]; plays[i] = chosen[i]; }
    }
    CHECK_AT(changes == 6, "%d changes", changes);
    CHECK(gy_choose(ear, plays, 0, 6, chosen) == 0);
    CHECK(gy_wall_db(GY_GENERATOR, 0) > gy_wall_db(GY_REVERSE, 0) && NEAR(gy_wall_db(GY_GENERATOR, 1) - gy_wall_db(GY_GENERATOR, 0), 10.4, 0.01) && gy_wall_db(GY_REVERSE, 1) < -5 && gy_limit(NAN, -1, 1) == -1);
}
int main(int argc, char **argv)
{
    const int table = argc > 1 && !strcmp(argv[1], "--table");
    int i;
    sounds(table); vehicles(table); tug(); tints(); bridge(table); choice();
    for (i = 0; i < GY_SOUNDS; ++i) free(sound[i].pcm);
    if (failures) { fprintf(stderr, "%d failures\n", failures); return 1; }
    puts("ground sounds: all checks passed");
    return 0;
}
