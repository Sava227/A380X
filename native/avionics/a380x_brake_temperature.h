/* SPDX-License-Identifier: GPL-3.0-or-later
 * Temperature of a brake: the outside air plus 1000 C times the energy X-Plane counts as absorbed (1.0: the brake fails).
 * The WHEEL page shows it and turns amber above 300 C (FlyByWire's Wheel.tsx); the ECAM calls BRAKES HOT at the same value
 * and keeps the caution until 290 C, so that it does not come and go while the aircraft taxies.
 */
#ifndef A380X_BRAKE_TEMPERATURE_H
#define A380X_BRAKE_TEMPERATURE_H

static inline double a380x_brake_temperature(double outside_c, double absorbed)
{
    return outside_c + 1000.0 * (absorbed > 0.0 ? absorbed < 1.0 ? absorbed : 1.0 : 0.0);
}

static inline int a380x_brakes_hot(int hot, double hottest_c) { return hottest_c > (hot ? 290.0 : 300.0); }

#endif
