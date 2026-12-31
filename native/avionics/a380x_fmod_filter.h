/* SPDX-License-Identifier: GPL-3.0-or-later
 * What the plugin's own sounds need of FMOD beyond XPLMSound.h: low-pass / high-pass filters (the FlyByWire sound pack's Wwise
 * LPF / HPF curves, what a fuselage and the air leave of a sound), and a handful of channel functions.
 *
 * The functions are found by their public names in the FMOD library X-Plane has loaded (a380x_fmod_doppler.h) and are used as
 * FMOD's API reference describes them. Measured offline, by a program that loads X-Plane's own copy of the library and calls it:
 *  - "FMOD Lowpass Simple" and "FMOD Highpass Simple" each have one parameter, the cutoff, 10 .. 22000 Hz (6 dB / octave:
 *    Wwise's own voice filter is of that kind);
 *  - a DSP must be removed from its channel before FMOD_DSP_Release succeeds (else FMOD_ERR_DSP_INUSE);
 *  - a DSP left on a channel that ended by itself can be added to a new channel (RemoveDSP on the dead channel
 *    returns FMOD_ERR_INVALID_HANDLE, harmlessly).
 * The DSP types are looked up by name once (another FMOD build may number them differently). The filters are only
 * used on channels of the FMOD system they were made on; when a function or a type is missing, or X-Plane's FMOD
 * system changes, nothing is filtered and the sounds play as before. XPLMSound.h: the system "may well be completely
 * rebuil[t] when the master banks are reloaded"; X-Plane says so before (XPLM_MSG_FMOD_BANK_UNLOADING), and then every filter is
 * freed and a380x_fmod_forget starts anew.
 */
#ifndef A380X_FMOD_FILTER_H
#define A380X_FMOD_FILTER_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "XPLMSound.h"
#include "XPLMUtilities.h"
#include "a380x_fmod_doppler.h"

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

#define A380X_FF_LOAD(field, name) do { void *s_ = a380x_fmod_symbol(name); if (!s_) return 0; memcpy(&a380x_ff.field, &s_, sizeof(s_)); } while (0)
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
/* 1 when the channel belongs to the FMOD system the filters are made on. On another one they are gone with theirs: from then on
 * nobody touches them, not to free them either. */
static int a380x_fmod_filter_channel_ok(FMOD_CHANNEL *channel)
{
    A380XFmodSystem *system = NULL;
    if (!channel || !a380x_fmod_filters_ready(channel) || a380x_ff.get_system(channel, &system) != 0) return 0;
    if (system != a380x_ff.system) a380x_ff.ok = 0;
    return a380x_ff.ok;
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
/* The FMOD system goes away (a new one follows): what was found out about it does not hold any more. The filters are free. */
static void a380x_fmod_forget(void) { memset(&a380x_ff, 0, sizeof(a380x_ff)); }

/* More of FMOD's own channel functions, looked up once; where one is missing a sound plays as before: it begins at once, at its
 * start, in one point, and is as important as every other. */
static struct {
    int looked;
    int (*ramp)(FMOD_CHANNEL *channel, int on);
    int (*position)(FMOD_CHANNEL *channel, unsigned int position, unsigned int unit);
    int (*spread)(FMOD_CHANNEL *channel, float angle);
    int (*pitch)(FMOD_CHANNEL *channel, float ratio);
    int (*priority)(FMOD_CHANNEL *channel, int priority);
    int (*system)(FMOD_CHANNEL *channel, A380XFmodSystem **system);
    int (*voices)(A380XFmodSystem *system, int *voices);
} a380x_fc;
#define A380X_FC_LOAD(field, name) do { void *s_ = a380x_fmod_symbol(name); if (s_) memcpy(&a380x_fc.field, &s_, sizeof(s_)); } while (0)
static void a380x_fc_resolve(void)
{
    if (a380x_fc.looked) return;
    a380x_fc.looked = 1;
    A380X_FC_LOAD(ramp, "FMOD_Channel_SetVolumeRamp");
    A380X_FC_LOAD(position, "FMOD_Channel_SetPosition");
    A380X_FC_LOAD(spread, "FMOD_Channel_Set3DSpread");
    A380X_FC_LOAD(pitch, "FMOD_Channel_SetPitch");
    A380X_FC_LOAD(priority, "FMOD_Channel_SetPriority");
    A380X_FC_LOAD(system, "FMOD_Channel_GetSystemObject");
    A380X_FC_LOAD(voices, "FMOD_System_GetSoftwareChannels");
}
#undef A380X_FC_LOAD
/* Off while a new sound gets its first volume. FMOD glides to a new volume (FMOD_Channel_SetVolumeRamp; measured: 64 samples), and a
 * new channel's volume is 1: on a sound that runs already the glide would come down from there. XPLMSound.h lets a sound begin
 * at X-Plane's next refresh; without the glide its first volume is right whether it waits or not. */
static void a380x_fmod_ramp(FMOD_CHANNEL *channel, int on)
{
    a380x_fc_resolve();
    if (channel && a380x_fc.ramp) a380x_fc.ramp(channel, on);
}
/* The channel's place in its loop, in samples. */
static void a380x_fmod_seek(FMOD_CHANNEL *channel, uint32_t sample)
{
    a380x_fc_resolve();
    if (channel && a380x_fc.position) a380x_fc.position(channel, sample, 2u);   /* FMOD_TIMEUNIT_PCM */
}
/* How wide a stereo sound stands around its place in 3D, degrees (FMOD's own is 0: both sides in one point). */
static void a380x_fmod_spread(FMOD_CHANNEL *channel, float degrees)
{
    a380x_fc_resolve();
    if (channel && a380x_fc.spread) a380x_fc.spread(channel, degrees);
}
/* Pitch as a ratio, 1 = as recorded. FMOD's own function says so (FMOD_Channel_SetPitch); the SDK calls the argument of
 * XPLMSetAudioPitch "audio_pitch_hz" and explains it no further, so that one is only for when FMOD's is not found. */
static void a380x_fmod_pitch(FMOD_CHANNEL *channel, float ratio)
{
    a380x_fc_resolve();
    if (!channel) return;
    if (a380x_fc.pitch) a380x_fc.pitch(channel, ratio); else XPLMSetAudioPitch(channel, ratio);
}
/* FMOD mixes a limited number of sounds; when more play, the least important and then the quietest wait in silence
 * (FMOD_Channel_SetPriority: 0 most important, 128 every sound nobody ranked, 256 least). */
static void a380x_fmod_priority(FMOD_CHANNEL *channel, int priority)
{
    a380x_fc_resolve();
    if (channel && a380x_fc.priority) a380x_fc.priority(channel, priority);
}
/* That number for the FMOD system behind the channel (FMOD_System_GetSoftwareChannels); 0: not known. */
static int a380x_fmod_voices(FMOD_CHANNEL *channel)
{
    A380XFmodSystem *system = NULL;
    int n = 0;
    a380x_fc_resolve();
    if (!channel || !a380x_fc.system || !a380x_fc.voices || a380x_fc.system(channel, &system) != 0 || !system) return 0;
    return a380x_fc.voices(system, &n) == 0 && n > 0 ? n : 0;
}

#endif
