# Taxi camera (ETACS)

The A380's External and Taxiing Aid Camera System: a camera under the belly, behind the nose gear, and one in the leading
edge of the fin. A pilot sees both pictures on his PFD, or everybody sees them on the SD. The plugin part is
`native/avionics/a380x_etacs.h` (no X-Plane calls) and `a380x_etacs.inc`, the part in the aircraft file
`tools/etacs_camera.py`. It is tested against a mock X-Plane; nothing here has run in X-Plane yet, so
[one test in the simulator](#the-test-in-the-simulator) is still to be done.

## What the pilot does

| | |
|---|---|
| On his own PFD | **TAXI** on the EFIS control panel, on the ground up to 60 kt. The cameras cover the upper part; the lower part with flaps, trim and memos stays. TAXI again brings the attitude back. |
| On the SD | **VIDEO** on the ECAM control panel, on the ground and in flight. The tab TAXI is the one that works; the cockpit door and cabin cameras (CKPT, CABIN) are not simulated. |
| Above 60 kt, or in the air | The selection on both PFDs is dropped and does not come back by itself: the PFD never changes during a take-off or landing roll. Press TAXI again after landing. |
| Off for good | flyPad, Settings, X-Plane Options: **Taxi Camera**. It is on at first. |

Keys and buttons can be bound to `a380x/xp12/efis/captain/taxi_toggle`, `a380x/xp12/efis/first_officer/taxi_toggle` and
`a380x/xp12/ecam/sd/video`.

**What the marks mean.** They lie on the ground, so they only fit while the aircraft stands on it. The two magenta squares
are 5 m beside the nose wheels. The two magenta brackets beside the wing gear are 11.5 m from the centre line: when they lie
on the edges of a 23 m taxiway, the aircraft is in its middle and the outer tyres are 4.4 m from the edge. The box in the
corner is the ground speed, `XX` in amber without navigation data.

**What the screen shows when there is no picture**

| | PFD | SD |
|---|---|---|
| The first second, at most 20 s | PLEASE WAIT | PLEASE WAIT |
| An external view (X-Plane then draws no panel, so no picture either) | the normal PFD | COCKPIT VIEW ONLY |
| No picture for 20 s, an aircraft file without the camera, or switched off on the flyPad | the normal PFD with ETACS NOT AVAILABLE in amber | NOT AVAIL |

The rule behind it: **only a live picture, or a wait of at most 20 s on the ground, may cover the attitude.**
`test_part_etacs_adapter.c` checks it picture by picture in every state and on every way into it.

## How it works

X-Plane gives plugins no second view of the world, but it has a panel instrument that is one: `EFIS_camera`. Ours is 640 x 640
pixels in a part of the 3-D panel that no cockpit surface shows, `(192, 552)` to `(832, 1192)`.

1. While a display shows the cameras, the plugin writes the camera's position, angles and lens every frame, before X-Plane
   draws. The one instrument looks in turn from the belly and from the fin.
2. X-Plane may show a new position one or two frames late, so the plugin waits `hold_frames` frames. Then it copies the rows that
   are needed (174 of the belly, 442 of the fin) out of the panel with `glCopyTexSubImage2D`, and turns the camera. At 30 fps that
   is five pictures a second of each view.
3. X-Plane draws the panel twice, a day and a lit texture. Which of them has the picture is found by reading three rows of
   pixels from both, when the cameras start and every 5 s after that. A picture varies along a row, or all three rows are
   bright (fog). What is left when the instrument draws nothing (no electrical power for it, for example) is even along each
   row and dark: `Panel.png` still has the frame of the retired flyPad target there. By day that is no picture; by night it may
   be one, once the cameras have shown that they work.
4. The displays draw both pictures and over them our own aircraft, which the instrument very likely leaves out: ready-made
   pictures of the fuselage, of the wings in nine flap positions, and of the nose gear in 29 steering angles. They follow the
   real flaps and the real nose wheels. Then the marks and the ground speed.
5. Two seconds after the last display has stopped showing them, `camera_shown` becomes 0 and X-Plane no longer draws the
   instrument. It reads 0 as well when the plugin is missing or disabled.

**Cost.** Switched off, or not shown: one dataref a frame (are we on the ground) and nothing in the panel callback. Shown: X-Plane
draws a second, small view of the world every frame. How much that takes depends on the airport and on the graphics settings; it
is the same for one display or for all three. Reading back three rows of pixels makes the graphics card wait for a moment, every
5 s. The pictures of our own aircraft are 7.3 MB, read once, with the first picture.

**Night.** The picture is as dark as the world is; only what X-Plane lights, such as apron and taxiway lights, is seen. Our own
aircraft gets darker with the outside light. The camera lights of the real aircraft (with RWY TURN OFF) and their pools of light
are not drawn. When TAXI is pressed for the first time on a completely black night, the picture cannot be told from a dead
camera: PLEASE WAIT for 20 s, then the normal PFD, and the picture as soon as anything outside gives light.

## Datarefs

| `a380x/xp12/etacs/...` | | |
|---|---|---|
| `camera_shown` | read only | 1: a display shows the cameras, the panel draws the instrument |
| `state` | read only | 0 off, 1 wait, 2 picture, 3 paused (no panel), 4 not available |
| `hold_frames` | 1 to 6, at first 3 | frames with the same camera position before the picture is copied |
| `pass` | 0, 1, 2, at first 0 | copy from: 0 the pass with the picture, 1 the day texture, 2 the lit texture |
| `overlay` | 0, 1, at first 1 | our own aircraft over the picture |
| `fov` | 20 to 150, at first 79.4 | the camera's field of view in degrees |

The last four are for the test below. They go back to the first values when X-Plane starts.

**Log.txt** has one line for each aircraft: `A380X ETACS: pictures after 0.4 s (panel pass 2, 640 x 442 pixels, own aircraft
drawn)`, or the reason why there are none: `X-Plane does not offer <dataref>`, `this aircraft file has no camera instrument`, or
`no picture for 20 s` with what the plugin saw in both passes (mean and variation of the pixels) and the daylight.

## The test in the simulator

Stand on the yellow centre line of a taxiway by day, engines running or on external power, DataRefTool open. Press TAXI on the
captain's side. Look at one point after the other; the first four each have a value to turn when something is wrong.

1. **Is there a picture?** Yes: read in Log.txt which pass it is and go on. No (PLEASE WAIT, after 20 s ETACS NOT AVAILABLE): set
   `pass` to 1, then to 2. Still black, or with 1 only the panel's dark blue background: take the line `BUS_SRC 1` out of
   `PANEL_GROUP` in `tools/etacs_camera.py`, run the command [below](#putting-it-into-an-aircraft) again and load the aircraft
   again.
2. **Is the belly on top and the fin below, without flicker?** Swapped or flickering: set `hold_frames` to 4. Fine: try 2, then 1,
   and keep the smallest number that stays fine while the aircraft turns; the pictures then follow each other faster.
3. **Is the picture whole?** When it fills only the upper right of each view, X-Plane means the lower left corner with `POS`: write
   `ETACS_CAMERA_POS = ETACS_CAMERA_RECT[:2]` in `tools/avionics_panel_layout.py`, run the command again, load the aircraft again.
4. **Does everything fit?** The nose wheels stand on the yellow line; on a 23 m taxiway the brackets lie on its edges. When
   X-Plane's picture is too large or too small, change `fov` until they do: it changes that picture only, not the marks and not our
   aircraft. A few pixels are normal, because the marks stand still on the screen while the aircraft gets lower with its weight.
5. **Is our aircraft in it twice?** Set `overlay` to 0. When X-Plane's picture shows our fuselage by itself, leave it at 0.
6. **Do the wheels and flaps move?** Turn the nose wheels to both sides, set the flaps to 1 and to FULL, and compare the picture
   with the outside view.
7. **What does it cost?** Note the frame rate with TAXI off and on, at a small and at a large airport. With TAXI off it must be the
   same as before the update: a hidden instrument should cost nothing.
8. **Night.** The same place at midnight, with and without the aircraft's lights: what can be seen, does the attitude come back
   when it should?
9. **External view and back.** With the PFD in a window of its own: in the external view it shows the attitude, back in the
   cockpit the cameras within a second.
10. **Roll.** Accelerate through 60 kt with TAXI on: the attitude comes back on both sides and stays after slowing down.
11. **Windows** (OpenGL through Zink): points 1 to 5 again.

A value that turns out better becomes the first value in `etacs_init()` of `a380x_etacs.inc`.

## Putting it into an aircraft

The plugin and the aircraft file belong together, but nothing breaks when only one of them is new. A new plugin in an old aircraft
says ETACS NOT AVAILABLE. With an old plugin in a new aircraft, or without one, the instrument stays hidden, because nobody sets
`camera_shown`.

```
python3 tools/etacs_camera.py --check    "<aircraft folder>"                     what would change, nothing is written
python3 tools/etacs_camera.py            "<aircraft folder>" "<empty folder>"    only the changed files, into another folder
python3 tools/etacs_camera.py --in-place "<aircraft folder>"                     changes the aircraft itself
```

It changes `A380X-XP12.acf` (the group `A380 ETACS CAMERA` in the 3-D panel and five values of the camera), the tooltips of the two
TAXI keys in `a380x_cockpit_controls.obj`, and adds `cockpit/EFIS`, `cockpit_3d/EFIS` (the size of the instrument and empty artwork)
and `plugins/A380XAvionics/etacs` (our own aircraft). A second run changes nothing. X-Plane and Plane Maker must not have the
aircraft open. A full build (`build_fcu_panel.py`, `build_development_aircraft.py`) makes the same files, and
`validate_aircraft.py` accepts exactly this one instrument in the panel and checks that its files are there and that no cockpit
surface shows its place.

## The pictures of our own aircraft

```
python3 tools/etacs_overlay.py "<aircraft folder>" native/avionics/etacs         makes them, about a minute
python3 tools/etacs_overlay.py --show native/avionics/etacs look.png             to look at them
```

The tool draws the aircraft's own objects with their textures from the two camera positions. All paint becomes plain white, so no
airline's name or colours are in it; it is the same picture for every livery. Make them again after a change of the exterior model.
A pixel is a unit of the PFD, about as sharp as the camera's own picture. The files (`A3OV`) hold a size, the number of pictures,
their place, and the pixels as they are; `a380x_etacs_overlay_read()` and the tool describe them. When one is missing, only that part
of our aircraft is missing on the screen.

## Where the numbers come from

The layout of the PFD and of the SD page, the marks and the 60 kt limit come from the text and the figure on page 3 of the NTSB's
safety recommendations A-12-50 and -51. The two camera positions were fitted to that figure with our own model:

| | Object axes (x left, y up, z forward), m | Pitch | Rows of 640 |
|---|---|---|---|
| Belly | 0, -1.71, 22.0 | -17.1 | 174 |
| Fin | 0, 15.0, -27.35 | -34.6 | 442 |

The field of view is 79.4 degrees across and up. The squares stand 5 m beside the axle, which is what they are said to mean; in the
figure they are at 5.45 m.

## Tests

| | |
|---|---|
| `native/avionics/test_part_etacs.c` | positions, sequence, states, which pass, window pixels, the files |
| `native/avionics/test_part_etacs_adapter.c` | the whole X-Plane side with a painted taxiway in front of a mock camera; with a second argument (`native/avionics/etacs`) it writes pictures of the PFD and the SD to look at |
| `test_pfd_render.c`, `test_xpkit_nd_input.c`, `test_sd_adapter.c` | the displays call it at the right moment and in the right order |
| `tools/test_etacs_camera.py`, `tools/test_etacs_overlay.py` | the aircraft's files; the pictures |
| `tools/test_validate_aircraft.py`, `test_fcu_panel.py`, `test_development_build.py` | the full build and the check of a finished aircraft |
| `tools/efb_page_check.script` | the switch on the flyPad |
