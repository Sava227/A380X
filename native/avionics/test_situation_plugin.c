/* SPDX-License-Identifier: GPL-3.0-or-later
 * Situations with the whole plugin (docs/SITUATIONS.md): A380XAvionics with all its systems and A380XAFS run in a make-believe
 * X-Plane (test_situation_xplane.h) with a round earth, a flight model of the simplest kind and XPLMInitFlight.
 * The main proof: a flight that is saved in the cruise, in a cockpit where hundreds of keys were pressed by chance, and loaded in
 * a new session at a cold gate goes on like the flight that was never interrupted. All saved variables of both plugins and all
 * saved values of X-Plane are compared 10 s later. Then everything that can go wrong, in order and by chance, with every sound.
 * Every session is a process of its own, as with X-Plane; a branch is a copy of a running session.
 * test_situation_plugin <empty folder> <test_data/navdata> [DataRefs.txt of X-Plane, or - [first cockpit, last cockpit]] */
#include "test_situation_world.h"
#include <errno.h>
#include <pthread.h>
static int no_threads;                                      /* a computer that gives the plugin no thread */
#define pthread_create(t, a, f, p) (no_threads ? EAGAIN : pthread_create(t, a, f, p))
#include "a380x_avionics.c"
#include <dlfcn.h>
#include <mach/mach_time.h>
#include <sys/wait.h>

static int bad, hush;                                       /* hush: count, but say nothing */
static const char *folder, *navdata, *datarefs, *scene = "";
static int from = -1, till;                                 /* cockpits asked for by number */
#define CHECK(x, ...) do { if (!(x)) { ++bad; \
        if (!hush) { printf("%s, line %d: %s: ", scene, __LINE__, #x); printf(__VA_ARGS__); puts(""); fflush(stdout); } } } while (0)
int curl_global_init(long flags);
int curl_global_init(long flags) { (void)flags; return 0; }   /* no network here, and macOS's part of it does not survive a fork */
int afs_XPluginStart(char *name, char *signature, char *text);
int afs_XPluginEnable(void);
void afs_XPluginDisable(void);
void afs_XPluginStop(void);
void afs_XPluginReceiveMessage(XPLMPluginID from, int message, void *param);

/* ---- the loudspeakers: every sound that the plugin starts ---- */
static char heard[64][40];
static double heard_at[64];
static int heards, in_load, ear_open;                       /* in_load: so many of them during the load */
static const char *sound_name(const void *data)
{
    int i;
    for (i = 0; i < AUR_COUNT; ++i) if (aur.sample[i].data == data) return aural_files[i].file;
    if (data == thr.click.data) return "a thrust lever";
    if (data == spb.click.data) return "the speed brake lever";
    for (i = 0; i < ES_COUNT; ++i) if (elec_samples[i].data == data) return elec_sample_files[i];
    if (data == glare_tone) return "the glareshield";
    for (i = 0; i < fbs.pack.nclip; ++i)
        if (fbs.clip[i].data == data) {   /* our own set, without the number of the take: chance picks it */
            static char name[40];
            snprintf(name, sizeof name, "%s", fbs.pack.clip[i].file);
            for (char *p = name; *p; ++p) if (*p == '_' && p[1] >= '0' && p[1] <= '9') { *p = 0; break; }
            return name;
        }
    return "another sound";
}
FMOD_CHANNEL *XPLMPlayPCMOnBus(void *data, uint32_t bytes, FMOD_SOUND_FORMAT form, int rate, int channels, int loop, XPLMAudioBus bus, XPLMPCMComplete_f done, void *ref)
{
    (void)bytes; (void)form; (void)rate; (void)channels; (void)loop; (void)bus; (void)done; (void)ref;
    if (!ear_open || heards == 63) return (FMOD_CHANNEL *)(void *)heard[63];
    heard_at[heards] = xp_elapsed; snprintf(heard[heards], sizeof heard[0], "%s", sound_name(data));
    return (FMOD_CHANNEL *)(void *)heard[heards++];
}
FMOD_RESULT XPLMStopAudio(FMOD_CHANNEL *channel)               /* X-Plane begins a sound with the next frame: stopped before that it is never heard */
{
    const int i = (int)(((char (*)[40])(void *)channel) - heard);
    if (ear_open && i == heards - 1 && heard_at[i] == xp_elapsed) memset(heard[--heards], 0, sizeof heard[0]);
    return FMOD_OK;
}
static void listen(void) { heards = 0; ear_open = 1; memset(heard, 0, sizeof heard); }

static struct { char name[96]; double value; } lvar[64];     /* FlyByWire's modules, when they are there */
static int lvars;
static double *lvar_of(const char *name)
{
    int i;
    for (i = 0; i < lvars && strcmp(lvar[i].name, name); ++i) ;
    if (i == lvars && lvars < 64) snprintf(lvar[lvars++].name, sizeof lvar[0].name, "%s", name);
    return &lvar[i < 64 ? i : 63].value;
}
static void message(XPLMPluginID to, int number, void *param)
{
    if (to != XP_FLYBYWIRE) return;
    if (number == A380X_WASM_MSG_LVAR_SET) { A380XWasmSet *q = (A380XWasmSet *)param; *lvar_of(q->name) = q->value; }
    if (number == A380X_WASM_MSG_LVAR_GET) {
        A380XWasmGet *q = (A380XWasmGet *)param;
        int i;
        for (i = 0; i < lvars && strcmp(lvar[i].name, q->name); ++i) ;
        q->found = i < lvars;
        if (q->found) q->value = lvar[i].value;
    }
}
static void tell_all(int number, void *param)
{
    XPluginReceiveMessage(XPLM_PLUGIN_XPLANE, number, param);
    if (xp_there[XP_AUTOPILOT]) { xp_plugin = XP_AUTOPILOT; afs_XPluginReceiveMessage(XPLM_PLUGIN_XPLANE, number, param); xp_plugin = XP_AVIONICS; }
}
static void load_again(void)   /* X-Plane loads the user's aircraft: its plugins stop and start */
{
    char a[256], b[256], c[256];
    xp_plugin = XP_AUTOPILOT; afs_XPluginDisable(); afs_XPluginStop(); xp_plugin = XP_AVIONICS;
    XPluginDisable(); XPluginStop();
    CHECK(XPluginStart(a, b, c), "not started again");
    xp_plugin = XP_AUTOPILOT; CHECK(afs_XPluginStart(a, b, c) && afs_XPluginEnable(), "not started again"); xp_plugin = XP_AVIONICS;
    CHECK(XPluginEnable(), "not enabled again");
    tell_all(XPLM_MSG_PLANE_LOADED, NULL);
}
static void x_plane(void)   /* a new process: X-Plane has started */
{
    char a[256], b[256], c[256];
    world_begins(folder, navdata, datarefs);
    xp_message = message; w.elevator_deg = A380X_LAW_ELEVATOR_DEG;
    CHECK(XPluginStart(a, b, c), "A380XAvionics does not start");
    if (xp_there[XP_AUTOPILOT]) {
        xp_plugin = XP_AUTOPILOT; CHECK(afs_XPluginStart(a, b, c) && afs_XPluginEnable(), "A380XAFS does not start");
        xp_plugin = XP_AVIONICS;
    }
    CHECK(XPluginEnable(), "not enabled");
    tell_all(XPLM_MSG_PLANE_LOADED, NULL);
}
static void x_plane_ends(void)
{
    if (xp_there[XP_AUTOPILOT]) { xp_plugin = XP_AUTOPILOT; afs_XPluginDisable(); xp_plugin = XP_AVIONICS; }
    XPluginDisable(); XPluginStop();
    if (xp_there[XP_AUTOPILOT]) { xp_plugin = XP_AUTOPILOT; afs_XPluginStop(); xp_plugin = XP_AVIONICS; }
}
static void wait_file(void)
{
    int i;
    for (i = 0; i < 20000 && sit.runs && !atomic_load(&sit.done); ++i) usleep(500);
    if (atomic_load(&sit.done)) sit_join();
}

/* ---- branches: copies of a session, four side by side, each with a folder of its own ---- */
static int kids;
static struct { pid_t p; char name[40]; } kid[4];
static void kid_ends(void)
{
    int status = 0, i;
    const pid_t p = wait(&status);
    if (p < 0) { puts("a session is lost"); exit(2); }
    --kids;
    for (i = 0; i < 3 && kid[i].p != p; ++i) ;
    if (WIFSIGNALED(status)) { ++bad; printf("%s ended with signal %d\n", kid[i].name, WTERMSIG(status)); }
    else bad += WEXITSTATUS(status);
    kid[i].p = 0;
}
static void branch(const char *name, void (*f)(int), int k)
{
    static char text[60];
    int i;
    fflush(stdout);
    while (kids >= 4) kid_ends();
    ++kids;
    for (i = 0; i < 3 && kid[i].p; ++i) ;
    snprintf(kid[i].name, sizeof kid[i].name, "%s %d", name, k);
    if ((kid[i].p = fork()) != 0) return;
    kids = bad = 0;
    snprintf(text, sizeof text, "%s %d", name, k); scene = text;
    memset(kid, 0, sizeof kid);
    f(k);
    while (kids) kid_ends();
    fflush(stdout);
    _exit(bad > 99 ? 99 : bad);
}
static void branches_end(void) { while (kids) kid_ends(); }
static void own_root(int k)   /* the files of this branch are its own; from the common folder: the flight number k */
{
    char from[1200], name[80], path[1200];
    snprintf(xp_root, sizeof xp_root, "%s/%s/", folder, scene);
    mkdir(xp_root, 0777);
    snprintf(path, sizeof path, "%s/custom", navdata); link_to(path, "Custom Data");
    snprintf(path, sizeof path, "%s/default", navdata); link_to(path, "Resources/default data");
    snprintf(sit.job.folder, sizeof sit.job.folder, "%sOutput", xp_root); mkdir(sit.job.folder, 0777);
    snprintf(sit.job.folder, sizeof sit.job.folder, "%sOutput/A380X situations", xp_root);
    if (k < 0) return;
    snprintf(name, sizeof name, "TEST %d.a380sit", k);
    snprintf(from, sizeof from, "%s/Output/A380X situations/%s", folder, name);
    snprintf(path, sizeof path, "Output/A380X situations/%s", name);
    link_to(from, path);
}
static int there(const char *name) { return sit_exists(sit.job.folder, name); }
static int note(void) { char path[SIT_PATH_ROOM]; struct stat st; snprintf(path, sizeof path, "%s/%s", sit.job.folder, SIT_NOTE_NAME); return !stat(path, &st); }
static int line_of(const char *name)
{
    int i;
    wait_file(); sit.want_list = 1; sit_update(0.0); wait_file();
    for (i = 0; i < sit.entries && strcmp(sit.entry[i].name, name); ++i) ;
    CHECK(i < sit.entries, "%s is not in the list", name);
    return i;
}
static void ask(int k, int cockpit) { char name[40]; snprintf(name, sizeof name, "TEST %d", k); sit_ask_load(line_of(name), cockpit); }
static void saves(int k)
{
    char name[40];
    snprintf(name, sizeof name, "TEST %d", k); wait_file(); sit_ask_save(name); wait_file();
    CHECK(strstr(sit.status, "Saved: ") && there(name), "%s", sit.status);
}
static void until(int phase)
{
    int i;
    for (i = 0; i < 4000 && sit.load.phase != phase; ++i) frame(0.05);
    CHECK(sit.load.phase == phase, "phase %d: %s", sit.load.phase, sit.status);
}
static void given_back(void)
{
    CHECK(!sit_loading() && !g("sim/operation/override/override_planepath", 0) && !g("sim/operation/override/override_pressurization", 0), "%s", sit.status);
    CHECK(!note() && !*lvar_of("A32NX_AIRCRAFT_PRESET_QUICK_MODE") && !hears, "%s", sit.status);
}
static int rat_was;   /* the ram air turbine was out when the flight was saved */
static int warning(void)   /* one that sounds until somebody stops it */
{
    int i;
    for (i = 0; i < AUR_COUNT && !aur.channel[AUR_LOOP_SLOT(i)]; ++i) ;
    return i < AUR_COUNT;
}
static void load_ends(void)   /* a flying aircraft stands still in the air to the last degree while the systems come up */
{
    int i;
    for (i = 0; i < 6000 && sit_loading(); ++i) {
        const int held = sit.load.phase == SIT_SETTLE && !sit.on_ground;
        frame(0.05);
        CHECK(!sit_loading() || !warning(), "a warning of the flight before sounds on");
        CHECK(rat_was || !a380x_eln_rat_out(&eln.st), "the ram air turbine came out after %d frames", i);
        if (!held || sit.load.phase != SIT_SETTLE) continue;
        CHECK(g("sim/operation/override/override_planepath", 0) && fabs(g(POS "latitude", 0) - sit.lat) < 1e-6 && fabs(g(POS "longitude", 0) - sit.lon) < 1e-6 &&
              fabs(g(POS "elevation", 0) - sit.elev) < 0.1 && fabs(g(POS "groundspeed", 0)) > 100, "moved: %.8g %.8g %.8g, to be %.8g %.8g %.8g",
              g(POS "latitude", 0), g(POS "longitude", 0), g(POS "elevation", 0), sit.lat, sit.lon, sit.elev);
        if (bad) return;
    }
    in_load = heards;
    for (i = 0; i < in_load; ++i) CHECK(strcmp(heard[i], "the glareshield"), "a chime while the systems come up");
    frame(0.05);
    given_back();
}

/* ---- what is compared: all saved variables, by the tables ----
 * The loaded flight is about 0.15 s further than the one that went on (the airspeed is waited for), and its clock a minute. So a number may be
 * whatever that one had between two moments 0.3 s apart. More is allowed only to these: */
static const struct { const char *name; double by; } later[] = {     /* without indexes; *: anything; the first one that fits counts */
    {"fmsa_fms.in.utc_seconds", 60}, {"clock_state.second", 60}, {"clock_state.minute", 60}, {"fmsa_fms.plans.created_utc_s", 60}, {"frpa.r.zulu", 60},
    {"frpa.r.t", 1e9}, {"g_afs.lnav.requested_t", 1e9}, {"g_afs.lnav.plan_serial", 1e9},                  /* counted from the start of the flight or of X-Plane */
    {"g_afs.lnav.requested", 1e10},                                  /* an order to the FMS that is on its way is given again after a load */
    /* made anew twice a second or less often */
    {"fmsa_fms.dest_pred.*", 1}, {"fmsa_fms.out.*", 1}, {"fmsa_fmgc.out.*", 10}, {"g_afs.ln.*", 0.1}, {"g_afs.vn.*", 10},
    {"*_s", 0.11}, {"*_t", 0.11}, {"fwsa_fws.sig.sup_since", 0.16},  /* seconds: a frame or two */
    /* degrees: the flight law and the autopilot are at work and nothing answers to the surfaces here. The bank follows the order of the autopilot
     * itself, so what they add up in ten seconds shows every frame by which something came later. */
    {"fctl.core.fly.d*", 1}, {"fctl.core.fly.p*", 1}, {"fctl.core.bank_ref", 1}, {"fctl.core.last_roll", 0.05}, {"g_afs.bank_*", 1}, {"g_afs.law.side_*", 1},
    {"g_afs.out.law_bank", 1}, {"g_afs.out.fd_roll", 1}, {"guidance.fd_roll*", 1}, {"g_afs.lnav.act_trk", 1}, {"*true_track_deg", 0.5},
    {"adirs.unit.heading_deg", 0.5},
    {"fctl.core.fly.*", 0.1}, {"fctl.core.*", 0.01}, {"g_afs.law.*", 0.02}, {"g_afs.*_cmd", 0.05}, {"g_afs.out.*", 0.05}, {"guidance.fd_*", 0.05},
    {"fwsa_fws.sig.in.pitch_trim_deg", 0.1},
    {"fmsa_fms.in.mfd_on_active_init_fuel_perf", 1},                 /* the page of a dark MFD comes back with its light */
    {"fmsa_fms.msgs.e.ctx", 0}, {"fwsa_fws.ecl.deferred_gens.*", 0}, {"fwsa_fws.ecl.abn.gen.*", 0},   /* pointers */
    {"fwsa_fws.ecl.normal_gen.*", 0}, {"fwsa_fws.ecl.lists", 0}, {"fwsa_fws.ecl.input", 0}
};
static int is_later(const char *path, double by)
{
    char t[300];
    size_t n = 0, l, e;
    int i, in = 0;
    for (; *path && n < sizeof t - 1; ++path) { if (*path == '[') in = 1; if (!in) t[n++] = *path; if (*path == ']') in = 0; }
    t[n] = 0;
    for (i = 0; i < ARRAY_LEN(later); ++i) {
        const char *const name = later[i].name, *const end = strchr(name, '*');
        if (!end) { if (strcmp(t, name)) continue; }
        else { l = (size_t)(end - name); e = strlen(end + 1); if (n < l + e || strncmp(t, name, l) || strcmp(t + n - e, end + 1)) continue; }
        return fabs(by) <= later[i].by;
    }
    return 0;
}
static double number(const SitField *f, const unsigned char *p)
{
    double d; float s; long long i = 0;
    if (f->kind == 'f' && f->size == 8) { memcpy(&d, p, 8); return d; }
    if (f->kind == 'f') { memcpy(&s, p, 4); return (double)s; }
    memcpy(&i, p, f->size);
    return (double)i;
}
static int told;
/* A pointer to a function or a table: the same in all sessions, they are copies of one process. 0: none, 1: that, 2: other memory */
static int points(const void *p) { Dl_info i; return !p ? 0 : dladdr(p, &i) ? 1 : 2; }
/* a list with its number beside it (n_list, list_count): what stands behind the last one is old */
static uint32_t in_use(const SitType *t, const SitField *f, const unsigned char *b)
{
    char with[100], after[100];
    int i;
    snprintf(with, sizeof with, "n_%s", f->name); snprintf(after, sizeof after, "%s_count", f->name);
    for (i = 0; f->count > 1 && i < t->n; ++i) if (!strcmp(t->f[i].name, with) || !strcmp(t->f[i].name, after)) {
        const double n = number(&t->f[i], b + t->f[i].off);
        return n >= 0 && n < f->count ? (uint32_t)n : f->count;
    }
    return f->count;
}
/* a, a2: the two moments, b: now */
static int cmp_block(const SitModule *m, const unsigned char *a, const unsigned char *a2, const unsigned char *b, int type, const char *path)
{
    char p[300];
    int k, n = 0;
    uint32_t c;
    for (k = 0; k < m->types[type].n; ++k) {
        const SitField *f = &m->types[type].f[k];
        const uint32_t used = in_use(&m->types[type], f, b);
        for (c = 0; c < used; ++c) {
            const size_t at = f->off + (size_t)c * f->size;
            const unsigned char *x = a + at, *x2 = a2 + at, *y = b + at;
            double u, u2, v, least, most, rounding;
            snprintf(p, sizeof p, "%s%s%s", path, *path && *f->name ? "." : "", f->name);
            if (f->count > 1) snprintf(p + strlen(p), sizeof p - strlen(p), "[%u]", c);
            if (f->kind == 's') { n += cmp_block(m, x, x2, y, f->type, p); continue; }
            if (!memcmp(x, y, f->size) || !memcmp(x2, y, f->size)) continue;
            if (f->kind == 'p') {                                                                    /* or left out by the list, then of any size */
                const void *q, *r;
                int i;
                if (f->size != sizeof q || !strcmp(f->name, "scratch_refs")) continue;
                /* of a procedure that was active before: it scrolls for nobody */
                if (sscanf(p, "fwsa_fws.ecl.abn[%d].gen.selected", &i) == 1 && i != fwsa_fws.ecl.abn_active) continue;
                memcpy(&q, x, sizeof q); memcpy(&r, y, sizeof r);
                if (points(q) == 2 && points(r) == 2) continue;
                if (!q && is_later(p, 0)) continue;                                                  /* an entry that is not in use */
                if (!hush && told++ < 40) printf("    %s: points to %p, now %p\n", p, q, r);
                ++n;
                continue;
            }
            u = number(f, x); u2 = number(f, x2); v = number(f, y);
            least = fmin(u, u2); most = fmax(u, u2); rounding = f->kind == 'f' ? 1e-4 * fmax(1.0, fabs(u)) : 0.0;
            if ((isnan(v) && (isnan(u) || isnan(u2))) || (v >= least - rounding && v <= most + rounding) || is_later(p, v < least ? v - least : v - most)) continue;
            if (most - least > 300.0 && most <= 360.0 && least >= -180.0) continue;                  /* an angle that went round between the two */
            if (!hush && told++ < 40) printf("    %s: %.9g, now %.9g\n", p, u, v);
            ++n;
        }
    }
    return n;
}
static int compare(const SitModule *m, const unsigned char *a, const unsigned char *a2, const unsigned char *b)
{
    size_t at = 0;
    int i, n = 0;
    for (i = 0; i < m->n_roots; at += sit_root_bytes(&m->roots[i++])) {
        const SitField f = {m->roots[i].name, 0, m->roots[i].size, m->roots[i].count, m->roots[i].type, m->roots[i].kind};
        const SitType t = {"", m->roots[i].size, &f, 1};
        SitModule one = *m;
        SitType all[256];
        CHECK(m->n_types < 255, "%d types", m->n_types);
        memcpy(all, m->types, (size_t)m->n_types * sizeof *all);
        all[m->n_types] = t; one.types = all;
        n += cmp_block(&one, a + at, a2 + at, b + at, m->n_types, "");
    }
    return n;
}
static void autopilot_block(SitRead *r, const unsigned char *p, size_t n)
{
    SitIn in = {0};
    in.p = p; in.n = n; CHECK(sit_read_parse(r, &in, "afs"), "the autopilot's block");
}
static int compare_autopilot(const unsigned char *a, size_t na, const unsigned char *a2, size_t na2)   /* by the names in the block itself */
{
    SitRead x, x2, y;
    int n = 0;
    uint32_t i, b, k;
    autopilot_block(&x, a, na); autopilot_block(&x2, a2, na2); autopilot_block(&y, sit.afs, sit.afs_n);
    if (!x.nr || x.nr != y.nr || x.nr != x2.nr) return 1;
    for (i = 0; i < x.nr; ++i) {
        SitType t[64];
        SitModule m = {"", t, (int)x.n + 1, NULL, 0, NULL};
        SitField root = {x.r[i].name, 0, x.r[i].size, x.r[i].count, (int16_t)x.r[i].type, x.r[i].kind};
        CHECK(x.n < 63, "%u types", x.n);
        for (b = 0; b < x.n; ++b) {
            SitField *f = (SitField *)calloc(x.t[b].n, sizeof *f);
            for (k = 0; k < x.t[b].n; ++k) {
                f[k].name = x.t[b].f[k].name; f[k].off = x.t[b].f[k].off; f[k].size = x.t[b].f[k].size; f[k].count = x.t[b].f[k].count;
                f[k].type = (int16_t)x.t[b].f[k].type; f[k].kind = x.t[b].f[k].kind;
            }
            t[b].f = f; t[b].n = (int)x.t[b].n; t[b].size = x.t[b].size; t[b].name = x.t[b].name;
        }
        t[x.n].f = &root; t[x.n].n = 1; t[x.n].size = root.size; t[x.n].name = "";
        n += cmp_block(&m, x.r[i].data, x2.r[i].data, y.r[i].data, (int)x.n, "");
    }
    return n;
}

/* ---- keeping a state for another session ---- */
static void keep(const char *what, int k, const void *p, size_t n)
{
    static const unsigned char nothing[4096];
    const unsigned char *b = (const unsigned char *)p;
    char path[1200];
    size_t i, l;
    int f, ok;
    snprintf(path, sizeof path, "%s/%s %d", folder, what, k);
    f = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    ok = f >= 0 && !ftruncate(f, (off_t)n);
    for (i = 0; ok && i < n; i += l) {
        l = n - i < sizeof nothing ? n - i : sizeof nothing;
        /* six parts of seven are empty: they stay a hole and need no disk */
        if (memcmp(b + i, nothing, l)) ok = pwrite(f, b + i, l, (off_t)i) == (ssize_t)l;
    }
    if (!ok || close(f)) { puts("cannot keep"); exit(2); }
}
static unsigned char *kept(const char *what, int k, size_t *n)
{
    char path[1200];
    unsigned char *p;
    snprintf(path, sizeof path, "%s/%s %d", folder, what, k);
    p = sit_disk_read(path, n);
    if (!p) { printf("%s: nothing kept\n", scene); exit(2); }
    return p;
}
static const SitModule *module(int i) { return i ? a380x_efb_situation_module() : &av_module; }
static unsigned char *state(int i) { unsigned char *p = (unsigned char *)calloc(1, sit_snapshot_size(module(i))); sit_snapshot(module(i), p); return p; }
static const char *const seen[] = {POS "latitude", POS "longitude", POS "elevation", POS "psi", POS "theta", POS "phi", POS "groundspeed",
    POS "indicated_airspeed", POS "local_vy",
    ENG "ENGN_N1_", "sim/flightmodel2/gear/deploy_ratio", "sim/flightmodel/controls/flaprat", "sim/cockpit2/controls/parking_brake_ratio",
    "sim/time/zulu_date_days", "sim/time/paused"};
static const double near_enough[] = {0.002, 0.002, 1, 0.5, 0.1, 0.5, 0.5, 0.5, 0.1, 0.5, 0.01, 0.01, 1e-3, 0, 0};
enum { SEEN = ARRAY_LEN(seen), SOON = 20000 };                       /* k + SOON: the same flight 0.3 s later */
static int values(double *v)   /* the whole list of X-Plane's values */
{
    int i, k, n = 0;
    for (i = 0; i < ARRAY_LEN(sit_values); ++i) for (k = 0; sit.value_ref[i] && k < ((XpRef *)sit.value_ref[i])->n; ++k, ++n)
        if (v) v[n] = xp_get((XpRef *)sit.value_ref[i], k);
    return n;
}
static void keep_all(int k)
{
    double place[SEEN], *v = (double *)calloc((size_t)values(NULL) + 1, sizeof *v);
    int i;
    for (i = 0; i < 2; ++i) keep(i ? "tablet" : "avionics", k, state(i), sit_snapshot_size(module(i)));
    sit_afs_keep(); keep("autopilot", k, sit.afs, sit.afs_n);
    keep("values", k, v, (size_t)values(v) * sizeof *v);
    for (i = 0; i < SEEN; ++i) place[i] = g(seen[i], 0);
    keep("place", k, place, sizeof place);
}
static void keep_both(int k) { wait_file(); keep_all(k); frames(0.3); wait_file(); keep_all(k + SOON); }
static void alike(int differ, const char *what)
{
    if (!differ) return;
    ++bad;
    if (!hush) printf("%s: %d of the saved %s not as in the flight that was never interrupted (docs/SITUATIONS.md, Tests)\n", scene, differ, what);
}
static void same_as(int k)   /* the flight is where the one that went on without an interruption was */
{
    size_t n;
    const double *was = (const double *)(void *)kept("values", k, &n), *soon = (const double *)(void *)kept("values", k + SOON, &n);
    const double *place = (const double *)(void *)kept("place", k, &n), *place2 = (const double *)(void *)kept("place", k + SOON, &n);
    double now;
    int i, m, at = 0, d = 0;
    for (i = 0; i < 2; ++i) {
        const char *const what = i ? "tablet" : "avionics";
        alike(compare(module(i), kept(what, k, &n), kept(what, k + SOON, &n), state(i)), i ? "numbers of the tablets" : "numbers of the avionics");
    }
    sit_afs_keep();
    { size_t n2; const unsigned char *a = kept("autopilot", k, &n), *a2 = kept("autopilot", k + SOON, &n2);
      alike(compare_autopilot(a, n, a2, n2), "numbers of the autopilot"); }
    for (i = 0; i < ARRAY_LEN(sit_values); ++i) for (m = 0; sit.value_ref[i] && m < ((XpRef *)sit.value_ref[i])->n; ++m, ++at) {
        const double rounding = strstr(sit_values[i].name, "latrat") || strstr(sit_values[i].name, "laprat")
            || strstr(sit_values[i].name, "elevator_trim") ? 0.01 : 1e-4 * fmax(1.0, fabs(was[at]));
        now = xp_get((XpRef *)sit.value_ref[i], m);
        if (sit_values[i].use == 'W') continue;                                                      /* X-Plane makes it from the text of the start */
        if (now >= fmin(was[at], soon[at]) - rounding && now <= fmax(was[at], soon[at]) + rounding) continue;
        ++d; if (!hush) printf("    %c %s[%d]: %.9g, now %.9g\n", sit_values[i].use, sit_values[i].name, m, was[at], now);
    }
    alike(d, "values of X-Plane");
    for (i = 0; i < SEEN; ++i) {
        const double round = strstr(seen[i], "psi") ? 360.0 : 1e9, by = remainder(place2[i] - place[i], round), d_ = remainder(g(seen[i], 0) - place[i], round);
        CHECK(d_ >= fmin(0.0, by) - near_enough[i] && d_ <= fmax(0.0, by) + near_enough[i], "%s: %.7g, now %.7g", seen[i], place[i], g(seen[i], 0));
    }
}

/* ---- a flight ---- */
static void fms(A380XFmsField f, double v)
{
    MfdFmsError e = {0};
    CHECK(a380x_fms_enter(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, f, v, &e), "field %d: error %d", (int)f, (int)e.type);
}
static void fms_text(A380XFmsText t, const char *v)
{
    MfdFmsError e = {0};
    CHECK(a380x_fms_enter_text(&fmsa_fms, A380X_FMS_PLAN_ACTIVE, t, v, &e), "%s: error %d", v, (int)e.type);
}
#define PLAN(call) do { CHECK((call) == A380X_FPLN_OK, "the plan"); \
        if (a380x_fpln_has_tmpy(fmsa_fpln)) { a380x_fms_tmpy_begin(&fmsa_fms); a380x_fms_tmpy_insert(&fmsa_fms); } } while (0)
static void plan(void)
{
    fms_text(A380X_FMS_T_FROM, "EGLL"); fms_text(A380X_FMS_T_TO, "XXTS"); fms_text(A380X_FMS_T_FLT_NBR, "TST380");
    PLAN(a380x_fpln_set_origin_runway(fmsa_fpln, A380X_PLAN_ACTIVE, 0, "27R"));
    PLAN(a380x_fpln_set_sid(fmsa_fpln, A380X_PLAN_ACTIVE, 0, "DET2F"));
    PLAN(a380x_fpln_set_approach(fmsa_fpln, A380X_PLAN_ACTIVE, 0, "R27"));
    PLAN(a380x_fpln_set_star(fmsa_fpln, A380X_PLAN_ACTIVE, 0, "TST1B"));
    fms(A380X_FMS_F_CRZ_FL, 240); fms(A380X_FMS_F_CI, 60); fms(A380X_FMS_F_ZFW, 330000); fms(A380X_FMS_F_ZFWCG, 32); fms(A380X_FMS_F_BLOCK, 81000);
    fms(A380X_FMS_F_V1, 145); fms(A380X_FMS_F_VR, 152); fms(A380X_FMS_F_V2, 160);
}
static void speed(double ms)   /* straight ahead */
{
    SitAxes a;
    int i;
    sit_axes(&a, XPLMWorldToLocal, g(POS "latitude", 0), g(POS "longitude", 0), g(POS "elevation", 0));
    for (i = 0; i < 3; ++i)
        s(i == 0 ? POS "local_vx" : i == 1 ? POS "local_vy" : POS "local_vz", 0,
          ms * (cos(g(POS "psi", 0) * SIT_RAD) * a.n[i] + sin(g(POS "psi", 0) * SIT_RAD) * a.e[i]));
}
static void levers(double degrees) { int i; for (i = 0; i < 4; ++i) a380x_thrust_drag_lever(&thr.core, i, degrees); }
static void height(double m, double seconds) { place(g(POS "latitude", 0), g(POS "longitude", 0), m); w.ground = 0; frames(seconds); }
static void at_gate(void) { w.wind_from = 330; w.wind_ms = 20; x_plane(); frames(20); wait_file(); }
static void in_cruise(void)   /* Heathrow to a field of test_data, FL240, autopilot on, before the top of descent */
{
    int i;
    at_gate();
    plan();
    frames(5);
    CHECK(sit_plan() && sit_plan()->pri.count > 15, "no flight plan");
    s("a380x/xp12/elec/preset/expedited", 0, 1); press("a380x/xp12/elec/preset/5");                 /* ready for take-off */
    for (i = 0; i < 150 && g("a380x/xp12/elec/preset/active", 0) > 0; ++i) { frames(1); if (i == 60) { int k; for (k = 0; k < 4; ++k) w.run[k] = 1; } }
    for (i = 0; i < 14; ++i) press("a380x/xp12/fcu/altitude_up");
    levers(A380X_TLA_TOGA); w.takeoff = 1; frames(8); speed(80); frames(2);
    height(200, 2); s("sim/cockpit2/controls/gear_handle_down", 0, 0); speed(100); height(700, 20);
    levers(A380X_TLA_CL); press("a380x/xp12/fcu/ap1_toggle"); speed(200); height(7315.2, 75);
    CHECK(published.flight_phase == 8 && g("a380x/xp12/fcu/ap1_active", 0) > 0 && g("a380x/xp12/fcu/athr_active", 0) > 0
        && g("sim/flightmodel2/gear/deploy_ratio", 0) <= 0, "phase %d", published.flight_phase);
}

/* ---- somebody presses everything there is ---- */
static unsigned chance;
static unsigned rnd(unsigned n)
{
    unsigned a;
    chance = chance * 1103515245u + 12345u; a = chance >> 16 & 0x7fff;
    chance = chance * 1103515245u + 12345u;
    return (a << 15 | (chance >> 16 & 0x7fff)) % n;
}
static void turn(void)   /* a knob or switch that is a value */
{
    static const char *const never[] = {"a380x/xp12/situation", "a380x/afs/gain", "a380x/xp12/fbw/gain", "a380x/afs/situation", "a380x/xp12/log",
        "a380x/xp12/fbw/recorder",
                                        "a380x/xp12/hyd/native_bridge"};   /* for the makers of the aircraft */
    static XpRef *own[8192];
    static int owns;
    const double to_[] = {0, 1, 0.5, 2, 1, -1};
    XpRef *q;
    int i, k;
    if (!owns) for (i = 0; i < XP_REFS && owns < 8192; ++i)
        if (xp_ref[i] && xp_ref[i]->alive && xp_ref[i]->own && xp_ref[i]->writable && !(xp_ref[i]->type & xplmType_Data)) {
        for (k = 0; k < ARRAY_LEN(never) && strncmp(xp_ref[i]->name, never[k], strlen(never[k])); ++k) ;
        if (k == ARRAY_LEN(never)) own[owns++] = xp_ref[i];
    }
    q = own[rnd((unsigned)owns)]; k = (int)rnd(6);
    s(q->name, 0, to_[k] + (k > 3 ? g(q->name, 0) : 0.0));
}
static void hands(int cockpit, int n)
{
    int k;
    chance = (unsigned)cockpit;
    for (; n > 0; --n) {
        if (rnd(2)) turn();
        else {
            do k = (int)rnd((unsigned)xp_commands);
            while (strncmp(xp_command[k].name, "a380x/", 6) || !strncmp(xp_command[k].name, "a380x/xp12/situation", 20) || !xp_command[k].hs);
            XPLMCommandOnce(&xp_command[k]);
        }
        if (!rnd(3)) frame(0.05);
    }
}
/* The flight that goes on: saved, and the state 10 s later is kept. 0: the cruise without a hand in it. */
enum { GATE = 1000, GATE_WEATHER, GATE_APU, ONCE_MORE = 10000 };    /* the flights at the gate; all other numbers are cockpits in the cruise */
static void goes_on(int k)
{
    unsigned char *a, *b;
    unsigned long writes;
    int i;
    if (k && k < GATE) hands(k, 300);
    if (k == GATE_APU) {                                                                                  /* ready for pushback, the APU runs */
        s("a380x/xp12/elec/preset/expedited", 0, 1); press("a380x/xp12/elec/preset/3"); frames(1);
        for (i = 0; i < 200 && g("a380x/xp12/elec/preset/active", 0) > 0; ++i) frames(1);
        CHECK(eln.apu.state == A380X_PW980_RUNNING, "the APU does not run, step %g", g("a380x/xp12/elec/preset/step", 0));
    }
    /* set by hand */
    if (k == GATE_WEATHER) {
        s("sim/weather/region/weather_source", 0, 0); s("sim/weather/region/visibility_reported_sm", 0, 3);
        s("sim/weather/region/rain_percent", 0, 0.4);
    }
    frames(5); wait_file();
    a = state(0); b = state(1); writes = xp_writes;
    saves(k);
    rat_was = a380x_eln_rat_out(&eln.st); keep("turbine", k, &rat_was, sizeof rat_was);
    CHECK(xp_writes == writes && !memcmp(a, state(0), sit_snapshot_size(module(0))) && !memcmp(b, state(1), sit_snapshot_size(module(1))),
        "saving changes something");
    fbs.enabled = 1;   /* a key of chance may have switched the sounds off, which no situation keeps */
    listen();
    for (i = 0; i < fbs.pack.nlayer; ++i) if (fbs.voice[i].ch && heards < 40) snprintf(heard[heards++], sizeof heard[0], "%s", sound_name(fbs.clip[fbs.pack.layer[i].clip].data));
    for (i = 0; i < AUR_COUNT; ++i) if (aur.channel[AUR_LOOP_SLOT(i)]) snprintf(heard[heards++], sizeof heard[0], "%s", aural_files[i].file);      /* it sounds already */
    frames(10); ear_open = 0; keep("heard", k, heard, sizeof heard);
    keep_both(k);
    if (k < GATE) { frames(2.7); keep_both(k + ONCE_MORE); }
}
/* What sounds after a load has sounded in the flight that went on as well, or went on sounding there. */
static void ear_checks(int k, int from_)
{
    size_t n;
    char (*was_)[40] = (char (*)[40])(void *)kept("heard", k, &n);
    int i, m;
    for (i = from_; i < heards; ++i) {
        for (m = 0; m < 64 && strcmp(was_[m], heard[i]); ++m) ;
        CHECK(m < 64, "%s sounds after the load", heard[i]);
    }
    free(was_);
}
/* The same flight loaded in another session, and 10 s later. */
static void comes_back(int k)
{
    size_t n;
    own_root(k);
    memcpy(&rat_was, kept("turbine", k, &n), sizeof rat_was);
    ask(k, 0); CHECK(sit_loading(), "%s", sit.status);
    listen();
    load_ends();
    CHECK(strstr(sit.status, "Loaded: TEST") && !strstr(sit.status, "not ready") && !strstr(sit.status, "another version")
        && !strstr(sit.status, "weather"), "%s", sit.status);
    CHECK((k == GATE_WEATHER) == !!strstr(asked, "\"definition\"") && (k == GATE_WEATHER) == !strstr(asked, "\"use_real_weather\""), "%s", asked);
    if (!sit.on_ground) CHECK(strstr(sit.status, k ? "Your own throttle has not moved" : "Thrust levers at CL. Your own throttle has not moved: put it there too")
        && (k || (g(ENG "ENGN_N1_", 0) > 78 && g("sim/flightmodel2/gear/deploy_ratio", 0) < 0.01)), "%s", sit.status);
    CHECK(eln.since_load >= 10.0 && sit.flown == !w.ground && starts == 1, "%d starts", starts);
    frames(9.95);
    ear_open = 0; ear_checks(k, in_load);
    /* chance may put a waypoint between the two flights, they are 0.15 s apart: then they agree 3 s later */
    if (k && k < GATE) {
        const int before = bad;
        hush = 1; same_as(k); hush = 0;
        if (bad == before) return;
        bad = before; k += ONCE_MORE; frames(3);
    }
    same_as(k);
}

/* ---- the rest of the promises ---- */
static void with_less(int k)   /* X-Plane does not know a part of the start: it goes without, and the load itself brings what it can */
{
    static const char *const part[] = {"\"livery\"", "\"definition\"", "\"gmt_time\""};
    const int file = k == 2 ? 0 : GATE_WEATHER;
    own_root(file);
    w.dislikes = part[k]; ask(file, 0); load_ends();
    CHECK(strstr(sit.status, "Loaded: TEST") && starts == 1 && !strstr(asked, part[k]), "%s, %s", sit.status, asked);
    CHECK((k == 1) == !!strstr(sit.status, "X-Plane stays with its real weather"), "%s", sit.status);
    frames(9.95);
    if (k != 1) same_as(file);
}
static void again(int how)   /* the start loads the aircraft and with it this plugin once more: from inside, or after it */
{
    own_root(0);
    w.again = how; ask(0, 0); frame(0.05);
    CHECK(sit.load.phase == (how == 1 ? SIT_IDLE : SIT_SCENERY), "phase %d", sit.load.phase);
    w.again = 0;
    if (how == 2) { frame(0.05); frame(0.05); }
    CHECK(sit.next[0] || note(), "no note for the plugin that starts again");
    frame(0.05); frame(0.05); CHECK(sit.load.phase == SIT_SCENERY && !sit_library && strstr(sit.status, "going on"), "phase %d: %s", sit.load.phase, sit.status);
    load_ends();
    CHECK(strstr(sit.status, "Loaded: TEST 0") && starts == 1, "%s", sit.status);
    frames(9.95);
    same_as(0);
}
static void turned(const SitModule *m, unsigned char *d, int type)   /* every saved number gets another value; pointers stay */
{
    int k;
    uint32_t c, i;
    for (k = 0; k < m->types[type].n; ++k) {
        const SitField *f = &m->types[type].f[k];
        for (c = 0; f->kind != 'p' && c < f->count; ++c) {
            if (f->kind == 's') turned(m, d + f->off + (size_t)c * f->size, f->type);
            else for (i = 0; i < f->size; ++i) d[f->off + (size_t)c * f->size + i] ^= 0x5a;
        }
    }
}
static void every_byte(int k)   /* written, everything turned over, read: the memory is what it was */
{
    int i, q, bytes = 0;
    uint32_t c;
    hands(k, 200); wait_file();
    for (i = 0; i < 2; ++i) {
        const SitModule *m = module(i);
        unsigned char *a = state(i), *b;
        SitBuf out = {0}, twice = {0};
        SitRead r;
        SitIn in = {0};
        SitReport rep;
        size_t at, n;
        sit_write(&out, m, a);                                                                       /* what is not saved is 0 in a from here on */
        in.p = out.p; in.n = out.n;
        CHECK(sit_read_parse(&r, &in, m->name), "not read");
        sit_read_try(&r, m, &rep);
        CHECK(rep.blocks == m->n_roots && !rep.missing_fields && !rep.unknown_blocks && !rep.rejected_blocks, "%d of %d blocks, %d missing, %s",
            rep.blocks, m->n_roots, rep.missing_fields, rep.first_rejected);
        for (q = 0; q < m->n_roots; ++q) for (c = 0; c < m->roots[q].count; ++c) {
            unsigned char *d = (unsigned char *)m->address(q) + (size_t)c * m->roots[q].size;
            if (m->roots[q].kind == 's') turned(m, d, m->roots[q].type); else for (n = 0; n < m->roots[q].size; ++n) d[n] ^= 0x5a;
        }
        b = state(i);
        CHECK(memcmp(a, b, sit_snapshot_size(m)), "nothing turned");
        sit_read_apply(&r, m);
        b = state(i); sit_write(&twice, m, b);
        for (q = 0, at = 0; q < m->n_roots; at += sit_root_bytes(&m->roots[q++])) for (n = 0; n < sit_root_bytes(&m->roots[q]); ++n)
            if (a[at + n] != b[at + n]) { CHECK(0, "%s, byte %zu: %d, now %d", m->roots[q].name, n, a[at + n], b[at + n]); break; }
        bytes += (int)sit_snapshot_size(m);
    }
    printf("  %d bytes written, turned over and read back\n", bytes);
}
extern void (*malloc_logger)(uint32_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uint32_t);
static long allocations;
static void count_it(uint32_t type, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uint32_t e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
    if (type & 2) ++allocations;
}
static double now_us(void) { mach_timebase_info_data_t t; mach_timebase_info(&t); return (double)mach_absolute_time() * t.numer / t.denom / 1000.0; }
static double own_us(void) { return (double)clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) / 1000.0; }   /* without the time other programs took */
static void costs(int k)   /* the frames of a player: a file and all the frames without one */
{
    double t, own, best = 1e9, worst = 0.0, worst_own = 0.0, sum = 0.0;
    int i;
    (void)k;
    own_root(-1);
    for (i = 0; i < 30; ++i) {
        frame(0.05); wait_file();
        own = own_us(); t = now_us(); CHECK(!sit_save("TIME", SIT_TURN_NONE, 1, 0), "%s", sit.status); t = now_us() - t; own = own_us() - own;
        if (i) { best = fmin(best, t); worst = fmax(worst, t); worst_own = fmax(worst_own, own); sum += t; }
    }
    wait_file();
    CHECK(best < 3000.0, "%.0f us on the main thread", best);
    for (i = 0; i < 100; ++i) sit_update(0.02);
    sit.automatic.since = 0.0; allocations = 0;
    malloc_logger = count_it;
    t = now_us(); for (i = 0; i < 10000; ++i) sit_update(0.02); t = now_us() - t;                      /* 200 s: before the next file */
    malloc_logger = NULL;
    CHECK(!allocations && !sit.runs, "%ld allocations in frames that do nothing", allocations);
    printf("  a file takes %.2f ms of the main thread (longest %.2f, of its own processor time %.2f), a frame without one %.2f us and no memory\n",
        sum / 29000.0, worst / 1000.0, worst_own / 1000.0, t / 10000.0);
}
static void soon(const char *name)
{
    sit.automatic.since = 1e6; frame(0.05); wait_file(); frame(0.05);
    CHECK(there(name) && strstr(sit.status, name), "%s: %s", name, sit.status);
}
static void messages(int k)   /* a load with everything to say about it: all of it on the pages, whole sentences in the tablet's shorter message */
{
    static char json[1 << 18];
    for (k = 0; k < 2; ++k) {
        if (k) strcpy(sit.loading, "EGLL-OMDB FL330 23DEC 2135"); else memset(sit.loading, 'W', sizeof sit.loading - 1);
        sit.on_ground = sit.load.cockpit = 0; sit.ap_off = 1; sit.real_weather = sit.load.late = !k; thr.core.lever[0].value = 20.0;
        sit_end(); frame(0.05);
        CHECK(strstr(sit.status, "Thrust levers at 44 %. Your own throttle has not moved: put it there too. Autopilot off: the file is from another version")
            && (k || !strcmp(sit.status + strlen(sit.status) - 16, "look at the ECAM")), "%s", sit.status);
        CHECK(a380x_efb_frame_json(0, json, sizeof json) > 0 && strstr(json, k ? "from another version\"}" : "put it there too\"}"), "%s", json);
    }
}
#ifdef TCAL_AXES_MAX
static void own_throttle(int k)   /* the pilot's calibrated throttle stands at IDLE when a flight with the levers at CL comes back: they stay until it moves */
{
    static const char *const raw = "sim/joystick/joystick_axis_values";
    int i;
    own_root(-1); saves(k);
    s_all(raw, TCAL_AXES_MAX, -1); s(raw, 3, 0.01); tcal.values = XPLMFindDataRef(raw);
    tcal_defaults(&tcal.used, 1); tcal.used.on = 1; tcal.used.source[0] = 3; tcal_plane_loaded(); frames(5);
    CHECK(thr.core.lever[0].value < 1 && g("a380x/xp12/fcu/athr_active", 0) == 0, "the throttle does not lead: %g", thr.core.lever[0].value);
    ask(k, 0); load_ends(); frames(20); s(raw, 3, 0.012); frames(5);                                 /* nobody holds a lever as still as a number */
    for (i = 0; i < 4; ++i) CHECK(fabs(thr.core.lever[i].value - A380X_TLA_CL) < 0.1, "lever %d of the loaded flight went to %g", i + 1, thr.core.lever[i].value);
    CHECK(g("a380x/xp12/fcu/athr_active", 0) > 0 && g("a380x/xp12/fcu/ap1_active", 0) > 0 && strstr(sit.status, "put it there too"), "%s", sit.status);
    s(raw, 3, 0.4); frames(1);
    for (i = 0; i < 4; ++i) CHECK(thr.core.lever[i].value > 10 && thr.core.lever[i].value < 24, "lever %d does not follow the throttle: %g", i + 1, thr.core.lever[i].value);
}
#endif
static void damage(const char *name, long at)
{
    char path[SIT_PATH_ROOM];
    FILE *f;
    int c;
    snprintf(path, sizeof path, "%s/%s%s", sit.job.folder, name, SIT_END);
    f = fopen(path, "r+b"); fseek(f, at, SEEK_SET); c = fgetc(f); fseek(f, at, SEEK_SET); fputc(c ^ 4, f); fclose(f);
}
static void by_itself(int k)   /* the automatic files, the last flight, and going on with it */
{
    int i;
    own_root(-1);
    soon("AUTOSAVE 1"); soon("AUTOSAVE 2"); soon("AUTOSAVE 3"); soon("AUTOSAVE 1");                       /* the oldest is written over */
    CHECK(!there("AUTOSAVE 4") && !there(SIT_LAST_NAME), "too many");
    sit_every(0); sit.automatic.since = 1e6; frames(2); CHECK(!sit.runs && strstr(sit.status, "off"), "%s", sit.status);
    sit_every(5);
    sit.automatic.since = 1e6; frame(0.05); sit_ask_save("Before the descent");                      /* asked for while another file is written */
    for (i = 0; i < 50 && !there("Before the descent"); ++i) { frame(0.05); wait_file(); }
    CHECK(there("Before the descent") && !strcmp(sit.status, "Saved: Before the descent"), "%s", sit.status);
    sit.last_saved = 10; tell_all(XPLM_MSG_WILL_WRITE_PREFS, NULL); wait_file(); CHECK(there(SIT_LAST_NAME), "%s", sit.status);   /* X-Plane ends */
    i = line_of(SIT_LAST_NAME); CHECK(sit_last() == i && i == 0, "line %d", i);
    damage(SIT_LAST_NAME, 5000);                                                                     /* the computer stopped while it was written */
    sit_ask_continue(); CHECK(sit_loading() && !strncmp(sit.loading, "AUTOSAVE ", 9), "%s, %s", sit.loading, sit.status);
    load_ends(); CHECK(strstr(sit.status, "Loaded: AUTOSAVE "), "%s", sit.status);
    CHECK(there(sit.job.name) && !strcmp(sit.job.name, "BEFORE LOADING"), "%s", sit.job.name);
    line_of("Before the descent"); i = line_of(sit.job.name); sit_ask_delete(i); sit_update(0.0); wait_file();
    CHECK(!there("BEFORE LOADING") && strstr(sit.status, "Deleted: "), "%s", sit.status);
    sit.last_saved = 10; XPluginDisable(); CHECK(there(SIT_LAST_NAME), "nothing at the end"); XPluginEnable(); frame(0.05);
    CHECK(!sit_read_file(SIT_LAST_NAME), "the file of the end cannot be read"); sit_forget();
    for (i = 0; i < 2; ++i) {                                                                        /* a key right after the start, the folder has not been read */
        wait_file(); sit.rev = 0; sit.entries = 0; sit.want_list = 1;
        press(i ? "a380x/xp12/situation/load_saved" : "a380x/xp12/situation/load_last");
        CHECK(!sit_loading() && !strcmp(sit.status, "Reading the files"), "%s", sit.status);
        for (k = 0; k < 9 && !sit_loading(); ++k) { frame(0.05); wait_file(); }
        CHECK(sit_loading() && !strcmp(sit.loading, i ? "Before the descent" : SIT_LAST_NAME), "%s, %s", sit.loading, sit.status);
        load_ends(); CHECK(strstr(sit.status, "Loaded: "), "%s", sit.status);
    }
    wait_file(); i = (int)sit.rev; sit.rev = 0; press("a380x/xp12/situation/load_last"); frames(19); CHECK(sit.wish, "%s", sit.status);   /* a disk that hangs */
    frames(2); CHECK(!sit.wish && !sit_loading() && strstr(sit.status, "The disk does not answer"), "%s", sit.status);
    sit.rev = (unsigned)i; frames(1); CHECK(!sit_loading(), "a load long after the key");
    no_threads = 1; sit.rev = 0; sit.entries = 0; sit.want_list = 1; frame(0.05);                    /* then the list and a file are made at once */
    CHECK(!sit.runs && sit.rev == 1 && sit.entries > 4, "no list without a thread");
    sit_ask_save("At once"); CHECK(!sit.runs && there("At once") && !strcmp(sit.status, "Saved: At once"), "%s", sit.status);
    CHECK(!sit_read_file("At once") && line_of("At once") == 0, "a file without a thread"); sit_forget();
    no_threads = 0;
    x_plane_ends();
}
static unsigned char *was[2];
static unsigned long had_written;
static void mark(void) { int i; wait_file(); for (i = 0; i < 2; ++i) was[i] = state(i); had_written = xp_writes; }
static void nothing_changed(const char *text)
{
    int i, m, k;
    for (i = 0; i < 2; ++i) {
        const unsigned char *now = state(i);
        size_t at = 0;
        for (m = 0; m < module(i)->n_roots; at += sit_root_bytes(&module(i)->roots[m++]))
            CHECK(!memcmp(was[i] + at, now + at, sit_root_bytes(&module(i)->roots[m])), "%s: %s has changed", text, module(i)->roots[m].name);
    }
    CHECK(!sit_loading() && xp_writes == had_written && strstr(sit.status, text) && !note(), "%s: %s, %lu writes", text, sit.status, xp_writes - had_written);
    for (k = 0; k < 3; ++k) { sit_update(0.05); wait_file(); }                                        /* nor later */
    CHECK(!sit_loading() && xp_writes == had_written, "%lu writes later", xp_writes - had_written);
}
static void refused(int k)   /* nothing happens, and the pilot reads why */
{
    char path[1200], before[1200];
    own_root(k);
#define TRY(text) do { mark(); ask(k, 0); sit_update(0.05); nothing_changed(text); } while (0)
    w.refuse = -1; TRY("This needs X-Plane 12.4 or later. Only the cockpit can be loaded");
    w.refuse = 1; TRY("X-Plane did not start the flight. Nothing has changed");
    w.refuse = 2; TRY("X-Plane did not start the flight. Nothing has changed");
    w.refuse = 0;
    s("sim/time/is_in_replay", 0, 1); TRY("Not possible in a replay"); s("sim/time/is_in_replay", 0, 0);
    s("sim/operation/override/override_planepath", 0, 1); TRY("Another plugin moves the aircraft");
    CHECK(g("sim/operation/override/override_planepath", 0) == 1, "the pushback has lost the aircraft"); s("sim/operation/override/override_planepath", 0, 0);
    mark(); ask(k, 1); nothing_changed("The cockpit alone can only be loaded on the ground");
    snprintf(path, sizeof path, "%s/BEFORE LOADING.a380sit.tmp", sit.job.folder); snprintf(before, sizeof before, "%s/BEFORE LOADING 2.a380sit.tmp", sit.job.folder);
    mkdir(path, 0777); mkdir(before, 0777); TRY("The present flight cannot be saved first"); rmdir(path); rmdir(before);     /* as with a full disk */
    snprintf(path, sizeof path, "TEST %d", k); snprintf(before, sizeof before, "%s/%s%s", sit.job.folder, path, SIT_END);
    { size_t n; unsigned char *p = sit_disk_read(before, &n); unlink(before); sit_disk_write(before, p, n); }                /* not the common one */
    damage(path, 9000); TRY("The file is damaged");
    mark(); sit_ask_save("../x"); nothing_changed("A name has letters"); mark(); sit_ask_save("AUTOSAVE 1"); nothing_changed("The automatic files have that name");
    w.ground = 1; show(); mark(); sit_ask_save("Rolling"); nothing_changed("Not possible while rolling fast");
    mark(); XPLMSetDatai(NULL, 0); s("sim/flightmodel2/misc/has_crashed", 0, 1); sit_ask_save("Crashed");
    s("sim/flightmodel2/misc/has_crashed", 0, 0); nothing_changed("the aircraft has crashed");
}
static void goes_wrong(int k)   /* in the middle of a load: it ends, the aircraft is free and the pilot reads why */
{
    static const char *const text[] = {"X-Plane did not put the aircraft at the saved place. Nothing was loaded",
        "Load ended: another flight has begun", "Load ended: the aircraft has crashed",
                                       "", "Loaded: TEST 0", "Loaded: TEST 0", "Loaded: TEST 0", "Another plugin holds the aircraft in its place", "Loaded: TEST 0"};
    const int mark_ = 0x155;
    int n = 0;
    own_root(0);
    sda.checklist_bits[0] = mark_;
    if (k == 0) w.elsewhere = 1;
    if (k == 4) s("sim/time/paused", 0, 1);                                                          /* paused before the load */
    if (k == 6) w.dislikes = "\"livery\"";
    if (k == 8) { a380x_efb_set_setting("PAUSE_AT_TOD", "ENABLED"); frames(1); }                           /* it also pauses when the autopilot is lost */
    ask(0, 0); CHECK(sit_loading(), "%s", sit.status);
    if (k == 0) for (; sit_loading() && n < 600; ++n) {
        frame(0.05); CHECK(!g("sim/operation/override/override_planepath", 0), "held at a wrong place"); if (bad) break;
    }
    else {
        until(SIT_SETTLE); frames(1);
        CHECK(sda.checklist_bits[0] != mark_ && g("sim/operation/override/override_planepath", 0) == 1, "not used, not held");
        if (k == 1) begin(48.0, 11.0, 500, 80, 0, 1, 0);
        if (k == 2) tell_all(XPLM_MSG_PLANE_CRASHED, NULL);
        if (k == 3) {
            sit_ask_load(0, 0); CHECK(strstr(sit.status, "A situation is being loaded"), "%s", sit.status); sit_ask_save("X");
            CHECK(!there("X"), "saved in a load");
        }
        if (k == 5) {
            s("sim/time/paused", 0, 1); frames(60);
            CHECK(sit.load.phase == SIT_SETTLE && strstr(sit.status, "goes on when X-Plane is not paused"), "%s", sit.status);
            s("sim/time/paused", 0, 0);
        }
        if (k == 7) {
            until(SIT_FLY); s("sim/operation/override/override_planepath", 0, 1); frame(0.05);
            CHECK(strstr(sit.status, text[k]), "%s", sit.status); s("sim/operation/override/override_planepath", 0, 0);
        }
    }
    for (; sit_loading() && n < 4000; ++n) frame(0.05);
    if (k == 0) CHECK(n < 600, "not noticed for 30 s");
    frame(0.05); given_back();
    if (k != 7) CHECK(strstr(sit.status, text[k]), "%s", sit.status);
    if (k == 0) CHECK(sda.checklist_bits[0] == mark_, "used at a wrong place");
    CHECK(g("sim/time/paused", 0) == (k == 4) && w.pauses == (k == 4 ? 2 : 0), "%d pauses", w.pauses);
    if (k == 6) CHECK(starts == 1 && !strstr(asked, "\"livery\""), "%s", asked);
    s("sim/time/paused", 0, 0); frames(5);
}
static void switched_off(int phase)   /* the plugin is switched off, and on again, in every step of a load */
{
    own_root(0);
    ask(0, 0);
    if (phase != SIT_START) until(phase);
    XPluginDisable();
    CHECK(!g("sim/operation/override/override_planepath", 0) && !sit_loading() && !sit.file, "phase %d", phase);
    CHECK(note() == (phase == SIT_SCENERY), "note %d", note());
    frames(3);
    XPluginEnable();
    if (phase == SIT_SCENERY) {
        frame(0.05); CHECK(sit.load.phase == SIT_SCENERY, "%s", sit.status); load_ends();
        CHECK(strstr(sit.status, "Loaded: "), "%s", sit.status);
    }
    frames(5); given_back();
}
static void cockpit_only(int k)   /* on the ground: every switch and page, but no lever, no tank, no failure and no place */
{
    const char *const stays[] = {POS "latitude", "sim/flightmodel/weight/m_fuel", "sim/cockpit2/engine/actuators/throttle_ratio",
        "sim/cockpit2/controls/parking_brake_ratio"};
    double v[ARRAY_LEN(stays)];
    A380XThrust levers_;
    int i, id = a380x_failure_find(24000);
    own_root(k);
    s("sim/flightmodel/weight/m_fuel", 0, 4321); levers(12.0); a380x_failure_set(id, 1); frames(2);
    for (i = 0; i < ARRAY_LEN(stays); ++i) v[i] = g(stays[i], 0);
    levers_ = thr.core;
    ask(k, 1); CHECK(sit_loading(), "%s", sit.status);
    for (i = 0; i < 20 && sit_loading(); ++i) frame(0.05);
    given_back();
    CHECK(!strncmp(sit.status, "Cockpit loaded: TEST", 20) && !starts && i < 8, "%s", sit.status);
    for (i = 0; i < ARRAY_LEN(stays); ++i) CHECK(g(stays[i], 0) == v[i], "%s: %g, now %g", stays[i], v[i], g(stays[i], 0));
    for (i = 0; i < 4; ++i) CHECK(thr.core.lever[i].value == levers_.lever[i].value, "lever %d", i);
    CHECK(a380x_failure_state(id) == A380X_FAIL_ACTIVE, "the failure is gone");
    { SitRead r; SitIn in = {0}; size_t n; unsigned char *p; char path[1200];                         /* against the file itself */
      snprintf(path, sizeof path, "%s/TEST %d%s", sit.job.folder, k, SIT_END); p = sit_disk_read(path, &n);
      sit.secs = sit_file_parse(p, n, sit.head, sizeof sit.head, sit.sec); in.p = sit_sec("AVIONICS")->p; in.n = sit_sec("AVIONICS")->n;
      CHECK(sit_read_parse(&r, &in, av_module.name), "the file"); p = state(0); sit_read_apply(&r, &av_module);
      told = 0;
      for (i = 0; i < av_module.n_roots; ++i) if (!strcmp(av_module.roots[i].name, "cfb.position") || !strcmp(av_module.roots[i].name, "ovhd_in.pb")
          || !strcmp(av_module.roots[i].name, "elec.pb")) {
          size_t at = 0; int m; for (m = 0; m < i; ++m) at += sit_root_bytes(&av_module.roots[m]);
          CHECK(!memcmp(p + at, av_module.address(i), sit_root_bytes(&av_module.roots[i])), "%s", av_module.roots[i].name); ++told;
      }
      CHECK(told >= 2, "only %d compared", told); }
}
/* FlyByWire's modules are there and own the electrics: they have to bring up their network and the APU from what the cockpit says. */
static void fbw_session(int k)   /* 0: to the end; 1: the aircraft crashes; 2: the plugin is switched off: their quick mode ends as well; 3: at the gate, APU */
{
    const int file = k == 3 ? GATE_APU : 0;
    int i, quick = 0, started = 0;
    own_root(file);
    CHECK(wasm_owned(A380X_WASM_OWNS_ELECTRICS), "the modules are not seen");
    ask(file, 0); until(SIT_SETTLE);
    for (i = 0; i < 6000 && sit_loading(); ++i) {
        frame(0.05);
        CHECK(!a380x_eln_rat_out(&eln.st), "the ram air turbine came out after %d frames", i);
        if (bad) return;
        if (*lvar_of("A32NX_AIRCRAFT_PRESET_QUICK_MODE") > 0) ++quick;
        if (*lvar_of("A32NX_OVHD_APU_START_PB_IS_ON") > 0 && ++started == 60) *lvar_of("A32NX_OVHD_APU_START_PB_IS_AVAILABLE") = 1;   /* 3 s later it is there */
        if (i == 60 && k == 1) tell_all(XPLM_MSG_PLANE_CRASHED, NULL);
        if (i == 60 && k == 2) {
            CHECK(*lvar_of("A32NX_AIRCRAFT_PRESET_QUICK_MODE") == 1, "no quick mode"); XPluginDisable();
            CHECK(!*lvar_of("A32NX_AIRCRAFT_PRESET_QUICK_MODE"), "quick mode"); XPluginEnable();
        }
        if (i == 400) { CHECK(sit.load.phase == SIT_SETTLE, "not waited for the power"); *lvar_of("A32NX_ELEC_AC_1_BUS_IS_POWERED") = 1; }
    }
    CHECK(quick > 50, "only %d frames in quick mode", quick);
    if (!k) CHECK(i > 400 && i < 480 && !started && strstr(sit.status, "Loaded: "), "%d frames: %s", i, sit.status);
    if (k == 3) CHECK(started >= 60 && strstr(sit.status, "Loaded: "), "APU start for %d frames: %s", started, sit.status);
    frames(100); given_back();
}
/* Nobody loads anything: the recorder alone, for twenty minutes. Files are written; X-Plane and the aircraft are left alone. */
static void nobody_loads(int k)
{
    unsigned char *a, *b;
    unsigned long writes, calls = 0;
    int i;
    (void)k;
    own_root(0);
    frames(1); wait_file();
    a = state(0); b = state(1); writes = xp_writes;
    for (i = 0; i < xp_commands; ++i) calls += (unsigned long)xp_command[i].calls;
    for (i = 0; i < 24000; ++i) { sit_update(0.05); if (sit.runs) wait_file(); }
    for (i = 0; i < xp_commands; ++i) calls -= (unsigned long)xp_command[i].calls;
    CHECK(there("AUTOSAVE 1") && there("AUTOSAVE 2") && there("AUTOSAVE 3"), "%s", sit.status);
    CHECK(xp_writes == writes && !calls && !starts && !hears && !memcmp(a, state(0), sit_snapshot_size(module(0))) && !memcmp(b, state(1), sit_snapshot_size(module(1))),
          "%lu writes, %ld commands", xp_writes - writes, (long)calls);
}
static void in_replay(int phase)   /* the replay is looked at in the middle of a load: nothing goes on, and it ends as always */
{
    int i;
    own_root(0);
    ask(0, 0); until(phase);
    for (i = 0; i < 4; ++i) w.n1[i] = phase == SIT_FLY ? w.n1[i] : 20;                                /* they need more time than all the rest */
    if (phase == SIT_SETTLE) { frames(4); CHECK(sit.load.phase == phase, "too late"); }
    s("sim/time/is_in_replay", 0, 1); frames(30);
    CHECK(sit.load.phase == phase, "phase %d, now %d", phase, sit.load.phase);
    s("sim/time/is_in_replay", 0, 0);
    for (i = 0; i < 2000 && sit_loading(); ++i) frame(0.05);
    frame(0.05); given_back();
    CHECK(strstr(sit.status, "Loaded: TEST 0"), "%s", sit.status);
    frames(9.95); if (!bad) same_as(0);
}
/* Everything that a pilot, X-Plane and other plugins can do in the middle of a load happens by chance, for minutes. In every frame: the aircraft
 * is held only by a load that flies, at the saved place and in no replay; once another flight has begun it is never moved back; and when it
 * gets quiet everything has been given back. */
static void link_flight(int k)
{
    char from[1200], path[1200];
    snprintf(from, sizeof from, "%s/Output/A380X situations/TEST %d.a380sit", folder, k);
    snprintf(path, sizeof path, "Output/A380X situations/TEST %d.a380sit", k);
    link_to(from, path);
}
static const char *happened[8];
static void by_chance(int k)
{
    static const char *const path = "sim/operation/override/override_planepath";
    static const char *const dislikes[] = {NULL, NULL, "\"livery\"", "\"gmt_time\""};
    int i, tool = 0, off = 0, was, loads = 0, held_ = 0, n = 0;
    double lat, lon, jump;
    own_root(0); link_flight(GATE); link_flight(GATE_APU);
    chance = 7919u * (unsigned)k + 1;
    for (i = 0; i < 9000 && bad < 3; ++i) {
        const char *what = NULL;
        const int began = starts;
        int other = 0;
        if (!rnd(40)) switch (rnd(16)) {
        case 0: case 1: what = "pause"; s("sim/time/paused", 0, g("sim/time/paused", 0) > 0 ? 0 : 1); break;
        case 2: case 3: what = "replay"; s("sim/time/is_in_replay", 0, g("sim/time/is_in_replay", 0) > 0 ? 0 : 1); break;
        case 4: what = "another flight"; other = 1; s("sim/time/is_in_replay", 0, 0);
            begin(40.0 + rnd(9), 11.0, rnd(2) ? 500 : 6000, 80, rnd(2) ? 0 : 150, (int)rnd(2), (int)rnd(2));
            { const int in[] = {0, 1, 5, 40}; w.begins = in[rnd(4)]; } break;
        case 5: what = "crash"; tell_all(XPLM_MSG_PLANE_CRASHED, NULL); break;
        case 6: what = off ? "on" : "off"; if (off) { CHECK(XPluginEnable(), "not enabled"); } else XPluginDisable(); off = !off; break;
        case 7: if (off) break; what = "aircraft loaded again"; load_again(); snprintf(sit.job.folder, sizeof sit.job.folder, "%sOutput/A380X situations", xp_root); break;
        case 8: what = tool ? "tool lets go" : "tool holds"; tool = !tool; s(path, 0, tool); break;
        case 9: what = "X-Plane is strange"; { const int no[] = {0, 0, 0, 1, 2}; w.refuse = no[rnd(5)]; } w.elsewhere = !rnd(4); w.again = (int)rnd(4) % 3; w.dislikes = dislikes[rnd(4)]; break;
        case 10: if (off) break; what = "automatic file"; sit.automatic.since = 1e6; break;
        case 11: if (off) break; what = "cockpit only"; ask(GATE, 1); break;
        case 12: if (off) break; what = "saved"; sit_ask_save("CHANCE"); break;
        default: if (off) break; what = "load"; { const int file[] = {0, 0, 0, GATE, GATE_APU}; ask(file[rnd(5)], 0); }
        }
        if (what) happened[n++ & 7] = what;
        was = sit_loading();
        lat = g(POS "latitude", 0); lon = g(POS "longitude", 0);
        frame(rnd(30) ? 0.05 : 0.4);
        loads += !was && sit_loading();
        if (g(path, 0) > 0 && !tool) {
            ++held_;
            CHECK(sit_loading() && sit.holds && !sit.on_ground && !sit.load.cockpit && g("sim/time/is_in_replay", 0) <= 0, "%d: held, phase %d, %s, after %s, %s, %s", i, sit.load.phase,
                  sit.status, happened[(n + 7) & 7], happened[(n + 6) & 7], happened[(n + 5) & 7]);
            CHECK(sit_distance_m(sit.lat, sit.lon, g(POS "latitude", 0), g(POS "longitude", 0)) < 1.0, "%d: held somewhere else after %s", i, happened[(n + 7) & 7]);
        }
        jump = sit_distance_m(lat, lon, g(POS "latitude", 0), g(POS "longitude", 0));
        if (began == starts && !other) CHECK(jump < (was || sit_loading() ? 6000.0 : 200.0), "%d: moved by %.0f m after %s, %s, %s", i, jump, happened[(n + 7) & 7], happened[(n + 6) & 7],
                                              happened[(n + 5) & 7]);
        if (!sit_loading()) CHECK(!g("sim/operation/override/override_pressurization", 0) && (off || !note() || sit.next[0]), "%d: %s", i, sit.status);
    }
    s("sim/time/paused", 0, 0); s("sim/time/is_in_replay", 0, 0); if (tool) s(path, 0, 0);
    w.refuse = w.elsewhere = w.again = 0; w.dislikes = NULL;
    if (off) XPluginEnable();
    for (i = 0; i < 4000 && (sit_loading() || i < 5); ++i) frame(0.05);
    CHECK(i < 3700, "a load without an end");
    given_back();
    CHECK(loads && held_ > 3, "%d loads, held in %d frames: nothing is proved", loads, held_);
}
/* X-Plane loads the aircraft again for the start and then begins somewhere else. The load ends, and the cockpit of that flight is
 * decided as always: cold and dark at a gate, although the aircraft was in the air when its plugins came back. */
static void cold_all_the_same(int k)
{
    int i;
    own_root(GATE);
    w.again = 3; w.elsewhere = k; ask(GATE, 0); frame(0.05); w.again = w.elsewhere = 0;
    for (i = 0; i < 1000 && (sit_loading() || !i); ++i) frame(0.05);
    CHECK(strstr(sit.status, k ? "X-Plane did not put the aircraft at the saved place. Nothing was loaded" : "Loaded: TEST"), "%s", sit.status);
    frames(6);
    if (k) CHECK(eln.mode == A380X_ELN_SPAWN_COLD_DARK && !eln.spawn_checks, "spawn %d, %d checks", eln.mode, eln.spawn_checks);
    given_back();
    if (!k) { frames(4); same_as(GATE); }
}
static long long serial(const char *name) { return sit.entry[line_of(name)].serial; }
static void rename_to(const char *from, const char *to)
{
    char a[SIT_PATH_ROOM], b[SIT_PATH_ROOM];
    size_t n;
    unsigned char *p;
    snprintf(a, sizeof a, "%s/%s%s", sit.job.folder, from, SIT_END); snprintf(b, sizeof b, "%s/%s%s", sit.job.folder, to, SIT_END);
    p = sit_disk_read(a, &n); CHECK(p && sit_disk_write(b, p, n), "%s", to); free(p); unlink(a);
}
static void around_a_load(int k)
{
    int i;
    own_root(k == 3 ? GATE : 0);
    if (k == 0) {                                          /* a file that has been loaded takes its turn again */
        long long was_;
        soon("AUTOSAVE 1"); soon("AUTOSAVE 2"); soon("AUTOSAVE 3");
        sit_ask_load(line_of("AUTOSAVE 1"), 0); load_ends(); CHECK(strstr(sit.status, "Loaded: AUTOSAVE 1"), "%s", sit.status);
        was_ = serial("AUTOSAVE 1");
        for (i = 0; i < 3; ++i) { sit.automatic.since = 1e6; frame(0.05); wait_file(); frame(0.05); }
        CHECK(serial("AUTOSAVE 1") > was_, "AUTOSAVE 1 is never used again");
    }
    if (k == 1) {                                          /* saved by hand, and X-Plane closed at once: "Continue" goes on from here */
        soon("AUTOSAVE 1"); frames(6); sit_ask_save("By hand"); wait_file(); frames(1);
        XPluginDisable();
        CHECK(there(SIT_LAST_NAME), "no last flight");
    }
    if (k == 2) {                                          /* renamed in the Finder with letters that the page does not take, and X-Plane loads the plugin again */
        static const char *const odd[] = {"M\xc3\xbcnchen + zur\xc3\xbc" "ck (2)", "50% A&B's [new], old"};
        for (i = 0; i < 2 && !bad; ++i) {
            rename_to(i ? odd[0] : "TEST 0", odd[i]);
            w.again = 1; sit_ask_load(line_of(odd[i]), 0); frame(0.05); w.again = 0;
            snprintf(sit.job.folder, sizeof sit.job.folder, "%sOutput/A380X situations", xp_root);
            frame(0.05); CHECK(sit_loading(), "%s: not gone on with", odd[i]);
            load_ends(); CHECK(strstr(sit.status, "Loaded: ") && strstr(sit.status, odd[i]), "%s", sit.status);
        }
    }
    if (k == 4) {                                          /* X-Plane refuses the start: it is heard why, and nobody listens afterwards */
        char *said;
        w.refuse = 1; xp_log_n = 0; ask(0, 0); frame(0.05); w.refuse = 0;
        said = strstr(xp_log, "X-Plane refused the start (answer 1): no such thing");
        CHECK(said && strstr(said + 9, "X-Plane refused the start (answer 1): no such thing"), "%s", xp_log);
        given_back();
    }
    if (k == 5) {                                          /* X-Plane stops the autopilot's plugin first; one that has been off for a while is not in the file */
        for (i = 0; i < 2; ++i) {
            char name[40];
            if (!i) { xp_plugin = XP_AUTOPILOT; afs_XPluginDisable(); xp_plugin = XP_AVIONICS; xp_there[XP_AUTOPILOT] = 0; }
            snprintf(name, sizeof name, "Autopilot %d", i); sit_ask_save(name); wait_file();
            CHECK(!sit_read_file(name) && sit_sec("AUTOPILOT") && !sit_sec("AUTOPILOT")->n == i, "%d: %s", i, sit.status); sit_forget();
            frames(6);
        }
    }
    if (k == 3) {                                          /* a pushback holds the aircraft: a flight on the ground cannot begin either */
        w.ground = 1; speed(0); frames(1);
        s("sim/operation/override/override_planepath", 0, 1); ask(GATE, 0); frame(0.05);
        CHECK(!starts && !sit_loading() && strstr(sit.status, "Another plugin moves the aircraft"), "%d starts: %s", starts, sit.status);
        s("sim/operation/override/override_planepath", 0, 0);
    }
}
/* Nobody knows what X-Plane's load factor, airspeed and controls do while the aircraft is held. The flight law must not run away by
 * them: when the aircraft is let go, elevator and trim stand where they stood in the file, and the law is what it was. */
static void law_of_the_held(int k)
{
    static const char *const trim = "sim/cockpit2/controls/elevator_trim";
    A380XFctlState file;
    double trimmed, off = 0.0, late = 0.0;
    int i;
    own_root(0);
    w.strange = k & 7; ask(0, 0); until(SIT_SETTLE);
    file = fctl.core; trimmed = g(trim, 0);
    if (k & 8) s("sim/joystick/yoke_pitch_ratio", 0, 0.3);                                           /* a stick that is not in the middle */
    for (i = 0; sit.load.phase == SIT_SETTLE && i < 2000; ++i) {
        w.n1[0] = i < 300 ? 20 : w.n1[0];                                                            /* it takes a while */
        frame(0.05);
        if (sit.load.phase != SIT_SETTLE) break;
        if (i > 20) off = fmax(off, fabs(fctl.out.pitch - file.last_pitch));
        late = fmax(late, fabs(g(trim, 0) - trimmed));
    }
    CHECK(i > 200 && file.fly.init && file.law == A380X_FCTL_LAW_NORMAL, "%d frames", i);
    CHECK(off < 0.02 && fabs(fctl.out.pitch - file.last_pitch) < 0.02, "elevator %.3f away while held, %.3f in the end", off, fctl.out.pitch - file.last_pitch);
    s("sim/joystick/yoke_pitch_ratio", 0, 0);
    CHECK(late < 0.002, "trim %.4f away", late);
    CHECK(fctl.way == FCTL_WAY_ARTSTAB && fctl.core.law == A380X_FCTL_LAW_NORMAL, "way %d, law %d", fctl.way, fctl.core.law);
    for (i = 0; i < 1000 && sit_loading(); ++i) frame(0.05);
    frame(0.05); given_back();
    CHECK(strstr(sit.status, "Loaded: TEST 0") && !strstr(sit.status, "not ready"), "%s", sit.status);
    frames(3); CHECK(fctl.core.law == A380X_FCTL_LAW_NORMAL && g("a380x/xp12/fcu/ap1_active", 0) > 0, "law %d", fctl.core.law);
}
/* The flight before was in the hands of somebody who pressed everything: nothing of it is left after the load. */
static void over_another(int k)
{
    const int to = (k & 3) == 3 ? GATE_APU : (k & 3) == 2 ? GATE : 0;
    own_root(to);
    hands(k, 300); frames(0.05 * (k % 9)); wait_file(); rat_was = 1;
    ask(to, 0); CHECK(sit_loading(), "%s", sit.status);
    listen();
    load_ends(); rat_was = 0;
    CHECK(strstr(sit.status, "Loaded: TEST"), "%s", sit.status);
    frames(9.95); ear_open = 0; ear_checks(to, in_load);
    same_as(to);
}
static void session_fbw(void)
{
    int k;
    scene = "FlyByWire";
    xp_there[XP_FLYBYWIRE] = 1; ((XpRef *)xp_add(A380X_WASM_OWNS_DATAREF, "int", 0))->v.i[0] = (int)A380X_WASM_OWNS_ELECTRICS;
    *lvar_of("A32NX_ELEC_AC_1_BUS_IS_POWERED") = 0; *lvar_of("A32NX_ELEC_AC_4_BUS_IS_POWERED") = 0; *lvar_of("A32NX_OVHD_APU_START_PB_IS_AVAILABLE") = 0;
    at_gate();
    for (k = 0; k < 4; ++k) branch("FlyByWire", fbw_session, k);
}
static void all_cockpits(void (*f)(int), int from, int to, const char *name) { int k; for (k = from; k <= to; ++k) branch(name, f, k); branches_end(); }
static void session(void (*f)(void))
{
    fflush(stdout); ++kids;
    if (!(kid[0].p = fork())) { kids = bad = 0; f(); while (kids) kid_ends(); fflush(stdout); _exit(bad > 99 ? 99 : bad); }
    kid_ends();
}

/* ---- the same aircraft begins a new flight: X-Plane says XPLM_MSG_AIRPORT_LOADED and nothing else, and nothing of the last flight acts in the new one ---- */
static double sum(const char *name, int n) { double all = 0; int i; for (i = 0; i < n; ++i) all += g(name, i); return all; }
static void flies(void)
{
    int i;
    begin(51.0, -1.0, 900.0, 90.0, 85.0, 0, 1);
    for (i = 0; i < 4; ++i) { s("sim/cockpit2/engine/actuators/mixture_ratio", i, 1); s(ENG "ENGN_mixt", i, 1); }
    s_all("sim/cockpit2/fuel/fuel_tank_pump_on", 9, 1);
}
static void new_flight(int k)
{
    double fuel, pumps;
    int i;
    s("sim/time/sim_speed_actual", 0, 1); s("sim/cockpit2/engine/actuators/throttle_ratio", 0, 0);
    if (k == 0) {                                             /* cold and dark at the gate, then in the air */
        flies(); frames(30);
        CHECK(g("a380x/xp12/elec/pb/bat1", 0) == 1 && g("a380x/xp12/elec/pb/bat_ess", 0) == 1 && g("a380x/xp12/adirs/ir1_knob", 0) == 1, "in the air without batteries and inertial references");
        return;
    }
    if (k == 1) {                                             /* a cockpit preset of the gate runs */
        begin(51.4706, -0.4619, 25.0, 90.0, 0.0, 1, 0); for (i = 0; i < 4; ++i) s("sim/cockpit2/engine/actuators/mixture_ratio", i, 0);
        s("sim/flightmodel/controls/parkbrake", 0, 1); frames(15); s("a380x/xp12/elec/preset/expedited", 0, 0); press("a380x/xp12/elec/preset/1"); frames(8); CHECK(g("a380x/xp12/elec/preset/active", 0) == 1, "it does not run: %g, step %g", g("a380x/xp12/elec/preset/active", 0), g("a380x/xp12/elec/preset/step", 0));
        flies(); frames(1); pumps = sum("sim/cockpit2/fuel/fuel_tank_pump_on", 9); frames(60);
        CHECK(g("a380x/xp12/elec/preset/active", 0) == 0 && sum("sim/cockpit2/fuel/fuel_tank_pump_on", 9) >= pumps && g("a380x/xp12/adirs/ir1_knob", 0) == 1, "a preset switches the flying aircraft off");
        return;
    }
    press("a380x/xp12/fire/eng2_pb_toggle"); press("a380x/xp12/ovhd/pb/jettison_arm"); press("a380x/xp12/ovhd/pb/jettison_active");
    a380x_failure_set(a380x_failure_find(29000), 1); a380x_failure_arm(a380x_failure_find(29001), A380X_ARM_AFTER_S, 60);        /* GREEN leaks, YELLOW will */
    cpda.provider = CPDA_DEMO; cpd_receive(&cpda.c, "EGTT", "telex", "SEE YOU", cpda_now(), cpda_utc()); cpda.c.events |= CPD_EV_RING; frames(40);         /* the line behind the closed valve runs dry */
    CHECK(g("a380x/xp12/fire/eng2_pb", 0) == 1 && g("sim/operation/override/override_mixture", 0) == 1 && glare.atc_pending && cpda.c.msg[0].id, "the last flight is not as it should be: %g %g %d %d", g("a380x/xp12/fire/eng2_pb", 0), g("sim/operation/override/override_mixture", 0), glare.atc_pending, (int)cpda.c.msg[0].id);
    if (k == 2) {
        flies(); frames(5); fuel = sum("sim/flightmodel/weight/m_fuel", 9); frames(60);
        CHECK(!g("sim/operation/override/override_mixture", 0), "a pushbutton of the last flight stops engine 2");
        CHECK(fuel - sum("sim/flightmodel/weight/m_fuel", 9) < 400, "%.0f kg of fuel are gone in a minute", fuel - sum("sim/flightmodel/weight/m_fuel", 9));
    } else {                                                  /* on a runway, engines running */
        w.cruise_n1 = 20.0; begin(50.85, -0.55, 25.0, 270.0, 0.0, 1, 1); frames(15);
        CHECK(a380x_fms_phase(&fmsa_fms) == A380X_FMS_PHASE_PREFLIGHT, "FROM and TO cannot be entered: phase %d", (int)a380x_fms_phase(&fmsa_fms));
    }
    CHECK(!glare.atc_pending && !cpda.c.msg[0].id, "a message of the last flight");
    CHECK(!a380x_failures_active(&i, 1) && !a380x_failure_armed(a380x_failure_find(29001), NULL) && hyda.model.c[0].leaked_l == 0, "a failure of the last flight: %d", a380x_failures_active(&i, 1) ? i : 0);
}

static void replay(int k)   /* the pilot looks at a landing again while the aircraft waits for its take-off */
{
    static const char *const ref[] = {"sim/time/is_in_replay", "sim/operation/prefs/replay_mode"};
    int i;
    (void)k;
    begin(50.85, -0.55, 25.0, 270.0, 0.0, 1, 1); w.cruise_n1 = 20; frames(10); fmsa_plane_loaded(); fmsa_fms.initialized = 0; frames(2);
    for (i = 0; i < 2; ++i) s(ref[i], 0, 1);
    w.ground = 0; w.cruise_n1 = 60; place(50.85, -0.5, 900.0); speed(85); frames(30);
    for (i = 0; i < 2; ++i) s(ref[i], 0, 0);
    w.ground = 1; w.cruise_n1 = 20; place(50.85, -0.55, 25.0); speed(0); show(); frames(3);
    CHECK(a380x_fms_phase(&fmsa_fms) == A380X_FMS_PHASE_PREFLIGHT, "the flight management has flown the recorded flight: phase %d", (int)a380x_fms_phase(&fmsa_fms));
}

/* ---- the sessions ---- */
static const int cockpits[] = {0, 3, 25, 46, 57, 85};
static void session_gate(void)
{
    scene = "gate"; at_gate(); plan(); frames(2); branch("goes on", goes_on, GATE);
    branch("goes on", goes_on, GATE_WEATHER); branch("goes on", goes_on, GATE_APU);
    branches_end();
}
static void session_cruise(void)
{
    static const int strange[] = {0, 1, 2, 4, 8, 12};
    int i;
    scene = "cruise"; in_cruise();
    if (from >= 0) { all_cockpits(goes_on, from, till, "goes on"); return; }
    for (i = 0; i < ARRAY_LEN(cockpits); ++i) branch("goes on", goes_on, cockpits[i]);
    branches_end();
    branch("comes back", comes_back, GATE); branch("every byte", every_byte, 7); branch("costs", costs, 0); branch("by itself", by_itself, 0);
    branch("messages", messages, 0);
#ifdef TCAL_AXES_MAX
    branch("own throttle", own_throttle, 80);
#endif
    branch("refused", refused, 0);
    branch("nobody loads", nobody_loads, 0);
    for (i = SIT_SCENERY; i <= SIT_FLY; ++i) branch("replay", in_replay, i);
    for (i = 0; i < 6; ++i) branch("around", around_a_load, i);
    for (i = 0; i < 2; ++i) branch("cold", cold_all_the_same, i);
    for (i = 0; i < ARRAY_LEN(strange); ++i) branch("held", law_of_the_held, strange[i]);
    for (i = 0; i < 3; ++i) { branch("over", over_another, 4 + i); branch("chance", by_chance, 15 + 3 * i); }
    branch("comes back", comes_back, 0); branch("again", again, 1); branch("again", again, 2);
    for (i = 0; i < 9; ++i) branch("goes wrong", goes_wrong, i);
    for (i = SIT_START; i <= SIT_FLY; ++i) branch("switched off", switched_off, i);
    for (i = 1; i < 4; ++i) branch("new flight", new_flight, i);
    branch("replay", replay, 0);
}
static void session_cold(void)
{
    int i;
    scene = "cold"; at_gate();
    if (from >= 0) { all_cockpits(comes_back, from, till, "comes back"); return; }
    for (i = 0; i < ARRAY_LEN(cockpits); ++i) branch("comes back", comes_back, cockpits[i]);
    for (i = 0; i < 3; ++i) { branch("over", over_another, 9 + i); branch("chance", by_chance, 6 + 2 * i); }
    branch("comes back", comes_back, GATE); branch("comes back", comes_back, GATE_WEATHER); branch("comes back", comes_back, GATE_APU);
    branch("cockpit only", cockpit_only, GATE_WEATHER);
    for (i = 0; i < 3; ++i) branch("with less", with_less, i);
    branch("new flight", new_flight, 0);
}
int main(int argc, char **argv)
{
    if (argc < 3) { puts("test_situation_plugin <empty folder> <test_data/navdata> [DataRefs.txt or -] [first cockpit, last cockpit]"); return 2; }
    folder = argv[1]; navdata = argv[2]; datarefs = argc > 3 && strcmp(argv[3], "-") ? argv[3] : NULL;
    if (argc > 5) { from = atoi(argv[4]); till = atoi(argv[5]); }
    setvbuf(stdout, NULL, _IOFBF, 1 << 16);
    if (from < 0) session(session_gate);
    session(session_cruise);
    if (!bad) session(session_cold);
    if (!bad && from < 0) session(session_fbw);
    if (bad) printf("SITUATIONS WITH THE WHOLE PLUGIN: %d FAILED\n", bad);
    else if (from < 0) printf("situations with the whole plugin: %d cockpits go on as if nothing had been, all ways to fail end safely (%s)\n",
        (int)ARRAY_LEN(cockpits) + 3, datarefs ? "types of DataRefs.txt" : "any types");
    else printf("cockpits %d to %d go on as if nothing had been\n", from, till);
    return bad != 0;
}
