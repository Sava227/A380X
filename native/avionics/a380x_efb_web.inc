/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Native state, page actions and the tablet JSON frame of the web EFB (docs/EFB_DEVELOPMENT.md).
 * Included by a380x_efb.c after the legacy flyPad functions it reuses (payload/fuel loading, presets,
 * checklists, failures, radios). The WebKit page is presentation and touch only: every value below
 * comes from X-Plane or the native A380 modules, every action is validated here, and anything
 * without a backing model is sent as null (the page shows it as unavailable).
 */

#define EFB_TOUCH_EVENTS 32
#define EFB_SOUNDS 10

/* type 1 down, 0 move, 2 up, 3 cancel, 5 mouse wheel (n clicks), 6 typed key (n: character, 8 backspace, 13 enter,
 * 27 escape, 127 delete, 1..4 left / right / home / end) */
typedef struct { unsigned seq; int type, x, y, n; } EfbTouchEvent;
typedef struct {
    unsigned long ack;
    unsigned touch_serial;
    EfbTouchEvent events[EFB_TOUCH_EVENTS];
    int last_x, last_y, pressed, draws, web_draws, fallback_draws, bound, web_live, blank_drawn;
    int hover_seen, hover_now[3], hover[3];   /* mouse over the tablet: over, x, y (page); hover = what the page was told */
    float hover_clock;
    int typing;                /* a text field of the page has the focus: keys typed over the tablet go there */
    int screen_on;             /* FlyByWire's page shows something (its own power states) */
    int checklists;            /* ... namely its Checklists page */
    unsigned check;            /* presses of the checklist key (action_3) for this tablet */
    unsigned store_seen;       /* revision of the saved settings the page has confirmed */
    void *device;
    XPLMCommandRef popup_command;
} EfbTablet;

static EfbTablet tablets[2];
static float load_applied_kg = -1; /* m_fixed written by the last EFB apply, -1 none */
static double fuel_target_kg = -1;  /* block fuel to load, -1 none */
static int refuel_active, refuel_rate = 2; /* 0 real, 1 fast, 2 instant */
static double refuel_seen_kg, refuel_time;  /* does the fuel on board still change? */
static int efb_want_count, efb_want_on;    /* power button: the page switches itself on or off */
static int efb_nav_count, efb_nav_page;    /* a380x/xp12/efb/page/...: the page opens it */
/* GPWS / TAWS voice (a380x_efb.h): 0 new A380, 1 old A380; persisted in the X-Plane preferences folder. */
static int efb_gpws_voice, efb_gpws_voice_loaded;
static int efb_gpws_prefs_path(char *path, size_t size)
{
    char prefs[1024];
    char *cut;
    prefs[0] = 0;
    XPLMGetPrefsPath(prefs);
    cut = strrchr(prefs, '/');
    if (!cut) cut = strrchr(prefs, '\\');
    if (!cut) return 0;
    cut[1] = 0;
    return snprintf(path, size, "%sA380X-XP12_efb.prf", prefs) < (int)size;
}
static void efb_gpws_voice_load(void)
{
    char path[1200], line[64];
    FILE *f;
    efb_gpws_voice_loaded = 1;
    if (!efb_gpws_prefs_path(path, sizeof(path)) || !(f = fopen(path, "r"))) return;
    while (fgets(line, sizeof(line), f))
        if (!strncmp(line, "gpws_voice ", 11)) efb_gpws_voice = !strncmp(line + 11, "old", 3);
    fclose(f);
}
int a380x_efb_gpws_voice(void)
{
    if (!efb_gpws_voice_loaded) efb_gpws_voice_load();
    return efb_gpws_voice;
}
void a380x_efb_set_gpws_voice(int old_voice)
{
    char path[1200], part[1210];
    FILE *f;
    efb_gpws_voice_loaded = 1;
    efb_gpws_voice = old_voice != 0;
    if (efb_gpws_prefs_path(path, sizeof(path)) && (f = a380x_prefs_begin(path, part, sizeof(part)))) {
        fprintf(f, "# A380X-XP12 EFB settings\ngpws_voice %s\n", efb_gpws_voice ? "old" : "new");
        a380x_prefs_end(f, path, part);
    }
    efb_changed();
}
static unsigned efb_change_serial = 1, efb_epoch;
static unsigned long efb_actions_processed, efb_actions_rejected, efb_touch_count;
static int efb_preset_seen_done = -1, efb_preset_seen_active = -1;
static float efb_sound_load[EFB_SOUNDS];
static int efb_sound_load_valid;
static XPLMDataRef efb_sound_refs[EFB_SOUNDS];
static XPLMCommandRef door_intercepts[A380X_EFB_SLIDES];
static const char *const efb_sound_ids[EFB_SOUNDS] = {
    "master", "engines", "exterior", "interior", "ui", "environment", "weather", "ground", "warnings", "radios"
};
static const char *const efb_sound_refs_names[EFB_SOUNDS] = {
    "sim/operation/sound/master_volume_ratio", "sim/operation/sound/engine_volume_ratio",
    "sim/operation/sound/exterior_volume_ratio", "sim/operation/sound/interior_volume_ratio",
    "sim/operation/sound/ui_volume_ratio", "sim/operation/sound/enviro_volume_ratio",
    "sim/operation/sound/weather_volume_ratio", "sim/operation/sound/ground_volume_ratio",
    "sim/operation/sound/warning_volume_ratio", "sim/operation/sound/radio_volume_ratio"
};
enum { EX_COM2, EX_COM2_STBY, EX_CHOCKS, EX_PUSHBACK, EX_DOOR_SWITCH, EX_COUNT };
static const char *const efb_extra_names[EX_COUNT] = {
    "sim/cockpit2/radios/actuators/com2_frequency_hz_833",
    "sim/cockpit2/radios/actuators/com2_standby_frequency_hz_833", "sim/flightmodel2/gear/is_chocked",
    "sim/aircraft/overflow/pushback_attached", "sim/cockpit2/switches/door_open"
};
static XPLMDataRef efb_extra_refs[EX_COUNT];
/* FlyByWire's refuelling: 16 US gal/s, five times that when "fast" (the page computes its time estimate from these) */
static const float refuel_kg_per_s[2] = {16.0f * 3.039075693f, 80.0f * 3.039075693f};

static void efb_changed(void) { if (++efb_change_serial == 0) efb_change_serial = 1; }

static float efb_door_ratio(int door)
{
    float values[A380X_EFB_DOORS] = {0};
    if (refs.doors == NULL || door < 0 || door >= A380X_EFB_DOORS) return 0.0f;
    if (XPLMGetDatavf(refs.doors, values, 0, A380X_EFB_DOORS) < door + 1) return 0.0f;
    return isfinite(values[door]) ? values[door] : 0.0f;
}

static int efb_read_doors(float out[A380X_EFB_DOORS])
{
    int i, n;
    memset(out, 0, sizeof(float) * A380X_EFB_DOORS);
    if (refs.doors == NULL) return 0;
    n = XPLMGetDatavf(refs.doors, out, 0, A380X_EFB_DOORS);
    for (i = 0; i < A380X_EFB_DOORS; ++i) if (!isfinite(out[i])) out[i] = 0.0f;
    return n;
}

/* FlyByWire's page has its own power button, start-up and battery: the native ones count only without it. */
static int efb_web_live(int tablet);   /* a380x_efb_device.inc */
static int efb_page_live(void) { return efb_web_live(0) || efb_web_live(1); }
static int efb_tablet_blank(void)
{
    return !efb_page_live() && (!powered || (battery_simulation && battery_level <= 0.0 && !electrical_power_available()));
}
/* The commands a380x/xp12/efb/power and /toggle: both tablets on, or off when one of them shows something */
static void efb_power_toggle(void)
{
    int i, lit = 0;
    if (!efb_page_live()) {
        powered = !powered;
        set_status("Tablet power %s", powered ? "on" : "off");
        return;
    }
    for (i = 0; i < 2; ++i) if (efb_web_live(i) && tablets[i].screen_on) lit = 1;
    powered = 1;
    efb_want_on = !lit;
    ++efb_want_count;
}

/* ---- Doors ---------------------------------------------------------------------------------------- */
/* An armed slide behind a closed door */
static int efb_slide_holds(int door)
{
    return door >= 0 && door < A380X_EFB_SLIDES && slide_armed[door] &&
           a380x_efb_door_toggle_rule(door, efb_door_ratio(door), 1) == A380X_EFB_DOOR_ARMED;
}
/* Where the door is going: X-Plane's door switch, else the position */
static int efb_door_target(int door)
{
    int wanted[A380X_EFB_DOORS] = {0};
    if (efb_extra_refs[EX_DOOR_SWITCH] && XPLMGetDatavi(efb_extra_refs[EX_DOOR_SWITCH], wanted, 0, A380X_EFB_DOORS) > door) return wanted[door] != 0;
    return efb_door_ratio(door) > 0.5f;
}
/* 1 = the door was sent the other way. X-Plane knows only "toggle" for a door with a handle on it (efb_door_intercept). */
static int efb_door_go(int door, int open)
{
    char name[64];
    if (door < 0 || door >= A380X_EFB_DOORS || efb_door_target(door) == (open != 0)) return 0;
    snprintf(name, sizeof(name), "sim/flight_controls/door_toggle_%d", door + 1);
    run_command(name);
    return 1;
}

/* ---- Slides -------------------------------------------------------------------------------------- */
static void efb_slides_set_all(int arm)
{
    float doors[A380X_EFB_DOORS];
    int left;
    efb_read_doors(doors);
    if (!arm) {
        memset(slide_armed, 0, sizeof(slide_armed));
        set_status("All 16 escape slides disarmed");
    } else {
        left = a380x_efb_arm_all(doors, slide_armed);
        if (left) set_refusal("%d slides armed; %d open door%s left disarmed (close %s first)", 16 - left, left,
                              left > 1 ? "s" : "", left > 1 ? "them" : "it");
        else set_status("All 16 escape slides armed");
    }
    efb_changed();
}

static void efb_slide_set(int door, int arm)
{
    const char *name = a380x_efb_door_name(door);
    switch (a380x_efb_slide_rule(door, efb_door_ratio(door), arm)) {
    case A380X_EFB_SLIDE_OK:
        slide_armed[door] = (unsigned char)(arm != 0);
        set_status("%s slide %s", name, arm ? "armed" : "disarmed");
        break;
    case A380X_EFB_SLIDE_NO_SLIDE: set_refusal("%s has no escape slide", name ? name : "Door"); break;
    case A380X_EFB_SLIDE_DOOR_OPEN: set_refusal("Close %s before arming its slide", name); break;
    default: set_refusal("Unknown door"); break;
    }
    efb_changed();
}

/* EMERGENCY OPS on / off (flyPad button, a380x/xp12/efb/emergency_ops_toggle). */
static void efb_emergency_ops_set(int on)
{
    emergency_ops = on != 0;
    set_status(emergency_ops ? "EMERGENCY OPS on: armed doors open and deploy their slides"
                             : "EMERGENCY OPS off: doors with armed slides stay closed");
    efb_changed();
}

/* ---- ADIRS quick align (Home page), through the native ADIRS datarefs / align_now command -------- */
enum { EFB_IR_MODE, EFB_IR_ALIGNING, EFB_IR_REMAINING, EFB_IR_EXCESS, EFB_IR_NAV, EFB_IR_FAULT, EFB_IR_FIELDS };
static const char *const efb_ir_fields[EFB_IR_FIELDS] = {
    "mode", "aligning", "alignment_remaining", "excess_motion", "nav_valid", "fault"
};
static XPLMDataRef efb_ir_refs[3][EFB_IR_FIELDS], efb_adirs_status_ref;

static double efb_ir_value(int unit, int field)
{
    if (efb_ir_refs[unit][field] == NULL) {
        char name[64];
        snprintf(name, sizeof(name), "a380x/xp12/adirs/ir%d_%s", unit + 1, efb_ir_fields[field]);
        efb_ir_refs[unit][field] = XPLMFindDataRef(name);
        if (efb_ir_refs[unit][field] == NULL) return NAN;
    }
    return field == EFB_IR_REMAINING ? (double)XPLMGetDataf(efb_ir_refs[unit][field])
                                     : (double)XPLMGetDatai(efb_ir_refs[unit][field]);
}
/* A380XAdirsQuickAlign (a380x_adirs.h), -1 without the native ADIRS. */
static int efb_adirs_status(void)
{
    XPLMDataRef ref = native_lookup(&efb_adirs_status_ref, "a380x/xp12/adirs/quick_align_status");
    return ref != NULL ? XPLMGetDatai(ref) : -1;
}
static const char *efb_adirs_refusal(int status)
{
    switch (status) {
    case 1: return "Cannot align: the aircraft is moving. Stop the aircraft, then select Quick align";
    case 2: return "Cannot align in flight: the IRs align on the ground only";
    case 3: return "Cannot align above 82 degrees of latitude";
    case 4: return "Cannot align: set the IR 1, 2 and 3 selectors to NAV first";
    case 5: return "Cannot align: the IRs in NAV have no power (switch the batteries on)";
    case 6: return "The IRs in NAV are already aligned";
    default: return "Cannot align: ADIRS unavailable";
    }
}
/* Skips the 8 minute alignment of every powered IR in NAV, only with the aircraft stopped. */
static void efb_adirs_quick_align(void)
{
    int status = efb_adirs_status(), before[3], i, n = 0;
    char list[16] = "";
    if (status != 0) {
        if (status == 1 && refs.ground_speed != NULL)
            set_refusal("Cannot align: the aircraft is moving (%.0f kt). Stop the aircraft, then select Quick align",
                       fabs(get_float(refs.ground_speed)));
        else set_refusal("%s", efb_adirs_refusal(status));
        efb_changed();
        return;
    }
    for (i = 0; i < 3; ++i) before[i] = efb_ir_value(i, EFB_IR_ALIGNING) > 0.5;
    run_command("a380x/xp12/adirs/align_now");
    for (i = 0; i < 3; ++i) {
        size_t used = strlen(list);
        if (!before[i] || efb_ir_value(i, EFB_IR_ALIGNING) > 0.5) continue;
        snprintf(list + used, sizeof(list) - used, "%s%d", n++ ? ", " : "", i + 1);
    }
    if (n) set_notice("Quick align: IR %s aligned in NAV", list);
    else set_refusal("%s", efb_adirs_refusal(efb_adirs_status()));
    efb_changed();
}

/* After an aircraft-state preset: parked states disarm, departure states arm every closed door. */
static void efb_preset_slides(int preset)
{
    if (preset <= 0) return;
    if (preset <= 2) memset(slide_armed, 0, sizeof(slide_armed));
    else {
        float doors[A380X_EFB_DOORS];
        efb_read_doors(doors);
        a380x_efb_arm_all(doors, slide_armed);
    }
    efb_changed();
}

/* A closed passenger door with its slide armed: door_toggle (cabin handles, keys, X-Plane menus, the flyPad)
 * is refused unless EMERGENCY OPS is on; then the door opens and its slide deploys (A380XDoors). */
static int efb_door_intercept(XPLMCommandRef command, XPLMCommandPhase phase, void *refcon)
{
    int door = (int)(intptr_t)refcon;
    (void)command;
    if (a380x_efb_door_toggle_rule(door, efb_door_ratio(door), slide_armed[door]) != A380X_EFB_DOOR_ARMED) return 1;
    if (emergency_ops) {
        if (phase == xplm_CommandBegin) {
            set_notice("EMERGENCY OPS: %s opened with its slide armed, slide deploying", a380x_efb_door_name(door));
            efb_changed();
        }
        return 1;
    }
    if (phase == xplm_CommandBegin) {
        set_refusal("%s slide armed: door stays closed (disarm it, or select EMERGENCY OPS)", a380x_efb_door_name(door));
        efb_changed();
    }
    return 0;
}

static int fp_doors_may_open(void);   /* a380x_efb_flypad.inc */
static void efb_doors_all(int open)
{
    int i, moved = 0, kept = 0;
    if (!on_ground()) { set_refusal("Door controls are ground-only"); efb_changed(); return; }
    if (open && !fp_doors_may_open()) { efb_changed(); return; }
    for (i = 0; i < A380X_EFB_DOORS; ++i) {
        if (open && !emergency_ops && efb_slide_holds(i)) { ++kept; continue; }
        moved += efb_door_go(i, open);
    }
    if (open && kept) set_refusal("%d door%s opening; %d with armed slides stayed closed", moved, moved == 1 ? "" : "s", kept);
    else set_status("%d door%s %s", moved, moved == 1 ? "" : "s", open ? "opening" : "closing");
    efb_changed();
}

/* ---- Payload / fuel ------------------------------------------------------------------------------- */
static int fp_loading_ok(void);   /* a380x_efb_flypad.inc */
static int fp_paused(void);
static int fp_sim_rate(void);
static int fp_replay(void);
static double fp_xpdr_mode(void);
/* a weight in the unit chosen in the settings; the last two stay valid, for a message that names two */
static const char *efb_mass(double kg)
{
    static char text[2][24];
    static int which;
    which = !which;
    snprintf(text[which], sizeof(text[which]), "%.0f %s", metric_units ? kg : kg * 2.20462262, metric_units ? "kg" : "lb");
    return text[which];
}
static int fp_simbrief_asked(void);

static void efb_refuel_begin(void)
{
    refuel_active = 1;
    refuel_seen_kg = -1.0;
    refuel_time = 0.0;
    set_status("%s to %s", fuel_target_kg < get_float(refs.fuel_total) ? "Defuelling" : "Refuelling", efb_mass(fuel_target_kg));
}

/* dt: simulated seconds (0 while X-Plane is paused) */
static void efb_refuel_update(double dt)
{
    double total, step;
    if (!refuel_active) return;
    if (fuel_target_kg < 0) { refuel_active = 0; return; }
    if (refuel_rate == 2) {   /* "Instant" chosen meanwhile */
        refuel_active = 0;
        fuel_write((float)fuel_target_kg);
        set_notice("Refuel complete: %s", efb_mass(fuel_target_kg));
        efb_changed();
        return;
    }
    if (!fp_loading_ok()) {
        refuel_active = 0;
        set_refusal("Refuelling stopped: it needs the aircraft parked with all engines off");
        efb_changed();
        return;
    }
    if (dt <= 0.0) return;
    total = get_float(refs.fuel_total);
    step = refuel_kg_per_s[refuel_rate ? 1 : 0] * dt;
    if ((refuel_time += dt) > 3.0) {   /* tanks that take no more (or nothing left to take out) */
        if (refuel_seen_kg >= 0.0 && fabs(total - refuel_seen_kg) < 1.0 && fabs(fuel_target_kg - total) > step) {
            refuel_active = 0;
            set_notice("Refuelling ended at %s: the fuel on board does not change any more", efb_mass(total));
            efb_changed();
            return;
        }
        refuel_seen_kg = total;
        refuel_time = 0.0;
    }
    if (fabs(fuel_target_kg - total) <= step) {
        refuel_active = 0;
        fuel_write((float)fuel_target_kg);
        set_notice("Refuel complete: %s", efb_mass(fuel_target_kg));
    } else fuel_write((float)(total + (fuel_target_kg > total ? step : -step)));
    efb_changed();
}

/* ---- Sounds --------------------------------------------------------------------------------------- */
static void efb_sounds_bind(void)
{
    int i;
    for (i = 0; i < EFB_SOUNDS; ++i) {
        if (efb_sound_refs[i] == NULL) efb_sound_refs[i] = XPLMFindDataRef(efb_sound_refs_names[i]);
        if (!efb_sound_load_valid) efb_sound_load[i] = efb_sound_refs[i] ? get_float(efb_sound_refs[i]) : NAN;
    }
    efb_sound_load_valid = 1;
}

/* ---- Navigation state ------------------------------------------------------------------------------ */
/* a380x/xp12/efb/page/<page>: both tablets open it */
static void efb_tablets_follow_page(int page)
{
    efb_nav_page = page;
    ++efb_nav_count;
    efb_changed();
}
/* Aircraft-state preset 1..5: in the A380 network, else X-Plane's own systems (1, 2 and 4) */
static void efb_preset_run(int preset)
{
    if (elec_network_active()) native_preset(preset);
    else if (preset == 1) preset_cold_dark();
    else if (preset == 2) preset_turnaround();
    else if (preset == 4) preset_ready();
    else set_refusal("This preset needs the native A380 electrical network");
}

/* ---- Actions --------------------------------------------------------------------------------------- */
static int efb_arg_int(const A380XEfbAction *a, int index, int lo, int hi, int *out)
{
    long value;
    if (index >= a->argc || a380x_efb_parse_count(a->arg[index], hi, &value) != A380X_EFB_ENTRY_OK || value < lo) return 0;
    *out = (int)value;
    return 1;
}

/* FlyByWire's flyPad page (a380x_efb_flypad.inc, included after this file) */
static int fp_action(int tablet, const A380XEfbAction *a);
static void fp_json(A380XEfbJson *j, int tablet);
static void fp_update(float dt);
static void fp_init(void);
static void fp_shutdown(void);
static void fp_note_take(int tablet);

/* flyPad ANNOUNCEMENTS (a380x_efb_announce.inc, included after this file) */
static int efb_ann_action(const A380XEfbAction *a);
static void efb_ann_update(float dt);
static void efb_ann_json(A380XEfbJson *j);
static void efb_ann_shutdown(void);

/* Other parts of the plugin with something on the tablets (a380x_efb.h) */
#define EFB_MAX_PARTS 24
static const A380XEfbPart *efb_parts[EFB_MAX_PARTS];
static int efb_part_count;
int a380x_efb_add_part(const A380XEfbPart *part)
{
    int i;
    for (i = 0; i < efb_part_count; ++i) if (!strcmp(efb_parts[i]->key, part->key)) return efb_parts[i] == part;
    if (efb_part_count == EFB_MAX_PARTS) return 0;
    efb_parts[efb_part_count++] = part;
    return 1;
}
void a380x_efb_touch(void) { efb_changed(); }
int a380x_efb_shown(void) { return (efb_web_live(0) && tablets[0].screen_on) || (efb_web_live(1) && tablets[1].screen_on); }
void a380x_efb_tell(A380XEfbTell kind, const char *text)
{
    if (kind == A380X_EFB_REFUSAL) set_refusal("%s", text);
    else if (kind == A380X_EFB_NOTICE) set_notice("%s", text);
    else set_status("%s", text);
}

static int efb_execute(EfbTablet *t, const A380XEfbAction *a)
{
    const char *v = a->verb;
    int n = 0, m = 0, value = 0, announced = efb_ann_action(a), flypad;
    if (announced < 0) return 0;
    if (announced > 0) {
        efb_changed();
        return 1;
    }
    flypad = fp_action((int)(t - tablets), a);
    if (flypad < 0) return 0;
    if (flypad > 0) {
        efb_changed();
        return 1;
    }
    for (n = 0; n < efb_part_count; ++n)
        if (!strcmp(v, efb_parts[n]->key)) {
            if (!efb_parts[n]->action || !efb_parts[n]->action((int)(t - tablets), a)) return 0;
            efb_changed();
            return 1;
        }
    if (!strcmp(v, "adirsalign")) {
        efb_adirs_quick_align();
    } else if (!strcmp(v, "emerops")) {
        if (a->argc > 0) { if (!efb_arg_int(a, 0, 0, 1, &n)) return 0; }
        else n = !emergency_ops;
        efb_emergency_ops_set(n);
    } else if (!strcmp(v, "doors")) {
        if (a->argc < 1 || (strcmp(a->arg[0], "open") && strcmp(a->arg[0], "close"))) return 0;
        efb_doors_all(!strcmp(a->arg[0], "open"));
    } else if (!strcmp(v, "slide")) {
        int door = a->argc > 1 ? a380x_efb_door_find(a->arg[0]) : -1;
        if (door < 0 || !efb_arg_int(a, 1, 0, 1, &n)) return 0;
        efb_slide_set(door, n);
    } else if (!strcmp(v, "slides")) {
        if (a->argc < 1 || (strcmp(a->arg[0], "arm") && strcmp(a->arg[0], "disarm"))) return 0;
        efb_slides_set_all(!strcmp(a->arg[0], "arm"));
    } else if (!strcmp(v, "simbrief")) {   /* the plan on the tablet to the FMS (a380x_simbrief_uplink.inc) */
        if (a->argc < 1 || strcmp(a->arg[0], "fms")) return 0;
        if (!a380x_simbrief_ofp()) { set_refusal("Import a SimBrief plan first"); return 1; }
        if (a380x_fms_uplink_refusal()) { set_refusal("%s", a380x_fms_uplink_refusal()); return 1; }
        a380x_simbrief_post_uplink();
        set_notice("Sent to the FMS: MFD INIT shows RECEIVED CPNY F-PLN (INSERT*) while no F-PLN is active");
    } else if (!strcmp(v, "service")) {
        if (a->argc < 1) return 0;
        if (!on_ground()) { set_refusal("Ground services are ground-only"); }
        else if (!strcmp(a->arg[0], "gpu")) fp_ground_key(FP_KEY_GPU);
        else if (!strcmp(a->arg[0], "chocks")) run_command("sim/flight_controls/toggle_chocks");
        else if (!strcmp(a->arg[0], "rat")) {    /* the ground panel takes the ram air turbine in */
            if (elec_native_int("a380x/xp12/elec/rat/can_stow", 0)) { run_command("a380x/xp12/elec/rat_stow"); set_status("RAT: stowing"); }
            else if (elec_native_int("a380x/xp12/elec/rat/state", 0) == 2) set_refusal("The RAT goes in only while the aircraft stands");
        }
        else return 0;
    } else if (!strcmp(v, "fail")) {
        if (!efb_arg_int(a, 0, 1, 99999, &n) || !efb_arg_int(a, 1, 0, 1, &m) || (n = a380x_failure_find(n)) < 0) return 0;
        if (!a380x_failure_set(n, m)) set_refusal("%s failure unavailable", a380x_failure_name(n));
        else set_status("%s %s", a380x_failure_name(n), m ? "failed" : "repaired");
        selected_failure = n;
    } else if (!strcmp(v, "fail_arm")) {        /* id, mode (A380X_ARM_*, 0 = disarm), value (s, kt, ft) */
        if (!efb_arg_int(a, 0, 1, 99999, &n) || !efb_arg_int(a, 1, 0, A380X_ARM_MODES - 1, &m)
            || !efb_arg_int(a, 2, 0, 60000, &value) || (n = a380x_failure_find(n)) < 0) return 0;
        if (!a380x_failure_arm(n, m, (float)value)) set_refusal("%s failure unavailable", a380x_failure_name(n));
        else set_status("%s %s", a380x_failure_name(n), m ? "armed" : "disarmed");
    } else if (!strcmp(v, "fail_random")) {     /* one random failure per that many flight hours, 0 = off */
        if (!efb_arg_int(a, 0, 0, 1000, &n)) return 0;
        a380x_failures_set_random((float)n);
        if (n) set_status("Random failures: one in %d h", n); else set_status("Random failures off");
    } else if (!strcmp(v, "fail_clear")) {
        a380x_failures_repair_all();
        set_status("All failures repaired");
    } else if (!strcmp(v, "radio")) {
        int khz = 0;
        if (a->argc < 1) return 0;
        if (!strcmp(a->arg[0], "swap1")) run_command("sim/radios/com1_standy_flip");
        else if (!strcmp(a->arg[0], "swap2")) run_command("sim/radios/com2_standy_flip");
        else if (!strcmp(a->arg[0], "guard")) { if (refs.com1_standby) XPLMSetDatai(refs.com1_standby, 121500); }
        else if (!strcmp(a->arg[0], "ident")) run_command("sim/transponder/transponder_ident");
        else if (!strcmp(a->arg[0], "stby1") || !strcmp(a->arg[0], "stby2")) {
            XPLMDataRef target = a->arg[0][4] == '1' ? refs.com1_standby : efb_extra_refs[EX_COM2_STBY];
            if (a->argc < 2 || !a380x_efb_parse_com_khz(a->arg[1], &khz)) set_refusal("COM frequency must be 118.000-136.990 on a valid channel");
            else if (target) { XPLMSetDatai(target, khz); set_status("COM %c standby %d.%03d", a->arg[0][4], khz / 1000, khz % 1000); }
        } else if (!strcmp(a->arg[0], "squawk")) {
            if (a->argc < 2 || !a380x_efb_parse_squawk(a->arg[1], &khz)) set_refusal("Squawk: four digits 0-7");
            else if (refs.transponder) { XPLMSetDatai(refs.transponder, khz); set_status("Squawk %04d", khz); }
        } else if (!strcmp(a->arg[0], "mode")) {
            if (!efb_arg_int(a, 1, 1, 7, &n) || (n != 1 && n != 3 && n != 6 && n != 7)) return 0;
            fp_xpdr_set(n);
        } else return 0;
    } else if (!strcmp(v, "map")) {
        static const char *const names[6] = {"current", "low", "high", "zoom_in", "zoom_out", "airports"};
        for (n = 0; n < 6; ++n) if (a->argc > 0 && !strcmp(a->arg[0], names[n])) break;
        if (n == 6) return 0;
        action_navigation(n);
    } else if (!strcmp(v, "vol")) {
        for (n = 0; n < EFB_SOUNDS; ++n) if (a->argc > 0 && !strcmp(a->arg[0], efb_sound_ids[n])) break;
        if (a->argc > 0 && !strcmp(a->arg[0], "restore")) {
            efb_sounds_bind();
            for (n = 0; n < EFB_SOUNDS; ++n)
                if (efb_sound_refs[n] && isfinite(efb_sound_load[n])) XPLMSetDataf(efb_sound_refs[n], efb_sound_load[n]);
            set_status("Volumes restored to their values at aircraft load");
        } else {
            if (n == EFB_SOUNDS || !efb_arg_int(a, 1, 0, 100, &m)) return 0;
            efb_sounds_bind();
            if (efb_sound_refs[n]) XPLMSetDataf(efb_sound_refs[n], m / 100.0f);
        }
    } else if (!strcmp(v, "gpws")) {
        if (a->argc < 2 || strcmp(a->arg[0], "voice") || (strcmp(a->arg[1], "new") && strcmp(a->arg[1], "old"))) return 0;
        a380x_efb_set_gpws_voice(!strcmp(a->arg[1], "old"));
        set_status("GPWS voice: %s A380", efb_gpws_voice ? "old" : "new");
    } else return 0;
    efb_changed();
    return 1;
}

void a380x_efb_web_action(int tablet, const char *text)
{
    A380XEfbAction action;
    EfbTablet *t;
    if (tablet < 0 || tablet > 1) return;
    t = &tablets[tablet];
    if (!a380x_efb_parse_action(text, &action)) { ++efb_actions_rejected; return; }
    if (action.id > t->ack) t->ack = action.id;
    if (efb_execute(t, &action)) ++efb_actions_processed;
    else { ++efb_actions_rejected; set_refusal("The aircraft did not understand a request of this page (%.24s)", action.verb); }
    fp_note_take(tablet);
    efb_changed();
}

/* ---- Frame ---------------------------------------------------------------------------------------- */
static double efb_round(double value, double step) { return isfinite(value) ? floor(value / step + 0.5) * step : NAN; }

static double efb_ref_or_nan(XPLMDataRef ref, int is_int)
{
    if (ref == NULL) return NAN;
    return is_int ? (double)XPLMGetDatai(ref) : (double)XPLMGetDataf(ref);
}

static void efb_json_frame(A380XEfbJson *j, int index, int parts)
{
    EfbTablet *t = &tablets[index];
    float doors[A380X_EFB_DOORS], xp_fuel[9] = {0}, ratios[9] = {0};
    double tanks[A380X_EFB_TANKS], caps[A380X_EFB_TANKS];
    int i, k, tank_count = 0, chocks[10] = {0}, chock_count = 0;
    double gross = get_float(refs.gross_weight), fuel = get_float(refs.fuel_total), payload = get_float(refs.payload);
    double altitude = get_float(refs.altitude);
    int network = elec_network_active();
    unsigned first;

    efb_read_doors(doors);
    if (refs.fuel != NULL) tank_count = XPLMGetDatavf(refs.fuel, xp_fuel, 0, 9);
    if (refs.tank_ratio != NULL) XPLMGetDatavf(refs.tank_ratio, ratios, 0, 9);
    a380x_efb_fqms_tanks(xp_fuel, tank_count, tanks);
    {
        float cap_kg[9];
        double total_ratio = 0.0;
        for (i = 0; i < 9; ++i) total_ratio += isfinite(ratios[i]) && ratios[i] > 0 ? ratios[i] : 0;
        for (i = 0; i < 9; ++i)
            cap_kg[i] = total_ratio > 0 && isfinite(ratios[i]) && ratios[i] > 0 ? (float)(max_fuel_kg() * ratios[i] / total_ratio) : 0.0f;
        if (!a380x_efb_fqms_tanks(cap_kg, total_ratio > 0 ? 9 : 0, caps)) for (i = 0; i < A380X_EFB_TANKS; ++i) caps[i] = NAN;
    }
    if (efb_extra_refs[EX_CHOCKS] != NULL) chock_count = XPLMGetDatavi(efb_extra_refs[EX_CHOCKS], chocks, 0, 10);

    a380x_efbj_object(j, NULL);
    a380x_efbj_int(j, "v", 1);
    a380x_efbj_int(j, "tablet", index);
    a380x_efbj_int(j, "epoch", (long)efb_epoch);
    a380x_efbj_int(j, "ack", (long)t->ack);

    a380x_efbj_object(j, "power");
    a380x_efbj_array(j, "want"); a380x_efbj_int(j, NULL, efb_want_count); a380x_efbj_int(j, NULL, efb_want_on); a380x_efbj_end(j, ']');
    a380x_efbj_int(j, "on", t->screen_on);
    a380x_efbj_end(j, '}');

    efb_ann_json(j);

    a380x_efbj_object(j, "settings");
    a380x_efbj_int(j, "brightness", brightness);
    a380x_efbj_end(j, '}');

    {   /* the SimBrief plan: the page reads the plan itself (net simbrief/...) */
        static const char *const sb_status[] = {"idle", "busy", "done", "failed"};
        const A380XOfp *o = a380x_simbrief_ofp();
        a380x_efbj_object(j, "ofp");
        a380x_efbj_string(j, "status", sb_status[a380x_simbrief_status()]);
        a380x_efbj_string(j, "message", a380x_simbrief_message());
        a380x_efbj_int(j, "serial", (long)a380x_simbrief_revision());
        if (o) a380x_efbj_string(j, "origin", o->origin);
        a380x_efbj_end(j, '}');
    }

    a380x_efbj_object(j, "touch");
    a380x_efbj_int(j, "serial", (long)t->touch_serial);
    a380x_efbj_array(j, "events");
    first = t->touch_serial > EFB_TOUCH_EVENTS ? t->touch_serial - EFB_TOUCH_EVENTS + 1 : 1;
    for (; t->touch_serial && first <= t->touch_serial; ++first) {
        const EfbTouchEvent *e = &t->events[(first - 1) % EFB_TOUCH_EVENTS];
        a380x_efbj_array(j, NULL);
        a380x_efbj_int(j, NULL, (long)e->seq); a380x_efbj_int(j, NULL, e->type);
        a380x_efbj_int(j, NULL, e->x); a380x_efbj_int(j, NULL, e->y);
        if (e->type >= 5) a380x_efbj_int(j, NULL, e->n);
        a380x_efbj_end(j, ']');
    }
    a380x_efbj_end(j, ']');
    if (t->hover[0]) {
        a380x_efbj_array(j, "hover"); a380x_efbj_int(j, NULL, t->hover[1]); a380x_efbj_int(j, NULL, t->hover[2]); a380x_efbj_end(j, ']');
    }
    a380x_efbj_end(j, '}');

    a380x_efbj_object(j, "ac");
    a380x_efbj_string(j, "variant", "A380-842");
    a380x_efbj_bool(j, "onGround", on_ground());
    a380x_efbj_bool(j, "aircraftPower", electrical_power_available());
    {
        static XPLMDataRef phase_ref;
        XPLMDataRef phase = native_lookup(&phase_ref, "a380x/xp12/avionics/flight_phase");
        if (phase) a380x_efbj_int(j, "phase", XPLMGetDatai(phase)); else a380x_efbj_null(j, "phase");
    }
    a380x_efbj_number(j, "altFt", refs.altitude ? efb_round(altitude, 10) : NAN, 0);
    a380x_efbj_number(j, "lat", refs.latitude ? get_double(refs.latitude) : NAN, 4);
    a380x_efbj_number(j, "lon", refs.longitude ? get_double(refs.longitude) : NAN, 4);
    a380x_efbj_number(j, "parkBrake", refs.parking_brake ? parking_brake_set() : NAN, 0);
    a380x_efbj_bool(j, "beacon", refs.beacon && get_int(refs.beacon) > 0);
    a380x_efbj_end(j, '}');

    a380x_efbj_object(j, "weights");
    a380x_efbj_number(j, "gw", refs.gross_weight ? efb_round(gross, 10) : NAN, 0);
    a380x_efbj_number(j, "fob", refs.fuel_total ? efb_round(fuel, 10) : NAN, 0);
    a380x_efbj_number(j, "zfw", refs.gross_weight && refs.fuel_total ? efb_round(gross - fuel, 10) : NAN, 0);
    a380x_efbj_number(j, "oew", refs.gross_weight && refs.fuel_total && refs.payload ? efb_round(gross - fuel - payload, 10) : NAN, 0);
    a380x_efbj_int(j, "mtow", 510000); a380x_efbj_int(j, "mzfw", 373000);
    a380x_efbj_number(j, "maxFuel", max_fuel_kg(), 0);
    a380x_efbj_number(j, "maxPayload", A380X_EFB_MAX_PAYLOAD_KG, 0);
    {   /* weight & balance of the avionics plugin (a380x_perf_adapter.inc) */
        static XPLMDataRef wb[2];
        static const char *const names[2] = {"a380x/xp12/wb/gw_cg_pct", "a380x/xp12/wb/to_ths_deg"};
        float v[2];
        for (i = 0; i < 2; ++i) v[i] = native_lookup(&wb[i], names[i]) ? XPLMGetDataf(wb[i]) : 0.0f;
        if (v[0] > 0.0f) {
            a380x_efbj_object(j, "cg");
            a380x_efbj_number(j, "ths", efb_round(v[1], 0.1), 1);
            a380x_efbj_end(j, '}');
        } else a380x_efbj_null(j, "cg");
    }
    a380x_efbj_end(j, '}');

    a380x_efbj_object(j, "fuel");
    a380x_efbj_array(j, "tanks");
    for (i = 0; i < A380X_EFB_TANKS; ++i) {
        a380x_efbj_array(j, NULL);
        a380x_efbj_string(j, NULL, a380x_efb_tank_names[i]);
        a380x_efbj_number(j, NULL, efb_round(tanks[i], 10), 0);
        a380x_efbj_number(j, NULL, efb_round(caps[i], 10), 0);
        a380x_efbj_end(j, ']');
    }
    a380x_efbj_end(j, ']');
    a380x_efbj_number(j, "target", fuel_target_kg >= 0 ? fuel_target_kg : NAN, 2);
    a380x_efbj_bool(j, "refuelling", refuel_active);
    a380x_efbj_end(j, '}');

    a380x_efbj_object(j, "doors");
    a380x_efbj_array(j, "ratio"); for (i = 0; i < A380X_EFB_DOORS; ++i) a380x_efbj_number(j, NULL, refs.doors ? doors[i] : NAN, 2); a380x_efbj_end(j, ']');
    a380x_efbj_array(j, "want"); for (i = 0; i < A380X_EFB_DOORS; ++i) a380x_efbj_int(j, NULL, efb_door_target(i)); a380x_efbj_end(j, ']');
    a380x_efbj_array(j, "slides"); for (i = 0; i < A380X_EFB_SLIDES; ++i) a380x_efbj_int(j, NULL, slide_armed[i]); a380x_efbj_end(j, ']');
    a380x_efbj_int(j, "open", a380x_efb_doors_open(doors));
    a380x_efbj_int(j, "armed", a380x_efb_slides_armed(slide_armed));
    a380x_efbj_bool(j, "emerOps", emergency_ops);
    a380x_efbj_end(j, '}');

    a380x_efbj_object(j, "adirs");
    {
        int status = efb_adirs_status();
        if (status >= 0) a380x_efbj_int(j, "status", status); else a380x_efbj_null(j, "status");
    }
    /* per IR: [mode 0 OFF / 1 NAV / 2 ATT, aligning, remaining s, excess motion, NAV valid, fault] */
    a380x_efbj_array(j, "ir");
    for (i = 0; i < 3; ++i) {
        a380x_efbj_array(j, NULL);
        for (k = 0; k < EFB_IR_FIELDS; ++k) {
            double value = efb_ir_value(i, k);
            a380x_efbj_number(j, NULL, k == EFB_IR_REMAINING && isfinite(value) ? ceil(value) : value, 0);
        }
        a380x_efbj_end(j, ']');
    }
    a380x_efbj_end(j, ']');
    a380x_efbj_end(j, '}');

    a380x_efbj_object(j, "ground");
    a380x_efbj_bool(j, "gpu", gpu_connected());
    if (chock_count > 0) { for (k = 0, i = 0; i < chock_count; ++i) k |= chocks[i] != 0; a380x_efbj_bool(j, "chocks", k); }
    else a380x_efbj_null(j, "chocks");
    a380x_efbj_int(j, "rat", elec_native_int("a380x/xp12/elec/rat/state", 0));   /* 0 stowed, 1 coming out, 2 out, 3 being stowed */
    a380x_efbj_end(j, '}');

    a380x_efbj_array(j, "failures");
    for (i = 0; i < a380x_failure_count(); ++i) {      /* [id, state]: 0 healthy, 1 armed, 2 failed; rows that X-Plane lacks are left out */
        int state = a380x_failure_state(i);
        if (state < 0) continue;
        a380x_efbj_array(j, NULL);
        a380x_efbj_int(j, NULL, a380x_failure_id(i));
        a380x_efbj_int(j, NULL, state);
        a380x_efbj_end(j, ']');
    }
    a380x_efbj_end(j, ']');
    a380x_efbj_number(j, "failure_hours", a380x_failures_random(), 0);

    a380x_efbj_object(j, "radios");
    a380x_efbj_array(j, "com1");
    a380x_efbj_number(j, NULL, efb_ref_or_nan(refs.com1, 1), 0); a380x_efbj_number(j, NULL, efb_ref_or_nan(refs.com1_standby, 1), 0);
    a380x_efbj_end(j, ']');
    a380x_efbj_array(j, "com2");
    a380x_efbj_number(j, NULL, efb_ref_or_nan(efb_extra_refs[EX_COM2], 1), 0);
    a380x_efbj_number(j, NULL, efb_ref_or_nan(efb_extra_refs[EX_COM2_STBY], 1), 0);
    a380x_efbj_end(j, ']');
    a380x_efbj_number(j, "squawk", efb_ref_or_nan(refs.transponder, 1), 0);
    a380x_efbj_number(j, "mode", fp_xpdr_mode(), 0);
    a380x_efbj_bool(j, "ident", get_int(refs.transponder_ident) != 0);
    a380x_efbj_end(j, '}');

    a380x_efbj_object(j, "presets");
    if (network) {
        char step[64];
        XPLMDataRef text = XPLMFindDataRef("a380x/xp12/elec/preset/step_name");
        step[0] = 0;
        if (text != NULL) { int n = XPLMGetDatab(text, step, 0, (int)sizeof(step) - 1); step[n > 0 ? n : 0] = 0; }
        a380x_efbj_int(j, "active", elec_native_int("a380x/xp12/elec/preset/active", 0));
        a380x_efbj_int(j, "step", elec_native_int("a380x/xp12/elec/preset/step", 0));
        a380x_efbj_int(j, "count", elec_native_int("a380x/xp12/elec/preset/step_count", 0));
        a380x_efbj_string(j, "stepName", step);
    }
    a380x_efbj_end(j, '}');

    a380x_efbj_array(j, "sounds");
    for (i = 0; i < EFB_SOUNDS; ++i) {
        a380x_efbj_array(j, NULL);
        a380x_efbj_string(j, NULL, efb_sound_ids[i]);
        a380x_efbj_number(j, NULL, efb_sound_refs[i] ? efb_round(get_float(efb_sound_refs[i]) * 100.0, 1) : NAN, 0);
        a380x_efbj_end(j, ']');
    }
    a380x_efbj_end(j, ']');
    a380x_efbj_string(j, "gpwsVoice", a380x_efb_gpws_voice() ? "old" : "new");

    for (i = 0; parts && i < efb_part_count; ++i) {
        a380x_efbj_object(j, efb_parts[i]->key);
        efb_parts[i]->json(j, index);
        a380x_efbj_end(j, '}');
    }

    fp_json(j, index);   /* last: a text in transfer fills what is left of the frame */
    a380x_efbj_end(j, '}');
}

long a380x_efb_frame_json(int tablet, char *out, size_t cap)
{
    static int told;
    A380XEfbJson j;
    long size;
    if (tablet < 0 || tablet > 1 || out == NULL) return -1;
    efb_sounds_bind();
    a380x_efbj_init(&j, out, cap);
    efb_json_frame(&j, tablet, 1);
    if ((size = a380x_efbj_finish(&j)) >= 0 || !efb_part_count) return size;
    /* Too much for one frame: without the parts the page still gets its settings, confirms them, and the next frame has room. */
    if (!told) { told = 1; XPLMDebugString("A380X EFB: a tablet frame was too long, it goes out without the added pages\n"); }
    a380x_efbj_init(&j, out, cap);
    efb_json_frame(&j, tablet, 0);
    return a380x_efbj_finish(&j);
}

unsigned a380x_efb_change_serial(void) { return efb_change_serial; }

/* ---- Periodic work (called from a380x_efb_update) ------------------------------------------------ */
static void efb_web_update(float dt)
{
    const int replay = fp_replay();      /* shows another moment of the flight: nothing here follows it */
    float doors[A380X_EFB_DOORS];
    int changed;
    efb_read_doors(doors);
    changed = replay ? 0 : a380x_efb_slides_follow_doors(doors, slide_armed);
    if (changed) {
        /* with EMERGENCY OPS on the door has already said that its slide deploys */
        if (!emergency_ops) set_notice("%d slide%s disarmed: door opened", changed, changed > 1 ? "s" : "");
        efb_changed();
    }
    if (elec_network_active()) {
        int done = elec_native_int("a380x/xp12/elec/preset/done", 0);
        int active = elec_native_int("a380x/xp12/elec/preset/active", 0);
        if (efb_preset_seen_done >= 0 && done != efb_preset_seen_done && !active) efb_preset_slides(done);
        if (active != efb_preset_seen_active) efb_changed();
        efb_preset_seen_done = done;
        efb_preset_seen_active = active;
    }
    if (!replay) efb_refuel_update(fp_paused() ? 0.0 : dt * (double)fp_sim_rate());
    efb_ann_update(dt);
    {   /* a SimBrief fetch finished or started elsewhere (MFD request). Before fp_update: what a tablet asked for itself
         * is told by its page. */
        static unsigned seen_rev;
        static int seen_status = -1;
        int st = (int)a380x_simbrief_status();
        if (st != seen_status || a380x_simbrief_revision() != seen_rev) {
            if (seen_status == A380X_SB_BUSY && st == A380X_SB_FAILED && !fp_simbrief_asked()) set_refusal("SimBrief: %s", a380x_simbrief_message());
            else if (seen_status == A380X_SB_BUSY && st == A380X_SB_DONE && a380x_simbrief_revision() != seen_rev) set_status("SimBrief OFP loaded");
            seen_status = st;
            seen_rev = a380x_simbrief_revision();
            efb_changed();
        }
    }
    fp_update(dt);
}

static void efb_web_init(void)
{
    int i;
    memset(tablets, 0, sizeof(tablets));
    for (i = 0; i < 2; ++i) tablets[i].last_x = tablets[i].last_y = -1;
    memset(slide_armed, 0, sizeof(slide_armed));
    emergency_ops = 0;
    memset(efb_sound_refs, 0, sizeof(efb_sound_refs));
    efb_sound_load_valid = 0;
    for (i = 0; i < EX_COUNT; ++i) efb_extra_refs[i] = optional_ref(efb_extra_names[i]);
    /* another number every time: the page then knows that the touches and settings it remembers are not this plugin's */
    efb_epoch = ((efb_epoch * 1103515245u + 12345u) ^ (unsigned)time(NULL)) % 0x3fffffffu | 1u;
    efb_preset_seen_done = efb_preset_seen_active = -1;
    refuel_active = 0;
    efb_want_count = efb_nav_count = 0;
    fp_init();
    efb_changed();
    for (i = 0; i < A380X_EFB_SLIDES; ++i) {
        char name[64];
        snprintf(name, sizeof(name), "sim/flight_controls/door_toggle_%d", i + 1);
        door_intercepts[i] = XPLMFindCommand(name);
        if (door_intercepts[i]) XPLMRegisterCommandHandler(door_intercepts[i], efb_door_intercept, 1, (void *)(intptr_t)i);
    }
}

static void efb_web_shutdown(void)
{
    int i;
    fp_shutdown();
    efb_ann_shutdown();
    efb_part_count = 0;
    for (i = 0; i < A380X_EFB_SLIDES; ++i) {
        if (door_intercepts[i]) XPLMUnregisterCommandHandler(door_intercepts[i], efb_door_intercept, 1, (void *)(intptr_t)i);
        door_intercepts[i] = NULL;
    }
    refuel_active = 0;
}
