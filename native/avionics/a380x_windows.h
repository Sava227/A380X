/* SPDX-License-Identifier: GPL-3.0-or-later
 * The cockpit windows (ATA 30): which of X-Plane's window and probe heaters are on, and the motion of a wiper. No X-Plane calls
 * (docs/COCKPIT_GLASS.md). */
#ifndef A380X_WINDOWS_H
#define A380X_WINDOWS_H
#include <math.h>
#include "a380x_elec.h"

/* Who feeds a heater, by side. Our assignment: the manuals at hand name no buses. As with the wipers, the RAT keeps the captain's side. */
#define A380X_HEAT_LEFT (A380X_ELN_BIT(A380X_ELN_AC1) | A380X_ELN_BIT(A380X_ELN_AC_ESS))
#define A380X_HEAT_RIGHT A380X_ELN_BIT(A380X_ELN_AC2)
#define A380X_HEAT_STBY A380X_ELN_BIT(A380X_ELN_AC1)

typedef struct {
    const char *name, *failure;               /* X-Plane's switch; and its failure, where the glass has to know it */
    int index;                                /* in an array; -1: a value of its own */
    int flying;                               /* only in flight: a TAT probe is not heated on the ground */
    uint32_t supply;                          /* any of these buses */
} A380XHeater;

enum { A380X_WINDOWS = 4, A380X_HEATERS = 16 };   /* first the windows, in X-Plane's order: captain's and first officer's windshield, left and right side */
static const A380XHeater a380x_heaters[A380X_HEATERS] = {
    {"sim/cockpit2/ice/ice_window_heat_on_window", "sim/operation/failures/rel_ice_window_heat", 0, 0, A380X_HEAT_LEFT},
    {"sim/cockpit2/ice/ice_window_heat_on_window", "sim/operation/failures/rel_ice_window_heat_cop", 1, 0, A380X_HEAT_RIGHT},
    {"sim/cockpit2/ice/ice_window_heat_on_window", "sim/operation/failures/rel_ice_window_heat_l_side", 2, 0, A380X_HEAT_LEFT},
    {"sim/cockpit2/ice/ice_window_heat_on_window", "sim/operation/failures/rel_ice_window_heat_r_side", 3, 0, A380X_HEAT_RIGHT},
    {"sim/cockpit2/ice/ice_pitot_heat_on_pilot", NULL, -1, 0, A380X_HEAT_LEFT},
    {"sim/cockpit2/ice/ice_pitot_heat_on_copilot", NULL, -1, 0, A380X_HEAT_RIGHT},
    {"sim/cockpit2/ice/ice_pitot_heat_on_standby", NULL, -1, 0, A380X_HEAT_STBY},
    {"sim/cockpit2/ice/ice_static_heat_on_pilot", NULL, -1, 0, A380X_HEAT_LEFT},
    {"sim/cockpit2/ice/ice_static_heat_on_copilot", NULL, -1, 0, A380X_HEAT_RIGHT},
    {"sim/cockpit2/ice/ice_static_heat_on_standby", NULL, -1, 0, A380X_HEAT_STBY},
    {"sim/cockpit2/ice/ice_AOA_heat_on", NULL, -1, 0, A380X_HEAT_LEFT},
    {"sim/cockpit2/ice/ice_AOA_heat_on_copilot", NULL, -1, 0, A380X_HEAT_RIGHT},
    {"sim/cockpit2/ice/ice_AOA_heat_on_stby", NULL, -1, 0, A380X_HEAT_STBY},
    {"sim/cockpit2/ice/ice_TAT_heat_on", NULL, -1, 1, A380X_HEAT_LEFT},
    {"sim/cockpit2/ice/ice_TAT_heat_on_copilot", NULL, -1, 1, A380X_HEAT_RIGHT},
    {"sim/cockpit2/ice/ice_TAT_heat_on_stby", NULL, -1, 1, A380X_HEAT_STBY},
};

typedef struct {
    int button;                               /* PROBE & WINDOW HEAT: 0 AUTO, 1 ON */
    int engine, flying;                       /* an engine runs; the aircraft is off the ground */
    uint32_t buses;                           /* powered (A380X_ELN_BIT) */
    int failed[A380X_WINDOWS];
} A380XHeatIn;

/* AUTO heats while an engine runs or the aircraft flies, ON also before the engine start. Without supply or with a failure a
 * heater stays cold. */
static inline int a380x_heater_on(const A380XHeatIn *in, int i)
{
    const A380XHeater *h = &a380x_heaters[i];
    if (!in->button && !in->engine && !in->flying) return 0;
    if (h->flying && !in->flying) return 0;
    return (in->buses & h->supply) != 0 && !(i < A380X_WINDOWS && in->failed[i]);
}

/* A wiper's crank, turn: 0 at rest, 1 at the far end, 2 at rest again. The blade is slow at both ends of the stroke, and at OFF or
 * without power it goes on to the end of its turn, where it lies below the glass. mode 1 SLOW 112, 2 FAST 158 strokes a minute, the
 * beat of the wiper sounds. Returns where the blade stands, 0..1. */
static inline float a380x_wiper(float *turn, int mode, float dt)
{
    if (mode || *turn > 0.0f) {
        *turn += dt * (mode == 2 ? 2.63f : 1.87f);
        if (*turn >= 2.0f) *turn = mode ? fmodf(*turn, 2.0f) : 0.0f;
    }
    return 0.5f - 0.5f * cosf(*turn * 3.14159265f);
}
#endif
