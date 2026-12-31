/* SPDX-License-Identifier: GPL-3.0-or-later
 * Every alert of a380x_fws_failures.inc through the real FWS core: shown when its failures are active, gone after repair. */
#include <stdio.h>
#include <string.h>
#include "a380x_fws.h"
#include "a380x_fws_tables.h"
static const struct { unsigned alert; int need; int f[5]; } MAP[] = {
{211800009u,1,{21501}},
{211800010u,1,{21502}},
{211800023u,4,{21001, 21002, 21003, 21004}},
{211800025u,1,{21011}},
{211800026u,1,{21009}},
{211800027u,1,{21010}},
{211800029u,1,{21007}},
{211800031u,1,{21008}},
{211800032u,1,{21005}},
{211800033u,1,{21006}},
{211800035u,1,{21001, 21002, 21003, 21004}},
{211800043u,3,{21001, 21002, 21003, 21004}},
{211800044u,2,{21001, 21002, 21003, 21004}},
{213800005u,1,{21503}},
{220800013u,1,{22001}},
{221800001u,1,{22100}},
{221800002u,1,{22101}},
{221800003u,1,{22102}},
{221800004u,2,{22100, 22102}},
{221800005u,2,{22101, 22102}},
{221800006u,3,{22100, 22101, 22102}},
{230800012u,1,{23002}},
{230800013u,1,{23003}},
{230800014u,1,{23004}},
{230800015u,2,{23002, 23003}},
{230800016u,2,{23002, 23004}},
{230800017u,2,{23003, 23004}},
{230800018u,3,{23002, 23003, 23004}},
{240800044u,1,{24508}},
{240800045u,1,{24509}},
{240800046u,1,{24510}},
{240800047u,1,{24511}},
{260800002u,2,{26015, 26016}},
{260800003u,1,{26015}},
{260800004u,1,{26016}},
{260800013u,2,{26007, 26008}},
{260800014u,2,{26009, 26010}},
{260800015u,2,{26011, 26012}},
{260800016u,2,{26013, 26014}},
{260800017u,1,{26007}},
{260800018u,1,{26008}},
{260800019u,1,{26009}},
{260800020u,1,{26010}},
{260800021u,1,{26011}},
{260800022u,1,{26012}},
{260800023u,1,{26013}},
{260800024u,1,{26014}},
{260800025u,1,{26006}},
{260800045u,1,{26501}},
{260800046u,1,{26502}},
{260800047u,1,{26503}},
{271800009u,3,{27000, 27001, 27002}},
{271800013u,1,{27006}},
{271800014u,1,{27007}},
{271800015u,2,{27006, 27007}},
{271800036u,1,{27000}},
{271800037u,1,{27001}},
{271800038u,1,{27002}},
{271800056u,1,{27506}},
{271800058u,1,{27003}},
{271800059u,1,{27004}},
{271800060u,1,{27005}},
{271800068u,1,{27507}},
{281800073u,1,{28508}},
{314800007u,1,{31104}},
{314800008u,1,{31100}},
{314800009u,1,{31101}},
{320800058u,1,{32509}},
{320800063u,1,{32510, 32511, 32512, 32513, 32514}},
{340800011u,1,{34517}},
{340800034u,1,{34513}},
{340800035u,1,{34514}},
{340800036u,2,{34513, 34514}},
{340800039u,1,{34515, 34516}},
{341800020u,1,{34005}},
{341800021u,1,{34006}},
{341800022u,2,{34005, 34006}},
{701800013u,1,{73500}},
{701800014u,1,{73501}},
{701800015u,1,{73502}},
{701800016u,1,{73503}},
{701800077u,1,{79504}},
{701800078u,1,{79505}},
{701800079u,1,{79506}},
{701800080u,1,{79507}},
{701800113u,1,{72508}},
{701800114u,1,{72509}},
{701800115u,1,{72510}},
{701800116u,1,{72511}},
{701800141u,1,{78500}},
{701800142u,1,{78501}},
{701800149u,1,{78502}},
{701800150u,1,{78503}},
};

static Fws F; static FwsInputs I; static FwsCycleInput C; static double T; static int checks, bad;
#define CHECK(c, ...) do { ++checks; if (!(c)) { ++bad; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)
static void step(void) { C.baro_std = 1; T += .05; fws_update(&F, &I, &C, 1, T, .05f); }
static void run(double s) { double e = T + s; while (T < e) step(); }
static void common(void)
{
    int i; fws_init(&F); memset(&C, 0, sizeof C); fws_inputs_defaults(&I); T = 0;
    I.elec_valid = I.eng_valid = I.fuel_valid = I.hyd_valid = I.gear_valid = I.brakes_valid = 1;
    I.flap_slat_valid = I.pitch_trim_valid = I.rudder_trim_valid = I.tla_valid = 1; I.pitch_trim_deg = 2;
    I.n1_idle_pct = 19; I.hyd_green_psi = I.hyd_yellow_psi = 5000; I.beacon_on = 1; I.cabin_alt_valid = 1;
    I.eng_limits_valid = 1; I.egt_red_c = 900; I.n1_red_pct = 105; I.n3_red_pct = 105; I.cargo_isol_pb_on[0] = I.cargo_isol_pb_on[1] = 1; I.dc_eha_powered = 1;
    for (i = 0; i < 4; ++i) { I.feed_tank_kg[i] = 20000; I.egt_c[i] = 500; I.eng_state[i] = FWS_ENG_ON; I.eng_master_on[i] = 1; I.feed_pump_stby_on[i] = 1; }
    for (i = 0; i < 3; ++i) { I.adr_cas_valid[i] = I.adr_mach_valid[i] = I.adr_alt_valid[i] = 1; I.ir_gs_valid[i] = 1; }
    I.feed_pump_stby_valid = 1;
}
static void cruise(void)
{
    int i; common();
    I.sim_on_ground = I.main_gear_compressed = I.gear_lever_down = 0; I.all_gear_uplocked = 1; I.gear_extended_ratio = I.nose_gear_ratio = 0;
    I.nose_downlocked = I.main_left_downlocked = I.main_right_downlocked = 0; I.cabin_alt_ft = 6500;
    for (i = 0; i < 4; ++i) { I.n1_pct[i] = 80; I.n3_pct[i] = 90; I.tla_deg[i] = 25; }
    for (i = 0; i < 3; ++i) { I.adr_cas_kt[i] = 280; I.adr_mach[i] = .82f; I.adr_alt_ft[i] = 33000; I.ir_gs_kt[i] = 480; I.ra_ft[i] = 8200; I.ra_ssm[i] = FWS_SSM_NCD; }
    I.indicated_alt_ft = I.fcu_alt_ft = 33000; run(200);
}
static void taxi(void)
{
    int i; common();
    for (i = 0; i < 4; ++i) { I.n1_pct[i] = 19; I.n3_pct[i] = 62; I.tla_deg[i] = 0; }
    for (i = 0; i < 3; ++i) { I.ir_gs_kt[i] = 10; I.adr_cas_kt[i] = 0; }
    I.flaps_handle_index = 1; run(120);
}
static int shown(unsigned id) { int k; for (k = 0; k < F.lists.presented_failures.count; ++k) if (F.lists.presented_failures.keys[k] == id) return 1; return 0; }
static const FwsProcedureDef *text(unsigned id) { int i; for (i = 0; i < FWS_ABNORMAL_PROCEDURE_COUNT; ++i) if (fws_abnormal_procedures[i].id == id) return &fws_abnormal_procedures[i]; return NULL; }
static int in_list(const FwsIdList *l, unsigned id) { unsigned i; for (i = 0; i < l->n; ++i) if (l->id[i] == id) return 1; return 0; }
int main(void)
{
    size_t m; int g, k, silent8 = 0, silent2 = 0;
    for (g = 0; g < 2; ++g) {
        Fws base; FwsInputs in0; double t0;
        if (g) taxi(); else cruise();
        base = F; in0 = I; t0 = T; CHECK(F.lists.presented_failures.count == 0, "base not clean"); CHECK(F.out.flight_phase == (g ? 2 : 8), "phase %d", F.out.flight_phase);
        for (m = 0; m < sizeof MAP / sizeof MAP[0]; ++m) {
            int idx = fws_signals_alert_index(MAP[m].alert); const FwsAlertDesc *d = idx >= 0 ? fws_signals_alert_desc(idx) : NULL; const FwsProcedureDef *p = text(MAP[m].alert); int inhibited;
            F = base; I = in0; T = t0;
            CHECK(d && p, "%u has no row or no text", MAP[m].alert); if (!d || !p) continue;
            CHECK(d->n_items == p->num_items, "%u items %d, text %d", d->id, d->n_items, p->num_items);
            inhibited = (d->phase_inhib & FWS_PHASE_BIT(g ? 2 : 8)) != 0;
            for (k = 0; k < MAP[m].need; ++k) I.failed[I.n_failed++] = MAP[m].f[k];
            run(6);
            CHECK(fws_signals_alert_active(&F.sig, idx), "%u %s not active", d->id, d->title);
            CHECK(shown(d->id) == !inhibited, "%u %s shown %d, inhibited %d in phase %d", d->id, d->title, shown(d->id), inhibited, g ? 2 : 8);
            if (!inhibited) CHECK(d->failure == 3 ? F.master_warning : d->failure == 2 ? F.master_caution : !F.master_caution && !F.master_warning, "%u level %d lights %d %d", d->id, d->failure, F.master_warning, F.master_caution);
            if (inhibited) { if (g) ++silent2; else ++silent8; }
            I.n_failed = 0; run(6);
            CHECK(!shown(d->id) && F.lists.presented_failures.count == 0, "%u stays after repair", d->id);
        }
    }
    /* combinations and check marks */
    cruise(); I.failed[0] = 27006; I.failed[1] = 27007; I.n_failed = 2; run(6); CHECK(shown(271800015u) && !shown(271800013u) && !shown(271800014u), "FCDC 1+2 suppresses the single ones");
    cruise(); for (k = 0; k < 3; ++k) I.failed[k] = 21001 + k; I.n_failed = 3; run(6); CHECK(shown(211800043u) && !shown(211800044u) && !shown(211800035u), "three fans");
    cruise(); for (k = 0; k < 3; ++k) I.failed[k] = 27000 + k; I.n_failed = 3; run(6); CHECK(shown(271800009u) && shown(271800036u) && shown(271800037u) && shown(271800038u), "all PRIMs: direct law"); CHECK(in_list(&F.status.inop_sys_all_phases, 220300007u), "AP 1+2 INOP");
    /* the law went to DIRECT although every computer works: X-Plane does not follow, or another add-on holds the controls */
    cruise(); I.normal_law = 0; run(2); CHECK(shown(271800009u) && F.master_caution && !shown(271800036u), "DIRECT LAW without a failed PRIM"); I.normal_law = 1; run(6); CHECK(!shown(271800009u), "DIRECT LAW ends with the law");
    taxi(); I.normal_law = 0; run(2); CHECK(shown(271800009u), "DIRECT LAW while taxiing");
    common(); for (k = 0; k < 4; ++k) { I.eng_master_on[k] = 0; I.eng_state[k] = FWS_ENG_OFF; I.n1_pct[k] = I.n3_pct[k] = 0; } I.normal_law = 0; run(6); CHECK(F.out.flight_phase == 1 && !shown(271800009u), "phase %d: quiet at the gate", F.out.flight_phase);
    cruise(); for (k = 0; k < 3; ++k) I.failed[k] = 27003 + k; I.n_failed = 3; run(6); CHECK(in_list(&F.status.inop_sys_all_phases, 290100011u) && in_list(&F.status.inop_sys_all_phases, 270300004u) && !in_list(&F.status.inop_sys_all_phases, 290100001u), "all SECs: MOST SPLRs, RUDDER TRIM");
    { FwsAlertEval e; int idx = fws_signals_alert_index(271800036u);
      cruise(); I.failed[0] = 27000; I.n_failed = 1; run(6); fws_signals_alert_eval(&F.sig, idx, &e); CHECK(e.items_to_show[1] && !e.items_checked[1] && !e.items_checked[3], "PRIM 1: OFF THEN ON open");
      I.prim_pb_on[0] = 0; run(2); fws_signals_alert_eval(&F.sig, idx, &e); CHECK(!e.items_checked[1] && e.items_checked[3], "PRIM 1 OFF"); CHECK(shown(271800036u), "stays with the pb OFF");
      I.prim_pb_on[0] = 1; run(2); fws_signals_alert_eval(&F.sig, idx, &e); CHECK(e.items_checked[1] && !e.items_checked[3], "PRIM 1 OFF then ON");
      I.n_failed = 0; run(2); CHECK(!shown(271800036u), "repaired"); }
    { int idx = fws_signals_alert_index(271800036u); cruise(); I.prim_pb_on[0] = 0; run(6); CHECK(shown(271800036u) && idx >= 0, "PRIM 1 pb OFF in flight"); }
    taxi(); I.failed[0] = 26006; I.n_failed = 1; run(6); CHECK(shown(260800025u) && F.master_warning, "MLG BAY FIRE on ground");
    cruise(); I.failed[0] = 26501; I.n_failed = 1; run(6); CHECK(F.status.limitations_pfd.n > 0, "LAND ASAP with cargo smoke");
    cruise(); I.failed[0] = 21501; I.failed[1] = 21502; I.n_failed = 2; run(6); CHECK(shown(211800021u) && !shown(211800009u) && !shown(211800010u), "both packs failed: PACK 1+2 only");
    cruise(); I.failed[0] = 36502; I.n_failed = 1; run(6); CHECK(shown(211800051u), "APU BLEED FAULT");
    printf("alerts in the table %d, new %zu, silent when new: cruise %d, taxi %d\n%d checks, %d failed\n", fws_signals_alert_count(), m = sizeof MAP / sizeof MAP[0], silent8, silent2, checks, bad);
    return bad != 0;
}
