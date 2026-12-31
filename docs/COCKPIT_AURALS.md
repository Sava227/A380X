# Cockpit aurals

The avionics plugin plays the A380 cockpit aurals from the user-supplied sample set
(`native/avionics/sounds/cockpit/`, installed as `plugins/A380XAvionics/sounds/cockpit/`;
origin and processing in `provenance.json`). A few sounds come from elsewhere, see "Where the sounds
come from".

* Decision core: `native/avionics/a380x_aurals.c` (XPLM-free, scenario tests in `test_aurals.c`).
* Amber GPWS alerts: `native/avionics/a380x_gpws.h` (XPLM-free, tests in `test_part_gpws.c`).
* X-Plane adapter: `native/avionics/a380x_aurals.inc` (loads the samples, reads the inputs, plays).
* Whole flights through all three and the warning computer: `test_part_alerts_flight.c`; pauses, bad sound
  files, rough air and anything at any moment: `test_part_alerts_check.c`; missing and silent recordings:
  `test_part_aural_stand_ins.c`.

## Cockpit only

Every sample plays on X-Plane's **interior** bus and only while the camera is on the flight deck
(inside view, within 4 m of the pilot's eye point). Nothing plays in an outside view, in the cabin,
while paused or in replay. Loops stop when the view leaves the cockpit and resume when it comes back
while still requested; a one-shot callout that fell outside the cockpit is not replayed.

In a pause no time goes by for them. A caution that comes up in a pause chimes when the pause ends. After a
load (aircraft, new flight, situation) nothing that is already on is said again, and for 3 s there is no single
chime: the simulator takes the autothrust off, and the values jump.

## What plays when

| Sample | Trigger |
|---|---|
| `callout_2500` … `callout_5` (2500, 2000, 1000, 500, 400, 300, 200, 100, 90 … 10, 5) | Captain radio altitude crossing the height while descending in flight. Only the lowest of several heights crossed in one step is called. A height re-arms after climbing above it (100 ft for 1000 ft and up, 20 ft for 100–500, 3 ft + 10 % below 100), so a go-around gives a fresh set and noise or a bounce does not repeat callouts. The flyPad chooses the heights, see "Choosing the height callouts". |
| `hundred_above`, `minimum` | FMS PERF APPR minimum: RADIO (DH, radio altitude) or else BARO (MDA, baro altitude), 100 ft above and at the minimum, descending. They replace the altitude callout of that moment. |
| `retard` | 20 ft (manual landing) or 10 ft (A/P engaged) while a thrust lever is above IDLE (TLA > 2°); repeated every ~1.4 s until IDLE (at most six). After RETARD the numeric callouts below that height are not called. |
| `v1` | FWS V1 callout pulse (takeoff, V1 reached). |
| `stall` | Looped ("STALL STALL" + cricket); silences the synthetic voice. Sounds for the FWS stall warning and for the port stall warning: airborne above 60 kt and below VSW (the red/black barber pole on the PFD; clears 3 kt above it), or at the flight model's stall-warning angle of attack (15° in the .acf). The FWS warning alone never sounds here because it requires alternate/direct law and this port always reports normal law without implementing alpha protection. |
| `pull_up_new` / `pull_up_old` | GPWS warning PULL UP, looped while active, 10–2450 ft RA airborne. Mode 1 (excessive descent rate): RA ≤ 1.3 × sink − 1940 ft below 1700 fpm sink, else ≤ 0.4 × sink − 410 ft (sink > 1000 fpm; 1 s low-pass, for 0.3 s, so that a gust does not count). Mode 2 (excessive terrain closure rate) is the last line behind the look-ahead below: the RA rate (0.5 s low-pass; divided by the time acceleration) stays inside the FBW mode-2 envelope for 2.5 s, with the gear up, below 1250 ft, or 775 ft with landing flaps or on an ILS. A normal approach over hills or an embankment before the runway does not reach it. Port of FBW A380 `LegacyGpws.ts`; FBW keeps mode 2 off because of an MSFS terrain artefact, X-Plane's radio altitude is the real terrain so it is on here. Silences the callouts; the stall warning has priority. The recording is chosen on the EFB (Settings > Sounds > GPWS / TAWS voice: New A380 / Old A380, saved in X-Plane's preferences folder as `A380X-XP12_efb.prf`) or with the command `a380x/xp12/aurals/gpws_voice_toggle`; switching while the warning sounds restarts it with the chosen recording. User-supplied recordings (`~/Downloads/airbus-a380-pull-up.mp3`, `old-airbus-a380-pull-up.mp3`). GPWS OFF and WXR/TAWS SYS OFF (MFD SURV) inhibit modes 1 and 2. |
| `pull_up_new` / `pull_up_old` (TAWS) | TAWS look-ahead **warning** (terrain inside the warning envelope ahead, about 30 s; see `docs/ND_TERRAIN.md`, "Terrain alerts"): the same looped PULL UP recording, OR'ed with the GPWS modes, as long as the warning lasts. The stall warning keeps priority. Not inhibited by GPWS SYS OFF (TERR SYS OFF or WXR/TAWS SYS OFF inhibit the look-ahead). |
| `terrain_ahead` (optional) | TAWS look-ahead **caution** (about 60 s ahead): "TERRAIN AHEAD" once at its start, then every 7 s while the caution lasts (EGPWS behaviour); not during the warning or the stall. **No recording is supplied**: with FlyByWire's pack the caution is silent unless you add one (below), without the pack the computer's voice says it. |
| SINK RATE, GLIDESLOPE, TOO LOW GEAR, TOO LOW FLAPS | The amber GPWS alerts, see "Amber GPWS alerts". |
| TRAFFIC | X-Plane's TCAS gives a traffic advisory: once, "TRAFFIC, TRAFFIC". Not on the ground, not below 500 ft RA (FBW), not with TCAS on standby. |
| AUTO BRAKE OFF | The autobrake lets go above 33 kt after a landing, with the memo AUTO BRK OFF and MASTER CAUT (FWS): once. Without a recording it is a single chime. Slower than that nothing is said. |
| single chime | Every new amber caution of the ECAM, also when MASTER CAUT is already lit; once. Cautions within 2 s of a chime share it, and a caution that goes and comes at its limit chimes at most every 20 s; both only until MASTER CAUT is pressed. A caution that waits for a later flight phase (take-off, landing) chimes when its text appears. It replaces the glareshield's two beeps. Also the FMS TIME MARKER with its aural option. |
| `crc_master_warning` | FWS CRC (continuous repetitive chime) while requested — it replaces the glareshield's old synthetic 640 Hz master-warning tone for those warnings. |
| `cchord` | FWS altitude alert: once (C-chord) or looped (continuous C-chord). |
| `triple_click` | FMA mode reversion, or a landing capability downgrade (`capability_downgrade` from the guidance, docs/AUTOLAND.md); rising edges, one click if both rise together. |
| `cavalry_charge` | A/P disconnect (FWS cavalry charge): one 1.2 s cycle for a voluntary disconnect with the sidestick button, repeated until acknowledged for an involuntary one; it replaces the glareshield tone for the A/P OFF master warning. Original synthesized sample (not from the supplied set). |
| `seatbelt_chime` | FASTEN SEAT BELTS sign comes on or goes out, by the switch or by its AUTO position (OVERHEAD_SWITCHES.md); not within 5 s of power-up. |

All aurals are FWS outputs: nothing plays while the FWS is unpowered, and requests that were already
active at power-up do not fire as edges (a CRC request does sound once powered).

The synthetic voice is one channel. Priority: STALL > PULL UP (GPWS / TAWS warning) > TERRAIN AHEAD >
MINIMUM > HUNDRED ABOVE > RETARD, TRAFFIC, AUTO BRAKE OFF > altitude callouts > V1, TOO LOW GEAR, TOO LOW
FLAPS, SINK RATE, GLIDESLOPE. STALL and PULL UP are loops that silence the voice; TERRAIN AHEAD and MINIMUM interrupt
a lower callout; the others wait for the current one and are dropped if they cannot start within 1 s.
The chimes are not part of it: they sound together with a voice.

## Amber GPWS alerts

Text in amber on both PFDs, below the attitude, and where there is a recording a voice. One at a time, the
most important one: the text says what the voice says. Limits from FBW's `LegacyGpws.ts`; what differs from
them (so that a normal flight stays quiet) is written with its reason at the top of `a380x_gpws.h`.

| Text | When (airborne, RA 10–2450 ft) | Voice | Switched off by (MFD SURV) |
|---|---|---|---|
| TOO LOW TERRAIN | Sinking without gear or landing flaps and too fast for that: gear up from 190 kt on below 8.33 × kt − 1083 ft, gear down from 159 kt on below 8.30 × kt − 1074 ft, at most 1000 ft (once below that speed, only from 8 kt more on). In the climb-out: a quarter of the height is lost again below 500–1000 ft. | – | GPWS |
| TOO LOW GEAR | Sinking, not in the climb-out: below 500 ft, below 190 kt, gear not down | once, and again after another fifth of the height | GPWS |
| TOO LOW FLAPS | Sinking, not in the climb-out: below 245 ft, below 159 kt, gear down, FLAPS lever below 3 | as TOO LOW GEAR | GPWS, FLAP MODE |
| SINK RATE | RA ≤ 0.61 × sink − 600 ft, sink > 1000 fpm: 1500 fpm below 315 ft, 2000 fpm below 620 ft. With gear and landing flaps silent up to 1300 fpm, 1500 fpm below 193 ft, from 1700 fpm on the same. None that begins below 50 ft. | every 1.5 s | GPWS |
| DONT SINK | In the climb-out or after a go-around more than 0.09 × RA + 7 ft lost again | – | GPWS |
| GLIDE SLOPE | Localizer followed for 4 s, gear down, below 500 ft (sinking: up to 1000 ft): 1.6 dots of the PFD's scale below the glide slope (0.46°), below 350 ft 2 dots (0.56°), for 2 s; not below 150 ft | softly once, and again when a fifth further off; below 350 ft loud, every 3 s | GPWS, G/S MODE |

* A condition counts after 0.5 s (GLIDE SLOPE 2 s); the text goes 1 s after it ended.
* A dot of the PFD's scale is one of X-Plane's needle, 0.28°. FBW's limit is 1.3 dots of about 0.4°: 1.3 of
  X-Plane's would warn in moderate turbulence.
* Climb-out: from the ground or a go-around to 1500 ft RA, for 150 s at most, or until gear and landing flaps
  are out for 15 s, the gear comes down again or the FMS is in its approach phase. It needs no flight plan.
* Nothing amber on the ground, without a valid radio altitude, during PULL UP, TERRAIN or STALL, in a replay
  or in the first 3 s after a load. WXR/TAWS SYS OFF switches all of them off.
* The memos GPWS OFF, TAWS FLAP MODE OFF and TAWS G/S MODE OFF say on the ECAM what is switched off.

## Where the sounds come from

| Sound | Source |
|---|---|
| Single chime | Made by our own code when the plugin starts (`a380x_chime.h`: 1000 Hz and its third harmonic, 0.9 s). |
| SINK RATE, GLIDESLOPE, TRAFFIC | Read at the start from the X-Plane that runs (`Resources/sounds/alert/` `sink.wav`, `glideslope.wav`, `tcas.wav`) and made as loud as the call-outs. Nothing of them is in this project or in the aircraft. |
| TOO LOW GEAR, TOO LOW FLAPS | Only in the FlyByWire sound pack. Without it the computer's voice; with the pack switched off the text alone. |
| AUTO BRAKE OFF | Only in the FlyByWire sound pack. Without it the single chime. |
| All others | The sample set above. |

With the FlyByWire sound pack installed and switched on (`docs/FBW_SOUNDS.md`) its recordings are taken for
the single chime, TRAFFIC, TOO LOW GEAR, TOO LOW FLAPS and AUTO BRAKE OFF. When they sound is decided here in
both cases.

### When a recording is missing or silent

The public aircraft may come with silent files in place of the call-outs, because nobody knows who recorded them. A file that
is silent counts as missing, and something else takes its place, in this order:

| Sound | First | Then |
|---|---|---|
| 1000, 500, 400, 300, 200, 100, 50, 40, 30, 20, 10, MINIMUM | X-Plane's own voice (`Resources/sounds/alert`) | the computer's voice |
| 2500, 2000, 90, 80, 70, 60, 5, HUNDRED ABOVE, RETARD, V1 | the computer's voice (X-Plane has none) | |
| TERRAIN AHEAD, TOO LOW GEAR, TOO LOW FLAPS | the computer's voice, only without FlyByWire's pack | |
| STALL, PULL UP | X-Plane's own horn and voice, looped, as loud as ours | silence, the text stays |
| CRC, C chord, triple click, cavalry charge, seat belts | made by our own code when the plugin starts (`a380x_chime.h`) | |

The computer's voice (`XPLMSpeakString`) cannot be cut off. So a spoken call-out is never interrupted by another one: MINIMUM
waits for its end, and what cannot begin within 1 s is dropped. Only STALL and PULL UP start at once. X-Plane also writes the
spoken words on the screen. `Log.txt` says how many sounds are stand-ins. Not yet heard in X-Plane.

A sound that nothing can replace is left out: the text on the PFD and the ECAM stays.

## Choosing the height callouts

flyPad, Settings > Aircraft Options / Pin Programs > Automatic Call Outs, saved as
`CONFIG_A380X_FWC_RADIO_AUTO_CALL_OUT_PINS` (a decimal bit field, FBW `AutoCallOuts.ts`):

| Bits | Height |
|---|---|
| 0 or 1 | 2500 ("Twenty Five Hundred" or "Two Thousand Five Hundred"; both play the one recording) |
| 2, 3, 4 | 2000, 1000, 500 |
| 5 | FBW's 500 ft glide deviation call; no function here |
| 6 … 9 | 400, 300, 200, 100 |
| 10 … 19 | 90, 80, 70, 60, 50, 40, 30, 20, 10, 5 |

* Nothing saved: every height is called and the page shows every height switched on (1048541).
* **Reset** on the page saves FBW's standard set (1032265): 2500, 1000, 400, 50, 40, 30, 20, 10 and 5.
* A height that is switched off passes silently. It does not delay or replace another height, and HUNDRED
  ABOVE, MINIMUM and RETARD are not affected.

## Adding the TERRAIN AHEAD recording

The TAWS caution has a sample slot but no recording. To hear "TERRAIN AHEAD" as you like it, put your own recording at

    plugins/A380XAvionics/sounds/cockpit/terrain_ahead.wav

in the installed aircraft: **mono, 16-bit PCM WAV**, 8–48 kHz, at most about 12 s (2 MB), ideally
about 1.5 s with no leading silence. It is read when the plugin starts (reload the aircraft or the
plugins after adding it). X-Plane's `Log.txt` line "A380X cockpit aurals: N/34 samples loaded" says
"optional terrain_ahead.wav not installed" while it is missing; 33 of 34 is the
complete set as supplied. The same line says when X-Plane's own voices were not found. Without it the
caution still shows on the PFD (TERRAIN, amber) and the NDs (solid yellow terrain, TERR pop-up).

## X-Plane's built-in alerts are muted

X-Plane plays its own alert samples (`Resources/sounds/alert`) for every aircraft, on top of the
aircraft's sounds. For the A380 these were old, non-Airbus duplicates of the FWS aurals above:
* stall horn, gear horn, fire bell;
* AP disconnect / AP fail, altitude alert;
* GPWS "pull up", "sink rate", "glideslope", "minimums";
* the radio-altitude callouts, TCAS, windshear and the seat-belt chime.

An aircraft replaces one by shipping a file with the same name in `<aircraft>/sounds/alert/`. Like
other X-Plane 12 airliners, the A380 ships a 10 ms silent WAV for each of these 32 alerts, so only
the A380's own aurals play. Run `tools/silence_xplane_alerts.py <aircraft folder>` with X-Plane
closed; `--check` reports the state and `--remove` deletes only its own files.

Not muted:
* Marker beacon and Morse ident tones (`dash_*` / `dot_*`): radio audio, not alerts.
* X-Plane's engine, airframe and system sounds.

X-Plane's warning logic (annunciator datarefs) is unchanged. The silent files are in the aircraft's folder;
the voices that this plugin takes from X-Plane come from X-Plane's own folder, so both work together.

## Texts without a voice

DONT SINK and TOO LOW TERRAIN have no recording: X-Plane has none, the FlyByWire sound pack as
`tools/fbw_sound_pack.py` prepares it has none, and none is synthesized.

## Packaged for later

`plugins/A380XAvionics/sounds/systems/ptu.wav` is a silent place holder for the future PTU simulation; nothing plays it yet.
