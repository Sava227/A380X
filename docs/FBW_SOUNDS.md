# FlyByWire A380X engine, APU, systems and cockpit-control sounds

The A380X's own sound list (`fmod/A380X-XP12.snd`) has no engines ([ENGINE_SOUND.md](ENGINE_SOUND.md)); without that list
X-Plane would play its generic jet, starter, reverser, APU, click, flap, gear and avionics samples. With the
FBW sound pack installed, the avionics plugin plays FlyByWire's A380X sounds itself, through X-Plane's
sound API (XPLMSound, X-Plane 12). Without the pack the same player plays the project's own computed set, `sounds/own`
([OWN_SOUNDS.md](OWN_SOUNDS.md)); with the pack in the aircraft that set is not read at all.

**Rights:** FlyByWire's licence names its code (GPLv3) and its 3D assets (CC BY-NC 4.0), but not its audio. The pack was in
`output/A380X-XP12/plugins/A380XAvionics/sounds/fbw/` from 2026-12-16 until the open beta of 2026-12-31, for the group's
private proof of concept. It was taken out for the public release and must not come back without FlyByWire's permission.
A pack in your own aircraft goes on playing. The code that plays it (`native/avionics/a380x_fbw_sound.*`) and the tool
that builds it (`tools/fbw_sound_pack.py`) are in the repository.

## What plays

| Group | FBW events | Trigger in X-Plane |
| --- | --- | --- |
| Engines 1–4 ([ENGINE_SOUND.md](ENGINE_SOUND.md)) | `Engine_n_Front` (cockpit), `Engine_n_FrontExt`, `Engine_n_Rear` (outside), `Engine_n_Start`, `Engine_n_FF` | while N1 or N2 > 0.05 %; start while N2 ≥ 1 %; FF while N2 ≥ 1 % and fuel flow ≥ 1 kg/h |
| Engine-driven AC | `ac1`, `ac2` | engine 1 N2 (FlyByWire N3 scale, below) passing 51 % / 52 % |
| APU | run, whine, bass (inside and outside), start, shut-down, flap opening / fully open | `sim/cockpit2/electrical/APU_N1_percent`, `a380x/xp12/apu/flap_open_ratio`, `a380x/xp12/apu/master_on` |
| Start contactors | `startcontactors`, `startcontactorsdc` | `a380x/xp12/elec/contactor/10KA_5KA` closing / opening |
| Controls | pushbuttons (on / off, momentary), CHR / RST / SET, knobs, MCDU keys, FCU buttons, light switches, engine masters, CLDS, ... | the command's begin / end, or the switch dataref thrown (engine masters, APU start) |
| Levers | flap notches, gear lever, stick priority lock / unlock | the handle reaching a detent; leaving the up range; priority pressed / released |
| Electrical (pack v2) | `frontcabfan`, `AEVC380`, `TR380` loops; `bat1`; `acbus1..4` clicks; `contactor` | AC bus 1 powered; battery contactor 6PB3; each AC bus powering up; any external-power contactor 990XG1..4 changing |
| Air conditioning | `a380pack1..4ext`, `cabinpacks380`, `cockpitpacks380`; `pack1extshut`, `pack2extshut` | pack 1 / 2 flow (FlyByWire pneumatics only); the flow stopping |
| Hydraulics | `epump1..4` | yellow A / B, green A / B electric pump at 3500 rpm or more (FlyByWire only) |
| High lift | `flaps380`, `slats380`; `flaps380stop`, `slats380stop` | flaps / slats moving; stopping |
| Landing gear | `380gmain`, `380gup` (retraction loop), `noselock380`, `nosedownlock380`, `NWheelSpinAboveGround380` | gear leaving down-lock, in transit, locked up / down, nose wheel lifting off |
| Cockpit | `cockpitdooropen` / `closed`, `windowopen380` / `close380` (captain and F/O), `wiper_slow` / `fast` / `park` L and R, `mechhorn`, `emercabincall`, `cockpit_cabin_call_fwd` | door lock, sliding windows, wiper selectors (with AC power), CALLS pushbuttons |
| Alerts | `mastercaution` (single chime), `traffic_traffic`, `aural_too_low_gear`, `aural_too_low_flaps`, `autobrake_off` | only the recordings: when they sound and how loud is decided by the cockpit aurals (`docs/COCKPIT_AURALS.md`) |
| Environment | `380cabinwind`, `cockpitwind380`, `380Geardownwind`, `cabingroll380`, `Centerthump380`, `noseroll380`, `a380cabtouchhard`, `medtouch380` | airspeed, gear extended, weight on wheels, nose gear on the ground, touchdown sink rate |

Volume, pitch and the low / high-pass filters follow FBW's Wwise RTPC curves every frame: N1, N2, their rates,
fuel flow, APU N and its rate, airspeed, ground speed, air density, gear position and rate, slat position, height
and the three FBW volume settings. FBW's own distance attenuation curve uses the
distance from the camera to the emitter. Exterior layers play on X-Plane's exterior-aircraft bus and
interior layers on the interior bus. Every sound is placed in 3D at its FBW emitter: the engine nacelles,
the APU exhaust, or the control itself. FMOD's own fade is set past FBW's attenuation radius, so only FBW's
curve applies (the engines' distance and direction are the plugin's own, ENGINE_SOUND.md). In random containers (several takes of one click), one take is picked per press.

**Pitch is a ratio.** What XPLMPlayPCMOnBus returns is an FMOD channel (XPLMSound.h), and FMOD's API reference says of
`FMOD_Channel_SetPitch` that 1 is the original pitch. So the player calls that function itself, with 2^(cents / 1200)
relative to the clip's own sample rate (`a380x_fmod_pitch`; `XPLMSetAudioPitch`, whose argument the SDK names
`audio_pitch_hz`, only where FMOD's is not found). The first version passed a frequency (about 48000 for an unshifted
layer), and the engine sounds were broken in X-Plane.

**No Doppler from FMOD.** The sounds ride on the aircraft, so FMOD's Doppler is switched off on every channel the plugin
places in 3D (`a380x_fmod_doppler.h`: `FMOD_Channel_Set3DDopplerLevel`, found by its public name). It would follow the
speeds of sound and listener that X-Plane reports to FMOD, and those are documented nowhere: whatever they are, the pitch
must not depend on them. The engines get theirs from the plugin, for a camera on the ground (ENGINE_SOUND.md).
FMOD only takes the switch for a sound that has a place (measured: it answers 40, `FMOD_ERR_NEEDS3D`), so it is thrown after
the first `XPLMSetAudioPosition`, and FMOD's answer is looked at. Until 2026-12-23 it was thrown before, and FMOD refused it.
The load line in Log.txt says `FMOD's Doppler off`, or `cannot be switched off, the sounds play without a place`.

**Systems sources (pack v2).** FlyByWire's own trigger L:vars (`A32NX_ELEC_AC_1_BUS_IS_POWERED`,
`A32NX_HYD_YA_EPUMP_RPM`, `A32NX_IS_FLAPS_MOVING`, `A32NX_GROUND_WEIGHT_ON_WHEELS_RATIO`, ...) are read from
A380XWasm (`wasm_get_lvar`). Each has an A380X or X-Plane dataref that stands in while the WASM host does not
answer: the A380X electrical buses and contactors, the flap / slat deploy-ratio rate, `onground_any`. Pack flow
and the electric pump rpm exist only in FlyByWire's systems, so those sounds are silent without the WASM host.
`a380x/xp12/sound/fbw_lvars` counts the L:vars answered.

**N1 on the A380's scale.** The pack's N1 curves are drawn for the A380: 18.6 % at idle, about 84 % at take-off.
X-Plane's N1 is 26 and 100 % there. Every curve that asks for `sim/flightmodel2/engines/N1_percent` therefore gets
the N1 the E/WD shows (`a380x/xp12/engine/n1_percent`), or X-Plane's converted when that has no value
(`ea_a380_n1`). Until 2026-12-23 the curves got X-Plane's own (ENGINE_SOUND.md).

**N2 on FlyByWire's scale.** FlyByWire's FADEC passes the sim N1 through but shows the sim N2 as N3, with idle
at about 63.7 % (Table1502 iCN3), and its N2 sound curves (start-up to idle) are drawn for that. X-Plane's own
idle N2 is much higher. The player learns X-Plane's idle N2 (engine running, throttle at idle, N2 steady for
3 s) and maps it to 63.7, X-Plane 100 % to 98 %; until it has learned, N2 is used as it is.

**Low / high-pass filters.** Wwise LPF / HPF values (0..100, the curves of one layer summed, Wwise's default
filter behaviour) become cutoffs by Audiokinetic's table (LPF 0 = 20 kHz, 30 = 7 kHz, then x 0.917588 per
step down to 17 Hz at 100; HPF h uses LPF 100 - h). The player puts an FMOD "Lowpass Simple" and "Highpass
Simple" DSP on each filtered loop, from X-Plane's own FMOD (found with dlsym / GetModuleHandle, like the Doppler
control). `a380x/xp12/sound/fbw_filters` counts the filtered voices; if FMOD's DSP functions are not found,
the layers play unfiltered.

**Touchdown.** The vertical speed from the frame before `onground_any` rises is held (`latch` source) and picks
`a380cabtouchhard` (351 ft/min or more) or `medtouch380` (151..350 ft/min), once per touchdown.

**Level (2026-12-13).** FlyByWire's Wwise mix is made for MSFS's master bus. Played 1:1 through X-Plane it
was measured at about -36 dBFS for the cockpit idle engines (-33 dBFS for the whole pack, -10 dBFS at
take-off power), and the cockpit engine layers are almost all below 400 Hz, which laptop speakers barely
reproduce. Nothing was lost in the conversion: no layer has a Wwise make-up gain or bus volume. Three
changes:
- **make-up gain:** every frame the player sums `(clip RMS x layer gain)^2` over the playing loops into an
  estimate of the pack's level, and an upward compressor (`fs_makeup_db`: knee -10 dBFS, ratio 2.5, at most
  +14 dB) raises quiet states. It rises over 1.5 s and falls over 0.15 s (`fs_makeup_step`). The final channel
  volume (`XPLMSetAudioVolume`; XPLMSound.h: above 1 it amplifies) is capped at 2, the wind's at 4. Since
  2026-12-23 the engines have gains of their own (ENGINE_SOUND.md), and this one is for everything else;
- **exterior engine bleed:** the outside-only layers of the `Engine_<n>_...` events (43 in the pack,
  `fs_set_engine_layers`) also play in the cockpit, at 0.5 (-6 dB) and low-passed at 2.5 kHz, so the fan
  whine is heard on small speakers. Until 2026-12-23 the player looked for `_Front_Ext`, the pack says `_FrontExt`,
  and none was heard;
- **engine slider:** `Engine_*` events follow `sim/operation/sound/engine_volume_ratio`, which the flyPad
  Sounds page and X-Plane's Sound settings set (X-Plane's own engine sounds are silenced, so that slider
  did nothing before).

Not ported:
- the Wwise effect bypasses and Doppler (off, see above);
- the seat-belt chime (`a380x_aurals` plays it), the cabin crew's landing announcement (flyPad announcements),
  the A320's CALLS AFT pushbutton, the CVR test, the galley and paper / printer sounds.
- MSFS/Asobo-owned events (`button_switch_generic` and the like).
- The thrust-lever detent, reverser and speed-brake events, because the lever code already clicks them.
- The ELEC panel commands, because `a380x_elec_panel.inc` already plays FBW's ELEC pushbutton clicks.

Nothing plays while paused or with the plugin disabled. In replay only the engine and APU loops play. For
3 s after the aircraft loads or a new flight starts, nothing clicks: the state is learned silently. At most 4 one-shots start
per frame, and at most 96 loops run, never more than half of what FMOD mixes at once (ENGINE_SOUND.md).

## Settings (datarefs)

| Dataref | | |
| --- | --- | --- |
| `a380x/xp12/sound/fbw_enabled` | int, rw | 1 = FBW sounds on (default), 0 = all FBW sounds off |
| `a380x/xp12/sound/interior_engine_volume` | float, rw | -50 ... 50, default 0 (flyPad "Engine Interior Volume", `SOUND_INTERIOR_ENGINE`) |
| `a380x/xp12/sound/exterior_volume` | float, rw | -50 ... 50, default 0 (flyPad "Exterior Master Volume", `SOUND_EXTERIOR_MASTER`) |
| `a380x/xp12/sound/interior_wind_volume` | float, rw | -50 ... 50, default -50 (flyPad "Wind Interior Volume", `SOUND_INTERIOR_WIND`) |
| `sim/operation/sound/engine_volume_ratio` | float, rw | X-Plane's engine volume, 0 ... 1: scales the `Engine_*` events |
| `a380x/xp12/sound/fbw_loaded`, `fbw_voices`, `fbw_clicks` | int, ro | a set loaded (the pack or our own), loops playing, clicks played |
| `a380x/xp12/sound/fbw_filters`, `fbw_lvars` | int, ro | voices with an FMOD filter; FlyByWire L:vars answered |
| `a380x/xp12/sound/engine_source`, `engine_source_now`, `engine_voices` | int | which engine sound plays, ENGINE_SOUND.md |

The three volumes follow the flyPad's Settings > Audio page, which shows -50 ... 50 as 0 ... 100. A value counts
once the pilot has saved it and is written when the aircraft loads and when it changes on the page. In between
the datarefs can be set by others. Nothing saved keeps the defaults above, and the page shows the same.

## Building the pack

```
python3 tools/fbw_sound_pack.py --port-map <xplane-port>/fmod/a380x-sound-port-map.json \
    --wav <xplane-port>/build/fbw-sounds-stage/wav --out <folder>/fbw --providers tools \
    --datarefs "<X-Plane 12>/Resources/plugins/DataRefs.txt"
```

The tool writes `events.txt` (`A380X-FBW-SOUND 2`), `clips/*.wav` and `provenance.json`, about 117 MB:
- `events.txt` lists the sources, clips, events, conditions, layers, curves and controls (format in the tool's
  docstring);
- in `clips/`, loops are cut to their Wwise loop region (or the whole file loops when there is none), and
  positioned clips are mono;
- `provenance.json` records the source media hashes and the rights notice.

The tool checks every command and dataref name against the plugin's own lists and X-Plane's
`DataRefs.txt` / `Commands.txt`. Unknown names are dropped and reported.

Install:
1. copy `fbw/` to `plugins/A380XAvionics/sounds/fbw`;
2. run `tools/silence_xplane_engine_sounds.py <aircraft>`. It writes 10 ms silent WAVs over X-Plane's
   `sounds/engine/{ENGINE_HI_BYPASS_JET,STARTER_JET,REVERSE_THRUST}_{inn,out}.wav` and
   `sounds/systems/{APU,click}.wav` (with a version 2 pack also `sounds/systems/{flap,gear,avionics}.wav`), and
   refuses without the pack. `--remove` deletes them again. X-Plane's tyre, contact and weather sounds stay;
3. run `tools/fbw_switch_clicks.py --aircraft <aircraft>`: the overhead toggle levers click by their value, one click per
   step, except those that `fmod/A380X-XP12.snd` already clicks (OVERHEAD_SWITCHES.md). A pack has at most 720 `CTRL` lines (`FS_MAX_CTRL` was 720 until 2026-12-23, now 800): with
   one more the plugin refuses the whole pack.

## Code

- `native/avionics/a380x_fbw_sound.h` is the XPLM-free core: pack parser, WAV reader, Wwise curve shapes,
  layer gain, pitch and filter values, sources (dataref, derivative, max, setting, L:var, sum, abs, spool, latch),
  and the while / enter / detent / change trigger logic. Tested by `test_fbw_sound.c` (optionally against the real pack).
- `native/avionics/a380x_fbw_sound.inc` is the X-Plane side: loading, datarefs, command handlers, FMOD
  channels and filters (`a380x_fmod_filter.h`), L:vars, positions and the frame update. Tested by `test_fbw_sound_adapter.c` against a mock XPLM. With
  a second argument, that test runs the real pack: engine start, cockpit / outside switching, volume
  setting, pause, clicks, take-off power on four engines, APU start.

## Not yet verified

The first X-Plane run (2026-11-29) had broken engine sounds: the pitch bug above. The fixed player has not
been run in X-Plane yet. The mock tests prove the logic, and now the pitch ratio, not the mix. Check in the sim:
- engine start and idle from the cockpit and from outside;
- take-off power;
- APU start / run / shut-down from outside near the tail;
- a few overhead and FCU clicks;
- that X-Plane's generic jet sound is gone;
- pack v2 (2026-12-11): the learned idle N2 (Log.txt / the start sounds lining up), FlyByWire L:vars answering
  (`fbw_lvars` > 0 with the WASM host), the filters (`fbw_filters` > 0; Windows not tried), cabin wind and gear
  levels, touchdown and ground roll.

Use `a380x/xp12/sound/exterior_volume` / `interior_engine_volume` (DataRefTool) to balance the mix.
