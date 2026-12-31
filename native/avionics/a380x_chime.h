/* SPDX-License-Identifier: GPL-3.0-or-later
 * Small sound helpers without X-Plane calls: the single chime of the ECAM and the other attention getters, made by this code,
 * and the reader for X-Plane's own 8-bit alert voices.
 */
#ifndef A380X_CHIME_H
#define A380X_CHIME_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { CHIME_RATE = 22050, CHIME_SAMPLES = 22050 * 9 / 10 };

/* One struck tone: 1000 Hz with its third harmonic at -10 dB, 2 ms attack, gone after 0.9 s (60 dB in 0.8 s,
 * the harmonic twice as fast). */
static void chime_single(short *out)
{
    const double w = 2.0 * 3.14159265358979323846 * 1000.0 / CHIME_RATE;
    for (int i = 0; i < CHIME_SAMPLES; ++i) {
        double t = (double)i / CHIME_RATE, attack = t < 0.002 ? t / 0.002 : 1.0, tail = fmin(1.0, (0.9 - t) / 0.02);
        double s = exp(-t * 6.9 / 0.8) * sin(w * i) + 0.316 * exp(-t * 6.9 / 0.4) * sin(3.0 * w * i);
        out[i] = (short)lrint(22000.0 * attack * fmax(0.0, tail) * s);
    }
}

/* The other attention getters, for an aircraft without their recordings: pattern and pitch are those of the A380's warning computer.
 * The master warning is four strokes of the single chime, a quarter of a second apart, and a pause; the C chord has the pure thirds of
 * 512 : 640 : 768 Hz; three clicks; the seat belts' low chime; the cavalry charge as in tools/make_cavalry.py, at the rate of its
 * tone generator. malloc'd 16-bit samples, NULL without memory. Those that are looped end where they begin. */
enum { CHIME_CRC, CHIME_CCHORD, CHIME_TRIPLE_CLICK, CHIME_SEATBELT, CHIME_CAVALRY, CHIME_KINDS };
static inline short *chime_make(int kind, unsigned *bytes, int *rate)
{
    static const double seconds[CHIME_KINDS] = {2.25, 1.5, 0.6, 2.0, 0.4};
    const double turn = 2.0 * 3.14159265358979323846;
    const int n = (int)lrint(seconds[kind] * (kind == CHIME_CAVALRY ? 16000 : CHIME_RATE));
    double cycle = 0.0;
    short *out = (short *)malloc((size_t)n * sizeof(short));
    if (!out) return NULL;
    *rate = kind == CHIME_CAVALRY ? 16000 : CHIME_RATE;
    *bytes = (unsigned)n * (unsigned)sizeof(short);
    for (int i = 0; i < n; ++i) {
        const double t = (double)i / *rate, soft = fmin(1.0, fmin(t / 0.005, (seconds[kind] - t) / 0.03));
        double v = 0.0, at;
        switch (kind) {
        case CHIME_CRC:
            for (int k = 0; k < 4 && (at = t - 0.25 * k) >= 0.0; ++k)
                v += 0.6 * fmin(1.0, at / 0.002) * (exp(-at * 6.9 / 0.8) * sin(turn * 1000.0 * at) + 0.316 * exp(-at * 6.9 / 0.4) * sin(turn * 3000.0 * at));
            break;
        case CHIME_CCHORD:
            v = 0.8 * soft * tanh(1.2 * (sin(turn * 512.0 * t) + sin(turn * 640.0 * t) + sin(turn * 768.0 * t)));
            break;
        case CHIME_TRIPLE_CLICK:
            at = fmod(t, 0.26);
            if (t < 0.78) v = 0.9 * fmin(1.0, at / 0.0005) * exp(-at / 0.012) * sin(turn * 1600.0 * at);
            break;
        case CHIME_SEATBELT:
            v = 0.2 * soft * (exp(-t * 6.9 / 1.9) * sin(turn * 494.0 * t) + 0.2 * exp(-t * 6.9 / 1.05) * sin(turn * 988.0 * t));
            break;
        default:
            if (t < 0.2 - 1e-9) v = cycle < 0.5 ? 0.28 : -0.28;
            cycle = fmod(cycle + ((int)(t / 0.04 + 1e-9) % 2 ? 830.0 : 1660.0) / *rate, 1.0);
        }
        out[i] = (short)lrint(32767.0 * v);
    }
    return out;
}

/* Mono PCM, 8 bit (unsigned) or 16 bit, 8..48 kHz, at most 12 s: malloc'd 16-bit samples, brought to the loudness of
 * the aircraft's own call-outs by a soft limiter. 1 = ok. */
static int chime_read_voice(const unsigned char *b, size_t n, short **data, unsigned *bytes, int *rate)
{
    size_t at = 12;
    int bits = 0;
    *data = NULL; *bytes = 0; *rate = 0;
    if (n < 44 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) return 0;
    while (at + 8 <= n) {
        const unsigned char *body = b + at + 8;
        uint32_t size = (uint32_t)b[at + 4] | (uint32_t)b[at + 5] << 8 | (uint32_t)b[at + 6] << 16 | (uint32_t)b[at + 7] << 24;
        if (size > n - at - 8) return 0;
        if (!memcmp(b + at, "fmt ", 4) && size >= 16) {
            bits = body[14] | body[15] << 8;
            *rate = (int)((uint32_t)body[4] | (uint32_t)body[5] << 8 | (uint32_t)body[6] << 16 | (uint32_t)body[7] << 24);
            if ((body[0] | body[1] << 8) != 1 || (body[2] | body[3] << 8) != 1 || (bits != 8 && bits != 16) ||
                *rate < 8000 || *rate > 48000) return 0;
        } else if (!memcmp(b + at, "data", 4) && bits) {
            uint32_t count = size / (uint32_t)(bits / 8), i;
            double peak = 0.0;
            if (!count || count > (uint32_t)*rate * 12u || !(*data = (short *)malloc(count * sizeof(short)))) return 0;
            for (i = 0; i < count; ++i) {
                int v = bits == 8 ? ((int)body[i] - 128) * 256 : (int)(short)(uint16_t)(body[2 * i] | body[2 * i + 1] << 8);
                (*data)[i] = (short)v;
                peak = fmax(peak, fabs((double)v));
            }
            if (peak < 1000.0) { free(*data); *data = NULL; return 0; }   /* a silent replacement file */
            for (i = 0; i < count; ++i)
                (*data)[i] = (short)lrint(30000.0 * tanh(2.5 * (*data)[i] / peak) / tanh(2.5));
            *bytes = count * (unsigned)sizeof(short);
            return 1;
        }
        at += 8 + size + (size & 1u);
    }
    return 0;
}

#endif
