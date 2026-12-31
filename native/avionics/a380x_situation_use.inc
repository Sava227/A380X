/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_situation_use.inc: loads a situation (docs/SITUATIONS.md; the order of the steps: a380x_situation_load.h). Included by
 * a380x_situation.inc.
 * Nothing is changed before the whole file has been read and tried, the way back is on the disk and X-Plane has begun the new
 * flight at the saved place. Each ending gives back what was borrowed from X-Plane (sit_release). */

/* ---- the file ---- */
static const SitSection *sit_sec(const char *tag)
{
    int i;
    for (i = 0; i < sit.secs; ++i) if (!strcmp(sit.sec[i].tag, tag)) return &sit.sec[i];
    return NULL;
}
static double sit_d(const char *name, double fallback)
{
    const SitSection *s = sit_sec("VALUES");
    return s ? sit_value_d(s->p, s->n, name, fallback) : fallback;
}
static int sit_v(const char *name, int count, SitNamed *v)   /* at least so many numbers */
{
    const SitSection *s = sit_sec("VALUES");
    return s && sit_value_find(s->p, s->n, name, v) && v->kind != 'b' && (int)v->count >= count;
}
static float sit_f(const char *name)
{
    SitNamed v;
    return sit_v(name, 1, &v) ? (float)sit_value_num(&v, 0, 0.0) : 0.0f;
}
static void sit_ran(int on[4])   /* the engines that ran when the file was written */
{
    SitNamed v;
    const int known = sit_v("sim/flightmodel/engine/ENGN_running", 4, &v);
    uint32_t k;
    for (k = 0; k < 4; ++k) on[k] = !known || fabs(sit_value_num(&v, k, 1.0)) > 0.5;
}
static void sit_forget(void)
{
    free(sit.file); sit.file = NULL;
    sit_read_free(&sit.av); sit_read_free(&sit.efb);
    sit.secs = 0;
}
static const char *sit_try(SitRead *r, const SitModule *m, const char *tag)   /* why not; NULL: it fits */
{
    const SitSection *s = sit_sec(tag);
    SitReport rep;
    SitIn in = {0};
    char text[200];
    if (!s) return "The file is not complete";
    in.p = s->p; in.n = s->n;
    if (!sit_read_parse(r, &in, m->name)) return "The file is damaged";
    sit_read_try(r, m, &rep);
    if (rep.missing_fields || rep.unknown_blocks || rep.rejected_blocks) {
        snprintf(text, sizeof text, "%s of another version: %d parts, %d values not in the file, %d parts unknown, %d too big (%s)",
                 tag, rep.blocks, rep.missing_fields, rep.unknown_blocks, rep.rejected_blocks, rep.first_rejected);
        sit_log(text);
    }
    return rep.rejected_blocks || !rep.blocks ? "The file is from another version of the aircraft and does not fit" : NULL;
}
static const char *sit_read_file(const char *name)   /* everything is read and tried; NULL: ready. It changes nothing */
{
    char path[SIT_PATH_ROOM];
    const char *why;
    size_t n;
    sit_forget();
    if (!sit_path(sit.job.folder, name, SIT_END, path) || !(sit.file = sit_disk_read(path, &n))) return "The file cannot be read";
    sit.secs = sit_file_parse(sit.file, n, sit.head, sizeof sit.head, sit.sec);
    if (sit.secs == SIT_NO_FILE) return "This is not a situation of the A380";
    if (sit.secs == SIT_NEWER) return "The file was made by a newer version of the aircraft";
    if (sit.secs < 0) return "The file is damaged";
    if ((why = sit_try(&sit.av, &av_module, "AVIONICS")) != NULL) return why;
    if ((why = sit_try(&sit.efb, a380x_efb_situation_module(), "TABLET")) != NULL) return why;
    sit.lat = sit_d("place/lat", 99.0); sit.lon = sit_d("place/lon", 999.0); sit.elev = sit_d("place/elev", 0.0);
    if (fabs(sit.lat) > 90.0 || fabs(sit.lon) > 360.0 || fabs(sit.elev) > 30000.0) return "The file is damaged";
    sit.place.psi = sit_d("place/psi", 0.0); sit.place.theta = sit_d("place/theta", 0.0); sit.place.phi = sit_d("place/phi", 0.0);
    sit.place.air[0] = sit_d("place/north", 0.0); sit.place.air[1] = sit_d("place/east", 0.0); sit.place.air[2] = sit_d("place/down", 0.0);
    sit.pqr[0] = sit_d("place/p", 0.0); sit.pqr[1] = sit_d("place/q", 0.0); sit.pqr[2] = sit_d("place/r", 0.0);
    sit.ias = sit_d("place/ias", 0.0);
    sit.on_ground = sit_d("place/ground", 1.0) > 0.0;
    if (!sit.on_ground && sit_dot(sit.place.air, sit.place.air) > 400.0 * 400.0) return "The file is damaged";
    snprintf(sit.loading, sizeof sit.loading, "%s", name);
    return NULL;
}

/* ---- the aircraft in its place ---- */
static int sit_path_held(void)   /* somebody has the aircraft: a pushback, a slew, a positioning tool */
{
    int on = 0;
    if (sit.ref[SR_PATH]) XPLMGetDatavi(sit.ref[SR_PATH], &on, 0, 1);
    return on != 0;
}
static void sit_path_set(int on) { if (sit.ref[SR_PATH]) XPLMSetDatavi(sit.ref[SR_PATH], &on, 0, 1); }
static void sit_path_free(void) { if (sit.holds) { sit_path_set(0); sit.holds = 0; sit.check_hold = 1; } }
static void sit_release(void)   /* every ending of a load, and a plugin that is switched off */
{
    sit_path_free();
    if (sit.fbw_wait) { wasm_send_lvar("A32NX_AIRCRAFT_PRESET_QUICK_MODE", 0.0); sit.fbw_wait = 0; }
}
static void sit_hold(int let_go)   /* in place with the saved attitude; let_go: from here with the saved speed through today's air */
{
    SitAxes a;
    double x, y, z, psi, theta, phi, v[3], q[4];
    float qf[4];
    int i;
    XPLMWorldToLocal(sit.lat, sit.lon, sit.elev, &x, &y, &z);              /* every frame: the origin moves with the scenery */
    sit_axes(&a, XPLMWorldToLocal, sit.lat, sit.lon, sit.elev);
    sit_motion_load(&sit.place, &a, &psi, &theta, &phi, v, q, sr(SR_WIND_DIR), sr(SR_WIND_MS));
    if (!let_go) { sit_path_set(1); sit.holds = 1; }
    sr_set(SR_X, x); sr_set(SR_Y, y); sr_set(SR_Z, z);
    sr_set(SR_PSI, psi); sr_set(SR_THETA, theta); sr_set(SR_PHI, phi);
    for (i = 0; i < 4; ++i) qf[i] = (float)q[i];
    if (sit.ref[SR_QUAT]) XPLMSetDatavf(sit.ref[SR_QUAT], qf, 0, 4);
    sr_set(SR_VX, v[0]); sr_set(SR_VY, v[1]); sr_set(SR_VZ, v[2]);
    sr_set(SR_P, sit.pqr[0]); sr_set(SR_Q, sit.pqr[1]); sr_set(SR_R, sit.pqr[2]);
    if (let_go) sit_path_free();
}

/* The flight law of an aircraft that is held adds up what no elevator can take away, for up to 40 s and with a stick that is not
 * in the middle: it would be let go with the elevator at its stop and the trim run off. So both stand as in the file in every such
 * frame. And controls that do not move now are no proof that X-Plane does not take the law's orders (fctl_check_way). */
static void sit_law_rests(int let_go)
{
    if (sit.way) { fctl.way = sit.way - 1; fctl.way_proved = 1; }
    fctl.miss_s = 0.0;
    if (let_go) fctl.park_s = 0.0;
    if (!sit.load.settled) return;                               /* the file has not been used yet */
    fctl.core = sit.law;
    if (fctl.raw[FCTLR_TRIM] && !wasm_owned(A380X_WASM_OWNS_PITCH_TRIM)) XPLMSetDataf(fctl.raw[FCTLR_TRIM], sit.trim);
}

/* ---- X-Plane begins the flight ---- */
typedef int (*SitInitFlight)(const char *json);
static char sit_reason[300];
static void sit_xplane_says(const char *text) { snprintf(sit_reason, sizeof sit_reason, "%s", text ? text : ""); }   /* no XPLM call in here */
static SitInitFlight sit_init_flight(void) { return (SitInitFlight)XPLMFindSymbol("XPLMInitFlight"); }
static void *sit_library;             /* these two outlive a stop of the plugin inside the start (sit_library_hold) */
static int sit_inside;
static int sit_ask_xplane(SitInitFlight init, const char *json)
{
    int answer;
    if (!sit_library) sit_library = sit_library_hold();
    sit_inside = 1;
    answer = init(json);
    sit_inside = 0;
    return answer;
}
static void sit_ref_text(int k, char *out, int size)
{
    int n = sit.ref[k] ? XPLMGetDatab(sit.ref[k], out, 0, size - 1) : 0;
    out[n > 0 && n < size ? n : 0] = 0;
    out[size - 1] = 0;
}
/* 1: it begins. X-Plane may send its messages from inside, or stop this plugin and load it again: then nothing of the load is there
 * any more when the start returns, and the phase is another one. */
static int sit_start_flight(void)
{
    static char json[SIT_START_ROOM];
    const SitSection *s = sit_sec("VALUES");
    const SitInitFlight init = sit_init_flight();
    SitStartWith with = {1, 1, 1};
    SitStart what;
    char aircraft[600] = "", livery[600] = "", text[400];
    int answer, asked = 0, begins = 0;
    if (!init || !s) return 0;
    sit_ref_text(SR_ACF, aircraft, sizeof aircraft); sit_ref_text(SR_LIVERY, livery, sizeof livery);
    memset(&what, 0, sizeof what);
    what.aircraft = aircraft; what.livery = livery; what.on_ground = sit.on_ground;
    what.lat = sit.lat; what.lon = sit.lon; what.elev = sit.elev; what.place = &sit.place;
    what.values = s->p; what.n = s->n;
    sit_note_leave(sit.job.folder, sit.loading, sit_process(), XPLMGetElapsedTime());
    for (;;) {
        if (!sit_start_text(json, sizeof json, &what, &with)) break;
        sit.real_weather = !with.weather && sit_start_own_weather(&what);
        answer = sit_ask_xplane(init, json);
        if (answer != 0 && sit.load.phase == SIT_START && !asked) {      /* once more, only to hear why: X-Plane tells it to an error callback */
            asked = 1;
            XPLMSetErrorCallback(sit_xplane_says);
            answer = sit_ask_xplane(init, json);
        }
        if ((begins = answer == 0 || sit.load.phase != SIT_START) != 0) break;
        snprintf(text, sizeof text, "X-Plane refused the start (answer %d): %s", answer, sit_reason[0] ? sit_reason : "no reason given");
        sit_log(text);
        sit_reason[0] = 0;
        if (!sit_start_next(&with, &what, answer)) break;
    }
    if (asked) XPLMSetErrorCallback(NULL);                               /* as long as it is there it may cost time */
    if (!begins) sit_note_gone(sit.job.folder);
    return begins;
}

/* ---- the steps ---- */
static void sit_guard(void)   /* what the plugin does at a new flight must not happen while one is loaded */
{
    if (eln.spawn_checks > 0) sit.spawn = 1;
    eln.since_load = 0.0; eln.fbw_main_seen = 0; eln.fbw_main_lost_s = 0.0; eln.spawn_checks = fmsa_new_place = 0;      /* no RAT, no cold and dark, the FMS as saved */
    a380x_efb_situation_hold();                                                      /* no fuel of the last flight, no pause at T/D */
    glare_stop_audio();                                                              /* no chime for a system that is still coming up: it began in this frame */
}
static void sit_unguard(void)   /* ended without the file: cold and dark or ready is decided for the flight that is there now */
{
    if (sit.spawn) { eln.spawn_checks = 90; fmsa_new_flight(); }
    sit.spawn = 0;
}
/* FlyByWire's own machines in a session that began cold: an inertial reference never aligns while the aircraft moves, and the APU
 * takes START as an edge only (A380XWasm/systems.lua, apu_inputs). In the quick mode of FlyByWire's own presets the references
 * are aligned at once (2 s for their start) and the APU is there as soon as its flap is open. */
static void sit_fbw(double dt)
{
    const int start = eln.apu.state == A380X_PW980_RUNNING && wasm_get_lvar("A32NX_OVHD_APU_START_PB_IS_AVAILABLE", 1.0) < 0.5;
    sit.fbw_t += dt;
    if (!wasm_owned(A380X_WASM_OWNS_ELECTRICS) || sit.fbw_t > 90.0 || (!start && sit.fbw_t > 5.0)) {
        if (sit.fbw_wait) wasm_send_lvar("A32NX_AIRCRAFT_PRESET_QUICK_MODE", 0.0);
        sit.fbw_wait = 0;
        return;
    }
    wasm_send_lvar("A32NX_AIRCRAFT_PRESET_QUICK_MODE", 1.0);
    if (start) wasm_send_lvar("A32NX_OVHD_APU_START_PB_IS_ON", 1.0);
    sit.fbw_wait = 1;
}
static void sit_seen(void)   /* X-Plane's switches as they are now are no new order of the pilot (elec_adopt_stock) */
{
    int n, v[8] = {0};
    if (!elec_raw[EL_BATTERY_ON] || !elec_raw[EL_GENERATOR_ON]) return;
    XPLMGetDatavi(elec_raw[EL_BATTERY_ON], v, 0, 4);
    for (n = 0; n < 4; ++n) {
        int slot = elec_battery_slot(elec_battery_control[n]);
        if (slot >= 0) elec_io.seen_battery[slot] = v[slot] != 0;
    }
    XPLMGetDatavi(elec_raw[EL_GENERATOR_ON], v, 0, 4);
    for (n = 0; n < 4; ++n) elec_io.seen_generator[n] = v[n] != 0;
    elec_io.seen_apu_gen = elec_raw_int(EL_APU_GEN_ON) != 0; elec_io.seen_gpu = elec_raw_int(EL_GPU_ON) != 0;
}
/* After the blocks: pointers inside them, and everything that would look like a change made by somebody else. */
static void sit_fixups(void)
{
    const A380XNavCycle *c = fmsa_nav ? a380x_nav_cycle(fmsa_nav) : NULL;
    char airac[16] = "";
    int i;
    fws_ecl_relink(&fwsa_fws.ecl, &fwsa_fws.lists);
    a380x_fms_relink(&fmsa_fms);
    sit_text(sit.head, "airac", airac, sizeof airac);
    if (fmsa_fpln && c && c->valid && strcmp(airac, c->airac))                       /* other navigation data than in the file */
        for (i = 0; i < A380X_PLAN_COUNT; ++i) a380x_fpln_recompute(fmsa_fpln, i);
    fmsa_nav_seq = fmsa_fms.out.nav_request_seq;                                     /* no old radio request is carried out */
    eln.spawn_checks = sit.spawn = 0;
    sit_seen();
    hyda.reseed = 0; hyda.prev_valid = 0;                                            /* pressures stay, no edge of doors and levers */
    if (!sit.load.cockpit) for (i = 0; i < A380X_THRUST_ENGINES; ++i) thr.core.dirty[i] = 1;     /* the levers go to X-Plane */
    if (flp.raw[FLP_RAW_HANDLE]) {                                                   /* read back: a difference would be a lever on the desk */
        XPLMSetDataf(flp.raw[FLP_RAW_HANDLE], flp.written);
        flp.written = XPLMGetDataf(flp.raw[FLP_RAW_HANDLE]); flp.synced = 1;
    }
    if (spb.raw[SPB_RAW_HANDLE]) {
        XPLMSetDataf(spb.raw[SPB_RAW_HANDLE], spb.written);
        spb.written = XPLMGetDataf(spb.raw[SPB_RAW_HANDLE]); spb.synced = 1; spb.after_replay = 0;
    }
    fctl.asked_valid = 0; fctl.tail_history = 0;                                     /* the law begins without a step */
    efis_options_off = 0.0f; efis_flypad.unit_state = EFIS_UNIT_DONE;
    efis_sync_side(0); efis_sync_side(1);
    ovhd_push_ann_lt();
    lighting_sync_flood(0); lighting_sync_flood(3);
    xwb_btv_init(&btva.b); btva.last_mode = XWB_OFF;                                 /* armed again from the knob, runway and exit */
    engs_release();
    aurals_reset(); fbs_reset_state();
}
static void sit_apu(void)   /* X-Plane's own APU (sound, bleed) ran and the new flight has put it out: START once more */
{
    const int run = sit_value_index("sim/cockpit/engine/APU_running"), sw = sit_value_index("sim/cockpit2/electrical/APU_starter_switch");
    if (run < 0 || sw < 0 || !sit.value_ref[run] || !sit.value_ref[sw] || sit_f(sit_values[run].name) < 0.5f) return;
    if (sit_ref_num(sit.value_ref[run], 0) < 0.5) XPLMSetDatai(sit.value_ref[sw], 2);
}
static void sit_cabin(void)   /* the cabin altitude can only be written while X-Plane does not compute it */
{
    const double was = sr(SR_OVR_CABIN);
    if (!sit.ref[SR_OVR_CABIN]) return;
    sr_set(SR_OVR_CABIN, 1.0);
    sr_set(SR_CABIN_FT, sit_d("cabin/ft", 0.0)); sr_set(SR_CABIN_FPM, sit_d("cabin/fpm", 0.0));
    sr_set(SR_OVR_CABIN, was);
}
static void sit_clock(void)   /* the start sets date and time; this is for a computer clock that still has them, or a short start */
{
    const double day = sit_d("time/day", -1.0), second = sit_d("time/second", -1.0);
    double late = sr(SR_ZULU_S) - second;
    if (day < 0.0 || day > 365.0 || second < 0.0 || second >= 86400.0 || !sit.ref[SR_ZULU_DAY] || !sit.ref[SR_ZULU_S]) return;
    if (lround(sr(SR_ZULU_DAY)) == lround(day) && late > -30.0 && late < 180.0) return;     /* it has run on during the load */
    sr_set(SR_CLOCK_PC, 0.0);
    sr_set(SR_ZULU_DAY, day); sr_set(SR_ZULU_S, second);
}
static void sit_one_value(const SitNamed *v, int last)
{
    const int full = !sit.load.cockpit, k = sit_value_index(v->name);
    char text[256];
    double f[3];
    int n;
    if (k >= 0) {
        const char use = sit_values[k].use;
        if (use == 'C' || (full && (use == 'L' || use == 'F' || (use == 'A' && !last)))) sit_ref_load(sit.value_ref[k], v);
        return;
    }
    if (!strncmp(v->name, "failure/", 8)) {
        if (last || !full || v->kind != 'd' || v->count != 3) return;
        memcpy(f, v->p, sizeof f);
        n = a380x_failure_find(atoi(v->name + 8));
        if (n < 0) return;
        if (f[0] > 0.0) a380x_failure_set(n, 1);
        if (f[1] > 0.0 && f[1] < 100.0 && isfinite(f[2])) a380x_failure_arm(n, (int)f[1], (float)f[2]);
        return;
    }
    for (n = 0; n < ARRAY_LEN(sit_doors); ++n) if (!strcmp(v->name, sit_doors[n])) sit_ref_load(XPLMFindDataRef(v->name), v);
    if (v->kind != 'b' || v->count >= sizeof text) return;
    memcpy(text, v->p, v->count); text[v->count] = 0;
    if (!strncmp(v->name, "deselected/", 11)) a380x_mfd_position_set_deselected(atoi(v->name + 11), text);
    else if (!strcmp(v->name, "monitor/0")) a380x_mfd_position_set_monitor_fix(text, sit_d("monitor/lat", 0.0), sit_d("monitor/lon", 0.0));
    else if (last && !strncmp(v->name, "mfd/", 4) && (n = atoi(v->name + 4)) >= 0 && n < MFD_SIDE_COUNT) a380x_mfd_navigate(&mfda_mfd, (MfdSide)n, text);
}
/* First X-Plane's values, then our blocks: they agreed when the file was written. The other way round every part of the
 * plugin would see a change from outside. last: the second use, the flight goes on from it. */
static void sit_use(int last)
{
    const SitSection *s = sit_sec("VALUES"), *p = sit_sec("AUTOPILOT");
    SitIn in = {0};
    SitNamed v;
    int k;
    if (!s) return;
    if (!last && !sit.load.cockpit) { a380x_failures_repair_all(); sit_clock(); }
    for (k = 0; k < 6; ++k) a380x_mfd_position_set_deselected(k, "");
    a380x_mfd_position_set_monitor_fix(NULL, 0.0, 0.0);
    a380x_mfd_fpln_set_ett(sit_d("ett", NAN));
    in.p = s->p; in.n = s->n;
    while (sit_value_next(&in, &v)) sit_one_value(&v, last);
    sit_apu();
    if (!last && !sit.load.cockpit) sit_cabin();
    sit_read_apply(&sit.av, &av_module);
    sit_read_apply(&sit.efb, a380x_efb_situation_module());
    sit_fixups();
    if (last && p && p->n && sit_afs_there()) {
        XPLMSetDatab(sit.afs_ref, (void *)(uintptr_t)p->p, 0, (int)p->n);
        sit.ap_off = !XPLMGetDatai(sit.afs_ref);
    }
    a380x_efb_situation_done();
}
static void sit_spool(void)   /* engines that did not come up by themselves */
{
    const SitSection *s = sit_sec("VALUES");
    SitIn in = {0};
    SitNamed v;
    int k;
    if (!s) return;
    in.p = s->p; in.n = s->n;
    while (sit_value_next(&in, &v)) if ((k = sit_value_index(v.name)) >= 0 && sit_values[k].use == 'E') sit_ref_load(sit.value_ref[k], &v);
}

/* ---- is it there? ---- */
static int sit_near(int ref, const char *name, int count, double within, const int *only)   /* the first numbers of an array against the file */
{
    SitNamed v;
    int i;
    if (!sit.ref[ref] || !sit_v(name, count, &v)) return 1;
    for (i = 0; i < count; ++i) if ((!only || only[i]) && fabs(sit_ref_num(sit.ref[ref], i) - sit_value_num(&v, (uint32_t)i, 0.0)) > within) return 0;
    return 1;
}
static int sit_engines(void)   /* the engines that ran are up again; one that stood or was running down is not waited for */
{
    int on[4];
    sit_ran(on);
    return sit_near(SR_N1, "sim/flightmodel/engine/ENGN_N1_", 4, 5.0, on);
}
static int sit_surfaces(double dt)   /* gear and flaps are where they were; saved on their way: they have come to a stop */
{
    float now[7] = {0};
    int i, moved = 0;
    for (i = 0; i < 5; ++i) now[i] = (float)sit_ref_num(sit.ref[SR_GEAR], i);
    now[5] = (float)sr(SR_FLAPS); now[6] = (float)sr(SR_SLATS);
    for (i = 0; i < 7; ++i) { if (fabsf(now[i] - sit.moving[i]) > 1e-4f) moved = 1; sit.moving[i] = now[i]; }
    sit.still = moved ? 0.0 : sit.still + dt;
    return sit.still > 5.0 || (sit_near(SR_GEAR, "gear", 5, 0.02, NULL) && fabsf(now[5] - sit_f(sit_ref_names[SR_FLAPS])) < 0.02f &&
                               fabsf(now[6] - sit_f(sit_ref_names[SR_SLATS])) < 0.02f);
}
static void sit_look(SitLoadIn *in, double dt)
{
    memset(in, 0, sizeof *in);
    in->dt = dt;
    in->paused = sr(SR_PAUSED) > 0; in->replay = sr(SR_REPLAY) > 0;
    in->again = sit.again; sit.again = 0;
    in->here = sit_distance_m(sit.lat, sit.lon, sr(SR_LAT), sr(SR_LON)) < (sit.on_ground ? 2000.0 : 20000.0);
    in->scenery_busy = sr(SR_BUSY) > 0;
    in->ias_error_kt = sr(SR_IAS) - sit.ias;
    in->power = !wasm_owned(A380X_WASM_OWNS_ELECTRICS) || sit.on_ground || wasm_get_lvar("A32NX_ELEC_AC_1_BUS_IS_POWERED", 1.0) > 0.5 ||
                wasm_get_lvar("A32NX_ELEC_AC_4_BUS_IS_POWERED", 1.0) > 0.5;
    in->engines = sit_engines();
    in->surfaces = sit_surfaces(in->paused || in->replay ? 0.0 : dt);
    in->map = center_right.ab.mode != A380X_AB_BTV || btva.b.rwy != NULL || sit.load.t > 10.0;   /* no data for that airport: go on without BTV */
}

/* ---- the load ---- */
static int sit_levers(char *out, size_t size)   /* a throttle on the desk stands somewhere else: it takes the levers with its first movement */
{
    const double t = thr.core.lever[0].value;
    const char *d = t < 1.0 ? "IDLE" : fabs(t - A380X_TLA_CL) < 1.0 ? "CL" : fabs(t - A380X_TLA_FLX) < 1.0 ? "FLX/MCT" : t > A380X_TLA_TOGA - 1.0 ? "TOGA" : NULL;
    char between[16];
    if (!d) { snprintf(between, sizeof between, "%d %%", (int)(100.0 * t / A380X_TLA_TOGA + 0.5)); d = between; }
    return snprintf(out, size, ". Thrust levers at %s. Your own throttle has not moved: put it there too", d);
}
static void sit_give_up(const char *text)
{
    sit_release(); sit_unguard();
    sit_note_gone(sit.job.folder);
    sit_forget();
    sit.load.phase = SIT_IDLE;
    sit_say(A380X_EFB_NOTICE, text);
}
static void sit_close_pages(void)   /* open revisions and a running preset hold numbers of the old plan; a warning belongs to that flight */
{
    int i;
    for (i = 0; i < MFD_SIDE_COUNT; ++i) a380x_mfd_navigate(&mfda_mfd, (MfdSide)i, "fms/data/status");
    a380x_preset_cancel(&eln.preset);
    aurals_reset();                                               /* flight_loop starts none in a load, and nobody would stop this one */
}
static void sit_start(void)
{
    char text[200];
    int ok;
    sit.again = sit.crashed = 0;
    sit.way = fctl.way_proved ? fctl.way + 1 : 0;
    ok = sit_start_flight();
    if (sit.load.phase != SIT_START) return;                       /* the plugin was stopped or loaded again from inside: nothing more here */
    sit_load_started(&sit.load, ok);
    if (!ok) { sit_give_up("X-Plane did not start the flight. Nothing has changed"); return; }
    sit_close_pages();
    sit_guard();
    snprintf(text, sizeof text, "Loading %s: waiting for the scenery", sit.loading);
    sit_status(text); sit_log(text);
}
static void sit_end(void)
{
    char text[sizeof sit.status];
    int n;
    sit_note_gone(sit.job.folder);
    eln.since_load = 10.0;
    sit.automatic.since = 0.0;
    if (!sit.load.cockpit) sit.flown = !sit.on_ground;
    n = snprintf(text, sizeof text, "%s: %s", sit.load.cockpit ? "Cockpit loaded" : "Loaded", sit.loading);
    if (!sit.on_ground && !sit.load.cockpit) n += sit_levers(text + n, sizeof text - (size_t)n);      /* first: sit_say shortens from the end */
    if (sit.ap_off) n += snprintf(text + n, sizeof text - (size_t)n, ". Autopilot off: the file is from another version");
    if (sit.real_weather) n += snprintf(text + n, sizeof text - (size_t)n, ". X-Plane stays with its real weather");
    if (sit.load.late) snprintf(text + n, sizeof text - (size_t)n, ". A system was not ready in time: look at the ECAM");
    sit_forget();
    sit_say(A380X_EFB_NOTICE, text);
    if (sit.pause_again && !sit.load.cockpit && sr(SR_PAUSED) <= 0 && sit.pause_on) XPLMCommandOnce(sit.pause_on);
}
static void sit_load_frame(double dt)
{
    char text[200];
    SitLoadIn in;
    int o, was, waits;
    if (sit.load.phase == SIT_START) { sit_start(); return; }
    if (sit.crashed && sit.load.phase != SIT_SCENERY && !sit.load.cockpit) { sit_give_up("Load ended: the aircraft has crashed"); return; }
    sit.crashed = 0;
    sit_look(&in, dt);
    was = sit.load.phase;
    o = sit_load_step(&sit.load, &in);
    if (o & SIT_DO_GIVE_UP) {
        sit_give_up(sit.load.why == SIT_NOT_THERE ? "X-Plane did not put the aircraft at the saved place. Nothing was loaded"
                    : sit.load.why == SIT_OTHER_FLIGHT ? "Load ended: another flight has begun"
                    : "Load ended: it took too long. Please try again");
        return;
    }
    if (o & SIT_DO_GUARD) sit_guard();
    if (o & SIT_DO_CLOSE) sit_close_pages();
    if (o & SIT_DO_RUN && sit.pause_again && sr(SR_PAUSED) > 0 && sit.pause_off) XPLMCommandOnce(sit.pause_off);
    if (o & (SIT_DO_HOLD | SIT_DO_LET_GO)) sit_hold((o & SIT_DO_LET_GO) != 0);
    else sit_path_free();                                         /* no order: it is X-Plane's again, whatever has happened */
    if (o & SIT_DO_SPOOL) sit_spool();
    if (o & SIT_DO_USE) {
        sit_use(0); sit_guard();                                  /* the saved clocks of the network must not run for a frame */
        sit.law = fctl.core; sit.trim = fctl_rawf(FCTLR_TRIM);
    }
    if (o & (SIT_DO_HOLD | SIT_DO_LET_GO)) sit_law_rests((o & SIT_DO_LET_GO) != 0);
    if (o & SIT_DO_USE_AGAIN) sit_use(1);
    if (o & SIT_DO_END) { sit_end(); return; }
    if (sit.load.cockpit) return;
    waits = in.replay ? 2 : in.paused;
    if (sit.load.phase == SIT_SETTLE || sit.load.phase == SIT_FLY) sit_fbw(waits ? 0.0 : dt);
    if (sit.load.phase == SIT_SETTLE && (was != SIT_SETTLE || waits != sit.waits)) {
        snprintf(text, sizeof text, "Loading %s: %s", sit.loading, waits > 1 ? "goes on after the replay" : waits ? "goes on when X-Plane is not paused" : "the systems come up");
        sit_status(text);
    }
    sit.waits = waits;
}
static void sit_load_stop(void)   /* the plugin is switched off in the middle of a load */
{
    const int start = sit.load.phase == SIT_START || sit.load.phase == SIT_SCENERY;
    sit_release(); sit_unguard();
    if (!start) sit_note_gone(sit.job.folder);                    /* else X-Plane loads the aircraft for the start: go on after it */
    sit.load.phase = SIT_IDLE;
    sit_forget();
    sit_log(start ? "stopped while X-Plane starts the flight" : "load ended: the plugin was switched off");
}
static void sit_note_look(void)   /* is there a load to go on with? Used by the first frame */
{
    if (!sit_note_take(sit.job.folder, sit_process(), XPLMGetElapsedTime(), sit.next, sizeof sit.next)) sit.next[0] = 0;
}
static void sit_load_check(void)   /* first in every frame */
{
    const char *why;
    char name[SIT_NAME_ROOM], text[200];
    if (sit_library && !sit_inside) { sit_library_let_go(sit_library); sit_library = NULL; }
    if (sit.check_hold) {
        sit.check_hold = 0;
        if (sit_path_held()) sit_say(A380X_EFB_NOTICE, "Another plugin holds the aircraft in its place");
    }
    if (sit.look_for_note) { sit.look_for_note = 0; sit_note_look(); }
    if (!sit.next[0] || sit_loading()) return;
    memcpy(name, sit.next, sizeof name);
    sit.next[0] = 0;
    why = sit_read_file(name);
    if (why) { sit_forget(); snprintf(text, sizeof text, "Not loaded: %s. %s", name, why); sit_say(A380X_EFB_NOTICE, text); return; }
    snprintf(text, sizeof text, "Loading %s: X-Plane has loaded the aircraft again, going on", name);
    sit_status(text); sit_log(text);
    sit.fbw_t = sit.still = 0.0; sit.crashed = sit.waits = sit.real_weather = sit.pause_again = sit.ap_off = sit.spawn = 0;
    sit_load_resume(&sit.load, !sit.on_ground);
    sit_close_pages();
}
static const char *sit_no_load(int cockpit)   /* after the file has been read: why it cannot be used now */
{
    int on[4], k, run;
    if (!cockpit) {
        if (!sit_init_flight()) return "This needs X-Plane 12.4 or later. Only the cockpit can be loaded";
        if (sit_path_held()) return "Another plugin moves the aircraft (pushback or slew). End that first";
        return !sit.on_ground && (!(sit.type[SR_PATH] & xplmType_IntArray) || !XPLMCanWriteDataRef(sit.ref[SR_PATH]))
               ? "This X-Plane cannot hold the aircraft in the air" : NULL;
    }
    if (sr(SR_GROUND) <= 0) return "The cockpit alone can only be loaded on the ground";
    if (sr(SR_GS) > 1.0) return "Stop the aircraft first";
    if (!sit.on_ground) return "This flight was saved in the air: load all of it";
    sit_ran(on);
    run = sit_value_index("sim/flightmodel/engine/ENGN_running");
    for (k = 0; run >= 0 && k < 4; ++k)
        if (!on[k] && sit_ref_num(sit.value_ref[run], k) > 0.5) return "Your engines run, but in the file they are off. Shut them down first";
    return NULL;
}
/* "Load the cockpit only": the thrust levers do not move, and what is broken stays as it is now. */
static const char *const sit_stay[] = {"thr.core", "eln.fail", "elec_io.fault_input", "ovhd_in.fault", "hyda.fail_edp", "hyda.fail_emp",
                                       "hyda.fail_emp_ovht", "hyda.fail_rsvr_ovht", "hyda.fail_leak", "hyda.fail_air_leak"};
static const char *sit_way_back(void)   /* the flight of now goes into a file of its own; NULL: done, or there is nothing to keep */
{
    const char *why;
    if (!sit_worth() || sit_no_save()) return NULL;                /* after a crash there is nothing to go back to */
    snprintf(sit.job.never, sizeof sit.job.never, "%s", sit.loading);
    why = sit_save("", SIT_TURN_BEFORE, 1, 1);
    sit.job.never[0] = 0;                                          /* later that file takes its turn again */
    return why ? "The present flight cannot be saved first (disk full?), so nothing was loaded" : NULL;
}
static const char *sit_open(const char *name, int cockpit)   /* NULL: the load begins with the end of this frame */
{
    const char *why = sit_loading() ? "A situation is being loaded" : sr(SR_REPLAY) > 0 ? "Not possible in a replay" : NULL;
    char text[200];
    int i;
    if (why) return why;
    sit_join();
    why = sit_read_file(name);
    if (!why) why = sit_no_load(cockpit);
    if (!why) why = sit_way_back();
    if (why) { sit_forget(); return why; }
    for (i = 0; cockpit && i < ARRAY_LEN(sit_stay); ++i) sit_read_leave(&sit.av, sit_stay[i]);
    sit_release();
    sit.fbw_t = sit.still = 0.0; sit.crashed = sit.again = sit.waits = sit.real_weather = sit.ap_off = sit.spawn = 0;
    sit.pause_again = sr(SR_PAUSED) > 0;
    sit_load_begin(&sit.load, !sit.on_ground, cockpit);
    snprintf(text, sizeof text, "Loading %s", name);
    sit_status(text); sit_log(text);
    return NULL;
}
