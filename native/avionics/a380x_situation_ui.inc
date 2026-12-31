/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_situation_ui.inc: what the pilot has of the situations: the tablet's page (frame.sit, post('sit ...')), the ISCS
 * window with its menu (a380x_situation.h), commands for keys. Included by a380x_situation.inc. */
static const char *const sit_wrong_name = "A name has letters, digits, spaces, - and _ only";

static void sit_ask_save(const char *typed)   /* NULL or empty: a name made from the flight */
{
    char name[SIT_NAME_ROOM];
    const char *why = NULL;
    if (!typed || !*typed) sit_name_now(name, sizeof name);
    else if (!sit_name(typed, name, sizeof name)) why = sit_wrong_name;
    else if (sit_automatic(name)) why = "The automatic files have that name. Please choose another one";
    sit.later[0] = 0;
    if (!why && sit.runs && !atomic_load(&sit.done)) { memcpy(sit.later, name, sizeof name); return; }   /* right after the file that is on its way */
    if (!why) why = sit_save(name, SIT_TURN_NONE, 0, 0);
    if (why) sit_say(A380X_EFB_REFUSAL, why);
}
static void sit_ask_load(int index, int cockpit)
{
    char name[SIT_NAME_ROOM];
    const char *why = "That situation is not there any more";
    if (index >= 0 && index < sit.entries) {
        memcpy(name, sit.entry[index].name, sizeof name);               /* the way back changes the list */
        why = sit_open(name, cockpit);
    }
    if (why) sit_say(A380X_EFB_REFUSAL, why);
}
static int sit_last(void)   /* the newest automatic file: where the last flight was */
{
    int i;
    for (i = 0; i < sit.entries; ++i) if (sit_automatic(sit.entry[i].name) == 1) return i;
    return -1;
}
static int sit_early(int wish)   /* right after the start, or with a disk that wakes up: the key is answered when the folder has been read */
{
    if (sit.rev) return 0;
    sit.wish = wish; sit.wish_s = 0.0;
    sit_status("Reading the files");
    return 1;
}
static void sit_ask_continue(void)   /* the computer may have stopped while it wrote the newest one: then the one before */
{
    char text[200];
    const char *why;
    int i;
    if (sit_loading()) { sit_say(A380X_EFB_REFUSAL, "A situation is being loaded"); return; }
    if (sit_early(1)) return;
    for (i = 0; i < sit.entries; ++i) if (sit_automatic(sit.entry[i].name) == 1) {
        why = sit_read_file(sit.entry[i].name);
        sit_forget();
        if (!why) { sit_ask_load(i, 0); return; }
        snprintf(text, sizeof text, "%s: %s", sit.entry[i].name, why);
        sit_log(text);
    }
    sit_say(A380X_EFB_REFUSAL, "There is no flight to continue");
}
static void sit_ask_saved(void)      /* the newest file of the pilot's own */
{
    int i;
    if (sit_early(2)) return;
    for (i = 0; i < sit.entries && sit_automatic(sit.entry[i].name); ++i) ;
    if (i < sit.entries) sit_ask_load(i, 0); else sit_say(A380X_EFB_REFUSAL, "You have not saved a flight yet");
}
static void sit_ask_wish(void)
{
    const int wish = sit.wish;
    sit.wish = 0;
    if (!sit.rev) sit_say(A380X_EFB_REFUSAL, "The disk does not answer. Nothing was loaded");
    else if (wish == 1) sit_ask_continue(); else sit_ask_saved();
}
static void sit_ask_delete(int index)
{
    char path[SIT_PATH_ROOM], text[160];
    int ok;
    if (index < 0 || index >= sit.entries) return;
    ok = sit_path(sit.job.folder, sit.entry[index].name, SIT_END, path) && sit_remove(path);
    snprintf(text, sizeof text, ok ? "Deleted: %s" : "Cannot be deleted: %s", sit.entry[index].name);
    if (ok) { sit_status(text); sit_log(text); } else sit_say(A380X_EFB_REFUSAL, text);
    sit.want_list = 1;
}
static void sit_every(int minutes)
{
    char text[60];
    snprintf(text, sizeof text, "%d", minutes < 0 ? 0 : minutes > 20 ? 20 : minutes);
    a380x_efb_set_setting("CONFIG_XP_SITUATION_MINUTES", text);
    sit.minutes_rev = 0;                                                 /* read back: the pilot is told what is set now */
    if (sit_minutes() == 1) snprintf(text, sizeof text, "The flight is saved every minute");
    else if (sit_minutes()) snprintf(text, sizeof text, "The flight is saved every %d minutes", sit_minutes());
    else snprintf(text, sizeof text, "Automatic saving is off");
    sit_say(A380X_EFB_STATUS, text);
}

/* ---- the tablet: a file is named by a number made from its name, so a new automatic file does not disturb the choice ---- */
static uint32_t sit_id(const SitEntry *e) { return sit_crc((const unsigned char *)e->name, strlen(e->name)); }
static void sit_json(A380XEfbJson *j, int tablet)
{
    const int last = sit_last();
    char t[16];
    int i;
    a380x_efbj_int(j, "rev", (long)sit.rev);
    a380x_efbj_bool(j, "loading", sit_loading());
    a380x_efbj_int(j, "minutes", sit_minutes());
    a380x_efbj_int(j, "files", sit.files);
    a380x_efbj_string(j, "last", last < 0 ? "" : sit.entry[last].name);
    a380x_efbj_string(j, "text", sit.status);
    if (sit.seen[tablet & 1] == sit.rev) return;                         /* the list only until the page says that it has it */
    a380x_efbj_array(j, "list");
    for (i = 0; i < sit.entries; ++i) {
        const SitEntry *e = &sit.entry[i];
        a380x_efbj_object(j, NULL);
        snprintf(t, sizeof t, "%08x", sit_id(e)); a380x_efbj_string(j, "id", t);
        a380x_efbj_string(j, "name", e->name);
        a380x_efbj_string(j, "from", e->from); a380x_efbj_string(j, "to", e->to);
        sit_where(e, t, sizeof t); a380x_efbj_string(j, "where", t);
        sit_when(e->saved, t, sizeof t); a380x_efbj_string(j, "when", t);
        a380x_efbj_bool(j, "auto", sit_automatic(e->name) != 0);
        a380x_efbj_end(j, '}');
    }
    a380x_efbj_end(j, ']');
}
static int sit_action(int tablet, const A380XEfbAction *a)
{
    const char *v = a->argc ? a->arg[0] : "", *of = a->argc > 1 ? a->arg[1] : "";
    int i;
    if (!strcmp(v, "save")) sit_ask_save(of);
    else if (!strcmp(v, "continue")) sit_ask_continue();
    else if (a->argc != 2) return 0;
    else if (!strcmp(v, "rev")) sit.seen[tablet & 1] = (unsigned)strtoul(of, NULL, 10);
    else if (!strcmp(v, "every")) sit_every(atoi(of));
    else if (!strcmp(v, "load") || !strcmp(v, "cockpit") || !strcmp(v, "delete")) {
        for (i = 0; i < sit.entries && sit_id(&sit.entry[i]) != strtoul(of, NULL, 16); ++i) ;
        if (!strcmp(v, "delete")) sit_ask_delete(i); else sit_ask_load(i, !strcmp(v, "cockpit"));
    } else return 0;
    return 1;
}
static const A380XEfbPart sit_part = {"sit", sit_json, sit_action};

/* ---- keys ---- */
static const struct { const char *name, *text; } sit_commands[SIT_COMMANDS] = {
    {"a380x/xp12/situation/save", "A380 situation: save this flight now"},
    {"a380x/xp12/situation/load_last", "A380 situation: continue the last flight"},
    {"a380x/xp12/situation/load_saved", "A380 situation: load the flight you saved last"},
    {"a380x/xp12/situation/autosave_toggle", "A380 situation: automatic saving on or off"}
};
static int sit_command(XPLMCommandRef ref, XPLMCommandPhase phase, void *refcon)
{
    (void)ref;
    if (phase != xplm_CommandBegin) return 0;
    switch ((int)(intptr_t)refcon) {
    case 0: sit_ask_save(NULL); break;
    case 1: sit_ask_continue(); break;
    case 2: sit_ask_saved(); break;
    default: sit_every(sit_minutes() ? 0 : 5);
    }
    return 0;
}
static void sit_ui_init(void)
{
    int i;
    for (i = 0; i < SIT_COMMANDS; ++i) {
        sit.command[i] = XPLMCreateCommand(sit_commands[i].name, sit_commands[i].text);
        if (sit.command[i]) XPLMRegisterCommandHandler(sit.command[i], sit_command, 1, (void *)(intptr_t)i);
    }
    if (!a380x_efb_add_part(&sit_part)) sit_log("no place on the tablet, the ISCS window has the page");
}
static void sit_ui_stop(void)
{
    int i;
    for (i = 0; i < SIT_COMMANDS; ++i)
        if (sit.command[i]) XPLMUnregisterCommandHandler(sit.command[i], sit_command, 1, (void *)(intptr_t)i);
}

/* ---- the ISCS window, in another translation unit ---- */
int a380x_situation_line(int i, A380XSituationLine *o)
{
    const SitEntry *e;
    if (i < 0 || i >= sit.entries) return 0;
    e = &sit.entry[i];
    o->name = e->name; o->from = e->from; o->to = e->to;
    o->automatic = sit_automatic(e->name) != 0;
    sit_where(e, o->where, sizeof o->where);
    sit_when(e->saved, o->when, sizeof o->when);
    return 1;
}
unsigned a380x_situation_revision(void) { return sit.rev; }
const char *a380x_situation_text(void) { return sit.status; }
int a380x_situation_working(void) { return sit_loading(); }
int a380x_situation_last(void) { return sit_last(); }
int a380x_situation_minutes(void) { return sit_minutes(); }
void a380x_situation_every(int minutes) { sit_every(minutes); }
void a380x_situation_save(const char *name) { sit_ask_save(name); }
void a380x_situation_load(int i, int cockpit_only) { sit_ask_load(i, cockpit_only); }
void a380x_situation_continue(void) { sit_ask_continue(); }
void a380x_situation_delete(int i) { sit_ask_delete(i); }
