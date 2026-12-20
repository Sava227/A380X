/* SPDX-License-Identifier: GPL-3.0-or-later
 * FlyByWire A380X engine, APU, systems, environment and cockpit-control sounds: the X-Plane side of
 * a380x_fbw_sound.h.
 *
 * Pack: plugins/A380XAvionics/sounds/fbw/events.txt + clips/ (tools/fbw_sound_pack.py). Without it the player
 * stays off and X-Plane's own sounds are unchanged (the silent legacy overrides are written only together with
 * the pack, tools/silence_xplane_engine_sounds.py).
 *
 *  - while events (engines, APU): one looping FMOD channel per layer while the layer is audible; volume, pitch
 *    (ratio 2^(cents / 1200): XPLMSetAudioPitch is FMOD setPitch, 1 = the recorded pitch, not a frequency in Hz
 *    although the SDK names the argument audio_pitch_hz; X-Plane 12.4's XPLM passes it to
 *    FMOD::ChannelControl::setPitch unchanged) and position follow the RTPC curves every frame. Non-looping layers
 *    play once when the event starts and keep following their volume curves while they play.
 *    Looping layers with Wwise low-pass / high-pass curves get an FMOD filter pair (a380x_fmod_filter.h) whose
 *    cutoffs follow the curves (fs_wwise_cutoff_hz); without X-Plane's FMOD filters they play unfiltered.
 *  - enter events (APU start / shut-down, contactors, AC buses, flap notches, gear, touchdown, doors): one-shots.
 *  - control events (pushbuttons, knobs, MCDU keys, ...): one-shots on the command's begin / end or when a
 *    switch dataref is thrown, at the control's position.
 *  Layers flagged exterior play on X-Plane's exterior-aircraft bus, the others on the interior bus. Every
 *  channel is placed in 3D at its emitter (aircraft axes relative to the CG: x right, y up, z aft); the FMOD
 *  fade distance is pushed past the Wwise attenuation radius so only the pack's own attenuation curve
 *  (camera-to-emitter distance) applies, and FMOD's Doppler is off (a380x_fmod_doppler.h): the sounds ride on the
 *  aircraft. Random-container alternatives (group 1) pick one layer per trigger.
 *  Nothing plays while paused or with the plugin disabled; one-shots never play in replay or in the first
 *  3 s after loading (state is learned silently).
 *  Level: FlyByWire's mix is made for MSFS and plays far too quietly in X-Plane (cockpit idle about -36 dBFS), so
 *  every channel gets the same make-up gain from the pack's own estimated level (fs_makeup_db: up to +14 dB when
 *  quiet, none at takeoff power), capped at 2. The engine fan / whine tone exists only in the exterior
 *  Engine_<n>_Front_Ext events; from the cockpit it is let through at -6 dB, low-passed at 2.5 kHz
 *  (fs_set_engine_bleed), since the interior engine layers are rumble below 400 Hz that laptop speakers do not
 *  reproduce. The Engine_* events follow X-Plane's engine volume (sim/operation/sound/engine_volume_ratio: X-Plane's
 *  Sound settings and the flyPad's Sounds page), as X-Plane's own engine sounds are silenced.
 * Sources: datarefs, and FlyByWire L:vars read from A380XWasm (wasm_get_lvar; FlyByWire's own trigger variables,
 * e.g. A32NX_ELEC_AC_1_BUS_IS_POWERED) with an X-Plane fallback while the WASM host is absent.
 * Datarefs (a380x/xp12/sound/): fbw_enabled (rw), interior_engine_volume / exterior_volume / interior_wind_volume
 * (rw, -50..50, the sliders of the flyPad's Audio page), fbw_loaded, fbw_voices, fbw_clicks, fbw_filters (filtered voices),
 * fbw_lvars (L:var sources FlyByWire answers) (ro). docs/FBW_SOUNDS.md.
 * Unity-build include of a380x_avionics.c (after a380x_cockpit_lever.inc: cockpit_sound_* helpers).
 */
#ifndef A380X_FBW_SOUND_INC
#define A380X_FBW_SOUND_INC
#include "a380x_efb.h"
#include "a380x_fbw_sound.h"
#include "XPLMSound.h"
#include "a380x_fmod_doppler.h"
#include "a380x_fmod_filter.h"
#include "a380x_wasm_stub.h"   /* wasm_get_lvar: the plugin includes a380x_wasm_owns.inc first; tests get the stub */

enum { FBS_MAX_VOICES = 128, FBS_ONESHOTS = 32, FBS_PENDING = 32, FBS_SHOTS_PER_FRAME = 4 };
#define FBS_AUDIBLE 0.0005f
#define FBS_BLEED 0.5f              /* exterior engine tone heard from the cockpit: -6 dB ... */
#define FBS_BLEED_LPF_HZ 2500.0f    /* ... and low-passed */
#define FBS_GAIN_MAX 2.0f           /* a few FBW layers carry +18 dB; keep the bus out of hard clipping */

typedef struct { unsigned char *file; const unsigned char *data; uint32_t bytes; int channels, rate; float rms; } FbsClip;
typedef struct {
    FMOD_CHANNEL *ch; unsigned gen; float quiet; int done;   /* done: a one-time layer played */
    A380XFmodDsp *lp, *hp;                                    /* filter pair of a looping layer (kept for the slot) */
    FMOD_CHANNEL *fch;                                        /* the channel the pair is on */
    float lp_hz, hp_hz;                                       /* cutoffs set (0 bypassed, -1 not yet) */
} FbsVoice;

static struct {
    FsPack pack;
    FbsClip clip[FS_MAX_CLIP];
    FbsVoice voice[FS_MAX_LAYER];        /* while-event layers */
    FbsVoice shot[FBS_ONESHOTS];         /* one-shots */
    int pick[FS_MAX_EVENT];              /* chosen group-1 layer of each event, -1 none */
    XPLMDataRef src_ref[FS_MAX_SRC];
    int src_type[FS_MAX_SRC];
    XPLMDataRef ctrl_ref[FS_MAX_CTRL];
    XPLMCommandRef ctrl_cmd[FS_MAX_CTRL];
    double ctrl_last_fire[FS_MAX_CTRL];
    int pending[FBS_PENDING], npending;
    int loaded, enabled, voices, clicks, unresolved, next_shot, filters, lvars;
    float int_volume, ext_volume, wind_volume;
    unsigned settings;                   /* the flyPad's settings as last read ... */
    float saved_volume[3];               /* ... and its three volumes then, NAN = not saved */
    float makeup_db, makeup;             /* make-up gain (fs_makeup_db), smoothed; linear */
    float engine_volume;                 /* X-Plane's engine volume ratio, applied to the Engine_* events */
    double level;                        /* this frame's estimated pack power (sum of (clip rms * gain)^2) */
    unsigned char engine_event[FS_MAX_EVENT];
    XPLMDataRef engine_volume_ref;
    double since_load, clock, retry_at;
    XPLMDataRef out[9];
    unsigned rng;
} fbs;

static unsigned fbs_rand(void) { fbs.rng = fbs.rng * 1103515245u + 12345u; return (fbs.rng >> 16) & 0x7fffu; }

/* ---- channels ------------------------------------------------------------------------------------- */
static void fbs_done(void *refcon, FMOD_RESULT status)
{
    uintptr_t r = (uintptr_t)refcon;
    unsigned slot = (unsigned)(r & 0xfffu), gen = (unsigned)(r >> 12);
    (void)status;
    if (slot < FS_MAX_LAYER) { if (fbs.voice[slot].gen == gen) fbs.voice[slot].ch = NULL; }
    else if (slot - FS_MAX_LAYER < FBS_ONESHOTS) { if (fbs.shot[slot - FS_MAX_LAYER].gen == gen) fbs.shot[slot - FS_MAX_LAYER].ch = NULL; }
}
static void fbs_voice_stop(FbsVoice *v)
{
    FMOD_CHANNEL *c = v->ch;
    if (v->fch) {   /* off the channel first: FMOD releases a filter only once it is removed */
        a380x_fmod_filter_detach(v->fch, v->lp);
        a380x_fmod_filter_detach(v->fch, v->hp);
        v->fch = NULL;
    }
    v->ch = NULL;
    v->gen = (v->gen + 1u) & 0xfffffu;   /* a late end callback is ignored */
    v->quiet = 0.0f;
    if (c) XPLMStopAudio(c);
}
static void fbs_stop_all(void)
{
    int i;
    for (i = 0; i < FS_MAX_LAYER; ++i) fbs_voice_stop(&fbs.voice[i]);
    for (i = 0; i < FBS_ONESHOTS; ++i) fbs_voice_stop(&fbs.shot[i]);
}

/* Aircraft pose and camera of this frame (read once: every voice is placed with it). */
static struct { int ok; double x, y, z, cphi, sphi, cth, sth, cpsi, spsi, vx, vy, vz; } fbs_pose;
static void fbs_pose_update(void)
{
    double psi = cockpit_sound_value(CS_PSI) * 0.017453292519943295, theta = cockpit_sound_value(CS_THETA) * 0.017453292519943295;
    double phi = cockpit_sound_value(CS_PHI) * 0.017453292519943295;
    fbs_pose.ok = cockpit_sound_raw[CS_LOCAL_X] && cockpit_sound_raw[CS_LOCAL_Y] && cockpit_sound_raw[CS_LOCAL_Z];
    fbs_pose.x = cockpit_sound_value(CS_LOCAL_X); fbs_pose.y = cockpit_sound_value(CS_LOCAL_Y); fbs_pose.z = cockpit_sound_value(CS_LOCAL_Z);
    fbs_pose.cphi = cos(-phi); fbs_pose.sphi = sin(-phi);
    fbs_pose.cth = cos(theta); fbs_pose.sth = sin(theta);
    fbs_pose.cpsi = cos(-psi); fbs_pose.spsi = sin(-psi);
    fbs_pose.vx = cockpit_sound_value(CS_VIEW_X); fbs_pose.vy = cockpit_sound_value(CS_VIEW_Y); fbs_pose.vz = cockpit_sound_value(CS_VIEW_Z);
}
/* World (OpenGL local) position of a point given relative to the CG in aircraft axes (x right, y up, z aft);
 * X-Plane aircraft drawing: Ry(-psi) * Rx(theta) * Rz(-phi), as cockpit_sound_world. */
static int fbs_world(const float cg[3], FMOD_VECTOR *out)
{
    double v1[3], v2[3];
    if (!fbs_pose.ok) return 0;
    v1[0] = fbs_pose.cphi * cg[0] - fbs_pose.sphi * cg[1]; v1[1] = fbs_pose.sphi * cg[0] + fbs_pose.cphi * cg[1]; v1[2] = cg[2];
    v2[0] = v1[0]; v2[1] = fbs_pose.cth * v1[1] - fbs_pose.sth * v1[2]; v2[2] = fbs_pose.sth * v1[1] + fbs_pose.cth * v1[2];
    out->x = (float)(fbs_pose.x + fbs_pose.cpsi * v2[0] + fbs_pose.spsi * v2[2]);
    out->y = (float)(fbs_pose.y + v2[1]);
    out->z = (float)(fbs_pose.z - fbs_pose.spsi * v2[0] + fbs_pose.cpsi * v2[2]);
    return isfinite(out->x) && isfinite(out->y) && isfinite(out->z);
}
static double fbs_camera_distance(const FMOD_VECTOR *at)
{
    double dx = at->x - fbs_pose.vx, dy = at->y - fbs_pose.vy, dz = at->z - fbs_pose.vz;
    return sqrt(dx * dx + dy * dy + dz * dz);
}

/* Starts layer l's clip; slot < FS_MAX_LAYER: a while voice, else a one-shot slot. */
static FMOD_CHANNEL *fbs_play(FbsVoice *v, unsigned slot, int l, int loop)
{
    const FsLayer *layer = &fbs.pack.layer[l];
    const FbsClip *clip = &fbs.clip[layer->clip];
    fbs_voice_stop(v);
    if (!clip->data) return NULL;
    v->ch = XPLMPlayPCMOnBus((void *)clip->data, clip->bytes, FMOD_SOUND_FORMAT_PCM16, clip->rate, clip->channels, loop,
                             layer->ext ? xplm_AudioExteriorAircraft : xplm_AudioInterior, fbs_done,
                             (void *)(((uintptr_t)v->gen << 12) | (uintptr_t)slot));
    a380x_sound_no_doppler(v->ch);
    if (v->ch && loop && (layer->has_filter || layer->bleed > 0.0f)) {
        if (!v->lp) v->lp = a380x_fmod_filter_new(v->ch, 0);
        if (!v->hp) v->hp = a380x_fmod_filter_new(v->ch, 1);
        if (v->lp && v->hp && a380x_fmod_filter_attach(v->ch, v->lp)) {
            if (a380x_fmod_filter_attach(v->ch, v->hp)) { v->fch = v->ch; v->lp_hz = v->hp_hz = -1.0f; }
            else a380x_fmod_filter_detach(v->ch, v->lp);
        }
    }
    return v->ch;
}
/* The cutoffs of a filtered voice from its layer's LPF / HPF curves (changed only when they move by 1 %). */
static void fbs_filter_set(A380XFmodDsp *dsp, float *now, float hz)
{
    if (hz <= 0.0f ? *now == 0.0f : (*now > 0.0f && fabsf(hz - *now) <= 0.01f * hz)) return;
    a380x_fmod_filter_set(dsp, hz);
    *now = hz > 0.0f ? hz : 0.0f;
}
static int fbs_filter_update(FbsVoice *v, int l, int external)
{
    float lpf, hpf, lp_hz;
    if (!v->fch || v->fch != v->ch) return 0;
    fs_layer_filter(&fbs.pack, l, &lpf, &hpf);
    lp_hz = lpf >= 0.5f ? fs_wwise_cutoff_hz(lpf) : 0.0f;
    if (!external && fbs.pack.layer[l].bleed > 0.0f && !(lp_hz > 0.0f && lp_hz < FBS_BLEED_LPF_HZ)) lp_hz = FBS_BLEED_LPF_HZ;
    fbs_filter_set(v->lp, &v->lp_hz, lp_hz);
    fbs_filter_set(v->hp, &v->hp_hz, hpf >= 0.5f ? fs_wwise_cutoff_hz(100.0f - hpf) : 0.0f);
    return 1;
}
/* Volume, pitch and position of a playing channel; returns the pack's own gain (before make-up and the user's
 * engine volume: what decides starting / stopping and the level estimate). */
static float fbs_apply(FMOD_CHANNEL *ch, int l, const float at_cg[3], int external)
{
    const FsLayer *layer = &fbs.pack.layer[l];
    FMOD_VECTOR pos, vel = {0.0f, 0.0f, 0.0f};
    double distance = -1.0;
    float gain, pitch;
    if (fbs_world(at_cg, &pos)) {
        distance = fbs_camera_distance(&pos);
        if (ch) {
            float range = layer->att_max > 1.0f ? layer->att_max : 1.0f;
            XPLMSetAudioPosition(ch, &pos, &vel);
            XPLMSetAudioFadeDistance(ch, range, range * 4.0f);   /* FMOD attenuation off: the curve applies */
        }
    }
    gain = fs_layer_gain(&fbs.pack, l, external, distance);
    if (gain > FBS_GAIN_MAX) gain = FBS_GAIN_MAX;
    if (ch) {
        float out = gain * fbs.makeup;
        if (out > FBS_GAIN_MAX) out = FBS_GAIN_MAX;
        if (fbs.engine_event[layer->event]) out *= fbs.engine_volume;
        /* a pitch ratio for FMOD setPitch (cents clamped to +-4800: 1/16 .. 16), relative to the clip's own rate */
        pitch = powf(2.0f, fs_layer_cents(&fbs.pack, l) / 1200.0f);
        XPLMSetAudioVolume(ch, isfinite(out) && out > 0.0f ? out : 0.0f);
        if (isfinite(pitch) && pitch > 0.0f) XPLMSetAudioPitch(ch, pitch);
    }
    return gain;
}

/* Group 0 layers always play; of the group 1 layers (random container) one is picked per trigger. */
static void fbs_pick(int e)
{
    const FsEvent *ev = &fbs.pack.event[e];
    int k, n = 0;
    for (k = 0; k < ev->nlayers; ++k) n += fbs.pack.layer[ev->first_layer + k].group == 1;
    fbs.pick[e] = -1;
    if (!n) return;
    n = (int)(fbs_rand() % (unsigned)n);
    for (k = 0; k < ev->nlayers; ++k)
        if (fbs.pack.layer[ev->first_layer + k].group == 1 && n-- == 0) { fbs.pick[e] = ev->first_layer + k; return; }
}
static int fbs_selected(int e, int l) { return fbs.pack.layer[l].group == 0 || fbs.pick[e] == l; }

static void fbs_fire(int e, const float at_cg[3], int external)
{
    const FsEvent *ev = &fbs.pack.event[e];
    int k;
    fbs_pick(e);
    for (k = 0; k < ev->nlayers; ++k) {
        int l = ev->first_layer + k;
        FbsVoice *v;
        unsigned slot;
        if (!fbs_selected(e, l)) continue;
        if (fbs_apply(NULL, l, at_cg, external) < FBS_AUDIBLE) continue;
        slot = (unsigned)fbs.next_shot;
        fbs.next_shot = (fbs.next_shot + 1) % FBS_ONESHOTS;
        v = &fbs.shot[slot];
        if (fbs_play(v, FS_MAX_LAYER + slot, l, 0)) fbs_apply(v->ch, l, at_cg, external);
    }
}

/* ---- controls ------------------------------------------------------------------------------------- */
static int fbs_command(XPLMCommandRef cmd, XPLMCommandPhase phase, void *refcon)
{
    int c = (int)(intptr_t)refcon;
    (void)cmd;
    if (c < 0 || c >= fbs.pack.nctrl || !fbs.enabled) return 1;
    if ((phase == xplm_CommandBegin && fbs.pack.ctrl[c].edge == FS_CTRL_PRESS)
        || (phase == xplm_CommandEnd && fbs.pack.ctrl[c].edge == FS_CTRL_RELEASE))
        if (fbs.npending < FBS_PENDING) fbs.pending[fbs.npending++] = c;
    return 1;   /* the command still does its job */
}
static void fbs_bind_controls(void)
{
    int c;
    fbs.unresolved = 0;
    for (c = 0; c < fbs.pack.nctrl; ++c) {
        const FsCtrl *ctrl = &fbs.pack.ctrl[c];
        if (ctrl->is_cmd) {
            if (fbs.ctrl_cmd[c]) continue;
            fbs.ctrl_cmd[c] = XPLMFindCommand(ctrl->name);
            if (fbs.ctrl_cmd[c]) XPLMRegisterCommandHandler(fbs.ctrl_cmd[c], fbs_command, 1, (void *)(intptr_t)c);
            else ++fbs.unresolved;
        } else if (!fbs.ctrl_ref[c]) {
            fbs.ctrl_ref[c] = XPLMFindDataRef(ctrl->name);
            if (!fbs.ctrl_ref[c]) ++fbs.unresolved;
        }
    }
}
static void fbs_unbind_controls(void)
{
    int c;
    for (c = 0; c < FS_MAX_CTRL; ++c) {
        if (fbs.ctrl_cmd[c]) XPLMUnregisterCommandHandler(fbs.ctrl_cmd[c], fbs_command, 1, (void *)(intptr_t)c);
        fbs.ctrl_cmd[c] = NULL;
        fbs.ctrl_ref[c] = NULL;
    }
}
static double fbs_read(XPLMDataRef r, int types, int index)
{
    if (!r) return NAN;
    if (index >= 0) {
        if (types & xplmType_FloatArray) { float v = NAN; return XPLMGetDatavf(r, &v, index, 1) == 1 ? (double)v : NAN; }
        if (types & xplmType_IntArray) { int v = 0; return XPLMGetDatavi(r, &v, index, 1) == 1 ? (double)v : NAN; }
        return NAN;
    }
    if (types & xplmType_Double) return XPLMGetDatad(r);
    if (types & xplmType_Float) return (double)XPLMGetDataf(r);
    if (types & xplmType_Int) return (double)XPLMGetDatai(r);
    if (types & xplmType_FloatArray) { float v = NAN; return XPLMGetDatavf(r, &v, 0, 1) == 1 ? (double)v : NAN; }
    if (types & xplmType_IntArray) { int v = 0; return XPLMGetDatavi(r, &v, 0, 1) == 1 ? (double)v : NAN; }
    return NAN;
}

/* ---- datarefs ------------------------------------------------------------------------------------- */
static int fbs_get_enabled(void *r) { (void)r; return fbs.enabled; }
static void fbs_set_enabled(void *r, int v) { (void)r; fbs.enabled = v != 0; if (!fbs.enabled) fbs_stop_all(); }
static float fbs_get_volume(void *r) { return *(float *)r; }
static void fbs_set_volume(void *r, float v) { if (isfinite(v)) *(float *)r = v < -50.0f ? -50.0f : v > 50.0f ? 50.0f : v; }
static int fbs_get_count(void *r) { return *(int *)r; }

/* Settings > Audio on the flyPad. A volume counts once the pilot has saved it, and is written when it changes there, so
 * the datarefs stay free for others in between and nothing saved keeps the levels of fbs_start. */
static void fbs_settings(void)
{
    static const struct { const char *key; float *volume; } saved[3] = {
        {"SOUND_INTERIOR_ENGINE", &fbs.int_volume}, {"SOUND_EXTERIOR_MASTER", &fbs.ext_volume},
        {"SOUND_INTERIOR_WIND", &fbs.wind_volume} };
    unsigned revision = a380x_efb_settings_revision();
    int i;
    if (revision == fbs.settings) return;
    fbs.settings = revision;
    for (i = 0; i < 3; ++i) {
        const char *text = a380x_efb_setting(saved[i].key, "");
        char *end;
        float v = strtof(text, &end);
        if (end == text || *end || !isfinite(v) || v == fbs.saved_volume[i]) continue;
        fbs.saved_volume[i] = v;
        fbs_set_volume(saved[i].volume, v);
    }
}

static void fbs_register(void)
{
    static const char *const names[9] = {
        "a380x/xp12/sound/fbw_enabled", "a380x/xp12/sound/interior_engine_volume", "a380x/xp12/sound/exterior_volume",
        "a380x/xp12/sound/fbw_loaded", "a380x/xp12/sound/fbw_voices", "a380x/xp12/sound/fbw_clicks",
        "a380x/xp12/sound/interior_wind_volume", "a380x/xp12/sound/fbw_filters", "a380x/xp12/sound/fbw_lvars" };
    if (fbs.out[0]) return;
    fbs.out[0] = XPLMRegisterDataAccessor(names[0], xplmType_Int, 1, fbs_get_enabled, fbs_set_enabled,
        NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL);
    fbs.out[1] = XPLMRegisterDataAccessor(names[1], xplmType_Float, 1, NULL, NULL, fbs_get_volume, fbs_set_volume,
        NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, &fbs.int_volume, &fbs.int_volume);
    fbs.out[2] = XPLMRegisterDataAccessor(names[2], xplmType_Float, 1, NULL, NULL, fbs_get_volume, fbs_set_volume,
        NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, &fbs.ext_volume, &fbs.ext_volume);
    fbs.out[3] = XPLMRegisterDataAccessor(names[3], xplmType_Int, 0, fbs_get_count, NULL,
        NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, &fbs.loaded, NULL);
    fbs.out[4] = XPLMRegisterDataAccessor(names[4], xplmType_Int, 0, fbs_get_count, NULL,
        NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, &fbs.voices, NULL);
    fbs.out[5] = XPLMRegisterDataAccessor(names[5], xplmType_Int, 0, fbs_get_count, NULL,
        NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, &fbs.clicks, NULL);
    fbs.out[6] = XPLMRegisterDataAccessor(names[6], xplmType_Float, 1, NULL, NULL, fbs_get_volume, fbs_set_volume,
        NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, &fbs.wind_volume, &fbs.wind_volume);
    fbs.out[7] = XPLMRegisterDataAccessor(names[7], xplmType_Int, 0, fbs_get_count, NULL,
        NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, &fbs.filters, NULL);
    fbs.out[8] = XPLMRegisterDataAccessor(names[8], xplmType_Int, 0, fbs_get_count, NULL,
        NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, &fbs.lvars, NULL);
}
static void fbs_unregister(void)
{
    int i;
    for (i = 0; i < 9; ++i) { if (fbs.out[i]) XPLMUnregisterDataAccessor(fbs.out[i]); fbs.out[i] = NULL; }
}

/* ---- loading -------------------------------------------------------------------------------------- */
static unsigned char *fbs_read_file(const char *path, long max, long *length)
{
    unsigned char *b = NULL;
    FILE *f = fopen(path, "rb");
    *length = 0;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (*length = ftell(f)) > 0 && *length <= max && fseek(f, 0, SEEK_SET) == 0) {
        b = (unsigned char *)malloc((size_t)*length + 1);
        if (b && fread(b, 1, (size_t)*length, f) != (size_t)*length) { free(b); b = NULL; }
        if (b) b[*length] = 0;
    }
    fclose(f);
    return b;
}
static int fbs_root(char *root, size_t size)
{
    int i;
    root[0] = 0;
    XPLMGetPluginInfo(XPLMGetMyID(), NULL, root, NULL, NULL);
    (void)size;
    for (i = 0; i < 2; ++i) {   /* .../A380XAvionics/<platform>/A380XAvionics.xpl -> .../A380XAvionics */
        char *cut = strrchr(root, '/');
        if (!cut) cut = strrchr(root, '\\');
        if (!cut) return 0;
        *cut = 0;
    }
    return 1;
}
static void fbs_unload(void)
{
    int i;
    fbs_stop_all();
    for (i = 0; i < FS_MAX_LAYER; ++i) {   /* removed from their channels by fbs_stop_all */
        a380x_fmod_filter_free(fbs.voice[i].lp);
        a380x_fmod_filter_free(fbs.voice[i].hp);
        fbs.voice[i].lp = fbs.voice[i].hp = NULL;
    }
    fbs_unbind_controls();
    for (i = 0; i < FS_MAX_CLIP; ++i) { free(fbs.clip[i].file); memset(&fbs.clip[i], 0, sizeof(fbs.clip[i])); }
    fbs.loaded = 0;
}
static void fbs_reset_state(void)
{
    int i;
    fbs_stop_all();
    for (i = 0; i < fbs.pack.nevent; ++i) {
        FsEvent *ev = &fbs.pack.event[i];
        ev->active = ev->primed = ev->was_true = 0;
        ev->last_det = -1;
        fbs.pick[i] = -1;
    }
    for (i = 0; i < fbs.pack.nsrc; ++i) fbs.pack.src[i].primed = 0;   /* a spool keeps its learned idle */
    for (i = 0; i < fbs.pack.ncond; ++i) fbs.pack.cond[i].primed = 0;
    for (i = 0; i < fbs.pack.nctrl; ++i) { fbs.pack.ctrl[i].primed = 0; fbs.ctrl_last_fire[i] = -10.0; }
    for (i = 0; i < FS_MAX_LAYER; ++i) fbs.voice[i].done = 0;
    fbs.npending = 0;
    fbs.since_load = 0.0;
    fbs.makeup_db = NAN;   /* the first frame takes the target directly */
    fbs.makeup = 1.0f;
    fbs.level = 0.0;
}
static void fbs_start(void)
{
    char root[1024], path[1300], line[512];
    char *text;
    long length;
    int i, clips = 0, bleed;
    cockpit_sound_bind();
    if (!fbs.out[0]) {
        fbs.enabled = 1; fbs.int_volume = fbs.ext_volume = 0.0f; fbs.rng = 0x2380u;
        /* -50 = the wind slider's minimum (-6 dB): with the make-up gain the airflow drowned the flight deck. */
        fbs.wind_volume = -50.0f;
        fbs.settings = 0;
        for (i = 0; i < 3; ++i) fbs.saved_volume[i] = NAN;
    }
    fbs_register();
    if (fbs.loaded) return;
    if (!fbs_root(root, sizeof(root))) return;
    snprintf(path, sizeof(path), "%s/sounds/fbw/events.txt", root);
    text = (char *)fbs_read_file(path, 4000000, &length);
    if (!text) { XPLMDebugString("A380X FBW sounds: no sound pack (sounds/fbw/events.txt); X-Plane's own engine and APU sounds remain\n"); return; }
    if (!fs_parse(&fbs.pack, text)) {
        snprintf(line, sizeof(line), "A380X FBW sounds: sound pack rejected: %s\n", fbs.pack.error);
        XPLMDebugString(line);
        free(text);
        memset(&fbs.pack, 0, sizeof(fbs.pack));
        return;
    }
    free(text);
    for (i = 0; i < fbs.pack.nclip; ++i) {
        FbsClip *c = &fbs.clip[i];
        snprintf(path, sizeof(path), "%s/sounds/fbw/%s", root, fbs.pack.clip[i].file);
        c->file = fbs_read_file(path, 12000000, &length);
        if (c->file && fs_parse_wav(c->file, (size_t)length, &c->data, &c->bytes, &c->channels, &c->rate)) {
            c->rms = fs_clip_rms(c->data, c->bytes, c->channels);
            ++clips;
        } else { free(c->file); memset(c, 0, sizeof(*c)); }
    }
    bleed = fs_set_engine_bleed(&fbs.pack, FBS_BLEED);
    for (i = 0; i < fbs.pack.nevent; ++i) fbs.engine_event[i] = strncmp(fbs.pack.event[i].name, "Engine_", 7) == 0;
    fbs.engine_volume_ref = XPLMFindDataRef("sim/operation/sound/engine_volume_ratio");
    fbs.engine_volume = 1.0f;
    for (i = 0; i < fbs.pack.nsrc; ++i) {
        const FsSource *s = &fbs.pack.src[i];
        fbs.src_ref[i] = s->kind == FS_SRC_DREF ? XPLMFindDataRef(s->ref) : NULL;
        fbs.src_type[i] = fbs.src_ref[i] ? (int)XPLMGetDataRefTypes(fbs.src_ref[i]) : 0;
    }
    fbs.loaded = clips > 0;
    fbs_bind_controls();
    fbs_reset_state();
    snprintf(line, sizeof(line), "A380X FBW sounds: %d events, %d layers, %d/%d clips, %d controls (%d not found yet); "
             "pitch as FMOD ratio, Doppler %s, Wwise LPF/HPF as FMOD filters when available; make-up gain up to "
             "+%.0f dB, %d exterior engine layers heard in the cockpit, engine volume %s\n", fbs.pack.nevent,
             fbs.pack.nlayer, clips, fbs.pack.nclip, fbs.pack.nctrl, fbs.unresolved,
             a380x_fmod_doppler_fn() ? "off" : "control not found (FMOD default)", (double)FS_MAKEUP_MAX_DB, bleed,
             fbs.engine_volume_ref ? "from X-Plane's engine slider" : "fixed (engine_volume_ratio not found)");
    XPLMDebugString(line);
}
static void fbs_stop(void)
{
    fbs_unload();
    fbs_unregister();
}

/* ---- frame ---------------------------------------------------------------------------------------- */
static void fbs_update(float dt)
{
    static double raw[FS_MAX_SRC];
    FsActions act;
    int i, k, external, shots = 0, voices = 0, replay, allowed;
    if (!fbs.loaded) return;
    fbs_settings();
    if (!(dt > 0.0f) || dt > 1.0f) dt = dt > 1.0f ? 1.0f : 0.0f;
    fbs.clock += dt;
    fbs.since_load += dt;
    if (fbs.unresolved && fbs.clock >= fbs.retry_at && fbs.clock < 120.0) { fbs.retry_at = fbs.clock + 2.0; fbs_bind_controls(); }
    if (!fbs.enabled || !plugin_enabled || cockpit_sound_value(CS_PAUSED) != 0.0) {
        fbs_stop_all();
        fbs.npending = 0;
        fbs.voices = fbs.filters = 0;
        return;
    }
    replay = cockpit_sound_value(CS_REPLAY) != 0.0;
    allowed = !replay && fbs.since_load > 3.0;
    external = cockpit_sound_value(CS_VIEW_EXTERNAL) != 0.0;
    fbs_pose_update();
    if (fbs.engine_volume_ref) {
        float r = XPLMGetDataf(fbs.engine_volume_ref);
        fbs.engine_volume = isfinite(r) ? (r < 0.0f ? 0.0f : r > 1.0f ? 1.0f : r) : 1.0f;
    }
    fbs.level = 0.0;

    fbs.lvars = 0;
    for (i = 0; i < fbs.pack.nsrc; ++i) {
        FsSource *s = &fbs.pack.src[i];
        if (s->kind == FS_SRC_SETTING)
            s->value = !strcmp(s->ref, "exterior_volume") ? fbs.ext_volume
                     : !strcmp(s->ref, "interior_wind_volume") ? fbs.wind_volume : fbs.int_volume;
        raw[i] = s->kind == FS_SRC_DREF ? fbs_read(fbs.src_ref[i], fbs.src_type[i], s->index)
               : s->kind == FS_SRC_LVAR ? wasm_get_lvar(s->ref, NAN) : NAN;
        if (s->kind == FS_SRC_LVAR && isfinite(raw[i])) ++fbs.lvars;
    }
    fs_sources_update(&fbs.pack, raw, dt);
    fs_step(&fbs.pack, &act);

    for (i = 0; i < act.nstart; ++i) {
        const FsEvent *ev = &fbs.pack.event[act.start[i]];
        fbs_pick(act.start[i]);
        for (k = 0; k < ev->nlayers; ++k) fbs.voice[ev->first_layer + k].done = 0;
    }
    for (i = 0; i < act.nstop; ++i) {
        const FsEvent *ev = &fbs.pack.event[act.stop[i]];
        for (k = 0; k < ev->nlayers; ++k) {
            int l = ev->first_layer + k;
            if (fbs.pack.clip[fbs.pack.layer[l].clip].loop) fbs_voice_stop(&fbs.voice[l]);
        }
    }
    /* while events: keep a channel per audible layer */
    fbs.filters = 0;
    for (i = 0; i < fbs.pack.nevent; ++i) {
        const FsEvent *ev = &fbs.pack.event[i];
        static const float zero[3] = {0.0f, 0.0f, 0.0f};
        const float *at = ev->has_emit ? ev->emit : zero;
        if (ev->kind != FS_EV_WHILE) continue;
        for (k = 0; k < ev->nlayers; ++k) {
            int l = ev->first_layer + k, loop = fbs.pack.clip[fbs.pack.layer[l].clip].loop;
            FbsVoice *v = &fbs.voice[l];
            float gain;
            if (!ev->active || !fbs_selected(i, l)) { if (v->ch && loop) fbs_voice_stop(v); continue; }
            if (v->ch) {
                gain = fbs_apply(v->ch, l, at, external);
                if (loop) {
                    v->quiet = gain < FBS_AUDIBLE ? v->quiet + dt : 0.0f;
                    if (gain <= 0.0f || v->quiet > 0.5f) { fbs_voice_stop(v); continue; }
                }
                fbs.filters += fbs_filter_update(v, l, external);
                fbs.level += (double)(fbs.clip[fbs.pack.layer[l].clip].rms * gain) * (fbs.clip[fbs.pack.layer[l].clip].rms * gain);
                ++voices;
                continue;
            }
            if (!loop && v->done) continue;
            if (voices >= FBS_MAX_VOICES) continue;
            gain = fbs_apply(NULL, l, at, external);
            if (!loop) { v->done = 1; if (!allowed) continue; }   /* a start transient at load is not heard */
            if (gain < FBS_AUDIBLE * 2.0f) continue;
            if (fbs_play(v, (unsigned)l, l, loop)) {
                fbs_apply(v->ch, l, at, external);
                fbs.filters += fbs_filter_update(v, l, external);
                fbs.level += (double)(fbs.clip[fbs.pack.layer[l].clip].rms * gain) * (fbs.clip[fbs.pack.layer[l].clip].rms * gain);
                ++voices;
            }
        }
    }
    fbs.voices = voices;
    /* make-up gain for the next frame, from what plays now (one-shots excluded: they come and go) */
    fbs.makeup_db = fs_makeup_step(fbs.makeup_db, fs_makeup_db(fbs.level > 1e-12 ? (float)(10.0 * log10(fbs.level)) : -120.0f), dt);
    fbs.makeup = powf(10.0f, fbs.makeup_db / 20.0f);

    if (!allowed) { fbs.npending = 0; return; }
    for (i = 0; i < act.nfire && shots < FBS_SHOTS_PER_FRAME; ++i) {
        const FsEvent *ev = &fbs.pack.event[act.fire[i]];
        static const float zero[3] = {0.0f, 0.0f, 0.0f};
        fbs_fire(act.fire[i], ev->has_emit ? ev->emit : zero, external);
        ++shots;
    }
    /* dataref switches */
    for (i = 0; i < fbs.pack.nctrl; ++i) {
        FsCtrl *c = &fbs.pack.ctrl[i];
        if (c->is_cmd || !fbs.ctrl_ref[i]) continue;
        if (fs_ctrl_changed(c, fbs_read(fbs.ctrl_ref[i], (int)XPLMGetDataRefTypes(fbs.ctrl_ref[i]), c->index))
            && fbs.npending < FBS_PENDING) fbs.pending[fbs.npending++] = i;
    }
    for (i = 0; i < fbs.npending; ++i) {
        int c = fbs.pending[i];
        if (shots >= FBS_SHOTS_PER_FRAME) break;
        if (fbs.clock - fbs.ctrl_last_fire[c] < 0.05) continue;   /* the same switch bouncing */
        fbs.ctrl_last_fire[c] = fbs.clock;
        fbs_fire(fbs.pack.ctrl[c].event, fbs.pack.ctrl[c].pos, external);
        ++fbs.clicks;
        ++shots;
    }
    fbs.npending = 0;
}

#endif /* A380X_FBW_SOUND_INC */
