/* SPDX-License-Identifier: GPL-3.0-or-later
 * The turnaround at one press with the tablet's real code behind it: bridges, stairs, vehicles, doors, slides, tanks, cabin and the plan of
 * a380x_turnaround.inc. Part of test_efb_adapter.c; the rules alone, on a smaller stand: test_part_turnaround.c */
#ifndef TEST_TURNAROUND_TABLET_H
#define TEST_TURNAROUND_TABLET_H

static MockData *turn_rate(void) { return dref("sim/time/sim_speed"); }
static int turn_on(int s) { return fp_services.on[s]; }
/* The doors somebody can walk through, as in fp_board_door. The stand itself says it, not the code that is tested: openSAM's own bridges, the stairs at
 * their place, our bridge */
static unsigned turn_ways(void)
{
    const float *door = dref("sim/flightmodel2/misc/door_open_ratio")->floats;
    const int stairs = fp_services.on[GS_STAIRS] && ground("in", GS_STAIRS) >= 1.0 && ground("out", GS_STAIRS) <= 0.0;
    const int low = stand.sam ? 0 : jetway.j.stage == JET_CALLED || jetway.j.stage == JET_THERE;
    return (door[0] > 0.99f && (stairs || stand.os.docked[0] || low) ? 1u : 0u) | (door[2] > 0.99f && (stairs || stand.os.docked[1] || low) ? 2u : 0u) | (door[10] > 0.99f && upper("way") == 2.0 ? 16u : 0u);
}
/* The flight loop at the time acceleration that is set. In every frame: nobody goes through a door without a bridge or stairs, never more fuel than ordered */
static void turn_fly(double seconds)
{
    static int look;
    const double dt = 0.05 * turn_rate()->value;
    double t;
    for (t = 0.0; t < seconds - 1e-9; t += dt) {
        const int before = fp_pax(fp_cabin.seat);
        unsigned ways;
        dref("sim/flightmodel/weight/m_fuel_total")->value = fuel_on_board();
        dref("sim/time/total_flight_time_sec")->value += dt;
        dref("sim/time/zulu_time_sec")->value += dt;
        if (!dref("sim/time/paused")->value) mock_doors(dt);
        stand_step(dt);
        ways = turn_ways();
        a380x_efb_update(0.05f);
        ways |= turn_ways();                                 /* one may come or go in this very frame */
        if (turn.t.phase == TA_WORK || turn.t.phase == TA_CLEAR) CHECK(!(fp_boarding_doors() & 31u & ~ways));
        if (turn.t.phase == TA_WORK && fp_pax(fp_cabin.seat) != before) CHECK(ways);
        if (turn.t.phase == TA_WORK && fuel_target_kg >= 0.0) CHECK(fuel_on_board() <= fmax(fuel_target_kg, turn.t.fuel_from) + 300.0);
        if (!(++look % 40)) { CHECK(tablet_frame(look / 40 & 1) > 0 && json_ok(frame) && !frame_has_no_number() && strstr(frame, "\"turn\":{\"phase\":")); }
    }
}
static double turn_until(TaPhase phase, double limit)
{
    double t = 0.0;
    while (turn.t.phase != phase && t < limit) { turn_fly(0.05 * turn_rate()->value); t += 0.05 * turn_rate()->value; }
    CHECK(turn.t.phase == phase);
    return t;
}
static void turn_targets(int all, double cargo, double fuel)
{
    char text[60];
    int i;
    for (i = 0; i < FP_STATIONS; ++i) { snprintf(text, sizeof(text), "seat %d %llu", i, (unsigned long long)(all ? fp_station_mask(i) : fp_first_seats(i == 3 ? 20 : 0))); web(0, text); }
    for (i = 0; i < FP_HOLDS; ++i) { snprintf(text, sizeof(text), "hold %d %.1f", i, cargo * fp_hold_max_kg[i] / (fp_hold_max_kg[0] + fp_hold_max_kg[1] + fp_hold_max_kg[2])); web(0, text); }
    snprintf(text, sizeof(text), "fp fuel %.0f", fuel); web(0, text);
}
/* A plan with numbers, as SimBrief sends it */
static void turn_plan(double block, int pax, double freight, double out)
{
    static int made = 1800000000;
    char path[900];
    FILE *f;
    snprintf(path, sizeof(path), "%s/www.simbrief.com_api_xml.fetcher.php_userid_777_json_1_client_a380x-xp12", temp_dir);
    CHECK((f = fopen(path, "wb")) != NULL);
    if (!f) return;
    fprintf(f, "{\"fetch\":{\"userid\":\"777\",\"status\":\"Success\"},\"params\":{\"units\":\"kgs\",\"time_generated\":\"%d\"},\"general\":{\"icao_airline\":\"TST\",\"flight_number\":\"1\"},"
        "\"origin\":{\"icao_code\":\"EGLL\",\"pos_lat\":\"51\",\"pos_long\":\"0\"},\"destination\":{\"icao_code\":\"OMDB\",\"pos_lat\":\"25\",\"pos_long\":\"55\"},\"times\":{\"sched_out\":\"%.0f\"},"
        "\"fuel\":{\"plan_ramp\":\"%.0f\",\"taxi\":\"800\"},\"weights\":{\"pax_count_actual\":\"%d\",\"bag_count_actual\":\"%d\",\"freight_added\":\"%.0f\",\"pax_weight\":\"84\",\"bag_weight\":\"20\"},"
        "\"navlog\":{\"fix\":[]}}", ++made, out, block, pax, pax, freight);
    fclose(f);
    web(0, "net i7 simbrief/777"); simbrief_frames(30);
    CHECK(a380x_simbrief_ofp() != NULL);
}
static void turn_stand(int bridges, int sam, int drawer)      /* parked, empty, 60 t in the tanks, nothing around it */
{
    float *tanks = dref("sim/flightmodel/weight/m_fuel")->floats;
    int i;
    web(0, "turn stop");
    turn_rate()->value = 1;
    page_ready();
    for (i = 0; i < 9; ++i) tanks[i] *= 0.4f;
    dref("sim/cockpit2/electrical/GPU_generator_on")->value = 0; dref("sim/cockpit2/switches/beacon_on")->value = 0; engines_run(0);
    turn_fly(60.0);
    stand_make(bridges, sam, drawer); turn_fly(12.0);
    CHECK(turn.t.phase == TA_OFF);
}
static int turn_alone(void)                                   /* only ground power is left at the aircraft */
{
    int s;
    for (s = 0; s < GS_PAGE_SERVICES; ++s) if (s != GS_GPU && fp_service_stage(&fp_services, s) != FP_SVC_AWAY) return 0;
    return jetway.j.stage == JET_AWAY && !stand.os.docked[0];
}
static int turn_doors_shut(void) { int i; for (i = 0; i < 20; ++i) if (efb_door_ratio(i) > 0.011f) return 0; return 1; }

static void test_turnaround(void)
{
    MockCommand *toggle = command("sim/ground_ops/jetway"), *dock, *undock;
    MockData *beacon = dref("sim/cockpit2/switches/beacon_on"), *replay = dref("sim/time/is_in_replay"), *paused = dref("sim/time/paused"), *lat = dref("sim/flightmodel/position/latitude");
    const char *const departure = "a380x/xp12/turnaround/departure", *const arrival = "a380x/xp12/turnaround/arrival", *const stop = "a380x/xp12/turnaround/stop";
    const unsigned long rejected = efb_actions_rejected;
    unsigned told;
    double kg, took, said;
    TaLoad numbers;
    int calls, i, people;
    mock_door_travel = 1;

    /* ---- X-Plane alone, a bridge at each lower door, ours at the upper deck; the targets of the pages; Real, at time acceleration 16, by the command */
    turn_stand(STAND_TWO_BRIDGES, 0, 1);
    web(0, "store CONFIG_BOARDING_RATE=REAL"); web(0, "store REFUEL_RATE_SETTING=0"); web(0, "fp paxkg 84"); web(0, "fp bagkg 20");
    CHECK(frame_has("\"turn\":{\"phase\":0,\"mode\":0,\"good\":0,\"text\":\"\",") && frame_has("\"rows\":[]") && frame_has("\"deny\":\"No numbers yet: "));
    press(departure);
    CHECK(turn.t.phase == TA_OFF && strstr(status_message, "No numbers yet"));
    turn_targets(1, 18000.0, 171000.0);
    CHECK(frame_has("\"plan\":0,\"flight\":\"\",\"num\":[171000,484,18000],\"cut\":0,\"deny\":\"\",\"at\":0,\"off\":\"\",\"ready\":\"\""));
    web(0, "slides arm"); web(0, "slide M1L 1"); web(0, "slide U1L 1");      /* armed slides are the crew's: our orders disarm those at the bridges as the button does */
    calls = toggle->calls;
    press(departure); turn_fly(0.2);
    CHECK(turn.t.phase == TA_WORK && toggle->calls == calls + 1 && turn_on(GS_GPU) && turn_on(GS_ACU) && !turn_on(GS_BAGS) && !slide_armed[0] && !slide_armed[10]);
    CHECK(turn.in.ways == 3); told = note_serial;
    turn_rate()->value = 16;
    turn_fly(120.0);
    CHECK(turn_on(GS_BAGS) && turn_on(GS_FUEL) && turn_on(GS_CATER) && turn_on(GS_WATER) && !turn_on(GS_STAIRS) && !turn_on(GS_ASU));
    CHECK(frame_has("[\"Jet bridges\",2,") && frame_has("\"mode\":0,\"good\":0,\"text\":\"The cabin is made ready, then the passengers board\""));
    turn_fly(300.0);
    CHECK(refuel_active && fp_cabin.boarding && fp_pax(fp_cabin.seat) == 0 && turn_kg(fp_cabin.hold) > 1000.0 && efb_door_ratio(17) == 1.0f && efb_door_ratio(10) == 1.0f && efb_door_ratio(0) == 0.0f);
    turn_fly(780.0);                                         /* X-Plane's bridges need 60 s of the clock: 16 minutes here */
    CHECK(fp_boarding_doors() == (1u | 2u | 16u | FP_NO_PAX) && fp_pax(fp_cabin.seat) == 0);
    door_set(6, 1.0f); turn_fly(160.0);                      /* M4L open: nobody boards there */
    CHECK(efb_door_ratio(6) == 1.0f && (fp_boarding_doors() & 31u) == (1u | 2u | 16u));
    took = 1360.0 + turn_until(TA_CLEAR, 5000.0);
    CHECK(fp_pax(fp_cabin.seat) == 484 && fabs(turn_kg(fp_cabin.hold) - 18000.0) < 1.0 && NEAR(fuel_on_board(), 171000.0, 60.0));
    took += turn_until(TA_ENDED, 1500.0);
    CHECK(turn.t.good && !strcmp(status_message, "Ready for pushback") && turn_alone() && turn_doors_shut() && turn_on(GS_GPU) && toggle->calls == calls + 2);
    CHECK(note_serial <= told + 8);                          /* few messages: the slides of the catering, fuel, the last line */
    CHECK(took > 2700.0 && took < 5400.0 && frame_has("\"phase\":4,\"mode\":0,\"good\":1,\"text\":\"Ready for pushback\",\"left\":-1,\"takes\":["));
    turn_rate()->value = 1;
    web(0, "fp pushsys 1"); web(0, "fp pushstate 0"); turn_fly(60.0);                      /* the tug is his own press */
    CHECK(fp_push.stage == 2 && turn.t.phase == TA_ENDED);
    web(0, "fp pushstate 3"); web(0, "fp pushsys 0"); turn_fly(40.0);
    dref("sim/cockpit2/gauges/indicators/ground_speed_kt")->value = 5; turn_fly(1.0);
    CHECK(turn.t.phase == TA_OFF && frame_has("\"turn\":{\"phase\":0,"));
    dref("sim/cockpit2/gauges/indicators/ground_speed_kt")->value = 0;

    /* ---- openSAM and a plan; both tablets at once; Fast; a pause and a replay in the middle */
    turn_stand(STAND_TWO_BRIDGES, 2, 1);
    dock = command("openSAM/dock_jwy"); undock = command("openSAM/undock_jwy");
    web(0, "store CONFIG_BOARDING_RATE=FAST"); web(0, "store REFUEL_RATE_SETTING=1");
    turn_plan(160040.0, 300, 9000.0, 1800003600.0);
    turn_targets(0, 5000.0, 20000.0);
    CHECK(frame_has("\"plan\":1,\"flight\":\"TST1 EGLL-OMDB\",\"num\":[160100,300,15000],\"cut\":0,\"deny\":\"\",\"at\":0,\"off\":\"09:00\",\"ready\":\"08:55\""));
    web(0, "turn plan 0"); CHECK(frame_has("\"plan\":0,\"flight\":\"TST1 EGLL-OMDB\",\"num\":[20000,20,5000]")); web(1, "turn plan 1");
    calls = dock->calls; i = toggle->calls;
    tablet_frame(0); turn_numbers(&numbers); said = turn_takes(TA_DEPARTURE, &numbers); CHECK(said > 300.0 && said < 900.0);
    web(0, "turn depart"); web(1, "turn depart"); turn_fly(0.1); web(1, "turn arrive");
    CHECK(turn.t.phase == TA_WORK && turn.t.mode == TA_DEPARTURE && strstr(status_message, "The departure is still running: stop it first"));
    CHECK(fp_pax(fp_cabin.want) == 300 && fabs(turn_kg(fp_cabin.hold_want) - 15000.0) < 1.0 && fuel_target_kg == 160100.0);
    turn_fly(110.0);
    CHECK(dock->calls == calls + 1 && toggle->calls == i && stand.os.docked[0] && stand.os.docked[1]);
    CHECK(turn.t.phase == TA_WORK && refuel_active);
    paused->value = 1; kg = fuel_on_board(); took = turn.t.spent[TA_CLEAN]; people = fp_pax(fp_cabin.seat); turn_fly(120.0);
    CHECK(turn.t.phase == TA_WORK && fuel_on_board() == kg && turn.t.spent[TA_CLEAN] == took && fp_pax(fp_cabin.seat) == people);
    paused->value = 0;
    replay->value = 1; dref("sim/flightmodel/failures/onground_any")->value = 0; engines_run(1); turn_fly(60.0);
    press(stop); web(0, "turn arrive");                      /* the replay shows another moment: Stop is taken, nothing begins */
    CHECK(turn.t.phase == TA_ENDED && strstr(status_message, "does not run during the replay") && fuel_on_board() == kg);
    replay->value = 0; dref("sim/flightmodel/failures/onground_any")->value = 1; engines_run(0); turn_fly(1.0);
    CHECK(!refuel_active && !fp_cabin.boarding && stand.os.docked[0]);
    web(1, "turn depart"); turn_until(TA_ENDED, 1500.0);
    CHECK(turn.t.good && dock->calls == calls + 1 && turn_alone() && turn_doors_shut() && fp_pax(fp_cabin.seat) == 300 && NEAR(fuel_on_board(), 160100.0, 60.0) && undock->calls >= 1);

    /* ---- the arrival: pressed while it taxies in, it says what it waits for */
    engines_run(1); beacon->value = 1; dref("sim/cockpit2/gauges/indicators/ground_speed_kt")->value = 8; dref("sim/flightmodel/controls/parkbrake")->value = 0; turn_fly(1.0);
    calls = dock->calls;
    press(arrival); turn_fly(1.0);
    CHECK(turn.t.phase == TA_WAIT && frame_has("\"phase\":1,\"mode\":1,\"good\":0,\"text\":\"Waiting until the aircraft stands\""));
    dref("sim/cockpit2/gauges/indicators/ground_speed_kt")->value = 0; turn_fly(1.0); CHECK(frame_has("Waiting for the engines"));
    engines_run(0); turn_fly(1.0); CHECK(frame_has("Waiting for the beacon"));
    beacon->value = 0; turn_fly(1.0); CHECK(frame_has("Waiting for the parking brake") && dock->calls == calls);
    dref("sim/flightmodel/controls/parkbrake")->value = 1; turn_fly(100.0);
    CHECK(turn.t.phase == TA_WORK && dock->calls == calls + 1 && turn_on(GS_GPU) && turn_on(GS_ACU) && turn_on(GS_BAGS) && !turn_on(GS_CATER) && !turn_on(GS_FUEL));
    turn_until(TA_ENDED, 1500.0);
    CHECK(turn.t.good && fp_pax(fp_cabin.seat) == 0 && turn_kg(fp_cabin.hold) == 0.0 && stand.os.docked[0] && turn_on(GS_GPU) && !turn_on(GS_BAGS) && NEAR(((MockData *)refs.payload)->value, 0.0, 0.1));
    CHECK(frame_has("Passengers and cargo are off"));
    turn_stand(STAND_TWO_BRIDGES, 2, 1);                      /* what the button says is what it takes: once more without the pauses */
    turn_plan(160040.0, 300, 9000.0, NAN); web(0, "turn depart"); took = turn_until(TA_ENDED, 1500.0); CHECK(turn.t.good && fabs(took - said) < 60.0);
    turn_numbers(&numbers); said = turn_takes(TA_ARRIVAL, &numbers); web(0, "turn arrive"); took = turn_until(TA_ENDED, 1500.0); CHECK(turn.t.good && fabs(took - said) < 60.0);
    calls = dock->calls - 1;
    /* and with everything that stands there already: the next departure, at once (Instant) */
    web(0, "store CONFIG_BOARDING_RATE=INSTANT"); web(0, "store REFUEL_RATE_SETTING=2");
    web(0, "turn depart"); turn_until(TA_ENDED, 400.0);
    CHECK(turn.t.good && dock->calls == calls + 1 && turn_alone());
    CHECK(turn_doors_shut() && fp_pax(fp_cabin.seat) == 300 && turn_kg(fp_cabin.hold) > 14999.0);

    /* ---- numbers that are too much: refused with one sentence, nothing moves */
    turn_stand(STAND_TWO_BRIDGES, 2, 1);
    turn_plan(300000.0, 484, 9000.0, NAN);
    CHECK(frame_has("\"deny\":\"The tanks take ") && frame_has("\"off\":\"\""));
    calls = dock->calls;
    web(0, "turn depart"); turn_fly(5.0); CHECK(turn.t.phase == TA_OFF && strstr(status_message, "The tanks take ") && dock->calls == calls && fuel_target_kg < 0.0);
    turn_plan(100000.0, 700, 90000.0, NAN);
    CHECK(frame_has("\"num\":[100000,484,51400],\"cut\":3"));      /* more than there is room for: what fits */
    a380x_simbrief_shutdown(); a380x_simbrief_init("");

    /* ---- no bridge here: stairs. Stop at any moment, and the reasons to end by itself */
    turn_stand(STAND_NO_BRIDGE, 1, 1);
    web(0, "store CONFIG_BOARDING_RATE=REAL"); web(0, "store REFUEL_RATE_SETTING=0");
    turn_targets(1, 20000.0, 170000.0);
    web(0, "turn depart"); turn_fly(5.0);
    CHECK(turn_on(GS_STAIRS) && turn_on(GS_GPU) && jetway.j.stage == JET_AWAY && turn.in.ways == 2);
    door_set(10, 1.0f); door_set(6, 1.0f);                   /* the stairs stand at M1L and M2L: nobody walks through U1L or M4L */
    turn_rate()->value = 4; turn_fly(600.0); CHECK(refuel_active && turn_kg(fp_cabin.hold) > 0.0);
    told = note_serial; web(1, "turn stop"); kg = fuel_on_board(); turn_fly(60.0);
    CHECK(turn.t.phase == TA_ENDED && note_serial == told + 1 && !refuel_active && !fp_cabin.boarding && fuel_on_board() == kg && turn_on(GS_STAIRS) && turn_on(GS_FUEL) && turn_on(GS_CATER));
    CHECK(frame_has("Turnaround stopped. What is outside stays there"));
    web(1, "turn depart"); turn_fly(20.0); CHECK(turn.t.phase == TA_WORK && refuel_active);
    told = note_serial; web(0, "emerops 1"); turn_fly(1.0);
    CHECK(turn.t.phase == TA_ENDED && !turn.t.good && strstr(turn.t.text, "EMERGENCY OPS is on") && !refuel_active && !fp_cabin.boarding && note_serial <= told + 2);
    web(0, "emerops 0"); turn_fly(1.0); web(0, "turn depart"); turn_fly(20.0); CHECK(turn.t.phase == TA_WORK);
    told = note_serial; beacon->value = 1; turn_fly(1.0); CHECK(turn.t.phase == TA_ENDED && strstr(turn.t.text, "the beacon is on") && note_serial == told + 1); beacon->value = 0;
    turn_fly(120.0); web(0, "turn depart"); turn_fly(200.0); CHECK(turn.t.phase == TA_WORK && turn_on(GS_STAIRS));      /* the beacon cleared the stand; it comes again */
    engines_run(1); turn_fly(1.0); CHECK(turn.t.phase == TA_ENDED && strstr(turn.t.text, "an engine runs")); engines_run(0);
    turn_fly(60.0); web(0, "turn depart"); turn_fly(100.0); CHECK(turn.t.phase == TA_WORK);
    lat->value += 5.0 / STAND_M; turn_fly(1.0); CHECK(turn.t.phase == TA_ENDED && strstr(turn.t.text, "the aircraft moves")); turn_fly(1.0); lat->value -= 5.0 / STAND_M;
    turn_fly(60.0); web(0, "turn depart"); turn_fly(100.0); CHECK(turn.t.phase == TA_WORK);
    powered = 0; turn_fly(30.0); CHECK(turn.t.phase == TA_WORK); powered = 1;               /* the staff outside does not need the tablet */
    a380x_efb_plane_loaded(); turn_fly(1.0);                                                /* another flight, or a situation that is loaded */
    CHECK(turn.t.phase == TA_OFF && turn.t.spent[TA_CLEAN] == 0.0 && frame_has("\"turn\":{\"phase\":0,") && !refuel_active && !fp_cabin.boarding);

    /* ---- services by hand: what the pilot sends away stays away; the stairs and the bridges do not stand at one door */
    turn_stand(STAND_TWO_BRIDGES, 1, 1);
    turn_targets(1, 20000.0, 170000.0); turn_rate()->value = 4;
    web(0, "turn depart"); turn_fly(200.0); CHECK(turn_on(GS_CATER) && turn.t.phase == TA_WORK);
    web(1, "fp svccater 0"); web(1, "fp svcfuel 0"); turn_fly(100.0);
    CHECK(!turn_on(GS_CATER) && !turn_on(GS_FUEL) && !refuel_active && turn.t.step[TA_CATER] == TA_HAND && turn.t.step[TA_FUEL] == TA_HAND && frame_has("[\"Catering\",3,"));
    turn_rate()->value = 16; turn_until(TA_ENDED, 6000.0);
    CHECK(!turn.t.good && strstr(status_message, "Not ready: fuel not at the planned numbers") && fp_pax(fp_cabin.seat) == 484 && jetway.j.stage == JET_THERE);
    web(0, "turn depart"); turn_until(TA_ENDED, 6000.0); CHECK(turn.t.good && NEAR(fuel_on_board(), 170000.0, 60.0) && turn_alone());

    /* ---- one bridge, at M1L: nobody walks through the other doors, however open they are. The loaders are there first: the cargo goes in, nobody else */
    turn_stand(STAND_ONE_BRIDGE, 1, -1);
    web(0, "store CONFIG_BOARDING_RATE=INSTANT"); web(0, "store REFUEL_RATE_SETTING=2");
    turn_targets(1, 20000.0, 90000.0); web(0, "fp svcbags 1"); turn_fly(100.0); CHECK(turn.in.ways == 1);
    door_set(2, 1.0f); door_set(6, 1.0f); door_set(10, 1.0f);
    web(0, "turn depart"); turn_fly(5.0); CHECK(turn.t.phase == TA_WORK && turn_kg(fp_cabin.hold) > 19999.0 && fp_pax(fp_cabin.seat) == 0);
    web(0, "store CONFIG_BOARDING_RATE=FAST"); turn_rate()->value = 4; turn_until(TA_CLEAR, 1500.0); CHECK(fp_pax(fp_cabin.seat) == 484);
    turn_until(TA_ENDED, 400.0); CHECK(turn.t.good && turn_doors_shut() && turn_alone());

    /* ---- X-Plane without airport data. The pilot has called a bridge and opened the door it stands at: he saw it, that door counts */
    turn_stand(STAND_NO_DATA, 0, -1);
    turn_targets(1, 20000.0, 90000.0); web(0, "jet call"); turn_fly(60.0); CHECK(jetway.j.stage == JET_CALLED);
    web(0, "turn depart"); turn_fly(20.0); CHECK(turn.t.phase == TA_WORK && !turn_on(GS_STAIRS) && !turn.in.access && frame_has("[\"Jet bridges\",1,"));
    door_set(0, 1.0f); door_set(6, 1.0f); turn_fly(20.0); CHECK((fp_boarding_doors() & 31u) == 1u);
    turn_until(TA_ENDED, 1500.0); CHECK(turn.t.good && fp_pax(fp_cabin.seat) == 484 && turn_doors_shut() && jetway.j.stage == JET_AWAY && !turn_on(GS_STAIRS));

    /* ---- nobody knows whether a bridge can come: the stairs come after a short wait */
    turn_stand(STAND_NO_DATA, 0, -1);
    web(0, "store CONFIG_BOARDING_RATE=INSTANT"); web(0, "store REFUEL_RATE_SETTING=2");
    turn_targets(1, 20000.0, 90000.0); calls = toggle->calls;
    web(0, "turn depart"); turn_until(TA_ENDED, 600.0); CHECK(turn.t.good && toggle->calls == calls && NEAR(fuel_on_board(), 90000.0, 60.0) && fp_pax(fp_cabin.seat) == 484);

    /* ---- ready at the plan's time */
    turn_stand(STAND_NO_BRIDGE, 1, 1);
    dref("sim/time/zulu_time_sec")->value = 30000.0;
    turn_plan(100000.0, 200, 9000.0, 1799971200.0 + 30000.0 + 1800.0); web(1, "turn at 1");
    web(0, "turn depart"); turn_fly(10.0); CHECK(turn.t.phase == TA_WAIT && frame_has("Parked. The work begins at 08:") && frame_has("\"at\":1") && !turn_on(GS_STAIRS));
    turn_rate()->value = 4; turn_until(TA_WORK, 1500.0); turn_until(TA_ENDED, 600.0);
    CHECK(turn.t.good && dref("sim/time/zulu_time_sec")->value > 31300.0 && dref("sim/time/zulu_time_sec")->value < 31700.0);
    web(1, "turn at 0"); a380x_simbrief_shutdown(); a380x_simbrief_init("");

    i = (int)efb_actions_rejected;
    CHECK((unsigned long)i == rejected);
    web(0, "turn"); web(0, "turn round"); web(0, "turn at"); web(0, "turn at 2"); web(0, "turn plan x"); web(0, "turn depart now");
    CHECK((int)efb_actions_rejected == i + 6);
    turn_stand(STAND_NO_DATA, 0, -1);
    web(0, "store CONFIG_BOARDING_RATE=REAL"); web(0, "store REFUEL_RATE_SETTING=0");
    turn_targets(0, 0.0, 150000.0); web(0, "seat 3 0");
    mock_door_travel = 0;
}
#endif
