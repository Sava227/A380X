/* SPDX-License-Identifier: GPL-3.0-or-later
 * X-Plane side of the FBW sound player (a380x_fbw_sound.inc) against a mock XPLM: pack loading, while-event
 * voices on the right bus (cockpit / outside), view switching, pause, a command click, the 3 s load quiet,
 * engines (place, level, no click at a start), our own engine sound with and without the pack (a380x_engine_sound.inc),
 * the voice cap, the shutdown, FlyByWire L:var sources with their X-Plane fallback (a mock A380XWasm answer), the
 * volumes saved on the flyPad and the Wwise LPF / HPF as FMOD filters (mock FMOD C API found by dlsym, as X-Plane's
 * libfmod is).
 * Run: test_fbw_sound_adapter <scratch folder> [<plugin root with sounds/fbw>]
 * Without the second argument a small pack is written into the scratch folder (the FBW audio is not in the
 * repository); with it the real pack is exercised (engine start, take-off power, APU start).
 */
#include "test_sound_mock.h"

/* ---- the small pack written when no real one is given ---- */
static void write_small_pack(const char *scratch)
{
    char path[1200], root[1100];
    FILE *f;
    int e;
    snprintf(root, sizeof(root), "%s/plane", scratch); mkdir(root, 0755);
    make_folder(root, "fmod"); write_text(root, "fmod/A380X-XP12.snd", "A\n1000\nACF_SOUNDS\n");   /* the public aircraft's list has no engines */
    make_folder(root, "plugins"); make_folder(root, "plugins/A380XAvionics");
    snprintf(plugin_root, sizeof(plugin_root), "%s/plugins/A380XAvionics", root);
    make_folder(plugin_root, "sounds"); make_folder(plugin_root, "sounds/fbw"); make_folder(plugin_root, "sounds/fbw/clips");
    snprintf(path, sizeof(path), "%s/sounds/fbw/clips/loop.wav", plugin_root); write_tone(path, 1, 4800, 380.0, 8000.0);
    snprintf(path, sizeof(path), "%s/sounds/fbw/clips/click.wav", plugin_root); write_tone(path, 1, 960, 380.0, 8000.0);
    snprintf(path, sizeof(path), "%s/sounds/fbw/clips/inside.wav", plugin_root); write_tone(path, 2, 4800, 190.0, 8000.0);
    snprintf(path, sizeof(path), "%s/sounds/fbw/events.txt", plugin_root);
    f = fopen(path, "w");
    assert(f);
    fputs("A380X-FBW-SOUND 2\nSRC SND_EXT_MASTER setting exterior_volume 0\nSRC ACX dref a380x/xp12/elec/bus/ac1_powered -1 1\n"
          "SRC AC1 lvar A32NX_ELEC_AC_1_BUS_IS_POWERED ACX 1\n", f);
    for (e = 0; e < 4; ++e)
        fprintf(f, "SRC N1_%d dref sim/flightmodel2/engines/N1_percent %d 1\nSRC N2_%d dref sim/flightmodel2/engines/N2_percent %d 1\nSRC N12_%d max N1_%d N2_%d\n", e, e, e, e, e, e, e);
    fputs("CLIP clips/loop.wav 1 48000 1\nCLIP clips/click.wav 1 48000 0\nCLIP clips/inside.wav 2 48000 1\n", f);
    for (e = 0; e < 4; ++e) {
        const float *at = ea_engine_at[e];
        fprintf(f, "EVENT Engine_%d_FrontExt while engines\nEMIT %g %g %g\nCOND N12_%d gt 0.05\n"
                "LAYER 0 -6 0 1 0 1 12000 0\nCURVE N1_%d vol 2 0 -1 0 100 0 0\nCURVE N1_%d pitch 2 0 -1200 0 100 1200 0\n"
                "CURVE SND_EXT_MASTER vol 3 -50 -0.5 0 0 0 0 50 0.5 0\nCURVE N1_%d lpf 2 0 0 0 100 60 0\nEND\n", e + 1, at[0], at[1], at[2], e, e, e, e);
        fprintf(f, "EVENT Engine_%d_Front while engines\nEMIT %g %g %g\nCOND N12_%d gt 0.05\nLAYER 2 -6 0 0 1 0 300 0\nCURVE N2_%d vol 2 0 -1 0 60 0 0\nEND\n", e + 1, at[0], at[1], at[2], e, e);
    }
    fputs("EVENT frontcabfan while systems\nEMIT 0 1.5 -20\nCOND AC1 ge 0.5\nLAYER 2 -6 0 0 1 1 20 0\nEND\n"
          "EVENT pb1on control cockpit_controls\nLAYER 1 -3 0 0 1 1 3 1\nLAYER 1 -6 0 0 1 1 3 1\n"
          "CTRL press cmd a380x/xp12/clock/chr_toggle 0.24 1.80 -28.03\n"
          "CTRL change dref sim/cockpit2/engine/actuators/mixture_ratio 0 -0.07 1.56 -27.49\nEND\n", f);
    fclose(f);
}

static void test_common(int real)
{
    int i, inside, outside;
    MockCommand *chr;
    fbs_start(); engsnd_start();
    assert(fbs.loaded && fbs.enabled && ref_named("a380x/xp12/sound/fbw_voices") && strstr(last_log, "FlyByWire's pack"));
    assert(fbs.unresolved == 0);
    camera(0.0f, 1.8f, -27.5f, 0);   /* the captain's seat (CG-relative, aircraft at the origin, heading north) */
    frames(20, 0.05f);
    assert(live(-1, 0) == 0);
    /* engine 1 lights up: the cockpit hears the interior layers, and the exterior engine tone (Engine_1_FrontExt,
     * outside-only) through the bleed */
    for (i = 0; i <= 200; ++i) { float n2 = 60.0f * (float)i / 200.0f; engine(0, n2 * 0.33f, n2, n2 > 20.0f ? 0.3f : 0.0f); frames(1, 0.1f); }
    inside = live(xplm_AudioInterior, 1); outside = live(xplm_AudioExteriorAircraft, 1);
    printf("engine 1 idle, cockpit: %d interior loops, %d exterior loops (bleed), %d voices\n", inside, outside, fbs.voices);
    assert(inside > 0 && (real ? outside > 0 : outside == 1) && fbs.voices == inside + outside);
    if (!real) {
        int e, k, checked = 0;
        /* the bleed voice: low-passed at 2.5 kHz in the cockpit, a little lower with its own curve (11.9 -> 14.9 kHz) */
        for (i = 0; i < 1024; ++i)
            if (channel[i].active && channel[i].bus == xplm_AudioExteriorAircraft && channel[i].loop) {
                MockDsp *lp = dsp_on(&channel[i], 20);
                assert(lp && !lp->bypass && fabsf(lp->cutoff - ea_both_hz(FBS_BLEED_LPF_HZ, fs_wwise_cutoff_hz(0.6f * ea_a380_n1(19.8f)))) < 26.0f);
                printf("exterior engine tone in the cockpit: low-pass %.0f Hz\n", lp->cutoff);
            }
        /* make-up: a quiet pack is lifted; each channel stands where its loop should be, and none above 2 */
        printf("engines' make-up gain %+.1f dB (their level %.1f dB)\n", fbs.makeup_db[FBS_ENG_IN], 10.0 * log10(fbs.level[FBS_ENG_IN] + 1e-20));
        assert(fbs.makeup_db[FBS_ENG_IN] > 6.0f && fbs.makeup_db[FBS_ENG_IN] <= FS_MAKEUP_MAX_DB + 1e-3f);
        for (e = 0; e < fbs.pack.nevent; ++e)
            for (k = 0; k < fbs.pack.event[e].nlayers; ++k) {
                int l = fbs.pack.event[e].first_layer + k;
                MockChannel *m = (MockChannel *)fbs.voice[l].ch;
                float want;
                if (!m || !m->loop) continue;
                assert(fbs_group(l, 0) == FBS_ENG_IN && fbs.pack.layer[l].engine == 0);
                want = fbs.voice[l].want;
                assert(want > 0.0f && want <= FBS_GAIN_MAX && fabsf(m->volume - want) <= 0.03f * want);
                ++checked;
            }
        assert(checked == inside + outside);
        /* X-Plane's engine slider (and the flyPad's Sounds page) scales the Engine_* events */
        {
            float before = 0.0f, after = 0.0f;
            for (i = 0; i < 1024; ++i) if (channel[i].active && channel[i].loop) before += channel[i].volume;
            setf("sim/operation/sound/engine_volume_ratio", -1, 0.25f);
            frames(20, 0.05f);
            for (i = 0; i < 1024; ++i) if (channel[i].active && channel[i].loop) after += channel[i].volume;
            printf("engine slider 1.0 -> 0.25: engine voices %.3f -> %.3f\n", before, after);
            assert(fabsf(after - 0.25f * before) < 0.02f * before);
            setf("sim/operation/sound/engine_volume_ratio", -1, 1.0f);
            frames(20, 0.05f);
        }
    }
    /* the interior layer has no pitch offset: the recorded pitch, with engine 1's own small difference (the bleed voice follows N1) */
    for (i = 0; i < 1024; ++i) if (channel[i].active && channel[i].loop) assert(channel[i].placed && channel[i].pitch > 0.0f);
    if (!real)
        for (i = 0; i < 1024; ++i)
            if (channel[i].active && channel[i].loop && channel[i].bus == xplm_AudioInterior) assert(fabsf(channel[i].pitch - fbs.ea.e[0].pitch) < 1e-3f && fabsf(channel[i].pitch - 1.0f) < 0.005f);
    /* outside, 60 m left of engine 1 */
    camera(-85.0f, 2.0f, 0.0f, 1);
    frames(1, 0.05f);
    assert(live(xplm_AudioInterior, 1) > 0);   /* what was heard inside fades, it is not cut off */
    frames(20, 0.05f);
    inside = live(xplm_AudioInterior, 1); outside = live(xplm_AudioExteriorAircraft, 1);
    printf("engine 1 idle, outside: %d interior loops, %d exterior loops\n", inside, outside);
    assert(inside == 0 && outside > 0);
    if (!real) {   /* the A380's N1 (14.0 for X-Plane's 19.8) on the pitch curve -1200 .. +1200 cents over 0 .. 100 */
        float expected = powf(2.0f, (-1200.0f + 24.0f * ea_a380_n1(19.8f)) / 1200.0f);
        for (i = 0; i < 1024; ++i)
            if (channel[i].active && channel[i].bus == xplm_AudioExteriorAircraft && channel[i].channels == 1) {   /* two channels: our own jet */
                printf("exterior layer pitch ratio %.4f (expected %.4f)\n", channel[i].pitch, expected);
                assert(fabsf(channel[i].pitch - expected) < 0.005f * expected);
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
        assert(after < before * 0.95f && after > before * 0.7f);   /* on its way there, not at once */
        after = 0.0f;
        frames(20, 0.05f);
        for (i = 0; i < 1024; ++i) if (channel[i].active && channel[i].bus == xplm_AudioExteriorAircraft) after += channel[i].volume;
        printf("exterior volume 0 -> -50: summed gain %.3f -> %.3f\n", before, after);
        assert(after < before * 0.8f);
        ref_named("a380x/xp12/sound/exterior_volume")->sf(&fbs.ext_volume, 0.0f);
    }
    /* the exterior layer's Wwise LPF curve (N1 14.0 -> 8.4) as an FMOD low-pass; no HPF curve: bypassed */
    if (!real) {
        int filtered = 0;
        assert(a380x_ff.ok && a380x_ff.lp_type == 20 && a380x_ff.hp_type == 26);
        for (i = 0; i < 1024; ++i)
            if (channel[i].active && channel[i].bus == xplm_AudioExteriorAircraft && channel[i].loop && channel[i].channels == 1) {
                MockDsp *lp = dsp_on(&channel[i], 20), *hp = dsp_on(&channel[i], 26);
                float expected = ea_both_hz(fs_wwise_cutoff_hz(0.6f * ea_a380_n1(19.8f)), fbs.ea.e[0].cut_hz[EA_FRONT]);   /* its curve, and 60 m of air */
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
        frames(20, 0.05f);
        before = live(xplm_AudioInterior, 1);
        assert(fbs.lvars == 0);
        mock_ac1_lvar = 1.0; frames(2, 0.05f);
        printf("AC 1 powered (FlyByWire L:var): interior loops %d -> %d, L:vars answered %d\n", before, live(xplm_AudioInterior, 1), fbs.lvars);
        assert(live(xplm_AudioInterior, 1) == before + 1 && fbs.lvars == 1);
        mock_ac1_lvar = 0.0; frames(30, 0.05f);
        assert(live(xplm_AudioInterior, 1) == before);
        mock_ac1_lvar = NAN; setf("a380x/xp12/elec/bus/ac1_powered", -1, 1.0f); frames(2, 0.05f);
        assert(live(xplm_AudioInterior, 1) == before + 1 && fbs.lvars == 0);
        setf("a380x/xp12/elec/bus/ac1_powered", -1, 0.0f); frames(30, 0.05f);
        assert(live(xplm_AudioInterior, 1) == before);
        /* no filter is left on a stopped channel */
        for (i = 0; i < 512; ++i) if (dsps[i].live) assert(!dsps[i].on || dsps[i].on->active);
        camera(-85.0f, 2.0f, 0.0f, 1);
        frames(20, 0.05f);
    }
    /* pause stops everything, un-pausing brings the loops back */
    setf("sim/time/paused", -1, 1.0f); frames(1, 0.05f); assert(live(-1, 1) > 0 && fbs.voices == 0);   /* silent, stopped in the next frame */
    frames(1, 0.05f); assert(live(-1, 0) == 0);
    setf("sim/time/paused", -1, 0.0f); frames(20, 0.05f);
    i = live(xplm_AudioExteriorAircraft, 1); assert(real ? i > 0 && i <= outside : i == outside);   /* a loop at the edge of hearing may stay away */
    /* X-Plane takes its sound system down and builds it again */
    engsnd_sound_gone(); assert(live(-1, 0) == 0 && dsps_live() == 0);
    frames(40, 0.05f); assert(live(xplm_AudioExteriorAircraft, 1) == i && dsps_live() > 0);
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
    seti_accessor("a380x/xp12/sound/fbw_enabled", 0); frames(2, 0.05f); assert(live(-1, 0) == 0);
    seti_accessor("a380x/xp12/sound/fbw_enabled", 1);
    fbs_reset_state(); frames(2, 0.05f);
    fbs_stop();
    printf("shutdown: %d filters left, %d releases refused\n", dsps_live(), dsp_release_refused);
    assert(live(-1, 0) == 0 && handlers_live() == 0 && !ref_named("a380x/xp12/sound/fbw_voices") && !ref_named("a380x/xp12/sound/engine_source_now"));
    assert(dsps_live() == 0 && dsp_release_refused == 0);
}

/* The wipers' selectors are registered after the player has started: they are heard all the same once the aircraft is loaded. */
static void test_late_source(const char *scratch)
{
    char path[1200];
    FILE *f;
    snprintf(path, sizeof(path), "%s/sounds/fbw/events.txt", plugin_root);
    f = fopen(path, "a");
    assert(f);
    fputs("SRC WIPER_CPT dref a380x/xp12/wipers/captain_selector -1 1\n"
          "EVENT wiper_slowL while systems\nEMIT -0.2 1.97 -28.4\nCOND WIPER_CPT in 0.5 1.5\nLAYER 2 -6 0 0 1 1 20 0\nEND\n", f);
    fclose(f);
    engine(0, 0.0f, 0.0f, 0.0f); setf("a380x/xp12/elec/bus/ac1_powered", -1, 0.0f);
    camera(0.0f, 1.8f, -27.5f, 0);
    fbs_start();
    sim("a380x/xp12/wipers/captain_selector", xplmType_Float);
    fbs_reset_state();                       /* X-Plane's message that the aircraft is loaded */
    frames(80, 0.05f);
    assert(live(-1, 0) == 0);
    setf("a380x/xp12/wipers/captain_selector", -1, 1.0f); frames(10, 0.05f);
    assert(live(xplm_AudioInterior, 1) == 1);
    setf("a380x/xp12/wipers/captain_selector", -1, 0.0f); frames(40, 0.05f);
    assert(live(-1, 0) == 0);
    fbs_stop();
    write_small_pack(scratch);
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

/* MASTER CAUT comes on and the autobrake lets go: the pack leaves both sounds to a380x_aurals.inc and only gives its
 * recordings. An event of its own with the same condition still plays. */
static void test_alerts(void)
{
    char path[1200];
    const void *data;
    uint32_t bytes;
    int channels, rate, before;
    FILE *f;
    assert(!fbs_on() && !fbs_recording("mastercaution", &data, &bytes, &channels, &rate));   /* no pack is loaded */
    sim("a380x/xp12/glareshield/master_caution", xplmType_Int);
    sim("a380x/xp12/center_right/autobrake_active", xplmType_Int);
    snprintf(path, sizeof(path), "%s/sounds/fbw/events.txt", plugin_root);
    f = fopen(path, "a");
    assert(f);
    fputs("SRC CAUT dref a380x/xp12/glareshield/master_caution -1 1\nSRC AB dref a380x/xp12/center_right/autobrake_active -1 1\n"
          "EVENT mastercaution enter cockpit_controls\nEMIT 0 1.9 -27.9\nCOND CAUT ge 0.5\nLAYER 1 6 0 0 1 0 0 0\nEND\n"
          "EVENT cautionrelay enter cockpit_controls\nEMIT 0 1.9 -27.9\nCOND CAUT ge 0.5\nLAYER 1 0 0 0 1 0 0 0\nEND\n"
          "EVENT autobrake_off enter cockpit_controls\nEMIT 0 1.9 -27.9\nCOND AB lt 0.5\nLAYER 1 0 0 0 1 0 0 0\nEND\n", f);
    fclose(f);
    fbs_start();
    camera(0.0f, 1.8f, -27.5f, 0); frames(80, 0.05f);   /* past the quiet after a load */
    before = plays;
    setf("a380x/xp12/glareshield/master_caution", -1, 1.0f); frames(3, 0.05f);
    assert(plays == before + 1);   /* the other event */
    setf("a380x/xp12/center_right/autobrake_active", -1, 1.0f); frames(3, 0.05f);
    setf("a380x/xp12/center_right/autobrake_active", -1, 0.0f); frames(3, 0.05f);
    assert(plays == before + 1);
    assert(fbs_on() && fbs_recording("mastercaution", &data, &bytes, &channels, &rate));
    assert(bytes == 960 * 2 && channels == 1 && rate == 48000);
    assert(fbs_recording("autobrake_off", &data, &bytes, &channels, &rate));
    assert(!fbs_recording("cautionrelay", &data, &bytes, &channels, &rate) && !fbs_recording("traffic_traffic", &data, &bytes, &channels, &rate));
    seti_accessor("a380x/xp12/sound/fbw_enabled", 0);   /* switched off by the pilot: no recording either */
    assert(!fbs_on() && !fbs_recording("mastercaution", &data, &bytes, &channels, &rate));
    seti_accessor("a380x/xp12/sound/fbw_enabled", 1);
    setf("a380x/xp12/glareshield/master_caution", -1, 0.0f);
    fbs_stop();
    puts("alerts: the pack gives the recordings, a380x_aurals.inc starts them");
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
    /* a new flight with the same aircraft: X-Plane moves the switch, then the pilot does */
    fbs_new_flight();
    setf("sim/cockpit2/engine/actuators/mixture_ratio", 0, 1.0f); frames(70, 0.05f);
    assert(fbs.clicks == before + 1);
    setf("sim/cockpit2/engine/actuators/mixture_ratio", 0, 0.0f); frames(2, 0.05f);
    assert(fbs.clicks == before + 2);
    fbs_stop();
    /* no pack: stays off */
    snprintf(plugin_root, sizeof(plugin_root), "%s/nothing-here", scratch);
    fbs_start();
    assert(!fbs.loaded && strstr(last_log, "no sound pack"));
    fbs_update(0.05f);
    fbs_stop();
}

/* ---- which engine sound plays; the computed one ---- */
static MockChannel *own_channel(int e, int k) { return (MockChannel *)engsnd.voice[e * ES_LAYERS + k].ch; }
static int own(int e, int k) { return own_channel(e, k) != NULL; }
static float own_volume(int e, int k) { return own(e, k) ? own_channel(e, k)->volume : 0.0f; }
/* A lever's click (a380x_cockpit_lever.inc) has a place too: its Doppler goes off once it has it. */
static void test_click(void)
{
    static short pcm[480];
    const CockpitSound click = {pcm, sizeof(pcm), 48000};
    const float here[3] = {0.3f, -0.2f, -0.6f};
    int k, n = 0;
    camera(0.0f, 0.0f, 0.0f, 0);
    hard_start = 1;
    assert(cockpit_sound_play(&click, here, 0.5f));
    hard_start = 0;
    for (k = 0; k < 1024; ++k) if (channel[k].active) { ++n; assert(channel[k].placed && channel[k].doppler == 0.0f && channel[k].volume == 0.5f); }
    assert(n == 1);
    while (live(-1, 0)) audio_frame();
}
static void test_engine_source(const char *scratch)
{
    char root[1100], text[1300];
    float idle, loud, quiet;
    int e, k, n;
    /* the pack plays the engines, our jet joins it outside, our air noise in the cabin only */
    snprintf(plugin_root, sizeof(plugin_root), "%s/plane/plugins/A380XAvionics", scratch);
    setf("a380x/xp12/elec/bus/ac1_powered", -1, 0.0f);
    fbs_start(); engsnd_start();
    all_engines(85.0f, 95.0f, 1.5f);
    setf("sim/flightmodel/position/indicated_airspeed", -1, 262.0f); setf("sim/flightmodel/position/true_airspeed", -1, 250.0f);
    camera(0.0f, 2.0f, 70.0f, 1); frames(40, 0.05f);
    assert(engsnd.loop[ES_FAN].pcm);   /* built while the aircraft loads: the pilot may want it in flight */
    assert(engsnd.source == ENGSND_PACK && own(0, ES_JET) && own(3, ES_JET) && !own(0, ES_FAN) && engsnd.voices == 4 && !engsnd.voice[ENGSND_AIR].ch);
    camera(NAN, NAN, NAN, 1); frames(5, 0.05f); camera(0.0f, 2.0f, 70.0f, 1); frames(40, 0.05f);   /* a camera without a place leaves nothing behind */
    for (n = 0, k = 0; k < 1024; ++k) n += channel[k].active && channel[k].channels == 1 && channel[k].volume > 0.01f;
    assert(n == 4 && isfinite(fbs.ea.e[0].pitch));
    assert(own_channel(0, ES_JET)->spread == 90.0f && own_channel(0, ES_JET)->bus == (int)xplm_AudioExteriorAircraft);
    camera(0.0f, 1.8f, -27.5f, 0); frames(40, 0.05f);
    assert(engsnd.voices == 1 && engsnd.voice[ENGSND_AIR].ch);   /* the pack has the engines here; this small one has no air noise, so ours is heard */
    camera(-2.0f, 0.6f, 5.0f, 0); frames(40, 0.05f); assert(engsnd.voices == 1 && engsnd.voice[ENGSND_AIR].ch && !((MockChannel *)engsnd.voice[ENGSND_AIR].ch)->placed);
    /* the pilot's choice of the computed one, and back */
    seti_accessor("a380x/xp12/sound/engine_source", ENGSND_OWN); camera(0.0f, 1.8f, -27.5f, 0); frames(40, 0.05f);
    assert(engsnd.source == ENGSND_OWN && own(0, ES_RUMBLE) && fbs.voices == 0);
    seti_accessor("a380x/xp12/sound/engine_source", 7); seti_accessor("a380x/xp12/sound/engine_source", 0); frames(40, 0.05f);
    assert(engsnd.source == ENGSND_PACK && !own(0, ES_RUMBLE) && fbs.voices > 0);
    fbs_stop();
    assert(live(-1, 0) == 0 && dsps_live() == 0);
    /* no pack, no sound list, no silent files: X-Plane plays its engines, ours stay off, chosen or not */
    snprintf(root, sizeof(root), "%s/bare", scratch); mkdir(root, 0755);
    snprintf(text, sizeof(text), "%s/plugins", root); mkdir(text, 0755);
    snprintf(text, sizeof(text), "%s/fmod/A380X-XP12.snd", root); remove(text);   /* of an earlier run */
    snprintf(plugin_root, sizeof(plugin_root), "%s/plugins/A380XAvionics", root); mkdir(plugin_root, 0755);
    fbs_start(); engsnd_start();
    assert(!fbs.loaded && strstr(last_log, "X-Plane's own"));
    seti_accessor("a380x/xp12/sound/engine_source", ENGSND_OWN); frames(5, 0.05f);
    assert(engsnd.source == ENGSND_XPLANE && live(-1, 0) == 0 && !engsnd.loop[ES_FAN].pcm);   /* nothing is built for nothing */
    fbs_stop();
    /* the public aircraft: a sound list, no pack */
    make_folder(root, "fmod"); write_text(root, "fmod/A380X-XP12.snd", "A\n1000\nACF_SOUNDS\n");
    all_engines(0.0f, 0.0f, 0.0f);
    setf("sim/flightmodel/position/indicated_airspeed", -1, 0.0f); setf("sim/flightmodel/position/true_airspeed", -1, 0.0f);
    fbs_start(); engsnd_start();
    assert(!fbs.loaded && strstr(last_log, "our own computed engines"));
    frames(5, 0.05f);
    assert(engsnd.source == ENGSND_OWN && engsnd.loop[ES_FAN].pcm && live(-1, 0) == 0);
    /* a start: starter hiss, the growl after light-off, idle without it; no volume jumps from frame to frame */
    camera(-30.0f, -3.0f, -60.0f, 1);
    setf("sim/flightmodel2/engines/starter_is_running", 0, 1.0f);
    for (n = 0, k = 0; n <= 600; ++n) {
        float n2 = 69.5f * (float)n / 600.0f, was = own_volume(0, ES_ROAR), now;
        engine(0, 26.4f * powf(n2 / 69.5f, 1.8f), n2, n2 > 25.0f ? 0.2f : 0.0f);
        if (n2 > 50.0f) setf("sim/flightmodel2/engines/starter_is_running", 0, 0.0f);
        frames(1, 0.05f);
        now = own_volume(0, ES_ROAR);
        assert(n2 < 5.0f || (now < was * 1.35f + 0.003f && now > was * 0.7f));
        k |= own(0, ES_GROWL);
        if (n2 < 20.0f || n2 > 66.0f) assert(!own(0, ES_GROWL));
    }
    assert(k && own(0, ES_FAN) && own(0, ES_WHINE) && !own(1, ES_FAN) && !own(0, ES_BUZZ) && !own(0, ES_RUMBLE));
    idle = own_volume(0, ES_FAN);
    all_engines(100.0f, 100.0f, 2.5f); frames(60, 0.05f);
    assert(own(0, ES_BUZZ) && own(3, ES_BUZZ) && own_channel(0, ES_BUZZ)->pitch != own_channel(3, ES_BUZZ)->pitch && own_volume(0, ES_FAN) > 3.0f * idle);
    assert(ref_named("a380x/xp12/sound/engine_voices")->gi(&engsnd.voices) == engsnd.voices && engsnd.voices == live(-1, 1));
    assert(fbs.ceiling <= 1.0f && fbs.ceiling > 0.3f);
    /* the volumes: X-Plane's engine slider, the flyPad's outside slider (read without the pack too) */
    loud = own_volume(1, ES_JET);
    setf("sim/operation/sound/engine_volume_ratio", -1, 0.5f); frames(60, 0.05f);
    quiet = own_volume(1, ES_JET); assert(quiet < loud);
    setf("sim/operation/sound/engine_volume_ratio", -1, 0.0f); frames(60, 0.05f); assert(engsnd.voices == 0);
    setf("sim/operation/sound/engine_volume_ratio", -1, 1.0f); frames(60, 0.05f);
    camera(-30.0f, -3.0f, -260.0f, 1); frames(60, 0.05f); loud = own_volume(1, ES_JET);
    flypad_save("SOUND_EXTERIOR_MASTER", "-50"); frames(60, 0.05f);
    assert(fbs.ext_volume == -50.0f && fabsf(own_volume(1, ES_JET) / loud - 0.25f) < 0.05f);
    flypad_entries = 0; ++flypad_revision; ref_named("a380x/xp12/sound/exterior_volume")->sf(&fbs.ext_volume, 0.0f);
    /* inside in cruise: the airflow above the engines' own muffled fan; paused: silence */
    setf("sim/flightmodel/position/indicated_airspeed", -1, 262.0f); setf("sim/flightmodel/position/true_airspeed", -1, 250.0f);
    all_engines(86.0f, 95.0f, 1.0f); camera(0.0f, 1.8f, -27.5f, 0); frames(60, 0.05f);
    assert(engsnd.voice[ENGSND_AIR].ch && own(0, ES_RUMBLE) && own_channel(0, ES_RUMBLE)->bus == (int)xplm_AudioInterior);
    assert(engsnd.voice[ENGSND_AIR].gain * engsnd.loop[ES_AIR].rms > sqrtf(FBS_MUFFLED) * own_volume(0, ES_FAN) * engsnd.loop[ES_FAN].rms);   /* the outside bus is muffled */
    setf("sim/time/paused", -1, 1.0f); frames(2, 0.05f); assert(live(-1, 0) == 0 && engsnd.voices == 0);
    setf("sim/time/paused", -1, 0.0f); frames(5, 0.05f); assert(engsnd.voices > 0);
    seti_accessor("a380x/xp12/sound/fbw_enabled", 0); frames(2, 0.05f); assert(live(-1, 0) == 0);
    seti_accessor("a380x/xp12/sound/fbw_enabled", 1); frames(5, 0.05f);
    /* the pack's curves get N1 on the A380's scale: the reading on the E/WD; where it has no value, X-Plane's converted */
    {
        MockRef *shown;
        frames(1, 0.05f);
        assert(!fbs.fan_ref && fabsf(fbs.fan[0] - ea_a380_n1(fbs.n1[0])) < 1e-4f && fbs.fan[0] < fbs.n1[0]);
        shown = sim("a380x/xp12/engine/n1_percent", xplmType_FloatArray);
        for (e = 0; e < 4; ++e) shown->v[e] = 70.0f + (float)e;
        shown->v[1] = NAN;
        fbs.asked = 0;
        frames(1, 0.05f);
        assert(fbs.fan[0] == 70.0f && fabsf(fbs.fan[1] - ea_a380_n1(fbs.n1[1])) < 1e-4f && fbs.fan[3] == 73.0f);
        shown->empty = 1; frames(1, 0.05f);
        assert(fabsf(fbs.fan[0] - ea_a380_n1(fbs.n1[0])) < 1e-4f && fabsf(fbs.fan[3] - ea_a380_n1(fbs.n1[3])) < 1e-4f);
        shown->empty = 0;
        fbs.fan_ref = NULL;
    }
    /* values of a broken engine model do no harm */
    all_engines(NAN, NAN, 1.0f); setf("sim/flightmodel/position/indicated_airspeed", -1, NAN); setf("sim/flightmodel/position/true_airspeed", -1, NAN); frames(40, 0.05f);
    camera(NAN, NAN, NAN, 1); frames(10, 0.05f); camera(0.0f, 1.8f, -27.5f, 0);
    all_engines(0.0f, 0.0f, 0.0f); setf("sim/flightmodel/position/indicated_airspeed", -1, 0.0f); setf("sim/flightmodel/position/true_airspeed", -1, 0.0f); frames(80, 0.05f);
    assert(live(-1, 0) == 0);
    for (e = 0; e < 4; ++e) for (k = 0; k < ES_LAYERS; ++k) assert(!own(e, k));
    fbs_stop();
    assert(live(-1, 0) == 0 && dsps_live() == 0 && dsp_release_refused == 0);
    printf("engine sound: pack with our jet, computed engine alone, X-Plane's own, choice, volumes, pause, bad values\n");
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: test_fbw_sound_adapter <scratch folder> [plugin root]\n"); return 2; }
    (void)unused_helpers;
    sim_refs();
    test_click();
    if (argc > 2) {
        snprintf(plugin_root, sizeof(plugin_root), "%s", argv[2]);
        test_common(1);
    } else {
        write_small_pack(argv[1]);
        test_common(0);
        test_alerts();
        test_saved_volumes();
        test_late_source(argv[1]);
        test_quiet_load_and_missing(argv[1]);
        test_engine_source(argv[1]);
    }
    puts("FBW sound adapter: pack loading, cockpit / outside buses, view switch, volume setting, the flyPad's volumes, "
         "pause, command click, quiet after a load and a new flight, voice cap, shutdown, L:var with X-Plane fallback, LPF / HPF filters, engine sound sources passed");
    return 0;
}
