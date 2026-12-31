/* SPDX-License-Identifier: GPL-3.0-or-later
 * What X-Plane does not forgive when a plugin makes, reads and writes values.
 * FINDS unknown value: sim/bench/no_such_value
 * FINDS empty handle: XPLMGetDataf
 * FINDS dead handle: XPLMGetDataf
 * FINDS dead handle: bench/gone
 * FINDS wrong type: sim/cockpit2/controls/gear_handle_down
 * FINDS read-only value written: sim/flightmodel2/position/true_airspeed
 * FINDS beyond the array: sim/cockpit2/engine/actuators/throttle_ratio
 * FINDS not a number: a380x/xp12/no_ref
 * FINDS not a number: sim/cockpit2/controls/flap_ratio
 * FINDS no number for others: bench/nan
 * FINDS absurd value: bench/absurd
 * FINDS made twice: bench/nan
 * FINDS left behind: values
 */
#include "plugin.h"
#include <math.h>
static XPLMDataRef gone, none, gear, speed, levers, flaps;
static float nan_(void *ref) { (void)ref; return NAN; }
static float huge_(void *ref) { (void)ref; return 1e30f; }
static XPLMDataRef make(const char *name, XPLMGetDataf_f f) { return XPLMRegisterDataAccessor(name, xplmType_Float, 0, NULL, NULL, f, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL); }
static void begin(void)
{
    make("bench/nan", nan_); make("bench/nan", nan_); make("bench/absurd", huge_); make("a380x/xp12/no_ref", nan_);   /* an object of the aircraft shows the last one */
    gone = make("bench/gone", huge_); XPLMUnregisterDataAccessor(gone); XPLMUnregisterDataAccessor(gone); none = XPLMFindDataRef("sim/bench/no_such_value");
    gear = XPLMFindDataRef("sim/cockpit2/controls/gear_handle_down"); speed = XPLMFindDataRef("sim/flightmodel2/position/true_airspeed");
    levers = XPLMFindDataRef("sim/cockpit2/engine/actuators/throttle_ratio"); flaps = XPLMFindDataRef("sim/cockpit2/controls/flap_ratio");
}
static void each_frame(int n)
{
    static float v[64]; static int stranger;
    if (n != 5) return;
    XPLMGetDataf(none); XPLMGetDataf(&stranger); XPLMGetDataf(gone); XPLMGetDataf(gear); XPLMSetDataf(speed, 100); XPLMSetDatavf(levers, v, 0, 64); XPLMSetDataf(flaps, NAN);
}
static void finish(void) { }
