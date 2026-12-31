/* SPDX-License-Identifier: GPL-3.0-or-later
 * The sound of the engines, the pack's player (a380x_fbw_sound.inc) and the plugin's own engine (a380x_engine_sound.inc), against a
 * mock XPLM and a mock of FMOD's C functions, for the tests that include it. The mock is as strict as the documents: it stops the
 * test when a sound that is over is still used, a volume or a pitch is no number, or a filter stands on two sounds.
 * A test may define SOUND_MOCK_NO_FMOD: then none of FMOD's functions is found. */
#ifndef TEST_SOUND_MOCK_H
#define TEST_SOUND_MOCK_H
#ifdef SOUND_MOCK_NO_FMOD
#define MOCK_FMOD 0
#else
#define MOCK_FMOD 1
#endif
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "XPLMDataAccess.h"
#include "XPLMPlugin.h"
#include "XPLMUtilities.h"
#include "XPLMSound.h"

/* ---- datarefs ---- */
typedef struct { char name[128]; XPLMDataTypeID type; float v[8]; double d; int registered, empty;   /* empty: 0 values come back, and rubbish */
                 XPLMGetDatai_f gi; XPLMSetDatai_f si; XPLMGetDataf_f gf; XPLMSetDataf_f sf; void *rr, *wr; } MockRef;
static MockRef refs[400];
static int nrefs;
static MockRef *ref_named(const char *name)
{
    int i;
    for (i = 0; i < nrefs; ++i) if (!strcmp(refs[i].name, name)) return &refs[i];
    return NULL;
}
static MockRef *sim(const char *name, XPLMDataTypeID type)
{
    MockRef *r = ref_named(name);
    int i;
    if (r) return r;
    for (i = 0; i < nrefs && refs[i].name[0]; ++i) {}   /* the place of one that was unregistered */
    assert(i < 400);
    if (i == nrefs) ++nrefs;
    r = &refs[i];
    memset(r, 0, sizeof(*r));
    snprintf(r->name, sizeof(r->name), "%s", name);
    r->type = type;
    return r;
}
static void setf(const char *name, int index, float v) { MockRef *r = ref_named(name); assert(r); r->v[index < 0 ? 0 : index] = v; r->d = v; }
XPLMDataRef XPLMFindDataRef(const char *name) { MockRef *r = ref_named(name); return r; }
XPLMDataTypeID XPLMGetDataRefTypes(XPLMDataRef r) { return ((MockRef *)r)->type; }
static int whole(float v) { return v > -2e9f && v < 2e9f ? (int)v : 0; }   /* a whole number is never strange */
int XPLMGetDatai(XPLMDataRef r) { MockRef *m = r; return m->gi ? m->gi(m->rr) : whole(m->v[0]); }
float XPLMGetDataf(XPLMDataRef r) { MockRef *m = r; return m->gf ? m->gf(m->rr) : m->v[0]; }
double XPLMGetDatad(XPLMDataRef r) { return ((MockRef *)r)->d; }
int XPLMGetDatavf(XPLMDataRef r, float *out, int offset, int max)
{
    MockRef *m = r;
    int i;
    if (!out) return 8;
    if (m->empty) { for (i = 0; i < max; ++i) out[i] = 0.0f; return 0; }
    for (i = 0; i < max && offset + i < 8; ++i) out[i] = m->v[offset + i];
    return i;
}
int XPLMGetDatavi(XPLMDataRef r, int *out, int offset, int max)
{
    MockRef *m = r;
    int i;
    if (!out) return 8;
    for (i = 0; i < max && offset + i < 8; ++i) out[i] = whole(m->v[offset + i]);
    return i;
}
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type, int writable,
    XPLMGetDatai_f gi, XPLMSetDatai_f si, XPLMGetDataf_f gf, XPLMSetDataf_f sf, XPLMGetDatad_f gd, XPLMSetDatad_f sd,
    XPLMGetDatavi_f gvi, XPLMSetDatavi_f svi, XPLMGetDatavf_f gvf, XPLMSetDatavf_f svf, XPLMGetDatab_f gb,
    XPLMSetDatab_f sb, void *rr, void *wr)
{
    MockRef *r;
    (void)writable; (void)gd; (void)sd; (void)gvi; (void)svi; (void)gvf; (void)svf; (void)gb; (void)sb;
    assert(!ref_named(name));
    r = sim(name, type);
    r->registered = 1; r->gi = gi; r->si = si; r->gf = gf; r->sf = sf; r->rr = rr; r->wr = wr;
    return r;
}
void XPLMUnregisterDataAccessor(XPLMDataRef r) { MockRef *m = r; assert(m->registered); m->registered = 0; m->name[0] = 0; }
static void seti_accessor(const char *name, int v) { MockRef *r = ref_named(name); assert(r && r->si); r->si(r->wr, v); }

/* ---- commands ---- */
typedef struct { char name[128]; int handlers; XPLMCommandCallback_f cb[8]; void *refcon[8]; } MockCommand;
static MockCommand commands[1000];
static int ncommands, commands_exist = 1;
XPLMCommandRef XPLMFindCommand(const char *name)
{
    int i;
    for (i = 0; i < ncommands; ++i) if (!strcmp(commands[i].name, name)) return &commands[i];
    if (!commands_exist || ncommands >= 1000) return NULL;
    snprintf(commands[ncommands].name, sizeof(commands[0].name), "%s", name);
    return &commands[ncommands++];
}
void XPLMRegisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f cb, int before, void *refcon)
{
    MockCommand *m = c;
    assert(before == 1 && m->handlers < 8);
    m->cb[m->handlers] = cb; m->refcon[m->handlers++] = refcon;
}
void XPLMUnregisterCommandHandler(XPLMCommandRef c, XPLMCommandCallback_f cb, int before, void *refcon)
{
    MockCommand *m = c;
    int i;
    (void)before;
    for (i = 0; i < m->handlers; ++i)
        if (m->cb[i] == cb && m->refcon[i] == refcon) { m->cb[i] = m->cb[m->handlers - 1]; m->refcon[i] = m->refcon[--m->handlers]; return; }
    assert(!"handler not registered");
}
static int handlers_live(void) { int i, n = 0; for (i = 0; i < ncommands; ++i) n += commands[i].handlers; return n; }
static void phase(MockCommand *c, XPLMCommandPhase p) { int i; for (i = 0; i < c->handlers; ++i) assert(c->cb[i](c, p, c->refcon[i]) == 1); }

/* ---- plugin, log ---- */
static char plugin_root[1024];
static char last_log[512];
void XPLMDebugString(const char *s) { snprintf(last_log, sizeof(last_log), "%s", s); fputs(s, stdout); }
XPLMPluginID XPLMGetMyID(void) { return 7; }
void XPLMGetPluginInfo(XPLMPluginID id, char *name, char *path, char *signature, char *description)
{
    (void)id; (void)name; (void)signature; (void)description;
    if (path) snprintf(path, 1024, "%s/mac_x64/A380XAvionics.xpl", plugin_root);
}

/* ---- audio ---- */
typedef struct { int active, loop, bus, channels, rate; float volume, pitch; FMOD_VECTOR pos; int placed, frames;
                 uint32_t samples, seek; int ramp, given; float spread, doppler;   /* FMOD fades every change of volume while ramp is on; given: volumes so far */
                 int priority, doppler_asked, system; float heard, rms, level, fade_min; const void *data;   /* heard: the volume of the last refresh; level: heard x rms */
                 int untold; XPLMPCMComplete_f cb; void *refcon; } MockChannel;                      /* untold: it is over, its callback has not come yet */
static MockChannel channel[1024];
static int plays, tries;
static int late;                         /* X-Plane tells the end of a sound this many pictures later; XPLMSound.h promises no moment */
static int hard_start;                   /* a one-time click may begin at full volume */
static int sound_off;                    /* XPLMPlayPCMOnBus gives NULL; 2: and calls back at once, 3: some pictures later (XPLMSound.h does not say when) */
static struct { XPLMPCMComplete_f cb; void *refcon; int wait; } refusal[64];
static const void *refused_clip;         /* that one is never played */
static float loudest_stop;               /* level (volume x RMS) of the loudest loop stopped while it could be heard */
static int system_now;                   /* which of X-Plane's FMOD systems new sounds belong to */
static int mock_voices = 256;            /* how many sounds FMOD says it mixes at once */
static int doppler_refusals;             /* FMOD says no that often to each channel, although it has a place */
static float mock_rms(const short *x, uint32_t n)
{
    uint32_t i, step = n > 40000u ? 7u : 1u, count = 0;
    double sum = 0.0;
    for (i = 0; i < n; i += step, ++count) sum += (double)x[i] * x[i];
    return (float)(sqrt(sum / count) / 32768.0);
}
FMOD_CHANNEL *XPLMPlayPCMOnBus(void *data, uint32_t size, FMOD_SOUND_FORMAT format, int rate, int channels,
                               int loop, XPLMAudioBus bus, XPLMPCMComplete_f callback, void *refcon)
{
    static int next;   /* in turn: a sound that is over keeps its place for a while, as a stale pointer would find it */
    int i, k;
    assert(data && size >= 4 && format == FMOD_SOUND_FORMAT_PCM16 && rate >= 8000 && (channels == 1 || channels == 2));
    assert(bus == xplm_AudioInterior || bus == xplm_AudioExteriorAircraft);
    ++tries;
    if (sound_off || data == refused_clip) {
        if (sound_off == 3) { for (i = 0; i < 64 && refusal[i].cb; ++i) {} assert(i < 64); refusal[i].cb = callback; refusal[i].refcon = refcon; refusal[i].wait = 4; }
        else if (sound_off != 1 && callback) callback(refcon, (FMOD_RESULT)1);
        return NULL;
    }
    for (k = 0, i = next; k < 1024 && (channel[i].active || channel[i].untold); ++k) i = (i + 1) % 1024;
    assert(k < 1024);
    next = (i + 1) % 1024;
    memset(&channel[i], 0, sizeof(channel[i]));
    channel[i].active = 1; channel[i].loop = loop; channel[i].bus = (int)bus; channel[i].rate = rate;
    channel[i].channels = channels; channel[i].cb = callback; channel[i].refcon = refcon; channel[i].volume = channel[i].pitch = 1.0f;
    channel[i].samples = size / (2u * (uint32_t)channels); channel[i].ramp = 1; channel[i].doppler = 1.0f; channel[i].priority = 128;
    channel[i].data = data; channel[i].rms = mock_rms((const short *)data, size / 2u); channel[i].system = system_now;
    ++plays;
    return (FMOD_CHANNEL *)&channel[i];
}
static void finish(MockChannel *c) { c->active = 0; if (late) c->untold = late; else if (c->cb) c->cb(c->refcon, FMOD_OK); }
static void tell_ends(int at_once)
{
    int i;
    for (i = 0; i < 1024; ++i) if (channel[i].untold && (at_once || !--channel[i].untold)) { channel[i].untold = 0; if (channel[i].cb) channel[i].cb(channel[i].refcon, FMOD_OK); }
    for (i = 0; i < 64; ++i) if (refusal[i].cb && (at_once || !--refusal[i].wait)) { XPLMPCMComplete_f cb = refusal[i].cb; refusal[i].cb = NULL; cb(refusal[i].refcon, (FMOD_RESULT)1); }
}
static int samples_freed;                /* X-Plane may still read the samples of a sound until it has told its end: who frees them earlier is caught */
static void mock_free(void *p)
{
    int i;
    for (i = 0; p && i < 1024; ++i) if (channel[i].data && (const char *)channel[i].data >= (const char *)p && (const char *)channel[i].data - (const char *)p < 256) { assert(!channel[i].active && !channel[i].untold); channel[i].data = NULL; ++samples_freed; }
    free(p);
}
FMOD_RESULT XPLMStopAudio(FMOD_CHANNEL *c)
{
    MockChannel *m = (MockChannel *)c;
    assert(m->active);
    if (m->loop && m->level > loudest_stop) loudest_stop = m->level;
    finish(m);
    return FMOD_OK;
}
FMOD_RESULT XPLMSetAudioPosition(FMOD_CHANNEL *c, FMOD_VECTOR *p, FMOD_VECTOR *v)
{
    MockChannel *m = (MockChannel *)c;
    (void)v; assert(m->active && isfinite(p->x) && isfinite(p->y) && isfinite(p->z)); m->pos = *p; m->placed = 1; return FMOD_OK;
}
FMOD_RESULT XPLMSetAudioFadeDistance(FMOD_CHANNEL *c, float min, float max)   /* negative: back to a sound without a place (XPLMSound.h) */
{
    MockChannel *m = (MockChannel *)c;
    assert(m->active && ((min < 0.0f && max < 0.0f) || (min >= (hard_start ? 0.5f : 1.0f) && max > min)));
    m->placed = min >= 0.0f; m->fade_min = min;
    return FMOD_OK;
}
FMOD_RESULT XPLMSetAudioVolume(FMOD_CHANNEL *c, float v) { MockChannel *m = (MockChannel *)c; assert(m->active && isfinite(v) && v >= 0.0f);
    if (!m->given++ && !hard_start && MOCK_FMOD) assert(!m->ramp);   /* a new channel's volume is 1 (FMOD's reference): a glide down from there would be heard */
    m->volume = v; return FMOD_OK; }
static void mock_pitch(MockChannel *m, float pitch)
{
    assert(m->active && isfinite(pitch) && pitch >= 1.0f / 16.0f - 1e-6f && pitch <= 16.0f + 1e-6f);
    m->pitch = pitch;
}
FMOD_RESULT XPLMSetAudioPitch(FMOD_CHANNEL *c, float pitch) { mock_pitch((MockChannel *)c, pitch); return FMOD_OK; }
/* the audio thread: one-shots end after a few frames */
static void audio_frame(void)
{
    int i;
    tell_ends(0);
    for (i = 0; i < 1024; ++i) if (channel[i].active) {
        channel[i].heard = channel[i].volume;
        channel[i].level = channel[i].heard * channel[i].rms;
        if (!channel[i].loop && ++channel[i].frames > 8) finish(&channel[i]);
    }
}
static int live(int bus, int loops_only)
{
    int i, n = 0;
    for (i = 0; i < 1024; ++i) n += channel[i].active && (bus < 0 || channel[i].bus == bus) && (!loops_only || channel[i].loop);
    return n;
}

/* ---- FlyByWire L:vars as A380XWasm answers them (the plugin's a380x_wasm_owns.inc); NAN: not registered ---- */
#define A380X_WASM_OWNS_INC 1
static double mock_ac1_lvar = NAN;
static double wasm_get_lvar(const char *name, double fallback)
{
    if (!strcmp(name, "A32NX_ELEC_AC_1_BUS_IS_POWERED") && isfinite(mock_ac1_lvar)) return mock_ac1_lvar;
    return fallback;
}

/* ---- X-Plane's FMOD core C API: exported here, found with dlsym like libfmod's; SOUND_MOCK_NO_FMOD: another library ---- */
#if MOCK_FMOD
typedef struct { int live, type, bypass, system; float cutoff; MockChannel *on; } MockDsp;
static MockDsp dsps[512];
static int mock_system[2], dsp_release_refused;
int FMOD_Channel_GetSystemObject(FMOD_CHANNEL *c, void **system);
int FMOD_System_CreateDSPByType(void *system, int type, void **dsp);
int FMOD_DSP_GetInfo(void *dsp, char *name, unsigned *version, int *channels, int *width, int *height);
int FMOD_DSP_Release(void *dsp);
int FMOD_DSP_SetParameterFloat(void *dsp, int index, float value);
int FMOD_DSP_SetBypass(void *dsp, int bypass);
int FMOD_Channel_AddDSP(FMOD_CHANNEL *c, int index, void *dsp);
int FMOD_Channel_RemoveDSP(FMOD_CHANNEL *c, void *dsp);
int FMOD_Channel_GetSystemObject(FMOD_CHANNEL *c, void **system) { assert(c && ((MockChannel *)c)->active); *system = &mock_system[((MockChannel *)c)->system]; return 0; }
int FMOD_System_CreateDSPByType(void *system, int type, void **dsp)
{
    int i;
    assert(system == &mock_system[system_now]);   /* never on one that is gone */
    if (type < 1 || type > 36) return 31;   /* FMOD_ERR_INVALID_PARAM */
    for (i = 0; i < 512 && dsps[i].live; ++i) {}
    assert(i < 512);
    memset(&dsps[i], 0, sizeof(dsps[i]));
    dsps[i].live = 1; dsps[i].type = type; dsps[i].cutoff = 5000.0f; dsps[i].system = system_now;
    *dsp = &dsps[i];
    return 0;
}
int FMOD_DSP_GetInfo(void *dsp, char *name, unsigned *version, int *channels, int *width, int *height)
{
    MockDsp *d = dsp;
    (void)version; (void)channels; (void)width; (void)height;
    assert(d->live);
    strcpy(name, d->type == 20 ? "FMOD Lowpass Simple" : d->type == 26 ? "FMOD Highpass Simple" : "FMOD Something");
    return 0;
}
int FMOD_DSP_Release(void *dsp)
{
    MockDsp *d = dsp;
    assert(d->live);
    if (d->on) { ++dsp_release_refused; return 8; }   /* FMOD_ERR_DSP_INUSE, as the real libfmod */
    d->live = 0;
    return 0;
}
int FMOD_DSP_SetParameterFloat(void *dsp, int index, float value)
{
    MockDsp *d = dsp;
    assert(d->live && index == 0 && value >= 10.0f && value <= 22000.0f);
    d->cutoff = value;
    return 0;
}
int FMOD_DSP_SetBypass(void *dsp, int bypass) { MockDsp *d = dsp; assert(d->live); d->bypass = bypass; return 0; }
int FMOD_Channel_AddDSP(FMOD_CHANNEL *c, int index, void *dsp)
{
    MockDsp *d = dsp;
    MockChannel *m = (MockChannel *)c;
    assert(d->live && m->active && index == 0 && d->system == m->system);
    assert(!d->on || !d->on->active);   /* never on two live channels */
    d->on = m;
    return 0;
}
int FMOD_Channel_RemoveDSP(FMOD_CHANNEL *c, void *dsp)
{
    MockDsp *d = dsp;
    if (!d->live || d->on != (MockChannel *)c || !((MockChannel *)c)->active) return 3;   /* FMOD_ERR_INVALID_HANDLE */
    d->on = NULL;
    return 0;
}
int FMOD_Channel_SetVolumeRamp(FMOD_CHANNEL *c, int on);
int FMOD_Channel_SetPosition(FMOD_CHANNEL *c, unsigned position, unsigned unit);
int FMOD_Channel_Set3DSpread(FMOD_CHANNEL *c, float degrees);
int FMOD_Channel_Set3DDopplerLevel(FMOD_CHANNEL *c, float level);
int FMOD_Channel_SetPitch(FMOD_CHANNEL *c, float pitch);
int FMOD_Channel_SetPriority(FMOD_CHANNEL *c, int priority);
int FMOD_System_GetSoftwareChannels(void *system, int *voices);
int FMOD_Channel_SetVolumeRamp(FMOD_CHANNEL *c, int on) { MockChannel *m = (MockChannel *)c; assert(m->active); m->ramp = on; return 0; }
int FMOD_Channel_SetPosition(FMOD_CHANNEL *c, unsigned position, unsigned unit) { MockChannel *m = (MockChannel *)c; assert(m->active && unit == 2 && position < m->samples); m->seek = position; return 0; }
int FMOD_Channel_SetPitch(FMOD_CHANNEL *c, float pitch) { mock_pitch((MockChannel *)c, pitch); return 0; }
int FMOD_Channel_SetPriority(FMOD_CHANNEL *c, int priority) { MockChannel *m = (MockChannel *)c; assert(m->active && priority >= 0 && priority <= 256); m->priority = priority; return 0; }
int FMOD_System_GetSoftwareChannels(void *system, int *voices) { assert(system == &mock_system[system_now]); *voices = mock_voices; return mock_voices > 0 ? 0 : 1; }
/* A sound has no place before its first XPLMSetAudioPosition ("will set the sound to 3D if it is not already", XPLMSound.h); until
 * then FMOD answers both of these with 40 (FMOD_ERR_NEEDS3D) and does nothing. */
int FMOD_Channel_Set3DSpread(FMOD_CHANNEL *c, float degrees) { MockChannel *m = (MockChannel *)c; assert(m->active && degrees >= 0.0f && degrees <= 360.0f); if (!m->placed) return 40; m->spread = degrees; return 0; }
int FMOD_Channel_Set3DDopplerLevel(FMOD_CHANNEL *c, float level)
{
    MockChannel *m = (MockChannel *)c;
    assert(m->active);
    if (!m->placed || m->doppler_asked++ < doppler_refusals) return 40;
    m->doppler = level;
    return 0;
}
static int dsps_live(void) { int i, n = 0; for (i = 0; i < 512; ++i) n += dsps[i].live; return n; }
static MockDsp *dsp_on(MockChannel *m, int type) { int i; for (i = 0; i < 512; ++i) if (dsps[i].live && dsps[i].on == m && dsps[i].type == type) return &dsps[i]; return NULL; }
#endif

static int plugin_enabled = 1;
#include "test_flypad_settings.h"
#include "a380x_cockpit_lever.inc"
#define free mock_free
#include "a380x_fbw_sound.inc"
#include "a380x_engine_sound.inc"
#undef free
static void frames(int n, float dt)
{
    int i, k;
    for (i = 0; i < n; ++i) {
        fbs_update(dt); engsnd_update(dt);
        for (k = 0; k < 1024; ++k) if (channel[k].active) {
            assert(channel[k].given && channel[k].ramp);                        /* every sound has its volume, changes fade again */
            assert(!channel[k].placed || channel[k].doppler == 0.0f || doppler_refusals);   /* or the aircraft's speed would bend its pitch */
        }
        audio_frame();
    }
}
static void camera(float x, float y, float z, int external)
{
    setf("sim/graphics/view/view_x", -1, x); setf("sim/graphics/view/view_y", -1, y); setf("sim/graphics/view/view_z", -1, z);
    setf("sim/graphics/view/view_is_external", -1, (float)external);
}
static void sim_refs(void)
{
    static const char *const f[] = {
        "sim/flightmodel/position/local_x", "sim/flightmodel/position/local_y", "sim/flightmodel/position/local_z",
        "sim/flightmodel/position/psi", "sim/flightmodel/position/theta", "sim/flightmodel/position/phi",
        "sim/aircraft/view/acf_peX", "sim/aircraft/view/acf_peY", "sim/aircraft/view/acf_peZ",
        "sim/graphics/view/view_x", "sim/graphics/view/view_y", "sim/graphics/view/view_z",
        "sim/flightmodel/position/true_airspeed", "sim/flightmodel/position/indicated_airspeed", "sim/flightmodel/position/y_agl",
        "sim/cockpit2/electrical/APU_N1_percent", "a380x/xp12/apu/flap_open_ratio", "sim/cockpit2/controls/flap_handle_request_ratio",
        "a380x/xp12/center_right/gear_lever", "a380x/xp12/glareshield/priority", "sim/operation/sound/engine_volume_ratio" };
    static const char *const fa[] = {
        "sim/flightmodel2/engines/N1_percent", "sim/flightmodel2/engines/N2_percent",
        "sim/cockpit2/engine/indicators/fuel_flow_kg_sec", "sim/flightmodel2/engines/thrust_reverser_deploy_ratio",
        "sim/cockpit2/engine/actuators/mixture_ratio", "sim/flightmodel2/engines/engine_is_burning_fuel",
        "sim/flightmodel2/engines/starter_is_running" };
    static const char *const ints[] = { "sim/graphics/view/view_is_external", "sim/time/paused", "sim/time/is_in_replay",
        "a380x/xp12/apu/master_on", "a380x/xp12/elec/contactor/10KA_5KA", "sim/cockpit2/electrical/APU_starter_switch",
        "a380x/xp12/elec/bus/ac1_powered",
        /* the overhead levers (tools/fbw_switch_clicks.py) */
        "a380x/xp12/elec/lights/strobe_switch", "a380x/xp12/elec/lights/nose_switch", "sim/cockpit2/switches/beacon_on",
        "sim/cockpit2/switches/navigation_lights_on", "sim/cockpit2/switches/landing_lights_on", "sim/cockpit2/switches/fasten_seat_belts",
        "sim/cockpit2/switches/no_smoking", "a380x/xp12/cockpit/logo_lt", "a380x/xp12/cockpit/wing_lt", "a380x/xp12/cockpit/rwy_turn_off",
        "a380x/xp12/cockpit/stby_compass_lt", "a380x/xp12/cockpit/storm_lt", "a380x/xp12/cockpit/emer_exit_lt",
        "a380x/xp12/cockpit/evac_capt", "a380x/xp12/cockpit/elt" };
    size_t i;
    for (i = 0; i < sizeof(f) / sizeof(f[0]); ++i) sim(f[i], xplmType_Float);
    for (i = 0; i < sizeof(fa) / sizeof(fa[0]); ++i) sim(fa[i], xplmType_FloatArray);
    for (i = 0; i < sizeof(ints) / sizeof(ints[0]); ++i) sim(ints[i], xplmType_Int);
    setf("sim/operation/sound/engine_volume_ratio", -1, 1.0f);   /* X-Plane's engine slider at full */
    cockpit_sound_bind();
}
static void engine(int e, float n1, float n2, float ff_kg_s)
{
    setf("sim/flightmodel2/engines/N1_percent", e, n1);
    setf("sim/flightmodel2/engines/N2_percent", e, n2);
    setf("sim/cockpit2/engine/indicators/fuel_flow_kg_sec", e, ff_kg_s);
    setf("sim/flightmodel2/engines/engine_is_burning_fuel", e, ff_kg_s > 0.0f ? 1.0f : 0.0f);
}

static void all_engines(float n1, float n2, float ff_kg_s) { int e; for (e = 0; e < 4; ++e) engine(e, n1, n2, ff_kg_s); }

/* ---- files of a test aircraft ---- */
static void make_folder(const char *root, const char *name) { char path[1300]; snprintf(path, sizeof(path), "%s/%s", root, name); mkdir(path, 0755); }
static void write_text(const char *root, const char *name, const char *text)
{
    char path[1300];
    FILE *f;
    snprintf(path, sizeof(path), "%s/%s", root, name);
    f = fopen(path, "w"); assert(f); fputs(text, f); fclose(f);
}
static void write_tone(const char *path, int channels, int samples, double hz, double amplitude)
{
    FILE *f = fopen(path, "wb");
    uint32_t bytes = (uint32_t)(samples * channels * 2), v;
    unsigned char h[44];
    int i;
    assert(f);
    memcpy(h, "RIFF", 4); v = 36 + bytes; memcpy(h + 4, &v, 4); memcpy(h + 8, "WAVEfmt ", 8); v = 16; memcpy(h + 16, &v, 4);
    h[20] = 1; h[21] = 0; h[22] = (unsigned char)channels; h[23] = 0; v = 48000; memcpy(h + 24, &v, 4);
    v = 48000u * (uint32_t)channels * 2u; memcpy(h + 28, &v, 4); h[32] = (unsigned char)(channels * 2); h[33] = 0; h[34] = 16; h[35] = 0;
    memcpy(h + 36, "data", 4); memcpy(h + 40, &bytes, 4);
    fwrite(h, 1, 44, f);
    for (i = 0; i < samples * channels; ++i) { short s = (short)(amplitude * sin(6.283185307 * hz * (i / channels) / 48000.0)); fwrite(&s, 2, 1, f); }
    fclose(f);
}

/* what one test or the other does not use */
static void *const unused_helpers[] = { (void *)cockpit_lever_input_register, (void *)cockpit_lever_input_unregister, (void *)cockpit_sound_load,
    (void *)cockpit_sound_free, (void *)cockpit_sound_play, (void *)handlers_live, (void *)fbs_new_flight, (void *)write_tone,
    (void *)write_text, (void *)make_folder, (void *)all_engines, (void *)phase, (void *)live, (void *)seti_accessor,
#if MOCK_FMOD
    (void *)dsp_on, (void *)dsps_live,
#endif
};

#endif /* TEST_SOUND_MOCK_H */
