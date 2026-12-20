/* SPDX-License-Identifier: GPL-3.0-or-later
 * Offline test of the flyPad ANNOUNCEMENTS core (a380x_efb_announce.h): clip table, the purser's call (random
 * "Yes?" / "All ears"), orders on the line, "Affirmative", and the emergency slides with and without EMERGENCY OPS.
 */
#include <assert.h>
#include <stdio.h>
#include "a380x_efb_announce.h"

static const char *said(A380XPurserReply r) { return r.reply >= 0 ? a380x_ann_clips[r.reply].id : "-"; }

int main(void)
{
    A380XPurser p;
    A380XPurserReply r;
    int yes = 0, ears = 0, i, groups[4] = {0, 0, 0, 0};
    for (i = 0; i < A380X_ANN_CLIPS; ++i) {
        int k;
        ++groups[a380x_ann_clips[i].group];
        for (k = 0; k < i; ++k) {
            assert(strcmp(a380x_ann_clips[i].id, a380x_ann_clips[k].id));
            /* one recording, two announcements: each leaves out a part of it */
            if (!strcmp(a380x_ann_clips[i].file, a380x_ann_clips[k].file)) assert(a380x_ann_clips[i].cut_to > 0 && a380x_ann_clips[k].cut_to > 0);
        }
    }
    assert(groups[A380X_ANN_PILOT] == 6 && groups[A380X_ANN_GROUND] == 7 && groups[A380X_ANN_PURSER_PA] == 3 && groups[A380X_ANN_REPLY] == 7);
    memset(&p, 0, sizeof(p)); p.rng = 12345u;
    /* an order before the call */
    r = a380x_purser_order(&p, A380X_PURSER_BOARDING, 0, 0.0);
    assert(r.reply < 0 && !strcmp(r.status, "Call the purser first"));
    /* the call: both answers occur */
    for (i = 0; i < 40; ++i) {
        r = a380x_purser_order(&p, A380X_PURSER_CALL, 0, 1.0);
        if (!strcmp(said(r), "r_yes")) ++yes; else if (!strcmp(said(r), "r_allears")) ++ears; else assert(0);
    }
    printf("CALL PURSER x40: \"Yes?\" %d, \"All ears\" %d\n", yes, ears);
    assert(yes > 5 && ears > 5 && a380x_purser_listening(&p, 30.0));
    /* yes -> affirm; boarding status; arm the slides */
    r = a380x_purser_order(&p, A380X_PURSER_YES, 0, 2.0); assert(!strcmp(said(r), "r_affirm") && r.action == A380X_PURSER_ACT_NONE);
    r = a380x_purser_order(&p, A380X_PURSER_BOARDING, 0, 3.0); assert(!strcmp(said(r), "r_boarding"));
    r = a380x_purser_order(&p, A380X_PURSER_ARM, 0, 4.0); assert(!strcmp(said(r), "r_affirm") && r.action == A380X_PURSER_ACT_ARM);
    /* evacuate without EMERGENCY OPS: the purser asks, nothing opens; YES still without it: he cannot, the question stays */
    r = a380x_purser_order(&p, A380X_PURSER_EVACUATE, 0, 5.0);
    assert(!strcmp(said(r), "r_slides") && r.action == A380X_PURSER_ACT_NONE && p.asked_slides);
    printf("EVACUATE, EMERGENCY OPS off: \"%s\" (%s)\n", a380x_ann_clips[r.reply].label, r.status);
    r = a380x_purser_order(&p, A380X_PURSER_YES, 0, 6.0);
    assert(!strcmp(said(r), "r_nodoors") && r.action == A380X_PURSER_ACT_NONE && p.asked_slides);
    printf("YES, EMERGENCY OPS still off: \"%s\"\n", a380x_ann_clips[r.reply].label);
    /* EMERGENCY OPS selected, YES: affirm and evacuate */
    r = a380x_purser_order(&p, A380X_PURSER_YES, 1, 7.0);
    assert(!strcmp(said(r), "r_affirm") && r.action == A380X_PURSER_ACT_EVACUATE && !p.asked_slides);
    printf("YES after EMERGENCY OPS: \"%s\", evacuation\n", a380x_ann_clips[r.reply].label);
    /* evacuate with EMERGENCY OPS at once; cancel takes the question back: the next YES opens nothing */
    r = a380x_purser_order(&p, A380X_PURSER_EVACUATE, 1, 8.0); assert(r.action == A380X_PURSER_ACT_EVACUATE);
    r = a380x_purser_order(&p, A380X_PURSER_EVACUATE, 0, 8.5); assert(p.asked_slides);
    r = a380x_purser_order(&p, A380X_PURSER_CANCEL, 1, 9.0); assert(!strcmp(said(r), "r_affirm") && !p.asked_slides);
    r = a380x_purser_order(&p, A380X_PURSER_YES, 1, 9.5); assert(r.action == A380X_PURSER_ACT_NONE);
    /* thank you ends the call; the line also drops 60 s after the last word */
    r = a380x_purser_order(&p, A380X_PURSER_THANKS, 0, 10.0); assert(!strcmp(said(r), "r_goodday") && !p.on_line);
    r = a380x_purser_order(&p, A380X_PURSER_PREPARE, 0, 11.0); assert(r.reply < 0);
    a380x_purser_order(&p, A380X_PURSER_CALL, 0, 20.0);
    r = a380x_purser_order(&p, A380X_PURSER_PREPARE, 0, 100.0); assert(r.reply < 0 && !p.on_line);
    /* a question does not outlive its call: neither the 60 s nor a new call */
    for (i = 0; i < 2; ++i) {
        a380x_purser_order(&p, A380X_PURSER_CALL, 0, 200.0);
        a380x_purser_order(&p, A380X_PURSER_EVACUATE, 0, 201.0); assert(p.asked_slides);
        if (i) a380x_purser_order(&p, A380X_PURSER_PREPARE, 0, 300.0);
        a380x_purser_order(&p, A380X_PURSER_CALL, 1, i ? 301.0 : 202.0);
        r = a380x_purser_order(&p, A380X_PURSER_YES, 1, i ? 302.0 : 203.0); assert(!strcmp(said(r), "r_affirm") && r.action == A380X_PURSER_ACT_NONE);
    }
    assert(a380x_purser_order_find("evacuate") == A380X_PURSER_EVACUATE && a380x_purser_order_find("x") < 0);
    puts("flyPad announcements core: clips, purser call / orders / emergency slides passed");
    return 0;
}
