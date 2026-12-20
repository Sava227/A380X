/* Four independent FlyByWire glareshield underside knobs for X-Plane, and the light level of the panel legends. */
#include "a380x_elec_power.h"
typedef struct {
    const char *name;
    float value;
    XPLMDataRef handle;
    XPLMCommandRef up, down;
    char up_name[96], down_name[96];
} LightingChannel;

static LightingChannel lighting[] = {
    {"captain_flood", 1.0f, NULL, NULL, NULL, "", ""},
    {"integral", 1.0f, NULL, NULL, NULL, "", ""},
    {"lcd", 1.0f, NULL, NULL, NULL, "", ""},
    {"first_officer_flood", 1.0f, NULL, NULL, NULL, "", ""},
};
static XPLMDataRef lighting_panel_brightness;
#include "a380x_fcu_lighting.h"
static const char *fcu_light_names[FCU_LIGHT_COUNT] = {
    "ap1_light", "ap2_light", "fd_light", "athr_light", "loc_light",
    "altitude_hold_light", "approach_light"
};
static XPLMDataRef fcu_light_handles[FCU_LIGHT_COUNT];
static float lighting_fcu_get(void *refcon)
{
    float levels[FCU_LIGHT_COUNT];
    a380x_fcu_light_levels(&guidance, plugin_enabled && guidance_inputs.powered,
                           lighting[1].value, levels);
    return levels[(intptr_t)refcon];
}
static int lighting_fcu_get_int(void *refcon) { return lighting_fcu_get(refcon) > 0; }

/* Printed legends (decal_a380x_cockpit_decal_emis.obj, panel_a380_cockpit_mip03_4k.obj; testers 2026-12: "INTEG LT
 * doesn't dim"): the glareshield follows the INTEG knob under it, every other panel the pedestal INTEG LT knob (FBW
 * potentiometers 84 and 85). Both need DC 1 or DC ESS. lighting/integral stays the bare knob: the flyPad's light
 * presets step it until it matches. */
enum { LEGEND_GLARESHIELD, LEGEND_PANEL, LEGEND_COUNT };
static const char *const lighting_legend_names[LEGEND_COUNT] = {
    "a380x/xp12/lighting/legend_glareshield", "a380x/xp12/lighting/legend_panel"};
static XPLMDataRef lighting_legend_handles[LEGEND_COUNT], lighting_integ_lt;
static float lighting_legend_get(void *refcon)
{
    float level = lighting[1].value;
    if (!plugin_enabled || !a380x_power_any(A380X_ELN_BIT(A380X_ELN_DC1) | A380X_ELN_BIT(A380X_ELN_DC_ESS), 1)) return 0.0f;
    if ((intptr_t)refcon == LEGEND_PANEL) {
        /* registered after this module (cfb_init) */
        if (!lighting_integ_lt) lighting_integ_lt = XPLMFindDataRef("a380x/xp12/cockpit/pedestal_panel_lt");
        level = lighting_integ_lt ? XPLMGetDataf(lighting_integ_lt) : 1.0f;
    }
    return isfinite(level) ? fminf(1.0f, fmaxf(0.0f, level)) : 1.0f;
}
static int lighting_legend_get_int(void *refcon) { return (int)lroundf(lighting_legend_get(refcon) * 100.0f); }

static void lighting_sync_flood(int index)
{
    float value;
    int spot;
    if (!lighting_panel_brightness || (index != 0 && index != 3)) return;
    value = lighting[index].value;
    spot = index == 0 ? 1 : 2;
    XPLMSetDatavf(lighting_panel_brightness, &value, spot, 1);
}

static float lighting_get(void *refcon) { return ((LightingChannel *)refcon)->value; }
static int lighting_get_int(void *refcon) { return (int)lroundf(((LightingChannel *)refcon)->value * 100.0f); }

static int lighting_command(XPLMCommandRef command, XPLMCommandPhase phase, void *refcon)
{
    int i;
    (void)refcon;
    if (!plugin_enabled || phase != xplm_CommandBegin) return 1;
    for (i = 0; i < ARRAY_LEN(lighting); ++i) {
        LightingChannel *channel = &lighting[i];
        float step = command == channel->up ? 0.05f : command == channel->down ? -0.05f : 0.0f;
        if (step != 0.0f) {
            channel->value = fminf(1.0f, fmaxf(0.0f, roundf((channel->value + step) * 20.0f) / 20.0f));
            lighting_sync_flood(i);
            break;
        }
    }
    return 1;
}

static void lighting_shutdown(void)
{
    int i;
    for (i=0;i<FCU_LIGHT_COUNT;++i) {
        if(fcu_light_handles[i]) XPLMUnregisterDataAccessor(fcu_light_handles[i]);
        fcu_light_handles[i]=NULL;
    }
    for (i = 0; i < LEGEND_COUNT; ++i) {
        if (lighting_legend_handles[i]) XPLMUnregisterDataAccessor(lighting_legend_handles[i]);
        lighting_legend_handles[i] = NULL;
    }
    lighting_integ_lt = NULL;
    for (i = 0; i < ARRAY_LEN(lighting); ++i) {
        LightingChannel *channel = &lighting[i];
        if (channel->up) { XPLMUnregisterCommandHandler(channel->up, lighting_command, 1, NULL); channel->up = NULL; }
        if (channel->down) { XPLMUnregisterCommandHandler(channel->down, lighting_command, 1, NULL); channel->down = NULL; }
        if (channel->handle) { XPLMUnregisterDataAccessor(channel->handle); channel->handle = NULL; }
    }
}

static int lighting_init(void)
{
    int i;
    char name[96];
    lighting_panel_brightness = XPLMFindDataRef("sim/cockpit2/switches/panel_brightness_ratio");
    if (!lighting_panel_brightness) return 0;
    for (i = 0; i < ARRAY_LEN(lighting); ++i) {
        LightingChannel *channel = &lighting[i];
        /* the flood knobs start OFF: they now light the panel (generic lights, a380x_elec_adapter.inc) */
        channel->value = (i == 0 || i == 3) ? 0.0f : 1.0f;
        snprintf(name, sizeof(name), "a380x/xp12/lighting/%s", channel->name);
        if (XPLMFindDataRef(name)) { lighting_shutdown(); return 0; }
        channel->handle = XPLMRegisterDataAccessor(name, xplmType_Int | xplmType_Float, 0,
            lighting_get_int, NULL, lighting_get, NULL, NULL, NULL, NULL, NULL,
            NULL, NULL, NULL, NULL, channel, NULL);
        if (!channel->handle) { lighting_shutdown(); return 0; }
        snprintf(channel->up_name, sizeof(channel->up_name), "a380x/xp12/lighting/%s_up", channel->name);
        snprintf(channel->down_name, sizeof(channel->down_name), "a380x/xp12/lighting/%s_down", channel->name);
        channel->up = XPLMCreateCommand(channel->up_name, channel->up_name);
        channel->down = XPLMCreateCommand(channel->down_name, channel->down_name);
        if (!channel->up || !channel->down) { lighting_shutdown(); return 0; }
        XPLMRegisterCommandHandler(channel->up, lighting_command, 1, NULL);
        XPLMRegisterCommandHandler(channel->down, lighting_command, 1, NULL);
    }
    lighting_sync_flood(0);
    lighting_sync_flood(3);
    for(i=0;i<FCU_LIGHT_COUNT;++i) {
        snprintf(name,sizeof(name),"a380x/xp12/fcu/%s",fcu_light_names[i]);
        if(XPLMFindDataRef(name)) {lighting_shutdown();return 0;}
        fcu_light_handles[i]=XPLMRegisterDataAccessor(name,xplmType_Int|xplmType_Float,0,
            lighting_fcu_get_int,NULL,lighting_fcu_get,NULL,NULL,NULL,NULL,NULL,
            NULL,NULL,NULL,NULL,(void *)(intptr_t)i,NULL);
        if(!fcu_light_handles[i]) {lighting_shutdown();return 0;}
    }
    for (i = 0; i < LEGEND_COUNT; ++i) {
        if (XPLMFindDataRef(lighting_legend_names[i])) { lighting_shutdown(); return 0; }
        lighting_legend_handles[i] = XPLMRegisterDataAccessor(lighting_legend_names[i], xplmType_Int | xplmType_Float, 0,
            lighting_legend_get_int, NULL, lighting_legend_get, NULL, NULL, NULL, NULL, NULL,
            NULL, NULL, NULL, NULL, (void *)(intptr_t)i, NULL);
        if (!lighting_legend_handles[i]) { lighting_shutdown(); return 0; }
    }
    return 1;
}
