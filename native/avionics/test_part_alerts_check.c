/* SPDX-License-Identifier: GPL-3.0-or-later */
/* with: a380x_fws.c a380x_fws_signals.c a380x_fws_ecl.c a380x_fws_lines.c a380x_aurals.c */
/* Attempts to break the key alerts; every case here was a fault once or could easily become one. The pretended X-Plane
 * is the one of test_part_alerts_flight.c, the flights and the numbers are other ones.
 * Run: test_part_alerts_check <empty folder> [one of the numbers in main] */
#define main alerts_flight_main
#include "test_part_alerts_flight.c"
#undef main

static int argcheck;

/* A frame in which X-Plane stands still: the time of the callback goes on, no value changes. */
static void still(double seconds)
{
    static const FwsCycleInput cycle;
    double end = A.t + seconds;
    while (A.t < end) {
        A.t += V.dt;
        if (V.ecam) fws_update(&fwsa_fws, &fwsa.in, &cycle, A.power, A.t, (float)V.dt);
        aurals_update_frame((float)V.dt);
        for (int i = 0; i < 128; ++i) if (channel[i].data && !channel[i].loop && (channel[i].left -= V.dt) <= 0) finish(&channel[i]);
    }
}

/* A pause in a gust: the frozen sink rate of one moment must not grow into an alert. */
static void pauses(void)
{
    int texts = 0, voices = 0, tries = 0, flights = 300;
    for (int n = 0; n < flights; ++n) {
        trouble("a pause in a gust", 1); seed = (unsigned long long)n * 7919 + 5; rnd(); rnd();
        V.gusts = 330; V.wander = 0.2; in_the_air(9000, 1590, 145, 4, 1); hold(4, 0, 140);
        for (double stop = 780 * rnd() + 60; stop > 30; stop -= 60 + 150 * rnd()) {
            int before;
            approach(stop);
            if (A.ground) break;
            if (nd_data.gpws_pull_up || aurals_gpws_word()) continue;   /* a real one, before the pause */
            before = heard[AUR_PULL_UP] + heard[AUR_SINK_RATE];
            view[CS_PAUSED] = 1; still(5); texts += nd_data.gpws_pull_up || aurals_gpws_word(); ++tries;
            view[CS_PAUSED] = 0; still(0.1); voices += heard[AUR_PULL_UP] + heard[AUR_SINK_RATE] - before;
        }
        A.ground = 1;
    }
    printf("%-46s %d pauses: %d texts, %d voices\n", about, tries, texts, voices);
    CHECK(!texts && !voices, "an alert that only the pause made");
}

/* ---- the chime ---- */
static void cruise(const char *name) { trouble(name, 1); V.ecam = 1; in_the_air(60000, 5000, 250, 0, 0); hold(6, 0, 250); CHECK(!fwsa_fws.master_caution && !heard[AUR_SINGLE_CHIME]); }
static void press_caution(void) { fwsa.in.master_caution_pb = 1; hold(0.2, 0, 250); fwsa.in.master_caution_pb = 0; }
static void when_shown(int n) { double end = A.t + 6; while (fwsa_fws.lists.presented_failures.count < n) { frame(0, 250); CHECK(A.t < end, "no caution"); } }

static void chimes(void)
{
    int bad = 0, i, k;
    /* The first caution is pressed away at once; the second comes at any moment after it and must be heard. */
    for (i = 0; i < 60; ++i) {
        cruise("a second caution after MASTER CAUT"); fwsa.in.gen_fault[0] = 1; when_shown(1); hold(0.1, 0, 250); press_caution(); CHECK(!fwsa_fws.master_caution);
        hold(i * 0.05, 0, 250); fwsa.in.gen_fault[2] = 1; when_shown(2); CHECK(fwsa_fws.master_caution); hold(4, 0, 250);
        if (heard[AUR_SINGLE_CHIME] != 2) ++bad;
    }
    printf("%-46s %d of 60 not heard\n", about, bad); CHECK(!bad);
    /* The second caution comes while the first is still lit: within its 2 s one chime is for both, after them there are two,
     * also when it comes in the very frame in which the 2 s end. */
    for (bad = k = i = 0; i < 240; ++i) {
        cruise("a second caution, MASTER CAUT still lit"); fwsa.in.gen_fault[0] = 1; when_shown(1);
        for (int n = 0; n < 20 + i / 4; ++n) frame(0, 250);
        fwsa.in.gen_fault[2] = 1; when_shown(2); { int again = fwsa_fws.single_chime_timer == 2.0; k += again; hold(4, 0, 250); bad += heard[AUR_SINGLE_CHIME] != 1 + again; }
    }
    printf("%-46s %d of 240 wrong (%d with a chime of their own)\n", about, bad, k); CHECK(!bad && k > 40 && k < 200);
}

/* A pause while a caution is still being confirmed: the warning computer goes on, the chime waits for the crew. A new
 * flight or a situation: what was heard before is not heard again. */
static void chimes_and_time(void)
{
    int bad = 0, i, k;
    for (i = 0; i < 40; ++i) {
        cruise("a caution that comes in a pause"); fwsa.in.gen_fault[0] = 1; hold(i * 0.02, 0, 250);
        view[CS_PAUSED] = 1; still(4); CHECK(fwsa_fws.master_caution); view[CS_PAUSED] = 0; hold(3, 0, 250);
        bad += heard[AUR_SINGLE_CHIME] != 1;
    }
    printf("%-46s %d of 40 wrong\n", about, bad); CHECK(!bad);
    for (i = 0; i < 4; ++i) {
        static const int sound[] = {AUR_SINGLE_CHIME, AUR_AUTOBRAKE_OFF, AUR_TRIPLE_CLICK, AUR_V1};
        cruise("a new flight right after a sound"); pack_on = i == 1; frame(0, 250);
        fwsa.in.gen_fault[0] = i == 0; guidance.mode_reversion = i == 2; V.ecam = i == 0; fwsa_fws.sig.autobrake_off_memo = i == 1; fwsa_fws.out.aural_v1 = i == 3;
        for (k = 0; k < 200 && !heard[sound[i]]; ++k) frame(0, 250);
        CHECK(heard[sound[i]] == 1); aurals_reset(); hold(3, 0, 250); CHECK(heard[sound[i]] == 1, "%d: again after the load", i);
        fwsa_fws.sig.autobrake_off_memo = 0; fwsa_fws.out.aural_v1 = 0;
    }
    printf("%-46s not heard again\n", about);
}

/* A caution at the edge of its limit goes and comes (FlyByWire's hydraulics on a computer that does not keep up: the brakes
 * lost their pressure five times in one take-off run). It must not chime every time; much later it is a new one. */
static void flicker(void)
{
    int most = 0, i;
    for (i = 0; i < 40; ++i) {
        double end;
        cruise("a caution that goes and comes"); seed = (unsigned long long)i * 77 + 3; rnd(); end = A.t + 60;
        while (A.t < end) { fwsa.in.gen_fault[0] = 1; hold(0.7 + rnd(), 0, 250); fwsa.in.gen_fault[0] = 0; hold(0.1 + 5 * rnd() * rnd(), 0, 250); }
        CHECK(heard[AUR_SINGLE_CHIME] >= 1); if (heard[AUR_SINGLE_CHIME] > most) most = heard[AUR_SINGLE_CHIME];
        hold(21, 0, 250); { int n = heard[AUR_SINGLE_CHIME]; fwsa.in.gen_fault[0] = 1; hold(3, 0, 250); CHECK(heard[AUR_SINGLE_CHIME] == n + 1, "a new one after 21 s"); }
    }
    printf("%-46s at most %d chimes a minute\n", about, most); CHECK(most <= 3);
    /* pressed away, and it comes again: the light that the pilot has put out never comes back without a sound */
    for (i = most = 0; i < 60; ++i) {
        cruise("the same caution after MASTER CAUT"); fwsa.in.gen_fault[0] = 1; when_shown(1); hold(0.1, 0, 250); press_caution(); fwsa.in.gen_fault[0] = 0; hold(0.1 + i * 0.1, 0, 250);
        CHECK(!fwsa_fws.master_caution && heard[AUR_SINGLE_CHIME] == 1); fwsa.in.gen_fault[0] = 1; when_shown(1); hold(1, 0, 250); CHECK(fwsa_fws.master_caution); most += heard[AUR_SINGLE_CHIME] != 2;
    }
    printf("%-46s %d of 60 not heard\n", about, most); CHECK(!most);
}

/* The simulator takes the autothrust and the autopilot off when a new flight begins; the first frame after it is long. */
static void new_flight(void)
{
    for (int i = 0; i < 40; ++i) {
        cruise("a new flight with the autothrust on"); fwsa.in.athr_status = 2; hold(3, 0, 250);
        aurals_reset(); V.dt = i & 1 ? 8 : 0.04; fwsa.in.athr_instinctive_disc = 1; frame(0, 250); V.dt = 0.04; fwsa.in.athr_instinctive_disc = 0;
        for (int k = 0; k < i / 8; ++k) frame(0, 250);
        fwsa.in.athr_status = 0; hold(8, 0, 250); CHECK(!heard[AUR_SINGLE_CHIME], "a chime for the flight that has ended");
        fwsa.in.gen_fault[0] = 1; hold(3, 0, 250); CHECK(heard[AUR_SINGLE_CHIME] == 1, "the first caution of the new flight");
    }
    printf("%-46s 40 flights, no chime\n", about);
}

/* ---- the text of one alert at a time ---- */
/* Without a recording of PULL UP the red text is still the only one. */
static void red_alone(void)
{
    trouble("PULL UP without its recording", 0); free(aur.sample[AUR_PULL_UP].data); aur.sample[AUR_PULL_UP].data = NULL; aural_lengths();
    in_the_air(4000, 900, 160, 4, 1); hold(4, -900, 150);
    for (int red = 0, said = 0; ra() > 60 && red < 60; red += nd_data.gpws_pull_up) {
        if (!red) said = heard[AUR_SINK_RATE];
        frame(-2300, 150); CHECK(!red || (!aurals_gpws_word() && heard[AUR_SINK_RATE] == said), "amber with PULL UP");
    }
    CHECK(nd_data.gpws_pull_up); aurals_stop(); aurals_start(); printf("%-46s alone\n", about);
}

/* The power goes in the middle of a voice and comes back with the stall warning: not both at once. */
static void power_cut(void)
{
    for (int i = 0; i < 20; ++i) {
        trouble("a power cut in the middle of a voice", 0); in_the_air(4000, 700, 150, 4, 1); hold(4, 0, 150);
        until(GPWS_SINK_RATE, 20, -1800, 150); while (!aur.channel[AUR_VOICE_SLOT]) frame(-1800, 150);
        A.power = 0; for (int k = 0; k <= i / 4; ++k) { frame(-1800, 150); CHECK(!aur.channel[AUR_VOICE_SLOT], "a voice without power"); }
        A.power = 1; xp[X_STALL].v = 1;
        for (int k = 0; k < 20; ++k) { frame(-1800, 150); CHECK(!aur.channel[AUR_VOICE_SLOT] || !aur.channel[AUR_LOOP_SLOT(AUR_STALL)], "two voices"); }
        CHECK(aur.channel[AUR_LOOP_SLOT(AUR_STALL)]); xp[X_STALL].v = 0; hold(1, 0, 150);
    }
    printf("%-46s 20 times, one voice\n", about);
}

/* Gear or landing flaps forgotten at a speed that wanders over the limit between two texts. */
static void limits_of_speed(void)
{
    static const struct { const char *name; double cas, from; int flaps, gear; AurSample voice; } c[2] = {
        {"the gear forgotten at 190 kt, rough air", 190, 480, 3, 0, AUR_TOO_LOW_GEAR}, {"landing flaps forgotten at 159 kt, rough air", 159, 225, 2, 1, AUR_TOO_LOW_FLAPS}};
    for (int i = 0; i < 2; ++i) {
        int silent = 0, changes = 0, calls = 0, flights = 60;
        for (int n = 0; n < flights; ++n) {
            double noise = 0, quiet_for = 0; unsigned last = 0;
            trouble(c[i].name, 0); pack_on = 1; seed = (unsigned long long)n * 31 + 7; rnd(); rnd(); V.gusts = 120;
            in_the_air(9000, 900, c[i].cas, c[i].flaps, c[i].gear); A.faster_cas = 30;
            while (ra() > c[i].from - 20) frame(-750, c[i].cas + 8);
            while (ra() > 110) {
                noise += -noise * V.dt / 0.8 + 3.0 * sqrt(2 * V.dt / 0.8) * gauss(); frame(-750, c[i].cas + noise);
                quiet_for = aurals_gpws_word() ? 0 : quiet_for + V.dt; silent += quiet_for > 2.0; changes += last && aurals_gpws_word() != last; last = aurals_gpws_word();
            }
            calls += heard[c[i].voice];
        }
        printf("%-46s %d flights: %d frames without a text, %.1f changes of the text and %.1f voices in each\n", about, flights, silent, (double)changes / flights, (double)calls / flights);
        CHECK(!silent && changes <= 2 * flights && calls >= flights);
    }
}

/* ---- normal flights by a second flight model ----
 * A heavy aircraft that follows its flight path angle in 1.5 s, long and short gusts, a pilot who corrects late and not
 * exactly, ground of flat pieces of 90 m as X-Plane's, its dots (0.28 degrees each on the glide slope), uneven frames. */
static struct { double w, wf, u, gam, want, next, knot[3][400]; } P;
static double gust_fps;
static double mesh(double x)
{
    double at = (x + 32000) / 90; int i = (int)floor(at), k = V.ground == HILLS ? 2 : V.ground == UNEVEN;
    return i < 0 || i > 398 ? P.knot[k][i < 0 ? 0 : 399] : P.knot[k][i] + (P.knot[k][i + 1] - P.knot[k][i]) * (at - i);
}
static void new_ground(void)   /* flat; uneven; hills that keep their distance from the approach path */
{
    double h = 0, hill_ = 0, slope = 0;
    for (int i = 0; i < 400; ++i) {
        double x = i * 90 - 32000.0, d = fabs(x) < 300 ? 0 : x < 0 ? -x - 300 : fmax(0, x - 3000);
        h += -h * 0.1 + 7 * gauss(); slope += -slope * 0.15 + 26 * gauss(); hill_ = within(hill_ * 0.985 + slope, -300, 1500);
        P.knot[1][i] = h * fmin(1, d / 300); P.knot[2][i] = fmin(hill_ * fmin(1, d / 5000), d / 40 / FT * 0.6);
    }
}
/* One frame. gamma: the flight path the pilot wants, degrees. */
static void fly2(double gamma, double cas, double track)
{
    double dt = V.dt * (0.5 + rnd()), ra, a, vs;
    A.t += dt;
    P.w += -P.w * dt / 3.0 + gust_fps * sqrt(2 * dt / 3.0) * gauss(); P.wf += (0.75 * P.w - P.wf) * fmin(1, dt / 0.6);
    P.u += -P.u * dt / 4.0 + 0.6 * gust_fps * sqrt(2 * dt / 4.0) * gauss();
    if (A.t > P.next) { P.next = A.t + 0.4 + 0.8 * rnd(); P.want = gamma + 0.15 * gauss(); }
    P.gam += within(P.want - P.gam, -1.5 * dt, 1.5 * dt) * fmin(1, 1) ;
    A.cas += within(cas - A.cas, -1.2 * dt, 1.2 * dt);
    vs = A.cas * 101.27 * tan(P.gam / 57.2958) + P.wf * 60;
    A.x += A.cas * 0.5144 * dt * cos((track - A.course) / 57.2958); A.alt += vs / 60 * dt; A.vs = vs; A.gust = 0;
    if (A.alt <= mesh(A.x)) { A.alt = mesh(A.x); A.ground = 1; vs = 0; } else A.ground = 0;
    ra = A.alt - mesh(A.x);
    xp[X_ON_GROUND].v = A.ground; for (int i = 0; i < 4; ++i) xp[X_TLA + i].v = A.tla;
    refs.side[0].radio_altitude_valid = 1; refs.side[0].radio_altitude_value = (float)ra; refs.side[0].altitude_valid = 1; refs.side[0].altitude_value = (float)A.alt;
    a = atan2(A.alt * FT, 300 - A.x) * 57.2958;
    refs.side[0].gs_valid = refs.side[0].loc_valid = V.ils && A.x < 0; refs.side[0].gs_dots = (float)within((a - V.angle) / 0.28, -2.5, 2.5);
    refs.side[0].loc_dots = (float)within((track - A.course) / 8 + 0.2 * gauss(), -2.5, 2.5);
    guidance_inputs.airdata_valid = 1; guidance_inputs.ias_knots = A.cas + P.u; guidance_inputs.vertical_speed_fpm = vs;
    guidance_inputs.track_deg = fmod(track + 720, 360); guidance_inputs.ils[0].course_deg = fmod(A.course + 360, 360);
    pfd_guidance.stall_warning_knots = A.flaps > 2 ? 105 : A.flaps ? 118 : 145; pfd_guidance.flap_handle_index = A.flaps; pfd_guidance.gear_down = A.gear;
    fmsa_fms.phase = V.plan ? A.phase : A380X_FMS_PHASE_PREFLIGHT; fwsa_fws.powered = 1;
    aurals_update_frame((float)dt);
    for (int i = 0; i < 128; ++i) if (channel[i].data && !channel[i].loop && (channel[i].left -= dt) <= 0) finish(&channel[i]);
}
static int true2, untrue2, red2;     /* texts that the flight deserves, others, PULL UP */
static struct { double low, sink, top; unsigned word; int red; } S;
static double low2, sink2;           /* the most below the slope from 1000 to 150 ft, degrees; the most sink over 1 s below 500 ft */
static void count2(void)
{
    unsigned word = aurals_gpws_word();
    double low = V.ils && A.x < 0 ? -0.28 * refs.side[0].gs_dots : 0;
    S.low += (low - S.low) * V.dt; S.sink += (-A.vs - S.sink) * V.dt; S.top = fmax(S.top, A.alt);
    if (word && word != S.word) {
        int ok = word == GPWS_GLIDE_SLOPE ? S.low > 0.42 : word == GPWS_SINK_RATE ? S.sink > 1000 : word == GPWS_DONT_SINK && S.top - A.alt > 0.09 * ra();
        ++*(ok ? &true2 : &untrue2);
    }
    red2 += nd_data.gpws_pull_up && !S.red && S.sink < 1500;
    S.word = word; S.red = nd_data.gpws_pull_up;
    if (ra() > 150 && ra() < 1000) low2 = fmax(low2, low);
    if (ra() < 500 && ra() > 50) sink2 = fmax(sink2, S.sink);
}
/* From here to the ground. late: gear at 1500 ft, landing flaps at 1000 ft; else at 2300 ft and 1700 ft. */
static void land2(double cas, int late, double offset)
{
    while (!A.ground) {
        double path = tan(V.angle / 57.2958) * (300 - A.x) / FT, h = ra(), gamma;
        if (h < 3500) A.flaps = A.flaps < 1 ? 1 : A.flaps;
        if (h < 2700) A.flaps = A.flaps < 2 ? 2 : A.flaps;
        if (h < (late ? 1500 : 2300)) A.gear = 1;
        if (h < (late ? 1000 : 1700)) A.flaps = V.flaps;
        path += offset * 0.36 / 57.2958 * (300 - A.x) / FT * sin(A.t / 9);   /* he does not see it exactly */
        gamma = -V.angle - within(0.03 * (A.alt - path), -1.3, 1.3);
        if (h < 45) { gamma = -fmax(0.5, 2.6 * h / 45); if (h < 20) A.tla = 0; }
        fly2(gamma, A.flaps < 1 ? 215 : A.flaps < 2 ? 195 : A.flaps < 3 ? 172 : cas, A.course); count2();
    }
    for (double end = A.t + 6; A.t < end;) fly2(0, 60, A.course);
}
static void begin2(const char *name, int n)
{
    trouble(name, 1); pack_on = 1; seed = (unsigned long long)n * 104729 + 11; rnd(); rnd(); memset(&P, 0, sizeof(P)); memset(&S, 0, sizeof(S)); new_ground(); A.ground = 0;
    V.dt = (const double[]){0.02, 0.033, 0.05, 0.12}[n % 4]; V.flaps = 3 + (n / 4) % 2; V.angle = 3;
}

static void flights2(void)
{
    static const struct { const char *name; double gusts, offset, angle; int ground, ils, plan, late, kind; } c[] = {
        {"ILS, calm", 1.5, 0.3, 3, UNEVEN, 1, 1, 0, 0}, {"ILS, moderate turbulence", 5, 0.5, 3, UNEVEN, 1, 1, 0, 0},
        {"ILS, late gear and flaps, no flight plan", 3.5, 0.5, 3, UNEVEN, 1, 0, 1, 0}, {"ILS over hills", 3.5, 0.4, 3, HILLS, 1, 1, 0, 0},
        {"no ILS, 3.5 degrees, over hills", 3.5, 0.6, 3.5, HILLS, 0, 0, 1, 0}, {"visual, base turn at 1200 ft, ILS on", 3, 0.3, 3, UNEVEN, 1, 0, 1, 1},
        {"circuit at 1000 ft, gear stays down", 3, 0.3, 3, UNEVEN, 1, 0, 0, 2}, {"take-off, level at 1000 ft, turbulence", 5, 0, 3, UNEVEN, 1, 1, 0, 3},
        {"start on a final of 3 NM", 3, 0.3, 3, UNEVEN, 1, 0, 1, 4}, {"ILS in a storm", 9, 0.6, 3, UNEVEN, 1, 1, 0, 0}};
    for (int i = 0; i < ARRAY_LEN(c); ++i) {
        int flights = 160;
        low2 = sink2 = true2 = untrue2 = red2 = 0;
        for (int n = 0; n < flights; ++n) {
            begin2(c[i].name, n * 16 + i); gust_fps = c[i].gusts * (0.6 + 0.8 * rnd()); V.angle = c[i].angle; V.ground = c[i].ground; V.ils = c[i].ils; V.plan = c[i].plan;
            if (c[i].kind == 0) { in_the_air(16000 + 6000 * rnd(), 0, 215, 0, 0); A.alt = tan(V.angle / 57.2958) * (300 - A.x) / FT - 150; for (double e = A.t + 5; A.t < e;) fly2(0, 215, 0); }
            if (c[i].kind == 1) {   /* downwind, base, final at about 700 ft */
                in_the_air(0, 1500, 180, 2, 1); A.phase = 0; for (double e = A.t + 25; A.t < e;) { fly2(0.02 * within(1500 - A.alt, -50, 50), 170, 180); count2(); }
                A.flaps = V.flaps; for (double tr = 180; tr > 0; tr -= 2.2 * V.dt) { if (tr < 95 && tr > 90) A.x = fmin(A.x, -5600); fly2(A.alt > 700 ? -2.6 : -0.2, 145, tr); count2(); }
                A.x = 300 - A.alt * FT / tan(V.angle / 57.2958);
            }
            if (c[i].kind >= 2 && c[i].kind < 4) {   /* take-off, 1000 ft, once around, or on at 1000 ft */
                double e; in_the_air(0, 0, 150, 2, 1); A.phase = c[i].kind == 3 ? A380X_FMS_PHASE_TAKEOFF : 0; A.x = 1500; A.tla = 45; for (e = A.t + 4; A.t < e;) fly2(-1, 150, 0);
                while (A.alt < 960) { if (c[i].kind == 3 && A.alt > 100) A.gear = 0; if (c[i].kind == 3 && A.alt > 800) A.flaps = 1; fly2(A.alt > 700 ? 3 : 7, 172, 0); count2(); }
                for (e = A.t + (c[i].kind == 3 ? 60 : 75 + 40 * rnd()); A.t < e;) { fly2(0.02 * within(1000 - A.alt, -60, 60), c[i].kind == 3 ? 200 : 170, 180); count2(); }
                if (c[i].kind == 3) A.ground = 1; else { A.flaps = V.flaps; A.x = 300 - A.alt * FT / tan(V.angle / 57.2958); }
            }
            if (c[i].kind == 4) { in_the_air(5556, 0, 165, 2, 1); A.alt = tan(V.angle / 57.2958) * (300 - A.x) / FT; A.x += 1; aurals_reset(); }
            if (!A.ground) land2(132 + 16 * rnd(), c[i].late, c[i].offset);
        }
        printf("%-46s %d flights: %d wrong, %d true texts, %d wrong PULL UP (up to %.2f degrees below the slope, %.0f fpm)\n", about, flights, untrue2, true2, red2, low2, sink2);
        CHECK(argcheck || (!untrue2 && !red2 && true2 < (c[i].gusts > 8 ? 3 * flights : 12)), "false alerts");
    }
}

/* ---- anything at any moment ----
 * Values that jump, failures, switches, views, loads, no sound at all. Never two voices at once, never more than one amber
 * text and none beside a red alert, no sound that nobody asked for, no channel that is forgotten. */
static void anything(int episodes)
{
    static const FwsCycleInput cycle;
    long texts = 0, reds = 0, chimes_ = 0, loads = 0;
    for (int e = 0; e < episodes; ++e) {
        double ra_ = 1500, vs = -700, cas = 160, last_chime = -9, red_for = 0; int mark = 0, was_heard = 0, pressed = 0, owed = 0; unsigned asked = 0;
        trouble("anything at any moment", 1); V.ecam = 1; seed = (unsigned long long)e * 65537 + 3; rnd(); rnd(); V.dt = 0.02 + 0.15 * rnd() * rnd(); A.ground = 0; A.gear = 1; A.flaps = 4; A.cas = cas;
        for (int i = 0; i < 900; ++i) {
            int k = (int)(rnd() * 60), on = rnd() < 0.5, count = 0, voices = 0, quiet_view;
            double dt = rnd() < 0.002 ? 3 : V.dt;
            if (k == 0) vs = -3000 + 5000 * rnd();
            if (k == 1) ra_ = 2600 * rnd() * rnd();
            if (k == 2 && on) { static const double odd[] = {0, -20, 8192, 1e9, NAN, INFINITY, -INFINITY, 2450}; refs.side[0].radio_altitude_value = (float)odd[(int)(rnd() * 8)]; } else refs.side[0].radio_altitude_value = (float)ra_;
            if (k == 3) refs.side[0].radio_altitude_valid = on || rnd() < 0.7;
            if (k == 4) A.gear = on;
            if (k == 5) A.flaps = (int)(5 * rnd());
            if (k == 6) cas = 90 + 200 * rnd();
            if (k == 7) survh_state[(int)(rnd() * SURV_COUNT)] = on;
            if (k == 8 && i > 60) nd_data.taws_warning = on && rnd() < 0.3;
            if (k == 9) nd_data.taws_caution = on && rnd() < 0.5;
            if (k == 10) xp[X_STALL].v = on && rnd() < 0.1;
            if (k == 11) xp[X_TCAS].v = on ? 14 : 0;
            if (k == 12) view[CS_VIEW_EXTERNAL] = on && rnd() < 0.5;
            if (k == 13) view[CS_PAUSED] = on && rnd() < 0.3;
            if (k == 14) view[CS_REPLAY] = on && rnd() < 0.2;
            if (k == 15) A.power = !on || rnd() < 0.8;
            if (k == 16) fwsa.in.gen_fault[(int)(4 * rnd())] = (unsigned char)on;
            if (k == 17) fwsa.in.eng_fire_detected[(int)(4 * rnd())] = (unsigned char)(on && rnd() < 0.3);
            if (k == 18) guidance.mode_reversion = on;
            if (k == 19) fmsa_time_marker_pulse = on && rnd() < 0.2;
            if (k == 20) pack_on = on;
            if (k == 21) A.phase = (int)(8 * rnd());
            if (k == 22) A.ground = on && ra_ < 50;
            if (k == 23 && rnd() < 0.1) { aurals_reset(); ++loads; last_chime = -9; }
            if (k == 24) no_sound = on && rnd() < 0.3;
            if (k == 25) refs.side[0].gs_dots = (float)(-2.5 + 5 * rnd());
            if (k == 26) refs.side[0].loc_valid = refs.side[0].gs_valid = on;
            if (k == 27) guidance_inputs.vertical_speed_fpm = NAN; else guidance_inputs.vertical_speed_fpm = vs;
            if (k == 28) old_voice = on;
            if (k == 29) V.faster = on ? 8 : 1;
            pressed = fwsa.in.master_caution_pb = (unsigned char)(rnd() < 0.05);
            if (!view[CS_PAUSED]) ra_ = fmax(A.ground ? 0 : 3, ra_ + vs / 60 * dt);
            A.t += dt; guidance_inputs.ias_knots = cas; guidance_inputs.airdata_valid = rnd() < 0.99; xp[X_ON_GROUND].v = A.ground; xp[X_TIME].v = V.faster;
            pfd_guidance.flap_handle_index = A.flaps; pfd_guidance.gear_down = A.gear; pfd_guidance.stall_warning_knots = 110; fmsa_fms.phase = A.phase;
            ecam_inputs(); mark = fmsa_time_marker_pulse;
            fws_update(&fwsa_fws, &fwsa.in, &cycle, A.power, A.t, (float)dt); was_heard = heard[AUR_SINGLE_CHIME];
            aurals_update_frame((float)dt);
            for (int c = 0; c < 128; ++c) if (channel[c].data && !channel[c].loop && (channel[c].left -= dt) <= 0) finish(&channel[c]);
            /* what must always be true */
            for (int c = 0; c < 128; ++c) count += channel[c].data != NULL;
            for (int c = 0; c < AUR_SLOTS; ++c) { count -= aur.channel[c] != NULL; voices += c == AUR_VOICE_SLOT || c == AUR_LOOP_SLOT(AUR_STALL) || c == AUR_LOOP_SLOT(AUR_PULL_UP) ? aur.channel[c] != NULL : 0; }
            CHECK(!count, "%d channels nobody knows", count); CHECK(voices <= 1, "%d voices at once", voices);
            quiet_view = view[CS_PAUSED] || view[CS_REPLAY] || view[CS_VIEW_EXTERNAL];
            for (int c = 0; quiet_view && c < 128; ++c) CHECK(!channel[c].data, "a sound outside the cockpit, in a pause or a replay");
            CHECK(!(aurals_gpws_word() & (aurals_gpws_word() - 1)), "two amber texts");
            red_for = nd_data.gpws_pull_up || nd_data.taws_warning || aur.core.port_stall ? red_for + 1 : 0;
            CHECK(red_for < 2 || view[CS_PAUSED] || !aurals_gpws_word(), "amber beside red");
            CHECK(!view[CS_REPLAY] || view[CS_PAUSED] || !aurals_gpws_word(), "a text in a replay");
            CHECK(A.power || view[CS_PAUSED] || (!aurals_gpws_word() && !nd_data.gpws_pull_up && !glare.chime), "alive without power");
            CHECK(A.power || heard[AUR_SINGLE_CHIME] == was_heard, "a chime without power");
            /* a chime belongs to a new caution; the next one comes 2 s later at the earliest, or after MASTER CAUT */
            if (pressed || !A.power) last_chime = -9;
            if (!A.power) asked = fwsa_fws.single_chimes;
            if (fwsa_fws.single_chimes != asked) { CHECK(A.t - last_chime > 1.9, "two chimes in %.2f s", A.t - last_chime); last_chime = A.t; owed = 1; asked = fwsa_fws.single_chimes; }
            if (heard[AUR_SINGLE_CHIME] > was_heard && !mark && !fwsa_fws.sig.autobrake_off_memo) { CHECK(owed, "a chime without a caution"); owed = 0; ++chimes_; }
            texts += aurals_gpws_word() != 0; reds += nd_data.gpws_pull_up;
        }
        xp[X_STALL].v = 0; no_sound = old_voice = 0; refs.side[0].radio_altitude_valid = 1; memset(view, 0, sizeof(view));
    }
    printf("%-46s %d episodes, %ld frames with a text, %ld with PULL UP, %ld chimes, %ld loads\n", about, episodes, texts, reds, chimes_, loads);
}

/* ---- the sound files ---- */
static void put_file(const char *name, const void *data, size_t n)
{
    char path[1300]; FILE *f; snprintf(path, sizeof(path), "%s/Resources/sounds/alert/%s", work, name); f = fopen(path, "wb"); if (!f) abort();
    fwrite(data, 1, n, f); fclose(f);
}
static size_t wav(unsigned char *w, int format, int channels, int rate, int bits, unsigned bytes)   /* a square wave */
{
    unsigned char h[44] = "RIFF\0\0\0\0WAVEfmt \x10\0\0\0"; unsigned per = (unsigned)(rate * channels * bits / 8);
    h[20] = (unsigned char)format; h[22] = (unsigned char)channels; h[32] = (unsigned char)(channels * bits / 8); h[34] = (unsigned char)bits; memcpy(h + 36, "data", 4);
    for (int i = 0; i < 4; ++i) { h[4 + i] = (unsigned char)((bytes + 36) >> 8 * i); h[24 + i] = (unsigned char)(rate >> 8 * i); h[28 + i] = (unsigned char)(per >> 8 * i); h[40 + i] = (unsigned char)(bytes >> 8 * i); }
    memcpy(w, h, 44); for (unsigned i = 0; i < bytes; ++i) w[44 + i] = i & 16 ? 220 : 40;
    return 44 + bytes;
}
static void files(void)
{
    static unsigned char w[2100000];
    static const struct { const char *what; int format, channels, rate, bits; unsigned bytes; int cut, good; } c[] = {
        {"8 bit", 1, 1, 22050, 8, 15000, 0, 1}, {"16 bit", 1, 1, 48000, 16, 60001, 0, 1}, {"stereo", 1, 2, 22050, 16, 40000, 0, 0}, {"24 bit", 1, 1, 22050, 24, 30000, 0, 0},
        {"no PCM", 3, 1, 22050, 16, 30000, 0, 0}, {"96 kHz", 1, 1, 96000, 16, 30000, 0, 0}, {"longer than 12 s", 1, 1, 8000, 8, 97000, 0, 0}, {"cut off", 1, 1, 22050, 8, 15000, 9000, 0},
        {"the head alone", 1, 1, 22050, 8, 15000, 14956, 0}, {"one byte", 1, 1, 22050, 8, 15000, 14999, 0}, {"empty", 1, 1, 22050, 8, 15000, 15044, 0}, {"no samples", 1, 1, 22050, 8, 0, 0, 0},
        {"too large", 1, 1, 22050, 16, 2000100, 0, 0}};
    aurals_stop();
    for (int i = 0; i < ARRAY_LEN(c); ++i) {
        size_t n = wav(w, c[i].format, c[i].channels, c[i].rate, c[i].bits, c[i].bytes) - (size_t)c[i].cut;
        about = c[i].what; put_file("sink.wav", w, n); aurals_start();
        CHECK((aur.sample[AUR_SINK_RATE].data != NULL) == c[i].good && (strstr(logged, "not all found") == NULL) == c[i].good && aur.loaded == 33 + c[i].good, "%s", logged);
        /* the text comes with or without the voice */
        trouble(c[i].what, 0); in_the_air(4000, 700, 150, 4, 1); hold(4, 0, 150); until(GPWS_SINK_RATE, 20, -1800, 150); hold(1.5, -1800, 150); CHECK((heard[AUR_SINK_RATE] > 0) == c[i].good);
        aurals_stop();   /* in the middle of a sound */
        for (int k = 0; k < 128; ++k) CHECK(!channel[k].data, "still playing");
        CHECK(!glare.chime && !aurals_crc_covers()); aurals_update_frame(0.04f); for (int k = 0; k < 128; ++k) CHECK(!channel[k].data, "a sound after the stop");
    }
    /* damaged in any place: read or refused, never anything beyond the file */
    seed = 5;
    for (int i = 0; i < 40000; ++i) {
        size_t n = wav(w, 1, 1, 22050, i & 1 ? 8 : 16, 64 + (unsigned)(rnd() * 200)); unsigned char *b; short *d = NULL; unsigned bytes = 0; int rate = 0;
        for (int k = (int)(1 + 5 * rnd()); k; --k) w[(size_t)(rnd() * 52)] = (unsigned char)(rnd() < 0.3 ? 255 : 256 * rnd());
        n = (size_t)((double)n * (rnd() < 0.7 ? 1 : rnd())); b = malloc(n + 1); if (!b) abort();
        memcpy(b, w, n); b = realloc(b, n ? n : 1);
        if (chime_read_voice(b, n, &d, &bytes, &rate)) { CHECK(bytes && bytes % 2 == 0 && rate >= 8000 && rate <= 48000); free(d); }
        if (aurals_parse_wav(b, n, &d, &bytes, &rate)) { CHECK(bytes && bytes % 2 == 0 && rate >= 8000 && rate <= 48000); free(d); }
        free(b);
    }
    write_wav("Resources/sounds/alert", "sink.wav", 0.7, 8);
    for (int i = 0; i < 50; ++i) { aurals_start(); aurals_start(); trouble("start and stop", 0); no_sound = i & 1; in_the_air(4000, 480, 150, 4, 1); hold(5, -1800, 150); aurals_stop(); aurals_stop(); } no_sound = 0;
    aurals_start(); printf("%-46s 13 kinds of files, 40000 damaged ones, 50 starts\n", "sound files");
}

int main(int argc, char **argv)
{
    int i;
    if (argc < 2) { puts("usage: test_part_alerts_check <empty folder>"); return 2; }
    snprintf(work, sizeof(work), "%s", argv[1]);
    folder("plugin"); folder("plugin/sounds"); folder("plugin/sounds/cockpit"); folder("Resources"); folder("Resources/sounds"); folder("Resources/sounds/alert");
    refs.on_ground = &xp[X_ON_GROUND]; adirs_raw[AR_SPEED] = &xp[X_TIME];
    for (i = 0; i < AUR_COUNT; ++i) if (aural_files[i].file) write_wav("plugin/sounds/cockpit", aural_files[i].file, 0.6, 16);
    write_wav("Resources/sounds/alert", "sink.wav", 0.7, 8); write_wav("Resources/sounds/alert", "glideslope.wav", 0.65, 8); write_wav("Resources/sounds/alert", "tcas.wav", 1.4, 8);
    aurals_start();
    if (argc > 2) { int k = atoi(argv[2]); if (k == 1) chimes(); if (k == 2) chimes_and_time(); if (k == 3) { red_alone(); power_cut(); } if (k == 4) limits_of_speed(); if (k == 5) pauses(); if (k == 6) { argcheck = 1; flights2(); } if (k == 7) anything(argc > 3 ? atoi(argv[3]) : 1500); if (k == 8) files(); if (k == 9) new_flight(); if (k == 10) flicker(); return 0; }
    chimes(); chimes_and_time(); new_flight(); flicker(); red_alone(); power_cut(); limits_of_speed(); pauses(); flights2(); anything(150); files();
    aurals_stop();
    puts("attempts to break the key alerts: passed");
    return 0;
}
