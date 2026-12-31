/* SPDX-License-Identifier: GPL-3.0-or-later
 * The cockpit windows: the pushbutton PROBE & WINDOW HEAT with the heaters behind it (a380x_windows.h), and the switch that takes the
 * glass away (docs/COCKPIT_GLASS.md). The glass is objects/exterior/fuselage/a380x_cockpit_glass.obj, made by
 * tools/build_cockpit_glass.py; it is drawn while a380x/xp12/windows/glass_shown is 1, so without this plugin there is none.
 * flyPad Settings > X-Plane Options > Window Glass: CONFIG_WINDOW_GLASS = 1 (default) or 0. Unity-build include of
 * a380x_avionics.c after a380x_ovhd_lamps.inc. */
#include "a380x_efb.h"
#include "a380x_windows.h"

#define WIN_BUTTON "a380x/xp12/ovhd/pb/probes_window_heat"
/* The click on the pushbutton and X-Plane's own keys for this heat: 0 to AUTO, 1 to ON, 2 to the other position. */
static const struct { const char *name; int way; } win_keys[] = {
    {"sim/ice/window_heat_off", 0}, {"sim/ice/window_heat_on", 1}, {"sim/ice/window_heat_tog", 2},
    {"sim/ice/pitot_heat0_off", 0}, {"sim/ice/pitot_heat0_on", 1}, {"sim/ice/pitot_heat0_tog", 2}};
enum { WIN_KEYS = sizeof win_keys / sizeof *win_keys };

static struct {
    XPLMDataRef shown_ref, hidden_ref, button_ref, heater[A380X_HEATERS], failure[A380X_WINDOWS];
    XPLMCommandRef key[WIN_KEYS], button, toggle;
    unsigned revision;                        /* of the flyPad's settings */
    int read, saved, shown;                   /* saved: the setting as the flyPad has it; shown: the glass */
    float wait;                               /* until the heaters are looked at again */
} win;

/* ---- The glass ---- */
static int win_get_shown(void *r) { return win.shown == (r == NULL); }          /* glass_hidden is the other way round */
static void win_settings(void)
{
    unsigned revision = a380x_efb_settings_revision();
    int saved;
    if (win.read && revision == win.revision) return;
    saved = strcmp(a380x_efb_setting("CONFIG_WINDOW_GLASS", "1"), "0") != 0;
    if (!win.read || saved != win.saved) win.shown = saved;                     /* what the key chose stays when it could not be saved */
    win.saved = saved; win.revision = revision; win.read = 1;
}
static int win_toggle(XPLMCommandRef c, XPLMCommandPhase phase, void *r)
{
    (void)c; (void)r;
    if (phase != xplm_CommandBegin || !plugin_enabled) return 0;
    win_settings();
    win.shown = !win.shown;
    (void)a380x_efb_set_setting("CONFIG_WINDOW_GLASS", win.shown ? "1" : "0");
    win_settings();
    a380x_efb_tell(A380X_EFB_NOTICE, win.shown ? "Window glass: on" : "Window glass: off");
    return 0;
}

/* ---- The heat ---- */
static unsigned char *win_position(void) { return &ovhd_in.pb[A380X_OVHD_PB_PROBES_WINDOW_HEAT]; }
static int win_get_button(void *r) { (void)r; return *win_position(); }
static void win_set_button(void *r, int value) { (void)r; if (plugin_enabled) { *win_position() = value != 0; win.wait = 0.0f; } }
static int win_key(XPLMCommandRef c, XPLMCommandPhase phase, void *r)
{
    int way = (int)(intptr_t)r;
    (void)c;
    if (phase == xplm_CommandBegin) win_set_button(NULL, way == 2 ? !*win_position() : way);
    return 1;                                                                   /* X-Plane turns its switch too, win_heat puts it right; the click is heard */
}
static int win_heater_get(int i)
{
    int v = 0;
    if (a380x_heaters[i].index < 0) return XPLMGetDatai(win.heater[i]);
    XPLMGetDatavi(win.heater[i], &v, a380x_heaters[i].index, 1);
    return v;
}
static void win_heat(int engine, int flying)
{
    A380XHeatIn in = {*win_position(), engine, flying, a380x_power.available ? a380x_power.bus : ~0u, {0}};
    for (int i = 0; i < A380X_WINDOWS; ++i) in.failed[i] = win.failure[i] && XPLMGetDatai(win.failure[i]) == 6;
    for (int i = 0; i < A380X_HEATERS; ++i) {
        int on = a380x_heater_on(&in, i);
        if (!win.heater[i] || win_heater_get(i) == on) continue;
        if (a380x_heaters[i].index < 0) XPLMSetDatai(win.heater[i], on);
        else XPLMSetDatavi(win.heater[i], &on, a380x_heaters[i].index, 1);
    }
}
static void win_update(float dt, int engine, int flying)
{
    win_settings();
    if ((win.wait -= dt) > 0.0f) return;
    win.wait = 0.25f;
    win_heat(engine, flying);
}

/* ---- Start and end ---- */
static XPLMDataRef win_int_ref(const char *name, XPLMGetDatai_f get, XPLMSetDatai_f set, void *r)
{
    return XPLMRegisterDataAccessor(name, xplmType_Int, set != NULL, get, set, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, r, r);
}
static void win_init(void)
{
    int missing = 0;
    memset(&win, 0, sizeof win);
    win_settings();                                                             /* the glass is there when X-Plane loads the aircraft */
    win.shown_ref = win_int_ref("a380x/xp12/windows/glass_shown", win_get_shown, NULL, NULL);
    win.hidden_ref = win_int_ref("a380x/xp12/windows/glass_hidden", win_get_shown, NULL, &win);
    win.button_ref = win_int_ref(WIN_BUTTON, win_get_button, win_set_button, NULL);
    if ((win.toggle = XPLMCreateCommand("a380x/xp12/windows/glass_toggle", "Window glass off / on again (flyPad: Settings > X-Plane Options)")))
        XPLMRegisterCommandHandler(win.toggle, win_toggle, 1, NULL);
    if ((win.button = XPLMCreateCommand(WIN_BUTTON, "PROBE & WINDOW HEAT - AUTO / ON")))
        XPLMRegisterCommandHandler(win.button, win_key, 1, (void *)(intptr_t)2);
    for (int i = 0; i < WIN_KEYS; ++i)
        if ((win.key[i] = XPLMFindCommand(win_keys[i].name))) XPLMRegisterCommandHandler(win.key[i], win_key, 1, (void *)(intptr_t)win_keys[i].way);
    for (int i = 0; i < A380X_HEATERS; ++i) {
        if (i < A380X_WINDOWS) win.failure[i] = XPLMFindDataRef(a380x_heaters[i].failure);
        if ((win.heater[i] = XPLMFindDataRef(a380x_heaters[i].name)) || (i && !strcmp(a380x_heaters[i].name, a380x_heaters[i - 1].name))) continue;
        XPLMDebugString(missing++ ? ", " : "A380X window and probe heat: X-Plane has no ");
        XPLMDebugString(a380x_heaters[i].name);
    }
    if (missing) XPLMDebugString("; that part stays as X-Plane has it\n");
}
static void win_shutdown(void)
{
    for (int i = 0; i < WIN_KEYS; ++i) if (win.key[i]) XPLMUnregisterCommandHandler(win.key[i], win_key, 1, (void *)(intptr_t)win_keys[i].way);
    if (win.button) XPLMUnregisterCommandHandler(win.button, win_key, 1, (void *)(intptr_t)2);
    if (win.toggle) XPLMUnregisterCommandHandler(win.toggle, win_toggle, 1, NULL);
    if (win.button_ref) XPLMUnregisterDataAccessor(win.button_ref);
    if (win.hidden_ref) XPLMUnregisterDataAccessor(win.hidden_ref);
    if (win.shown_ref) XPLMUnregisterDataAccessor(win.shown_ref);
    memset(&win, 0, sizeof win);
}
