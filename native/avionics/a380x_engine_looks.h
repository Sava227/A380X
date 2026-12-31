/* SPDX-License-Identifier: GPL-3.0-or-later
 * How turning engines look (no X-Plane calls; X-Plane side: a380x_engine_looks.inc, objects: tools/build_engine_looks.py).
 *  - a fan of 24 blades repeats every 15 degrees: turned by more than a quarter of that from one picture to the next it flickers, by
 *    more than half it runs backwards, at 30 pictures a second from 75 rpm on. So: blades only while the fan is slow, in steps that
 *    are clearly seen as turning, a veil that thickens in 16 steps over them, then one disc. The painted mark of the spinner is
 *    smeared in five steps, as an eye would see it.
 *  - mist in the intakes: the air expands into the fan, cools and shows its water when it is damp and the engine pulls hard.
 *  - white vapour from the nozzle for some seconds when a cold engine lights up.
 */
#pragma once
#include <math.h>

enum { A380X_LOOK_ENGINES = 4, A380X_LOOK_BLADES = 24, A380X_LOOK_DISC = 16, A380X_LOOK_MARKS = 5 };
#define A380X_LOOK_VEIL_RPM 30.f        /* the veil starts, 24 blades pass the eye 12 times a second */
#define A380X_LOOK_DISC_RPM 150.f       /* a blade moves by more than its own pitch while the eye collects light (1/50 s) */
#define A380X_LOOK_BLADE_STEP 3.f       /* degrees from picture to picture. The finer lines of the blades repeat up to four times in a pitch: in larger
                                         * steps these already run backwards and the fan only flickers */
#define A380X_LOOK_MARK_STEP 50.f       /* the same for the mark and the shades of the disc (at most three waves around) */

/* blur 0..16, level 0..5: see the objects; calm: seconds since the blades last had to stay behind the fan */
typedef struct { float blade_deg, mark_deg, calm; int blur, level; } A380XFanLook;
typedef struct { float age, strength; int burning, known; } A380XStartVapour;

static inline float a380x_look_clamp(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

static inline float a380x_look_turn(float deg, float step, float most)
{
    deg = fmodf(deg + a380x_look_clamp(step, -most, most), 360.f);
    return deg < 0.f ? deg + 360.f : deg;
}

/* rpm: + in the direction of flight, - when the wind from behind turns a dead fan; blade_most, mark_most: largest steps, degrees */
static inline void a380x_fan_look_update(A380XFanLook *f, float rpm, float blade_most, float mark_most, float dt)
{
    static const float from[A380X_LOOK_MARKS] = {30.f, 120.f, 350.f, 900.f, 1700.f};
    if (!isfinite(rpm) || !(dt > 0.f)) return;
    if (dt > 0.25f) dt = 0.25f;
    float speed = fabsf(rpm), step = rpm * 6.f * dt;
    float x = (speed - A380X_LOOK_VEIL_RPM) / (A380X_LOOK_DISC_RPM - A380X_LOOK_VEIL_RPM) * A380X_LOOK_DISC;
    if (x < (float)f->blur - 0.25f || x > (float)f->blur + 1.25f)        /* a steady speed never flickers between two veils */
        f->blur = (int)a380x_look_clamp(floorf(x), 0.f, A380X_LOOK_DISC);
    while (f->level < A380X_LOOK_MARKS && speed > 1.03f * from[f->level]) ++f->level;
    while (f->level > 1 && speed < 0.97f * from[f->level - 1]) --f->level;
    /* The sharp spinner hangs on the blades. Once these have to stay behind the fan the spinner beside them takes over, or the mark would slow down */
    f->calm = speed < 0.97f * from[0] && fabsf(step) <= blade_most ? f->calm + dt : 0.f;
    if (f->calm <= 0.f && !f->level) f->level = 1;
    f->blade_deg = a380x_look_turn(f->blade_deg, step, blade_most);
    f->mark_deg = f->level ? a380x_look_turn(f->mark_deg, step, mark_most) : f->blade_deg;
    if (f->level == 1 && f->calm > 0.5f) {
        /* and back: the mark is led to the nearest of the 24 blades, by at most a third of its own step: neither jumps or turns back */
        float off = remainderf(f->blade_deg - f->mark_deg, 360.f / A380X_LOOK_BLADES), lead = a380x_look_clamp(off, -0.3f * fabsf(step), 0.3f * fabsf(step));
        f->mark_deg = a380x_look_turn(f->mark_deg, lead, 360.f);
        if (lead == off) { f->level = 0; f->blade_deg = f->mark_deg; }
    }
}

/* 0..1. n1 percent, air temperature Celsius, relative humidity percent (100 in rain), speed through the air m/s */
static inline float a380x_intake_mist(float n1, float temp_c, float humidity, float tas)
{
    if (!isfinite(n1 + temp_c + humidity + tas) || n1 < 40.f) return 0.f;
    float t = temp_c + 273.15f, mach = 0.58f * n1 / 97.f;                  /* at the fan, 97 % = take-off (EASA E.012) */
    float cooler = t * (1.f - 1.f / (1.f + 0.2f * mach * mach));           /* the air is this much colder there ... */
    float ram = tas * tas / 2009.f;                                        /* ... and warmed by the speed of the aircraft */
    float g = logf(a380x_look_clamp(humidity, 5.f, 100.f) / 100.f) + 17.62f * temp_c / (243.12f + temp_c);
    float spread = temp_c - 243.12f * g / (17.62f - g);                    /* down to the dew point (Magnus) */
    float water = a380x_look_clamp(4.85f * expf(0.066f * temp_c) / 8.f, 0.3f, 1.f);      /* cold air holds little of it */
    return a380x_look_clamp((cooler - ram - spread - 11.f) / 8.f, 0.f, 1.f) * water;     /* 11: drops need more than just saturation */
}

/* 0..1, some 7 s from the light-up on; an engine that already runs when the aircraft appears gives none. inward: m/s of the wind that blow from
 * this engine to the fuselage; X-Plane's particles go through walls, from 4 m/s on they would come into the cabin */
static inline float a380x_start_vapour(A380XStartVapour *s, int burning, float n1, float egt_c, float temp_c, float inward, float dt)
{
    if (s->known && burning && !s->burning && n1 < 15.f && isfinite(egt_c + temp_c + inward)) {
        s->strength = a380x_look_clamp((300.f - egt_c) / 200.f, 0.25f, 1.f) * a380x_look_clamp((35.f - temp_c) / 30.f, 0.3f, 1.f)
                    * a380x_look_clamp((4.5f - inward) / 1.5f, 0.f, 1.f);
        s->age = 0.f;
    }
    s->burning = burning;
    s->known = 1;
    if (s->strength <= 0.f) return 0.f;
    if (dt > 0.f) s->age += dt;
    float v = s->strength * (s->age < 0.5f ? s->age * 2.f : s->age < 1.5f ? 1.f : expf((1.5f - s->age) / 1.8f));
    if (!burning || (s->age > 1.5f && v < 0.02f)) v = s->strength = 0.f;
    return v;
}
