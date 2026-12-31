# How the running engines look

Fan, spinner, nod on the pylon and the two vapours that X-Plane does not draw by itself. Materials, reversers and the engine
geometry are in [ENGINE_VISUALS.md](ENGINE_VISUALS.md), the speed of the fan (N1, wind, windmilling) in
`native/avionics/a380x_eng_fan.h`, the nod in [CONTROL_ANIMATION_NOTES.md](CONTROL_ANIMATION_NOTES.md).

## Why

A fan of 24 blades repeats every 15 degrees. Turned by more than half of that from one picture to the next it seems to stand
still or to run backwards. At 30 pictures a second this starts at 37.5 rpm (1.3 % N1); at idle (565 rpm) the fan turns by 113
degrees a picture, at take-off power by 564. The edges and lights of the blades repeat up to four times within those 15 degrees: in
steps of 5.5 degrees a third of what moves in the picture already runs backwards, and the fan flickers more than it turns. So the
blades are drawn only while they can be followed.

## What is shown when

| fan speed | blades | in front of them | spinner |
| --- | --- | --- | --- |
| below 30 rpm | drawn | nothing | sharp, turns with the blades |
| 30 to 150 rpm | drawn, never more than 3 degrees a picture | from 40 rpm on a veil that thickens in 15 steps | mark smeared by 10, from 120 rpm by 30 degrees |
| above 150 rpm (5.2 % N1) | not drawn | one disc | smeared by 30, from 350 rpm by 75, from 900 by 180, from 1,700 all round |

The mark never turns by more than 50 degrees a picture, so it is seen turning in the right direction up to about 1,700 rpm
(59 % N1) and is a ring above that. Each engine has its own largest step (0.7 degrees apart, the blades 0.1) and its own first
angle: four engines never turn in step. The limits have a hysteresis; a steady speed does not flicker between two of them.

**From one spinner to the other.** The sharp spinner hangs on the blades. As soon as these have to stay behind the fan, on a slow
computer already below 30 rpm, the spinner with the mark smeared by 10 degrees takes over, or the mark would slow down. On the way
back the mark is by then somewhere else than the blades. It is led to the nearest of the 24 blades, by at most a third of
its own step in each picture, and only then the sharp spinner returns: all blades are alike, so nothing jumps.

**When something is missing.** Without the plugin, with the plugin switched off or while the fan datarefs are missing all values
are 0: blades and sharp spinner, as before this feature. With objects from before this feature nobody reads `fan_blur`: the plugin then
turns blades and spinner together in the large steps of the mark, or the whole fan would creep at power.

## Datarefs (read-only, float[4], engine 1 to 4 from the left)

| `a380x/xp12/eng/` | |
| --- | --- |
| `fan_blur` | 0 blades only, 1..15 veil, 16 disc only |
| `fan_mark_level` | 0 sharp spinner of `a380x_fans.obj`, 1..5 smeared spinner of `a380x_fan_blur.obj` |
| `fan_mark_deg` | angle of the smeared spinner and of the disc |
| `intake_mist` | 0..1, mist in the intake |
| `start_vapour` | 0..1, white vapour at the nozzle after the light-up |

The plugin also writes the angle of the blades (`sim/flightmodel2/engines/prop_rotation_angle_deg`), as `a380x_eng_fan.inc` did
before it, and only while that file has the override. Code: `a380x_engine_looks.h` (no X-Plane calls), `a380x_engine_looks.inc`.

## The disc

`tools/build_engine_looks.py` draws it from nine radii: place on the shaft, opacity, mean direction it faces, brightness, metal and
gloss. The numbers were fitted until the picture came closest to the average of 24 positions of the real fan, from 14
directions in 6 lights, and for both ways X-Plane may blend: into the surface data before the light, or on top of the
finished picture. From 0.9 m on the disc is as good as opaque, because the vanes behind the fan are bright and stand still: 3 % of
them already show as spokes in a fan that turns. From the average (four views in four lights) the picture differs by 17.5 of 255, as
much as one still position of the blades does, and it has less standing stripes than the average itself (7 against 16 % of the
brightness). A second sheet 10 cm behind the disc faces aft, for a watcher behind the engine.

Plain alpha, no `BLEND_GLASS` (glass is lit without the shadow of the nacelle), and no shadow of its own (`GLOBAL_no_shadow`). The
default Boeing 737-800 of X-Plane 12 uses the same means: a separate alpha object with two discs, shown and hidden by speed.

## Liveries

The smeared spinner is made from the paint of the aircraft: `image-034.png` and the metal and gloss in
`a380x_fan_material_gloss.png` are unrolled around the shaft and smeared. The mark is paint on a dark metal, so it is the light that
comes back that is smeared, not the picture; otherwise the mark would lose a quarter or more of its light when the spinners change.
Five liveries bring their own fan texture and get their own `a380x_fan_blur.png` beside it, also with their colour of the
blades; Qatar Airways has its own metal too and gets `a380x_fan_blur_material_gloss.png` as well. For a livery that is added later:

    python3 tools/build_engine_looks.py --liveries <aircraft> <output folder>

Until that is done the plugin keeps the sharp spinner of such a livery (own `image-034`, no `a380x_fan_blur`) and says so in
Log.txt, because the standard smeared one would show another mark. A livery without own fan texture needs nothing.

## The nod

The plugin publishes how each engine nods and sways on its pylon (`wobble_pitch_deg`, `wobble_yaw_deg`), about 0.2 degrees after a bump.
The six engine objects now follow it: 318 parts, two rotations right behind the bones of the wing, about the point of the pylon at
the front spar. 1 degree lifts the lip of the intake by 13 cm.

The pylons reach up to 7 m behind that point. Nodding as a whole their ends would dive into the wing or hang below it, by 18 cm at
the limit of 1.5 degrees. So the tool cuts each pylon at the front spar: the part ahead nods, the part behind stays with the
wing. The part ahead goes on for 10 cm inside the other one, so no gap opens between them.

## Vapour

`a380x_engine_vapour.obj` has no triangles, only eight emitters; the look is in `a380x_engine_vapour.pss`.

- **Mist in the intake:** the air expands into the fan and cools by up to 18 degrees; damp air then shows its water. Needs more than
  about 75 % N1 and damp air: at 97 % N1 it begins at about 63 % humidity, is half there at 80 % and thick in rain (which counts
  as saturated). The speed of the aircraft warms the air again: in rain 0.9 when standing, 0.6 at 140 kt, 0.4 at 180 kt. X-Plane
  gives the humidity at sea level, therefore nothing above 900 m over the ground unless it rains. About 7 soft pictures of 3 m at
  a time and engine, each comes and goes within a third of a second.
- **Start:** white vapour of the first fuel for about 7 seconds, faint in warm air and from a warm engine. Not when the aircraft
  appears with running engines: for 5 seconds after a new flight or another airport no light-up counts. X-Plane's particles go through
  walls, so wind that blows from the engine to the fuselage weakens it from 3 m/s on and stops it at 4.5; other winds do not matter.

X-Plane itself draws heat, smoke, contrails, water spray, dust and wing mist. The engine points of the `.acf`, where they are taken to
start, stand 1.3 m above the nozzles of the outer engines: `_engn/<n>/_exhaust_os_xyz` (feet, up and aft) puts the start at the core
nozzles. X-Plane's piston and turboshaft aircraft use that offset; for jets it is not confirmed in the simulator yet.

## Building

    python3 tools/build_engine_looks.py <aircraft> <output folder>
    python3 tools/build_engine_looks.py --acf <aircraft>/A380X-XP12.acf <output folder>/A380X-XP12.acf

Then copy the output over the aircraft; or give the aircraft as output folder too, with X-Plane closed. **Before**
`tools/share_obj_animations.py`: engines this has simplified are refused, unless they have the looks already. Everything is
worked out before the first file is written, and a second run changes nothing, before and after the sharing. Looks of an earlier
version of the tool are replaced as long as the objects are not simplified. After a new export of the engines the counts in `PARTS`
have to be checked; the tool refuses objects it does not know and says which part.
The new objects have the flags 0 in the `.acf`: outside, no shadow of their own, as X-Plane's own fan discs.

As the very last step on the objects, the second line for the four that are not in its list:

    python3 tools/share_obj_animations.py --aircraft <aircraft>
    python3 tools/share_obj_animations.py --write <aircraft>/objects/exterior/wings/a380x_{fans,pylons,fan_blur,engine_vapour}.obj

The way back: the six objects and the `.acf` from before. The new files then do nothing.

Plugin and objects belong together, but each works with an old version of the other one: see "When something is missing".

## Cost

| | triangles, four fans | draws |
| --- | --- | --- |
| before, at every speed | 99,040 | 8 |
| standing, below 30 rpm | 99,040 | 8 |
| 30 to 150 rpm (some seconds of a start or a run-down) | 76,032 to 88,320 | 8 to 24 |
| above 150 rpm: idle, taxi, flight | 10,112 | 8 |

Textures: 512 x 1024 and 256 x 1024 for the disc, 256 x 256 for the vapours: 1 MB of video memory, 4.5 MB when X-Plane does not compress. They
are small enough to be the same in the 2K set ([TEXTURES.md](TEXTURES.md)). The nod and the new objects add about 390 animations to
the 6,800 of the whole aircraft, 210 when `share_obj_animations.py` also goes over the four that are not in its list (see
Building). The vapours cost nothing while their value is 0: then nothing is emitted.

## Tests

- `test_part_engine_looks.c`: at every speed and at 5 to 144 pictures a second the shown fan never turns backwards and what moves in it
  moves forwards, no flicker, starts, hung starts and run-downs with even and uneven pictures without a jump of blades or mark, bad
  numbers, mist and vapour over weather and power, vapour never in the cabin.
- `test_part_engine_looks_adapter.c`: missing datarefs, pause, plugin switched off, what is published, a new flight with running engines, wind,
  objects of an older version, liveries that paint their own fans. `test_part_eng_wobble_adapter.c`: the nod at a new flight, with a broken
  value, with the plugin switched off.
- `tools/test_engine_looks.py`: a second run, looks of an earlier version, simplified objects, what is refused, the `.acf`; with
  `A380X_AIRCRAFT=<aircraft>` on the real objects, before or after the change, also simplified: one picture for each of the 102 values,
  sharp and smeared spinner in one place, of one shape and brightness, every part nods with its own engine, the pylons are whole, the paint
  of every livery, the emitters, the grammar of the `.pss`.

## Not built, and why

- Contrails, heat, spray, dust, wing mist: X-Plane draws them.
- Vortex of the nacelle strakes, wing tip vortices: the path over the wing can only be tuned in the simulator.
- Glow in the tail pipe: the plug hides the turbine. Dirt: the liveries own the paint.
