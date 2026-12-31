# FlyByWire and A330 sounds

From 2026-12-16 until the open beta of 2026-12-31 both sound sets lay in `output/A380X-XP12`, for the group's private proof
of concept. They were taken out for the public release: FlyByWire's pack has no permission from FlyByWire, and the A330-300
bank in `fmod/` belongs to Laminar Research. Neither may come back without their permission.

The installer adds them from each computer instead (`a3i_add_local_sounds` in `installer/core/a3i_core.c`). It skips the A330
bank when the repository has its own `fmod/` files.

| Sounds | Where the installer gets them |
| --- | --- |
| FlyByWire's A380X pack (main source, see `docs/FBW_SOUNDS.md`) | the folder `<X-Plane 12>/A380X sounds`, shared between the developers |
| Laminar Research's A330-300 (fills the gaps) | `Aircraft/Laminar Research/Airbus A330-300/fmod` of the same X-Plane 12 |

Both are optional: without them the installer says so in its Activity log and installs the rest. The aircraft then plays
its own computed set ([OWN_SOUNDS.md](OWN_SOUNDS.md)). With the A330 list and its bank in `fmod/` but without FlyByWire's
pack, X-Plane plays the controls of the list and our set leaves them out, so that nothing clicks twice.

## FlyByWire: `A380X sounds`

`files.txt` in that folder lists the files to copy, relative to the aircraft; they replace the repository's files of
the same name. Update downloads the replaced ones (about 55 small files) again and then copies the pack over them.

When FlyByWire's permission covers their audio, put the files into `output/A380X-XP12` instead. The folder is then no
longer needed.

## A330-300

The installer copies `Master Bank.bank` and `GUIDS.txt`, and `sounds/extra/A380X-XP12.snd` of the aircraft as the list
of what plays when, into the aircraft's `fmod` folder. It adds nothing if the bank lacks an event of the list (a later
X-Plane may rename them). `.gitignore` excludes `output/A380X-XP12/fmod/` so that the bank is not committed by accident.

What plays:
- rain on the windshield, flap and spoiler airflow, tyres from outside, crash / belly landing / ditching, cabin doors;
- windshear voices: `sim/cockpit2/annunciators/windshear_warning_systems` 1..4 predictive, 5 reactive ("WINDSHEAR");
- PRIORITY LEFT / RIGHT: `a380x/xp12/glareshield/priority` 1 / 2;
- about 470 cockpit controls that FlyByWire has no sound for, or that do not fit in its pack. Nine overhead levers are among them
  (NOSE, LOGO, WING, RWY TURN OFF, STORM, STBY COMPASS, EMER EXIT LT, EVAC, ELT): `tools/fbw_switch_clicks.py` keeps them out of
  FlyByWire's pack, so run it again after removing or replacing `fmod/`.

**Replacing it with custom sounds:** remove the `fmod` line from `.gitignore` and commit the A380X's own bank, `.snd`
and `GUIDS.txt` to `output/A380X-XP12/fmod/`. The installer stops adding the A330's as soon as the repository has
files there.

## The Lua helper

With the FBW pack installed, the installer copies `sounds/extra/A380X_fbw_sounds.lua` to
`Resources/plugins/FlyWithLua/Scripts`. It feeds the wipers, windows, cabin calls, seats, tables and EVAC horn to the
pack, and turns the two loudspeaker knobs to 0 so the plugin's own beeps do not play over FlyByWire's chimes.

It uses the knob commands. Do not write to `a380x/xp12/glareshield/volume_left` / `volume_right`: the plugin
registers them without the pointer their write function needs, so a write crashes X-Plane.

## Not yet verified

The reactive WINDSHEAR and the PRIORITY voices used to play from the sound pack. Here they play from the A330's bank,
and have not been heard in X-Plane that way.
