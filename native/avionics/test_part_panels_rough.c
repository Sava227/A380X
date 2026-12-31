/* SPDX-License-Identifier: GPL-3.0-or-later
 * Hardware panels, handled roughly: the two plugins of test_part_panels.c with buttons in any number and order and at a bad
 * picture rate, buttons that are never let go, somebody who insists on X-Plane's units, an older A380XAFS, and random flights.
 */
/* with: test_afs_unit.c a380x_guidance.c a380x_fms_speeds.c a380x_avionics_core.c */
#define main panels_main
#include "test_part_panels.c"
#undef main

static unsigned long long dice_state;
static int dice(int n) { dice_state = dice_state * 6364136223846793005ULL + 1442695040888963407ULL; return (int)((dice_state >> 33) % (unsigned)n); }

/* As frames(), with pictures of dt seconds. */
static void pictures(int n, double dt)
{
    while (n-- > 0) {
        xp_frame(dt);
        if (!xp_get("sim/time/paused")) xp_set("sim/time/total_flight_time_sec", xp_now);
        if (autopilot_first) { autopilot_frame((float)dt); cockpit_frame((float)dt); } else { cockpit_frame((float)dt); autopilot_frame((float)dt); }
    }
}

static void stick(double axis) { xp_set_at("sim/joystick/joystick_axis_values", 0, axis); }
static void on_ground(int ground)
{
    xp_set("sim/flightmodel/failures/onground_any", ground);
    for (int i = 0; i < 5; ++i) xp_set_at("sim/flightmodel2/gear/on_ground", i, ground);
}
static void electricity(int on)
{
    xp_set("sim/cockpit2/switches/avionics_power_on", on); xp_set_at("sim/cockpit2/electrical/bus_volts", 0, on * 28);
    for (int i = 0; i < 4; ++i) xp_set_at("sim/flightmodel/engine/ENGN_running", i, on);
}

/* AP, A/THR and FD: what these commands mean, one after the other. */
enum { AP1_ON, AP2_ON, AP_KEY, AP1_KEY, AP2_KEY, AP_RED, THR_ON, THR_KEY, THR_RED, FD_ON, FD_OFF, FD_KEY };
static const struct { const char *command; int does, unseen; } engaging[] = {   /* unseen: an A380XAFS that was loaded first takes it */
    {AP("servos_on"), AP1_ON, 0}, {AP("servos2_on"), AP2_ON, 0}, {AP("servos_toggle"), AP_KEY, 1}, {FCU("ap1_toggle"), AP1_KEY, 0},
    {AP("servos2_toggle"), AP2_KEY, 0}, {FCU("ap2_toggle"), AP2_KEY, 0}, {FCU("ap_disconnect"), AP_RED, 0}, {AP("servos_fdir_off"), AP_RED, 0},
    {AP("autothrottle_arm"), THR_ON, 0}, {AP("autothrottle_on"), THR_ON, 0}, {AP("autothrottle_toggle"), THR_KEY, 0}, {FCU("athr_toggle"), THR_KEY, 0},
    {FCU("athr_disconnect"), THR_RED, 0}, {AP("fdir_on"), FD_ON, 0}, {AP("fdir2_on"), FD_ON, 0}, {AP("fdir_command_bars_off"), FD_OFF, 0},
    {AP("fdir2_toggle"), FD_KEY, 0}, {FCU("fd_toggle"), FD_KEY, 0}, {AP("fdir_toggle"), FD_KEY, 1}};
static struct { int ap1, ap2, athr, fd; } should;
static void mean(int does)
{
    int was = should.ap1 || should.ap2;
    switch (does) {
    case AP1_ON: should.ap1 = 1; should.ap2 = 0; break;
    case AP2_ON: should.ap2 = 1; should.ap1 = 0; break;
    case AP_KEY: should.ap1 = !was; should.ap2 = 0; break;
    case AP1_KEY: should.ap1 = !should.ap1; should.ap2 &= !should.ap1; break;
    case AP2_KEY: should.ap2 = !should.ap2; should.ap1 &= !should.ap2; break;
    case AP_RED: should.ap1 = should.ap2 = 0; break;
    case THR_ON: should.athr = 1; break;
    case THR_KEY: should.athr = !should.athr; break;
    case THR_RED: should.athr = 0; break;
    case FD_KEY: should.fd = !should.fd; break;
    default: should.fd = does == FD_ON; break;
    }
}
static int as_it_should(void)
{
    return fcu_shows("ap1_active") == should.ap1 && fcu_shows("ap2_active") == should.ap2 && fcu_shows("athr_active") == should.athr
        && fcu_shows("fd_active") == should.fd;
}

/* "On" is never "off": several commands in one picture, a standard and an A380 command on one button, five pictures a second. */
static void test_on_is_on(void)
{
    static const char *const together[][4] = {
        {AP("servos_on"), AP("autothrottle_on"), AP("servos_on")}, {AP("autothrottle_on"), AP("servos_on"), AP("autothrottle_arm")},
        {FCU("ap1_toggle"), AP("servos_on")}, {FCU("ap2_toggle"), AP("servos2_on"), AP("autothrottle_arm")}, {FCU("athr_toggle"), AP("autothrottle_on")},
        {AP("servos_on"), AP("servos2_on"), AP("servos_on")}, {AP("fdir_on"), AP("servos_on"), AP("fdir2_on"), AP("servos_on")}};
    int i, k;
    for (i = 0; i < 2 * ARRAY_LEN(together); ++i) {
        const char *const *all = together[i / 2];
        double dt = i % 2 ? 0.4 : 0.05;      /* one button, or one after the other while X-Plane is slow */
        xp_press(FCU("ap_disconnect")); xp_press(FCU("athr_disconnect")); if (fcu_shows("fd_active")) xp_press(FCU("fd_toggle"));
        frames(20);
        for (k = 0; k < 4 && all[k]; ++k) { xp_press(all[k]); if (i % 2) pictures(1, dt); }
        pictures(10, dt);
        const char *off = (strstr(all[0], "servos") || strstr(all[1], "servos")) && !fcu_shows("ap1_active") && !fcu_shows("ap2_active") ? "autopilot"
            : (strstr(all[0], "thr") || strstr(all[1], "thr")) && !fcu_shows("athr_active") ? "autothrust"
            : strstr(all[0], "fdir") && !fcu_shows("fd_active") ? "flight director" : NULL;
        if (off) { printf("%s, %s ... (%.2f s): %s off\n", all[0], all[1], dt, off); exit(1); }
    }
    for (i = 0; i < 30; ++i) { xp_press(AP("servos_on")); xp_press(AP("autothrottle_on")); xp_press(AP("fdir_on")); }
    frames(10); assert(fcu_shows("ap1_active") == 1 && fcu_shows("athr_active") == 1 && fcu_shows("fd_active") == 1 && silent());
    should.ap1 = should.athr = should.fd = 1; should.ap2 = 0;
    for (i = 0; i < 400; ++i) {
        char pressed[400] = "";
        /* the buttons of one autopilot at a time; what the cockpit does not see comes alone */
        static const unsigned of[3] = {~(1u << AP2_ON | 1u << AP2_KEY | 1u << AP_KEY), ~(1u << AP1_ON | 1u << AP1_KEY | 1u << AP_KEY),
                                       ~(1u << AP1_ON | 1u << AP2_ON | 1u << AP1_KEY | 1u << AP2_KEY | 1u << AP_RED)};
        unsigned these = of[dice(3)];
        int n = 1 + dice(6), alone = dice(ARRAY_LEN(engaging));
        for (k = 0; k < n; ++k) {
            int c = dice(ARRAY_LEN(engaging));
            if (!(these >> engaging[c].does & 1) || (autopilot_first && engaging[c].unseen)) continue;
            xp_press(engaging[c].command); mean(engaging[c].does);
            snprintf(pressed + strlen(pressed), sizeof(pressed) - strlen(pressed), " %s", strrchr(engaging[c].command, '/') + 1);
            if (dice(3) == 0) {
                double dt = dice(4) ? 0.02 + 0.01 * dice(4) : 0.4;
                pictures(1, dt); snprintf(pressed + strlen(pressed), sizeof(pressed) - strlen(pressed), " (%.2f s)", dt);
            }
        }
        pictures(12, 0.05);
        if (!as_it_should()) {
            printf("%d.%s: AP1 %g AP2 %g A/THR %g FD %g, not %d %d %d %d\n", i, pressed, fcu_shows("ap1_active"), fcu_shows("ap2_active"),
                   fcu_shows("athr_active"), fcu_shows("fd_active"), should.ap1, should.ap2, should.athr, should.fd);
            exit(1);
        }
        if (!engaging[alone].unseen) continue;
        xp_press(engaging[alone].command); mean(engaging[alone].does); pictures(12, 0.05); assert(as_it_should());
    }
    xp_press(FCU("ap_disconnect")); xp_press(FCU("athr_disconnect")); if (!fcu_shows("fd_active")) xp_press(AP("fdir_on"));
    frames(100); forget();
}

/* A button that is held is held once, and let go in any case. */
static void test_never_let_go(void)
{
    XPLMCommandRef red = (XPLMCommandRef)xp_command(AP("priority_pb_left")), knob = (XPLMCommandRef)xp_command(AP("heading_up"));
    XpCommand *takeover = xp_command("a380x/xp12/glareshield/takeover_left");
    double heading;
    XPLMCommandBegin(red); XPLMCommandBegin(red); frames(5); assert(takeover->held == 1);
    XPLMCommandEnd(red); XPLMCommandEnd(red); assert(!takeover->held);
    XPLMCommandBegin(red); frames(5); plugin_enabled = 0; XPLMCommandEnd(red); assert(!takeover->held);     /* the plugin was switched off */
    plugin_enabled = 1; frames(5);
    /* the standard and the A380's command on one stick button: off, and both are let go */
    xp_press(AP("servos_on")); frames(10); assert(fcu_shows("ap1_active") == 1);
    XPLMCommandBegin(red); XPLMCommandBegin((XPLMCommandRef)takeover); frames(40); assert(fcu_shows("ap1_active") == 0);
    XPLMCommandEnd(red); XPLMCommandEnd((XPLMCommandRef)takeover); frames(40); assert(!takeover->held); forget();
    /* a knob button is held while the bridge to X-Plane's autopilot is switched on, and in the dark */
    XPLMCommandBegin(knob); frames(20); XPLMSetDatai(XPLMFindDataRef("a380x/xp12/afs/xplane_autopilot"), 1);
    frames(2); heading = fcu_shows("selected_heading"); frames(20); assert(fcu_shows("selected_heading") == heading);
    XPLMCommandEnd(knob); XPLMSetDatai(XPLMFindDataRef("a380x/xp12/afs/xplane_autopilot"), 0); frames(100); forget();
    XPLMCommandBegin(knob); frames(20); electricity(0); frames(10); heading = fcu_shows("selected_heading"); frames(20);
    assert(fcu_shows("selected_heading") == heading); XPLMCommandEnd(knob); electricity(1); frames(100); assert(silent() && !xp_held());
}

/* Two autopilots are two answers; and what dropped out is read before a refusal that waits. */
static void test_order_of_sentences(void)
{
    stick(0.8); xp_press(AP("servos_on")); frames(5); assert(told("AP1 not engaged: the sidestick is 60 % off centre."));
    frames(40); forget(); xp_press(AP("servos2_on")); frames(5); assert(told("AP2 not engaged: the sidestick is 60 % off centre. Let it go and press AP2 again."));
    stick(0.5); frames(120); forget();
    xp_press(AP("servos_on")); frames(20); assert(fcu_shows("ap1_active") == 1 && silent());
    xp_press(FCU("speed_push")); xp_press(FCU("loc_toggle")); frames(3); assert(told("Managed speed is not available"));
    stick(0.9); frames(3); assert(told("AP1 disconnected: the sidestick was moved, 80 % off centre."));
    frames(50); assert(told("LOC is armed, but no localizer is received yet."));
    stick(0.5); xp_press(FCU("loc_toggle")); frames(150); assert(silent());
}

/* Something keeps X-Plane's unit of the speed dial away from the FCU's: the dial stands still, and shows the speed again when it is
 * right once more; nobody writes in every frame. */
static void test_units_from_outside(void)
{
    const char *unit = "sim/cockpit2/autopilot/airspeed_is_mach", *track = "sim/cockpit2/autopilot/trk_fpa";
    double speed;
    times(AP("airspeed_up"), 3); frames(20); speed = fcu_shows("selected_speed"); assert(xp_get(DIAL_SPEED) == speed && xp_get(unit) == 0);
    xp_set(unit, 1); xp_set(track, 1); frames(60); assert(xp_get(unit) == 0 && xp_get(track) == 0);     /* changed once: put right */
    times(AP("airspeed_up"), 3); frames(20); assert(fcu_shows("selected_speed") == speed + 3 && xp_get(DIAL_SPEED) == speed + 3);
    dial_writes();
    for (int i = 0; i < 400; ++i) { xp_set(unit, 1); frames(1); }           /* and one who insists on it */
    assert(dial_writes() < 20 && fcu_shows("selected_speed") == speed + 3 && !fcu_shows("mach_mode"));
    xp_set(unit, 0); frames(20); times(AP("airspeed_down"), 3); frames(20); assert(fcu_shows("selected_speed") == speed && xp_get(DIAL_SPEED) == speed);
    frames(100); dial_writes(); frames(200); assert(!dial_writes() && silent());
}

/* Everything at once, for some minutes; when nobody touches anything any more it comes to rest, and both sides agree. */
static void test_random_flight(int rounds)
{
    static double let_go_at[XP_COMMANDS];
    for (int r = 0; r < rounds; ++r) {
        int i, steps = 40 + dice(60), spoken;
        double speed;
        for (int k = 0; k < steps; ++k) {
            int what = dice(100);
            if (what < 75) {
                const char *name = what < 45 ? a380x_hw_commands[dice(ARRAY_LEN(a380x_hw_commands))].stock
                    : what < 60 ? engaging[dice(ARRAY_LEN(engaging))].command : ((XpCommand *)hwp.position[dice(hwp.positions)].handle)->name;
                XpCommand *c = xp_command(name);
                double *until = &let_go_at[c - xp_commands];
                if (dice(8) == 0 && *until <= 0) { XPLMCommandBegin((XPLMCommandRef)c); *until = xp_now + 0.01 * dice(400); }
                else times(name, dice(12) ? 1 : 1 + dice(30));
            } else if (what < 83) {
                int d = dice(6);
                double v = d == 0 ? 100 + dice(260) : d < 3 ? dice(361) : d == 3 ? 100.0 * dice(460) : d == 4 ? 100.0 * (dice(120) - 60) : 0.1 * (dice(190) - 95);
                xp_set(dials[d], v);
            } else if (what < 85) { const char *flag = dice(2) ? "sim/time/paused" : "sim/time/is_in_replay"; xp_set(flag, !xp_get(flag)); }
            else if (what < 87) electricity(dice(2));
            else if (what < 89) on_ground(dice(2));
            else if (what < 90) { afs_message(0, XPLM_MSG_PLANE_LOADED, 0); hw_new_flight(); }
            else if (what < 91) XPLMSetDatai(XPLMFindDataRef("a380x/xp12/afs/xplane_autopilot"), dice(2));
            else if (what < 93) levers(dice(4) * 15 - 5);
            else if (what < 95) stick(0.5 + 0.1 * dice(5));
            else if (what < 96) plugin_enabled = !plugin_enabled;
            else if (what < 97) { xp_plugins[1].enabled = !xp_plugins[1].enabled; if (xp_plugins[1].enabled) afs_enable(); else afs_disable(); }
            else xp_set("sim/cockpit2/switches/auto_brake_level", dice(6));
            for (i = 0; i < xp_command_count; ++i) if (let_go_at[i] > 0 && xp_now >= let_go_at[i]) {
                let_go_at[i] = 0; XPLMCommandEnd((XPLMCommandRef)&xp_commands[i]);
            }
            if (dice(3) == 0) {
                double dt = dice(20) ? 0.02 + 0.001 * dice(40) : 0.4;
                if (plugin_enabled) pictures(1, dt); else { xp_frame(dt); autopilot_frame((float)dt); }
            }
        }
        for (i = 0; i < xp_command_count; ++i) if (let_go_at[i] > 0) { let_go_at[i] = 0; XPLMCommandEnd((XPLMCommandRef)&xp_commands[i]); }
        plugin_enabled = 1; if (!xp_plugins[1].enabled) { xp_plugins[1].enabled = 1; afs_enable(); }
        xp_set("sim/time/paused", 0); xp_set("sim/time/is_in_replay", 0); XPLMSetDatai(XPLMFindDataRef("a380x/xp12/afs/xplane_autopilot"), 0);
        electricity(1); on_ground(0); stick(0.5); levers(25); frames(500); assert(!xp_held());
        dial_writes(); sent(); spoken = xp_spoken_count; frames(200);
        i = dial_writes() + sent() + xp_spoken_count - spoken;
        if (i) { printf("round %d: %d things happen by themselves (%s)\n", r, i, xp_spoken[(xp_spoken_count - 1) % 8]); exit(1); }
        speed = guidance.speed_dashes ? xp_get(DIAL_SPEED) : fcu_shows("mach_mode") ? fcu_shows("selected_mach") : fcu_shows("selected_speed");
        if (hwp.in_use && !(fabs(speed - xp_get(DIAL_SPEED)) < 0.001 && fcu_shows("selected_altitude") == xp_get(DIAL_ALTITUDE)
                            && fabs(remainder(fcu_shows("selected_heading") - xp_get(DIAL_HEADING), 360)) < 0.001)) {
            printf("round %d: FCU %g %g %g, X-Plane %g %g %g\n", r, speed, fcu_shows("selected_heading"), fcu_shows("selected_altitude"),
                   xp_get(DIAL_SPEED), xp_get(DIAL_HEADING), xp_get(DIAL_ALTITUDE));
            exit(1);
        }
    }
}

static void hide(const char *name) { XpRef *r = (XpRef *)XPLMFindDataRef(name); assert(r); r->live = 0; }

/* An A380XAFS from before the sentences and the values: it flies, the knobs work, the rest is silent. */
static void test_older_autopilot(void)
{
    double heading = fcu_shows("selected_heading");
    xp_press(AP("servos_on")); xp_press(AP("autothrottle_on")); frames(20); assert(fcu_shows("ap1_active") == 1 && fcu_shows("athr_active") == 1);
    times(AP("heading_up"), 7); frames(20); assert(fcu_shows("selected_heading") == heading + 7 && xp_get(DIAL_HEADING) == heading + 7);
    dial_writes(); xp_set(DIAL_HEADING, 200); xp_set(DIAL_ALTITUDE, 20000); frames(60);
    assert(xp_get(DIAL_HEADING) == heading + 7 && xp_get(DIAL_ALTITUDE) == fcu_shows("selected_altitude") && dial_writes() <= 4);
    stick(0.9); frames(20); assert(fcu_shows("ap1_active") == 0); xp_press(AP("servos_on")); stick(0.5); frames(200);
    dial_writes(); sent(); frames(200); assert(!dial_writes() && !sent() && silent());
}

static void rough(int first, int older)
{
    autopilot_first = first; dice_state = 20261224 + first; aircraft();
    if (first) autopilot_start();
    refs.avionics_power = XPLMFindDataRef("sim/cockpit2/switches/avionics_power_on");
    refs.on_ground = XPLMFindDataRef("sim/flightmodel/failures/onground_any");
    refs.ground_track = XPLMFindDataRef("sim/flightmodel/position/hpath");
    cockpit_reads();
    assert(fcu_init() && glare_init() && center_right_init() && efis_init());
    other_modules(); hw_init();
    if (!first) autopilot_start();
    if (older) {
        hide(A380X_AFS_NOTICE_DATAREF); hide(A380X_AFS_NOTICE_SERIAL_DATAREF);
        for (int i = 0; i < A380X_AFS_SET_COUNT; ++i) hide(a380x_afs_set_name(i));
    }
    if (!older) for (int i = 0; i < ARRAY_LEN(a380x_hw_commands); ++i) xp_press(a380x_hw_commands[i].stock);    /* before the first picture */
    frames(200); forget();
    if (older) { test_older_autopilot(); return; }
    if (fcu_shows("trk_fpa")) xp_press(FCU("trk_fpa_toggle"));
    if (fcu_shows("mach_mode")) xp_press(FCU("speed_mach_toggle"));
    frames(100); forget();
    test_on_is_on(); test_never_let_go(); test_order_of_sentences(); test_units_from_outside(); test_random_flight(6);
}

int main(void)
{
    for (int run = 0; run < 4; ++run) {   /* a plugin starts once in a process */
        int status = 1;
        pid_t child;
        fflush(stdout);
        if (!(child = fork())) { rough(run & 1, run >> 1); exit(0); }
        if (child < 0 || waitpid(child, &status, 0) != child || status) {
            printf("%s autopilot loaded %s: failed\n", run >> 1 ? "older" : "present", run & 1 ? "first" : "last");
            return 1;
        }
    }
    puts("Hardware panels, handled roughly: 'on' is on in any order and at any picture rate, held buttons, order of the sentences, units, an older autopilot, random flights passed");
    return 0;
}
