/* SPDX-License-Identifier: GPL-3.0-or-later
 * Hardware panels at work: the cockpit's plugin (FCU, EFIS, glareshield, autobrake, a380x_hardware.inc) and the real autopilot
 * A380XAFS are two plugins in one stand-in X-Plane, loaded in either order. Panels send X-Plane's standard commands and turn its
 * dials; the A380's own keys must move, once, and nobody may answer his own echo.
 */
/* with: test_afs_unit.c a380x_guidance.c a380x_fms_speeds.c a380x_avionics_core.c */
#include "test_xplane.h"
#include <sys/wait.h>
#include <unistd.h>
#include "XPLMNavigation.h"
#include "XPLMSound.h"
#include "a380x_efb.h"
#include "a380x_guidance.h"
#include "a380x_pfd_data.h"
#define ARRAY_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* ---- the autopilot plugin (test_afs_unit.c) ---- */
int afs_start(char *name, char *signature, char *text);
int afs_enable(void);
void afs_disable(void);
void afs_stop(void);
void afs_message(XPLMPluginID from, int message, void *param);

/* ---- what a380x_avionics.c has around the modules under test ---- */
typedef struct {
    XPLMDataRef baro, baro_standard, nav_type, nav_horizontal, nav_vertical, nav_loc, nav_gs, nav_course, nav_distance;
    XPLMDataRef nav_frequency, nav_identifier, nav_has_dme;
    char nav_ident[16];
    float nav_frequency_mhz, nav_dme_nm; int nav_dme_valid;
    float ias_trend_value, previous_ias_value, baro_hpa_value, loc_dots, gs_dots;
    int ias_trend_visible, trend_initialized, baro_std, loc_valid, gs_valid, ls_visible, nd_mode;
    float ias_value, altitude_value, vertical_speed_value, pitch_value, roll_value, heading_value, radio_altitude_value, mach_value, nd_range_nm;
    int navigation_valid, air_valid, altitude_valid, vertical_speed_valid, attitude_valid, heading_valid, radio_altitude_valid, display_valid;
} Side;
static struct { XPLMDataRef avionics_power, on_ground, ground_track; Side side[2]; } refs;
static struct { int fma_a1a2, fma_a3, fma_b1, fma_c1, fma_d1d2, flight_phase; } published;
static A380XGuidanceState guidance;
static A380XGuidanceInputs guidance_inputs;
static A380XPfdGuidance pfd_guidance;
static A380XFmsFeed fms_feed;
static int plugin_enabled = 1;
static float throttle_values[4], gear_values[5] = {1, 1, 1, 1, 1}, flap_value, ground_speed_knots, ground_track_degrees;
static XPLMDataRef find_required(const char *name, int *ok) { XPLMDataRef r = XPLMFindDataRef(name); if (!r) *ok = 0; return r; }
static void read_side(Side *side, int powered) { side->display_valid = powered; }
static int a380x_failed(int id) { (void)id; return 0; }
static int laws;
void *a380x_fbw_laws_create(void) { return &laws; }          /* the C guidance stands by behind A380XAFS */
void a380x_fbw_laws_destroy(void *context) { (void)context; }
void a380x_fbw_laws_reset(void *context) { (void)context; }
const char *a380x_fbw_laws_fault(void *context) { (void)context; return ""; }
int a380x_fbw_laws_step(void *context, const A380XGuidanceInputs *in, A380XGuidanceState *state, double dt)
{ (void)context; (void)in; (void)state; (void)dt; return 0; }
static int fwsa_available(void) { return 0; }
static int fwsa_clr_pending(void) { return 0; }
static int fwsa_fail_page(void) { return -1; }
static int fwsa_status_requested(void) { return 0; }
static int fwsa_status_normal(void) { return 1; }
static int fwsa_auto_page(void) { return 0; }
static int fwsa_master_warning(void) { return 0; }
static int fwsa_master_caution(void) { return 0; }
static int aurals_crc_covers(void) { return 1; }
typedef struct { XPLMPCMComplete_f done; void *refcon; int plays; } Tone;
static Tone tone[2];
static int tones = -1;                                       /* -1: X-Plane plays nothing */
FMOD_CHANNEL *XPLMPlayPCMOnBus(void *data, uint32_t bytes, FMOD_SOUND_FORMAT format, int rate, int channels, int loop, XPLMAudioBus bus,
                               XPLMPCMComplete_f done, void *refcon)
{
    (void)data; (void)bytes; (void)format; (void)rate; (void)channels; (void)loop; (void)bus;
    if (tones < 0) return NULL;
    tone[tones].done = done; tone[tones].refcon = refcon; tone[tones].plays = 1;
    return (FMOD_CHANNEL *)&tone[tones++];
}
FMOD_RESULT XPLMStopAudio(FMOD_CHANNEL *channel) { ((Tone *)channel)->plays = 0; return FMOD_OK; }
FMOD_RESULT XPLMSetAudioVolume(FMOD_CHANNEL *channel, float volume) { (void)channel; (void)volume; return FMOD_OK; }
XPLMNavRef XPLMFindNavAid(const char *a, const char *b, float *c, float *d, int *e, XPLMNavType t)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)t; return XPLM_NAV_NOT_FOUND; }
void XPLMGetNavAidInfo(XPLMNavRef r, XPLMNavType *t, float *a, float *b, float *c, int *d, float *e, char *f, char *g, char *h)
{ (void)r; (void)t; (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; }
int XPLMCountFMSEntries(void) { return 0; }
int XPLMGetDestinationFMSEntry(void) { return 0; }
void XPLMSetDestinationFMSEntry(int i) { (void)i; }
int XPLMGetDisplayedFMSEntry(void) { return 0; }
void XPLMSetDisplayedFMSEntry(int i) { (void)i; }
void XPLMGetFMSEntryInfo(int i, XPLMNavType *t, char *id, XPLMNavRef *r, int *alt, float *la, float *lo)
{ (void)i; (void)t; (void)id; (void)r; (void)alt; (void)la; (void)lo; }
void XPLMGetNthAircraftModel(int i, char *file, char *path) { (void)i; file[0] = path[0] = 0; }
static char tablet[200];
static int tablet_lines;
void a380x_efb_tell(A380XEfbTell kind, const char *text)
{
    assert(kind == A380X_EFB_REFUSAL && strlen(text) < 160);
    snprintf(tablet, sizeof(tablet), "%s", text); ++tablet_lines;
}
const char *a380x_efb_setting(const char *key, const char *fallback) { (void)key; return fallback; }
unsigned a380x_efb_settings_revision(void) { return 1; }
static int surv_flights, radio_flights;
static void survh_new_flight(void) { ++surv_flights; }
static void rmpa_new_flight(void) { ++radio_flights; }
/* FlyByWire's systems as a380x_wasm_owns.inc shows them: not there, or their brake computer at work. It looks at its switches once
 * a frame, not while X-Plane is paused, and sends the selector back a second after a mode that it does not arm. */
#define A380X_WASM_OWNS_INC 1
#include "a380x_wasm_link.h"
static int fbw_brakes, fbw_first;
static struct { double selector, button; int selector_was, button_was, armed, send_back, refuses; float refused; } bcu;
static inline int wasm_owned(uint32_t bit) { return fbw_brakes && bit == A380X_WASM_OWNS_BRAKES; }
static inline int wasm_took(uint32_t bit) { (void)bit; return 0; }
static inline void wasm_send_event(const char *name, uint32_t d0, uint32_t d1) { (void)name; (void)d0; (void)d1; }
static inline void wasm_send_lvar(const char *name, double value)
{
    if (!strcmp(name, "A32NX_AUTOBRAKES_SELECTED_MODE")) bcu.selector = value;
    if (!strcmp(name, "A32NX_OVHD_AUTOBRK_RTO_ARM_IS_PRESSED")) bcu.button = value;
}
static inline double wasm_get_lvar(const char *name, double fallback)
{
    if (fbw_brakes && !strcmp(name, "A32NX_AUTOBRAKES_ARMED_MODE")) return bcu.armed;
    if (fbw_brakes && !strcmp(name, "A32NX_AUTOBRAKES_DISARM_KNOB_REQ")) return bcu.send_back;
    return fallback;
}
static void fbw_frame(float dt)
{
    int selector = (int)bcu.selector, button = bcu.button > 0.5;
    if (!fbw_brakes || xp_get("sim/time/paused")) return;
    if (button && !bcu.button_was) bcu.armed = bcu.armed == 6 || bcu.refuses ? 0 : 6;
    else if (selector != bcu.selector_was) bcu.armed = selector == 1 || bcu.refuses ? 0 : selector;     /* BTV: no exit chosen */
    bcu.selector_was = selector; bcu.button_was = button;
    bcu.refused = selector && (bcu.armed == 0 || bcu.armed == 6) ? bcu.refused + dt : 0;
    bcu.send_back = bcu.refused > 1.0f;
}
#include "a380x_afs_link.inc"
#define A380X_XPAP_DATAREF 1        /* as in the plugin: the switch to X-Plane's own autopilot */
#include "a380x_fcu_adapter.inc"
#include "a380x_efis.inc"
#include "a380x_glareshield.inc"
#include "a380x_center_right.inc"
static void btva_autobrake_inputs(A380XAutobrakeInputs *in, double dt, int mode, int active) { (void)in; (void)dt; (void)mode; (void)active; }
#include "a380x_hardware.inc"
static int efis_nd_nearest_airport(float range_nm, char icao[5]) { (void)range_nm; icao[0] = 0; return 0; }
static void efis_nd_rescan(void) { }

/* ---- one X-Plane, two plugins ---- */
#define AP(name) "sim/autopilot/" name
#define FCU(name) "a380x/xp12/fcu/" name
#define DIAL_SPEED "sim/cockpit2/autopilot/airspeed_dial_kts_mach"
#define DIAL_HEADING "sim/cockpit2/autopilot/heading_dial_deg_mag_pilot"
#define DIAL_HEADING_2 "sim/cockpit2/autopilot/heading_dial_deg_mag_copilot"
#define DIAL_ALTITUDE "sim/cockpit2/autopilot/altitude_dial_ft"
#define DIAL_VS "sim/cockpit2/autopilot/vvi_dial_fpm"
#define DIAL_FPA "sim/cockpit2/autopilot/fpa"
static const char *const dials[] = {DIAL_SPEED, DIAL_HEADING, DIAL_HEADING_2, DIAL_ALTITUDE, DIAL_VS, DIAL_FPA,
                                    "sim/cockpit2/autopilot/airspeed_is_mach", "sim/cockpit2/autopilot/trk_fpa"};
static int autopilot_first;

static void levers(double tla)
{
    char name[64];
    for (int i = 1; i <= 4; ++i) { snprintf(name, sizeof(name), "a380x/xp12/thrust/tla_%d", i); xp_set(name, tla); }
}
static int levers_command(XPLMCommandRef c, XPLMCommandPhase phase, void *refcon)
{ (void)c; (void)refcon; if (phase == xplm_CommandBegin) levers(100); return 1; }

/* A switch of another module: its state and a command for a step each way. */
typedef struct { double *value; int step, last; } Switch;
static Switch switches[2 * ARRAY_LEN(a380x_hw_selectors)];
static int switch_count;
static int switch_command(XPLMCommandRef c, XPLMCommandPhase phase, void *refcon)
{
    Switch *s = refcon;
    (void)c;
    if (phase == xplm_CommandBegin) *s->value = s->step ? fmin(s->last, fmax(0, *s->value + s->step)) : !*s->value;
    return 1;
}
static void other_modules(void)
{
    char word[24];
    for (int i = 0; i < ARRAY_LEN(a380x_hw_selectors); ++i) {
        const A380XHwSelector *row = &a380x_hw_selectors[i];
        int count = 0;
        XpRef *state;
        if (row->how != A380X_HW_TURN || XPLMFindDataRef(row->state)) continue;      /* A/SKID is real */
        while (a380x_hw_word(row->keys, count, 0, word, sizeof(word))) ++count;
        state = xp_new_ref(row->state);
        for (int up = 0; up < 2; ++up) {
            Switch *s = &switches[switch_count++];
            s->value = state->v; s->last = count - 1; s->step = up ? 1 : -1;
            XPLMRegisterCommandHandler(XPLMCreateCommand(up ? row->up : row->down, "Another module"), switch_command, 1, s);
        }
    }
    XPLMRegisterCommandHandler(XPLMCreateCommand("a380x/xp12/thrust/levers_toga", "Another module"), levers_command, 1, NULL);
}

/* 10000 ft, 250 kt, heading 088 magnetic, engines at CL, nothing engaged. */
static void aircraft(void)
{
    static const struct { const char *name; double value; } start[] = {
        {"sim/cockpit2/gauges/indicators/airspeed_kts_pilot", 250}, {"sim/cockpit2/gauges/indicators/mach_pilot", 0.45},
        {"sim/flightmodel/position/true_airspeed", 150}, {"sim/cockpit2/gauges/indicators/altitude_ft_pilot", 10000},
        {"sim/cockpit2/gauges/indicators/radio_altimeter_height_ft_pilot", 2500}, {"sim/flightmodel/position/true_theta", 2.5},
        {"sim/flightmodel/position/psi", 90}, {"sim/flightmodel/position/true_psi", 90}, {"sim/flightmodel/position/mag_psi", 88},
        {"sim/flightmodel/position/local_vx", 150}, {"sim/flightmodel/position/latitude", 47}, {"sim/flightmodel/position/longitude", 8},
        {"sim/flightmodel/position/elevation", 3048}, {"sim/flightmodel2/misc/AoA_angle_degrees", 3}, {"sim/flightmodel/forces/g_nrml", 1},
        {"sim/flightmodel/weight/m_total", 450000}, {"sim/time/sim_speed_actual", 1}, {"sim/aircraft/engine/acf_num_engines", 4},
        {"sim/cockpit2/switches/avionics_power_on", 1}, {"sim/cockpit2/electrical/bus_volts", 28}, {"sim/aircraft/view/acf_Vno", 340},
        {"sim/aircraft/gear/acf_has_abs", 1}, {"sim/cockpit2/gauges/actuators/barometer_setting_in_hg_pilot", 29.92},
        {"sim/cockpit2/gauges/actuators/barometer_setting_in_hg_copilot", 29.92}, {"sim/cockpit2/autopilot/autothrottle_enabled", -1},
        {DIAL_SPEED, 120}, {DIAL_HEADING, 15}, {DIAL_HEADING_2, 15}, {DIAL_ALTITUDE, 3300}, {DIAL_VS, 700}, {DIAL_FPA, 0},
        {"sim/flightmodel/position/hpath", 90}, {"sim/flightmodel/position/magnetic_variation", 2}};
    char name[64];
    int i;
    for (i = 0; i < ARRAY_LEN(start); ++i) xp_set(start[i].name, start[i].value);
    for (i = 0; i < 4; ++i) {
        xp_set_at("sim/flightmodel/engine/ENGN_running", i, 1); xp_set_at("sim/flightmodel/engine/ENGN_N1_", i, 80);
        xp_set_at("sim/flightmodel/engine/ENGN_thro_use", i, 0.6);
        snprintf(name, sizeof(name), "a380x/xp12/thrust/tla_%d", i + 1); xp_new_ref(name)->v[0] = 25;
        snprintf(name, sizeof(name), "a380x/xp12/thrust/engine_command_%d", i + 1); xp_new_ref(name)->v[0] = 0.9;
    }
    for (i = 0; i < 500; ++i) { xp_set_at("sim/joystick/joystick_axis_maximum", i, 1); xp_set_at("sim/joystick/joystick_axis_values", i, 0.5); }
    xp_set_at("sim/joystick/joystick_axis_assignments", 0, 1); xp_set_at("sim/joystick/joystick_axis_assignments", 1, 2);   /* a centred stick */
}
static void cockpit_reads(void)
{
    for (int i = 0; i < 2; ++i) {
        Side *s = &refs.side[i];
        s->ias_value = (float)xp_get("sim/cockpit2/gauges/indicators/airspeed_kts_pilot"); s->mach_value = (float)xp_get("sim/cockpit2/gauges/indicators/mach_pilot");
        s->altitude_value = (float)xp_get("sim/cockpit2/gauges/indicators/altitude_ft_pilot"); s->heading_value = (float)xp_get("sim/flightmodel/position/mag_psi");
        s->radio_altitude_value = (float)xp_get("sim/cockpit2/gauges/indicators/radio_altimeter_height_ft_pilot");
        s->vertical_speed_value = (float)xp_get("sim/cockpit2/gauges/indicators/vvi_fpm_pilot"); s->pitch_value = 2.5f;
        s->navigation_valid = s->air_valid = s->altitude_valid = s->vertical_speed_valid = s->attitude_valid = s->heading_valid = 1;
        s->radio_altitude_valid = s->display_valid = 1;
    }
    ground_speed_knots = 291.6f; ground_track_degrees = (float)xp_get("sim/flightmodel/position/hpath");
}
static void cockpit_frame(float dt)
{
    afsl_update(dt); cockpit_reads(); update_guidance(dt); efis_update(dt); glare_update(dt); center_right_update(dt); hw_update(dt);
}
static void autopilot_frame(float dt) { for (int i = 0; i < xp_loop_count; ++i) if (xp_loops[i]) xp_loops[i](dt, dt, 0, NULL); }
static void frames(int n)
{
    while (n-- > 0) {
        xp_frame(0.05);
        if (!xp_get("sim/time/paused")) xp_set("sim/time/total_flight_time_sec", xp_now);
        if (fbw_first) fbw_frame(0.05f);
        if (autopilot_first) { autopilot_frame(0.05f); cockpit_frame(0.05f); } else { cockpit_frame(0.05f); autopilot_frame(0.05f); }
        if (!fbw_first) fbw_frame(0.05f);
    }
}
static void autopilot_start(void)
{
    char a[256], b[256], c[256];
    assert(afs_start(a, b, c) && afs_enable());
    xp_plugins[1].signature = "a380x.afs"; xp_plugins[1].enabled = 1;
}
/* ---- what the tests look at ---- */
static double fcu_shows(const char *name) { char full[96]; snprintf(full, sizeof(full), "a380x/xp12/fcu/%s", name); return xp_get(full); }
static void times(const char *command, int n) { while (n-- > 0) xp_press(command); }      /* all in one picture: a fast knob */
static int said;
static int told(const char *begins)      /* one new sentence, on the screen and on the tablets */
{
    const char *last = xp_spoken_count ? xp_spoken[(xp_spoken_count - 1) % 8] : "";
    int n = xp_spoken_count - said, right = n == 1 && tablet_lines == 1 && !strncmp(last, begins, strlen(begins)) && !strcmp(tablet, last);
    if (!right) printf("%d sentences on the screen, %d on the tablets: %s\n", n, tablet_lines, last);
    said = xp_spoken_count; tablet_lines = 0;
    return right;
}
static int silent(void)
{
    int n = xp_spoken_count - said;
    if (n) printf("said: %s\n", xp_spoken[(xp_spoken_count - 1) % 8]);
    said = xp_spoken_count; tablet_lines = 0;
    return !n;
}
static void forget(void) { said = xp_spoken_count; tablet_lines = 0; }
static int dial_writes(void) { int n = 0; for (int i = 0; i < ARRAY_LEN(dials); ++i) { n += xp(dials[i])->writes; xp(dials[i])->writes = 0; } return n; }
static int sent(void) { int n = 0; for (int i = 0; i < xp_command_count; ++i) { n += xp_commands[i].sent; xp_commands[i].sent = 0; } return n; }
/* the four windows on both sides */
static int all_show(double speed, double heading, double altitude)
{
    int same = fcu_shows("selected_speed") == speed && fcu_shows("selected_heading") == heading && fcu_shows("selected_altitude") == altitude
        && xp_get(DIAL_SPEED) == speed && xp_get(DIAL_HEADING) == heading && xp_get(DIAL_HEADING_2) == heading && xp_get(DIAL_ALTITUDE) == altitude;
    if (!same) printf("FCU %g %g %g, X-Plane %g %g %g %g\n", fcu_shows("selected_speed"), fcu_shows("selected_heading"), fcu_shows("selected_altitude"),
                      xp_get(DIAL_SPEED), xp_get(DIAL_HEADING), xp_get(DIAL_HEADING_2), xp_get(DIAL_ALTITUDE));
    return same;
}

/* A pilot with a mouse: X-Plane's dials are only read. */
static void test_mouse_only(void)
{
    frames(100); assert(silent() && !dial_writes() && !sent());
    times(FCU("heading_up"), 3); times(FCU("altitude_up"), 2); xp_press(FCU("speed_down"));
    frames(100);
    assert(fcu_shows("selected_heading") == 91 && fcu_shows("selected_altitude") == 12000 && fcu_shows("selected_speed") == 249);
    assert(!dial_writes() && xp_get(DIAL_HEADING) == 15 && xp_get(DIAL_ALTITUDE) == 3300 && !xp_logged("an autopilot panel is in use"));
    sent();
}

/* A panel with knobs. */
static void test_knobs(void)
{
    double by_mouse;
    xp_press("a380x/xp12/fcu/altitude_step_100"); frames(5); assert(fcu_shows("altitude_step_ft") == 100 && !dial_writes());
    times(AP("heading_up"), 40);                                 /* turned fast: many in one picture */
    frames(10); assert(all_show(249, 131, 12000) && xp_logged("an autopilot panel is in use"));
    times(AP("altitude_up"), 25); times(AP("airspeed_down"), 9); times(AP("heading_down"), 31);
    frames(10); assert(all_show(240, 100, 14500));
    for (int i = 0; i < 20; ++i) { xp_press(AP("heading_up")); xp_press(AP("heading_copilot_up")); frames(1); }   /* and one per picture */
    frames(10); assert(all_show(240, 140, 14500));
    times(AP("heading_down"), 141); frames(10); assert(all_show(240, 359, 14500));     /* through north */
    times(AP("heading_up"), 2); frames(10); assert(all_show(240, 1, 14500));
    /* held: as many steps as the A380's own knob makes in the same time */
    XPLMCommandBegin((XPLMCommandRef)xp_command(FCU("altitude_down"))); frames(40); XPLMCommandEnd((XPLMCommandRef)xp_command(FCU("altitude_down")));
    frames(10); by_mouse = 14500 - fcu_shows("selected_altitude"); assert(by_mouse >= 1500);
    XPLMCommandBegin((XPLMCommandRef)xp_command(AP("altitude_up"))); frames(40); XPLMCommandEnd((XPLMCommandRef)xp_command(AP("altitude_up")));
    frames(20); assert(fabs(fcu_shows("selected_altitude") - 14500) <= 100 && xp_get(DIAL_ALTITUDE) == fcu_shows("selected_altitude"));
    while (fcu_shows("selected_altitude") > 14500) { xp_press(AP("altitude_down")); frames(3); }
    while (fcu_shows("selected_altitude") < 14500) { xp_press(AP("altitude_up")); frames(3); }
    frames(10); assert(all_show(240, 1, 14500));
    /* V/S: the window opens with the first click, X-Plane's dial shows it only while it is open */
    xp_press(AP("vertical_speed")); frames(5); times(AP("vertical_speed_up"), 7); times(AP("nose_up"), 3); frames(10);
    assert(fcu_shows("selected_vertical_speed") == 1000 && xp_get(DIAL_VS) == 1000);
    xp_press(AP("altitude_hold")); frames(20); assert(xp_get(DIAL_VS) == 0 && silent());
    assert(xp_command(AP("heading_up"))->reached == 0 && xp_command(AP("altitude_up"))->reached == 0);
    /* and now nobody does anything */
    dial_writes(); sent(); frames(400); assert(!dial_writes() && !sent() && silent());
}

/* Every command presses the keys of its row, once, and X-Plane itself gets only what it shall get as well. */
static void test_every_key(void)
{
    for (int i = 0; i < ARRAY_LEN(a380x_hw_commands); ++i) {
        const A380XHwCommand *row = &a380x_hw_commands[i];
        XpCommand *stock = xp_command(row->stock);
        int before = stock->reached, k;
        /* these depend on the state of the aircraft: below */
        if (row->act >= A380X_HW_TRKFPA && row->act != A380X_HW_GLIDE) continue;
        if (!strcmp(row->stock, AP("fdir_toggle"))) continue;    /* A380XAFS knows this one itself: whoever is first takes it */
        frames(20);
        if (row->act == A380X_HW_GLIDE && fcu_shows("approach_active")) { xp_press(FCU("approach_toggle")); frames(20); }
        sent();
        xp_press(row->stock);
        assert(stock->reached - before == ((row->flags & A380X_HW_ALSO) != 0));
        for (k = 0; k < xp_command_count; ++k) {
            const XpCommand *c = &xp_commands[k];
            int own = (row->own && !strcmp(c->name, row->own)) || (row->other && !strcmp(c->name, row->other));
            if (c == stock) continue;
            if (!own && row->own && (strstr(row->own, "/selector_") || strstr(row->own, "/takeover_"))) continue;   /* these press on */
            if (c->sent != own) { printf("%s: %s pressed %d times\n", row->stock, c->name, c->sent); exit(1); }
        }
    }
    frames(100); forget();
}

static int at_heading(double heading) { return fcu_shows("selected_heading") == heading; }
/* Buttons that have to know something first. */
static void test_clever_buttons(void)
{
    /* HDG and V/S, not TRK and FPA; what the aircraft does now goes into the windows */
    if (fcu_shows("trk_fpa")) xp_press(FCU("trk_fpa_toggle"));
    if (fcu_shows("mach_mode")) xp_press(FCU("speed_mach_toggle"));
    assert(fcu_shows("fd_active") == 0); xp_press(AP("fdir_on")); xp_press(AP("fdir2_on"));     /* off after an odd number of toggles */
    frames(120); forget(); assert(fcu_shows("fd_active") == 1);
    xp_press(AP("heading_sync")); xp_press(AP("altitude_sync")); frames(10); assert(at_heading(88) && fcu_shows("selected_altitude") == 10000);
    times(AP("heading_up"), 5); xp_press(AP("airspeed_sync")); frames(10); assert(all_show(250, 93, 10000));
    xp_press(AP("wing_leveler")); times(AP("altitude_up"), 50); frames(10); assert(all_show(250, 88, 15000));
    xp_set("sim/cockpit2/gauges/indicators/vvi_fpm_pilot", 830); xp_set("sim/flightmodel/position/vh_ind", 830 / 196.85); frames(5);
    xp_press(AP("vertical_speed")); xp_press(AP("vertical_speed_sync")); frames(10); assert(fcu_shows("selected_vertical_speed") == 800);
    xp_set("sim/cockpit2/gauges/indicators/vvi_fpm_pilot", 0); xp_set("sim/flightmodel/position/vh_ind", 0); frames(5);
    xp_press(AP("return_to_level")); frames(10); assert(at_heading(88) && fcu_shows("selected_vertical_speed") == 0 && !fcu_shows("ap1_active"));
    /* TRK/FPA: asked for twice in one picture, switched once */
    xp_press(AP("track")); xp_press(AP("fpa")); frames(10); assert(fcu_shows("trk_fpa") == 1 && xp_get("sim/cockpit2/autopilot/trk_fpa") == 1);
    xp_press(AP("vertical_speed")); times(AP("vertical_speed_up"), 4); frames(10); assert(fabs(xp_get(DIAL_FPA) - 0.4) < 0.001 && xp_get(DIAL_VS) == 0);
    xp_press(AP("track")); frames(10); assert(fcu_shows("trk_fpa") == 1);
    xp_press(AP("trkfpa")); frames(10); assert(fcu_shows("trk_fpa") == 0);
    /* flight directors: a panel for two pilots sends both commands */
    assert(fcu_shows("fd_active") == 1);
    xp_press(AP("fdir_on")); xp_press(AP("fdir2_on")); frames(10); assert(fcu_shows("fd_active") == 1);
    xp_press(AP("fdir_command_bars_off")); xp_press(AP("fdir2_command_bars_off")); frames(10); assert(fcu_shows("fd_active") == 0);
    xp_press(AP("fdir_command_bars_on")); xp_press(AP("fdir2_command_bars_on")); frames(10); assert(fcu_shows("fd_active") == 1);
    xp_press(AP("fdir_toggle")); frames(10); assert(fcu_shows("fd_active") == 0);
    xp_press(AP("fdir_toggle")); frames(10); assert(fcu_shows("fd_active") == 1);
    /* Mach: the dial and its unit */
    xp_press(AP("knots_mach_toggle")); frames(10);
    assert(fcu_shows("mach_mode") == 1 && xp_get("sim/cockpit2/autopilot/airspeed_is_mach") == 1 && fabs(xp_get(DIAL_SPEED) - 0.45) < 1e-6);
    times(AP("airspeed_up"), 3); frames(10); assert(fabs(xp_get(DIAL_SPEED) - 0.48) < 1e-6 && fabs(fcu_shows("selected_mach") - 0.48) < 1e-6);
    xp_press(AP("knots_mach_toggle")); frames(10); assert(xp_get("sim/cockpit2/autopilot/airspeed_is_mach") == 0 && xp_get(DIAL_SPEED) > 200);
    forget();
}

static int mode_line(int lateral, int vertical)
{
    int same = (int)guidance.lateral_mode == lateral && (int)guidance.vertical_mode == vertical;
    if (!same) printf("lateral mode %d, vertical mode %d\n", (int)guidance.lateral_mode, (int)guidance.vertical_mode);
    return same;
}
/* The buttons that every panel has, first those of a Honeycomb Bravo as X-Plane's own profile sends them: what is the mode then? */
static void test_known_buttons(void)
{
    xp_press(AP("altitude_sync")); times(AP("altitude_up"), 50); frames(60); assert(fcu_shows("selected_altitude") == 15000); forget();
    xp_press(AP("heading")); xp_press(AP("vertical_speed")); frames(20); assert(mode_line(A380X_C1_HDG, A380X_B1_VS) && silent());
    assert(xp_get("sim/cockpit2/autopilot/heading_mode") == 1 && xp_get("sim/cockpit2/autopilot/altitude_mode") == 4);     /* HDG and VS light */
    xp_press(AP("altitude_hold")); frames(20); assert(mode_line(A380X_C1_HDG, A380X_B1_ALT) && silent());
    assert(xp_get("sim/cockpit2/autopilot/altitude_mode") == 6);
    xp_press(AP("back_course")); frames(5); assert(fcu_shows("loc_active") == 1 && fcu_shows("approach_active") == 0);
    xp_press(AP("back_course")); frames(5); assert(fcu_shows("loc_active") == 0);
    xp_press(AP("approach")); frames(5); assert(fcu_shows("approach_active") == 1);
    xp_press(AP("glide_slope")); frames(5); assert(fcu_shows("approach_active") == 1);
    xp_press(AP("approach")); frames(60); assert(fcu_shows("approach_active") == 0); forget();
    xp_press(AP("hdg_nav")); frames(5); assert(told("NAV is not available") && mode_line(A380X_C1_HDG, A380X_B1_ALT));
    xp_press(AP("autothrottle_toggle")); frames(20); assert(fcu_shows("athr_active") == 1);
    xp_press(AP("servos_toggle")); frames(20); assert(fcu_shows("ap1_active") == 1 && !fcu_shows("ap2_active"));
    xp_press(AP("servos_toggle")); xp_press(AP("autothrottle_toggle")); frames(20); assert(!fcu_shows("ap1_active") && !fcu_shows("athr_active") && silent());
    /* the others */
    xp_press(AP("level_change")); frames(20); assert(mode_line(A380X_C1_HDG, A380X_B1_OP_CLB) && xp_get("sim/cockpit2/autopilot/altitude_mode") == 5);
    times(AP("altitude_down"), 80); xp_press(AP("altitude_arm")); frames(20); assert(mode_line(A380X_C1_HDG, A380X_B1_OP_DES) && silent());
    frames(60); xp_press(AP("vnav")); frames(5); assert(told("A managed descent needs NAV.") && mode_line(A380X_C1_HDG, A380X_B1_OP_DES));
    times(AP("airspeed_up"), 20); xp_press(AP("airspeed_sync")); frames(60); assert(fcu_shows("selected_speed") == 250 && !fcu_shows("speed_managed") && silent());
    xp_press(AP("spd_intv")); frames(5); assert(told("Managed speed is not available") && !fcu_shows("speed_managed"));
    times(AP("altitude_up"), 80); xp_press(AP("altitude_hold")); frames(20); assert(mode_line(A380X_C1_HDG, A380X_B1_ALT));
}

/* What the aircraft refuses it says, once, wherever the button is. */
static void test_refusals(void)
{
    frames(200); forget();
    xp_press(AP("NAV")); assert(!fcu_shows("ap1_active")); frames(5); assert(told("LOC is armed, but no localizer is received yet."));
    xp_press(AP("back_course")); frames(50); assert(silent());                                  /* off again */
    xp_press(AP("hdg_nav")); frames(5); assert(told("NAV is not available: there is no flight plan."));
    xp_press(AP("hdg_nav")); xp_press(AP("gpss")); frames(50); assert(silent());                /* not again for the next 5 seconds */
    frames(120); xp_press(AP("hdg_nav")); frames(5); assert(told("NAV is not available"));
    xp_press(AP("spd_intv")); frames(50); assert(told("Managed speed is not available: the FMS has no speed target."));
    /* a stick that rests off centre */
    xp_set_at("sim/joystick/joystick_axis_values", 0, 0.78); frames(50);
    xp_press(AP("servos_toggle")); frames(5); assert(told("AP1 not engaged: the sidestick is 56 % off centre.") && !fcu_shows("ap1_active"));
    xp_press(AP("servos_on")); frames(50); assert(silent());
    xp_set_at("sim/joystick/joystick_axis_values", 0, 0.5); frames(60);
    xp_press(AP("servos_on")); frames(5); assert(fcu_shows("ap1_active") == 1 && silent());
    xp_press(AP("servos_on")); xp_press(AP("servos_on")); frames(5); assert(fcu_shows("ap1_active") == 1);      /* on is on */
    /* and pushed: the autopilot says why it has gone */
    xp_set_at("sim/joystick/joystick_axis_values", 0, 0.9); frames(60);
    assert(!fcu_shows("ap1_active") && told("AP1 disconnected: the sidestick was moved, 80 % off centre."));
    xp_set_at("sim/joystick/joystick_axis_values", 0, 0.5); frames(60);
    /* TO/GA of a throttle quadrant: never on the ground, not with the flaps up */
    xp_press(AP("take_off_go_around")); assert(told("No go-around with the flaps up.") && xp_get("a380x/xp12/thrust/tla_1") == 25);
    xp_set("sim/cockpit2/controls/flap_handle_request_ratio", 0.5); frames(110);
    xp_press(AP("take_off_go_around")); assert(silent() && xp_get("a380x/xp12/thrust/tla_1") == 100);
    levers(25); xp_set("sim/cockpit2/controls/flap_handle_request_ratio", 0); frames(20); forget();
}

/* The red button of a sidestick: AP off, without a word, for as long as it is held; which stick has priority is X-Plane's. */
static void test_red_button(void)
{
    /* what yokes, sidesticks and quadrants send with theirs */
    static const char *const off[] = {AP("servos_off_any"), AP("servos_fdir_off"), AP("servos_fdir2_off"), AP("servos_fdir_yawd_off"),
        AP("servos_fdir_yawd_trim_off"), AP("servos_yawd_off_any"), AP("servos_yawd_trim_off_any"), AP("ap_disc_trim_interrupt")};
    for (int i = 0; i < (int)ARRAY_LEN(off); ++i) {
        xp_press(AP("servos_on")); frames(10); assert(fcu_shows("ap1_active") == 1);
        xp_press(off[i]); frames(10); assert(fcu_shows("ap1_active") == 0 && fcu_shows("fd_active") == 1);
        xp_press(off[i]); frames(10);                                               /* the second press ends the warning */
        assert(!guidance.disconnect_seconds && silent());
    }
    levers(25); xp_press(AP("autothrottle_on")); xp_press(AP("autothrottle_arm")); frames(20); assert(fcu_shows("athr_active") == 1);
    xp_press(AP("autothrottle_off")); frames(20); assert(fcu_shows("athr_active") == 0 && silent());
    xp_press(AP("autothrottle_toggle")); frames(20); assert(fcu_shows("athr_active") == 1);
    xp_press(AP("autothrottle_toggle")); frames(20); assert(fcu_shows("athr_active") == 0 && silent());
    XpCommand *stock = xp_command(AP("priority_pb_right")), *own = xp_command("a380x/xp12/glareshield/takeover_right");
    int before = stock->reached;
    xp_press(AP("servos_on")); frames(10); assert(fcu_shows("ap1_active") == 1);
    forget();
    XPLMCommandBegin((XPLMCommandRef)stock); frames(3); assert(!fcu_shows("ap1_active") && own->held == 1);
    frames(40); XPLMCommandEnd((XPLMCommandRef)stock); assert(!own->held && stock->reached == before + 1);
    frames(40); assert(silent());
}

/* Software that writes X-Plane's dials (a panel with its own program, a tablet). */
static void test_dials_from_outside(void)
{
    xp_press(AP("airspeed_sync")); xp_press(AP("heading_sync")); xp_press(AP("altitude_sync")); frames(40); assert(all_show(250, 88, 10000));
    dial_writes();
    xp_set(DIAL_ALTITUDE, 23000); frames(10); assert(all_show(250, 88, 23000));
    xp_set(DIAL_HEADING, 270); frames(10); assert(all_show(250, 270, 23000));
    xp_set(DIAL_HEADING_2, 265); frames(10); assert(all_show(250, 265, 23000));
    xp_set(DIAL_SPEED, 281); frames(10); assert(all_show(281, 265, 23000));
    for (int i = 0; i < 30; ++i) { xp_set(DIAL_HEADING, xp_get(DIAL_HEADING) + 1); frames(1); }      /* turned */
    frames(20); assert(all_show(281, 295, 23000));
    xp_press(AP("vertical_speed")); frames(20); xp_set(DIAL_VS, -1500); frames(10); assert(fcu_shows("selected_vertical_speed") == -1500);
    /* the A380's own knob in between, and both at the same moment */
    xp_press(FCU("heading_down")); frames(10); assert(all_show(281, 294, 23000));
    xp_press(FCU("heading_down")); xp_set(DIAL_HEADING, 200); frames(30);
    assert(fcu_shows("selected_heading") == xp_get(DIAL_HEADING));
    /* nonsense, and an altitude above the ceiling: X-Plane's dial comes back to what the FCU has */
    xp_set(DIAL_ALTITUDE, NAN); frames(20); xp_set(DIAL_ALTITUDE, 99000); frames(40);
    assert(fcu_shows("selected_altitude") <= 49000 && xp_get(DIAL_ALTITUDE) == fcu_shows("selected_altitude"));
    xp_set(DIAL_ALTITUDE, 23000); frames(20);
    dial_writes(); sent(); frames(400); assert(!dial_writes() && !sent());
    forget();
}

/* No power, pause, replay, a new flight: nothing of that turns a knob, and afterwards both sides agree again. */
static void test_interruptions(void)
{
    double heading = fcu_shows("selected_heading"), speed = fcu_shows("selected_speed"), altitude = fcu_shows("selected_altitude");
    static const char *const flags[] = {"sim/time/is_in_replay", "sim/time/paused"};
    for (int i = 0; i < ARRAY_LEN(flags); ++i) {
        xp_set(flags[i], 1); dial_writes(); frames(10);
        if (!i) { xp_set(DIAL_HEADING, 10); xp_set(DIAL_ALTITUDE, 500); }                     /* the recording's own dials */
        frames(40); assert(!dial_writes());
        xp_set(flags[i], 0); frames(120); assert(all_show(speed, heading, altitude));
    }
    /* a panel that is turned during a pause: nobody can take it yet, and it is not put back; afterwards it counts */
    xp_set("sim/time/paused", 1); frames(10); xp_set(DIAL_HEADING, 211); dial_writes(); frames(40);
    assert(!dial_writes() && xp_get(DIAL_HEADING) == 211 && fcu_shows("selected_heading") == heading);
    xp_set("sim/time/paused", 0); frames(20); assert(all_show(speed, 211, altitude));
    xp_set("sim/cockpit2/switches/avionics_power_on", 0); xp_set_at("sim/cockpit2/electrical/bus_volts", 0, 0); frames(20);
    xp_set(DIAL_HEADING, 0); xp_set(DIAL_SPEED, 0); xp_set(DIAL_ALTITUDE, 0); dial_writes(); frames(60); assert(!dial_writes());
    xp_set("sim/cockpit2/switches/avionics_power_on", 1); xp_set_at("sim/cockpit2/electrical/bus_volts", 0, 28); frames(150);
    assert(xp_get(DIAL_HEADING) == fcu_shows("selected_heading") && xp_get(DIAL_ALTITUDE) == fcu_shows("selected_altitude"));
    xp_press(AP("airspeed_sync")); xp_press(AP("heading_sync")); xp_press(AP("altitude_sync")); frames(20); assert(all_show(250, 88, 10000));
    /* X-Plane sets its dials up for the new flight */
    hw_new_flight(); assert(surv_flights == 1 && radio_flights == 1 && center_right.ab_quiet > 0.0f);
    frames(5); xp_set(DIAL_HEADING, 0); xp_set(DIAL_ALTITUDE, 5000); xp_set(DIAL_SPEED, 200); frames(120); assert(all_show(250, 88, 10000));
    forget();
}

/* One command per position: 113 of them. */
static void test_positions(void)
{
    static const struct { const char *command, *state; int value; } meaning[] = {
        {"elec/lights/nose_taxi", "elec/lights/nose_switch", 1}, {"elec/lights/nose_to", "elec/lights/nose_switch", 2},
        {"elec/lights/strobe_auto", "elec/lights/strobe_switch", 1}, {"elec/lights/strobe_on", "elec/lights/strobe_switch", 2},
        {"elec/bat_selector_ess", "elec/bat/selector", 0}, {"elec/bat_selector_off", "elec/bat/selector", 2}, {"elec/bat_selector_bat1", "elec/bat/selector", 3},
        {"eng_start/selector_crank", "eng_start/selector", 0}, {"eng_start/selector_start", "eng_start/selector", 2},
        {"adirs/ir1_mode_nav", "adirs/ir1_mode", 1}, {"adirs/ir2_mode_att", "adirs/ir2_mode", 2}, {"adirs/ir3_mode_off", "adirs/ir3_mode", 0},
        {"cockpit/logo_lt_auto", "cockpit/logo_lt", 1}, {"cockpit/wing_lt_on", "cockpit/wing_lt", 1}, {"cockpit/emer_exit_lt_arm", "cockpit/emer_exit_lt", 1},
        {"cockpit/stby_compass_lt_ice", "cockpit/stby_compass_lt", 1}, {"cockpit/stby_compass_lt_compass", "cockpit/stby_compass_lt", 2},
        {"ovhd/ann_lt_test", "ovhd/ann_lt", 0}, {"ovhd/ann_lt_dim", "ovhd/ann_lt", 2}, {"cockpit/xbleed_shut", "cockpit/xbleed", 0}, {"cockpit/xbleed_open", "cockpit/xbleed", 2},
        {"switching/att_hdg_captain", "switching/att_hdg", 0}, {"switching/air_data_first_officer", "switching/air_data", 2},
        {"switching/fms_both_on_2", "switching/fms", 0}, {"switching/fms_both_on_1", "switching/fms", 2},
        {"wipers/captain_slow", "wipers/captain_selector", 1}, {"wipers/first_officer_fast", "wipers/first_officer_selector", 2},
        {"efis/captain/mode_ls", "efis/captain/mode", 0}, {"efis/captain/mode_vor", "efis/captain/mode", 1}, {"efis/captain/mode_nav", "efis/captain/mode", 2},
        {"efis/captain/mode_arc", "efis/captain/mode", 3}, {"efis/first_officer/mode_plan", "efis/first_officer/mode", 4},
        {"efis/captain/range_zoom", "efis/captain/range_index", 0}, {"efis/captain/range_10", "efis/captain/range_index", 1},
        {"efis/first_officer/range_80", "efis/first_officer/range_index", 4}, {"efis/first_officer/range_640", "efis/first_officer/range_index", 7},
        {"efis/captain/baro_hpa", "efis/captain/baro_inhg", 0}, {"center_right/antiskid_on", "center_right/antiskid_on", 1},
        {"center_right/autobrake_disarm", "center_right/autobrake_selected", 0}, {"center_right/autobrake_btv", "center_right/autobrake_selected", 1},
        {"center_right/autobrake_lo", "center_right/autobrake_selected", 2}, {"center_right/autobrake_2", "center_right/autobrake_selected", 3},
        {"center_right/autobrake_3", "center_right/autobrake_selected", 4}, {"center_right/autobrake_hi", "center_right/autobrake_selected", 5}};
    char name[128], word[24];
    int done = 0;
    xp_set("sim/flightmodel/failures/onground_any", 1);
    xp_set("sim/cockpit2/hydraulics/indicators/hydraulic_pressure_1", 3000); xp_set("sim/cockpit2/hydraulics/indicators/hydraulic_pressure_2", 3000);
    for (int i = 0; i < 5; ++i) xp_set_at("sim/flightmodel2/gear/on_ground", i, 1);
    frames(100); forget();
    for (int round = 0; round < 2; ++round)
        for (int i = 0; i < ARRAY_LEN(a380x_hw_selectors); ++i) {
            const A380XHwSelector *row = &a380x_hw_selectors[i];
            for (int n = 0; a380x_hw_word(row->keys, n, 0, word, sizeof(word)); ++n) {
                XpCommand *c;
                int at = -1;
                snprintf(name, sizeof(name), "a380x/xp12/%s%s", row->path, word);
                c = xp_command(name);
                assert(c->handlers == 1 && !strncmp(c->text, row->label, strlen(row->label)) && !strstr(c->text, "a380x") && !strchr(c->text, '_'));
                xp_press(name);
                if (row->how == A380X_HW_ALTITUDE_STEP) frames(3);
                switch (row->how) {
                case A380X_HW_TURN: case A380X_HW_SET: at = (int)xp_get(row->state); break;
                case A380X_HW_MASTER: at = (int)xp_get_at(row->state, row->side); break;
                case A380X_HW_AUTOBRAKE: at = center_right.autobrake_selected; break;
                case A380X_HW_ND_MODE: at = (int)xp_get(row->side ? "a380x/xp12/efis/first_officer/mode" : "a380x/xp12/efis/captain/mode"); break;
                case A380X_HW_ND_RANGE: at = (int)xp_get(row->side ? "a380x/xp12/efis/first_officer/range_index" : "a380x/xp12/efis/captain/range_index"); break;
                case A380X_HW_BARO_UNIT: at = (int)xp_get(row->side ? "a380x/xp12/efis/first_officer/baro_inhg" : "a380x/xp12/efis/captain/baro_inhg"); break;
                default: at = fcu_shows("altitude_step_ft") == 1000; break;
                }
                if (at != n) { printf("%s is at %d\n", name, at); exit(1); }
                xp_press(name); ++done;                                  /* there already: nothing moves */
            }
        }
    assert(done == 2 * 113);
    /* what the numbers mean, as the switches' own modules have it */
    for (int i = 0; i < ARRAY_LEN(meaning); ++i) {
        snprintf(name, sizeof(name), "a380x/xp12/%s", meaning[i].command); xp_press(name);
        snprintf(name, sizeof(name), "a380x/xp12/%s", meaning[i].state);
        if (xp_get(name) != meaning[i].value) { printf("%s: %s is %g\n", meaning[i].command, name, xp_get(name)); exit(1); }
    }
    /* the other engines' levers stay where they are */
    xp_press("a380x/xp12/eng_master/1_on"); xp_press("a380x/xp12/eng_master/3_on"); xp_press("a380x/xp12/eng_master/3_off");
    assert(xp_get_at("sim/cockpit2/engine/actuators/mixture_ratio", 0) == 1 && xp_get_at("sim/cockpit2/engine/actuators/mixture_ratio", 2) == 0);
    /* X-Plane's own commands for the same switches */
    xp_press("a380x/xp12/wipers/captain_off"); xp_press("a380x/xp12/wipers/first_officer_off");
    xp_press("sim/systems/wipers_up"); xp_press("sim/systems/wipers_up"); xp_press("sim/systems/wipers2_up");
    assert(xp_get("a380x/xp12/wipers/captain_selector") == 2 && xp_get("a380x/xp12/wipers/first_officer_selector") == 1);
    xp_press("sim/systems/wipers_dn"); xp_press("sim/systems/wipers2_dn");
    assert(xp_get("a380x/xp12/wipers/captain_selector") == 1 && xp_get("a380x/xp12/wipers/first_officer_selector") == 0);
    xp_press("sim/starters/eng_mode_start"); assert(xp_get("a380x/xp12/eng_start/selector") == 2);
    xp_press("sim/starters/eng_mode_norm"); assert(xp_get("a380x/xp12/eng_start/selector") == 1);
    xp_press("a380x/xp12/efis/captain/mode_nav"); xp_press("sim/instruments/EFIS_mode_up"); assert(xp_get("a380x/xp12/efis/captain/mode") == 3);
    xp_press("sim/instruments/EFIS_mode_dn"); assert(xp_get("a380x/xp12/efis/captain/mode") == 2);
    xp_press("a380x/xp12/efis/first_officer/mode_nav"); xp_press("sim/instruments/EFIS_copilot_mode_up"); assert(xp_get("a380x/xp12/efis/first_officer/mode") == 3);
    xp_press("sim/instruments/EFIS_copilot_mode_dn"); assert(xp_get("a380x/xp12/efis/first_officer/mode") == 2 && xp_get("a380x/xp12/efis/captain/mode") == 2);
    frames(60); forget();
}

/* A quadrant with X-Plane's autobrake commands. FlyByWire's brake computer, the one of a normal flight, answers a frame later. */
static void quadrant(void)
{
    static const struct { const char *command; int selected; } turns[] = {{"1", 2}, {"2", 3}, {"3", 4}, {"max", 5}, {"dn", 4}, {"up", 5}, {"off", 0}};
    char name[64];
    for (int i = 0; i < ARRAY_LEN(turns); ++i) {
        snprintf(name, sizeof(name), "sim/flight_controls/brakes_%s_auto", turns[i].command); xp_press(name); frames(3);
        assert(center_right.autobrake_selected == turns[i].selected && center_right.autobrake_armed == turns[i].selected);
    }
    xp_press("sim/flight_controls/brakes_rto_auto"); xp_press("sim/flight_controls/brakes_rto_auto"); frames(10); assert(center_right.rto_arm == 1);
    xp_press("sim/flight_controls/brakes_rto_auto"); frames(10); assert(center_right.rto_arm == 1);                    /* armed stays armed */
    xp_press("sim/flight_controls/brakes_off_auto"); xp_press("a380x/xp12/center_right/autobrake_disarm"); frames(20);
    assert(center_right.rto_arm == 0 && center_right.autobrake_armed == 0);
    xp_press("a380x/xp12/center_right/rto_toggle"); frames(10); assert(center_right.rto_arm == 1);
    xp_press("a380x/xp12/center_right/autobrake_3"); frames(10); assert(center_right.rto_arm == 0 && center_right.autobrake_armed == 4);
    /* software that writes X-Plane's switch */
    xp_set("sim/cockpit2/switches/auto_brake_level", 0); frames(10); assert(center_right.rto_arm == 1 && xp_get("sim/cockpit2/switches/auto_brake_level") == 1);
    xp_set("sim/cockpit2/switches/auto_brake_level", 5); frames(3); assert(center_right.autobrake_armed == 5 && xp_get("sim/cockpit2/switches/auto_brake_level") == 1);
    /* pressed while X-Plane is paused */
    xp_set("sim/time/paused", 1); frames(3); xp_press("sim/flight_controls/brakes_rto_auto"); frames(30); xp_set("sim/time/paused", 0);
    frames(20); assert(center_right.rto_arm == 1);
    xp_press("sim/flight_controls/brakes_off_auto"); frames(20); assert(center_right.rto_arm == 0 && center_right.autobrake_armed == 0 && silent());
    xp_press("a380x/xp12/center_right/autobrake_btv"); frames(40); assert(!center_right.autobrake_selected && told("Brake-to-vacate not armed: no landing runway and exit yet."));
    frames(60); forget();
}
static void test_autobrake(void)
{
    /* on the ground, flaps out: a touch of the TO/GA button leaves four engines at idle */
    assert(guidance_inputs.on_ground && guidance_inputs.flap_handle_index == 0); levers(0);
    xp_set("sim/cockpit2/controls/flap_handle_request_ratio", 0.5); frames(100); forget();
    xp_press(AP("take_off_go_around")); frames(5);
    assert(told("No take-off thrust from the TO/GA button: set the thrust levers to FLX or TOGA.") && xp_get("a380x/xp12/thrust/tla_1") == 0);
    xp_set("sim/cockpit2/controls/flap_handle_request_ratio", 0); frames(100); forget();
    quadrant();
    fbw_brakes = 1; frames(5); quadrant();
    bcu.refuses = 1; xp_press("sim/flight_controls/brakes_2_auto"); frames(60);
    assert(told("Autobrake 2 not armed: the brake computer does not accept it. Look at the ECAM and its WHEEL page.") && !center_right.autobrake_selected);
    xp_press("sim/flight_controls/brakes_rto_auto"); frames(30); assert(told("RTO not armed: the brake computer does not accept it.") && !center_right.rto_arm);
    bcu.refuses = 0; frames(100); forget();
    fbw_first = 1; frames(5); quadrant();
    fbw_brakes = 0; frames(5); assert(silent() && xp_command("sim/flight_controls/brakes_1_auto")->reached == 0);
    /* in the air the same position of the quadrant is BTV, which needs a runway */
    xp_set("sim/flightmodel/failures/onground_any", 0); for (int i = 0; i < 5; ++i) xp_set_at("sim/flightmodel2/gear/on_ground", i, 0);
    frames(100); forget();
    xp_press("sim/flight_controls/brakes_rto_auto"); assert(center_right.autobrake_selected == 1);
    frames(40); assert(told("Brake-to-vacate not armed: no landing runway and exit yet."));
}

/* With X-Plane's own autopilot (the bridge) its commands are its own; without our plugin everything is. */
static void test_hands_off(void)
{
    static const char *const both[] = {AP("heading_up"), AP("altitude_hold"), "sim/systems/wipers_up", "sim/flight_controls/brakes_1_auto"};
    double heading = fcu_shows("selected_heading");
    XPLMSetDatai(XPLMFindDataRef("a380x/xp12/afs/xplane_autopilot"), 1); frames(3); dial_writes();
    xp_set(DIAL_HEADING, 222); xp_press(AP("heading_up")); frames(40);
    assert(xp_command(AP("heading_up"))->reached == 1 && xp_get(DIAL_HEADING) == 222 && !dial_writes());
    XPLMSetDatai(XPLMFindDataRef("a380x/xp12/afs/xplane_autopilot"), 0); frames(120); assert(fcu_shows("selected_heading") == heading && xp_get(DIAL_HEADING) == heading);
    plugin_enabled = 0; sent();
    for (int i = 0; i < ARRAY_LEN(both); ++i) {
        int before = xp_command(both[i])->reached;
        xp_press(both[i]); assert(xp_command(both[i])->reached == before + 1);
    }
    xp_press("a380x/xp12/wipers/captain_fast"); assert(sent() == ARRAY_LEN(both) + 1);
    plugin_enabled = 1; frames(20); forget();
}

/* TRUE on the FCU while the autopilot plugin flies: it knows magnetic headings only. The window is true, X-Plane's dial, the order that is
 * flown and the mark on the native scales stay magnetic, two degrees less here. */
static int true_shows(double window, double magnetic)
{
    int same = fcu_shows("true_heading") == 1 && fabs(fcu_shows("selected_heading") - window) < 0.01 && fabs(xp_get(DIAL_HEADING) - magnetic) < 0.01
        && afsl_state()->sel_heading_deg == magnetic && (guidance.heading_dashes || fabs(pfd_guidance.selected_heading_deg - magnetic) < 0.01);
    if (!same) printf("TRUE: window %g, X-Plane %g, autopilot %g, mark %g\n", fcu_shows("selected_heading"), xp_get(DIAL_HEADING), afsl_state()->sel_heading_deg, pfd_guidance.selected_heading_deg);
    return same;
}
static void test_true_with_autopilot(void)
{
    assert(afsl_active() && fcu_shows("true_heading") == 0);
    xp_set(DIAL_HEADING, 45); frames(20); assert(fcu_shows("selected_heading") == 45);
    xp_press(FCU("true_mag_toggle")); frames(20); assert(true_shows(47, 45));
    times(AP("heading_up"), 3); frames(20); assert(true_shows(50, 48));
    xp_set(DIAL_HEADING, 359); frames(20); assert(true_shows(1, 359));
    fcu_set_value(A380X_AFS_SET_HEADING, 120); frames(20); assert(true_shows(120, 118));      /* typed on the MFD's FCU backup page */
    xp_press(AP("heading_sync")); frames(20); assert(true_shows(90, 88));
    xp_press(FCU("true_mag_toggle")); frames(20); assert(fcu_shows("selected_heading") == 88 && xp_get(DIAL_HEADING) == 88);
    guidance.heading_dashes = 1; publish_guidance(); assert(!isfinite(pfd_guidance.selected_heading_deg));      /* NAV: dashes in the window, no blue mark on the scales */
    frames(1); assert(pfd_guidance.selected_heading_deg == 88); forget();
}

/* The autopilot plugin goes: the same buttons work the cockpit's own FCU. */
static void test_without_autopilot(void)
{
    xp_plugins[1].enabled = 0; frames(60); assert(!afsl_active()); forget();
    xp_press("a380x/xp12/fcu/altitude_step_100"); frames(5); assert(fcu_shows("altitude_step_ft") == 100);
    xp_press(AP("heading_sync")); xp_press(AP("altitude_sync")); xp_press(AP("airspeed_sync")); frames(10); assert(all_show(250, 88, 10000));
    times(AP("heading_up"), 12); times(AP("altitude_down"), 5); times(AP("airspeed_up"), 20); frames(10); assert(all_show(270, 100, 9500));
    xp_set(DIAL_ALTITUDE, 17000); xp_set(DIAL_SPEED, 255); xp_set(DIAL_HEADING, 45); frames(20); assert(all_show(255, 45, 17000));
    /* TRUE selected: this guidance keeps its heading true then, X-Plane's dial stays magnetic, two degrees less here */
    xp_press(FCU("true_mag_toggle")); frames(20); assert(fcu_shows("true_heading") == 1 && fcu_shows("selected_heading") == 47 && xp_get(DIAL_HEADING) == 45);
    times(AP("heading_up"), 3); frames(20); assert(fcu_shows("selected_heading") == 50 && xp_get(DIAL_HEADING) == 48);
    xp_set(DIAL_HEADING, 359); frames(20); assert(fcu_shows("selected_heading") == 1 && xp_get(DIAL_HEADING) == 359);
    xp_press(AP("heading_sync")); frames(20); assert(fcu_shows("selected_heading") == 90 && xp_get(DIAL_HEADING) == 88);
    xp_press(FCU("true_mag_toggle")); frames(20); assert(fcu_shows("selected_heading") == 88 && xp_get(DIAL_HEADING) == 88);
    xp_plugins[1].enabled = 1; frames(100); assert(afsl_active());
}

/* X-Plane tells the end of a tone when the next one plays already: that one can still be stopped, or it would play on when the plugin is gone */
static void test_tones(void)
{
    tones = 0; glare_play_tone(840, 2, -1); glare_play_tone(520, 2, -1);
    assert(tones == 2 && !tone[0].plays && tone[1].plays);
    tone[0].done(tone[0].refcon, FMOD_OK); assert(glare_audio);
    glare_stop_audio(); assert(!tone[1].plays && !glare_audio);
    tone[1].done(tone[1].refcon, FMOD_OK); assert(!a380x_sound_any_held());
    tones = -1;
}

static void test_the_end(int handlers_before)
{
    test_tones();
    XPLMCommandBegin((XPLMCommandRef)xp_command(AP("priority_pb_left"))); frames(2);
    assert(xp_command("a380x/xp12/glareshield/takeover_left")->held == 1);
    hw_shutdown();
    assert(!xp_command("a380x/xp12/glareshield/takeover_left")->held && xp_handlers() == handlers_before);
    XPLMCommandEnd((XPLMCommandRef)xp_command(AP("priority_pb_left")));
    hw_shutdown();                                          /* twice does no harm */
    /* an X-Plane without one of the dials, and without one of the commands: the rest works */
    xp_missing = DIAL_ALTITUDE; hw_init(); assert(xp_logged("80 of X-Plane's commands work the cockpit, 113 direct switch positions, 0 not available"));
    times(AP("heading_up"), 3); times(AP("altitude_up"), 1); frames(100); assert(xp_get(DIAL_HEADING) == fcu_shows("selected_heading"));
    hw_shutdown(); xp_missing = AP("heading_up"); hw_init(); assert(xp_logged("79 of X-Plane's commands work the cockpit, 113 direct switch positions, 1 not available"));
    hw_shutdown(); assert(xp_handlers() == handlers_before);
}

static void flight(int first)
{
    int handlers;
    (void)fwsa_clr_pending; (void)fwsa_fail_page; (void)fwsa_status_requested; (void)fwsa_status_normal; (void)fwsa_auto_page; (void)afsl_athr_driving;
    autopilot_first = first; aircraft();
    if (first) autopilot_start();
    refs.avionics_power = XPLMFindDataRef("sim/cockpit2/switches/avionics_power_on"); refs.on_ground = XPLMFindDataRef("sim/flightmodel/failures/onground_any");
    refs.ground_track = XPLMFindDataRef("sim/flightmodel/position/hpath");
    cockpit_reads();
    assert(fcu_init() && glare_init() && center_right_init() && efis_init());
    other_modules();
    if (!first) autopilot_start();
    handlers = xp_handlers();
    hw_init(); frames(200); assert(afsl_active());
    test_mouse_only(); test_knobs(); test_every_key(); test_clever_buttons(); test_known_buttons(); test_refusals(); test_red_button();
    test_dials_from_outside(); test_interruptions(); test_positions(); test_autobrake(); test_hands_off(); test_true_with_autopilot(); test_without_autopilot();
    test_the_end(handlers);
}

int main(void)
{
    for (int first = 0; first < 2; ++first) {   /* each order in a process of its own: a plugin starts once */
        int status = 1;
        pid_t child = fork();
        if (!child) { flight(first); exit(0); }
        if (child < 0 || waitpid(child, &status, 0) != child || status) { printf("autopilot loaded %s: failed\n", first ? "first" : "last"); return 1; }
    }
    puts("Hardware panels: X-Plane's commands and dials, direct positions, refusals and no echo with the real autopilot, loaded first and last passed");
    return 0;
}
