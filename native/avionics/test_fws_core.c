/* SPDX-License-Identifier: GPL-3.0-or-later
 * FWS core life cycle (a380x_fws.c) over the real signals, ECL, tables and line generator:
 * memos into the EWD view, a warning presented with MASTER WARN + CRC + SD fail page, the
 * procedure on the WD, resolution, C/L normal checklists.
 *   clang -std=c11 -O2 -Wall -Wextra -Werror a380x_fws.c a380x_fws_signals.c a380x_fws_ecl.c \
 *         a380x_fws_lines.c test_fws_core.c -lm -o test_fws_core && ./test_fws_core
 */
#include <stdio.h>
#include <string.h>
#include "a380x_fws.h"

static int failures, checks;
#define CHECK(cond, ...) do { ++checks; if (!(cond)) { ++failures; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    printf(__VA_ARGS__); printf("\n"); } } while (0)

static Fws F;
static FwsInputs I;
static FwsCycleInput C;
static double T;
static EwdWdView V;
#define DT 0.05f

static void step(void) { T += DT; fws_update(&F, &I, &C, 1, T, DT); fws_ewd_view(&F, &V); }
static void run(double seconds) { double end = T + seconds; while (T < end) step(); }
static void press(unsigned char *button) { *button = 1; step(); *button = 0; step(); }

static void healthy_ground(void)
{
    int i;
    fws_init(&F);
    memset(&C, 0, sizeof(C));
    C.baro_std = 1;
    fws_inputs_defaults(&I);
    T = 0;
    I.elec_valid = I.eng_valid = I.fuel_valid = I.hyd_valid = I.gear_valid = I.brakes_valid = 1;
    I.flap_slat_valid = I.pitch_trim_valid = I.rudder_trim_valid = I.tla_valid = 1;
    I.pitch_trim_deg = 2.0f;
    I.n1_idle_pct = 19.0f;
    for (i = 0; i < 4; i++) {
        I.feed_tank_kg[i] = 20000.0f;
        I.eng_pump_section_low[i][0] = I.eng_pump_section_low[i][1] = 1;   /* engines stopped */
    }
    I.ext_connected = 1;
    I.ext_contactor_closed[0] = 1;
    I.ext_avail[0] = I.ext_pb_on[0] = 1;
    I.apu_master_on = I.apu_avail = I.apu_n_valid = 1;
    I.apu_n_pct = 100.0f;
    I.park_brake_set = 1;
}

static int view_has_line(const char *needle)
{
    int i;
    for (i = 0; i < FWS_WD_NUM_LINES; ++i) if (strstr(V.line[i].text, needle)) return 1;
    return 0;
}
static int memo_right_has(const char *needle)
{
    int i;
    for (i = 0; i < V.memo_right_count; ++i) if (V.memo_right[i] && strstr(V.memo_right[i], needle)) return 1;
    return 0;
}

/* The single chime (single_chime_timer: a380x_aurals.inc sounds its start): how often in this time. */
static int chimes(double seconds)
{
    double end = T + seconds;
    int n = 0;
    while (T < end) { int on = F.single_chime_timer > 0.0; step(); n += !on && F.single_chime_timer > 0.0; }
    return n;
}
static void speed_and_height(float kt, float ra)
{
    int i;
    for (i = 0; i < 3; ++i) { I.adr_cas_kt[i] = I.ir_gs_kt[i] = kt; I.ra_ft[i] = ra; I.adr_alt_ft[i] = ra; }
    I.sim_on_ground = I.main_gear_compressed = (unsigned char)(ra <= 0.0f);
}
static int presented(unsigned id) { return fws_ecl_keys_index(&F.lists.presented_failures, id) >= 0; }

/* One chime for each new caution, together with its text: not while the flight phase holds the caution back. */
static void test_single_chime(void)
{
    int i;
    healthy_ground();
    for (i = 0; i < 4; ++i) {
        I.eng_master_on[i] = I.gen_potential_normal[i] = 1;
        I.eng_state[i] = FWS_ENG_ON;
        I.n1_pct[i] = 20.0f; I.n3_pct[i] = 65.0f; I.egt_c[i] = 450.0f;
        I.eng_pump_section_low[i][0] = I.eng_pump_section_low[i][1] = 0;
    }
    for (i = 0; i < 3; ++i) {
        I.adr_cas_valid[i] = I.adr_mach_valid[i] = I.adr_alt_valid[i] = I.ir_gs_valid[i] = 1;
        I.ra_ssm[i] = FWS_SSM_NORMAL;
    }
    I.hyd_green_psi = I.hyd_yellow_psi = 5000.0f;
    I.park_brake_set = I.ext_connected = 0; I.ext_contactor_closed[0] = 0;
    I.gnd_splr_armed = 1; I.autobrake_mode = 6;
    I.flaps_handle_index = 2; I.flap_angle_deg = 17.0f; I.slat_angle_deg = 20.0f;
    I.fms_valid = 1; I.v1_kt = 150.0f; I.fms_to_flaps = 2;
    I.gear_lever_down = I.nose_downlocked = I.main_left_downlocked = I.main_right_downlocked = 1;
    I.gear_extended_ratio = I.nose_gear_ratio = 1.0f;
    speed_and_height(0.0f, 0.0f);
    run(40.0);
    CHECK(F.out.flight_phase == 2, "engines running, phase %d", F.out.flight_phase);
    for (i = 0; i < 4; ++i) { I.tla_deg[i] = 45.0f; I.n1_pct[i] = 95.0f; }
    I.athr_status = I.athr_mode_active = 1;   /* armed: MAN TOGA */
    run(2.0);
    speed_and_height(120.0f, 0.0f);
    CHECK(chimes(3.0) == 0 && F.out.flight_phase == 4, "120 kt, phase %d", F.out.flight_phase);
    CHECK(!F.master_caution && !F.master_warning, "a take-off run without a light");

    /* The autothrust is lost on the runway: held back until lift-off, light, text and chime alike. */
    I.athr_status = I.athr_mode_active = 0;
    CHECK(chimes(4.0) == 0, "no chime while the caution is held back");
    CHECK(F.out.flight_phase == 4 && !F.master_caution && !presented(220800004u), "A/THR OFF held back in phase %d", F.out.flight_phase);
    speed_and_height(170.0f, 200.0f);
    CHECK(chimes(4.0) == 1, "one chime when it appears");
    CHECK(F.master_caution && presented(220800004u), "A/THR OFF in phase %d", F.out.flight_phase);
    CHECK(chimes(10.0) == 0, "and no other while it lasts");
}

int main(void)
{
    healthy_ground();
    run(5.0);
    /* Cold & dark on EXT PWR + APU: no failure, memos shown (FwsCore 5935-5985 through the signals). */
    CHECK(F.out.flight_phase == 1, "phase %d", F.out.flight_phase);
    CHECK(!F.master_warning && !F.master_caution, "no master lights");
    CHECK(F.lists.presented_failures.count == 0, "no presented failure (%d)", F.lists.presented_failures.count);
    CHECK(V.valid && V.mode == EWD_WD_MEMOS, "memo view");
    CHECK(memo_right_has("APU AVAIL") && memo_right_has("PARK BRK ON") && memo_right_has("ELEC EXT PWR"),
          "right memos APU AVAIL / PARK BRK ON / ELEC EXT PWR (%d)", V.memo_right_count);
    CHECK(F.sfail == -1, "no SFAIL");
    /* Tug attached and refuelling (the flyPad's Ground pages): green memos, gone when both end. */
    I.nw_steering_disc = I.refuel_in_progress = I.refuel_panel_open = 1;
    run(1.0);
    CHECK(memo_right_has("\x1b<3mN/W STEER DISC") && memo_right_has("\x1b<3mREFUEL IN PROGRESS")
          && memo_right_has("\x1b<3mREFUEL PNL DOOR OPEN"), "tug and refuelling memos (%d)", V.memo_right_count);
    I.nw_steering_disc = I.refuel_in_progress = I.refuel_panel_open = 0;
    run(1.0);
    CHECK(V.memo_right_count == 3, "ground service memos gone (%d)", V.memo_right_count);
    CHECK(!F.master_warning && !F.master_caution, "no master lights");

    /* ENG 1 FIRE on ground (260800009): level 3 -> MASTER WARN + CRC, presented, WD procedure. */
    I.eng_fire_detected[0] = 1;
    run(2.0);
    CHECK(fws_ecl_keys_index(&F.lists.presented_failures, 260800009u) >= 0, "ENG 1 FIRE presented");
    CHECK(F.master_warning, "MASTER WARN on");
    CHECK(F.aural_crc_active, "CRC on");
    CHECK(F.failure_active, "ECAM failure active");
    CHECK(F.sfail == FWS_SD_ENG, "SFAIL ENG page (%d)", F.sfail);
    CHECK(V.mode == EWD_WD_PROCEDURES, "procedure view (%d)", V.mode);
    CHECK(view_has_line("ENG 1 FIRE"), "ENG 1 FIRE headline on the WD");
    CHECK(V.selected_line >= 0, "an item is selected (%d)", V.selected_line);
    CHECK(!V.sts_area_visible, "STS area hidden while an abnormal procedure is shown");

    /* Fire out: the alert is no longer confirmed -> removed, lights and CRC off, memos back. */
    I.eng_fire_detected[0] = 0;
    run(2.0);
    CHECK(fws_ecl_keys_index(&F.lists.presented_failures, 260800009u) < 0, "ENG 1 FIRE removed");
    CHECK(F.lists.presented_abnormal.count == 0, "presented map empty (%d)", F.lists.presented_abnormal.count);
    CHECK(!F.master_warning && !F.aural_crc_active, "MASTER WARN / CRC off");
    CHECK(V.mode == EWD_WD_MEMOS, "memo view again");

    /* C/L: normal checklists on the WD (FwsNormalChecklists), C/L again closes them. */
    press(&C.ecp.cl);
    run(0.2);
    CHECK(F.ecl.pub.fws_show_normal_checklists, "normal checklists shown");
    CHECK(V.mode == EWD_WD_PROCEDURES, "checklist view");
    CHECK(view_has_line("BEFORE START") || view_has_line("COCKPIT PREPARATION"), "checklist overview lines");
    press(&C.ecp.cl);
    run(0.2);
    CHECK(!F.ecl.pub.fws_show_normal_checklists, "normal checklists closed");
    CHECK(V.mode == EWD_WD_MEMOS, "memo view after C/L");

    /* A procedure from the ABN PROC menu ticks the line of the MFD's TAWS FLAP MODE switch. */
    fws_ecl_set_add(&F.lists.active_abnormal_non_sensed, 270900004u);
    run(1.0);
    {
        const FwsEclProcEntry *p = fws_ecl_map_get(&F.lists.presented_abnormal, 270900004u);
        CHECK(p && !p->state.items_checked[2], "LDG WITH FLAPS LEVER JAMMED: TAWS FLAP MODE to do");
        I.taws_flap_off = 1;
        run(0.2);
        p = fws_ecl_map_get(&F.lists.presented_abnormal, 270900004u);
        CHECK(p && p->state.items_checked[2] && !p->state.items_checked[3], "TAWS FLAP MODE done");
    }

    /* Unpowered FWS publishes nothing and resets. */
    fws_update(&F, &I, &C, 0, T, DT);
    fws_ewd_view(&F, &V);
    CHECK(!V.valid, "no view without power");

    test_single_chime();
    printf("test_fws_core: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
