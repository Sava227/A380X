/* SPDX-License-Identifier: GPL-3.0-or-later
 * GPWS amber alerts (a380x_gpws.h): every limit on its own. And the two sound helpers (a380x_chime.h). Whole flights
 * are in test_part_alerts_flight.c. An argument may name X-Plane's folder of alert voices: they are read when they are
 * there. */
#include "a380x_gpws.h"
#include "a380x_chime.h"
#include <assert.h>
#include <stdio.h>

#define STEP 0.05
static Gpws g;
static GpwsIn in;
static int said[5];

static void fly(double seconds)
{
    for (double t = 0; t < seconds - 1e-9; t += STEP) {
        in.ra_ft += in.vs_fpm / 60.0 * STEP;
        if (in.ra_ft < 0) in.ra_ft = 0;
        in.on_ground = in.ra_ft <= 0;
        gpws_update(&g, &in);
        ++said[g.voice];
    }
}
static void at(double ra, double vs, double cas) { in.ra_ft = ra; in.vs_fpm = vs; in.cas_kt = cas; }
/* In the air on an approach, settled: 3 s in level flight at the height that follows. */
static void start(double ra, double cas)
{
    memset(&in, 0, sizeof(in)); gpws_reset(&g);
    in.dt = STEP; in.powered = in.ra_valid = in.cas_valid = 1;
    at(ra, 0, cas); fly(3.1); assert(!g.word && !g.climb_out);
    memset(said, 0, sizeof(said));
}
/* Lift-off with gear and CONF 2. */
static void take_off(double vs, double cas)
{
    memset(&in, 0, sizeof(in)); gpws_reset(&g);
    in.dt = STEP; in.powered = in.ra_valid = in.cas_valid = in.gear_down = 1;
    at(0, 0, cas); fly(3.1); assert(g.climb_out); in.ra_ft = 1; in.vs_fpm = vs;
    memset(said, 0, sizeof(said));
}
static void configured(void) { in.gear_down = in.landing_flaps = 1; }
static void on_slope(double low) { in.gs_valid = in.loc_valid = 1; in.gs_low_dots = low; in.off_course_deg = 361; }
static double seconds_until(unsigned word, double limit)
{
    double t = 0;
    while (t < limit && g.word != word) { fly(STEP); t += STEP; }
    return t < limit ? t : -1;
}

static void sink_rate(void)
{
    /* 1700 fpm: the limit is 437 ft; shown 0.5 s after it was passed, spoken every 1.5 s, gone 1 s after its end */
    start(750, 150); configured(); in.vs_fpm = -1700;
    while (in.ra_ft > 438) { fly(STEP); assert(!g.word); }
    double t = seconds_until(GPWS_SINK_RATE, 3); assert(t > 0.4 && t < 0.8);
    fly(3); assert(said[GPWS_SAY_SINK_RATE] == 3 && g.word == GPWS_SINK_RATE);
    in.vs_fpm = -600; t = seconds_until(0, 4); assert(t > 0.9 && t < 2.3);
    /* a steep approach with gear and landing flaps: 1300 fpm to the ground without a word, 1500 fpm from 193 ft; the same
     * 1300 fpm without landing flaps from 193 ft */
    start(1200, 150); configured(); in.vs_fpm = -1300; while (!in.on_ground) { fly(STEP); assert(!g.word); }
    start(700, 150); configured(); in.vs_fpm = -1500; while (in.ra_ft > 194) { fly(STEP); assert(!g.word); }
    fly(0.8); assert(g.word == GPWS_SINK_RATE);
    start(700, 150); in.gear_down = 1; in.flap_off = 1; in.vs_fpm = -1300; while (in.ra_ft > 194) { fly(STEP); assert(!g.word); }
    fly(0.8); assert(g.word == GPWS_SINK_RATE);
    /* a gust of 700 fpm for a second below 100 ft */
    start(300, 145); configured(); in.vs_fpm = -750; fly(16); in.vs_fpm = -1450; fly(1); in.vs_fpm = -750; fly(2); assert(!said[GPWS_SAY_SINK_RATE] && !g.word);
    /* none that begins below 50 ft, where the flare starts */
    start(300, 145); configured(); in.vs_fpm = -900; while (in.ra_ft > 49) fly(STEP);
    in.vs_fpm = -1600; while (!in.on_ground) { fly(STEP); assert(!g.word); }
    /* nothing in the flare below 10 ft */
    start(60, 145); configured(); in.vs_fpm = -1800; while (in.ra_ft > 10) fly(STEP);
    fly(STEP); assert(!g.word);
    /* nothing while a red alert is on, with GPWS OFF, unpowered, without a radio height, or paused */
    for (int k = 0; k < 5; ++k) {
        start(300, 150); configured(); in.vs_fpm = -1700;
        in.red = k == 0; in.sys_off = k == 1; in.powered = k != 2; in.ra_valid = k != 3; in.dt = k == 4 ? 0 : STEP;
        fly(4); assert(!g.word && !said[GPWS_SAY_SINK_RATE]);
    }
}

static void climb_out(void)
{
    double t;
    /* DONT SINK: at 370 ft 41 ft may be lost */
    take_off(1500, 170); fly(15); assert(!g.word); in.vs_fpm = -600; t = seconds_until(GPWS_DONT_SINK, 12);
    assert(t > 4 && t < 7 && !said[GPWS_SAY_SINK_RATE]);
    in.vs_fpm = 1500; t = seconds_until(0, 4); assert(t > 0.9 && t < 2.5);
    /* the same with gear and landing flaps is a landing after a short hop */
    take_off(1500, 150); configured(); fly(8); in.vs_fpm = -600; while (!in.on_ground) { fly(STEP); assert(!g.word); }
    /* TOO LOW TERRAIN: 500 ft at 170 kt when the flight already was at 1100 ft */
    take_off(1500, 170); fly(44); in.gear_down = 0; in.vs_fpm = -900; t = seconds_until(GPWS_LOW_TERRAIN, 60);
    assert(t > 30 && in.ra_ft < 500 && in.ra_ft > 480 && !said[GPWS_SAY_LOW_GEAR]);
    /* above 1500 ft it is over: the approach counts */
    take_off(2000, 170); fly(48); assert(!g.climb_out);
    /* a go-around: again a climb-out; with the FMS phase APPROACH or the gear coming down again it ends */
    start(300, 145); configured(); in.vs_fpm = -700; fly(4); in.go_around = 1; fly(1); assert(g.climb_out);
    in.vs_fpm = 1500; fly(3); in.gear_down = 0; fly(3); assert(g.climb_out && !g.word); in.gear_down = 1; fly(1); assert(!g.climb_out);
    in.go_around = 0; fly(1); in.go_around = 1; fly(1); assert(g.climb_out); in.go_around = 0; in.approach = 1; fly(1); assert(!g.climb_out);
    /* or after 150 s, or after 15 s with gear and landing flaps */
    take_off(300, 170); fly(149); assert(g.climb_out); fly(2); assert(!g.climb_out);
    take_off(300, 170); fly(5); configured(); fly(14); assert(g.climb_out); fly(2); assert(!g.climb_out);
}

static void too_low(void)
{
    double t;
    /* gear up below 500 ft at 160 kt: once, and again when another fifth of the height is gone */
    start(700, 160); in.landing_flaps = 1; in.vs_fpm = -700; while (in.ra_ft > 501) { fly(STEP); assert(!g.word); }
    t = seconds_until(GPWS_LOW_GEAR, 2); assert(t > 0.4 && t < 0.8 && said[GPWS_SAY_LOW_GEAR] == 1);
    fly(5); assert(said[GPWS_SAY_LOW_GEAR] == 1); fly(7); assert(said[GPWS_SAY_LOW_GEAR] == 2);
    in.gear_down = 1; t = seconds_until(0, 3); assert(t > 0.9 && t < 1.2);
    /* no landing flaps below 245 ft; FLAP MODE OFF: silent */
    start(400, 150); in.gear_down = 1; in.vs_fpm = -700; while (in.ra_ft > 246) { fly(STEP); assert(!g.word); }
    t = seconds_until(GPWS_LOW_FLAPS, 2); assert(t > 0.4 && t < 0.8 && said[GPWS_SAY_LOW_FLAPS] == 1);
    in.flap_off = 1; t = seconds_until(0, 3); assert(t > 0.9 && t < 1.2);
    /* faster: TOO LOW TERRAIN, 917 ft at 240 kt; without a word when level or climbing */
    start(1300, 240); in.vs_fpm = -700; while (in.ra_ft > 918) { fly(STEP); assert(!g.word); }
    t = seconds_until(GPWS_LOW_TERRAIN, 2); assert(t > 0.4 && t < 0.8);
    in.vs_fpm = 0; t = seconds_until(0, 5); assert(t > 0.9 && t < 3.5); fly(20); assert(!g.word);
}

static void glide_slope(void)
{
    /* soft once, again when it is a fifth further off, loud below 350 ft */
    start(900, 140); configured(); on_slope(1.2); in.vs_fpm = -700; fly(6); assert(!g.word);
    in.gs_low_dots = 1.5; fly(8); assert(g.word == GPWS_GLIDE_SLOPE && said[GPWS_SAY_GLIDESLOPE] == 1);
    in.gs_low_dots = 1.9; fly(4); assert(said[GPWS_SAY_GLIDESLOPE] == 2 && !g.loud);
    in.gs_low_dots = 2.2; at(340, -700, 140); fly(6.2); assert(said[GPWS_SAY_GLIDESLOPE] >= 4);
    in.gs_off = 1; fly(1.2); assert(!g.word);
    /* not above the slope, without the localizer, beside it, on another course, with the gear up, right after the capture */
    for (int k = 0; k < 6; ++k) {
        start(900, 140); configured(); on_slope(2.2); in.vs_fpm = -700;
        if (k == 0) in.gs_low_dots = -2.2;
        if (k == 1) in.loc_valid = 0;
        if (k == 2) in.loc_dots = 2.4;
        if (k == 3) in.off_course_deg = 180;
        if (k == 4) in.gear_down = 0;
        fly(k == 5 ? 4 : 8); assert(!(g.word & GPWS_GLIDE_SLOPE) && !said[GPWS_SAY_GLIDESLOPE]);
    }
    /* level flight at 700 ft towards the slope from below */
    start(700, 160); in.gear_down = 1; on_slope(2.4); fly(20); assert(!g.word);
    /* a glide slope that is no number */
    start(900, 140); configured(); on_slope(NAN); in.vs_fpm = -700; fly(8); assert(!g.word);
}

static void one_at_a_time(void)
{
    /* gear and flaps forgotten and 1700 fpm: the gear comes first, the sink rate only when it is down */
    start(480, 170); in.vs_fpm = -1700; fly(2); assert(g.word == GPWS_LOW_GEAR && !said[GPWS_SAY_SINK_RATE]);
    in.vs_fpm = 500; fly(3); configured(); at(330, -1700, 150); fly(4); assert(g.word == GPWS_SINK_RATE);
    /* put from 300 ft to 5000 ft and back on final (a new place on the map): 3 s of silence, nothing remembered */
    start(300, 170); in.vs_fpm = -1500; fly(1); assert(g.word); in.ra_ft = 5000; fly(STEP); assert(!g.word && g.age <= STEP);
    in.ra_ft = 300; fly(2.8); assert(!g.word);
}

static void chime(void)
{
    static short c[CHIME_SAMPLES];
    double a = 0, b = 0;
    int peak = 0;
    chime_single(c);
    assert(c[0] == 0 && abs(c[CHIME_SAMPLES - 1]) < 20);   /* starts and ends without a click */
    for (int i = 0; i < CHIME_SAMPLES; ++i) {
        peak = abs(c[i]) > peak ? abs(c[i]) : peak;
        if (i < 2205) a += (double)c[i] * c[i];
        if (i >= CHIME_SAMPLES - 2205) b += (double)c[i] * c[i];
    }
    assert(peak > 16000 && peak < 26000 && b < a / 1000);
}

static void voices(const char *folder)
{
    static const char *const name[3] = {"sink.wav", "glideslope.wav", "tcas.wav"};
    static unsigned char file[200000];
    unsigned char w[44 + 100] = "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\1\0\1\0\x22\x56\0\0\x22\x56\0\0\1\0\x08\0data\x64\0\0";
    short *d;
    unsigned n;
    int r;
    memset(w + 44, 128, 100); assert(!chime_read_voice(w, sizeof(w), &d, &n, &r));      /* silence is not a voice */
    w[50] = 228; assert(chime_read_voice(w, sizeof(w), &d, &n, &r) && n == 200 && r == 22050 && d[6] == 30000 && d[0] == 0); free(d);
    assert(!chime_read_voice(w, 90, &d, &n, &r));                                         /* cut off */
    w[22] = 2; assert(!chime_read_voice(w, sizeof(w), &d, &n, &r));                       /* stereo */
    for (int k = 0; folder && k < 3; ++k) {
        char path[1200];
        FILE *f;
        size_t got;
        snprintf(path, sizeof(path), "%s/%s", folder, name[k]);
        if (!(f = fopen(path, "rb"))) continue;
        got = fread(file, 1, sizeof(file), f); fclose(f);
        assert(chime_read_voice(file, got, &d, &n, &r));
        printf("%s %.2f s\n", name[k], n / 2.0 / r); free(d);
    }
}

int main(int argc, char **argv)
{
    sink_rate(); climb_out(); too_low(); glide_slope(); one_at_a_time();
    chime(); voices(argc > 1 ? argv[1] : NULL);
    puts("gpws: passed");
    return 0;
}
