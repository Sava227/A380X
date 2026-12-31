/* SPDX-License-Identifier: GPL-3.0-or-later
 * The pilot's own throttle calibration, X-Plane's side of a380x_throttle_cal.h, for a380x_thrust.inc. The axes are read raw
 * (sim/joystick/joystick_axis_values), so X-Plane's response curves and what its axes write to the handles do not matter.
 * The flyPad edits a copy (the part "thr" of a380x_efb.h: frame.thr, post('thr ...'), xp-kit-flypad/src/settings/Throttle.tsx):
 * "apply" uses it, "save" also writes Output/preferences/A380X-XP12_throttle.prf, which an update of the aircraft leaves alone. */
#include "a380x_efb.h"
#include "a380x_prefs_file.h"
#include "a380x_throttle_cal.h"

static const char *const tcal_raw_names[2] = {"sim/joystick/joystick_axis_values", "sim/joystick/joystick_axis_assignments"};
static struct {
    A380XThrottleCal used, edit, file;                   /* .on of `file`: the calibration is used after loading */
    A380XThrottleHands hands;
    A380XThrottleFind find;
    XPLMDataRef values, assign;
    float raw[TCAL_AXES_MAX];                            /* 0..1, below 0: no such device */
    int assigned[TCAL_AXES_MAX], count, saved, touched, watched, engines;   /* engines: one is running (a380x_thrust.inc) */
    int unreadable;                                      /* a file is there, but not one that can be used */
    double open[2];                                      /* seconds the page of each tablet still counts as open */
    int hint;                                            /* tcal_hint: 2 to come, 1 in the log, 0 done */
    double since_load, lit, touch_wait;                  /* lit: seconds a tablet has been on */
    double lever[4], shown[4];                           /* the levers' positions -1..+1 as `used` and as `edit` read them */
    int axis[4];                                         /* of `edit` */
    unsigned serial, told;                               /* changes with every movement and edit; what the page has seen */
    char message[96];
} tcal;

static int tcal_path(char *path, size_t size)            /* beside X-Plane's preferences: .../A380X-XP12_throttle.prf */
{
    char prefs[1024] = "";
    char *slash;
    XPLMGetPrefsPath(prefs);
    slash = strrchr(prefs, '/');
    if (strrchr(prefs, '\\') > slash) slash = strrchr(prefs, '\\');
    if (!slash) return 0;
    *slash = 0;
    return snprintf(path, size, "%s%cA380X-XP12_throttle.prf", prefs, slash[0] == '\\' ? '\\' : '/') < (int)size;
}
static void tcal_positions(const A380XThrottleCal *c, int axis[4], double lever[4])
{
    int i;
    tcal_axes_of(c, tcal.assigned, tcal.count, axis);
    for (i = 0; i < 4; ++i) {
        double v = axis[i] >= 0 ? (double)tcal.raw[axis[i]] : -1.0;
        lever[i] = v >= 0.0 && v <= 1.0 ? (c->inverted[i] ? 1.0 - 2.0 * v : 2.0 * v - 1.0) : NAN;
    }
}
static void tcal_read_axes(void)
{
    int n = tcal.values ? XPLMGetDatavf(tcal.values, tcal.raw, 0, TCAL_AXES_MAX) : 0;
    tcal.count = tcal.assign ? XPLMGetDatavi(tcal.assign, tcal.assigned, 0, TCAL_AXES_MAX) : 0;
    if (tcal.count > n) tcal.count = n;
}
static void tcal_nothing_saved(void)                             /* nothing saved: as many levers as X-Plane has throttle axes */
{
    int i, single = 0;
    tcal_read_axes();
    for (i = 0; i < tcal.count; ++i) single += tcal.raw[i] >= 0.0f && tcal.assigned[i] >= 20 && tcal.assigned[i] <= 23;
    tcal_defaults(&tcal.edit, single >= 4 ? 4 : single >= 2 ? 2 : 1);
}
static void tcal_load(void)
{
    char path[1200];
    FILE *f;
    tcal.saved = tcal.unreadable = 0;
    if (tcal_path(path, sizeof(path)) && (f = fopen(path, "r"))) {
        tcal.saved = tcal_read(f, &tcal.file);
        tcal.unreadable = !tcal.saved;
        fclose(f);
        XPLMDebugString(tcal.saved ? tcal.file.on ? "A380X throttle: the flyPad's calibration is in use.\n"
                                                  : "A380X throttle: the flyPad's calibration is switched off; X-Plane's joystick settings are used.\n"
                                   : "A380X throttle: A380X-XP12_throttle.prf cannot be read; X-Plane's joystick settings are used.\n");
    }
    if (tcal.saved) tcal.edit = tcal.file; else tcal_nothing_saved();
    tcal.used = tcal.edit;
}
static int tcal_save(const A380XThrottleCal *c)
{
    char path[1200], part[1210];
    FILE *f;
    int ok = tcal_path(path, sizeof(path)) && (f = a380x_prefs_begin(path, part, sizeof(part))) != NULL;
    if (ok) { tcal_write(c, f); ok = a380x_prefs_end(f, path, part); }
    if (ok) { tcal.file = *c; tcal.saved = 1; }
    return ok;
}
static void tcal_plane_loaded(void) { memset(&tcal.hands, 0, sizeof(tcal.hands)); }   /* the levers lead at once */
static int tcal_missing(void)                            /* the first lever in use that is not connected, as the page counts; 0: none */
{
    int i;
    for (i = 0; i < 4; ++i) if (tcal_leads(&tcal.used, i) && !isfinite(tcal.lever[i])) return tcal_number(&tcal.used, i);
    return 0;
}
/* 1 calibrated, but a lever is missing: its axis has another number when it is plugged in elsewhere. 2 not calibrated, two
 * levers and four engines: how X-Plane's own settings for the Thrustmaster quadrant leave it. 0 all is well. */
static int tcal_trouble(void)
{
    int axis[4], i, inner = 0, others = 0;
    tcal_read_axes();
    if (tcal.used.on) { tcal_positions(&tcal.used, axis, tcal.lever); return tcal_missing() != 0; }
    if (tcal.saved) return 0;
    for (i = 0; i < tcal.count; ++i) if (tcal.raw[i] >= 0.0f) {
        if (tcal.assigned[i] == 20 || tcal.assigned[i] == 21) ++inner;
        else if (tcal.assigned[i] == 4 || tcal.assigned[i] == 22 || tcal.assigned[i] == 23) ++others;
    }
    return inner && !others ? 2 : 0;
}
/* Said once per loading: in the log after a few seconds, to the pilot when a tablet is on (both are dark after loading, and
 * one that was switched on starts for 2.5 s) and only if it is still true then. */
static void tcal_hint(double wall_dt)
{
    int trouble;
    tcal.since_load += wall_dt;
    tcal.lit = a380x_efb_shown() ? tcal.lit + wall_dt : 0.0;
    if (tcal.since_load < 5.0 || (tcal.hint == 1 && tcal.lit < 4.0)) return;
    trouble = tcal_trouble();
    if (trouble && tcal.hint == 2)
        XPLMDebugString(trouble == 1 ? "A380X throttle: a calibrated lever is not there. If it is plugged in elsewhere now, press Detect Axis on the flyPad: Settings > Sim Options > Throttle Detents.\n"
            : "A380X throttle: X-Plane's joystick settings have no lever for engines 3 and 4. Calibrate the levers on the flyPad: Settings > Sim Options > Throttle Detents.\n");
    tcal.hint = trouble && tcal.lit < 4.0;
    if (trouble && !tcal.hint)
        a380x_efb_tell(A380X_EFB_NOTICE, trouble == 1 ? "A throttle lever is missing: Settings > Sim Options > Throttle Detents, Detect Axis"
            : "Engines 3 and 4 have no lever: Settings > Sim Options > Throttle Detents");
}
/* First of all in every frame, before the levers */
static void tcal_update(double wall_dt)
{
    double was[4];
    int axis[4], i, open = 0;
    if (tcal.hint) tcal_hint(wall_dt);
    for (i = 0; i < 2; ++i) if (tcal.open[i] > 0.0 && (tcal.open[i] -= wall_dt) > 0.0) open = 1;
    if (open && !tcal.watched && !tcal.saved && !tcal.touched) tcal_nothing_saved();   /* X-Plane's settings may have changed since */
    if (!open) tcal.find.left = 0.0;
    if (open != tcal.watched) { tcal.watched = open; tcal.message[0] = 0; ++tcal.serial; }
    if (!tcal.used.on && !open) return;
    tcal_read_axes();
    if (tcal.used.on) tcal_positions(&tcal.used, axis, tcal.lever);
    if (!open) return;
    if (tcal.find.left > 0.0) {
        i = tcal_find_step(&tcal.find, &tcal.edit, tcal.raw, tcal.assigned, tcal.count, wall_dt);
        if (i) { snprintf(tcal.message, sizeof(tcal.message), "%s", i > 0 ? "" : "No lever has moved far enough. Try again."); ++tcal.serial; }
    }
    memcpy(was, tcal.shown, sizeof(was));
    tcal_positions(&tcal.edit, tcal.axis, tcal.shown);
    for (i = 0; i < 4; ++i)
        if (isfinite(was[i]) != isfinite(tcal.shown[i]) || fabs(was[i] - tcal.shown[i]) >= 0.002) ++tcal.serial;
        else tcal.shown[i] = was[i];
    if (tcal.touch_wait > 0.0) tcal.touch_wait -= wall_dt;
    if (tcal.told != tcal.serial && tcal.touch_wait <= 0.0) {   /* the bars follow the levers ten times per second */
        tcal.told = tcal.serial;
        tcal.touch_wait = 0.1;
        a380x_efb_touch();
    }
}

/* ---- The tablets: frame.thr and "thr ..." ---- */
static void tcal_json(A380XEfbJson *j, int tablet)       /* numbers in 1/1000 of -1..+1, angles in 1/10 degree */
{
    A380XThrottleHands hands;
    A380XThrottleCal used = tcal.used;
    char why[96] = "";
    int i, k, changed;
    a380x_efbj_bool(j, "on", tcal.used.on);
    a380x_efbj_bool(j, "saved", tcal.saved);
    if (tcal.open[tablet == 1] <= 0.0) return;           /* the rest only for the page that is open */
    used.on = tcal.edit.on;                              /* the switch is not part of the comparison */
    changed = !tcal.used.on || memcmp(&used, &tcal.edit, sizeof(used)) != 0;
    a380x_efbj_int(j, "axes", tcal.edit.axes);
    a380x_efbj_bool(j, "rev", tcal.edit.reverse);
    a380x_efbj_bool(j, "toga", tcal.edit.toga);
    a380x_efbj_int(j, "find", tcal.find.left > 0.0 ? tcal.find.lever + 1 : 0);
    memset(&hands, 0, sizeof(hands));
    a380x_efbj_array(j, "in");
    for (i = 0; i < 4; ++i) {
        const double v = tcal.shown[tcal_leader(&tcal.edit, i)];
        if (isfinite(v)) a380x_efbj_int(j, NULL, lround(v * 1000.0)); else a380x_efbj_null(j, NULL);   /* null: no such lever */
    }
    a380x_efbj_end(j, ']');
    a380x_efbj_array(j, "tla");
    for (i = 0; i < 4; ++i) {
        const double v = tcal.shown[tcal_leader(&tcal.edit, i)];
        a380x_efbj_int(j, NULL, isfinite(v) ? lround(10.0 * tcal_engine_angle(&tcal.edit, &hands, i, v)) : 0);
    }
    a380x_efbj_end(j, ']');
    a380x_efbj_array(j, "as");                           /* X-Plane's name for the axis (joystick_axis_assignments), -1 no axis */
    for (i = 0; i < 4; ++i) { k = tcal.axis[tcal_leader(&tcal.edit, i)]; a380x_efbj_int(j, NULL, k >= 0 ? tcal.assigned[k] : -1); }
    a380x_efbj_end(j, ']');
    a380x_efbj_array(j, "inv");
    for (i = 0; i < 4; ++i) a380x_efbj_int(j, NULL, tcal.edit.inverted[tcal_leader(&tcal.edit, i)]);
    a380x_efbj_end(j, ']');
    a380x_efbj_array(j, "lim");                          /* of each throttle: low, high of REV FULL .. TO/GA */
    for (i = 0; i < 4; ++i) {
        a380x_efbj_array(j, NULL);
        for (k = 0; k < 2 * TCAL_DETENTS; ++k) a380x_efbj_int(j, NULL, tcal.edit.band[i][k / 2][k & 1]);
        a380x_efbj_end(j, ']');
    }
    a380x_efbj_end(j, ']');
    tcal_error(&tcal.edit, why, sizeof(why));
    a380x_efbj_string(j, "err", why);
    a380x_efbj_string(j, "msg", tcal.message[0] ? tcal.message   /* what the pilot has begun comes before what is always true */
        : changed && tcal.touched ? "This calibration is not in use yet: press Save and Apply."
        : tcal.engines ? "The engines are running: they follow the levers while you calibrate."
        : changed ? "This calibration is not in use yet: press Save and Apply." : "");
}
static int tcal_use(const A380XThrottleCal *c, char *why, size_t size)
{
    int axis[4];
    if (tcal_error(c, why, size)) return 0;
    if (!tcal.used.on) tcal_plane_loaded();
    tcal.used = *c;
    tcal.used.on = 1;
    tcal_read_axes();
    tcal_positions(&tcal.used, axis, tcal.lever);
    return 1;
}
/* 1 done, 0 not understood, -1 refused: `why` */
static int tcal_edit(const char *what, int count, const int *n, char *why, size_t size)
{
    A380XThrottleCal *c = &tcal.edit, next;
    const int lever = count > 0 ? n[0] - 1 : -1, mine = lever >= 0 && lever < 4 && tcal_leads(c, lever);
    int i;
    if (!strcmp(what, "axes") && count == 1 && (n[0] == 1 || n[0] == 2 || n[0] == 4)) {
        for (i = 0; i < 4; ++i) c->inverted[i] = c->inverted[tcal_leader(c, i)];   /* a new lever has the detents of its neighbour, so its direction too */
        c->axes = n[0];
    } else if (!strcmp(what, "rev") && count == 1 && !(n[0] & ~1)) {
        next = *c;                                       /* untouched detents move to the other set of defaults */
        tcal_default_bands(&next);
        i = !memcmp(next.band, c->band, sizeof(c->band));
        c->reverse = n[0];
        if (i) tcal_default_bands(c);
    } else if (!strcmp(what, "toga") && count == 1 && !(n[0] & ~1)) c->toga = n[0];
    else if ((!strcmp(what, "lo") || !strcmp(what, "hi")) && count == 3 && mine && n[1] >= 0 && n[1] < TCAL_DETENTS) {
        if (!isfinite(tcal.shown[lever])) { i = tcal_number(c, lever); snprintf(why, size, "Axis %d has no lever: press Detect Axis %d", i, i); return -1; }
        for (i = 0; i < 4; ++i) if (tcal_leader(c, i) == lever) c->band[i][n[1]][what[0] == 'h'] = n[2];
    } else if (!strcmp(what, "inv") && count == 2 && mine && !(n[1] & ~1)) tcal_invert(c, lever, n[1]);
    else if (!strcmp(what, "find") && count == 1 && (mine || !n[0])) {
        tcal_read_axes();
        if (mine) tcal_find_start(&tcal.find, lever, tcal.raw, tcal.count); else tcal.find.left = 0.0;
    } else if (!strcmp(what, "defaults") && !count) tcal_default_bands(c);
    else if (!strcmp(what, "load") && !count) {
        if (!tcal.saved) { snprintf(why, size, tcal.unreadable ? "The saved throttle calibration cannot be read" : "No throttle calibration has been saved yet"); return -1; }
        *c = tcal.file;
    } else if (!strcmp(what, "apply") && !count) { if (!tcal_use(c, why, size)) return -1; }
    else if (!strcmp(what, "save") && !count) {
        if (!tcal_use(c, why, size)) return -1;
        if (!tcal_save(&tcal.used)) { snprintf(why, size, "The calibration is used, but cannot be saved in X-Plane's preferences folder"); return -1; }
        if ((i = tcal_missing())) snprintf(why, size, "The throttle calibration is saved, but axis %d has no lever", i);
        a380x_efb_tell(A380X_EFB_NOTICE, i ? why : "The throttle calibration is saved and in use");
    } else if (!strcmp(what, "off") && !count && !tcal.saved && tcal.used.on) tcal.used.on = 0;   /* applied only: no file to change */
    else if ((!strcmp(what, "on") || !strcmp(what, "off")) && !count && tcal.saved) {
        next = tcal.file;
        next.on = what[1] == 'n';
        if (next.on) { if (!tcal_use(&next, why, size)) return -1; } else tcal.used.on = 0;
        if (!tcal_save(&next)) { snprintf(why, size, "The switch cannot be saved in X-Plane's preferences folder"); return -1; }
    } else return 0;
    tcal.message[0] = 0;
    tcal.touched = 1;
    ++tcal.serial;
    tcal_positions(c, tcal.axis, tcal.shown);
    return 1;
}
static int tcal_action(int tablet, const A380XEfbAction *a)
{
    char why[96] = "", *end;
    int n[A380X_EFB_ACTION_ARGS], i, done;
    if (a->argc < 1) return 0;
    for (i = 1; i < a->argc; ++i) {                      /* whole numbers of -1000..1000 */
        const long v = strtol(a->arg[i], &end, 10);
        if (end == a->arg[i] || *end || v < -1000 || v > 1000) return 0;
        n[i - 1] = (int)v;
    }
    if (!strcmp(a->arg[0], "show")) {                    /* repeated every two seconds while the page is open */
        if (a->argc != 2) return 0;
        tcal.open[tablet == 1] = n[0] ? 5.0 : 0.0;
        tcal_update(0.0);
        return 1;
    }
    done = tcal_edit(a->arg[0], a->argc - 1, n, why, sizeof(why));
    if (done < 0) a380x_efb_tell(A380X_EFB_REFUSAL, why);
    return done != 0;
}
static const A380XEfbPart tcal_part = {"thr", tcal_json, tcal_action};

static void tcal_init(void)
{
    memset(&tcal, 0, sizeof(tcal));
    tcal.values = XPLMFindDataRef(tcal_raw_names[0]);
    tcal.assign = XPLMFindDataRef(tcal_raw_names[1]);
    tcal.hint = 2;
    tcal_load();
    a380x_efb_add_part(&tcal_part);
}
