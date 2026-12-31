/* SPDX-License-Identifier: GPL-3.0-or-later
 * Aircraft Check (docs/REPORTING.md), without X-Plane: one plain sentence for every part of the aircraft, what is read out of
 * X-Plane's Log.txt, and the filter that keeps names, codes and folders out of the report. a380x_check.inc has the facts. */
#ifndef A380X_CHECK_H
#define A380X_CHECK_H

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- The aircraft's plugins, as X-Plane finds and shows them; tools/test_aircraft_check.py compares this with their sources ---- */
enum { CHKP_AVIONICS, CHKP_AFS, CHKP_GROUND, CHKP_TRIM, CHKP_DOORS, CHKP_OIT, CHKP_SURFACES, CHKP_COUNT };
static const struct { const char *file, *signature, *what; } chk_plugins[CHKP_COUNT] = {
    {"A380XAvionics", "org.a380x.xp12.fbw-avionics.v1", "displays"},
    {"A380XAFS", "a380x.afs", "autopilot"},
    {"A380XGround", "org.a380x.xp12.ground", "ground equipment"},
    {"A380XTrim", "org.a380x.xp12.trim.v1", "trim panel"},
    {"A380XDoors", "org.a380x.xp12.door-timing", "doors"},
    {"A380XOIT", "org.a380x.xp12.oit", "OIT"},
    {"A380XAileronDatarefs", "org.a380x.xp12.aileron-visual-datarefs.v1", "control surfaces"}};

typedef enum { CHK_ABSENT, CHK_OFF, CHK_ON } ChkPartState;
typedef struct { ChkPartState state; char version[48]; } ChkPart;     /* version "": a build that does not say it yet, so an older one */

/* What a380x_check.inc has found out. Everything 0 is a fact that is not known. */
enum { CHK_AP_WAITING, CHK_AP_RUNS, CHK_AP_REFUSED };                  /* the link to A380XAFS */
enum { CHK_DU_UNKNOWN, CHK_DU_STARTING, CHK_DU_RUN, CHK_DU_AGAIN, CHK_DU_STOPS, CHK_DU_SIMPLE, CHK_DU_CHOSEN };      /* the display helper; STARTING: no picture yet, STOPS: again and again, CHOSEN: the pilot wants the simple ones */
enum { CHK_SYS_STARTING, CHK_SYS_RUN, CHK_SYS_REST, CHK_SYS_STOPPED, CHK_SYS_SILENT, CHK_SYS_OFF, CHK_SYS_NOT_LOADED, CHK_SYS_NOT_HERE };      /* A380XWasm */
enum { CHK_NAV_UNKNOWN, CHK_NAV_NONE, CHK_NAV_THERE };
enum { CHK_END_UNKNOWN, CHK_END_NORMAL, CHK_END_ELSEWHERE, CHK_END_OURS };     /* X-Plane's session before this one (a380x_crash_memory.h) */
typedef struct {
    const char *version;                                               /* of A380XAvionics */
    int xplane;                                                        /* 12441 is X-Plane 12.4.4 */
    ChkPart part[CHKP_COUNT], helper;                                  /* helper.state: its program file is there */
    int autopilot, displays, restarts, systems, modules, modules_most;    /* modules: FlyByWire's that run now, and at most so far */
    const char *advice;                                                /* why the displays cannot run */
    int nav, nav_custom, nav_partly, until[3], today[3];               /* year, month, day */
    char airac[8];
    int detents, levers, lever_used, lever_off, lever_unreadable, lever_trouble;     /* detents: fcu-calibration.ini; off: saved, but not wanted now; lever_trouble: tcal_trouble() */
    int replay, law_ready, law_on, law_followed;
    double held, thrust_held, steer_held;                              /* seconds another add-on has held them */
    int callouts, callouts_all, pack, clips, clips_all, sound_on;      /* pack: FlyByWire's sounds are part of this copy */
    int textures, texture_mb;                                          /* 0 not known, 1 full size, 2 2K */
    double fps;
    int others;                                                        /* running plugins of other makers */
    const char *resting;                                               /* the head shake plugin that ours stands back for */
    char scripts[96];                                                  /* old scripts of this aircraft that run in FlyWithLua */
    int ended;
    double ended_after;                                                /* minutes */
    const char *ended_in;                                              /* the part of this aircraft that was at work */
} ChkFacts;

/* ---- X-Plane's Log.txt: the computer (its first lines), its memory, our own lines, and its complaints about our files ---- */
enum { CHK_LINE = 360, CHK_FIRST = 80, CHK_LAST = 200, CHK_SIM = 30, CHK_MEM = 12 };
typedef struct { char text[CHK_LINE]; int skipped; } ChkLine;          /* skipped: so many of its kind came between the last one and this */
typedef struct {
    char line[CHK_LINE];                                               /* the line that is being read */
    size_t used;
    int cut;                                                           /* it is longer than that */
    int lines;
    char xplane[160], system[80], cpu[96], card[96], driver[48];
    double ram_mb, card_mb, scale, worst;                              /* scale: 1 full textures, below: X-Plane shrinks them; 0 never said */
    int heavy;                                                         /* X-Plane's last word: heavy memory pressure */
    ChkLine first[CHK_FIRST], last[CHK_LAST], sim[CHK_SIM], mem[CHK_MEM];
    int nfirst, nlast, nsim, nmem;                                     /* since the start; the rings hold the newest */
} ChkLog;

static inline double chk_number(const char *s)                                /* always with a point, whatever another add-on made of the locale */
{
    double v = 0, part = 1;
    while (*s == ' ' || *s == '\t') ++s;
    while (isdigit((unsigned char)*s)) v = 10 * v + (*s++ - '0');
    if (*s == '.') while (isdigit((unsigned char)*++s)) v += (part /= 10) * (*s - '0');
    return v;
}
/* Nothing but their numbers differs: the same complaint every second, a counter. */
static inline int chk_same_kind(const char *a, const char *b)
{
    for (;; ++a, ++b) {
        while (*a && strchr("0123456789.-+", *a)) ++a;
        while (*b && strchr("0123456789.-+", *b)) ++b;
        if (*a != *b) return 0;
        if (!*a) return 1;
    }
}
/* The end of a line that does not fit. Its last word is only a part of one: half a name is a word that the filter does not know. */
static inline void chk_cut(char *line, size_t size)
{
    size_t n = strlen(line);
    while (n && (n + 4 > size || (line[n - 1] != ' ' && line[n - 1] != '\t'))) --n;
    memcpy(line + n, "...", 4);
}
/* Of many lines of one kind in a row the first and the last are kept. */
static inline void chk_keep(ChkLine *ring, int size, int *count, const char *text)
{
    ChkLine *at = *count > 1 ? &ring[(*count - 1) % size] : NULL;
    if (at && chk_same_kind(at->text, text) && chk_same_kind(ring[(*count - 2) % size].text, text)) ++at->skipped;
    else { at = &ring[(*count)++ % size]; at->skipped = 0; }
    snprintf(at->text, sizeof at->text, "%s", text);
}
/* "Key   : value" */
static inline const char *chk_value(const char *line, const char *key)
{
    size_t n = strlen(key);
    if (strncmp(line, key, n)) return NULL;
    line += n;
    while (*line == ' ') ++line;
    if (*line++ != ':') return NULL;
    while (*line == ' ') ++line;
    return line;
}
static inline void chk_copy(char *to, size_t size, const char *from, const char *until)
{
    const char *end = until ? strstr(from, until) : NULL;
    int n = end ? (int)(end - from) : (int)strlen(from);
    while (n > 0 && isspace((unsigned char)from[n - 1])) --n;
    snprintf(to, size, "%.*s", n, from);
}
static inline void chk_log_header(ChkLog *l, const char *s)
{
    const char *v, *end;
    char *cut;
    if (!strncmp(s, "Log.txt for X-Plane ", 20) && !l->xplane[0]) {    /* 12.4.4-r2-e8642cec (build 124419 Apple Silicon, Metal <40 digits>) */
        chk_copy(l->xplane, sizeof l->xplane, s + 20, NULL);
        if ((cut = strrchr(l->xplane, ' ')) && strlen(cut) > 30) { cut[0] = ')'; cut[1] = 0; }
    } else if (!l->system[0] && (!strncmp(s, "macOS", 5) || !strncmp(s, "Windows ", 8) || !strncmp(s, "Linux", 5))) chk_copy(l->system, sizeof l->system, s, NULL);
    else if ((v = chk_value(s, "CPU type")) && !l->cpu[0]) {
        chk_copy(l->cpu, sizeof l->cpu, v, " Bus speed");
        if ((end = strstr(v, "RAM (MB): "))) l->ram_mb = chk_number(end + 10);
    } else if ((v = chk_value(s, "Physical Memory (total for computer)"))) l->ram_mb = chk_number(v) / 1048576.;
    else if (((v = chk_value(s, "Metal Device")) || (v = chk_value(s, "Vulkan Device"))) && !l->card[0]) {
        end = strrchr(v, '(');                                         /* behind the name stands the number of this very card */
        chk_copy(l->card, sizeof l->card, v, end && end[strspn(end + 1, "0123456789abcdefABCDEFx") + 1] == ')' ? end : NULL);
    } else if ((v = chk_value(s, "Vulkan Driver"))) chk_copy(l->driver, sizeof l->driver, v, NULL);
    else if ((v = chk_value(s, "Device memory"))) l->card_mb = chk_number(v) / 1048576.;
}
static inline void chk_log_line(ChkLog *l, const char *s)
{
    const char *v, *kind = strchr(s, ' ');
    if (++l->lines <= 400 && !isdigit((unsigned char)*s)) chk_log_header(l, s);
    if (!strncmp(s, "A380X", 5)) {
        if (l->nfirst < CHK_FIRST) chk_keep(l->first, CHK_FIRST, &l->nfirst, s); else chk_keep(l->last, CHK_LAST, &l->nlast, s);
        return;
    }
    if (!isdigit((unsigned char)*s) || !kind || kind - s > 16 || !kind[1] || kind[2] != '/') return;             /* "0:16:59.317 W/MEM: ..." */
    if ((v = strstr(s, "Target scale moved to "))) {
        l->scale = chk_number(v + 22);
        if (l->worst <= 0. || l->scale < l->worst) l->worst = l->scale;
        chk_keep(l->mem, CHK_MEM, &l->nmem, s);
    } else if ((v = strstr(s, "/MEM: Entered "))) {
        l->heavy = !strncmp(v + 14, "heavy", 5);
        chk_keep(l->mem, CHK_MEM, &l->nmem, s);
    } else if ((kind[1] == 'E' || kind[1] == 'W') && strstr(s, "A380X")) chk_keep(l->sim, CHK_SIM, &l->nsim, s);
}
/* The next piece of the file; what follows the last line end waits for the next piece. */
static inline void chk_log_feed(ChkLog *l, const char *bytes, size_t size)
{
    while (size) {
        const char *end = memchr(bytes, '\n', size);
        size_t n = end ? (size_t)(end - bytes) : size, room = sizeof l->line - 1 - l->used;
        memcpy(l->line + l->used, bytes, n < room ? n : room);
        l->used += n < room ? n : room;
        l->cut |= n > room;
        if (!end) return;
        while (l->used && l->line[l->used - 1] == '\r') --l->used;
        l->line[l->used] = 0;
        if (l->cut) chk_cut(l->line, sizeof l->line);
        l->used = 0; l->cut = 0;
        chk_log_line(l, l->line);
        bytes += n + 1; size -= n + 1;
    }
}

/* ---- The rows. In doubt "not known": a row that is wrongly "look here" costs the pilot more than it helps him. ---- */
typedef enum { CHK_UNKNOWN, CHK_OK, CHK_LOOK } ChkState;
typedef struct { ChkState state; char text[240]; } ChkRow;
enum { CHKR_PARTS, CHKR_AUTOPILOT, CHKR_DISPLAYS, CHKR_SYSTEMS, CHKR_NAV, CHKR_LEVERS, CHKR_CONTROLS, CHKR_SOUNDS, CHKR_TEXTURES, CHKR_MEMORY, CHKR_FRAMES,
       CHKR_ADDONS, CHKR_LAST, CHKR_COUNT };
static const char *const chk_row_names[CHKR_COUNT] = {"Version and Parts", "Autopilot", "Displays", "FlyByWire Systems", "Navigation Data", "Thrust Levers",
    "Flight Controls", "Sounds", "Textures", "Video Memory", "Frame Rate", "Other Add-ons", "Last Session"};
static const char *const chk_state_names[] = {"Not known", "OK", "Look here"};
#define CHK_REPAIR "Close X-Plane and press Repair in the A380X Installer."
#define CHK_DETENTS "Settings > Sim Options > Throttle Detents."
#define CHK_HOLD 5.                                                    /* s: shorter than that is another add-on's passing order */

__attribute__((format(printf, 3, 4))) static inline void chk_say(ChkRow *r, ChkState state, const char *format, ...)
{
    va_list args;
    r->state = state;
    va_start(args, format);
    vsnprintf(r->text, sizeof r->text, format, args);
    va_end(args);
}
/* Two parts of the aircraft from different builds. A build without the file VERSION cannot be compared. */
static inline int chk_differs(const char *own, const char *other) { return strcmp(own, "unknown") && strcmp(other, "unknown") && strcmp(own, other); }
static inline int chk_part_differs(const ChkFacts *f, int k)                  /* k = CHKP_COUNT: the display helper */
{
    const ChkPart *p = k < CHKP_COUNT ? &f->part[k] : &f->helper;
    return p->state != CHK_ABSENT && chk_differs(f->version, p->version);
}
static inline int chk_mixed(const ChkFacts *f) { int n = 0; for (int k = 0; k <= CHKP_COUNT; ++k) n += chk_part_differs(f, k); return n; }
static inline void chk_list(char *list, size_t size, const char *name)
{
    size_t n = strlen(list);
    snprintf(list + n, size - n, "%s%s", n ? ", " : "", name);
}
static inline void chk_parts(ChkRow *r, const ChkFacts *f)
{
    char other[100] = "", absent[100] = "", off[100] = "";
    for (int k = 0; k <= CHKP_COUNT; ++k) {
        const char *what = k < CHKP_COUNT ? chk_plugins[k].what : "display helper";
        if (chk_part_differs(f, k)) chk_list(other, sizeof other, what);
        else if (k < CHKP_COUNT && f->part[k].state != CHK_ON) chk_list(f->part[k].state == CHK_OFF ? off : absent, sizeof off, what);
    }
    if (other[0] && absent[0]) chk_say(r, CHK_LOOK, "From another version: %s. Not loaded: %s. " CHK_REPAIR, other, absent);
    else if (other[0]) chk_say(r, CHK_LOOK, "From another version: %s. " CHK_REPAIR, other);
    else if (absent[0]) chk_say(r, CHK_LOOK, "Not loaded: %s. " CHK_REPAIR, absent);
    else if (off[0]) chk_say(r, CHK_LOOK, "Switched off: %s. Switch it on again in X-Plane's Plugin Admin.", off);
    else if (f->xplane >= 10000 && f->xplane < 12100)
        chk_say(r, CHK_LOOK, "X-Plane %d.%d is too old: this aircraft needs X-Plane 12.1 or later.", f->xplane / 1000, f->xplane / 100 % 10);
    else if (!strcmp(f->version, "unknown")) chk_say(r, CHK_UNKNOWN, "All parts run, but this build does not say its version.");
    else chk_say(r, CHK_OK, "Version %s. All parts run and belong together.", f->version);
}
static inline void chk_autopilot(ChkRow *r, const ChkFacts *f)
{
    const ChkPartState state = f->part[CHKP_AFS].state;
    if (state == CHK_ABSENT) chk_say(r, CHK_LOOK, "Its plugin is not loaded, so a simpler autopilot flies. " CHK_REPAIR);
    else if (state == CHK_OFF) chk_say(r, CHK_LOOK, "Its plugin is switched off, so a simpler autopilot flies. Switch A380X AFS on again in X-Plane's Plugin Admin.");
    else if (f->autopilot == CHK_AP_REFUSED) chk_say(r, CHK_LOOK, "Its plugin is from another version, so a simpler autopilot flies. " CHK_REPAIR);
    else if (f->autopilot == CHK_AP_RUNS) chk_say(r, CHK_OK, "The A380's own autopilot and autothrust run.");
    else chk_say(r, CHK_UNKNOWN, "Its plugin has not answered yet.");
}
static inline void chk_displays(ChkRow *r, const ChkFacts *f)
{
    if (f->displays == CHK_DU_CHOSEN) chk_say(r, CHK_OK, "You have chosen the simple PFD and ND. The command a380x/xp12/displays/toggle_native_pfd_nd brings FlyByWire's back.");
    else if (f->displays == CHK_DU_RUN && f->restarts) chk_say(r, CHK_OK, "They run again. Their helper program had to be restarted.");
    else if (f->displays == CHK_DU_RUN) chk_say(r, CHK_OK, "All displays run.");
    else if (f->displays == CHK_DU_STARTING) chk_say(r, CHK_UNKNOWN, "Their helper program is still starting.");
    else if (f->displays == CHK_DU_AGAIN) chk_say(r, CHK_UNKNOWN, "Their helper program is being started again.");
    else if (f->displays == CHK_DU_STOPS) chk_say(r, CHK_LOOK, "Their helper program stops again and again, so simple ones are used until it runs. Press Write Report and send it.");
    else if (f->displays == CHK_DU_SIMPLE) chk_say(r, CHK_LOOK, "%s", f->advice ? f->advice : "They cannot run here, so simple ones are used. Log.txt says why.");
    else chk_say(r, CHK_UNKNOWN, "This build has no display helper.");
}
static inline void chk_systems(ChkRow *r, const ChkFacts *f)
{
    switch (f->systems) {
    case CHK_SYS_RUN: chk_say(r, CHK_OK, "FlyByWire's own modules run the aircraft's systems."); break;
    case CHK_SYS_REST: chk_say(r, CHK_OK, "FlyByWire's modules are there; the aircraft's own, simpler systems are chosen."); break;
    case CHK_SYS_NOT_HERE: chk_say(r, CHK_OK, "The aircraft's own systems run. FlyByWire's modules are not part of this copy."); break;
    case CHK_SYS_STOPPED: chk_say(r, CHK_LOOK, "One of FlyByWire's modules has stopped: %d of %d run, simpler systems do the rest. Press Write Report and send it.",
                                  f->modules, f->modules_most); break;
    case CHK_SYS_SILENT: chk_say(r, CHK_LOOK, "FlyByWire's modules have not started, so simpler systems run. Press Write Report and send it."); break;
    case CHK_SYS_OFF: chk_say(r, CHK_LOOK, "FlyByWire's modules are switched off, so simpler systems run. Switch A380X FlyByWire WASM on again in X-Plane's Plugin Admin."); break;
    case CHK_SYS_NOT_LOADED: chk_say(r, CHK_LOOK, "FlyByWire's modules could not be loaded, so simpler systems run. " CHK_REPAIR); break;
    default: chk_say(r, CHK_UNKNOWN, "FlyByWire's modules are still starting.");
    }
}
static inline int chk_day(const int d[3]) { return (d[0] * 100 + d[1]) * 100 + d[2]; }
static inline void chk_navdata(ChkRow *r, const ChkFacts *f)
{
    static const char *const month[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const char *from = f->nav_custom ? "Custom Data" : "X-Plane";
    if (f->nav == CHK_NAV_NONE) chk_say(r, CHK_LOOK, "None was found, so the FMS knows no airports. Let the X-Plane Installer or Steam check X-Plane's files.");
    else if (f->nav != CHK_NAV_THERE) chk_say(r, CHK_UNKNOWN, "Not loaded yet.");
    else if (f->nav_partly) chk_say(r, CHK_UNKNOWN, "Only a part of its files is in Custom Data. If routes are not found, install the navigation data again.");
    else if (!f->airac[0] || f->until[1] < 1 || f->until[1] > 12) chk_say(r, CHK_OK, "Loaded from %s. Its files do not name a cycle.", from);
    else if (chk_day(f->today) < chk_day(f->until))
        chk_say(r, CHK_OK, "AIRAC %s from %s, valid until %d %s %d.", f->airac, from, f->until[2], month[f->until[1] - 1], f->until[0]);
    else chk_say(r, CHK_OK, "AIRAC %s from %s. It ended on %d %s %d: newer waypoints and procedures are missing.", f->airac, from,
                 f->until[2], month[f->until[1] - 1], f->until[0]);
}
static inline void chk_levers(ChkRow *r, const ChkFacts *f)
{
    if (!f->detents) chk_say(r, CHK_LOOK, "The aircraft's detents are missing (fcu-calibration.ini), so the autothrust cannot work. " CHK_REPAIR);
    else if (f->lever_unreadable) chk_say(r, CHK_LOOK, "Your saved calibration cannot be read. Calibrate them again: " CHK_DETENTS);
    else if (f->lever_trouble == 1) chk_say(r, CHK_LOOK, "A lever that you have calibrated is missing. Plug it in, or press Detect: " CHK_DETENTS);
    else if (f->lever_trouble == 2) chk_say(r, CHK_LOOK, "Engines 3 and 4 have no lever. Give them one: " CHK_DETENTS);
    else if (f->lever_used) chk_say(r, CHK_OK, "Your own calibration is in use.");
    else if (f->lever_off) chk_say(r, CHK_OK, "Your own calibration is switched off, so X-Plane's joystick settings are used: " CHK_DETENTS);
    else if (!f->levers) chk_say(r, CHK_OK, "No lever is assigned in X-Plane's joystick settings: keys and mouse move them.");
    else chk_say(r, CHK_UNKNOWN, "Not calibrated. If CLB, FLX and TO/GA do not fit your levers, calibrate them: " CHK_DETENTS);
}
static inline void chk_controls(ChkRow *r, const ChkFacts *f)
{
    static const char other[] = "Switch your other add-ons off one by one in X-Plane's Plugin Admin.";
    if (f->replay) chk_say(r, CHK_UNKNOWN, "Not known during a replay.");
    else if (!f->law_ready) chk_say(r, CHK_LOOK, "The fly-by-wire has not started. Press Write Report and send it.");
    else if (f->held >= CHK_HOLD) chk_say(r, CHK_LOOK, "Another add-on holds them: no fly-by-wire and no autopilot. %s", other);
    else if (f->thrust_held >= CHK_HOLD) chk_say(r, CHK_LOOK, "Another add-on holds the throttles: no autothrust. %s", other);
    else if (!f->law_on) chk_say(r, CHK_LOOK, "The fly-by-wire is switched off, and the autopilot with it. The command a380x/xp12/fbw/toggle switches it on again.");
    else if (!f->law_followed) chk_say(r, CHK_LOOK, "X-Plane does not follow the fly-by-wire: direct law, no autopilot. Press Write Report and send it.");
    else if (f->held > 1. || f->thrust_held > 1.) chk_say(r, CHK_UNKNOWN, "Another add-on has just taken them.");
    else if (f->steer_held >= CHK_HOLD) chk_say(r, CHK_OK, "The fly-by-wire moves them. Another add-on steers the nose wheel, as in a pushback.");
    else chk_say(r, CHK_OK, "The fly-by-wire moves them. No other add-on holds them or the throttles.");
}
static inline void chk_sounds(ChkRow *r, const ChkFacts *f)
{
    const char *off = f->sound_on ? "" : " Sound is switched off in X-Plane's settings.";
    if (f->callouts < f->callouts_all)
        chk_say(r, CHK_LOOK, "Missing: %d of %d callouts and warnings. " CHK_REPAIR "%s", f->callouts_all - f->callouts, f->callouts_all, off);
    else if (f->pack && f->clips < f->clips_all)
        chk_say(r, CHK_LOOK, "Missing: %d of %d engine and cockpit sounds. " CHK_REPAIR "%s", f->clips_all - f->clips, f->clips_all, off);
    else if (!f->callouts_all) chk_say(r, CHK_UNKNOWN, "Not loaded yet.");
    else if (f->pack) chk_say(r, CHK_OK, "All are loaded: %d callouts and warnings, %d engine and cockpit sounds.%s", f->callouts, f->clips, off);
    else chk_say(r, CHK_OK, "All %d callouts and warnings are loaded. The engines have X-Plane's sounds.%s", f->callouts, off);
}
static inline void chk_textures(ChkRow *r, const ChkFacts *f)
{
    if (f->textures) chk_say(r, CHK_OK, "%s, about %d MB of video memory.", f->textures == 2 ? "2K" : "Full size", f->texture_mb);
    else chk_say(r, CHK_UNKNOWN, "The installed size cannot be recognised. If surfaces look wrong, press Repair in the A380X Installer.");
}
/* X-Plane shrinks its textures step by step when they do not fit: 0.5 still looks good, below that they are blurred. */
static inline void chk_memory(ChkRow *r, const ChkFacts *f, const ChkLog *l, int read)
{
    char card[32] = "";
    if (l->card_mb >= 512.) snprintf(card, sizeof card, " (%.0f GB)", l->card_mb / 1024.);
    if (read < 0) chk_say(r, CHK_UNKNOWN, "X-Plane's Log.txt, which tells it, cannot be read.");
    else if (!read) chk_say(r, CHK_UNKNOWN, "Being read from X-Plane's Log.txt.");
    else if (l->scale > 0. && (l->scale < 0.4 || (l->heavy && l->scale < 0.9)))
        chk_say(r, CHK_LOOK, "X-Plane blurs textures: they do not fit into your graphics card%s. %s", card, f->textures == 1
                ? "Choose 2K in the A380X Installer, or lower X-Plane's texture quality." : "Lower X-Plane's texture quality, or close other programs.");
    else if (l->scale <= 0. && !card[0]) chk_say(r, CHK_UNKNOWN, "X-Plane's Log.txt does not tell it.");
    else if (l->worst > 0. && l->worst < 0.4) chk_say(r, CHK_OK, "X-Plane's textures fit into your graphics card%s now. For a while they had to be blurred.", card);
    else chk_say(r, CHK_OK, "X-Plane's textures fit into your graphics card%s.", card);
}
static inline void chk_frames(ChkRow *r, const ChkFacts *f)
{
    if (f->fps <= 0.) chk_say(r, CHK_UNKNOWN, "Being measured.");
    else if (f->fps < 19.5) chk_say(r, CHK_LOOK, "%.0f frames per second: X-Plane slows the flight down. Lower its graphics settings, or Cockpit Screens in X-Plane Options.", f->fps);
    else chk_say(r, CHK_OK, "%.0f frames per second.", f->fps);
}
static inline void chk_addons(ChkRow *r, const ChkFacts *f)
{
    char run[40] = "1 other plugin runs";
    if (f->others != 1) snprintf(run, sizeof run, "%d other plugins run", f->others);
    if (f->scripts[0]) chk_say(r, CHK_LOOK, "Old A380X scripts disturb it. Take them out of Resources/plugins/FlyWithLua/Scripts: %s.", f->scripts);
    else if (f->resting) chk_say(r, CHK_OK, "%s. %s moves your head, so the aircraft's own head shake rests.", run, f->resting);
    else if (f->others <= 0) chk_say(r, CHK_OK, "No other plugin runs.");
    else chk_say(r, CHK_OK, "%s. %s known to disturb this aircraft.", run, f->others == 1 ? "It is not" : "None of them is");
}
/* The first start does not know it, and neither does a build without the crash memory: then there is no sentence, and the row is left out. */
static inline void chk_last_session(ChkRow *r, const ChkFacts *f)
{
    char after[40] = "in its first two minutes";
    if (f->ended_after >= 2.) snprintf(after, sizeof after, "after %.0f minutes", f->ended_after);
    if (f->ended == CHK_END_NORMAL) chk_say(r, CHK_OK, "X-Plane ended as it should.");
    else if (f->ended == CHK_END_OURS) chk_say(r, CHK_LOOK, "X-Plane stopped unexpectedly %s, while this part of the aircraft was at work: %s. Press Write Report and send it.", after, f->ended_in);
    else if (f->ended == CHK_END_ELSEWHERE) chk_say(r, CHK_UNKNOWN, "X-Plane stopped unexpectedly %s. None of the watched parts of this aircraft was at work. If it happens again, send a report.", after);
    else { r->state = CHK_UNKNOWN; r->text[0] = 0; }
}
/* log_read: 1 to its end, 0 not yet, -1 it cannot be read */
static inline void chk_rows(ChkRow row[CHKR_COUNT], const ChkFacts *f, const ChkLog *l, int log_read)
{
    chk_parts(&row[CHKR_PARTS], f); chk_autopilot(&row[CHKR_AUTOPILOT], f); chk_displays(&row[CHKR_DISPLAYS], f); chk_systems(&row[CHKR_SYSTEMS], f);
    chk_navdata(&row[CHKR_NAV], f); chk_levers(&row[CHKR_LEVERS], f); chk_controls(&row[CHKR_CONTROLS], f); chk_sounds(&row[CHKR_SOUNDS], f);
    chk_textures(&row[CHKR_TEXTURES], f); chk_memory(&row[CHKR_MEMORY], f, l, log_read); chk_frames(&row[CHKR_FRAMES], f); chk_addons(&row[CHKR_ADDONS], f);
    chk_last_session(&row[CHKR_LAST], f);
}

/* ---- What must not get into the report. Every line of it goes through chk_clean, whoever wrote the line. ---- */
typedef struct {
    char root[1024];                                                   /* X-Plane's folder, with the slash behind it */
    struct { char text[100]; const char *as; } word[60];               /* an account of six names in three ways to write it, a computer, every code */
    int words;
} ChkPrivate;

/* A setting as the flyPad saves it: %22blue%22 is blue */
static inline void chk_decode(const char *in, char *out, size_t size)
{
    static const char hex[] = "0123456789abcdef";
    size_t n = 0;
    for (; *in && n + 1 < size; ++in) {
        const char *a = *in == '%' && in[1] ? strchr(hex, tolower((unsigned char)in[1])) : NULL, *b = a && in[2] ? strchr(hex, tolower((unsigned char)in[2])) : NULL;
        out[n++] = b ? (char)((a - hex) * 16 + (b - hex)) : *in;
        if (b) in += 2;
    }
    if (n > 1 && out[0] == '"' && out[n - 1] == '"') memmove(out, out + 1, n -= 2);
    out[n] = 0;
}
/* A sign beyond ASCII that is no letter (U+00A0 to 00BF, U+2000 to 207F: typographic quotes, dashes, fixed blanks), as macOS puts them
 * around names in its messages: its bytes, or 0 */
static inline size_t chk_sign(const char *s)
{
    const unsigned char *u = (const unsigned char *)s;
    return u[0] == 0xC2 && u[1] >= 0xA0 && u[1] < 0xC0 ? 2 : u[0] == 0xE2 && (u[1] == 0x80 || u[1] == 0x81) && u[2] ? 3 : 0;
}
static inline int chk_letter(const char *s) { return isalnum((unsigned char)*s) || ((unsigned char)*s >= 0x80 && !chk_sign(s)); }         /* or a digit */
static inline int chk_in_word(const char *s) { return *s == '_' || chk_letter(s); }
/* How much of s is `text`, capitals and the two slashes alike; 0: it is something else */
static inline size_t chk_alike(const char *s, const char *text)
{
    size_t n = 0;
    for (; text[n]; ++n) {
        const char a = s[n] == '\\' ? '/' : (char)tolower((unsigned char)s[n]), b = text[n] == '\\' ? '/' : (char)tolower((unsigned char)text[n]);
        if (a != b) return 0;
    }
    return n;
}
static inline void chk_hide(ChkPrivate *p, const char *text, const char *as)
{
    for (int k = 0; text && k < p->words; ++k) if (strlen(text) == strlen(p->word[k].text) && chk_alike(text, p->word[k].text)) return;
    if (!text || strlen(text) < 3 || strlen(text) >= sizeof p->word[0].text || p->words >= (int)(sizeof p->word / sizeof *p->word)) return;
    snprintf(p->word[p->words].text, sizeof p->word[0].text, "%s", text);
    p->word[p->words++].as = as;
}
/* A flight number is hidden when it can be told from a word */
static inline void chk_hide_callsign(ChkPrivate *p, const char *text)
{
    if (strlen(text) > 3 && strpbrk(text, "0123456789") && strncmp(text, "A380", 4)) chk_hide(p, text, "[flight number]");
}
/* An account or a computer: as a whole and each part of it, "john.smith" also as "john" and "smith". Names of nobody stay. */
static inline void chk_hide_name(ChkPrivate *p, const char *name, const char *as)
{
    static const char *const nobody[] = {"user", "users", "admin", "administrator", "owner", "pilot", "guest", "home", "root", "public", "default", "local", "desktop", "laptop",
        "macbook", "pro", "air", "imac", "mini", "mac", "studio", "windows", "computer", "gaming", "sim", "xplane", "a380", "a380x", "airbus"};
    char whole[100];
    if (!name || strlen(name) >= sizeof whole) return;
    for (int part = 0; part < 2; ++part) {
        snprintf(whole, sizeof whole, "%s", name);
        for (char *s = strtok(whole, part ? " .-_" : "\n"); s; s = strtok(NULL, part ? " .-_" : "\n")) {
            int known = 0;
            for (size_t k = 0; k < sizeof nobody / sizeof *nobody; ++k) {
                const char *a = s, *b = nobody[k];
                while (*a && tolower((unsigned char)*a) == *b) ++a, ++b;
                known |= !*a && !*b;
            }
            if (!known) chk_hide(p, s, as);
        }
    }
}
/* The account's name out of ".../Users/name/..." or ".../home/name/..." */
static inline void chk_hide_home(ChkPrivate *p, const char *path)
{
    char name[100];
    const char *at = NULL;
    for (const char *s = path; *s && !at; ++s)
        if ((*s == '/' || *s == '\\') && ((!strncmp(s + 1, "Users", 5) && (s[6] == '/' || s[6] == '\\')) || (!strncmp(s + 1, "home", 4) && s[5] == '/')))
            at = s + (s[1] == 'U' ? 7 : 6);
    if (!at) return;
    snprintf(name, sizeof name, "%.*s", (int)strcspn(at, "/\\"), at);
    chk_hide_name(p, name, "[name]");
}
/* The length of a path that starts at the top of a disk. It may hold blanks, so it reaches to its closing quote, to ": " or to the end. */
static inline size_t chk_path(const char *s, char before)
{
    const char quote = before == '"' || before == '\'' ? before : 0;
    size_t n = 0;
    int yes = 0;
    if (isalpha((unsigned char)s[0]) && s[1] == ':' && (s[2] == '\\' || s[2] == '/')) yes = s[3] != '/';              /* C:\..., not a://... */
    else if (s[0] == '\\' && s[1] == '\\') yes = 1;                                                                     /* \\server\... */
    else if (s[0] == '~' && s[1] == '/') yes = 1;
    else if (!strncmp(s, "file:/", 6)) yes = 1;
    else if (s[0] == '/' && before != '/' && (chk_in_word(s + 1) || s[1] == '.' || (s[1] == '/' && chk_in_word(s + 2)))) {
        const size_t word = strcspn(s, " \t\"'");
        yes = memchr(s + 1, '/', word - 1) != NULL;                                                                     /* more than one level */
    }
    if (!yes) return 0;
    for (n = 1; s[n]; ++n) {
        if (quote ? s[n] == quote && !chk_in_word(s + n + 1) : s[n] == '"' || (s[n] == ':' && s[n + 1] == ' ')) break;
    }
    return n;
}
/* A mail address, a link, a row of ten digits or more, 8-4-4-4-12 or an internet address: `as` says which */
static inline size_t chk_personal(const char *s, const char **as)
{
    static const int group[] = {8, 4, 4, 4, 12};
    size_t n = strspn(s, "0123456789"), k;
    int i, dots = 0;
    if (!strncmp(s, "http://", 7) || !strncmp(s, "https://", 8)) { *as = "[link]"; return strcspn(s, " \t\"'"); }
    *as = "[number]";
    if (n >= 10) return n;
    for (i = 0, k = 0; i < 5; ++i) {
        size_t digits = strspn(s + k, "0123456789abcdefABCDEF");
        if (digits != (size_t)group[i] || (i < 4 && s[k + digits] != '-')) break;
        k += digits + (i < 4);
    }
    if (i == 5) return k;
    for (k = 0; dots < 4 && isdigit((unsigned char)s[k]); ++dots) {
        size_t digits = strspn(s + k, "0123456789");
        if (digits > 3 || chk_number(s + k) >= 256. || (dots < 3 && s[k + digits] != '.')) break;
        k += digits + (dots < 3);
    }
    if (dots == 4 && !chk_in_word(s + k) && s[k] != '.') { *as = "[address]"; return k; }
    for (n = 0; chk_in_word(s + n) || (s[n] && strchr(".%+-", s[n])); ++n) {}
    if (n && s[n] == '@') {
        for (k = ++n, dots = 0; chk_in_word(s + n) || s[n] == '.' || s[n] == '-'; ++n) dots |= s[n] == '.' && n > k;
        if (dots) { *as = "[mail]"; return n; }
    }
    return 0;
}
/* A hidden word where one begins and ends; "Freds" and "Fred_Air" hold a name too */
static inline size_t chk_hidden(const ChkPrivate *p, const char *s, const char **as)
{
    for (int i = 0; i < p->words; ++i) {
        size_t k = chk_alike(s, p->word[i].text);
        *as = p->word[i].as;
        if (k && tolower((unsigned char)s[k]) == 's' && !strcmp(*as, "[name]") && !chk_letter(s + k + 1)) ++k;
        if (k && !chk_letter(s + k)) return k;                         /* not a longer word that only begins like it */
    }
    return 0;
}
static inline void chk_clean(const ChkPrivate *p, const char *in, char *out, size_t size)
{
    size_t n = 0;
    unsigned char before = ' ';                                        /* the last byte, a blank for a sign beyond ASCII */
    for (const char *s = in; *s && n + 24 < size;) {
        const char *as = NULL;
        size_t k = chk_sign(s);
        if (k) {
            memcpy(out + n, s, k);
            n += k; s += k; before = ' ';
            continue;
        }
        if (!isalnum(before) && before < 0x80 && !(before == '.' && s - in > 1 && isdigit((unsigned char)s[-2]))) {        /* where a word begins; no decimals */
            if (before != '_') {
                if (p->root[0] && (k = chk_alike(s, p->root))) as = "[X-Plane]/";
                else if ((k = chk_path(s, (char)before))) as = "[path]";
                else k = chk_personal(s, &as);
            }
            if (!k) k = chk_hidden(p, s, &as);
        }
        if (k) { n += (size_t)snprintf(out + n, size - n, "%s", as); s += k; before = (unsigned char)s[-1]; }
        else { before = (unsigned char)*s; out[n++] = (unsigned char)*s < ' ' ? ' ' : *s; ++s; }
    }
    out[n] = 0;
}

#endif
