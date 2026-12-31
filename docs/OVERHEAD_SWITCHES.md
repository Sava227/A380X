# Overhead toggle levers: SEAT BELTS, NO MOBILE, STROBE and their neighbours

## In the cockpit

| Lever | Positions, bottom to top | What it does |
| --- | --- | --- |
| SEAT BELTS | OFF / AUTO / ON | AUTO lights the signs with an engine running (N1 above 10 %) while the slats are out (19° or more) or a main gear is down and locked. The chime, the SEAT BELTS memo and the checklists on the ECAM and the flyPad follow the signs. |
| NO MOBILE | OFF / AUTO / ON | The NO MOBILE memo appears at ON. |
| STROBE | OFF / AUTO / ON | AUTO: dark on the ground, flashing in the air. |
| BEACON, NAV, WING, RWY TURN OFF, STORM | OFF / ON | |
| LAND | OFF / ON | All landing lights. |
| NOSE | OFF / TAXI / T.O | |
| LOGO | OFF / AUTO / ON | |
| STBY COMPASS | OFF / ICE IND / STBY COMPASS | |
| EMER EXIT LT | OFF / ARM / ON | |
| EVAC | CAPT / CAPT & PURS | Position only, no system behind it. |
| ELT | TEST-RESET / ARMED / ON | Position only, no system behind it. |

Click the upper half of a lever to go one position up, the lower half for one down, or turn the mouse wheel. BEACON and NAV change
over with each click. Every step makes one click sound (below).

Keys and buttons (X-Plane's keyboard and joystick settings):

| Lever | Commands |
| --- | --- |
| STROBE | `a380x/xp12/elec/lights/strobe_up`, `strobe_down`: one position. X-Plane's own `sim/lights/strobe_lights_on`, `_off` and `_toggle` move the lever to ON or OFF. |
| SEAT BELTS, NO MOBILE | X-Plane's own `sim/systems/seatbelt_sign_toggle` and `no_smoking_toggle`; the lever shows whatever they set. |

## Datarefs

| Dataref | Values |
| --- | --- |
| `sim/cockpit2/switches/fasten_seat_belts`, `sim/cockpit2/switches/no_smoking` | 0 OFF, 1 AUTO, 2 ON. X-Plane's list calls them "boolean", but they hold three positions (Laminar's MD-82 uses them so). |
| `a380x/xp12/elec/lights/strobe_switch` | int, writable: 0 OFF, 1 AUTO, 2 ON. `sim/cockpit2/switches/strobe_lights_on` is the lamp: on or off. |
| `a380x/xp12/cockpit/evac_capt` | int, writable: 0 CAPT, 1 CAPT & PURS (two positions as in FlyByWire; the third one had no legend). |

## What was wrong

The export took the two signs for on / off switches and keyed the levers on 0, 0.5 and 1. X-Plane extrapolates past the last key:
with the sign ON (2) the lever stood 68 degrees off the panel normal, flat on its own label. AUTO looked like ON, and the plugin
treated AUTO as ON (memo, checklist, chime, presets). STROBE had an AUTO label but no AUTO. EVAC had a middle position without a
label. The click areas of seven levers stayed at one end of the travel, up to 36 mm from the lever.

## Plugin

* `a380x_signs.h`: the positions and FlyByWire's rule for AUTO (`A380_Cockpit_Behavior.xml`). `a380x_fws_adapter.inc` applies it once a
  frame and gives the lit sign to the memo, the checklists and the chime (`a380x_aurals.inc`); `a380x_efb.c` applies it to the same
  values for the flyPad's checklists. The dataref stays the switch.
* STROBE (`eln_strobe()` in `a380x_elec_adapter.inc`): the lever decides, `strobe_lights_on` is written from it every frame, as NOSE does
  it with the taxi light. A change that did not come from the lever (X-Plane's commands, a hardware switch, another plugin) moves
  the lever to ON or OFF.
  * Replay: nothing is written, X-Plane plays the recorded lights; afterwards the lever is where it was.
  * New flight: X-Plane sets its lights in the first frames. For 90 frames that does not move a lever that stands at AUTO.
  * Plugin off: nothing is written, X-Plane's strobe switch works as in any aircraft. The levers on the plugin's datarefs (STROBE, NOSE,
    LOGO, WING ...) then show OFF.
* flyPad presets: STROBE AUTO, SEAT BELTS ON and NO SMOKING AUTO after a power-up, STROBE ON for the take-off, as in FlyByWire.
* The adapter's tables hold 256 datarefs and 32 commands. One name too many is counted, written to Log.txt once
  ("too many names for the tables") and fails `test_elec_adapter`; it was dropped silently before.

## Aircraft files

Run on the aircraft folder with X-Plane closed, in this order. Every tool changes text lines only and changes nothing in a second run;
the last three take `--dry-run`.

| Tool | Files | What it does |
| --- | --- | --- |
| `tools/light_switch_animations.py` | panel, clicks | NOSE and LAND the right way round (already done in the published aircraft; needed after a new export) |
| `tools/sign_switches.py --aircraft <aircraft>` | `panel_a380_cockpit_ovhd_knobs_4k.obj`, `a380x_cockpit_controls.obj` | the levers' authored poses on 0 / 1 / 2, an equal key beyond each end so that no value pushes a lever past its stop; the clicks of the table above; the click areas move with their levers |
| `tools/fix_apu_switch_travel.py --aircraft <aircraft>` | the same panel and clicks objects, `decal_a380_pushbutton_decal.obj` | APU MASTER SW stays level while the APU starts (`APU_starter_switch` = 2 pressed its cap 1.1 mm into the panel) |
| `tools/fbw_switch_clicks.py --aircraft <aircraft>` | `plugins/A380XAvionics/sounds/fbw/events.txt` | the click sounds (below) |

A new export already has the three positions (`config/animation_datarefs.json`, `config/cockpit_controls.json`: `switch_range`), without
the moving click areas: run the tools on it as well, and after any tool that builds `a380x_cockpit_controls.obj` anew from an export or
an older copy.

Plugin and objects belong together. A plugin older than 2026-12-23 has no `strobe_switch`: the STROBE lever stays at OFF and its click
does nothing. The new plugin with the old objects lays SEAT BELTS on its label whenever a preset switches it ON.

## Click sounds

Two sources click for the levers, each lever in one of them only:

* X-Plane's own sound engine, with the list `fmod/A380X-XP12.snd` (A330_SOUND_FILL.md): NOSE, LOGO, WING, RWY TURN OFF, STORM,
  STBY COMPASS, EMER EXIT LT, EVAC and ELT, on their commands `..._up` and `..._down`.
* The FlyByWire sound pack, private (FBW_SOUNDS.md) and not part of the published aircraft: STROBE, BEACON, NAV, LAND, SEAT BELTS and
  NO MOBILE. Its `lswitch` event clicked on X-Plane's toggle commands, which STROBE and the signs do not use any more.
  `tools/fbw_switch_clicks.py` replaces the lever lines by one line per lever that listens to its value, at the lever's place, so
  keys, hardware switches and the flyPad's presets click as well. A lever that the list above already clicks gets no line. For 3 s
  after a load or the start of a new flight, when X-Plane sets its switches, nothing clicks.

The pack then has 705 controls, or 714 in an aircraft without that list. A plugin before 2026-12-23 takes 720 and refuses the whole
pack with one more; the new one takes 800. The tool writes nothing above 720, so the changed text works with either plugin: an older
one plays every lever except STROBE. Run the tool again after building a new pack or changing `fmod/`.

## Tests

* `test_elec_adapter.c`: STROBE by lever, commands, X-Plane's switch and another plugin, on the ground and in the air, pause, replay, new
  flight, plugin off and on, presets, cold & dark, full tables. `test_part_signs.c`: the rule for AUTO. `test_efb_adapter.c`,
  `test_efb_render.c`: the flyPad ticks SEAT BELTS by the lit signs. `test_fbw_sound.c`: a full
  table of controls, one click per step. `test_fbw_sound_adapter.c`: no click at the start of a new flight.
* `tools/test_sign_switches.py` and `test_fix_apu_switch_travel.py`: positions, stops, click areas. With `A380X_AIRCRAFT=<aircraft>`
  the first one also checks every lever of that aircraft: no value may turn one further than 55 degrees.
* `tools/test_fbw_switch_clicks.py` (with `A380X_AIRCRAFT` also: every lever of that aircraft has one sound source, not two),
  `test_cockpit_controls.py`, `test_validate_aircraft.py`.
