# Engine sound

How the four Trent 900 engines sound in the cockpit, in the cabin and outside. FlyByWire's sound pack
([FBW_SOUNDS.md](FBW_SOUNDS.md)) has the recordings; this page is about what the plugin does with them, and about the
engine it computes itself when there is no pack.

Every number here comes from a public source (listed at the end), from the text files of the pack, or from our own
measurements: the plugin's code played offline through X-Plane's own FMOD library and the aircraft's sound bank, by calling
their public functions.

## Which engine sound plays

Never two at once, and never none:

| `a380x/xp12/sound/engine_source_now` | When | What |
| --- | --- | --- |
| 1 | FlyByWire's pack is installed | the pack's engines, our own jet noise behind each engine outside, our own air noise inside on top of the pack's |
| 2 | no pack, or one that lost more than 30 % of an engine's sound (half copied, damaged clips) | our own computed engines and air noise |
| 0 | X-Plane plays its own engines: no `fmod/A380X-XP12.snd` and no silent files in `sounds/engine`, or a sound list that has engines (it names `engines/N1_percent` or `engines/N2_percent`, as those of Laminar's aircraft do) | X-Plane's; ours stay off |

X-Plane plays either an aircraft's FMOD sounds or its own older ones, never both [1]. The A380X has a sound list in `fmod/`
without engines, so without the pack its engines and its air noise were silent until 2026-12-23.

`a380x/xp12/sound/engine_source` (rw) chooses 1 or 2; 0, the default, takes the first that is there. Log.txt says once
which one plays: `A380X engine sound: ...`.

## Which N1 the sounds follow

FlyByWire's curves are made for the A380's own N1: 18.6 % at idle, about 84 % at take-off thrust. X-Plane's N1 goes from 26 to
100 % for the same thrusts. Fed with that, the clips played 2 to 9 semitones too high at idle and 3 1/2 too high at take-off,
and the howl made for take-off (loudest at 81 to 86 %) was all but silent there. The sounds now get the N1 that the E/WD shows
(`a380x/xp12/engine/n1_percent`); while that has no value, `ea_a380_n1` converts X-Plane's the same way. The fan tone of the
computed engine follows it too: 216 Hz at idle, 972 Hz at take-off (24 blades [2], 2900 rpm = 100 % [3]).

## Where the listener is

`a380x_engine_acoustics.h` works out once per frame, for each engine and for the three ways sound leaves it (ahead: fan and
compressors; behind: jet; all round: starter, reverser, the growl of a start):

| | Law |
| --- | --- |
| Distance, outside | 17 dB for ten times the distance, flat within 40 m. A point source loses 20; a little less keeps a far take-off audible |
| Direction, outside | fan 14 dB weaker behind than ahead, and duller; jet strongest 135 to 150 degrees from straight ahead, 12 dB weaker ahead. The figures are ours; NASA's methods for the two are [4] and [5] |
| Air | what is left of the treble falls with distance: -3 dB at 4 kHz after 100 m, at 760 Hz after 1 km (ISO 9613-1, 15 C, 70 %) |
| Inside | against the captain's seat: +6 dB at most near the engines, the jet stronger behind the wing |
| Airspeed, inside | engines sink 15 dB in the cockpit from 140 to 400 kt true, 9 dB behind the wing. The airflow along the skin bends the sound of the intakes away from the fuselage ahead of them, and hardly behind them [10]; the figures are ours |
| Idle, inside | fan and whine 8 dB weaker at idle than at climb power |
| Windows | an open sliding window of the cockpit (`a380x/xp12/cockpit/captain_sliding_window`, `first_officer_sliding_window`) lets the outside in, with three times the treble, 9 to 12 dB(A) below what one hears outdoors beside it (measured; room acoustics' usual formula, 4 times the opening over the absorption of the room, gives 9 for the 0.3 m2 and 10 m2 that we estimate). That is 2 to 4 dB(A) more in the cockpit with the pack and 4 to 10 with our own engine, whose cockpit is quieter. Until 2026-12-24 it did nothing |
| Speeds | engines on the same N1 get their own small difference (-0.3 to +0.3 %, slowly wandering); engines that differ by themselves are left alone |
| Levels | FlyByWire's four recordings differ by up to 7 dB at the same N1, so engines on the same N1 are brought to one level. Reversers and engines that stand still are left out of that: the first engine to start is as loud as the last |
| Reversers | the reversed flow grows by 45 dB for ten times the fan speed up to 70 %. NASA measured cascade reversers: the sound's power grows with the 4.5th to 6th power of the flow's speed, and more evenly all round than that of a jet [12]. FlyByWire's curve has half of that: outside its reversers roared at 40 % N1 like four engines at take-off thrust, and hardly louder at full reverse. How loud full reverse is, is our choice: outside two reversed engines come to 1 dB below four at take-off thrust |
| Doppler | from the distance itself, so a fixed camera hears it at a fly-over and one that flies along does not; the same at faster time. After a change of view the pitch is right from the second picture on |
| Packs and APU, outside | FlyByWire's distance curve, and from 25 m on 10 dB more for ten times the distance: point sources |

FlyByWire's own distance curves are not used for the engines any more (they made 60 m and 300 m sound the same). A free camera
that leaves the hull hears the outside, whatever X-Plane calls the view. A camera without a position (a value that is no number)
leaves everything as it was.

FMOD's own Doppler is off for all of these sounds. It would come from the speeds of sound and listener that X-Plane reports to
FMOD, and no document says what those are; the sounds ride on the aircraft, so whatever they are, the pitch must not follow
them. FMOD takes the switch only for a sound that has a place (answer 40, `FMOD_ERR_NEEDS3D`, before that), so it is thrown after
the first `XPLMSetAudioPosition`, FMOD's answer is looked at, and the next frames ask again. If FMOD never agrees, the sound gives
up its place.

## The wind

The pressure of the airflow on the skin is a fixed share of the dynamic pressure [6][7], so its noise grows by 40 dB for ten
times the indicated airspeed. The pack's recording at the pilots' seats stops growing at about 230 kt. Our own air noise
(`es_air_db`) goes on with the speed, inside only and also with the pack, and adds up to 4 dB at cruising altitude, where pilots
hear more of the wind at the same indicated speed. So the cockpit gets no quieter from 250 to 310 kt although the engines sink into
the airflow, and in cruise the wind is above them. The Wind volume moves both alike.

## Level

FlyByWire mixed for MSFS; through X-Plane that is about 20 dB too quiet. The player adds a make-up gain that depends on the
level itself, separately for three groups: engines inside, engines outside, everything else. The engines' gain has a gentler
slope, so idle and take-off stay apart (0.26 dB inside and 0.33 dB outside per dB, the others 0.6).

**More thrust is always louder.** Along N1 the pack's recordings fade into one another with gaps between: at the pilots' seats
the engines were equally loud from 50 to 76 % N1, ahead of the aircraft half thrust was quieter than less, behind it they got
quieter from idle to taxi thrust. While the aircraft loads, `fbs_learn_lift` listens to the pack at 40 fan speeds from three
places (captain, 60 m ahead, 60 m behind), as an ear weighs it (A curve, with each layer's pitch and filters), and learns by how
much its fan layers must be lifted for an even climb from idle to take-off, 6 dB at most. That takes about 0.08 s.

**A ceiling for all engine voices together** (`ea_limit`). Inside, half of every dB above -23 dB is held back and -13 dB is
never passed: the warnings play at -20 to -14 dB(A), and the engines at take-off thrust covered them. Outside the limit is
-7.5 dB, or an engine at take-off thrust 30 m away would drive X-Plane's limiter. An outside sound counts with a sixth of its
power inside: the sound bank muffles the outside bus there once more [1] (measured: -8 dB, -10 dB(A)).

At the captain's seat, before and now, in dBFS out of X-Plane (offline), and what the warnings' band (300 to 5000 Hz) gained:

| | all | dB(A) | above 180 Hz (laptop speakers) | room for warnings |
| --- | --- | --- | --- | --- |
| idle | -18.6 / -19.6 | -30.6 / -32.2 | -24.5 / -26.2 | +1.2 dB |
| take-off, brakes held | -9.1 / -14.9 | -24.4 / -26.7 | -18.5 / -21.3 | +1.0 |
| take-off, 155 kt | -8.9 / -13.7 | -24.2 / -25.7 | -18.2 / -20.4 | -0.2 |
| climb, 250 kt | -10.0 / -16.7 | -25.3 / -27.1 | -19.7 / -22.1 | 0.0 |
| approach, 145 kt | -13.9 / -16.1 | -26.9 / -28.1 | -21.0 / -22.8 | +0.8 |
| reverse, 120 kt | -8.4 / -13.9 | -23.2 / -26.2 | -16.7 / -21.7 | +3.6 |

In fast flight the wind takes 2 to 3 dB of that room in cruise, 3 in the climb at 310 kt and 4 in a descent at 300 kt, where the old
mix was nearly silent; a warning still stands 1 to 3 dB clearer than at take-off. The warnings' own level in the mix is untouched
(0.0 dB in all of these; the old mix pressed them down by up to 0.4 dB).

The pilot's volumes mean what they did, for the pack and for our own sounds: the flyPad's Engine Interior (-6 to +3.5 dB),
Exterior (-12 to +2.7 dB) and Wind (up to +9.5 dB from its lowest, which is the default), and X-Plane's engine volume. An outside
layer that is heard inside follows the volume for inside. The levels are worked out as if the sliders stood in the middle, or the
make-up gain would undo a part of what the pilot set.

### Against a real A380

- Cabin, measured on two flights in an A380-800, front of the economy section [8]: taxi 65.4, take-off 69.8 and 70.7, cruise
  69.5, landing 68.0 and 71.9 dB(A). So against cruise: taxi -4, take-off +1, landing -1.5 to +2.4. Ours beside the wing, own
  engine: taxi -6.5, take-off +1.3, approach -3.2; with the pack -4.5, +4.2, +2.1. The measured sound is dark (dB(C) 14 above
  dB(A) in cruise, 18 to 21 at take-off); our own engine is nearly as dark (11 and 13).
- Outside, certificate of the A380-841 with Trent 970-84 [9]: 94.2 EPNdB beside the runway at full thrust (450 m), 96.0 at the
  fly-over with reduced thrust, 98.1 under the approach (120 m). Ours, as a dose in dB(A): fly-over +1.4 (pack) and +1.9 (own)
  against the certificate's +1.8. The approach is 3.5 dB too quiet: the certificate has the noise of flaps and gear in it,
  which nobody plays.

## Few voices, no clicks

- FMOD mixes a limited number of sounds at once and says how many (`FMOD_System_GetSoftwareChannels`). Our loops take half of
  them at most, 96 at most, and 48 where FMOD does not answer; the quietest stay away. Loops have FMOD priority 200, everything
  else its 128, where 0 goes first and 256 last: when too much plays, a layer of an engine goes and no warning.
- XPLMPlayPCMOnBus starts a sound at the next refresh of X-Plane's sound (XPLMSound.h), so volume, place, pitch and Doppler are
  set first. The first volume is set with FMOD's volume ramp off, so nothing of another volume is heard.
- A loop starts silent and anywhere in its clip (four engines with one clip do not run in step), follows its curves with a lag of
  0.12 s, 0.03 s after a change of view, and fades out before it stops: also at a pause and when the sounds are switched off.
- At most 8 loops start in one frame; fifty, as after a change of view, would hold the picture up.
- When X-Plane plays nothing (its sound is off), a loop is tried twice a second instead of all of them in every frame. A single
  clip that is refused is left alone for 5 s.
- XPLMSound.h: X-Plane may rebuild its sound system. Before it does (`XPLM_MSG_FMOD_BANK_UNLOADING`) all loops and filters are
  given back, and the next sound starts anew. A plugin that is switched off gets no messages (XPLMPlugin.h), so it gives them
  back when it is switched off.
- X-Plane reads our samples while it plays them. They are freed with the plugin once X-Plane has told the end of every sound (the
  callback of XPLMPlayPCMOnBus); if one is still missing they stay in memory, and Log.txt says so.
- 29 of the pack's 160 loops do not meet at their ends (21 of them are engines). They are closed when they are loaded
  (`fs_close_loop`: the last 20 ms cross-fade into the first).

## The computed engine

`a380x_engine_synth.h` builds eight loops from their spectra when the aircraft loads (inverse FFT, random phases; 0.13 s of CPU
time, 3 MB): fan (24 blades: 1160 Hz at 100 % N1), buzz-saw (every multiple of the shaft from about 68 % N1 on the A380's scale, where
the tips of the 2.95 m fan [3] pass the speed of sound; other blades for each engine), compressor whine (locked to N2), roar,
jet, the growl during a start (75 to 112 Hz: combustors with spray atomisers oscillate at 50 to 120 Hz at and below idle [11],
and FlyByWire's recording of a start has it at 77 to 126 Hz), cabin rumble, and air. Which tones of the compressors stand out in
the whine is our own choice; no public source tells. The whine's loop is 8.2 s long and the air's 16.4 s: at 6 and 4 s they could
be told to come round, beside an idling engine and in cruise. What repeats is hidden further by a slow sway of every loop's level
(`engsnd_sway`, 1 to 2 dB). FlyByWire's recordings waver as well: their tones by 2 to 8 dB (standard deviation in tenths of a
second), our fan's by 5, the whine's by 4.

`es_mix` gives each loop its level and pitch from N1, N2, fuel, starter and reverser (the reversed flow is added to the roar).
In the cabin the engine is 6 dB louder than its place alone would give, so that who sits beside it hears it no quieter than the
pilots 21 m ahead. Nothing in it is a recording, so it belongs to the project.

## Where to change what

| Too loud or too quiet | Constant |
| --- | --- |
| Engines in the cockpit, all thrusts / the difference between idle and take-off | `FBS_IN_MAKEUP`: first number / second number |
| Engines outside, the same | `FBS_OUT_MAKEUP` |
| Room for the warnings at take-off thrust | `FBS_KNEE_IN`, `FBS_TOP_IN`, `FBS_SAW_DB` |
| Fan and whine in the cockpit | `FBS_BLEED`, `FBS_BLEED_LPF_HZ` |
| Rumble in the cockpit | `FBS_SUB_DB` |
| Reversers in the cockpit / outside | `FBS_REVERSE_DB` / `FBS_REVERSE_OUT_DB` (the pack's), `ES_ROAR` in `es_mix`: the -13 dB (ours) |
| Engines in the cockpit in cruise | `EA_SPEED_DB` |
| Air noise in climb, cruise and descent | `es_air_db`: the first number |
| Jet behind the engines | `ES_JET` in `es_mix` (ours), `FBS_JET_DB` (the pack's) |
| Our own engine inside / in the cabin | `ENGSND_WALL_DB` / `ENGSND_CABIN_DB` |
| Engines through an open cockpit window | `FBS_WINDOW_DB` (the pack's), `ENGSND_WINDOW_DB` (ours) |

## Tests

`test_part_engine_sound.c` (laws and computed loops), `test_part_engine_faults.c` (everything that once went wrong, on a
small pack of its own: warnings' room, wind, cabin, windows, views, reversers, sound off, refused and damaged clips, few voices,
sliders, lost camera, Doppler, strange values, every state of the engines, late ends of sounds, the plugin off and on),
`test_part_engine_faults_plain.c` (the same without FMOD's functions), `test_fbw_sound.c` (the pack's layers) and
`test_fbw_sound_adapter.c` (against a mock of X-Plane). The last two also take the real pack: run them by hand after every
change of the pack or of the player, because the build only has the small one.
The tests can fail: on 2026-12-24 the program was broken in 64 places, one at a time, and each was noticed by one of them.

## Not yet verified

The levels were set offline, never in X-Plane itself. Check in the simulator:
- the cockpit at idle, at take-off and in cruise (wind above the engines), and a warning at take-off thrust;
- acceleration from 250 to 310 kt: does the wind come up, and is it too much? (`es_air_db`, or the flyPad's Wind volume);
- walking round the aircraft at idle and at take-off thrust, a fly-over from the ground, a take-off from 1 km away;
- a start from outside: hiss of the starter, growl, idle;
- changing the view with engines running: no click, no gap;
- the reversers from the cockpit and from outside; an open cockpit window with the engines at idle;
- the change from the cockpit to the tower view while flying past: the pitch does not slide;
- the aircraft without `plugins/A380XAvionics/sounds/fbw`;
- Windows: the log line must not say that the FMOD filters are missing;
- Log.txt: how many sounds FMOD mixes at once ("A380X sound: FMOD mixes ... sounds at once").

## Sources

1. Laminar Research, Using FMOD with X-Plane: https://developer.x-plane.com/article/using-fmod-with-x-plane/ ; the SDK's
   XPLMSound.h: https://developer.x-plane.com/sdk/XPLMSound/ ; FMOD's API reference (fmod.com, core API: Channel, System, DSP).
2. Rolls-Royce, Trent 900 (24 swept fan blades, tips faster than sound):
   https://www.rolls-royce.com/products-and-services/civil-aerospace/widebody/trent-900.aspx
3. EASA type certificate data sheet E.012, RB211 Trent 900 (2900 rpm = 100 % N1, fan 2.95 m):
   https://www.easa.europa.eu/en/downloads/7779/en
4. M. F. Heidmann, Interim Prediction Method for Fan and Compressor Source Noise, NASA TM X-71763:
   https://ntrs.nasa.gov/citations/19750017876
5. J. R. Stone, Interim Prediction Method for Jet Noise, NASA TM X-71618: https://ntrs.nasa.gov/citations/19740027003
6. H. R. Mull, J. S. Algranti, Flight Measurement of Wall-Pressure Fluctuations and Boundary-Layer Turbulence, NASA TN D-280:
   https://ntrs.nasa.gov/citations/19980227278
7. P. F. R. Weyers, Vibration and Near-Field Sound of Thin-Walled Cylinders Caused by Internal Turbulent Flow, NASA TN D-430:
   https://ntrs.nasa.gov/citations/19890068585
8. Noise in the cabins of wide-body aircraft, among them two A380-800 flights: https://pmc.ncbi.nlm.nih.gov/articles/PMC9074885/
9. UK CAA, type certificate data sheet for noise, Airbus A380 (from the CAA's noise database):
   https://www.caa.co.uk/Documents/Download/3934/ca692457-336e-4190-840e-cd26cf498935/3894
10. J. Gaffney, A. McAlpine, M. J. Kingan, fuselage pressure levels due to fan tones from the intake of an installed turbofan,
    J. Acoust. Soc. Am., 2018: https://eprints.soton.ac.uk/421629
11. M. Zhu, A. P. Dowling, K. N. C. Bray, Self-Excited Oscillations in Combustors With Spray Atomizers, J. Eng. Gas Turbines
    Power 123: https://doi.org/10.1115/1.1376717
12. O. A. Gutierrez, J. R. Stone, R. Friedman, Results from Cascade Thrust Reverser Noise and Suppression Experiments, NASA, 1974:
    https://ntrs.nasa.gov/citations/19740009391
