/* SPDX-License-Identifier: GPL-3.0-or-later
 * Low-pass / high-pass filters on the plugin's own FMOD channels (the FlyByWire sound pack's Wwise LPF / HPF curves).
 *
 * XPLMSound has no filter call, but the channels XPLMPlayPCMOnBus returns are X-Plane's FMOD core channels and
 * X-Plane's FMOD core library is loaded in the process with its C API exported (a380x_fmod_doppler.h uses the same
 * route). Checked offline against X-Plane 12.4's libfmod.dylib (FMOD 2.02.29, dlopen'ed by a probe program):
 *  - "FMOD Lowpass Simple" is DSP type 20 and "FMOD Highpass Simple" type 26, each with one parameter,
 *    "Cutoff freq", 10 .. 22000 Hz (a one-pole 6 dB / octave filter: Wwise's own voice filter is of that kind);
 *  - a DSP must be removed from its channel before FMOD_DSP_Release succeeds (else FMOD_ERR_DSP_INUSE);
 *  - a DSP left on a channel that ended by itself can be added to a new channel (RemoveDSP on the dead channel
 *    returns FMOD_ERR_INVALID_HANDLE, harmlessly).
 * The DSP types are looked up by name once (another FMOD build may number them differently). The filters are only
 * used on channels of the FMOD system they were made on; when a function or a type is missing, or X-Plane's FMOD
 * system changes, nothing is filtered and the sounds play as before.
 */
#ifndef A380X_FMOD_FILTER_H
#define A380X_FMOD_FILTER_H
#include <stdio.h>
#include <string.h>
#include "XPLMSound.h"
#include "XPLMUtilities.h"
#if IBM
#include <windows.h>
#else
#include <dlfcn.h>
#endif

typedef struct A380XFmodSystem A380XFmodSystem;
typedef struct A380XFmodDsp A380XFmodDsp;
typedef int (*A380XFmodGetSystemFn)(FMOD_CHANNEL *channel, A380XFmodSystem **system);
typedef int (*A380XFmodCreateDspFn)(A380XFmodSystem *system, int type, A380XFmodDsp **dsp);
typedef int (*A380XFmodDspInfoFn)(A380XFmodDsp *dsp, char *name, unsigned int *version, int *channels, int *width, int *height);
typedef int (*A380XFmodDspReleaseFn)(A380XFmodDsp *dsp);
typedef int (*A380XFmodDspFloatFn)(A380XFmodDsp *dsp, int index, float value);
typedef int (*A380XFmodDspBypassFn)(A380XFmodDsp *dsp, int bypass);
typedef int (*A380XFmodAddDspFn)(FMOD_CHANNEL *channel, int index, A380XFmodDsp *dsp);
typedef int (*A380XFmodRemoveDspFn)(FMOD_CHANNEL *channel, A380XFmodDsp *dsp);

static struct {
    int looked, ok, lp_type, hp_type;
    A380XFmodSystem *system;
    A380XFmodGetSystemFn get_system;
    A380XFmodCreateDspFn create;
    A380XFmodDspInfoFn info;
    A380XFmodDspReleaseFn release;
    A380XFmodDspFloatFn set_float;
    A380XFmodDspBypassFn bypass;
    A380XFmodAddDspFn add;
    A380XFmodRemoveDspFn remove;
} a380x_ff;

static void *a380x_ff_symbol(const char *name)
{
    void *symbol = NULL;
#if IBM
    HMODULE module = GetModuleHandleA("fmod.dll");
    FARPROC proc = module ? GetProcAddress(module, name) : NULL;
    if (proc) memcpy(&symbol, &proc, sizeof(symbol));
#else
    symbol = dlsym(RTLD_DEFAULT, name);
#endif
    return symbol;
}
#define A380X_FF_LOAD(field, name) do { void *s_ = a380x_ff_symbol(name); if (!s_) return 0; memcpy(&a380x_ff.field, &s_, sizeof(s_)); } while (0)
static int a380x_ff_resolve(void)
{
    A380X_FF_LOAD(get_system, "FMOD_Channel_GetSystemObject");
    A380X_FF_LOAD(create, "FMOD_System_CreateDSPByType");
    A380X_FF_LOAD(info, "FMOD_DSP_GetInfo");
    A380X_FF_LOAD(release, "FMOD_DSP_Release");
    A380X_FF_LOAD(set_float, "FMOD_DSP_SetParameterFloat");
    A380X_FF_LOAD(bypass, "FMOD_DSP_SetBypass");
    A380X_FF_LOAD(add, "FMOD_Channel_AddDSP");
    A380X_FF_LOAD(remove, "FMOD_Channel_RemoveDSP");
    return 1;
}
#undef A380X_FF_LOAD

/* 1 when the filters work (looked up once, with the first filtered channel the plugin plays; logged once). */
static int a380x_fmod_filters_ready(FMOD_CHANNEL *channel)
{
    int type;
    char line[200];
    if (a380x_ff.looked) return a380x_ff.ok;
    if (!channel) return 0;
    a380x_ff.looked = 1;
    a380x_ff.lp_type = a380x_ff.hp_type = -1;
    if (!a380x_ff_resolve()) {
        XPLMDebugString("A380X sound: FMOD filters off (X-Plane's FMOD C API not found): Wwise LPF / HPF not applied\n");
        return 0;
    }
    if (a380x_ff.get_system(channel, &a380x_ff.system) != 0 || !a380x_ff.system) {
        XPLMDebugString("A380X sound: FMOD filters off (no FMOD system behind the channel): Wwise LPF / HPF not applied\n");
        return 0;
    }
    for (type = 1; type < 64 && (a380x_ff.lp_type < 0 || a380x_ff.hp_type < 0); ++type) {
        A380XFmodDsp *dsp = NULL;
        char name[64];
        if (a380x_ff.create(a380x_ff.system, type, &dsp) != 0 || !dsp) continue;
        memset(name, 0, sizeof(name));
        if (a380x_ff.info(dsp, name, NULL, NULL, NULL, NULL) == 0) {
            name[sizeof(name) - 1] = 0;
            if (!strcmp(name, "FMOD Lowpass Simple")) a380x_ff.lp_type = type;
            else if (!strcmp(name, "FMOD Highpass Simple")) a380x_ff.hp_type = type;
        }
        a380x_ff.release(dsp);
    }
    a380x_ff.ok = a380x_ff.lp_type > 0 && a380x_ff.hp_type > 0;
    if (a380x_ff.ok)
        snprintf(line, sizeof(line), "A380X sound: FMOD filters ready (Lowpass Simple type %d, Highpass Simple type %d)\n",
                 a380x_ff.lp_type, a380x_ff.hp_type);
    else
        snprintf(line, sizeof(line), "A380X sound: FMOD filters off (DSP types missing: lowpass %d, highpass %d): "
                 "Wwise LPF / HPF not applied\n", a380x_ff.lp_type, a380x_ff.hp_type);
    XPLMDebugString(line);
    return a380x_ff.ok;
}
/* 1 when the channel belongs to the FMOD system the filters are made on. */
static int a380x_fmod_filter_channel_ok(FMOD_CHANNEL *channel)
{
    A380XFmodSystem *system = NULL;
    return channel && a380x_fmod_filters_ready(channel) && a380x_ff.get_system(channel, &system) == 0 && system == a380x_ff.system;
}
/* A new low-pass (highpass 0) or high-pass filter, bypassed; NULL when the filters do not work. */
static A380XFmodDsp *a380x_fmod_filter_new(FMOD_CHANNEL *channel, int highpass)
{
    A380XFmodDsp *dsp = NULL;
    if (!a380x_fmod_filter_channel_ok(channel)) return NULL;
    if (a380x_ff.create(a380x_ff.system, highpass ? a380x_ff.hp_type : a380x_ff.lp_type, &dsp) != 0 || !dsp) return NULL;
    a380x_ff.bypass(dsp, 1);
    return dsp;
}
static int a380x_fmod_filter_attach(FMOD_CHANNEL *channel, A380XFmodDsp *dsp)
{
    return dsp && a380x_fmod_filter_channel_ok(channel) && a380x_ff.add(channel, 0, dsp) == 0;
}
static void a380x_fmod_filter_detach(FMOD_CHANNEL *channel, A380XFmodDsp *dsp)
{
    if (a380x_ff.ok && channel && dsp) a380x_ff.remove(channel, dsp);
}
/* Cutoff in Hz (10 .. 22000); hz <= 0: bypassed. */
static void a380x_fmod_filter_set(A380XFmodDsp *dsp, float hz)
{
    if (!a380x_ff.ok || !dsp) return;
    if (hz > 0.0f) a380x_ff.set_float(dsp, 0, hz < 10.0f ? 10.0f : hz > 22000.0f ? 22000.0f : hz);
    a380x_ff.bypass(dsp, !(hz > 0.0f));
}
static void a380x_fmod_filter_free(A380XFmodDsp *dsp)
{
    if (a380x_ff.ok && dsp) a380x_ff.release(dsp);
}

#endif
