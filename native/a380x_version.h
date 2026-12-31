/* SPDX-License-Identifier: GPL-3.0-or-later
 * One version for everything: the build scripts hand over the text of the file VERSION as A380X_VERSION
 * (tools/aircraft_version.py). Every plugin of this aircraft says it when it starts: in Log.txt, and behind its description,
 * where X-Plane's Plugin Admin shows it and A380XAvionics compares the parts (avionics/a380x_check.inc). A build without the
 * file works and says "unknown"; that never counts as a different version. */
#ifndef A380X_VERSION_H
#define A380X_VERSION_H

#include <stdio.h>
#include <string.h>

#ifndef A380X_VERSION
#define A380X_VERSION "unknown"
#endif
#define A380X_VERSION_MARK "A380X version: "     /* before the version, in Log.txt and in every binary file */
#define A380X_VERSION_BEHIND " Version "         /* before the version, behind a plugin's description */

/* In one piece in every program file, also where the compiler could do without it: it is read there too (display helper,
 * tools/aircraft_version.py) */
__attribute__((used)) static const char a380x_version_text[] = A380X_VERSION_MARK A380X_VERSION;

/* First thing in XPluginStart, once the description is there; X-Plane's texts have room for 256 characters. */
static inline void a380x_version_start(const char *plugin, char *description, void (*log)(const char *))
{
    char line[160];
    size_t used = strlen(description);
    snprintf(line, sizeof line, "%s (%s)\n", a380x_version_text, plugin);
    log(line);
    if (used < 180) snprintf(description + used, 256 - used, "%s%s", A380X_VERSION_BEHIND, A380X_VERSION);
}

#endif
