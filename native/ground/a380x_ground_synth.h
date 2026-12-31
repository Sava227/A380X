/* SPDX-License-Identifier: GPL-3.0-or-later
 * The sounds of the ground vehicles and of the jet bridge to the upper deck: computed here, no recording is used. First the sounds themselves (short loops
 * without a seam and three single ones), then the rules: which of them is how loud and how high while a vehicle does what. Pure C without X-Plane;
 * a380x_ground_sound.inc plays them. docs/GROUND_EQUIPMENT.md, "Sounds". */
#ifndef A380X_GROUND_SYNTH_H
#define A380X_GROUND_SYNTH_H
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "a380x_ground_model.h"

enum { GY_DIESEL4, GY_DIESEL6, GY_GENERATOR, GY_STARTER, GY_COOLER, GY_PUMP, GY_DOLLY, GY_REVERSE,      /* vehicles: engines, what stands on them, their platform, small wheels, beeper */
       GY_DRIVE, GY_WHEELS, GY_LEGS, GY_CANOPY, GY_WARNING, GY_LOOPS,                                   /* the bridge */
       GY_BUMP = GY_LOOPS, GY_BRAKE, GY_SOUNDS, GY_NONE = -1 };                                         /* single ones: soft contact, air brake */
typedef struct { int16_t *pcm; int frames, rate; float level; } GySound;      /* level: dB(A) under full scale. A beeper: while it sounds; a single one: in its loudest eighth of a second */

/* ---- Loudness --------------------------------------------------------------------------------------------------------------------------------- */
/* All levels below are dB(A) at 7 m, the distance of most public figures. 106 dB(A) would be full scale. Our engines at idle, about 88 dB(A) 60 m ahead of
 * the aircraft, come out 11 dB lower than that. On purpose: from idle to take-off they grow by 13 dB in the simulator and by more than 30 in reality, and
 * what is quieter than they are has to be lifted in the same way, or nobody would ever hear it. */
#define GY_FULL_DB 106.0f
#define GY_REF_M 7.0f
#define GY_SIZE_M 3.5f          /* a vehicle is no point: closer than this it does not get louder */
#define GY_REACH_M 2000.0f      /* half as loud at twice the distance, from GY_SIZE_M to here */
#define GY_TOP_DB (-22.0f)      /* all together never louder than this; the aircraft's warnings are at -20 to -14 dB(A) */
#define GY_TOP_PEAK 0.85f       /* nor their peaks higher, of the range there is: diesels are strong where the ear is not */
#define GY_START_DB (-64.0f)    /* what is quieter at the camera does not start .. */
#define GY_END_DB (-68.0f)      /* .. and what has become as quiet as this ends */
#define GY_GRACE_DB 4.0f        /* one that plays gives way only to one that is this much louder: no flutter between two of the same loudness */
#define GY_SILENT (-200.0f)
static inline float gy_amp(float db) { return powf(10.0f, db * 0.05f); }
static inline float gy_db(float amp) { return amp > 1e-10f ? 20.0f * log10f(amp) : GY_SILENT; }
/* What the way through the air does, against the level at 7 m */
static inline float gy_far_db(float metres) { return gy_db(GY_REF_M / (metres < GY_SIZE_M ? GY_SIZE_M : metres > GY_REACH_M ? GY_REACH_M : metres)); }
/* Inside the aircraft X-Plane's bus for outside sounds is muffled by the aircraft's sound bank (10 dB(A), measured). A shut fuselage keeps out more, most of it of
 * what is high: a generator below the nose may be guessed, a beeper not. open: 0 .. 1, a cockpit window or a door: a third of it stays, it is a small hole */
#define GY_BUS_DB (-10.0f)
static inline float gy_wall_db(int sound, float open) { return (sound <= GY_COOLER || sound == GY_WHEELS ? -16.0f : -24.0f) * (1.0f - 0.65f * open); }

/* ---- Tools of the synthesis ------------------------------------------------------------------------------------------------------------------- */
typedef struct { float re, im; } GyBin;
typedef struct { float hz, db; } GyPoint;                /* level per third of an octave */
typedef struct { float hz, ms, amp; } GyMode;            /* what a blow sets swinging: frequency, how long it rings, how strong */
static inline float gy_random(uint32_t *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return (float)(*s >> 8) / 16777216.0f; }      /* 0 .. 1 */
static inline float gy_gauss(uint32_t *s) { float v = -3.0f; int i; for (i = 0; i < 6; ++i) v += gy_random(s); return v * 1.41421356f; }
/* Fourier transform in place, n a power of two. The way there and back differ only in the sign of the phases, and these are random here */
static inline void gy_fft(GyBin *a, int n)
{
    int i, j = 0, len, k;
    for (i = 1; i < n; ++i) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j |= bit;
        if (i < j) { GyBin t = a[i]; a[i] = a[j]; a[j] = t; }
    }
    for (len = 2; len <= n; len <<= 1) for (k = 0; k < len / 2; ++k) {
        const float c = (float)cos(6.283185307179586 * k / len), s = (float)sin(6.283185307179586 * k / len);
        for (i = k; i < n; i += len) {
            GyBin *p = &a[i], *q = &a[i + len / 2];
            const float re = q->re * c - q->im * s, im = q->re * s + q->im * c;
            q->re = p->re - re; q->im = p->im - im; p->re += re; p->im += im;
        }
    }
}
/* Noise and tones are written as a spectrum with random phases: what comes out repeats without a seam */
static inline void gy_noise(GyBin *a, int n, int rate, const GyPoint *p, int points, uint32_t *seed)
{
    const float step = (float)rate / (float)n;
    int i, k = 0;
    for (i = 1; i < n / 2; ++i) {
        const float hz = (float)i * step;
        float amp;
        if (hz < p[0].hz || hz > p[points - 1].hz) continue;
        while (k + 2 < points && hz > p[k + 1].hz) ++k;
        amp = 0.5f * gy_amp(p[k].db + (p[k + 1].db - p[k].db) * logf(hz / p[k].hz) / logf(p[k + 1].hz / p[k].hz)) * sqrtf(step / (0.2316f * hz));
        a[i].re += amp * gy_gauss(seed); a[i].im += amp * gy_gauss(seed);
    }
}
/* wide: over so many lines to each side, as what turns under a changing load; 0 = one steady line */
static inline void gy_tone(GyBin *a, int n, int rate, float hz, float db, int wide, uint32_t *seed)
{
    const int at = (int)(hz * (float)n / (float)rate + 0.5f);
    float sum = 0.0f;
    int i;
    for (i = -2 * wide; i <= 2 * wide; ++i) sum += wide ? expf(-(float)(i * i) / (float)(wide * wide)) : 1.0f;
    for (i = -2 * wide; i <= 2 * wide; ++i) {
        const float turn = 6.2831853f * gy_random(seed), amp = 0.70710678f * gy_amp(db) * sqrtf((wide ? expf(-(float)(i * i) / (float)(wide * wide)) : 1.0f) / sum);
        if (at + i < 1 || at + i >= n / 2) continue;
        a[at + i].re += amp * cosf(turn); a[at + i].im += amp * sinf(turn);
    }
}
/* The spectrum becomes sound and joins `out`, `db` against what is there already. beat > 0: it swells with so many beats in the loop, as air through a fan */
static inline void gy_join(float *out, GyBin *a, int n, float db, int beat, float deep)
{
    double there = 0.0, mine = 0.0;
    float gain;
    int i;
    gy_fft(a, n);
    for (i = 0; i < n; ++i) { there += (double)out[i] * out[i]; mine += (double)a[i].re * a[i].re; }
    gain = mine > 0.0 ? (there > 0.0 ? (float)sqrt(there / mine) : 1.0f) * gy_amp(db) : 0.0f;
    for (i = 0; i < n; ++i) out[i] += gain * a[i].re * (beat ? 1.0f + deep * sinf(6.2831853f * (float)((int64_t)i * beat % n) / (float)n) : 1.0f);
    memset(a, 0, sizeof(GyBin) * (size_t)n);
}
/* A blow at the sample `at` (also between two): a fading oscillation. In a loop it goes on at the beginning */
static inline void gy_blow(float *out, int n, double at, int rate, const GyMode *m, float amp)
{
    const double w = 6.283185307179586 * m->hz / rate, fade = exp(-1000.0 / (m->ms * rate));
    const float cw = (float)(cos(w) * fade), sw = (float)(sin(w) * fade);
    int i = (int)ceil(at), k = (int)(m->ms * 0.007 * rate);
    float c = (float)cos(w * (i - at)) * amp * m->amp, s = (float)sin(w * (i - at)) * amp * m->amp;
    for (i %= n; k > 0; --k) {
        const float t = c * cw - s * sw;
        out[i] += s;
        s = c * sw + s * cw; c = t;
        if (++i == n) i = 0;
    }
}
/* A diesel engine: every firing pushes the exhaust gas out (low, long), makes the block ring (the knock, 1 to 3 kHz) and its injector tick. No cylinder is like the
 * other, no firing like the one before, and at idle the speed hunts: all that makes the half orders and the liveliness of the real sound */
typedef struct { int cylinders; float rpm, uneven; GyMode mode[7]; } GyMotor;
static inline int gy_firings(const GyMotor *m, int n, int rate) { return (int)(m->rpm * (float)n / (120.0f * (float)rate) + 0.5f) * m->cylinders; }
static inline void gy_motor(float *out, int n, int rate, const GyMotor *m, uint32_t *seed)
{
    const int all = gy_firings(m, n, rate);
    const double hunt = 6.2831853 * gy_random(seed);
    float hard[12], late[12];
    int i, k;
    for (i = 0; i < m->cylinders; ++i) { hard[i] = 1.0f + 0.9f * m->uneven * gy_gauss(seed); late[i] = 0.12f * m->uneven * gy_gauss(seed); }
    for (i = 0; i < all; ++i) {
        const int j = i % m->cylinders;
        const float push = hard[j] * (1.0f + 0.8f * m->uneven * gy_gauss(seed));
        double at = (i + late[j] + 0.05f * m->uneven * gy_gauss(seed)) / all;
        at += 0.004 * m->uneven * sin(6.283185307179586 * 2.0 * at + hunt);
        at = (at - floor(at)) * n;
        for (k = 0; k < 7; ++k) gy_blow(out, n, at, rate, &m->mode[k], k < 3 ? push : push * (1.0f + 1.5f * m->uneven * gy_gauss(seed)));
    }
}
/* A tone with overtones from sample `from` on, with soft edges */
static inline void gy_beep(float *out, int from, int count, int edge, int rate, float hz, const float *over, int overs)
{
    int i, k;
    for (i = 0; i < count; ++i) {
        const int side = i < count - 1 - i ? i : count - 1 - i;
        const float soft = side >= edge ? 1.0f : 0.5f - 0.5f * cosf(3.14159265f * (float)side / (float)edge);
        for (k = 0; k < overs; ++k) out[from + i] += soft * over[k] * (float)sin(6.283185307179586 * hz * (k + 1) * i / rate);
    }
}
/* Level of a sound as an ear weighs it (A, IEC 61672), dB against full scale, as if all of it came in `count` samples. a: room for `n` >= frames, a power of two */
static inline float gy_ear(const int16_t *pcm, int frames, int rate, int count, GyBin *a, int n)
{
    double sum = 0.0;
    int i;
    memset(a, 0, sizeof(GyBin) * (size_t)n);
    for (i = 0; i < frames; ++i) a[i].re = (float)pcm[i] / 32768.0f;
    gy_fft(a, n);
    for (i = 1; i < n / 2; ++i) {
        const double f = (double)i * rate / n, q = f * f;
        const double w = 1.2589 * 148693636.0 * q * q / ((q + 424.36) * sqrt((q + 11599.29) * (q + 544496.41)) * (q + 148693636.0));
        sum += ((double)a[i].re * a[i].re + (double)a[i].im * a[i].im) * w * w;
    }
    sum *= 2.0 / ((double)n * count);
    return sum > 1e-20 ? (float)(10.0 * log10(sum)) : GY_SILENT;
}

/* ---- The sounds ------------------------------------------------------------------------------------------------------------------------------ */
static const struct { int frames, rate; } gy_size[GY_SOUNDS] = {      /* one and a quarter megabytes together; what is no power of two has no spectrum */
    {65536, 16000}, {65536, 16000}, {65536, 16000}, {65536, 24000}, {65536, 16000}, {32768, 16000}, {65536, 16000}, {16000, 16000},
    {32768, 16000}, {32768, 8000}, {32768, 16000}, {32768, 16000}, {20000, 16000}, {9600, 16000}, {19200, 24000}};
#define GY_ROOM 65536           /* the longest of them: the room the computation needs, 12 bytes for each sample, given back afterwards */
/* rpm at pitch 1. Firings a second: rpm / 60 x cylinders / 2 */
static const GyMotor gy_small4 = {4, 750.0f, 0.16f, {{68, 20, 1.0f}, {127, 13, 0.75f}, {210, 8, 0.50f}, {980, 3.6f, 0.42f}, {1720, 2.3f, 0.40f}, {2750, 1.4f, 0.26f}, {3900, 0.8f, 0.14f}}};
static const GyMotor gy_large6 = {6, 650.0f, 0.11f, {{54, 24, 1.0f}, {104, 16, 0.80f}, {176, 10, 0.55f}, {760, 4.4f, 0.34f}, {1380, 2.9f, 0.34f}, {2200, 1.7f, 0.22f}, {3400, 0.9f, 0.10f}}};
static const GyMotor gy_set1500 = {6, 1500.0f, 0.05f, {{76, 14, 1.0f}, {150, 9, 0.80f}, {238, 6, 0.55f}, {690, 3.2f, 0.26f}, {1240, 2.0f, 0.22f}, {1980, 1.2f, 0.12f}, {3100, 0.7f, 0.04f}}};
static const GyMotor gy_set1800 = {6, 1800.0f, 0.06f, {{88, 12, 1.0f}, {181, 8, 0.90f}, {290, 5, 0.70f}, {820, 2.8f, 0.36f}, {1500, 1.8f, 0.34f}, {2400, 1.1f, 0.20f}, {3600, 0.7f, 0.08f}}};
#define GY_P(p) p, (int)(sizeof(p) / sizeof((p)[0]))
/* Fills out[0 .. frames - 1]; returns how many samples its level is meant for */
static inline int gy_compose(int sound, float *out, GyBin *a, uint32_t *seed)
{
    static const GyPoint machine[] = {{60, -18}, {200, -7}, {500, -2}, {1200, 0}, {2500, -4}, {5000, -13}, {7900, -26}};      /* fan, belts, gears of an engine */
    static const GyPoint cooling[] = {{50, -14}, {120, -5}, {300, 0}, {700, 0}, {1600, -4}, {3500, -11}, {7900, -24}};       /* a big radiator fan behind a grille */
    static const GyPoint blower[] = {{60, -10}, {150, -2}, {350, 0}, {900, -1}, {2000, -5}, {4500, -12}, {7900, -22}};
    static const GyPoint blast[] = {{100, -20}, {400, -9}, {1000, -3}, {2500, 0}, {5000, -1}, {8000, -5}, {11900, -14}};      /* much air through narrow gaps */
    static const GyPoint flow[] = {{300, -10}, {900, 0}, {2500, -3}, {7000, -18}};
    static const GyPoint stone[] = {{40, -8}, {90, 0}, {250, -2}, {600, -5}, {1500, -11}, {4000, -23}, {7900, -36}};          /* hard little wheels on concrete */
    static const GyPoint rubber[] = {{24, -14}, {45, -2}, {80, 0}, {160, -4}, {315, -10}, {800, -20}, {2000, -34}, {3900, -46}};
    static const GyPoint gears[] = {{150, -12}, {500, -2}, {1100, 0}, {2500, -6}, {6000, -20}};
    static const GyPoint cloth[] = {{200, -14}, {800, -3}, {2000, 0}, {5000, -6}, {7900, -16}};
    static const GyMode iron[4] = {{1240, 9, 1.0f}, {2130, 6, 0.8f}, {3370, 4, 0.6f}, {260, 14, 1.3f}};
    static const GyMode thud[4] = {{58, 52, 1.0f}, {97, 38, 0.8f}, {168, 22, 0.55f}, {305, 12, 0.25f}}, latch = {620, 9, 0.10f};
    const int n = gy_size[sound].frames, rate = gy_size[sound].rate;
    int i, k;
    switch (sound) {
    case GY_DIESEL4: case GY_DIESEL6: {
        const GyMotor *m = sound == GY_DIESEL4 ? &gy_small4 : &gy_large6;
        gy_motor(out, n, rate, m, seed);
        gy_noise(a, n, rate, GY_P(machine), seed); gy_join(out, a, n, sound == GY_DIESEL4 ? -9.0f : -8.0f, gy_firings(m, n, rate), 0.45f);
        break;
    }
    case GY_GENERATOR:           /* 1500 rpm; 400 Hz from 16 pairs of poles, and iron hums at twice that */
        gy_motor(out, n, rate, &gy_set1500, seed);
        for (k = 1; k <= 6; ++k) gy_tone(a, n, rate, 400.0f * (float)k, k == 2 ? 0.0f : k == 1 ? -5.0f : -7.0f - 3.0f * (float)k, 0, seed);
        gy_join(out, a, n, -11.0f, 0, 0.0f);
        gy_noise(a, n, rate, GY_P(cooling), seed); gy_join(out, a, n, -3.0f, 0, 0.0f);
        break;
    case GY_STARTER:             /* a big diesel, the screws of its compressor (lobes passing at 372 Hz) and the air */
        gy_motor(out, n, rate, &gy_set1800, seed);
        for (k = 1; k <= 9; ++k) gy_tone(a, n, rate, 372.0f * (float)k, -2.6f * (float)k + (k == 3 ? 5.0f : 0.0f), 1, seed);
        gy_tone(a, n, rate, 5150.0f, -13.0f, 5, seed);
        gy_join(out, a, n, -1.0f, 0, 0.0f);
        gy_noise(a, n, rate, GY_P(blast), seed); gy_join(out, a, n, -1.0f, 0, 0.0f);
        break;
    case GY_COOLER:              /* a diesel, a blower with 12 blades at 29 turns a second, a piston compressor for the cold */
        gy_motor(out, n, rate, &gy_set1500, seed);
        for (k = 1; k <= 4; ++k) gy_tone(a, n, rate, 351.0f * (float)k, -6.0f * (float)(k - 1), 3, seed);
        for (k = 1; k <= 5; ++k) gy_tone(a, n, rate, 116.7f * (float)k, -4.0f - 3.0f * (float)k, 1, seed);
        gy_join(out, a, n, -3.0f, 0, 0.0f);
        gy_noise(a, n, rate, GY_P(blower), seed); gy_join(out, a, n, 2.0f, 0, 0.0f);
        break;
    case GY_PUMP:                /* gear pump, 10 teeth at 25 turns a second, and oil through valves */
        for (k = 1; k <= 11; ++k) gy_tone(a, n, rate, 250.0f * (float)k, -2.2f * (float)k + (k == 4 ? 4.0f : 0.0f), 1, seed);
        gy_join(out, a, n, 0.0f, 9, 0.12f);
        gy_noise(a, n, rate, GY_P(flow), seed); gy_join(out, a, n, -9.0f, 0, 0.0f);
        break;
    case GY_DOLLY:               /* wheels on concrete, a joint every 1.3 s, loose iron */
        gy_noise(a, n, rate, GY_P(stone), seed); gy_join(out, a, n, 0.0f, 5, 0.25f);
        { double sum = 0.0; float rough; for (i = 0; i < n; ++i) sum += (double)out[i] * out[i]; rough = (float)sqrt(sum / n);
          for (i = 0; i < 46; ++i) gy_blow(out, n, gy_random(seed) * (float)n, rate, &iron[i % 3], rough * (0.25f + 1.0f * gy_random(seed) * gy_random(seed)));
          for (i = 0; i < 6; ++i) for (k = 0; k < 4; ++k) gy_blow(out, n, (float)(i / 2) / 3.0f * (float)n + (float)(i % 2) * 2600.0f + 40.0f * gy_random(seed), rate, &iron[k], rough * (1.5f - 0.5f * (float)(i % 2))); }
        break;
    case GY_REVERSE: {           /* 1250 Hz, half a second on, half a second off */
        static const float over[3] = {1.0f, 0.10f, 0.22f};
        gy_beep(out, 0, 8000, 48, rate, 1250.0f, over, 3);
        return 8000;
    }
    case GY_DRIVE:               /* at 0.8 m/s: the motor's pinion 411 Hz, the slow gear 90 Hz, both with the turns of the shaft beside them */
        for (k = 1; k <= 5; ++k) {
            static const float db[5] = {0.0f, -4.0f, -9.0f, -15.0f, -21.0f};
            gy_tone(a, n, rate, 411.0f * (float)k, db[k - 1], 1, seed);
            gy_tone(a, n, rate, 411.0f * (float)k - 24.2f, db[k - 1] - 11.0f, 1, seed); gy_tone(a, n, rate, 411.0f * (float)k + 24.2f, db[k - 1] - 12.0f, 1, seed);
        }
        gy_tone(a, n, rate, 90.0f, -4.0f, 1, seed); gy_tone(a, n, rate, 180.0f, -8.0f, 1, seed);
        gy_join(out, a, n, 0.0f, 0, 0.0f);
        gy_noise(a, n, rate, GY_P(gears), seed); gy_join(out, a, n, -8.0f, 0, 0.0f);
        break;
    case GY_WHEELS: gy_noise(a, n, rate, GY_P(rubber), seed); gy_join(out, a, n, 0.0f, 3, 0.20f); break;
    case GY_LEGS:                /* two geared motors at almost the same speed, and their screws */
        for (k = 1; k <= 4; ++k) { gy_tone(a, n, rate, 318.0f * (float)k, -5.0f * (float)(k - 1), 1, seed); gy_tone(a, n, rate, 325.5f * (float)k, -2.0f - 5.0f * (float)(k - 1), 1, seed); }
        gy_tone(a, n, rate, 100.0f, -3.0f, 0, seed); gy_tone(a, n, rate, 200.0f, -8.0f, 0, seed);
        gy_join(out, a, n, 0.0f, 8, 0.10f);
        gy_noise(a, n, rate, GY_P(gears), seed); gy_join(out, a, n, -5.0f, 8, 0.25f);
        break;
    case GY_CANOPY:              /* a little motor and the bellows' cloth. Far from the beeper's 880 Hz: it begins when that ends, and must not sound like it */
        gy_tone(a, n, rate, 287.0f, -5.0f, 2, seed); gy_tone(a, n, rate, 574.0f, 0.0f, 2, seed); gy_tone(a, n, rate, 1148.0f, -7.0f, 3, seed); gy_tone(a, n, rate, 1722.0f, -15.0f, 4, seed);
        gy_join(out, a, n, 0.0f, 0, 0.0f);
        gy_noise(a, n, rate, GY_P(cloth), seed); gy_join(out, a, n, -4.0f, 4, 0.40f);
        break;
    case GY_WARNING: {           /* 0.3 s in every 1.25 s, round and not high: it says "I move", not "danger" */
        static const float over[3] = {1.0f, 0.16f, 0.05f};
        gy_beep(out, 0, 4800, 320, rate, 880.0f, over, 3);
        return 4800;
    }
    case GY_BUMP:                /* rubber against the skin, and something light that settles */
        for (k = 0; k < 4; ++k) gy_blow(out, n, 0.0, rate, &thud[k], 1.0f);
        gy_blow(out, n, 0.034 * rate, rate, &latch, 1.0f);
        for (i = 0; i < n; ++i) out[i] *= (1.0f - expf(-(float)i / (0.004f * (float)rate))) * (i < n - 1600 ? 1.0f : (float)(n - 1 - i) / 1600.0f);
        return rate / 8;
    default: {                   /* GY_BRAKE: the air of the brakes goes out */
        float slow = 0.0f, was = 0.0f;
        for (i = 0; i < n; ++i) {
            const float t = (float)i / (float)rate, w = gy_gauss(seed), high = w - was;
            slow += 0.62f * (high - slow); was = w;
            out[i] = slow * (1.0f - expf(-t / 0.012f)) * expf(-t / 0.17f) * (i < n - 2400 ? 1.0f : (float)(n - 1 - i) / 2400.0f);
        }
        return rate / 8;
    }
    }
    return n;
}
/* room: GY_ROOM bins and GY_ROOM floats. 0: no memory */
static inline int gy_make(GySound *s, int sound, GyBin *bins, float *out)
{
    const int n = gy_size[sound].frames;
    uint32_t seed = 0x380u + 7919u * (uint32_t)(sound + 1);
    double mean = 0.0;
    float top = 1e-9f;
    int i, count, whole = 1;
    for (i = 0; i < 8; ++i) gy_random(&seed);
    s->pcm = (int16_t *)malloc(sizeof(int16_t) * (size_t)n);
    if (!s->pcm) return 0;
    memset(bins, 0, sizeof(GyBin) * GY_ROOM); memset(out, 0, sizeof(float) * (size_t)n);
    count = gy_compose(sound, out, bins, &seed);
    if (sound < GY_LOOPS && sound != GY_REVERSE && sound != GY_WARNING) for (i = 0; i < n; ++i) mean += out[i] / n;      /* the pushes of an exhaust go one way */
    for (i = 0; i < n; ++i) { out[i] -= (float)mean; if (fabsf(out[i]) > top) top = fabsf(out[i]); }
    for (i = 0; i < n; ++i) s->pcm[i] = (int16_t)lrintf(out[i] / top * 0.92f * 32767.0f);
    s->frames = n; s->rate = gy_size[sound].rate;
    while (whole < n) whole *= 2;
    s->level = gy_ear(s->pcm, n, s->rate, count, bins, whole);
    return 1;
}

/* ---- The rules: a vehicle -------------------------------------------------------------------------------------------------------------------- */
enum { GY_LAYERS = 4 };                                  /* sounds one vehicle can make at once: its engine, what it carries or lifts with, its beeper; the bridge needs four */
typedef struct { int sound; float db, pitch; } GyLayer;  /* dB(A) at 7 m; GY_SILENT: not now */
typedef struct {
    int motor;                                           /* the loop of its engine, GY_NONE */
    float idle_db, top_db, idle, top;                    /* its engine without load and with all of it: level, pitch */
    float drive, lift, stay;                             /* the load of driving at full speed, of lifting its platform, of its work at the aircraft (< 0: its engine is off there) */
    int unit; float unit_db;                             /* what runs instead of its engine at the aircraft */
    int brakes;                                          /* air brakes */
} GyType;
/* Public figures (docs/GROUND_EQUIPMENT.md): ground power 72 to 75 dB(A) at 7 m in data sheets, 77 to 83 measured beside an aircraft on it; equipment in general no more than
 * 85 dB(A) at 4.6 m (81 at 7 m); portable diesel compressors 70 to 80 at 7 m, and an air starter is four times their size. Trucks idle at 600 to 800 rpm. The rest is ours */
static const GyType gy_types[GV_TYPES] = {
    [GV_STAIRS]         = {GY_DIESEL4, 63, 72, 1.00f, 1.60f, 0.85f, 0.75f, -1.00f, GY_NONE, 0, 0},
    [GV_CATERING]       = {GY_DIESEL6, 65, 74, 1.02f, 1.65f, 0.85f, 0.80f, -1.00f, GY_NONE, 0, 1},
    [GV_CATERING_UPPER] = {GY_DIESEL6, 66, 75, 0.94f, 1.55f, 0.85f, 0.80f, -1.00f, GY_NONE, 0, 1},
    [GV_LOADER]         = {GY_DIESEL4, 66, 76, 1.06f, 1.70f, 0.75f, 0.90f, 0.20f, GY_NONE, 0, 0},
    [GV_BELT]           = {GY_DIESEL4, 63, 71, 1.04f, 1.60f, 0.80f, 0.50f, 0.15f, GY_NONE, 0, 0},
    [GV_TRACTOR]        = {GY_DIESEL4, 65, 74, 1.06f, 1.75f, 0.90f, 0.00f, -1.00f, GY_NONE, 0, 0},
    [GV_DOLLY]          = {GY_NONE, 0, 0, 0, 0, 0, 0, -1.00f, GY_NONE, 0, 0},
    [GV_DISPENSER]      = {GY_DIESEL6, 65, 74, 1.05f, 1.60f, 0.85f, 0.50f, 0.20f, GY_NONE, 0, 1},
    [GV_GPU]            = {GY_DIESEL6, 65, 74, 1.03f, 1.60f, 0.85f, 0.00f, -1.00f, GY_GENERATOR, 76, 1},
    [GV_ASU]            = {GY_DIESEL6, 66, 75, 0.98f, 1.55f, 0.85f, 0.00f, -1.00f, GY_STARTER, 83, 1},
    [GV_ACU]            = {GY_DIESEL6, 66, 75, 1.00f, 1.55f, 0.85f, 0.00f, -1.00f, GY_COOLER, 79, 1},
    [GV_WATER]          = {GY_DIESEL4, 63, 72, 0.95f, 1.50f, 0.85f, 0.00f, 0.25f, GY_NONE, 0, 0},
    [GV_LAVATORY]       = {GY_DIESEL4, 63, 72, 0.98f, 1.50f, 0.85f, 0.50f, 0.25f, GY_NONE, 0, 0},
    [GV_TUG]            = {GY_DIESEL6, 70, 81, 0.86f, 1.65f, 0.55f, 0.00f, 0.00f, GY_NONE, 0, 1},      /* also with the nose gear on its cradle, ready to push */
    [GV_CHOCKS_NOSE] = {.motor = GY_NONE, .unit = GY_NONE}, [GV_CHOCKS_WING] = {.motor = GY_NONE, .unit = GY_NONE}, [GV_CHOCKS_BODY] = {.motor = GY_NONE, .unit = GY_NONE}, [GV_CONE] = {.motor = GY_NONE, .unit = GY_NONE},
};
#define GY_DOLLY_DB 68.0f       /* at full speed */
#define GY_REVERSE_DB 72.0f     /* the quiet class of truck beepers: 87 dB(A) at 1.2 m */
#define GY_PUMP_DB 71.0f
#define GY_BRAKE_DB 72.0f
#define GY_DOCK_DB 62.0f        /* a platform's plate on the sill */
#define GY_COAST_S 4.0f         /* its engine idles for so long before it is switched off */
static inline int gy_sounds(int type) { return gy_types[type].motor != GY_NONE || type == GV_DOLLY; }

typedef struct {
    int known, drives, up;                               /* known: seen in the call before */
    double rolled, raise;
    float speed, lift;                                   /* metres a second, + forwards; the platform's speed, 1 = as planned, + up */
    float load, run, unit, coast;                        /* 0 .. 1: the engine's load, does it run, does what it carries run; seconds it still idles */
} GyVehicle;
/* A share of the way to `to`: the same at 20 and at 100 pictures a second, whole when the time is long */
static inline float gy_follow(float now, float to, float dt, float lag) { return now + (to - now) * dt / (dt + lag); }
static inline float gy_limit(float v, float lo, float hi) { return v > lo ? v < hi ? v : hi : lo; }      /* what is no number becomes lo */
/* One look at a vehicle. dt: real seconds since the last one; tow: how fast it moves the aircraft (tug). The speeds are taken from the pose, so they are right in every kind of service;
 * a faster simulation makes them no higher than they can be. Every layer has its fixed place. *once: a single sound that starts now */
static inline void gy_vehicle(GyVehicle *s, const GsVehicle *v, const GsView *w, double in, double out, double tow, double dt, GyLayer layer[GY_LAYERS], GyLayer *once)
{
    const GyType *t = &gy_types[v->type];
    const int there = in >= 1.0 && !(out > 0.0), platform = v->sill[0] != 0.0, holds = there && v->service == GS_TUG, up = w->raise >= 1.0;
    const float d = gy_limit((float)dt, 0.0f, 1.0f);
    float load = 0.0f, fast;
    int busy, i;
    for (i = 0; i < GY_LAYERS; ++i) { layer[i].sound = GY_NONE; layer[i].db = GY_SILENT; layer[i].pitch = 1.0f; }
    once->sound = GY_NONE;
    if (!s->known) {
        memset(s, 0, sizeof(*s));
        s->known = 1; s->unit = there && t->unit != GY_NONE; s->run = w->driving || t->stay >= 0.0f;
    } else if (d > 0.0f) {
        s->speed = gy_follow(s->speed, holds ? 0.0f : gy_limit((float)((w->rolled - s->rolled) / dt), (float)-GS_SPEED, (float)GS_SPEED), d, 0.25f);
        s->lift = gy_follow(s->lift, platform && v->raise_s > 0.0 ? gy_limit((float)((w->raise - s->raise) / dt * v->raise_s), -1.0f, 1.0f) : 0.0f, d, 0.15f);
        if (s->drives && !w->driving && t->brakes) { once->sound = GY_BRAKE; once->db = GY_BRAKE_DB; once->pitch = 1.0f; }
        if (!s->up && up && platform) { once->sound = GY_BUMP; once->db = GY_DOCK_DB; once->pitch = 1.35f; }
    }
    s->rolled = w->rolled; s->raise = w->raise; s->drives = w->driving; s->up = up;
    fast = fabsf(s->speed) / (float)GS_SPEED;
    if (v->type == GV_DOLLY) {
        layer[0].sound = GY_DOLLY;
        if (fast > 0.02f) { layer[0].db = GY_DOLLY_DB + 25.0f * log10f(fast); layer[0].pitch = 0.62f + 0.38f * fast; }
        return;
    }
    if (t->motor == GY_NONE) return;
    /* the engine */
    busy = w->driving || out > 0.0 || fabsf(s->lift) > 0.02f || t->stay >= 0.0f;
    s->coast = busy ? GY_COAST_S : s->coast - d;
    s->run = gy_limit(s->run + (s->coast > 0.0f ? d / 0.9f : -d / 1.2f), 0.0f, 1.0f);
    if (w->driving && !holds) load = t->drive * (0.35f + 0.65f * fast);
    if (s->lift > 0.02f && t->lift * s->lift > load) load = t->lift * s->lift;
    if (!w->driving && !(out > 0.0) && t->stay > load) load = t->stay;
    if (holds && tow > 0.03) load = 0.45f + 0.55f * gy_limit((float)tow / 1.2f, 0.0f, 1.0f);      /* 500 tonnes and more */
    s->load = gy_follow(s->load, load, d, 0.5f);
    layer[0].sound = t->motor;
    if (s->run > 0.02f) {
        layer[0].db = t->idle_db + (t->top_db - t->idle_db) * s->load + 14.0f * log10f(s->run);
        layer[0].pitch = (t->idle + (t->top - t->idle) * s->load) * (0.45f + 0.55f * s->run);
    }
    /* what it carries, or the pump of its platform. A platform comes down by its weight, and the plate at its end needs less */
    if (t->unit != GY_NONE) {
        s->unit = gy_limit(s->unit + (there ? d / 4.0f : -d / 2.5f), 0.0f, 1.0f);
        layer[1].sound = t->unit;
        if (s->unit > 0.02f) { layer[1].db = t->unit_db + 24.0f * log10f(s->unit); layer[1].pitch = 0.40f + 0.60f * s->unit; }
    } else if (platform) {
        layer[1].sound = GY_PUMP;
        if (fabsf(s->lift) > 0.05f) {
            layer[1].db = GY_PUMP_DB + 16.0f * log10f(fabsf(s->lift)) - (s->lift < 0.0f ? 5.0f : 0.0f) - (w->raise > 0.75 ? 6.0f : 0.0f);
            layer[1].pitch = (s->lift < 0.0f ? 0.80f : 1.0f) * (0.70f + 0.30f * fabsf(s->lift));
        }
    }
    /* backwards: from the wheels, not from the plan */
    layer[2].sound = GY_REVERSE;
    if (s->speed < -0.08f && w->driving && !holds) layer[2].db = GY_REVERSE_DB;
}
/* No two of a kind sound the same: a few per cent of pitch, one dB */
static inline void gy_tint(int row, float *pitch, float *db)
{
    *pitch = 0.965f + 0.07f * (float)fmod((row + 1) * 0.6180339887, 1.0); *db = -1.0f + 2.0f * (float)fmod((row + 1) * 0.7548776662, 1.0);      /* evenly spread: neighbours differ most */
}

/* ---- The rules: the bridge -------------------------------------------------------------------------------------------------------------------- */
/* American bridges ring a bell of 98 dB 3 m away; the European standard asks for 80 to 100 dB(A) at 1 m. Ours: 94 at 1 m, a beep in every 1.25 s. The electric drive is ours:
 * hydraulic noise is rare on new bridges, their motors and gears are what one hears. X-Plane's own bridges, which often move beside ours, play 10 m away like 82 dB(A) on
 * this scale (measured), a high squeal of 1.5 to 4 kHz. Ours is as loud as our ground power unit, some 10 dB under them, and lower in pitch: heard beside them, not over them */
#define GY_WARNING_DB 77.0f
#define GY_DRIVE_DB 78.0f       /* at 0.8 m/s; ub_schedule gives it 0.5 to 1.0 */
#define GY_WHEELS_DB 73.0f
#define GY_LEGS_DB 75.0f
#define GY_CANOPY_DB 69.0f
#define GY_BUMP_DB 67.0f
typedef struct { int known, docked; double left, right, legs, canopy; float roll, lift, fold; } GyBridge;
/* way: 0 parked .. 2 at the door; left, right: metres its wheels have rolled; legs: their length in metres; canopy 0 .. 1; lamps: it moves or is about to. Without
 * them all is silent: at the door it follows the loading and the gusts by millimetres.
 * All of it sounds at the drive under the tunnel; the canopy (gy_canopy) and the soft contact at the door sound at the cab */
static inline void gy_bridge(GyBridge *s, double way, double left, double right, double legs, double canopy, int lamps, double dt, GyLayer layer[GY_LAYERS], GyLayer *once)
{
    const float d = gy_limit((float)dt, 0.0f, 1.0f);
    const int docked = way >= 1.9995;
    int i;
    for (i = 0; i < GY_LAYERS; ++i) { layer[i].sound = GY_NONE; layer[i].db = GY_SILENT; layer[i].pitch = 1.0f; }
    once->sound = GY_NONE;
    if (!s->known) { memset(s, 0, sizeof(*s)); s->known = 1; }
    else if (d > 0.0f) {
        s->roll = gy_follow(s->roll, gy_limit((float)((fabs(left - s->left) + fabs(right - s->right)) * 0.5 / dt), 0.0f, 1.2f), d, 0.25f);
        s->lift = gy_follow(s->lift, gy_limit((float)((legs - s->legs) / dt), -0.4f, 0.4f), d, 0.5f);
        s->fold = gy_follow(s->fold, canopy != s->canopy ? canopy > s->canopy ? 1.0f : -1.0f : 0.0f, d, 0.12f);
        if (docked && !s->docked) { once->sound = GY_BUMP; once->db = GY_BUMP_DB; once->pitch = 1.0f; }
    }
    s->left = left; s->right = right; s->legs = legs; s->canopy = canopy; s->docked = docked || (s->docked && way > 1.98);
    layer[0].sound = GY_DRIVE; layer[1].sound = GY_WHEELS; layer[2].sound = GY_WARNING; layer[3].sound = GY_LEGS;
    if (s->roll > 0.03f) {
        layer[0].db = GY_DRIVE_DB + 14.0f * log10f(s->roll / 0.8f); layer[0].pitch = gy_limit(0.25f + 0.75f * s->roll / 0.8f, 0.30f, 1.30f);
        layer[1].db = GY_WHEELS_DB + 20.0f * log10f(s->roll / 0.8f); layer[1].pitch = gy_limit(0.72f + 0.36f * s->roll / 0.8f, 0.72f, 1.25f);
    }
    if (lamps && !(canopy > 0.0)) layer[2].db = GY_WARNING_DB;
    if (lamps && fabsf(s->lift) > 0.008f) { layer[3].db = GY_LEGS_DB + 10.0f * log10f(gy_limit(fabsf(s->lift) / 0.15f, 0.1f, 2.0f)); layer[3].pitch = 0.62f + 0.9f * fabsf(s->lift) / 0.4f; }
}
/* The canopy's motor, at the cab */
static inline void gy_canopy(const GyBridge *s, GyLayer *l)
{
    l->sound = GY_CANOPY; l->db = fabsf(s->fold) > 0.05f ? GY_CANOPY_DB + 20.0f * log10f(fabsf(s->fold)) : GY_SILENT; l->pitch = s->fold < 0.0f ? 0.93f : 1.0f;
}

/* ---- Who plays --------------------------------------------------------------------------------------------------------------------------------- */
/* The `most` loudest of n. ear: level at the camera, dB(A) under full scale; plays: it is sounding now, which counts GY_GRACE_DB. chosen[i] = 1: it may */
static inline int gy_choose(const float *ear, const unsigned char *plays, int n, int most, unsigned char *chosen)
{
    int i, k, count = 0;
    memset(chosen, 0, (size_t)n);
    for (k = 0; k < most; ++k) {
        float top = GY_SILENT;
        int best = -1;
        for (i = 0; i < n; ++i) {
            const float e = ear[i] + (plays[i] ? GY_GRACE_DB : 0.0f);
            if (!chosen[i] && ear[i] > (plays[i] ? GY_END_DB : GY_START_DB) && e > top) { top = e; best = i; }
        }
        if (best < 0) break;
        chosen[best] = 1; ++count;
    }
    return count;
}
#endif
