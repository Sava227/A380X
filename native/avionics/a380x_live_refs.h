/* SPDX-License-Identifier: GPL-3.0-or-later
 * A second load of the aircraft sees what the first one saw.
 *
 * X-Plane keeps the name of every dataref until it is closed. When the plugin that gave one is unloaded with its aircraft, the
 * dataref is "orphaned" (XPLMDataAccess.h); whether XPLMFindDataRef still finds it is not said there. Our plugins do not start when
 * one of their names is taken (two providers of one switch, like the old FlyWithLua scripts), and what is left of their own last load
 * must not count as that. So a name that nobody gives now is not found: it is registered anew, or looked for again later, as on the
 * first load. The handles others still hold come to life again with that.
 *
 * Include it behind X-Plane's headers in the units that ask whether a name is free.
 */
#ifndef A380X_LIVE_REFS_H
#define A380X_LIVE_REFS_H
#include "XPLMDataAccess.h"

static inline XPLMDataRef a380x_live_ref(const char *name)
{
    XPLMDataRef ref = XPLMFindDataRef(name);
    return ref && XPLMIsDataRefGood(ref) ? ref : NULL;
}
#define XPLMFindDataRef a380x_live_ref

#endif
