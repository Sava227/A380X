/* SPDX-License-Identifier: GPL-3.0-or-later
 * Hardware panels, the tables and the rule for X-Plane's autopilot dials (a380x_hardware.h): names, positions, and that neither
 * side ever answers its own echo.
 */
#include "a380x_hardware.h"
#include "a380x_cockpit_feedback_table.h"
#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

static int words(const char *list) { char w[24]; int n = 0; while (a380x_hw_word(list, n, 0, w, sizeof(w))) ++n; return n; }
static int starts(const char *text, const char *with) { return !strncmp(text, with, strlen(with)); }
static const A380XHwSelector *selector(const char *path)
{
    for (int i = 0; i < COUNT(a380x_hw_selectors); ++i) if (!strcmp(a380x_hw_selectors[i].path, path)) return &a380x_hw_selectors[i];
    printf("no selector %s\n", path); exit(1);
}
static void position_is(const char *path, int n, const char *want_key, const char *want_name)
{
    char key[24], name[24];
    const A380XHwSelector *row = selector(path);
    a380x_hw_word(row->keys, n, 0, key, sizeof(key)); a380x_hw_word(row->names, n, 1, name, sizeof(name));
    if (strcmp(key, want_key) || strcmp(name, want_name)) { printf("%s position %d: %s, %s\n", path, n, key, name); exit(1); }
}

static int test_tables(void)
{
    static char all[160][96];
    int count = 0, i, k, n;
    for (i = 0; i < COUNT(a380x_hw_commands); ++i) {
        const A380XHwCommand *c = &a380x_hw_commands[i];
        assert(starts(c->stock, "sim/") && (!c->own || starts(c->own, "a380x/xp12/")) && (!c->other || starts(c->other, "a380x/xp12/")));
        for (k = 0; k < i; ++k) assert(strcmp(c->stock, a380x_hw_commands[k].stock));
        /* the autopilot's go back to X-Plane while the bridge to its autopilot is on; nothing else does, and none is given twice */
        assert(((c->flags & A380X_HW_AFS) != 0) == (starts(c->stock, "sim/autopilot/") && c->act != A380X_HW_HOLD));
        assert(c->flags != (A380X_HW_AFS | A380X_HW_ALSO));
        assert(c->own || (c->act >= A380X_HW_HEADING && c->act <= A380X_HW_VS));
        /* commands of X-Plane that our own plugins send, or that would start engines: never */
        assert(!strstr(c->stock, "servos") && !strstr(c->stock, "autothrottle") && !strstr(c->stock, "engage_starter") && !strstr(c->stock, "shut_down"));
    }
    for (i = 0; i < COUNT(a380x_hw_selectors); ++i) {
        const A380XHwSelector *s = &a380x_hw_selectors[i];
        int positions = words(s->keys);
        assert(positions >= 2 && positions <= 8 && positions == words(s->names));
        assert(isupper((unsigned char)s->label[0]) && !strstr(s->label, "xp12") && !strstr(s->label, s->path));
        for (n = 0; n < positions; ++n) {
            char key[24], name[24];
            a380x_hw_word(s->keys, n, 0, key, sizeof(key)); a380x_hw_word(s->names, n, 1, name, sizeof(name));
            for (k = 0; key[k]; ++k) assert(islower((unsigned char)key[k]) || isdigit((unsigned char)key[k]) || key[k] == '_');
            assert(!strchr(name, '_') && strlen(s->label) + strlen(name) < 60);
            assert(count < COUNT(all));
            snprintf(all[count], sizeof(all[0]), "a380x/xp12/%s%s", s->path, key);
            for (k = 0; k < count; ++k) assert(strcmp(all[k], all[count]));
            for (k = 0; k < COUNT(a380x_hw_selectors); ++k) {   /* no name that a control uses for a step */
                const A380XHwSelector *o = &a380x_hw_selectors[k];
                assert(!o->down || (strcmp(all[count], o->down) && strcmp(all[count], o->up)));
            }
            ++count;
        }
        assert(s->how == A380X_HW_TURN ? s->state && s->down && s->up : !s->down && !s->up);
        assert((s->how == A380X_HW_SET || s->how == A380X_HW_MASTER) == (s->state && starts(s->state, "sim/")));
    }
    /* what the commands of X-Plane press and what is created here: the direct positions they name exist */
    for (i = 0; i < COUNT(a380x_hw_commands); ++i) {
        const char *own = a380x_hw_commands[i].own;
        if (!own || (!strstr(own, "/selector_") && !strstr(own, "/autobrake_"))) continue;
        if (strstr(own, "wipers/") || strstr(own, "_up") || strstr(own, "_down")) continue;
        for (k = 0; k < count && strcmp(all[k], own); ++k) { }
        assert(k < count);
    }
    return count;
}

/* The positions as the pilot knows them, against the modules' own numbers. */
static void test_positions(void)
{
    static const char *const nd[] = {"LS", "VOR", "NAV", "ARC", "PLAN"}, *const range[] = {"ZOOM", "10", "20", "40", "80", "160", "320", "640"};
    static const char *const autobrake[] = {"DISARM", "BTV", "LO", "2", "3", "HI"};
    int i, k, rows = 0;
    char name[24];
    for (i = 0; i < COUNT(nd); ++i) {
        a380x_hw_word(selector("efis/captain/mode_")->names, i, 1, name, sizeof(name)); assert(!strcmp(name, nd[i]));
        a380x_hw_word(selector("efis/first_officer/mode_")->names, i, 1, name, sizeof(name)); assert(!strcmp(name, nd[i]));
    }
    for (i = 0; i < COUNT(range); ++i) {
        a380x_hw_word(selector("efis/captain/range_")->names, i, 1, name, sizeof(name)); assert(!strcmp(name, range[i]));
        a380x_hw_word(selector("efis/first_officer/range_")->names, i, 1, name, sizeof(name)); assert(!strcmp(name, range[i]));
    }
    for (i = 0; i < COUNT(autobrake); ++i) {
        a380x_hw_word(selector("center_right/autobrake_")->names, i, 1, name, sizeof(name)); assert(!strcmp(name, autobrake[i]));
    }
    position_is("eng_start/selector_", 0, "crank", "CRANK"); position_is("eng_start/selector_", 2, "start", "IGN START");
    position_is("elec/bat_selector_", 2, "off", "OFF"); position_is("elec/bat_selector_", 4, "bat2", "BAT 2");
    position_is("ovhd/ann_lt_", 0, "test", "TEST"); position_is("ovhd/ann_lt_", 2, "dim", "DIM");
    position_is("wipers/captain_", 1, "slow", "SLOW"); position_is("adirs/ir3_mode_", 1, "nav", "NAV");
    position_is("cockpit/emer_exit_lt_", 1, "arm", "ARM"); position_is("switching/att_hdg_", 0, "captain", "CAPT");
    /* the selectors of the cockpit table: as many positions, turned by its own two commands */
    for (i = 0; i < COUNT(a380x_hw_selectors); ++i) {
        const A380XHwSelector *s = &a380x_hw_selectors[i];
        for (k = 0; s->state && k < COUNT(cfb_position_rows); ++k) {
            const CfbPositionRow *row = &cfb_position_rows[k];
            char down[96], up[96];
            if (strcmp(row->dataref, s->state)) continue;
            snprintf(down, sizeof(down), "%s%s", row->dataref, row->switch_kind ? "_down" : "_left");
            snprintf(up, sizeof(up), "%s%s", row->dataref, row->switch_kind ? "_up" : "_right");
            assert(row->positions == words(s->keys) && !strcmp(down, s->down) && !strcmp(up, s->up));
            ++rows;
        }
    }
    assert(rows == 13);
}

static void test_words(void)
{
    char w[24], tiny[4];
    assert(a380x_hw_word("a bb c_c", 1, 0, w, sizeof(w)) && !strcmp(w, "bb"));
    assert(a380x_hw_word("a bb c_c", 2, 1, w, sizeof(w)) && !strcmp(w, "c c"));
    assert(a380x_hw_word("a bb c_c", 2, 0, w, sizeof(w)) && !strcmp(w, "c_c"));
    assert(!a380x_hw_word("a bb c_c", 3, 0, w, sizeof(w)) && !w[0] && !a380x_hw_word("", 0, 0, w, sizeof(w)));
    assert(a380x_hw_word("abcdefgh", 0, 0, tiny, sizeof(tiny)) && !strcmp(tiny, "abc"));
}

/* ---- the dials ---- */

typedef struct { A380XHwDial d; double fcu, dial, step, turn; int writes, takes; double taken; int deaf, late; double pending; } World;
/* One frame: the autopilot gets what is taken a frame later (or never), X-Plane gets what is written. */
static void frame(World *w, int listen, int drive)
{
    int act;
    if (w->late && !--w->late) w->fcu = w->pending;
    act = a380x_hw_dial(&w->d, w->fcu, w->dial, w->step, w->turn, listen, drive);
    if (act == A380X_HW_WRITE) { w->dial = w->fcu; ++w->writes; }
    if (act == A380X_HW_TAKE) { ++w->takes; w->taken = w->dial; if (!w->deaf) { w->pending = w->dial; w->late = 2; } }
}
static void frames(World *w, int n) { while (n-- > 0) frame(w, 1, 1); }
static int did(World *w, int writes, int takes)
{
    int same = w->writes == writes && w->takes == takes;
    if (!same) printf("writes %d takes %d fcu %g dial %g\n", w->writes, w->takes, w->fcu, w->dial);
    w->writes = w->takes = 0;
    return same;
}

static void test_dials(void)
{
    World w = {.fcu = 250, .dial = 200, .step = 1};
    int i;
    /* at first X-Plane's dial is only read */
    for (i = 0; i < 20; ++i) frame(&w, 1, 0);
    assert(did(&w, 0, 0) && w.dial == 200);
    w.dial = 210;                                               /* until somebody turns it */
    frame(&w, 1, 0); assert(did(&w, 0, 1) && w.taken == 210);
    frames(&w, 20); assert(did(&w, 0, 0) && w.fcu == 210 && w.dial == 210);
    /* the FCU's knob: written once, however long it stays */
    w.fcu = 230; frames(&w, 50); assert(did(&w, 1, 0) && w.dial == 230);
    for (i = 0; i < 30; ++i) { ++w.fcu; frame(&w, 1, 1); }
    assert(did(&w, 30, 0) && w.dial == 260);
    frames(&w, 20); assert(did(&w, 0, 0));
    /* outside: taken once, and nothing is answered */
    w.dial = 300; frames(&w, 20); assert(did(&w, 0, 1) && w.fcu == 300 && w.dial == 300);
    for (i = 0; i < 30; ++i) { --w.dial; frame(&w, 1, 1); }     /* turned while the answers are still under way */
    frames(&w, 20); assert(w.fcu == 270 && w.dial == 270 && w.writes == 0);
    w.writes = w.takes = 0;
    /* the autopilot does not take it: X-Plane's dial comes back, once */
    w.deaf = 1; w.dial = 990; frames(&w, 30); assert(did(&w, 1, 1) && w.dial == 270);
    w.deaf = 0;
    /* it takes another value than asked for (its limit) */
    w.dial = 999; frame(&w, 1, 1); w.pending = 340; frames(&w, 20); assert(w.fcu == 340 && w.dial == 340 && did(&w, 1, 1));
    /* X-Plane rounds what is written: its answer is no wish */
    w.fcu = 341; frame(&w, 1, 1); w.dial = 342; frames(&w, 30); assert(w.fcu == 341 && w.takes == 0 && w.writes <= 2);
    w.dial = 341; frames(&w, 5); w.writes = 0;
    /* a value that no knob can make is X-Plane's own doing (a sync, a capture): put right once, never taken */
    w.dial = 317.4; frames(&w, 30); assert(did(&w, 1, 0) && w.fcu == 341 && w.dial == 341);
    /* moved while nobody is to be listened to (new flight, mode change): put right when things are calm */
    w.dial = 200; for (i = 0; i < 10; ++i) frame(&w, 0, 1);
    assert(did(&w, 0, 0)); frames(&w, 10); assert(did(&w, 1, 0) && w.fcu == 341 && w.dial == 341);
    /* one that insists: not every frame */
    for (i = 0; i < 200; ++i) { w.dial = 200.5; frame(&w, 1, 1); }
    assert(w.writes <= 3 && w.takes == 0);
    w.dial = 341; frames(&w, 5); w.writes = 0;
    /* a heading goes through north */
    w = (World){.fcu = 359, .dial = 359, .step = 1, .turn = 360}; frames(&w, 3);
    w.fcu = 0; frames(&w, 5); assert(did(&w, 1, 0));
    w.dial = 360; frames(&w, 5); assert(did(&w, 0, 0));         /* the same heading */
    w.dial = 1; frames(&w, 5); assert(did(&w, 0, 1) && w.fcu == 1);
    /* not a number: nothing at all */
    w.dial = NAN; frames(&w, 5); w.dial = 1; w.fcu = NAN; frames(&w, 5); w.fcu = 1; frames(&w, 5); assert(did(&w, 0, 0));
    assert(a380x_hw_same(0.1 * 3, 0.3, 0.01, 0) && a380x_hw_same(359.999, 0.0, 1, 360) && !a380x_hw_same(0.84, 0.85, 0.01, 0));
}

int main(void)
{
    int positions = test_tables();
    test_words(); test_positions(); test_dials();
    printf("Hardware tables: %d of X-Plane's commands, %d direct positions, names, real positions and the dial rule passed\n",
           COUNT(a380x_hw_commands), positions);
    return 0;
}
