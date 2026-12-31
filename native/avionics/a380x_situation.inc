/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_situation.inc: saves the whole flight to one file and loads it again (docs/SITUATIONS.md). This part: the values, the
 * saving, the automatic files and the hooks of a380x_avionics.c; a380x_situation_use.inc loads, a380x_situation_ui.inc is
 * what the pilot has of it. Last include of a380x_avionics.c, so it sees every static of it.
 * Main thread: copies. Worker thread: packing and the disk. */
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
#if !defined(_WIN32)
#include <unistd.h>
#endif
#include "a380x_mfd_page_fpln_rev.h"
#include "a380x_situation_disk.h"
#include "a380x_situation_place.h"
#include "a380x_situation_load.h"
#include "a380x_situation_start.h"
#include "a380x_situation_table.h"    /* made from situation_avionics.txt by tools/build_situation_table.py: av_module */
#include "a380x_situation_values.h"   /* made from situation_xplane_values.txt: sit_values[] {use, name} */
#include "a380x_situation.h"

enum {
    SR_LAT, SR_LON, SR_ELEV, SR_PSI, SR_THETA, SR_PHI, SR_X, SR_Y, SR_Z, SR_VX, SR_VY, SR_VZ, SR_P, SR_Q, SR_R, SR_QUAT,
    SR_WIND_DIR, SR_WIND_MS, SR_IAS, SR_GS, SR_AGL, SR_ALT, SR_GROUND, SR_ZULU_S, SR_ZULU_DAY, SR_CLOCK_PC,
    SR_PAUSED, SR_REPLAY, SR_CRASHED, SR_BUSY, SR_PATH, SR_OVR_CABIN, SR_CABIN_FT, SR_CABIN_FPM, SR_ACF, SR_LIVERY,
    SR_WEATHER, SR_N1, SR_GEAR, SR_FLAPS, SR_SLATS, SR_COUNT
};
static const char *const sit_ref_names[SR_COUNT] = {
    "sim/flightmodel/position/latitude", "sim/flightmodel/position/longitude", "sim/flightmodel/position/elevation",
    "sim/flightmodel/position/psi", "sim/flightmodel/position/theta", "sim/flightmodel/position/phi",
    "sim/flightmodel/position/local_x", "sim/flightmodel/position/local_y", "sim/flightmodel/position/local_z",
    "sim/flightmodel/position/local_vx", "sim/flightmodel/position/local_vy", "sim/flightmodel/position/local_vz",
    "sim/flightmodel/position/P", "sim/flightmodel/position/Q", "sim/flightmodel/position/R", "sim/flightmodel/position/q",
    "sim/weather/aircraft/wind_now_direction_degt", "sim/weather/aircraft/wind_now_speed_msc",
    "sim/flightmodel/position/indicated_airspeed", "sim/flightmodel/position/groundspeed", "sim/flightmodel/position/y_agl",
    "sim/cockpit2/gauges/indicators/altitude_ft_pilot", "sim/flightmodel/failures/onground_any", "sim/time/zulu_time_sec",
    "sim/time/zulu_date_days", "sim/time/use_system_time", "sim/time/paused",
    "sim/time/is_in_replay", "sim/flightmodel2/misc/has_crashed", "sim/graphics/scenery/async_scenery_load_in_progress",
    "sim/operation/override/override_planepath", "sim/operation/override/override_pressurization",
    "sim/cockpit/pressure/cabin_altitude_actual_ft", "sim/cockpit/pressure/cabin_vvi_actual_fpm",
    "sim/aircraft/view/acf_relative_path", "sim/aircraft/view/acf_livery_path", "sim/weather/region/weather_source",
    "sim/flightmodel/engine/ENGN_N1_", "sim/flightmodel2/gear/deploy_ratio", "sim/flightmodel/controls/flaprat",
    "sim/flightmodel/controls/slatrat"
};

enum { SIT_COMMANDS = 4 };
typedef struct {                      /* what the worker gets; it touches nothing else and calls nothing of X-Plane */
    char folder[1100], name[SIT_NAME_ROOM], header[800];
    char never[SIT_NAME_ROOM];        /* files that take turns: not this one, it is being loaded */
    int write, turn, automatic, ok, entries, files;       /* write 0: only the list */
    unsigned char *av, *efb, *afs;
    size_t afs_n;
    SitBuf values;
    SitEntry entry[SIT_LIST_MAX];
} SitJob;
static struct {
    XPLMDataRef ref[SR_COUNT], value_ref[ARRAY_LEN(sit_values)], afs_ref;
    XPLMDataTypeID type[SR_COUNT];
    XPLMCommandRef pause_on, pause_off, command[SIT_COMMANDS];
    pthread_t thread;
    int runs;                         /* the worker has the job; done: it has finished with it */
    atomic_int done;
    SitJob job;
    SitEntry entry[SIT_LIST_MAX];
    int entries, files, want_list;
    int wish;                         /* a key to load, pressed before the folder has been read: 1 the last flight, 2 the pilot's own file */
    double wish_s;                    /* its age: a load that comes much later would be a surprise */
    unsigned rev, seen[2];            /* of the list (0: not read yet), and what each tablet has of it */
    char status[300], later[SIT_NAME_ROOM];   /* status has room for the longest name with everything sit_end can say of it;
                                       * later: the pilot's file, asked for while another one was being written */
    unsigned char *afs;               /* the autopilot's block, once a second: its plugin stops before this one */
    size_t afs_n, afs_room;
    int afs_gone;                     /* so many times it was not there */
    double afs_t;
    SitAuto automatic;
    double last_saved;                /* seconds since a file that "Continue" may take */
    int minutes, not_saved;           /* the setting as last read; the pilot knows that the automatic files fail */
    unsigned minutes_rev;
    int flown;                        /* in the air since this flight began */
    /* the load (a380x_situation_use.inc) */
    SitLoad load;
    unsigned char *file;
    SitSection sec[SIT_MAX_SECTIONS];
    int secs;
    char head[SIT_HEAD_TEXT], loading[SIT_NAME_ROOM], next[SIT_NAME_ROOM];   /* next: goes on after the plugin was loaded again */
    SitRead av, efb;
    SitMotion place;
    double lat, lon, elev, pqr[3], ias;
    int on_ground, look_for_note, again, crashed, holds, check_hold, pause_again, waits, real_weather;
    int fbw_wait, ap_off;             /* FlyByWire's quick mode is on; the autopilot did not take its block */
    int spawn;                        /* sit_guard has stopped the decision between cold and dark and ready */
    A380XFctlState law;               /* the flight law and the trim as in the file, for the frames in which the aircraft is held */
    float trim;
    int way;                          /* the law's way to X-Plane's controls that was seen to work before the load, + 1; 0: none */
    double fbw_t, still;
    float moving[7];
} sit;

static double sr(int k)
{
    XPLMDataRef r = sit.ref[k];
    XPLMDataTypeID t = sit.type[k];
    return t & xplmType_Double ? XPLMGetDatad(r) : t & xplmType_Float ? (double)XPLMGetDataf(r) : t & xplmType_Int ? XPLMGetDatai(r) : 0.0;
}
static void sr_set(int k, double v)
{
    XPLMDataRef r = sit.ref[k];
    XPLMDataTypeID t = sit.type[k];
    if (t & xplmType_Double) XPLMSetDatad(r, v);
    else if (t & xplmType_Float) XPLMSetDataf(r, (float)v);
    else if (t & xplmType_Int) XPLMSetDatai(r, (int)v);
}
static void sit_log(const char *text)
{
    char line[440];
    snprintf(line, sizeof line, "A380X SITUATION: %s\n", text);
    XPLMDebugString(line);
}
static void sit_status(const char *text)   /* only on the pages of the situations */
{
    snprintf(sit.status, sizeof sit.status, "%s", text);
    a380x_efb_touch();
}
static void sit_say(A380XEfbTell kind, const char *text)   /* also as a message on the tablets, which is shorter: whole sentences only */
{
    enum { SHOWN = 160 };
    char shown[SHOWN];
    size_t n = strlen(text);
    sit_status(text);
    sit_log(text);
    while (n >= SHOWN) { do --n; while (n && strncmp(text + n, ". ", 2)); if (!n) n = SHOWN - 1; }
    snprintf(shown, sizeof shown, "%.*s", (int)n, text);
    a380x_efb_tell(kind, shown);
}
static int sit_minutes(void)   /* 0: off */
{
    const unsigned rev = a380x_efb_settings_revision() + 1;      /* 0: never read */
    if (sit.minutes_rev != rev) {
        int m = atoi(a380x_efb_setting("CONFIG_XP_SITUATION_MINUTES", "5"));
        sit.minutes = m < 0 ? 0 : m > 20 ? 20 : m;
        sit.minutes_rev = rev;
    }
    return sit.minutes;
}
static const A380XFplnPlan *sit_plan(void) { return fmsa_fpln ? a380x_fpln_plan(fmsa_fpln, A380X_PLAN_ACTIVE) : NULL; }
static int sit_has_plan(void) { const A380XFplnPlan *p = sit_plan(); return p && p->pri.dest_icao[0]; }
static int sit_loading(void) { return sit.load.phase != SIT_IDLE; }
static long sit_process(void)
{
#if defined(_WIN32)
    return (long)GetCurrentProcessId();
#else
    return (long)getpid();
#endif
}

/* ---- values of X-Plane, by name ---- */
enum { SIT_NUM_MAX = 1024 };
static union { double d[SIT_NUM_MAX]; float f[SIT_NUM_MAX]; int32_t i[SIT_NUM_MAX]; } sit_num;
static void sit_ref_save(SitBuf *b, const char *name, XPLMDataRef r)
{
    XPLMDataTypeID t = r ? XPLMGetDataRefTypes(r) : 0;
    int n;
    if (t & xplmType_FloatArray) {
        n = XPLMGetDatavf(r, NULL, 0, 0);
        n = XPLMGetDatavf(r, sit_num.f, 0, n > SIT_NUM_MAX ? SIT_NUM_MAX : n);
        if (n > 0) sit_value_put(b, name, 'f', (uint32_t)n, sit_num.f);
    } else if (t & xplmType_IntArray) {
        n = XPLMGetDatavi(r, NULL, 0, 0);
        n = XPLMGetDatavi(r, sit_num.i, 0, n > SIT_NUM_MAX ? SIT_NUM_MAX : n);
        if (n > 0) sit_value_put(b, name, 'i', (uint32_t)n, sit_num.i);
    } else if (t & xplmType_Double) {
        sit_num.d[0] = XPLMGetDatad(r);
        sit_value_put(b, name, 'd', 1, sit_num.d);
    } else if (t & xplmType_Float) {
        sit_num.f[0] = XPLMGetDataf(r);
        sit_value_put(b, name, 'f', 1, sit_num.f);
    } else if (t & xplmType_Int) {
        sit_num.i[0] = XPLMGetDatai(r);
        sit_value_put(b, name, 'i', 1, sit_num.i);
    }
}
static void sit_ref_load(XPLMDataRef r, const SitNamed *v)   /* in the type that X-Plane has now; one number that is none: nothing */
{
    const XPLMDataTypeID t = r ? XPLMGetDataRefTypes(r) : 0;
    const int n = (int)v->count;
    int k;
    if (!t || v->kind == 'b' || n < 1 || n > SIT_NUM_MAX) return;
    for (k = 0; k < n; ++k) {
        const double d = sit_value_num(v, (uint32_t)k, NAN);
        if (!isfinite(d)) return;
        if (t & xplmType_FloatArray) sit_num.f[k] = (float)d;
        else if (t & xplmType_IntArray) sit_num.i[k] = (int32_t)lround(fmax(-2e9, fmin(2e9, d)));
        else sit_num.d[k] = d;
    }
    if (t & xplmType_FloatArray) {
        k = XPLMGetDatavf(r, NULL, 0, 0);
        XPLMSetDatavf(r, sit_num.f, 0, n < k ? n : k);
    } else if (t & xplmType_IntArray) {
        k = XPLMGetDatavi(r, NULL, 0, 0);
        XPLMSetDatavi(r, sit_num.i, 0, n < k ? n : k);
    } else if (n > 1) return;
    else if (t & xplmType_Double) XPLMSetDatad(r, sit_num.d[0]);
    else if (t & xplmType_Float) XPLMSetDataf(r, (float)sit_num.d[0]);
    else if (t & xplmType_Int) XPLMSetDatai(r, (int)lround(fmax(-2e9, fmin(2e9, sit_num.d[0]))));
}
static double sit_ref_num(XPLMDataRef r, int k)   /* number k of a value of any type, as it is now */
{
    const XPLMDataTypeID t = r ? XPLMGetDataRefTypes(r) : 0;
    float f = 0.0f;
    int i = 0;
    if (t & xplmType_FloatArray) { XPLMGetDatavf(r, &f, k, 1); return (double)f; }
    if (t & xplmType_IntArray) { XPLMGetDatavi(r, &i, k, 1); return i; }
    return k ? 0.0 : t & xplmType_Double ? XPLMGetDatad(r) : t & xplmType_Float ? (double)XPLMGetDataf(r) : t & xplmType_Int ? XPLMGetDatai(r) : 0.0;
}
static int sit_value_index(const char *name)
{
    int i;
    for (i = 0; i < ARRAY_LEN(sit_values); ++i) if (!strcmp(sit_values[i].name, name)) return i;
    return -1;
}

/* ---- the worker ---- */
static int sit_write_file(SitJob *j, const SitEntry *all, int n, SitEntry *made)
{
    SitBuf b = {0}, s = {0};
    char path[SIT_PATH_ROOM], head[SIT_HEAD_TEXT];
    long long serial = 0;
    int i, ok;
    for (i = 0; i < n; ++i) if (all[i].serial > serial) serial = all[i].serial;
    if (j->turn) sit_turn(j->turn, all, n, j->never, j->name);
    snprintf(head, sizeof head, "name=%s\nserial=%lld\n%s", j->name, serial + 1, j->header);
    sit_file_begin(&b, head, 4);
    sit_file_section(&b, "VALUES", 1, j->values.p, j->values.n);
    sit_write(&s, &av_module, j->av);
    if (!s.bad) sit_file_section(&b, "AVIONICS", 1, s.p, s.n);
    s.n = 0;
    sit_write(&s, a380x_efb_situation_module(), j->efb);
    if (!s.bad) sit_file_section(&b, "TABLET", 1, s.p, s.n);
    sit_file_section(&b, "AUTOPILOT", 1, j->afs, j->afs_n);
    sit_file_end(&b);
    ok = !b.bad && !s.bad && !j->values.bad && sit_path(j->folder, j->name, SIT_END, path) && sit_disk_write(path, b.p, b.n);
    if (ok) sit_entry(made, j->name, head);
    free(b.p); free(s.p);
    return ok;
}
static void sit_work(SitJob *j)
{
    SitEntry *all, *more, made;
    int n, i;
    if (j->write) sit_mkdir(j->folder);
    n = sit_disk_list(j->folder, &all);
    if (j->write && (j->ok = sit_write_file(j, all, n, &made))) {     /* the list with the new file, without a second look */
        for (i = 0; i < n && !sit_same(all[i].name, made.name); ++i) ;
        if (i == n && (more = (SitEntry *)realloc(all, (size_t)(n + 1) * sizeof *all)) != NULL) { all = more; ++n; }
        if (i < n) all[i] = made;
    }
    j->entries = n ? sit_list(all, n, j->entry) : 0;
    j->files = n;
    free(all);
}
static void *sit_worker(void *p)
{
    sit_work((SitJob *)p);
    atomic_store(&sit.done, 1);
    return NULL;
}
static void sit_take(void)   /* main thread: the list and the result of a job that has ended */
{
    const SitJob *j = &sit.job;
    char text[160];
    memcpy(sit.entry, j->entry, sizeof sit.entry);
    sit.entries = j->entries; sit.files = j->files;
    ++sit.rev;
    if (!j->write) { a380x_efb_touch(); return; }
    snprintf(text, sizeof text, j->ok ? "Saved: %s" : "Not saved: %s. The disk is full or the folder cannot be written", j->name);
    if (j->automatic && j->ok == !sit.not_saved) { sit_status(text); sit_log(text); }   /* no news every few minutes */
    else sit_say(j->ok ? A380X_EFB_STATUS : A380X_EFB_NOTICE, text);
    sit.not_saved = !j->ok;
}
static void sit_join(void)
{
    if (!sit.runs) return;
    pthread_join(sit.thread, NULL);
    sit.runs = 0;
    atomic_store(&sit.done, 0);
    sit_take();
}
static int sit_start_worker(int write)   /* 0: the computer has no thread for it */
{
    sit.job.write = write; sit.job.ok = 0;
    atomic_store(&sit.done, 0);
    sit.runs = !pthread_create(&sit.thread, NULL, sit_worker, &sit.job);
    return sit.runs;
}

/* ---- save ---- */
static const char *const sit_doors[] = {"a380x/xp12/cabin/shade", "a380x/xp12/cabin/bin"};   /* of A380XDoors, which may start after us */
static void sit_put_text(SitBuf *b, const char *group, int k, const char *text)
{
    char name[SIT_MAX_NAME];
    if (!text || !*text) return;
    snprintf(name, sizeof name, "%s/%d", group, k);
    sit_value_put(b, name, 'b', (uint32_t)strlen(text), text);
}
static void sit_values_save(SitBuf *b)
{
    const double v[3] = {sr(SR_VX), sr(SR_VY), sr(SR_VZ)};
    char name[SIT_MAX_NAME], ident[8] = "";
    double lat, lon;
    SitAxes a;
    SitMotion m;
    int i;
    for (i = 0; i < ARRAY_LEN(sit_values); ++i) sit_ref_save(b, sit_values[i].name, sit.value_ref[i]);
    sit_axes(&a, XPLMWorldToLocal, sr(SR_LAT), sr(SR_LON), sr(SR_ELEV));
    sit_motion_save(&m, &a, sr(SR_PSI), sr(SR_THETA), sr(SR_PHI), v, sr(SR_WIND_DIR), sr(SR_WIND_MS));
    sit_value_put_d(b, "place/lat", sr(SR_LAT)); sit_value_put_d(b, "place/lon", sr(SR_LON)); sit_value_put_d(b, "place/elev", sr(SR_ELEV));
    sit_value_put_d(b, "place/psi", m.psi); sit_value_put_d(b, "place/theta", m.theta); sit_value_put_d(b, "place/phi", m.phi);
    sit_value_put_d(b, "place/north", m.air[0]); sit_value_put_d(b, "place/east", m.air[1]); sit_value_put_d(b, "place/down", m.air[2]);
    sit_value_put_d(b, "place/p", sr(SR_P)); sit_value_put_d(b, "place/q", sr(SR_Q)); sit_value_put_d(b, "place/r", sr(SR_R));
    sit_value_put_d(b, "place/ias", sr(SR_IAS)); sit_value_put_d(b, "place/ground", sr(SR_GROUND) > 0);
    sit_value_put_d(b, "time/day", sr(SR_ZULU_DAY)); sit_value_put_d(b, "time/second", sr(SR_ZULU_S));
    sit_value_put_d(b, "weather/source", sr(SR_WEATHER));
    sit_value_put_d(b, "cabin/ft", sr(SR_CABIN_FT)); sit_value_put_d(b, "cabin/fpm", sr(SR_CABIN_FPM));
    sit_ref_save(b, "gear", sit.ref[SR_GEAR]);
    for (i = 0; i < a380x_failure_count(); ++i) {          /* by id: a later version may have other rows */
        float at = 0.0f;
        const int mode = a380x_failure_armed(i, &at), on = a380x_failure_state(i) == A380X_FAIL_ACTIVE;
        const double f[3] = {on, mode, at};
        if (!on && !mode) continue;
        snprintf(name, sizeof name, "failure/%d", a380x_failure_id(i));
        sit_value_put(b, name, 'd', 3, f);
    }
    for (i = 0; i < ARRAY_LEN(sit_doors); ++i) sit_ref_save(b, sit_doors[i], XPLMFindDataRef(sit_doors[i]));
    for (i = 0; i < 6; ++i) sit_put_text(b, "deselected", i, a380x_mfd_position_deselected(i));
    if (a380x_mfd_position_monitor_fix(ident, &lat, &lon)) {
        sit_put_text(b, "monitor", 0, ident);
        sit_value_put_d(b, "monitor/lat", lat); sit_value_put_d(b, "monitor/lon", lon);
    }
    sit_value_put_d(b, "ett", a380x_mfd_fpln_ett());
    for (i = 0; i < MFD_SIDE_COUNT; ++i) sit_put_text(b, "mfd", i, a380x_mfd_active_uri(&mfda_mfd, (MfdSide)i));
}
static int sit_afs_there(void)
{
    if (!sit.afs_ref) sit.afs_ref = XPLMFindDataRef(A380X_AFS_SITUATION_DATAREF);
    return sit.afs_ref && afsl_active();
}
static void sit_afs_keep(void)   /* a value of A380XAFS: asking for its size makes the block, reading takes it */
{
    int n = sit_afs_there() ? XPLMGetDatab(sit.afs_ref, NULL, 0, 0) : 0;
    if (n <= 0 || n > 1 << 20) {
        if (++sit.afs_gone > 3) sit.afs_n = 0;         /* not only stopped a moment before this plugin: what it did long ago is not this flight */
        return;
    }
    sit.afs_gone = 0;
    if ((size_t)n > sit.afs_room) {
        unsigned char *q = (unsigned char *)realloc(sit.afs, (size_t)n + 4096);
        if (!q) return;
        sit.afs = q; sit.afs_room = (size_t)n + 4096;
    }
    n = XPLMGetDatab(sit.afs_ref, sit.afs, 0, n);
    sit.afs_n = n > 0 ? (size_t)n : 0;
}
static const char *sit_no_save(void)   /* why the flight cannot be saved now; NULL: it can */
{
    if (sit_loading()) return "A situation is being loaded";
    if (sr(SR_REPLAY) > 0) return "Not possible in a replay";
    if (sr(SR_CRASHED) > 0) return "Not possible: the aircraft has crashed";
    if (sr(SR_GROUND) > 0 && sr(SR_GS) > 15.0) return "Not possible while rolling fast. Wait until airborne or slower";
    return NULL;
}
/* Something to go on with: an aircraft that was only started and closed again must not take the place of the flight before. */
static int sit_worth(void) { return sit.flown || sr(SR_GROUND) <= 0 || sit_has_plan(); }
static void sit_header(char *out, size_t size)   /* for people and for the list; only airac decides something at a load */
{
    const A380XFplnPlan *plan = sit_plan();
    const A380XNavCycle *c = fmsa_nav ? a380x_nav_cycle(fmsa_nav) : NULL;
    const char *f = fmsa_fms.plans[A380X_FMS_PLAN_ACTIVE].flight_number;
    char flight[16];
    int i, xp = 0, xplm = 0;
    XPLMHostApplicationID host;
    XPLMGetVersions(&xp, &xplm, &host);
    for (i = 0; f[i] > 31 && i < (int)sizeof flight - 1; ++i) flight[i] = f[i];
    flight[i] = 0;
    snprintf(out, size, "from=%s\nto=%s\nflight=%s\nground=%d\nalt_ft=%d\nstd=%d\nias_kt=%d\nphase=%d\nzulu_s=%d\nday=%d\nsaved=%lld\n"
             "airac=%s\nlayout=%08x\nxplane=%d\n", plan ? plan->pri.origin_icao : "", plan ? plan->pri.dest_icao : "", flight,
             sr(SR_GROUND) > 0, (int)lround(sr(SR_ALT)), refs.side[0].baro_std != 0, (int)lround(sr(SR_IAS)), published.flight_phase,
             (int)sr(SR_ZULU_S), (int)sr(SR_ZULU_DAY), (long long)time(NULL), c && c->valid ? c->airac : "", SIT_LAYOUT, xp);
}
/* now: the file is written when this returns (before a load, and when the plugin stops). NULL: it is on its way, or written */
static const char *sit_save(const char *name, int turn, int automatic, int now)
{
    const SitModule *efb = a380x_efb_situation_module();
    SitJob *j = &sit.job;
    const char *why = sit_no_save();
    unsigned char *q;
    if (why) return why;
    if (sit.runs && !atomic_load(&sit.done) && !now) return "The last file is still being written. Please try again";
    sit_join();
    if (!j->av) j->av = (unsigned char *)malloc(sit_snapshot_size(&av_module));        /* kept: no page faults at the next file */
    if (!j->efb) j->efb = (unsigned char *)malloc(sit_snapshot_size(efb));
    sit_afs_keep();
    if ((q = (unsigned char *)realloc(j->afs, sit.afs_n + 1)) != NULL) j->afs = q;
    if (!j->av || !j->efb || !q) return "Not possible: the computer is out of memory";
    snprintf(j->name, sizeof j->name, "%s", name);
    j->turn = turn; j->automatic = automatic;
    sit_header(j->header, sizeof j->header);
    j->values.n = 0; j->values.bad = 0;
    sit_values_save(&j->values);
    j->afs_n = sit.afs_n;
    if (j->afs_n) memcpy(j->afs, sit.afs, j->afs_n);
    sit_snapshot(&av_module, j->av);
    sit_snapshot(efb, j->efb);
    if (automatic && turn != SIT_TURN_BEFORE) sit.last_saved = 0.0;
    if (!now && sit_start_worker(1)) return NULL;
    j->write = 1;                                      /* at once, or without a thread */
    sit_work(j);
    sit_take();
    return j->ok ? NULL : "The disk is full or the folder cannot be written";
}
static void sit_name_now(char *out, size_t size)   /* "EGLL-OMDB FL330 23DEC 1210" for a file the pilot gives no name */
{
    const A380XFplnPlan *p = sit_plan();
    char when[16], where[12], first[SIT_NAME_ROOM];
    SitEntry e;
    int n;
    memset(&e, 0, sizeof e);
    e.ground = sr(SR_GROUND) > 0; e.std = refs.side[0].baro_std; e.alt_ft = (int)lround(sr(SR_ALT));
    sit_where(&e, where, sizeof where);
    sit_when((long long)time(NULL), when, sizeof when);
    if (p && p->pri.origin_icao[0] && p->pri.dest_icao[0])
        snprintf(first, sizeof first, "%.4s-%.4s %s %s", p->pri.origin_icao, p->pri.dest_icao, where, when);
    else snprintf(first, sizeof first, "%s %s", where, when);
    if (!sit_name(first, out, size)) snprintf(out, size, "FLIGHT %s", when);
    snprintf(first, sizeof first, "%s", out);
    for (n = 2; n < 100 && sit_exists(sit.job.folder, out); ++n) snprintf(out, size, "%.50s %d", first, n);   /* never over another one */
}

#include "a380x_situation_use.inc"
#include "a380x_situation_ui.inc"

/* ---- hooks of a380x_avionics.c ---- */
static void sit_auto(double dt)
{
    const int in_air = sr(SR_GROUND) <= 0, stands = sr(SR_PAUSED) > 0 || sr(SR_REPLAY) > 0;
    int due;
    if (in_air && sr(SR_AGL) > 30.0) sit.flown = 1;
    due = sit_auto_due(&sit.automatic, stands ? 0.0 : dt, sit_minutes(), in_air, sr(SR_AGL) * 3.28084, sr(SR_GS) * 1.94384, sit_has_plan());
    if (due && sit_save(SIT_AUTO_GROUND_NAME, due == SIT_AUTO_FLIGHT ? SIT_TURN_AUTOSAVE : SIT_TURN_NONE, 1, 0))
        sit.automatic.since = 60.0 * sit_minutes() - 15.0;                              /* not now: again in a moment */
}
/* The last call of flight_loop: everything of this frame is done, X-Plane's flight model comes next. dt: real seconds */
static void sit_update(double dt)
{
    if (atomic_load(&sit.done)) sit_join();
    if (sit.later[0] && !sit.runs) sit_ask_save(sit.later);
    if (sit.want_list && !sit.runs) { sit.want_list = 0; if (!sit_start_worker(0)) { sit_work(&sit.job); sit_take(); } }   /* without a thread: at once */
    if (sit.wish && (sit.rev || (sit.wish_s += dt) > 20.0)) sit_ask_wish();
    sit.last_saved += dt;
    sit_load_check();
    if (sit_loading()) { sit_load_frame(dt); return; }                                  /* nothing after it: X-Plane may have loaded us again */
    sit_path_free();                                                                    /* only a load holds the aircraft */
    if ((sit.afs_t += dt) >= 1.0) { sit.afs_t = 0.0; sit_afs_keep(); }
    if (sit.fbw_wait) sit_fbw(dt);
    sit_auto(dt);
}
static void sit_message(int message, const void *param)   /* first in XPluginReceiveMessage */
{
    if (message == XPLM_MSG_AIRPORT_LOADED || (message == XPLM_MSG_PLANE_LOADED && !param)) {
        sit.again = 1;
        if (!sit_loading()) sit.flown = 0;
    } else if (message == XPLM_MSG_PLANE_CRASHED) sit.crashed = 1;
    else if (message == XPLM_MSG_WILL_WRITE_PREFS && sit.last_saved > 5.0 && sit_worth()) sit_save(SIT_LAST_NAME, 0, 1, 0);
}
static void sit_disable(void)   /* first in XPluginDisable: X-Plane's values can still be read, the autopilot's plugin has stopped */
{
    if (sit_loading()) sit_load_stop();
    else if (sit.last_saved > 5.0 && sit_worth()) sit_save(SIT_LAST_NAME, 0, 1, 1);
    sit_release();
    sit.look_for_note = 1; sit.wish = 0;
}
static void sit_init(void)   /* at the end of XPluginStart */
{
    char root[1024] = "";
    int i;
    for (i = 0; i < SR_COUNT; ++i) {
        sit.ref[i] = XPLMFindDataRef(sit_ref_names[i]);
        sit.type[i] = sit.ref[i] ? XPLMGetDataRefTypes(sit.ref[i]) : 0;
    }
    for (i = 0; i < ARRAY_LEN(sit_values); ++i) {
        XPLMDataRef r = XPLMFindDataRef(sit_values[i].name);
        sit.value_ref[i] = r && XPLMCanWriteDataRef(r) ? r : NULL;
    }
    sit.pause_on = XPLMFindCommand("sim/operation/pause_on");
    sit.pause_off = XPLMFindCommand("sim/operation/pause_off");
    XPLMGetSystemPath(root);
    snprintf(sit.job.folder, sizeof sit.job.folder, "%sOutput/A380X situations", root);
    sit.last_saved = 1000.0;
    sit.want_list = 1;
    sit_note_look();
    sit_ui_init();
}
static void sit_stop(void)   /* XPluginStop, before anything is freed */
{
    if (sit.runs) pthread_join(sit.thread, NULL);
    sit_ui_stop();
    sit_forget();
    free(sit.job.av); free(sit.job.efb); free(sit.job.afs); free(sit.job.values.p); free(sit.afs);
    memset(&sit, 0, sizeof sit);
}
