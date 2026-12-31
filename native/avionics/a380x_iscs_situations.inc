/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_iscs_situations.inc: the left half of the ISCS page STARTUP / SITUATIONS (docs/SITUATIONS.md). Included by a380x_iscs.inc
 * before iscs_startup. The chosen file is kept by its name: an automatic file every few minutes changes the list. */
#include "a380x_situation.h"

enum { ISCS_SIT_ROWS = 8 };
enum { ISCS_SIT_UP = 201, ISCS_SIT_DN, ISCS_SIT_LOAD, ISCS_SIT_COCKPIT, ISCS_SIT_DELETE, ISCS_SIT_SAVE, ISCS_SIT_LAST, ISCS_SIT_AUTO,
       ISCS_SIT_EVERY, ISCS_SIT_ROW };           /* a line of the list: ISCS_SIT_ROW + its number, below 400 */
static int iscs_sit_top, iscs_sit_row = -1, iscs_sit_sure, iscs_sit_every = 5;   /* sure: the action that is asked about */
static unsigned iscs_sit_rev;
static char iscs_sit_name[64];

static void iscs_situation_list(void)            /* after a change: the same file again, if it is still there */
{
    A380XSituationLine s;
    int i;
    if (iscs_sit_rev == a380x_situation_revision()) return;
    iscs_sit_rev = a380x_situation_revision();
    iscs_sit_row = -1; iscs_sit_sure = 0;
    for (i = 0; iscs_sit_name[0] && a380x_situation_line(i, &s); ++i) if (!strcmp(s.name, iscs_sit_name)) iscs_sit_row = i;
    while (iscs_sit_top > 0 && !a380x_situation_line(iscs_sit_top, &s)) iscs_sit_top -= ISCS_SIT_ROWS;
    if (iscs_sit_top < 0) iscs_sit_top = 0;
}
static int iscs_situation_lines(const char *m, int n, int draw)   /* the first n characters in lines of whole words; how many */
{
    enum { WIDE = 46 };
    char t[WIDE + 1];
    int line, cut;
    for (line = 0; n > 0; ++line) {
        cut = n;
        if (n > WIDE) {
            for (cut = WIDE; cut && m[cut] != ' ';) --cut;
            if (!cut) cut = WIDE;                /* a word longer than the line */
        }
        snprintf(t, sizeof t, "%.*s", cut, m);
        if (draw && line < 3) iscs_label(175, 549.0f - 13.0f * line, t, EFB_WHITE);
        for (m += cut, n -= cut; n > 0 && *m == ' '; --n) ++m;
    }
    return line;
}
static void iscs_situation_message(const char *m)   /* three lines have room here: whole sentences only */
{
    int n = (int)strlen(m), k = n;
    while (k > 0 && iscs_situation_lines(m, n, 0) > 3) {
        for (k = n - 1; k > 0 && strncmp(m + k, ". ", 2);) --k;
        if (k > 0) n = k;
    }
    iscs_situation_lines(m, n, 1);
}
static const char *iscs_situation_question(int automatic)   /* what a second press will do */
{
    return iscs_sit_sure == ISCS_SIT_COCKPIT ? "Switches, systems, flight plan and autopilot as in the file. The aircraft stays where it is"
         : iscs_sit_sure != ISCS_SIT_DELETE ? "X-Plane starts that flight. The present one is saved first as BEFORE LOADING, if it has a flight plan or was in the air"
         : automatic ? "This is an automatic file. It will be written again" : "This file will be deleted";
}
static void iscs_situations(void)
{
    const int minutes = a380x_situation_minutes();
    A380XSituationLine s;
    char t[64];
    int i, chosen, automatic = 0, ground = 0;
    iscs_situation_list();
    if (minutes > 0) iscs_sit_every = minutes;
    chosen = iscs_sit_row >= 0 && a380x_situation_line(iscs_sit_row, &s) && !a380x_situation_working();
    if (chosen) { automatic = s.automatic; ground = !strcmp(s.where, "GND"); }
    iscs_title(228, 891, "LOAD/SAVE SITUATIONS");
    iscs_label(175, 864, "AVAILABLE SITUATIONS", EFB_UNSELECTED);
    iscs_button(425, 857, 458, 877, "UP", ISCS_SIT_UP, iscs_sit_top > 0);
    iscs_button(462, 857, 495, 877, "DN", ISCS_SIT_DN, a380x_situation_line(iscs_sit_top + ISCS_SIT_ROWS, &s));
    efb_box(175, 688, 495, 852, EFB_SECONDARY);
    for (i = 0; i < ISCS_SIT_ROWS && a380x_situation_line(iscs_sit_top + i, &s); ++i) {
        const float y = 834.0f - 20.0f * i;
        const int row = iscs_sit_top + i;
        if (row == iscs_sit_row) efb_box(177, y - 5, 493, y + 14, EFB_STATUS);
        if (s.from[0] && !strstr(s.name, s.from) && strlen(s.name) < 18) snprintf(t, sizeof t, "%s  %.4s-%.4s", s.name, s.from, s.to);
        else snprintf(t, sizeof t, "%.27s", s.name);
        iscs_label(184, y, t, row == iscs_sit_row ? EFB_WHITE : EFB_HIGHLIGHT);
        iscs_label(368, y, s.when, EFB_UNSELECTED);
        iscs_label(440, y, s.where, EFB_UNSELECTED);
        iscs_hit(177, y - 5, 493, y + 14, ISCS_SIT_ROW + row);
    }
    if (!i) iscs_label(184, 834, a380x_situation_revision() ? "NOTHING SAVED YET" : "READING THE FILES", EFB_UNSELECTED);
    iscs_button(175, 660, 262, 684, iscs_sit_sure == ISCS_SIT_LOAD ? "SURE?" : "LOAD", ISCS_SIT_LOAD, chosen);
    iscs_button(267, 660, 400, 684, iscs_sit_sure == ISCS_SIT_COCKPIT ? "SURE?" : "COCKPIT ONLY", ISCS_SIT_COCKPIT, chosen && ground);
    iscs_button(405, 660, 495, 684, iscs_sit_sure == ISCS_SIT_DELETE ? "SURE?" : "DELETE", ISCS_SIT_DELETE, chosen);
    iscs_button(175, 631, 323, 655, "SAVE NOW", ISCS_SIT_SAVE, !a380x_situation_working());
    iscs_button(338, 631, 495, 655, iscs_sit_sure == ISCS_SIT_LAST ? "SURE?" : "CONTINUE LAST", ISCS_SIT_LAST,
                a380x_situation_last() >= 0 && !a380x_situation_working());
    iscs_switch(175, 603, "AUTOSAVE", minutes > 0, ISCS_SIT_AUTO);
    iscs_slider(175, 564, 320, "INTERVAL MIN", iscs_sit_every, 20, ISCS_SIT_EVERY);
    iscs_situation_message(iscs_sit_sure && !a380x_situation_working() ? iscs_situation_question(automatic) : a380x_situation_text());
}
static int iscs_situation_click(int action, float x)   /* 1: it was one of these */
{
    const int sure = iscs_sit_sure;
    A380XSituationLine s;
    if (action < ISCS_SIT_UP || action > 399) return 0;
    iscs_sit_sure = 0;
    if (action >= ISCS_SIT_ROW) {
        iscs_sit_row = action - ISCS_SIT_ROW;
        snprintf(iscs_sit_name, sizeof iscs_sit_name, "%s", a380x_situation_line(iscs_sit_row, &s) ? s.name : "");
        return 1;
    }
    switch (action) {
    case ISCS_SIT_UP: iscs_sit_top = iscs_sit_top > ISCS_SIT_ROWS ? iscs_sit_top - ISCS_SIT_ROWS : 0; break;
    case ISCS_SIT_DN: iscs_sit_top += ISCS_SIT_ROWS; break;
    case ISCS_SIT_SAVE: a380x_situation_save(NULL); break;
    case ISCS_SIT_AUTO: a380x_situation_every(a380x_situation_minutes() ? 0 : iscs_sit_every); break;
    case ISCS_SIT_EVERY: {
        const int m = (int)(0.5f + 20.0f * (x - 175.0f) / 320.0f);
        iscs_sit_every = m < 1 ? 1 : m > 20 ? 20 : m;
        if (a380x_situation_minutes()) a380x_situation_every(iscs_sit_every);
        break;
    }
    default:                                     /* these end or remove something: a second press is wanted */
        if (sure != action) iscs_sit_sure = action;
        else if (action == ISCS_SIT_LAST) a380x_situation_continue();
        else if (action == ISCS_SIT_DELETE) a380x_situation_delete(iscs_sit_row);
        else a380x_situation_load(iscs_sit_row, action == ISCS_SIT_COCKPIT);
    }
    return 1;
}
