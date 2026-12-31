/* SPDX-License-Identifier: GPL-3.0-or-later
 * FlyByWire A380X engine, APU, systems, environment and cockpit-control sounds: the X-Plane side of
 * a380x_fbw_sound.h.
 *
 * Pack: plugins/A380XAvionics/sounds/fbw/events.txt + clips/ (tools/fbw_sound_pack.py). Without it the project's own computed
 * set plays, sounds/own (tools/build_own_sounds.py, docs/OWN_SOUNDS.md): controls and systems, for a380x_engine_sound.inc then
 * plays the plugin's own engines and air noise. The levels of that set are final, so it gets no make-up gain, and where the A330 list
 * is in the aircraft (fmod/), the controls that X-Plane clicks from it are left to X-Plane.
 *
 *  - while events (engines, APU): one looping FMOD channel per layer while the layer is audible; volume, pitch (a ratio,
 *    2^(cents / 1200): a380x_fmod_pitch) and position follow the RTPC curves every frame. Non-looping layers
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
 *  every channel gets a make-up gain from the pack's own estimated level, capped at 2. Engines inside, engines outside
 *  and all the rest have one each (fbs_group): take-off thrust must not turn the air noise down, nor the packs the engines.
 *  What the pilot set on the sliders is left out of the estimate, or the gain would undo a part of it.
 *  Engines: the pack's curves say what a layer does with N1, N2 and the reversers; what the listener's place does to it
 *  (distance, direction, air, fuselage, airspeed, Doppler) comes from a380x_engine_acoustics.h (fbs_place_db). Together they
 *  stay under a ceiling (fbs_ceiling): inside it leaves the warnings their room, outside it keeps out of X-Plane's limiter.
 *  Along N1 the pack's recordings fade into one another with gaps between: fbs_learn_lift fills them while the aircraft loads,
 *  so the engines are always louder with more thrust.
 *  A frame first works out what every loop should sound like (want), then the loops follow with a short lag: a loop starts
 *  silent and anywhere in its clip, changes of view and of the source fade, so nothing clicks and nothing overshoots.
 *  The fan and whine exist only in the exterior Engine_<n>_FrontExt events; from the cockpit they are let through at
 *  -6 dB, low-passed at 2.5 kHz (fs_set_engine_layers), since the interior engine layers are rumble below 400 Hz that
 *  laptop speakers do not reproduce. The Engine_* events follow X-Plane's engine volume
 *  (sim/operation/sound/engine_volume_ratio: X-Plane's Sound settings and the flyPad's Sounds page), as X-Plane's own
 *  engine sounds are silenced.
 *  FMOD mixes a limited number of sounds: loops are ranked below everything else, take at most half of that number, and a
 *  few of them start per frame. When X-Plane plays nothing (sound off, sound system rebuilt) one of them is tried twice a second.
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
#include "a380x_engine_synth.h"
#include "XPLMSound.h"
#include "a380x_fmod_doppler.h"
#include "a380x_fmod_filter.h"
#include "a380x_sound_hold.h"
#include "a380x_wasm_stub.h"   /* wasm_get_lvar: the plugin includes a380x_wasm_owns.inc first; tests get the stub */

enum { FBS_MAX_VOICES = 96, FBS_ONESHOTS = 32, FBS_PENDING = 32, FBS_SHOTS_PER_FRAME = 4, FBS_STARTS_PER_FRAME = 8 };
enum { FBS_INSIDE, FBS_AHEAD, FBS_BEHIND, FBS_SPOTS, FBS_SPEEDS = 40 };   /* where and at how many fan speeds the pack is listened to at load */
enum { FBS_LOOP_PRIORITY = 200, FBS_VOICES_UNKNOWN = 48 };   /* FMOD's scale: 128 is every sound nobody ranked, 256 the least important */
#define FBS_AUDIBLE 0.0005f         /* gain below which a one-time layer is not worth a channel */
#define FBS_START 0.0008f           /* a loop starts at this level (volume x RMS of its samples, -62 dBFS) ... */
#define FBS_END 0.0004f             /* ... and ends below this one */
#define FBS_BLEED 0.5f              /* exterior engine layers heard inside: -6 dB ... */
#define FBS_BLEED_LPF_HZ 2500.0f    /* ... and low-passed (an open cockpit window lets more through) */
#define FBS_WINDOW_DB 16.0f         /* what that adds (and idle is no longer behind a wall) */
#define FBS_SUB_DB 11.0f            /* interior engine clips are lowered by up to this the more they are sub-bass (RMS frequency
                                     * 200 Hz: 0, 100 Hz: all of it): no laptop plays it, but it filled X-Plane's limiter at take-off */
#define FBS_SAW_DB 2.0f             /* and its buzz-saw clips (RMS frequency from 280 Hz) by this: they sound where the warnings do */
#define FBS_GROWL_DB (-5.0f)        /* the start's growl inside is deep by nature: this instead */
#define FBS_REVERSE_DB (-5.0f)      /* the pack's reversers inside: 21 m behind the pilots, on top of the engines' own rise ... */
#define FBS_REVERSE_OUT_DB (-12.0f) /* ... and outside, where two of them were louder than four engines at take-off */
#define FBS_JET_DB (-6.0f)          /* the pack's jet layers: at the captain's seat, 30 m ahead of the nozzles, and outside, where ours joins them */
#define FBS_GAIN_MAX 2.0f           /* a few FBW layers carry +18 dB; keep the bus out of hard clipping (no sound of ours ever gets more than twice this) */
#define FBS_LIFT_DB 6.0f            /* most that a gap between two recordings is filled by (fbs_learn_lift) */
#define FBS_MUFFLED 0.16f           /* inside, the aircraft's sound bank muffles the outside bus once more: what is left of a sound's power there ... */
#define FBS_MUFFLED_EAR 0.1f        /* ... and as an ear weighs it (both measured by rendering our sounds through that bank) */
#define FBS_KNEE_IN 0.005           /* power of all engines together from which half of every dB is held back inside (-23 dB) ... */
#define FBS_TOP_IN 0.050            /* ... and what it never passes (-13 dB): at take-off thrust they covered the warnings */
#define FBS_TOP_OUT 0.178           /* the same outside (-7.5 dB: about -11 dBFS out of X-Plane) */
#define FBS_SWELL_S 0.12            /* a loop's level follows its curves with this lag: no step, no click */
#define FBS_VIEW_S 0.03             /* the same for the third of a second after a change of view */
#define FBS_DEAF_S 0.5f             /* X-Plane plays none of our loops: the next try after this */
/* Levels are made up in groups of their own (fbs_group): the engines' roar must not turn the air noise down, nor the packs
 * the engines. The engines' two use ea_makeup_db with a gentler ratio: idle and take-off stay apart. */
enum { FBS_REST, FBS_ENG_IN, FBS_ENG_OUT, FBS_GROUPS };
#define FBS_IN_MAKEUP(db) ea_makeup_db(db, 2.0f, 0.26f, 14.0f)
#define FBS_OUT_MAKEUP(db) ea_makeup_db(db, 10.6f, 0.33f, 24.0f)
static const char fbs_n1_name[] = "sim/flightmodel2/engines/N1_percent";

typedef struct {
    unsigned char *file; const unsigned char *data; uint32_t bytes;
    int channels, rate;
    float rms, inside;   /* inside: gain of an interior engine clip (FBS_SUB_DB, FBS_SAW_DB) */
} FbsClip;
typedef struct {
    FMOD_CHANNEL *ch; unsigned gen; int loop, over, done;     /* over: it ended by itself; done: a one-time layer played */
    int refused; double wait;                                 /* a loop X-Plane did not play: how often in a row, not again before this time */
    float want, rms, cut_to, pilot;                           /* the volume a loop goes to, the RMS (0..1) of its samples, its low-pass, the pilot's part */
    float gain, cents, cut;                                   /* a loop's volume, pitch and low-pass (Hz, 0 open, -1 new) as they are heard now */
    int fresh, calm;                                          /* no volume given yet; FMOD's Doppler: tries, FBS_CALM: off, FBS_FLAT: no place */
    FMOD_VECTOR at; float range, volume, pitch;               /* last given to X-Plane: only changes are sent */
    float wide;                                               /* degrees a stereo sound spreads around its place (0: one point) */
    A380XFmodDsp *lp, *hp;                                    /* filter pair of a looping layer (kept for the slot) */
    FMOD_CHANNEL *fch;                                        /* the channel the pair is on */
    float lp_hz, hp_hz;                                       /* cutoffs set (0 bypassed, -1 not yet) */
} FbsVoice;
enum { FBS_TRIES = 20, FBS_CALM, FBS_FLAT };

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
    int own, filled;                     /* our own set plays, not FlyByWire's pack; X-Plane clicks some of the controls (the A330 list) */
    int ctrl_like[FS_MAX_CTRL];          /* the first control that goes by the same value: it is read once in a frame */
    float int_volume, ext_volume, wind_volume;
    unsigned settings;                   /* the flyPad's settings as last read ... */
    float saved_volume[3];               /* ... and its three volumes then, NAN = not saved */
    float makeup_db[FBS_GROUPS], makeup[FBS_GROUPS];   /* make-up gain of each group, smoothed; linear */
    double level[FBS_GROUPS];            /* this frame's estimated power of each group (sum of (clip rms * gain)^2, the pilot's sliders left out) */
    float engine_volume;                 /* X-Plane's engine volume ratio, applied to the Engine_* events */
    XPLMDataRef engine_volume_ref, n1_ref, tas_ref, speed_ref[2];
    EaState ea;                          /* the four engines as heard from here */
    float at[3], tas;                    /* the listener in aircraft axes; true airspeed, knots */
    int engines_off;                     /* another engine sound plays (a380x_engine_sound.inc) */
    int engines_ok;                      /* the pack has all of its engines */
    int external, ctrl_type[FS_MAX_CTRL];
    XPLMDataRef window_ref[2];
    float window;                        /* cockpit window open, 0..1 */
    float n1[EA_N], fan[EA_N];           /* X-Plane's N1; N1 on the A380's scale, for the pack's curves and the blades' tones */
    XPLMDataRef fan_ref;
    int asked, src_fan[FS_MAX_SRC];      /* asked: fan_ref and window_ref are looked up; src_fan: this source is N1 */
    double own_level[EA_N];              /* each engine's part of this frame's level ... */
    float even[EA_N];                    /* ... and what makes engines at the same speed equally loud */
    double heard, other;                 /* power of the pack's engine voices in this frame, before the ceiling; of the plugin's own in the last one */
    float lift[FBS_SPOTS][FBS_SPEEDS], rise[EA_N];   /* dB that fill the pack's gaps along N1 (fbs_learn_lift); for each engine now */
    float ceiling, share;                /* the engines' common gain under the ceiling; how far a loop goes to its level in this frame */
    int real, most;                      /* sounds FMOD mixes at once (0 not asked, -1 unknown), loops we allow ourselves */
    int starts, playing, played;         /* loops started in this frame, playing in this one, in the last one */
    int held, failed;                    /* sounds whose end X-Plane has not told yet (fbs_let_go); those it could not start and has not told either */
    const FbsVoice *starting;            /* the one that is being started now */
    float deaf;                          /* seconds until a loop is tried again after X-Plane played none */
    int away;                            /* frames the camera is outside the hull while X-Plane calls the view inside */
    int resting;                         /* paused or off in the last frame */
    double eye[3], moved[2];             /* the camera in the last frame, X-Plane's local axes; its speed in the last two, m/s */
    double since_view;
    double since_load, clock, retry_at;
    XPLMDataRef out[9];
    unsigned rng;
} fbs;

static void engsnd_silence(void), engsnd_stop(int mine);   /* a380x_engine_sound.inc: who stops the pack's sounds stops our own with them */
static float fbs_sane(float v, float most) { return v < 0.0f ? 0.0f : v > most ? most : v; }   /* no number stays none */
static unsigned fbs_rand(void) { fbs.rng = fbs.rng * 1103515245u + 12345u; return (fbs.rng >> 16) & 0x7fffu; }

/* ---- channels ------------------------------------------------------------------------------------- */
/* A sound ended by itself or was not even started (refused). A loop has no end, so X-Plane stopped it: it is tried again a little
 * later, one that others play beside is left alone longer, and when none plays (sound off, sound system rebuilt) all wait. */
static void fbs_lost(FbsVoice *v, int refused)
{
    v->ch = NULL;
    v->over = 1;
    if (!v->loop) return;
    v->refused += refused;
    if (fbs.starts || fbs.playing || fbs.played) v->wait = fbs.clock + (refused ? 5.0 : 1.0);
    else fbs.deaf = FBS_DEAF_S;
}
/* One callback per sound (XPLMSound.h), also for one that could not be started: that one comes with an error. gen: which sound it was. */
static void fbs_ended(FbsVoice *v, unsigned gen, FMOD_RESULT status)
{
    const int same = v && v->gen == gen;
    if (!same || v != fbs.starting) --*(status != FMOD_OK && fbs.failed > 0 ? &fbs.failed : &fbs.held);   /* else fbs_sound counts it */
    if (same) fbs_lost(v, 0);
}
static void fbs_done(void *refcon, FMOD_RESULT status)
{
    uintptr_t r = (uintptr_t)refcon;
    unsigned slot = (unsigned)(r & 0xfffu);
    fbs_ended(slot < FS_MAX_LAYER ? &fbs.voice[slot] : slot - FS_MAX_LAYER < FBS_ONESHOTS ? &fbs.shot[slot - FS_MAX_LAYER] : NULL, (unsigned)(r >> 12), status);
}
/* The one place where a sound of ours begins; v->loop is set. X-Plane may tell its end while it is still being started: v->over. */
static void fbs_sound(FbsVoice *v, const void *samples, uint32_t bytes, int rate, int channels, XPLMAudioBus bus, XPLMPCMComplete_f done, uintptr_t refcon)
{
    v->over = 0;
    fbs.starting = v;
    v->ch = XPLMPlayPCMOnBus((void *)samples, bytes, FMOD_SOUND_FORMAT_PCM16, rate, channels, v->loop, bus, done, (void *)refcon);
    fbs.starting = NULL;
    if (!v->over) ++*(v->ch ? &fbs.held : &fbs.failed);
}
/* The plugin goes: may the samples go with it? XPLMSound.h has the callback "to find out when the FMOD::Channel is complete, if you
 * need to deallocate memory", and does not say that it comes before XPLMStopAudio returns. What X-Plane still has stays. */
static int fbs_let_go(void)
{
    char line[160];
    int held;
    a380x_sound_stop_all();                                                    /* a click that still waits would keep the whole pack */
    held = (fbs.held > 0 ? fbs.held : 0) + a380x_sound_any_held();             /* the warnings play the pack's recordings too */
    if (!held) return 1;
    snprintf(line, sizeof(line), "A380X sound: X-Plane has not told the end of %d sounds, their samples stay in memory\n", held);
    XPLMDebugString(line);
    return 0;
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
    v->gain = 0.0f;
    if (c) XPLMStopAudio(c);
}
/* The same without a click: FMOD glides to silence, and the sound is stopped a frame later. */
static void fbs_voice_end(FbsVoice *v)
{
    if (!v->ch || v->volume == 0.0f) { fbs_voice_stop(v); return; }
    v->gain = v->volume = 0.0f;
    XPLMSetAudioVolume(v->ch, 0.0f);
}
static void fbs_all(void (*stop)(FbsVoice *v))
{
    int i;
    for (i = 0; i < FS_MAX_LAYER; ++i) stop(&fbs.voice[i]);
    for (i = 0; i < FBS_ONESHOTS; ++i) stop(&fbs.shot[i]);
}
static void fbs_voice_free(FbsVoice *v)   /* stopped, and without its filters */
{
    fbs_voice_stop(v);
    a380x_fmod_filter_free(v->lp);
    a380x_fmod_filter_free(v->hp);
    v->lp = v->hp = NULL;
}
/* Everything stops, and nothing of ours is left in X-Plane's sound system: when we come back it may be another one, and a plugin that
 * is switched off gets no message about that (XPLMPlugin.h). The next sound finds out anew. */
static void fbs_stop_all(void)
{
    engsnd_silence();
    fbs_all(fbs_voice_free);
    a380x_fmod_forget();
    fbs.real = 0;
}

/* Aircraft pose and camera of this frame (read once: every voice is placed with it). */
static struct { int ok; double x, y, z, cphi, sphi, cth, sth, cpsi, spsi, vx, vy, vz; } fbs_pose;
static double fbs_read(XPLMDataRef r, int types, int index);
static void fbs_pose_update(void)
{
    double v[CS_RAW_COUNT], psi, theta, phi, sum = 0.0;
    int i;
    for (i = 0; i < CS_RAW_COUNT; ++i) {   /* unlike cockpit_sound_value: a value that is no number is no zero */
        v[i] = fbs_read(cockpit_sound_raw[i], cockpit_sound_raw[i] ? (int)XPLMGetDataRefTypes(cockpit_sound_raw[i]) : 0, -1);
        if (i <= CS_PHI || (i >= CS_VIEW_X && i <= CS_VIEW_Z)) sum += v[i];
    }
    fbs_pose.ok = isfinite(sum);
    if (!fbs_pose.ok) return;
    psi = v[CS_PSI] * 0.017453292519943295; theta = v[CS_THETA] * 0.017453292519943295; phi = v[CS_PHI] * 0.017453292519943295;
    fbs_pose.x = v[CS_LOCAL_X]; fbs_pose.y = v[CS_LOCAL_Y]; fbs_pose.z = v[CS_LOCAL_Z];
    fbs_pose.cphi = cos(-phi); fbs_pose.sphi = sin(-phi);
    fbs_pose.cth = cos(theta); fbs_pose.sth = sin(theta);
    fbs_pose.cpsi = cos(-psi); fbs_pose.spsi = sin(-psi);
    fbs_pose.vx = v[CS_VIEW_X]; fbs_pose.vy = v[CS_VIEW_Y]; fbs_pose.vz = v[CS_VIEW_Z];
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
/* The camera in aircraft axes relative to the CG (the way back of fbs_world). */
static void fbs_listener(float cg[3])
{
    double x = fbs_pose.vx - fbs_pose.x, y = fbs_pose.vy - fbs_pose.y, z = fbs_pose.vz - fbs_pose.z;
    double a = fbs_pose.cpsi * x - fbs_pose.spsi * z, c = fbs_pose.spsi * x + fbs_pose.cpsi * z;
    double b = fbs_pose.cth * y + fbs_pose.sth * c;
    cg[2] = (float)(fbs_pose.cth * c - fbs_pose.sth * y);
    cg[0] = (float)(fbs_pose.cphi * a + fbs_pose.sphi * b);
    cg[1] = (float)(fbs_pose.cphi * b - fbs_pose.sphi * a);
}
static double fbs_camera_distance(const FMOD_VECTOR *at)
{
    double dx = at->x - fbs_pose.vx, dy = at->y - fbs_pose.vy, dz = at->z - fbs_pose.vz;
    return sqrt(dx * dx + dy * dy + dz * dz);
}

/* How many loops we allow ourselves: half of what FMOD mixes at once, the rest is for X-Plane's own sounds. */
static void fbs_ask_voices(FMOD_CHANNEL *ch)
{
    char line[160];
    int n = a380x_fmod_voices(ch);
    fbs.real = n > 0 ? n : -1;
    fbs.most = n > 0 ? n / 2 : FBS_VOICES_UNKNOWN;
    fbs.most = fbs.most < 8 ? 8 : fbs.most > FBS_MAX_VOICES ? FBS_MAX_VOICES : fbs.most;
    snprintf(line, sizeof(line), n > 0 ? "A380X sound: FMOD mixes %d sounds at once, up to %d of them are loops of this aircraft\n"
                                       : "A380X sound: FMOD does not say how many sounds it mixes (%d), up to %d loops play\n", n, fbs.most);
    XPLMDebugString(line);
}
/* A voice has a new channel (or none). A loop begins silent, at a random place (engines that share a clip must not run in
 * step), and is less important than every other sound: when FMOD has too many, a warning stays and a layer of an engine goes. */
static int fbs_opened(FbsVoice *v, uint32_t samples)
{
    if (!v->ch || v->over) { fbs_lost(v, 1); return 0; }
    v->range = v->volume = v->pitch = v->cut = -1.0f;
    v->at.x = NAN;
    v->fresh = 1;
    v->calm = 0;
    v->gain = 0.0f;
    if (!v->loop) return 1;
    v->refused = 0;
    ++fbs.starts;
    if (!fbs.real) fbs_ask_voices(v->ch);
    a380x_fmod_priority(v->ch, FBS_LOOP_PRIORITY);
    a380x_fmod_seek(v->ch, (uint32_t)((double)samples * (fbs_rand() / 32768.0)));
    return 1;
}
/* Starts layer l's clip; slot < FS_MAX_LAYER: a while voice, else a one-shot slot. */
static int fbs_play(FbsVoice *v, unsigned slot, int l, int loop)
{
    const FsLayer *layer = &fbs.pack.layer[l];
    const FbsClip *clip = &fbs.clip[layer->clip];
    fbs_voice_stop(v);
    if (!clip->data) return 0;
    v->loop = loop;
    fbs_sound(v, clip->data, clip->bytes, clip->rate, clip->channels, layer->ext ? xplm_AudioExteriorAircraft : xplm_AudioInterior,
              fbs_done, ((uintptr_t)v->gen << 12) | (uintptr_t)slot);
    if (!fbs_opened(v, clip->bytes / (2u * (uint32_t)clip->channels))) return 0;
    if (loop && (layer->has_filter || (layer->engine >= 0 && layer->ext))) {
        if (!v->lp) v->lp = a380x_fmod_filter_new(v->ch, 0);
        if (!v->hp) v->hp = a380x_fmod_filter_new(v->ch, 1);
        if (v->lp && v->hp && a380x_fmod_filter_attach(v->ch, v->lp)) {
            if (a380x_fmod_filter_attach(v->ch, v->hp)) { v->fch = v->ch; v->lp_hz = v->hp_hz = -1.0f; }
            else a380x_fmod_filter_detach(v->ch, v->lp);
        }
    }
    return 1;
}
/* FMOD's Doppler off for a voice that has a place, and FMOD's answer looked at: while it refuses, the next frames ask again.
 * Where it never agrees the voice gives up its place (negative distances: XPLMSound.h's way back to 2D), for an engine without
 * a direction is better than one whose pitch follows the airspeed. */
static void fbs_calm(FbsVoice *v)
{
    if (a380x_sound_no_doppler(v->ch)) {
        v->calm = FBS_CALM;
        if (v->wide > 0.0f) a380x_fmod_spread(v->ch, v->wide);   /* needs a place as well */
    } else if (++v->calm >= FBS_TRIES) { v->calm = FBS_FLAT; XPLMSetAudioFadeDistance(v->ch, -1.0f, -1.0f); }
}
/* Position, volume and pitch, sent only when they changed enough to matter (0.1 %, 1 cm). range: FMOD's own attenuation is
 * kept out of it. The first volume comes without FMOD's glide (a380x_fmod_ramp), and is 0 for a loop: it fades in from there. */
static void fbs_send(FbsVoice *v, const FMOD_VECTOR *at, float range, float volume, float pitch)
{
    FMOD_VECTOR still = {0.0f, 0.0f, 0.0f}, to;
    if (at && v->calm != FBS_FLAT && a380x_fmod_doppler_fn()) {
        if (!(fabsf(at->x - v->at.x) + fabsf(at->y - v->at.y) + fabsf(at->z - v->at.z) < 0.01f)) { to = v->at = *at; XPLMSetAudioPosition(v->ch, &to, &still); }
        if (range != v->range) { v->range = range; XPLMSetAudioFadeDistance(v->ch, range, range * 4.0f); }
        if (v->calm < FBS_CALM) fbs_calm(v);
    }
    if (!(volume > 0.0f) || (v->fresh && v->loop)) volume = 0.0f;
    if (volume > 2.0f * FBS_GAIN_MAX) volume = 2.0f * FBS_GAIN_MAX;
    if (v->fresh) a380x_fmod_ramp(v->ch, 0);
    if (fabsf(volume - v->volume) > 0.001f * volume || (volume == 0.0f && v->volume != 0.0f)) { v->volume = volume; XPLMSetAudioVolume(v->ch, volume); }
    if (isfinite(pitch) && pitch > 0.0f && fabsf(pitch - v->pitch) > 0.0001f * pitch) { v->pitch = pitch; a380x_fmod_pitch(v->ch, pitch); }
    if (v->fresh) { v->fresh = 0; a380x_fmod_ramp(v->ch, 1); }
}
/* The cutoffs of a filtered voice from its layer's LPF / HPF curves and its place (changed only when they move by 1 %). */
static void fbs_filter_set(A380XFmodDsp *dsp, float *now, float hz)
{
    if (hz <= 0.0f ? *now == 0.0f : (*now > 0.0f && fabsf(hz - *now) <= 0.01f * hz)) return;
    a380x_fmod_filter_set(dsp, hz);
    *now = hz > 0.0f ? hz : 0.0f;
}
static void fbs_cutoffs(int l, float place_hz, float *low, float *high)
{
    float lpf, hpf;
    fs_layer_filter(&fbs.pack, l, &lpf, &hpf);
    *low = ea_both_hz(lpf >= 0.5f ? fs_wwise_cutoff_hz(lpf) : 0.0f, place_hz);
    *high = hpf >= 0.5f ? fs_wwise_cutoff_hz(100.0f - hpf) : 0.0f;
}
static int fbs_filter_update(FbsVoice *v, int l, float place_hz)
{
    float low, high;
    if (!v->fch || v->fch != v->ch) return 0;
    fbs_cutoffs(l, place_hz, &low, &high);
    fbs_filter_set(v->lp, &v->lp_hz, low);
    fbs_filter_set(v->hp, &v->hp_hz, high);
    return 1;
}
static int fbs_group(int l, int external) { return fbs.pack.layer[l].engine < 0 ? FBS_REST : external ? FBS_ENG_OUT : FBS_ENG_IN; }
/* Layers that get the lift: all that go by N1 alone; inside only the fan's, for the deep ones fill the limiter and not the ear. */
static int fbs_lifted(const FsLayer *l, int external) { return l->rev_src < 0 && l->n2_src < 0 && !l->growl && (external || l->way == EA_FRONT); }
/* What the listener's place does to an engine layer: dB on top of the pack's own gain, and the low-pass (0: open). */
static float fbs_place_db(int l, int external, float *cut_hz)
{
    const FsLayer *layer = &fbs.pack.layer[l];
    const EaEngine *e = &fbs.ea.e[layer->engine];
    const float rise = fbs_lifted(layer, external) ? fbs.rise[layer->engine] : 0.0f;
    *cut_hz = external ? e->cut_hz[layer->way] : 0.0f;
    if (external) return e->out_db[layer->way] + rise;
    if (!layer->ext) return e->room_db[layer->way] + e->speed_db * layer->tas_fade + rise;
    *cut_hz = FBS_BLEED_LPF_HZ * (1.0f + 2.0f * fbs.window);
    return e->out_db[layer->way] + e->speed_db * layer->tas_fade + e->idle_db * (1.0f - fbs.window) + FBS_WINDOW_DB * fbs.window + rise;
}
/* The reversed flow is as loud as it is fast: 45 dB for ten times the speed (NASA's cascade reversers, NTRS 19740009391: 4.5th to
 * 6th power). The pack gives half of that, and at 40 % N1 its reversers roared like take-off thrust. 70 %: about full reverse. */
static float fbs_reverse(float fan) { return powf(fbs_sane(fan / 70.0f, 1.0f), 2.25f) * ea_db(fbs.external ? FBS_REVERSE_OUT_DB : FBS_REVERSE_DB); }
/* The pack's own gain of a layer from here. An engine layer's distance is the place's business (fbs_place_db); the curves of
 * the others hold. */
static float fbs_layer_gain(int l, const FMOD_VECTOR *at, int external)
{
    const FsLayer *layer = &fbs.pack.layer[l];
    float gain;
    if (layer->engine >= 0 && fbs.engines_off) return 0.0f;
    gain = fs_layer_gain(&fbs.pack, l, external, layer->engine >= 0 || !at ? -1.0 : fbs_camera_distance(at));
    if (layer->rev_src >= 0) gain *= ea_smooth((float)fbs.pack.src[layer->rev_src].value / 100.0f) * fbs_reverse(fbs.fan[layer->engine]);   /* the roar grows with the doors */
    if (layer->n2_src >= 0) gain *= ea_smooth((float)fbs.pack.src[layer->n2_src].value / 12.0f);      /* and the starter with its speed */
    if (layer->engine >= 0 && !layer->ext) gain *= layer->growl ? ea_db(FBS_GROWL_DB) : fbs.clip[layer->clip].inside;
    if (layer->engine >= 0 && layer->way == EA_JET) gain *= ea_db(FBS_JET_DB);
    return gain > FBS_GAIN_MAX ? FBS_GAIN_MAX : gain;
}
static float fbs_layer_cents(int l)
{
    const FsLayer *layer = &fbs.pack.layer[l];
    float cents = fs_layer_cents(&fbs.pack, l);
    if (layer->n2_src >= 0) {   /* the recorded starter whine is that of N2 28 %: below it was one held note */
        float n2 = (float)fbs.pack.src[layer->n2_src].value;
        cents += 840.0f * log2f(n2 < 8.0f ? 8.0f / 28.4f : n2 < 28.4f ? n2 / 28.4f : 1.0f);
    }
    return cents;
}
/* From the pack's own gain (v->want so far) to the volume loop l should have here, still without the ceiling and X-Plane's
 * engine volume, and its low-pass. */
static void fbs_aim(FbsVoice *v, int l, const FMOD_VECTOR *at)
{
    const FsLayer *layer = &fbs.pack.layer[l];
    const float most = layer->wind ? 2.0f * FBS_GAIN_MAX : FBS_GAIN_MAX;   /* the pack's air noise is recorded 15 dB quieter than its engines */
    float want = v->want, power;
    v->cut_to = 0.0f;
    if (layer->engine >= 0) want *= ea_db(fbs_place_db(l, fbs.external, &v->cut_to)) * fbs.even[layer->engine];
    else if (fbs.external && at && layer->att_n > 0) want *= ea_far(fbs_camera_distance(at));
    want *= fbs.makeup[fbs_group(l, fbs.external)];
    if (want > most) want = most;
    if (layer->engine >= 0 && layer->ext && !fbs.external && !a380x_ff.ok) want *= 0.5f;   /* no filter to muffle it */
    v->want = isfinite(want) ? want : 0.0f;
    power = v->want * v->rms / v->pilot;
    if (layer->engine >= 0) fbs.heard += (double)power * power * (layer->ext && !fbs.external ? FBS_MUFFLED : 1.0f);
}
/* The engines' common gain, 0..1. power: of all engine voices, before it. */
static float fbs_ceiling(double power) { return ea_limit(power, fbs.external ? 0.0 : FBS_KNEE_IN, fbs.external ? FBS_TOP_OUT : FBS_TOP_IN); }
/* At most `most` loops: the quietest of the others stay away. One that plays has 3 dB of grace, or the last ones would flicker. */
static void fbs_trim(FbsVoice *const *list, int n, int most)
{
    int count[64] = {0}, i, k, sum = 0, wanted = 0;
    unsigned char step[FS_MAX_LAYER];
    for (i = 0; i < n; ++i) {
        float level = list[i]->want * list[i]->rms, db = level > 1e-6f ? -20.0f * log10f(level) - (list[i]->ch ? 3.0f : 0.0f) : 63.0f;
        step[i] = (unsigned char)(db < 0.0f ? 0.0f : db > 63.0f ? 63.0f : db);
        ++count[step[i]];
        wanted += level >= FBS_END;
    }
    if (wanted <= most) return;
    for (k = 0; k < 64 && sum + count[k] <= most; ++k) sum += count[k];
    for (i = 0; i < n; ++i) if (step[i] > k || (step[i] == k && ++sum > most)) list[i]->want = 0.0f;   /* step k has more than there is room for: its first ones */
}
/* The loudest loop that has to start (those X-Plane refused before come last); NULL: none, or enough for this frame. Fifty at once,
 * as after a change of view, would hold the picture up. */
static FbsVoice *fbs_next(FbsVoice *const *list, int n)
{
    FbsVoice *best = NULL;
    int i;
    if (fbs.starts >= FBS_STARTS_PER_FRAME || fbs.deaf > 0.0f) return NULL;
    for (i = 0; i < n; ++i) {
        FbsVoice *v = list[i];
        if (v->ch || v->want * v->rms < FBS_START || v->wait > fbs.clock) continue;
        if (!best || v->refused < best->refused || (v->refused == best->refused && v->want * v->rms > best->want * best->rms)) best = v;
    }
    return best;
}
/* One frame of a loop on its way to v->want. 0: it has faded away or never started. */
static int fbs_follow(FbsVoice *v)
{
    if (!v->ch) { if (v->fch) fbs_voice_stop(v); return 0; }   /* it ended by itself: its filters are free */
    if (!v->fresh) v->gain += (v->want - v->gain) * fbs.share;
    if (v->want * v->rms < FBS_END && v->gain * v->rms < FBS_END) { fbs_voice_stop(v); return 0; }
    ++fbs.playing;
    return 1;
}
/* The low-pass glides as well: between the muffled engine inside and the open one outside lie three octaves. */
static float fbs_glide(float now, float to)
{
    float hz;
    if (now < 0.0f || (now == 0.0f && !(to > 0.0f))) return to;
    if (!(now > 0.0f)) now = 20000.0f;
    hz = now * powf((to > 0.0f ? to : 20000.0f) / now, fbs.share);
    return hz < 19000.0f ? hz : 0.0f;
}
/* A loop's pitch follows its curves with the same lag (the spool speeds may come in steps); turn: the engine's own part and Doppler. */
static float fbs_pitch(FbsVoice *v, float cents, float turn)
{
    float pitch;
    v->cents = v->fresh ? cents : v->cents + (cents - v->cents) * fbs.share;
    pitch = powf(2.0f, v->cents / 1200.0f) * turn;
    return pitch < 0.0625f ? 0.0625f : pitch > 16.0f ? 16.0f : pitch;
}
static void fbs_loop(FbsVoice *v, int l, const FMOD_VECTOR *at)
{
    const FsLayer *layer = &fbs.pack.layer[l];
    fbs_send(v, at, layer->att_max > 1.0f ? layer->att_max : 1.0f, v->gain, fbs_pitch(v, fbs_layer_cents(l), layer->engine >= 0 ? fbs.ea.e[layer->engine].pitch : 1.0f));
    if (v->want > 0.0f) v->cut = fbs_glide(v->cut, v->cut_to);   /* what fades out keeps the sound it had */
    fbs.filters += fbs_filter_update(v, l, v->cut);
}
/* FlyByWire's recordings of the four engines differ by up to 7 dB at the same speed (engine 1 at idle): engines within a few
 * percent of N1 of each other are brought to their common level. Reversers are left out of it, and so are engines without a sound:
 * the first one to start would be held down by the three that stand still. */
static void fbs_even(void)
{
    int e, k;
    for (e = 0; e < EA_N; ++e) {
        double sum = 0.0, weight = 0.0, want = 1.0;
        for (k = 0; k < EA_N; ++k) {
            double d = (fbs.n1[k] - fbs.n1[e]) / 4.0, w = !(fbs.own_level[k] > 1e-9) ? 0.0 : isfinite(d) ? exp(-d * d) : k == e;
            sum += w * fbs.own_level[k];
            weight += w;
        }
        if (fbs.own_level[e] > 1e-9) want = sqrt(sum / weight / fbs.own_level[e]);
        fbs.even[e] = (float)(want < 0.4 ? 0.4 : want > 2.0 ? 2.0 : want);
    }
}
/* A one-time sound: volume, pitch and position from its curves; v NULL: only its gain (what decides whether it starts). */
static float fbs_apply(FbsVoice *v, int l, const float at_cg[3], int external)
{
    const FsLayer *layer = &fbs.pack.layer[l];
    FMOD_VECTOR pos;
    int placed = fbs_world(at_cg, &pos);
    float gain = fbs_layer_gain(l, placed ? &pos : NULL, external), cut;
    if (layer->engine >= 0) gain *= ea_db(fbs_place_db(l, external, &cut)) * fbs.engine_volume;
    if (v && v->ch) {
        float out = gain * fbs.makeup[fbs_group(l, external)];
        fbs_send(v, placed ? &pos : NULL, layer->att_max > 1.0f ? layer->att_max : 1.0f, out > FBS_GAIN_MAX ? FBS_GAIN_MAX : out,
                 powf(2.0f, fs_layer_cents(&fbs.pack, l) / 1200.0f));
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

/* Alerts that a380x_aurals.inc starts, with the pack's recording: by its own conditions the pack would ring for a caution
 * only when the light comes on, would not know the switches of the MFD's SURV page, and would say AUTO BRAKE OFF at the
 * end of every landing (FBW: above 33 kt only). */
static int fbs_is_alert(const char *event)
{
    static const char *const alerts[] = {"mastercaution", "traffic_traffic", "aural_too_low_gear", "aural_too_low_flaps",
                                         "autobrake_off"};
    size_t i;
    for (i = 0; i < sizeof(alerts) / sizeof(alerts[0]); ++i) if (!strcmp(alerts[i], event)) return 1;
    return 0;
}
static int fbs_on(void) { return fbs.loaded && !fbs.own && fbs.enabled; }   /* FlyByWire's pack plays */
/* inline: as below */
static inline int fbs_pack_there(void) { return fbs.loaded && !fbs.own; }
/* inline: a test may include this file without a380x_aurals.inc */
static inline int fbs_recording(const char *event, const void **data, uint32_t *bytes, int *channels, int *rate)
{
    int e, k;
    for (e = 0; fbs_on() && fbs_is_alert(event) && e < fbs.pack.nevent; ++e)
        for (k = 0; !strcmp(fbs.pack.event[e].name, event) && k < fbs.pack.event[e].nlayers; ++k) {
            const FbsClip *c = &fbs.clip[fbs.pack.layer[fbs.pack.event[e].first_layer + k].clip];
            if (!c->data) continue;
            *data = c->data; *bytes = c->bytes; *channels = c->channels; *rate = c->rate;
            return 1;
        }
    return 0;
}

static void fbs_fire(int e, const float at_cg[3], int external)
{
    const FsEvent *ev = &fbs.pack.event[e];
    int k;
    if (fbs_is_alert(ev->name)) return;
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
        if (fbs_play(v, FS_MAX_LAYER + slot, l, 0)) fbs_apply(v, l, at_cg, external);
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
        if (fbs.filled && fbs.pack.event[ctrl->event].fill) continue;
        if (ctrl->is_cmd) {
            if (fbs.ctrl_cmd[c]) continue;
            fbs.ctrl_cmd[c] = XPLMFindCommand(ctrl->name);
            if (fbs.ctrl_cmd[c]) XPLMRegisterCommandHandler(fbs.ctrl_cmd[c], fbs_command, 1, (void *)(intptr_t)c);
            else ++fbs.unresolved;
        } else if (!fbs.ctrl_ref[c]) {
            fbs.ctrl_ref[c] = XPLMFindDataRef(ctrl->name);
            if (!fbs.ctrl_ref[c]) ++fbs.unresolved;
            else fbs.ctrl_type[c] = (int)XPLMGetDataRefTypes(fbs.ctrl_ref[c]);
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
static void fbs_set_enabled(void *r, int v) { (void)r; fbs.enabled = v != 0; }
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
static void fbs_unload(int mine)   /* mine: the samples are ours again */
{
    int i;
    fbs_unbind_controls();
    fbs.own = fbs.filled = 0;
    for (i = 0; i < FS_MAX_CLIP; ++i) { if (mine) free(fbs.clip[i].file); memset(&fbs.clip[i], 0, sizeof(fbs.clip[i])); }
    fbs.loaded = fbs.engines_ok = 0;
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
    /* Sources of parts that register their datarefs after this player has started (wipers, sliding windows): there by the
     * time the aircraft is loaded. */
    for (i = 0; i < fbs.pack.nsrc; ++i)
        if (fbs.pack.src[i].kind == FS_SRC_DREF && !fbs.src_ref[i] && (fbs.src_ref[i] = XPLMFindDataRef(fbs.pack.src[i].ref)) != NULL)
            fbs.src_type[i] = (int)XPLMGetDataRefTypes(fbs.src_ref[i]);
    for (i = 0; i < fbs.pack.nsrc; ++i) fbs.pack.src[i].primed = 0;   /* a spool keeps its learned idle */
    for (i = 0; i < fbs.pack.ncond; ++i) fbs.pack.cond[i].primed = 0;
    for (i = 0; i < fbs.pack.nctrl; ++i) { fbs.pack.ctrl[i].primed = 0; fbs.ctrl_last_fire[i] = -10.0; }
    for (i = 0; i < FS_MAX_LAYER; ++i) fbs.voice[i].done = 0;
    fbs.npending = 0;
    fbs.since_load = 0.0;
    fbs.away = 0;
    for (i = 0; i < FBS_GROUPS; ++i) { fbs.makeup_db[i] = NAN; fbs.makeup[i] = 1.0f; fbs.level[i] = 0.0; }   /* the first frame takes the target directly */
    for (i = 0; i < EA_N; ++i) fbs.even[i] = 1.0f;
    memset(&fbs.ea, 0, sizeof(fbs.ea));
    memcpy(fbs.at, ea_captain_at, sizeof(fbs.at));   /* until a camera has a position */
    fbs.heard = fbs.other = 0.0;
    fbs.deaf = 0.0f;
    fbs.playing = fbs.played = 0;
    fbs.resting = 1;
    fbs.since_view = 1.0;
}
/* XPLM_MSG_AIRPORT_LOADED: X-Plane puts its switches where the new flight wants them. Learned silently, as after a load. */
static void fbs_new_flight(void)
{
    int i;
    for (i = 0; i < fbs.pack.nctrl; ++i) fbs.pack.ctrl[i].primed = 0;
    fbs.since_load = 0.0;
}
/* Has the pack all four engines, inside and outside, from idle to take-off? One clip less is not heard among
 * thirty. But a pack that lost many (half copied, a damaged disk) would leave an engine silent or thin at some thrust: then
 * the whole engine sound is our own (a380x_engine_sound.inc). Counts the share of the layers' power whose clips are there. */
static void fbs_set_speed(float n1)   /* every engine turns like this, for the pack's curves */
{
    const float n2 = n1 < 50.0f ? 63.7f + 18.3f * (n1 - 18.6f) / 31.4f : 82.0f + 14.0f * (n1 - 50.0f) / 33.8f;
    int i;
    for (i = 0; i < fbs.pack.nsrc; ++i) {
        FsSource *s = &fbs.pack.src[i];
        if (s->name[0] == 'N' && (s->name[1] == '1' || s->name[1] == '2') && s->name[2] == '_') s->value = s->name[1] == '1' ? n1 : n2;
    }
}
static void fbs_check_pack(void)
{
    static const float speed[3] = {18.6f, 50.0f, 83.8f};
    FsPack *p = &fbs.pack;
    int s, side, e, l;
    fbs.engines_ok = 1;
    for (s = 0; s < 3; ++s) {
        double all[2][EA_N] = {{0.0}}, there[2][EA_N] = {{0.0}};
        fbs_set_speed(speed[s]);
        for (l = 0; l < p->nlayer; ++l)
            for (side = 0; side < 2 && p->layer[l].engine >= 0 && p->clip[p->layer[l].clip].loop; ++side) {
                double g = fs_layer_gain(p, l, side, -1.0);
                all[side][p->layer[l].engine] += g * g;
                if (fbs.clip[p->layer[l].clip].data) there[side][p->layer[l].engine] += g * g;
            }
        for (side = 0; side < 2; ++side) for (e = 0; e < EA_N; ++e) if (!(there[side][e] > 0.7 * all[side][e])) fbs.engines_ok = 0;
    }
}
static float fbs_make_up_db(int group, float db) { return group == FBS_REST ? fs_makeup_db(db) : group == FBS_ENG_IN ? FBS_IN_MAKEUP(db) : FBS_OUT_MAKEUP(db); }
/* FlyByWire's recordings fade into one another along N1, and where one has gone before the next has come, the engines got quieter,
 * or no louder, with more thrust: over half of the levers' way at the pilots' seats, from idle to taxi thrust behind the aircraft.
 * So the pack is listened to at every fan speed from three places, with an ear's weighting, and what is missing to an even climb
 * from idle to take-off is what its layers are lifted by. */
static void fbs_learn_lift(void)
{
    static const float spot[FBS_SPOTS][3] = {{-0.55f, 1.90f, -28.00f}, {0.0f, -3.5f, -88.0f}, {0.0f, -3.5f, 60.0f}};
    typedef struct { double up, up_ear, all, ear, make_up; } Heard;   /* power of the layers to lift and of all, plain and as heard; the make-up */
    Heard heard[FBS_SPOTS][FBS_SPEEDS];
    const FsPack *p = &fbs.pack;
    float (*band)[ES_BANDS] = (float (*)[ES_BANDS])calloc((size_t)p->nclip + 1u, sizeof(*band));
    int t, s, l, i;
    memset(fbs.lift, 0, sizeof(fbs.lift));
    memset(fbs.rise, 0, sizeof(fbs.rise));
    memset(&fbs.ea, 0, sizeof(fbs.ea));
    memset(heard, 0, sizeof(heard));
    fbs.window = 0.0f;
    fbs.engines_off = 0;
    if (!fbs.engines_ok || !band) { free(band); return; }
    for (l = 0; l < p->nlayer; ++l) {
        const FbsClip *c = &fbs.clip[p->layer[l].clip];
        float *b = band[p->layer[l].clip];
        for (i = 0; i < ES_BANDS && !(b[i] > 0.0f); ++i) {}
        if (p->layer[l].engine >= 0 && p->clip[p->layer[l].clip].loop && i == ES_BANDS) es_bands(c->data, c->bytes, c->channels, c->rate, b);
    }
    for (s = 0; s < FBS_SPEEDS; ++s) {
        const float fan = 18.6f + 65.2f * (float)s / (float)(FBS_SPEEDS - 1), xp = ea_xp_n1(fan), n1[EA_N] = {xp, xp, xp, xp};
        fbs_set_speed(fan);
        for (t = 0; t < FBS_SPOTS; ++t) {
            const int out = t != FBS_INSIDE;
            Heard *h = &heard[t][s];
            double level = 0.0;
            ea_update(&fbs.ea, spot[t], out, n1, 0.0f, 0.0);
            for (l = 0; l < p->nlayer; ++l) {
                const FsLayer *layer = &p->layer[l];
                const FbsClip *c = &fbs.clip[layer->clip];
                float cut, low, high;
                double g, at, power, ear;
                if (layer->engine < 0 || !p->clip[layer->clip].loop || layer->growl || layer->n2_src >= 0 || layer->rev_src >= 0) continue;   /* silent now */
                g = fbs_layer_gain(l, NULL, out);
                at = g * ea_db(fbs_place_db(l, out, &cut));
                fbs_cutoffs(l, cut, &low, &high);
                ear = at * at * es_ear(band[layer->clip], powf(2.0f, fbs_layer_cents(l) / 1200.0f), low, high) * (layer->ext && !out ? FBS_MUFFLED_EAR : 1.0f);
                power = at * c->rms * at * c->rms * (layer->ext && !out ? FBS_MUFFLED : 1.0f);
                level += g * c->rms * g * c->rms;
                h->all += power;
                h->ear += ear;
                if (fbs_lifted(layer, out)) { h->up += power; h->up_ear += ear; }
            }
            h->make_up = ea_db(2.0f * fbs_make_up_db(out ? FBS_ENG_OUT : FBS_ENG_IN, level > 1e-12 ? (float)(10.0 * log10(level)) : -120.0f));
        }
    }
    for (t = 0; t < FBS_SPOTS; ++t) {
        double ends[2] = {0.0, 0.0};
        fbs.external = t != FBS_INSIDE;
        for (s = 0; s < 2 * FBS_SPEEDS; ++s) {   /* first both ends as they are, then what lies between */
            const int at = s % FBS_SPEEDS, end = at ? at == FBS_SPEEDS - 1 ? 1 : -1 : 0;
            const Heard *h = &heard[t][at];
            double db = 0.0;
            for (i = 0; i < 16; ++i) {
                const double more = pow(10.0, 0.1 * db) - 1.0, limit = fbs_ceiling((h->all + more * h->up) * h->make_up);
                const double now = 10.0 * log10((h->ear + more * h->up_ear) * h->make_up * limit * limit + 1e-20);
                if (s < FBS_SPEEDS) { if (end >= 0) ends[end] = now; break; }
                db += 0.7 * (ends[0] + (ends[1] - ends[0]) * at / (FBS_SPEEDS - 1) - now);
                db = db < -FBS_LIFT_DB ? -FBS_LIFT_DB : db > FBS_LIFT_DB ? FBS_LIFT_DB : db;
            }
            fbs.lift[t][at] = end >= 0 ? 0.0f : (float)db;
        }
    }
    fbs.external = 0;
    free(band);
}
static float fbs_lift_at(int spot, float fan)
{
    const float x = (float)(FBS_SPEEDS - 1) * fbs_sane((fan - 18.6f) / 65.2f, 1.0f), *t = fbs.lift[spot];
    const int k = x < (float)(FBS_SPEEDS - 2) ? (int)x : FBS_SPEEDS - 2;
    return t[k] + (t[k + 1] - t[k]) * (x - (float)k);
}
/* The set in sounds/<folder>: its list and its recordings. Returns how many of these are there; 0: this set does not play. */
static int fbs_load(const char *root, const char *folder)
{
    char path[1300], line[512];
    char *text;
    long length;
    int i, clips = 0;
    snprintf(path, sizeof(path), "%s/sounds/%s/events.txt", root, folder);
    text = (char *)fbs_read_file(path, 4000000, &length);
    if (!text) return 0;
    if (!fs_parse(&fbs.pack, text)) {
        snprintf(line, sizeof(line), "A380X FBW sounds: sound pack %s rejected: %s\n", folder, fbs.pack.error);
        XPLMDebugString(line);
        free(text);
        memset(&fbs.pack, 0, sizeof(fbs.pack));
        return 0;
    }
    free(text);
    for (i = 0; i < fbs.pack.nclip; ++i) {
        FbsClip *c = &fbs.clip[i];
        snprintf(path, sizeof(path), "%s/sounds/%s/%s", root, folder, fbs.pack.clip[i].file);
        c->file = fbs_read_file(path, 12000000, &length);
        if (c->file && fs_parse_wav(c->file, (size_t)length, &c->data, &c->bytes, &c->channels, &c->rate)) {
            float hz;
            if (fbs.pack.clip[i].loop) fs_close_loop(c->file + (c->data - c->file), &c->bytes, c->channels, c->rate);
            c->rms = fs_clip_rms(c->data, c->bytes, c->channels, c->rate, &hz);
            c->inside = ea_db(hz < 200.0f ? -FBS_SUB_DB * fbs_sane((200.0f - hz) / 100.0f, 1.0f) : -FBS_SAW_DB * fbs_sane((hz - 200.0f) / 80.0f, 1.0f));
            ++clips;
        } else { free(c->file); memset(c, 0, sizeof(*c)); }
    }
    return clips;
}
/* Which controls go by the same value (a guard: it leaves, it arrives, up and down). */
static void fbs_pair_controls(void)
{
    int c, k;
    for (c = 0; c < fbs.pack.nctrl; ++c) {
        const FsCtrl *a = &fbs.pack.ctrl[c];
        for (k = 0; k < c && (a->is_cmd || fbs.pack.ctrl[k].is_cmd || fbs.pack.ctrl[k].index != a->index || strcmp(fbs.pack.ctrl[k].name, a->name)); ++k) {}
        fbs.ctrl_like[c] = k;
    }
}
static void fbs_start(void)
{
    char root[1024], path[1300], line[512], left[80] = "";
    FILE *file;
    int i, clips, bleed;
    cockpit_sound_bind();
    if (!fbs.out[0]) {
        fbs.enabled = 1; fbs.int_volume = fbs.ext_volume = 0.0f; fbs.rng = 0x2380u;
        /* -50 = the wind slider's minimum (-6 dB): with the make-up gain the airflow drowned the flight deck. */
        fbs.wind_volume = -50.0f;
        fbs.settings = 0;
        for (i = 0; i < 3; ++i) fbs.saved_volume[i] = NAN;
    }
    fbs_register();
    fbs.n1_ref = XPLMFindDataRef(fbs_n1_name);
    fbs.tas_ref = XPLMFindDataRef("sim/flightmodel/position/true_airspeed");
    fbs.engine_volume_ref = XPLMFindDataRef("sim/operation/sound/engine_volume_ratio");
    fbs.speed_ref[0] = XPLMFindDataRef("sim/time/sim_speed_actual");
    fbs.speed_ref[1] = XPLMFindDataRef("sim/time/ground_speed_flt");
    fbs.engine_volume = fbs.ceiling = 1.0f;
    fbs.real = fbs.asked = 0;
    fbs.most = FBS_VOICES_UNKNOWN;
    fbs_reset_state();   /* without a pack too: our own engine is heard from the same place */
    if (fbs.loaded) return;
    if (!fbs_root(root, sizeof(root))) return;
    fbs.own = fbs.filled = 0;
    clips = fbs_load(root, "fbw");
    if (!clips) {
        clips = fbs_load(root, "own");
        fbs.own = clips > 0;
        fbs.filled = fbs.own;
        for (i = 0; i < 2 && fbs.filled; ++i) {   /* X-Plane plays the list only with its bank */
            snprintf(path, sizeof(path), "%s/../../fmod/%s", root, i ? "Master Bank.bank" : "A380X-XP12.snd");
            file = fopen(path, "rb");
            if (file) fclose(file); else fbs.filled = 0;
        }
    }
    if (!clips) {
        XPLMDebugString("A380X FBW sounds: no sound pack (sounds/fbw/events.txt) and no set of our own (sounds/own/events.txt): controls and systems are "
                        "silent; the engines have another sound, see the next line\n");
        return;
    }
    bleed = fs_set_engine_layers(&fbs.pack, FBS_BLEED);
    for (i = 0; i < fbs.pack.nsrc; ++i) {
        const FsSource *s = &fbs.pack.src[i];
        fbs.src_ref[i] = s->kind == FS_SRC_DREF ? XPLMFindDataRef(s->ref) : NULL;
        fbs.src_type[i] = fbs.src_ref[i] ? (int)XPLMGetDataRefTypes(fbs.src_ref[i]) : 0;
        fbs.src_fan[i] = s->kind == FS_SRC_DREF && !strcmp(s->ref, fbs_n1_name) && s->index >= 0 && s->index < EA_N;
    }
    fbs.loaded = 1;
    fbs_pair_controls();
    fbs_check_pack();
    fbs_learn_lift();
    i = fs_find_src(&fbs.pack, "SND_INT_WIND");
    if (i >= 0) fbs.pack.src[i].p[0] = -50.0;   /* our own middle for the air noise, see above */
    fbs_bind_controls();
    fbs_reset_state();
    if (fbs.own) {
        for (i = 0, bleed = 0; i < fbs.pack.nctrl; ++i) bleed += fbs.pack.event[fbs.pack.ctrl[i].event].fill;
        if (fbs.filled) snprintf(left, sizeof(left), ", %d of them left to X-Plane's A330 list", bleed);
        snprintf(line, sizeof(line), "A380X sounds: our own computed set plays, FlyByWire's pack is not in this aircraft: %d events, %d/%d clips, "
                 "%d controls (%d not found yet%s); FMOD's Doppler %s\n", fbs.pack.nevent, clips, fbs.pack.nclip, fbs.pack.nctrl, fbs.unresolved, left,
                 a380x_fmod_doppler_fn() ? "off" : "cannot be switched off, the sounds play without a place");
        XPLMDebugString(line);
        return;
    }
    snprintf(line, sizeof(line), "A380X FBW sounds: %d events, %d layers, %d/%d clips%s, %d controls (%d not found yet); "
             "FMOD's Doppler %s, make-up gain up to "
             "+%.0f dB, %d exterior engine layers heard in the cockpit, engine volume %s\n", fbs.pack.nevent,
             fbs.pack.nlayer, clips, fbs.pack.nclip, fbs.engines_ok ? "" : " (too few for the engines)", fbs.pack.nctrl, fbs.unresolved,
             a380x_fmod_doppler_fn() ? "off" : "cannot be switched off, the sounds play without a place", (double)FS_MAKEUP_MAX_DB, bleed,
             fbs.engine_volume_ref ? "from X-Plane's engine slider" : "fixed (engine_volume_ratio not found)");
    XPLMDebugString(line);
}
static void fbs_stop(void)
{
    int mine;
    fbs_stop_all();
    mine = fbs_let_go();
    engsnd_stop(mine);
    fbs_unload(mine);
    fbs_unregister();
}

/* ---- frame ---------------------------------------------------------------------------------------- */
/* A box around the hull, in the aircraft's axes. */
static int fbs_aboard(const float at[3]) { return fabsf(at[0]) < 5.0f && at[1] > -7.0f && at[1] < 10.0f && at[2] > -45.0f && at[2] < 50.0f; }
/* How fast the camera moves over the ground, m/s: the fastest of the last three pictures, for one may come without a new place.
 * After another view (or a jump: X-Plane's new origin), a pause, or when a camera that rode along stops, the engines' own speed
 * is measured anew and taken at once. Followed slowly, it let the pitch slide by a third of an octave a second after the change. */
static void fbs_eye(double dt)
{
    double x = fbs_pose.vx - fbs.eye[0], y = fbs_pose.vy - fbs.eye[1], z = fbs_pose.vz - fbs.eye[2], way = sqrt(x * x + y * y + z * z);
    int e, anew = -1;
    if (fbs.resting || fbs.since_view == 0.0 || !(way <= 400.0 * dt * fbs.ea.hurry + 1.0)) fbs.ea.eye_speed = fbs.moved[0] = fbs.moved[1] = 0.0, anew = 0;
    else if (dt > 0.0) {
        const double was = fbs.ea.eye_speed, now = way / dt;
        fbs.ea.eye_speed = fmax(now, fmax(fbs.moved[0], fbs.moved[1]));
        fbs.moved[1] = fbs.moved[0];
        fbs.moved[0] = now;
        if (was > 20.0 && fbs.ea.eye_speed < 5.0) anew = 1;
    }
    for (e = 0; e < EA_N && anew >= 0; ++e) fbs.ea.e[e].tracked = anew;
    fbs.eye[0] = fbs_pose.vx; fbs.eye[1] = fbs_pose.vy; fbs.eye[2] = fbs_pose.vz;
    fbs.resting = 0;
}
/* Where the listener is and what that does to the engines. */
static void fbs_listen(double dt)
{
    int external = cockpit_sound_value(CS_VIEW_EXTERNAL) != 0.0, i;
    float open = 0.0f, r = fbs.engine_volume_ref ? XPLMGetDataf(fbs.engine_volume_ref) : 1.0f, at[3];
    fbs_pose_update();
    fbs_listener(at);
    /* A free camera that has left the hull hears the aircraft from outside, whatever X-Plane calls the view. It counts from the
     * fourth picture on: when X-Plane moves its origin, aircraft and camera may not belong together for one. Without a place
     * (a value missing) the listener stays where he was. */
    fbs.away = external || !fbs_pose.ok || fbs_aboard(at) ? 0 : fbs.away < 4 ? fbs.away + 1 : 4;
    if (fbs_pose.ok && (!fbs.away || fbs.away > 3)) memcpy(fbs.at, at, sizeof(at));
    if (fbs.away > 3) external = 1;
    fbs.since_view = external != fbs.external ? 0.0 : fbs.since_view + dt;
    fbs.external = external;
    fbs.share = (float)(1.0 - exp(-dt / (fbs.since_view < 0.3 ? FBS_VIEW_S : FBS_SWELL_S)));
    fbs.played = fbs.playing;
    fbs.starts = fbs.playing = 0;
    if (fbs.deaf > 0.0f) fbs.deaf -= (float)dt;
    fbs.engine_volume = isfinite(r) ? fbs_sane(r, 1.0f) : 1.0f;
    if (!fbs.asked) {   /* our own readings: in the first frame every part has started */
        fbs.asked = 1;
        fbs.fan_ref = XPLMFindDataRef("a380x/xp12/engine/n1_percent");
        fbs.window_ref[0] = XPLMFindDataRef("a380x/xp12/cockpit/captain_sliding_window");
        fbs.window_ref[1] = XPLMFindDataRef("a380x/xp12/cockpit/first_officer_sliding_window");
    }
    for (i = 0; i < 2; ++i) {
        float way = fbs.window_ref[i] ? XPLMGetDataf(fbs.window_ref[i]) : 0.0f;
        if (way > open) open = way;
    }
    fbs.window += ((open > 1.0f ? 1.0f : open) - fbs.window) * (float)(1.0 - exp(-dt / 0.5));
    for (i = 0; i < EA_N; ++i) fbs.n1[i] = fbs.fan[i] = NAN;
    if (fbs.n1_ref) XPLMGetDatavf(fbs.n1_ref, fbs.n1, 0, EA_N);
    if (fbs.fan_ref && XPLMGetDatavf(fbs.fan_ref, fbs.fan, 0, EA_N) != EA_N) for (i = 0; i < EA_N; ++i) fbs.fan[i] = NAN;   /* it has no value now */
    for (i = 0; i < EA_N; ++i) {
        fbs.n1[i] = fbs_sane(fbs.n1[i], 120.0f);
        fbs.fan[i] = isfinite(fbs.fan[i]) ? fbs_sane(fbs.fan[i], 110.0f) : ea_a380_n1(fbs.n1[i]);
    }
    fbs.tas = fbs.tas_ref ? fbs_sane(XPLMGetDataf(fbs.tas_ref) * 1.94384f, 700.0f) : 0.0f;
    if (!isfinite(fbs.tas)) fbs.tas = 0.0f;
    fbs.ea.hurry = 1.0;
    for (i = 0; i < 2; ++i) {   /* time and ground speed run faster, sound does not */
        float fast = fbs.speed_ref[i] ? XPLMGetDataf(fbs.speed_ref[i]) : 1.0f;
        if (fast > 0.05f && fast < 100.0f) fbs.ea.hurry *= fast;
    }
    fbs_eye(dt);
    ea_update(&fbs.ea, fbs.at, external, fbs.n1, fbs.tas, dt);
    for (i = 0; i < EA_N; ++i) {
        const float behind = external ? ea_smooth((fbs.ea.e[i].deg - 60.0f) / 60.0f) : 0.0f, ahead = fbs_lift_at(external ? FBS_AHEAD : FBS_INSIDE, fbs.fan[i]);
        fbs.rise[i] = ahead + (fbs_lift_at(FBS_BEHIND, fbs.fan[i]) - ahead) * behind;
    }
}
/* The levels of the groups in this frame decide their make-up: smoothly, but directly after a change of view. */
static void fbs_make_up(double dt)
{
    int i;
    if (fbs.own) return;   /* 1, as fbs_reset_state left it */
    for (i = 0; i < FBS_GROUPS; ++i) {
        float db = fbs.level[i] > 1e-12 ? (float)(10.0 * log10(fbs.level[i])) : -120.0f;
        if (fbs.since_view == 0.0) fbs.makeup_db[i] = NAN;   /* what it was when we last listened from here no longer holds */
        if (i != FBS_REST && !(db > -90.0f)) continue;       /* the engines are silent or heard from the other side */
        fbs.makeup_db[i] = fs_makeup_step(fbs.makeup_db[i], fbs_make_up_db(i, db), dt);
        fbs.makeup[i] = ea_db(fbs.makeup_db[i]);
    }
}
/* Paused or off: everything glides to silence and stops. */
static void fbs_rest(void)
{
    fbs_all(fbs_voice_end);
    fbs.npending = 0;
    fbs.voices = fbs.filters = 0;
    fbs.resting = 1;
}
static void fbs_update(float dt)
{
    static double raw[FS_MAX_SRC], now[FS_MAX_CTRL];
    static const float zero[3] = {0.0f, 0.0f, 0.0f};
    FbsVoice *list[FS_MAX_LAYER], *v;
    FMOD_VECTOR pos[FS_MAX_EVENT];
    int placed[FS_MAX_EVENT];
    FsActions act;
    int i, k, l, n = 0, external, shots = 0, voices = 0, replay, allowed;
    if (!(dt > 0.0f) || dt > 1.0f) dt = dt > 1.0f ? 1.0f : 0.0f;
    fbs.clock += dt;
    if (!fbs.loaded) return;
    fbs_settings();
    fbs.since_load += dt;
    if (fbs.unresolved && fbs.clock >= fbs.retry_at && fbs.clock < 120.0) { fbs.retry_at = fbs.clock + 2.0; fbs_bind_controls(); }
    if (!fbs.enabled || !plugin_enabled || cockpit_sound_value(CS_PAUSED) != 0.0) { fbs_rest(); return; }
    replay = cockpit_sound_value(CS_REPLAY) != 0.0;
    allowed = !replay && fbs.since_load > 3.0;
    fbs_listen(dt);
    external = fbs.external;
    for (i = 0; i < FBS_GROUPS; ++i) fbs.level[i] = 0.0;
    for (i = 0; i < EA_N; ++i) fbs.own_level[i] = 0.0;

    fbs.lvars = 0;
    for (i = 0; i < fbs.pack.nsrc; ++i) {
        FsSource *s = &fbs.pack.src[i];
        if (s->kind == FS_SRC_SETTING)
            s->value = !strcmp(s->ref, "exterior_volume") ? fbs.ext_volume
                     : !strcmp(s->ref, "interior_wind_volume") ? fbs.wind_volume : fbs.int_volume;
        raw[i] = fbs.src_fan[i] ? (double)fbs.fan[s->index]
               : s->kind == FS_SRC_DREF ? fbs_read(fbs.src_ref[i], fbs.src_type[i], s->index)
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
    /* while events: what the pack's curves give every layer now, and the level that makes */
    fbs.filters = 0;
    for (i = 0; i < fbs.pack.nevent; ++i) {
        const FsEvent *ev = &fbs.pack.event[i];
        const float *at = ev->has_emit ? ev->emit : zero;
        if (ev->kind != FS_EV_WHILE) continue;
        placed[i] = fbs_world(at, &pos[i]);
        for (l = ev->first_layer; l < ev->first_layer + ev->nlayers; ++l) {
            const FsLayer *layer = &fbs.pack.layer[l];
            const int on = ev->active && fbs_selected(i, l) && fbs.clip[layer->clip].data;
            const float gain = on ? fbs_layer_gain(l, placed[i] ? &pos[i] : NULL, external) : 0.0f;
            double power;
            v = &fbs.voice[l];
            v->pilot = gain > 0.0f ? fs_layer_pilot(&fbs.pack, l, external) : 1.0f;
            v->rms = fbs.clip[layer->clip].rms;
            power = (double)(gain * v->rms / v->pilot);
            if (!fbs.pack.clip[layer->clip].loop) {
                if (v->ch) { fbs_apply(v, l, at, external); ++voices; }
                else if (on && !v->done) {
                    v->done = 1;
                    if (!allowed || gain < FBS_AUDIBLE * 2.0f) continue;   /* a start transient at load is not heard */
                    if (fbs_play(v, (unsigned)l, l, 0)) { fbs_apply(v, l, at, external); ++voices; }
                } else continue;
                if (v->ch) fbs.level[fbs_group(l, external)] += power * power;
                continue;
            }
            v->want = gain;
            if (gain > 0.0f || v->ch || v->fch) list[n++] = v;
            fbs.level[fbs_group(l, external)] += power * power;
            if (layer->engine >= 0 && layer->rev_src < 0) fbs.own_level[layer->engine] += power * power;
        }
    }
    fbs_even();
    fbs_make_up(dt);
    /* where each loop goes, the engines under their ceiling together with our own part of them (a380x_engine_sound.inc) */
    fbs.heard = 0.0;
    for (i = 0; i < n; ++i) if (list[i]->want > 0.0f) { l = (int)(list[i] - fbs.voice); fbs_aim(list[i], l, placed[fbs.pack.layer[l].event] ? &pos[fbs.pack.layer[l].event] : NULL); }
    if (!fbs.engines_off) fbs.ceiling = fbs_ceiling(fbs.heard + fbs.other);
    for (i = 0; i < n; ++i) if (fbs.pack.layer[list[i] - fbs.voice].engine >= 0) list[i]->want *= fbs.ceiling * fbs.engine_volume;
    fbs_trim(list, n, fbs.engines_off ? fbs.most / 2 : fbs.most - (external ? EA_N : 1));   /* the rest is for our own: whole engines, four jets, the air */
    while ((v = fbs_next(list, n)) != NULL && fbs_play(v, (unsigned)(v - fbs.voice), (int)(v - fbs.voice), 1)) {}
    for (i = 0; i < n; ++i) {
        if (!fbs_follow(list[i])) continue;
        l = (int)(list[i] - fbs.voice);
        fbs_loop(list[i], l, placed[fbs.pack.layer[l].event] ? &pos[fbs.pack.layer[l].event] : NULL);
        ++voices;
    }
    fbs.voices = voices;
    for (i = 0; i < FBS_ONESHOTS; ++i) if (fbs.shot[i].ch && fbs.shot[i].calm < FBS_CALM && fbs.shot[i].range >= 0.0f) fbs_calm(&fbs.shot[i]);

    if (!allowed) { fbs.npending = 0; return; }
    for (i = 0; i < act.nfire && shots < FBS_SHOTS_PER_FRAME; ++i) {
        const FsEvent *ev = &fbs.pack.event[act.fire[i]];
        fbs_fire(act.fire[i], ev->has_emit ? ev->emit : zero, external);
        ++shots;
    }
    /* dataref switches */
    for (i = 0; i < fbs.pack.nctrl; ++i) {
        FsCtrl *c = &fbs.pack.ctrl[i];
        if (c->is_cmd || !fbs.ctrl_ref[i]) continue;
        now[i] = fbs.ctrl_like[i] < i && fbs.ctrl_ref[fbs.ctrl_like[i]] ? now[fbs.ctrl_like[i]] : fbs_read(fbs.ctrl_ref[i], fbs.ctrl_type[i], c->index);
        if (fs_ctrl_changed(c, now[i])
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
