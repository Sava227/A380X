/* SPDX-License-Identifier: GPL-3.0-or-later
 * Exercise the production EFIS adapter with the actual command handlers and
 * registered outputs. SDK commands persist between unload/reload cycles.
 */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "XPLMDataAccess.h"
#include "XPLMUtilities.h"
#include "XPLMNavigation.h"
#include "a380x_guidance.h"
#define ARRAY_LEN(a) ((int)(sizeof(a)/sizeof((a)[0])))
typedef struct {
    char name[160];
    int registered;
    float value;
    int array[8];
    XPLMGetDatai_f read_i;
    XPLMGetDataf_f read_f;
    void *refcon;
} MockRef;
typedef struct {
    char name[160];
    XPLMCommandCallback_f callback;
    void *refcon;
} MockCommand;
static MockRef mock_refs[1000];
static MockCommand mock_commands[60];
static int ref_count, command_count, plan_entry, plan_count = 3;
static float mock_time = 1.0f;
static MockRef *new_ref(const char *name)
{
    MockRef *ref;
    assert(ref_count < ARRAY_LEN(mock_refs));
    ref = &mock_refs[ref_count++];
    memset(ref, 0, sizeof(*ref));
    snprintf(ref->name, sizeof(ref->name), "%s", name);
    ref->registered = 1;
    return ref;
}
XPLMDataRef XPLMFindDataRef(const char *name)
{
    int i;
    for (i = 0; i < ref_count; ++i)
        if (mock_refs[i].registered && !strcmp(mock_refs[i].name, name)) return &mock_refs[i];
    return !strncmp(name, "sim/", 4) ? new_ref(name) : NULL;
}
int XPLMGetDatai(XPLMDataRef handle)
{
    MockRef *ref = handle;
    assert(ref && ref->registered);
    return ref->read_i ? ref->read_i(ref->refcon) : (int)ref->value;
}
float XPLMGetDataf(XPLMDataRef handle)
{
    MockRef *ref = handle;
    assert(ref && ref->registered);
    return ref->read_f ? ref->read_f(ref->refcon) : ref->value;
}
void XPLMSetDatai(XPLMDataRef handle, int value)
{
    MockRef *ref = handle;
    assert(ref && ref->registered && !ref->read_i);
    ref->value = (float)value;
}
void XPLMSetDataf(XPLMDataRef handle, float value)
{
    MockRef *ref = handle;
    assert(ref && ref->registered && !ref->read_f);
    ref->value = value;
}
void XPLMSetDatavi(XPLMDataRef handle, int *values, int offset, int count)
{
    MockRef *ref = handle;
    assert(ref && ref->registered && offset >= 0 && offset + count <= 8);
    memcpy(ref->array + offset, values, (size_t)count * sizeof(*values));
}
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type, int writable,
    XPLMGetDatai_f read_i, XPLMSetDatai_f write_i, XPLMGetDataf_f read_f, XPLMSetDataf_f write_f,
    XPLMGetDatad_f read_d, XPLMSetDatad_f write_d, XPLMGetDatavi_f read_vi, XPLMSetDatavi_f write_vi,
    XPLMGetDatavf_f read_vf, XPLMSetDatavf_f write_vf, XPLMGetDatab_f read_b, XPLMSetDatab_f write_b,
    void *read_refcon, void *write_refcon)
{
    MockRef *ref;
    assert(type == (xplmType_Int|xplmType_Float) && !writable && read_i && read_f);
    assert(!write_i && !write_f && !read_d && !write_d && !read_vi && !write_vi);
    assert(!read_vf && !write_vf && !read_b && !write_b && !write_refcon);
    assert(!XPLMFindDataRef(name));
    ref = new_ref(name);
    ref->read_i = read_i; ref->read_f = read_f; ref->refcon = read_refcon;
    return ref;
}
void XPLMUnregisterDataAccessor(XPLMDataRef handle)
{
    MockRef *ref = handle;
    assert(ref && ref->registered);
    ref->registered = 0;
    ref->read_i = NULL; ref->read_f = NULL; ref->refcon = NULL;
}
XPLMCommandRef XPLMFindCommand(const char *name)
{
    int i;
    for (i = 0; i < command_count; ++i)
        if (!strcmp(mock_commands[i].name, name)) return &mock_commands[i];
    return NULL;
}
XPLMCommandRef XPLMCreateCommand(const char *name, const char *description)
{
    MockCommand *command = XPLMFindCommand(name);
    (void)description;
    if (command) return command;
    assert(command_count < ARRAY_LEN(mock_commands));
    command = &mock_commands[command_count++];
    snprintf(command->name, sizeof(command->name), "%s", name);
    return command;
}
void XPLMRegisterCommandHandler(XPLMCommandRef handle, XPLMCommandCallback_f callback,
                               int before, void *refcon)
{
    MockCommand *command = handle;
    assert(command && before && callback && !command->callback);
    command->callback = callback; command->refcon = refcon;
}
void XPLMUnregisterCommandHandler(XPLMCommandRef handle, XPLMCommandCallback_f callback,
                                 int before, void *refcon)
{
    MockCommand *command = handle;
    assert(command && before && command->callback == callback && command->refcon == refcon);
    command->callback = NULL; command->refcon = NULL;
}
float XPLMGetElapsedTime(void) { return mock_time; }
int XPLMCountFMSEntries(void) { return plan_count; }
int XPLMGetDisplayedFMSEntry(void) { return plan_entry; }
void XPLMSetDisplayedFMSEntry(int value) { assert(value >= 0 && value < plan_count); plan_entry = value; }
static int plugin_enabled = 1;
typedef struct {
    XPLMDataRef baro, baro_standard;
    int nd_mode, baro_std, ls_visible, display_valid;
    float nd_range_nm, baro_hpa_value;
} Side;
static struct { Side side[2]; } refs;
static A380XGuidanceState guidance;
static A380XGuidanceInputs guidance_inputs;
static XPLMDataRef find_required(const char *name, int *ok)
{
    XPLMDataRef ref = XPLMFindDataRef(name);
    if (!ref) *ok = 0;
    return ref;
}
void a380x_guidance_command(A380XGuidanceState *s, const A380XGuidanceInputs *inputs,
                           A380XFcuCommand command, double amount)
{
    (void)inputs; (void)amount;
    if (command == A380X_FCU_LS1) s->ls1 = !s->ls1;
    else if (command == A380X_FCU_LS2) s->ls2 = !s->ls2;
    else assert(0);
}
#include "test_flypad_settings.h"
#include "a380x_efis.inc"
/* What the ND's airport scan knows (a380x_efis_nd.inc): 1 = mock_icao, 0 = no airport near, -1 = still searching. */
static int mock_airport = -1, mock_rescans;
static char mock_icao[5];
static int efis_nd_nearest_airport(float range_nm, char icao[5])
{
    assert(range_nm == 27.0f);
    if (mock_airport > 0) memcpy(icao, mock_icao, 5);
    return mock_airport;
}
static void efis_nd_rescan(void) { ++mock_rescans; }
static void command(int side, const char *action)
{
    char name[160];
    MockCommand *c;
    snprintf(name, sizeof(name), "a380x/xp12/efis/%s/%s", side ? "first_officer" : "captain", action);
    c = XPLMFindCommand(name);
    assert(c && c->callback);
    c->callback(c, xplm_CommandBegin, c->refcon);
    c->callback(c, xplm_CommandEnd, c->refcon);
}
static void near(float actual, float expected) { assert(fabsf(actual-expected)<0.005f); }
static void setup(void)
{
    int side;
    for (side = 0; side < 2; ++side) {
        char name[128];
        snprintf(name, sizeof(name), "sim/cockpit2/gauges/actuators/barometer_setting_in_hg_%s", side ? "copilot" : "pilot");
        refs.side[side].baro = XPLMFindDataRef(name);
        XPLMSetDataf(refs.side[side].baro, 1013.25f / efis_hpa_per_inhg);
        snprintf(name, sizeof(name), "sim/cockpit2/gauges/actuators/barometer_setting_is_std_%s", side ? "copilot" : "pilot");
        refs.side[side].baro_standard = XPLMFindDataRef(name);
        XPLMSetDatai(refs.side[side].baro_standard, 0);
        refs.side[side].display_valid = 1;
    }
    XPLMSetDatai(XPLMFindDataRef("sim/cockpit2/EFIS/map_mode"), 99);
    XPLMSetDatai(XPLMFindDataRef("sim/cockpit2/EFIS/map_range"), 99);
    XPLMSetDatai(XPLMFindDataRef("sim/cockpit2/EFIS/map_mode_copilot"), 2);
    /* The old table used index 3 for 80 NM; the FBW table uses index 4. */
    XPLMSetDatai(XPLMFindDataRef("sim/cockpit2/EFIS/map_range_copilot"), 3);
    XPLMSetDataf(XPLMFindDataRef("sim/cockpit2/EFIS/map_range_nm"), 80);
    XPLMSetDataf(XPLMFindDataRef("sim/cockpit2/EFIS/map_range_nm_copilot"), 80);
    memset(&guidance, 0, sizeof(guidance));
    guidance_inputs.powered = 1;
    plugin_enabled = 1;
}
static void exercise(void)
{
    float preset;
    int i;
    assert(efis[0].mode == 2 && efis[0].range_index == 4 && refs.side[0].nd_range_nm == 80);
    assert(efis[1].mode == 2 && efis[1].range_index == 4);
    {
        MockRef *steps = XPLMFindDataRef("sim/cockpit2/EFIS/map_range_steps");
        assert(steps->array[0] == 1 && steps->array[4] == 80 && steps->array[7] == 640);
    }
    near(XPLMGetDataf(XPLMFindDataRef("a380x/xp12/efis/captain/range_nm")), 80);
    assert(XPLMGetDatai(XPLMFindDataRef("a380x/xp12/efis/captain/powered")) == 1);
    command(0, "wpt_toggle");
    assert(efis[0].wpt && !efis[1].wpt && XPLMGetDatai(efis_boundary[0].wpt));
    command(1, "vord_toggle");
    assert(efis[1].vord && !efis[0].vord);
    command(0, "mode_up");
    assert(efis[0].mode == 3 && efis[0].range_nm == 40);
    command(0, "mode_up");
    assert(efis[0].mode == 4 && efis[0].range_nm == 80);
    command(0, "mode_down");
    assert(efis[0].mode == 3 && efis[0].range_nm == 40);
    assert(efis[1].mode == 2 && efis[1].range_nm == 80);
    for (i = 0; i < 10; ++i) command(0, "range_down");
    assert(efis[0].range_index == 0 && efis[0].zoom && efis[0].range_nm == 1);
    for (i = 0; i < 10; ++i) command(0, "range_up");
    assert(efis[0].range_index == 7 && !efis[0].zoom && efis[0].range_nm == 640);
    XPLMSetDatai(efis_boundary[0].mode, -1);
    efis_update(.1f);
    assert(efis[0].mode == 2 && efis[0].range_nm == 80);
    XPLMSetDatai(efis_boundary[0].range, 8);
    efis_update(.1f);
    assert(efis[0].mode == 2 && efis[0].range_nm == 80);
    command(0, "baro_up"); near(efis[0].qnh_hpa, 1014);
    command(0, "baro_std"); near(refs.side[0].baro_hpa_value, 1013.25f);
    command(0, "baro_up");
    near(efis[0].baro_preset_hpa, 1015); near(efis[0].qnh_hpa, 1014);
    efis_update(.1f); near(refs.side[0].baro_hpa_value, 1013.25f);
    command(0, "baro_qnh"); near(refs.side[0].baro_hpa_value, 1015);
    near(efis[1].qnh_hpa, 1013.25f);
    command(0, "baro_unit_toggle"); assert(efis[0].baro_inhg && !efis[1].baro_inhg);
    preset = roundf(1015 / efis_hpa_per_inhg * 100) * .01f + .01f;
    command(0, "baro_up"); near(efis[0].qnh_hpa / efis_hpa_per_inhg, preset);
    for (i = 0; i < 400; ++i) command(0, "baro_up");
    near(efis[0].qnh_hpa, 1100);
    for (i = 0; i < 1100; ++i) command(0, "baro_down");
    near(efis[0].qnh_hpa, 745);
    XPLMSetDataf(efis_boundary[0].baro, 1001 / efis_hpa_per_inhg);
    efis_update(.1f); near(efis[0].baro_preset_hpa, 1001);
    XPLMSetDatai(efis_boundary[0].standard, 1);
    XPLMSetDataf(efis_boundary[0].baro, 1013.25f / efis_hpa_per_inhg);
    efis_update(.1f); near(efis[0].baro_preset_hpa, 1001);
    XPLMSetDataf(efis_boundary[0].baro, 1008 / efis_hpa_per_inhg);
    efis_update(.1f); near(efis[0].baro_preset_hpa, 1008); near(refs.side[0].baro_hpa_value, 1013.25f);
    command(0, "baro_qnh"); near(refs.side[0].baro_hpa_value, 1008);
    command(0, "ls_toggle"); assert(efis[0].ls && !efis[1].ls && guidance.ls1);
    command(0, "ls_toggle"); assert(!efis[0].ls);
    guidance.loc_armed = 1; efis_update(.1f); assert(efis[0].ls && efis[1].ls);
    command(0, "ls_toggle"); efis_update(.1f); assert(!efis[0].ls && efis[1].ls);
    guidance.loc_armed = 0; efis_update(.1f);
    guidance.loc_armed = 1; efis_update(.1f); assert(efis[0].ls);
    command(1, "vv_toggle"); assert(efis[1].vv && !efis[0].vv);
    command(0, "wx_toggle"); command(0, "taxi_toggle");
    assert(efis[0].wx_requested && efis[0].taxi_requested && !XPLMGetDatai(efis_boundary[0].wx));
    assert(!efis[1].wx_requested && !efis[1].taxi_requested);
    /* WX and TERR: one ND surveillance overlay (FBW pSurvFilter NONE / WX / TERR). */
    command(0, "terr_toggle");
    assert(efis[0].terr && !efis[0].wx_requested && XPLMGetDatai(efis_boundary[0].terr) && !efis[1].terr);
    command(0, "wx_toggle");
    assert(efis[0].wx_requested && !efis[0].terr && !XPLMGetDatai(efis_boundary[0].terr));
    command(0, "wx_toggle"); assert(!efis[0].wx_requested && !efis[0].terr);
    command(0, "terr_toggle"); command(0, "terr_toggle"); assert(!efis[0].terr && !efis[0].wx_requested);
    command(0, "wx_toggle"); XPLMSetDatai(efis_boundary[0].terr, 1); efis_update(.1f);
    assert(efis[0].terr && !efis[0].wx_requested);   /* stock EFIS_terrain_on replaces WX too */
    efis_update(.1f); assert(efis[0].terr);
    command(0, "terr_toggle"); assert(!efis[0].terr && !XPLMGetDatai(efis_boundary[0].terr));
    command(0, "vor1_toggle"); command(1, "vor2_toggle");
    assert(XPLMGetDatai(efis_boundary[0].vor1) == 2 && XPLMGetDatai(efis_boundary[1].vor1) == 1);
    assert(XPLMGetDatai(efis_boundary[1].vor2) == 2 && XPLMGetDatai(efis_boundary[0].vor2) == 1);
    plan_entry = 0;
    command(0, "plan_previous"); assert(plan_entry == 0);
    for (i = 0; i < 10; ++i) command(0, "plan_next");
    assert(plan_entry == 2);
    command(1, "plan_previous"); assert(plan_entry == 1);
    plan_count = 0; command(0, "plan_next"); assert(plan_entry == 1); plan_count = 3;
    guidance_inputs.powered = 0; efis_update(.1f); assert(!efis[0].powered && !efis[1].powered);
    plugin_enabled = 0; command(0, "vv_toggle"); assert(!efis[0].vv); plugin_enabled = 1;
}
static void frames(int count) { while (count-- > 0) { mock_time += .1f; efis_update(.1f); } }
static void airport(const char *icao) { mock_airport = 1; snprintf(mock_icao, sizeof(mock_icao), "%s", icao); }
static int units(int captain, int first_officer)
{
    return efis[0].baro_inhg == captain && efis[1].baro_inhg == first_officer;
}
/* "Default Barometer Unit" of the flyPad: AUTO by the nearest airport, IN HG or HPA; once per flight, then the knobs rule. */
static void test_start_unit(void)
{
    static const struct { const char *icao; int inhg; } place[] = {
        {"KJFK", 1}, {"CYYZ", 1}, {"MMMX", 1}, {"PANC", 1}, {"RJTT", 1}, {"ROAH", 1}, {"TIST", 1}, {"TJSJ", 1},
        {"EGLL", 0}, {"LFBO", 0}, {"OMDB", 0}, {"RKSI", 0}, {"RPLL", 0}, {"TNCM", 0}, {"TFFF", 0}, {"YSSY", 0}};
    int i;
    flypad_entries = flypad_saves = 0; ++flypad_revision;
    mock_rescans = 0; mock_airport = -1;
    setup(); assert(efis_init());
    /* nothing saved = AUTO: waits until the new flight is in its place, then for the airports around it */
    frames(28); assert(units(0, 0) && !mock_rescans);
    frames(3); assert(units(0, 0) && mock_rescans == 1);
    frames(50); assert(units(0, 0) && mock_rescans == 1);
    airport("KJFK"); frames(1); assert(units(1, 1));
    /* each pilot's knob rules from then on, whatever else is saved */
    command(1, "baro_unit_toggle"); frames(5); assert(units(1, 0));
    airport("KLAX"); flypad_save("EFB_LANGUAGE", "en"); frames(50); assert(units(1, 0) && mock_rescans == 1);
    /* chosen on the page in flight: at once on both, from the airports already known */
    flypad_save("CONFIG_INIT_BARO_UNIT", "HPA"); frames(1); assert(units(0, 0));
    flypad_save("CONFIG_INIT_BARO_UNIT", "IN%20HG"); frames(1); assert(units(1, 1));
    airport("EDDF"); flypad_save("CONFIG_INIT_BARO_UNIT", "AUTO"); frames(1); assert(units(0, 0) && mock_rescans == 1);
    /* the aircraft is loaded again at each of these places */
    for (i = 0; i < ARRAY_LEN(place); ++i) {
        efis_new_flight(); airport(place[i].icao);
        efis[0].baro_inhg = efis[1].baro_inhg = !place[i].inhg;
        frames(28); assert(units(!place[i].inhg, !place[i].inhg) && mock_rescans == 1 + i);
        frames(4); assert(units(place[i].inhg, place[i].inhg) && mock_rescans == 2 + i);
    }
    airport("KJFK"); efis_new_flight(); frames(40); assert(units(1, 1));
    mock_airport = 0; efis_new_flight(); frames(40); assert(units(0, 0));          /* none within range: hPa */
    /* turned by the pilot before the airports are known: that stays */
    mock_airport = -1; efis_new_flight(); frames(40);
    command(0, "baro_unit_toggle"); airport("KJFK"); frames(40); assert(units(1, 0));
    /* a fixed unit needs no airport */
    mock_airport = -1; flypad_save("CONFIG_INIT_BARO_UNIT", "IN%20HG"); frames(1); assert(units(1, 1));
    command(0, "baro_unit_toggle"); command(1, "baro_unit_toggle"); assert(units(0, 0));
    i = mock_rescans; efis_new_flight(); frames(1); assert(units(1, 1) && mock_rescans == i);
    assert(!flypad_saves);
    efis_shutdown();
}

static int options(int side, int cstr, int wpt, int vord, int ndb, int arpt)
{
    const EfisSide *s = &efis[side];
    const EfisBoundary *b = &efis_boundary[side];
    return s->cstr == cstr && s->wpt == wpt && s->vord == vord && s->ndb == ndb && s->arpt == arpt &&
        XPLMGetDatai(b->cstr) == cstr && XPLMGetDatai(b->wpt) == wpt && XPLMGetDatai(b->vord) == vord &&
        XPLMGetDatai(b->ndb) == ndb && XPLMGetDatai(b->arpt) == arpt;
}
static void stock_options(int side, int on)
{
    EfisBoundary *b = &efis_boundary[side];
    XPLMSetDatai(b->cstr, on); XPLMSetDatai(b->wpt, on); XPLMSetDatai(b->vord, on);
    XPLMSetDatai(b->ndb, on); XPLMSetDatai(b->arpt, on);
}
/* The ND option keys: all off at the start of a flight whatever X-Plane has put there; WPT / VOR.D / NDB one selection,
 * CSTR and ARPT on their own. */
static void test_options(void)
{
    static const char *const stock[] = {"EFIS_data_on", "EFIS_fix_on", "EFIS_vor_on", "EFIS_ndb_on", "EFIS_airport_on"};
    char name[96];
    int i, side;
    flypad_entries = 0; ++flypad_revision; mock_airport = 0;
    setup();
    for (i = 0; i < 10; ++i) {
        snprintf(name, sizeof(name), "sim/cockpit2/EFIS/%s%s", stock[i / 2], i & 1 ? "_copilot" : "");
        XPLMSetDatai(XPLMFindDataRef(name), 1);
    }
    assert(efis_init());
    for (side = 0; side < 2; ++side) assert(options(side, 0, 0, 0, 0, 0));
    frames(10); stock_options(0, 1); stock_options(1, 1); frames(1);      /* X-Plane restores its own while it loads */
    for (side = 0; side < 2; ++side) assert(options(side, 0, 0, 0, 0, 0));
    frames(30);
    for (side = 0; side < 2; ++side) assert(options(side, 0, 0, 0, 0, 0));
    command(0, "wpt_toggle"); frames(2); assert(options(0, 0, 1, 0, 0, 0) && options(1, 0, 0, 0, 0, 0));
    command(0, "vord_toggle"); frames(2); assert(options(0, 0, 0, 1, 0, 0));
    command(0, "ndb_toggle"); frames(2); assert(options(0, 0, 0, 0, 1, 0));
    command(0, "cstr_toggle"); command(0, "arpt_toggle"); frames(2); assert(options(0, 1, 0, 0, 1, 1));
    command(0, "ndb_toggle"); frames(2); assert(options(0, 1, 0, 0, 0, 1));
    command(0, "wpt_toggle"); command(0, "arpt_toggle"); frames(2); assert(options(0, 1, 1, 0, 0, 0));
    /* hardware writes one dataref and knows no exclusive group: the newest one stays */
    XPLMSetDatai(efis_boundary[0].vord, 1); frames(2); assert(options(0, 1, 0, 1, 0, 0));
    XPLMSetDatai(efis_boundary[0].ndb, 1); frames(2); assert(options(0, 1, 0, 0, 1, 0));
    XPLMSetDatai(efis_boundary[0].ndb, 0); frames(2); assert(options(0, 1, 0, 0, 0, 0));
    /* a new flight starts without them; the pilot's key counts at once */
    command(1, "wpt_toggle"); efis_new_flight(); frames(1);
    for (side = 0; side < 2; ++side) assert(options(side, 0, 0, 0, 0, 0));
    command(1, "vord_toggle"); frames(40); assert(options(0, 0, 0, 0, 0, 0) && options(1, 0, 0, 1, 0, 0));
    efis_shutdown();
    mock_airport = -1;
}

/* Everything the option syncs is equal on both panels */
static int synced(void)
{
    const EfisSide *a = &efis[0], *b = &efis[1];
    return a->cstr == b->cstr && a->wpt == b->wpt && a->vord == b->vord && a->ndb == b->ndb && a->arpt == b->arpt &&
        a->vor1 == b->vor1 && a->vor2 == b->vor2 && a->terr == b->terr && a->traf == b->traf && a->ls == b->ls &&
        a->vv == b->vv && a->wx_requested == b->wx_requested && a->taxi_requested == b->taxi_requested &&
        a->mode == b->mode && a->range_index == b->range_index && a->zoom == b->zoom && a->range_nm == b->range_nm &&
        a->baro_std == b->baro_std && a->baro_inhg == b->baro_inhg && a->qnh_hpa == b->qnh_hpa &&
        a->baro_preset_hpa == b->baro_preset_hpa && a->baro_preset_visible == b->baro_preset_visible &&
        guidance.ls1 == guidance.ls2;
}
/* Rotary switches of a home cockpit: every position directly, on its own side only, and a mode switch leaves the range alone. */
static void test_positions(void)
{
    static const float range_nm[8] = {1, 10, 20, 40, 80, 160, 320, 640};
    int side, mode, range;
    flypad_entries = 0; ++flypad_revision; mock_airport = 0;
    setup(); assert(efis_init()); frames(40);
    for (side = 0; side < 2; ++side) {
        EfisSide other = efis[!side];
        for (range = 7; range >= 0; --range) {
            efis_set_position(side, EFIS_RANGE_UP, range);
            for (mode = 4; mode >= 0; --mode) {
                efis_set_position(side, EFIS_MODE_UP, mode);
                assert(efis[side].mode == mode && efis[side].range_index == range && efis[side].range_nm == range_nm[range]);
                assert(efis[side].zoom == (range == 0) && refs.side[side].nd_mode == mode && refs.side[side].nd_range_nm == range_nm[range]);
                assert(XPLMGetDatai(efis_boundary[side].mode) == mode && XPLMGetDatai(efis_boundary[side].range) == range);
                frames(2);                                   /* X-Plane's own selectors do not answer back */
                assert(efis[side].mode == mode && efis[side].range_index == range);
            }
        }
        assert(!memcmp(&other, &efis[!side], sizeof(other)));
        efis_set_position(side, EFIS_BARO_UNIT, 1); assert(efis[side].baro_inhg);
        efis_set_position(side, EFIS_BARO_UNIT, 1); assert(efis[side].baro_inhg);
        efis_set_position(side, EFIS_BARO_UNIT, 0); assert(!efis[side].baro_inhg);
        efis_set_position(side, EFIS_RANGE_UP, 4); efis_set_position(side, EFIS_MODE_UP, 2);
    }
    flypad_save("FO_SYNC_EFIS_ENABLED", "1"); frames(5);     /* panels that go together */
    efis_set_position(1, EFIS_MODE_UP, 4); efis_set_position(0, EFIS_RANGE_UP, 1);
    assert(synced() && efis[0].mode == 4 && efis[1].range_nm == 10);
    efis_shutdown();
    flypad_entries = 0; ++flypad_revision; mock_airport = -1;
}
/* "Sync EFIS and Audio Controls Between Captain and FO" of the flyPad */
static void test_sync(void)
{
    static const char *const keys[] = {"cstr_toggle", "wpt_toggle", "vord_toggle", "ndb_toggle", "arpt_toggle",
        "vor1_toggle", "vor2_toggle", "terr_toggle", "traf_toggle", "wx_toggle", "taxi_toggle", "ls_toggle", "vv_toggle",
        "mode_up", "mode_down", "range_up", "range_down", "baro_up", "baro_down", "baro_std", "baro_up", "baro_qnh",
        "baro_unit_toggle"};
    EfisSide was[2];
    int i, side, round;
    flypad_entries = 0; ++flypad_revision;
    mock_airport = 0;
    setup(); assert(efis_init()); frames(40);
    for (i = 0; i < 2; ++i) {
        XPLMSetDatai(efis_boundary[i].wpt, 0); XPLMSetDatai(efis_boundary[i].vord, 0);
        XPLMSetDatai(efis_boundary[i].vor1, 1); XPLMSetDatai(efis_boundary[i].vor2, 1);
    }
    frames(1);
    /* off: independent panels; switching it on copies nothing by itself */
    command(0, "cstr_toggle"); command(0, "range_up"); command(0, "baro_up"); command(1, "mode_up"); frames(2);
    assert(efis[0].cstr != efis[1].cstr && efis[0].range_nm == 160 && efis[1].mode == 3 && efis[1].range_nm == 40);
    memcpy(was, efis, sizeof(was));
    flypad_save("FO_SYNC_EFIS_ENABLED", "1"); frames(5);
    assert(!memcmp(was, efis, sizeof(was)));
    /* a value is set, not toggled: the panels were different and become equal */
    command(1, "cstr_toggle"); assert(efis[0].cstr && efis[1].cstr && XPLMGetDatai(efis_boundary[0].cstr));
    assert(efis[0].range_nm == 160 && efis[1].range_nm == 40);               /* only what was changed */
    command(0, "mode_up"); assert(efis[0].mode == 3 && efis[0].range_nm == 80 && efis[1].mode == 3 && efis[1].range_nm == 80);
    command(1, "baro_up"); near(efis[0].qnh_hpa, efis[1].qnh_hpa); near(refs.side[0].baro_hpa_value, efis[1].qnh_hpa);
    /* every key from either side: both panels equal at once, and nothing moves in the frames after it */
    for (round = 0; round < 6; ++round)
        for (i = 0; i < ARRAY_LEN(keys); ++i)
            for (side = 0; side < 2; ++side) {
                command(side, keys[i]);
                assert(synced());
                memcpy(was, efis, sizeof(was));
                frames(3);
                memcpy(was[0].pressed, efis[0].pressed, sizeof(was[0].pressed));
                memcpy(was[1].pressed, efis[1].pressed, sizeof(was[1].pressed));
                assert(!memcmp(was, efis, sizeof(was)));
            }
    /* the airport map (range ZOOM) and back */
    for (i = 0; i < 10; ++i) command(1, "range_down");
    assert(efis[0].zoom && efis[1].zoom && synced());
    command(0, "range_up"); assert(!efis[1].zoom && efis[1].range_nm == 10 && synced());
    /* X-Plane's own selectors (hardware), on one side or on both in the same frame */
    XPLMSetDatai(efis_boundary[1].range, 5); frames(1); assert(efis[0].range_nm == 160 && synced());
    XPLMSetDatai(efis_boundary[0].traf, !efis[0].traf); XPLMSetDatai(efis_boundary[1].ndb, !efis[1].ndb);
    i = efis[0].traf; side = efis[1].ndb; frames(1);
    assert(efis[1].traf == !i && efis[0].ndb == !side && synced());
    XPLMSetDatai(efis_boundary[0].range, 3); XPLMSetDatai(efis_boundary[1].range, 6); frames(1);
    assert(synced()); i = efis[0].range_index; frames(5); assert(synced() && efis[0].range_index == i);
    command(0, "baro_qnh");
    XPLMSetDataf(efis_boundary[1].baro, 1001 / efis_hpa_per_inhg); frames(1);
    near(efis[0].qnh_hpa, 1001); near(efis[1].qnh_hpa, 1001); assert(synced()); frames(3); near(efis[0].qnh_hpa, 1001);
    XPLMSetDatai(efis_boundary[0].standard, 1); XPLMSetDataf(efis_boundary[0].baro, 1013.25f / efis_hpa_per_inhg); frames(3);
    assert(efis[1].baro_std && synced()); near(refs.side[1].baro_hpa_value, 1013.25f); near(efis[1].baro_preset_hpa, 1001);
    command(1, "baro_qnh"); near(refs.side[0].baro_hpa_value, 1001);
    /* LS from the FCU command, and the automatic one when LOC arms */
    while (guidance.ls1) command(0, "ls_toggle");
    guidance.ls2 = 1; frames(1); assert(guidance.ls1 && efis[0].ls && synced());
    command(0, "ls_toggle"); assert(!guidance.ls2); guidance.loc_armed = 1; frames(3); assert(efis[0].ls && synced());
    command(1, "ls_toggle"); frames(3); assert(!efis[0].ls && synced()); guidance.loc_armed = 0;
    /* PLAN scrolling moves the one flight plan once */
    plan_entry = 0; command(0, "plan_next"); assert(plan_entry == 1); frames(2); assert(plan_entry == 1);
    /* off again */
    flypad_save("FO_SYNC_EFIS_ENABLED", "0"); frames(1);
    i = efis[1].vv; command(0, "vv_toggle"); frames(2); assert(efis[1].vv == i && efis[0].vv != i);
    assert(!flypad_saves);
    efis_shutdown();
    flypad_entries = 0; ++flypad_revision; mock_airport = -1;
}

int main(int argc, char **argv)
{
    int cycle, i, first_count = 0;
    if (argc > 1 && !strcmp(argv[1], "--contracts")) {
        setup();
        assert(efis_init());
        for (i = 0; i < command_count; ++i) printf("C %s\n", mock_commands[i].name);
        for (i = 0; i < ref_count; ++i) {
            if (!strncmp(mock_refs[i].name, "a380x/", 6)) printf("D %s\n", mock_refs[i].name);
            else if (!strncmp(mock_refs[i].name, "sim/", 4)) printf("R %s\n", mock_refs[i].name);
        }
        efis_shutdown();
        return 0;
    }
    for (cycle = 0; cycle < 3; ++cycle) {
        setup();
        assert(efis_init());
        if (!cycle) first_count = command_count;
        else assert(command_count == first_count);
        /* Each reload preserves X-Plane's VOR selections and starts without the
         * option keys: clear the switches before checking the buttons again. */
        for (i = 0; i < 2; ++i) {
            XPLMSetDatai(efis_boundary[i].wpt, 0); XPLMSetDatai(efis_boundary[i].vord, 0);
            XPLMSetDatai(efis_boundary[i].vor1, 1); XPLMSetDatai(efis_boundary[i].vor2, 1);
        }
        efis_update(0);
        exercise();
        efis_shutdown();
        for (i = 0; i < command_count; ++i) assert(!mock_commands[i].callback);
        for (i = 0; i < ref_count; ++i)
            if (!strncmp(mock_refs[i].name, "a380x/", 6)) assert(!mock_refs[i].registered);
    }
    setup();
    XPLMSetDatai(XPLMFindDataRef("sim/cockpit2/EFIS/map_mode_copilot"), 4);
    assert(efis_init());
    assert(efis[1].mode == 4 && efis[1].range_index == 4 && efis[1].range_nm == 80);
    efis_shutdown();
    setup();
    XPLMSetDatai(XPLMFindDataRef("sim/cockpit2/EFIS/map_mode_copilot"), 4);
    XPLMSetDataf(XPLMFindDataRef("sim/cockpit2/EFIS/map_range_nm_copilot"), 5);
    assert(efis_init());
    assert(efis[1].mode == 2 && efis[1].range_index == 4 && efis[1].range_nm == 80);
    efis_shutdown();
    test_start_unit();
    test_options();
    test_sync();
    test_positions();
    /* Momentary key travel: rises while held, springs back after End; baro shaft push/pull. */
    setup();
    assert(efis_init());
    {
        MockCommand *c = XPLMFindCommand("a380x/xp12/efis/first_officer/vv_toggle");
        int step;
        assert(c && c->callback);
        c->callback(c, xplm_CommandBegin, c->refcon);
        for (step = 0; step < 10; ++step) { mock_time += 0.01f; efis_update(0.01f); }
        assert(efis[1].pressed[EFIS_VV] == 1.0f && efis[0].pressed[EFIS_VV] == 0.0f);
        c->callback(c, xplm_CommandEnd, c->refcon);
        for (step = 0; step < 10; ++step) { mock_time += 0.01f; efis_update(0.01f); }
        assert(efis[1].pressed[EFIS_VV] == 0.0f && efis[1].vv);
        c = XPLMFindCommand("a380x/xp12/efis/captain/baro_qnh");
        c->callback(c, xplm_CommandBegin, c->refcon);
        for (step = 0; step < 10; ++step) { mock_time += 0.01f; efis_update(0.01f); }
        assert(efis[0].pressed[EFIS_PRESS_BARO] == -1.0f);
        c->callback(c, xplm_CommandEnd, c->refcon);
        c = XPLMFindCommand("a380x/xp12/efis/captain/baro_std");
        c->callback(c, xplm_CommandBegin, c->refcon);
        c->callback(c, xplm_CommandEnd, c->refcon);   /* click: full 80 ms press */
        for (step = 0; step < 8; ++step) { mock_time += 0.01f; efis_update(0.01f); }
        assert(efis[0].pressed[EFIS_PRESS_BARO] > 0.95f);
        for (step = 0; step < 12; ++step) { mock_time += 0.01f; efis_update(0.01f); }
        assert(efis[0].pressed[EFIS_PRESS_BARO] == 0.0f);
    }
    efis_shutdown();
    puts("EFIS: momentary key travel, baro push/pull shaft, independent sides, mode/range compensation, STD preset/baro units/limits, LS arming, unsupported selections, PLAN scrolling, the flyPad's start unit and panel sync, reload cleanup passed");
    return 0;
}
