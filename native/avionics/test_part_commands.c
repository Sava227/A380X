/* SPDX-License-Identifier: GPL-3.0-or-later
 * The texts of our commands in X-Plane's keyboard and joystick settings (a380x_commands.h). */
#include "a380x_commands.h"
#include <stdio.h>

static int bad, checks;
static void same(const char *got, const char *want, int line)
{
    ++checks;
    if (strcmp(got, want)) { ++bad; printf("line %d: \"%s\" instead of \"%s\"\n", line, got, want); }
}
#define SAME(got, want) same(got, want, __LINE__)

int main(void)
{
    const size_t all = sizeof a380x_command_names / sizeof a380x_command_names[0];
    char room[96], name[160], small[8];
    size_t i;
    for (i = 0; i < all; ++i) {                                       /* every one is found, so the table is sorted */
        snprintf(name, sizeof name, A380X_COMMAND_ROOT "%s", a380x_command_names[i].name);
        SAME(a380x_command_text(name, name, room, sizeof room), a380x_command_names[i].text);
    }
    SAME(a380x_command_text("a380x/xp12/elec/bat1_toggle", "", room, sizeof room), "BAT 1 - AUTO / OFF");
    SAME(a380x_command_text("a380x/xp12/elec/bat1_off", NULL, room, sizeof room), "BAT 1: OFF");
    /* the end of the path is no text either */
    SAME(a380x_command_text("a380x/xp12/efis/captain/arpt_toggle", "captain/arpt_toggle", room, sizeof room), "CAPT ARPT - toggle display information");
    /* a text of its own stays, also a short one */
    SAME(a380x_command_text("a380x/xp12/elec/bat1_toggle", "Battery", room, sizeof room), "Battery");
    SAME(a380x_command_text("a", "A longer text than the name", room, sizeof room), "A longer text than the name");
    /* nothing known: made from the path */
    SAME(a380x_command_text("a380x/xp12/new_part/captain/some_thing", "", room, sizeof room), "new part: captain some thing");
    SAME(a380x_command_text("sim/some_thing", "", room, sizeof room), "sim: some thing");
    SAME(a380x_command_text("a380x/xp12/new_part/x", "", small, sizeof small), "new p");
    SAME(a380x_command_text("", "", room, sizeof room), "");
    printf("%s: %d commands, %d checks, %d wrong\n", bad ? "FAILED" : "commands ok", (int)all, checks, bad);
    return bad != 0;
}
