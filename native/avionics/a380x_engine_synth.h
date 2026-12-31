/* SPDX-License-Identifier: GPL-3.0-or-later
 * The A380X's own engine sound, computed (XPLM-free): no recording is used, so it belongs to the project. It is the whole
 * engine where no sound pack is installed, and the jet behind the engines, which FlyByWire's pack lacks, where one is.
 *
 * Eight loops are built once from their spectra (inverse FFT with random phases: noise and tones that repeat without a seam):
 *   fan     the 24 blades (Rolls-Royce's Trent 900 page) passing: 1160 Hz at 100 % N1 = 2900 rpm (EASA TCDS E.012), with harmonics
 *   buzz    buzz-saw: every multiple of the shaft speed, from the shocks of supersonic blade tips; another blade set each engine
 *   whine   compressor tones, locked to N2
 *   roar    broadband noise of fan and core
 *   jet     low noise of the jet mixing with the air behind the engine (stereo)
 *   growl   the deep howl between light-off and idle, 75 rising to 112 Hz: combustors with spray atomisers oscillate at 50 to 120 Hz
 *           at and below idle (Zhu, Dowling, Bray 2001); FlyByWire's recording of a start has it at 77 to 126 Hz (measured)
 *   rumble  what reaches the cabin through the structure
 *   air     the air flowing past the fuselage (stereo, all around the listener; one for the whole aircraft)
 * es_mix gives each layer's level and pitch from the engine's speeds; place and direction are a380x_engine_acoustics.h.
 * docs/ENGINE_SOUND.md.
 */
#ifndef A380X_ENGINE_SYNTH_H
#define A380X_ENGINE_SYNTH_H
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include "a380x_engine_acoustics.h"

enum { ES_FAN, ES_BUZZ, ES_WHINE, ES_ROAR, ES_GROWL, ES_JET, ES_RUMBLE, ES_LAYERS, ES_AIR = ES_LAYERS };   /* air is not an engine's layer */
#define ES_SILENT (-120.0f)

typedef struct { int16_t *pcm; uint32_t frames; int channels, rate; float rms; } EsLoop;   /* rms of the samples, 0..1 */
typedef struct { float re, im; } EsBin;
typedef struct { float hz, db; } EsPoint;   /* level per third of an octave */

static unsigned es_random(unsigned *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return *s; }
static float es_gauss(unsigned *s)   /* sum of 6 uniform numbers: near enough */
{
    float v = 0.0f;
    int i;
    for (i = 0; i < 6; ++i) v += (float)(es_random(s) >> 8) / 16777216.0f;
    return (v - 3.0f) * 1.41421356f;
}
/* Inverse FFT in place, n a power of two. */
static void es_ifft(EsBin *a, int n)
{
    int i, j = 0, len;
    for (i = 1; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j |= bit;
        if (i < j) { EsBin t = a[i]; a[i] = a[j]; a[j] = t; }
    }
    for (len = 2; len <= n; len <<= 1) {
        double step = 6.283185307179586 / len;
        int half = len / 2, k;
        for (k = 0; k < half; ++k) {
            float c = (float)cos(step * k), s = (float)sin(step * k);
            for (i = k; i < n; i += len) {
                EsBin *p = &a[i], *q = &a[i + half];
                float re = q->re * c - q->im * s, im = q->re * s + q->im * c;
                q->re = p->re - re; q->im = p->im - im;
                p->re += re; p->im += im;
            }
        }
    }
}
/* What a recording is made of: its power (its channels averaged) in half octaves from 31 Hz up, looked at in four places. */
enum { ES_BANDS = 20 };
static void es_bands(const unsigned char *pcm, uint32_t bytes, int channels, int rate, float band[ES_BANDS])
{
    enum { N = 8192 };
    const uint32_t frames = pcm && channels > 0 && rate > 0 ? bytes / (2u * (uint32_t)channels) : 0;
    EsBin *a = frames ? (EsBin *)malloc(sizeof(EsBin) * N) : NULL;
    int part, i, c, b;
    memset(band, 0, sizeof(float) * ES_BANDS);
    if (!a) return;
    for (part = 0; part < 4; ++part) {
        const uint32_t from = frames > N ? (uint32_t)((double)(frames - N) * part / 3.0) : 0u;
        float edge = 31.25f * 1.18921f;
        for (i = 0; i < N; ++i) {
            const unsigned char *s = pcm + 2u * ((from + (uint32_t)i) % frames) * (uint32_t)channels;   /* a short loop comes round */
            int sum = 0;
            for (c = 0; c < channels; ++c) sum += (int16_t)(uint16_t)(s[2 * c] | s[2 * c + 1] << 8);
            a[i].re = (float)sum / (32768.0f * (float)channels) * (1.0f - cosf(6.2831853f * (float)i / (float)N));
            a[i].im = 0.0f;
        }
        es_ifft(a, N);   /* of a real signal the way there and back differ only in the sign of the phases */
        for (i = 1, b = 0; i < N / 2; ++i) {
            while (b < ES_BANDS - 1 && (float)i * (float)rate / (float)N > edge) { ++b; edge *= 1.41421356f; }
            band[b] += (a[i].re * a[i].re + a[i].im * a[i].im) / (3.0f * (float)N * (float)N);
        }
    }
    free(a);
}
/* The power an ear gets of it (A-weighted, IEC 61672) at another pitch, behind a low-pass and a high-pass (Hz, 0: open). */
static float es_ear(const float band[ES_BANDS], float pitch, float low_hz, float high_hz)
{
    float power = 0.0f;
    int b;
    for (b = 0; b < ES_BANDS; ++b) {
        const float f = 31.25f * powf(2.0f, 0.5f * (float)b) * pitch, f2 = f * f;
        float w = 1.2589f * f2 * f2 / ((f2 + 424.4f) * sqrtf((f2 + 11599.3f) * (f2 + 544496.4f)) * (1.0f + f2 / 1.48693636e8f));
        if (low_hz > 0.0f) w /= sqrtf(1.0f + (f2 / low_hz / low_hz) * (f2 / low_hz / low_hz));
        if (high_hz > 0.0f) w /= sqrtf(1.0f + (high_hz * high_hz / f2) * (high_hz * high_hz / f2));
        power += band[b] * w * w;
    }
    return power;
}
/* Noise with the given levels per third of an octave (straight lines between the points on a logarithmic frequency scale). */
static void es_noise(EsBin *a, int n, float df, const EsPoint *p, int np, unsigned *seed)
{
    int i, k = 0;
    for (i = 1; i < n / 2; ++i) {
        float hz = (float)i * df, db, amp;
        if (hz < p[0].hz || hz > p[np - 1].hz) continue;
        while (k + 2 < np && hz > p[k + 1].hz) ++k;
        db = p[k].db + (p[k + 1].db - p[k].db) * logf(hz / p[k].hz) / logf(p[k + 1].hz / p[k].hz);
        amp = sqrtf(powf(10.0f, db * 0.1f) * df / (0.2316f * hz)) * 0.5f;
        a[i].re += amp * es_gauss(seed);
        a[i].im += amp * es_gauss(seed);
    }
}
/* A tone with the given level on a bin. The steady part of its power stands on it, the rest is spread over `width` bins to each side:
 * turbulence keeps a fan's tone from standing still. All of it spread wavers by 7 dB, always in the same way when the loop comes round. */
static void es_tone(EsBin *a, int n, int bin, float db, float width, float steady, unsigned *seed)
{
    const float power = powf(10.0f, db * 0.1f), turn = 6.2831853f * (float)(es_random(seed) >> 8) / 16777216.0f;
    int i, reach = (int)(width * 3.0f) + 1;
    float sum = 0.0f, amp;
    for (i = -reach; i <= reach; ++i) sum += expf(-(float)(i * i) / (width * width));
    amp = sqrtf(power * (1.0f - steady) / sum) * 0.5f;
    for (i = -reach; i <= reach; ++i) {
        float w = amp * expf(-0.5f * (float)(i * i) / (width * width));
        if (bin + i < 1 || bin + i >= n / 2) continue;
        a[bin + i].re += w * es_gauss(seed);
        a[bin + i].im += w * es_gauss(seed);
    }
    if (bin < 1 || bin >= n / 2) return;
    a[bin].re += sqrtf(0.5f * power * steady) * cosf(turn);
    a[bin].im += sqrtf(0.5f * power * steady) * sinf(turn);
}
/* Spectrum to samples: channel `ch` of a loop. swell: slow changes of level (share), as gusts of turbulence make them; no number of
 * them divides all others, or their pattern would come round within the loop. */
static void es_render(EsBin *a, int n, float *out, float swell, unsigned *seed)
{
    float phase[4];
    int i, k;
    for (k = 0; k < 4; ++k) phase[k] = 6.2831853f * (float)(es_random(seed) >> 8) / 16777216.0f;
    es_ifft(a, n);
    for (i = 0; i < n; ++i) {
        float m = 0.0f;
        for (k = 0; k < 4 && swell > 0.0f; ++k) m += sinf(6.2831853f * (float)(n > 131072 ? 9 * k + 7 : 3 * k + 2) * (float)i / (float)n + phase[k]);
        out[i] = 2.0f * a[i].re * (1.0f + swell * 0.5f * m);
    }
}
static int es_store(EsLoop *l, const float *left, const float *right, int n, int rate)
{
    float top = 1e-9f;
    double sum = 0.0;
    int i, c;
    l->channels = right ? 2 : 1;
    l->frames = (uint32_t)n;
    l->rate = rate;
    l->pcm = (int16_t *)malloc(sizeof(int16_t) * (size_t)n * (size_t)l->channels);
    if (!l->pcm) return 0;
    for (i = 0; i < n; ++i) {
        if (fabsf(left[i]) > top) top = fabsf(left[i]);
        if (right && fabsf(right[i]) > top) top = fabsf(right[i]);
    }
    for (i = 0; i < n; ++i)
        for (c = 0; c < l->channels; ++c) {
            float v = (c ? right[i] : left[i]) * 0.95f / top;
            l->pcm[i * l->channels + c] = (int16_t)lrintf(v * 32767.0f);
            sum += (double)v * v;
        }
    l->rms = (float)sqrt(sum / ((double)n * l->channels));
    return 1;
}
#define ES_POINTS(p) p, (int)(sizeof(p) / sizeof((p)[0]))
/* Builds one loop; engine: which blade set (buzz only). 1 on success. */
static int es_build(EsLoop *l, int layer, int engine)
{
    static const EsPoint roar[] = {{60, -14}, {160, -4}, {400, -1}, {1000, 0}, {2500, 0}, {5000, -1}, {8000, -6}, {11500, -16}};
    static const EsPoint jet[] = {{16, -26}, {40, -9}, {80, -2}, {160, 0}, {315, -2}, {800, -8}, {2000, -17}, {5500, -32}};
    static const EsPoint rumble[] = {{25, -20}, {50, -3}, {80, 0}, {125, -1}, {200, -6}, {400, -16}, {1000, -32}};
    static const EsPoint air[] = {{50, -20}, {100, -9}, {250, -3}, {500, 0}, {1000, -1}, {2000, -5}, {4000, -12}, {7500, -24}};
    static const EsPoint haystack[] = {{400, -28}, {900, -14}, {1160, -9}, {1500, -9}, {2320, -2}, {3150, 3}, {4500, 4}, {6300, 2}, {9000, -5}, {11800, -18}};
    static const EsPoint hiss[] = {{800, -26}, {2500, -12}, {4600, -2}, {6500, 0}, {9500, -4}, {15000, -20}};
    /* The two that stand alone for minutes are the longest, 8 and 16 s: beside an idling engine a whine of 6 s, and in cruise an
     * airflow of 4 s, could be told to come round (measured: 0.58 and 0.34 alike a loop later). */
    int n = layer == ES_WHINE || layer == ES_AIR ? 262144 : layer == ES_FAN || layer == ES_ROAR ? 131072 : 65536, k, c, ok = 0;
    int rate = layer == ES_WHINE ? 32000 : layer == ES_AIR ? 16000 : layer >= ES_GROWL ? 12000 : 24000, stereo = layer >= ES_JET;
    unsigned seed = 0x380u + 977u * (unsigned)layer + 7919u * (unsigned)engine;
    float df = (float)rate / (float)n;
    EsBin *a = (EsBin *)malloc(sizeof(EsBin) * (size_t)n);
    float *out[2] = {(float *)malloc(sizeof(float) * (size_t)n), stereo ? (float *)malloc(sizeof(float) * (size_t)n) : NULL};
    for (c = 0; c < 8; ++c) es_random(&seed);
    if (a && out[0] && (!stereo || out[1])) {
        for (c = 0; c <= stereo; ++c) {
            float swell = 0.0f;
            memset(a, 0, sizeof(EsBin) * (size_t)n);
            switch (layer) {
            case ES_FAN: {   /* 264 turns in the loop: bin 6336 is the blade passing */
                static const float db[4] = {0.0f, -8.0f, -13.0f, -19.0f};
                for (k = 0; k < 4; ++k) es_tone(a, n, 6336 * (k + 1), db[k], 5.0f + 3.0f * (float)k, 0.5f, &seed);
                es_noise(a, n, df, ES_POINTS(haystack), &seed);
                break;
            }
            case ES_BUZZ:   /* 132 turns; the blades' differences spread the shocks over all multiples of the shaft */
                for (k = 1; k <= 96; ++k) {
                    float away = fabsf(log2f((float)k / 5.0f)), v = fabsf(es_gauss(&seed)) + 0.15f;
                    if (k % 24) es_tone(a, n, 132 * k, -(k < 5 ? 5.0f : 4.5f) * away + 20.0f * log10f(v), 0.8f, 0.0f, &seed);
                }
                break;
            case ES_WHINE: {   /* stages of the compressors at 100 % N2: which ones stand out is our choice, no source tells */
                static const float hz[5] = {1890.0f, 2910.0f, 4650.0f, 5890.0f, 8200.0f}, db[5] = {-12.0f, -8.0f, 0.0f, -2.0f, -13.0f};
                for (k = 0; k < 5; ++k) es_tone(a, n, (int)(hz[k] / df), db[k], 1.7f / df, 0.7f, &seed);
                es_noise(a, n, df, ES_POINTS(hiss), &seed);
                break;
            }
            case ES_ROAR: es_noise(a, n, df, ES_POINTS(roar), &seed); swell = 0.12f; break;
            case ES_GROWL: {   /* narrow, rough, with overtones */
                static const float db[5] = {0.0f, -5.0f, -13.0f, -17.0f, -23.0f};
                for (k = 0; k < 5; ++k) es_tone(a, n, (int)(100.0f * (float)(k + 1) / df), db[k], 6.0f + 3.0f * (float)k, 0.0f, &seed);
                break;
            }
            case ES_JET: es_noise(a, n, df, ES_POINTS(jet), &seed); swell = 0.22f; break;
            case ES_RUMBLE: es_noise(a, n, df, ES_POINTS(rumble), &seed); swell = 0.15f; break;
            default: es_noise(a, n, df, ES_POINTS(air), &seed); swell = 0.10f; break;
            }
            es_render(a, n, out[c], swell, &seed);
        }
        ok = es_store(l, out[0], out[1], n, rate);
    }
    free(a); free(out[0]); free(out[1]);
    return ok;
}

/* What an engine does this frame. n1, n2: X-Plane's; fan: N1 on the A380's scale (ea_a380_n1), what the blades turn with;
 * starter: 0..1. */
typedef struct { float n1, n2, fuel, starter, reverse, fan; } EsEngine;
typedef struct { float db[ES_LAYERS], pitch[ES_LAYERS]; } EsMix;
static float es_log(float ratio, float per_ten) { return per_ten * log10f(ratio > 1e-3f ? ratio : 1e-3f); }
static float es_both(float a, float b) { return 10.0f * log10f(powf(10.0f, 0.1f * a) + powf(10.0f, 0.1f * b)); }   /* two sounds at once, dB */
/* Levels (dB re full scale, one engine, 40 m away in its loudest direction) and pitches. */
static void es_mix(const EsEngine *e, EsMix *m)
{
    float n1 = e->n1 > 0.0f ? e->n1 : 0.0f, n2 = e->n2 > 0.0f ? e->n2 : 0.0f, x = n1 / 100.0f, y = n2 / 100.0f, fan = e->fan > 0.0f ? e->fan : 0.0f;
    float turning = ea_smooth(n1 / 6.0f), shock = ea_smooth((fan - 67.0f) / 12.0f), burn = e->fuel > 0.0f ? 1.0f : 0.0f;
    float full = 3.0f * ea_smooth((n1 - 74.0f) / 26.0f) - 1.5f;   /* the last quarter of thrust adds more than the law of the rest: take-off stands out from climb */
    int i;
    m->db[ES_FAN] = -11.0f + full + es_log(x, 34.0f) + 20.0f * log10f(turning + 1e-6f);
    m->pitch[ES_FAN] = 0.01f * fan;
    m->db[ES_BUZZ] = shock > 0.0f ? -18.0f + 20.0f * log10f(shock) - 0.08f * (n1 > 84.0f ? n1 - 84.0f : 0.0f) : ES_SILENT;
    m->pitch[ES_BUZZ] = 0.01f * fan;
    m->db[ES_WHINE] = -23.0f + es_log(y / 0.68f, y < 0.68f ? 34.0f : 10.0f);
    m->pitch[ES_WHINE] = y;
    m->db[ES_ROAR] = -16.0f + full + es_log(x, 28.0f) - 9.0f * (1.0f - burn);
    /* the reversed flow: as loud as it is fast (as fbs_reverse), to all sides, at full reverse 8 dB above the engine's own roar */
    if (e->reverse > 0.0f) m->db[ES_ROAR] = es_both(m->db[ES_ROAR], -13.0f + es_log(fan / 70.0f, 45.0f) + 20.0f * log10f(ea_smooth(e->reverse) + 1e-6f));
    m->pitch[ES_ROAR] = 0.45f + 0.55f * x;
    m->db[ES_JET] = burn > 0.0f ? -17.0f + es_log(x, 55.0f) : ES_SILENT;
    if (burn > 0.0f && m->db[ES_JET] < -38.0f) m->db[ES_JET] = -38.0f;   /* the burning alone */
    if (burn > 0.0f) m->db[ES_JET] -= 6.0f * e->reverse;                  /* reversed, the fan's air is no longer part of it */
    m->pitch[ES_JET] = 0.6f + 0.4f * x;
    m->db[ES_RUMBLE] = burn > 0.0f ? -27.0f + es_log(x, 16.0f) : -38.0f + es_log(x / 0.26f, 40.0f);
    m->pitch[ES_RUMBLE] = 0.7f + 0.3f * x;
    /* below idle: strongest at 45 % N2, gone when the engine runs by itself */
    m->db[ES_GROWL] = burn > 0.0f ? -21.0f + 20.0f * log10f(ea_smooth((n2 - 24.0f) / 16.0f) * ea_smooth((60.0f - n2) / 9.0f) + 1e-6f) : ES_SILENT;
    m->pitch[ES_GROWL] = 0.75f + 0.25f * (n2 - 27.0f) / 22.0f;
    /* the air of the starter turbine hisses out while it cranks */
    if (e->starter > 0.0f) {
        float air = -30.0f + 20.0f * log10f(e->starter * ea_smooth(n2 / 9.0f) + 1e-6f);
        m->db[ES_ROAR] = es_both(m->db[ES_ROAR], air);
        if (m->pitch[ES_ROAR] < 1.0f) m->pitch[ES_ROAR] += (1.0f - m->pitch[ES_ROAR]) * e->starter * ea_smooth((40.0f - n1 * 3.0f) / 40.0f);
    }
    for (i = 0; i < ES_LAYERS; ++i) {
        if (!(m->db[i] > ES_SILENT)) m->db[i] = ES_SILENT;
        m->pitch[i] = m->pitch[i] < 0.0625f ? 0.0625f : m->pitch[i] > 2.0f ? 2.0f : m->pitch[i];
    }
}
/* Air noise inside, dB re full scale: the pressure of the airflow on the skin is a fixed share of the dynamic pressure (measured:
 * NASA TN D-280, D-430), so 40 dB for ten times the indicated airspeed, and pilots hear a little more of it higher up. The level is
 * ours: in cruise above the engines, and quieter than they are at take-off (docs/ENGINE_SOUND.md). ias, tas in knots. */
static float es_air_db(float ias, float tas)
{
    if (!(ias > 40.0f)) return ES_SILENT;
    return -29.5f + es_log(ias / 265.0f, 40.0f) + 4.0f * (ea_smooth((tas - 270.0f) / 180.0f) - 1.0f) + 20.0f * log10f(ea_smooth((ias - 40.0f) / 40.0f) + 1e-6f);
}
static const unsigned char es_way[ES_LAYERS] = {EA_FRONT, EA_FRONT, EA_FRONT, EA_ROUND, EA_ROUND, EA_JET, EA_JET};

#endif /* A380X_ENGINE_SYNTH_H */
