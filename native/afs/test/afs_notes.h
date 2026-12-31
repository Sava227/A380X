/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of afs_sim.c: the sentences for the pilot (afs_core.h, AFS_NOTE_*). Every refusal and everything that drops out by
 * itself is told once, with the value that was measured; the pilot's own orders and a normal flight are silent. */

/* What happened since the last call: exactly one sentence that starts with `want`, complete and of a length that fits. */
static void said(const char *what, const char *want)
{
    int ok;
    flush_log();
    ok = N.count == 1 && !strncmp(N.text[0], want, strlen(want));
    CHECK(ok, "%s: \"%s\"", what, N.count ? N.text[0] : "");
    if (N.count > 1) printf("        and %d more: \"%s\"\n", N.count - 1, N.text[1]);
    if (!ok) printf("        expected: \"%s\"\n", want);
    N.count = 0;
}

static void silent(const char *what)
{
    flush_log();
    CHECK(!N.count, "%s: silent%s%s", what, N.count ? ", but: " : "", N.count ? N.text[0] : "");
    N.count = 0;
}

static void press(AfsEventType e) { ev(e, 0); step(0.05); }
static void fly(double seconds) { double t = W.t + seconds; while (W.t < t) step(0.05); }

/* Steady at 10000 ft, FD on, levers at CL, a plan of three legs ahead, managed speed from the FM. */
static void cruise(void)
{
    int k;
    world_init();
    N.count = 0;
    place(0, 0, 10000, 250, 90, 0);
    set_levers(AFS_TLA_CL);
    for (k = 0; k < 4; ++k) { W.ac.thr_use[k] = 0.45; W.ac.fr[k] = 0.4; }
    add_leg(A380X_AFS_LEG_IF, "A", 0, 0);
    add_leg(A380X_AFS_LEG_TF, "B", 40, 0);
    add_leg(A380X_AFS_LEG_TF, "C", 80, 0);
    finish_plan();
    W.p.active = 1;
    W.p.fm_valid = W.p.managed_valid = 1;
    W.p.managed_kt = 250.0;
    step(0.05);
    W.afs.fcu_alt = 10000;
    fly(1.0);
}

static void with_ap(void)
{
    cruise();
    press(AFS_EV_AP1);
    press(AFS_EV_ATHR);
    press(AFS_EV_ALT_HOLD);
    fly(3.0);
    CHECK(W.afs.ap1 && W.afs.athr_active && !N.count, "AP1 and A/THR engaged without a word");
    N.count = 0;
}

/* On the ILS of runway 27 (build_arrival), LOC and G/S captured, two autopilots. */
static void on_ils(double x, double h, int ap2)
{
    int i;
    world_init();
    N.count = 0;
    build_arrival();
    W.p.active = 8;
    place(x, 0, h, 170, 270, 0);
    W.ac.mass = 380000.0;
    W.ac.flaps = 0.7; W.ac.gear = 1;
    set_levers(AFS_TLA_CL);
    for (i = 0; i < 4; ++i) { W.ac.thr_use[i] = 0.4; W.ac.fr[i] = 0.4; }
    fm_descent_speeds();
    step(0.05);
    W.afs.fcu_alt = 3000;
    press(AFS_EV_AP1);
    press(AFS_EV_ATHR);
    press(AFS_EV_ALT_HOLD);
    press(AFS_EV_APPR);
    if (ap2) press(AFS_EV_AP2);
    for (i = 0; i < 4000 && !(W.afs.lat == AFS_LAT_LOC && W.afs.vert == AFS_VERT_GS); ++i) { fm_descent_speeds(); step(0.05); }
    CHECK(W.afs.lat == AFS_LAT_LOC && W.afs.vert == AFS_VERT_GS && !N.count, "established on the ILS without a word");
    N.count = 0;
}

static void notes_ap(void)
{
    AfsState *a = &W.afs;
    int i;
    printf("[9a] The autopilot says why it does not engage\n");
    world_init(); N.count = 0;
    place(0, 0, 0, 0, 90, 1);
    step(0.05);
    press(AFS_EV_AP1);
    said("on the ground", "AP1 not engaged: the aircraft is on the ground. The autopilot is available 5 seconds after lift-off.");
    W.ac.on_ground = 0; W.ac.h = 200; W.ac.V = 90; W.ac.gam = 0.05;
    fly(2.0);
    silent("lift-off without FMS data and without A/THR");
    press(AFS_EV_AP2);
    said("2 s after lift-off", "AP2 not engaged: it is available 5 seconds after lift-off.");
    cruise();
    W.f.dark[1] = 1;
    press(AFS_EV_AP2);
    said("side 2 dark", "AP2 not engaged: its side has no electrical power. Use AP1.");
    W.f.taken = 1;
    press(AFS_EV_AP1);
    said("another add-on", "AP1 not engaged: another add-on holds the flight controls.");
    W.f.taken = 0; W.f.law_out = 1;
    press(AFS_EV_AP1);
    said("law", "AP1 not engaged: the flight controls are not in normal law. Set the ADIRS to NAV");
    W.f.law_out = 0; W.f.bank = -52;
    press(AFS_EV_AP1);
    said("bank", "AP1 not engaged: the bank angle is 52 degrees, the limit is 45. Level the wings, then press AP1 again.");
    cruise();
    W.f.pitch = 27;
    press(AFS_EV_AP1);
    said("nose up", "AP1 not engaged: the pitch is 27 degrees up, the limit is 25.");
    cruise();
    W.f.pitch = -15;
    press(AFS_EV_AP1);
    said("nose down", "AP1 not engaged: the pitch is 15 degrees down, the limit is 13.");
    cruise();
    W.ac.joy_r = -0.24;
    press(AFS_EV_AP1);
    said("stick", "AP1 not engaged: the sidestick is 48 % off centre. Let it go and press AP1 again.");
    CHECK(!a->ap1 && !a->ap2, "and it is off");
    for (i = 0; i < 8; ++i) { press(AFS_EV_AP1); W.wall += 0.4; }
    silent("pressed eight times within 5 s");
    W.wall += 5.0;
    press(AFS_EV_AP1);
    said("pressed again later", "AP1 not engaged: the sidestick is 48 %");
    W.ac.joy_r = 0;
    ev(AFS_EV_AP1, 0);
    CHECK(a->ap1, "stick centred: engaged");
    silent("engaged");

    printf("[9b] The autopilot says why it dropped out\n");
    with_ap();
    W.ac.joy_p = 0.225; step(0.05);
    CHECK(!a->ap1 && a->ap_disc_warn, "stick: off with the warning");
    said("stick moved", "AP1 disconnected: the sidestick was moved, 45 % off centre.");
    W.ac.joy_p = 0; press(AFS_EV_AP1); W.ac.joy_p = 0.3; step(0.05);
    said("the same again 0.1 s later is told too", "AP1 disconnected: the sidestick was moved, 60 % off centre.");
    with_ap();
    W.ac.joy_y = -0.3; step(0.05);
    said("pedals", "AP1 disconnected: the rudder pedals were moved, 60 % off centre.");
    with_ap();
    W.f.law_out = 1; fly(0.4);
    silent("normal law gone for 0.4 s");
    fly(0.4);
    said("normal law gone", "AP1 disconnected: the flight controls are no longer in normal law.");
    with_ap();
    W.f.taken = 1; step(0.05);
    said("controls taken", "AP1 disconnected: another add-on took the flight controls.");
    with_ap();
    W.f.dark[0] = 1; step(0.05);
    said("side 1 dark", "AP1 disconnected: its side has lost its electrical power. Press AP2.");
    CHECK(a->ap_disc_warn, "with the warning");
    with_ap();
    W.f.ias = 355; step(0.05);
    said("overspeed", "AP1 disconnected: the speed is 15 kt above the maximum. Slow down, then press AP1 again.");
    with_ap();
    W.f.bank = 47; step(0.05);
    said("bank", "AP1 disconnected: the bank angle is 47 degrees, more than 45.");
    with_ap();
    W.f.pitch = 26; step(0.05);
    said("pitch", "AP1 disconnected: the pitch is 26 degrees up.");
    with_ap();
    W.f.pitch = 20; step(0.05);
    said("close to the stall", "AP1 disconnected: the aircraft is close to the stall, angle of attack 20 degrees. Lower the nose and add thrust.");
    with_ap();
    W.f.dead = 1; step(0.05);
    said("the FCU dark, AP and A/THR", "AP1 and autothrust disconnected: the FCU has lost its electrical power.");
    fly(1.0);
    press(AFS_EV_AP1);
    said("pressed in the dark", "The FCU has no electrical power.");
    press(AFS_EV_FD); ev(AFS_EV_HDG_ROTATE, 3); ev(AFS_EV_ALT_SET, 5000); press(AFS_EV_AP_INSTINCTIVE);
    silent("knobs and more buttons in the dark");
    cruise();
    press(AFS_EV_ATHR); fly(1.0);
    W.f.dead = 1; step(0.05);
    said("the FCU dark, A/THR alone", "Autothrust disconnected: the FCU has lost its electrical power.");

    on_ils(12, 3000, 1);
    W.f.dark[0] = 1; step(0.05);
    CHECK(!a->ap1 && a->ap2 && !a->ap_disc_warn, "side 1 dark on the ILS: AP2 flies on");
    said("AP1 lost, AP2 stays", "AP1 disconnected: its side has lost its electrical power. AP2 stays engaged.");

    printf("[9c] The pilot's own orders are silent\n");
    with_ap();
    press(AFS_EV_AP2);
    CHECK(!a->ap1 && a->ap2, "AP2 takes over from AP1");
    press(AFS_EV_AP2);
    press(AFS_EV_ATHR); press(AFS_EV_ATHR);
    press(AFS_EV_AP_BUTTON);
    CHECK(a->ap1 && !a->ap2, "one AP button: AP1");
    press(AFS_EV_AP2); press(AFS_EV_AP_BUTTON);
    CHECK(!a->ap1 && !a->ap2, "and whatever is engaged goes off with it");
    press(AFS_EV_AP1); press(AFS_EV_AP_INSTINCTIVE);
    press(AFS_EV_ATHR_INSTINCTIVE);
    CHECK(!a->ap1 && !a->athr, "both disconnect buttons");
    press(AFS_EV_ATHR_ON); press(AFS_EV_ATHR_ON);
    CHECK(a->athr, "an A/THR switch turned on twice: on");
    press(AFS_EV_FD); press(AFS_EV_FD);
    fly(6.0);
    silent("all of it");
}

static void notes_athr(void)
{
    AfsState *a = &W.afs;
    printf("[9d] The autothrust says why it does not engage or drops out\n");
    cruise();
    set_levers(0.0); fly(0.5);
    press(AFS_EV_ATHR);
    said("levers at IDLE", "Autothrust not engaged: the thrust levers are at IDLE. Move them to CL, then press A/THR again.");
    W.f.eng_off = 15;
    press(AFS_EV_ATHR);
    said("no engine", "Autothrust not engaged: no engine is running.");
    world_init(); N.count = 0;
    place(0, 0, 0, 0, 90, 1);
    step(0.05);
    press(AFS_EV_ATHR);
    said("on the ground at IDLE", "Autothrust not engaged: the thrust levers are at IDLE. On the ground it arms by itself");
    cruise();
    set_levers(AFS_TLA_FLX); fly(0.5);
    press(AFS_EV_ATHR); fly(1.5);
    silent("levers above CL, for 1.5 s");
    fly(1.0);
    said("levers above CL", "Autothrust is armed but not active: the thrust levers are above CL. Move them to CL.");
    fly(10.0);
    silent("and not again");
    cruise();
    W.f.eng_off = 1; set_levers(AFS_TLA_TOGA); fly(0.5);
    press(AFS_EV_ATHR); fly(2.5);
    said("an engine out", "Autothrust is armed but not active: the thrust levers are above FLX/MCT. Move them to FLX/MCT.");
    cruise();
    set_levers(AFS_TLA_FLX);
    press(AFS_EV_ATHR); fly(1.0); set_levers(AFS_TLA_CL); fly(3.0);
    CHECK(a->athr_active, "levers moved to CL in time: active");
    silent("in time");
    with_ap();
    set_levers(0.0); fly(0.5);
    said("all levers to IDLE at 10000 ft", "Autothrust disconnected: the thrust levers are at IDLE.");
    with_ap();
    W.f.eng_off = 15; step(0.05);
    CHECK(a->athr_disc_warn, "four flame-outs: the warning");
    said("four flame-outs", "Autothrust disconnected: no engine is running.");
    with_ap();
    press(AFS_EV_ATHR_INSTINCTIVE);
    a->athr_disc_held = 14.0; fly(1.0);
    silent("button held for 14 s");
    a->athr_disc_held = 16.0; fly(1.0);
    said("button held for 16 s", "Autothrust and alpha floor are off until the landing");
    a->athr_disc_held = 0.0; W.wall += 6.0;
    press(AFS_EV_ATHR);
    said("pressed after that", "Autothrust not engaged: it is off for this flight, the disconnect button was held for 15 seconds.");
    with_ap();
    a->toga_lk = 0; a->afloor = 1; fly(0.2);
    CHECK(a->toga_lk, "alpha floor over: TOGA LK");
    said("TOGA LK", "TOGA LK: after alpha floor the thrust stays at TOGA");
}

static void notes_fcu(void)
{
    AfsState *a = &W.afs;
    printf("[9e] The FCU says why a button has no effect\n");
    cruise();
    W.p.managed_valid = 0;
    ev(AFS_EV_SPD_PUSH, 0);
    said("no managed speed", "Managed speed is not available: the FMS has no speed target.");
    cruise();
    CHECK(a->spd_managed, "managed speed");
    W.p.managed_valid = 0; step(0.05);
    said("managed speed lost", "No managed speed: the FMS has no speed target. The present speed, 25");
    cruise();
    W.p.valid = 0; W.p.count = 0;
    press(AFS_EV_HDG_PUSH);
    said("NAV without a plan", "NAV is not available: there is no flight plan.");
    /* NAV flown into a discontinuity, to the last leg, and with the plan deleted under it */
    cruise();
    W.p.count = 0;
    add_leg(A380X_AFS_LEG_IF, "A", 0, 0); add_leg(A380X_AFS_LEG_TF, "B", 8, 0); add_leg(A380X_AFS_LEG_NONE, "", NAN, 0); add_leg(A380X_AFS_LEG_TF, "D", 90, 40);
    finish_plan();
    press(AFS_EV_AP1); press(AFS_EV_ATHR); press(AFS_EV_ALT_HOLD); press(AFS_EV_HDG_PUSH); fly(5.0);
    CHECK(a->lat == AFS_LAT_NAV, "NAV engaged"); silent("NAV engaged");
    fly(140.0);
    said("a discontinuity", "NAV has stopped: the flight plan has a discontinuity here. Heading 090 is flown now.");
    press(AFS_EV_HDG_PUSH);
    said("NAV again", "NAV is armed but cannot start: the flight plan has a discontinuity here. Use DIR TO on the MFD.");
    cruise();
    W.p.count = 0;
    add_leg(A380X_AFS_LEG_IF, "A", 0, 0); add_leg(A380X_AFS_LEG_TF, "B", 8, 0);
    finish_plan();
    press(AFS_EV_TRK_FPA); press(AFS_EV_AP1); press(AFS_EV_ATHR); press(AFS_EV_ALT_HOLD); press(AFS_EV_HDG_PUSH); fly(145.0);
    said("the end of the route", "NAV has stopped: the flight plan ends here. Track 090 is flown now.");
    cruise();
    press(AFS_EV_AP1); press(AFS_EV_HDG_PUSH); fly(5.0);
    W.p.valid = 0; step(0.05);
    said("the plan deleted", "NAV has stopped: the flight plan is gone.");

    cruise();
    press(AFS_EV_FD); W.afs.fcu_alt = 15000;
    press(AFS_EV_HDG_PULL);
    said("FD and AP off", "The flight directors and the autopilot are off, so this FCU button has no effect.");
    press(AFS_EV_ALT_PULL); press(AFS_EV_VS_PULL); press(AFS_EV_VS_PUSH); press(AFS_EV_ALT_HOLD); press(AFS_EV_LOC); press(AFS_EV_APPR);
    press(AFS_EV_HDG_PUSH); ev(AFS_EV_ALT_ROTATE, 1);
    silent("the other buttons within 5 s");
    W.wall += 6; press(AFS_EV_ALT_PULL); said("each of them: ALT pull", "The flight directors and");
    W.wall += 6; press(AFS_EV_ALT_PUSH); said("ALT push", "The flight directors and");
    W.wall += 6; press(AFS_EV_ALT_HOLD); said("ALT hold", "The flight directors and");
    W.wall += 6; press(AFS_EV_VS_PULL); said("V/S pull", "The flight directors and");
    W.wall += 6; press(AFS_EV_VS_PUSH); said("V/S push", "The flight directors and");
    W.wall += 6; press(AFS_EV_LOC); said("LOC", "The flight directors and");
    W.wall += 6; press(AFS_EV_APPR); said("APPR", "The flight directors and");

    world_init(); N.count = 0;
    place(0, 0, 0, 0, 90, 1);
    step(0.05);
    press(AFS_EV_ALT_PULL);
    said("ALT on the ground", "The altitude knob engages climb and descent only in flight.");
    press(AFS_EV_ALT_PUSH); press(AFS_EV_VS_PULL);
    silent("more knobs within 5 s");
    W.wall += 6; press(AFS_EV_VS_PULL); said("V/S on the ground", "The V/S knob engages V/S only in flight.");
    W.wall += 6; press(AFS_EV_VS_PUSH); said("V/S pushed on the ground", "The V/S knob levels off only in flight.");
    W.wall += 6; press(AFS_EV_ALT_HOLD); said("ALT hold on the ground", "ALT holds the altitude only in flight.");
    W.wall += 6; press(AFS_EV_LOC); said("LOC on the ground", "LOC can be armed only in flight.");
    W.wall += 6; press(AFS_EV_APPR); said("APPR on the ground", "APPR can be armed only in flight.");
    press(AFS_EV_HDG_PULL); ev(AFS_EV_HDG_ROTATE, 20);
    silent("a heading set before the take-off");

    cruise();
    W.afs.fcu_alt = 10040;
    press(AFS_EV_ALT_PULL);
    said("the FCU altitude is the present one", "The FCU altitude is your present altitude of 10040 ft: no climb or descent.");
    W.afs.fcu_alt = 15000;
    press(AFS_EV_ALT_PUSH);
    CHECK(a->vert == AFS_VERT_OP_CLB, "ALT pushed without NAV: open climb");
    said("without NAV", "A managed climb needs NAV. The aircraft flies an open climb");
    press(AFS_EV_ALT_PULL);
    silent("an open climb by the pull");
    press(AFS_EV_LOC);
    said("LOC without an ILS", "LOC is armed, but no localizer is received yet.");
    press(AFS_EV_LOC);
    silent("LOC off again");
    W.wall += 6; press(AFS_EV_APPR);
    said("APPR without an ILS", "APPR is armed, but no localizer is received yet.");
}

static void notes_ils(void)
{
    static A380XAfsStateWire w;
    AfsState *a = &W.afs;
    int i;
    printf("[9f] On the ILS\n");
    on_ils(12, 3000, 0);
    press(AFS_EV_HDG_PUSH);
    said("heading knob pushed on the localizer", "The localizer is captured: pushing the heading knob has no effect.");
    press(AFS_EV_ALT_PUSH);
    said("altitude knob pushed on the glide slope", "The glide slope is captured: pushing the altitude knob has no effect.");
    CHECK(a->lat == AFS_LAT_LOC && a->vert == AFS_VERT_GS, "the approach goes on");
    W.f.no_gs = 1; fly(1.5);
    silent("glide slope gone for 1.5 s");
    fly(1.0);
    said("glide slope lost", "The glide slope signal is lost. The present vertical speed is flown now.");
    W.f.no_loc = 1; fly(2.5);
    said("then the localizer", "The localizer signal is lost. Heading 270 is flown now.");
    on_ils(12, 3000, 0);
    W.f.no_gs = W.f.no_loc = 1; fly(5.0);
    said("the whole ILS at once", "The ILS signal is lost. Heading 270 and the present vertical speed are flown now.");
    CHECK(a->lat == AFS_LAT_HDG && a->vert == AFS_VERT_VS, "HDG and V/S");
    /* a glide slope that is never captured: no LAND, and the pilot has to know it at 350 ft */
    on_ils(12, 3000, 0);
    W.f.no_gs = 1; fly(3.0); N.count = 0;
    W.f.no_gs = 0; a->gs_armed = 0;
    a->sel_vs = -700; press(AFS_EV_VS_PULL); a->gs_armed = 0; a->appr_pb = 1;
    for (i = 0; i < 8000 && W.s.ra > 150.0; ++i) { fm_descent_speeds(); step(0.05); }
    said("no LAND", "No automatic landing: at 3");
    CHECK(!a->land, "LAND did not engage");

    on_ils(12, 3000, 1);
    for (i = 0; i < 12000 && !a->land; ++i) { fm_descent_speeds(); if (W.s.ra < 2000) W.ac.flaps = 1.0; step(0.05); }
    CHECK(a->land, "LAND engaged");
    silent("the approach down to LAND");
    press(AFS_EV_HDG_PULL);
    said("a knob in LAND", "LAND is active: the FCU modes are locked until the landing. To go around, set the thrust levers to TOGA.");
    press(AFS_EV_ALT_PULL); press(AFS_EV_APPR);
    silent("more buttons in LAND");
    for (i = 0; i < 12000 && W.ac.V > 45.0 * AFS_KT; ++i) {
        fm_descent_speeds();
        if (a->retard || W.ac.on_ground) set_levers(0.0);
        step(0.05);
    }
    CHECK(a->lat == AFS_LAT_ROLLOUT && W.s.on_ground && a->ap1, "ROLL OUT with the autopilot");
    silent("flare, thrust levers to IDLE, touchdown, ROLL OUT");
    press(AFS_EV_LOC);
    said("a button in ROLL OUT", "ROLL OUT is active: the FCU modes are locked. Press the autopilot disconnect button to take over.");
    press(AFS_EV_AP_INSTINCTIVE); fly(2.0);
    silent("the pilot takes over");
    press(AFS_EV_AP1);
    said("AP on the ground after the landing", "AP1 not engaged: the aircraft is on the ground.");
    /* take-off thrust with the autopilot still in ROLL OUT (touch and go) */
    on_ils(12, 3000, 0);
    for (i = 0; i < 12000 && !W.ac.touched; ++i) {
        fm_descent_speeds();
        if (W.s.ra < 2000) W.ac.flaps = 1.0;
        if (a->retard) set_levers(0.0);
        step(0.05);
    }
    fly(1.0);
    silent("a landing with one autopilot");
    W.p.v2 = 140;
    set_levers(AFS_TLA_TOGA); fly(0.5);
    CHECK(!a->ap1 && a->ap_disc_warn, "take-off thrust: the autopilot goes off with the warning");
    said("touch and go", "AP1 disconnected: take-off thrust was set after the touchdown.");
    world_init(); N.count = 0;
    place(0, 0, 0, 0, 90, 1);
    step(0.05);
    set_levers(AFS_TLA_TOGA); fly(0.5);
    said("take-off without V2", "No SRS for this take-off: V1, VR and V2 are not entered on the MFD PERF page.");

    printf("[9g] Values for the FCU windows\n");
    cruise();
    ev(AFS_EV_SPD_SET, 283); step(0.05);
    afs_fill_state_wire(a, &W.s, &W.p, &w, 1);
    CHECK(w.sel_speed_kt == 283.0f && !w.speed_dashes && w.speed_managed && !w.mach_mode, "speed 283 shown, still managed");
    press(AFS_EV_SPD_PULL);
    CHECK(!a->spd_managed && a->sel_spd == 283.0, "pulled: 283 kt selected");
    ev(AFS_EV_MACH_SET, 846); CHECK(a->mach_mode && fabs(a->sel_mach - 0.85) < 1e-9, "Mach .85 (%.3f)", a->sel_mach);
    ev(AFS_EV_SPD_SET, 20); CHECK(!a->mach_mode && a->sel_spd == 100.0, "too slow: the end of the window");
    ev(AFS_EV_HDG_SET, 361); CHECK(a->sel_hdg == 1.0, "heading 361 is 001 (%.0f)", a->sel_hdg);
    ev(AFS_EV_HDG_SET, -10); CHECK(a->sel_hdg == 350.0, "heading -10 is 350 (%.0f)", a->sel_hdg);
    ev(AFS_EV_ALT_SET, 23960); CHECK(a->fcu_alt == 24000.0, "altitude in hundreds (%.0f)", a->fcu_alt);
    ev(AFS_EV_ALT_SET, 99999); CHECK(a->fcu_alt == 45000.0, "and within the window (%.0f)", a->fcu_alt);
    ev(AFS_EV_VS_SET, -1240); CHECK(a->sel_vs == -1200.0, "V/S in hundreds (%.0f)", a->sel_vs);
    press(AFS_EV_VS_PULL); CHECK(a->vert == AFS_VERT_VS && a->sel_vs == -1200.0, "pulled: V/S -1200 flown");
    press(AFS_EV_TRK_FPA); ev(AFS_EV_FPA_SET, -300); CHECK(fabs(a->sel_fpa + 3.0) < 1e-9, "flight path angle -3.0");
    /* a managed Mach number: the first click shows and turns that one, not knots behind the window */
    cruise();
    W.p.managed_is_mach = 1; W.p.managed_mach = 0.85; fly(0.2);
    ev(AFS_EV_SPD_ROTATE, 2);
    afs_fill_state_wire(a, &W.s, &W.p, &w, 1);
    CHECK(w.mach_mode && fabs(w.sel_mach - 0.87) < 1e-4 && !w.speed_dashes, "two clicks from the managed Mach .85: .%02.0f", w.sel_mach * 100);
    silent("typing and turning");
}

/* Several sentences at once, and buttons whose sentence has to be true to the end. */
static void notes_several(void)
{
    AfsState *a = &W.afs;
    double asked = 0.0;
    int i;
    printf("[9h] Several sentences at once\n");
    /* each autopilot and each reason has its own five seconds */
    cruise();
    W.ac.joy_r = -0.24;
    press(AFS_EV_AP1); said("AP1 refused", "AP1 not engaged: the sidestick is 48 % off centre.");
    press(AFS_EV_AP2); said("AP2 refused 0.1 s later", "AP2 not engaged: the sidestick is 48 % off centre. Let it go and press AP2 again.");
    press(AFS_EV_AP1); press(AFS_EV_AP2);
    silent("both pressed once more");
    cruise();
    W.f.bank = 50; press(AFS_EV_AP1); said("too much bank", "AP1 not engaged: the bank angle is 50 degrees");
    W.f.bank = 0; W.f.pitch = 27; press(AFS_EV_AP1); said("then the pitch", "AP1 not engaged: the pitch is 27 degrees up");
    on_ils(12, 3000, 1);
    for (i = 0; i < 12000 && !W.ac.touched; ++i) {
        fm_descent_speeds();
        if (W.s.ra < 2000) W.ac.flaps = 1.0;
        if (a->retard) set_levers(0.0);
        if (a->flare && W.s.ra < 5.0 && !asked) { press(AFS_EV_HDG_PULL); asked = W.t; }
        step(0.05);
    }
    said("a knob just before the touchdown", "LAND is active: the FCU modes are locked until the landing.");
    CHECK(W.t - asked < 4.0, "touchdown %.1f s later", W.t - asked);
    press(AFS_EV_LOC); said("a button just after it", "ROLL OUT is active: the FCU modes are locked.");

    /* what dropped out is read before the refusals that still wait, and finds a place when all are taken */
    with_ap();
    W.f.dark[1] = 1;
    ev(AFS_EV_AP2, 0); ev(AFS_EV_LOC, 0); ev(AFS_EV_ALT_PULL, 0);
    a->fcu_alt = 15000; ev(AFS_EV_ALT_PUSH, 0);
    W.p.managed_valid = 0; ev(AFS_EV_SPD_PUSH, 0); W.p.managed_valid = 1;
    W.p.valid = 0; ev(AFS_EV_HDG_PUSH, 0); W.p.valid = 1;
    ev(AFS_EV_ATHR, 0); set_levers(0.0); ev(AFS_EV_ATHR, 0);
    W.f.eng_off = 15; ev(AFS_EV_ATHR, 0); W.f.eng_off = 0;
    CHECK(a->note_count == AFS_NOTE_MAX, "eight refusals wait (%d)", a->note_count);
    W.ac.joy_p = 0.3; step(0.05);
    CHECK(N.count == AFS_NOTE_MAX && !strncmp(N.text[0], "AP1 disconnected: the sidestick was moved, 60 %", 47) && !strncmp(N.text[1], "AP2 not engaged: its side", 25),
          "the stick then: read first (\"%s\")", N.text[0]);
    with_ap();
    ev(AFS_EV_LOC, 0);
    set_levers(0.0); W.ac.joy_p = 0.3; step(0.05);
    CHECK(N.count == 3 && !strncmp(N.text[0], "Autothrust disconnected", 23) && !strncmp(N.text[1], "AP1 disconnected", 16) && !strncmp(N.text[2], "LOC is armed", 12),
          "two at once: in their order, then the refusal (%d)", N.count);

    /* LOC and APPR stay armed with FD and AP off: the advice must not make the pilot switch them off again */
    cruise();
    press(AFS_EV_FD); press(AFS_EV_LOC);
    said("LOC with FD and AP off", "The flight directors and the autopilot are off: LOC is armed, but nobody flies it. Press FD or an AP button.");
    fly(1.0); press(AFS_EV_FD); fly(1.0);
    CHECK(a->loc_armed && a->loc_pb && a->fd, "FD on, as the sentence says: LOC is armed");
    cruise();
    press(AFS_EV_FD); press(AFS_EV_APPR);
    said("APPR with FD and AP off", "The flight directors and the autopilot are off: APPR is armed, but nobody flies it.");
    fly(1.0); press(AFS_EV_AP1); fly(1.0);
    CHECK(a->loc_armed && a->gs_armed && a->appr_pb && a->ap1, "AP1 on: APPR is armed");

    /* on the localizer the heading knob does not bring NAV: do not advise it */
    on_ils(12, 3000, 0);
    W.f.no_gs = 1; fly(3.0); N.count = 0;
    a->fcu_alt = 1500; press(AFS_EV_ALT_PUSH);
    CHECK(a->vert == AFS_VERT_OP_DES && a->lat == AFS_LAT_LOC, "ALT pushed on the localizer: open descent");
    said("on the localizer", "A managed descent needs NAV. The aircraft flies an open descent, without the altitude constraints.");
    CHECK(!strstr(N.text[0], "heading knob"), "and nothing about the heading knob, which has no effect there");
    cruise();
    W.ac.lat += 0.3; step(0.05); press(AFS_EV_HDG_PULL); press(AFS_EV_HDG_PUSH);
    CHECK(a->nav_armed && a->lat == AFS_LAT_HDG, "on a heading 18 NM beside the route, NAV armed");
    a->fcu_alt = 15000; press(AFS_EV_ALT_PUSH);
    said("NAV only armed", "A managed climb needs NAV. The aircraft flies an open climb, without the altitude constraints. NAV is only armed: push again when it is engaged.");

    /* what would drop the autopilot at once refuses it: no engagement for one frame, no AP OFF warning */
    cruise();
    W.ac.joy_y = -0.3; press(AFS_EV_AP1);
    said("pedals off centre", "AP1 not engaged: the rudder pedals are 60 % off centre. Let them go and press AP1 again.");
    CHECK(!a->ap1 && !a->ap_disc_warn, "without the warning");
    cruise();
    W.f.ias = 355; press(AFS_EV_AP2);
    said("overspeed", "AP2 not engaged: the speed is 15 kt above the maximum. Slow down, then press AP2 again.");
    CHECK(!a->ap2 && !a->ap_disc_warn, "without the warning");
    cruise();
    W.f.pitch = 20; step(0.05); press(AFS_EV_AP1);
    said("close to the stall", "AP1 not engaged: the aircraft is close to the stall, angle of attack 20 degrees. Lower the nose and add thrust.");
    CHECK(!a->ap1 && !a->ap_disc_warn, "without the warning");
}

static void scn_notes(void)
{
    g_scn = "NOTES";
    notes_ap();
    notes_athr();
    notes_fcu();
    notes_ils();
    notes_several();
    CHECK(!N.bad[0], "every sentence is complete, plain and short enough%s%s", N.bad[0] ? ": " : "", N.bad);
}
