/* SPDX-License-Identifier: GPL-3.0-or-later
 * X-Plane side of the FBW sound player (a380x_fbw_sound.inc) against a mock XPLM: pack loading, while-event
 * voices on the right bus (cockpit / outside), view switching, pause, a command click, the 3 s load quiet,
 * the voice cap, the shutdown, FlyByWire L:var sources with their X-Plane fallback (a mock A380XWasm answer), the
 * volumes saved on the flyPad and the Wwise LPF / HPF as FMOD filters (mock FMOD C API found by dlsym, as X-Plane's
 * libfmod is).
 * Run: test_fbw_sound_adapter <scratch folder> [<plugin root with sounds/fbw>]
 * Without the second argument a small pack is written into the scratch folder (the FBW audio is not in the
 * repository); with it the real pack is exercised (engine start, take-off power, APU start).
 */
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
typedef struct { char name[128]; XPLMDataTypeID type; float v[8]; double d; int registered;
                 XPLMGetDatai_f gi; XPLMSetDatai_f si; XPLMGetDataf_f gf; XPLMSetDataf_f sf; void *rr, *wr; } MockRef;
static MockRef refs[256];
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
    if (r) return r;
    assert(nrefs < 256);
    r = &refs[nrefs++];
    memset(r, 0, sizeof(*r));
    snprintf(r->name, sizeof(r->name), "%s", name);
    r->type = type;
    return r;
}
static void setf(const char *name, int index, float v) { MockRef *r = ref_named(name); assert(r); r->v[index < 0 ? 0 : index] = v; r->d = v; }
XPLMDataRef XPLMFindDataRef(const char *name) { MockRef *r = ref_named(name); return r; }
XPLMDataTypeID XPLMGetDataRefTypes(XPLMDataRef r) { return ((MockRef *)r)->type; }
int XPLMGetDatai(XPLMDataRef r) { MockRef *m = r; return m->gi ? m->gi(m->rr) : (int)m->v[0]; }
float XPLMGetDataf(XPLMDataRef r) { MockRef *m = r; return m->gf ? m->gf(m->rr) : m->v[0]; }
double XPLMGetDatad(XPLMDataRef r) { return ((MockRef *)r)->d; }
int XPLMGetDatavf(XPLMDataRef r, float *out, int offset, int max)
{
    MockRef *m = r;
    int i;
    if (!out) return 8;
    for (i = 0; i < max && offset + i < 8; ++i) out[i] = m->v[offset + i];
    return i;
}
int XPLMGetDatavi(XPLMDataRef r, int *out, int offset, int max)
{
    MockRef *m = r;
    int i;
    if (!out) return 8;
    for (i = 0; i < max && offset + i < 8; ++i) out[i] = (int)m->v[offset + i];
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
static MockCommand commands[800];
static int ncommands, commands_exist = 1;
XPLMCommandRef XPLMFindCommand(const char *name)
{
    int i;
    for (i = 0; i < ncommands; ++i) if (!strcmp(commands[i].name, name)) return &commands[i];
    if (!commands_exist || ncommands >= 800) return NULL;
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
                 XPLMPCMComplete_f cb; void *refcon; } MockChannel;
static MockChannel channel[1024];
static int plays;
FMOD_CHANNEL *XPLMPlayPCMOnBus(void *data, uint32_t size, FMOD_SOUND_FORMAT format, int rate, int channels,
                               int loop, XPLMAudioBus bus, XPLMPCMComplete_f callback, void *refcon)
{
    int i;
    assert(data && size >= 4 && format == FMOD_SOUND_FORMAT_PCM16 && rate >= 8000 && (channels == 1 || channels == 2));
    assert(bus == xplm_AudioInterior || bus == xplm_AudioExteriorAircraft);
    for (i = 0; i < 1024; ++i) if (!channel[i].active) break;
    assert(i < 1024);
    memset(&channel[i], 0, sizeof(channel[i]));
    channel[i].active = 1; channel[i].loop = loop; channel[i].bus = (int)bus; channel[i].rate = rate;
    channel[i].channels = channels; channel[i].cb = callback; channel[i].refcon = refcon; channel[i].volume = 1.0f;
    ++plays;
    return (FMOD_CHANNEL *)&channel[i];
}
static void finish(MockChannel *c) { c->active = 0; if (c->cb) c->cb(c->refcon, FMOD_OK); }
FMOD_RESULT XPLMStopAudio(FMOD_CHANNEL *c) { MockChannel *m = (MockChannel *)c; assert(m->active); finish(m); return FMOD_OK; }
FMOD_RESULT XPLMSetAudioPosition(FMOD_CHANNEL *c, FMOD_VECTOR *p, FMOD_VECTOR *v)
{
    MockChannel *m = (MockChannel *)c;
    (void)v; assert(m->active); m->pos = *p; m->placed = 1; return FMOD_OK;
}
FMOD_RESULT XPLMSetAudioFadeDistance(FMOD_CHANNEL *c, float min, float max) { assert(((MockChannel *)c)->active && min >= 1.0f && max > min); return FMOD_OK; }
FMOD_RESULT XPLMSetAudioVolume(FMOD_CHANNEL *c, float v) { MockChannel *m = (MockChannel *)c; assert(m->active && isfinite(v) && v >= 0.0f); m->volume = v; return FMOD_OK; }
/* X-Plane 12.4's XPLMSetAudioPitch is FMOD::ChannelControl::setPitch: a ratio (1 = recorded pitch), not Hz. */
FMOD_RESULT XPLMSetAudioPitch(FMOD_CHANNEL *c, float pitch)
{
    MockChannel *m = (MockChannel *)c;
    assert(m->active && isfinite(pitch) && pitch >= 1.0f / 16.0f - 1e-6f && pitch <= 16.0f + 1e-6f);
    m->pitch = pitch; return FMOD_OK;
}
/* the audio thread: one-shots end after a few frames */
static void audio_frame(void) { int i; for (i = 0; i < 1024; ++i) if (channel[i].active && !channel[i].loop && ++channel[i].frames > 8) finish(&channel[i]); }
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

/* ---- X-Plane's FMOD core C API for the filters: exported here, found with dlsym like libfmod's ---- */
typedef struct { int live, type, bypass; float cutoff; MockChannel *on; } MockDsp;
static MockDsp dsps[512];
static int mock_system, dsp_release_refused;
int FMOD_Channel_GetSystemObject(FMOD_CHANNEL *c, void **system);
int FMOD_System_CreateDSPByType(void *system, int type, void **dsp);
int FMOD_DSP_GetInfo(void *dsp, char *name, unsigned *version, int *channels, int *width, int *height);
int FMOD_DSP_Release(void *dsp);
int FMOD_DSP_SetParameterFloat(void *dsp, int index, float value);
int FMOD_DSP_SetBypass(void *dsp, int bypass);
int FMOD_Channel_AddDSP(FMOD_CHANNEL *c, int index, void *dsp);
int FMOD_Channel_RemoveDSP(FMOD_CHANNEL *c, void *dsp);
int FMOD_Channel_GetSystemObject(FMOD_CHANNEL *c, void **system) { assert(c); *system = &mock_system; return 0; }
int FMOD_System_CreateDSPByType(void *system, int type, void **dsp)
{
    int i;
    assert(system == &mock_system);
    if (type < 1 || type > 36) return 31;   /* FMOD_ERR_INVALID_PARAM */
    for (i = 0; i < 512 && dsps[i].live; ++i) {}
    assert(i < 512);
    memset(&dsps[i], 0, sizeof(dsps[i]));
    dsps[i].live = 1; dsps[i].type = type; dsps[i].cutoff = 5000.0f;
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
    assert(d->live && m->active && index == 0);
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
static int dsps_live(void) { int i, n = 0; for (i = 0; i < 512; ++i) n += dsps[i].live; return n; }
static MockDsp *dsp_on(MockChannel *m, int type) { int i; for (i = 0; i < 512; ++i) if (dsps[i].live && dsps[i].on == m && dsps[i].type == type) return &dsps[i]; return NULL; }

static int plugin_enabled = 1;
#include "test_flypad_settings.h"
#include "a380x_cockpit_lever.inc"
#include "a380x_fbw_sound.inc"
/* the cockpit lever helpers this test does not exercise */
static void *const unused_helpers[] = { (void *)cockpit_lever_input_register, (void *)cockpit_lever_input_unregister,
    (void *)cockpit_sound_load, (void *)cockpit_sound_free, (void *)cockpit_sound_play };

static void frames(int n, float dt) { int i; for (i = 0; i < n; ++i) { fbs_update(dt); audio_frame(); } }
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
        "sim/cockpit2/engine/actuators/mixture_ratio" };
    static const char *const ints[] = { "sim/graphics/view/view_is_external", "sim/time/paused", "sim/time/is_in_replay",
        "a380x/xp12/apu/master_on", "a380x/xp12/elec/contactor/10KA_5KA", "sim/cockpit2/electrical/APU_starter_switch",
        "a380x/xp12/elec/bus/ac1_powered" };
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
}

/* ---- the small pack written when no real one is given ---- */
static void write_wav(const char *path, int channels, int samples)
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
    for (i = 0; i < samples * channels; ++i) { short s = (short)(8000.0 * sin(i * 0.05)); fwrite(&s, 2, 1, f); }
    fclose(f);
}
static void write_small_pack(const char *scratch)
{
    char path[1200];
    FILE *f;
    snprintf(plugin_root, sizeof(plugin_root), "%s/plugin", scratch);
    snprintf(path, sizeof(path), "%s/plugin", scratch); mkdir(path, 0755);
    snprintf(path, sizeof(path), "%s/plugin/sounds", scratch); mkdir(path, 0755);
    snprintf(path, sizeof(path), "%s/plugin/sounds/fbw", scratch); mkdir(path, 0755);
    snprintf(path, sizeof(path), "%s/plugin/sounds/fbw/clips", scratch); mkdir(path, 0755);
    snprintf(path, sizeof(path), "%s/plugin/sounds/fbw/clips/loop.wav", scratch); write_wav(path, 1, 4800);
    snprintf(path, sizeof(path), "%s/plugin/sounds/fbw/clips/click.wav", scratch); write_wav(path, 1, 960);
    snprintf(path, sizeof(path), "%s/plugin/sounds/fbw/clips/inside.wav", scratch); write_wav(path, 2, 4800);
    snprintf(path, sizeof(path), "%s/plugin/sounds/fbw/events.txt", scratch);
    f = fopen(path, "w");
    assert(f);
    fputs("A380X-FBW-SOUND 2\n"
          "SRC N1_0 dref sim/flightmodel2/engines/N1_percent 0 1\n"
          "SRC N2_0 dref sim/flightmodel2/engines/N2_percent 0 1\n"
          "SRC N12_0 max N1_0 N2_0\n"
          "SRC SND_EXT_MASTER setting exterior_volume 0\n"
          "SRC ACX dref a380x/xp12/elec/bus/ac1_powered -1 1\n"
          "SRC AC1 lvar A32NX_ELEC_AC_1_BUS_IS_POWERED ACX 1\n"
          "CLIP clips/loop.wav 1 48000 1\nCLIP clips/click.wav 1 48000 0\nCLIP clips/inside.wav 2 48000 1\n"
          "EVENT Engine_1_Front_Ext while engines\nEMIT -25.7 -1.46 0.38\nCOND N12_0 gt 0.05\n"
          "LAYER 0 -6 0 1 0 1 12000 0\nCURVE N1_0 vol 2 0 -1 0 100 0 0\nCURVE N1_0 pitch 2 0 -1200 0 100 1200 0\n"
          "CURVE SND_EXT_MASTER vol 3 -50 -0.5 0 0 0 0 50 0.5 0\nCURVE N1_0 lpf 2 0 0 0 100 60 0\nEND\n"
          "EVENT frontcabfan while systems\nEMIT 0 1.5 -20\nCOND AC1 ge 0.5\nLAYER 2 -6 0 0 1 1 20 0\nEND\n"
          "EVENT Engine_1_Front while engines\nEMIT -25.7 -1.46 0.38\nCOND N12_0 gt 0.05\n"
          "LAYER 2 -6 0 0 1 0 300 0\nCURVE N2_0 vol 2 0 -1 0 60 0 0\nEND\n"
          "EVENT pb1on control cockpit_controls\nLAYER 1 -3 0 0 1 1 3 1\nLAYER 1 -6 0 0 1 1 3 1\n"
          "CTRL press cmd a380x/xp12/clock/chr_toggle 0.24 1.80 -28.03\n"
          "CTRL change dref sim/cockpit2/engine/actuators/mixture_ratio 0 -0.07 1.56 -27.49\nEND\n", f);
    fclose(f);
}

static void test_common(int real)
{
    int i, inside, outside;
    MockCommand *chr;
    fbs_start();
    assert(fbs.loaded && fbs.enabled && ref_named("a380x/xp12/sound/fbw_voices"));
    assert(fbs.unresolved == 0);
    camera(0.0f, 1.8f, -27.5f, 0);   /* the captain's seat (CG-relative, aircraft at the origin, heading north) */
    frames(20, 0.05f);
    assert(live(-1, 0) == 0);
    /* engine 1 lights up: the cockpit hears the interior layers, and the exterior engine tone (Engine_1_Front_Ext,
     * outside-only) through the bleed */
    for (i = 0; i <= 200; ++i) { float n2 = 60.0f * (float)i / 200.0f; engine(0, n2 * 0.33f, n2, n2 > 20.0f ? 0.3f : 0.0f); frames(1, 0.1f); }
    inside = live(xplm_AudioInterior, 1); outside = live(xplm_AudioExteriorAircraft, 1);
    printf("engine 1 idle, cockpit: %d interior loops, %d exterior loops (bleed), %d voices\n", inside, outside, fbs.voices);
    assert(inside > 0 && (real ? outside > 0 : outside == 1) && fbs.voices == inside + outside);
    if (!real) {
        int e, k, checked = 0;
        /* the bleed voice: low-passed at 2.5 kHz in the cockpit (its own LPF curve is only 11.9 -> 14.9 kHz) */
        for (i = 0; i < 1024; ++i)
            if (channel[i].active && channel[i].bus == xplm_AudioExteriorAircraft && channel[i].loop) {
                MockDsp *lp = dsp_on(&channel[i], 20);
                assert(lp && !lp->bypass && fabsf(lp->cutoff - FBS_BLEED_LPF_HZ) < 1.0f);
                printf("exterior engine tone in the cockpit: low-pass %.0f Hz\n", lp->cutoff);
            }
        /* make-up: a quiet pack is lifted, each channel at min(gain * make-up, 2) */
        printf("make-up gain %+.1f dB (pack level %.1f dB)\n", fbs.makeup_db, 10.0 * log10(fbs.level + 1e-20));
        assert(fbs.makeup_db > 6.0f && fbs.makeup_db <= FS_MAKEUP_MAX_DB + 1e-3f);
        for (e = 0; e < fbs.pack.nevent; ++e)
            for (k = 0; k < fbs.pack.event[e].nlayers; ++k) {
                int l = fbs.pack.event[e].first_layer + k;
                MockChannel *m = (MockChannel *)fbs.voice[l].ch;
                float want;
                if (!m || !m->loop) continue;
                want = fbs_apply(NULL, l, fbs.pack.event[e].emit, 0) * fbs.makeup;
                if (want > FBS_GAIN_MAX) want = FBS_GAIN_MAX;
                assert(fabsf(m->volume - want) <= 0.01f * want + 1e-6f);
                ++checked;
            }
        assert(checked == inside + outside);
        /* X-Plane's engine slider (and the flyPad's Sounds page) scales the Engine_* events */
        {
            float before = 0.0f, after = 0.0f;
            for (i = 0; i < 1024; ++i) if (channel[i].active && channel[i].loop) before += channel[i].volume;
            setf("sim/operation/sound/engine_volume_ratio", -1, 0.25f);
            frames(1, 0.05f);
            for (i = 0; i < 1024; ++i) if (channel[i].active && channel[i].loop) after += channel[i].volume;
            printf("engine slider 1.0 -> 0.25: engine voices %.3f -> %.3f\n", before, after);
            assert(fabsf(after - 0.25f * before) < 0.02f * before);
            setf("sim/operation/sound/engine_volume_ratio", -1, 1.0f);
            frames(1, 0.05f);
        }
    }
    /* the interior layer has no pitch offset: the recorded pitch, ratio exactly 1 (the bleed voice follows N1) */
    for (i = 0; i < 1024; ++i) if (channel[i].active && channel[i].loop) assert(channel[i].placed && channel[i].pitch > 0.0f);
    if (!real)
        for (i = 0; i < 1024; ++i)
            if (channel[i].active && channel[i].loop && channel[i].bus == xplm_AudioInterior) assert(fabsf(channel[i].pitch - 1.0f) < 1e-6f);
    /* outside, 60 m left of engine 1 */
    camera(-85.0f, 2.0f, 0.0f, 1);
    frames(3, 0.05f);
    inside = live(xplm_AudioInterior, 1); outside = live(xplm_AudioExteriorAircraft, 1);
    printf("engine 1 idle, outside: %d interior loops, %d exterior loops\n", inside, outside);
    assert(inside == 0 && outside > 0);
    if (!real) {   /* N1 19.8 on the pitch curve -1200 .. +1200 cents over 0 .. 100: ratio 2^(-724.8 / 1200) */
        float expected = powf(2.0f, (-1200.0f + 24.0f * 19.8f) / 1200.0f);
        for (i = 0; i < 1024; ++i)
            if (channel[i].active && channel[i].bus == xplm_AudioExteriorAircraft) {
                printf("exterior layer pitch ratio %.4f (expected %.4f)\n", channel[i].pitch, expected);
                assert(fabsf(channel[i].pitch - expected) < 1e-3f);
            }
    }
    /* exterior volume -50 lowers every exterior voice */
    {
        float before = 0.0f, after = 0.0f;
        for (i = 0; i < 1024; ++i) if (channel[i].active && channel[i].bus == xplm_AudioExteriorAircraft) before += channel[i].volume;
        setf("a380x/xp12/sound/exterior_volume", -1, 0.0f);
        ref_named("a380x/xp12/sound/exterior_volume")->sf(&fbs.ext_volume, -50.0f);
        frames(1, 0.05f);
        for (i = 0; i < 1024; ++i) if (channel[i].active && channel[i].bus == xplm_AudioExteriorAircraft) after += channel[i].volume;
        printf("exterior volume 0 -> -50: summed gain %.3f -> %.3f\n", before, after);
        assert(after < before * 0.8f);
        ref_named("a380x/xp12/sound/exterior_volume")->sf(&fbs.ext_volume, 0.0f);
    }
    /* the exterior layer's Wwise LPF curve (N1 19.8 -> 11.9) as an FMOD low-pass; no HPF curve: bypassed */
    if (!real) {
        int filtered = 0;
        assert(a380x_ff.ok && a380x_ff.lp_type == 20 && a380x_ff.hp_type == 26);
        for (i = 0; i < 1024; ++i)
            if (channel[i].active && channel[i].bus == xplm_AudioExteriorAircraft && channel[i].loop) {
                MockDsp *lp = dsp_on(&channel[i], 20), *hp = dsp_on(&channel[i], 26);
                float expected = fs_wwise_cutoff_hz(0.6f * 19.8f);
                assert(lp && hp && !lp->bypass && hp->bypass);
                printf("exterior layer low-pass %.0f Hz (expected %.0f), high-pass bypassed\n", lp->cutoff, expected);
                assert(fabsf(lp->cutoff - expected) < 0.02f * expected);
                ++filtered;
            }
        assert(filtered == 1 && fbs.filters == 1);
    }
    /* FlyByWire's L:var drives the cabin fan; without the WASM host its X-Plane fallback does */
    if (!real) {
        int before = live(xplm_AudioInterior, 1);
        camera(0.0f, 1.8f, -27.5f, 0);
        frames(2, 0.05f);
        before = live(xplm_AudioInterior, 1);
        assert(fbs.lvars == 0);
        mock_ac1_lvar = 1.0; frames(2, 0.05f);
        printf("AC 1 powered (FlyByWire L:var): interior loops %d -> %d, L:vars answered %d\n", before, live(xplm_AudioInterior, 1), fbs.lvars);
        assert(live(xplm_AudioInterior, 1) == before + 1 && fbs.lvars == 1);
        mock_ac1_lvar = 0.0; frames(2, 0.05f);
        assert(live(xplm_AudioInterior, 1) == before);
        mock_ac1_lvar = NAN; setf("a380x/xp12/elec/bus/ac1_powered", -1, 1.0f); frames(2, 0.05f);
        assert(live(xplm_AudioInterior, 1) == before + 1 && fbs.lvars == 0);
        setf("a380x/xp12/elec/bus/ac1_powered", -1, 0.0f); frames(2, 0.05f);
        assert(live(xplm_AudioInterior, 1) == before);
        /* no filter is left on a stopped channel */
        for (i = 0; i < 512; ++i) if (dsps[i].live) assert(!dsps[i].on || dsps[i].on->active);
        camera(-85.0f, 2.0f, 0.0f, 1);
        frames(3, 0.05f);
    }
    /* pause stops everything, un-pausing brings the loops back */
    setf("sim/time/paused", -1, 1.0f); frames(1, 0.05f); assert(live(-1, 0) == 0 && fbs.voices == 0);
    setf("sim/time/paused", -1, 0.0f); frames(2, 0.05f); assert(live(xplm_AudioExteriorAircraft, 1) == outside);
    /* a pushbutton: one click (random alternative), not on release */
    camera(0.0f, 1.8f, -27.5f, 0); frames(3, 0.05f);
    chr = (MockCommand *)XPLMFindCommand("a380x/xp12/clock/chr_toggle");
    i = plays;
    phase(chr, xplm_CommandBegin); frames(1, 0.05f);
    phase(chr, xplm_CommandEnd); frames(1, 0.05f);
    printf("CHR press: %d one-shot(s), clicks %d\n", plays - i, fbs.clicks);
    assert(fbs.clicks >= 1 && plays - i >= 1);
    /* the cap */
    if (real) {
        for (i = 0; i < 4; ++i) engine(i, 85.0f, 95.0f, 1.8f);
        setf("sim/flightmodel/position/true_airspeed", -1, 80.0f);
        camera(-40.0f, 3.0f, 10.0f, 1);
        frames(30, 0.05f);
        printf("4 engines take-off power, outside: %d voices (cap %d)\n", fbs.voices, FBS_MAX_VOICES);
        assert(fbs.voices > 0 && fbs.voices <= FBS_MAX_VOICES && live(-1, 1) <= FBS_MAX_VOICES);
        camera(0.0f, 1.8f, -27.5f, 0);
        frames(10, 0.05f);
        printf("4 engines take-off power, cockpit: %d voices\n", fbs.voices);
        assert(fbs.voices > 0);
        for (i = 0; i < 4; ++i) engine(i, 0.0f, 0.0f, 0.0f);
        frames(20, 0.05f);
        /* APU start, outside near the tail */
        camera(10.0f, 5.0f, 60.0f, 1);
        seti_accessor("a380x/xp12/sound/fbw_enabled", 1);
        setf("a380x/xp12/apu/master_on", -1, 1.0f);
        for (i = 0; i <= 600; ++i) {
            setf("sim/cockpit2/electrical/APU_N1_percent", -1, (float)(i < 100 ? 0 : i > 500 ? 100 : (i - 100) / 4));
            setf("a380x/xp12/apu/flap_open_ratio", -1, i > 50 ? 1.0f : i / 50.0f);
            frames(1, 0.1f);
        }
        printf("APU running, outside at the tail: %d voices\n", fbs.voices);
        for (i = 0; i < fbs.pack.nevent; ++i) {
            const FsEvent *ev = &fbs.pack.event[i];
            int k;
            if (strncmp(ev->name, "apu", 3) || ev->kind != FS_EV_WHILE || !ev->active) continue;
            for (k = 0; k < ev->nlayers; ++k)
                printf("  %-20s layer %d gain %.3f%s\n", ev->name, k, fbs_apply(NULL, ev->first_layer + k, ev->emit, 1),
                       fbs.voice[ev->first_layer + k].ch ? " (playing)" : "");
        }
        printf("  APU_N %.1f APU_ND %.4f\n", fbs.pack.src[3].value, fbs.pack.src[4].value);
        assert(fbs.voices > 0);
    }
    /* off: silence; on again: back */
    seti_accessor("a380x/xp12/sound/fbw_enabled", 0); frames(1, 0.05f); assert(live(-1, 0) == 0);
    seti_accessor("a380x/xp12/sound/fbw_enabled", 1);
    fbs_reset_state(); frames(2, 0.05f);
    fbs_stop();
    printf("shutdown: %d filters left, %d releases refused\n", dsps_live(), dsp_release_refused);
    assert(live(-1, 0) == 0 && handlers_live() == 0 && !ref_named("a380x/xp12/sound/fbw_voices"));
    assert(dsps_live() == 0 && dsp_release_refused == 0);
}

/* The volumes of the flyPad's Audio page: levels without a saved value, when a saved one is taken over, and a restart. */
static void test_saved_volumes(void)
{
    flypad_entries = 0; ++flypad_revision;
    fbs_start(); frames(2, 0.05f);
    assert(fbs.int_volume == 0.0f && fbs.ext_volume == 0.0f && fbs.wind_volume == -50.0f);   /* nothing saved */
    flypad_save("SOUND_INTERIOR_WIND", "0"); frames(1, 0.05f);          /* the middle of the slider counts as saved too */
    assert(fbs.wind_volume == 0.0f && fbs.int_volume == 0.0f && fbs.ext_volume == 0.0f);
    flypad_save("SOUND_INTERIOR_ENGINE", "-35"); flypad_save("SOUND_EXTERIOR_MASTER", "50"); frames(1, 0.05f);
    assert(fbs.int_volume == -35.0f && fbs.ext_volume == 50.0f);
    /* another writer keeps its value until the pilot moves that slider again */
    ref_named("a380x/xp12/sound/interior_engine_volume")->sf(&fbs.int_volume, 20.0f);
    flypad_save("EFB_LANGUAGE", "en"); flypad_save("SOUND_EXTERIOR_MASTER", "49"); frames(3, 0.05f);
    assert(fbs.int_volume == 20.0f && fbs.ext_volume == 49.0f);
    flypad_save("SOUND_INTERIOR_ENGINE", "-34"); frames(1, 0.05f);
    assert(fbs.int_volume == -34.0f);
    /* no number (an emptied input field): the last level stays; out of range: the end of the slider */
    flypad_save("SOUND_INTERIOR_ENGINE", "NaN"); flypad_save("SOUND_INTERIOR_WIND", "%"); flypad_save("SOUND_EXTERIOR_MASTER", "12%20");
    frames(1, 0.05f);
    assert(fbs.int_volume == -34.0f && fbs.wind_volume == 0.0f && fbs.ext_volume == 49.0f);
    flypad_save("SOUND_EXTERIOR_MASTER", "70"); frames(1, 0.05f);
    assert(fbs.ext_volume == 50.0f);
    /* after a restart of the plugin the saved values apply again */
    flypad_save("SOUND_INTERIOR_ENGINE", "10"); flypad_save("SOUND_INTERIOR_WIND", "0");
    fbs_stop(); fbs_start(); frames(1, 0.05f);
    assert(fbs.int_volume == 10.0f && fbs.wind_volume == 0.0f && fbs.ext_volume == 50.0f);
    fbs_stop();
    assert(!flypad_saves);
    flypad_entries = 0; ++flypad_revision;
}

static void test_quiet_load_and_missing(const char *scratch)
{
    int before;
    /* the switch thrown during the first 3 s after load: learned, not clicked */
    fbs_start();
    camera(0.0f, 1.8f, -27.5f, 0);
    before = fbs.clicks;
    setf("sim/cockpit2/engine/actuators/mixture_ratio", 0, 0.0f); frames(2, 0.05f);
    setf("sim/cockpit2/engine/actuators/mixture_ratio", 0, 1.0f); frames(2, 0.05f);
    assert(fbs.clicks == before);
    frames(70, 0.05f);
    setf("sim/cockpit2/engine/actuators/mixture_ratio", 0, 0.0f); frames(2, 0.05f);
    assert(fbs.clicks == before + 1);
    fbs_stop();
    /* no pack: stays off */
    snprintf(plugin_root, sizeof(plugin_root), "%s/nothing-here", scratch);
    fbs_start();
    assert(!fbs.loaded && strstr(last_log, "no sound pack"));
    fbs_update(0.05f);
    fbs_stop();
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: test_fbw_sound_adapter <scratch folder> [plugin root]\n"); return 2; }
    (void)unused_helpers;
    sim_refs();
    if (argc > 2) {
        snprintf(plugin_root, sizeof(plugin_root), "%s", argv[2]);
        test_common(1);
    } else {
        write_small_pack(argv[1]);
        test_common(0);
        test_saved_volumes();
        test_quiet_load_and_missing(argv[1]);
    }
    puts("FBW sound adapter: pack loading, cockpit / outside buses, view switch, volume setting, the flyPad's volumes, "
         "pause, command click, load quiet, voice cap, shutdown, L:var with X-Plane fallback, LPF / HPF filters passed");
    return 0;
}
