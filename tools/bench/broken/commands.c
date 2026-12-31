/* SPDX-License-Identifier: GPL-3.0-or-later
 * Commands that do not exist, start themselves, are never let go or stay behind.
 * FINDS unknown command: sim/bench/no_such_command
 * FINDS empty handle: XPLMCommandOnce
 * FINDS runs in circles: bench/again
 * FINDS made twice: bench/again
 * FINDS command not balanced: bench/held
 * FINDS command not balanced: bench/never_begun
 * FINDS left behind: command functions
 */
#include "plugin.h"
static XPLMCommandRef again;
static int circle(XPLMCommandRef c, XPLMCommandPhase phase, void *ref) { (void)ref; if (phase == xplm_CommandBegin) XPLMCommandOnce(c); return 1; }
static void begin(void) { again = XPLMCreateCommand("bench/again", "starts itself"); XPLMRegisterCommandHandler(again, circle, 1, NULL); XPLMRegisterCommandHandler(again, circle, 1, NULL); }
static void each_frame(int n)
{
    if (n != 5) return;
    XPLMCommandOnce(XPLMFindCommand("sim/bench/no_such_command")); XPLMCommandOnce(again);
    XPLMCommandBegin(XPLMCreateCommand("bench/held", "never let go")); XPLMCommandEnd(XPLMCreateCommand("bench/never_begun", "never pressed"));
}
static void finish(void) { }
