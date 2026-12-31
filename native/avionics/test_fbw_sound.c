/* SPDX-License-Identifier: GPL-3.0-or-later
 * Tests of the FBW sound player core (a380x_fbw_sound.h). Run: test_fbw_sound [path/to/events.txt]
 * (the optional real pack is parsed and its engine idle / take-off gains printed; the FBW audio is not in
 * the repository, so the build runs the inline pack only).
 */
#include "a380x_fbw_sound.h"
#include <assert.h>

static const char *pack_text =
    "A380X-FBW-SOUND 1\n"
    "SRC N1_0 dref sim/flightmodel2/engines/N1_percent 0 1\n"
    "SRC N2_0 dref sim/flightmodel2/engines/N2_percent 0 1\n"
    "SRC N1D_0 deriv N1_0 0.5\n"
    "SRC N12_0 max N1_0 N2_0\n"
    "SRC APU_N dref sim/cockpit2/electrical/APU_N1_percent -1 1\n"
    "SRC APU_ND deriv APU_N 0.5\n"
    "SRC FLAP dref sim/cockpit2/controls/flap_handle_request_ratio -1 1\n"
    "SRC VOL setting interior_engine_volume 0\n"
    "CLIP clips/a.wav 1 48000 1\n"
    "CLIP clips/b.wav 1 48000 0\n"
    "CLIP clips/c.wav 1 48000 0\n"
    "EVENT Engine_1_Front while engines\n"
    "EMIT -25.7 -1.46 0.38\n"
    "COND N12_0 gt 0.05\n"
    "LAYER 0 -6 -1200 1 0 1 300 0\n"
    "ATT 2 0 0 5 300 -1 0\n"
    "CURVE N1_0 vol 3 0 -1 0 20 0 9 200 0 0\n"
    "CURVE N1_0 pitch 2 0 0 0 100 1200 0\n"
    "CURVE VOL vol 3 -50 -0.5 0 0 0 0 50 0.5 0\n"
    "END\n"
    "EVENT apushut enter apu\n"
    "COND APU_N in 75 95\n"
    "COND APU_ND lt -0.2\n"
    "LAYER 1 0 0 1 1 1 30 0\n"
    "END\n"
    "EVENT flapnotch enter cockpit_controls\n"
    "COND FLAP det 3 0 0.5 1\n"
    "LAYER 1 0 0 1 1 1 3 1\n"
    "LAYER 2 0 0 1 1 1 3 1\n"
    "END\n"
    "EVENT pb1on control cockpit_controls\n"
    "LAYER 1 -15 0 1 1 1 3 1\n"
    "CTRL press cmd a380x/xp12/adirs/ir1_toggle -0.3 2.1 -27.8\n"
    "CTRL change dref sim/cockpit2/engine/actuators/mixture_ratio 0 -0.07 1.56 -27.5\n"
    "END\n";

static int fired(const FsActions *a, int e) { int i; for (i = 0; i < a->nfire; ++i) if (a->fire[i] == e) return 1; return 0; }

static void step(FsPack *p, double n1, double n2, double apu, double flap, double dt, FsActions *a)
{
    double raw[FS_MAX_SRC];
    int i;
    for (i = 0; i < FS_MAX_SRC; ++i) raw[i] = NAN;
    raw[0] = n1; raw[1] = n2; raw[4] = apu; raw[6] = flap;
    fs_sources_update(p, raw, dt);
    fs_step(p, a);
}

static void test_inline(void)
{
    static FsPack p;
    char *text = strdup(pack_text);
    FsActions a;
    float g_idle, g_full;
    int i;
    assert(fs_parse(&p, text));
    assert(p.nsrc == 8 && p.nclip == 3 && p.nevent == 4 && p.nlayer == 5 && p.ncurve == 3 && p.nctrl == 2);
    assert(p.event[0].has_emit && fabsf(p.event[0].emit[0] + 25.7f) < 1e-4f && p.layer[0].att_n == 2);
    assert(p.ctrl[0].is_cmd && p.ctrl[0].edge == FS_CTRL_PRESS && !p.ctrl[1].is_cmd && p.ctrl[1].index == 0);

    /* load: everything at rest, nothing fires */
    step(&p, 0, 0, 0, 0, 0.05, &a);
    assert(a.nstart == 0 && a.nstop == 0 && a.nfire == 0);
    /* engine spins up: the while event starts, gain rises with N1, pitch follows N1 */
    step(&p, 10, 25, 0, 0, 0.05, &a);
    assert(a.nstart == 1 && a.start[0] == 0);
    g_idle = fs_layer_gain(&p, 0, 1, 10.0);
    step(&p, 20, 60, 0, 0, 0.05, &a);
    g_full = fs_layer_gain(&p, 0, 1, 10.0);
    assert(g_idle > 0.0f && g_full > g_idle && fabsf(g_full - powf(10.0f, -6.0f / 20.0f) * sinf(3.14159265f * (10.0f / 300.0f) * 0.5f + 0.0f) * 0) < 10.0f);
    assert(fabsf(fs_layer_cents(&p, 0) - (-1200.0f + 240.0f)) < 0.5f);
    /* heard outside only: no gain from the cockpit view; far away: silent */
    assert(fs_layer_gain(&p, 0, 0, 10.0) == 0.0f && fs_layer_gain(&p, 0, 1, 400.0) == 0.0f);
    /* setting: -50 halves the gain */
    p.src[7].value = -50.0;
    assert(fabsf(fs_layer_gain(&p, 0, 1, 10.0) - 0.5f * g_full) < 1e-4f);
    p.src[7].value = 0.0;
    /* derivative follows N1 */
    for (i = 0; i < 20; ++i) step(&p, 20 + i, 60, 0, 0, 0.1, &a);
    assert(p.src[2].value > 5.0 && p.src[2].value < 10.5);
    /* engine stops: event stops */
    step(&p, 0, 0, 0, 0, 0.1, &a);
    assert(a.nstop == 1 && a.stop[0] == 0);

    /* APU shut-down click only while N falls through 75..95 */
    for (i = 0; i <= 100; i += 5) { step(&p, 0, 0, i, 0, 0.5, &a); assert(!fired(&a, 1)); }
    for (i = 100; i >= 60; i -= 2) { step(&p, 0, 0, i, 0, 0.5, &a); if (fired(&a, 1)) break; }
    assert(i <= 95 && i >= 75);

    /* flap notch: once per detent reached, again after leaving and coming back */
    step(&p, 0, 0, 0, 0.2, 0.1, &a); assert(!fired(&a, 2));
    step(&p, 0, 0, 0, 0.5, 0.1, &a); assert(fired(&a, 2));
    step(&p, 0, 0, 0, 0.505, 0.1, &a); assert(!fired(&a, 2));
    step(&p, 0, 0, 0, 0.7, 0.1, &a); assert(!fired(&a, 2));
    step(&p, 0, 0, 0, 0.5, 0.1, &a); assert(fired(&a, 2));

    /* a dataref control: the first value is learned, a 0 -> 1 throw clicks */
    assert(!fs_ctrl_changed(&p.ctrl[1], 0.0) && !fs_ctrl_changed(&p.ctrl[1], 0.2) && fs_ctrl_changed(&p.ctrl[1], 1.0));
    assert(!fs_ctrl_changed(&p.ctrl[1], 1.0) && fs_ctrl_changed(&p.ctrl[1], 0.0));
    free(text);
}

/* Pack version 2: FlyByWire L:vars with a fallback, sums, absolute values, the spool mapping, chg, filters. */
static const char *pack_v2 =
    "A380X-FBW-SOUND 2\n"
    "SRC ACX dref a380x/xp12/elec/bus/ac1_powered -1 1\n"
    "SRC AC1 lvar A32NX_ELEC_AC_1_BUS_IS_POWERED ACX 1\n"
    "SRC EPUMP lvar A32NX_HYD_YA_EPUMP_RPM - 1\n"
    "SRC K1 dref a380x/xp12/elec/contactor/990XG1 -1 1\n"
    "SRC K2 dref a380x/xp12/elec/contactor/990XG2 -1 1\n"
    "SRC KSUM sum 1 K1 K2\n"
    "SRC FLAPR dref sim/flightmodel2/controls/flap1_deploy_ratio -1 1\n"
    "SRC FLAPRD deriv FLAPR 0.1\n"
    "SRC FLAPMV abs FLAPRD 10000\n"
    "SRC N2X dref sim/flightmodel2/engines/N2_percent 0 1\n"
    "SRC RUN dref sim/flightmodel/engine/ENGN_running 0 1\n"
    "SRC THR dref sim/flightmodel/engine/ENGN_thro_use 0 1\n"
    "SRC N2 spool N2X RUN THR 63.7 100 98 63.7\n"
    "CLIP clips/a.wav 1 48000 1\n"
    "EVENT frontcabfan while systems\n"
    "COND AC1 ge 0.5\n"
    "LAYER 0 0 0 0 1 1 20 0\n"
    "CURVE N2 lpf 2 0 0 0 100 80 0\n"
    "CURVE N2 lpf 2 0 0 0 100 40 0\n"
    "CURVE N2 hpf 3 0 -100 0 30 -100 0 70 50 0\n"
    "END\n"
    "EVENT contactor enter systems\n"
    "COND KSUM chg\n"
    "LAYER 0 0 0 0 1 1 3 0\n"
    "END\n"
    "EVENT flaps380 while systems\n"
    "COND FLAPMV ge 1\n"
    "LAYER 0 0 0 1 1 1 30 0\n"
    "END\n";

static void step_v2(FsPack *p, double acx, double ac1_lvar, double k1, double k2, double flap, double n2, double run,
                    double thr, double dt, FsActions *a)
{
    double raw[FS_MAX_SRC];
    int i;
    for (i = 0; i < FS_MAX_SRC; ++i) raw[i] = NAN;
    raw[0] = acx; raw[1] = ac1_lvar; raw[2] = NAN; raw[3] = k1; raw[4] = k2; raw[6] = flap; raw[9] = n2; raw[10] = run; raw[11] = thr;
    fs_sources_update(p, raw, dt);
    fs_step(p, a);
}

static void test_v2(void)
{
    static FsPack p;
    char *text = strdup(pack_v2);
    FsActions a;
    float lpf, hpf;
    int i, fires;
    assert(fs_parse(&p, text));
    assert(p.nsrc == 13 && p.nevent == 3 && p.layer[0].has_filter && !p.layer[1].has_filter);
    assert(p.src[1].kind == FS_SRC_LVAR && p.src[1].a == 0 && p.src[2].a == -1 && p.src[5].nin == 2 && p.src[12].kind == FS_SRC_SPOOL);
    assert(p.cond[1].op == FS_OP_CHG && p.cond[1].n == 0);

    /* L:var answered by FlyByWire: its value; missing: the fallback dataref; no fallback: 0 */
    step_v2(&p, 0, 1, 0, 0, 0, 0, 0, 0, 0.05, &a);
    assert(p.src[1].value == 1.0 && p.src[2].value == 0.0 && a.nstart == 1 && a.start[0] == 0);
    step_v2(&p, 0, NAN, 0, 0, 0, 0, 0, 0, 0.05, &a);
    assert(p.src[1].value == 0.0 && a.nstop == 1);
    step_v2(&p, 1, NAN, 0, 0, 0, 0, 0, 0, 0.05, &a);
    assert(p.src[1].value == 1.0 && a.nstart == 1);

    /* chg: learned at load, then one click per contactor change (either contactor) */
    for (fires = 0, i = 0; i < 6; ++i) {
        static const double k1[] = {0, 1, 1, 1, 0, 0}, k2[] = {0, 0, 0, 1, 1, 1};
        step_v2(&p, 1, NAN, k1[i], k2[i], 0, 0, 0, 0, 0.05, &a);
        fires += fired(&a, 1);
    }
    assert(fires == 3);   /* 0->1 (K1), K2 0->1, K1 1->0 (the last two on successive frames) */

    /* |d/dt flap ratio| > 1e-4 / s: flaps moving */
    for (i = 0; i < 20; ++i) step_v2(&p, 1, NAN, 0, 1, 0.01 * i, 0, 0, 0, 0.05, &a);
    assert(p.src[8].value > 1.0 && p.event[2].active);
    for (i = 0; i < 40; ++i) step_v2(&p, 1, NAN, 0, 1, 0.2, 0, 0, 0, 0.05, &a);
    assert(p.src[8].value < 1.0 && !p.event[2].active);

    /* spool: identity at the default idle; X-Plane's idle at 97 % N2 is learned and mapped to 63.7 */
    step_v2(&p, 1, NAN, 0, 1, 0.2, 40, 0, 0, 0.05, &a);
    assert(fabs(p.src[12].value - 40.0) < 1e-9);
    for (i = 0; i < 400; ++i) step_v2(&p, 1, NAN, 0, 1, 0.2, 97, 1, 0, 0.05, &a);   /* 20 s steady at idle */
    printf("spool: learned X-Plane idle N2 %.2f -> %.2f\n", p.src[12].learn, p.src[12].value);
    assert(fabs(p.src[12].learn - 97.0) < 0.3 && fabs(p.src[12].value - 63.7) < 0.3);
    step_v2(&p, 1, NAN, 0, 1, 0.2, 48.5, 1, 0, 0.05, &a);   /* a start half way to idle */
    assert(fabs(p.src[12].value - 63.7 * 48.5 / p.src[12].learn) < 0.05);
    step_v2(&p, 1, NAN, 0, 1, 0.2, 100, 1, 0.9, 0.05, &a);   /* full: 98, nothing learned above idle */
    assert(fabs(p.src[12].value - 98.0) < 0.05 && fabs(p.src[12].learn - 97.0) < 0.3);
    p.src[12].primed = 0;   /* a reset keeps the learned idle */
    step_v2(&p, 1, NAN, 0, 1, 0.2, 97, 0, 0, 0.05, &a);
    assert(fabs(p.src[12].value - 63.7) < 0.3);

    /* filters: LPF curves summed and clamped, HPF curve, Audiokinetic's cutoff table */
    p.src[12].value = 50.0;   /* LPF 40 + 20; HPF curve -25: clamped to 0 */
    fs_layer_filter(&p, 0, &lpf, &hpf);
    assert(fabsf(lpf - 60.0f) < 1e-3f && hpf == 0.0f);
    p.src[12].value = 60.0;   /* LPF 48 + 24; HPF -100 + 150 * 0.75 */
    fs_layer_filter(&p, 0, &lpf, &hpf);
    assert(fabsf(lpf - 72.0f) < 1e-3f && fabsf(hpf - 12.5f) < 1e-3f);
    p.src[12].value = 100.0;
    fs_layer_filter(&p, 0, &lpf, &hpf);
    assert(lpf == 100.0f && fabsf(hpf - 50.0f) < 1e-3f);
    p.src[12].value = 10.0;
    fs_layer_filter(&p, 0, &lpf, &hpf);
    assert(fabsf(lpf - 12.0f) < 1e-3f && hpf == 0.0f);
    {
        static const float v[] = {0, 15, 30, 31, 40, 45, 50, 60, 70, 80, 90, 99, 100};
        static const float hz[] = {20000, 13500, 7000, 6422, 2957, 1922, 1249, 528, 223, 94, 40, 18, 17};
        for (i = 0; i < 13; ++i) {
            float got = fs_wwise_cutoff_hz(v[i]);
            assert(fabsf(got - hz[i]) <= 0.006f * hz[i] + 0.5f);
        }
        assert(fs_wwise_cutoff_hz(-5.0f) == 20000.0f && fs_wwise_cutoff_hz(NAN) == 20000.0f && fs_wwise_cutoff_hz(120.0f) == 17.0f);
    }
    free(text);
}

/* Touchdown: the sink rate latched when the wheels touch picks hard or medium, once (no medium after a hard one). */
static void test_touchdown(void)
{
    static FsPack p;
    char text[] = "A380X-FBW-SOUND 2\n"
                  "SRC GND dref sim/flightmodel/failures/onground_any -1 1\n"
                  "SRC VS dref sim/flightmodel/position/local_vy -1 196.850394\n"
                  "SRC TD latch VS GND\n"
                  "CLIP clips/a.wav 1 48000 0\n"
                  "EVENT hard enter environment\nCOND GND ge 0.5\nCOND TD le -351\nLAYER 0 0 0 0 1 1 20 0\nEND\n"
                  "EVENT medium enter environment\nCOND GND ge 0.5\nCOND TD in -350 -151\nLAYER 0 0 0 0 1 1 20 0\nEND\n";
    /* sink rate (m/s), whether the gear stops it on the touchdown frame itself, the sounds expected */
    static const struct { double sink_ms; int abrupt, hard, medium; } cases[] = {
        {-2.3, 0, 1, 0}, {-1.3, 0, 0, 1}, {-0.4, 0, 0, 0}, {-2.3, 1, 1, 0}, {-1.3, 1, 0, 1} };
    FsActions a;
    int c, i;
    assert(fs_parse(&p, text) && p.src[2].kind == FS_SRC_LATCH);
    for (c = 0; c < 5; ++c) {
        int hard = 0, medium = 0;
        for (i = 0; i < 300; ++i) {   /* 5 s in the air, the touchdown, the sink rate decaying to 0 over 1 s, 4 s rolling */
            double vs = i < 100 ? cases[c].sink_ms : cases[c].abrupt || i >= 160 ? 0.0 : cases[c].sink_ms * (160 - i) / 60.0;
            double raw[3] = { i >= 100, vs, NAN };
            fs_sources_update(&p, raw, 1.0 / 60.0);
            fs_step(&p, &a);
            hard += fired(&a, 0);
            medium += fired(&a, 1);
        }
        assert(hard == cases[c].hard && medium == cases[c].medium);
    }
}

static void test_shapes_and_errors(void)
{
    static FsPack p;
    char bad1[] = "A380X-FBW-SOUND 3\nCLIP clips/a.wav 1 48000 0\nEVENT e while apu\nEND\n";
    char bad4[] = "A380X-FBW-SOUND 2\nSRC A lvar X NOPE 1\n";
    char bad5[] = "A380X-FBW-SOUND 2\nSRC A dref x -1 1\nSRC B spool A A A 63.7 100 98 100\n";
    char bad6[] = "A380X-FBW-SOUND 2\nSRC A dref x -1 1\nCLIP clips/a.wav 1 48000 0\nEVENT e while apu\nLAYER 0 0 0 1 1 1 3 0\n"
                  "CURVE A echo 2 0 0 0 1 1 0\nEND\n";
    char bad2[] = "A380X-FBW-SOUND 1\nCLIP ../x.wav 1 48000 0\nEVENT e while apu\nEND\n";
    char bad3[] = "A380X-FBW-SOUND 1\nLAYER 0 0 0 1 1 1 3 0\n";
    float x[3] = {0, 50, 100}, y[3] = {-1, 0, 0};
    unsigned char s[3] = {7, 0, 0};
    assert(!fs_parse(&p, bad1) && !fs_parse(&p, bad2) && !fs_parse(&p, bad3) && p.error[0]);
    assert(!fs_parse(&p, bad4) && !fs_parse(&p, bad5) && !fs_parse(&p, bad6));
    assert(fabsf(fs_points_eval(3, x, y, s, 25.0f) + 0.5f) < 1e-5f);        /* SCurve midpoint */
    assert(fs_points_eval(3, x, y, s, -10.0f) == -1.0f && fs_points_eval(3, x, y, s, 500.0f) == 0.0f);
    s[0] = 9;
    assert(fs_points_eval(3, x, y, s, 49.0f) == -1.0f);                     /* Constant holds */
    assert(fabsf(fs_shape(1, 0.5f) - 0.875f) < 1e-6f && fabsf(fs_shape(2, 0.5f) - 0.125f) < 1e-6f);
}

static void test_wav(void)
{
    unsigned char b[44 + 8];
    const unsigned char *data;
    uint32_t bytes;
    int channels, rate;
    memset(b, 0, sizeof(b));
    memcpy(b, "RIFF", 4); b[4] = 44; memcpy(b + 8, "WAVEfmt ", 8); b[16] = 16; b[20] = 1; b[22] = 2;
    b[24] = 0x80; b[25] = 0xBB; b[34] = 16; memcpy(b + 36, "data", 4); b[40] = 8;
    assert(fs_parse_wav(b, sizeof(b), &data, &bytes, &channels, &rate) && channels == 2 && rate == 48000 && bytes == 8);
    b[34] = 8;
    assert(!fs_parse_wav(b, sizeof(b), &data, &bytes, &channels, &rate));
}

/* The engines' layers: which engine, which way they radiate, what is heard inside; clip RMS, the make-up gain and its smoothing. */
static void test_level(void)
{
    static FsPack p;
    static const char *text0 =
        "A380X-FBW-SOUND 2\n"
        "SRC N1_0 dref sim/flightmodel2/engines/N1_percent 0 1\n"
        "SRC N2_1 dref sim/flightmodel2/engines/N2_percent 1 1\n"
        "SRC REV_1 dref sim/flightmodel2/engines/thrust_reverser_deploy_ratio 1 100\n"
        "SRC TAS dref sim/flightmodel/position/true_airspeed -1 1.94384\n"
        "SRC SND_INT_ENGINE setting interior_engine_volume 0\nSRC SND_EXT_MASTER setting exterior_volume 0\n"
        "CLIP clips/a.wav 1 48000 1\nCLIP clips/b.wav 1 48000 1\nCLIP clips/c.wav 1 48000 1\n"
        "EVENT Engine_2_FrontExt while engines\nCOND N1_0 gt 0.05\n"
        "LAYER 0 -6 0 1 0 1 300 0\nCURVE SND_EXT_MASTER vol 3 -50 -0.5 0 0 0 0 50 0.5 0\n"
        "LAYER 0 -6 0 1 1 1 300 0\nLAYER 1 -6 0 1 0 1 300 0\nEND\n"
        "EVENT Engine_2_FF while engines\nCOND N1_0 gt 0.05\nLAYER 1 -6 0 1 0 1 300 0\nEND\n"
        "EVENT Engine_2_Rear while engines\nCOND N1_0 gt 0.05\nLAYER 2 -6 0 1 0 1 300 0\n"
        "LAYER 2 -6 0 0 1 0 300 0\nCURVE TAS vol 2 100 0 0 480 -0.9 0\nLAYER 2 -6 0 1 0 1 300 0\nCURVE REV_1 vol 2 0 -1 0 100 0 0\nEND\n"
        "EVENT Engine_2_Start while engines\nCOND N1_0 gt 0.05\nLAYER 0 -6 0 0 1 0 300 0\nEND\n"
        "EVENT apuwhineext while apu\nCOND N1_0 gt 0.05\nLAYER 0 -6 0 1 0 1 300 0\nEND\n"
        "EVENT cockpitwind while environment\nCOND TAS gt 30\nLAYER 0 -6 0 0 1 0 300 0\nEND\n"
        "EVENT Engine_2_Front while engines\nCOND N1_0 gt 0.05\nLAYER 0 -6 0 0 1 0 300 0\nCURVE SND_INT_ENGINE vol 3 -50 -0.5 0 0 0 0 50 0.5 0\nEND\n";
    char *text = strdup(text0);
    unsigned char pcm[8];
    float full = powf(10.0f, -6.0f / 20.0f), m, hz;
    assert(fs_parse(&p, text));
    /* before: an outside-only layer is silent from the cockpit */
    assert(fs_layer_gain(&p, 0, 0, -1.0) == 0.0f && fs_layer_gain(&p, 0, 1, -1.0) > 0.0f);
    /* the outside-only layers of all engine events are heard inside at the bleed gain, outside unchanged; a layer that the
     * _FF event plays already stays silent in _FrontExt */
    assert(fs_set_engine_layers(&p, 0.5f) == 4);
    assert(p.layer[0].bleed == 0.5f && p.layer[1].bleed == 0.0f && p.layer[2].bleed == 0.0f && !p.layer[2].outside && p.layer[3].bleed == 0.5f && p.layer[4].bleed == 0.5f);
    assert(fabsf(fs_layer_gain(&p, 0, 0, -1.0) - 0.5f * full) < 1e-5f && fabsf(fs_layer_gain(&p, 0, 1, -1.0) - full) < 1e-5f);
    assert(fabsf(fs_layer_gain(&p, 1, 0, -1.0) - full) < 1e-5f);                  /* inside and outside: as before */
    assert(fs_layer_gain(&p, 2, 1, -1.0) == 0.0f && fs_layer_gain(&p, 5, 1, -1.0) == 0.0f && fs_layer_gain(&p, 8, 0, -1.0) == 0.0f);   /* the APU: not let in */
    /* which engine and which way: fan ahead, jet behind, growl, starter and reverser all round */
    assert(p.layer[0].engine == 1 && p.layer[0].way == EA_FRONT && p.layer[3].way == EA_ROUND && p.layer[3].growl && !p.layer[0].growl);
    assert(p.layer[4].way == EA_JET && p.layer[6].way == EA_ROUND && p.layer[6].rev_src == fs_find_src(&p, "REV_1") && p.layer[4].rev_src == -1);
    assert(p.layer[7].n2_src == fs_find_src(&p, "N2_1") && p.layer[4].n2_src == -1 && p.layer[8].engine == -1 && !p.layer[8].wind && p.layer[9].wind);
    /* the airspeed fade: the pack's own curve (-20 dB here) leaves nothing to do, no curve all of it */
    assert(p.layer[4].tas_fade == 1.0f && p.layer[5].tas_fade == 0.0f);
    /* heard inside, an outside layer follows the pilot's volume for inside, not the one for outside */
    p.src[fs_find_src(&p, "SND_INT_ENGINE")].value = -50.0;
    assert(fabsf(fs_layer_gain(&p, 0, 0, -1.0) - 0.25f * full) < 1e-5f && fabsf(fs_layer_gain(&p, 0, 1, -1.0) - full) < 1e-5f);
    p.src[fs_find_src(&p, "SND_INT_ENGINE")].value = 0.0; p.src[fs_find_src(&p, "SND_EXT_MASTER")].value = -50.0;
    assert(fabsf(fs_layer_gain(&p, 0, 0, -1.0) - 0.5f * full) < 1e-5f && fabsf(fs_layer_gain(&p, 0, 1, -1.0) - 0.5f * full) < 1e-5f);
    /* with the scale of that volume, not of the one for outside; and the part of a gain that is the pilot's */
    p.src[fs_find_src(&p, "SND_EXT_MASTER")].value = 0.0; p.src[fs_find_src(&p, "SND_INT_ENGINE")].value = -50.0;
    p.curve[0].y[0] = -0.75f;   /* outside: -12 dB at the end of the slider, inside -6 dB */
    assert(p.int_engine_curve == 3 && p.curve[3].src == p.src_int_engine);
    assert(fabsf(fs_layer_gain(&p, 0, 0, -1.0) - 0.25f * full) < 1e-5f && fabsf(fs_layer_pilot(&p, 0, 0) - 0.5f) < 1e-5f && fs_layer_pilot(&p, 0, 1) == 1.0f && fs_layer_pilot(&p, 1, 0) == 1.0f);
    p.src[fs_find_src(&p, "SND_EXT_MASTER")].value = -50.0; assert(fabsf(fs_layer_pilot(&p, 0, 1) - 0.25f) < 1e-5f && fabsf(fs_layer_gain(&p, 0, 1, -1.0) - 0.25f * full) < 1e-5f);
    p.src[fs_find_src(&p, "SND_EXT_MASTER")].p[0] = -50.0; assert(fs_layer_pilot(&p, 0, 1) == 1.0f);   /* another middle */
    p.int_engine_curve = -1; assert(fabsf(fs_layer_gain(&p, 0, 0, -1.0) - 0.125f * full) < 1e-5f);     /* a pack without an inside layer: the outside scale */
    /* clip RMS: channels averaged (+0.5 / -0.5 full scale in opposite channels cancel; a square wave of 0.5 is 0.5) */
    pcm[0] = 0x00; pcm[1] = 0x40; pcm[2] = 0x00; pcm[3] = 0xC0; pcm[4] = 0x00; pcm[5] = 0x40; pcm[6] = 0x00; pcm[7] = 0xC0;
    assert(fs_clip_rms(pcm, 8, 2, 48000, NULL) == 0.0f);
    assert(fabsf(fs_clip_rms(pcm, 8, 1, 48000, NULL) - 0.5f) < 1e-6f);
    assert(fs_clip_rms(NULL, 8, 1, 48000, &hz) == 0.0f && hz == 0.0f && fs_clip_rms(pcm, 1, 1, 48000, NULL) == 0.0f);
    /* make-up: (knee - level) * (1 - 1 / ratio), capped; nothing at or above the knee */
    assert(fs_makeup_db(FS_MAKEUP_KNEE_DB) == 0.0f && fs_makeup_db(0.0f) == 0.0f);
    assert(fabsf(fs_makeup_db(-32.5f) - 13.5f) < 1e-4f);   /* cockpit idle (measured pack level) */
    assert(fabsf(fs_makeup_db(-18.8f) - 5.28f) < 1e-3f);   /* cruise */
    assert(fs_makeup_db(-120.0f) == FS_MAKEUP_MAX_DB && fs_makeup_db(NAN) == FS_MAKEUP_MAX_DB);
    /* the louder the pack, the louder the result (no inversion) */
    for (m = -60.0f; m < 0.0f; m += 0.5f) assert(m + fs_makeup_db(m) < m + 0.5f + fs_makeup_db(m + 0.5f));
    /* smoothing: first value taken directly, down fast (0.15 s), up slowly (1.5 s) */
    assert(fs_makeup_step(NAN, 12.0f, 0.05) == 12.0f && fs_makeup_step(12.0f, 0.0f, 0.0) == 12.0f);
    m = 12.0f;
    { int i; for (i = 0; i < 10; ++i) m = fs_makeup_step(m, 0.0f, 0.05); }   /* 0.5 s */
    assert(m < 0.5f);
    m = 0.0f;
    { int i; for (i = 0; i < 10; ++i) m = fs_makeup_step(m, 12.0f, 0.05); }  /* 0.5 s */
    assert(m > 2.5f && m < 4.0f);
    free(text);
}

/* The RMS frequency of a clip; a loop whose end does not meet its start is closed, a good one is left alone. */
static void test_loops(void)
{
    static int16_t x[24000], y[24000];
    uint32_t bytes = sizeof(x), i;
    float hz;
    int step, most = 0;
    for (i = 0; i < 24000; ++i) x[i] = (int16_t)(8000.0 * sin(6.283185307179586 * 120.0 * i / 48000.0));   /* 60 whole turns */
    memcpy(y, x, sizeof(x));
    assert(fs_clip_rms((unsigned char *)x, bytes, 1, 48000, &hz) > 0.17f && fabsf(hz - 120.0f) < 0.5f);
    assert(!fs_close_loop((unsigned char *)x, &bytes, 1, 48000) && bytes == sizeof(x) && !memcmp(x, y, sizeof(x)));
    for (i = 0; i < 24000; ++i) x[i] = (int16_t)(8000.0 * sin(6.283185307179586 * 120.5 * i / 48000.0 + 1.5));   /* ends in the wrong place */
    assert(fs_close_loop((unsigned char *)x, &bytes, 1, 48000) && bytes == sizeof(x) - 2u * 960u);
    for (i = 0; i < bytes / 2; ++i) { step = abs(x[(i + 1) % (bytes / 2)] - x[i]); if (step > most) most = step; }
    assert(most < 400);   /* the tone itself moves up to 126 a sample, twice that where two of them cross */
    bytes = 400;
    assert(!fs_close_loop((unsigned char *)x, &bytes, 1, 48000) && bytes == 400);   /* too short to touch */
}

/* A full table of controls is taken, one more refuses the whole pack (so tools/fbw_switch_clicks.py counts them); a lever
 * with three positions clicks once per step. */
static void test_controls(void)
{
    static FsPack p;
    static char text[(FS_MAX_CTRL + 4) * 64];
    static const struct { double value; int click; } steps[] = {{1, 0}, {1, 0}, {2, 1}, {2, 0}, {1, 1}, {0, 1}, {2, 1}, {NAN, 0}, {2, 0}};
    int extra, i, n;
    for (extra = 1; extra >= 0; --extra) {
        n = snprintf(text, sizeof(text), "A380X-FBW-SOUND 2\nEVENT lswitch control cockpit_controls\n");
        for (i = 0; i < FS_MAX_CTRL + extra; ++i)
            n += snprintf(text + n, sizeof(text) - (size_t)n, "CTRL change dref sim/test/switch%d -1 0 2.5 -27.6\n", i);
        snprintf(text + n, sizeof(text) - (size_t)n, "END\n");
        assert(fs_parse(&p, text) == !extra);
        assert(extra ? strstr(p.error, "too many controls") != NULL : p.nctrl == FS_MAX_CTRL && p.event[0].nctrl == FS_MAX_CTRL);
    }
    for (i = 0; i < (int)(sizeof(steps) / sizeof(steps[0])); ++i) assert(fs_ctrl_changed(&p.ctrl[0], steps[i].value) == steps[i].click);
}
static void test_real(const char *path)
{
    static FsPack p;
    FILE *f = fopen(path, "rb");
    char *text;
    long n;
    int i, e = -1, loops = 0, ctrls = 0;
    double raw[FS_MAX_SRC];
    FsActions a;
    if (!f) { printf("real pack %s not found\n", path); return; }
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    text = malloc((size_t)n + 1);
    assert(text && fread(text, 1, (size_t)n, f) == (size_t)n);
    text[n] = 0;
    fclose(f);
    if (!fs_parse(&p, text)) { printf("%s\n", p.error); exit(1); }
    for (i = 0; i < p.nevent; ++i) if (!strcmp(p.event[i].name, "Engine_1_FrontExt")) e = i;
    for (i = 0; i < p.nclip; ++i) loops += p.clip[i].loop;
    for (i = 0; i < p.nctrl; ++i) ctrls += p.ctrl[i].is_cmd;
    printf("real pack: %d events, %d layers, %d curves, %d clips (%d loops), %d controls (%d commands), %d sources\n",
           p.nevent, p.nlayer, p.ncurve, p.nclip, loops, p.nctrl, ctrls, p.nsrc);
    {
        int filtered = 0, lvars = 0;
        for (i = 0; i < p.nlayer; ++i) filtered += p.layer[i].has_filter;
        for (i = 0; i < p.nsrc; ++i) lvars += p.src[i].kind == FS_SRC_LVAR;
        printf("  %d layers with Wwise LPF/HPF curves, %d FlyByWire L:var sources\n", filtered, lvars);
    }
    assert(e >= 0);
    {
        static const double n1s[] = {0.0, 20.0, 50.0, 85.0};
        static const char *const names[] = {"off", "idle", "50% N1", "take-off"};
        int k;
        for (k = 0; k < 4; ++k) {
            float sum = 0.0f;
            for (i = 0; i < FS_MAX_SRC; ++i) raw[i] = 0.0;
            for (i = 0; i < p.nsrc; ++i) {
                if (!strncmp(p.src[i].name, "N1_", 3)) raw[i] = n1s[k];
                if (!strncmp(p.src[i].name, "N2X_", 4)) raw[i] = n1s[k] > 0 ? 60.0 + n1s[k] * 0.4 : 0.0;
            }
            fs_sources_update(&p, raw, 0.05);
            fs_step(&p, &a);
            for (i = 0; i < p.event[e].nlayers; ++i) sum += fs_layer_gain(&p, p.event[e].first_layer + i, 1, 40.0);
            printf("  Engine_1_FrontExt at %-8s: summed layer gain %.3f\n", names[k], sum);
            if (k == 0) assert(sum < 0.02f);
        }
    }
    free(text);
}

/* What only our own set uses (tools/build_own_sounds.py): a source that lags, FILL, and parts that set off and arrive. */
static void test_own_words(void)
{
    static FsPack p;
    static const double way[] = {0.0, 0.0, 0.1, 0.1, 0.5, 0.4999, 0.9, 0.995, 1.0, 1.0, 0.985, 1.0, 0.8, 0.5, 0.6, 0.0, 0.0, NAN, 1.0};
    /*                           learned   sets off, a stop on the way    there         no news        back   on, back      a jump: both */
    static const int up[] =     {0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1}, down[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0},
                     top[] =    {0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}, bottom[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0};
    double raw[2] = {0.0, 0.0};
    int i;
    assert(fs_parse(&p, strdup("A380X-FBW-SOUND 2\nSRC A dref sim/test/a -1 1\nSRC B lag A 0.5\nCLIP c.wav 1 48000 0\nEVENT guard control cockpit_controls\nFILL\n"
        "LAYER 0 0 0 0 1 0 6 0\nCTRL rise dref sim/test/g -1 0 0 0\nCTRL fall dref sim/test/g -1 0 0 0\nCTRL top dref sim/test/g -1 0 0 0\nCTRL bottom dref sim/test/g -1 0 0 0\nEND\n"
        "EVENT other control systems\nLAYER 0 0 0 0 1 0 6 0\nCTRL press cmd sim/test/c 0 0 0\nEND\n")));
    assert(p.nctrl == 5 && p.event[0].fill && !p.event[1].fill);
    assert(p.ctrl[0].edge == FS_CTRL_RISE && p.ctrl[1].edge == FS_CTRL_FALL && p.ctrl[2].edge == FS_CTRL_TOP && p.ctrl[3].edge == FS_CTRL_BOTTOM && p.ctrl[4].edge == FS_CTRL_PRESS);
    for (i = 0; i < (int)(sizeof(way) / sizeof(way[0])); ++i) {
        assert(fs_ctrl_changed(&p.ctrl[0], way[i]) == up[i]); assert(fs_ctrl_changed(&p.ctrl[1], way[i]) == down[i]);
        assert(fs_ctrl_changed(&p.ctrl[2], way[i]) == top[i]); assert(fs_ctrl_changed(&p.ctrl[3], way[i]) == bottom[i]);
    }
    p.ctrl[2].primed = 0; assert(!fs_ctrl_changed(&p.ctrl[2], 1.0));   /* there already when the aircraft loads */
    fs_sources_update(&p, raw, 0.02); assert(p.src[1].value == 0.0);
    raw[0] = 1.0;
    for (i = 0; i < 25; ++i) fs_sources_update(&p, raw, 0.02);         /* one time constant */
    assert(fabs(p.src[1].value - (1.0 - exp(-1.0))) < 1e-6 && p.src[0].value == 1.0);
    for (i = 0; i < 500; ++i) fs_sources_update(&p, raw, 0.02);
    assert(fabs(p.src[1].value - 1.0) < 1e-6);
    p.src[1].primed = 0; raw[0] = 0.3; fs_sources_update(&p, raw, 0.02); assert(p.src[1].value == 0.3);   /* a new flight: at once */
    assert(!fs_parse(&p, strdup("A380X-FBW-SOUND 2\nSRC B lag NOTHING 0.5\n")));
}

int main(int argc, char **argv)
{
    test_inline();
    test_v2();
    test_touchdown();
    test_shapes_and_errors();
    test_wav();
    test_level();
    test_loops();
    test_controls();
    test_own_words();
    if (argc > 1) test_real(argv[1]);
    puts("FBW sound core: pack parsing (v1, v2), curves (Wwise shapes), WAV, while / enter / detent / chg triggers, "
         "derivative, L:var fallback, sum, abs, spool idle learning, touchdown latch, LPF / HPF sums and cutoffs, view and distance gain, "
         "settings, dataref clicks, the table of controls, engine layers (way, heard inside, doubled copies, airspeed), loops closed, clip RMS, make-up gain and smoothing passed");
    return 0;
}
