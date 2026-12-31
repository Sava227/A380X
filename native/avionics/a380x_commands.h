/* SPDX-License-Identifier: GPL-3.0-or-later
 * The text of a command in X-Plane's keyboard and joystick settings. A command that is made with its own path as text, or
 * with none, gets one from the cockpit's tooltips (a380x_command_names.h) or, when it is not there, from its path:
 * "a380x/xp12/elec/new_thing" becomes "elec: new thing". No X-Plane calls in here. */
#ifndef A380X_COMMANDS_H
#define A380X_COMMANDS_H
#include "a380x_command_names.h"
#include <stddef.h>
#include <string.h>

#define A380X_COMMAND_ROOT "a380x/xp12/"

static const char *a380x_command_text(const char *name, const char *text, char *room, size_t size)
{
    size_t n = strlen(name), t = text ? strlen(text) : 0, low = 0, high = sizeof a380x_command_names / sizeof a380x_command_names[0], i;
    const char *own = name;
    int first = 1;
    if (t && (t > n || strcmp(name + n - t, text))) return text;          /* a real text: not the path or its end */
    if (!strncmp(name, A380X_COMMAND_ROOT, sizeof A380X_COMMAND_ROOT - 1)) own += sizeof A380X_COMMAND_ROOT - 1;
    while (low < high) {
        size_t middle = (low + high) / 2;
        int c = strcmp(own, a380x_command_names[middle].name);
        if (!c) return a380x_command_names[middle].text;
        if (c < 0) high = middle; else low = middle + 1;
    }
    for (i = 0; *own && i + 3 < size; ++own) {
        if (*own != '/') { room[i++] = *own == '_' ? ' ' : *own; continue; }
        if (first) room[i++] = ':';
        room[i++] = ' ';
        first = 0;
    }
    room[i] = 0;
    return room;
}
#endif
