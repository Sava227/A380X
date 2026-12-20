/* SPDX-License-Identifier: GPL-3.0-or-later
 * flyPad ANNOUNCEMENTS (docs/EFB_DEVELOPMENT.md "Announcements"): XPLM-free core. The recordings are the aircraft
 * owner's own (sounds/announcements, tools/build_announcements.py); this file holds their table and the purser
 * conversation. The labels of the replies are the words of the recordings:
 *  - CALL PURSER: the purser answers "Yes?" or "All ears" at random and stays on the line for A380X_PURSER_LINE_S.
 *  - The captain's orders need the purser on the line (else "Call the purser first"). YES / PREPARE THE CABIN /
 *    ARM / DISARM THE SLIDES: "Affirmative" (arming / disarming the slides is done, through the flyPad slide logic).
 *    BOARDING STATUS: "Captain, boarding is complete". THANK YOU: "Good day", end of the call.
 *  - EVACUATE (open the emergency slides): with EMERGENCY OPS on, "Affirmative" and the armed doors open, their slides
 *    deploy. With EMERGENCY OPS off the purser asks "Are we going to use the emergency slides?" and nothing opens.
 *    YES then evacuates if EMERGENCY OPS has been selected meanwhile, else "Sir, I can't open the doors" and the
 *    question stays open. CANCEL: "Affirmative". The question ends with the call.
 */
#ifndef A380X_EFB_ANNOUNCE_H
#define A380X_EFB_ANNOUNCE_H
#include <string.h>

enum { A380X_ANN_PILOT, A380X_ANN_GROUND, A380X_ANN_PURSER_PA, A380X_ANN_REPLY };
/* cut_from .. cut_to: seconds of the recording that are left out. One recording holds two announcements: first "Doors
 * closing, cross-check" for the ground, then the one at cruising altitude; each keeps the chimes at both ends. */
typedef struct { const char *id, *file, *label; int group; double cut_from, cut_to; } A380XAnnClip;

static const A380XAnnClip a380x_ann_clips[] = {
    /* captain PAs in flight */
    {"cruise", "pa_doors_closing.wav", "Cruising altitude", A380X_ANN_PILOT, 3.85, 5.25},
    {"flightinfo", "pa_flight_information.wav", "Flight information", A380X_ANN_PILOT, 0, 0},
    {"landingprep", "pa_landing_preparation.wav", "Landing preparation", A380X_ANN_PILOT, 0, 0},
    {"finalappr", "pa_final_approach.wav", "Final approach", A380X_ANN_PILOT, 0, 0},
    {"diversion", "pa_diversion.wav", "Diversion", A380X_ANN_PILOT, 0, 0},
    {"medical", "pa_medical_emergency.wav", "Medical emergency", A380X_ANN_PILOT, 0, 0},
    /* captain PAs on the ground */
    {"welcome", "pa_welcome_aboard.wav", "Welcome aboard", A380X_ANN_GROUND, 0, 0},
    {"boarding", "pa_boarding_complete.wav", "Boarding complete", A380X_ANN_GROUND, 0, 0},
    {"safety", "pa_safety_demonstration.wav", "Safety demonstration", A380X_ANN_GROUND, 0, 0},
    {"crewprep", "pa_cabin_crew_preparation.wav", "Cabin crew preparation", A380X_ANN_GROUND, 0, 0},
    {"doors", "pa_doors_closing.wav", "Doors closing", A380X_ANN_GROUND, 5.25, 16.02},
    {"afterlanding", "pa_after_landing.wav", "After landing", A380X_ANN_GROUND, 0, 0},
    {"afterlanding2", "pa_after_landing_2.wav", "Thank you", A380X_ANN_GROUND, 0, 0},
    /* purser PAs to the cabin */
    {"p_welcome", "purser_welcome.wav", "Welcome", A380X_ANN_PURSER_PA, 0, 0},
    {"p_descent", "purser_descent.wav", "Descent", A380X_ANN_PURSER_PA, 0, 0},
    {"p_safety", "purser_safety_demonstration.wav", "Safety demonstration", A380X_ANN_PURSER_PA, 0, 0},
    /* purser replies to the captain */
    {"r_yes", "reply_yes.wav", "Yes?", A380X_ANN_REPLY, 0, 0},
    {"r_allears", "reply_all_ears.wav", "All ears", A380X_ANN_REPLY, 0, 0},
    {"r_affirm", "reply_affirm.wav", "Affirmative", A380X_ANN_REPLY, 0, 0},
    {"r_boarding", "reply_boarding_complete.wav", "Captain, boarding is complete", A380X_ANN_REPLY, 0, 0},
    {"r_goodday", "reply_good_day.wav", "Good day", A380X_ANN_REPLY, 0, 0},
    {"r_slides", "reply_false_alert.wav", "Are we going to use the emergency slides?", A380X_ANN_REPLY, 0, 0},
    {"r_nodoors", "reply_door_not_opened.wav", "Sir, I can't open the doors", A380X_ANN_REPLY, 0, 0},
};
#define A380X_ANN_CLIPS ((int)(sizeof(a380x_ann_clips) / sizeof(a380x_ann_clips[0])))

static inline int a380x_ann_find(const char *id)
{
    int i;
    if (!id) return -1;
    for (i = 0; i < A380X_ANN_CLIPS; ++i) if (!strcmp(a380x_ann_clips[i].id, id)) return i;
    return -1;
}

/* ---- purser --------------------------------------------------------------------------------------- */
#define A380X_PURSER_LINE_S 60.0
enum { A380X_PURSER_CALL, A380X_PURSER_YES, A380X_PURSER_BOARDING, A380X_PURSER_PREPARE, A380X_PURSER_ARM,
       A380X_PURSER_DISARM, A380X_PURSER_EVACUATE, A380X_PURSER_CANCEL, A380X_PURSER_THANKS, A380X_PURSER_ORDERS };
static const char *const a380x_purser_order_names[A380X_PURSER_ORDERS] = {
    "call", "yes", "boarding", "prepare", "arm", "disarm", "evacuate", "cancel", "thanks"
};
enum { A380X_PURSER_ACT_NONE, A380X_PURSER_ACT_ARM, A380X_PURSER_ACT_DISARM, A380X_PURSER_ACT_EVACUATE };

typedef struct { int on_line, asked_slides; double line_until; unsigned rng; } A380XPurser;
typedef struct { int reply;      /* clip index, -1 none */
                 int action;     /* A380X_PURSER_ACT_* */
                 const char *status; } A380XPurserReply;

static inline int a380x_purser_order_find(const char *name)
{
    int i;
    if (!name) return -1;
    for (i = 0; i < A380X_PURSER_ORDERS; ++i) if (!strcmp(a380x_purser_order_names[i], name)) return i;
    return -1;
}
static inline unsigned a380x_purser_rand(A380XPurser *p) { p->rng = p->rng * 1664525u + 1013904223u; return p->rng >> 16; }
static inline int a380x_purser_listening(const A380XPurser *p, double now) { return p->on_line && now <= p->line_until; }
static inline void a380x_purser_hang_up(A380XPurser *p) { p->on_line = 0; p->asked_slides = 0; }

static inline A380XPurserReply a380x_purser_order(A380XPurser *p, int order, int emergency_ops, double now)
{
    A380XPurserReply r = {-1, A380X_PURSER_ACT_NONE, NULL};
    if (order == A380X_PURSER_CALL) {
        r.reply = a380x_ann_find(a380x_purser_rand(p) & 0x4000u ? "r_allears" : "r_yes");
        p->on_line = 1; p->asked_slides = 0; p->line_until = now + A380X_PURSER_LINE_S;
        r.status = a380x_ann_clips[r.reply].label;
        return r;
    }
    if (order < 0 || order >= A380X_PURSER_ORDERS) return r;
    if (!a380x_purser_listening(p, now)) { a380x_purser_hang_up(p); r.status = "Call the purser first"; return r; }
    p->line_until = now + A380X_PURSER_LINE_S;
    switch (order) {
    case A380X_PURSER_YES:
        if (p->asked_slides && emergency_ops) { r.reply = a380x_ann_find("r_affirm"); r.action = A380X_PURSER_ACT_EVACUATE; p->asked_slides = 0; }
        else if (p->asked_slides) { r.reply = a380x_ann_find("r_nodoors"); r.status = "EMERGENCY OPS is off: the purser cannot open the emergency slides"; }
        else r.reply = a380x_ann_find("r_affirm");
        break;
    case A380X_PURSER_BOARDING: r.reply = a380x_ann_find("r_boarding"); break;
    case A380X_PURSER_PREPARE: r.reply = a380x_ann_find("r_affirm"); break;
    case A380X_PURSER_ARM: r.reply = a380x_ann_find("r_affirm"); r.action = A380X_PURSER_ACT_ARM; break;
    case A380X_PURSER_DISARM: r.reply = a380x_ann_find("r_affirm"); r.action = A380X_PURSER_ACT_DISARM; break;
    case A380X_PURSER_EVACUATE:
        if (emergency_ops) { r.reply = a380x_ann_find("r_affirm"); r.action = A380X_PURSER_ACT_EVACUATE; p->asked_slides = 0; }
        else {
            r.reply = a380x_ann_find("r_slides"); p->asked_slides = 1;
            r.status = "EMERGENCY OPS is off: the purser cannot open the emergency slides";
        }
        break;
    case A380X_PURSER_CANCEL: r.reply = a380x_ann_find("r_affirm"); p->asked_slides = 0; break;
    case A380X_PURSER_THANKS: r.reply = a380x_ann_find("r_goodday"); a380x_purser_hang_up(p); break;
    default: break;
    }
    if (!r.status && r.reply >= 0) r.status = a380x_ann_clips[r.reply].label;
    return r;
}

#endif
