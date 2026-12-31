/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_efb_situation.inc: what the tablets and the ground services keep in a situation file (docs/SITUATIONS.md).
 * Last include of a380x_efb.c, so it sees every static of it. */
#define SIT_TYPES_ONLY
#include "../afs/a380x_situation_fmt.h"
#include "a380x_efb_situation_table.h"   /* made by tools/build_situation_table.py from situation_tablet.txt: efb_module */
#include "a380x_situation.h"

const SitModule *a380x_efb_situation_module(void) { return &efb_module; }
/* X-Plane's new flight resets the ground services once (fp_flight_update), the file brings them back; but the fuel of the last
 * flight must not come in, and "Pause at T/D" must not take the wait for a lost autopilot. */
void a380x_efb_situation_hold(void)
{
    fp_fuel_begun = 1;
    fp_flight_s = fp_ref(FPR_FLIGHT_TIME, 0.0);
    fp_tod_ap = 0;
}
void a380x_efb_situation_done(void)
{
    a380x_efb_situation_hold();
    efb_changed();
}
