/* SPDX-License-Identifier: GPL-3.0-or-later
 * What may go wrong around the engines' sound: X-Plane plays nothing for a while, FMOD refuses or has few voices, the pack is
 * half there, the camera is nowhere, time runs faster, the pilot pauses, changes the view or the volumes. Every check looks at
 * what the mock X-Plane is told to play (test_sound_mock.h), with a small pack of four engines written here.
 * Run: test_part_engine_faults <scratch folder> [<name of one check>] */
#include "test_sound_mock.h"

/* ---- a small pack ---- */
enum { LOW, MID, FAN, HUM, WIND, ROAR, ONCE, CLICK, CLIPS };
static const char *const clip_name[CLIPS] = {"low", "mid", "fan", "hum", "wind", "roar", "once", "click"};
static char plane[1100];
static const char *scratch;
static int gap, uneven, starter;   /* the recordings of the pack leave a hole at half thrust; engine 1's are 7 dB louder; it has a starter's whine */
static void lay_clip(int c)
{
    static const double hz[CLIPS] = {120.0, 400.0, 1000.0, 250.0, 600.0, 500.0, 300.0, 2000.0};
    char path[1400];
    snprintf(path, sizeof(path), "%s/sounds/fbw/clips/%s.wav", plugin_root, clip_name[c]);
    write_tone(path, 1, c == CLICK ? 960 : 4800, hz[c], 8000.0);
}
static void lose_clip(int c) { char path[1400]; snprintf(path, sizeof(path), "%s/sounds/fbw/clips/%s.wav", plugin_root, clip_name[c]); remove(path); }
static void write_pack(void)
{
    static const float at[4][3] = {{-25.7f, -1.46f, 0.38f}, {-14.86f, -2.02f, -7.15f}, {14.86f, -2.02f, -7.15f}, {25.7f, -1.46f, 0.38f}};
    static const char *const in = "CURVE SND_INT_ENGINE vol 3 -50 -0.498813 0 0 0 0 50 0.498813 0\n", *const out = "CURVE SND_EXT_MASTER vol 3 -50 -0.748811 0 0 0 0 50 0.369043 0\n";
    const char *const rise = gap ? "vol 5 0 -0.98 0 28 -0.7 0 52 -0.86 0 66 -0.4 0 84 0 0" : "vol 2 0 -0.95 0 84 0 0";
    char path[1400];
    FILE *f;
    int e, c;
    snprintf(plane, sizeof(plane), "%s/plane", scratch);
    snprintf(plugin_root, sizeof(plugin_root), "%s/plugins/A380XAvionics", plane);
    mkdir(plane, 0755); make_folder(plane, "fmod"); make_folder(plane, "plugins"); make_folder(plane, "plugins/A380XAvionics");
    make_folder(plugin_root, "sounds"); make_folder(plugin_root, "sounds/fbw"); make_folder(plugin_root, "sounds/fbw/clips");
    write_text(plane, "fmod/A380X-XP12.snd", "A\n1000\nACF_SOUNDS\n");
    for (c = 0; c < CLIPS; ++c) lay_clip(c);
    snprintf(path, sizeof(path), "%s/sounds/fbw/events.txt", plugin_root);
    f = fopen(path, "w"); assert(f);
    fputs("A380X-FBW-SOUND 2\nSRC TAS dref sim/flightmodel/position/true_airspeed -1 1.94384\nSRC IAS dref sim/flightmodel/position/indicated_airspeed -1 1\n"
          "SRC OUTLET dref a380x/test/outlet -1 1\nSRC SND_INT_ENGINE setting interior_engine_volume 0\nSRC SND_EXT_MASTER setting exterior_volume 0\nSRC SND_INT_WIND setting interior_wind_volume 0\n", f);
    for (e = 0; e < 4; ++e) fprintf(f, "SRC N1_%d dref sim/flightmodel2/engines/N1_percent %d 1\nSRC N2_%d dref sim/flightmodel2/engines/N2_percent %d 1\n"
                                       "SRC REV_%d dref sim/flightmodel2/engines/thrust_reverser_deploy_ratio %d 100\n", e, e, e, e, e, e);
    for (c = 0; c < CLIPS; ++c) fprintf(f, "CLIP clips/%s.wav 1 48000 %d\n", clip_name[c], c < ONCE);
    for (e = 0; e < 4; ++e) {
        const int more = uneven && !e ? 7 : 0;
        fprintf(f, "EVENT Engine_%d_Front while engines\nEMIT %g %g %g\nCOND N2_%d gt 1\nLAYER %d %d 0 0 1 0 300 0\nCURVE N1_%d %s\n%s", e + 1, at[e][0], at[e][1], at[e][2], e, MID, more - 14, e, rise, in);
        fprintf(f, "LAYER %d %d 0 0 1 0 300 0\nCURVE N2_%d vol 2 0 -1 0 100 0 0\n%sEND\n", HUM, more - 34, e, in);
        fprintf(f, "EVENT Engine_%d_Rear while engines\nEMIT %g %g %g\nCOND N2_%d gt 1\nLAYER %d %d 0 0 1 0 300 0\nCURVE N1_%d vol 2 0 -0.95 0 84 0 0\n%sEND\n", e + 1, at[e][0], at[e][1], at[e][2], e, LOW, more - 14, e, in);
        fprintf(f, "EVENT Engine_%d_FrontExt while engines\nEMIT %g %g %g\nCOND N2_%d gt 1\nLAYER %d %d 0 1 0 1 12000 0\nCURVE N1_%d %s\nCURVE N1_%d pitch 2 0 -1200 0 100 1200 0\n%s"
                   "LAYER %d %d 0 1 0 1 12000 0\nCURVE N1_%d %s\n%sEND\n", e + 1, at[e][0], at[e][1], at[e][2], e, FAN, more - 14, e, rise, e, out, LOW, more - 14, e, rise, out);
        if (e == 1 || e == 2)   /* FlyByWire's reverser: 12 dB above the engine, half of that already at 40 % N1 */
            fprintf(f, "EVENT Engine_%d_Reverse while engines\nEMIT %g %g %g\nCOND N2_%d gt 1\nLAYER %d -2 0 1 0 1 12000 0\nCURVE REV_%d vol 3 0 -1 0 1 0 9 100 0 0\n"
                       "CURVE N1_%d vol 6 0 -1 9 18 -1 0 20.5 -0.874107 2 33 -0.645187 5 100.524 -0.043574 2 200 0.074801 0\n%sEND\n", e + 1, at[e][0], at[e][1], at[e][2], e, ROAR, e, e, out);
        fprintf(f, "EVENT Engine_%d_Start while engines\nEMIT %g %g %g\nCOND N2_%d ge %d\nLAYER %d 0 0 1 1 1 12000 0\nEND\n", e + 1, at[e][0], at[e][1], at[e][2], e, starter ? 1 : 30, starter ? ROAR : ONCE);
    }
    fprintf(f, "EVENT a380pack1ext while systems\nEMIT -0.44 -2.45 -17.38\nCOND OUTLET gt 0.5\nLAYER %d -10 0 1 0 1 3000 0\nATT 2 0 0 9 3000 0 9\nEND\n", HUM);
    fprintf(f, "EVENT cockpitwind380 while environment\nEMIT -0.69 1.31 -28.15\nCOND IAS ge 1\nLAYER %d -27 0 0 1 0 21 0\nCURVE IAS vol 3 0 -1 0 230 0 0 400 0 0\nCURVE SND_INT_WIND vol 3 -50 -0.498813 0 0 0 0 50 0.498813 0\nEND\n"
               "EVENT pb1on control cockpit_controls\nLAYER %d -3 0 0 1 1 3 0\nCTRL press cmd a380x/xp12/clock/chr_toggle 0.24 1.80 -28.03\nEND\n", WIND, CLICK);
    fclose(f);
}

/* ---- the scene ---- */
static void captain(void) { camera(-0.55f, 1.9f, -28.0f, 0); }
static void spotter(void) { camera(-60.0f, 0.0f, -30.0f, 1); }
static void seconds(float s, float dt) { int n = (int)(s / dt + 0.5f); frames(n > 0 ? n : 1, dt); }
static void begin(void)
{
    all_engines(0.0f, 0.0f, 0.0f);
    setf("sim/flightmodel/position/true_airspeed", -1, 0.0f); setf("sim/flightmodel/position/indicated_airspeed", -1, 0.0f);
    captain();
    fbs_start(); engsnd_start();
    seconds(3.5f, 0.05f);
}
static void end(void)
{
    fbs_stop();
    assert(live(-1, 0) == 0);
    assert(fbs.held == 0 && !strstr(last_log, "stay in memory"));   /* the samples went with the plugin */
#if MOCK_FMOD
    assert(dsps_live() == 0 && dsp_release_refused == 0);
#endif
    flypad_entries = 0; ++flypad_revision;
}
static int is_air(const MockChannel *c) { return c->data == fbs.clip[WIND].data || c->data == engsnd.loop[ES_AIR].pcm; }
static int is_pack(const MockChannel *c) { int k; for (k = 0; k < CLIPS; ++k) if (c->data == fbs.clip[k].data) return 1; return 0; }
static int muffled(const MockChannel *c) { return c->bus != (int)xplm_AudioInterior && !fbs.external; }   /* the outside bus inside */
/* What is heard now, dB re full scale: every loop, or the air alone. */
static float heard_db(int air)
{
    double p = 1e-12;
    int i;
    for (i = 0; i < 1024; ++i)
        if (channel[i].active && channel[i].loop && is_air(&channel[i]) == air) p += (double)channel[i].level * channel[i].level * (muffled(&channel[i]) ? FBS_MUFFLED : 1.0f);
    return (float)(10.0 * log10(p));
}
/* The same as an ear weighs it, dB(A); air 2: both. */
static float heard_dba(int air)
{
    static struct { const void *data; float band[ES_BANDS]; } known[64];
    double p = 1e-12;
    int i, k, b;
    for (i = 0; i < 1024; ++i) {
        const MockChannel *c = &channel[i];
        float power = 0.0f;
        if (!c->active || !c->loop || (air < 2 && is_air(c) != air)) continue;
        for (k = 0; k < 63 && known[k].data && known[k].data != c->data; ++k) {}
        if (known[k].data != c->data) { known[k].data = c->data; es_bands((const unsigned char *)c->data, c->samples * 2u * (uint32_t)c->channels, c->channels, c->rate, known[k].band); }
        for (b = 0; b < ES_BANDS; ++b) power += known[k].band[b];
        if (power > 0.0f) p += (double)c->level * c->level * es_ear(known[k].band, c->pitch, muffled(c) ? FBS_BLEED_LPF_HZ : 0.0f, 0.0f) / power * (muffled(c) ? FBS_MUFFLED_EAR : 1.0f);
    }
    memset(known, 0, sizeof(known));   /* the next pack may have other sounds at the same place */
    return (float)(10.0 * log10(p));
}
static MockChannel *loop_of(int clip, int engine)   /* the pack's loop of an engine (-1: of the rest) with this recording */
{
    int l;
    for (l = 0; l < fbs.pack.nlayer; ++l) if (fbs.pack.layer[l].engine == engine && fbs.pack.layer[l].clip == clip && fbs.voice[l].ch) return (MockChannel *)fbs.voice[l].ch;
    return NULL;
}
static float level_of(int clip, int engine) { const MockChannel *c = loop_of(clip, engine); return c ? c->level : 0.0f; }
static int loops_of_pack(int pack) { int i, n = 0; for (i = 0; i < 1024; ++i) n += channel[i].active && channel[i].loop && !is_air(&channel[i]) && is_pack(&channel[i]) == pack; return n; }
static void slider(const char *name, float v) { char full[96]; MockRef *r; snprintf(full, sizeof(full), "a380x/xp12/sound/%s", name); r = ref_named(full); assert(r); r->sf(r->wr, v); }

/* ---- the checks ---- */
/* Paused, switched off, another source: a loop is stopped only after a refresh at volume 0 (a stop in full sound clicks). */
static void soft_stop(void)
{
    float pack, own, now, low = 99.0f, high = -99.0f;
    int i;
    begin(); all_engines(100.0f, 100.0f, 2.5f); seconds(3.0f, 0.02f);
    loudest_stop = 0.0f;
    setf("sim/time/paused", -1, 1.0f); frames(3, 0.02f); assert(live(-1, 1) == 0);
    setf("sim/time/paused", -1, 0.0f); seconds(2.0f, 0.02f); assert(live(-1, 1) > 0);
    seti_accessor("a380x/xp12/sound/fbw_enabled", 0); frames(3, 0.02f); assert(live(-1, 1) == 0);
    seti_accessor("a380x/xp12/sound/fbw_enabled", 1); seconds(2.0f, 0.02f);
    pack = heard_db(0);
    seti_accessor("a380x/xp12/sound/engine_source", 2);
    for (i = 0; i < 100; ++i) { frames(1, 0.02f); now = heard_db(0); if (now < low) low = now; if (now > high) high = now; }
    own = now; assert(loops_of_pack(1) == 0 && loops_of_pack(0) > 0);
    printf("  pack %.1f dB, our own %.1f dB, between them %.1f .. %.1f dB; loudest stop %.4f\n", pack, own, low, high, loudest_stop);
    assert(low > fminf(pack, own) - 5.0f && high < fmaxf(pack, own) + 1.5f);
    seti_accessor("a380x/xp12/sound/engine_source", 0); seconds(1.0f, 0.02f);
    spotter(); seconds(1.0f, 0.02f); captain(); seconds(1.0f, 0.02f);
    assert(loudest_stop < 0.001f);
    end();
}
/* Take-off thrust leaves the warnings their room (they play at -20 .. -14 dB(A)), and more thrust is always louder. */
static void room_for_warnings(void)
{
    static const float n1[5] = {26.3f, 50.0f, 76.0f, 88.0f, 100.0f};
    float db, ear, last;
    int i, side, source;
    for (source = 1; source <= 2; ++source) {
        begin(); seti_accessor("a380x/xp12/sound/engine_source", source);
        for (side = 0; side < 2; ++side) {
            if (side) spotter(); else captain();
            for (last = -90.0f, i = 0; i < 5; ++i) {
                all_engines(n1[i], 60.0f + 0.4f * n1[i], 1.0f); seconds(6.0f, 0.05f);
                db = heard_db(0); ear = heard_dba(0);
                printf("  %s, %s, N1 %3.0f: %.1f dB, %.1f dB(A)\n", source == 1 ? "pack" : "own", side ? "outside" : "captain", n1[i], db, ear);
                assert(ear > last + 0.4f && db < (side ? -7.4f : -12.9f) && (side || ear < -20.0f));
                last = ear;
            }
        }
        end();
    }
}
/* The wind grows with the pressure of the airflow: accelerating in the climb the cockpit gets louder although the engines sink into it,
 * and in cruise it is above them. An A380's cabin is about as loud in cruise (69.5 dB(A)) as at take-off (69.8, 70.7) and 4 dB
 * quieter while taxiing (public measurements: PMC9074885). */
static void wind_and_speed(void)
{
    static const struct { float n1, ias, tas; } leg[6] = {{30.0f, 15.0f, 15.0f}, {100.0f, 155.0f, 155.0f}, {90.0f, 250.0f, 270.0f}, {92.0f, 310.0f, 420.0f}, {86.5f, 262.0f, 488.0f}, {36.0f, 300.0f, 400.0f}};
    enum { TAXI, TAKE_OFF, CLIMB, FASTER, CRUISE, DESCENT };
    float all[6], air[6], engines[6];
    int i, source, cabin;
    for (source = 1; source <= 2; ++source)
        for (cabin = 0; cabin < 2; ++cabin) {
            begin(); seti_accessor("a380x/xp12/sound/engine_source", source);
            if (cabin) camera(-2.6f, 0.6f, -2.0f, 0);
            printf("  %s, %s, dB(A) all / air / engines:", source == 1 ? "pack" : "own", cabin ? "cabin" : "captain");
            for (i = 0; i < 6; ++i) {
                setf("sim/flightmodel/position/indicated_airspeed", -1, leg[i].ias); setf("sim/flightmodel/position/true_airspeed", -1, leg[i].tas / 1.94384f);
                all_engines(leg[i].n1, 60.0f + 0.4f * leg[i].n1, 1.0f); seconds(6.0f, 0.05f);
                all[i] = heard_dba(2); air[i] = heard_dba(1); engines[i] = heard_dba(0);
                printf("  %.1f / %.1f / %.1f", all[i], air[i], engines[i]);
            }
            puts("");
            assert(air[FASTER] > air[CLIMB] + 3.0f && air[CRUISE] > air[CLIMB] + 2.0f && air[DESCENT] > air[CLIMB] + 3.0f);
            if (cabin) assert(all[CRUISE] > all[TAKE_OFF] - 4.0f && all[TAXI] < all[CRUISE] - 2.0f && all[TAXI] > all[CRUISE] - 11.0f);
            else assert(all[FASTER] > all[CLIMB] + (source == 1 ? 0.3f : -1.0f) && air[CRUISE] > engines[CRUISE] + 3.0f && all[CRUISE] < all[TAKE_OFF]);
            end();
        }
}
/* Who sits beside or behind the engines hears them at take-off about as loud as the pilots, 21 m ahead of the inner ones. (The
 * small pack of this test has no jet inside, so its part here is only a rough one.) */
static void cabin_and_cockpit(void)
{
    static const float seat[3][3] = {{-0.55f, 1.9f, -28.0f}, {-2.6f, 0.6f, -2.0f}, {-2.6f, 0.6f, 20.0f}};
    float db[3];
    int i, source;
    for (source = 1; source <= 2; ++source) {
        const float less = source == 1 ? 8.0f : 3.0f;
        begin(); seti_accessor("a380x/xp12/sound/engine_source", source); all_engines(100.0f, 98.0f, 3.0f);
        for (i = 0; i < 3; ++i) { camera(seat[i][0], seat[i][1], seat[i][2], 0); seconds(6.0f, 0.05f); db[i] = heard_dba(0); }
        printf("  %s: cockpit %.1f, beside the engines %.1f, behind them %.1f dB(A)\n", source == 1 ? "pack" : "own", db[0], db[1], db[2]);
        assert(db[1] > db[0] - less && db[2] > db[0] - less && db[1] < db[0] + 4.0f && db[2] < db[0] + 4.0f);
        end();
    }
}
/* An open cockpit window lets the engines in, on either side, with the pack (whose own list may not know the windows) and without. */
static void open_window(void)
{
    static const char *const side[2] = {"a380x/xp12/cockpit/captain_sliding_window", "a380x/xp12/cockpit/first_officer_sliding_window"};
    float shut, open;
    int source, i;
    for (i = 0; i < 2; ++i) { sim(side[i], xplmType_Float); setf(side[i], -1, 0.0f); }
    for (source = 1; source <= 2; ++source)
        for (i = 0; i < 2; ++i) {
            begin(); seti_accessor("a380x/xp12/sound/engine_source", source); all_engines(43.0f, 80.0f, 1.0f); seconds(6.0f, 0.05f); shut = heard_dba(0);
            setf(side[i], -1, 1.0f); seconds(6.0f, 0.05f); open = heard_dba(0);
            printf("  %s, window %d: %.1f shut, %.1f dB(A) open\n", source == 1 ? "pack" : "own", i + 1, shut, open);
            assert(open > shut + 2.0f && open < shut + 12.0f);
            setf(side[i], -1, NAN); seconds(6.0f, 0.05f); assert(fabsf(heard_dba(0) - shut) < 0.5f);
            setf(side[i], -1, 0.0f);
            end();
        }
}
/* Where one recording of the pack has gone before the next has come, the engines climb evenly all the same: ahead, behind, inside. */
static void gap_in_pack(void)
{
    static const float n1[9] = {26.3f, 35.0f, 43.0f, 50.0f, 57.0f, 64.0f, 76.0f, 88.0f, 100.0f};
    float db[9];
    int i, spot, bad = 0;
    gap = 1; write_pack();
    begin();
    for (spot = 0; spot < 3; ++spot) {
        if (!spot) captain(); else camera(0.0f, -3.5f, spot == 1 ? -88.0f : 60.0f, 1);
        printf("  %s:", spot == 0 ? "inside" : spot == 1 ? "ahead" : "behind");
        for (i = 0; i < 9; ++i) {
            all_engines(n1[i], 60.0f + 0.4f * n1[i], 1.0f); seconds(5.0f, 0.05f);
            db[i] = heard_dba(0); printf(" %.1f", db[i]);
            if (i && !(db[i] > db[i - 1] + 0.2f && db[i] < db[i - 1] + 4.5f)) ++bad;
        }
        printf(" dB(A)\n");
    }
    end();
    gap = 0; write_pack();
    assert(!bad);
}
/* What was quiet when we last listened from outside may be loud now: the first second is not louder than what follows. */
static void view_change(void)
{
    float top = -99.0f, then, gain;
    int i, round;
    begin();
    for (round = 0; round < 4; ++round) {
        const int out = round & 1, dt = round < 2 ? 1 : 5;   /* 60 and 12 pictures a second */
        if (out) captain(); else spotter();
        all_engines(26.4f, 64.0f, 0.3f); seconds(5.0f, 0.05f);
        if (out) spotter(); else captain();
        all_engines(100.0f, 100.0f, 2.5f); seconds(8.0f, 0.05f);
        if (out) captain(); else spotter();
        frames(1, 0.0167f * (float)dt); gain = fbs.makeup_db[out ? FBS_ENG_IN : FBS_ENG_OUT];
        seconds(0.12f, 0.0167f * (float)dt);   /* the old view fades */
        for (top = -99.0f, i = 0; i < 60 / dt; ++i) { frames(1, 0.0167f * (float)dt); if (heard_db(0) > top) top = heard_db(0); }
        seconds(6.0f, 0.05f); then = heard_db(0);
        printf("  to the %s: %.1f dB at most in the first second, then %.1f dB\n", out ? "cockpit" : "outside", top, then);
        assert(top < then + 1.0f && top > then - 1.0f && fabsf(gain - fbs.makeup_db[out ? FBS_ENG_IN : FBS_ENG_OUT]) < 1.0f);   /* not the one of the idling engine we last heard here */
    }
    end();
}
/* X-Plane plays nothing for ten seconds and gives no channel, then it does again. */
static void sound_off_and_on(void)
{
    float before;
    int i, how, was, failed;
    for (how = 0; how < 4; ++how) {
        begin(); all_engines(76.0f, 90.0f, 1.0f); seconds(5.0f, 0.02f); before = heard_db(0);
        sound_off = how ? how : 1; was = tries; failed = fbs.failed;
        if (how) for (i = 0; i < 1024; ++i) if (channel[i].active) finish(&channel[i]);   /* X-Plane stops what plays, or lets it (how 0) */
        seconds(10.0f, 0.02f);
        printf("  way %d: %d tries in ten seconds of silence\n", how, tries - was);
        assert(tries - was <= 40);
        if (!how) for (i = 0; i < 1024; ++i) if (channel[i].active) finish(&channel[i]);
        sound_off = 0; seconds(2.5f, 0.02f);
        assert(fabsf(heard_db(0) - before) < 1.0f && fbs.held == live(-1, 0) && (how < 2 || fbs.failed == failed));   /* the count of what X-Plane still has is right */
        end();
    }
}
/* One recording that X-Plane will not play keeps none of the others away. */
static void refused_recording(void)
{
    int i, was;
    begin();
    refused_clip = fbs.clip[MID].data;
    all_engines(76.0f, 90.0f, 1.0f); was = plays; seconds(3.0f, 0.05f);
    for (i = 0; i < 4; ++i) assert(plays - was >= 8);
    was = tries; seconds(10.0f, 0.02f);
    printf("  %d loops play, %d tries in ten seconds\n", live(-1, 1), tries - was);
    assert(live(-1, 1) >= 12 && tries - was <= 40);
    refused_clip = NULL; seconds(6.0f, 0.05f);
    for (was = 0, i = 0; i < 1024; ++i) was += channel[i].active && channel[i].data == fbs.clip[MID].data;
    assert(was == 4);
    end();
}
/* Few voices: ours stay below half of them, the loudest of ours; every loop is less important than any other sound. */
static void few_voices(void)
{
#if MOCK_FMOD
    static const int real[4] = {16, 24, 64, 0};
    MockCommand *chr;
    float all;
    int i, k, was;
    begin(); all_engines(100.0f, 100.0f, 2.5f); seconds(3.0f, 0.02f); all = heard_db(0); end();
    for (k = 0; k < 4; ++k) {
        mock_voices = real[k];
        begin(); all_engines(100.0f, 100.0f, 2.5f); seconds(4.0f, 0.02f);
        was = plays; seconds(20.0f, 0.02f);
        printf("  %d voices: %d loops, %.1f dB (all: %.1f), %d started again in 20 s\n", real[k], live(-1, 1), heard_db(0), all, plays - was);
        assert(live(-1, 1) <= (real[k] ? real[k] / 2 : 48) && live(-1, 1) >= (real[k] == 16 ? 6 : 10) && plays - was < 4 && heard_db(0) > all - (real[k] == 16 ? 8.0f : 5.0f));
        chr = (MockCommand *)XPLMFindCommand("a380x/xp12/clock/chr_toggle");
        phase(chr, xplm_CommandBegin); frames(1, 0.02f); phase(chr, xplm_CommandEnd);
        for (was = 0, i = 0; i < 1024; ++i) if (channel[i].active) { assert(channel[i].loop ? channel[i].priority > 128 : channel[i].priority <= 128); was += !channel[i].loop; }
        assert(was);
        seti_accessor("a380x/xp12/sound/engine_source", 2); setf("sim/flightmodel/position/indicated_airspeed", -1, 250.0f);
        for (i = 0; i < 2; ++i) {
            if (i) spotter(); else captain();
            seconds(5.0f, 0.02f); was = plays; seconds(30.0f, 0.02f);
            printf("  our own %s: %d loops, %d started again in 30 s\n", i ? "outside" : "inside", live(-1, 1), plays - was);
            assert(live(-1, 1) <= (real[k] ? real[k] / 2 : 48) && live(-1, 1) >= 5 && plays - was < 4);
        }
        setf("sim/flightmodel/position/indicated_airspeed", -1, 0.0f);
        end();
    }
    mock_voices = 256;
#endif
}
/* FMOD's Doppler goes off as soon as FMOD lets it, and where it never does the sound gives up its place. */
static void stubborn_doppler(void)
{
#if MOCK_FMOD
    int i, n;
    doppler_refusals = 3;
    begin(); all_engines(76.0f, 90.0f, 1.0f); seconds(1.0f, 0.02f);
    for (n = i = 0; i < 1024; ++i) if (channel[i].active && channel[i].loop) { ++n; assert(channel[i].placed && channel[i].doppler == 0.0f); }
    assert(n > 8);
    end();
    doppler_refusals = 1 << 30;
    begin(); all_engines(76.0f, 90.0f, 1.0f); seconds(2.0f, 0.02f);
    for (n = i = 0; i < 1024; ++i) if (channel[i].active && channel[i].loop) { ++n; assert(!channel[i].placed); }
    assert(n > 8);
    end();
    doppler_refusals = 0;
#endif
}
/* A pack that lost much of its engines or its air noise: ours take over, one lost recording among many does not matter. */
static void half_a_pack(void)
{
    static const int lost[3] = {HUM, FAN, LOW};
    int k;
    for (k = 0; k < 3; ++k) {
        lose_clip(lost[k]);
        begin(); all_engines(76.0f, 90.0f, 1.0f); seconds(2.0f, 0.05f);
        printf("  without %s: %d loops of the pack, %d of our own\n", clip_name[lost[k]], loops_of_pack(1), loops_of_pack(0));
        assert(k ? loops_of_pack(1) == 0 && loops_of_pack(0) >= 4 : loops_of_pack(1) >= 8 && loops_of_pack(0) == 0);
        end();
        lay_clip(lost[k]);
    }
    lose_clip(WIND);
    begin(); all_engines(76.0f, 90.0f, 1.0f); setf("sim/flightmodel/position/indicated_airspeed", -1, 280.0f); setf("sim/flightmodel/position/true_airspeed", -1, 240.0f);
    seconds(3.0f, 0.05f);
    assert(heard_db(1) > -45.0f && loops_of_pack(1) >= 8);
    end();
    lay_clip(WIND);
}
static float air_of_ours(int ours, float other)
{
    int i;
    for (i = 0; ours && i < 1024; ++i) if (channel[i].active && channel[i].data == engsnd.loop[ES_AIR].pcm) return 20.0f * log10f(channel[i].level + 1e-6f);
    return ours ? -120.0f : other;
}
/* The flyPad's sliders give what they promise: FlyByWire's own -12 .. +2.7 dB outside, -6 .. +3.5 dB inside, wind likewise. */
static void sliders(void)
{
    static const struct { const char *name; int side, air; float to, db; } way[8] = {   /* side: at the captain's seat, outside, in the cabin */
        {"exterior_volume", 1, 0, -50.0f, -12.0f}, {"exterior_volume", 1, 0, 50.0f, 2.73f}, {"interior_engine_volume", 0, 0, -50.0f, -6.0f},
        {"interior_engine_volume", 0, 0, 50.0f, 3.51f}, {"interior_wind_volume", 0, 1, 0.0f, 6.0f}, {"interior_wind_volume", 0, 1, 50.0f, 9.51f},
        {"interior_wind_volume", 2, 3, 0.0f, 6.0f}, {"interior_wind_volume", 2, 3, 50.0f, 9.51f} };   /* 3: our own air alone */
    int k, source, power;
    for (source = 1; source <= 2; ++source)
        for (power = 0; power < 2; ++power) {
            begin(); seti_accessor("a380x/xp12/sound/engine_source", source);
            all_engines(power ? 100.0f : 50.0f, power ? 100.0f : 80.0f, 1.0f);
            setf("sim/flightmodel/position/indicated_airspeed", -1, 150.0f); setf("sim/flightmodel/position/true_airspeed", -1, 80.0f);
            for (k = 0; k < 8; ++k) {
                float first, moved;
                if (way[k].side == 2) camera(-2.6f, 0.6f, 20.0f, 0); else if (way[k].side) spotter(); else captain();
                seconds(8.0f, 0.05f); first = air_of_ours(way[k].air == 3, heard_db(way[k].air));
                slider(way[k].name, way[k].to); seconds(8.0f, 0.05f); moved = air_of_ours(way[k].air == 3, heard_db(way[k].air)) - first;
                printf("  %s %s %+.0f: %+.1f dB (%+.1f)\n", source == 1 ? "pack" : "own", way[k].name, way[k].to, moved, way[k].db);
                assert(fabsf(moved - way[k].db) < 0.8f);
                slider(way[k].name, way[k].air ? -50.0f : 0.0f);
            }
            end();
        }
}
/* A camera that is nowhere, that jumps for one picture, or that has left the hull while X-Plane calls the view inside. */
static void lost_camera(void)
{
    float db, low, high;
    int i;
    begin(); all_engines(76.0f, 90.0f, 1.0f); seconds(6.0f, 0.02f); db = low = high = heard_db(0);
    camera(NAN, NAN, NAN, 0);
    for (i = 0; i < 60; ++i) { frames(1, 0.02f); low = fminf(low, heard_db(0)); high = fmaxf(high, heard_db(0)); }
    captain();
    for (i = 0; i < 200; ++i) {   /* X-Plane moves its origin: for one picture the aircraft is there already, the camera not yet */
        if (i % 50 == 0) setf("sim/flightmodel/position/local_z", -1, 40000.0f);
        frames(1, 0.02f); low = fminf(low, heard_db(0)); high = fmaxf(high, heard_db(0));
        setf("sim/flightmodel/position/local_z", -1, 0.0f);
    }
    printf("  %.1f dB, with the lost camera %.1f .. %.1f dB\n", db, low, high);
    assert(low > db - 0.3f && high < db + 0.3f);
    camera(-60.0f, 0.0f, -30.0f, 0); seconds(2.0f, 0.02f);
    assert(live(xplm_AudioInterior, 1) == 0 || !loops_of_pack(1)); db = heard_db(0);
    spotter(); seconds(6.0f, 0.02f); assert(fabsf(heard_db(0) - db) < 1.0f && loops_of_pack(1) > 0);
    end();
}
/* Never two engine sounds at once, never none: X-Plane's sound list with engines, no list at all, our silent files. */
static void one_engine_sound(void)
{
    static const char with[] = "A\n1000\nACF_SOUNDS\nEVENT engines/inner\nPARAM_DREF_IDX sim/flightmodel2/engines/N1_percent 0\n";
    static const char apu[] = "A\n1000\nACF_SOUNDS\nEVENT apu\nPARAM_DREF_IDX sim/cockpit2/electrical/APU_N1_percent 0\n";
    char path[1300];
    int k, choice;
    for (k = 0; k < 4; ++k) {
        const int ours = k == 1 || k == 3;
        snprintf(path, sizeof(path), "%s/fmod/A380X-XP12.snd", plane); remove(path);
        if (k < 2) write_text(plane, "fmod/A380X-XP12.snd", k ? apu : with);
        if (k == 3) { make_folder(plane, "sounds"); make_folder(plane, "sounds/engine"); write_text(plane, "sounds/engine/ENGINE_HI_BYPASS_JET_out.wav", "RIFF"); }
        for (choice = 0; choice < 3; ++choice) {
            begin(); seti_accessor("a380x/xp12/sound/engine_source", choice);
            all_engines(76.0f, 90.0f, 1.0f); seconds(2.0f, 0.05f);
            assert(!ours == (loops_of_pack(0) + loops_of_pack(1) == 0) && !(loops_of_pack(0) && loops_of_pack(1)));
            assert(ref_named("a380x/xp12/sound/engine_source_now")->gi(&engsnd.source) == (ours ? choice == 2 ? 2 : 1 : 0));
            end();
        }
    }
    snprintf(path, sizeof(path), "%s/sounds/engine/ENGINE_HI_BYPASS_JET_out.wav", plane); remove(path);
    write_text(plane, "fmod/A380X-XP12.snd", "A\n1000\nACF_SOUNDS\n");
}
/* X-Plane rebuilds its sound system: announced or not, nothing of the old one is touched again, and the sound comes back. */
static void new_sound_system(void)
{
    float before;
    int told, i;
    for (told = 1; told >= 0; --told) {
        begin(); all_engines(76.0f, 90.0f, 1.0f); spotter(); seconds(6.0f, 0.02f); before = heard_db(0);
        if (told) { engsnd_sound_gone(); assert(live(-1, 0) == 0); }
        else for (i = 0; i < 1024; ++i) if (channel[i].active) finish(&channel[i]);
#if MOCK_FMOD
        assert(!told || dsps_live() == 0);
        if (!told) for (i = 0; i < 512; ++i) dsps[i].live = 0;   /* they went with the old system */
#endif
        system_now = 1;
        seconds(3.0f, 0.02f);
        assert(fabsf(heard_db(0) - before) < 1.0f);
#if MOCK_FMOD
        { int n = 0; for (i = 0; i < 512; ++i) n += dsps[i].live && dsps[i].system == 1 && dsps[i].on;
          printf("  %s: %d filters on the new system\n", told ? "announced" : "not announced", n);
          assert(told ? n > 8 : 1); }
#endif
        end();
        system_now = 0;
        if (!told) { a380x_ff.looked = 0; a380x_ff.ok = 0; }   /* as a new start of the plugin */
    }
}
/* An aircraft that passes at 80 m/s, time running faster or not, and one that a camera follows with uneven pictures. */
static float fan_pitch(void) { const MockChannel *c = loop_of(FAN, 1); return c ? c->pitch : NAN; }
static void aircraft_at(float z) { setf("sim/flightmodel/position/local_z", -1, z); }
static void doppler(void)
{
    float high[2], low[2], z, dt;
    int fast, i;
    sim("sim/time/sim_speed_actual", xplmType_Float); sim("sim/time/ground_speed_flt", xplmType_Float);
    setf("sim/time/sim_speed_actual", -1, 1.0f); setf("sim/time/ground_speed_flt", -1, 1.0f);
    for (fast = 0; fast < 2; ++fast) {
        setf("sim/time/sim_speed_actual", -1, fast ? 4.0f : 1.0f);
        begin(); all_engines(76.0f, 90.0f, 1.0f);
        aircraft_at(1500.0f); camera(-150.0f, 0.0f, 0.0f, 1); seconds(4.0f, 0.05f);
        high[fast] = 0.0f; low[fast] = 9.0f;
        for (z = 1500.0f; z > -1500.0f; z -= 80.0f * 0.02f * (fast ? 4.0f : 1.0f)) { aircraft_at(z); frames(1, 0.02f); high[fast] = fmaxf(high[fast], fan_pitch()); low[fast] = fminf(low[fast], fan_pitch()); }
        printf("  passing at 80 m/s, time x %d: pitch %.3f .. %.3f\n", fast ? 4 : 1, low[fast], high[fast]);
        aircraft_at(0.0f); end();
    }
    setf("sim/time/sim_speed_actual", -1, 1.0f);
    assert(fabsf(high[0] / low[0] - (340.0f + 80.0f) / (340.0f - 80.0f)) < 0.03f && fabsf(high[1] / high[0] - 1.0f) < 0.012f && fabsf(low[1] / low[0] - 1.0f) < 0.012f);
    begin(); all_engines(76.0f, 90.0f, 1.0f);
    camera(0.0f, 5.0f, 90.0f, 1); seconds(4.0f, 0.05f);
    for (high[0] = 0.0f, low[0] = 9.0f, z = 0.0f, i = 0; i < 400; ++i) {
        dt = i * 7 % 5 < 2 ? 0.012f : 0.034f;
        camera(0.0f, 5.0f, z + 90.0f, 1);   /* where the aircraft was in the last picture */
        z -= 250.0f * dt; aircraft_at(z); frames(1, dt);
        if (i > 20) { high[0] = fmaxf(high[0], fan_pitch()); low[0] = fminf(low[0], fan_pitch()); }
    }
    printf("  followed at 250 m/s: pitch %.4f .. %.4f\n", low[0], high[0]);
    assert(high[0] / low[0] < 1.01f);
    aircraft_at(0.0f); end();
}
/* The aircraft passes at 90 m/s, and when it is at z the listener comes to stand on the ground at (x, 0, 0): from the cockpit (0), from
 * a camera that rides along 60 m beside it (1), because the riding camera stops there (2), or he has been there all the time (3).
 * pitch: of the fan in the second picture after that (2: the fourth, a camera counts as standing after three), and 0.25 s later. */
static void passing(int from, float x, float z, float dt, float pitch[2])
{
    const float there = z;
    int i;
    fbs_reset_state();   /* as after a load: every pass begins alike */
    for (z += 90.0f * dt * (int)(3.0f / dt); z > there + 45.0f * dt; z -= 90.0f * dt) {
        aircraft_at(z);
        if (from == 0) camera(-0.55f, 1.9f, z - 28.0f, 0); else if (from == 1) camera(-60.0f, 0.0f, z - 30.0f, 1); else camera(x, 0.0f, from == 2 ? z - there : 0.0f, 1);
        frames(1, dt);
    }
    camera(x, 0.0f, 0.0f, 1);
    for (i = 0; i <= (int)(0.25f / dt); ++i, z -= 90.0f * dt) { aircraft_at(z); frames(1, dt); if (i == 3 || (from != 2 && i == 1)) pitch[from != 2 && i == 3] = fan_pitch(); }
    pitch[1] = fan_pitch();
}
/* Another view, and the pitch is the new place's from the second picture on: it does not slide there. A camera that rides along keeps it
 * steady although now and then a picture brings it no new place. */
static void another_view(void)
{
    static const float dt[3] = {0.05f, 0.0167f, 0.0083f}, place[3][2] = {{-60.0f, 400.0f}, {-60.0f, -90.0f}, {-13.0f, 40.0f}};   /* it comes, it goes, close by */
    float is[2], was[2], high, low, z, first;
    int k, p, from, i;
    sim("sim/time/sim_speed_actual", xplmType_Float); sim("sim/time/ground_speed_flt", xplmType_Float);
    setf("sim/time/sim_speed_actual", -1, 1.0f); setf("sim/time/ground_speed_flt", -1, 1.0f);
    begin(); all_engines(76.0f, 90.0f, 1.0f);
    for (k = 0; k < 3; ++k)
        for (p = 0; p < 3; ++p) {
            passing(3, place[p][0], place[p][1], dt[k], was); first = was[0];
            for (from = 0; from < 3; ++from) {
                passing(from, place[p][0], place[p][1], dt[k], is);
                if (!k) printf("  %s, aircraft at %.0f m: pitch %.3f at once, %.3f a quarter of a second later (who was there before: %.3f, %.3f)\n",
                               from == 0 ? "from the cockpit" : from == 1 ? "from beside it" : "the camera stops", place[p][1], is[0], is[1], first, was[1]);
                assert((from == 2 || fabsf(is[0] / first - 1.0f) < 0.015f) && fabsf(is[1] / was[1] - 1.0f) < 0.012f && (p == 2 || fabsf(is[0] / is[1] - 1.0f) < 0.04f));
            }
        }
    aircraft_at(0.0f); fbs_reset_state();
    for (high = 0.0f, low = 9.0f, z = 0.0f, i = 0; i < 400; ++i) {
        if (i % 9 > 1) camera(0.0f, 5.0f, z + 90.0f, 1);
        z -= 2.5f; aircraft_at(z); frames(1, 0.02f);
        if (i > 50) { high = fmaxf(high, fan_pitch()); low = fminf(low, fan_pitch()); }
    }
    printf("  riding along, two of nine pictures without a new place: %.4f .. %.4f\n", low, high);
    assert(high / low < 1.01f);
    aircraft_at(0.0f); end();
}
/* Reversers: at idle hardly heard, louder with every bit of thrust, and two of them are never louder than four engines at take-off. */
static void reversers(void)
{
    static const float n1[5] = {26.3f, 38.0f, 50.0f, 62.0f, 76.0f};
    float db[5], ahead[5], take_off, other, grown;
    int source, side, i, e, k;
    for (source = 1; source <= 2; ++source)
        for (side = 0; side < 2; ++side) {
            begin(); seti_accessor("a380x/xp12/sound/engine_source", source); if (side) camera(-60.0f, 5.0f, 60.0f, 1);
            all_engines(100.0f, 100.0f, 2.5f); seconds(8.0f, 0.05f); take_off = heard_dba(0);
            for (k = 0; k < 2; ++k) {
                all_engines(26.3f, 64.0f, 0.3f);
                for (e = 1; e < 3; ++e) setf("sim/flightmodel2/engines/thrust_reverser_deploy_ratio", e, (float)k);
                for (i = 0; i < 5; ++i) { for (e = 1; e < 3; ++e) engine(e, n1[i], 60.0f + 0.4f * n1[i], 1.0f); seconds(8.0f, 0.05f); (k ? db : ahead)[i] = heard_dba(0); }
            }
            printf("  %s, %s, dB(A): take-off %.1f; forward / reversed", source == 1 ? "pack" : "own", side ? "outside" : "captain", take_off);
            for (i = 0; i < 5; ++i) printf(" %.1f / %.1f", ahead[i], db[i]);
            puts("");
            assert(db[0] < ahead[0] + 1.5f && db[0] > ahead[0] - 1.0f && db[4] > ahead[4] + (side ? 1.5f : 0.4f) - (MOCK_FMOD ? 0.0f : 0.5f) && db[4] < take_off + 0.5f);   /* no filter: outside sounds are half as loud inside */
            for (i = 1; i < 5; ++i) assert(db[i] > db[i - 1] + 0.5f && db[i] > ahead[i] - 0.5f);
            for (e = 1; e < 3; ++e) setf("sim/flightmodel2/engines/thrust_reverser_deploy_ratio", e, 0.0f);
            end();
        }
    /* and they do not pull at the engines that turn as fast without one */
    begin(); spotter(); all_engines(76.0f, 90.0f, 1.0f); seconds(8.0f, 0.05f);
    other = level_of(FAN, 0) / fbs.makeup[FBS_ENG_OUT] / fbs.ceiling;
    for (e = 1; e < 3; ++e) setf("sim/flightmodel2/engines/thrust_reverser_deploy_ratio", e, 1.0f);
    seconds(8.0f, 0.05f);
    other = level_of(FAN, 0) / fbs.makeup[FBS_ENG_OUT] / fbs.ceiling / other;
    grown = level_of(ROAR, 1) / fbs.makeup[FBS_ENG_OUT] / fbs.ceiling;
    for (e = 1; e < 3; ++e) engine(e, 43.0f, 77.0f, 1.0f);
    seconds(8.0f, 0.05f); grown = 20.0f * log10f(grown * fbs.makeup[FBS_ENG_OUT] * fbs.ceiling / level_of(ROAR, 1));
    printf("  engine 1 beside a reversed engine 2: x %.3f; the reversed flow from 43 to 76 %% N1: %+.1f dB\n", other, grown);
    assert(other > 0.97f && other < 1.03f && grown > 9.0f && grown < 16.0f);
    for (e = 1; e < 3; ++e) setf("sim/flightmodel2/engines/thrust_reverser_deploy_ratio", e, 0.0f);
    end();
}
/* The first engine to start is as loud as the last: three that stand still do not hold it down. */
static void first_start(void)
{
    float alone, last;
    begin(); engine(0, 0.5f, 60.0f, 0.0f); seconds(8.0f, 0.05f); alone = level_of(HUM, 0) / fbs.makeup[FBS_ENG_IN];
    all_engines(26.3f, 60.0f, 0.3f); engine(0, 0.5f, 60.0f, 0.0f); seconds(8.0f, 0.05f); last = level_of(HUM, 0) / fbs.makeup[FBS_ENG_IN];
    printf("  alone %.5f, after the other three %.5f\n", alone, last);
    assert(alone > 0.0f && fabsf(alone / last - 1.0f) < 0.1f);
    end();
}
/* FlyByWire's recordings of the four engines are not equally loud: on one speed they are heard alike, whoever is louder in the pack. */
static void one_level(void)
{
    float same, apart;
    uneven = 1; write_pack();
    begin(); camera(0.0f, 1.9f, -28.0f, 0);
    all_engines(76.0f, 90.0f, 1.0f); seconds(6.0f, 0.05f); same = 20.0f * log10f(level_of(MID, 0) / level_of(MID, 3));
    all_engines(76.0f, 90.0f, 1.0f); engine(3, 60.0f, 84.0f, 0.7f); seconds(6.0f, 0.05f); apart = 20.0f * log10f(level_of(MID, 0) / level_of(MID, 3));
    printf("  engine 1 against engine 4: %+.1f dB on the same speed, %+.1f dB with less thrust on engine 4 (its recordings are 7 dB louder)\n", same, apart);
    assert(fabsf(same) < 0.5f && apart > 4.0f);
    end();
    uneven = 0; write_pack();
}
/* Four engines with one recording must not run in step: each starts somewhere else in it, and somewhere else again the next time. */
static void not_in_step(void)
{
#if MOCK_FMOD
    const MockChannel *c[2][EA_N];
    uint32_t at[3][EA_N];
    int source, round, e, k;
    for (source = 1; source <= 2; ++source) {
        begin(); seti_accessor("a380x/xp12/sound/engine_source", source); all_engines(76.0f, 90.0f, 1.0f);
        for (round = 0; round < 2; ++round) {
            seconds(2.0f, 0.02f);
            for (e = 0; e < EA_N; ++e) { c[round][e] = source == 1 ? loop_of(MID, e) : (const MockChannel *)engsnd.voice[e * ES_LAYERS + ES_FAN].ch; assert(c[round][e]); at[round][e] = c[round][e]->seek; }
            for (e = 0; e < EA_N; ++e) for (k = 0; k < e; ++k) assert(at[round][e] != at[round][k]);
            setf("sim/time/paused", -1, 1.0f); seconds(0.2f, 0.02f); assert(live(-1, 1) == 0); setf("sim/time/paused", -1, 0.0f);
        }
        for (e = 0; e < EA_N; ++e) assert(at[0][e] != at[1][e]);
        end();
    }
#endif
}
/* The outlets of packs and APU are small: from 25 m on they fade by 10 dB more for ten times the distance than FlyByWire's curve has it. */
static void outlets(void)
{
    static const float m[4] = {8.0f, 25.0f, 79.0f, 250.0f}, less[4] = {0.0f, 0.0f, -5.0f, -10.0f};
    float db[4];
    int i;
    begin(); setf("a380x/test/outlet", -1, 1.0f);
    for (i = 0; i < 4; ++i) { camera(-0.44f - m[i], -2.45f, -17.38f, 1); seconds(6.0f, 0.05f); db[i] = 20.0f * log10f(level_of(HUM, -1) / fbs.makeup[FBS_REST] + 1e-9f); }
    printf("  at 8, 25, 79 and 250 m: %.1f %.1f %.1f %.1f dB\n", db[0], db[1], db[2], db[3]);
    for (i = 0; i < 4; ++i) assert(fabsf(db[i] - db[0] - less[i]) < 0.3f);
    setf("a380x/test/outlet", -1, 0.0f); end();
}
/* The starter's whine climbs with the core: below N2 28 % the recording is one held note, half the speed is 840 cents less. */
static void starter_climbs(void)
{
    static const float n2[4] = {10.0f, 14.2f, 20.0f, 28.4f};
    float pitch[4];
    int i;
    starter = 1; write_pack();
    begin();
    for (i = 0; i < 4; ++i) { engine(0, 0.3f, n2[i], 0.0f); seconds(4.0f, 0.05f); assert(loop_of(ROAR, 0)); pitch[i] = loop_of(ROAR, 0)->pitch; }
    printf("  N2 10, 14.2, 20, 28.4 %%: pitch %.3f %.3f %.3f %.3f\n", pitch[0], pitch[1], pitch[2], pitch[3]);
    for (i = 0; i < 4; ++i) assert(fabsf(pitch[i] / pitch[3] - powf(n2[i] / 28.4f, 0.7f)) < 0.01f);
    end();
    starter = 0; write_pack();
}
/* Any heading, bank and pitch: an engine is where the clicks of the cockpit say it is (cockpit_sound_world), and the camera's place in
 * the aircraft is the way back from there. */
static void any_attitude(void)
{
    float from_eye[3], cg[3], back[3], off = 0.0f;
    FMOD_VECTOR ours, theirs;
    int i, k;
    begin();
    for (i = 0; i < 500; ++i) {
        const float x = (float)(i * 7919 % 40000 - 20000), y = (float)(i * 104729 % 12000), z = (float)(i * 1299709 % 40000 - 20000);
        setf("sim/flightmodel/position/local_x", -1, x); setf("sim/flightmodel/position/local_y", -1, y); setf("sim/flightmodel/position/local_z", -1, z);
        setf("sim/flightmodel/position/psi", -1, (float)(i * 37 % 360)); setf("sim/flightmodel/position/theta", -1, (float)(i * 13 % 61 - 30)); setf("sim/flightmodel/position/phi", -1, (float)(i * 29 % 121 - 60));
        cg[0] = (float)(i * 17 % 161 - 80); cg[1] = (float)(i * 11 % 31 - 15); cg[2] = (float)(i * 23 % 201 - 100);
        from_eye[0] = cg[0] - (float)cockpit_sound_value(CS_PE_X); from_eye[1] = cg[1] - (float)cockpit_sound_value(CS_PE_Y); from_eye[2] = cg[2] - (float)cockpit_sound_value(CS_PE_Z);
        camera(x, y, z, 1); fbs_pose_update();
        assert(fbs_world(cg, &ours) && cockpit_sound_world(from_eye, &theirs));
        off = fmaxf(off, fabsf(ours.x - theirs.x) + fabsf(ours.y - theirs.y) + fabsf(ours.z - theirs.z));
        camera(ours.x, ours.y, ours.z, 1); fbs_pose_update(); fbs_listener(back);
        for (k = 0; k < 3; ++k) off = fmaxf(off, fabsf(back[k] - cg[k]));
    }
    printf("  500 attitudes: at most %.4f m apart\n", off);
    assert(off < 0.02f);
    for (k = 0; k < 6; ++k) { static const char *const n[6] = {"local_x", "local_y", "local_z", "psi", "theta", "phi"}; char full[80]; snprintf(full, sizeof(full), "sim/flightmodel/position/%s", n[k]); setf(full, -1, 0.0f); }
    end();
}
/* From the muffled engine inside to the open one outside the treble comes up over some pictures; at once it would be a step in the sound. */
static void treble_glides(void)
{
#if MOCK_FMOD
    float hz[4];
    int i;
    begin(); all_engines(76.0f, 90.0f, 1.0f); seconds(6.0f, 0.02f);
    hz[0] = dsp_on(loop_of(FAN, 1), 20)->cutoff;
    camera(-0.55f, 1.9f, -46.0f, 1);
    for (i = 1; i < 4; ++i) { if (i < 3) frames(1, 0.0167f); else seconds(2.0f, 0.02f); hz[i] = dsp_on(loop_of(FAN, 1), 20)->cutoff; }
    printf("  low-pass of the fan: %.0f Hz inside, outside %.0f, %.0f, then %.0f Hz\n", hz[0], hz[1], hz[2], hz[3]);
    assert(hz[0] < 2600.0f && hz[1] > hz[0] * 1.05f && hz[2] > hz[1] * 1.05f && hz[2] < 0.8f * hz[3] && hz[3] > 4000.0f);
    end();
#endif
}
/* Nothing stands still: each layer of our own engine breathes by a few dB, and never in the same way again. */
static void nothing_stands_still(void)
{
    static float db[ES_LAYERS][240];
    static const float least[ES_LAYERS] = {0.8f, 0.8f, 0.8f, 0.3f, 0.0f, 0.3f, 0.3f};
    float air_low = 99.0f, air_high = -99.0f;
    int i, k;
    begin(); seti_accessor("a380x/xp12/sound/engine_source", 2); all_engines(88.0f, 95.0f, 1.5f); setf("sim/flightmodel/position/indicated_airspeed", -1, 250.0f); seconds(6.0f, 0.05f);
    for (i = 0; i < 240; ++i) {
        seconds(0.25f, 0.05f);
        for (k = 0; k < ES_LAYERS; ++k) { const MockChannel *c = (const MockChannel *)engsnd.voice[ES_LAYERS + k].ch; db[k][i] = c ? 20.0f * log10f(c->level / fbs.ceiling) : NAN; }
        air_low = fminf(air_low, heard_db(1)); air_high = fmaxf(air_high, heard_db(1));
    }
    for (k = 0; k < ES_LAYERS; ++k) {
        float low = 99.0f, high = -99.0f, same = 0.0f, apart = 0.0f, mean = 0.0f;
        if (!least[k]) continue;
        for (i = 0; i < 240; ++i) { assert(isfinite(db[k][i])); low = fminf(low, db[k][i]); high = fmaxf(high, db[k][i]); mean += db[k][i] / 240.0f; }
        for (i = 0; i < 218; ++i) { same += (db[k][i] - mean) * (db[k][i + 22] - mean); apart += (db[k][i] - mean) * (db[k][i] - mean); }   /* 5.5 s, a loop's length, later */
        printf("  layer %d: %.1f dB up and down, %.2f alike a loop later\n", k, high - low, same / apart);
        assert(high - low > least[k] && high - low < 4.5f && same < 0.6f * apart);
    }
    printf("  the air: %.1f dB up and down\n", air_high - air_low);
    assert(air_high - air_low > 0.5f && air_high - air_low < 3.0f);
    setf("sim/flightmodel/position/indicated_airspeed", -1, 0.0f); end();
}
/* X-Plane may tell the end of a sound later than we have stopped it: that must not end the next one on the same place, and nobody
 * frees samples that X-Plane still has. */
static void late_ends(void)
{
    static const short click[64] = {1000};
    float before;
    int source, i;
    for (source = 1; source <= 2; ++source) {
        begin(); seti_accessor("a380x/xp12/sound/engine_source", source); all_engines(76.0f, 90.0f, 1.0f); seconds(6.0f, 0.02f); before = heard_db(0);
        late = 12;
        for (i = 0; i < 12; ++i) { if (i & 1) captain(); else spotter(); seconds(0.3f, 0.02f); }
        fbs_stop_all(); seconds(6.0f, 0.02f);
        printf("  %.1f dB, %.1f dB after twelve changes of view with late ends\n", before, heard_db(0));
        assert(fabsf(heard_db(0) - before) < 0.5f && fbs.held == live(-1, 0));
        i = samples_freed; fbs_stop();                      /* the plugin goes, and X-Plane has told nothing yet */
        assert(samples_freed == i && fbs.held > 0 && strstr(last_log, "stay in memory"));
        tell_ends(1); late = 0; assert(fbs.held == 0); XPLMDebugString("\n");
        for (i = 0; i < 1024; ++i) channel[i].data = NULL;   /* those stay in memory */
        end();
    }
    begin(); all_engines(76.0f, 90.0f, 1.0f); seconds(2.0f, 0.02f); i = samples_freed; end();
    assert(samples_freed > i + 8);                           /* told in time, they go with it */
    /* a button was pressed a moment before, or its click waits in a pause: it is stopped, and the pack goes all the same */
    begin(); all_engines(76.0f, 90.0f, 1.0f); seconds(2.0f, 0.02f); i = samples_freed;
    assert(a380x_sound_play(click, sizeof(click), 44100, 1, 0, NULL, NULL)); end();
    assert(samples_freed > i + 8);
}
/* The plugin is switched off, and X-Plane changes its sound system before it is on again: a plugin that is off is not told. */
static void off_and_another_system(void)
{
#if MOCK_FMOD
    float before;
    int i, n = 0;
    begin(); all_engines(76.0f, 90.0f, 1.0f); spotter(); seconds(6.0f, 0.02f); before = heard_db(0);
    fbs_stop_all();                                          /* XPluginDisable */
    assert(live(-1, 0) == 0 && dsps_live() == 0);
    system_now = 1; mock_voices = 16;
    seconds(6.0f, 0.02f);
    for (i = 0; i < 512; ++i) n += dsps[i].live && dsps[i].system == 1 && dsps[i].on;
    printf("  %.1f dB, then %.1f dB with %d filters and %d loops on the new system\n", before, heard_db(0), n, live(-1, 1));
    assert(fabsf(heard_db(0) - before) < 2.0f && n > 4 && live(-1, 1) <= 8);
    end();
    system_now = 0; mock_voices = 256;
#endif
}
/* A one-time sound of an engine obeys X-Plane's engine volume like the loops. */
static void engine_volume(void)
{
    static const float volume[3] = {1.0f, 0.5f, 0.0f};
    float heard[3];
    int k, i;
    for (k = 0; k < 3; ++k) {
        begin(); setf("sim/operation/sound/engine_volume_ratio", -1, volume[k]);
        all_engines(8.0f, 25.0f, 0.2f); seconds(2.0f, 0.05f);
        engine(0, 9.0f, 31.0f, 0.2f); frames(1, 0.02f);
        for (heard[k] = 0.0f, i = 0; i < 1024; ++i) if (channel[i].active && channel[i].data == fbs.clip[ONCE].data) heard[k] = channel[i].volume;
        end();
    }
    setf("sim/operation/sound/engine_volume_ratio", -1, 1.0f);
    printf("  start sound at engine volume 1, 0.5, 0: %.3f %.3f %.3f\n", heard[0], heard[1], heard[2]);
    assert(heard[0] > 0.01f && fabsf(heard[1] - 0.5f * heard[0]) < 0.02f * heard[0] && heard[2] == 0.0f);
}
/* N1 comes 20 times a second, pictures 60 times: the blades' tone must not climb in steps. */
static void smooth_spool(void)
{
    float n1 = 30.0f, was[4], most;
    int i, k, source;
    for (source = 1; source <= 2; ++source) {
        begin(); seti_accessor("a380x/xp12/sound/engine_source", source); spotter(); all_engines(n1 = 30.0f, 65.0f, 0.5f); seconds(3.0f, 0.0167f);
        for (most = 0.0f, i = 0; i < 240; ++i) {
            if (i % 3 == 0) all_engines(n1 += 0.7f, 65.0f, 0.5f);
            frames(1, 0.0167f);
            for (k = 0; k < 1024; ++k) if (channel[k].active && channel[k].data == (source == 1 ? (const void *)fbs.clip[FAN].data : (const void *)engsnd.loop[ES_FAN].pcm)) {
                memmove(was, was + 1, sizeof(was) - sizeof(was[0])); was[3] = channel[k].pitch;
                if (i > 30) most = fmaxf(most, (was[3] / was[2] - 1.0f) / (powf(was[3] / was[0], 1.0f / 3.0f) - 1.0f));   /* a step against the climb around it */
                break;
            }
        }
        printf("  source %d: the largest step is %.2f times the climb around it\n", source, most);
        assert(most > 0.9f && most < 1.6f);
        end();
    }
}
/* Fifty loops at once hold no picture up: at most eight are started in one, whatever happens. */
static void few_starts(void)
{
    int i, was, most = 0;
    begin(); all_engines(100.0f, 100.0f, 2.5f); spotter(); seconds(3.0f, 0.05f);
    for (i = 0; i < 200; ++i) {   /* and the pilot who cannot decide */
        if (i % 3 == 0) { if (i % 2) spotter(); else captain(); }
        was = plays; frames(1, 0.02f); if (plays - was > most) most = plays - was;
    }
    printf("  at most %d started in one picture\n", most);
    assert(most <= 8 && live(-1, 1) <= 48);
    captain(); seconds(6.0f, 0.05f); assert(heard_db(0) > -22.0f && live(xplm_AudioInterior, 1) >= 8);
    end();
}
/* The same scene at 5 .. 120 pictures a second sounds the same; the listener in the engine itself hears no more than the ceiling. */
static void frame_rates(void)
{
    static const float dt[5] = {0.2f, 0.1f, 0.04f, 0.0167f, 0.0083f};
    float db, first = 0.0f;
    int k, i;
    for (k = 0; k < 5; ++k) {
        begin(); all_engines(88.0f, 95.0f, 2.0f); spotter(); seconds(8.0f, dt[k]);
        for (db = 0.0f, i = 0; i < 40; ++i) { seconds(0.2f, dt[k]); db += 0.025f * heard_db(0); }
        if (!k) first = db;
        printf("  %.0f pictures a second: %.1f dB\n", 1.0f / dt[k], db);
        assert(fabsf(db - first) < 0.7f);
        for (i = 0; i < EA_N; ++i) { camera(ea_engine_at[i][0], ea_engine_at[i][1], ea_engine_at[i][2] + (i & 1 ? EA_JET_AFT : 0.0f), 1); seconds(1.0f, dt[k]); assert(heard_db(0) < -7.4f && heard_db(0) > -30.0f); }
        end();
    }
}
/* Values of a broken or strange model, for a while each, everything else changing too: every number we send stays a number, nothing
 * leaks, and afterwards all is as before. The mock stops the test at the first bad value. */
static int dice(int n) { static unsigned rng = 7u; rng = rng * 1103515245u + 12345u; return (int)(rng >> 16 & 0x7fffu) % n; }
static void strange_values(void)
{
    static const char *const f[8] = {"sim/flightmodel/position/true_airspeed", "sim/flightmodel/position/indicated_airspeed", "sim/flightmodel/position/local_x", "sim/flightmodel/position/psi",
        "sim/flightmodel/position/phi", "sim/graphics/view/view_y", "sim/operation/sound/engine_volume_ratio", "sim/time/sim_speed_actual"};
    static const char *const fa[5] = {"sim/flightmodel2/engines/N1_percent", "sim/flightmodel2/engines/N2_percent", "sim/flightmodel2/engines/thrust_reverser_deploy_ratio",
        "sim/flightmodel2/engines/engine_is_burning_fuel", "sim/flightmodel2/engines/starter_is_running"};
    static const float odd[10] = {NAN, INFINITY, -INFINITY, -1.0f, -1e6f, 1e6f, 1e30f, 0.0f, 100.0f, 7.3f};
    float before, top = -99.0f;
    int i, k;
    sim("sim/time/sim_speed_actual", xplmType_Float); setf("sim/time/sim_speed_actual", -1, 1.0f);
    begin(); all_engines(76.0f, 90.0f, 1.0f); seconds(8.0f, 0.05f); before = heard_db(0);
    for (i = 0; i < 6000; ++i) {
        if (dice(8) == 0) setf(f[dice(8)], -1, odd[dice(10)]);
        if (dice(4) == 0) setf(fa[dice(5)], dice(4), odd[dice(10)]);
        if (dice(40) == 0) camera(odd[dice(10)], (float)dice(20), (float)(dice(200) - 100), dice(2));
        if (dice(90) == 0) setf("sim/time/paused", -1, (float)dice(2));
        if (dice(90) == 0) setf("sim/time/is_in_replay", -1, (float)dice(2));
        if (dice(120) == 0) seti_accessor("a380x/xp12/sound/engine_source", dice(3));
        if (dice(50) == 0) slider(dice(2) ? "exterior_volume" : "interior_wind_volume", odd[dice(10)]);
        frames(1, dice(30) ? 0.005f + 0.001f * (float)dice(200) : odd[dice(10)]);
        assert(live(-1, 0) < 80);
        if (heard_db(0) > top) top = heard_db(0);
    }
    printf("  loudest moment %.1f dB\n", top);
    assert(top < -4.0f);
    for (i = 0; i < 8; ++i) setf(f[i], -1, i >= 6 ? 1.0f : 0.0f);
    for (k = 0; k < 5; ++k) for (i = 0; i < 4; ++i) setf(fa[k], i, 0.0f);
    setf("sim/time/paused", -1, 0.0f); setf("sim/time/is_in_replay", -1, 0.0f); slider("exterior_volume", 0.0f); slider("interior_wind_volume", -50.0f);
    seti_accessor("a380x/xp12/sound/engine_source", 0);
    all_engines(76.0f, 90.0f, 1.0f); captain(); seconds(10.0f, 0.05f);
    assert(fabsf(heard_db(0) - before) < 1.0f);
    end();
}
/* Engines in every state (stopped, windmilling, cranking, hung, idling, failed beside running ones, with the reversers anywhere), at
 * every speed, heard from everywhere (inside the fan, in the jet, 5 km away): the ceilings hold, no loop too many, and once
 * nothing changes any more the loops stay. */
static void every_state(void)
{
    static const float n1[9] = {0.0f, 4.0f, 9.0f, 15.0f, 21.0f, 26.3f, 50.0f, 80.0f, 102.0f}, n2[9] = {0.0f, 18.0f, 30.0f, 45.0f, 58.0f, 63.0f, 80.0f, 92.0f, 101.0f};
    static const float speed[6] = {0.0f, 60.0f, 130.0f, 180.0f, 300.0f, 490.0f}, picture[5] = {0.2f, 0.1f, 0.04f, 1.0f / 60.0f, 1.0f / 120.0f};
    static const float spot[7][4] = {{-0.55f, 1.9f, -28.0f, 0.0f}, {-2.6f, 0.6f, -2.0f, 0.0f}, {-60.0f, 0.0f, -30.0f, 1.0f}, {-25.70f, -1.46f, 0.38f, 1.0f}, {-25.70f, -1.46f, 6.0f, 1.0f},
                                     {3000.0f, 1000.0f, 4000.0f, 1.0f}, {0.0f, 6.0f, 40.0f, 1.0f}};
    float top[2] = {-99.0f, -99.0f}, far_away = -99.0f, db;
    int source, i, e, k, n, was, most = 0, restless = 0;
    for (source = 1; source <= 2; ++source) {
        begin(); seti_accessor("a380x/xp12/sound/engine_source", source);
        for (i = 0; i < 260; ++i) {
            const int together = dice(3) == 0, all = dice(9), at = dice(7), fast = dice(6);
            const float dt = picture[dice(5)];
            for (e = 0; e < 4; ++e) {
                k = together ? all : dice(9);
                engine(e, n1[k] + 0.3f * (float)e, n2[k], k > 4 || dice(4) == 0 ? 0.3f + 0.01f * n1[k] : 0.0f);
                setf("sim/flightmodel2/engines/starter_is_running", e, (float)(k < 5 && dice(2)));
                setf("sim/flightmodel2/engines/thrust_reverser_deploy_ratio", e, 0.5f * (float)dice(3));
            }
            setf("sim/flightmodel/position/true_airspeed", -1, speed[fast] / 1.94384f); setf("sim/flightmodel/position/indicated_airspeed", -1, speed[fast] > 300.0f ? 262.0f : speed[fast]);
            setf("sim/time/is_in_replay", -1, (float)(dice(6) == 0));
            camera(spot[at][0], spot[at][1], spot[at][2], spot[at][3] != 0.0f);
            for (n = (int)(3.0f / dt); n > 0; --n) {
                frames(1, dt);
                db = heard_db(0);
                if (db > top[fbs.external]) top[fbs.external] = db;
                if (live(-1, 1) > most) most = live(-1, 1);
            }
            if (at == 5 && db > far_away) far_away = db;
            was = plays; seconds(1.0f, dt); restless += plays - was;
        }
        end();
    }
    printf("  loudest: inside %.1f dB, outside %.1f dB, 5 km away %.1f dB; at most %d loops, %d started while nothing changed\n", top[0], top[1], far_away, most, restless);
    assert(top[0] < -12.0f && top[1] < -6.5f && far_away < top[1] - 20.0f && most <= FBS_MAX_VOICES && restless < 10);   /* one in fifty states may leave a loop at the edge of hearing, where it starts */
    for (e = 0; e < 4; ++e) { setf("sim/flightmodel2/engines/starter_is_running", e, 0.0f); setf("sim/flightmodel2/engines/thrust_reverser_deploy_ratio", e, 0.0f); }
    setf("sim/time/is_in_replay", -1, 0.0f);
}
/* A pack that was damaged on its way: whatever is wrong with it, exactly one engine sound plays. */
static void damaged_pack(void)
{
    static const char *const what[8] = {"an unknown line", "a list cut in half", "an empty list", "a list of nonsense", "a recording cut in its header", "one that promises more than it has", "one without a sample",
                                        "a wrong sound in a layer"};
    char path[1400], *text;
    long length;
    int k;
    for (k = 0; k < 8; ++k) {
        FILE *f;
        snprintf(path, sizeof(path), "%s/sounds/fbw/%s", plugin_root, k < 4 || k == 7 ? "events.txt" : "clips/mid.wav");
        text = (char *)fbs_read_file(path, 4000000, &length); assert(text);
        f = fopen(path, "wb"); assert(f);
        if (k == 0) fprintf(f, "%s\nHELLO 1 2 3\n", text);
        if (k == 1) fwrite(text, 1, (size_t)length / 2u, f);
        if (k == 3) { int i; for (i = 0; i < 5000; ++i) fputc(dice(256), f); }
        if (k == 4) fwrite(text, 1, 30, f);
        if (k == 5) fwrite(text, 1, 2000, f);
        if (k == 6) { memset(text + 40, 0, 4); fwrite(text, 1, 44, f); }
        if (k == 7) fprintf(f, "%s\nEVENT Engine_1_Rear while engines\nLAYER 99 0 0 1 1 0 300 0\nEND\n", text);
        fclose(f); free(text);
        begin(); all_engines(76.0f, 90.0f, 1.0f); seconds(3.0f, 0.05f);
        printf("  %s: %d loops of the pack, %d of our own, %.1f dB\n", what[k], loops_of_pack(1), loops_of_pack(0), heard_db(0));
        assert(!loops_of_pack(1) != !loops_of_pack(0) && heard_db(0) > -30.0f);
        end();
        write_pack();
    }
}
/* Forty switches a second, a pilot's whole career: the engines do not stumble, and there is always room for the next sound. */
static void storm_of_clicks(void)
{
    MockCommand *c = (MockCommand *)XPLMFindCommand("a380x/xp12/clock/chr_toggle");
    float before, low = 99.0f, high = -99.0f, db;
    int i, was, most = 0;
    begin(); all_engines(100.0f, 100.0f, 2.5f); seconds(5.0f, 0.025f); before = heard_db(0); was = plays;
    for (i = 0; i < 1200; ++i) {
        phase(c, xplm_CommandBegin); phase(c, xplm_CommandEnd);
        frames(1, 0.025f);
        db = heard_db(0); if (db < low) low = db; if (db > high) high = db;
        if (live(-1, 0) > most) most = live(-1, 0);
    }
    printf("  %d clicks, at most %d sounds at once, engines %.1f .. %.1f dB (%.1f before)\n", plays - was, most, low, high, before);
    assert(plays - was > 300 && most <= FBS_MAX_VOICES + FBS_ONESHOTS && low > before - 0.5f && high < before + 0.5f);
    end();
}
/* Who stops the pack's sounds stops our own with them: a380x_avionics.c does it in more than one place, and a dataref that stays
 * registered after X-Plane has unloaded the library points into nothing. */
static void one_stop(void)
{
    int source, i, left;
    for (source = 1; source <= 2; ++source) {
        begin(); seti_accessor("a380x/xp12/sound/engine_source", source); all_engines(76.0f, 90.0f, 1.0f); spotter(); seconds(2.0f, 0.05f);
        assert(live(-1, 1) > 0); fbs_stop_all(); assert(live(-1, 0) == 0);      /* XPluginDisable */
        seconds(2.0f, 0.05f);
        assert(live(-1, 1) > 0); fbs_reset_state(); assert(live(-1, 0) == 0);   /* another aircraft */
        seconds(2.0f, 0.05f);
        assert(live(-1, 1) > 0); fbs_stop();                                    /* XPluginStop, or a start that failed */
        for (i = left = 0; i < nrefs; ++i) left += refs[i].registered;
        assert(live(-1, 0) == 0 && left == 0);
        end();
    }
}
/* Replay: the engines play what the recording shows, clicks and starts do not come again. The plugin off: silence; on: as before. */
static void replay_and_off(void)
{
    MockCommand *c = (MockCommand *)XPLMFindCommand("a380x/xp12/clock/chr_toggle");
    float before;
    int was, i, once = 0;
    begin(); all_engines(76.0f, 90.0f, 1.0f); seconds(5.0f, 0.05f); before = heard_db(0);
    setf("sim/time/is_in_replay", -1, 1.0f); frames(1, 0.05f); was = plays;
    phase(c, xplm_CommandBegin); all_engines(0.0f, 0.0f, 0.0f); seconds(3.0f, 0.05f); all_engines(76.0f, 90.0f, 1.0f); phase(c, xplm_CommandBegin); seconds(5.0f, 0.05f);
    for (i = 0; i < 1024; ++i) once += channel[i].active && !channel[i].loop;
    assert(plays > was && !once && fabsf(heard_db(0) - before) < 0.5f);
    setf("sim/time/is_in_replay", -1, 0.0f);
    plugin_enabled = 0; frames(2, 0.05f); assert(live(-1, 0) == 0);
    plugin_enabled = 1; seconds(5.0f, 0.05f); assert(fabsf(heard_db(0) - before) < 0.5f);
    fbs_stop_all();                                                 /* XPluginDisable */
    assert(live(-1, 0) == 0); seconds(5.0f, 0.05f); assert(fabsf(heard_db(0) - before) < 0.5f);
    end();
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*run)(void); } check[] = {
        {"soft_stop", soft_stop}, {"room_for_warnings", room_for_warnings}, {"wind_and_speed", wind_and_speed}, {"cabin_and_cockpit", cabin_and_cockpit}, {"open_window", open_window}, {"gap_in_pack", gap_in_pack}, {"view_change", view_change}, {"sound_off_and_on", sound_off_and_on},
        {"refused_recording", refused_recording}, {"few_voices", few_voices}, {"stubborn_doppler", stubborn_doppler}, {"half_a_pack", half_a_pack},
        {"sliders", sliders}, {"lost_camera", lost_camera}, {"one_engine_sound", one_engine_sound}, {"new_sound_system", new_sound_system},
        {"doppler", doppler}, {"engine_volume", engine_volume}, {"smooth_spool", smooth_spool}, {"few_starts", few_starts}, {"frame_rates", frame_rates},
        {"strange_values", strange_values}, {"every_state", every_state}, {"damaged_pack", damaged_pack}, {"storm_of_clicks", storm_of_clicks}, {"replay_and_off", replay_and_off}, {"one_stop", one_stop},
        {"another_view", another_view}, {"reversers", reversers}, {"first_start", first_start}, {"late_ends", late_ends}, {"off_and_another_system", off_and_another_system},
        {"one_level", one_level}, {"not_in_step", not_in_step}, {"outlets", outlets}, {"starter_climbs", starter_climbs}, {"any_attitude", any_attitude}, {"treble_glides", treble_glides}, {"nothing_stands_still", nothing_stands_still} };
    size_t i;
    int n = 0;
    if (argc < 2) { fprintf(stderr, "usage: test_part_engine_faults <scratch folder> [check]\n"); return 2; }
    (void)unused_helpers;
    scratch = argv[1];
    sim_refs(); sim("a380x/test/outlet", xplmType_Float); write_pack();
    for (i = 0; i < sizeof(check) / sizeof(check[0]); ++i)
        if (argc < 3 || !strcmp(argv[2], check[i].name)) { printf("%s\n", check[i].name); fflush(stdout); check[i].run(); ++n; }
    assert(n);
    printf("engine sound faults: %d checks passed\n", n);
    return 0;
}
