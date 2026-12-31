/* SPDX-License-Identifier: GPL-3.0-or-later
 * Too early and at the wrong moment: an object before the value that moves it, and calls the SDK forbids in a value's function.
 * The stick of the pilot is also a device with axes.
 * FINDS made too late: bench/moves_it
 * FINDS wrong moment: XPLMGetMETARForAirport
 * FINDS wrong moment: XPLMInitFlight
 * FINDS unknown value: sim/bench/the_stick_has_axes
 * SCRIPT hands fly 5 30
 * SCRIPT wait 3
 */
#include "plugin.h"
#include "XPLMPlanes.h"
static XPLMDataRef own, use, axes; static XPLMObjectRef object;
static int (*start)(const char *json);   /* X-Plane 12.4 and later: asked for by its name, as our plugins do */
static float one(void *ref) { XPLMFixedString150_t text; (void)ref; XPLMGetMETARForAirport("EDDM", &text); if (start) start("{}"); return 1; }
static void begin(void)
{
    char path[2200]; FILE *f; XPLMGetSystemPath(path); strcat(path, "Output/bench_early.obj");
    if ((f = fopen(path, "w"))) { fputs("A\n800\nOBJ\n\nANIM_begin\nANIM_show 0 1 bench/moves_it\nANIM_end\n", f); fclose(f); }
    object = XPLMLoadObject("Output/bench_early.obj"); remove(path);
    own = XPLMRegisterDataAccessor("bench/moves_it", xplmType_Float, 0, NULL, NULL, one, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    start = (int (*)(const char *))XPLMFindSymbol("XPLMInitFlight"); use = XPLMFindDataRef("sim/joystick/joystick_axis_assignments"); axes = XPLMFindDataRef("sim/joystick/joystick_axis_values");
}
static void each_frame(int n)
{
    int what[4] = {0}; float at[4] = {0}; (void)n;
    XPLMGetDatavi(use, what, 0, 4); XPLMGetDatavf(axes, at, 0, 4);
    if (what[1] == 2 && at[1] > 0.7f) XPLMFindDataRef("sim/bench/the_stick_has_axes");
}
static void finish(void) { XPLMUnregisterDataAccessor(own); if (object) XPLMUnloadObject(object); }
