/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * ENG START selector (CRANK / NORM / IGN START) and the engine start it commands, following the A380 FADEC
 * start logic (FBW A380X: L:A32NX_ENGINE_STATE / ENG START selector, overhead MAN START pushbuttons):
 *
 *   IGN START + ENG MASTER ON           automatic start: after FBW's 1.7 s delay the starter engages with
 *                                       ignition; it is released at 50 % N2 (as the real start valve and
 *                                       X-Plane's own start) and the engine runs up to idle by itself.
 *   IGN START + MAN START, MASTER OFF   motoring (starter, no ignition); MASTER ON then lights it.
 *   CRANK + MAN START                   dry crank: starter only, never ignition.
 *   NORM                                no starter; a start in progress is aborted.
 *   IGN START with an engine running    continuous ignition.
 *   A start whose starter has turned for 120 s is aborted until MASTER or the selector is cycled (port
 *   safety; FBW has no abort). Idle = running, N2 >= 60 % and N2 settled (|rate| < 0.1 percentage point/s for
 *   1 sim second): X-Plane's idle N2 depends on the flight model, so FBW's idle N3 table is not used. Each start
 *   logs the simulated times MASTER ON -> starter off -> idle.
 *   An engine that does not run up by itself after the release (a flight model with a weaker core) gets its
 *   starter back until idle, before one that has just begun to turn (that one goes back to the queue), and from then
 *   on every start of the session keeps it until idle, as before 23 Dec.
 *   The starters are air turbines: they turn only with bleed air, from the APU (APU AVAIL, APU BLEED ON and native pneumatic air established)
 *   from the air starter unit of the flyPad's ground services or from an engine already running (crossbleed). Starter requests queue: one at a
 *   time on the APU or on one engine (the native duct could not sustain the measured paired start on the APU). Since the starter leaves at
 *   50 %, the next one follows after about half a minute. With two engines at idle, which feed the duct as well, or with the air starter unit,
 *   two may turn together (as the real aircraft starts 3 and 4); if one of them does not gain speed, the later one goes back to the queue and
 *   the session stays with single starts. A start that finds no air says so to the pilot, with the reason (the flyPad, or X-Plane's
 *   message line while both tablets are dark).
 *
 * a380x/xp12/eng_start/starting (int[4], read-only): 1 from the starter's first turn until ENGS_AVAIL_S after idle.
 * X-Plane's own starter_is_running ends at the release; the E/WD (AVAIL, which would be gone at once), the SD (START
 * box) and the FWS (engine not yet ON, so no GEN / BLEED cautions during the run-up) need the whole start. Starts by
 * X-Plane's own commands count too, and those of a replay.
 *
 * The selector state is the cockpit-feedback selector a380x/xp12/eng_start/selector (0 CRANK, 1 NORM, 2 IGN
 * START; tools/cockpit_feedback_contract.py) and MAN START is the overhead pushbutton position
 * a380x/xp12/ovhd/pb/man_start<n>. X-Plane does the rest: sim/starters/engage_starter_<n> held while the
 * starter runs, sim/cockpit2/engine/actuators/igniter_on, fuel by ENG MASTER (mixture_ratio).
 * The flyPad READY FOR TAXI preset starts the engines the same way (selector IGN START, then ENG MASTER ON).
 * Unity-build include of a380x_avionics.c after a380x_cockpit_feedback.inc and the ELEC adapter.
 */
#include "a380x_efb.h"
#define ENGS_CUTOUT_N2 50.0f       /* starter off: real Trent about 50 % N3, X-Plane's own start acf _starter_Ng_jet_cut 50 */
#define ENGS_IDLE_MIN_N2 60.0f     /* settled below this is a hung start, not idle (idle is 69-71 %) */
#define ENGS_TIMEOUT_S 120.0f
#define ENGS_MASTER_DELAY_S 1.7f   /* FBW engineStartProcedure: master-switch to start delay */
#define ENGS_IDLE_RATE 0.1f        /* N2 percentage points per simulated second */
#define ENGS_IDLE_DWELL_S 1.0f
#define ENGS_MAX_STEP_S 4.0f       /* longer jumps are not contiguous samples; 16 times the speed at 4 pictures a second are */
#define ENGS_APU_N_READY 99.5f     /* XP's native APU delivers rated bleed around 100% N1 */
#define ENGS_DUCT_PRESENT 0.05f    /* distinguish some actual native flow from an empty duct */
#define ENGS_WATCH_S 5.0f          /* the two checks below compare N2 over this time */
#define ENGS_ALONE_GAIN 0.3f       /* released engine: gains 3-4 points in it when healthy */
#define ENGS_ALONE_SAG 1.0f        /* ... and never falls back */
#define ENGS_SHARED_GAIN 3.0f      /* engine on a shared duct: a single start gains 10 points in it, with half the air 5; below */
#define ENGS_SHARED_BELOW 40.0f    /* ... 3 the queue is quicker. Judged from ENGS_SHARED_FROM_S on and below this N2 */
#define ENGS_SHARED_FROM_S 3.0f
#define ENGS_RUN_UP_S 60.0f        /* "starting" ends this long after the starter even without a settled idle */
#define ENGS_AVAIL_S 10.0f         /* the E/WD shows AVAIL this long once the engine is at idle */
#define ENGS_NO_AIR_S 2.0f         /* a start that waits this long for bleed air is worth a word to the pilot */
#define ENGS_BELOW_IDLE_N2 66.0f   /* a burning engine below this is on its way to idle (replay; idle is 68.4-71 %) */
enum { ENGS_CRANK, ENGS_NORM, ENGS_IGN_START };
enum { ENGS_N2, ENGS_RUNNING, ENGS_MIXTURE, ENGS_IGNITER, ENGS_SIM_TIME, ENGS_PAUSED, ENGS_REPLAY, ENGS_APU_N1, ENGS_DUCT, ENGS_GROUND_AIR, ENGS_REFS };

static struct {
    int initialized, selector_index, man_start_pb[4];
    int starter_on[4], igniter_set[4], aborted[4], last_master[4], last_selector, no_air_told;
    int at_idle[4], primed, clock_valid;
    int released[4], automatic[4], starting[4];     /* runs up alone; MASTER start to log; published */
    int hold_to_idle, no_pair;                       /* learnt from this flight model, kept for the session */
    float start_time[4], master_time[4], prev_n2[4], idle_dwell[4], now, last_sim;
    float release_time[4], turned_time[4], idle_time[4], best_n2[4], watch_n2[4], watch_time[4], shared_n2[4], shared_time, no_air_time;
    XPLMCommandRef starter[4];
    XPLMDataRef refs[ENGS_REFS];
    XPLMDataRef xp_starter, on_ground, out;
} engs;

static int engs_own_command;   /* set while the starter command comes from here: a380x_hw_keys.inc lets it pass */

static int engs_selector(void)
{
    return engs.selector_index >= 0 ? cfb.position[engs.selector_index].position : ENGS_NORM;
}

static void engs_starter(int i, int on)
{
    if (on == engs.starter_on[i] || !engs.starter[i]) return;
    engs_own_command = 1;
    if (on) XPLMCommandBegin(engs.starter[i]); else XPLMCommandEnd(engs.starter[i]);
    engs_own_command = 0;
    engs.starter_on[i] = on;
}

static void engs_release(void)
{
    int off = 0;
    for (int i = 0; i < 4; ++i) {
        engs_starter(i, 0);
        if (engs.igniter_set[i] && engs.refs[ENGS_IGNITER])
            XPLMSetDatavi(engs.refs[ENGS_IGNITER], &off, i, 1);
        engs.igniter_set[i] = engs.aborted[i] = engs.last_master[i] = engs.at_idle[i] = 0;
        engs.released[i] = engs.automatic[i] = engs.starting[i] = 0;
        engs.idle_dwell[i] = 0;
    }
    engs.primed = engs.clock_valid = engs.no_air_told = 0;
    engs.no_air_time = 0;
    engs.last_selector = ENGS_NORM;
    engs.now = 0;
}

static int engs_get_starting(void *refcon, int *values, int offset, int max)
{
    int i, n;
    (void)refcon;
    if (!values) return 4;
    if (offset < 0 || offset >= 4) return 0;
    n = 4 - offset < max ? 4 - offset : max;
    for (i = 0; i < n; ++i) values[i] = engs.starting[offset + i];
    return n;
}

static int engs_init(void)
{
    static const char *const names[ENGS_REFS] = {
        "sim/cockpit2/engine/indicators/N2_percent", "sim/flightmodel/engine/ENGN_running",
        "sim/cockpit2/engine/actuators/mixture_ratio", "sim/cockpit2/engine/actuators/igniter_on",
        "sim/time/total_flight_time_sec", "sim/time/paused", "sim/time/is_in_replay",
        "sim/cockpit2/electrical/APU_N1_percent", "sim/cockpit2/bleedair/indicators/bleed_available_center",
        "sim/cockpit2/bleedair/actuators/gpu_bleed"};
    static const char published_name[] = "a380x/xp12/eng_start/starting";
    char name[64];
    memset(&engs, 0, sizeof(engs));
    for (int r = 0; r < ENGS_REFS; ++r) engs.refs[r] = XPLMFindDataRef(names[r]);
    engs.xp_starter = XPLMFindDataRef("sim/flightmodel2/engines/starter_is_running");
    engs.on_ground = XPLMFindDataRef("sim/flightmodel/failures/onground_any");
    for (int i = 0; i < 4; ++i) {
        snprintf(name, sizeof(name), "sim/starters/engage_starter_%d", i + 1);
        engs.starter[i] = XPLMFindCommand(name);
        snprintf(name, sizeof(name), "man_start%d", i + 1);
        engs.man_start_pb[i] = a380x_ovhd_find(name);
    }
    engs.selector_index = cfb_index("eng_start/selector");
    engs.last_selector = ENGS_NORM;
    engs.initialized = engs.selector_index >= 0;
    for (int r = 0; r < ENGS_REFS; ++r) if (!engs.refs[r]) engs.initialized = 0;
    /* Never fatal: without it the readers use X-Plane's starter_is_running. */
    if (engs.initialized && !XPLMFindDataRef(published_name))
        engs.out = XPLMRegisterDataAccessor(published_name, xplmType_IntArray, 0, NULL, NULL, NULL, NULL, NULL, NULL,
                                            engs_get_starting, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    XPLMDebugString(engs.initialized ? "A380X ENG START: CRANK / NORM / IGN START selector and FADEC start ready\n"
                                     : "A380X ENG START: selector not registered; engine start stays manual\n");
    return engs.initialized;
}

/* The engine left alone at 50 % does not run up: it falls back, or stands still for ENGS_WATCH_S. */
static int engs_fades(int i, float n2)
{
    if (n2 > engs.best_n2[i]) engs.best_n2[i] = n2;
    if (n2 < engs.best_n2[i] - ENGS_ALONE_SAG) return 1;
    if (engs.now - engs.watch_time[i] < ENGS_WATCH_S) return 0;
    int stands = n2 < engs.watch_n2[i] + ENGS_ALONE_GAIN;
    engs.watch_n2[i] = n2;
    engs.watch_time[i] = engs.now;
    return stands;
}

/* Several starters on one duct: when one of them does not gain speed, only the first keeps its air. */
static void engs_check_shared_air(const float *n2)
{
    int count = 0, first = -1, weak = 0;
    if (engs.now - engs.shared_time < ENGS_WATCH_S) return;
    engs.shared_time = engs.now;
    for (int i = 0; i < 4; ++i) if (engs.starter_on[i]) {
        ++count;
        if (first < 0 || engs.start_time[i] < engs.start_time[first]) first = i;
        if (engs.last_master[i] && n2[i] < ENGS_SHARED_BELOW && !(n2[i] >= engs.shared_n2[i] + ENGS_SHARED_GAIN)) weak = 1;
    }
    for (int i = 0; i < 4; ++i) engs.shared_n2[i] = n2[i];
    if (count < 2 || !weak) return;
    for (int i = 0; i < 4; ++i) if (i != first) engs_starter(i, 0);
    engs.no_pair = 1;
    XPLMDebugString("A380X ENG START: the bleed air does not turn two engines at once; they start one after the other\n");
}

/* A replay shows engines of the past, without a clock to rely on: starting are those whose starter turns and those that burn
 * and are not yet at idle. */
static void engs_recorded(void)
{
    float n2[4];
    int running[4], xp_starter[4] = {0};
    if (XPLMGetDatavf(engs.refs[ENGS_N2], n2, 0, 4) != 4 || XPLMGetDatavi(engs.refs[ENGS_RUNNING], running, 0, 4) != 4) return;
    if (engs.xp_starter) XPLMGetDatavi(engs.xp_starter, xp_starter, 0, 4);
    for (int i = 0; i < 4; ++i) engs.starting[i] = xp_starter[i] || (running[i] && n2[i] < ENGS_BELOW_IDLE_N2);
}

/* No starter turns for want of bleed air: the pilot reads why, once for every try. */
static void engs_tell_no_air(int engine, int apu_at_speed, float dt)
{
    char text[160], line[200];
    int ground = !engs.on_ground || XPLMGetDatai(engs.on_ground);
    engs.no_air_time += dt;
    if (engs.no_air_told || engs.no_air_time < ENGS_NO_AIR_S) return;
    engs.no_air_told = 1;
    snprintf(text, sizeof(text), "ENG %d %s", engine + 1,
             !ovhd_in.apu_avail ? ground ? "cannot start, no bleed air. Start the APU and switch APU BLEED on, or call the air starter on the flyPad"
                                         : "cannot start, no bleed air. Start the APU and switch APU BLEED on"
             : !ovhd_in.apu_bleed ? "cannot start, no bleed air. Switch APU BLEED on"
             : !apu_at_speed ? "waits for bleed air, the APU is still running up" : "cannot start, the bleed ducts are empty");
    if (a380x_efb_shown()) a380x_efb_tell(A380X_EFB_NOTICE, text);
    else XPLMSpeakString(text);
    snprintf(line, sizeof(line), "A380X ENG START: %s\n", text);
    XPLMDebugString(line);
}

static void engs_update(void)
{
    float n2[4], mixture[4], sim, dt = 0;
    int running[4], igniter[4], xp_starter[4] = {0}, sel;
    if (!engs.initialized) return;
    if (!plugin_enabled || XPLMGetDatai(engs.refs[ENGS_REPLAY])) {
        engs_release();
        if (plugin_enabled) engs_recorded();
        return;
    }
    sim = XPLMGetDataf(engs.refs[ENGS_SIM_TIME]);
    if (XPLMGetDatai(engs.refs[ENGS_PAUSED]) || !isfinite(sim) || sim < 0) return;
    if (engs.clock_valid) {
        float step = sim - engs.last_sim;
        if (step == 0) return;
        if (step < 0) { engs_release(); return; }
        if (step <= ENGS_MAX_STEP_S) dt = step;
    }
    engs.clock_valid = 1;
    engs.last_sim = sim;
    engs.now += dt;
    float now = engs.now;
    sel = engs_selector();
    if (XPLMGetDatavf(engs.refs[ENGS_N2], n2, 0, 4) != 4 ||
        XPLMGetDatavf(engs.refs[ENGS_MIXTURE], mixture, 0, 4) != 4 ||
        XPLMGetDatavi(engs.refs[ENGS_RUNNING], running, 0, 4) != 4 ||
        XPLMGetDatavi(engs.refs[ENGS_IGNITER], igniter, 0, 4) != 4) { engs_release(); return; }
    if (engs.xp_starter) XPLMGetDatavi(engs.xp_starter, xp_starter, 0, 4);
    /* FBW's APU AVAIL and native XP APU N1 are independent. A cold trace can have the
     * annunciator live with native N1 near 65%; asking for both starters then can
     * collapse the native duct. Check the duct on entry only (under-load pulses do not
     * override the physical starter); keep requiring APU speed and the valve once engaged. */
    float apu_n1 = XPLMGetDataf(engs.refs[ENGS_APU_N1]);
    float duct = XPLMGetDataf(engs.refs[ENGS_DUCT]);
    int apu_selected = ovhd_in.apu_avail && ovhd_in.apu_bleed;
    int apu_air = apu_selected && isfinite(apu_n1) && apu_n1 >= ENGS_APU_N_READY;
    int ground_air = XPLMGetDatai(engs.refs[ENGS_GROUND_AIR]) != 0;      /* the flyPad's air starter unit is connected */
    int duct_ready = isfinite(duct) && duct >= ENGS_DUCT_PRESENT;
    int turning = 0, feeding = 0, starved = -1;
    unsigned engine_air = 0;
    engs_check_shared_air(n2);
    for (int i = 0; i < 4; ++i) {
        if (running[i] && isfinite(n2[i]) && n2[i] >= ENGS_CUTOUT_N2) engine_air |= 1u << i;
        turning += engs.starter_on[i];
        feeding += engs.at_idle[i];
    }
    /* A fully spun-up native APU supplied a single starter but not two on the matched cold test. */
    int starters_max = (feeding >= 2 || ground_air) && !engs.no_pair ? 2 : 1;
    for (int i = 0; i < 4; ++i) {
        int master = isfinite(mixture[i]) && mixture[i] > 0.5f;
        int man = engs.man_start_pb[i] >= 0 && ovhd_in.pb[engs.man_start_pb[i]];
        int lit = (engine_air & (1u << i)) != 0;
        int air = ((apu_air || ground_air) && (duct_ready || engs.starter_on[i])) || (engine_air & ~(1u << i));
        int settled = dt > 0 && isfinite(engs.prev_n2[i]) && isfinite(n2[i]) &&
            fabsf(n2[i] - engs.prev_n2[i]) < ENGS_IDLE_RATE * dt;
        engs.prev_n2[i] = n2[i];
        if (!lit) engs.at_idle[i] = 0;
        if (lit && settled && n2[i] >= ENGS_IDLE_MIN_N2) engs.idle_dwell[i] += dt;
        else engs.idle_dwell[i] = 0;
        if (lit && !engs.at_idle[i] && (!engs.primed || engs.idle_dwell[i] >= ENGS_IDLE_DWELL_S)) {
            char line[180];
            engs.at_idle[i] = 1;
            engs.idle_time[i] = now;
            if (engs.automatic[i]) {
                snprintf(line, sizeof(line), "A380X ENG START: engine %d at idle (N2 %.1f %%) %.1f sim s after MASTER ON, "
                         "starter off after %.1f s\n", i + 1, n2[i], now - engs.master_time[i],
                         (engs.released[i] ? engs.release_time[i] : now) - engs.master_time[i]);
                XPLMDebugString(line);
            }
            engs.released[i] = engs.automatic[i] = 0;
        }
        int started = engs.at_idle[i];
        int want_starter = 0, want_igniter = 0;
        if (master != engs.last_master[i] || sel != engs.last_selector) engs.aborted[i] = engs.no_air_told = 0;   /* cycled: retry */
        if (master && !engs.last_master[i]) engs.master_time[i] = now;
        if (!master || !running[i] || sel != ENGS_IGN_START) engs.released[i] = 0;
        if (!master) engs.automatic[i] = 0;
        engs.last_master[i] = master;
        if (sel == ENGS_IGN_START) {
            if (started) want_igniter = 1;                                   /* continuous ignition */
            else if (master) {                                               /* automatic (or manual) start */
                want_starter = want_igniter = now - engs.master_time[i] >= ENGS_MASTER_DELAY_S || man;
                if (engs.released[i] && engs_fades(i, n2[i])) {
                    engs.released[i] = 0;
                    engs.hold_to_idle = 1;
                    /* It burns already and falls back: the air is for it, one that has just begun to turn waits. */
                    for (int k = 0; k < 4 && turning >= starters_max; ++k)
                        if (engs.starter_on[k] && !(n2[k] >= n2[i])) { engs_starter(k, 0); --turning; }
                    XPLMDebugString("A380X ENG START: the engine does not run up from 50 % N2 alone; the starters stay on until idle\n");
                } else if (lit && !engs.released[i] && !engs.hold_to_idle && engs.starter_on[i]) {
                    engs.released[i] = 1;                                    /* the start valve closes */
                    engs.release_time[i] = engs.watch_time[i] = now;
                    engs.best_n2[i] = engs.watch_n2[i] = n2[i];
                }
                if (engs.released[i]) want_starter = 0;
            }
            else if (man) want_starter = 1;                                  /* motoring before fuel */
        } else if (sel == ENGS_CRANK && man && !started) {
            want_starter = 1;                                                /* dry crank: no ignition */
        }
        if (want_starter && !air) {                                         /* no bleed air: no rotation */
            if (starved < 0 && !engs.aborted[i]) starved = i;
            want_starter = 0;
            if (!started) want_igniter = 0;
        }
        if (want_starter && engs.starter_on[i] && now - engs.start_time[i] > ENGS_TIMEOUT_S) engs.aborted[i] = 1;
        if (engs.aborted[i]) want_starter = want_igniter = 0;
        /* A turning starter keeps its air until it releases. A queued request cannot spend its
         * engagement timeout yet. */
        if (want_starter && !engs.starter_on[i]) {
            if (turning >= starters_max) want_starter = want_igniter = 0;
            else {
                ++turning;
                engs.start_time[i] = now;
                engs.shared_time = now - (ENGS_WATCH_S - ENGS_SHARED_FROM_S);    /* the first look only takes the speeds */
                for (int k = 0; k < 4; ++k) engs.shared_n2[k] = -ENGS_SHARED_GAIN;
            }
        }
        engs_starter(i, want_starter);
        if (engs.starter_on[i] && master) engs.automatic[i] = 1;
        if (!started && (engs.starter_on[i] || xp_starter[i])) { engs.starting[i] = 1; engs.turned_time[i] = now; }
        else if (!running[i] || engs.aborted[i] || (started ? now - engs.idle_time[i] > ENGS_AVAIL_S
                                                            : now - engs.turned_time[i] > ENGS_RUN_UP_S)) engs.starting[i] = 0;
        if (want_igniter && !igniter[i]) {
            int on = 1;
            XPLMSetDatavi(engs.refs[ENGS_IGNITER], &on, i, 1);
            engs.igniter_set[i] = 1;
        } else if (!want_igniter && engs.igniter_set[i]) {
            int off = 0;
            XPLMSetDatavi(engs.refs[ENGS_IGNITER], &off, i, 1);
            engs.igniter_set[i] = 0;
        }
    }
    if (starved < 0) engs.no_air_time = 0;
    else engs_tell_no_air(starved, apu_air, dt);
    engs.primed = 1;
    engs.last_selector = sel;
}

/* ENG MASTER FAULT light (a380x_cockpit_feedback.inc): the start was aborted (timeout). */
static int engs_start_fault(int engine)
{
    return engs.initialized && engine >= 0 && engine < 4 && engs.aborted[engine];
}

/* On the way to idle, turned by the starter or already without it. At idle, or ENGS_RUN_UP_S after the starter, this ends. */
static int engs_running_up(int engine)
{
    return engs.initialized && engine >= 0 && engine < 4 && engs.starting[engine] && !engs.at_idle[engine];
}

static void engs_shutdown(void)
{
    if (engs.initialized) engs_release();
    if (engs.out) XPLMUnregisterDataAccessor(engs.out);
    memset(&engs, 0, sizeof(engs));
}
