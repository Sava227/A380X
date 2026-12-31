# The passenger cabin, and the aircraft without it

Almost 40 percent of the A380X's 3D model is its passenger cabin. X-Plane now draws it only while you can see it, and there is a second aircraft
file without it. Written on 24 Dec 2026, tested offline, **not yet seen in X-Plane**.

## Which one to choose

Both aircraft are in the same folder and stand side by side in X-Plane's list. The second one has "- no cabin" at the end of its name. Both use the
same liveries, sounds, plugins and flyPad settings.

| You want | Load | flyPad, Settings > X-Plane Options > Passenger Cabin |
|---|---|---|
| To walk through the cabin and see its seats behind the windows | the A380X | Automatic |
| More frames per second in outside views, and still a cabin when you walk in | the A380X | Only Inside |
| Less to load and less in memory, for a computer with 16 GB or less | the A380X "- no cabin" | nothing to choose |

The aircraft without a cabin is not faster than "Only Inside": both leave out the same. It is smaller, because X-Plane does not even load the
cabin. On the graphics card it saves little, as almost all textures are needed by both.

### The setting on the flyPad

It works at once, on both tablets, and is kept for the next flight.

- **Automatic** (default): nothing looks different. X-Plane leaves out what cannot be seen from where you are.
- **Always**: everything is drawn at all times, as in older versions. Choose it if a part of the aircraft is missing in some view, and please
  report that view.
- **Only Inside**: from outside the windows show a flat picture of the cabin. When you walk through the cockpit door, the cabin is there. With
  the cockpit door open it is there too. An open passenger door shows a dark doorway from outside.

### What is different without a cabin

- In the cockpit nothing, as long as its door is shut. Behind the open door is a dark room.
- From outside the windows show a flat picture of the cabin, taken from the cabin itself. Close to a window you see that it is flat. Window shades
  do not move. An open passenger door shows a dark doorway.
- Doors, slides, cargo holds, ground vehicles, systems, sounds and the cabin pages of the displays and the flyPad are the same.
- X-Plane counts it as another aircraft: choose your joystick profile once more. It also has its own hours. X-Camera starts with a copy of your
  cameras; later changes stay in the aircraft in which you made them.
- Saved situations, presets and everything else on the flyPad work in both.

## What it saves

Counted from the files of 23 Dec 2026, with the doors shut and the slides packed. A "part" is a group of triangles that X-Plane draws in one go
(`TRIS` in the OBJ file). How many frames per second this gives has not been measured yet.

| Where the camera is, setting Automatic | Left out | Of 9.98 million vertices | Of 17,790 parts |
|---|---|---|---|
| Cockpit, door shut | cabin, cargo holds, slides | 4.52 million | 6,760 |
| Cockpit, door open | cargo holds, slides | 0.21 million | 2,070 |
| In the cabin | slides | 0.02 million | 2,070 |
| Outside, less than 30 m from the cockpit | slides | 0.02 million | 2,070 |
| Outside, 60 m | and small parts of the cockpit | 0.43 million | 2,720 |
| Outside, 100 m | and more of the cockpit | 0.64 million | 2,880 |
| Outside, 150 m | and the cabin | 5.65 million | 9,330 |
| Outside, more than 400 m | and most of the cockpit, but not its big surfaces | 6.58 million | 13,930 |

"Only Inside" leaves out another 4.31 million vertices in the outside views below 120 m. In a replay seen from outside nothing is left out because
of the distance.

| | A380X | A380X - no cabin |
|---|---|---|
| Object files to load | 1,158 MB | 699 MB |
| Vertices | 9.98 million | 6.13 million |
| Textures in video memory, full size | 1,246 MB | 1,224 MB |

The lettering of the cockpit casts no shadow of its own any more: it lies on panels that cast the same one. That saves 945 parts in every shadow
picture, in both aircraft.

## For maintainers

### The order of the tools

After every change of the aircraft file, and before each publication:

```
python3 tools/cabin_stand_in.py <aircraft> <aircraft>        only after a change of the cabin, or of the fuselage, its lamps or windows
python3 tools/hide_objects.py --in-place <aircraft>
python3 tools/make_no_cabin_acf.py --in-place <aircraft>     always the last one
python3 tools/validate_aircraft.py <aircraft>
```

1. First come all other tools that change `A380X-XP12.acf`, its texts, its objects or their flags. They only know `A380X-XP12.acf`.
2. `hide_objects.py` writes the switches. It finds the objects by their file names, so it does not matter which numbers they have. The stand-in
   comes right before the first object of the cabin, and all later objects move up by one: never refer to an object by its number. A second run
   changes nothing. `--undo` takes all of it out again, `--check` only looks. Tools that attach objects at the end may also run after it, but
   `make_no_cabin_acf.py` has to run once more then.
3. `make_no_cabin_acf.py` makes `A380X-XP12_NoCabin.acf` and copies what X-Plane looks for under the aircraft file's name: `_cockpit.obj`,
   `_vrconfig.txt`, the sound list in `fmod`, the livery icons, the X-Camera list. **Never edit the second file.** Run the tool also after a new
   livery and after a change of `fmod/A380X-XP12.snd`.
4. The validator reports a missing switch, a second file that is not what the tool would make now, and objects it cannot place.

`cabin_stand_in.py` needs numpy, Pillow, a minute and 2 GB of memory. X-Plane and Plane Maker must not have the aircraft open.

The second file is new to these, too: `native/trim/plugin.c` (the trim panel works only in our aircraft files), `native/avionics/a380x_hide.inc`,
`installer/core/a3i.h` (sound list) and `tools/build_skunkcrafts_depot.py` (files that belong to the pilot). Whoever adds code that asks for the
file name must know both, in capital and in small letters. Better ask for the folder.

### Adding an object

| The new object | What to do |
|---|---|
| belongs to the cabin | Put it into `objects/interior/cabin/` or `objects/interior/cabin-seats/`. It goes with the cabin and is not in the second file |
| is seen from the cockpit or from outside without the cabin | Put it anywhere else |
| is a part of the cockpit | Nothing, then it is always drawn. Only when it is small and has many `TRIS`, animations or vertices, add its name to `FAR` in `hide_objects.py`, in the group from whose distance nobody misses it. In doubt the farther one: a part of 10 cm still has one or two pixels at 100 m |
| is a big surface of the cockpit or shows a live display | Never into `FAR`. Without floor, walls and ceiling one looks in through the windshield and out on the other side, and it turns bright. The validator refuses an object with a display |
| is flat lettering on a panel | Add its name to `FLAT` as well, then it casts no shadow. Not for the face of a display: the panel is open behind it |
| belongs to the cargo holds | Put it into `objects/interior/cargo/` |

An object that X-Plane can hide must be attached at the same place as the others (0, 0, 115.108 ft, heading 180), and it must not be the cockpit
object. The tool refuses anything else and says why. A renamed object: correct its name in the table.

### How it works

`P _obja/<n>/_obj_hide_dataref` in the aircraft file names a value. While it is not 0, X-Plane does not draw that object
([Laminar's article](https://developer.x-plane.com/article/using-object-kill-datarefs-to-improve-framerate/)). The values come from A380XAvionics
(`native/avionics/a380x_hide.h` has the rules, `a380x_hide.inc` asks X-Plane). Without the plugin, or with an older one, there are no such values. Then
X-Plane should draw everything; the article does not say so, see number 10 of the last list.

| Value | 1 when |
|---|---|
| `a380x/xp12/hide/cabin` | the camera is well inside the cockpit and its door is shut; or it is more than 120 m away, all passenger doors are shut and all window shades up. "Only Inside" and the second file: always, unless the camera is in the cabin or at the open cockpit door |
| `a380x/xp12/hide/door_linings` | the cabin is hidden and all passenger doors are shut. In the second file whenever they are shut |
| `a380x/xp12/hide/cargo` | the camera is in the cockpit, all cargo doors are shut and no taxi camera is shown. From outside the holds can be seen through the open wheel wells, and in the rear cabin the frame of a cargo door comes up through the carpet |
| `a380x/xp12/hide/slides` | all slides are packed. Then the object draws nothing, but costs 2,068 animations |
| `a380x/xp12/hide/far[0..6]` | the camera is more than 30, 50, 80, 120, 180, 260, 400 m from the cockpit |
| `a380x/xp12/hide/stand_in` | 0 to 1: how much of the painted stand-in is drawn |

- **The stand-in** is a tube just inside the fuselage skin with a picture of the cabin on it. Without it one would look through the windows and out
  on the other side, and the sun would shine into the cockpit from behind. It stays behind the lamps and the gaps around the doors, which are sunk
  into the skin. Narrow ledges under and over each row of windows, and at its lower edge, close the gap between tube and skin, into which one looks
  from steeply above or below and over the sill of an open door. When you fly away from the aircraft, its rings come in one after the other within
  four seconds, and only then the cabin goes. On the way back the cabin is there from the first picture on. The rings go from the next one on:
  within four seconds, and faster the nearer the camera is, so that none of them stands in a window in front of your eyes. After a change of the
  view they go at once.
- **The parts of the cockpit** were placed by measurement, with pictures from 110 directions, by day and in the dark: when everything behind one of
  the seven limits goes at once, no more than about ten pixels of a 1920 x 1080 picture change.
- **Zoom** counts as distance: at five times zoom the cabin stays until 600 m.
- **In doubt it is drawn**: a value X-Plane does not give, an unknown door, a second A380X nearby (X-Plane gives all aircraft of this type the same
  values), a camera that is not where the pilot's head is, a replay from outside (does the aircraft's place move with it?). Something goes only
  after three pictures in a row and never right after a change of the view. It comes back at once.
- **The camera is worked out twice**, against where the aircraft is now and where it was one picture ago, because nobody says at which moment of a
  picture X-Plane asks. Something goes only when both agree. In the cockpit the pilot's head shows which of the two is right. While a plugin moves
  the camera (X-Camera) the head stays on the seat and proves nothing. Then the camera counts as in the cockpit when it is there now and was
  ahead of it a picture ago; the other way round it may stand in the cabin.
- **The centre of gravity** moves up to 1.7 m with the load, and nobody says whether the aircraft's place (`local_x`) moves with it. If it does, a
  camera behind the cockpit door looks as if it was in front of it. So in the cockpit view the pilot's head has to be in the cockpit as well, and
  every other camera has to be there even if it is that much farther aft. If the place does not move, the pilot on his seat pays nothing for this
  doubt; with X-Camera the cabin stays when the centre of gravity is more than a metre off.
- **The doors**: `door_open_ratio` belongs to the aircraft X-Plane is just working on, which may be another A380X. So the one for the sounds of your
  own aircraft is asked as well, and the larger of the two counts.
- The frame of the cockpit door belongs to the cabin's objects, and its edge shows beside the shut door. So the stand-in has a copy of it.
- The two gaps in the cockpit's back wall, over the wall and at the floor, have a cover now. One could see the sky through them.

### Tests

- `native/avionics/test_part_hide.c`: the rules. `test_part_hide_plugin.c`: the values, with a made-up X-Plane. `native/avionics/build.py` runs both.
- `tools/test_hide_objects.py`, `test_make_no_cabin_acf.py`, `test_cabin_stand_in.py`, `test_validate_aircraft.py`.
- `tools/efb_page_check.script`: the row on the flyPad.

### To look at in X-Plane

DataRefTool shows the values above. Everything must look the same with Automatic and with Always, except where the table says something else.

1. Cockpit, door shut: `cabin` is 1. Look around, also back and out of the side windows. Open the door: the cabin is there before the gap is.
2. Walk through the cabin and back, then shut the door.
3. Move the free camera out through the fuselage and back in, slowly and fast. No picture without a cabin around you, no painted ring in a window.
4. From 130 m away open a passenger door: `cabin` becomes 0. Then the same with a slide.
5. Look into the wheel wells from below.
6. Move away to 500 m and come back, once level and once high above the aircraft, by day and at night; do the same with a small angle of view.
   Watch the windshield and the windows: nothing may appear, disappear or turn brighter in front of your eyes.
7. Tower view, a flight that starts with an outside view, a second A380X as an AI aircraft, also with your cockpit door open and its doors shut. A
   replay from outside; if `sim/flightmodel/position/local_x` moves with the aircraft there, `hid.replay` in `a380x_hide.inc` is not needed.
8. Low sun from behind with the cockpit door shut: no stripes of light on the panel.
9. Both aircraft: trim panel, engine and cabin sounds, livery icons, joystick. Compare the loading time and the frame rate.
10. Once without the plugin (move `plugins/A380XAvionics` out of the aircraft before loading it, and back afterwards): the displays are dark, but
    the cabin and the whole cockpit are there.
11. In cruise with X-Camera: one camera in each seat, one in the cabin right behind the cockpit door, one farther back. Nothing may flicker, and in
    the cabin nothing may be missing. If `cabin` stays 0 in the seats, X-Plane asks between moving the aircraft and moving the camera: safe, but
    without the gain.
12. Parked with the brake set: do `local_x` and `local_z` change while the load moves `sim/flightmodel2/misc/cg_offset_z`? If not, the argument `cg`
    of `hide_cameras()` is not needed. With the centre of gravity at its forward and at its aft limit `cabin` must be 1 in both seats, and 0 as soon
    as you walk through the shut cockpit door.
