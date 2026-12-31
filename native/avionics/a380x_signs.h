/* SPDX-License-Identifier: GPL-3.0-or-later
 * Overhead SIGNS switches SEAT BELTS and NO MOBILE. X-Plane's own values are the three positions
 * (sim/cockpit2/switches/fasten_seat_belts, no_smoking); docs/OVERHEAD_SWITCHES.md.
 */
#ifndef A380X_SIGNS_H
#define A380X_SIGNS_H
enum { A380X_SIGN_OFF, A380X_SIGN_AUTO, A380X_SIGN_ON };
static inline int a380x_sign_position(int raw) { return raw < A380X_SIGN_OFF ? A380X_SIGN_OFF : raw > A380X_SIGN_ON ? A380X_SIGN_ON : raw; }
/* FBW A380_Cockpit_Behavior.xml SEATBELT, AUTO: an engine above 10 % N1 and (slats at 19 degrees or a main gear downlocked) */
static inline int a380x_seat_belt_sign(int position, float highest_n1, float slat_deg, int main_gear_downlocked)
{
    return position == A380X_SIGN_ON || (position == A380X_SIGN_AUTO && highest_n1 > 10.0f && (slat_deg >= 19.0f || main_gear_downlocked));
}
#endif
