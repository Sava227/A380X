/* SPDX-License-Identifier: GPL-3.0-or-later
 * Aircraft Check, X-Plane's side of a380x_check.h: the facts for the flyPad's page (part "check" of a380x_efb.h,
 * xp-kit-flypad/src/settings/Check.tsx), one line for the pilot when the aircraft's files are from different versions, and the
 * report Output/A380X-XP12_report.txt when the pilot asks for it: on the page, in X-Plane's aircraft menu or with
 * a380x/xp12/check/report. It only reads. Once a second it looks who holds the controls; everything else, X-Plane's Log.txt too,
 * only while the page is open or a report is written.
 * Unity-build include of a380x_avionics.c after everything it asks. */
#include <time.h>
#if APL
#include <unistd.h>
#endif
#include "../a380x_version.h"
#include "a380x_check.h"
#include "a380x_prefs_file.h"

#define CHK_REPORT "Output/A380X-XP12_report.txt"
#define CHK_SCRIPTS "Resources/plugins/FlyWithLua/Scripts/"
#if IBM
#define CHK_SYSTEM_FOLDER "win_x64"
#define CHK_HELPER "A380XDisplayHost.exe"
#elif LIN
#define CHK_SYSTEM_FOLDER "lin_x64"
#define CHK_HELPER "A380XDisplayHost"
#else
#define CHK_SYSTEM_FOLDER "mac_x64"
#define CHK_HELPER "A380XDisplayHost"
#endif

static struct {
    ChkFacts facts;
    ChkRow row[CHKR_COUNT];
    ChkLog log;
    ChkPrivate hidden;
    XPLMDataRef flight_s, wasm_running, sound_on;
    XPLMCommandRef command;
    XPLMMenuID menu;
    int menu_item;
    FILE *file, *out;                /* Log.txt while it is read, the report while it is written */
    long at;                         /* so much of Log.txt has been read */
    int log_read;                    /* 1 to its end, -1 it cannot be read */
    double open[2];                  /* seconds the page of each tablet still counts as open */
    double next, since, span;        /* s until the next look, since the last one; s that `frames` have taken */
    double silent, fewer;            /* s that A380XWasm is there without running modules, with fewer than before */
    int frames, told, mixed, looked, modules_here;                     /* mixed: files of different versions, the tablets' status bar says so; looked: the rows are of now */
    int wanted, aloud, written;      /* a report is wanted, by a command: say it too; written: 1 done, -1 failed */
    char when[8], scripts[96];
} chk;

static void chk_log(const char *text) { XPLMDebugString("A380X check: "); XPLMDebugString(text); XPLMDebugString("\n"); }

/* ---- The files around this plugin; up: 1 its own folder, 2 A380XAvionics, 3 plugins, 4 the aircraft ---- */
static int chk_beside(char *path, size_t size, int up, const char *file)
{
    char plugin[1024] = "";
    XPLMGetPluginInfo(XPLMGetMyID(), NULL, plugin, NULL, NULL);
    while (up-- > 0) {
        char *slash = strrchr(plugin, '/'), *back = strrchr(plugin, '\\');
        if (back > slash) slash = back;
        if (!slash) return 0;
        *slash = 0;
    }
    return snprintf(path, size, "%s/%s", plugin, file) < (int)size;
}
static int chk_in_x_plane(char *path, size_t size, const char *file)
{
    char root[1024] = "";
    XPLMGetSystemPath(root);
    return root[0] && snprintf(path, size, "%s%s", root, file) < (int)size;
}
static int chk_there(const char *path) { FILE *f = fopen(path, "rb"); if (f) fclose(f); return f != NULL; }

/* The display helper says its version only in its own log, and not at all when it cannot start: the version is in its program file. */
static void chk_look_at_helper(ChkPart *p)
{
    static const char mark[] = A380X_VERSION_MARK;
    char path[1200];
    FILE *f = chk_beside(path, sizeof path, 1, CHK_HELPER) ? fopen(path, "rb") : NULL;
    long size = 0;
    char *all = NULL;
    p->state = CHK_ABSENT;
    if (!f) return;
    if (!fseek(f, 0, SEEK_END) && (size = ftell(f)) > 0 && size < 64 << 20 && !fseek(f, 0, SEEK_SET) && (all = malloc((size_t)size + 1))
        && fread(all, 1, (size_t)size, f) == (size_t)size) {
        const char *end = all + size;
        all[size] = 0;
        p->state = CHK_ON;
        for (const char *s = all; (s = memchr(s, mark[0], (size_t)(end - s))) != NULL; ++s)
            if ((size_t)(end - s) >= sizeof mark && !memcmp(s, mark, sizeof mark - 1)) { snprintf(p->version, sizeof p->version, "%s", s + sizeof mark - 1); break; }
    }
    free(all);
    fclose(f);
}
static void chk_look_at_plugin(ChkPart *p, const char *signature)
{
    const XPLMPluginID id = XPLMFindPluginBySignature(signature);
    char text[1024] = "";
    const char *version = NULL;
    p->state = id == XPLM_NO_PLUGIN_ID ? CHK_ABSENT : XPLMIsPluginEnabled(id) ? CHK_ON : CHK_OFF;
    p->version[0] = 0;
    if (p->state == CHK_ABSENT) return;
    XPLMGetPluginInfo(id, NULL, NULL, NULL, text);
    for (const char *s = text; (s = strstr(s, A380X_VERSION_BEHIND)) != NULL; ++s) version = s + sizeof A380X_VERSION_BEHIND - 1;
    if (version && !strchr(version, ' ')) snprintf(p->version, sizeof p->version, "%s", version);
}
static void chk_look_at_parts(ChkFacts *f)
{
    f->version = A380X_VERSION;
    f->part[CHKP_AVIONICS].state = CHK_ON;
    snprintf(f->part[CHKP_AVIONICS].version, sizeof f->part[0].version, "%s", A380X_VERSION);
    for (int k = CHKP_AVIONICS + 1; k < CHKP_COUNT; ++k) chk_look_at_plugin(&f->part[k], chk_plugins[k].signature);
}
/* Once, ten seconds into the first flight: nobody sees a line while X-Plane loads. */
static void chk_tell_mixed(void)
{
    static const char text[] = "The A380X's files are from different versions. " CHK_REPAIR;
    char line[600] = "different versions: this plugin " A380X_VERSION;
    if (chk.told || !chk.flight_s || XPLMGetDataf(chk.flight_s) < 10.f) return;
    chk.told = 1;
    chk_look_at_parts(&chk.facts);
    if (!(chk.mixed = chk_mixed(&chk.facts))) return;
    for (int k = 0; k <= CHKP_COUNT; ++k) if (chk_part_differs(&chk.facts, k)) {
        const char *version = k < CHKP_COUNT ? chk.facts.part[k].version : chk.facts.helper.version;
        const size_t n = strlen(line);
        snprintf(line + n, sizeof line - n, ", %s %s", k < CHKP_COUNT ? chk_plugins[k].file : CHK_HELPER, version[0] ? version : "older, without a version");
    }
    chk_log(line);
#if (APL || IBM) && defined(A380X_XPKIT)
    if ((xpkit_advice && strstr(xpkit_advice, "Repair")) || (xpkit_advised && strstr(xpkit_advised, "Repair"))) return;        /* the displays have just asked for the same */
#endif
    XPLMSpeakString(text);
    a380x_efb_tell(A380X_EFB_NOTICE, text);
}

/* ---- The facts ---- */
static void chk_time(double *held, int now, double dt) { *held = now ? *held + dt : 0.; }
/* Once a second, also with the page closed: only what lasts is another add-on's hold. dt: s since the last look, one at most, for
 * nobody has looked while X-Plane was loading something. */
static void chk_watch(ChkFacts *f, double dt)
{
    const int modules_fly = wasm_owned(A380X_WASM_OWNS_FLIGHT_CONTROLS);
    const int there = wasm_owns.plugin != XPLM_NO_PLUGIN_ID && XPLMIsPluginEnabled(wasm_owns.plugin);
    if (!chk.wasm_running) chk.wasm_running = XPLMFindDataRef("a380x/wasm/running");
    f->modules = there && chk.wasm_running ? XPLMGetDatai(chk.wasm_running) : 0;
    if (f->modules > f->modules_most) f->modules_most = f->modules;
    if (!there || f->modules > 0) chk.silent = 0.; else if (!fctl_rawi(FCTLR_PAUSED)) chk.silent += dt;    /* they start with the first frame that is not paused */
    chk_time(&chk.fewer, f->modules > 0 && f->modules < f->modules_most, dt);
    f->replay = fctl_rawi(FCTLR_REPLAY) != 0;
    chk_time(&f->held, fctl.ready && !f->replay && !modules_fly && !fctl.channel_free, dt);
    chk_time(&f->thrust_held, !f->replay && fcu.override_throttle && XPLMGetDatai(fcu.override_throttle) && !fcu.own_throttle && !fcu_thrust_link.lease
             && !afsl_athr_driving() && !xpap_athr_driving() && !wasm_owned(A380X_WASM_OWNS_ENGINES), dt);
    chk_time(&f->steer_held, !f->replay && fctl_rawi(FCTLR_OVR_STEER) && !fctl.own_steer, dt);
    f->law_ready = fctl.ready;
    f->law_on = fctl.laws_on || modules_fly;
    f->law_followed = fctl.way != FCTL_WAY_NONE;
}
static void chk_look_at_navdata(ChkFacts *f)
{
    const time_t now = time(NULL);
    const struct tm *utc = gmtime(&now);
    const A380XNavCycle *c;
    A380XNavStats st;
    f->nav = CHK_NAV_UNKNOWN;
    if (!fmsa_nav || !fmsa_nav_loaded) return;
    a380x_nav_stats(fmsa_nav, &st);
    f->nav = st.waypoints > 0 && st.navaids > 0 ? CHK_NAV_THERE : CHK_NAV_NONE;
    f->nav_partly = st.custom_fix != st.custom_nav || st.custom_awy != st.custom_nav;
    f->airac[0] = 0;
    if (f->nav == CHK_NAV_THERE && (c = a380x_nav_cycle(fmsa_nav)) != NULL) {
        f->nav_custom = c->from_custom_data;
        if (c->valid) snprintf(f->airac, sizeof f->airac, "%s", c->airac);
        f->until[0] = c->exp_year; f->until[1] = c->exp_month; f->until[2] = c->exp_day;
    }
    if (utc) { f->today[0] = utc->tm_year + 1900; f->today[1] = utc->tm_mon + 1; f->today[2] = utc->tm_mday; }
}
static void chk_look_at_plugins(ChkFacts *f)
{
    int lua = 0;
    f->others = 0;
    for (int k = 0; k < XPLMCountPlugins(); ++k) {
        const XPLMPluginID id = XPLMGetNthPlugin(k);
        char signature[1024] = "";
        XPLMGetPluginInfo(id, NULL, NULL, signature, NULL);
        if (!XPLMIsPluginEnabled(id) || !strncmp(signature, "org.a380x.", 10) || !strcmp(signature, chk_plugins[CHKP_AFS].signature)) continue;
        ++f->others;
        lua |= !strncmp(signature, "CarstenLynker.FlyWithLua", 24);
    }
    snprintf(f->scripts, sizeof f->scripts, "%s", lua ? chk.scripts : "");
    f->resting = hsh.other;
}
static void chk_collect(ChkFacts *f)
{
    int sdk, i;
    XPLMHostApplicationID host;
    XPLMGetVersions(&f->xplane, &sdk, &host);
    chk_look_at_parts(f);
    chk.mixed = chk_mixed(f);
    f->autopilot = afsl_active() ? CHK_AP_RUNS : afsl.refused_logged ? CHK_AP_REFUSED : CHK_AP_WAITING;
#if (APL || IBM) && defined(A380X_XPKIT)
    f->displays = xpkit_native_selected ? CHK_DU_CHOSEN : xpkit_web == XPKIT_WEB_NONE ? CHK_DU_SIMPLE
        : xpkit_web == XPKIT_WEB_RUNNING && xpkit_sup.first_frame_at > 0. ? CHK_DU_RUN
        : xpkit_sup.retries ? CHK_DU_STOPS : xpkit_sup.lost_at > 0. ? CHK_DU_AGAIN : CHK_DU_STARTING;
    f->restarts = xpkit_sup.restarts + xpkit_sup.retries;
    f->advice = xpkit_advice ? xpkit_advice : xpkit_advised;
#endif
    if (wasm_owns.plugin == XPLM_NO_PLUGIN_ID) f->systems = chk.modules_here ? CHK_SYS_NOT_LOADED : CHK_SYS_NOT_HERE;
    else if (!XPLMIsPluginEnabled(wasm_owns.plugin)) f->systems = CHK_SYS_OFF;
    else if (f->modules <= 0) f->systems = chk.silent > 90. ? CHK_SYS_SILENT : CHK_SYS_STARTING;       /* on a slow disk they need a while */
    else f->systems = chk.fewer > CHK_HOLD ? CHK_SYS_STOPPED : wasm_owns.mask ? CHK_SYS_RUN : CHK_SYS_REST;
    chk_look_at_navdata(f);
    f->detents = fcu_thrust.calibrated;
    f->lever_used = tcal.used.on;
    f->lever_off = tcal.saved && !tcal.used.on;
    f->lever_unreadable = tcal.unreadable && !tcal.saved;              /* it may have been made again since */
    f->lever_trouble = tcal_trouble();                                 /* reads the axes, also for the next lines */
    for (i = f->levers = 0; i < tcal.count; ++i)
        f->levers += tcal.raw[i] >= 0.f && (tcal.assigned[i] == 4 || (tcal.assigned[i] >= 20 && tcal.assigned[i] <= 23));
    f->callouts = aur.loaded;
    f->callouts_all = AUR_COUNT - (aur.sample[AUR_TERRAIN_AHEAD].data ? 0 : 1);                         /* that file is no part of the aircraft */
    f->pack = fbs.pack.nclip > 0;
    f->clips_all = fbs.pack.nclip;
    for (i = f->clips = 0; i < fbs.pack.nclip; ++i) f->clips += fbs.clip[i].data != NULL;
    f->sound_on = !chk.sound_on || XPLMGetDatai(chk.sound_on);
    f->textures = texset.set == TEXSET_2K ? 2 : texset.set == TEXSET_FULL ? 1 : 0;
    f->texture_mb = texset.mb;
    chk_look_at_plugins(f);
#ifdef A380X_CRASH_PARTS_INC                                           /* the crash memory is part of this build */
    f->ended = crash.last.end == CM_NORMAL ? CHK_END_NORMAL : crash.last.end == CM_NOT_OURS ? CHK_END_ELSEWHERE : crash.last.end == CM_OURS ? CHK_END_OURS : CHK_END_UNKNOWN;
    f->ended_after = (double)crash.last.seconds / 60.;
    f->ended_in = crash.last.part;
#endif
}

/* ---- X-Plane's Log.txt, 128 kB per frame at most, from where the last look ended ---- */
static void chk_read_log(void)
{
    static char piece[131072];
    char path[1200];
    size_t n;
    if (!chk.file) {
        chk.file = chk_in_x_plane(path, sizeof path, "Log.txt") ? fopen(path, "rb") : NULL;
        if (chk.file && fseek(chk.file, chk.at, SEEK_SET)) { fclose(chk.file); chk.file = NULL; }
        if (!chk.file) { chk.log_read = -1; return; }
        chk.log_read = 0;
    }
    n = fread(piece, 1, sizeof piece, chk.file);
    chk_log_feed(&chk.log, piece, n);
    chk.at += (long)n;
    if (n < sizeof piece) { clearerr(chk.file); chk.log_read = 1; }    /* its end for now: X-Plane goes on writing */
}

/* ---- The report ---- */
static const struct { const char *title, *folder, *names; int count; double scale; int decimals; } chk_values[] = {
    {"FLIGHT", NULL, NULL, 0, 0., 0},
    {"Flight phase of the warning computer, 1 to 12", "a380x/xp12/avionics/", "flight_phase", 1, 1., 0},
    {"Flight phase of the FMS", "a380x/xp12/fms/", "flight_phase", 1, 1., 0},
    {"On the ground, paused, replay, speed of time", "sim/", "flightmodel/failures/onground_any time/paused time/is_in_replay time/sim_speed", 1, 1., 0},
    {"Time of day, local and UTC, h", "sim/time/", "local_time_sec zulu_time_sec", 1, 1. / 3600., 1},
    {"Position, degrees", "sim/flightmodel/position/", "latitude longitude", 1, 1., 3},
    {"Height above sea and ground, ft", "sim/flightmodel/position/", "elevation y_agl", 1, 3.28084, 0},
    {"Airspeed, kt, and vertical speed, ft/min", "sim/flightmodel/position/", "indicated_airspeed vh_ind_fpm", 1, 1., 0},
    {"Pitch, bank, true heading, degrees", "sim/flightmodel/position/", "theta phi psi", 1, 1., 1},
    {"Weight and fuel, t", "sim/flightmodel/weight/", "m_total m_fuel_total", 1, 0.001, 1},
    {"View, VR", "sim/graphics/", "view/view_type VR/enabled", 1, 1., 0},
    {"AUTOPILOT AND FLIGHT CONTROLS", NULL, NULL, 0, 0., 0},
    {"AP 1, AP 2, FD, A/THR armed, active", "a380x/xp12/fcu/", "ap1_active ap2_active fd_active athr_armed athr_active", 1, 1., 0},
    {"LOC, APPR, LAND, landing capability", "a380x/xp12/fcu/", "loc_active approach_active land_active land_capability", 1, 1., 0},
    {"FMA, columns 1 to 4", "a380x/xp12/avionics/", "fma_a1a2 fma_a3 fma_b1 fma_c1 fma_d1d2", 1, 1., 0},
    {"Laws: normal, law, mode, protections, orders of the AP", "a380x/xp12/fbw/", "normal_law law mode protections afs_flies", 1, 1., 0},
    {"Stick and pedals: pitch, roll, yaw", "sim/joystick/", "yoke_pitch_ratio yoke_roll_ratio yoke_heading_ratio", 1, 1., 2},
    {"X-Plane's override of the stick: all, pitch, roll, yaw", "sim/operation/override/",
        "override_joystick override_joystick_pitch override_joystick_roll override_joystick_heading", 1, 1., 0},
    {"Override of artstab, surfaces, all, autopilot", "sim/operation/override/",
        "override_artstab override_control_surfaces override_flightcontrol override_autopilot", 1, 1., 0},
    {"Override of throttles, wheel steering, brakes", "sim/operation/override/", "override_throttles override_wheel_steer override_toe_brakes", 1, 1., 0},
    {"ENGINES", NULL, NULL, 0, 0., 0},
    {"N1, percent", "sim/flightmodel2/engines/", "N1_percent", 4, 1., 1},
    {"Master switches, ENG START selector", "", "sim/cockpit2/engine/actuators/mixture_ratio a380x/xp12/eng_start/selector", 4, 1., 0},
    {"Thrust levers, degrees", "a380x/xp12/thrust/", "tla_1 tla_2 tla_3 tla_4", 1, 1., 1},
    {"X-Plane's throttle handles", "sim/cockpit2/engine/actuators/", "throttle_ratio", 4, 1., 3},
    {"FADEC mode, A/THR switched off, engines held", "a380x/xp12/thrust/", "fadec_mode athr_disabled engine_override", 1, 1., 0},
    {"APU running", "sim/cockpit2/electrical/", "APU_running", 1, 1., 0},
    {"SWITCHES AND SYSTEMS", NULL, NULL, 0, 0., 0},
    {"BAT 1, ESS, 2, APU", "a380x/xp12/elec/pb/", "bat1 bat_ess bat2 bat_apu", 1, 1., 0},
    {"EXT PWR 1 to 4", "a380x/xp12/elec/pb/", "ext1 ext2 ext3 ext4", 1, 1., 0},
    {"GEN 1 to 4, APU GEN A, B", "a380x/xp12/elec/pb/", "gen1 gen2 gen3 gen4 apu_gen_a apu_gen_b", 1, 1., 0},
    {"Power on AC 1 to 4, ESS, DC 1, 2, ESS", "a380x/xp12/elec/bus/",
        "ac1_powered ac2_powered ac3_powered ac4_powered ac_ess_powered dc1_powered dc2_powered dc_ess_powered", 1, 1., 0},
    {"Hydraulics green, yellow, psi", "a380x/xp12/hyd/", "green/pressure_psi yellow/pressure_psi", 1, 1., 0},
    {"IR 1 to 3: selector, then in NAV", "a380x/xp12/adirs/", "ir1_mode ir2_mode ir3_mode ir1_nav_valid ir2_nav_valid ir3_nav_valid", 1, 1., 0},
    {"Landing gear lever down, parking brake", "sim/", "cockpit2/controls/gear_handle_down flightmodel/controls/parkbrake", 1, 1., 0},
    {"Flap lever, configuration", "a380x/xp12/flaps/", "handle_index conf_index", 1, 1., 0},
    {"Speed brake lever, ground spoilers armed", "a380x/xp12/speedbrake/", "handle_position ground_spoilers_armed", 1, 1., 2},
    {"Autobrake chosen, armed, antiskid", "a380x/xp12/center_right/", "autobrake_selected autobrake_armed antiskid_on", 1, 1., 0},
    {"Nose wheel steering on, degrees", "a380x/xp12/steering/", "active nose_deg", 1, 1., 0},
    {"DISPLAYS AND FLYBYWIRE'S MODULES", NULL, NULL, 0, 0., 0},
    {"Display helper, PFD left, right, errors", "a380x/xp12/xpkit/", "helper_running captain_active first_officer_active errors", 1, 1., 0},
    {"Modules running, what they run (bits)", "a380x/wasm/", "running owns", 1, 1., 0},
    {"Their time in a frame, ms", "a380x/wasm/", "ms_per_frame", 1, 1., 2}};
/* The flyPad's settings that may be read by others. Names, codes, addresses and free text are not in this list. */
static const char *const chk_settings[] = {"CONFIG_USING_METRIC_UNIT", "CONFIG_A380X_DISPLAY_RATE", "CONFIG_HEAD_SHAKE", "CONFIG_TAXI_CAMERA", "CONFIG_COPILOT_CALLOUTS", "CONFIG_ALIGN_TIME",
    "CONFIG_SELF_TEST_TIME", "CONFIG_BOARDING_RATE", "REFUEL_RATE_SETTING", "CONFIG_INIT_BARO_UNIT", "ISIS_BARO_UNIT_INHG", "ISIS_METRIC_ALTITUDE", "AUTO_STEP_CLIMB",
    "REALISTIC_TILLER_ENABLED", "FO_SYNC_EFIS_ENABLED", "CONFIG_A380X_FWC_RADIO_AUTO_CALL_OUT_PINS", "CONFIG_ACCEL_ALT", "CONFIG_THR_RED_ALT", "CONFIG_ENG_OUT_ACCEL_ALT",
    "CONFIG_ATIS_SRC", "CONFIG_METAR_SRC", "CONFIG_TAF_SRC", "PAUSE_AT_TOD", "PAUSE_AT_TOD_DISTANCE", "EFB_UI_THEME", "EFB_USING_AUTOBRIGHTNESS", "EFB_AUTO_OSK",
    "EFB_LANGUAGE", "EFB_AUTOFILL_CHECKLISTS", "SOUND_EXTERIOR_MASTER", "SOUND_INTERIOR_ENGINE", "SOUND_INTERIOR_WIND"};

/* The only way into the file. */
__attribute__((format(printf, 1, 2))) static void chk_put(const char *format, ...)
{
    char line[1024], clean[1200];
    va_list args;
    va_start(args, format);
    if (vsnprintf(line, sizeof line, format, args) >= (int)sizeof line) chk_cut(line, sizeof line);
    va_end(args);
    chk_clean(&chk.hidden, line, clean, sizeof clean);
    fprintf(chk.out, "%s\n", clean);
}
static void chk_title(const char *title) { chk_put("%s", ""); chk_put("%s", title); }
/* The account's or the computer's name: the variable itself, or the last folder of it */
static void chk_hide_last(ChkPrivate *p, const char *value, const char *as)
{
    const char *name = value;
    for (; value && *value; ++value) if ((*value == '/' || *value == '\\') && value[1]) name = value + 1;
    chk_hide_name(p, name, as);
}
static void chk_hide_variable(ChkPrivate *p, const char *variable, const char *as)
{
#if IBM                                                                /* X-Plane writes UTF-8, getenv gives Windows' own code page: both */
    wchar_t name[24], wide[260];
    char text[780];
    const DWORD n = MultiByteToWideChar(CP_UTF8, 0, variable, -1, name, 24) ? GetEnvironmentVariableW(name, wide, 260) : 0;
    if (n && n < 260 && WideCharToMultiByte(CP_UTF8, 0, wide, -1, text, sizeof text, NULL, NULL)) chk_hide_last(p, text, as);
#endif
    chk_hide_last(p, getenv(variable), as);
}
static void chk_hide_all(ChkPrivate *p)
{
    static const char *const names[] = {"USER", "LOGNAME", "USERNAME", "HOME", "USERPROFILE"},
        *const codes[] = {"CONFIG_OVERRIDE_SIMBRIEF_USERID", "CONFIG_HOPPIE_USERID", "CONFIG_SAI_LOGON_KEY"};
    char text[256] = "";
    memset(p, 0, sizeof *p);
    XPLMGetSystemPath(p->root);
    chk_hide(p, cpda.code[0], "[code]");
    chk_hide(p, cpda.code[1], "[code]");
    chk_hide(p, a380x_simbrief_pilot_id(), "[code]");
    for (int i = 0; i < 3; ++i) { chk_decode(a380x_efb_setting(codes[i], ""), text, sizeof text); chk_hide(p, text, "[code]"); }
    chk_hide_callsign(p, cpda.callsign);
    chk_hide_home(p, p->root);
    for (int i = 0; i < 5; ++i) chk_hide_variable(p, names[i], "[name]");
    chk_hide_variable(p, "COMPUTERNAME", "[computer]");
#if APL
    if (!gethostname(text, sizeof text - 1)) { text[strcspn(text, ".")] = 0; chk_hide_name(p, text, "[computer]"); }      /* "Freds-MacBook-Pro.local" */
#endif
}
static void chk_put_values(void)
{
    for (size_t k = 0; k < sizeof chk_values / sizeof *chk_values; ++k) {
        char text[200] = "", path[120];
        if (!chk_values[k].names) { chk_title(chk_values[k].title); continue; }
        for (const char *name = chk_values[k].names, *end; *name; name = end + strspn(end, " ")) {
            double v[4] = {0};
            float real[4] = {0};
            int whole[4] = {0}, n = 1;
            XPLMDataRef r;
            XPLMDataTypeID type;
            end = name + strcspn(name, " ");
            snprintf(path, sizeof path, "%s%.*s", chk_values[k].folder, (int)(end - name), name);
            r = XPLMFindDataRef(path);
            type = r ? XPLMGetDataRefTypes(r) : xplmType_Unknown;
            if (type & (xplmType_FloatArray | xplmType_IntArray)) {
                n = chk_values[k].count;
                if (type & xplmType_FloatArray) XPLMGetDatavf(r, real, 0, n); else XPLMGetDatavi(r, whole, 0, n);
                for (int i = 0; i < n; ++i) v[i] = type & xplmType_FloatArray ? (double)real[i] : whole[i];
            } else if (type & xplmType_Double) v[0] = XPLMGetDatad(r);
            else if (type & xplmType_Float) v[0] = (double)XPLMGetDataf(r);
            else if (type & xplmType_Int) v[0] = XPLMGetDatai(r);
            else { chk_list(text, sizeof text, "-"); continue; }
            for (int i = 0; i < n; ++i) {
                char one[40];
                snprintf(one, sizeof one, "%.*f", chk_values[k].decimals, v[i] * chk_values[k].scale);
                chk_list(text, sizeof text, one);
            }
        }
        chk_put("  %-56s %s", chk_values[k].title, text);
    }
}
static void chk_put_settings(void)
{
    int set = 0;
    chk_title("SETTINGS OF THE FLYPAD, as far as they have been changed");
    for (size_t k = 0; k < sizeof chk_settings / sizeof *chk_settings; ++k) {
        const char *value = a380x_efb_setting(chk_settings[k], NULL);
        char text[64];
        if (!value) continue;
        chk_decode(value, text, sizeof text);
        chk_put("  %-44s %s", chk_settings[k], text);
        ++set;
    }
    if (!set) chk_put("  none");
    chk_put("  %-44s %s", "SimBrief ID", a380x_simbrief_pilot_id()[0] ? "set" : "not set");
    chk_put("  %-44s %s", "ACARS codes: Hoppie, SayIntentions", cpda.code[0][0] ? cpda.code[1][0] ? "set, set" : "set, not set" : cpda.code[1][0] ? "not set, set" : "not set, not set");
}
static void chk_put_plugins(void)
{
    chk_title("PLUGINS");
    for (int k = 0; k < XPLMCountPlugins(); ++k) {
        const XPLMPluginID id = XPLMGetNthPlugin(k);
        char name[1024] = "";
        XPLMGetPluginInfo(id, name, NULL, NULL, NULL);
        chk_put("  %s %s", XPLMIsPluginEnabled(id) ? "on " : "off", name[0] ? name : "(without a name)");
    }
}
static void chk_put_lines(const char *title, const ChkLine *ring, int size, int count)
{
    chk_title(title);
    if (!count) chk_put("  none");
    for (int i = count > size ? count - size : 0; i < count; ++i) {
        const ChkLine *l = &ring[i % size];
        if (l->skipped) chk_put("  ... %d more of this kind ...", l->skipped);
        chk_put("  %s", l->text);
    }
}
/* The last lines of a text file; the first of them may be cut off, so it is left out unless the file begins with it. */
static void chk_put_file(const char *title, const char *path, int lines)
{
    static char text[24576];
    FILE *f = fopen(path, "rb");
    size_t n = 0;
    long size;
    char *from, *end;
    chk_title(title);
    if (f && !fseek(f, 0, SEEK_END) && (size = ftell(f)) >= 0 && !fseek(f, size > (long)sizeof text - 1 ? size - ((long)sizeof text - 1) : 0, SEEK_SET))
        n = fread(text, 1, sizeof text - 1, f);
    if (f) fclose(f);
    while (n && isspace((unsigned char)text[n - 1])) --n;
    text[n] = 0;
    if (!n) { chk_put("  %s", f ? "empty" : "no such file"); return; }
    for (from = text + n; from > text && lines > 0;) if (*--from == '\n' && !--lines) ++from;
    if (from == text && n == sizeof text - 1) from = (end = strchr(text, '\n')) != NULL ? end + 1 : text + n;
    for (; from; from = end) {
        if ((end = strchr(from, '\n'))) *end++ = 0;
        from[strcspn(from, "\r")] = 0;
        chk_put("  %s", from);
    }
}
static void chk_write(void)
{
    static const char *const part_state[] = {"not loaded", "switched off", "on"};
    const ChkFacts *f = &chk.facts;
    const ChkLog *l = &chk.log;
    const time_t now = time(NULL);
    const struct tm *local = localtime(&now);
    char path[1200], report[1200], part[1210], text[64] = "", prefs[1024] = "", *slash;
    chk.wanted = 0; chk.written = -1;
    chk_hide_all(&chk.hidden);
    chk.out = chk_in_x_plane(report, sizeof report, CHK_REPORT) ? a380x_prefs_begin(report, part, sizeof part) : NULL;
    if (chk.out) {
        if (local) { strftime(text, sizeof text, "%Y-%m-%d %H:%M", local); strftime(chk.when, sizeof chk.when, "%H:%M", local); }
        chk_put("A380X-XP12, REPORT OF THE AIRCRAFT CHECK");
        chk_put("Send it together with Log.txt from X-Plane's folder. This file holds no names, codes or folders; Log.txt names folders of this computer.");
        chk_put("%s", "");
        chk_put("Aircraft          %s", f->version);
        chk_put("Written           %s, %.0f min after X-Plane was started, %.0f min into the flight", text, (double)XPLMGetElapsedTime() / 60.,
                chk.flight_s ? (double)XPLMGetDataf(chk.flight_s) / 60. : 0.);
        if (l->xplane[0]) chk_put("X-Plane           %s", l->xplane); else chk_put("X-Plane           %d.%d.%d", f->xplane / 1000, f->xplane / 100 % 10, f->xplane / 10 % 10);
        chk_put("System            %s", l->system[0] ? l->system : CHK_SYSTEM_FOLDER);
        chk_put("Processor         %s", l->cpu[0] ? l->cpu : "not known");
        chk_put("Graphics card     %s", l->card[0] ? l->card : "not known");
        if (l->driver[0]) chk_put("Its driver        %s", l->driver);
        if (l->ram_mb > 0. || l->card_mb > 0.) chk_put("Memory            %.0f GB, for graphics %.1f GB", l->ram_mb / 1024., l->card_mb / 1024.);
        chk_put("Frame rate test   %s", fpst_line());
        chk_title("AIRCRAFT CHECK");
        for (int k = 0; k < CHKR_COUNT; ++k) if (chk.row[k].text[0]) chk_put("  %-10s %-18s %s", chk_state_names[chk.row[k].state], chk_row_names[k], chk.row[k].text);
        chk_title("PARTS");
        for (int k = 0; k < CHKP_COUNT; ++k)
            chk_put("  %-22s %-13s %s", chk_plugins[k].file, part_state[f->part[k].state], f->part[k].version[0] ? f->part[k].version : f->part[k].state == CHK_ABSENT ? "" : "older, without a version");
        chk_put("  %-22s %-13s %s", CHK_HELPER, f->helper.state == CHK_ABSENT ? "missing" : "there", f->helper.version[0] || f->helper.state == CHK_ABSENT ? f->helper.version : "older, without a version");
        chk_put("  %-22s %s", "A380XWasm", wasm_owns.plugin == XPLM_NO_PLUGIN_ID ? part_state[CHK_ABSENT] : part_state[XPLMIsPluginEnabled(wasm_owns.plugin) ? CHK_ON : CHK_OFF]);
        chk_put_values();
        chk_put_settings();
        XPLMGetPrefsPath(prefs);
        slash = strrchr(prefs, '/');
        if (strrchr(prefs, '\\') > slash) slash = strrchr(prefs, '\\');
        if (slash && snprintf(slash + 1, sizeof prefs - (size_t)(slash + 1 - prefs), "A380X-XP12_throttle.prf") > 0) chk_put_file("THRUST LEVERS, the pilot's own calibration", prefs, 40);
        if (chk_beside(path, sizeof path, 4, "fcu-calibration.ini")) chk_put_file("THRUST LEVERS, the aircraft's detents", path, 20);
        chk_put_plugins();
        chk_put_lines("X-PLANE ABOUT ITS MEMORY", l->mem, CHK_MEM, l->nmem);
        if (l->worst > 0.) chk_put("  textures at %.4f of their size at worst, now %.4f", fmin(1., l->worst), fmin(1., l->scale));
        chk_put_lines("X-PLANE'S WARNINGS ABOUT THE A380X", l->sim, CHK_SIM, l->nsim);
        if (chk.log_read < 0) { chk_title("LOG.TXT"); chk_put("  cannot be read"); }
        else {
            chk_put_lines("OUR LINES IN LOG.TXT, from the start", l->first, CHK_FIRST, l->nfirst);
            if (l->nlast) chk_put_lines(l->nlast > CHK_LAST ? "OUR LINES IN LOG.TXT, the last ones" : "OUR LINES IN LOG.TXT, the following ones", l->last, CHK_LAST, l->nlast);
        }
        if (chk_in_x_plane(path, sizeof path, "Output/A380X-XP12_AFS.log")) chk_put_file("AUTOPILOT LOG, its end", path, 80);
        if (chk_beside(path, sizeof path, 1, "display-host.log")) chk_put_file("DISPLAY HELPER LOG, its end", path, 40);
        if (a380x_prefs_end(chk.out, report, part)) chk.written = 1;
        chk.out = NULL;
    }
    chk_log(chk.written > 0 ? "the report is written: " CHK_REPORT : "the report cannot be written: " CHK_REPORT);
    if (chk.aloud) {
        static const char good[] = "The report is written: X-Plane's folder, " CHK_REPORT, bad[] = "The report cannot be written: is X-Plane's folder Output there, and is the disk full?";
        XPLMSpeakString(chk.written > 0 ? good : bad);
        a380x_efb_tell(chk.written > 0 ? A380X_EFB_NOTICE : A380X_EFB_REFUSAL, chk.written > 0 ? good : bad);
    }
    a380x_efb_touch();
}

/* ---- The tablets: frame.check and "check open" (every two seconds while the page is there), "check report" ---- */
static void chk_json(A380XEfbJson *j, int tablet)
{
    a380x_efbj_string(j, "version", A380X_VERSION);
    a380x_efbj_int(j, "report", chk.wanted ? 2 : chk.written);         /* 0 none yet, 1 written, 2 being written, -1 it cannot be written */
    a380x_efbj_string(j, "when", chk.when);
    a380x_efbj_bool(j, "mixed", chk.mixed);
    if (chk.open[tablet == 1] <= 0. || !chk.looked) return;
    a380x_efbj_array(j, "rows");
    for (int k = 0; k < CHKR_COUNT; ++k) if (chk.row[k].text[0]) {
        a380x_efbj_object(j, NULL);
        a380x_efbj_string(j, "name", chk_row_names[k]);
        a380x_efbj_int(j, "state", chk.row[k].state);
        a380x_efbj_string(j, "text", chk.row[k].text);
        a380x_efbj_end(j, '}');
    }
    a380x_efbj_end(j, ']');
}
static void chk_ask(int aloud)
{
    chk.aloud = aloud || (chk.wanted && chk.aloud);                    /* who asked by a key hears it, also when the page asks too */
    chk.wanted = 1; chk.next = 0.;
    a380x_efb_touch();
}
static int chk_action(int tablet, const A380XEfbAction *a)
{
    if (a->argc != 1) return 0;
    if (!strcmp(a->arg[0], "open")) {
        if (chk.open[tablet == 1] <= 0.) chk.next = 0.;                /* the page is new: at once, not at the next full second */
        chk.open[tablet == 1] = 5.;
        return 1;
    }
    if (!strcmp(a->arg[0], "report")) { chk_ask(0); return 1; }
    return 0;
}
static int chk_command(XPLMCommandRef command, XPLMCommandPhase phase, void *refcon)
{
    (void)command; (void)refcon;
    if (phase == xplm_CommandBegin) chk_ask(1);
    return 0;
}

/* ---- Start, every frame, end ---- */
static void chk_init(void)
{
    static const A380XEfbPart part = {"check", chk_json, chk_action};
    static const char *const old[] = {"A380X_XP12_Avionics.lua", "A380X_XP12_Autopilot.lua", "A380X_XP12_EFB.lua"};
    char path[1200], name[120];
    memset(&chk, 0, sizeof chk);
    chk.menu_item = -1;
    chk.flight_s = XPLMFindDataRef("sim/time/total_flight_time_sec");
    chk.sound_on = XPLMFindDataRef("sim/operation/sound/sound_on");
    chk_look_at_helper(&chk.facts.helper);
    chk.modules_here = chk_beside(path, sizeof path, 3, "A380XWasm/" CHK_SYSTEM_FOLDER "/A380XWasm.xpl") && chk_there(path);
    for (size_t k = 0; k < sizeof old / sizeof *old; ++k) {
        snprintf(name, sizeof name, CHK_SCRIPTS "%s", old[k]);
        if (chk_in_x_plane(path, sizeof path, name) && chk_there(path)) chk_list(chk.scripts, sizeof chk.scripts, old[k]);
    }
    if ((chk.command = XPLMCreateCommand("a380x/xp12/check/report", "Aircraft Check: write a report about a fault")) != NULL) {
        XPLMRegisterCommandHandler(chk.command, chk_command, 1, NULL);
        if ((chk.menu = XPLMFindAircraftMenu()) != NULL) chk.menu_item = XPLMAppendMenuItemWithCommand(chk.menu, "Write Fault Report", chk.command);
    }
    if (!a380x_efb_add_part(&part)) chk_log("the flyPad has no room for the page");
}
static void chk_update(double dt)
{
    ChkFacts *f = &chk.facts;
    int asked = chk.wanted, second;
    if (dt > 0. && dt < 1.) { chk.span += dt; ++chk.frames; }          /* longer: X-Plane has loaded something */
    if (chk.span >= 10.) { f->fps = chk.frames / chk.span; chk.span = 0.; chk.frames = 0; }
    for (int i = 0; i < 2; ++i) if (chk.open[i] > 0.) { chk.open[i] -= dt; asked = 1; }
    chk.since += dt;
    if ((second = (chk.next -= dt) <= 0.)) { chk_watch(f, fmin(chk.since, 1.)); chk.next = 1.; chk.since = 0.; chk_tell_mixed(); }
    if (!asked) {
        if (chk.file) { fclose(chk.file); chk.file = NULL; }
        chk.log_read = chk.looked = 0;
        return;
    }
    if (second || !chk.log_read) chk_read_log();
    if (second || (chk.wanted && chk.log_read)) {
        chk_collect(f);
        chk_rows(chk.row, f, &chk.log, chk.log_read);
        if (!chk.looked) { chk.looked = 1; a380x_efb_touch(); }        /* the page has just opened; later the tablets' own four frames a second do */
    }
    if (chk.wanted && chk.log_read) chk_write();
}
static void chk_shutdown(void)                                         /* before the menus of the other parts, which were there first */
{
    if (chk.menu && chk.menu_item >= 0) XPLMRemoveMenuItem(chk.menu, chk.menu_item);
    if (chk.command) XPLMUnregisterCommandHandler(chk.command, chk_command, 1, NULL);
    if (chk.file) fclose(chk.file);
    memset(&chk, 0, sizeof chk);
}
