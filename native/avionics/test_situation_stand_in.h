/* SPDX-License-Identifier: GPL-3.0-or-later
 * test_situation_stand_in.h: the situations for the tests of the tablet (test_efb_adapter.c) and of the ISCS window
 * (test_efb_render.c), which have no aircraft. What the pilot sees and presses is the real code (a380x_situation_ui.inc), the
 * folder and its files are real; but a saved file has only its header, and a load takes 2 s and changes nothing. */
#include <stdatomic.h>
#include <time.h>
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"                     /* each of the two tests uses one half of it */
#undef SIT_TYPES_ONLY                                                  /* a380x_efb.c had enough with the types */
#include "a380x_situation_disk.h"
#include "a380x_situation_load.h"
#include "a380x_situation.h"

enum { SIT_COMMANDS = 4 };
static struct {
    atomic_int done;
    struct { char folder[1100]; } job;
    SitEntry entry[SIT_LIST_MAX];
    XPLMCommandRef command[SIT_COMMANDS];
    int runs, entries, files, want_list, wish, minutes, saved, cockpit;      /* saved: files written; cockpit: of the last load */
    unsigned rev, seen[2], minutes_rev;
    char status[300], later[SIT_NAME_ROOM], loading[SIT_NAME_ROOM];
    double wish_s, left;                                               /* left: of the load */
} sit;
static void sit_log(const char *text) { (void)text; }
static void sit_status(const char *text) { snprintf(sit.status, sizeof sit.status, "%s", text); a380x_efb_touch(); }
static void sit_say(A380XEfbTell kind, const char *text) { sit_status(text); a380x_efb_tell(kind, sit.status); }
static int sit_loading(void) { return sit.left > 0.0; }
static void sit_forget(void) {}
static const char *sit_read_file(const char *name) { return sit_exists(sit.job.folder, name) ? NULL : "the file is damaged"; }
static int sit_minutes(void)
{
    if (sit.minutes_rev != a380x_efb_settings_revision() + 1) {
        sit.minutes = atoi(a380x_efb_setting("CONFIG_XP_SITUATION_MINUTES", "5"));
        sit.minutes_rev = a380x_efb_settings_revision() + 1;
    }
    return sit.minutes;
}
static void sit_name_now(char *out, size_t size) { snprintf(out, size, "EGLL-OMDB FL330 24DEC 12%02d", sit.saved); }
static const char *sit_open(const char *name, int cockpit)
{
    char text[200];
    sit.cockpit = cockpit; sit.left = 2.0;
    snprintf(sit.loading, sizeof sit.loading, "%s", name);
    snprintf(text, sizeof text, "Loading %s: %s", name, cockpit ? "the systems come up" : "waiting for the scenery");
    sit_status(text);
    return NULL;
}
static void sit_test_list(void)
{
    SitEntry *all;
    const int n = sit_disk_list(sit.job.folder, &all);
    sit.entries = n ? sit_list(all, n, sit.entry) : 0;
    sit.files = n; ++sit.rev; sit.want_list = 0;
    free(all);
    a380x_efb_touch();
}
static int sit_test_file(const char *name, long long saved, const char *flight)
{
    char head[400], path[SIT_PATH_ROOM];
    SitBuf b = {0};
    int ok;
    snprintf(head, sizeof head, "name=%s\nserial=%d\nsaved=%lld\n%s", name, ++sit.saved, saved, flight);
    sit_file_begin(&b, head, 0);
    sit_file_end(&b);
    ok = !b.bad && sit_path(sit.job.folder, name, SIT_END, path) && sit_disk_write(path, b.p, b.n);
    free(b.p);
    return ok;
}
static const char *sit_save(const char *name, int turn, int automatic, int now)
{
    char text[160];
    (void)turn; (void)automatic; (void)now;
    if (!sit_test_file(name, 1798113600 + 60 * sit.saved, "from=EGLL\nto=OMDB\nground=0\nalt_ft=33012\nstd=1\n"))
        return "The disk is full or the folder cannot be written";
    sit_test_list();
    snprintf(text, sizeof text, "Saved: %s", name);
    sit_say(A380X_EFB_STATUS, text);
    return NULL;
}
#include "a380x_situation_ui.inc"
static void sit_test_begins(const char *folder, int tablet)   /* folder: an existing one; nine files, the newest last */
{
    static const struct { const char *name, *flight; } files[] = {
        {"Old one", "from=KJFK\nto=LFPG\nground=1\nalt_ft=20\n"}, {"Gate B12", "from=OMDB\nto=EGLL\nground=1\nalt_ft=62\n"},
        {"Approach 30R", "from=EGLL\nto=OMDB\nground=0\nalt_ft=3412\n"}, {"EGLL-OMDB FL330 23DEC 2135", "from=EGLL\nto=OMDB\nground=0\nalt_ft=33012\nstd=1\n"},
        {"AUTOSAVE GROUND", "from=EGLL\nto=OMDB\nground=1\nalt_ft=80\n"}, {"LAST FLIGHT", "from=EGLL\nto=OMDB\nground=1\nalt_ft=62\n"},
        {"BEFORE LOADING", "ground=0\nalt_ft=12480\n"}, {"AUTOSAVE 1", "from=EGLL\nto=OMDB\nground=0\nalt_ft=29000\nstd=1\n"},
        {"AUTOSAVE 2", "from=EGLL\nto=OMDB\nground=0\nalt_ft=33012\nstd=1\n"}};
    int i;
    snprintf(sit.job.folder, sizeof sit.job.folder, "%s/A380X situations", folder);
    sit_mkdir(sit.job.folder);
    for (i = 0; i < ARRAY_LEN(files); ++i) sit_test_file(files[i].name, 1798061738 + 300 * i, files[i].flight);
    sit_test_list();
    if (tablet) sit_ui_init();
}
static void sit_test_frame(double dt)
{
    char text[200];
    if (sit.want_list) sit_test_list();
    if (sit.wish && sit.rev) sit_ask_wish();
    if (sit.left <= 0.0 || (sit.left -= dt) > 0.0) return;
    snprintf(text, sizeof text, "%s: %s", sit.cockpit ? "Cockpit loaded" : "Loaded", sit.loading);
    sit_say(A380X_EFB_NOTICE, text);
}
#pragma GCC diagnostic pop
