# Our own controls and systems, computed

The aircraft for everybody may not hold FlyByWire's recordings or Laminar's A330 sound bank. So that its cockpit is not
silent, this project has a sound set of its own: 119 short WAV files (4.8 MB) and the text that says what plays when, in
`native/avionics/sounds/own`, installed as `plugins/A380XAvionics/sounds/own`. `tools/build_own_sounds.py` computes all of
it. No recording is in it, and no sample or curve was taken from one (GPL-3.0-or-later, like the source).

## Which sounds play

| In the aircraft | Controls and systems | Engines and air |
| --- | --- | --- |
| FlyByWire's pack (`sounds/fbw`, [FBW_SOUNDS.md](FBW_SOUNDS.md)) | the pack, exactly as before; our set is not even read | the pack, [ENGINE_SOUND.md](ENGINE_SOUND.md) |
| no pack, or one whose text cannot be read | our set | the plugin's own computed engines |
| no pack, but the A330 list and its bank in `fmod/` ([A330_SOUND_FILL.md](A330_SOUND_FILL.md)) | our set without the controls that X-Plane plays from that list | the plugin's own computed engines |
| none of them | silence, one line in Log.txt | the plugin's own computed engines |

Log.txt says which: `A380X sounds: our own computed set plays, FlyByWire's pack is not in this aircraft: ...`, with the
number of controls and, with the A330 list, how many of them are left to it. The volume sliders of the flyPad and
`a380x/xp12/sound/fbw_enabled` work for both sets.

Call-outs, warnings and chimes are not in this set: [COCKPIT_AURALS.md](COCKPIT_AURALS.md).

## What is in it

- About 1090 controls: the buttons, covers and circuit breakers of the overhead panel, FCU, EFIS, keyboards, radio panels,
  selectors, levers, engine masters, fire handles, windows, tables, hand rests, compartments and the cabin doors.
- Systems: avionics fans, air outlets, packs, electric hydraulic pumps, contactors, APU, flap drive, landing gear with its
  locks and the air around it, wipers, cockpit door, seat motors, cabin calls, evacuation horn, ground horn.
- The clicks of the ELEC panel (`elec_*.pcm`) and the low seat-belt chime (`cockpit/seatbelt_chime.wav`).

A cover makes one sound when it leaves its place and another where it arrives, a button one going in and one coming out.
Every click has two to six takes, so that no two presses are alike.

Not in it: touch screens (they are glass), the windows that pop up, the shades and bins of the cabin, rain, tyres and
crashes. The engine levers and the ELEC panel have players of their own.

## Making it again

```
python3 tools/build_own_sounds.py                        # writes the set
python3 tools/build_own_sounds.py --check                # compares, writes nothing
python3 tools/build_own_sounds.py --controls <aircraft>  # reads the click areas of the cockpit object again
```

Every run gives the same files; on another kind of processor the last digit of a sample may differ, `--check` allows that.
`tools/own_sound_controls.txt` lists the controls with their place. Make it again when the cockpit gets new ones: only the
controls in that list have a sound.

The text has the format of FlyByWire's pack (`tools/fbw_sound_pack.py`) and four words more: a source that follows another
one slowly (`lag`), `FILL` (X-Plane plays this where the A330 list is in use), and controls that set off (`rise`, `fall`) or
arrive (`top`, `bottom`).

## Levels

Computed for the captain's seat with the player's own gains, weighted roughly like an ear (dB below full scale):

| | Our set and our engines | FlyByWire's pack |
| --- | --- | --- |
| systems on the ground, packs running | -43 | -37 |
| four engines at idle | -33 | -39 |
| four engines at take-off power, 150 kt | -18 | -29 |
| clicks: half of them are below | -36 | -32 |
| the loudest click of a button | -24 | -15 |

Buttons of the overhead panel (-24) are clearly above idling engines, keyboards (-34) are about as loud as these, and at
take-off power mainly the levers are heard. The levels in the text are final: the make-up gain that raises FlyByWire's quiet mix is
off for our set. The highest peak of a file is -0.5 dB, the loudest sound in the seat reaches 0.87 of full scale. All 12
running sounds go on without a step where they begin again.

## Tested, and not

Tested on a pretended X-Plane (`test_part_own_sound.c`, `test_fbw_sound.c`, `tools/test_build_own_sounds.py`,
`tools/test_public_sounds.py`):
- every control of the list makes its sound once when it is used; with the A330 list X-Plane's are left out;
- with FlyByWire's pack nothing changes: the installed version's player and this one gave the same 3,858 pictures of sound,
  number by number, with the real pack, with our set beside it and without;
- every name is one that X-Plane lists or that the aircraft's plugins made on the test bench;
- a finished aircraft was converted with `tools/public_sounds.py`, and nothing private was left.

Not yet: nobody has heard this set in X-Plane. How it sounds, and whether a click is too soft or too loud beside the
engines, only a flight can tell.
