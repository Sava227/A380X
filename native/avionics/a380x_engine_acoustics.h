/* SPDX-License-Identifier: GPL-3.0-or-later
 * What the listener's place does to the sound of the A380X's four engines (XPLM-free): distance and air, direction,
 * fuselage, airspeed, the small speed differences between engines, Doppler. The FlyByWire pack player
 * (a380x_fbw_sound.inc) and the plugin's own engine sound (a380x_engine_sound.inc) both use it; docs/ENGINE_SOUND.md.
 *
 * Aircraft axes relative to the CG as in the sound pack: x right, y up, z aft (metres). 0 degrees = straight ahead of
 * the engine. Levels are relative to 40 m in the loudest direction outside, to the captain's seat inside.
 * The laws are simple shapes of our own. What they follow is public: air ISO 9613-1; fan and compressor noise ahead of the engine and
 * jet noise behind it Heidmann, NASA TM X-71763, and Stone, NASA TM X-71618; the airflow that keeps the engines' sound from the
 * fuselage ahead of them, and hardly behind, Gaffney, McAlpine, Kingan (University of Southampton, 2018).
 */
#ifndef A380X_ENGINE_ACOUSTICS_H
#define A380X_ENGINE_ACOUSTICS_H
#include <math.h>
#include <string.h>

enum { EA_N = 4 };
/* Which way a sound leaves the engine: ahead (fan, compressors, buzz-saw), behind (jet), all round (starter, reverser). */
enum { EA_FRONT, EA_JET, EA_ROUND, EA_WAYS };

static const float ea_engine_at[EA_N][3] = {   /* the pack's Engine_<n> emitters: the fan */
    {-25.70f, -1.46f, 0.38f}, {-14.86f, -2.02f, -7.15f}, {14.86f, -2.02f, -7.15f}, {25.70f, -1.46f, 0.38f} };
#define EA_JET_AFT 5.5f                        /* the jet is heard from behind the nozzle */
static const float ea_captain_at[3] = {-0.55f, 1.90f, -28.00f};

#define EA_SPEED_DB 15.0f                      /* how far the engines sink into the cockpit's air noise in cruise */

typedef struct {
    double distance;                           /* listener to fan, m */
    float deg;                                 /* and how far off straight ahead of it he is */
    float out_db[EA_WAYS], cut_hz[EA_WAYS];    /* outside law: level, low-pass (0: open) */
    float room_db[EA_WAYS];                    /* inside, against the captain's seat (0 there) */
    float speed_db;                            /* inside, engines against airspeed (0 .. -EA_SPEED_DB) */
    float idle_db;                             /* inside, outside sounds through the wall: idle drowns in the cockpit's own fans */
    float pitch;                               /* own small speed difference x Doppler */
    double last_distance, receding;
    int tracked;                               /* distances known since the camera is where it is: 0 none, then up to a few */
} EaEngine;
typedef struct {
    EaEngine e[EA_N];
    double clock;
    double hurry, eye_speed;                   /* how much faster than life the aircraft moves (0: as in life); the camera over the ground, m/s */
} EaState;

static inline float ea_smooth(float t) { t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t; return t * t * (3.0f - 2.0f * t); }
static inline float ea_db(float db) { return powf(10.0f, db * 0.05f); }
/* The pack lets its small outside sources (packs, APU) fade by 10 dB for ten times the distance; a point source loses 20. This is
 * the rest, from 25 m on: without it the pack outlets were louder than four idling engines a kilometre behind the aircraft. */
static inline float ea_far(double d) { return d > 25.0 ? (float)sqrt(25.0 / d) : 1.0f; }
/* N1 on the A380's own scale: 18.6 % at idle, 83.8 % at take-off thrust, in proportion below idle. FlyByWire's curves are made
 * for it and the blades sound with it; X-Plane's N1 goes from 26 to 100 % for the same thrusts. The same formula as
 * a380x_thrust_shown_n1, for when that reading (a380x/xp12/engine/n1_percent, the one on the E/WD) is not there. */
static inline float ea_a380_n1(float xp)
{
    float u;
    if (!isfinite(xp)) return NAN;
    if (xp <= 0.0f) return 0.0f;
    u = (powf(0.01f * xp, 1.0f / 3.6f) - 0.69f) / 0.31f;
    return u > 0.0f ? 18.6f + 65.2f * u : 18.6f * xp / 26.29f;
}
static inline float ea_xp_n1(float a380) { return a380 > 18.6f ? 100.0f * powf(0.69f + 0.31f * (a380 - 18.6f) / 65.2f, 3.6f) : 26.29f * a380 / 18.6f; }   /* the way back */
/* Slow random curve, -1 .. 1, one new value per unit of t (no state, so nothing to reset). */
static inline float ea_noise(int seed, double t)
{
    double i = floor(t), v[2];
    int k;
    float f = ea_smooth((float)(t - i));
    for (k = 0; k < 2; ++k) {
        double h = sin((i + k) * 12.9898 + seed * 78.233) * 43758.5453;
        v[k] = 2.0 * (h - floor(h)) - 1.0;
    }
    return (float)(v[0] + (v[1] - v[0]) * f);
}
/* Outside: 17 dB per tenfold distance (point sources in the open lose 20; a little less keeps a far take-off audible),
 * levelling off within the engine's own size. */
static inline float ea_distance_db(double d)
{
    float db = -8.5f * log10f((float)((d * d + 484.0) / 2084.0));
    return db > 1.6f ? 1.6f : db;
}
/* What the air leaves of the treble (ISO 9613-1, 15 C, 70 %: -3 dB at 4 kHz per 100 m, at 760 Hz per km). */
static inline float ea_air_hz(double d) { return d < 1.0 ? 20000.0f : 4000.0f * powf((float)(100.0 / d), 0.72f); }
static inline float ea_way_db(int way, float deg)
{
    static const float at[7] = {0.0f, 60.0f, 90.0f, 120.0f, 135.0f, 150.0f, 180.0f}, jet[7] = {-12.0f, -9.0f, -6.0f, -1.0f, 0.0f, 0.0f, -3.0f};
    int i;
    if (way == EA_FRONT) return -14.0f * ea_smooth((deg - 35.0f) / 115.0f);
    if (way == EA_ROUND) return -6.0f * ea_smooth((deg - 60.0f) / 120.0f);
    for (i = 0; i < 5 && deg > at[i + 1]; ++i) {}
    return jet[i] + (jet[i + 1] - jet[i]) * (deg - at[i]) / (at[i + 1] - at[i]);
}
/* The intake shades its treble: behind the engine only the low part of the fan is left. */
static inline float ea_way_hz(int way, float deg) { return way == EA_FRONT && deg > 60.0f ? 20000.0f * powf(2.0f, (60.0f - deg) / 25.0f) : 0.0f; }
static inline float ea_both_hz(float a, float b)
{
    if (!(a > 0.0f)) return b;
    if (!(b > 0.0f)) return a;
    return 1.0f / sqrtf(1.0f / (a * a) + 1.0f / (b * b));
}
/* Distance to engine e's fan or jet and the angle from straight ahead. */
static inline double ea_see(int e, int way, const float at[3], float *deg)
{
    double dx = at[0] - ea_engine_at[e][0], dy = at[1] - ea_engine_at[e][1];
    double dz = at[2] - ea_engine_at[e][2] - (way == EA_JET ? EA_JET_AFT : 0.0f), d = sqrt(dx * dx + dy * dy + dz * dz);
    *deg = d > 0.01 ? (float)(acos(-dz / d) * 57.29577951308232) : 0.0f;
    return d;
}
static inline float ea_inside_db(int e, int way, const float at[3])
{
    float deg;
    double d = ea_see(e, way, at, &deg);
    return -17.0f * log10f((float)(d < 6.0 ? 6.0 : d)) + ea_way_db(way, deg);
}
/* One frame. at: the listener in aircraft axes; n1: percent, NAN unknown; tas: knots. */
static inline void ea_update(EaState *s, const float at[3], int external, const float n1[EA_N], float tas, double dt)
{
    static const float own[EA_N] = {0.18f, -0.27f, 0.31f, -0.12f};   /* percent: engines on one lever position never turn alike */
    const double fast = s->hurry > 0.0 ? s->hurry : 1.0, still = 1.0 - ea_smooth((float)((s->eye_speed - 5.0) / 15.0));
    int e, w, k;
    s->clock += dt;
    for (e = 0; e < EA_N; ++e) {
        EaEngine *g = &s->e[e];
        float deg, gap = 1e9f, same, moving, sway;
        double d = ea_see(e, EA_FRONT, at, &deg);
        g->distance = d;
        g->deg = deg;
        /* turbulence between here and there: far engines swell and fade, their treble most */
        sway = (ea_noise(11 + e, s->clock / 1.1) + 0.6f * ea_noise(31 + e, s->clock / 0.4)) * (float)(d / (d + 250.0));
        for (w = 0; w < EA_WAYS; ++w) {
            float a, room;
            double dw = ea_see(e, w, at, &a);
            g->out_db[w] = ea_distance_db(dw) + ea_way_db(w, a) + (external ? 1.6f * sway : 0.0f);
            g->cut_hz[w] = external ? ea_both_hz(ea_air_hz(dw) * powf(2.0f, 0.4f * sway), ea_way_hz(w, a)) : 0.0f;
            if (g->cut_hz[w] > 16000.0f) g->cut_hz[w] = 0.0f;
            room = external ? 0.0f : ea_inside_db(e, w, at) - ea_inside_db(e, w, ea_captain_at);
            g->room_db[w] = room < -10.0f ? -10.0f : room > 6.0f ? 6.0f : room;
        }
        /* The airflow along the skin bends the intake's sound away from the cockpit and masks the rest; beside and behind the
         * engines more of it stays. */
        g->idle_db = isfinite(n1[e]) ? -8.0f * (1.0f - ea_smooth((n1[e] - 30.0f) / 45.0f)) : 0.0f;
        g->speed_db = external ? 0.0f : -(EA_SPEED_DB - 6.0f * ea_smooth((at[2] + 26.0f) / 20.0f)) * ea_smooth((tas - 140.0f) / 260.0f);
        /* Equal speeds would lock four engines to one: give each its own, less the more they differ already. */
        for (k = 0; k < EA_N; ++k)
            if (k != e && isfinite(n1[k]) && isfinite(n1[e]) && fabsf(n1[k] - n1[e]) < gap) gap = fabsf(n1[k] - n1[e]);
        same = 1.0f / (1.0f + gap * gap / 0.0225f);
        moving = own[e] + 0.07f * ea_noise(51 + e, s->clock / 9.0) + 0.04f * ea_noise(71 + e, s->clock / 2.7);
        g->pitch = 1.0f + 0.01f * same * moving;
        /* Doppler from the distance itself, for a camera that stands still while the aircraft passes. One that rides along hears
         * none (its place may be a picture old, and then every uneven picture would wobble the pitch), nor does one the pilot moves. */
        if (!external || !g->tracked || !(fabs(d - g->last_distance) <= 400.0 * dt * fast + 1.0)) { g->receding = 0.0; g->tracked = external != 0; }
        else if (dt > 0.0) {   /* the first speed counts at once, the next ones make a mean, then it follows smoothly */
            double share = 1.0 - exp(-dt / 0.12);
            if (share < 1.0 / g->tracked) share = 1.0 / g->tracked++;
            g->receding += (still * (d - g->last_distance) / (dt * fast) - g->receding) * share;
        }
        g->last_distance = d;
        if (g->receding != 0.0) {
            double v = g->receding < -200.0 ? -200.0 : g->receding > 250.0 ? 250.0 : g->receding;
            g->pitch *= (float)(340.0 / (340.0 + v));
        }
    }
}
/* Make-up of the engines from their source level (before place and speed): dB at full scale, and how much more for each dB
 * below. A slope of 0 would keep FlyByWire's range (idle too quiet to hear), 0.6 is the player's for the other sounds (idle,
 * climb and take-off almost alike). */
static inline float ea_makeup_db(float level_db, float at_full_db, float slope, float most_db)
{
    float m = at_full_db - slope * level_db;
    return !(m < most_db) ? most_db : m > 0.0f ? m : 0.0f;
}
/* The gain that keeps a power in its limits: below the knee as it is, above it half of every dB, so more thrust stays louder, and
 * however much comes, the top is never passed. knee 0: only the top. */
static inline float ea_limit(double power, double knee, double top)
{
    double g = 1.0, r;
    if (!(power < 1e100)) return 0.0f;
    if (knee > 0.0) { r = power / knee; g = pow(1.0 + r * r, -0.25); }
    r = power * g / top;
    return (float)sqrt(g * pow(1.0 + r * r, -0.5));
}

#endif /* A380X_ENGINE_ACOUSTICS_H */
