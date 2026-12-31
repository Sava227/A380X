# Situations: the whole flight in a file

## For the pilot

A situation file has the whole flight: place, speed, weather and time, fuel, every switch, the flight plan with everything entered
in the FMS, all systems, failures, warnings and the autopilot. Load it tomorrow, or after a crash of X-Plane, and the flight goes on.
It needs X-Plane 12.4 or later; an older one can still save, and load the cockpit alone.

**Where:** flyPad, *Presets > Situations*. The same is in the ISCS window (X-Plane's menu bar, *ISCS > Open / Close*, *SITUATIONS*, and *Continue the last
flight*), and these commands can be put on a key or a button:

| Command | |
| --- | --- |
| `a380x/xp12/situation/save` | saves the flight now |
| `a380x/xp12/situation/load_last` | goes on with the last flight: the newest automatic file |
| `a380x/xp12/situation/load_saved` | loads the flight you saved last |
| `a380x/xp12/situation/autosave_toggle` | automatic saving on or off |

- **Save.** Type a name or leave it empty: then it is called like *EGLL-OMDB FL330 23DEC 2135*. A name that you have already is
  asked about, because the new file takes the place of the old one.
- **Continue the Last Flight.** The flight is saved by itself every 5 minutes (off, 2, 5, 10 or 20 on the same page). The last three
  files are kept, *AUTOSAVE 1* to *3*; on the ground there is one more, *AUTOSAVE GROUND*, once a flight plan is in the FMS, and
  *LAST FLIGHT* when you close X-Plane. An aircraft that was only started never takes the place of your flight.
- **Load.** X-Plane starts the flight at the saved place. While the scenery loads and the engines and systems come up, a minute or
  more, the aircraft is held where it was; then it flies on. **Put your throttle where the message says.** It does not move by itself, and
  the levers of the aircraft stay as saved until it moves; from then on they are where your throttle is. If it comes from idle the autothrust
  may go off on the way: switch it on again.
- **Cockpit Only.** Switches, systems, flight plan and autopilot from a file that was saved on the ground, for the aircraft that you
  have standing somewhere else. Place, fuel, time, weather, thrust levers and failures stay as they are. For a file saved in the air the
  button is grey.
- **The way back.** The flight of now is saved first, as *BEFORE LOADING* (or *BEFORE LOADING 2*), if it has a flight plan or has been in
  the air; not after a crash and not while the aircraft rolls faster than 30 kt. A load ends when you start another flight.

The files are in `X-Plane 12/Output/A380X situations`, about 0.2 MB each. Copy or delete them as you like, also to another
computer. The pages show the newest 60. Load only files from people you trust.

Not in a file: X-Plane's own FMS and ATC, other aircraft, the ground vehicles around you, ATC datalink (CPDLC) messages and the
connection, failures set in X-Plane's own menu (those of the flyPad are in it), sounds, views, and the settings of the flyPad.

| Message | What it means |
| --- | --- |
| Thrust levers at CL. Your own throttle has not moved: put it there too | the end of every load in the air; the word or the per cent is the place of the levers in the file |
| Autopilot off: the file is from another version | the rest is loaded; switch it on again when the flight is stable |
| X-Plane stays with its real weather | it did not take the saved weather |
| A system was not ready in time: look at the ECAM | after 40 s the flight goes on all the same |
| This needs X-Plane 12.4 or later. Only the cockpit can be loaded | X-Plane has no way to begin a flight in the air for a plugin |
| X-Plane did not start the flight. Nothing has changed | X-Plane refused it; the reason is in `Log.txt` at `A380X SITUATION` |
| X-Plane did not put the aircraft at the saved place. Nothing was loaded | it started another flight than asked; load again, or *BEFORE LOADING* |
| Another plugin moves the aircraft (pushback or slew). End that first | only one can hold it |
| Not saved: ... The disk is full or the folder cannot be written | said once; the flight itself is not affected |
| The file is from another version of the aircraft and does not fit | make a new one; most versions read each other's files |

## For the next programmer

Everything of it can fail, and then nothing happens but one line for the pilot and one in `Log.txt`. Keep it so.

### The files

| File | |
| --- | --- |
| `native/afs/a380x_situation_fmt.h` | blocks that describe themselves: variables found again by the names of their structs and fields |
| `native/avionics/a380x_situation_file.h` | the file around them, X-Plane's values by name, names and turns of the files, the note for a restart |
| `a380x_situation_disk.h` | write aside, flush, rename (on Windows again for a second, when a virus scanner has the file open); list; the library kept in the memory. Only here is there a difference between the systems |
| `a380x_situation_place.h` | place, attitude and speed through the air, independent of X-Plane's origin and of the wind |
| `a380x_situation_start.h` | the JSON text for `XPLMInitFlight`, and what is left out of it when X-Plane refuses |
| `a380x_situation_load.h` | the steps of a load and when an automatic file is due. No X-Plane in it |
| `a380x_situation.inc`, `_use.inc`, `_ui.inc` | with X-Plane: saving, loading, tablet and commands. Last include of `a380x_avionics.c` |
| `a380x_efb_situation.inc`, `../afs/afs_situation.inc` | the variables of the tablet's and of the autopilot's part (dataref `a380x/afs/situation`) |
| `a380x_iscs_situations.inc`, `xp-kit-flypad/src/pages/Situations.tsx` | the two pages |
| `situation_avionics.txt`, `situation_tablet.txt`, `../afs/situation_autopilot.txt` | **what is saved**: every static variable stands in one of these |
| `situation_xplane_values.txt` | X-Plane's values that are saved |
| `tools/build_situation_table.py` | makes `*_situation_table.h` and `a380x_situation_values.h` from them; both `build.py` run it |

The main thread copies the variables (2 MB, most of it the flight plans) and X-Plane's values, together 0.3 ms on an M-series Mac; a thread
packs and writes them. A frame without a file costs about one microsecond and allocates nothing. The autopilot's block is taken once a second,
because its plugin may have stopped when the last file is written; when it has been off for some seconds, the file has none.

### A new variable

The build stops when a static variable stands in no list, and says for each one its name, type, size, file and line, and a proposal:

    SITUATIONS: 2 variables nobody has decided: saved with the flight, or left out?

    native/avionics/a380x_wipers.inc:14
        wip_mode   (int[2], 8 bytes)
        proposed for native/avionics/situation_avionics.txt:   S wip_mode
    native/avionics/a380x_wipers.inc:15
        wip_timer   (float, 4 bytes)
        proposed for native/avionics/situation_avionics.txt:   N wip_timer            a timer

All proposals can be written into the lists at once. Then read each of them: the tool only looks at the names.

    python3 -I tools/build_situation_table.py --sdk <X-Plane SDK>              what is missing, changes nothing
    python3 -I tools/build_situation_table.py --sdk <X-Plane SDK> --propose    the same, and writes the proposals into the lists
    python3 -I tools/build_situation_table.py --sdk <X-Plane SDK> --write      makes the tables (as build.py does)
    ... --datarefs "X-Plane 12/Resources/plugins/DataRefs.txt"                 also looks up X-Plane's values, their type, and whether they can be written

| In the list | |
| --- | --- |
| `S name` | saved: a variable, one member of a static struct (`hyda.model`), or a pointer to a struct on the heap |
| `S name key text` | a list whose order may change; `text` is the C expression for the name of element `%d` |
| `- Type.field` | a field of a saved struct that is left out. Pointers and handles always are |
| `N name[,name] why` | not saved, and why. `*` and `?` may be used, but never for what all names of a file begin with: a new one would not be noticed; `function().name` for a static inside a function, `file.c:name` in another file |
| `S? name`, `-? Type.field` | the same as `S` and `-`, without a complaint when the variable does not exist |

How to decide:

1. **S when a pilot would miss it after the load**: a mode, a selection, a message, a counter of the flight, a latch, a position on its way.
2. **N for the rest**: handles, drawing, caches, measured values, timers of the plugin, settings with their own file, keys that are held.
3. **What was written to X-Plane last is saved** together with X-Plane's own value (`situation_xplane_values.txt`). If only one of the two
   came back, the plugin would take the difference for a switch moved by the pilot.
4. **What is borrowed from X-Plane is not**: overrides and the values they replace belong to the session of now.
5. **The value of the frame before, for finding an edge,** is saved when a wrong edge after the load would do something; else clear it
   in `sit_fixups()`.
6. A variable of another `.c` file cannot be reached. If it is needed: a getter and a setter, saved by name as `deselected/0..5`.
7. **Pointers into a saved struct** are set again in `sit_fixups()` (`fws_ecl_relink`, `a380x_fms_relink`).
8. **A moment of X-Plane's clock (`XPLMGetElapsedTime`) is never saved.** That clock begins again with X-Plane: what was to last until 5000 s
   would last for hours in the next session. Keep the seconds that are left, or a clock of your own that is saved as well (`fwsa.clock`).
   The build finds such variables in the sources and refuses them, also one that is set from another one (`x->until = x->wall + 30`).
9. **A list and its number go together**: both saved, or both left out (`AfsState.note` with `note_count` and `note_lost`).
10. A variable of the new displays only (`#ifdef A380X_XPKIT`) may be saved: a plugin built without `--xpkit` leaves out the end of the
    tables. A member of a saved struct may not stand behind that condition; the tool says so.

Files of other versions are found by name: a new field keeps the value it has at the load, a removed one is ignored, a longer or shorter
list, another number type or order does no harm. So **do not give an old name a new meaning, and only append to an enum** whose
numbers are saved. Raise `SIT_FORMAT` only when the container itself changes.

X-Plane's values have a letter each: `C` cockpit, `L` levers (both also after the hold), `A` aircraft, `F` fuel, gear, slats and flaps
(used up or moving while the aircraft is held, so written twice), `E` engines (only when they do not come up by themselves), `W` weather
(goes into the start). The list is at the top of the file.

### How a load goes

`sit_open` reads the whole file, checks both check sums and tries every block before anything is changed. Then the flight of now is
written; if that fails, nothing is loaded. A key pressed before the list of the files is there, right after X-Plane's start, waits for it up
to 20 s; later it would be a surprise. The rest runs in `flight_loop`, one step a frame (`a380x_situation_load.h`):

| Step | What happens | It ends early when |
| --- | --- | --- |
| START | `XPLMInitFlight` with place, speed, time, weather, weights and engines. A refusal is repeated without livery, own weather, weights and time, in this order | X-Plane still refuses: nothing has changed |
| SCENERY | waits until the aircraft is at the saved place (20 km, on the ground 2 km) and the scenery is there. In the air it is held with `override_planepath[0]` | not there after 20 s, or 60 s without a new flight: nothing was written |
| SETTLE | X-Plane's values, then our blocks; until power, engines, gear and flaps are as saved (3 to 40 s) | the pilot begins another flight (2 s somewhere else), or a crash |
| FLY | let go; after three frames and with the airspeed back everything is used once more, and the autopilot's block | |

Every ending goes through `sit_release()`: the override is given back, also when the plugin is switched off in the middle, and the next
frame looks whether another plugin still holds the aircraft. All together never takes more than 180 s, pauses not counted.

**To hold the aircraft is an order for one frame.** A frame that does not repeat it gives the path back, so nothing that ends or interrupts
a load can leave the aircraft standing in the air. In a replay nothing is held or used, and the load goes on after it; another flight is
never moved back. While the aircraft is held, the flight law and the trim rest as they are in the file (`sit_law_rests`): nobody knows what
X-Plane's load factor and airspeed do then, and a law that adds them up would let go with the elevator at its stop. A warning of the flight
before ends when the load begins (`sit_close_pages`), and no chime starts before its end (`sit_guard`).

**X-Plane may load the aircraft and this plugin again for the start.** Therefore the note `load this next.txt` lies in the folder from the start
to the end of a load; the plugin that comes up in the same run of X-Plane within 180 s goes on with the load. The library stays in the
memory until the start has returned (`sit_library_hold`): X-Plane returns into it.

With FlyByWire's modules the load uses the quick mode of their own presets for 5 s, so the inertial references are aligned, and gives their APU a
START if it ran.

### Tests

`native/avionics/build.py` and `native/afs/build.py` run all of them on a Mac. Nothing there knows X-Plane: `test_situation_xplane.h` and
`test_situation_world.h` are a make-believe one with `XPLMInitFlight`, a round earth, an aircraft that banks and turns as the autopilot
orders, every dataref by its type in `DataRefs.txt`, and a file system.

| Test | |
| --- | --- |
| `tools/test_build_situation_table.py` | the messages, the proposals, wrong lists, no pattern that would hide a new name, and a file read by the next version of a program |
| `test_part_situation_file.c` | file, names, turns, disk, wrong and cut files, a clock that jumps |
| `test_part_situation_load.c` | the steps, also with everything at any moment by chance, place and speed anywhere on earth, the start text |
| `test_part_situation_windows.c` | the Windows half of `a380x_situation_disk.h` on a Mac: names with any letters, binary files, a file that is in use |
| `test_situation_plugin.c` | **both plugins complete.** A flight saved in the cruise, in cockpits where hundreds of keys were pressed by chance, and loaded in a new session at a cold gate is compared with the same flight that was never interrupted: all saved variables and values, 10 s later, and every sound. Then every way to fail, and by chance: pause, replay, another flight, a pushback, the plugin off and on in the middle of a load, for minutes. By hand: `test_situation_plugin <empty folder> test_data/navdata <DataRefs.txt or -> 100 199` for other cockpits |
| `test_situation_restart.c` | the finished library, taken out of the memory and put back by the start in every possible way |
| `test_situation_iscs.inc`, `test_situation_stand_in.h` | the ISCS page and, in `tools/efb_page_check.script`, the page of the flyPad, with real files |

The hands of the big test press all commands of the aircraft (`a380x/...`) and turn all its writable values, by chance; so new controls take part
by themselves. It compares what is saved. Something that should be in a list as `S` and is not shows up only when a saved value depends on it.

When it fails it names the saved variables that are not as in the flight that was never interrupted, first the value there, then the one after the load:

        flp.mode: 2, now 0
    comes back 25: 1 of the saved numbers of the avionics not as in the flight that was never interrupted

Most often the variable is made from another one that a new feature has under `N`, although it should be `S`; or something that runs in the
first frames after the load overwrites it (then see `sit_fixups()` in `a380x_situation_use.inc`). `25` is the cockpit: run only this one with
`25 25` at the end of the command line above, then some others. The loaded flight is up to 0.3 s further than the other one; the test knows that,
and what else may differ stands in its list `later`.

### What only the simulator can show

How long the start takes, whether X-Plane loads the aircraft again for it (then `Log.txt` has *X-Plane has loaded the aircraft again, going
on*), whether its weather is as saved, and how the engines come up. `Log.txt` has a line for every step, all with `A380X SITUATION`.
