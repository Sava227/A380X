/* SPDX-License-Identifier: GPL-3.0-or-later
 * What the plugin makes of a session that ended badly (a380x_crash_parts.inc). Argument 1 is an empty folder: it is X-Plane's here. */
#include <sys/stat.h>
#include <sys/wait.h>
#include <signal.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "a380x_efb.h"

static int bad, checks, told, shown, unsaved;
#define CHECK(x) do { ++checks; if (!(x)) { ++bad; printf("line %d: %s\n", __LINE__, #x); } } while (0)
static char root[900], log_text[4000], told_text[300], key[2][40], value[2][16];
/* As XPLMPlugin.h says: a path with colons until the plugin asks for native ones. */
static int native_paths;
static void XPLMEnableFeature(const char *name, int on) { if (!strcmp(name, "XPLM_USE_NATIVE_PATHS")) native_paths = on; }
static void XPLMGetSystemPath(char *out)
{
    snprintf(out, 1000, "%s%s", native_paths ? "" : "Macintosh HD", root);
    for (; *out && !native_paths; ++out) if (*out == '/') *out = ':';
}
static void XPLMDebugString(const char *s) { strncat(log_text, s, sizeof log_text - strlen(log_text) - 1); }
const char *a380x_efb_setting(const char *k, const char *fallback)
{ for (int i = 0; i < 2; ++i) if (!strcmp(key[i], k)) return value[i]; return fallback; }
int a380x_efb_set_setting(const char *k, const char *v)
{
    int i = !strcmp(key[0], k) || !key[0][0] ? 0 : 1;
    if (unsaved) return 0;
    snprintf(key[i], sizeof key[i], "%s", k); snprintf(value[i], sizeof value[i], "%s", v);
    return 1;
}
int a380x_efb_shown(void) { return shown; }
void a380x_efb_tell(A380XEfbTell kind, const char *text) { CHECK(kind == A380X_EFB_NOTICE); ++told; snprintf(told_text, sizeof told_text, "%s", text); }
#include "a380x_crash_parts.inc"

static void session(int part, int how)       /* 0 ends as it should, else by this signal, after ten minutes */
{
    int status; pid_t child = fork();
    if (!child) {
        crash_start("2026-12-24"); for (int i = 0; i < 6000; ++i) crash_update(0.1f);
        if (part >= 0) CM_PART(part, how ? (void)kill(getpid(), how) : (void)0); else if (how) kill(getpid(), how);
        crash_stop(); _exit(0);
    }
    waitpid(child, &status, 0); CHECK(how ? WIFSIGNALED(status) : WIFEXITED(status));
}
static void next(void) { told = 0; log_text[0] = told_text[0] = 0; crash_start("2026-12-25"); crash_judge(); }
static void seconds(double s) { while (s > 0) { crash_update(0.05f); s -= 0.05; } }

int main(int argc, char **argv)
{
    unsigned i; char folder[1000];
    if (argc < 2) return 2;
    snprintf(root, sizeof root, "%s/", argv[1]); snprintf(folder, sizeof folder, "%sOutput", root); mkdir(folder, 0755);
    for (i = 0; i < CRASH_PART_COUNT; ++i) CHECK(strlen(crash_names[i]) < CM_NAME && !crash_switch[i].key == !crash_switch[i].title && !crash_switch[i].key == !crash_switch[i].off);
    next(); seconds(20); CHECK(!log_text[0] && !told); crash_stop();                                    /* the first start of all */
    session(PART_TAXI_CAMERA, 0); next(); shown = 1; seconds(20); CHECK(!log_text[0] && !told && !key[0][0]); crash_stop();
    /* X-Plane or another add-on: said in the log, nothing is switched off */
    session(-1, SIGTERM); next(); seconds(20); CHECK(strstr(log_text, "None of this plugin's parts") && strstr(log_text, "after 10 minutes") && !told && !key[0][0]); crash_stop();
    /* a part that the aircraft needs: named, not switched off */
    session(PART_FMS, SIGTERM); next(); seconds(20); CHECK(strstr(log_text, "flight management (version 2026-12-24)") && !told && !key[0][0]); crash_stop();
    /* the heat of the windows works on when their glass is off, so that switch is no help and nothing is promised */
    session(PART_WINDOWS, SIGTERM); next(); seconds(20); CHECK(strstr(log_text, "window glass and heat (version") && !told && !key[0][0]); crash_stop();
    /* an optional part: off, and said once as soon as somebody can read it */
    shown = 0; session(PART_TAXI_CAMERA, SIGKILL); next(); CHECK(!strcmp(a380x_efb_setting("CONFIG_TAXI_CAMERA", ""), "0") && strstr(log_text, "taxi camera was switched off"));
    seconds(30); CHECK(!told); shown = 1; seconds(5); CHECK(!told); shown = 0; seconds(1); shown = 1; seconds(7); CHECK(!told); seconds(2); CHECK(told == 1 && strstr(told_text, "The taxi camera is off now")); seconds(60); CHECK(told == 1);
    crash_stop();
    next(); seconds(20); CHECK(!told && !log_text[0]); crash_stop();                                    /* not again at the start after that */
    /* it was off already (the crash came all the same), or the switch cannot be saved */
    session(PART_TAXI_CAMERA, SIGTERM); next(); seconds(20); CHECK(!told && strstr(log_text, "taxi camera (version") && !strstr(log_text, "switched off")); crash_stop();
    unsaved = 1; session(PART_HEAD_SHAKE, SIGTERM); next(); seconds(20); CHECK(!told && strstr(log_text, "could not be saved")); crash_stop(); unsaved = 0;
    session(PART_HEAD_SHAKE, SIGTERM); next(); seconds(20); CHECK(told == 1 && !strcmp(a380x_efb_setting("CONFIG_HEAD_SHAKE", ""), "OFF")); crash_stop();
    /* its switch is on another page */
    session(PART_COPILOT, SIGTERM); next(); seconds(20); CHECK(told == 1 && !strcmp(told_text + strlen(told_text) - 9, ", Realism") && !strcmp(a380x_efb_setting("CONFIG_COPILOT_CALLOUTS", ""), "0")); crash_stop();
    /* no folder to write in: everything works without the memory */
    snprintf(root, sizeof root, "%s/nowhere/", argv[1]); next(); CM_PART(PART_FMS, seconds(20)); CHECK(!log_text[0] && !told); crash_stop();
    printf("crash memory of the plugin: %d checks, %d failed\n", checks, bad);
    return bad != 0;
}
