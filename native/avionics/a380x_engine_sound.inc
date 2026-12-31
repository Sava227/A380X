/* SPDX-License-Identifier: GPL-3.0-or-later
 * Which engine sound plays, and the plugin's own one (a380x_engine_synth.h): the X-Plane side.
 *
 * Sources (a380x/xp12/sound/engine_source_now, read-only), never two at once and never none:
 *   0 X-Plane's own engine sounds. They cannot be switched off from here without the pilot's volume, so where they play, nothing
 *     else does: without a sound list (fmod/) and without the silent files of tools/silence_xplane_engine_sounds.py, or with a
 *     sound list that has engines, as those of Laminar's aircraft do
 *   1 FlyByWire's pack (a380x_fbw_sound.inc) with what it lacks: our own jet behind the engines and air noise that goes on with speed
 *   2 our own computed engine: without the pack, or when the pack lost too many of its recordings (fbs_check_pack)
 * a380x/xp12/sound/engine_source (rw) chooses 1 or 2, 0 = the first that is there. a380x/xp12/sound/engine_voices (ro) is the
 * number of own channels. The place of the listener comes from a380x_fbw_sound.inc (fbs_listen), and so do the volumes, the
 * ceiling, the limit of loops and the way a loop starts, follows and ends: the flyPad's sliders and X-Plane's engine volume mean
 * the same for both, and fbs_stop_all, fbs_reset_state and fbs_stop stop both. docs/ENGINE_SOUND.md.
 * Unity-build include of a380x_avionics.c, after a380x_fbw_sound.inc.
 */
#ifndef A380X_ENGINE_SOUND_INC
#define A380X_ENGINE_SOUND_INC
#include "a380x_engine_synth.h"

enum { ENGSND_XPLANE, ENGSND_PACK, ENGSND_OWN };
enum { ENGSND_LOOPS = ES_LAYERS + EA_N, ENGSND_BUZZ2 = ES_LAYERS + 1 };   /* the layers, the air, and a buzz-saw for each other engine */
enum { ENGSND_AIR = EA_N * ES_LAYERS, ENGSND_VOICES };                    /* voice: engine by engine, the air last */
#define ENGSND_WALL_DB (-1.0f)                   /* our outside layers heard inside, on a bus that is muffled there: as loud as the pack's engines ... */
#define ENGSND_WINDOW_DB 3.0f                    /* ... and with a cockpit window open, which lets the treble in as well */
#define ENGSND_CABIN_DB 6.0f                     /* our engine in the cabin, on top of what its place gives: beside and behind the engines it is no
                                                  * quieter than at the pilots' seats far ahead of them */

static struct {
    int chosen, source;
    int legacy;                                  /* X-Plane plays its own engine sounds */
    EsLoop loop[ENGSND_LOOPS];
    FbsVoice voice[ENGSND_VOICES];
    float cents[ENGSND_VOICES];                  /* what each engine layer's pitch goes to */
    float n1[EA_N], n2[EA_N], reverse[EA_N];
    int burning[EA_N], starter[EA_N], voices;
    XPLMDataRef n1_ref, n2_ref, reverse_ref, burning_ref, starter_ref, ias_ref, out[3];
} engsnd;

static void engsnd_done(void *refcon, FMOD_RESULT status)
{
    uintptr_t r = (uintptr_t)refcon;
    fbs_ended(&engsnd.voice[(r & 63u) < ENGSND_VOICES ? r & 63u : ENGSND_AIR], (unsigned)(r >> 6), status);
}
static void engsnd_all(void (*stop)(FbsVoice *v))
{
    int i;
    for (i = 0; i < ENGSND_VOICES; ++i) stop(&engsnd.voice[i]);
    engsnd.voices = 0;
    fbs.other = 0.0;
}
static void engsnd_silence(void) { engsnd_all(fbs_voice_free); }
/* XPLM_MSG_FMOD_BANK_UNLOADING: X-Plane takes its sound system down. */
static void engsnd_sound_gone(void) { fbs_stop_all(); fbs.deaf = FBS_DEAF_S; }
static const EsLoop *engsnd_loop(int i)
{
    int e = i / ES_LAYERS, k = i % ES_LAYERS;
    return &engsnd.loop[i == ENGSND_AIR ? ES_AIR : k == ES_BUZZ && e ? ENGSND_BUZZ2 + e - 1 : k];
}
static int engsnd_play(FbsVoice *v)
{
    const int i = (int)(v - engsnd.voice), k = i == ENGSND_AIR ? ES_AIR : i % ES_LAYERS;
    const EsLoop *l = engsnd_loop(i);
    fbs_voice_stop(v);
    v->loop = 1;
    fbs_sound(v, l->pcm, l->frames * 2u * (uint32_t)l->channels, l->rate, l->channels, k >= ES_RUMBLE ? xplm_AudioInterior : xplm_AudioExteriorAircraft,
              engsnd_done, ((uintptr_t)v->gen << 6) | (uintptr_t)i);
    if (!fbs_opened(v, l->frames)) return 0;
    v->wide = l->channels == 2 && k != ES_AIR ? 90.0f : 0.0f;   /* the jet is as wide as it is near */
    if (!v->lp) v->lp = a380x_fmod_filter_new(v->ch, 0);
    if (v->lp && a380x_fmod_filter_attach(v->ch, v->lp)) { v->fch = v->ch; v->lp_hz = -1.0f; }
    return 1;
}
/* The flyPad's sliders, on FlyByWire's own scale. */
static float engsnd_slider(void)
{
    float v = fbs.external ? fbs.ext_volume : fbs.int_volume, low = fbs.external ? 0.748811f : 0.498813f, high = fbs.external ? 0.369043f : 0.498813f;
    return 1.0f + (v < 0.0f ? low : high) * v / 50.0f;
}
/* Turbulence lets nothing stand still, and tones least: a slow random part of each sound's level, dB (it never comes round, a loop does). */
static float engsnd_sway(int i, float most) { return most * (0.7f * ea_noise(100 + i, fbs.ea.clock / 2.9) + 0.3f * ea_noise(200 + i, fbs.ea.clock / 0.9)); }
static float engsnd_cabin(void) { return ea_smooth((fbs.at[2] + 26.0f) / 12.0f); }   /* 0 at the pilots' seats, 1 from the first doors on */
/* The air past the fuselage, all around the listener (no place in 3D), with the pack too: its recording is one of the pilots' seats
 * and grows no louder from 230 knots on, while the pressure of the airflow does. The cabin wall leaves less of the treble; ours fits
 * the engines that play: the pack has air of its own in the cockpit and its engines are louder in the cabin. */
static void engsnd_air(void)
{
    FbsVoice *v = &engsnd.voice[ENGSND_AIR];
    float ias = engsnd.ias_ref ? fbs_sane(XPLMGetDataf(engsnd.ias_ref), 500.0f) : 0.0f, back = engsnd_cabin();
    float slider = (1.0f + 0.498813f * fbs.wind_volume / 50.0f) / (1.0f - 0.498813f);   /* FlyByWire's curve; its lowest is our middle */
    v->rms = engsnd.loop[ES_AIR].rms;
    v->want = 0.0f;
    v->cut_to = back > 0.0f ? 9000.0f - 7500.0f * back : 0.0f;
    if (!fbs.external && isfinite(ias) && v->rms > 0.0f) v->want = ea_db(es_air_db(ias, fbs.tas) + engsnd_sway(ENGSND_AIR, 1.2f) - (engsnd.source == ENGSND_PACK ? -3.5f : -1.0f) * back) / v->rms * slider;
}
/* What our engines' layers should sound like from here, before the ceiling and the volumes. only_jet: the rest is the pack's.
 * Returns their power. */
static double engsnd_aim(int only_jet)
{
    const float cabin = fbs.external ? 0.0f : ENGSND_CABIN_DB * engsnd_cabin();
    double power = 0.0;
    int e, k;
    for (e = 0; e < EA_N; ++e) {
        const EaEngine *g = &fbs.ea.e[e];
        EsEngine now = {engsnd.n1[e], engsnd.n2[e], engsnd.burning[e] ? 1.0f : 0.0f, 0.0f, engsnd.reverse[e], fbs.fan[e]};
        EsMix mix;
        if (engsnd.starter[e]) now.starter = ea_smooth((52.0f - now.n2) / 12.0f);
        es_mix(&now, &mix);
        for (k = 0; k < ES_LAYERS; ++k) {
            FbsVoice *v = &engsnd.voice[e * ES_LAYERS + k];
            const int way = es_way[k];
            float db = mix.db[k] + cabin + engsnd_sway(e * ES_LAYERS + k, k <= ES_WHINE ? 1.8f : 0.8f);
            v->rms = engsnd_loop(e * ES_LAYERS + k)->rms;
            engsnd.cents[e * ES_LAYERS + k] = 1200.0f * log2f(mix.pitch[k]);
            v->cut_to = fbs.external ? g->cut_hz[way] : 0.0f;
            if (fbs.external) db += g->out_db[way];
            else if (k == ES_RUMBLE) db += g->room_db[way] + g->speed_db;
            else {
                db += ENGSND_WALL_DB + (ENGSND_WINDOW_DB - ENGSND_WALL_DB) * fbs.window + g->out_db[way] + g->speed_db + 0.5f * g->idle_db * (1.0f - fbs.window);
                v->cut_to = FBS_BLEED_LPF_HZ * (1.0f + 2.0f * fbs.window);
            }
            if ((k == ES_RUMBLE && fbs.external) || (only_jet && (k != ES_JET || !fbs.external))) db = ES_SILENT;
            v->want = db > -70.0f && db < 40.0f && v->rms > 0.0f ? ea_db(db) / v->rms : 0.0f;   /* a value that is no number is silent */
            power += (double)(v->want * v->rms) * (v->want * v->rms) * (k < ES_RUMBLE && !fbs.external ? FBS_MUFFLED : 1.0f);
        }
    }
    return power;
}
static void engsnd_own(int only_jet)
{
    FbsVoice *list[ENGSND_VOICES], *v;
    FMOD_VECTOR at;
    float slider = engsnd_slider() * fbs.engine_volume;
    int i;
    fbs.other = engsnd_aim(only_jet);
    if (!only_jet) fbs.ceiling = fbs_ceiling(fbs.other);   /* else the pack's player did it, for both */
    engsnd_air();
    for (i = 0; i < ENGSND_VOICES; ++i) {
        list[i] = &engsnd.voice[i];
        if (i != ENGSND_AIR) list[i]->want *= fbs.ceiling * slider;
    }
    fbs_trim(list, ENGSND_VOICES, fbs.most - (fbs.loaded ? fbs.voices : 0) > EA_N ? fbs.most - (fbs.loaded ? fbs.voices : 0) : EA_N);
    while ((v = fbs_next(list, ENGSND_VOICES)) != NULL && engsnd_play(v)) {}
    engsnd.voices = 0;
    for (i = 0; i < ENGSND_VOICES; ++i) {
        const int e = i / ES_LAYERS, jet = i != ENGSND_AIR && es_way[i % ES_LAYERS] == EA_JET;
        v = list[i];
        if (!fbs_follow(v)) continue;
        ++engsnd.voices;
        if (i == ENGSND_AIR) fbs_send(v, NULL, 1.0f, v->gain, 1.0f + 0.015f * ea_noise(99, fbs.ea.clock / 4.3));
        else {
            float spot[3] = {ea_engine_at[e][0], ea_engine_at[e][1], ea_engine_at[e][2] + (jet ? EA_JET_AFT : 0.0f)};
            fbs_send(v, fbs_world(spot, &at) ? &at : NULL, 12000.0f, v->gain, fbs_pitch(v, engsnd.cents[i], fbs.ea.e[e].pitch));
        }
        if (v->want > 0.0f) v->cut = fbs_glide(v->cut, v->cut_to);
        if (v->fch && v->fch == v->ch) fbs_filter_set(v->lp, &v->lp_hz, v->cut);
    }
}

static int engsnd_choose(void)
{
    if (engsnd.legacy) return ENGSND_XPLANE;
    if (!fbs.loaded || !fbs.engines_ok) return ENGSND_OWN;
    return engsnd.chosen == ENGSND_OWN ? ENGSND_OWN : ENGSND_PACK;
}
static void engsnd_update(float dt)
{
    int e;
    dt = !(dt > 0.0f) ? 0.0f : dt > 1.0f ? 1.0f : dt;
    for (e = 0; e < EA_N; ++e) engsnd.n1[e] = engsnd.n2[e] = engsnd.reverse[e] = 0.0f, engsnd.burning[e] = engsnd.starter[e] = 0;
    if (engsnd.n1_ref) XPLMGetDatavf(engsnd.n1_ref, engsnd.n1, 0, EA_N);
    if (engsnd.n2_ref) XPLMGetDatavf(engsnd.n2_ref, engsnd.n2, 0, EA_N);
    if (engsnd.reverse_ref) XPLMGetDatavf(engsnd.reverse_ref, engsnd.reverse, 0, EA_N);
    if (engsnd.burning_ref) XPLMGetDatavi(engsnd.burning_ref, engsnd.burning, 0, EA_N);
    else for (e = 0; e < EA_N; ++e) engsnd.burning[e] = engsnd.n1[e] > 15.0f;
    if (engsnd.starter_ref) XPLMGetDatavi(engsnd.starter_ref, engsnd.starter, 0, EA_N);
    for (e = 0; e < EA_N; ++e) { engsnd.n1[e] = fbs_sane(engsnd.n1[e], 120.0f); engsnd.n2[e] = fbs_sane(engsnd.n2[e], 120.0f); engsnd.reverse[e] = fbs_sane(engsnd.reverse[e], 1.0f); }
    engsnd.source = engsnd_choose();
    fbs.engines_off = engsnd.source != ENGSND_PACK;
    if (engsnd.source == ENGSND_XPLANE || !fbs.enabled || !plugin_enabled || cockpit_sound_value(CS_PAUSED) != 0.0) {
        engsnd_all(fbs_voice_end);
        fbs.resting = 1;
        return;
    }
    if (!fbs.loaded) { fbs_settings(); fbs_listen(dt); }
    engsnd_own(engsnd.source == ENGSND_PACK);
}

/* ---- start and stop --------------------------------------------------------------------------------- */
static int engsnd_get(void *r) { return *(int *)r; }
static void engsnd_set(void *r, int v) { (void)r; if (v >= 0 && v <= ENGSND_OWN) engsnd.chosen = v; }
/* Does this sound list play engines? Its events name the datarefs that move them; every engine of Laminar's goes by one of these. */
static int engsnd_list_has_engines(const char *text) { return strstr(text, "engines/N1_percent") || strstr(text, "engines/N2_percent"); }
static void engsnd_start(void)
{
    static const char *const say[3] = {"X-Plane's own", "FlyByWire's pack, with our own jet behind the engines", "our own computed engines"};
    char root[1024], path[1300], line[256];
    const char *why = "";
    char *text;
    long length = 0;
    int i;
    if (!engsnd.out[0]) {
        memset(&engsnd, 0, sizeof(engsnd));
        engsnd.out[0] = XPLMRegisterDataAccessor("a380x/xp12/sound/engine_source", xplmType_Int, 1, engsnd_get, engsnd_set, NULL, NULL, NULL, NULL,
            NULL, NULL, NULL, NULL, NULL, NULL, &engsnd.chosen, NULL);
        engsnd.out[1] = XPLMRegisterDataAccessor("a380x/xp12/sound/engine_source_now", xplmType_Int, 0, engsnd_get, NULL, NULL, NULL, NULL, NULL,
            NULL, NULL, NULL, NULL, NULL, NULL, &engsnd.source, NULL);
        engsnd.out[2] = XPLMRegisterDataAccessor("a380x/xp12/sound/engine_voices", xplmType_Int, 0, engsnd_get, NULL, NULL, NULL, NULL, NULL,
            NULL, NULL, NULL, NULL, NULL, NULL, &engsnd.voices, NULL);
    }
    engsnd.n1_ref = XPLMFindDataRef("sim/flightmodel2/engines/N1_percent");
    engsnd.n2_ref = XPLMFindDataRef("sim/flightmodel2/engines/N2_percent");
    engsnd.reverse_ref = XPLMFindDataRef("sim/flightmodel2/engines/thrust_reverser_deploy_ratio");
    engsnd.burning_ref = XPLMFindDataRef("sim/flightmodel2/engines/engine_is_burning_fuel");
    engsnd.starter_ref = XPLMFindDataRef("sim/flightmodel2/engines/starter_is_running");
    engsnd.ias_ref = XPLMFindDataRef("sim/flightmodel/position/indicated_airspeed");
    if (fbs_root(root, sizeof(root))) {
        snprintf(path, sizeof(path), "%s/../../fmod/A380X-XP12.snd", root);
        text = (char *)fbs_read_file(path, 4000000, &length);
        if (text) {
            engsnd.legacy = engsnd_list_has_engines(text);
            why = engsnd.legacy ? " (the sound list fmod/A380X-XP12.snd has engines)" : "";
        } else {   /* X-Plane plays its own, unless our nearly empty files silence them */
            free(text);
            snprintf(path, sizeof(path), "%s/../../sounds/engine/ENGINE_HI_BYPASS_JET_out.wav", root);
            text = (char *)fbs_read_file(path, 2000, &length);
            engsnd.legacy = !text;
            why = text ? "" : " (no sound list fmod/A380X-XP12.snd)";
        }
        free(text);
    }
    /* 0.13 s while the aircraft loads, all of them: later the pilot may choose the other source in flight */
    for (i = 0; i < ENGSND_LOOPS && !engsnd.legacy; ++i)
        if (!engsnd.loop[i].pcm) es_build(&engsnd.loop[i], i < ENGSND_BUZZ2 ? i : ES_BUZZ, i < ENGSND_BUZZ2 ? 0 : i - ENGSND_BUZZ2 + 1);
    if (engsnd_choose() == ENGSND_OWN) why = fbs_pack_there() ? " (the sound pack lacks too many recordings)" : " (no sound pack)";
    snprintf(line, sizeof(line), "A380X engine sound: %s%s\n", say[engsnd_choose()], why);
    XPLMDebugString(line);
}
static void engsnd_stop(int mine)   /* after fbs_stop_all; mine: the samples are ours again */
{
    int k;
    for (k = 0; k < ENGSND_LOOPS; ++k) { if (mine) free(engsnd.loop[k].pcm); engsnd.loop[k].pcm = NULL; }
    engsnd.source = ENGSND_XPLANE;
    for (k = 0; k < 3; ++k) { if (engsnd.out[k]) XPLMUnregisterDataAccessor(engsnd.out[k]); engsnd.out[k] = NULL; }
}

#endif /* A380X_ENGINE_SOUND_INC */
