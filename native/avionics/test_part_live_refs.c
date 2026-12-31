/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_live_refs.h: a name left over from the aircraft's last load is free, one that somebody gives is taken. */
#include <stdio.h>
#include <string.h>
#include "XPLMDataAccess.h"

static struct { const char *name; int good; } refs[] = {{"sim/time/paused", 1}, {"a380x/xp12/of_the_last_load", 0}, {"a380x/xp12/of_a_script", 1}};
static int asked;
XPLMDataRef XPLMFindDataRef(const char *name)
{
    for (unsigned i = 0; i < sizeof refs / sizeof *refs; ++i) if (!strcmp(refs[i].name, name)) return &refs[i];
    return NULL;
}
int XPLMIsDataRefGood(XPLMDataRef ref) { ++asked; return ref == &refs[0] ? refs[0].good : ref == &refs[1] ? refs[1].good : refs[2].good; }
#include "a380x_live_refs.h"

int main(void)
{
    int bad = 0;
    bad += XPLMFindDataRef("sim/time/paused") != &refs[0];
    bad += XPLMFindDataRef("a380x/xp12/of_the_last_load") != NULL;         /* free: the plugin starts */
    bad += XPLMFindDataRef("a380x/xp12/of_a_script") != &refs[2];          /* taken: it does not */
    bad += asked != 3 || XPLMFindDataRef("a380x/xp12/never_heard_of") != NULL || asked != 3;
    refs[1].good = 1;                                                      /* registered anew */
    bad += XPLMFindDataRef("a380x/xp12/of_the_last_load") != &refs[1];
    printf("live refs: %s\n", bad ? "FAILED" : "names of the last load are free, all 5 checks passed");
    return bad != 0;
}
