/* SPDX-License-Identifier: GPL-3.0-or-later */
/* with: a380x_fws.c a380x_fws_signals.c a380x_fws_ecl.c a380x_fws_lines.c a380x_aurals.c */
/* Key alerts in whole flights: a small flight model (gusts, uneven ground, hills, 4 to 50 frames per second, time
 * acceleration) through the real adapter a380x_aurals.inc, the aurals core, the GPWS alerts and the ECAM core.
 *   1. Normal flights, from cold and dark to parking and many kinds of approach: no amber text, no alert voice, no chime.
 *   2. The dangerous cases: text and voice come, in time, and go again.
 *   3. The adapter: missing voices, the FlyByWire pack's recordings, the switches of the SURV page, TRAFFIC, the chime
 *      for every caution, pause, replay, outside view.
 * Run: test_part_alerts_flight <empty folder> */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "XPLMDataAccess.h"
#include "XPLMPlugin.h"
#include "XPLMSound.h"
#include "XPLMUtilities.h"
#include "a380x_fms.h"
#include "a380x_fws.h"

#define ARRAY_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* ---- X-Plane ---- */
typedef struct { const char *name; double v; } Ref;
static Ref xp[] = {{"a380x/xp12/thrust/tla_1", 0}, {"a380x/xp12/thrust/tla_2", 0}, {"a380x/xp12/thrust/tla_3", 0},
                   {"a380x/xp12/thrust/tla_4", 0}, {"sim/cockpit2/annunciators/stall_warning", 0},
                   {"sim/cockpit2/tcas/indicators/tcas_message", 0}, {"sim/time/ground_speed", 1}, {"sim/time/sim_speed_actual", 1},
                   {"on_ground", 1}};
enum { X_TLA, X_STALL = 4, X_TCAS, X_GROUND_SPEED, X_TIME, X_ON_GROUND };
XPLMDataRef XPLMFindDataRef(const char *name) { for (int i = 0; i < ARRAY_LEN(xp); ++i) if (!strcmp(xp[i].name, name)) return &xp[i]; return NULL; }
int XPLMGetDatai(XPLMDataRef r) { return (int)((Ref *)r)->v; }
float XPLMGetDataf(XPLMDataRef r) { return (float)((Ref *)r)->v; }
XPLMCommandRef XPLMCreateCommand(const char *name, const char *text) { (void)text; return (void *)(uintptr_t)name; }
void XPLMRegisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f cb, int before, void *r) { (void)c; (void)cb; (void)before; (void)r; }
void XPLMUnregisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f cb, int before, void *r) { (void)c; (void)cb; (void)before; (void)r; }
static char work[900], logged[512];
void XPLMDebugString(const char *s) { snprintf(logged, sizeof(logged), "%s", s); }
XPLMPluginID XPLMGetMyID(void) { return 1; }
void XPLMGetPluginInfo(XPLMPluginID id, char *n, char *path, char *s, char *d) { (void)id; (void)n; (void)s; (void)d; snprintf(path, 1000, "%s/plugin/mac_x64/A380XAvionics.xpl", work); }
void XPLMGetSystemPath(char *path) { snprintf(path, 1000, "%s/", work); }

typedef struct { const void *data; int loop; double left; float volume; XPLMPCMComplete_f done; void *refcon; } Channel;
static Channel channel[128];
static int no_sound;                 /* X-Plane plays nothing */
static void played(const void *data, int loop, int channels);
static void speaking(void);
FMOD_CHANNEL *XPLMPlayPCMOnBus(void *data, uint32_t size, FMOD_SOUND_FORMAT format, int rate, int channels, int loop,
                               XPLMAudioBus bus, XPLMPCMComplete_f done, void *refcon)
{
    int i = 0;
    if (no_sound) return NULL;
    if (format != FMOD_SOUND_FORMAT_PCM16 || bus != xplm_AudioInterior || !data || !size) abort();
    while (channel[i].data) if (++i == 128) abort();
    channel[i] = (Channel){data, loop, size / 2.0 / channels / rate, 1.0f, done, refcon};
    played(data, loop, channels);
    return (FMOD_CHANNEL *)&channel[i];
}
static void finish(Channel *c) { XPLMPCMComplete_f done = c->done; void *r = c->refcon; c->data = NULL; done(r, FMOD_OK); }
FMOD_RESULT XPLMStopAudio(FMOD_CHANNEL *c) { if (!((Channel *)c)->data) abort(); finish((Channel *)c); return FMOD_OK; }
FMOD_RESULT XPLMSetAudioVolume(FMOD_CHANNEL *c, float v) { ((Channel *)c)->volume = v; return FMOD_OK; }

/* ---- what the rest of the plugin holds ---- */
enum { CS_VIEW_EXTERNAL, CS_PAUSED, CS_REPLAY, CS_RAW_COUNT };
static double view[CS_RAW_COUNT];
static double cockpit_sound_value(int r) { return view[r]; }
static void cockpit_sound_bind(void) {}
static int cockpit_sound_allowed(void) { return view[CS_PAUSED] == 0.0 && view[CS_REPLAY] == 0.0; }
static int cockpit_sound_world(const float *eye, FMOD_VECTOR *at) { (void)eye; memset(at, 0, sizeof(*at)); return 1; }
static struct { struct { int radio_altitude_valid, altitude_valid, gs_valid, loc_valid; float radio_altitude_value, altitude_value, gs_dots, loc_dots; } side[2]; XPLMDataRef on_ground; } refs;
static struct { int ap1, ap2, mode_reversion; struct { int capability_downgrade; } land; } guidance;
static struct { int airdata_valid; double ias_knots, vertical_speed_fpm, track_deg; struct { double course_deg; } ils[1]; } guidance_inputs;
static struct { double stall_warning_knots; int flap_handle_index, gear_down; } pfd_guidance;
static struct { int taws_warning, taws_caution, gpws_pull_up; } nd_data;
enum { SURV_XPDR_AUTO, SURV_TCAS_LEVEL, SURV_GPWS_OFF, SURV_GS_OFF, SURV_FLAP_OFF, SURV_WXR_TAWS_SYS, SURV_COUNT };
static int survh_state[SURV_COUNT];
enum { AR_SPEED };
static XPLMDataRef adirs_raw[1];
static A380XFms fmsa_fms;
int a380x_fms_phase(const A380XFms *f) { return f->phase; }
static int fmsa_time_marker_pulse;
static struct { FwsInputs in; } fwsa;
static Fws fwsa_fws;
static int fwsa_available(void) { return 1; }
static int old_voice;
static int a380x_efb_gpws_voice(void) { return old_voice; }
static void a380x_efb_set_gpws_voice(int v) { old_voice = v; }
static unsigned a380x_efb_settings_revision(void) { return 1; }
static const char *a380x_efb_setting(const char *key, const char *other) { (void)key; return other; }
static struct { int chime; } glare;   /* a380x_glareshield.inc */

#include "a380x_aurals.inc"

/* The FlyByWire pack: off unless a case switches it on. */
static int pack_on, pack_there = 1;
static char spoken[64][40];          /* what the computer's voice was asked to say, in turn */
static int speeches;
void XPLMSpeakString(const char *text) { snprintf(spoken[speeches++ % 64], sizeof(spoken[0]), "%s", text); speaking(); }
static short pack_data[ARRAY_LEN(aural_pack_events)][44100 * 2];
static int fbs_on(void) { return pack_on; }
static int fbs_pack_there(void) { return pack_there; }
static int fbs_recording(const char *event, const void **data, uint32_t *bytes, int *channels, int *rate)
{
    for (int i = 0; pack_on && i < ARRAY_LEN(pack_data); ++i) if (!strcmp(event, aural_pack_events[i].event)) {
        *data = pack_data[i]; *bytes = 44100 * 2 * 2; *channels = 2; *rate = 44100;   /* 1 s, stereo */
        return 1;
    }
    return 0;
}

/* ---- what was heard and seen ---- */
static int heard[AUR_COUNT], from_pack[AUR_COUNT];
static const char *about = "";
static int frames;      /* of normal flight */
static void played(const void *data, int loop, int channels)
{
    (void)loop;
    for (int i = 0; i < ARRAY_LEN(pack_data); ++i) if (data == pack_data[i]) { ++heard[aural_pack_events[i].sample]; ++from_pack[aural_pack_events[i].sample]; if (channels != 2) abort(); return; }
    for (int i = 0; i < AUR_COUNT; ++i) if (data == aur.sample[i].data) { ++heard[i]; return; }
    if (data == aur.pull_up_old.data) ++heard[AUR_PULL_UP]; else abort();
}

#ifndef ALERTS_SPEAKING
static void speaking(void) {}
#endif

/* ---- the aircraft and the ground ---- */
#define FT 0.3048
#define FLAT 0
#define UNEVEN 1         /* a valley and a 60 ft embankment before the runway, low waves */
#define HILLS 2          /* hills up to 40 % steep with the legal clearance of a published approach */
static struct {
    double dt, faster, gusts, angle, wander; int ground, flaps, ils, plan, autoland, ecam;
} V;
static struct {
    double t, x, alt, vs, gust, cas, faster_cas, dev, track, course, tla, std;   /* s; m from the threshold; ft; fpm; fpm; kt; kt/s; dots; deg */
    int gear, flaps, phase, ground, engines, spoilers, park, power, brake;
    double fcu, ap_off;                                                          /* ft; s, end of the A/P OFF warning */
} A;
static double hill[12][3];
static unsigned long long seed = 1;
static double rnd(void) { seed = seed * 6364136223846793005ULL + 1442695040888963407ULL; return (double)(seed >> 33) / 2147483648.0; }
static double gauss(void) { return sqrt(-2.0 * log(1.0 - rnd() * 0.999999)) * cos(6.2831853 * rnd()); }
static double within(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

static double ground(double x)   /* ft above the runway */
{
    double d = -x, h = 0, k;
    if (V.ground == UNEVEN && d > 60) {
        k = within((d - 60) / 60, 0, 1); h = -60 * k;                                        /* the embankment */
        h -= 220 * exp(-pow((d - 1500) / 400, 2)); h += 25 * k * sin(d / 130);
    } else if (V.ground == HILLS) {
        for (int i = 0; i < 12; ++i) h += hill[i][0] * sin(hill[i][1] * x + hill[i][2]);
        k = within((fabs(x) - 400) / 3600, 0, 1); h *= k * k * (3 - 2 * k);
        if (x < 0) h = fmin(h, fmax(0, (0.0285 * d - 8) / FT));                              /* obstacle surface of an ILS */
        h = fmin(h, 1900);
    }
    return h;
}
static void new_hills(void)
{
    for (int i = 0; i < 12; ++i) { double w = 6.2832 / (700 * pow(12, rnd())); hill[i][0] = 0.08 * sqrt(2.0 / 12) / w / FT * (0.6 + 0.8 * rnd()); hill[i][1] = w; hill[i][2] = 6.2832 * rnd(); }
}

static void fail(const char *what, ...)
{
    va_list a;
    va_start(a, what); printf("FAIL %s: ", about); vprintf(what, a); va_end(a);
    printf("\n  t %.1f s, %.0f m from the threshold, %.0f ft, RA %.0f, %.0f + %.0f fpm, %.0f kt, gear %d, flaps %d, FMS phase %d, word %#x, ECAM caution %d warning %d\n",
           A.t, A.x, A.alt, refs.side[0].radio_altitude_value, A.vs, A.gust, A.cas, A.gear, A.flaps, A.phase, aurals_gpws_word(), fwsa_fws.master_caution, fwsa_fws.master_warning);
    for (int i = 0; i < fwsa_fws.lists.presented_failures.count; ++i) printf("  ECAM %u\n", fwsa_fws.lists.presented_failures.keys[i]);
    exit(1);
}
#define CHECK(c, ...) do { if (!(c)) fail(#c " " __VA_ARGS__); } while (0)

static const int alarm_voices[] = {AUR_SINK_RATE, AUR_GLIDESLOPE, AUR_TRAFFIC, AUR_TOO_LOW_GEAR, AUR_TOO_LOW_FLAPS, AUR_TERRAIN_AHEAD,
                                   AUR_STALL, AUR_PULL_UP, AUR_CRC, AUR_CCHORD, AUR_TRIPLE_CLICK, AUR_SINGLE_CHIME, AUR_AUTOBRAKE_OFF};
static int quiet;       /* a normal flight: any alert is an error */
static struct { double low, sink; } worst;   /* of the normal approaches from 1000 to 150 ft, and to 10 ft: dots below the slope, fpm */

static void ecam_inputs(void)
{
    FwsInputs *I = &fwsa.in;
    float ra = refs.side[0].radio_altitude_value;
    int air = !A.ground, i;
    for (i = 0; i < 4; ++i) {
        int on = i < A.engines;
        I->eng_master_on[i] = (unsigned char)on; I->eng_state[i] = on ? FWS_ENG_ON : FWS_ENG_OFF;
        I->n1_pct[i] = on ? 20.0f + (float)A.tla * 1.6f : 0; I->n3_pct[i] = on ? 65.0f + (float)A.tla * 0.7f : 0; I->egt_c[i] = on ? 450.0f : 20.0f;
        I->gen_potential_normal[i] = (unsigned char)on; I->eng_pump_section_low[i][0] = I->eng_pump_section_low[i][1] = (unsigned char)!on;
        I->tla_deg[i] = (float)A.tla;
    }
    I->hyd_green_psi = I->hyd_yellow_psi = A.engines ? 5000.0f : 0.0f;
    I->norm_brake_fault = I->autobrake_fault = A.engines == 0;   /* a380x_center_right.inc: no pressure for them */
    I->apu_master_on = I->apu_avail = A.engines == 0; I->apu_n_pct = A.engines ? 0 : 100.0f;
    I->ext_connected = I->ext_avail[0] = I->ext_pb_on[0] = I->ext_contactor_closed[0] = A.engines == 0;
    for (i = 0; i < 3; ++i) {
        I->adr_cas_kt[i] = (float)A.cas; I->ir_gs_kt[i] = (float)A.cas; I->adr_alt_ft[i] = (float)(A.alt + A.std);
        I->ra_ft[i] = ra; I->ra_ssm[i] = ra > 8192.0f ? FWS_SSM_NCD : FWS_SSM_NORMAL;
    }
    I->indicated_alt_ft = (float)(A.alt + A.std); I->fcu_alt_ft = (float)A.fcu;
    I->sim_on_ground = I->main_gear_compressed = (unsigned char)!air;
    I->gear_lever_down = I->nose_downlocked = I->main_left_downlocked = I->main_right_downlocked = (unsigned char)A.gear;
    I->all_gear_uplocked = (unsigned char)!A.gear; I->gear_extended_ratio = I->nose_gear_ratio = (float)A.gear;
    I->flaps_handle_index = (unsigned char)A.flaps;
    I->flap_angle_deg = (float)(const int[]){0, 8, 17, 26, 33}[A.flaps]; I->slat_angle_deg = (float)(const int[]){0, 20, 20, 23, 23}[A.flaps];
    I->gnd_splr_armed = (unsigned char)A.spoilers; I->park_brake_set = (unsigned char)A.park; I->beacon_on = A.engines > 0;
    I->autobrake_mode = A.phase <= 1 && A.engines == 4 ? 6 : 0; I->autobrake_active = (unsigned char)A.brake;
    I->ap_engaged = (unsigned char)guidance.ap1; I->gs_captured = V.ils && A.phase == A380X_FMS_PHASE_APPROACH;
    I->fms_landing_conf3 = V.flaps == 3; I->seat_belts_on = 1;
}

static void frame(double vs_wanted, double cas_wanted)
{
    static const FwsCycleInput cycle;
    double dt = V.dt * (0.7 + 0.6 * rnd()), step = dt * V.faster, angle, ra;
    int i;
    A.t += dt;
    A.vs += (vs_wanted - A.vs) * fmin(1, step / 1.5);
    A.gust += -A.gust * fmin(1, step / 1.2) + V.gusts * sqrt(2 * fmin(1, step / 1.2)) * gauss();
    A.dev += -A.dev * fmin(1, step / 12) + V.wander * sqrt(2 * fmin(1, step / 12)) * gauss();   /* the pilot is not on rails, */
    A.dev = within(A.dev, -0.6, 0.6);                                                           /* but corrects in time */
    A.cas += within(cas_wanted - A.cas, -A.faster_cas * step, A.faster_cas * step);
    A.x += A.cas * 0.5144 * step;
    if (A.ground && A.cas > 145 && vs_wanted > 0) { A.ground = 0; A.alt = ground(A.x) + 0.5; }
    if (A.ground) { A.alt = ground(A.x); A.vs = A.gust = 0; }
    else { A.alt += (A.vs + A.gust) / 60 * step; if (A.alt <= ground(A.x)) { A.alt = ground(A.x); A.ground = 1; } }
    ra = A.ground ? 0 : fmax(0, A.alt - ground(A.x) + gauss() * 0.7);
    xp[X_ON_GROUND].v = A.ground;
    for (i = 0; i < 4; ++i) xp[X_TLA + i].v = A.tla;
    refs.side[0].radio_altitude_valid = 1; refs.side[0].radio_altitude_value = (float)ra;
    refs.side[0].altitude_valid = 1; refs.side[0].altitude_value = (float)(A.alt + A.std);
    angle = atan2(A.alt * FT, 300 - A.x) * 57.2958;
    refs.side[0].gs_valid = refs.side[0].loc_valid = V.ils;
    refs.side[0].gs_dots = (float)within((angle - V.angle) / 0.28, -2.5, 2.5);   /* X-Plane's needle */
    refs.side[0].loc_dots = (float)within(fabs(A.track - A.course) < 1 ? 0.3 * gauss() : 2.5, -2.5, 2.5);
    guidance_inputs.airdata_valid = 1; guidance_inputs.ias_knots = A.cas; guidance_inputs.vertical_speed_fpm = A.vs + A.gust;
    guidance_inputs.track_deg = fmod(A.track + 360, 360); guidance_inputs.ils[0].course_deg = fmod(A.course + 360, 360);
    pfd_guidance.stall_warning_knots = A.flaps > 2 ? 108 : A.flaps ? 125 : 150; pfd_guidance.flap_handle_index = A.flaps; pfd_guidance.gear_down = A.gear;
    fmsa_fms.phase = V.plan ? A.phase : A380X_FMS_PHASE_PREFLIGHT;
    xp[X_TIME].v = V.faster;
    ecam_inputs();
    if (V.ecam) fws_update(&fwsa_fws, &fwsa.in, &cycle, A.power, A.t, (float)dt); else fwsa_fws.powered = (unsigned char)A.power;
    aurals_update_frame((float)dt);
    for (i = 0; i < 128; ++i) if (channel[i].data && !channel[i].loop && (channel[i].left -= dt) <= 0) finish(&channel[i]);
    if (!quiet) return;
    ++frames;
    if (!A.ground && A.gear && V.ils && fabs(A.track - A.course) < 1 && ra < 1000 && ra > 150) worst.low = fmax(worst.low, -refs.side[0].gs_dots);
    if (!A.ground && A.phase == A380X_FMS_PHASE_APPROACH && ra < 1000 && ra > 10) worst.sink = fmax(worst.sink, -A.vs - A.gust);
    CHECK(!aurals_gpws_word(), "amber text");
    CHECK(!nd_data.gpws_pull_up, "PULL UP");
    CHECK(!fwsa_fws.master_caution && (!fwsa_fws.master_warning || A.t < A.ap_off), "master light");
    for (i = 0; i < ARRAY_LEN(alarm_voices); ++i) CHECK(!heard[alarm_voices[i]], "heard %d", alarm_voices[i]);
}
static int heights(void) { int n = 0; for (int i = AUR_RA_2500; i <= AUR_RA_5; ++i) n += heard[i]; return n; }   /* the usual call-outs go on */
static void hold(double seconds, double vs, double cas) { for (double end = A.t + seconds; A.t < end;) frame(vs, cas); }

static void normal(const char *name)   /* the settings of a calm flight; cases change them before they fly */
{
    about = name;
    memset(&A, 0, sizeof(A)); memset(view, 0, sizeof(view)); memset(&guidance, 0, sizeof(guidance)); memset(&nd_data, 0, sizeof(nd_data));
    memset(survh_state, 0, sizeof(survh_state)); survh_state[SURV_XPDR_AUTO] = 1; survh_state[SURV_TCAS_LEVEL] = 2; survh_state[SURV_WXR_TAWS_SYS] = 1;
    V.dt = 0.04; V.faster = 1; V.gusts = 60; V.angle = 3; V.wander = 0.25; V.ground = FLAT; V.flaps = 4; V.ils = V.plan = 1; V.autoland = V.ecam = 0;
    A.power = A.ground = A.gear = 1; A.engines = 4; A.faster_cas = 0.9;
    xp[X_TCAS].v = 0; xp[X_GROUND_SPEED].v = 1; pack_on = 0; quiet = 1;
    fws_init(&fwsa_fws); fws_inputs_defaults(&fwsa.in);
    fwsa.in.elec_valid = fwsa.in.eng_valid = fwsa.in.fuel_valid = fwsa.in.hyd_valid = fwsa.in.gear_valid = fwsa.in.brakes_valid = 1;
    fwsa.in.flap_slat_valid = fwsa.in.pitch_trim_valid = fwsa.in.rudder_trim_valid = fwsa.in.tla_valid = fwsa.in.apu_n_valid = fwsa.in.fms_valid = 1;
    fwsa.in.pitch_trim_deg = 2; fwsa.in.n1_idle_pct = 19; fwsa.in.v1_kt = 140; fwsa.in.fms_to_flaps = 2; fwsa.in.fuel_on_board_kg = 120000;
    for (int i = 0; i < 4; ++i) fwsa.in.feed_tank_kg[i] = 20000;
    for (int i = 0; i < 3; ++i) fwsa.in.adr_cas_valid[i] = fwsa.in.adr_mach_valid[i] = fwsa.in.adr_alt_valid[i] = fwsa.in.ir_gs_valid[i] = 1;
    aurals_reset(); memset(heard, 0, sizeof(heard)); memset(from_pack, 0, sizeof(from_pack));
}

static void trouble(const char *name, int ils) { normal(name); quiet = 0; V.ils = ils; V.gusts = V.wander = 0; }

/* In the air, d metres before the threshold. */
static void in_the_air(double d, double alt, double cas, int flaps, int gear)
{
    A.ground = 0; A.x = -d; A.alt = alt; A.cas = cas; A.flaps = flaps; A.gear = gear; A.phase = A380X_FMS_PHASE_APPROACH; A.tla = 25; A.fcu = alt; A.spoilers = 1;
    A.vs = A.gust = A.dev = 0; guidance.ap1 = V.autoland; refs.side[0].radio_altitude_value = (float)(alt - ground(A.x));
}

/* Down the glide path to the ground, or to `until` ft above the ground. Gear and flaps on the way. */
static void approach(double until)
{
    while (!A.ground && (until <= 0 || A.alt - ground(A.x) > until)) {
        double d = -A.x, path = tan(V.angle / 57.2958) * (300 + d) / FT, ra = A.alt - ground(A.x), want = 0, speed;
        if (d < 16500) A.flaps = A.flaps < 1 ? 1 : A.flaps;
        if (d < 12500) A.flaps = A.flaps < 2 ? 2 : A.flaps;
        if (d < 10500) A.gear = 1;
        if (d < 9500) A.flaps = A.flaps < 3 ? 3 : A.flaps;
        if (d < 8200) A.flaps = V.flaps;
        speed = A.flaps < 1 ? 220 : A.flaps < 2 ? 200 : A.flaps < 3 ? 175 : V.flaps == 3 ? 148 : 140;
        if (A.alt > path - 40) {
            double target = path + A.dev * 0.12 * V.angle / 57.2958 * (300 + d) / FT;
            want = -tan(V.angle / 57.2958) * A.cas * 101.27 + within((V.autoland ? 20 : 14) * (target - A.alt), ra < 200 ? -100 : ra < 500 ? -200 : -350, 350);
        }
        if (ra < 45) { want = -within(ra * 14, 110, 700); if (ra < 15) A.tla = 0; }
        frame(want, speed);
    }
}

static void take_off(double level, int flaps)
{
    A.phase = A380X_FMS_PHASE_TAKEOFF; A.flaps = flaps; A.tla = 45; A.faster_cas = 2.6; A.fcu = level;
    while (A.ground) frame(A.cas > 150 ? 2300 : 0, 172);
    hold(4, 2300, 172); A.gear = 0; A.spoilers = 0; A.faster_cas = 1.2;
    while (A.alt < 1000) frame(2300, 175);
    A.tla = 25; A.flaps = 1; guidance.ap1 = level > 2000;
    while (A.alt < level - 60) {
        if (level > 2000 && A.cas > 192) { A.flaps = 0; A.phase = A380X_FMS_PHASE_CLIMB; }
        frame(within(6 * (level - A.alt), 400, 2300), A.flaps ? 195 : 240);
    }
}
static void go_around(void)
{
    A.phase = A380X_FMS_PHASE_GOAROUND; A.tla = 45; A.flaps = 3; A.fcu = 3000; A.faster_cas = 1.2; guidance.ap1 = 0;
    hold(0.6, A.vs, A.cas);
    while (A.vs < 500) frame(2200, 150);
    hold(3, 2200, 155); A.gear = 0; hold(5, 2200, 165); A.flaps = 2;
    while (A.alt < 2900) frame(within(6 * (3000 - A.alt), 400, 2200), 190);
    A.tla = 25; A.flaps = 1;
}
/* The autobrake lets go when the spoilers go in to vacate; below 33 kt that is no alert. */
static void roll_out(double to) { A.faster_cas = 3; A.brake = 1; while (A.cas > to) frame(0, to); A.spoilers = A.brake = 0; A.faster_cas = 0.9; }

/* ---- 1. normal flights ---- */
static void cold_and_dark_to_parking(void)
{
    normal("a whole flight"); V.ecam = 1; V.ground = HILLS; new_hills(); V.gusts = 150;
    A.power = 0; A.engines = 0; A.park = 1; hold(10, 0, 0);
    A.power = 1; hold(30, 0, 0);
    for (A.engines = 1; A.engines < 4; ++A.engines) hold(20, 0, 0);
    hold(40, 0, 0); A.flaps = 2; A.spoilers = 1; hold(5, 0, 0); A.park = 0; A.x = 0;
    fwsa.in.to_config_pb = 1; hold(0.5, 0, 0); fwsa.in.to_config_pb = 0;
    hold(60, 0, 15); A.x = 100;
    take_off(35000, 2);
    CHECK(heard[AUR_V1] == 1 && fwsa_fws.out.flight_phase == 8, "V1 %d", heard[AUR_V1]);
    A.phase = A380X_FMS_PHASE_CRUISE; V.dt = 0.1; hold(120, 0, 280);
    A.fcu = 3000; A.phase = A380X_FMS_PHASE_DESCENT; A.x = -300000; A.std = 270;            /* STD against a QNH of 1003 */
    while (A.alt > 3060) { if (A.alt < 9000) A.std = 0; frame(-within(6 * (A.alt - 3000), 300, 2300), A.alt > 10000 ? 280 : 240); }
    V.dt = 0.04; A.x = -30000; A.phase = A380X_FMS_PHASE_APPROACH; A.spoilers = 1; A.fcu = 4000; guidance.ap1 = 1;
    fwsa.in.v1_kt = 0; approach(0);
    A.ap_off = A.t + 2;   /* the red button, twice: A/P OFF comes and goes */
    for (int press = 0; press < 2; ++press) { fwsa.in.ap_instinctive_disc_count = 1; guidance.ap1 = 0; frame(0, 130); fwsa.in.ap_instinctive_disc_count = 0; hold(0.8, 0, 130); }
    CHECK(heard[AUR_RA_1000] == 1 && heard[AUR_RA_100] == 1 && heard[AUR_RA_50] == 1);
    roll_out(15); A.phase = A380X_FMS_PHASE_DONE; A.flaps = 0; hold(90, 0, 12); A.faster_cas = 2; hold(10, 0, 0); A.park = 1; hold(5, 0, 0);
    while (A.engines) { --A.engines; hold(3, 0, 0); }
    hold(400, 0, 0); CHECK(fwsa_fws.out.flight_phase == 1, "phase %d", fwsa_fws.out.flight_phase); A.power = 0; hold(5, 0, 0);
    printf("%-46s 0 texts, 0 voices, 0 chimes\n", about);
}

static void approaches(void)
{
    static const struct { const char *name; double angle, gusts, wander, dt, faster; int ground, flaps, ils, plan, autoland, kind; } c[] = {
        {"ILS by hand, calm", 3, 60, 0.25, 0.04, 1, FLAT, 4, 1, 1, 0, 0},
        {"ILS by hand, turbulence", 3, 200, 0.35, 0.04, 1, UNEVEN, 4, 1, 1, 0, 0},
        {"autoland", 3, 100, 0.10, 0.03, 1, UNEVEN, 4, 1, 1, 1, 0},
        {"landing with CONF 3", 3, 150, 0.35, 0.04, 1, UNEVEN, 3, 1, 1, 0, 0},
        {"no ILS, no flight plan", 3, 200, 0.6, 0.04, 1, UNEVEN, 4, 0, 0, 0, 0},
        {"the ILS of another runway", 3, 150, 0.6, 0.04, 1, UNEVEN, 4, 1, 1, 0, 1},
        {"steep but stable, 4.5 degrees", 4.5, 100, 0.25, 0.04, 1, FLAT, 4, 1, 1, 0, 0},
        {"steep but stable, 4.5 degrees, CONF 3", 4.5, 100, 0.25, 0.04, 1, UNEVEN, 3, 0, 1, 0, 0},
        {"over hills", 3, 150, 0.35, 0.04, 1, HILLS, 4, 1, 1, 0, 0},
        {"over hills, no ILS, no flight plan", 3, 150, 0.5, 0.04, 1, HILLS, 4, 0, 0, 0, 0},
        {"a weak computer, 4 frames per second", 3, 150, 0.35, 0.25, 1, UNEVEN, 4, 1, 1, 0, 0},
        {"4 times as fast", 3, 100, 0.25, 0.03, 4, HILLS, 4, 1, 1, 1, 0},
        {"a crosswind landing, 30 degrees of crab", 3, 200, 0.35, 0.04, 1, UNEVEN, 4, 1, 1, 0, 2},
    };
    for (int i = 0; i < ARRAY_LEN(c); ++i) {
        int flights = c[i].ground == HILLS ? 60 : 40;
        worst.low = worst.sink = 0;
        for (int n = 0; n < flights; ++n) {
            normal(c[i].name);
            V.angle = c[i].angle; V.gusts = c[i].gusts; V.wander = c[i].wander; V.dt = c[i].dt; V.faster = c[i].faster; V.ground = c[i].ground;
            V.flaps = c[i].flaps; V.ils = c[i].ils; V.plan = c[i].plan; V.autoland = c[i].autoland; seed = (unsigned long long)(i * 1000 + n + 1); rnd(); rnd();
            if (V.ground == HILLS) new_hills();
            if (c[i].kind == 1) A.course = 180;                 /* circling: the localizer of the other end */
            if (c[i].kind == 2) A.track = A.course = 270;       /* the track counts, not the heading */
            in_the_air(V.angle > 4 ? 19000 : 26000, 3000, 220, 0, 0); hold(5, 0, 220); approach(0);
            CHECK(heights() >= 9, "%d height calls", heights());
            roll_out(20);
        }
        printf("%-46s %d flights: 0 texts, 0 voices (up to %.1f dots below the slope, %.0f fpm)\n", c[i].name, flights, worst.low, worst.sink);
    }
}

static void circuits(void)
{
    for (int n = 0; n < 40; ++n) {
        int gear_stays_down = n & 1, plan = n & 2, touch = n & 4;
        normal(touch ? "touch and go, circuit at 1500 ft" : "visual circuit at 1500 ft"); seed = (unsigned long long)n + 77; rnd();
        V.gusts = 150; V.plan = plan != 0; V.wander = 0.4; V.ground = UNEVEN; V.ils = n % 3 != 0;
        if (touch) {
            in_the_air(12000, 2200, 175, 2, 1); hold(3, 0, 170); approach(0); hold(5, 0, 120); A.spoilers = 0;
        } else hold(5, 0, 20);
        A.x = 0; take_off(1500, 2); if (gear_stays_down) A.gear = 1;
        A.track = 90; hold(15, within(6 * (1500 - A.alt), -300, 300), 185); A.track = 180;    /* crosswind, downwind */
        for (double end = A.t + 60 + 40 * rnd(); A.t < end;) frame(within(6 * (1500 - A.alt), -400, 400), 185);
        A.gear = 1; A.flaps = 2; A.phase = A380X_FMS_PHASE_APPROACH; A.spoilers = 1;
        for (double end = A.t + 20; A.t < end;) frame(within(6 * (1500 - A.alt), -400, 400), 170);
        A.track = 270; A.x = -8400; A.flaps = 3; hold(12, -400, 155); A.track = 0;                /* base with a descent, final */
        A.x = fmax(A.x, 300 - A.alt * FT / tan(V.angle / 57.2958)); approach(0); roll_out(20);
    }
    printf("%-46s 40 flights: 0 texts, 0 voices\n", "circuits at 1500 ft, touch and go");
}

static void go_arounds(void)
{
    for (int n = 0; n < 40; ++n) {
        double height = 40 + 40 * (n % 12);
        normal("go-around"); seed = (unsigned long long)n + 900; rnd();
        V.plan = n & 1; V.ground = n & 2 ? UNEVEN : FLAT; V.gusts = 170; V.flaps = n & 4 ? 3 : 4;
        in_the_air(20000, 3000, 200, 1, 0); approach(height); go_around();
        hold(60, within(6 * (3000 - A.alt), -300, 300), 200); A.x = -24000; A.phase = A380X_FMS_PHASE_APPROACH; guidance.ap1 = V.autoland;
        hold(5, 0, 200); approach(0); roll_out(20);
    }
    printf("%-46s 40 flights: 0 texts, 0 voices\n", "go-around at 40 to 480 ft, second approach");
}

/* ---- 2. the dangerous cases ---- */
static double until(unsigned word, double limit, double vs, double cas)   /* s until exactly this text is shown */
{
    double start = A.t;
    while (A.t - start < limit) { frame(vs, cas); if (aurals_gpws_word() == word) return A.t - start; }
    fail("no text %#x within %.1f s", word, limit);
    return 0;
}
static double ra(void) { return refs.side[0].radio_altitude_value; }
static void down_to(double height, double vs, double cas) { while (ra() > height) frame(vs, cas); }

static void bad_cases(void)
{
    double s;
    trouble("an unstable approach", 0); in_the_air(4000, 900, 160, 4, 1); hold(4, -900, 150); down_to(500, -1800, 150);
    CHECK(!heard[AUR_SINK_RATE]); s = until(GPWS_SINK_RATE, 6, -1800, 150); CHECK(ra() < 495 && ra() > 440, "at %.0f ft", ra());
    CHECK(!heard[AUR_SINK_RATE], "before the end of the 500 call"); hold(0.7, -1800, 150); CHECK(heard[AUR_SINK_RATE] == 1);
    down_to(340, -1800, 150); CHECK(heard[AUR_SINK_RATE] >= 2 && !nd_data.gpws_pull_up, "%d", heard[AUR_SINK_RATE]);
    down_to(200, -2100, 150); CHECK(nd_data.gpws_pull_up && heard[AUR_PULL_UP] == 1 && !aurals_gpws_word(), "PULL UP");
    s = until(0, 4, 1500, 150); hold(1.5, 1500, 150); CHECK(!nd_data.gpws_pull_up && !aurals_gpws_word() && s < 4);

    trouble("the gear forgotten", 0); in_the_air(9000, 1200, 165, 3, 0); down_to(505, -750, 155); CHECK(!aurals_gpws_word());
    until(GPWS_LOW_GEAR, 2, -750, 150); CHECK(ra() > 470 && ra() < 500, "at %.0f ft", ra()); A.gear = 1; until(0, 2, -750, 150);
    CHECK(!heard[AUR_TOO_LOW_GEAR], "a voice without a recording");

    trouble("landing flaps forgotten", 0); in_the_air(6000, 1000, 165, 2, 1); down_to(250, -750, 150); CHECK(!aurals_gpws_word());
    until(GPWS_LOW_FLAPS, 2, -750, 150); CHECK(ra() > 220, "at %.0f ft", ra()); A.flaps = 3; until(0, 2, -750, 145);

    trouble("below the glide slope", 1); in_the_air(9500, 1550, 150, 4, 1); hold(3, 0, 140);
    while (refs.side[0].gs_dots > -1.35f) frame(-1000, 140);
    A.dev = 0; until(GPWS_GLIDE_SLOPE, 40, -780, 140); CHECK(ra() < 1000 && heard[AUR_GLIDESLOPE] == 1, "%d", heard[AUR_GLIDESLOPE]);
    CHECK(!aur.gpws.loud && channel[0].volume < 0.5f, "soft"); down_to(300, -900, 140); CHECK(refs.side[0].gs_dots < -2);
    { int before = heard[AUR_GLIDESLOPE]; hold(7, -500, 140); CHECK(heard[AUR_GLIDESLOPE] >= before + 2 && aur.glideslope_loud, "loud"); }
    until(0, 12, 900, 140);

    trouble("sinking after take-off", 1); A.phase = A380X_FMS_PHASE_TAKEOFF; A.flaps = 2; A.tla = 45; A.faster_cas = 2.6;
    while (A.ground) frame(A.cas > 150 ? 1500 : 0, 170);
    hold(12, 1500, 170); A.gear = 0; CHECK(!aurals_gpws_word()); s = until(GPWS_DONT_SINK, 9, -700, 170); CHECK(s > 2, "after %.1f s", s); until(0, 6, 1800, 170);

    trouble("low and fast", 0); in_the_air(30000, 1700, 250, 0, 0); hold(4, 0, 250); until(GPWS_LOW_TERRAIN, 80, -700, 250); CHECK(ra() < 1000 && ra() > 960, "at %.0f ft", ra());

    trouble("into a mountain", 0); V.ground = HILLS; memset(hill, 0, sizeof(hill)); hill[0][0] = 3000; hill[0][1] = 1 / 5000.0; hill[0][2] = 4.8;
    in_the_air(15000, 2400, 250, 0, 0);
    while (!nd_data.gpws_pull_up && !A.ground) frame(0, 250);
    CHECK(ra() > 300 && heard[AUR_PULL_UP] == 1, "PULL UP at %.0f ft", ra());
    puts("dangerous cases                                text and voice in time, gone after the recovery");
}

/* ---- 3. the adapter ---- */
static void adapter_cases(void)
{
    /* the switches of the SURV page */
    static const struct { int off, value; unsigned word; } sw[] = {{SURV_GPWS_OFF, 1, 0}, {SURV_WXR_TAWS_SYS, 0, 0}, {SURV_FLAP_OFF, 1, 0}, {SURV_GS_OFF, 1, GPWS_LOW_FLAPS}};
    int i;
    for (i = 0; i < 4; ++i) {
        trouble("SURV switches", 0); survh_state[sw[i].off] = sw[i].value; in_the_air(6000, 400, 150, 2, 1); hold(4, 0, 150); down_to(200, -700, 150);
        CHECK(aurals_gpws_word() == sw[i].word, "switch %d: %#x", i, aurals_gpws_word());
    }
    trouble("G/S MODE OFF", 1); survh_state[SURV_GS_OFF] = 1; in_the_air(9000, 800, 140, 4, 1); hold(12, -300, 140); CHECK(!aurals_gpws_word() && !heard[AUR_GLIDESLOPE]);
    survh_state[SURV_GS_OFF] = 0; until(GPWS_GLIDE_SLOPE, 2, -300, 140);
    /* pause: the text stays, no voice repeats; replay: nothing, also when it runs backwards; after it 3 s of silence */
    trouble("pause", 0); in_the_air(4000, 700, 150, 4, 1); hold(4, 0, 150); until(GPWS_SINK_RATE, 20, -1800, 150); i = heard[AUR_SINK_RATE]; view[CS_PAUSED] = 1;
    hold(5, -1800, 150); CHECK(heard[AUR_SINK_RATE] == i); view[CS_PAUSED] = 0;
    trouble("replay", 0); in_the_air(4000, 1500, 150, 4, 1); view[CS_REPLAY] = 1;
    for (i = 0; i < 200; ++i) { A.alt += i < 100 ? -14 : 14; A.gear = 0; frame(-3000, 150); CHECK(!aurals_gpws_word() && !nd_data.gpws_pull_up); }
    A.gear = 1; A.alt = 330; view[CS_REPLAY] = 0; hold(2.5, -600, 150); CHECK(!aurals_gpws_word());
    /* outside view: the text without a voice; back inside the voice is there again */
    trouble("outside view", 0); in_the_air(4000, 700, 150, 4, 1); hold(4, 0, 150); view[CS_VIEW_EXTERNAL] = 1; until(GPWS_SINK_RATE, 20, -1800, 150);
    CHECK(!heard[AUR_SINK_RATE]); view[CS_VIEW_EXTERNAL] = 0; hold(2.2, -1800, 150); CHECK(heard[AUR_SINK_RATE] >= 1);

    /* TRAFFIC: once for each advisory, above 500 ft, with the transponder and TCAS on */
    for (i = 0; i < 5; ++i) {
        trouble("TRAFFIC", 1); if (i == 4) { hold(4, 0, 0); } else { in_the_air(40000, i == 1 ? 400 : 5000, 250, i == 1 ? 3 : 0, i == 1); if (i == 1) A.cas = 150; hold(4, 0, A.cas); }
        survh_state[SURV_XPDR_AUTO] = i != 2; survh_state[SURV_TCAS_LEVEL] = i == 3 ? 0 : 1; xp[X_TCAS].v = 14; hold(8, 0, A.cas);
        CHECK(heard[AUR_TRAFFIC] == (i == 0), "case %d: %d", i, heard[AUR_TRAFFIC]); xp[X_TCAS].v = 0; hold(1, 0, A.cas); xp[X_TCAS].v = 14; hold(3, 0, A.cas);
        CHECK(heard[AUR_TRAFFIC] == 2 * (i == 0), "case %d: %d", i, heard[AUR_TRAFFIC]);
    }

    /* a chime for every caution, also when MASTER CAUT is lit already; one per caution; none for a warning */
    trouble("chime", 1); V.ecam = 1; in_the_air(60000, 5000, 250, 0, 0); hold(15, 0, 250); CHECK(!fwsa_fws.master_caution && !heard[AUR_SINGLE_CHIME] && glare.chime);
    fwsa.in.gen_fault[0] = 1; hold(6, 0, 250); CHECK(fwsa_fws.master_caution && heard[AUR_SINGLE_CHIME] == 1, "%d", heard[AUR_SINGLE_CHIME]);
    fwsa.in.gen_fault[2] = 1; hold(6, 0, 250); CHECK(fwsa_fws.master_caution && heard[AUR_SINGLE_CHIME] == 2, "%d", heard[AUR_SINGLE_CHIME]);
    CHECK(!from_pack[AUR_SINGLE_CHIME]); hold(30, 0, 250); CHECK(heard[AUR_SINGLE_CHIME] == 2 && !aurals_crc_covers());
    fwsa.in.gen_fault[3] = 1; hold(1.4, 0, 250); fwsa.in.master_caution_pb = 1; hold(0.3, 0, 250); fwsa.in.master_caution_pb = 0; hold(6, 0, 250);
    CHECK(!fwsa_fws.master_caution && heard[AUR_SINGLE_CHIME] == 3, "MASTER CAUT pressed at once: %d", heard[AUR_SINGLE_CHIME]);
    fwsa.in.eng_fire_detected[0] = 1; hold(3, 0, 250); CHECK(aurals_crc_covers() && heard[AUR_CRC] == 1 && heard[AUR_SINGLE_CHIME] == 3);
    A.power = 0; hold(1, 0, 250); CHECK(!glare.chime);

    /* the pedals take over from the autobrake at 90 kt: the pack's voice, without it the chime; MASTER CAUT never without a sound */
    for (i = 0; i < 2; ++i) {
        trouble("AUTO BRK OFF", 1); V.ecam = 1; pack_on = i; in_the_air(9000, 1550, 150, 3, 1); hold(4, 0, 150); approach(0);
        CHECK(!fwsa_fws.master_caution); A.faster_cas = 3; A.brake = 1; while (A.cas > 90) frame(0, 60); A.brake = 0; hold(2.5, 0, 60);
        CHECK(fwsa_fws.master_caution && heard[AUR_SINGLE_CHIME] == !i && heard[AUR_AUTOBRAKE_OFF] == i && from_pack[AUR_AUTOBRAKE_OFF] == i,
              "pack %d: caution %d, %d chimes, voice %d", i, fwsa_fws.master_caution, heard[AUR_SINGLE_CHIME], heard[AUR_AUTOBRAKE_OFF]);
        hold(20, 0, 20); CHECK(!fwsa_fws.master_caution && heard[AUR_SINGLE_CHIME] == !i && heard[AUR_AUTOBRAKE_OFF] == i, "once");
    }

    /* the FlyByWire pack: its recordings of the alerts, stereo and with their own length; switched off again: ours */
    trouble("the FlyByWire pack", 0); pack_on = 1; in_the_air(9000, 1200, 165, 2, 0); down_to(505, -750, 155); until(GPWS_LOW_GEAR, 2, -750, 150); hold(0.7, -750, 150);
    CHECK(heard[AUR_TOO_LOW_GEAR] == 1 && from_pack[AUR_TOO_LOW_GEAR] == 1 && fabs(aur.core.seconds[AUR_TOO_LOW_GEAR] - 1) < 1e-6 && channel[0].volume == aural_pack_events[2].volume);
    A.gear = 1; until(GPWS_LOW_FLAPS, 40, -750, 150); CHECK(heard[AUR_TOO_LOW_FLAPS] == 1 && from_pack[AUR_TOO_LOW_FLAPS] == 1);
    pack_on = 0; frame(0, 150); CHECK(aur.core.seconds[AUR_TOO_LOW_FLAPS] == 0 && fabs(aur.core.seconds[AUR_SINGLE_CHIME] - 0.9) < 1e-3);
    puts("adapter                                        SURV switches, pause, replay, view, TRAFFIC, chime, AUTO BRK OFF, sound pack");
}

/* ---- the sound files ---- */
static void write_wav(const char *folder, const char *file, double seconds, int bits)
{
    char path[1300];
    int rate = 8000, n = (int)(seconds * rate), i;
    unsigned char h[44] = "RIFF\0\0\0\0WAVEfmt \x10\0\0\0\1\0\1\0";
    unsigned bytes = (unsigned)(n * bits / 8), size = bytes + 36;
    FILE *f;
    for (i = 0; i < 4; ++i) { h[4 + i] = (unsigned char)(size >> 8 * i); h[24 + i] = (unsigned char)(rate >> 8 * i); h[28 + i] = (unsigned char)((rate * bits / 8) >> 8 * i); h[40 + i] = (unsigned char)(bytes >> 8 * i); }
    h[32] = (unsigned char)(bits / 8); h[34] = (unsigned char)bits; memcpy(h + 36, "data", 4);
    snprintf(path, sizeof(path), "%s/%s/%s", work, folder, file); f = fopen(path, "wb"); if (!f) abort();
    fwrite(h, 1, 44, f);
    for (i = 0; i < n; ++i) { short v = i & 8 ? 9000 : -9000; unsigned char b = i & 8 ? 200 : 56; fwrite(bits == 8 ? (void *)&b : (void *)&v, 1, (size_t)bits / 8, f); }
    fclose(f);
}
static void folder(const char *name) { char path[1200]; snprintf(path, sizeof(path), "%s/%s", work, name); mkdir(path, 0777); }

int main(int argc, char **argv)
{
    int i;
    if (argc < 2) { puts("usage: test_part_alerts_flight <empty folder>"); return 2; }
    snprintf(work, sizeof(work), "%s", argv[1]);
    folder("plugin"); folder("plugin/sounds"); folder("plugin/sounds/cockpit"); folder("Resources"); folder("Resources/sounds"); folder("Resources/sounds/alert");
    refs.on_ground = &xp[X_ON_GROUND]; adirs_raw[AR_SPEED] = &xp[X_TIME];

    /* without a single file: the texts and the chimes still work, the log says what is missing */
    aurals_start();
    if (aur.loaded != 6 || !strstr(logged, "6/34 samples") || !strstr(logged, "5 of them are X-Plane's own voices or chimes") || !strstr(logged, "not all found") || logged[strlen(logged) - 1] != '\n') { puts(logged); return 1; }
    trouble("no sound files", 0); in_the_air(4000, 700, 150, 4, 1); hold(4, 0, 150); until(GPWS_SINK_RATE, 20, -1800, 150); CHECK(!heard[AUR_SINK_RATE]);
    aurals_stop();
    for (i = 0; i < AUR_COUNT; ++i) if (aural_files[i].file) write_wav("plugin/sounds/cockpit", aural_files[i].file, i == AUR_RA_2500 ? 1.3 : 0.7, 16);
    write_wav("plugin/sounds/cockpit", "pull_up_old.wav", 1.5, 16);
    write_wav("Resources/sounds/alert", "sink.wav", 0.7, 8); write_wav("Resources/sounds/alert", "glideslope.wav", 0.65, 8); write_wav("Resources/sounds/alert", "tcas.wav", 1.4, 8);
    aurals_start();
    if (aur.loaded != 34 || !strstr(logged, "34/34 samples loaded") || strstr(logged, "not ")) { puts(logged); return 1; }

    cold_and_dark_to_parking(); approaches(); circuits(); go_arounds();
    bad_cases(); adapter_cases();
    glare.chime = 1; aurals_stop();
    if (glare.chime) { puts("without the chime MASTER CAUT must have its beeps again"); return 1; }
    printf("alerts in whole flights: passed, %d frames of normal flight without a text, a voice or a chime\n", frames);
    return 0;
}
