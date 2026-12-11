/* SPDX-License-Identifier: GPL-3.0-or-later
 * flyPad ANNOUNCEMENTS (docs/EFB_DEVELOPMENT.md "Announcements"): XPLM-free core. The recordings are the aircraft
 * owner's own (sounds/announcements, tools/build_announcements.py); this file holds their table and the purser
 * conversation:
 *  - CALL PURSER: the purser answers "Yes?" or "All ears" at random and stays on the line for A380X_PURSER_LINE_S.
 *  - The captain's orders need the purser on the line (else "Call the purser first"). YES / PREPARE THE CABIN /
 *    ARM / DISARM THE SLIDES: "Affirm" (arming / disarming the slides is done, through the flyPad slide logic).
 *    BOARDING STATUS: "Boarding complete". THANK YOU: "Good day", end of the call.
 *  - EVACUATE (open the emergency slides): with EMERGENCY OPS on, "Affirm" and the armed doors open, their slides
 *    deploy. With EMERGENCY OPS off the purser cannot open them alone and asks "Are we going to use the
 *    emergency slides?" and nothing opens. YES then evacuates if EMERGENCY OPS has been selected meanwhile, else the purser
 *    asks again. CANCEL: "False alert".
 */
#ifndef A380X_EFB_ANNOUNCE_H
#define A380X_EFB_ANNOUNCE_H
#include <string.h>

enum { A380X_ANN_PILOT, A380X_ANN_GROUND, A380X_ANN_PURSER_PA, A380X_ANN_REPLY };
typedef struct { const char *id, *file, *label; int group; } A380XAnnClip;

static const A380XAnnClip a380x_ann_clips[] = {
    /* captain PAs in flight */
    {"flightinfo", "pa_flight_information.wav", "General flight information", A380X_ANN_PILOT},
    {"landingprep", "pa_landing_preparation.wav", "Landing preparation", A380X_ANN_PILOT},
    {"finalappr", "pa_final_approach.wav", "Final approach", A380X_ANN_PILOT},
    {"diversion", "pa_diversion.wav", "Diversion", A380X_ANN_PILOT},
    {"medical", "pa_medical_emergency.wav", "Medical emergency", A380X_ANN_PILOT},
    /* captain PAs on the ground */
    {"welcome", "pa_welcome_aboard.wav", "Welcome aboard", A380X_ANN_GROUND},
    {"boarding", "pa_boarding_complete.wav", "Boarding complete", A380X_ANN_GROUND},
    {"crewprep", "pa_cabin_crew_preparation.wav", "Cabin crew preparation", A380X_ANN_GROUND},
    {"doors", "pa_doors_closing.wav", "Doors closing", A380X_ANN_GROUND},
    {"safety", "pa_safety_demonstration.wav", "Safety demonstration", A380X_ANN_GROUND},
    {"afterlanding", "pa_after_landing.wav", "After landing", A380X_ANN_GROUND},
    {"afterlanding2", "pa_after_landing_2.wav", "After landing, second part", A380X_ANN_GROUND},
    /* purser PAs to the cabin */
    {"p_welcome", "purser_welcome.wav", "Welcome", A380X_ANN_PURSER_PA},
    {"p_descent", "purser_descent.wav", "Descent", A380X_ANN_PURSER_PA},
    {"p_safety", "purser_safety_demonstration.wav", "Safety demonstration", A380X_ANN_PURSER_PA},
    /* purser replies to the captain */
    {"r_yes", "reply_yes.wav", "Yes?", A380X_ANN_REPLY},
    {"r_allears", "reply_all_ears.wav", "All ears", A380X_ANN_REPLY},
    {"r_affirm", "reply_affirm.wav", "Affirm", A380X_ANN_REPLY},
    {"r_boarding", "reply_boarding_complete.wav", "Boarding complete", A380X_ANN_REPLY},
    {"r_goodday", "reply_good_day.wav", "Good day", A380X_ANN_REPLY},
    {"r_slides", "reply_door_not_opened.wav", "Are we going to use the emergency slides?", A380X_ANN_REPLY},
    {"r_falsealert", "reply_false_alert.wav", "False alert", A380X_ANN_REPLY},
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

static inline A380XPurserReply a380x_purser_order(A380XPurser *p, int order, int emergency_ops, double now)
{
    A380XPurserReply r = {-1, A380X_PURSER_ACT_NONE, NULL};
    if (order == A380X_PURSER_CALL) {
        r.reply = a380x_ann_find(a380x_purser_rand(p) & 0x4000u ? "r_allears" : "r_yes");
        p->on_line = 1; p->line_until = now + A380X_PURSER_LINE_S;
        r.status = a380x_ann_clips[r.reply].label;
        return r;
    }
    if (order < 0 || order >= A380X_PURSER_ORDERS) return r;
    if (!a380x_purser_listening(p, now)) { p->on_line = 0; r.status = "Call the purser first"; return r; }
    p->line_until = now + A380X_PURSER_LINE_S;
    switch (order) {
    case A380X_PURSER_YES:
        if (p->asked_slides && emergency_ops) { r.reply = a380x_ann_find("r_affirm"); r.action = A380X_PURSER_ACT_EVACUATE; p->asked_slides = 0; }
        else if (p->asked_slides) { r.reply = a380x_ann_find("r_slides"); r.status = "EMERGENCY OPS is off: the purser cannot open the emergency slides"; }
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
    case A380X_PURSER_CANCEL: r.reply = a380x_ann_find("r_falsealert"); p->asked_slides = 0; break;
    case A380X_PURSER_THANKS: r.reply = a380x_ann_find("r_goodday"); p->on_line = 0; p->asked_slides = 0; break;
    default: break;
    }
    if (!r.status && r.reply >= 0) r.status = a380x_ann_clips[r.reply].label;
    return r;
}

#endif
