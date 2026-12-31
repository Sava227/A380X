/* SPDX-License-Identifier: GPL-3.0-or-later
 * The plugin as it was built, in the make-believe X-Plane: X-Plane loads the aircraft for the start of a saved flight, stops the
 * plugin that waits for the start to return, takes it out of the memory and loads it again. The load must go on in the plugin
 * that comes after it (a380x_situation_disk.h, sit_library_hold), and nobody may return into memory that is gone.
 * For the plugin this file is X-Plane: build.py gives it the name of XPLM.framework; with SITUATION_HOST it is the program.
 * test_situation_restart <the plugin> <empty folder> <test_data/navdata> */
#ifdef SITUATION_HOST
int situation_restart(int argc, char **argv);
int main(int argc, char **argv) { return situation_restart(argc, argv); }
#else
#include "test_situation_world.h"
#include <dlfcn.h>

static const char *library;
static int bad, in_start, gone_for;           /* in_start: the library was still there when X-Plane had taken it out; gone_for: frames without it */
#define CHECK(x, ...) do { if (!(x)) { ++bad; printf("line %d: %s: ", __LINE__, #x); printf(__VA_ARGS__); puts(""); fflush(stdout); } } while (0)
static struct {
    void *lib;
    int (*start)(char *, char *, char *), (*enable)(void);
    void (*stop)(void), (*disable)(void), (*message)(XPLMPluginID, int, void *);
} p;
static void of(const char *name, void *to_)
{
    void *f = dlsym(p.lib, name);
    if (!f) { printf("%s is not in the plugin\n", name); exit(2); }
    memcpy(to_, &f, sizeof f);
}
static void plugin_starts(void)
{
    char a[256], b[256], c[256];
    p.lib = dlopen(library, RTLD_NOW | RTLD_LOCAL);
    if (!p.lib) { printf("%s\n", dlerror()); exit(2); }
    of("XPluginStart", &p.start); of("XPluginStop", &p.stop); of("XPluginEnable", &p.enable); of("XPluginDisable", &p.disable);
    of("XPluginReceiveMessage", &p.message);
    CHECK(p.start(a, b, c) && p.enable(), "the plugin does not start");
    p.message(XPLM_PLUGIN_XPLANE, XPLM_MSG_PLANE_LOADED, NULL);
}
static void plugin_ends(void) { p.disable(); p.stop(); dlclose(p.lib); memset(&p, 0, sizeof p); }
static int in_memory(void) { void *l = dlopen(library, RTLD_NOW | RTLD_NOLOAD); if (l) dlclose(l); return l != NULL; }
static void tell_all(int number, void *param) { if (p.lib) p.message(XPLM_PLUGIN_XPLANE, number, param); }
static void load_again(void)
{
    plugin_ends();
    in_start = in_memory();
    if (!gone_for) plugin_starts();
}
static int said(const char *text, int max)   /* frames until the log says it; -1: it never does */
{
    int i;
    for (i = 0; i < max && !strstr(xp_log, text); ++i) {
        if (gone_for && !p.lib && !--gone_for) plugin_starts();
        frame(0.05);
        usleep(200);                          /* the files are written by a thread */
    }
    return i < max ? i : -1;
}
int situation_restart(int argc, char **argv)
{
    static const char *const knob = "a380x/xp12/elec/pb/galley";      /* a switch that also works in a dark cockpit */
    static const char *const how[] = {"the plugin stays", "loaded again from inside the start", "loaded again after the start",
        "stopped inside the start, loaded again later"};
    double was;
    int k, i;
    if (argc < 4) { puts("test_situation_restart <the plugin> <empty folder> <test_data/navdata>"); return 2; }
    library = argv[1];
    xp_there[XP_AUTOPILOT] = 0;
    world_begins(argv[2], argv[3], NULL);
    plugin_starts();
    for (i = 0; i < 40; ++i) frame(0.05);
    press("a380x/xp12/elec/galley_off"); frame(0.05);
    was = g(knob, 0);
    press("a380x/xp12/situation/save");
    CHECK(said("SITUATION: Saved: ", 2000) >= 0, "nothing saved");
    for (k = 0; k < 4 && !bad; ++k) {
        printf("%s\n", how[k]); fflush(stdout);
        press("a380x/xp12/elec/galley_on"); frame(0.05);
        CHECK(g(knob, 0) != was, "the switch does not move");
        xp_log[0] = 0; xp_log_n = 0; starts = 0; in_start = -1;
        w.again = k == 3 ? 1 : k; gone_for = k == 3 ? 60 : 0;
        press("a380x/xp12/situation/load_saved");
        CHECK(said("SITUATION: Loaded: ", 4000) >= 0, "not loaded: %s", xp_log);
        w.again = 0;
        frame(0.05);
        CHECK(starts == 1 && in_start == (k == 0 ? -1 : k != 2), "%d starts, in the memory %d", starts, in_start);
        CHECK(g(knob, 0) == was, "the switch is not where it was");
        CHECK((k == 0) == !strstr(xp_log, "X-Plane has loaded the aircraft again, going on"), "%s", xp_log);
        plugin_ends();
        CHECK(!in_memory(), "the library is still held after the load");
        plugin_starts(); for (i = 0; i < 40; ++i) frame(0.05);
    }
    plugin_ends();
    if (!bad) puts("situations with the built plugin: the load goes on when the start stops it and takes it out of the memory");
    return bad != 0;
}
#endif
