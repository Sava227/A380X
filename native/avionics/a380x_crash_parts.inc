/* SPDX-License-Identifier: GPL-3.0-or-later
 * The crash memory of this plugin (a380x_crash_memory.h): its parts, and what the next start makes of it.
 *
 * X-Plane stopped while an optional part was at work: that part is switched off with its own setting on the flyPad, a tablet says so once and
 * Log.txt too. It can be switched on again there. A part that the aircraft cannot do without is only named in Log.txt.
 * The file is Output/A380X-XP12_session.bin, one page of 4 KB: names of the parts, the version, how long the session ran. Nothing else. */
#ifndef A380X_CRASH_PARTS_INC
#define A380X_CRASH_PARTS_INC
#include "a380x_crash_memory.h"

/* P(number, name of at most 27 letters, the setting that switches it off, its value for off, how a tablet calls it) */
#define CRASH_PARTS(P) \
    P(START,        "start",                      NULL, NULL, NULL) \
    P(FAILURES,     "failures",                   NULL, NULL, NULL) \
    P(ELECTRICS,    "electrics and hydraulics",   NULL, NULL, NULL) \
    P(LEVERS,       "levers",                     NULL, NULL, NULL) \
    P(OVERHEAD,     "ADIRS and overhead panel",   NULL, NULL, NULL) \
    P(FMS,          "flight management",          NULL, NULL, NULL) \
    P(GUIDANCE,     "guidance",                   NULL, NULL, NULL) \
    P(FLIGHT_LAW,   "flight control law",         NULL, NULL, NULL) \
    P(DISPLAYS,     "display values",             NULL, NULL, NULL) \
    P(WARNINGS,     "flight warnings",            NULL, NULL, NULL) \
    P(SOUNDS,       "sounds",                     NULL, NULL, NULL) \
    P(RADIOS,       "radios and ATC messages",    NULL, NULL, NULL) \
    P(ENGINES,      "engine start and movement",  NULL, NULL, NULL) \
    P(HEAD_SHAKE,   "head shake",                 "CONFIG_HEAD_SHAKE", "OFF", "Head shake") \
    P(COPILOT,      "co-pilot callouts",          "CONFIG_COPILOT_CALLOUTS", "0", "The co-pilot's voice") \
    P(TABLETS,      "flyPad and ground services", NULL, NULL, NULL) \
    P(TAXI_CAMERA,  "taxi camera",                "CONFIG_TAXI_CAMERA", "0", "The taxi camera") \
    P(TERRAIN,      "terrain picture",            NULL, NULL, NULL) \
    P(SCREENS,      "screens",                    NULL, NULL, NULL) \
    P(FLIGHT_REPORT,"flight report",              NULL, NULL, NULL) \
    P(WINDOWS,      "window glass and heat",      NULL, NULL, NULL) \
    P(SITUATIONS,   "situations",                 NULL, NULL, NULL) \
    P(CHECK,        "aircraft check",             NULL, NULL, NULL) \
    P(FRAME_TEST,   "frame rate test",            NULL, NULL, NULL) \
    P(MESSAGES,     "X-Plane's messages",         NULL, NULL, NULL) \
    P(STOP,         "stop",                       NULL, NULL, NULL) \
    P(DRAWING,      "drawing",                    NULL, NULL, NULL)

#define CRASH_NUMBER(number, name, key, off, title) PART_##number,
enum { CRASH_PARTS(CRASH_NUMBER) CRASH_PART_COUNT };
#undef CRASH_NUMBER
_Static_assert((int)CRASH_PART_COUNT <= (int)CM_PARTS, "room for every part");
#define CRASH_NAME(number, name, key, off, title) name,
static const char *const crash_names[CRASH_PART_COUNT] = { CRASH_PARTS(CRASH_NAME) };
#undef CRASH_NAME
#define CRASH_SWITCH(number, name, key, off, title) {key, off, title},
static const struct { const char *key, *off, *title; } crash_switch[CRASH_PART_COUNT] = { CRASH_PARTS(CRASH_SWITCH) };
#undef CRASH_SWITCH

static struct { CrashMemoryLast last; char news[200]; float wait; } crash;

/* first of all in XPluginStart */
static void crash_start(const char *version)
{
    char path[1200], root[1024] = "";
    size_t n;
    XPLMEnableFeature("XPLM_USE_NATIVE_PATHS", 1);      /* before the first path: without it a Mac gets one with colons (XPLMPlugin.h) */
    XPLMGetSystemPath(root);
    n = strlen(root);
    snprintf(path, sizeof path, "%s%sOutput/A380X-XP12_session.bin", root, n && root[n - 1] != '/' && root[n - 1] != '\\' ? "/" : "");
    memset(&crash, 0, sizeof crash);
    crash.last = cm_begin(path, version, crash_names, CRASH_PART_COUNT);
}
/* once the flyPad's settings can be read and saved, before the parts start */
static void crash_judge(void)
{
    const CrashMemoryLast *l = &crash.last;
    char line[400];
    int i;
    if (l->end != CM_OURS && l->end != CM_NOT_OURS) return;
    if (l->end == CM_NOT_OURS) {
        snprintf(line, sizeof line, "A380X: X-Plane stopped unexpectedly last time after %.0f minutes. None of this plugin's parts was at work then "
                 "(a screen that is drawn and a switch that is pressed are not watched).\n", l->seconds / 60.0f);
        XPLMDebugString(line);
        return;
    }
    for (i = 0; i < CRASH_PART_COUNT && strcmp(crash_names[i], l->part); ++i) { }      /* by name: another version counts differently */
    snprintf(line, sizeof line, "A380X: X-Plane stopped unexpectedly last time after %.0f minutes while this part was at work: %s (version %s). "
             "Please send us Log.txt of that flight and X-Plane's crash report.\n", l->seconds / 60.0f, l->part, l->version);
    XPLMDebugString(line);
    if (i == CRASH_PART_COUNT || !crash_switch[i].key || !strcmp(a380x_efb_setting(crash_switch[i].key, ""), crash_switch[i].off)) return;
    if (!a380x_efb_set_setting(crash_switch[i].key, crash_switch[i].off)) { XPLMDebugString("A380X: its switch could not be saved.\n"); return; }
    snprintf(crash.news, sizeof crash.news, "%s is off now: X-Plane stopped last time while it was at work. Settings, %s", crash_switch[i].title,
             i == PART_COPILOT ? "Realism" : "X-Plane Options");
    snprintf(line, sizeof line, "A380X: %s was switched off for this reason. It can be switched on again on the flyPad.\n", l->part);
    XPLMDebugString(line);
}
/* every frame: how long the session has run, and the news as soon as a tablet has been lit for some seconds */
static void crash_update(float dt)
{
    if (dt > 0.0f && dt < 5.0f) cm_page->seconds += dt;
    if (!crash.news[0]) return;
    crash.wait = a380x_efb_shown() ? crash.wait + (dt > 0.0f && dt < 0.5f ? dt : 0.0f) : 0.0f;
    if (crash.wait < 8.0f) return;
    a380x_efb_tell(A380X_EFB_NOTICE, crash.news);
    crash.news[0] = 0;
}
static void crash_stop(void) { cm_end(); }       /* last of all in XPluginStop, and wherever the start gives up */
#endif
