/* SPDX-License-Identifier: GPL-3.0-or-later
 * Jet bridges to both decks (docs/JET_BRIDGES.md): who moves the airport's bridges and where they are, what to order next, which doors may
 * open, and the way of our own bridge to the upper deck. Pure C without X-Plane: a380x_jetway.inc feeds it five times a second. */
#ifndef A380X_JETWAY_H
#define A380X_JETWAY_H
#include <math.h>
#include <string.h>
#include "../ground/upper_bridge.h"

enum { JET_M1, JET_M2, JET_U1, JET_DOORS };                                      /* M1L, M2L (the airport's), U1L (ours) */
typedef enum { JET_BY_NOBODY, JET_BY_OPENSAM, JET_BY_XPLANE } JetBy;             /* not known yet; openSAM; X-Plane alone */
typedef enum { JET_AWAY, JET_WAITS, JET_COMING, JET_THERE, JET_LEAVING, JET_CALLED } JetStage;
typedef enum { JET_D_NONE, JET_D_CAN, JET_D_COMING, JET_D_THERE, JET_D_LEAVING, JET_D_CALLED } JetDoor;
typedef enum { JET_ASK_NOTHING, JET_ASK_DOCK, JET_ASK_UNDOCK, JET_ASK_TOGGLE } JetOrder;
typedef enum { JAB_UNKNOWN, JAB_NONE, JAB_CAN, JAB_COMING, JAB_THERE, JAB_LEAVING } JetAirport;      /* the airport's bridges, as far as anybody tells */

#define JET_SHUT 0.01            /* door_open_ratio up to here: shut */
#define JET_MOVED 1.0            /* m: openSAM takes its bridges back when the aircraft moves farther */
#define JET_DARK 10.5            /* s from beacon off to our order: openSAM presses by itself after 8 to 9 s, and two orders in the same half second
                                    would send the bridge back at once */
#define JET_TOLD 5.0             /* s from beacon off until openSAM's "no bridge" is an answer */
#define JET_SETTLED 15.0         /* s on the ground until it is one: openSAM looks for bridges after 10 */
#define JET_READY 1.0            /* s its "can dock" has to stand: right after a bridge came home it says so too early and forgets our order */
#define JET_PROOF 3.0            /* s after the order: a bridge moves by then, or, asked twice, none can come */
#define JET_PROOF_POLLS 8        /* .. and so many looks at it: a long pause of X-Plane is no answer */
#define JET_ASK_AGAIN 5.0        /* s until an order that had no effect is given again, three times */
#define JET_LATE 90.0            /* s until a bridge that is not there is reported */
#define JET_GIVE_UP 180.0        /* s: nothing waits longer for an answer */
#define JET_BACK 60.0            /* s for a way, back or to the door, when nobody tells its end: openSAM's longest are 49 and 57 */
#define JET_CONFIRM 10.0         /* s in which a second press corrects a wrong count */
#define JET_TWICE 0.5            /* s: a finger that taps twice presses once */
#define JET_GUESS 20.0           /* s after a press: openSAM's guess of X-Plane's bridges says "moving" for 15 */
#define JET_ECHO 2.0             /* s after our own order in which the press that openSAM makes of it reaches our handler */
#define JET_SAID 60.0            /* s a reason stays on the page */
#define JET_LAMPS 2.0            /* s its lamps are on before our bridge moves */

/* ---- What the pilot reads ---------------------------------------------------------------------------------------------------------------- */
typedef enum {
    JT_NONE, JT_STAND, JT_STAIRS, JT_TUG, JT_REPLAY, JT_BEACON, JT_SOON, JT_LOOKING, JT_STILL_COMING, JT_STILL_LEAVING, JT_NO_BRIDGE, JT_NO_REACH,
    JT_AHEAD, JT_SILENT, JT_ROLLED, JT_ROLLED_ON, JT_EMERGENCY, JT_NOT_TOLD, JT_BLIND, JT_COUNT, JT_COUNTED, JT_LATE_M1, JT_LATE_M2, JT_UP_STAND, JT_UP_ROOM, JT_UP_AHEAD,
    JT_UP_PLUGIN, JT_UP_TEXTURES, JT_UP_COPY, JT_UP_OBJECT, JT_UP_LOADING, JT_UP_ENGINES, JT_UP_TURN, JT_TEXTS
} JetText;
static const char *const jet_texts[JT_TEXTS] = {
    [JT_NONE] = "",
    [JT_STAND] = "The jet bridges need the aircraft parked on the ground",
    [JT_STAIRS] = "The stairs stand at the doors: send them away first",
    [JT_TUG] = "The pushback tug is here: release it before calling the jet bridges",
    [JT_REPLAY] = "The jet bridges do not move during the replay",
    [JT_BEACON] = "Beacon off first: the bridges wait for it",
    [JT_SOON] = "Beacon off for 10 s first: the bridges are called in a few seconds",
    [JT_LOOKING] = "Looking for the bridges of this stand",
    [JT_STILL_COMING] = "The bridges are still coming: they leave once they have arrived",
    [JT_STILL_LEAVING] = "The bridges are still leaving: they are called again after that",
    [JT_NO_BRIDGE] = "No jet bridge at this stand",
    [JT_NO_REACH] = "No jet bridge reaches the aircraft here",
    [JT_AHEAD] = "No jet bridge reaches the aircraft: stop 2 m further ahead",
    [JT_SILENT] = "The bridges do not answer: try again, or use openSAM's own window",
    [JT_ROLLED] = "The aircraft moved: the bridges let go",
    [JT_ROLLED_ON] = "The aircraft moved: call the bridges again when it stands",
    [JT_EMERGENCY] = "EMERGENCY OPS is on: the slides stay armed and the doors shut",
    [JT_NOT_TOLD] = "Called. X-Plane does not tell when a bridge is there: look before you board",
    [JT_BLIND] = "Called. X-Plane does not tell whether a bridge comes: open the doors yourself",
    [JT_COUNT] = "The bridges count as called. None at the door? Press again within 10 s",
    [JT_COUNTED] = "Corrected: the bridges count as away",
    [JT_LATE_M1] = "No bridge came to door M1L",
    [JT_LATE_M2] = "No bridge came to door M2L",
    [JT_UP_STAND] = "The upper deck cannot be reached at this stand",
    [JT_UP_ROOM] = "No room for the upper deck bridge at this stand",
    [JT_UP_AHEAD] = "For the upper deck bridge stop 2 m further ahead",
    [JT_UP_PLUGIN] = "No upper deck bridge: the ground equipment plugin is not running",
    [JT_UP_TEXTURES] = "No upper deck bridge: X-Plane's jetway textures were not found",
    [JT_UP_COPY] = "No upper deck bridge: its textures could not be copied",
    [JT_UP_OBJECT] = "No upper deck bridge: its object is missing or damaged",
    [JT_UP_LOADING] = "The upper deck bridge is still being loaded",
    [JT_UP_ENGINES] = "The upper deck bridge waits until engines 1 and 2 are off",
    [JT_UP_TURN] = "The upper deck bridge follows when the others are at the doors",
};

/* ---- Forecast: which of the airport's bridges reach which door ----------------------------------------------------------------------------- */
/* X-Plane alone: what World Editor draws as reachable, and a bridge only goes to the door its author made it for. (x, z): where its cab pivot stands at the door */
static inline int jet_reaches(const UbTower *k, int door, double x, double z)
{
    const double dx = x - k->x, dz = z - k->z, len = hypot(dx, dz), h = atan2(-dx, dz) / UB_RAD, turn = ub_wrap(h - k->h), cab = ub_wrap(90.0 - h);
    const int size = k->size % 10 & 3;
    return !k->fixed && k->x >= -1.0 && (k->size >= 10) == (door == JET_M2) && turn >= -50.0 && turn <= 40.0 && cab >= -92.5 && cab <= 32.5 &&
           len >= ub_ab_min[size] && len <= ub_ab_max[size] + 2.5;
}
/* Seconds from the call to the door: turning the wheels and the cab, the way at 0.7 m/s, bellows. openSAM's bridges need 24 to 57 */
static inline double jet_seconds(const UbTower *k, double x, double z)
{
    return ub_clamp(18.0 + hypot(x - (k->x - k->len * sin(k->h * UB_RAD)), z - (k->z + k->len * cos(k->h * UB_RAD))) / 0.7, 25.0, 60.0);
}
/* Doors M1L and M2L: 1 = a bridge can come; the seconds it needs. m2z: where the second door is for whoever moves them. openSAM's choice is ub_opensam(); of two
 * bridges that X-Plane has for one door nobody knows which it takes: the seconds are the farther one's */
static inline void jet_forecast(const UbTower *k, int n, JetBy by, double m2z, int reach[2], double need[2])
{
    UbOpt o = ub_std;
    UbDock d[2];
    int i, door, go[2] = {-1, -1};
    o.m2z = m2z; ub_docks(&o, d);
    if (by == JET_BY_OPENSAM) ub_opensam(k, n, d, 0.0, 0.0, go);
    for (door = 0; door < 2; ++door) {
        reach[door] = 0; need[door] = 25.0;
        for (i = 0; i < n; ++i) if (by == JET_BY_OPENSAM ? go[door] == i : jet_reaches(k + i, door, d[door].x, d[door].z)) {
            reach[door] = 1; need[door] = fmax(need[door], jet_seconds(k + i, d[door].x, d[door].z));
        }
        if (!reach[door]) need[door] = 60.0;
    }
}

/* ---- The follower ------------------------------------------------------------------------------------------------------------------------ */
typedef struct {
    double dt, clock;            /* since the last look: seconds of the simulator (more with its rate) and of the clock; both 0 in a pause */
    int replay, ground, standing;
    double x, z;                 /* place of the aircraft, metres, from any point near it */
    int beacon, engines;         /* beacon switch; engine 1 or 2 runs */
    int stairs, tug, emergency;  /* ours are called or there; EMERGENCY OPS */
    double door[JET_DOORS];      /* how far it is open, 0..1 */
    /* openSAM (sam 0: it is not there) */
    int sam, managed;            /* X-Plane's own bridges are its business too */
    int number, status, docked[2];
    int api;                     /* opensam/api/jw/state of 5.6 and later, -1 without it */
    /* X-Plane's own bridges, when they are not openSAM's */
    int presses;                 /* of sim/ground_ops/jetway by anybody else since the last look; openSAM presses it for us as well */
    /* the airport's rows 1500 */
    int rows, reading;           /* bridges near the aircraft, -1 not known; they are being read */
    int reach[2], ahead;         /* a bridge reaches M1L, M2L; one would if the aircraft stood 2 m further ahead */
    double need[2];              /* seconds it takes */
    /* our own bridge */
    int upper;                   /* the pilot wants it */
    int drawer;                  /* a380x/xp12/ground/upper/status, -1: no such plugin */
    int plan;                    /* 0 being made, 1 there is one for the place where the aircraft stands, -1 no tower within reach, -2 no room */
    int up_ahead;                /* there would be one 2 m further ahead */
    int together;                /* it may move while the airport's bridges move */
    double hold, all;            /* seconds from its parked place to the last metres, and until its canopy is on the skin */
} JetIn;

typedef struct {
    JetBy by;
    JetAirport ab;
    int told;                    /* openSAM knows each door; 0: X-Plane's bridges, only counted or guessed */
    int sure;                    /* that they come, not leave */
    int wish;                    /* not done yet: 1 come, -1 leave */
    int count;                   /* X-Plane's bridges: how our count of its toggle stands, 1 = called */
    int guess, wrong, ours;      /* openSAM's guess of them at the last look; it is the opposite of our count; the next press is our own */
    double echo;                 /* seconds since a press, down from JET_GUESS: its "moving" is still about that one */
    int doubt;                   /* the aircraft rolled while bridges were out that nobody reports: whether X-Plane took them back is not known. No door opens
                                    by itself until the pilot has corrected the count or the aircraft has flown */
    int refused;                 /* openSAM promised a bridge and none came: until the beacon, the place or the pilot changes something */
    int docked[2];               /* openSAM's doors at the last look */
    int turning;                 /* the beacon went on or the aircraft rolled while they were coming: they arrive first, then they leave */
    int expect[2], at[2];        /* a bridge should come to the door; it stands there, and stays */
    unsigned served, closing;    /* doors a bridge stood at; doors that have to shut */
    unsigned opened;             /* doors that got their order to open: once for each bridge that comes */
    double air, landed, dark, ready, since;     /* seconds: in the air, on the ground, beacon off, they can come, since they were called or sent away */
    JetOrder last;               /* our last order that has not shown an effect yet, .. */
    double asked;                /* .. the seconds since, */
    int looks, tries;            /* .. looks at the values since, and how often it was given */
    double waited, confirm, said;
    int pressed;                 /* the pilot called them since the last look */
    int placed; double x, z;     /* where the aircraft stood when they were called */
    int rolled; double stay;     /* it rolled away while they were out; seconds openSAM says "docked" all the same */
    JetText fail;                /* why the last wish came to nothing */
    /* our own bridge */
    int go, hurry, gone, at_door;
    double t, hold, all, lamp;   /* seconds along its way: 0 parked .. all = its canopy is on the skin */
    int lamps;
    /* to do now */
    JetOrder order;
    unsigned open, close;        /* bit JET_M1.. */
    int disarm, stairs_away;
    JetText answer;              /* a message for the pilot: what his call came to when nothing moves, or what it waits for */
    /* for the page */
    JetStage stage;
    JetDoor door[JET_DOORS];
    JetText text;
} Jet;

static inline void jet_init(Jet *j) { memset(j, 0, sizeof *j); j->since = 1e6; }
/* A new flight, or the aircraft flies: nothing of the last stand counts */
static inline void jet_clear(Jet *j) { const JetBy by = j->by; jet_init(j); j->by = by; }
/* Our bridge got a plan for the place where the aircraft stands: it may be shown again */
static inline void jet_planned(Jet *j) { if (j->t <= 0.0) j->gone = 0; }
static inline int jet_parked(const Jet *j) { return j->t <= 0.0; }
static inline int jet_moving(const Jet *j) { return j->go ? !j->at_door : j->t > 0.0 || j->lamps; }
static inline int jet_here(const Jet *j) { return j->ab == JAB_COMING || j->ab == JAB_THERE; }
static inline int jet_near(const Jet *j) { return j->t > 0.0 && j->t > j->hold; }      /* so near that an open door would touch its canopy */

/* The pilot calls them. JT_NONE: accepted, else why not */
static inline JetText jet_call(Jet *j, const JetIn *in)
{
    if (in->replay) return JT_REPLAY;
    if (!in->ground || !in->standing) return JT_STAND;
    if (in->tug) return JT_TUG;
    if (in->stairs) return JT_STAIRS;
    j->fail = JT_NONE; j->refused = 0;
    if (j->wish >= 0 && j->count && j->ab == JAB_THERE) {         /* the time they need is over: the second press corrects the count, without one of X-Plane's */
        if (j->confirm <= 0.0) { j->confirm = JET_CONFIRM; return JT_NONE; }
        if (j->confirm > JET_CONFIRM - JET_TWICE) return JT_NONE;
        j->confirm = 0.0; j->count = j->doubt = 0; j->since = 1e6; j->ab = JAB_UNKNOWN;
        j->closing |= j->served; j->served = 0; j->at[0] = j->at[1] = 0;
        j->fail = JT_COUNTED; j->said = 0.0;
        return JT_NONE;
    }
    if (jet_here(j) && j->wish >= 0) return JT_NONE;              /* they come already */
    if (jet_here(j) && j->last != JET_ASK_UNDOCK) {               /* they were to leave but still stand here: the doors open again */
        j->wish = 0; j->closing = 0; j->at[0] = j->at[1] = 0; j->opened = 0;
        return JT_NONE;
    }
    j->wish = j->pressed = 1; j->waited = 0.0; j->tries = 0;
    j->placed = 1; j->x = in->x; j->z = in->z;
    return JT_NONE;
}
static inline void jet_send(Jet *j)
{
    if (j->wish < 0) return;
    j->confirm = 0.0; j->fail = JT_NONE;
    j->wish = jet_here(j) || j->last == JET_ASK_DOCK ? -1 : 0;    /* openSAM obeys up to half a second later: what still comes goes back again */
    j->waited = 0.0; j->tries = 0;
    if (j->last != JET_ASK_DOCK) j->last = JET_ASK_NOTHING;
}

static inline double jet_longest(const Jet *j, const JetIn *in)
{
    return j->expect[0] && j->expect[1] ? fmax(in->need[0], in->need[1]) : j->expect[0] ? in->need[0] : j->expect[1] ? in->need[1] : JET_BACK;
}
/* X-Plane's own bridges: our count of its toggle, and the time they need. none: no bridge can come */
static inline JetAirport jet_ask_count(Jet *j, const JetIn *in, int press, int none)
{
    int i;
    j->told = 0; j->sure = 1;
    if (press && !none) { j->count = !j->count; j->since = 0.0; if (j->count) for (i = 0; i < 2; ++i) j->expect[i] = in->rows >= 0 && in->reach[i] && !j->doubt; }
    if (j->count) return j->since < jet_longest(j, in) ? JAB_COMING : JAB_THERE;
    if (j->since < JET_BACK) return JAB_LEAVING;            /* nobody has measured them: the tug waits for the slowest */
    return none ? JAB_NONE : in->rows < 0 && in->reading ? JAB_UNKNOWN : JAB_CAN;
}
/* openSAM leaves X-Plane's bridges alone (its setting is off, or it is an older one) and has none of its own here: it passes our orders on to X-Plane's toggle and
 * guesses the rest: -1 for 15 s after a press, then 2, or 1, or 2 again. News in it are that somebody pressed, which reaches our handler as well, and "can dock" */
static inline JetAirport jet_ask_guess(Jet *j, const JetIn *in)
{
    const int moves = in->status == -1 && j->guess != -1 && j->echo <= 0.0;
    int press = moves;
    if (in->status) j->guess = in->status;
    if (in->presses) { press = (in->presses - j->ours) & 1; j->ours = 0; }
    if (in->presses || moves) j->echo = JET_GUESS;
    if (j->echo < JET_GUESS - JET_ECHO) j->ours = 0;
    if (in->status > 0 && !press && j->since > JET_GUESS && j->echo <= 0.0) {             /* its guess has settled: does it agree with our count? */
        if (!j->count) j->wrong = in->status == 2;                                        /* the aircraft rolled, or the pilot corrected ours */
        else if (in->status == 2) j->wrong = 0;
        else if (!j->wrong) press = 1;                                                    /* sent away, and we did not see it */
    }
    return jet_ask_count(j, in, press, !j->count && !in->status && !in->beacon && j->dark >= JET_TOLD && j->landed >= JET_SETTLED);
}
/* openSAM's values. 0 while the beacon is on is no answer, and -1 does not say in which direction */
static inline JetAirport jet_ask_opensam(Jet *j, const JetIn *in, double slow)
{
    const JetAirport was = j->ab;
    const int any = in->docked[0] || in->docked[1], left = (j->docked[0] && !in->docked[0]) || (j->docked[1] && !in->docked[1]);
    const int own = in->api >= 4 && in->api <= 7;         /* it says itself that it has chosen a bridge */
    j->docked[0] = in->docked[0]; j->docked[1] = in->docked[1];
    if (in->beacon) j->refused = 0;
    if (in->managed || in->number > 1 || any || own || (in->status == -1 && j->guess == -1 && j->echo <= 0.0)) {      /* the last: it moves longer than it guesses */
        if (!j->told && was == JAB_COMING) { j->expect[0] = 1; j->expect[1] = in->number > 1; }
        j->told = 1; j->count = 0;
    }
    else j->told = j->told && was >= JAB_COMING;
    if (!j->told) return jet_ask_guess(j, in);
    if (in->status != 2 && in->status != -1) j->rolled = 0;
    if (j->rolled) {                                      /* one that was still coming docks once more where the aircraft stood, and turns round */
        j->stay = in->status == 2 ? j->stay + slow : 0.0;
        if (j->stay < JET_PROOF) return JAB_LEAVING;
        j->rolled = 0;
    }
    switch (in->api) {                                    /* 5.6 and later: true also while the beacon is on */
    case 4: return j->refused ? JAB_NONE : JAB_CAN;
    case 5: j->sure = 1; return JAB_COMING;
    case 6: return JAB_THERE;
    case 7: return JAB_LEAVING;
    case 8: return JAB_NONE;
    default: break;
    }
    if (in->status == 2) return JAB_THERE;
    if (in->status == 1) return j->refused ? JAB_NONE : JAB_CAN;
    if (in->status == -1) {
        if (left || was == JAB_THERE || was == JAB_LEAVING) { j->since = 0.0; return JAB_LEAVING; }      /* the last time that anybody saw them move */
        j->sure |= was == JAB_CAN || any;
        return JAB_COMING;
    }
    if (in->beacon || j->dark < JET_TOLD || j->landed < JET_SETTLED) {
        if (was == JAB_THERE && any && !left) return JAB_THERE;
        if (was == JAB_THERE || was == JAB_COMING || j->last == JET_ASK_DOCK) { j->turning = was != JAB_THERE; return JAB_LEAVING; }      /* also when it may just have taken our order */
        if (was != JAB_LEAVING) return JAB_UNKNOWN;
        if (any || left) { j->turning = 0; j->since = 0.0; }          /* the last one has not turned round yet */
        return j->since < (j->turning ? 2.0 : 1.0) * JET_BACK ? JAB_LEAVING : JAB_UNKNOWN;
    }
    return JAB_NONE;
}
/* They begin to come, whoever called them */
static inline void jet_begin(Jet *j, const JetIn *in)
{
    int i;
    j->placed = 1; j->x = in->x; j->z = in->z;
    j->served = j->closing = 0; j->fail = JT_NONE; j->confirm = 0.0; j->last = JET_ASK_NOTHING; j->hurry = 0;
    if (j->by == JET_BY_OPENSAM) j->since = 0.0;
    if (j->told) { j->expect[0] = 1; j->expect[1] = in->number > 1; }                    /* one bridge alone always goes to M1L */
    else for (i = 0; i < 2; ++i) j->expect[i] = in->rows >= 0 && in->reach[i] && !j->doubt;
    if (in->stairs) j->stairs_away = 1;
    if (in->emergency) { j->answer = JT_EMERGENCY; return; }      /* slides and doors belong to the evacuation */
    j->disarm = 1;
    for (i = 0; i < JET_U1; ++i) if (in->door[i] > JET_SHUT) j->closing |= 1u << i;       /* a door opens only when its bridge is there */
}
/* The aircraft rolls while they are at the doors: ours cannot follow, it is gone */
static inline void jet_rolled(Jet *j)
{
    if (j->wish > 0) { j->fail = JT_ROLLED_ON; j->said = 0.0; }
    if (jet_here(j) || j->t > 0.0) {
        j->fail = JT_ROLLED; j->said = 0.0;
        j->closing |= j->served | (jet_near(j) ? 1u << JET_U1 : 0u);
        j->doubt |= jet_here(j) && !j->told;
    }
    if (jet_here(j) && j->by == JET_BY_OPENSAM) { j->turning = j->ab == JAB_COMING; j->ab = JAB_LEAVING; j->since = j->stay = 0.0; j->rolled = 1; }        /* it takes them back by itself */
    if (j->count) { j->count = 0; j->since = 0.0; }
    if (j->t > 0.0) { j->gone = 1; j->t = 0.0; }
    j->served = 0; j->at[0] = j->at[1] = 0;
    j->go = j->at_door = j->lamps = j->wish = j->refused = j->placed = 0;
    j->confirm = j->lamp = 0.0; j->last = JET_ASK_NOTHING;
}

static inline JetText jet_up_reason(const Jet *j, const JetIn *in)      /* why our bridge does not come, though the pilot wants it */
{
    if (!in->upper) return JT_NONE;
    if (in->drawer < 0) return JT_UP_PLUGIN;
    if (in->drawer == 2) return JT_UP_TEXTURES;
    if (in->drawer == 3) return JT_UP_COPY;
    if (in->drawer > 3) return JT_UP_OBJECT;
    if (in->plan < 0) return in->up_ahead ? JT_UP_AHEAD : in->plan < -1 ? JT_UP_ROOM : JT_UP_STAND;
    if (!jet_here(j) || j->go || in->plan == 0 || (j->told && in->beacon)) return JT_NONE;      /* with the beacon on openSAM takes them all back: nothing follows */
    if (in->drawer == 0) return JT_UP_LOADING;
    return in->engines ? JT_UP_ENGINES : j->gone ? JT_NONE : JT_UP_TURN;
}
static inline JetText jet_no_bridge(const Jet *j, const JetIn *in) { return in->rows == 0 ? JT_NO_BRIDGE : in->ahead ? JT_AHEAD : in->rows > 0 || j->refused ? JT_NO_REACH : JT_NO_BRIDGE; }
static inline JetText jet_say(const Jet *j, const JetIn *in)
{
    const int here = jet_here(j);
    int i;
    if (j->confirm > 0.0) return JT_COUNT;
    if (j->wish > 0) return in->beacon ? JT_BEACON : j->ab == JAB_LEAVING || here ? JT_STILL_LEAVING : j->by == JET_BY_OPENSAM && j->dark < JET_DARK ? JT_SOON : JT_LOOKING;
    if (j->wish < 0) return j->ab == JAB_COMING ? JT_STILL_COMING : JT_NONE;
    if (j->fail) return j->fail;
    if (here && in->emergency) return JT_EMERGENCY;
    if (here && !j->told) {
        const JetText up = j->ab == JAB_THERE ? jet_up_reason(j, in) : JT_NONE;           /* their doors are open: now why ours is not there */
        return !j->expect[0] && !j->expect[1] ? JT_BLIND : up && up != JT_UP_TURN ? up : JT_NOT_TOLD;
    }
    if (j->ab == JAB_COMING && j->since > JET_LATE) for (i = 0; i < 2; ++i) if (j->expect[i] && !j->at[i]) return i ? JT_LATE_M2 : JT_LATE_M1;
    if (!here && (!in->standing || in->tug)) return JT_NONE;
    if (j->ab == JAB_NONE) return jet_no_bridge(j, in);
    return here || j->ab == JAB_CAN ? jet_up_reason(j, in) : JT_NONE;
}
/* What the page shows. `leaves`: openSAM takes them back as soon as the beacon is on, though its values still say "docked" */
static inline void jet_show(Jet *j, const JetIn *in, int leaves)
{
    const int here = jet_here(j) && !leaves, late = j->since > JET_LATE && (j->at[0] || j->at[1]);
    const int can = in->ground && (j->ab == JAB_CAN || j->ab == JAB_UNKNOWN), counts = in->sam && in->managed && in->status == 1 && j->ready >= JET_READY;      /* its number is the stand's only then */
    int i;
    if (j->wish > 0) j->stage = JET_WAITS;
    else if (j->wish < 0) j->stage = JET_LEAVING;
    else if (here) j->stage = !j->told ? JET_CALLED : (j->ab == JAB_COMING && !late) || (j->go && !j->at_door) ? JET_COMING : JET_THERE;
    else j->stage = jet_here(j) || j->ab == JAB_LEAVING || j->t > 0.0 ? JET_LEAVING : JET_AWAY;
    for (i = 0; i < 2; ++i) {
        if (here && j->wish < 0) j->door[i] = j->expect[i] ? JET_D_LEAVING : JET_D_NONE;      /* the doors shut first, ours goes before them */
        else if (here && !j->told) j->door[i] = j->expect[i] ? JET_D_CALLED : JET_D_NONE;
        else if (here) j->door[i] = j->at[i] ? JET_D_THERE : j->ab == JAB_COMING && j->expect[i] && j->since <= JET_LATE ? JET_D_COMING : JET_D_NONE;
        else if (jet_here(j) || j->ab == JAB_LEAVING) j->door[i] = j->expect[i] ? JET_D_LEAVING : JET_D_NONE;
        else j->door[i] = can && (counts ? in->number > i : in->rows > 0 && in->reach[i]) ? JET_D_CAN : JET_D_NONE;
    }
    j->door[JET_U1] = j->go ? (j->at_door ? JET_D_THERE : JET_D_COMING) : j->t > 0.0 ? JET_D_LEAVING :
                      in->ground && !leaves && j->ab != JAB_NONE && in->upper && !j->gone && in->plan > 0 && (in->drawer == 0 || in->drawer == 1) ? JET_D_CAN : JET_D_NONE;
    j->text = jet_say(j, in);
}

static inline void jet_ask(Jet *j, JetOrder order) { j->order = j->last = order; j->asked = 0.0; j->looks = 0; }

/* The wish "come" */
static inline void jet_want(Jet *j, const JetIn *in)
{
    const int asked = j->last == JET_ASK_DOCK;
    if (jet_here(j)) {
        if (j->last == JET_ASK_UNDOCK && j->asked < JET_ASK_AGAIN) return;        /* our order to leave is still on its way: they are called again after it */
        j->wish = 0; j->last = JET_ASK_NOTHING;
    } else if (in->beacon || j->ab == JAB_LEAVING) { j->waited = 0.0; j->tries = 0; if (!asked || j->asked > JET_PROOF) j->last = JET_ASK_NOTHING; }
    else if (j->ab == JAB_CAN && j->by == JET_BY_XPLANE) {
        j->order = JET_ASK_TOGGLE; j->wish = 0;
        j->count = j->sure = 1; j->since = 0.0; j->ab = JAB_COMING;
        jet_begin(j, in);
    } else if (j->ab == JAB_CAN && asked && j->asked >= JET_PROOF && j->looks >= JET_PROOF_POLLS) {
        j->last = JET_ASK_NOTHING;
        if (++j->tries >= 2) { j->refused = 1; j->ab = JAB_NONE; j->wish = 0; }                      /* asked twice, and nothing moves: a false promise */
    } else if (j->ab == JAB_CAN && !asked && j->dark >= JET_DARK && j->ready >= JET_READY) jet_ask(j, JET_ASK_DOCK);
    else if (j->ab == JAB_NONE && (j->by == JET_BY_XPLANE || j->dark >= JET_DARK)) j->wish = 0;
    else if (j->waited > JET_GIVE_UP) { j->wish = 0; j->fail = JT_SILENT; j->said = 0.0; }
}
/* The wish "leave": the doors are shut and ours is out of the way, then the airport's */
static inline void jet_leave(Jet *j, const JetIn *in, int shut)
{
    if (!jet_here(j)) {
        if (j->last == JET_ASK_DOCK && (j->asked < JET_PROOF || j->looks < JET_PROOF_POLLS)) return;      /* called just before: they may still come */
        j->wish = 0; j->last = JET_ASK_NOTHING;
        return;
    }
    if (j->last == JET_ASK_UNDOCK) {
        if (j->asked < JET_ASK_AGAIN) return;
        j->last = JET_ASK_NOTHING;
        if (++j->tries < 3) return;
    } else if (j->ab == JAB_THERE && shut && (jet_parked(j) || (in->together && j->t < j->hold))) {
        if (j->by == JET_BY_OPENSAM && (j->told || !in->beacon)) { jet_ask(j, JET_ASK_UNDOCK); return; }
        j->order = j->by == JET_BY_OPENSAM ? JET_ASK_UNDOCK : JET_ASK_TOGGLE; j->wish = 0;      /* nobody will show its effect: given once */
        j->ours = j->by == JET_BY_OPENSAM; j->echo = JET_GUESS;
        j->count = 0; j->since = 0.0; j->ab = JAB_LEAVING; j->served = 0; j->at[0] = j->at[1] = 0;
        return;
    } else if (j->waited < JET_GIVE_UP) return;
    j->wish = 0; j->fail = JT_SILENT; j->said = 0.0;      /* they do not go: the doors open again */
}

static inline void jet_poll(Jet *j, const JetIn *in)
{
    const double slow = fmin(in->dt, in->clock);          /* others may count X-Plane's seconds or the clock's: never sooner than both */
    const int called = j->wish > 0, open = in->standing && !in->tug && !in->emergency;
    JetAirport was;
    int i, leaves, shut = 1;

    j->order = JET_ASK_NOTHING; j->open = j->close = 0; j->disarm = j->stairs_away = 0; j->answer = JT_NONE;
    if (in->replay) return;                               /* the recorded flight moves, nothing of the real one */
    j->air = in->ground ? 0.0 : j->air + in->clock;
    if (j->air > 1.0) { jet_clear(j); j->air = 1.0; }
    if (j->by != (in->sam ? JET_BY_OPENSAM : JET_BY_XPLANE)) {        /* openSAM came or went, and its bridges with it */
        j->closing |= j->served; j->served = 0; j->at[0] = j->at[1] = 0;
        j->by = in->sam ? JET_BY_OPENSAM : JET_BY_XPLANE;
        j->ab = JAB_UNKNOWN; j->told = j->count = j->refused = j->guess = j->wrong = j->ours = 0; j->echo = 0.0; j->since = 1e6; j->last = JET_ASK_NOTHING;
        if (j->wish < 0) j->wish = 0;
    }
    if (j->placed && hypot(in->x - j->x, in->z - j->z) > JET_MOVED) jet_rolled(j);

    j->landed = in->ground ? j->landed + slow : 0.0;
    j->dark = in->beacon ? 0.0 : j->dark + slow;
    j->since += slow; j->waited += slow; j->asked += slow; ++j->looks;
    if (j->confirm > 0.0) j->confirm -= in->clock;
    if (j->echo > 0.0) j->echo -= in->clock;
    if ((j->said += in->clock) > JET_SAID) j->fail = JT_NONE;

    was = j->ab;
    j->ab = !in->ground ? JAB_UNKNOWN : j->by == JET_BY_OPENSAM ? jet_ask_opensam(j, in, slow) :
            jet_ask_count(j, in, in->presses & 1, in->rows >= 0 && !in->reach[0] && !in->reach[1]);
    if (jet_here(j) && was != JAB_COMING && was != JAB_THERE) jet_begin(j, in);
    if (j->ab == JAB_LEAVING && was != JAB_LEAVING && j->told) j->since = 0.0;
    if (!jet_here(j)) j->sure = 0;
    j->ready = j->ab == JAB_CAN ? j->ready + slow : 0.0;
    leaves = j->ab == JAB_LEAVING || (j->told && in->beacon);      /* X-Plane's bridges know no beacon */
    if (j->told && j->ab == JAB_THERE) for (i = 0; i < 2; ++i) j->expect[i] = in->docked[i];

    /* the doors of the airport's bridges: open when the bridge arrives, once; the pilot may shut them */
    for (i = 0; i < 2; ++i) {
        const int stands = jet_here(j) && (j->told ? in->docked[i] : j->expect[i] && j->since >= in->need[i]), at = stands && !leaves && j->wish == 0;
        if (stands || (!j->told && jet_here(j) && in->door[i] > JET_SHUT)) j->served |= 1u << i;      /* nobody tells where they are: an open door has a bridge */
        if (at && !j->at[i]) j->closing &= ~(1u << i);
        if (at && open) j->open |= 1u << i & ~j->opened;      /* later, when something kept it shut */
        if (!at && j->at[i]) j->closing |= 1u << i;
        j->opened = at ? j->opened | (j->open & 1u << i) : j->opened & ~(1u << i);
        j->at[i] = at;
    }
    if (leaves || j->wish < 0) j->closing |= j->served;      /* until they are sent off, also a door that somebody opens again */
    if (leaves) j->served = 0;

    if (j->wish > 0) jet_want(j, in);

    /* our own bridge: after the others have begun to come, before they leave */
    if (jet_parked(j)) { j->hold = in->hold; j->all = in->all; }
    j->go = in->upper && in->drawer == 1 && !j->gone && !leaves && j->wish >= 0 && !in->tug && !(in->emergency && in->door[JET_U1] > JET_SHUT) &&
            ((j->ab == JAB_THERE && (j->told || j->since >= JET_BACK)) || (jet_here(j) && j->sure && in->together)) &&
            (jet_parked(j) ? in->plan > 0 && (j->go || !in->engines) : in->plan >= 0);      /* parked it needs a plan for this very place, also after the lamps went on */
    if (j->go) j->hurry = 0;
    else { j->at_door = 0; if (leaves) j->hurry = 1; }                             /* the others do not wait for it */
    if (in->door[JET_U1] > JET_SHUT && !j->at_door && (j->go || jet_near(j)) && !in->emergency) j->closing |= 1u << JET_U1;
    if (j->go && !j->at_door && !jet_parked(j) && j->t >= j->all) { j->at_door = 1; j->lamps = 0; j->closing &= ~(1u << JET_U1); }
    if (j->at_door && open) j->open |= 1u << JET_U1 & ~j->opened;
    j->opened = j->at_door ? j->opened | (j->open & 1u << JET_U1) : j->opened & ~(1u << JET_U1);

    for (i = 0; i < JET_DOORS; ++i) if (j->closing >> i & 1u) {
        if (in->door[i] > JET_SHUT) { j->close |= 1u << i; shut = 0; } else j->closing &= ~(1u << i);
    }
    if (j->wish < 0) jet_leave(j, in, shut);
    if (!jet_here(j) && j->ab != JAB_LEAVING && j->wish == 0 && jet_parked(j)) j->placed = 0;
    jet_show(j, in, leaves);
    if (called && !j->wish && in->ground && !jet_here(j)) j->answer = j->text ? j->text : jet_no_bridge(j, in);
    if (j->pressed && j->wish > 0 && in->beacon) j->answer = JT_BEACON;
    j->pressed = 0;
}

/* Our bridge moves: every frame. u1 = how far U1L is open. First the lamps, then the way with the canopy at its end, then the door (jet_poll);
 * back the same seconds, and only once the door is shut */
static inline void jet_move(Jet *j, double dt, double u1)
{
    const double was = j->t;
    if (!(dt > 0.0)) return;
    if (j->go && !j->at_door) {
        if (j->t <= 0.0 && (j->lamp += dt) < JET_LAMPS) { j->lamps = 1; return; }
        j->t = fmin(j->t + dt, u1 > JET_SHUT ? fmax(j->t, j->hold) : j->all);        /* an open door: it waits before the last metres */
    } else if (!j->go) {
        j->lamp = 0.0;
        if (!(u1 > JET_SHUT && jet_near(j))) j->t = fmax(0.0, j->t - (j->hurry ? 1.6 : 1.0) * dt);
    }
    j->lamps = fabs(j->t - was) > 0.0;
}
#endif
