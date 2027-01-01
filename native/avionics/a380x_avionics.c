/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Aircraft-local FBW-derived avionics adapter for X-Plane 12.
 *
 * The display state machine and FMA priority are translated from the pinned
 * FlyByWire A380 source.  X-Plane supplies raw air/attitude/engine/failure
 * inputs only; stock EFIS selector positions are used as physical ND controls,
 * while stock map, flight-director, VNAV and autopilot mode datarefs are not
 * consumed. The plugin draws both PFDs and both NDs directly into
 * the aircraft's 2048x2048 cockpit panel texture.  The PFD geometry and
 * symbology are a native OpenGL translation of the pinned open-source
 * FlyByWire A380 PFD; no FlightFactor code, binary, texture, font, or dataref
 * is linked or packaged.
 * Existing displays occupy the left 1024-pixel atlas column. The EWD has a
 * full-resolution 768 x 1024 region in the right column.
 * The two MFDs are plugin cockpit devices (768 x 1024 each, X-Plane >= 12.1,
 * a380x_mfd_adapter.inc) driven by the native FMS (a380x_fms_adapter.inc).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#if APL
#include <OpenGL/gl.h>
#elif IBM
#include <windows.h>
#include <GL/gl.h>
#else
#define GL_GLEXT_PROTOTYPES 1   /* glBindBuffer and the like are functions of libGL */
#include <GL/gl.h>
#include <GL/glext.h>
#endif

#define XPLM301 1
#include "XPLMDataAccess.h"
#include "XPLMDisplay.h"
#include "XPLMGraphics.h"
#include "XPLMPlugin.h"
#include "XPLMProcessing.h"
#include "XPLMSound.h"
#include "XPLMUtilities.h"
#include "XPLMNavigation.h"
#include "XPLMScenery.h"
#include "a380x_gl_state.h"
#include "a380x_json_number.h"
#include "a380x_gl_batch.h"   /* batches the native screens' immediate-mode drawing; routes gl* calls below */
#include "a380x_magvar.h"    /* magnetic variation, east positive */
#include "a380x_live_refs.h" /* a name of the last load is free: no "collision" when the aircraft is loaded again */
#include "../a380x_version.h"
#include "a380x_commands.h"   /* readable texts for the commands below that come with their path only */
static XPLMCommandRef a380x_create_command(const char *name, const char *text)
{
    char room[96];
    return XPLMCreateCommand(name, a380x_command_text(name, text, room, sizeof room));
}
#define XPLMCreateCommand a380x_create_command

#include "a380x_avionics_core.h"
#include "a380x_du_scale.h"
#include "a380x_efb.h"
#include "a380x_failures.h"      /* every failure of this aircraft: flyPad, FWS, models, A380XWasm */
#include "a380x_guidance.h"
#include "a380x_pfd_data.h"
#include "a380x_mfd.h"
#include "a380x_mfd_page_data.h"
#include "a380x_fms.h"
#include "a380x_navdata.h"
#include "a380x_fms_fpln.h"
#include "a380x_elec_power.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define ARRAY_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define PANEL_W 2048
#define PANEL_H 2048

typedef struct { float r, g, b; } Color;
static const Color WHITE = {0.92f, 0.96f, 1.0f};
static const Color GREEN = {0.24f, 0.95f, 0.36f};
static const Color CYAN = {0.10f, 0.88f, 0.96f};
static const Color AMBER = {1.0f, 0.65f, 0.0f};
static const Color RED = {1.0f, 0.12f, 0.08f};
static const Color YELLOW = {1.0f, 0.82f, 0.0f};
static const Color GREY = {0.48f, 0.55f, 0.60f};
static const Color BLACK = {0.004f, 0.008f, 0.012f};
/* Pinned A380 PFD style.scss: #4f5467, #005bc4, #65290a. */
static const Color TAPE_BACKGROUND = {79.0f/255.0f,84.0f/255.0f,103.0f/255.0f};
static const Color SKY = {0.0f,91.0f/255.0f,196.0f/255.0f};
static const Color EARTH = {101.0f/255.0f,41.0f/255.0f,10.0f/255.0f};

typedef struct {
    XPLMDataRef ias, altitude, vertical_speed, pitch, roll, heading, radio_altitude, mach, decision_height;
    XPLMDataRef fail_ias, fail_altitude, fail_vertical_speed, fail_attitude;
    XPLMDataRef fail_heading, fail_radio_altitude, fail_efis;
    XPLMDataRef baro, baro_standard, nav_type, nav_horizontal, nav_vertical;
    XPLMDataRef efis_mode, efis_range_nm;
    XPLMDataRef nav_loc, nav_gs, nav_course, nav_distance;
    XPLMDataRef nav_frequency, nav_identifier, nav_has_dme;
    char nav_ident[16];
    float nav_frequency_mhz, nav_dme_nm;
    int nav_dme_valid;
    float ias_trend_value, previous_ias_value, baro_hpa_value, loc_dots, gs_dots;
    int ias_trend_visible, trend_initialized, baro_std, loc_valid, gs_valid, ls_visible;
    float ias_value, altitude_value, vertical_speed_value, pitch_value, roll_value;
    float heading_value, radio_altitude_value, mach_value, decision_height_value;
    float nd_range_nm;
    int nd_mode;
    int air_valid, altitude_valid, vertical_speed_valid, attitude_valid;
    int heading_valid, radio_altitude_valid, display_valid, navigation_valid;
    int nd_valid; /* ND display unit On (the PFD uses display_valid) */
} Side;
/* draw_nd follows the ND display unit, draw_pfd the PFD unit (a380x_pfd_render.inc). */
#define SIDE_ND_VALID(side) ((side)->nd_valid)

typedef struct {
    XPLMDataRef avionics_power, on_ground, agl_m, ground_speed, ground_track;
    XPLMDataRef throttle, n1, gear, flap_handle;
    Side side[2];
} Inputs;

typedef struct {
    int flight_phase;
    int fma_a1a2, fma_a3, fma_b1, fma_c1, fma_d1d2;
    int captain_valid, first_officer_valid;
} Published;

typedef struct { const char *name; int *value; XPLMDataRef handle; } PublishedRef;

static Inputs refs;
static Published published;
static A380XFlightPhaseState phase_state;
static A380XGuidanceState guidance;
static A380XGuidanceInputs guidance_inputs;
static A380XPfdGuidance pfd_guidance;
static A380XFmsFeed fms_feed; /* native FMS outputs for the FWS/PFD/guidance (a380x_fms_adapter.inc) */
static int plugin_enabled;
static float throttle_values[4], n1_values[4], gear_values[5];
static float flap_value, ground_speed_knots, ground_track_degrees;

#include "a380x_wasm_owns.inc"   /* a380x/wasm/owns: systems FlyByWire's WASM runs (C stands down); the link */
#include "a380x_afs_link.inc"    /* A380XAFS (native/afs): the custom AP/FD/A-THR; the C AP/A-THR stand down */
#include "a380x_wasm_display.inc" /* FlyByWire's L:vars for the displays (owns & DISPLAYS) */
#include "a380x_lighting.inc"
#include "a380x_du.inc"

static PublishedRef outputs[] = {
    {"a380x/xp12/avionics/flight_phase", &published.flight_phase, NULL},
    {"a380x/xp12/avionics/fma_a1a2", &published.fma_a1a2, NULL},
    {"a380x/xp12/avionics/fma_a3", &published.fma_a3, NULL},
    {"a380x/xp12/avionics/fma_b1", &published.fma_b1, NULL},
    {"a380x/xp12/avionics/fma_c1", &published.fma_c1, NULL},
    {"a380x/xp12/avionics/fma_d1d2", &published.fma_d1d2, NULL},
    {"a380x/xp12/avionics/pfd_captain_valid", &published.captain_valid, NULL},
    {"a380x/xp12/avionics/pfd_first_officer_valid", &published.first_officer_valid, NULL},
};

static int get_published(void *refcon)
{
    PublishedRef *ref = (PublishedRef *)refcon;
    return ref != NULL && ref->value != NULL ? *ref->value : 0;
}

static int failed(XPLMDataRef ref)
{
    /* X-Plane's failure_enum uses 6 for failed.  Armed mean-time states below
     * that value must not blank a display before the actual failure occurs. */
    return ref != NULL && XPLMGetDatai(ref) >= 6;
}

static XPLMDataRef find_required(const char *name, int *ok)
{
    XPLMDataRef ref = XPLMFindDataRef(name);
    if (ref == NULL) {
        XPLMDebugString("A380X Avionics: missing required raw input ");
        XPLMDebugString(name);
        XPLMDebugString("\n");
        *ok = 0;
    }
    return ref;
}

static void find_side(Side *side, const char *suffix, const char *failure_prefix, int *ok)
{
    char name[160];
#define SIDE_REF(field, stem) do { \
    snprintf(name, sizeof(name), "sim/cockpit2/gauges/indicators/%s_%s", stem, suffix); \
    side->field = find_required(name, ok); \
} while (0)
    SIDE_REF(ias, "airspeed_kts");
    SIDE_REF(altitude, "altitude_ft");
    SIDE_REF(vertical_speed, "vvi_fpm");
    SIDE_REF(pitch, "pitch_electric_deg");
    SIDE_REF(roll, "roll_electric_deg");
    SIDE_REF(heading, "heading_AHARS_deg_mag");
    SIDE_REF(radio_altitude, "radio_altimeter_height_ft");
    SIDE_REF(mach, "mach");
#undef SIDE_REF
    snprintf(name,sizeof(name),"sim/cockpit2/gauges/actuators/radio_altimeter_bug_ft_%s",suffix);
    side->decision_height=find_required(name,ok);
    snprintf(name, sizeof(name), "sim/operation/failures/%s_asi", failure_prefix);
    side->fail_ias = find_required(name, ok);
    snprintf(name, sizeof(name), "sim/operation/failures/%s_alt", failure_prefix);
    side->fail_altitude = find_required(name, ok);
    snprintf(name, sizeof(name), "sim/operation/failures/%s_vvi", failure_prefix);
    side->fail_vertical_speed = find_required(name, ok);
    snprintf(name, sizeof(name), "sim/operation/failures/%s_ahz", failure_prefix);
    side->fail_attitude = find_required(name, ok);
    snprintf(name, sizeof(name), "sim/operation/failures/%s_dgy", failure_prefix);
    side->fail_heading = find_required(name, ok);
}

static int find_inputs(void)
{
    int ok = 1;
    memset(&refs, 0, sizeof(refs));
    refs.avionics_power = find_required("sim/cockpit2/switches/avionics_power_on", &ok);
    refs.on_ground = find_required("sim/flightmodel/failures/onground_any", &ok);
    refs.agl_m = find_required("sim/flightmodel/position/y_agl", &ok);
    refs.ground_speed = find_required("sim/flightmodel/position/groundspeed", &ok);
    refs.ground_track = find_required("sim/flightmodel/position/hpath", &ok);
    refs.throttle = find_required("sim/cockpit2/engine/actuators/throttle_ratio", &ok);
    refs.n1 = find_required("sim/cockpit2/engine/indicators/N1_percent", &ok);
    refs.gear = find_required("sim/flightmodel2/gear/deploy_ratio", &ok);
    refs.flap_handle = find_required("sim/cockpit2/controls/flap_handle_request_ratio", &ok);
    find_side(&refs.side[0], "pilot", "rel_ss", &ok);
    find_side(&refs.side[1], "copilot", "rel_cop", &ok);
    refs.side[0].efis_mode = find_required("sim/cockpit2/EFIS/map_mode", &ok);
    refs.side[1].efis_mode = find_required("sim/cockpit2/EFIS/map_mode_copilot", &ok);
    refs.side[0].efis_range_nm = find_required("sim/cockpit2/EFIS/map_range_nm", &ok);
    refs.side[1].efis_range_nm = find_required("sim/cockpit2/EFIS/map_range_nm_copilot", &ok);
    refs.side[0].fail_radio_altitude = find_required("sim/operation/failures/rel_pil_radalt", &ok);
    refs.side[1].fail_radio_altitude = find_required("sim/operation/failures/rel_cop_radalt", &ok);
    refs.side[0].fail_efis = find_required("sim/operation/failures/rel_efis_1", &ok);
    refs.side[1].fail_efis = find_required("sim/operation/failures/rel_efis_2", &ok);
    return ok;
}

static void read_side(Side *side, int powered)
{
    side->ias_value = XPLMGetDataf(side->ias);
    side->altitude_value = XPLMGetDataf(side->altitude);
    side->vertical_speed_value = XPLMGetDataf(side->vertical_speed);
    side->pitch_value = XPLMGetDataf(side->pitch);
    side->roll_value = XPLMGetDataf(side->roll);
    side->heading_value = XPLMGetDataf(side->heading);
    side->radio_altitude_value = XPLMGetDataf(side->radio_altitude);
    side->mach_value = XPLMGetDataf(side->mach);
    side->decision_height_value = XPLMGetDataf(side->decision_height);
    side->nd_mode = XPLMGetDatai(side->efis_mode);
    side->nd_range_nm = XPLMGetDataf(side->efis_range_nm);
    if (side->nd_mode < 0 || side->nd_mode > 4 ||
        !isfinite(side->nd_range_nm) || side->nd_range_nm <= 0.0f) {
        side->nd_mode = 2;
        side->nd_range_nm = 80.0f;
    }
    side->air_valid = !failed(side->fail_ias);
    side->altitude_valid = !failed(side->fail_altitude);
    side->vertical_speed_valid = !failed(side->fail_vertical_speed);
    side->attitude_valid = !failed(side->fail_attitude);
    side->heading_valid = !failed(side->fail_heading);
    side->radio_altitude_valid = !failed(side->fail_radio_altitude);
    side->air_valid = side->air_valid && isfinite(side->ias_value) && isfinite(side->mach_value);
    side->altitude_valid = side->altitude_valid && isfinite(side->altitude_value);
    side->vertical_speed_valid = side->vertical_speed_valid && isfinite(side->vertical_speed_value);
    side->attitude_valid = side->attitude_valid && isfinite(side->pitch_value) && isfinite(side->roll_value);
    side->heading_valid = side->heading_valid && isfinite(side->heading_value);
    side->radio_altitude_valid = side->radio_altitude_valid && isfinite(side->radio_altitude_value);
    side->display_valid = powered && !failed(side->fail_efis);
}

#include "a380x_adirs_adapter.inc"
#include "a380x_adirs_window.inc"
#include "a380x_fcu_adapter.inc"
#include "a380x_autoland_adapter.inc"   /* localizer antenna distance for LAND / ROLL OUT */
#include "a380x_efis.inc"
/* 1 while the PFDs/NDs are drawn natively: always without xp-kit; with xp-kit, while the
 * a380x/xp12/displays/native_pfd_nd switch is on (a380x_xpkit_adapter.inc) or no web renderer can run. */
#if defined(A380X_XPKIT)
static int display_native_pfd_nd;
#define DISPLAY_NATIVE_ND display_native_pfd_nd
#else
#define DISPLAY_NATIVE_ND 1
#endif
#include "a380x_efis_nd.inc"
#include "a380x_efis_airport.inc"
#include "a380x_glareshield.inc"
#include "a380x_clock.inc"
#include "a380x_center_right.inc"
#include "a380x_lg_grvty.inc"     /* L/G GRVTY panel: owns the crew lever while the hydraulics are isolated */
#include "a380x_cockpit_door.inc"
#include "a380x_elec_panel.inc"
#include "a380x_elec_adapter.inc"
#include "a380x_ovhd_lamps.inc"
#include "a380x_ewd_data.inc"
#include "a380x_thrust.inc"      /* thrust/reverse levers, FADEC rating + FLEX, instinctive disconnect */
#include "a380x_engine_life.inc" /* EGT, oil, vibration, nacelle and the A380's N1 scale for E/WD, SD and FWS */
#include "a380x_flaps.inc"       /* FLAPS lever (pull-out, gates 1/3), FBW SFCC, flap/slat FPPU drives */
#include "a380x_fctl.inc"        /* PRIM normal law, protections, auto-trim; nosewheel/body steering */
#define SPB_ALPHA_PROTECTION() (guidance.alpha_floor_latched != 0 || fctl_link.alpha_prot != 0)
#include "a380x_speedbrake.inc"  /* SPEED BRAKE lever (push down, 1/2 notch, ARM), FBW speed brake + ground spoilers */
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F /* OpenGL 1.2; absent from the Windows GL 1.1 header */
#endif
#include "a380x_mfd_render.inc"
#include "a380x_etacs.inc"        /* taxi camera on the PFDs and the SD's VIDEO page (after EFIS, DUs, MFD renderer) */
static int xpkit_draw_mfd(int side,float x,float y,float scale);
static int xpkit_draw_sd(void);
#define MFDA_CDS_OVERLAY(side) cds_overlay((side) ? A380X_ELN_DU_FO_MFD : A380X_ELN_DU_CAPT_MFD, 0, 0, 768, 1024)
#define SDA_CDS_OVERLAY() cds_overlay(A380X_ELN_DU_SD, 0, 0, 768, 1024)
/* the ATC mailbox on the lower centre screen and its key on the KCCU (a380x_cpdlc_adapter.inc) */
static void cpda_sd_draw(MfdDrawList *list);
static int cpda_sd_touch(int x, int y, XPLMMouseStatus status, void *refcon);
static XPLMCursorStatus cpda_sd_cursor(int x, int y, void *refcon);
static void cpda_mailbox_key(void);
#define SDA_MAILBOX_DRAW(list) cpda_sd_draw(list)
#define SDA_MAILBOX_TOUCH cpda_sd_touch
#define SDA_MAILBOX_CURSOR cpda_sd_cursor
#define MFDA_MAILBOX_KEY() cpda_mailbox_key()
#include "a380x_mfd_adapter.inc"
#include "a380x_engine_indications.inc"
#include "a380x_sd_adapter.inc"
#include "a380x_fms_adapter.inc"
#include "a380x_afs_fpln.inc"      /* the ACTIVE plan and FM values for A380XAFS, its leg sequencing */
#include "a380x_wasm_feed.inc"     /* native FMS -> FlyByWire fbw.wasm FMGC L:vars (A380XWasm link) */
#include "a380x_perf_adapter.inc"      /* W&B CG, CPNY T.O REQUEST (after the FMS adapter) */
#include "a380x_to_trim.inc"           /* THS angle, automatic take-off pitch trim (after the FMS / W&B) */
#include "a380x_to_report.inc"         /* one log line per take-off: time, distance, thrust, simulator rate */
#include "a380x_textures.inc"          /* full size or 2K textures: for the flyPad and Log.txt */
#include "a380x_hide.inc"              /* the objects nobody can see from where the camera is */
#include "a380x_simbrief_uplink.inc"   /* SimBrief company F-PLN on MFD INIT (after the FMS adapter) */
#include "a380x_hyd.inc"              /* A380 hydraulics (GREEN / YELLOW): after OVHD lamps, center right, FMS */
#include "a380x_switch_effects.inc"    /* what the AIR, CABIN PRESS, CARGO, FUEL and FIRE panels do (after the hydraulics) */
#include "a380x_screen_rate.inc"      /* how often the screens are drawn: far outside view, flyPad setting */
#include "a380x_isis_adapter.inc"
#include "a380x_rmp_adapter.inc"      /* RMP 1-3: FBW radio management panels, COM 1/2 and transponder */
#include "a380x_cpdlc_adapter.inc"    /* CPDLC / ACARS: ATC mailbox, ATC MSG lights, ATCCOM pages (after SD, FMS, RMP, glareshield) */
#include "a380x_cockpit_feedback.inc"  /* key travel, SWITCHING / SURV / ECAM CP lamps (after SD, ADIRS, FMS) */
#include "a380x_eng_fan.inc"          /* exterior fan rotation: N1 spin and windmilling */
#include "a380x_engine_looks.inc"     /* how turning fans look, mist in the intakes, vapour at the start (after the fan) */
#include "a380x_wing_flex.inc"         /* FBW wing flex bend angles for the exterior wing OBJs */
#include "a380x_eng_wobble.inc"        /* engine pylon wobble; reads the wing flex nodes */
#include "a380x_head_shake.inc"        /* the pilot's head: bumps, braking, touchdown, turbulence, buffets */
#include "a380x_windows.inc"           /* cockpit windows: PROBE & WINDOW HEAT, the glass on / off (after OVHD lamps) */
#include "a380x_eng_start.inc"        /* ENG START selector + FADEC automatic start (after the feedback selector) */
#include "a380x_hardware.inc"         /* hardware panels: X-Plane's standard commands, direct switch positions, autopilot dials */
#include "a380x_fws_adapter.inc"
#include "a380x_hw_keys.inc"          /* ENG switches and brake key of hardware (after the engine start, the throttle calibration) */
#include "a380x_xwb_btv_adapter.inc"     /* brake to vacate, ROW/ROP (Project XWB port) -> BCU autobrake (after FMS, FWS, EFIS airport) */
#include "a380x_aurals.inc"            /* cockpit aurals: callouts, CRC, C-chord, stall, V1 (after FWS, FMS, guidance) */
#include "a380x_copilot.inc"           /* the co-pilot's callouts at take-off and landing (after the aurals, which go first) */
#include "a380x_fbw_sound.inc"         /* FBW A380X engine, APU and cockpit-control sounds (sounds/fbw pack) */
#include "a380x_engine_sound.inc"      /* which engine sound plays; our own engines without the pack, our jet with it */
#include "a380x_terrain_adapter.inc"   /* TERRAIN on ND: probes, cache, sweep (after SURV, EFIS, ND data) */
static void terrain_draw_overlay(int side);   /* a380x_terrain_render.inc */
#define XPKIT_ND_OVERLAY(side) (plugin_enabled && cds_overlay((side) ? A380X_ELN_DU_FO_ND : A380X_ELN_DU_CAPT_ND, 0, 0, 768, 1024))
#define XPKIT_ND_TERRAIN_OVERLAY(side) terrain_draw_overlay(side)
#include "a380x_xpkit_adapter.inc"
#include "a380x_flight_report.inc"     /* flight report and logbook on the flyPad (after the FMS and brake to vacate) */
#include "a380x_crash_parts.inc"       /* which part is at work, kept over a crash (before the check, which shows it) */
#include "a380x_fps_test.inc"          /* the flyPad's frame rate test (after the cabin, the screens and the display helper) */
#include "a380x_check.inc"               /* the flyPad's Aircraft Check and the fault report (after everything it asks) */

/* Situations: the whole flight in a file (a380x_situation.inc, the last include; docs/SITUATIONS.md) */
static int sit_loading(void);
static void sit_update(double dt);
static void sit_message(int message, const void *param);
static void sit_disable(void);
static void sit_init(void);
static void sit_stop(void);

static float flight_loop(float elapsed_since_last_call, float elapsed_since_last_loop,
                         int counter, void *refcon)
{
    int i, running = 0, takeoff = 0;
    float n1_most = 0.0f, n1_least = 200.0f;
    int powered;
    /* The time since THIS callback, as every other module here uses: the second value ("since any flight loop")
     * fits the guidance freezing in flight (a dt > 1 s is rejected: AP never engaged, A/THR never active; the AFS
     * status line now logs dt to confirm). */
    float dt = elapsed_since_last_call > 0.0f ? elapsed_since_last_call : elapsed_since_last_loop;
    A380XFlightPhaseInputs phase_inputs;
    (void)counter;
    (void)refcon;
    if (!plugin_enabled) return -1.0f;
    frame_load_begin(terrain_clock(), dt);
    crash_update(elapsed_since_last_call);
    /* Which systems FlyByWire's WASM runs this frame (a380x_wasm_owns.inc): each gated system below checks it. */
    CM_PART(PART_FAILURES, wasm_owns_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt));
    CM_PART(PART_FAILURES, afsl_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt));   /* A380XAFS present this frame? */
    {   /* armed and random failures, and the state of all failures for the systems below */
        A380XFailureFlight f;
        f.sim_dt = eln_rawi(ENR_PAUSED) || eln_rawi(ENR_REPLAY) ? 0.0f : dt * (eln.raw[ENR_SPEED] ? eln_rawf(ENR_SPEED) : 1.0f);
        f.ias_kt = eln_rawf(ENR_IAS);
        f.airborne = !eln_rawi(ENR_ON_GROUND);
        f.altitude_ft = adirs_sample[0].altitude_ref ? XPLMGetDataf(adirs_sample[0].altitude_ref) : 0.0f;
        CM_PART(PART_FAILURES, a380x_failures_update(dt, &f));
        for (int zone = 0; zone < 4; ++zone)
            a380x_failures_extinguish(zone, fwsa.in.eng_fire_pb_released[zone], fwsa.in.eng_agent_discharged[zone][0] + fwsa.in.eng_agent_discharged[zone][1], f.sim_dt);
        a380x_failures_extinguish(4, fwsa.in.apu_fire_pb_released, fwsa.in.apu_agent_discharged, f.sim_dt);
        a380x_failures_extinguish(5, 1, ovhd_in.pb[A380X_OVHD_PB_CARGO_SMOKE_FWD] != 0, f.sim_dt);
        a380x_failures_extinguish(6, 1, ovhd_in.pb[A380X_OVHD_PB_CARGO_SMOKE_AFT] != 0, f.sim_dt);   /* aft and bulk share their agent */
        a380x_failures_extinguish(7, 1, ovhd_in.pb[A380X_OVHD_PB_CARGO_SMOKE_AFT] != 0, f.sim_dt);
        CM_PART(PART_FAILURES, wasm_send_failures(dt));
    }
    /* The A380 network runs first (spec 9.5.6): every consumer below reads its per-bus power.
     * The ELEC pbs (wall-time press animation) are stepped just before it. */
    CM_PART(PART_ELECTRICS, elec_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt));
    {
        float du_brightness[A380X_ELN_DU_COUNT];
        du_brightness[A380X_ELN_DU_CAPT_PFD] = du_channels[DU_PFD].level;
        du_brightness[A380X_ELN_DU_CAPT_ND] = du_channels[DU_ND].level;
        du_brightness[A380X_ELN_DU_CAPT_MFD] = mfda_du_knob(0);
        du_brightness[A380X_ELN_DU_FO_PFD] = du_channels[DU_CHANNELS_PER_SIDE + DU_PFD].level;
        du_brightness[A380X_ELN_DU_FO_ND] = du_channels[DU_CHANNELS_PER_SIDE + DU_ND].level;
        du_brightness[A380X_ELN_DU_FO_MFD] = mfda_du_knob(1);
        du_brightness[A380X_ELN_DU_EWD] = sda.initialized ? sda.ewd_brightness : 1.0f;
        du_brightness[A380X_ELN_DU_SD] = sda.initialized ? sda.brightness : 1.0f;
        du_brightness[A380X_ELN_DU_CAPT_OIT] = du_brightness[A380X_ELN_DU_FO_OIT] = 1.0f;
        CM_PART(PART_ELECTRICS, eln_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt, du_brightness));
    }
    /* Hydraulics after the network (EMP buses) and before every pressure consumer and the overhead lamps. */
    CM_PART(PART_ELECTRICS, hyda_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt));
    CM_PART(PART_ELECTRICS, swfx_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt));   /* AIR, CABIN PRESS, CARGO, FUEL, FIRE panels */
    /* Thrust levers first: cockpit drags, hardware adoption and interlocks are in X-Plane's
     * handles before anything below reads them (docs/THRUST_LEVERS.md). */
    CM_PART(PART_LEVERS, thrust_levers_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt));
    /* FLAPS lever and SFCC: X-Plane's flap handle carries the configuration, the feed (PFD, FWS, xp-kit)
     * the lever and the FBW surface positions (docs/FLAPS_LEVER.md). */
    CM_PART(PART_LEVERS, flaps_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt));
    /* SPEED BRAKE lever and FBW PRIM speed brake / ground spoilers (TLA and flap index from the two above):
     * X-Plane's speedbrake handle carries the surface order, the feed the lever (docs/SPEED_BRAKE.md). */
    CM_PART(PART_LEVERS, speedbrake_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt));
    /* Legacy single criterion, used only while the native network is unavailable. */
    powered = XPLMGetDatai(refs.avionics_power) != 0;
    XPLMGetDatavf(refs.throttle, throttle_values, 0, 4);
    XPLMGetDatavf(refs.n1, n1_values, 0, 4);
    XPLMGetDatavf(refs.gear, gear_values, 0, 5);
    /* Lever position as a 0..1 handle (X-Plane's handle now carries the SFCC configuration). */
    flap_value = flaps_feed.ready ? (float)flaps_feed.handle_index / 4.0f : XPLMGetDataf(refs.flap_handle);
    ground_speed_knots = XPLMGetDataf(refs.ground_speed) * 1.94384449f;
    ground_track_degrees = XPLMGetDataf(refs.ground_track);
    for (i = 0; i < 4; ++i) {
        if (n1_values[i] > 15.0f) ++running;
        n1_most = fmaxf(n1_most, n1_values[i]); n1_least = fminf(n1_least, n1_values[i]);
        /* The lever (TLA >= FLX) when the thrust model runs: X-Plane's throttle_ratio also reads 1 in full
         * REVERSE, which made a landing roll "take-off power" (rotation law ACTIVE on the rollout, 2026-12-17 log). */
        if (thr.ready ? thrust_takeoff_power(i) : throttle_values[i] >= 0.85f) ++takeoff;
    }
    read_side(&refs.side[0], a380x_power_du_on(A380X_ELN_DU_CAPT_PFD, powered));
    read_side(&refs.side[1], a380x_power_du_on(A380X_ELN_DU_FO_PFD, powered));
    refs.side[0].nd_valid = a380x_power_du_on(A380X_ELN_DU_CAPT_ND, powered) && !failed(refs.side[0].fail_efis);
    refs.side[1].nd_valid = a380x_power_du_on(A380X_ELN_DU_FO_ND, powered) && !failed(refs.side[1].fail_efis);
    CM_PART(PART_OVERHEAD, adirs_update(dt));
    CM_PART(PART_OVERHEAD, ovhd_update(dt)); /* overhead annunciators (after the network power and the ADIRS lamps) */
    /* FMC: any CDS supply (assumption, docs/ELEC_SYSTEM.md). */
    CM_PART(PART_FMS, afsf_apply_sequence());   /* A380XAFS's leg sequencing, before the FMS cycle */
    if (!eln_rawi(ENR_REPLAY))   /* the recorded flight is not the one that is flown */
        CM_PART(PART_FMS, fmsa_update(dt, a380x_power_any(A380X_ELN_BIT(A380X_ELN_DC_ESS) | A380X_ELN_BIT(A380X_ELN_DC1) |
                                    A380X_ELN_BIT(A380X_ELN_DC2), powered))); /* native FMS, before guidance */
    CM_PART(PART_FMS, wasm_fms_feed());   /* the FMS's guidance to FlyByWire's autopilot (no-op without A380XWasm) */
    CM_PART(PART_FMS, afsf_publish(dt));  /* the ACTIVE plan and FM values for A380XAFS (a380x/afs/wire/fpln) */
    CM_PART(PART_FMS, sbu_update());   /* SimBrief fetch / company F-PLN uplink */
    CM_PART(PART_FMS, perf_update());  /* weight & balance: FQMS CG for the FMS below and the FWS */
    memset(&phase_inputs, 0, sizeof(phase_inputs));
    phase_inputs.on_ground = XPLMGetDatai(refs.on_ground) != 0;
    phase_inputs.running_engines = running;
    phase_inputs.engines_at_takeoff_power = takeoff >= 2;
    phase_inputs.indicated_airspeed = refs.side[0].ias_value;
    phase_inputs.radio_height_ft = fmax(0.0, XPLMGetDataf(refs.agl_m) * 3.280839895);
    /* FMS V1 of the active plan; 0 = none (never "above V1", FBW FwsFlightPhases). */
    phase_inputs.configured_v1 = fms_feed.valid ? fms_feed.v1_knots : 0.0;
    published.flight_phase = a380x_flight_phase_update(&phase_state, &phase_inputs, dt);
    published.captain_valid = refs.side[0].display_valid;
    published.first_officer_valid = refs.side[1].display_valid;
    CM_PART(PART_GUIDANCE, update_guidance(dt));
    /* Flight-control laws after the AP decided (its own actuator path), before the next physics step. */
    CM_PART(PART_FLIGHT_LAW, fctl_update(dt, phase_inputs.engines_at_takeoff_power && running >= 2, n1_most > 60.0f && n1_least < 0.6f * n1_most));
    CM_PART(PART_FLIGHT_LAW, fctl_takeoff_trim(dt, running, phase_inputs.engines_at_takeoff_power, ground_speed_knots));
    CM_PART(PART_FMS, to_report_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt, phase_inputs.engines_at_takeoff_power));
    /* FADEC N1 command to the engines unless A/THR (just decided above) drives them. */
    CM_PART(PART_ENGINES, thrust_engines_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt));
    CM_PART(PART_ENGINES, life_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt, thr.ready ? &thr.core : NULL, &thr.in,
                guidance.athr_active ? 2 : guidance.athr_armed != 0));
    CM_PART(PART_DISPLAYS, efis_update(dt));
    CM_PART(PART_DISPLAYS, efis_nd_update(dt));
    CM_PART(PART_DISPLAYS, efis_airport_update(dt));
    CM_PART(PART_OVERHEAD, glare_update(dt));
    CM_PART(PART_OVERHEAD, clock_update(dt));
    /* L/G GRVTY handle and X-Plane gear-handle ownership, before the lever is read. The FBW handle
     * timing (7.2 s per turn) uses this callback's own elapsed wall time (see sda_update below). */
    CM_PART(PART_LEVERS, lgg_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt));
    CM_PART(PART_LEVERS, center_right_update(dt));
    CM_PART(PART_DISPLAYS, ewd_update(dt, a380x_power_du_on(A380X_ELN_DU_EWD, powered)));
    if(adirs.on_batt && ewd.powered) ewd_add_message(ewd.memo,&ewd.memo_count,"ADIRS ON BATT",EWD_COLOR_AMBER);
    /* EWD.tsx: A.FLOOR for A/THR modes A.FLOOR and TOGA LK; THR LK for the thrust-lock message. */
    if(ewd.powered) {
        ewd.a_floor=guidance.thrust_mode==A380X_A1A2_A_FLOOR || guidance.thrust_mode==A380X_A1A2_TOGA_LK;
        ewd.thr_lk=published.fma_a3==A380X_A3_THR_LK;
    }
    /* Native FWS: alerts, memos, ECL and master lights; it replaces the legacy EWD lists. */
    CM_PART(PART_WARNINGS, fwsa_update(dt, fwsa_powered(dt, a380x_power_du_on(A380X_ELN_DU_EWD, powered), powered)));
    CM_PART(PART_WARNINGS, fwsa_publish_ewd());
    /* Wall time of this callback (elapsed_since_last_loop counts from ANY plugin callback). */
    if (!sit_loading())   /* the callouts of a flight that is not there yet */
        CM_PART(PART_SOUNDS, aurals_update_frame(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt));
    CM_PART(PART_COPILOT, cop_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt, sit_loading()));
    CM_PART(PART_SOUNDS, fbs_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt));
    CM_PART(PART_SOUNDS, engsnd_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt));
    CM_PART(PART_OVERHEAD, cockpit_door_update());
    CM_PART(PART_FRAME_TEST, fpst_update(sit_loading(), refs.side[0].display_valid || refs.side[0].nd_valid || refs.side[1].display_valid || refs.side[1].nd_valid));
    CM_PART(PART_DISPLAYS, screen_rate_update());
    CM_PART(PART_DISPLAYS, mfda_update(dt, powered));
    /* SDK elapsedSinceLastLoop is since ANY plugin callback, not this one.
     * Mechanical ENG motion uses our own callback's elapsed wall time. */
    CM_PART(PART_DISPLAYS, sda_update(elapsed_since_last_call, a380x_power_du_on(A380X_ELN_DU_SD, powered), &ewd));
    CM_PART(PART_DISPLAYS, isis_adapter_update(dt));
    CM_PART(PART_RADIOS, rmpa_update());
    CM_PART(PART_RADIOS, cpda_update());   /* after the RMP: VHF 3 in DATA mode, VHF 1 standby */
    CM_PART(PART_OVERHEAD, cfb_update());
    CM_PART(PART_ENGINES, engs_update());
    CM_PART(PART_ENGINES, fan_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt));
    CM_PART(PART_ENGINES, elk_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt));   /* after fan_update: its speeds */
    CM_PART(PART_ENGINES, wf_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt));
    CM_PART(PART_ENGINES, ew_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt));   /* after wf_update: its node speeds */
    CM_PART(PART_HEAD_SHAKE, hsh_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt, a380x_head_stall(fctl.in.alpha_deg, fctl.out.alpha_prot, fctl.out.alpha_max),
               a380x_head_spoilers(speedbrake_feed.panel_deg, A380X_SPLR_PANELS), flaps_feed.flap_deg / 33.0));
    CM_PART(PART_FLIGHT_REPORT, frpa_update(phase_inputs.engines_at_takeoff_power));
    CM_PART(PART_LEVERS, hw_update(dt));
    CM_PART(PART_TABLETS, a380x_efb_update(dt));
    CM_PART(PART_WINDOWS, win_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt, running > 0, !phase_inputs.on_ground));
    CM_PART(PART_TAXI_CAMERA, etacs_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt, sda_shows_video()));
    CM_PART(PART_TERRAIN, terrain_update());   /* TERRAIN on ND: before the xp-kit publication that carries its rasters */
    CM_PART(PART_SCREENS, wasm_display_poll());   /* FlyByWire's L:vars for the display publication below (owns & DISPLAYS) */
    CM_PART(PART_CHECK, chk_update(elapsed_since_last_call > 0.0f ? elapsed_since_last_call : dt));
    CM_PART(PART_SCREENS, xpkit_update());
    CM_PART(PART_SITUATIONS, sit_update(dt));      /* last: a copy of a finished frame, or the next step of a load */
    return -1.0f;
}

#include "a380x_pfd_render.inc"
#include "a380x_ewd_font.inc"
#include "a380x_ewd_render.inc"
#include "a380x_ewd_window.inc"       /* the E/WD in a window of its own */
#include "a380x_fcu_render.inc"
#include "a380x_fcu_font.inc"
#include "a380x_efis_render.inc"
#include "a380x_clock_render.inc"

/* FBW CdsDisplayUnit boot screens (CDS:260-276), drawn over a DU area in its 768x1024
 * layout: Thales boot = white bar with a blue square, self-test = green text. Returns 1
 * when the unit is booting or self-testing. */
static int cds_overlay(int du, float x, float y, float w, float h)
{
    static const Color boot_blue = {77.0f / 255.0f, 77.0f / 255.0f, 1.0f};
    int state = a380x_power_du_state(du);
    float saved = ewd_brightness;
    EwdCanvas p = {0.0f, 0.0f};
    if (state != A380X_ELN_DU_BOOT && state != A380X_ELN_DU_SELFTEST) return 0;
    glPushMatrix();
    glTranslatef(x, y, 0.0f);
    glScalef(w / 768.0f, h / 1024.0f, 1.0f);
    XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0);
    ewd_brightness = 1.0f;
    ewd_rect(&p, 0, 0, 768, 1024, BLACK);
    if (state == A380X_ELN_DU_BOOT) {
        ewd_rect(&p, 84, 880, 600, 70, WHITE);
        ewd_rect(&p, 89, 885, 35, 60, boot_blue);
    } else {
        ewd_text(&p, 384, 512, "SAFETY TEST IN PROGRESS", 28, GREEN, 1);
        ewd_text(&p, 384, 553, "(MAX 40 SECONDS)", 28, GREEN, 1);
    }
    ewd_brightness = saved;
    XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0);
    glPopMatrix();
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    return 1;
}

/* Spawn re-decided after the load message (engines running: READY; or on the ground after all: cold &
 * dark): re-initialise the consumers that depend on the spawn type. */
static void elec_spawn_changed(void)
{
    adirs_reset();
    isis_adapter_plane_loaded();
    fmsa_cold_and_dark = a380x_power.spawn_mode == A380X_ELN_SPAWN_COLD_DARK;
    survh_defaults(fmsa_cold_and_dark);
}

#include "a380x_native_displays.inc"

static void du_dim_display(int side, int unit, float x, float y, float width, float height)
{
    float darkness = 1.0f - du_channels[side * DU_CHANNELS_PER_SIDE + unit].level;
    if (darkness <= 0.0f) return;
    glColor4f(0.0f, 0.0f, 0.0f, darkness);
    glBegin(GL_QUADS);
    glVertex2f(x, y); glVertex2f(x + width, y);
    glVertex2f(x + width, y + height); glVertex2f(x, y + height);
    glEnd();
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

/* The FCU and EFIS panel windows change only when something is selected, and the legends are some 4,000 dots: kept on the graphics card
 * (a380x_gl_batch.h). Each key holds everything its drawing depends on. */
static void draw_fcu_kept(void)
{
    struct { FcuGlass glass; float level; int powered, mach, trk_fpa, font; } key;
    memset(&key, 0, sizeof key);
    key.glass = fcu_glass_values(&guidance);
    key.level = fcu_lcd_level;
    key.powered = guidance_inputs.powered;
    key.mach = guidance.mach_mode;
    key.trk_fpa = guidance.trk_fpa_mode;
    key.font = fcu_font_texture;
    if (!gb_keep_begin(0, &key, (int)sizeof key)) {
        XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0);
        draw_fcu();
        gb_keep_end();
    }
    XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0);
}
static void draw_efis_cp_kept(void)
{
    struct { float level; int font; struct { int vor1, vor2, powered, std, preset, inhg; float preset_hpa, qnh_hpa; } side[2]; } key;
    memset(&key, 0, sizeof key);
    key.level = fcu_lcd_level;
    key.font = fcu_font_texture;
    for (int i = 0; i < 2; ++i) {
        const EfisSide *s = &efis[i];
        key.side[i].vor1 = s->vor1; key.side[i].vor2 = s->vor2; key.side[i].powered = s->powered;
        key.side[i].std = s->baro_std; key.side[i].preset = s->baro_preset_visible; key.side[i].inhg = s->baro_inhg;
        key.side[i].preset_hpa = s->baro_preset_hpa; key.side[i].qnh_hpa = s->qnh_hpa;
    }
    if (!gb_keep_begin(1, &key, (int)sizeof key)) {
        XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0);
        draw_efis_cp();
        gb_keep_end();
    }
    XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0);
}

static int draw_all(XPLMDrawingPhase phase, int before, void *refcon)
{
    int side_index;
    GLboolean cull_was_enabled;
    (void)phase;
    (void)before;
    (void)refcon;
    if (!plugin_enabled) return 1;
    CM_PART(PART_TAXI_CAMERA, etacs_capture());   /* X-Plane's camera instrument is in the panel now */
    /* X-Plane enters with clockwise front faces and culling enabled. Our
     * 2D quads/fans use counterclockwise winding. Preserve this unmanaged GL
     * state so filled screens and digit segments survive the panel pass. */
    cull_was_enabled = a380x_cull_save();
    glDisable(GL_CULL_FACE);
    pfd_glare.land_mode=glare.land_mode;
    pfd_glare.autoland_warning=glare.autoland_warning;
    pfd_glare.autoland_mask=glare.autoland_mask;
    pfd_glare.flash_time=glare.flash_time;
    for (side_index=0;side_index<2;++side_index) {
        pfd_glare.chrono_mode[side_index]=glare.chrono_mode[side_index];
        pfd_glare.chrono_seconds[side_index]=glare.chrono_seconds[side_index];
        pfd_glare.chrono_frozen[side_index]=glare.chrono_frozen[side_index];
    }
    XPLMSetGraphicsState(0, 0, 0, 0, 1, 0, 0);
    glLineWidth(1.0f);
    /* The 320x416 PFD and 180x234 ND panel-atlas copies are drawn only while their cockpit
     * devices are not active: the same a380x/xp12/xpkit/pfd_devices_active / nd_devices_active
     * values with which the cockpit OBJs hide those atlas quads (xp-kit and native builds). */
    if (du_atlas_pfd_needed()) {
        if (!xpkit_draw(0, 0.0f, 32.0f)) draw_pfd(&refs.side[0], 0.0f, 32.0f, "CAPT");
        CM_PART(PART_TAXI_CAMERA, etacs_draw_pfd(0, 0.0f, 32.0f, 320.0f, 416.0f));
        cds_overlay(A380X_ELN_DU_CAPT_PFD, 0.0f, 32.0f, 320.0f, 416.0f);
        du_dim_display(0, DU_PFD, 0.0f, 32.0f, 320.0f, 416.0f);
        if (!xpkit_draw(1, 704.0f, 32.0f)) draw_pfd(&refs.side[1], 704.0f, 32.0f, "F/O");
        CM_PART(PART_TAXI_CAMERA, etacs_draw_pfd(1, 704.0f, 32.0f, 320.0f, 416.0f));
        cds_overlay(A380X_ELN_DU_FO_PFD, 704.0f, 32.0f, 320.0f, 416.0f);
        du_dim_display(1, DU_PFD, 704.0f, 32.0f, 320.0f, 416.0f);
    }
    if (du_atlas_nd_needed()) {
        if (!xpkit_draw_nd(0,328.0f,230.0f)) draw_nd(&refs.side[0], 328.0f, 230.0f, "CAPT");
        cds_overlay(A380X_ELN_DU_CAPT_ND, 328.0f, 230.0f, 180.0f, 234.0f);
        du_dim_display(0, DU_ND, 328.0f, 230.0f, 180.0f, 234.0f);
        if (!xpkit_draw_nd(1,516.0f,230.0f)) draw_nd(&refs.side[1], 516.0f, 230.0f, "F/O");
        cds_overlay(A380X_ELN_DU_FO_ND, 516.0f, 230.0f, 180.0f, 234.0f);
        du_dim_display(1, DU_ND, 516.0f, 230.0f, 180.0f, 234.0f);
    }
    EwdData filtered_ewd;sda_filter_ewd(&filtered_ewd,&ewd);
    ewd_brightness=sda.ewd_brightness;
    /* Some 4,100 glBegin blocks a frame (the dots of the EFIS legends, the lines of the EWD): recorded and drawn in about 140
     * pieces, the same picture (a380x_gl_batch.h). The tablet draws outside: it is another translation unit. */
    gb_scope_begin();
    draw_ewd(&filtered_ewd, 1024.0f, 0.0f);
    cds_overlay(A380X_ELN_DU_EWD, 1024.0f, 0.0f, 768.0f, 1024.0f);
    fcu_lcd_level = lighting[2].value;
    draw_fcu_kept();
    draw_efis_cp_kept();
    draw_clock();
    gb_scope_end();
    a380x_efb_draw();
    glLineWidth(1.0f);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    a380x_cull_restore(cull_was_enabled);
    return 1;
}

static int draw_panel(XPLMDrawingPhase phase, int before, void *refcon)
{
    int result;
    CM_PART(PART_DRAWING, result = draw_all(phase, before, refcon));
    return result;
}

static void unregister_outputs(void)
{
    int i;
    for (i = 0; i < ARRAY_LEN(outputs); ++i) {
        if (outputs[i].handle != NULL) {
            XPLMUnregisterDataAccessor(outputs[i].handle);
            outputs[i].handle = NULL;
        }
    }
}

static int register_outputs(void)
{
    int i, j;
    for (i = 0; i < ARRAY_LEN(outputs); ++i) {
        if (XPLMFindDataRef(outputs[i].name) != NULL) {
            XPLMDebugString("A380X Avionics: custom dataref collision\n");
            return 0;
        }
    }
    for (i = 0; i < ARRAY_LEN(outputs); ++i) {
        outputs[i].handle = XPLMRegisterDataAccessor(
            outputs[i].name, xplmType_Int, 0,
            get_published, NULL, NULL, NULL, NULL, NULL,
            NULL, NULL, NULL, NULL, NULL, NULL,
            &outputs[i], NULL);
        if (outputs[i].handle == NULL) {
            for (j = 0; j < i; ++j) {
                XPLMUnregisterDataAccessor(outputs[j].handle);
                outputs[j].handle = NULL;
            }
            return 0;
        }
    }
    return 1;
}

static int plugin_start(char *name, char *signature, char *description)
{
    /* Otherwise the SDK gives paths with colons on a Mac, and on Windows without the letters its code page does not have. */
    XPLMEnableFeature("XPLM_USE_NATIVE_PATHS", 1);
    strcpy(name, "A380X FBW Avionics + flyPad");
    strcpy(signature, "org.a380x.xp12.fbw-avionics.v1");
    strcpy(description, "FlyByWire A380 guidance, PFD/FCU and touch-enabled cockpit flyPad.");
    a380x_version_start("A380XAvionics", description, XPLMDebugString);
    memset(&published, 0, sizeof(published));
    a380x_flight_phase_init(&phase_state);
    if (!find_inputs() || !register_outputs()) return 0;
    if (!fcu_init()) { unregister_outputs(); return 0; }
    fcu_localizer_distance_provider = autoland_localizer_distance;
    if (!lighting_init()) { fcu_shutdown(); unregister_outputs(); return 0; }
    if (!du_init()) { lighting_shutdown(); fcu_shutdown(); unregister_outputs(); return 0; }
    if (!glare_init()) { du_shutdown(); lighting_shutdown(); fcu_shutdown(); unregister_outputs(); return 0; }
    if (!clock_init()) { glare_shutdown(); du_shutdown(); lighting_shutdown(); fcu_shutdown(); unregister_outputs(); return 0; }
    if (!center_right_init()) { clock_shutdown(); glare_shutdown(); du_shutdown(); lighting_shutdown(); fcu_shutdown(); unregister_outputs(); return 0; }
    if (!cockpit_door_init()) { center_right_shutdown(); clock_shutdown(); glare_shutdown(); du_shutdown(); lighting_shutdown(); fcu_shutdown(); unregister_outputs(); return 0; }
    if (!efis_init()) {
        cockpit_door_shutdown(); center_right_shutdown(); clock_shutdown();
        glare_shutdown(); du_shutdown(); lighting_shutdown(); fcu_shutdown();
        unregister_outputs(); return 0;
    }
    if (!adirs_init() || !adirs_window_init()) {
        adirs_window_shutdown(); adirs_shutdown(); efis_shutdown();
        cockpit_door_shutdown(); center_right_shutdown(); clock_shutdown();
        glare_shutdown(); du_shutdown(); lighting_shutdown(); fcu_shutdown();
        unregister_outputs(); return 0;
    }
    efis_nd_init();
    efis_airport_init();
    ewd_init();
    if (!a380x_efb_init()) {
        adirs_window_shutdown(); adirs_shutdown();
        a380x_efb_shutdown();
        efis_airport_shutdown();
        efis_nd_shutdown();
        efis_shutdown();
        cockpit_door_shutdown();
        center_right_shutdown();
        clock_shutdown();
        glare_shutdown();
        du_shutdown();
        lighting_shutdown();
        fcu_shutdown();
        unregister_outputs();
        return 0;
    }
    crash_judge();   /* a part that was at work when X-Plane stopped last time stays off, before it starts */
    texset_init();
    if (fmsa_init()) sbu_init();
    perf_init();
    sbu_zfw_source = perf_zfw;
    if (!fmsa_init() || !mfda_init(&fmsa_fms, &fmsa_fms.msgs, &fmsa_host)) {
        mfda_shutdown(); perf_shutdown(); sbu_shutdown(); fmsa_shutdown();
        adirs_window_shutdown(); adirs_shutdown();
        a380x_efb_shutdown();
        efis_airport_shutdown();
        efis_nd_shutdown();
        efis_shutdown();
        cockpit_door_shutdown();
        center_right_shutdown();
        clock_shutdown();
        glare_shutdown();
        du_shutdown();
        lighting_shutdown();
        fcu_shutdown();
        unregister_outputs();
        return 0;
    }
    /* Create the MFD cockpit devices now, before X-Plane loads the aircraft OBJs that
     * reference them (ATTR_cockpit_device / ATTR_manip_device). */
    mfda_devices_enable();
    isis_adapter_init(); /* ISIS 1 cockpit device, also before the aircraft OBJs */
    if (!elec_init()) XPLMDebugString("A380X ELEC panel: registration failed; existing avionics remain available\n");
    else if (!eln_init()) XPLMDebugString("A380X ELEC network: unavailable; displays keep the stock avionics-master power\n");
    /* Overhead annunciator lamp datarefs before the aircraft OBJs bind them (ATTR_light_level). */
    if (!ovhd_init()) XPLMDebugString("A380X OVHD lamps: registration failed; overhead legends stay dark\n");
    if (!hyda_init()) XPLMDebugString("A380X HYD: registration failed; X-Plane's native hydraulics remain\n");
    if (!swfx_init()) XPLMDebugString("A380X switches: registration failed; the SD pages show only what X-Plane knows of air, fuel and fire\n");
    a380x_failures_on_repair(swfx_repaired);
    a380x_failures_seed((unsigned)time(NULL));
    if (fwsa_init()) {
        char fws_line[160];
        snprintf(fws_line, sizeof(fws_line), "A380X FWS: native flight warning system ready (%d alert definitions, "
                 "%d ECAM procedures)\n", fws_signals_alert_count(), FWS_ABNORMAL_PROCEDURE_COUNT);
        XPLMDebugString(fws_line);
    }
    engi_init();
    life_init();
    fan_init();
    elk_init();   /* a380x/xp12/eng/fan_*, intake_mist, start_vapour: before the aircraft OBJs bind them */
    wf_init();   /* before the aircraft OBJs bind a380x/xp12/wing/flex_* */
    ew_init();   /* and a380x/xp12/eng/wobble_* */
    etacs_init();   /* and before the panel asks for a380x/xp12/etacs/camera_shown */
    win_init();     /* and before the aircraft OBJs bind a380x/xp12/windows/glass_* and the pushbutton's position */
    if (!hide_init()) XPLMDebugString("A380X hide: registration failed; everything is drawn\n");   /* before the .acf asks for a380x/xp12/hide/... */
    aurals_start();   /* cockpit aural samples (sounds/cockpit); silent if they are absent */
    fbs_start();      /* FBW engine / APU / control sounds (sounds/fbw); off if the pack is absent */
    engsnd_start();   /* after it: with or without the pack */
    if (!sda_init()) XPLMDebugString("A380X ECAM SD: registration failed; existing avionics remain available\n");
    ewdw_init();     /* behind the SD in its menu */
    /* Key-travel, selector and lamp datarefs before the aircraft OBJs bind them. */
    if (!rmpa_init()) XPLMDebugString("A380X RMP: registration failed; the radio panels stay dark\n");
    if (!cpda_init()) XPLMDebugString("A380X ATC datalink: registration failed; the mailbox stays empty\n");
    if (!cfb_init()) XPLMDebugString("A380X cockpit feedback: registration failed; keys stay static\n");
    else engs_init();
    hwk_init();      /* X-Plane's starter, shut-down and brake key commands work ENG MASTER and PARK BRK */
    /* L/G GRVTY panel datarefs before the aircraft OBJs bind them (cover, guards, switch). */
    if (!lgg_init()) XPLMDebugString("A380X L/G GRVTY: registration failed; gravity extension unavailable, the lever drives the gear\n");
    /* Thrust-lever manipulator datarefs before the aircraft OBJs bind them; needs the FCU commands. */
    if (!thrust_init()) XPLMDebugString("A380X thrust levers: registration failed; X-Plane's handles drive the engines directly\n");
    /* FLAPS lever manipulator / animation datarefs before the aircraft OBJs bind them. */
    if (!flaps_init()) XPLMDebugString("A380X flaps lever: registration failed; X-Plane's flap handle drives the flaps directly\n");
    /* SPEED BRAKE lever manipulator / animation datarefs before the aircraft OBJs bind them. */
    if (!speedbrake_init()) XPLMDebugString("A380X speed brake lever: registration failed; X-Plane's speedbrake handle drives the spoilers directly\n");
    if (!fctl_init()) XPLMDebugString("A380X FBW: laws not started; X-Plane's direct controls and steering remain\n");
    if (!XPLMRegisterDrawCallback(draw_panel, xplm_Phase_Gauges, 0, NULL)) {
        /* X-Plane unloads this library now: whatever stays registered would point into nothing (as in XPluginStop) */
        ovhd_shutdown(); aurals_stop(); fbs_stop(); fwsa_shutdown(); fan_release(); eln_shutdown(); elec_shutdown();
        fctl_shutdown();
        speedbrake_shutdown();
        flaps_shutdown();
        thrust_shutdown();
        lgg_shutdown();
        isis_adapter_shutdown();
        hwk_shutdown();
        engs_shutdown();
        win_shutdown();
        etacs_shutdown();
        elk_shutdown();
        hide_shutdown();
        ew_shutdown();
        wf_shutdown();
        swfx_shutdown();
        hyda_shutdown();
        cfb_shutdown();
        cpda_shutdown();
        rmpa_shutdown();
        ewdw_shutdown();
        sda_shutdown();
        life_shutdown();
        engi_shutdown();
        mfda_shutdown(); perf_shutdown(); sbu_shutdown(); fmsa_shutdown();
        adirs_window_shutdown(); adirs_shutdown();
        a380x_efb_shutdown();
        efis_airport_shutdown();
        efis_nd_shutdown();
        efis_shutdown();
        cockpit_door_shutdown();
        center_right_shutdown();
        clock_shutdown();
        glare_shutdown();
        du_shutdown();
        lighting_shutdown();
        fcu_shutdown();
        unregister_outputs();
        return 0;
    }
    terrain_init();
    afsf_init();   /* a380x/afs/wire/fpln + sequence_to for A380XAFS (no-op if another plugin owns the names) */
    hsh_init();
    frpa_init();
    hw_init();
    fpst_init();
    chk_init();
    XPLMRegisterFlightLoopCallback(flight_loop, -1.0f, NULL);
    xpkit_init();
    native_displays_init();
    sit_init();
    XPLMDebugString("A380X Avionics: Imported FBW A380 guidance, PFD/FCU, MFD/FMS and physical flyPad registered.\n");
    return 1;
}

PLUGIN_API int XPluginStart(char *name, char *signature, char *description)
{
    int started;
    crash_start(A380X_VERSION);
    CM_PART(PART_START, started = plugin_start(name, signature, description));
    if (!started) crash_stop();
    return started;
}

static void plugin_stop(void)
{
    plugin_enabled = 0;
    sit_stop();
    xpkit_shutdown();
    native_displays_shutdown();
    XPLMUnregisterFlightLoopCallback(flight_loop, NULL);
    chk_shutdown();
    fpst_shutdown();
    afsf_shutdown();
    hide_shutdown();
    hsh_shutdown();
    frpa_shutdown();   /* a landed flight goes into the logbook */
    hw_shutdown();
    win_shutdown();
    swfx_shutdown();
    hyda_shutdown();
    ovhd_shutdown();
    aurals_stop();
    fbs_stop();
    fwsa_shutdown();
    fan_release();
    ew_shutdown();
    elk_shutdown();
    wf_shutdown();
    eln_shutdown();
    elec_shutdown();
    XPLMUnregisterDrawCallback(draw_panel, xplm_Phase_Gauges, 0, NULL);
    isis_adapter_shutdown();
    hwk_shutdown();
    engs_shutdown();
    cfb_shutdown();
    cpda_shutdown();
    rmpa_shutdown();
    ewdw_shutdown();
    sda_shutdown();
    life_shutdown();
    engi_shutdown();
    mfda_shutdown(); perf_shutdown(); sbu_shutdown(); fmsa_shutdown();
    adirs_window_shutdown(); adirs_shutdown();
    ewd_font_shutdown();
    terrain_gl_shutdown();
    terrain_shutdown();
    fcu_font_shutdown();
#if !IBM
    gb_keep_close();   /* Windows: with the ring, a380x_xpkit_adapter.inc */
#endif
    etacs_shutdown();
    mfd_gl_shutdown();
    a380x_efb_shutdown();
    btva_shutdown();   /* joins the airport loader thread */
    efis_airport_shutdown();
    efis_nd_shutdown();
    efis_shutdown();
    cockpit_door_shutdown();
    fctl_shutdown();
    speedbrake_shutdown();
    flaps_shutdown();
    thrust_shutdown();
    lgg_shutdown();
    center_right_shutdown();
    clock_shutdown();
    glare_shutdown();
    du_shutdown();
    lighting_shutdown();
    fcu_shutdown();
    unregister_outputs();
}

PLUGIN_API void XPluginStop(void)
{
    CM_PART(PART_STOP, plugin_stop());
    crash_stop();
}

PLUGIN_API int XPluginEnable(void)
{
    plugin_enabled = 1;
    fmsa_enable();
    fwsa_enable();
    mfda_devices_enable();
    sda.force = 1;
    isis_units[0].force = isis_units[1].force = 1;   /* the standby displays were cleared when the plugin went off */
    etacs_plane_loaded();   /* the pictures are old, and the aircraft may be another one */
    xpkit_start();
    return 1;
}

PLUGIN_API void XPluginDisable(void)
{
    sit_disable();      /* first: the flight is saved as it is */
    aural_stop_all();
    cop_new_flight();
    fbs_stop_all();
    engs_release();   /* no starter left engaged */
    life.valid = 0;   /* nobody reads the engines now: no values for others instead of old ones */
    swfx_release();   /* X-Plane has the engines' fuel and the tank pumps again */
    fan_release();
    elk_release();    /* plain blades, no vapour */
    ew_new_flight();  /* the engines hang straight */
    hsh_disable();    /* the head is the pilot's again */
    fpst_disable();   /* and so are the settings it tries */
    xpkit_stop();
    isis_adapter_disable();
    cpda_disable();
    sda_disable();
    ewdw_hide();
    mfda_devices_disable();
    if ((glare.ptt[0] || glare.ptt[1]) && glare.radio_ptt) XPLMCommandEnd(glare.radio_ptt);
    glare.ptt[0]=glare.ptt[1]=0;
    adirs_window_set_visible(0); adirs_release_controls();
    glare_stop_audio(); a380x_sound_stop_all(); a380x_efb_sound_gone();   /* a plugin that is off is not told when X-Plane changes its sound system */
    eln_disable();
    elec_release_controls();
    lgg_release_controls();   /* X-Plane's gear handle back at the crew lever, override released */
    thrust_release_controls(); /* engines back on X-Plane's handles, disconnect buttons released */
    flaps_release_controls();  /* a lever drag ends; X-Plane keeps the configuration in its handle */
    speedbrake_disable(); /* a lever drag ends; X-Plane's handle is the lever, its auto speedbrake setting restored */
    fctl_release_controls();   /* artstab and wheel-steering overrides back to X-Plane */
    center_right_release_controls();
    clock_release_controls();
    release_guidance_controls();
    guidance.ap1 = guidance.ap2 = guidance.athr_armed = guidance.athr_active = 0;
    guidance.fd1 = guidance.fd2 = guidance.guidance_valid = 0;
    guidance.vertical_guidance_selected = 0;
    guidance.loc_armed = guidance.gs_armed = guidance.approach_selected = 0;
    guidance.lateral_mode = A380X_C1_NONE;
    guidance.vertical_mode = A380X_B1_NONE;
    guidance.thrust_mode = A380X_A1A2_NONE;
    publish_guidance();
    plugin_enabled = 0;
}

static void plugin_message(XPLMPluginID from, int message, void *param)
{
    sit_message(message, param);
    (void)from;
    if (message == XPLM_MSG_FMOD_BANK_UNLOADING && (intptr_t)param == xplm_MasterBank) {   /* our sounds and filters live in that sound system */
        engsnd_sound_gone(); aural_stop_all(); glare_stop_audio(); a380x_sound_stop_all(); a380x_efb_sound_gone();
    }
    /* A new flight: the aircraft is loaded, or stands at another airport. Liveries and scenery have their own messages:
     * the flyPad keeps its loading, tug and ground services then. */
    if ((message == XPLM_MSG_PLANE_LOADED && (intptr_t)param == 0) || message == XPLM_MSG_AIRPORT_LOADED) {
        a380x_flight_phase_init(&phase_state);   /* phase 12 belongs to the last flight */
        life_new_flight();
        hsh_new_flight();
        cop_new_flight();
        elk_new_flight();
        ew_new_flight();
        frpa_new_flight();
        fpst_new_flight();
        hw_new_flight();
        a380x_efb_plane_loaded();
        swfx_new_flight();   /* full agent bottles, temperatures of the new place */
    }
    if (message == XPLM_MSG_ENTERED_VR || message == XPLM_MSG_EXITING_VR) ewdw_vr(message == XPLM_MSG_ENTERED_VR);
    if (message == XPLM_MSG_WILL_WRITE_PREFS) hsh_view_changes();   /* X-Plane saves its views: without our offset */
    if (message == XPLM_MSG_AIRPORT_LOADED) { eln_new_flight(); fctl_restart_way(); aurals_reset(); }
    if (message == XPLM_MSG_AIRPORT_LOADED) fbs_new_flight();
    if (message == XPLM_MSG_AIRPORT_LOADED) fwsa_new_flight();     /* no AP OFF warning for the flight that has ended */
    if (message == XPLM_MSG_AIRPORT_LOADED) thrust_new_flight();   /* reversers out by the toggle go in */
    if (message == XPLM_MSG_AIRPORT_LOADED) { a380x_failures_plane_loaded(); fmsa_new_flight(); cpda_plane_loaded(); }   /* no failure, plan or controller of a flight that is over */
    if (message == XPLM_MSG_PLANE_LOADED && (intptr_t)param == 0) {
        /* Panel reset, then the network decides the spawn (cold & dark / ready) before the
         * consumers re-initialise from it. */
        a380x_efb_aircraft_loaded();
        elec_plane_loaded();
        eln_plane_loaded();
        a380x_failures_plane_loaded();   /* a new aircraft is a healthy one */
        ovhd_plane_loaded();
        hyda_plane_loaded();   /* hydraulics re-seeded (pressurised if the engines run) */
        fwsa_plane_loaded();
        aurals_reset();
        fbs_reset_state();
        fmsa_plane_loaded();
        mfda_plane_loaded();
        sda_plane_loaded();
        cpda_plane_loaded();
        isis_adapter_plane_loaded();
        etacs_plane_loaded();   /* does this aircraft file have the camera instrument? */
        lgg_plane_loaded();   /* L/G GRVTY cold & dark: covers/guards closed, switch OFF, handle at rest */
        thrust_plane_loaded(); /* levers re-read from X-Plane, FADEC reset, A/THR disable cleared */
        flaps_plane_loaded();  /* lever, SFCC and surfaces re-read from X-Plane's flap handle */
        speedbrake_plane_loaded(); /* lever re-read from X-Plane's speedbrake handle (ARMED = ARM) */
        fctl_plane_loaded();       /* laws reset, nose / body gears re-identified */
    }
    if (message == XPLM_MSG_PLANE_LOADED && (intptr_t)param == 0) { engs_release(); cfb_reset(); rmpa_reset(); }
    /* also a new flight with the same aircraft: the EFIS panels' pressure unit for that place, as set on the flyPad */
    if ((message == XPLM_MSG_PLANE_LOADED && (intptr_t)param == 0) || message == XPLM_MSG_AIRPORT_LOADED) efis_new_flight();
    if (message == XPLM_MSG_PLANE_LOADED && (intptr_t)param == 0 && guidance.initialized) {
        adirs_reset();
        release_guidance_controls();
        fcu_thrust_init(); /* Re-read the actual aircraft's detent calibration. */
        a380x_guidance_destroy(&guidance);
        read_side(&refs.side[0], a380x_power_du_on(A380X_ELN_DU_CAPT_PFD, XPLMGetDatai(refs.avionics_power)));
        read_side(&refs.side[1], a380x_power_du_on(A380X_ELN_DU_FO_PFD, XPLMGetDatai(refs.avionics_power)));
        adirs_update(0);
        read_guidance_inputs(0);
        a380x_guidance_init(&guidance, &guidance_inputs);
        publish_guidance();
    }
}

PLUGIN_API void XPluginReceiveMessage(XPLMPluginID from, int message, void *param)
{
    CM_PART(PART_MESSAGES, plugin_message(from, message, param));
}

#if IBM
BOOL APIENTRY DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved)
{
    (void)instance;
    (void)reason;
    (void)reserved;
    return TRUE;
}
#endif

#ifndef A380X_SITUATION_TABLE_PASS   /* tools/build_situation_table.py reads the variables of everything above */
#include "a380x_situation.inc"
#endif
