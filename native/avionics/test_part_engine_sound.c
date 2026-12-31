/* SPDX-License-Identifier: GPL-3.0-or-later
 * The logic of the engine sound: what the listener's place does (a380x_engine_acoustics.h) and the computed engine
 * (a380x_engine_synth.h). The X-Plane side of both is tested in test_fbw_sound_adapter.c. */
#include <assert.h>
#include <stdio.h>
#include "a380x_engine_synth.h"

static const float all26[EA_N] = {26.4f, 26.4f, 26.4f, 26.4f}, all76[EA_N] = {76.0f, 76.0f, 76.0f, 76.0f};

static void test_place(void)
{
    EaState s;
    const float ahead[3] = {0.0f, -3.5f, -100.0f}, behind[3] = {0.0f, -3.5f, 100.0f}, aft[3] = {-2.0f, 1.0f, 20.0f};
    float d, last = 99.0f, deg, was[EA_WAYS];
    int w, e;
    /* 0 dB at 40 m, always falling, about 17 dB for ten times the distance, no blast at the intake itself */
    assert(fabsf(ea_distance_db(40.0)) < 0.05f && ea_distance_db(0.0) <= 1.6f);
    for (d = 1.0f; d < 20000.0f; d *= 1.1f) { float db = ea_distance_db(d); assert(db <= last + 1e-6f); last = db; }
    assert(fabsf(ea_distance_db(1000.0) - ea_distance_db(100.0) + 16.3f) < 0.6f && ea_air_hz(1000.0) < 0.25f * ea_air_hz(100.0));
    /* directions: the fan ahead, the jet behind, nowhere a step */
    assert(ea_way_db(EA_FRONT, 0.0f) == 0.0f && ea_way_db(EA_FRONT, 180.0f) < -13.0f && ea_way_db(EA_JET, 0.0f) == -12.0f && ea_way_db(EA_JET, 140.0f) == 0.0f);
    for (w = 0; w < EA_WAYS; ++w) was[w] = ea_way_db(w, 0.0f);
    for (deg = 0.5f; deg <= 180.0f; deg += 0.5f)
        for (w = 0; w < EA_WAYS; ++w) { float db = ea_way_db(w, deg); assert(fabsf(db - was[w]) < 0.2f); was[w] = db; }
    /* the captain's seat is the reference inside; the airflow takes 15 dB there, less beside and behind the engines */
    memset(&s, 0, sizeof(s));
    ea_update(&s, ea_captain_at, 0, all26, 0.0f, 0.02);
    for (e = 0; e < EA_N; ++e) assert(s.e[e].room_db[EA_FRONT] == 0.0f && s.e[e].speed_db == 0.0f && s.e[e].idle_db < -7.9f && s.e[e].cut_hz[EA_JET] == 0.0f);
    ea_update(&s, ea_captain_at, 0, all76, 480.0f, 0.02);
    assert(fabsf(s.e[0].speed_db + EA_SPEED_DB) < 1e-4f && s.e[0].idle_db == 0.0f);
    ea_update(&s, aft, 0, all76, 480.0f, 0.02);
    assert(s.e[0].speed_db > -EA_SPEED_DB + 5.9f && s.e[1].room_db[EA_JET] > 3.0f);
    /* outside: ahead the fan, behind the jet, both muffled by the air */
    memset(&s, 0, sizeof(s));
    ea_update(&s, ahead, 1, all76, 0.0f, 0.02);
    assert(s.e[1].out_db[EA_FRONT] > s.e[1].out_db[EA_JET] + 8.0f && s.e[1].speed_db == 0.0f && s.e[1].cut_hz[EA_FRONT] > 1000.0f);
    ea_update(&s, behind, 1, all76, 0.0f, 0.02);
    assert(s.e[1].out_db[EA_JET] > s.e[1].out_db[EA_FRONT] + 8.0f && s.e[1].cut_hz[EA_FRONT] < 2500.0f);
}

/* The A380's N1 from X-Plane's, and how the small outside sources fade. */
static void test_scales(void)
{
    float n1, last = -1.0f;
    assert(fabsf(ea_a380_n1(26.4f) - 18.6f) < 0.3f && fabsf(ea_a380_n1(100.0f) - 83.8f) < 0.01f && ea_a380_n1(0.0f) == 0.0f && ea_a380_n1(-1.0f) == 0.0f && isnan(ea_a380_n1(NAN)));
    for (n1 = 0.0f; n1 <= 104.0f; n1 += 0.1f) { float a = ea_a380_n1(n1); assert(a > last && (last < 0.0f || a - last < 0.35f)); last = a; assert(fabsf(ea_xp_n1(a) - n1) < 0.4f); }
    assert(ea_far(3.0) == 1.0f && fabsf(20.0f * log10f(ea_far(250.0)) + 10.0f) < 1e-3f);
}
static void test_pitch(void)
{
    EaState s;
    const float seat[3] = {-0.5f, 1.9f, -28.0f}, apart[EA_N] = {76.0f, 78.0f, 80.0f, 82.0f}, unknown[EA_N] = {NAN, NAN, NAN, NAN};
    float at[3] = {-120.0f, -150.0f, 1500.0f};   /* the ground comes from ahead: an observer 1.5 km off the nose starts at -z */
    float low = 9.0f, high = 0.0f, before = 0.0f, after = 0.0f;
    int i, e, k;
    memset(&s, 0, sizeof(s));
    for (i = 0; i < 4000; ++i) {   /* engines on one speed never turn quite alike, and never far off */
        ea_update(&s, seat, 0, all76, 0.0f, 0.05);
        for (e = 0; e < EA_N; ++e) {
            low = fminf(low, s.e[e].pitch); high = fmaxf(high, s.e[e].pitch);
            for (k = 0; k < e; ++k) assert(s.e[e].pitch != s.e[k].pitch);
        }
    }
    assert(low > 0.9955f && high < 1.0045f && high - low > 0.004f);
    ea_update(&s, seat, 0, apart, 0.0f, 0.05);   /* speeds that differ by themselves are left alone */
    for (e = 0; e < EA_N; ++e) assert(fabsf(s.e[e].pitch - 1.0f) < 1e-4f);
    ea_update(&s, seat, 0, unknown, 0.0f, 0.05);
    for (e = 0; e < EA_N; ++e) assert(isfinite(s.e[e].pitch) && s.e[e].idle_db == 0.0f);
    /* fly-over at 85 m/s, seen from the ground: higher before, lower after */
    memset(&s, 0, sizeof(s));
    for (i = 0, at[2] = -1500.0f; at[2] < 1500.0f; ++i, at[2] += 85.0f * 0.02f) {
        ea_update(&s, at, 1, apart, 165.0f, 0.02);
        if (at[2] < -1000.0f) before = s.e[0].pitch;
        after = s.e[0].pitch;
    }
    assert(fabsf(before - 1.33f) < 0.02f && fabsf(after - 0.80f) < 0.02f);
    /* a camera without a place leaves nothing behind */
    at[2] = NAN;
    ea_update(&s, at, 1, apart, 165.0f, 0.02);
    at[2] = 200.0f;
    for (i = 0; i < 3; ++i) ea_update(&s, at, 1, apart, 165.0f, 0.02);
    assert(isfinite(s.e[0].pitch) && isfinite(s.e[0].out_db[EA_JET]) && fabsf(s.e[0].pitch - 1.0f) < 1e-3f);
    /* a camera that jumps, or goes inside, is no Doppler */
    at[2] = -500.0f;
    ea_update(&s, at, 1, apart, 165.0f, 0.02);
    assert(fabsf(s.e[0].pitch - 1.0f) < 1e-3f);
    ea_update(&s, seat, 0, apart, 165.0f, 0.02);
    assert(fabsf(s.e[0].pitch - 1.0f) < 1e-3f);
}

/* Time or ground speed that runs faster does not move the sound faster, and a camera that travels hears no Doppler. */
static void test_hurry(void)
{
    const float apart[EA_N] = {76.0f, 78.0f, 80.0f, 82.0f};
    float at[3], pitch[3];
    EaState s;
    int k;
    for (k = 0; k < 3; ++k) {
        memset(&s, 0, sizeof(s));
        if (k == 1) s.hurry = 4.0;
        if (k == 2) s.eye_speed = 85.0;
        at[0] = -120.0f; at[1] = -150.0f;
        for (at[2] = -2500.0f; at[2] < -1500.0f; at[2] += 85.0f * 0.02f * (k == 1 ? 4.0f : 1.0f)) ea_update(&s, at, 1, apart, 165.0f, 0.02);
        pitch[k] = s.e[0].pitch;
    }
    assert(pitch[0] > 1.3f && fabsf(pitch[1] - pitch[0]) < 0.01f && fabsf(pitch[2] - 1.0f) < 1e-3f);
}
/* What an ear gets of a recording: the A curve, at another pitch, behind a low-pass. */
static void test_ear(void)
{
    static int16_t pcm[2 * 24000];
    static const double hz[3] = {1000.0, 125.0, 4000.0}, a[3] = {0.0, -16.1, 1.0};
    float band[ES_BANDS], sum;
    int i, k;
    for (k = 0; k < 3; ++k) {
        for (i = 0; i < 24000; ++i) { pcm[2 * i] = (int16_t)lrint(6000.0 * sin(6.283185307179586 * hz[k] * i / 48000.0)); pcm[2 * i + 1] = pcm[2 * i]; }
        es_bands((const unsigned char *)pcm, sizeof(pcm), 2, 48000, band);
        for (sum = 0.0f, i = 0; i < ES_BANDS; ++i) sum += band[i];
        assert(fabs(10.0 * log10(sum) - 20.0 * log10(6000.0 / 32768.0 / sqrt(2.0))) < 0.1);
        assert(fabs(10.0 * log10(es_ear(band, 1.0f, 0.0f, 0.0f) / sum) - a[k]) < 1.0);
        assert(k || fabs(10.0 * log10(es_ear(band, 0.125f, 0.0f, 0.0f) / sum) + 16.1) < 1.0);   /* three octaves lower */
        assert(k || fabs(10.0 * log10(es_ear(band, 1.0f, 500.0f, 0.0f) / sum) + 12.3) < 0.5);
        assert(k || fabs(10.0 * log10(es_ear(band, 1.0f, 0.0f, 2000.0f) / sum) + 12.3) < 0.5);
    }
    es_bands((const unsigned char *)pcm, 2000, 2, 48000, band); assert(es_ear(band, 1.0f, 0.0f, 0.0f) > 0.0f);   /* a short loop comes round */
    es_bands(NULL, 1000, 1, 48000, band); assert(es_ear(band, 1.0f, 0.0f, 0.0f) == 0.0f);
    es_bands((const unsigned char *)pcm, 1, 2, 48000, band); assert(es_ear(band, 1.0f, 0.0f, 0.0f) == 0.0f);
}
/* The limiter: untouched far below the knee, half of every dB above it, never past the top, louder stays louder. */
static void test_limit(void)
{
    double in, out, last = 0.0;
    assert(fabs(20.0 * log10(ea_limit(1e-4, 0.01, 0.05))) < 0.01 && ea_limit(0.0, 0.01, 0.05) == 1.0f);
    for (in = 1e-6; in < 1e6; in *= 1.2) { out = in * pow(ea_limit(in, 0.01, 0.05), 2.0); assert(out > last * 0.99999 && out <= 0.05); last = out; }
    in = 10.0 * log10(0.03 * pow(ea_limit(0.03, 0.01, 1.0), 2.0) / (0.06 * pow(ea_limit(0.06, 0.01, 1.0), 2.0)));
    assert(fabs(in + 1.5) < 0.2);
    assert(ea_limit(INFINITY, 0.01, 0.05) == 0.0f && ea_limit(NAN, 0.01, 0.05) == 0.0f && ea_limit(1e30, 0.0, 0.05) > 0.0f);
}

static void test_makeup(void)
{
    float db, last = -200.0f;
    for (db = -80.0f; db < 0.0f; db += 0.5f) {   /* louder stays louder, never turned down, never more than allowed */
        float m = ea_makeup_db(db, 5.3f, 0.19f, 14.0f);
        assert(m >= 0.0f && m <= 14.0f && db + m > last);
        last = db + m;
    }
    assert(ea_makeup_db(NAN, 5.3f, 0.19f, 14.0f) == 14.0f);
}

/* Level of one frequency in a loop's first channel, dB re full scale. */
static double tone_db(const EsLoop *l, double hz)
{
    double re = 0.0, im = 0.0, w = 6.283185307179586 * hz / l->rate;
    uint32_t i;
    for (i = 0; i < l->frames; ++i) { double v = l->pcm[i * (uint32_t)l->channels] / 32768.0; re += v * cos(w * i); im += v * sin(w * i); }
    return 20.0 * log10(2.0 * sqrt(re * re + im * im) / l->frames + 1e-12);
}
/* The loudest of the bins around a frequency: the tones are a few bins wide. */
static double around_db(const EsLoop *l, double hz)
{
    double top = -200.0, df = (double)l->rate / l->frames;
    int i;
    for (i = -6; i <= 6; ++i) top = fmax(top, tone_db(l, hz + i * df));
    return top;
}
/* How much a tone wavers: the spread of its level, looked at in pieces of a tenth of a second (standard deviation, dB). */
static double waver_db(const EsLoop *l, double hz)
{
    const uint32_t piece = (uint32_t)l->rate / 10u, n = l->frames / piece;
    double sum = 0.0, squares = 0.0;
    uint32_t i;
    for (i = 0; i < n; ++i) {
        EsLoop part = *l;
        double db;
        part.pcm += i * piece * (uint32_t)l->channels; part.frames = piece;
        db = tone_db(&part, hz);
        sum += db; squares += db * db;
    }
    return sqrt(squares / n - sum / n * (sum / n));
}
static void test_loops(void)
{
    static const char *const name[ES_LAYERS + 1] = {"fan", "buzz", "whine", "roar", "growl", "jet", "rumble", "air"};
    EsLoop l, twin;
    size_t bytes = 0;
    int k, c;
    uint32_t i;
    for (k = 0; k <= ES_AIR; ++k) {
        int seam = 0, inside = 0, top = 0;
        assert(es_build(&l, k, 0) && l.pcm && (l.channels == 1 || l.channels == 2) && l.rms > 0.05f && l.rms < 0.7f);
        for (c = 0; c < l.channels; ++c)
            for (i = 0; i < l.frames; ++i) {   /* it turns without a seam, and stays below full scale */
                int a = l.pcm[i * (uint32_t)l.channels + (uint32_t)c], b = l.pcm[(i + 1) % l.frames * (uint32_t)l.channels + (uint32_t)c];
                int step = b > a ? b - a : a - b;
                if (i + 1 < l.frames) { if (step > inside) inside = step; } else if (step > seam) seam = step;
                top = a > top ? a : -a > top ? -a : top;
            }
        assert(seam <= inside && top < 32000);
        bytes += (size_t)l.frames * (size_t)l.channels * 2u;
        printf("%-6s %5.1f s, %d Hz, %d channel(s), rms %.2f\n", name[k], (double)l.frames / l.rate, l.rate, l.channels, (double)l.rms);
        /* what stands alone for minutes, the whine beside an idling engine and the air in cruise, must not be told to come round */
        assert(k != ES_WHINE || l.frames >= 8u * (uint32_t)l.rate); assert(k != ES_AIR || l.frames >= 16u * (uint32_t)l.rate);
        if (k == ES_WHINE) {   /* heard alone, its strongest tone lives but does not howl up and down (all of it spread wavers by 6 dB) */
            double waver = waver_db(&l, 4650.0);
            printf("       its tone wavers by %.1f dB\n", waver);
            assert(waver > 0.5 && waver < 5.0);
        }
        if (k == ES_FAN) {   /* 24 blades at 2900 rpm */
            double blades = around_db(&l, 24.0 * 2900.0 / 60.0);
            assert(blades > around_db(&l, 1000.0) + 12.0 && blades > around_db(&l, 2.0 * 1160.0) + 3.0);
        }
        if (k == ES_BUZZ) {   /* multiples of the shaft, not only the blades'; no other engine has the same */
            assert(around_db(&l, 5.0 * 48.33) > around_db(&l, 5.5 * 48.33) + 20.0);
            assert(es_build(&twin, k, 1) && memcmp(twin.pcm, l.pcm, 4096) != 0);
            free(twin.pcm);
        }
        if (k == ES_ROAR) { assert(es_build(&twin, k, 0) && !memcmp(twin.pcm, l.pcm, l.frames * 2u)); free(twin.pcm); }   /* always the same */
        free(l.pcm);
    }
    assert(bytes < 3500000u);
}

static void test_mix(void)
{
    EsEngine e = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    EsMix m, last;
    float n1;
    int k;
    es_mix(&e, &m);
    for (k = 0; k < ES_LAYERS; ++k) assert(m.db[k] <= -80.0f && m.pitch[k] >= 0.0625f);   /* nothing turns, nothing sounds */
    e.fuel = 1.0f;
    for (n1 = 5.0f; n1 <= 104.0f; n1 += 0.25f) {   /* up through the whole range: no step, no layer falls but the growl and the buzz-saw */
        e.n1 = n1;
        e.fan = ea_a380_n1(n1);
        e.n2 = 69.5f * powf(n1 / 26.4f, n1 < 26.4f ? 0.6f : 0.27f);
        es_mix(&e, &m);
        for (k = 0; k < ES_LAYERS && n1 > 5.0f; ++k) {
            if (m.db[k] < -45.0f || last.db[k] < -45.0f) continue;   /* below hearing: a layer comes and goes from nothing */
            if (k != ES_GROWL && k != ES_BUZZ) assert(m.db[k] >= last.db[k] - 1e-3f);
            assert(fabsf(m.db[k] - last.db[k]) < (k == ES_GROWL || k == ES_BUZZ ? 4.0f : 1.0f));
            assert(m.pitch[k] >= last.pitch[k] - 1e-4f && isfinite(m.db[k]));
        }
        if (e.fan < 66.0f) assert(m.db[ES_BUZZ] <= ES_SILENT);   /* blade tips below the speed of sound */
        if (n1 > 26.4f) assert(m.db[ES_GROWL] < -90.0f);      /* a running engine does not growl */
        last = m;
    }
    e.n1 = 100.0f; e.fan = ea_a380_n1(100.0f); es_mix(&e, &m);
    assert(m.db[ES_BUZZ] > -20.0f && fabsf(m.pitch[ES_FAN] * 1160.0f - 972.0f) < 2.0f);   /* take-off: 24 blades at 83.8 % of 2900 rpm */
    e.n1 = 12.0f; e.fan = ea_a380_n1(12.0f); e.n2 = 45.0f; es_mix(&e, &m); assert(m.db[ES_GROWL] > -23.0f && m.db[ES_GROWL] > m.db[ES_FAN]);   /* the start */
    e.fuel = 0.0f; es_mix(&e, &m); assert(m.db[ES_GROWL] < -90.0f && m.db[ES_JET] <= ES_SILENT);
    e.n1 = 2.0f; e.n2 = 15.0f; es_mix(&e, &last); e.starter = 1.0f; es_mix(&e, &m); assert(m.db[ES_ROAR] > last.db[ES_ROAR] + 6.0f);   /* hiss of the starter */
    /* airflow: nothing at taxi speed, 12 dB for twice the speed */
    assert(es_air_db(30.0f, 30.0f) == ES_SILENT && es_air_db(NAN, 0.0f) == ES_SILENT);
    assert(fabsf(es_air_db(280.0f, 260.0f) - es_air_db(140.0f, 130.0f) - 12.04f) < 0.1f && es_air_db(262.0f, 488.0f) > -30.5f && es_air_db(262.0f, 488.0f) < -28.5f);
}

int main(void)
{
    test_place();
    test_scales();
    test_pitch();
    test_hurry();
    test_ear();
    test_limit();
    test_makeup();
    test_loops();
    test_mix();
    puts("engine sound: distance, direction, cabin and airspeed, four speeds that differ, Doppler (also at faster time, for a moving camera), an ear's weighting, limiter, make-up, loops without a seam, blade and buzz-saw tones, levels without a step passed");
    return 0;
}
