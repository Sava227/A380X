/* SPDX-License-Identifier: GPL-3.0-or-later
 * A second pilot for the turnaround, by somebody else than its author. Behind him is the tablet's real code, but X-Plane's own bridges are really there or
 * not and nobody tells, the disk may be slow, and whatever he reads (sentences, numbers, times) is compared with what then happens.
 * Part of test_efb_adapter.c, after test_turnaround_tablet.h */
#ifndef TEST_TURNAROUND_PILOT_H
#define TEST_TURNAROUND_PILOT_H

enum { PILOT_TIMES = 20000 };
static struct {
    int there[2], out, calls;                    /* X-Plane's own bridges: at which door one can stand; they are out; presses of its toggle so far */
    double t, need[2];                           /* s of the clock since the last press; until one is at its door */
    double disk; int held;                       /* s until the airport's data are there; the worker thread has them already */
    double now, at[PILOT_TIMES]; float left[PILOT_TIMES]; int n;      /* what the page said about the time left, and when */
    double frame, bad;                           /* s of the clock: a frame; how long something on the page has not been true, without a break */
    unsigned seed; int ends[3];                  /* the random games, and how they ended: switched off, good, not good */
    char log[6000];                              /* .. what he did in this one, printed when a check fails */
} pilot;

static int pilot_bridge(int i) { return stand.sam ? stand.os.docked[i] != 0 : pilot.there[i] && pilot.out && pilot.t >= pilot.need[i]; }
static int pilot_stairs(void) { return fp_services.on[GS_STAIRS] && ground("in", GS_STAIRS) >= 1.0 && ground("out", GS_STAIRS) <= 0.0; }
/* The doors with a bridge or stairs, and those of them somebody can walk through; bits as fp_board_door */
static unsigned pilot_sees(void)
{
    const int stairs = pilot_stairs();
    return (stairs || pilot_bridge(0) ? 1u : 0u) | (stairs || pilot_bridge(1) ? 2u : 0u) | (upper("way") == 2.0 ? 16u : 0u);
}
static unsigned pilot_ways(void)
{
    const float *door = dref("sim/flightmodel2/misc/door_open_ratio")->floats;
    return pilot_sees() & ((door[0] > 0.99f ? 1u : 0u) | (door[2] > 0.99f ? 2u : 0u) | (door[10] > 0.99f ? 16u : 0u));
}
static int pilot_gone(void)                                   /* nothing stands at the aircraft but ground power and an air starter, every door is shut */
{
    int s;
    for (s = GS_STAIRS; s < GS_PAGE_SERVICES; ++s) if (s != GS_GPU && s != GS_ASU && ground("in", s) > 0.0 && ground("out", s) < 1.0) return 0;
    return !pilot_bridge(0) && !pilot_bridge(1) && upper("way") <= 0.0 && turn_doors_shut();
}
static int pilot_row(const char *title, TaRow *r)             /* the row of the list, by its title */
{
    int i;
    for (i = 0; turn.t.phase != TA_OFF && ta_row(&turn.t, &turn.in, i, r); ++i) if (!strcmp(r->title, title)) return 1;
    memset(r, 0, sizeof(*r));
    return 0;
}
/* Everything on the page is true. What lasts for less than half a second may be late: the bridges are looked at five times a second */
static void pilot_reads(void)
{
    static const char *const what[] = {"nobody can get in or out, though a door opens or is open there", "in instead of out", "bridges that nobody has called", "bridges, and it is the stairs",
        "they board, and in truth they leave", "they leave, and nobody is on board", "more people of those planned", "more kg of those planned", "the number on board", "nobody is on board",
        "somebody is on board", "a door without a bridge or stairs", "an engine runs, or the beacon is on", "stopped, and it goes on", "nothing stands there", "nothing is coming",
        "that is about our own bridge to the upper deck, or somebody does look", "it is still there"};
    const char *const text = turn.t.text;
    const unsigned here = pilot_sees();
    const int pax = fp_pax(fp_cabin.seat), bridges = fp_services.on[GS_JETWAY] || jetway.j.stage != JET_AWAY, stairs = fp_services.on[GS_STAIRS];
    const int opens = ((here & 1u) && efb_door_target(0)) || ((here & 2u) && efb_door_target(2)) || ((here & 16u) && efb_door_target(10));
    unsigned bad = 0;
    int i, a, b;
    double x, y;
    TaRow r;
    if (turn.t.phase == TA_OFF || turn.t.phase == TA_WAIT) { pilot.bad = 0; return; }
    turn_look(0.0);
    if (turn.t.phase == TA_ENDED) ta_after(&turn.t, &turn.in);      /* as when a tablet shows the page */
    if (turn.t.phase == TA_OFF) { pilot.bad = 0; return; }
    if (turn.t.phase != TA_ENDED) {
        if (strstr(text, "Nobody can get") && opens) bad |= 1u << 0;
        if (strstr(text, "get in") && turn.t.mode == TA_ARRIVAL) bad |= 1u << 1;
        if (strstr(text, "The jet bridges are") && !bridges) bad |= 1u << 2;
        if (strstr(text, "The jet bridges are") && stairs) bad |= 1u << 3;
        if (strstr(text, "passengers board") && !strstr(text, "then") && pax > fp_pax(fp_cabin.want)) bad |= 1u << 4;
        if (strstr(text, "passengers leave") && !pax) bad |= 1u << 5;
    }
    for (i = 0; ta_row(&turn.t, &turn.in, i, &r); ++i) {
        const int s = !strcmp(r.title, "Ground power") ? GS_GPU : !strcmp(r.title, "Air conditioning") ? GS_ACU : !strcmp(r.title, "Catering") ? GS_CATER : !strcmp(r.title, "Fuel") ? GS_FUEL :
                      !strncmp(r.title, "Water", 5) ? GS_WATER : !strncmp(r.title, "Cargo", 5) ? GS_BAGS : 0;
        const int moves = s == GS_FUEL ? refuel_active : s == GS_BAGS ? fp_cabin.boarding && turn.in.cargo_move : !strcmp(r.title, "Passengers") ? fp_cabin.boarding && turn.in.pax_move :
                          s == GS_GPU || s == GS_ACU ? fp_services.on[s] : (strstr(r.title, "ridges") || !strcmp(r.title, "Stairs")) && (stairs || ta_near(&turn.in, GS_JETWAY));
        if (sscanf(r.note, "%d of %d on board", &a, &b) == 2 && a > b) bad |= 1u << 6;
        if (sscanf(r.note, "%lf kg of %lf kg", &x, &y) == 2 && x > y + 100.0) bad |= 1u << 7;
        if (!strcmp(r.title, "Passengers") && isdigit((unsigned char)r.note[0]) && strstr(r.note, "on board") && atoi(r.note) != pax) bad |= 1u << 8;
        if (strstr(r.note, "passengers are on board") && !pax) bad |= 1u << 9;
        if (strstr(r.note, "all have left") && pax) bad |= 1u << 10;
        if ((strstr(r.note, "at M1L") && !(here & 1u)) || (!strncmp(r.note, "at ", 3) && strstr(r.note, "M2L") && !(here & 2u)) || (!strncmp(r.note, "at ", 3) && strstr(r.note, "U1L") && upper("way") < 1.9)) bad |= 1u << 11;
        if (strstr(r.note, "beacon are off") && (!engines_off() || dref("sim/cockpit2/switches/beacon_on")->value)) bad |= 1u << 12;
        if (strstr(r.note, "stopped") && moves) bad |= 1u << 13;
        if (s && (!strcmp(r.note, "connected") || strstr(r.note, "stays until") || strstr(r.note, "at M2R")) && (!fp_services.on[s] || ground("in", s) < 1.0)) bad |= 1u << 14;
        if (s && !strcmp(r.note, "on the way") && (!fp_services.on[s] || (ground("in", s) >= 1.0 && ground("out", s) <= 0.0))) bad |= 1u << 15;      /* or it turns round */
        if (strstr(r.note, "upper deck") || strstr(r.note, "look before")) bad |= 1u << 16;
        if (!strcmp(r.note, "gone") && (s ? ground("in", s) > 0.0 && ground("out", s) < 1.0 : here || stairs)) bad |= 1u << 17;
    }
    if (!bad) { pilot.bad = 0.0; return; }
    if (pilot.bad <= 0.45 && pilot.bad + pilot.frame > 0.45) for (i = 0; i < 18; ++i) if (bad >> i & 1u) { CHECK(!"the page says what is not true"); fprintf(stderr, "  \"%s\": %s\n", text, what[i]); }
    pilot.bad += pilot.frame;
}
static void pilot_go(double seconds)                          /* of the simulator */
{
    const double rate = turn_rate()->value, dt = pilot.frame * rate;
    double t;
    int done, i;
    for (t = 0.0; t < seconds - 1e-9; t += dt) {
        const int ran = turn.t.phase == TA_WORK || turn.t.phase == TA_CLEAR, before = fp_pax(fp_cabin.seat), calls = command("sim/ground_ops/jetway")->calls;
        unsigned ways;
        dref("sim/flightmodel/weight/m_fuel_total")->value = fuel_on_board();
        dref("sim/time/total_flight_time_sec")->value += dt; dref("sim/time/zulu_time_sec")->value += dt; pilot.now += dt;
        if (!dref("sim/time/paused")->value) { mock_doors(dt); pilot.t += pilot.frame; }
        if ((calls - pilot.calls) & 1) { pilot.out = !pilot.out; pilot.t = 0.0; }
        pilot.calls = calls;
        for (i = 0; i < 2; ++i) if (jetway.in.rows > 0 && jetway.in.reach[i]) pilot.need[i] = jetway.in.need[i] - 0.5;      /* whether that is right is the jet bridges' matter */
        for (done = 0; pilot.disk > 0.0 && jetway_busy() && !pilot.held && !done; ) { pthread_mutex_lock(&jetway_lock); done = jetway.done; pthread_mutex_unlock(&jetway_lock); if (!done) usleep(200); }
        if (done) { pilot.held = 1; jetway.done = 0; }
        if (pilot.held && (pilot.disk -= dt) <= 0.0) { pilot.held = 0; jetway.done = 1; }
        if (!pilot.held) stand_step(dt);
        ways = pilot_ways();
        a380x_efb_update((float)pilot.frame);
        ways |= pilot_ways();                                 /* one may come or go in this very frame */
        if (ran && fp_pax(fp_cabin.seat) != before) CHECK(ways && !(fp_boarding_doors() & 31u & ~ways));
        if (ran && turn.t.phase == TA_ENDED && turn.t.good) CHECK(turn.t.mode == TA_ARRIVAL ? !fp_pax(fp_cabin.seat) && turn_kg(fp_cabin.hold) <= 0.0 : pilot_gone() && (strstr(turn.t.text, "not loaded") || (fp_cabin_done(&fp_cabin) && (fuel_target_kg < 0.0 || NEAR(fuel_on_board(), fuel_target_kg, 60.0)))));
        pilot_reads();
        if (turn_running() && pilot.n < PILOT_TIMES && (!pilot.n || pilot.now - pilot.at[pilot.n - 1] >= 1.0)) { pilot.at[pilot.n] = pilot.now; pilot.left[pilot.n++] = (float)ta_left(&turn.t, &turn.in); }
    }
}
static double pilot_until(TaPhase phase, double limit)
{
    const double from = pilot.now;
    while (turn.t.phase != phase && pilot.now - from < limit) pilot_go(pilot.frame * turn_rate()->value);
    CHECK(turn.t.phase == phase);
    return pilot.now - from;
}
/* Nobody disturbed it: every time the page has shown since the press was right, but for a minute and a tenth, near the end 25 s (and with the time
 * acceleration what a bridge needs more: nobody knows whether it hurries). The worst of them, 0 = all right */
static double pilot_times(void)
{
    const double end = pilot.now;
    double worst = 0.0;
    int i, at = 0;
    for (i = 0; i < pilot.n; ++i) {
        const double rest = end - pilot.at[i], off = fabs(rest - pilot.left[i]) - (rest > 120.0 ? 60.0 + 0.1 * rest : 25.0) - 50.0 * (turn_rate()->value - 1.0);
        if (pilot.left[i] >= 0.0f && off > worst) { worst = off; at = i; }
    }
    if (worst > 0.0) fprintf(stderr, "  %.0f s after the press the page said %.0f s, it was %.0f s\n", pilot.at[at] - pilot.at[0], pilot.left[at], end - pilot.at[at]);
    return worst;
}
static void pilot_press(const char *action) { pilot.n = 0; web(0, action); }
static void pilot_speed(const char *speed)
{
    char text[60];
    snprintf(text, sizeof(text), "store CONFIG_BOARDING_RATE=%s", speed); web(0, text);
    snprintf(text, sizeof(text), "store REFUEL_RATE_SETTING=%d", !strcmp(speed, "REAL") ? 0 : !strcmp(speed, "FAST") ? 1 : 2); web(0, text);
}
/* What FlyByWire's Payload page sends when it takes a plan over: each station its share of the seats, any of them; the cargo as the holds are large */
static void pilot_page(int pax, double cargo, unsigned seed)
{
    int k, left = pax, take[FP_STATIONS];
    for (k = FP_STATIONS - 1; k >= 0; --k) { take[k] = k ? pax * fp_station_seats[k] / 484 : left; if (take[k] > fp_station_seats[k]) take[k] = fp_station_seats[k]; left -= take[k]; }
    for (k = FP_STATIONS - 1; left > 0; k = k ? k - 1 : FP_STATIONS - 1) if (take[k] < fp_station_seats[k]) { ++take[k]; --left; }
    for (k = 0; k < FP_STATIONS; ++k) {
        uint64_t seats = fp_station_mask(k);
        char text[80];
        while (fp_bits(seats) > take[k]) { seed = seed * 1664525u + 1013904223u; seats &= ~fp_seat_bit((int)((seed >> 16) % (unsigned)fp_station_seats[k])); }
        snprintf(text, sizeof(text), "seat %d %llu", k, (unsigned long long)seats); web(0, text);
    }
    for (k = 0; k < FP_HOLDS; ++k) { char text[60]; snprintf(text, sizeof(text), "hold %d %.0f", k, floor(cargo * fp_hold_max_kg[k] / (fp_hold_max_kg[0] + fp_hold_max_kg[1] + fp_hold_max_kg[2]) + 0.5)); web(0, text); }
}
/* A new day at another stand: nothing around the aircraft, nobody on board, no plan, everything as the crew leaves it */
static void pilot_day(int bridges, int sam, int drawer, double fuel, const char *speed)
{
    float *tanks = dref("sim/flightmodel/weight/m_fuel")->floats;
    const double kg = fuel_on_board();
    int i;
    web(0, "turn stop"); web(0, "turn plan 1"); web(0, "turn at 0"); web(0, "slides disarm");
    a380x_simbrief_shutdown(); a380x_simbrief_init("");
    turn_rate()->value = 1; dref("sim/time/is_in_replay")->value = 0;
    page_ready();
    for (i = 0; i < 9 && kg > 0.0; ++i) tanks[i] *= (float)(fuel / fuel_on_board());
    dref("sim/cockpit2/electrical/GPU_generator_on")->value = 0; dref("sim/cockpit2/switches/beacon_on")->value = 0; engines_run(0);
    for (i = 0; i < 2; ++i) pilot.there[i] = bridges > i || bridges == STAND_NO_DATA;
    pilot.need[0] = 48.0; pilot.need[1] = 56.0; pilot.out = 0; pilot.t = 1e6; pilot.calls = command("sim/ground_ops/jetway")->calls; pilot.disk = 0.0; pilot.held = 0;
    pilot_go(60.0);
    stand_make(bridges, sam, drawer);
    pilot_speed("INSTANT"); web(0, "fp paxkg 84"); web(0, "fp bagkg 20"); pilot_page(0, 0.0, 1u); web(0, "fp board 1");
    pilot_speed(speed);
    pilot_go(17.0);                                          /* by now openSAM knows whether there is a bridge */
    CHECK(turn.t.phase == TA_OFF && fp_pax(fp_cabin.seat) == 0);
}
static void pilot_on_board(int pax, double cargo, unsigned seed)      /* they sit in the page's seats */
{
    char was[24];
    snprintf(was, sizeof(was), "%s", a380x_efb_setting("CONFIG_BOARDING_RATE", "REAL"));
    web(0, "store CONFIG_BOARDING_RATE=INSTANT"); pilot_page(pax, cargo, seed); web(0, "fp board 1"); pilot_go(0.2);
    { char text[60]; snprintf(text, sizeof(text), "store CONFIG_BOARDING_RATE=%s", was); web(0, text); }
    CHECK(fp_pax(fp_cabin.seat) == pax && fabs(turn_kg(fp_cabin.hold) - cargo) < 2.0);
}
static int pilot_moved(const uint64_t *was, int *left)        /* who is on board now and was not; left: who has gone */
{
    int i, came = 0;
    for (*left = i = 0; i < FP_STATIONS; ++i) { came += fp_bits(fp_cabin.seat[i] & ~was[i]); *left += fp_bits(was[i] & ~fp_cabin.seat[i]); }
    return came;
}

/* One bridge at M1L, and nobody tells when it is there. He opens M2L, where none comes, and M1L while it is still on its way */
static void pilot_opens_doors(void)
{
    int k;
    for (k = 0; k < 2; ++k) {
        pilot_day(STAND_ONE_BRIDGE, 0, -1, 60000.0, "FAST");
        if (k) pilot_on_board(484, 18000.0, 3u); else { pilot_page(484, 18000.0, 3u); web(0, "fp fuel 90000"); }
        pilot_press(k ? "turn arrive" : "turn depart"); pilot_go(12.0); CHECK(pilot.out);
        door_set(2, 1.0f); pilot_go(8.0); door_set(0, 1.0f);
        pilot_until(TA_ENDED, 3000.0); CHECK(turn.t.good && fp_pax(fp_cabin.seat) == (k ? 0 : 484));
    }
    /* no airport data, and he opens the door while the bridge that he called is still on its way: nobody walks before it has had its time */
    pilot_day(STAND_NO_DATA, 0, -1, 60000.0, "INSTANT");
    pilot_page(100, 3000.0, 3u); web(0, "jet call"); pilot_go(9.0); door_set(0, 1.0f); web(0, "turn depart"); pilot_until(TA_ENDED, 3000.0); CHECK(turn.t.good && fp_pax(fp_cabin.seat) == 100);
    /* .. he sees it, he opens its door. That one counts, and M4L does not */
    pilot_day(STAND_NO_DATA, 0, -1, 60000.0, "FAST");
    pilot_page(100, 3000.0, 3u); web(0, "jet call"); pilot_go(62.0); web(0, "turn depart"); pilot_go(5.0); CHECK(turn.t.phase == TA_WORK && !fp_services.on[GS_STAIRS]);
    door_set(0, 1.0f); door_set(6, 1.0f); pilot_until(TA_ENDED, 3000.0); CHECK(turn.t.good && fp_pax(fp_cabin.seat) == 100);
}
/* A new flight, and the press in its first seconds: the airport's data are not there yet, those of the last airport know no bridge here */
static void pilot_is_quick(void)
{
    pilot_day(STAND_NO_BRIDGE, 0, 1, 60000.0, "FAST");
    stand_make(STAND_TWO_BRIDGES, 0, 1); pilot.there[0] = pilot.there[1] = 1; a380x_efb_plane_loaded(); pilot.disk = 25.0;
    pilot_page(300, 9000.0, 4u); web(0, "fp fuel 90000"); pilot_press("turn depart"); pilot_go(22.0);
    CHECK(turn.t.phase == TA_WORK && !fp_services.on[GS_STAIRS] && !pilot.out && strstr(turn.t.text, "Looking for"));
    pilot_go(15.0); CHECK(pilot.out && !fp_services.on[GS_STAIRS]);
    pilot_until(TA_ENDED, 3000.0); CHECK(turn.t.good && fp_pax(fp_cabin.seat) == 300);
    /* .. and a disk that never answers: the stairs, after a minute */
    pilot_day(STAND_NO_BRIDGE, 0, 1, 60000.0, "INSTANT");
    a380x_efb_plane_loaded(); pilot.disk = 1000.0;
    pilot_page(300, 9000.0, 4u); pilot_press("turn depart"); pilot_go(70.0); CHECK(fp_services.on[GS_STAIRS]);
    pilot_until(TA_ENDED, 400.0); CHECK(turn.t.good); pilot.disk = 0.0; pilot_go(1.0);
}
/* The plan has a few more or fewer than are on board: only the difference moves, everybody else keeps his seat */
static void pilot_loads_a_later_plan(void)
{
    uint64_t was[FP_STATIONS];
    int left, came;
    pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "FAST");
    pilot_on_board(412, 17240.0, 5u); memcpy(was, fp_cabin.seat, sizeof(was));
    turn_plan(60000.0, 415, 9100.0, NAN);
    pilot_press("turn depart"); pilot_go(1.0); CHECK(turn.in.pax_move == 3 && turn.in.cargo_move <= 5); pilot_until(TA_ENDED, 3000.0);
    came = pilot_moved(was, &left); CHECK(turn.t.good && came == 3 && left == 0 && fabs(turn_kg(fp_cabin.hold) - 17400.0) < 1.0);
    memcpy(was, fp_cabin.seat, sizeof(was)); turn_plan(60000.0, 400, 9000.0, NAN);
    pilot_press("turn depart"); pilot_until(TA_ENDED, 3000.0);
    came = pilot_moved(was, &left); CHECK(turn.t.good && came == 0 && left == 15 && fabs(turn_kg(fp_cabin.hold) - 17000.0) < 1.0);
    memcpy(was, fp_cabin.seat, sizeof(was)); pilot_page(400, 17000.0, 6u);      /* the page takes the plan over and picks other seats for the same people */
    pilot_press("turn depart"); CHECK(pilot_until(TA_ENDED, 3000.0) < 30.0);
    came = pilot_moved(was, &left); CHECK(turn.t.good && !came && !left && fp_pax(fp_cabin.seat) == 400);
    /* nobody is on board, and the page has chosen the seats and holds for the plan: those */
    pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "FAST"); turn_plan(60000.0, 300, 9000.0, NAN); pilot_page(300, 15000.0, 9u); web(0, "hold 0 9000"); web(0, "hold 1 6000"); web(0, "hold 2 0");
    memcpy(was, fp_cabin.want, sizeof(was)); pilot_press("turn depart"); pilot_go(1.0);
    CHECK(turn.t.phase == TA_WORK && !memcmp(was, fp_cabin.want, sizeof(was)) && fp_cabin.hold_want[0] == 9000.0 && fp_cabin.hold_want[2] == 0.0);
}
/* The next flight's load is set on the Payload page before or during the arrival (that page takes a new plan over by itself): it waits for its turn */
static void pilot_plans_ahead(void)
{
    int k;
    pilot_day(STAND_NO_BRIDGE, 1, 1, 60000.0, "INSTANT");
    for (k = 0; k < 2; ++k) {                                /* before: only other people, or only other cargo */
        pilot_on_board(484, 18000.0, 6u); pilot_page(k ? 484 : 404, k ? 17000.0 : 18000.0, 6u);
        pilot_press("turn arrive"); pilot_until(TA_ENDED, 900.0); CHECK(turn.t.good && fp_pax(fp_cabin.seat) == 0);
        pilot_go(1.0); CHECK(fp_pax(fp_cabin.want) == (k ? 484 : 404) && fabs(turn_kg(fp_cabin.hold_want) - (k ? 17000.0 : 18000.0)) < 3.0);
    }
    for (k = 0; k < 3; ++k) {
        pilot_day(k == 2 ? STAND_NO_BRIDGE : STAND_TWO_BRIDGES, 1, 1, 60000.0, "FAST"); pilot_on_board(484, 18000.0, 6u);
        if (k == 1) pilot_page(404, 17000.0, 7u);
        pilot_press("turn arrive"); pilot_go(k == 2 ? 26.5 : 10.0);
        if (k != 1) { pilot_page(404, 17000.0, 7u); pilot_go(0.2); CHECK(strstr(status_message, "kept until the arrival is over")); }
        if (k == 1) { pilot_go(70.0); web(1, "turn stop"); pilot_go(5.0); CHECK(fp_pax(fp_cabin.want) == 404 && fp_pax(fp_cabin.seat) > 0); pilot_press("turn arrive"); }
        pilot_go(1.0); CHECK(frame_has("\"num\":[null,404,17000]") || frame_has("\"num\":[null,404,17001]") || frame_has("\"num\":[null,404,16999]"));
        pilot_until(TA_ENDED, 3000.0); CHECK(turn.t.good && fp_pax(fp_cabin.seat) == 0 && turn_kg(fp_cabin.hold) == 0.0);
        pilot_go(1.0); CHECK(fp_pax(fp_cabin.want) == 404 && fabs(turn_kg(fp_cabin.hold_want) - 17000.0) < 3.0 && !fp_cabin.boarding && fp_pax(fp_cabin.seat) == 0);
        pilot_press("turn depart"); pilot_until(TA_ENDED, 3000.0); CHECK(turn.t.good && fp_pax(fp_cabin.seat) == 404);
    }
}
/* Other targets during the work: the page says whose numbers they are, and they stay after Stop and Departure */
static void pilot_changes_his_mind(void)
{
    int k;
    pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "FAST"); turn_plan(100000.0, 412, 9000.0, NAN);
    pilot_press("turn depart"); pilot_go(20.0); web(0, "seat 3 0"); pilot_go(0.6); pilot_page(412, 17240.0, 8u); pilot_go(1.0);      /* the page takes the same plan over, piece by piece */
    CHECK(frame_has("\"plan\":1,") && frame_has("\"num\":[100000,412,17240]"));
    web(1, "turn plan 0"); pilot_go(1.5); CHECK(frame_has("\"plan\":1,")); web(1, "turn plan 1");      /* too late for this departure: it says what it works with */
    pilot_go(40.0); web(1, "fp fuel 130000"); pilot_go(1.0);
    CHECK(frame_has("\"plan\":0,") && frame_has("\"num\":[130000,412,17240]"));
    pilot_go(260.0); CHECK(NEAR(fuel_on_board(), 130000.0, 60.0));
    web(0, "turn stop"); pilot_go(2.0); CHECK(frame_has("\"num\":[130000,412,17240]")); pilot_press("turn depart"); pilot_until(TA_ENDED, 3000.0);
    CHECK(turn.t.good && NEAR(fuel_on_board(), 130000.0, 60.0) && fp_pax(fp_cabin.seat) == 412);
    pilot_go(1.0); CHECK(frame_has("\"num\":[130000,412,17240]")); turn_plan(110000.0, 380, 9000.0, NAN); pilot_go(1.0);      /* the next plan counts again */
    CHECK(frame_has("\"plan\":1,") && frame_has("\"num\":[110000,380,16600]"));
    /* another plan, taken over on the pages: that plan's numbers */
    pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "FAST"); turn_plan(100000.0, 412, 9000.0, NAN);
    pilot_press("turn depart"); pilot_go(20.0); turn_plan(90000.0, 300, 9000.0, NAN); pilot_page(300, 15000.0, 8u); web(0, "fp fuel 90000"); pilot_go(1.0);
    CHECK(frame_has("\"plan\":1,") && frame_has("\"num\":[90000,300,15000]"));
    pilot_until(TA_ENDED, 3000.0); CHECK(turn.t.good && NEAR(fuel_on_board(), 90000.0, 60.0) && fp_pax(fp_cabin.seat) == 300);
    /* the same flight planned once more, and nobody opens those pages: "SimBrief plan" is that one all the same, before, while and after they board */
    for (k = 0; k < 3; ++k) {
        pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "FAST"); turn_plan(100000.0, 412, 9000.0, NAN);
        pilot_press("turn depart"); if (k == 2) pilot_until(TA_CLEAR, 3000.0); else pilot_go(k ? 360.0 : 100.0);
        CHECK(k == 2 || (fp_pax(fp_cabin.seat) > 0) == k); turn_plan(110000.0, 420, 9000.0, NAN); pilot_go(2.0);
        CHECK(frame_has("\"plan\":1,") && frame_has("\"num\":[110000,420,17400]"));
        pilot_until(TA_ENDED, 3000.0); CHECK(turn.t.good && !strcmp(turn.t.text, "Ready for pushback") && NEAR(fuel_on_board(), 110000.0, 60.0) && fp_pax(fp_cabin.seat) == 420);
    }
    /* a plan without fuel: what the Fuel page says */
    pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "FAST"); turn_plan(0.0, 200, 9000.0, NAN); web(0, "fp fuel 80000"); pilot_go(0.5); CHECK(frame_has("\"num\":[80000,200,13000]"));
    pilot_press("turn depart"); pilot_until(TA_ENDED, 3000.0); CHECK(turn.t.good && NEAR(fuel_on_board(), 80000.0, 60.0) && fp_pax(fp_cabin.seat) == 200);
    /* more fuel while everybody leaves: the truck comes back. Not when he has begun to start: then it says so */
    for (k = 0; k < 2; ++k) {
        pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "INSTANT"); pilot_page(200, 9000.0, 9u); web(0, "fp fuel 90000");
        pilot_press("turn depart"); pilot_until(TA_CLEAR, 900.0); if (k) { dref("sim/cockpit2/switches/beacon_on")->value = 1; pilot_go(1.0); } web(0, "fp fuel 95000");
        pilot_until(TA_ENDED, 900.0); CHECK(turn.t.good && !strcmp(turn.t.text, k ? "Ready for pushback. Your last targets are not loaded" : "Ready for pushback"));
        CHECK(NEAR(fuel_on_board(), k ? 90000.0 : 95000.0, 60.0));
    }
    /* a plan is loaded, but he wants his own targets and has none: nobody tells him to load a plan */
    pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "FAST"); turn_plan(100000.0, 412, 9000.0, NAN); web(0, "turn plan 0"); pilot_go(0.5);
    CHECK(frame_has("\"plan\":0,") && frame_has("\"deny\":\"No targets yet: ") && !frame_has("load a SimBrief plan"));
    /* more than the aircraft can take: it is not loaded, and it says why */
    pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "FAST"); turn_plan(100000.0, 412, 9000.0, NAN);
    pilot_press("turn depart"); pilot_go(100.0); CHECK(refuel_active); web(0, "fp fuel 250000"); pilot_go(1.5);
    CHECK(turn.t.phase == TA_ENDED && !turn.t.good && strstr(status_message, "Too heavy") && !refuel_active && fuel_on_board() < 100000.0 && frame_has("\"deny\":\"Too heavy"));
    pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "FAST"); turn_plan(100000.0, 412, 9000.0, NAN);
    pilot_press("turn depart"); pilot_go(100.0); CHECK(refuel_active); turn_plan(250000.0, 412, 9000.0, NAN); pilot_go(1.0);
    CHECK(turn.t.phase == TA_ENDED && !turn.t.good && strstr(status_message, "Too heavy") && !refuel_active && fuel_target_kg == 100000.0);
}
/* Nobody cleans between the passengers: Stop, boarding by hand, Departure only clears the stand; boarding by hand in the middle of the cleaning ends it */
static void pilot_boards_by_hand(void)
{
    TaRow r;
    pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "FAST"); turn_plan(60000.0, 412, 9000.0, NAN);
    pilot_press("turn depart"); pilot_go(120.0); web(0, "turn stop"); pilot_go(2.0); web(0, "fp board 1"); pilot_go(400.0); CHECK(fp_pax(fp_cabin.seat) == 412);
    pilot_press("turn depart"); CHECK(pilot_until(TA_ENDED, 3000.0) < 150.0 && turn.t.good && pilot_times() == 0.0);
    pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "FAST"); turn_plan(60000.0, 412, 9000.0, NAN);
    pilot_press("turn depart"); pilot_go(120.0); web(0, "fp board 0"); pilot_go(1.0); web(0, "fp board 1"); pilot_go(20.0);
    CHECK(fp_pax(fp_cabin.seat) > 20 && pilot_row("Cabin cleaning", &r) && r.state == TA_NONE && pilot_row("Catering", &r) && r.state == TA_RUNS);
    pilot_until(TA_ENDED, 3000.0); CHECK(turn.t.good && fp_pax(fp_cabin.seat) == 412);
}
/* openSAM promises a bridge and nothing comes; he presses again when it works, and gets his bridge */
static void pilot_tries_again(void)
{
    XPLMCommandRef dock;
    pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "FAST"); pilot_page(200, 9000.0, 9u); dock = XPLMFindCommand("openSAM/dock_jwy");
    XPLMUnregisterCommandHandler(dock, stand_order, 1, &stand);
    pilot_press("turn depart"); pilot_until(TA_ENDED, 300.0); CHECK(!turn.t.good && strstr(turn.t.text, "no jet bridge comes") && !fp_services.on[GS_STAIRS]);
    XPLMRegisterCommandHandler(dock, stand_order, 1, &stand);
    pilot_press("turn depart"); pilot_go(60.0); CHECK(turn.t.phase == TA_WORK && stand.os.docks == 1);
    pilot_until(TA_ENDED, 3000.0); CHECK(turn.t.good && fp_pax(fp_cabin.seat) == 200);
}
/* Bridges that never arrive, or never leave: no time that nobody can know, an end with a sentence, and no word of a door that is not there */
static void pilot_waits_for_nothing(void)
{
    unsigned told;
    pilot_day(STAND_TWO_BRIDGES, 1, -1, 60000.0, "FAST"); pilot_page(200, 9000.0, 9u); stand.os.time[0] = stand.os.time[1] = 1e9;
    pilot_press("turn depart"); pilot_go(130.0); CHECK(turn.t.phase == TA_WORK && ta_left(&turn.t, &turn.in) < 0.0 && fp_services.on[GS_BAGS] && fp_services.on[GS_CATER]);
    told = note_serial; CHECK(pilot_until(TA_ENDED, 900.0) < 600.0 && !turn.t.good && note_serial > told && fp_pax(fp_cabin.seat) == 0);
    pilot_day(STAND_TWO_BRIDGES, 1, -1, 60000.0, "INSTANT"); pilot_page(200, 9000.0, 9u); stand.os.deaf = 1;
    pilot_press("turn depart"); pilot_until(TA_CLEAR, 900.0); pilot_go(100.0); CHECK(turn.t.phase == TA_CLEAR && ta_left(&turn.t, &turn.in) < 0.0);
    pilot_until(TA_ENDED, 400.0); CHECK(!turn.t.good && strstr(turn.t.text, "jet bridges")); stand.os.deaf = 0;
}
/* It rolls before the stand is clear: one sentence. Ready for pushback, and then a truck is called again: it is not ready any more */
static void pilot_does_not_wait(void)
{
    unsigned told;
    pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "INSTANT"); pilot_page(200, 9000.0, 9u);
    pilot_press("turn depart"); pilot_until(TA_CLEAR, 900.0); pilot_go(1.0); told = note_serial;
    dref("sim/cockpit2/gauges/indicators/ground_speed_kt")->value = 5; pilot_go(0.2); CHECK(note_serial > told && strstr(status_message, "moves"));
    dref("sim/cockpit2/gauges/indicators/ground_speed_kt")->value = 0; pilot_go(1.0);
    pilot_day(STAND_NO_BRIDGE, 1, 1, 60000.0, "INSTANT"); pilot_page(200, 9000.0, 9u);
    pilot_press("turn depart"); pilot_until(TA_ENDED, 900.0); CHECK(turn.t.good && frame_has("\"turn\":{\"phase\":4,"));
    CHECK(frame_has("[\"Bridges or stairs\",2,-1,-1,\"gone\"],[\"Ground power\",2,-1,-1,\"stays until the tug comes\"],[\"Air conditioning\",2,-1,-1,\"gone\"]"));
    pilot_go(20.0); CHECK(frame_has("\"turn\":{\"phase\":4,")); web(0, "fp svccater 1"); pilot_go(1.0); CHECK(frame_has("\"turn\":{\"phase\":0,"));
}
/* His press falls into the moment of our order: the truck goes away before anybody has seen it, and it ends all the same. And what he calls back while
 * everybody leaves is on the way, not gone */
static void pilot_is_in_between(void)
{
    TaRow r;
    pilot_day(STAND_NO_BRIDGE, 1, 1, 60000.0, "FAST"); pilot_page(200, 9000.0, 9u); pilot_press("turn depart");
    while (turn_running() && !fp_services.on[GS_WATER] && pilot.now < 1e9) pilot_go(0.1);
    web(0, "fp svcwater 0"); pilot_go(1.0); CHECK(pilot_row("Water and lavatories", &r) && r.state == TA_HAND && !strcmp(r.note, "sent away by hand"));
    CHECK(pilot_until(TA_ENDED, 1500.0) < 1200.0 && turn.t.good && !fp_services.on[GS_WATER]);
    pilot_day(STAND_NO_BRIDGE, 1, 1, 60000.0, "INSTANT"); pilot_page(200, 9000.0, 9u); pilot_press("turn depart"); pilot_until(TA_CLEAR, 900.0); pilot_go(35.0);
    web(0, "fp svcacu 1"); web(0, "fp svcstairs 1"); pilot_go(1.0);
    CHECK(turn.t.phase == TA_CLEAR && pilot_row("Air conditioning", &r) && r.state == TA_RUNS && !strcmp(r.note, "on the way") && r.left > 0.0);
    CHECK(pilot_row("Stairs", &r) && r.state == TA_RUNS && !strcmp(r.note, "on the way") && r.left > 0.0); pilot_until(TA_ENDED, 900.0);
}
/* He takes the only way into the cabin away: the page says what is missing, first the doors, then the stairs, and it goes on when he has done it. And a
 * stop: what was done before is not done again. When he then loads by hand, the list is over at once */
static void pilot_takes_the_way_away(void)
{
    TaRow r;
    TaDo order;
    int k;
    pilot_day(STAND_NO_BRIDGE, 1, 1, 60000.0, "FAST"); pilot_page(200, 9000.0, 9u);
    pilot_press("turn depart"); pilot_go(100.0); CHECK(pilot_stairs()); door_set(0, 0.0f); door_set(2, 0.0f);
    pilot_go(170.0); CHECK(!fp_pax(fp_cabin.seat) && !strcmp(turn.t.text, "Nobody can get in: open a door at the bridges or stairs"));
    door_set(2, 1.0f); pilot_go(20.0); CHECK(fp_pax(fp_cabin.seat) > 0); web(0, "fp svcstairs 0");
    pilot_go(3.0); CHECK(!strcmp(turn.t.text, "Nobody can get in: call the jet bridges or the stairs"));
    pilot_go(40.0); web(0, "fp svcstairs 1"); pilot_until(TA_ENDED, 900.0); CHECK(turn.t.good && fp_pax(fp_cabin.seat) == 200);

    pilot_day(STAND_NO_BRIDGE, 1, 1, 60000.0, "FAST"); pilot_page(484, 9000.0, 9u); web(0, "fp fuel 160000");
    pilot_press("turn depart"); pilot_go(400.0); CHECK(!fp_services.on[GS_CATER] && fp_pax(fp_cabin.seat) > 0 && fp_pax(fp_cabin.seat) < 484);
    web(0, "turn stop"); pilot_go(40.0); pilot_press("turn depart"); pilot_go(3.0);
    CHECK(turn.t.phase == TA_WORK && !fp_services.on[GS_CATER] && pilot_row("Catering", &r) && r.state == TA_DONE); pilot_until(TA_ENDED, 900.0); CHECK(turn.t.good && fp_pax(fp_cabin.seat) == 484);

    for (k = 0; k < 2; ++k) {
        pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "INSTANT"); pilot_page(k ? 0 : 200, k ? 9000.0 : 0.0, 9u);
        pilot_press("turn depart"); pilot_go(8.0); web(0, "turn stop"); pilot_go(1.0); CHECK(frame_has("\"turn\":{\"phase\":4,"));
        web(0, "fp board 1"); pilot_go(1.0); CHECK((k ? turn_kg(fp_cabin.hold) > 0.0 : fp_pax(fp_cabin.seat) == 200) && frame_has("\"turn\":{\"phase\":0,"));
    }
    /* an order that is refused: the words that he hears are the note of the step */
    pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "FAST"); pilot_page(200, 9000.0, 9u); pilot_press("turn depart"); pilot_go(70.0);
    memset(&order, 0, sizeof(order)); order.call = 1u << GS_STAIRS; turn_order(&order); CHECK(!fp_services.on[GS_STAIRS] && turn.t.refused >> GS_STAIRS & 1u && !strcmp(turn.t.why[GS_STAIRS], status_message));
}
/* The slides are armed as after a landing: none is behind a door that the staff opens. Fewer are planned than are on board */
static void pilot_after_landing(void)
{
    int k;
    for (k = 0; k < 4; ++k) {
        pilot_day(k & 1 ? STAND_NO_BRIDGE : STAND_TWO_BRIDGES, k > 1, 1, 60000.0, "FAST"); pilot_on_board(484, 18000.0, 6u); web(0, "slides arm");
        pilot_press("turn arrive"); pilot_until(TA_ENDED, 3000.0); CHECK(turn.t.good && !fp_pax(fp_cabin.seat) && slide_armed[4]);
        pilot_page(412, 17240.0, 7u); pilot_press("turn depart"); pilot_until(TA_ENDED, 3000.0); CHECK(turn.t.good && fp_pax(fp_cabin.seat) == 412);
    }
    pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "FAST"); pilot_on_board(484, 18000.0, 6u);
    pilot_page(20, 5000.0, 7u); pilot_press("turn depart"); pilot_until(TA_ENDED, 3000.0); CHECK(turn.t.good && fp_pax(fp_cabin.seat) == 20);
    /* a flight later he presses Departure with everybody still on board: the page tells him what comes first */
    dref("sim/flightmodel/failures/onground_any")->value = 0; pilot_go(5.0); dref("sim/flightmodel/failures/onground_any")->value = 1; pilot_go(5.0);
    CHECK(frame_has("\"hint\":\"The passengers of the last flight are still on board: press Arrival first\""));
    pilot_press("turn arrive"); pilot_until(TA_ENDED, 3000.0); CHECK(turn.t.good && frame_has("\"hint\":\"\""));
    pilot_on_board(100, 0.0, 7u); CHECK(frame_has("\"hint\":\"\""));      /* those are the next flight's */
}
/* Undisturbed, on every stand, with every speed: what the page says about the time left is right from the press to the end */
static void pilot_looks_at_the_clock(void)
{
    static const char *const speeds[3] = {"INSTANT", "FAST", "REAL"};
    int bridges, sam, k, arrival;
    double off;
    for (bridges = 0; bridges < 3; ++bridges) for (sam = 0; sam < 2; ++sam) for (k = 0; k < (sam == bridges % 2 ? 3 : 2); ++k) for (arrival = 0; arrival < 2; ++arrival) {
        pilot_day(bridges, sam, bridges == 1 ? -1 : 1, 60000.0, speeds[k]);
        if (arrival) pilot_on_board(412, 17240.0, 5u); else { pilot_page(412, 17240.0, 5u); web(0, "fp fuel 120000"); }
        turn_rate()->value = k == 2 ? 4 : 1; pilot.frame = 0.2;
        pilot_press(arrival ? "turn arrive" : "turn depart"); pilot_until(TA_ENDED, 9000.0); off = pilot_times(); pilot.frame = 0.1;
        if (off > 0.0) fprintf(stderr, "  %s, %d bridges, openSAM %d, %s\n", arrival ? "arrival" : "departure", bridges, sam, speeds[k]);
        CHECK(turn.t.good && off == 0.0);
    }
    /* bridges do not hurry with the time acceleration: in the simulator's seconds they need the longer */
    pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "FAST"); pilot_page(412, 17240.0, 5u); turn_rate()->value = 16;
    pilot_press("turn depart"); pilot_go(32.0); CHECK(turn.in.stage[GS_JETWAY] == FP_SVC_COMING && turn.in.rest[GS_JETWAY] > 16.0 * 20.0); turn_rate()->value = 1;
    /* .. at 16x a frame is longer than a second, and X-Plane adds up its tanks one frame later: nobody has stopped the fuel truck */
    pilot_day(STAND_TWO_BRIDGES, 1, 1, 60000.0, "FAST"); pilot_page(412, 17240.0, 5u); web(0, "fp fuel 75000"); turn_rate()->value = 16; pilot_press("turn depart");
    while (turn_running()) { pilot_go(0.1); CHECK(turn.t.step[TA_FUEL] != TA_HAND); }
    CHECK(turn.t.good); turn_rate()->value = 1;
}
/* ---- Anything at any time, on either tablet or by a command. Whatever he does: nobody walks through a door without a bridge or stairs, the page says the
 * truth, "ready" is true, and when he leaves it alone it comes to an end */
static void pilot_notes(const char *format, ...)
{
    const size_t n = strlen(pilot.log);
    va_list a;
    va_start(a, format);
    if (n < sizeof(pilot.log) - 200) { snprintf(pilot.log + n, 24, "\n  %7.1f  ", pilot.now); vsnprintf(pilot.log + strlen(pilot.log), 170, format, a); }
    va_end(a);
}
static int pilot_any(int n) { pilot.seed = pilot.seed * 1664525u + 1013904223u; return (int)(pilot.seed >> 16) % n; }
static void pilot_acts(const char *format, ...)
{
    char text[100];
    va_list a;
    va_start(a, format); vsnprintf(text, sizeof(text), format, a); va_end(a);
    pilot_notes("%s   (%s)", text, turn.t.text);
    web(pilot_any(2), text);
}
static void pilot_for(const char *name, int value, int seconds)      /* a switch, for some seconds */
{
    MockData *d = dref(name);
    const float was = d->value;
    pilot_notes("%s %d", strrchr(name, '/') + 1, value);
    d->value = (float)value; pilot_go(seconds); d->value = was;
}
static void pilot_plays(void)
{
    static const char *const services[] = {"stairs", "bags", "cater", "fuel", "gpu", "asu", "acu", "water"}, *const speeds[] = {"INSTANT", "FAST", "FAST", "REAL"};
    static const char *const commands[] = {"a380x/xp12/turnaround/departure", "a380x/xp12/turnaround/arrival", "a380x/xp12/turnaround/stop"};
    int i = pilot_any(3), on = pilot_any(2);
    pilot_go(pilot_any(4) ? pilot_any(60) : pilot_any(12) * 0.1);
    switch (pilot_any(33)) {
    case 0: case 1: pilot_acts("turn depart"); break;
    case 2: pilot_acts("turn arrive"); break;
    case 3: pilot_acts("turn stop"); break;
    case 4: case 5: pilot_notes("%s", commands[i]); press(commands[i]); break;
    case 6: case 7: if (!on || stand.sam || !pilot.out) pilot_acts(on ? "jet call" : "jet send"); break;      /* "call" twice tells the tablet that none has come: he sees it */
    case 8: case 9: case 10: case 11: pilot_acts("fp svc%s %d", services[pilot_any(8)], on); break;
    case 12: case 13: pilot_acts("fp board %d", on); break;
    case 14: case 15: pilot_acts("fp refuel %d", on); break;
    case 16: pilot_acts("fp fuel %d", pilot_any(260) * 1000); break;
    case 17: i = pilot_any(485); pilot_notes("page: %d", i); pilot_page(i, pilot_any(45000), pilot.seed); break;
    case 18: pilot_for("sim/cockpit2/switches/beacon_on", 1, pilot_any(10)); break;
    case 19: pilot_for("sim/flightmodel/controls/parkbrake", 0, pilot_any(9)); break;
    case 20: pilot_notes("engines"); engines_run(1); pilot_go(pilot_any(9)); engines_run(0); break;
    case 21: case 22: if (stand.bridges >= 0 || pilot_bridge(i & 1)) { pilot_notes("door %d %d", 2 * (i & 1), on); door_set(2 * (i & 1), (float)on); } break;      /* nobody knows whether one is there: he looks */
    case 23: i = 4 + pilot_any(12); pilot_notes("door %d %d", i, on); door_set(i, (float)on); break;
    case 24: pilot_acts(on ? "slides arm" : "slides disarm"); break;
    case 25: if (!i) { web(0, "slides disarm"); pilot_acts("emerops 1"); pilot_go(pilot_any(9)); web(0, "emerops 0"); } break;
    case 26: pilot_for(on ? "sim/time/paused" : "sim/time/is_in_replay", 1, 4); break;
    case 27: i = 1 << pilot_any(5); pilot_notes("x%d", i); turn_rate()->value = (float)i; break;
    case 28: if (!i) { pilot_notes("new flight"); pilot.out = 0; pilot.t = 1e6; a380x_efb_plane_loaded(); } break;
    case 29: if (on) pilot_for("sim/cockpit2/gauges/indicators/ground_speed_kt", 5, pilot_any(5)); break;
    case 30: pilot_acts(i ? "turn plan %d" : "turn at %d", on); break;
    case 31: i = pilot_any(520); pilot_notes("plan: %d", i); turn_plan(40000.0 + pilot_any(220) * 1000.0, i, pilot_any(40000), NAN); pilot.t += 0.6; break;      /* the frames until it is read */
    default: i = pilot_any(4); pilot_notes("%s", speeds[i]); pilot_speed(speeds[i]); break;
    }
}
static void pilot_games(int first, int games)
{
    static const char *const speeds[] = {"INSTANT", "FAST", "FAST", "REAL"};
    int game, k;
    for (game = first; game < first + games; ++game) {
        const int was = failures;
        int bridges;
        double from;
        pilot.seed = 777u + 7919u * (unsigned)game; pilot.log[0] = 0; bridges = pilot_any(4) - 1;
        pilot_day(bridges, bridges < 0 ? 0 : pilot_any(3), pilot_any(3) - 1, 20000.0 + pilot_any(150) * 1000.0, speeds[pilot_any(4)]);
        pilot_notes("game %d: %d bridges, openSAM %d, ours %d, %.0f kg of fuel", game, bridges, stand.sam, stand.drawer, fuel_on_board());
        if (!pilot_any(3)) { pilot_on_board(pilot_any(485), pilot_any(40000), pilot.seed); pilot_notes("%d on board, %.0f kg", fp_pax(fp_cabin.seat), turn_kg(fp_cabin.hold)); }
        if (pilot_any(2)) turn_plan(40000.0 + pilot_any(220) * 1000.0, pilot_any(520), pilot_any(40000), pilot_any(3) ? NAN : dref("sim/time/zulu_time_sec")->value + pilot_any(9000));
        if (pilot_any(3)) pilot_page(pilot_any(485), pilot_any(45000), pilot.seed);
        if (pilot_any(2)) pilot_acts("fp fuel %d", 30000 + pilot_any(200) * 1000);
        if (!pilot_any(3)) pilot_acts("slides arm");
        pilot_acts(pilot_any(3) ? "turn depart" : "turn arrive");
        for (k = 4 + pilot_any(14); k > 0; --k) pilot_plays();
        web(0, "turn at 0"); pilot_notes("alone"); from = pilot.now;
        if (fp_boarding_step_s() > 1.0 && turn_rate()->value < 8.0f) turn_rate()->value = 8;
        while (turn_running() && pilot.now - from < 20000.0) pilot_go(1.0);
        CHECK(!turn_running() && (turn.t.phase == TA_OFF || strlen(turn.t.text) > 15));
        pilot_notes("%s", turn.t.text);
        ++pilot.ends[turn.t.phase == TA_OFF ? 0 : turn.t.good ? 1 : 2];
        if (failures != was) fprintf(stderr, "in this game:%s\n", pilot.log);
    }
}
static void test_turnaround_pilot(void)
{
    const int doors = mock_door_travel;
    mock_door_travel = 1; pilot.frame = 0.1;
    pilot_opens_doors();
    pilot_is_quick();
    pilot_loads_a_later_plan();
    pilot_plans_ahead();
    pilot_changes_his_mind();
    pilot_boards_by_hand();
    pilot_tries_again();
    pilot_waits_for_nothing();
    pilot_does_not_wait();
    pilot_is_in_between();
    pilot_takes_the_way_away();
    pilot_after_landing();
    pilot_looks_at_the_clock();
    pilot_games(1, 30); CHECK(pilot.ends[1] > 8);
    pilot_day(STAND_NO_DATA, 0, -1, 60000.0, "REAL");
    mock_door_travel = doors;
}
#endif
