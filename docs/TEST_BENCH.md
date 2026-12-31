# Test bench: a flight without X-Plane (2026-12-31)

`tools/bench` loads the finished plugin files of the aircraft (`.xpl`, exactly as installed) into a program of our own,
calls them frame by frame as X-Plane does and flies: cold and dark, taxi, take-off, autopilot, ILS autoland, shutdown.
It draws every cockpit screen into picture files, writes down everything X-Plane would not forgive, and measures
processor time and memory. X-Plane is not started, and nothing of it is copied.

macOS only (the files of Windows and Linux need their own loader), Xcode's command line tools and Python 3.

## Is this aircraft ready? The acceptance

```
tools/bench/accept.sh "/path/to/Aircraft/A380X-XP12"            # the public aircraft, or the owner's without A380XWasm
tools/bench/accept.sh "/path/to/Aircraft/A380X-XP12" --wasm     # with FlyByWire's modules
```

At most ten minutes, then a table: a complete flight; the days a pilot hopes never to need (engine failure at V1, emergency
descent, all generators lost, go-around at 100 ft, autoland with 20 kt across, landing by hand with 35 kt across, a long
pause, the aircraft loaded again in flight); a flight that begins in the air; a pilot who presses everything. The last line
is READY or NOT READY, and below each FAILED stands what was expected and what came. The aircraft's folder is only read.

| End | |
| --- | --- |
| 0, READY | nothing speaks against the first flight in X-Plane |
| 0, "ready as far as it was flown" | nothing failed, but the Mac was too busy for all flights: again when it is quiet |
| 1, NOT READY | something failed; pictures and reports lie in the folder the table names |
| 2 | the bench could not be built, or this is not an aircraft |

A failed line needs a pilot's judgement: a value that is just outside its limits says less than a dead display. Faults that
do no harm stand in `known.txt` with their reasons; whoever repairs one takes its lines out again.

## Single flights

```
B=tools/bench/bench.py ; ROOT=/some/empty/folder           # about 80 MB; X-Plane's big folders are linked
python3 $B make  $ROOT "/path/to/Aircraft/A380X-XP12"      # after every change of aircraft, bench or flight model
python3 $B prove $ROOT                                     # the bench finds the faults of broken plugins: 1 minute
python3 $B run   $ROOT tools/bench/scripts/flight.txt      # and any other script, or one of your own
```

| Script | |
| --- | --- |
| `flight.txt` | the complete flight, 5 minutes; `ready.txt` is its beginning |
| `bad_days.txt --running runway`, `in_the_air.txt --running air` | the bad days; a flight that begins in the air |
| `managed.txt --running runway` | plan, weights and speeds typed on the MFD, FLEX take-off with SRS and NAV, managed climb, engine 3 fails |
| `random.txt --seed 7`, `random_long.txt --seed 7` | presses every command, then anything, for one minute or for ten; the same seed, the same pilot |
| `abnormal.txt`, `systems.txt`, `power.txt`, `fuel.txt` | pause, replay, night, storm, reload; other traffic and every failure of X-Plane the plugins ask about; the quick preset from cold and dark, with a picture of every screen; fuel given from outside |
| `cabin.txt`, `cabin_flight.txt --running runway` | the cabin pressure of FlyByWire's modules, needs A380XWasm: after every jump X-Plane can make (into cruise, back to a runway, another airport, loaded again), and on a flight from Munich to 35,000 ft and down to Johannesburg |
| `situation.txt`, `start.txt`, `cruise.txt` | a saved flight goes on at another airport; the aircraft stands and nothing happens; the autopilot holds 8000 ft and 250 kt |
| `hour.txt` | one hour with the autopilot: memory, Log.txt |
| `memory.txt --guard --skip A380XWasm`, `memory.txt --scribble` | guard malloc, 4 minutes; memory filled with rubbish |

`run` ends with 0 when every line of the script passed and nothing crashed, 1 when something failed, 3 after a crash or hang,
4 when the bench itself could not go on (`run.txt` tells why), 5 when `--seconds` was over. Its options:

| Option | |
| --- | --- |
| `--running runway`, `--running air` | the flight begins with running engines, as most pilots begin; otherwise cold and dark |
| `--skip A380XWasm`, `--only A,B`, `--acf Aircraft/A380X/A380X-XP12_NoCabin.acf` | without a plugin, with these only, another aircraft file |
| `--rate 20`, `--uneven 30` | pictures a second at the start (30); how unequal they are in percent, a few take ten times as long |
| `--turned` | the plugins are loaded in the opposite order, which X-Plane does not promise |
| `--variation-east` | X-Plane counts the magnetic variation with east as + (no text of Laminar's tells which it is: both must work) |
| `--guard`, `--scribble` | the system's guard malloc stops at the first access outside of a memory block (slow); new and freed memory is rubbish |
| `--early`, `--keep` | the script begins with the first picture; settings and files of the last run stay (otherwise each run begins fresh) |
| `--real-time`, `--seconds S`, `--limit S` | by the clock; ends in good order after S seconds; is stopped by force |
| `--talk`, `--name N`, `--hour 22`, `--clock` | Log.txt with times; name of the report; time of day; see "Times" below |

X-Plane and the SDK are found from this file's place below `X-Plane 12/Output/...`; elsewhere give `--xplane` and `--sdk`.
One run at a time: 0.8 to 1.1 GB of memory for the simulator, and the display helper with WebKit's pages beside it (0.7 to
1.3 GB). Do not build or `make` while a run is flying: it uses the files.

`ROOT/report/<script>` holds:

| File | What |
| --- | --- |
| `run.txt` | the script with PASS and FAIL, processor time of each plugin (mean, 99 %, worst), memory |
| `faults.jsonl` | every fault once: plugin, kind, name, first case, how often, from when to when |
| `*.png` | the pictures the script asked for |
| `track.txt` | the flight, one line a second (`watch` and `track` add columns and lines) |
| `acts.txt` | what the random pilot did, and after which acts a new fault came |
| `memory.txt` | time, real time, simulator, helper, its pages (MB), processor seconds of helper and pages, Log.txt (bytes) |
| `sounds.txt`, `ours.txt`, `never_found.txt` | sounds that were started; all commands and values of our plugins; names nobody makes |
| `Log.txt` | as X-Plane's |

## Script language

One order a line, `#` starts a remark. A name is a dataref (`name[3]` for a list) or one of: `lat lon alt ra agl ias gs vs
pitch bank hdg trk alpha nz mach along across ground n1_1..n1_4 td_fpm td_pitch td_bank td_across td_along roll_across
touchdowns time crashes faults helpers sounds memory_mb memory_mb_per_hour helper_mb_per_hour log_kb fault:kind_of_fault`.
`along` and `across` are metres from the runway's threshold, `roll_across` is the farthest from its middle since the
touchdown.

| Order | |
| --- | --- |
| `say TITLE` | a new part of the flight: one line in the table of `accept.sh` |
| `wait S`, `real_time S`, `real_time on` | fly on; `real_time` for pages that need the helper's own time |
| `press CMD [N]`, `hold CMD S` | `CMD` may be `a\|b`: the first that exists |
| `switch NAME V CMD` | presses the button only when the value is not V yet |
| `set NAME V`, `turn NAME UP DOWN V` | a value; a knob, turned with its two commands until the value is there |
| `expect NAME LO HI [text]`, `until NAME LO HI within S [text]` | check; wait for it. The text is what the table says when it fails |
| `show NAME...`, `watch NAME...`, `track N`, `trace NAME [N]` | print; add columns to `track.txt`, N lines a second; who reads and writes it |
| `picture FILE panel`, `screens`, `windows` or a device ID | |
| `values FILE [WORD]` | all values of our plugins (or those with WORD in the name) into a text file: to compare two versions |
| `runway ICAO ID` | the runway in use; an aircraft that stands at another airport is moved there, a flying one stays where it is |
| `stand ALONG ACROSS`, `place NM FT KT [ACROSS] [clean]` | puts the aircraft on that runway, or into the air before it (feet above the runway); `clean`: flaps and gear in |
| `new_flight`, `cold` | tells the plugins of a new flight; every switch cold and dark |
| `levers DEG`, `hands off`, `hands fly PITCH BANK`, `hands runway`, `hands land`, `hands P R Y TILLER BRAKE`, `taxi ALONG ACROSS KT` | the pilot; `land`: down the ILS by hand, flare, on the middle of the runway |
| `wind FROM KT TURB`, `air HPA C`, `clock H [DAY]` | |
| `pause on`, `replay S`, `replay end`, `speed N`, `view outside`, `engine 1 fails`, `again` | `again`: the aircraft is reloaded |
| `helper stands S`, `helper dies` | the display helper does nothing for a while, as on a busy Mac, or is gone |
| `computer sound_device`, `no_sound`, `vr`, `stick` | another sound device is chosen, none is there, the headset is put on, the joystick is pulled out and put in |
| `mfd X Y [TEXT]` | a touch on the captain's MFD, X and Y as in the source of its pages (768 by 1024 from the top left), then a text and ENT |
| `touch DEVICE X Y`, `wheel DEVICE X Y N`, `keys TEXT` | any screen, in its own points, origin at the bottom left |
| `press_all`, `fail_all S [WORD]` | every command of our plugins once; every failure of X-Plane they ask about, each for S seconds (only names with WORD, or with `-WORD` the others) |
| `traffic N` | other aircraft around us; the first comes at us at our height |
| `random S SEED [all]` | anything at any moment; `all`: also other airports, reloads, sound devices |
| `rate FPS [UNEVEN]`, `draw_every N`, `include FILE`, `plugin NAME off` | |

After `place` the surfaces still have to move: with flaps selected in the same moment the aircraft is slow and clean, and its
protections answer ("placed too slowly" in `run.txt`). Select them on the ground and wait, or begin `clean` with 180 kt or
more. `autopilot.txt` gives a placed aircraft to the autopilot.

## What it checks in every frame

- Calls with a dead or empty handle, a wrong type, beyond a list, from a wrong thread or at a moment the SDK forbids (weather
  and new flights outside their moments, drawing outside of drawing).
- Writing a value that `DataRefs.txt` marks read-only; two plugins that move one value apart for more than two frames.
- Unknown names of `sim/`; names that the aircraft's objects ask for and nobody makes, or only after the object was loaded.
- NaN and absurd numbers in every value of ours. "no number for others": NaN in a value no object shows.
- OpenGL errors, state that is not given back, screens that are empty when back faces are culled.
- Sounds: started while X-Plane's banks are not loaded, memory given back while it still plays, a channel used after its end.
- A plugin that takes more than 40 ms of processor time in a frame, 200 lines in Log.txt in a minute, a line in
  Log.txt that tells of a trouble (error, failed, trapped, panicked, could not).
- Memory that grows: the simulator over 15 minutes, the display helper over 200 seconds, its pages over 10 minutes.
- The display helper ends, or stays when the aircraft is gone. Everything given back when a plugin stops.
- Crash and hang, with the last callback and the last value asked for.
- `accept.sh` only: all plugins come from one build (`native/a380x_version.h`).

Times are processor time, not clock time, so that a busy Mac does not matter. A380XWasm has a watchdog that ends a module
of FlyByWire for good when one call takes too long by the clock; here it counts the work instead (`patience.c`). With
`--clock` it counts as in X-Plane, and on a busy Mac the modules do end.

## What it does not prove

- X-Plane itself is only imitated, from the SDK's headers, Laminar's articles, `DataRefs.txt`, `Commands.txt` and flights
  that our plugin recorded. A value the bench does not move stays at its start value (`quiet_values.txt` lists those a plugin
  reads).
- Where Laminar's texts say nothing, the bench decides, and it may be wrong: what X-Plane resets when a new flight begins,
  what it does with a value whose owner is gone, in which picture the engines of a "running" start turn, the sign of the
  variation.
- A plugin that moves the aircraft, sets an engine's speed or starts a flight (`XPLMInitFlight`) is obeyed as the SDK's texts
  say; whether X-Plane also loads the aircraft again at such a start is not known, the bench does not.
- The engines are X-Plane's own as recorded on 23 December 2026 (`ENGINE_BEHAVIOUR.md`): idle at 69.5 % N2 and 27 % N1,
  thrust, and the seconds from idle to take-off thrust and back. Their start is calculated, exhaust temperature and fuel flow
  are guesses.
- The flight model is `native/afs/test/bench_airframe.h`: its signs and sizes agree with a recorded flight, its handling is
  not X-Plane's. Above Mach 0.8, with speed brakes out, near the stall and on the wheels in a strong wind across it is a
  guess. Flap angles, stabiliser range, weights, wheels and limits come from the aircraft file (`file_figures` in `world.c`).
  A flight here shows that the systems work together, not how the aircraft feels.
- The 3D cockpit is not drawn: no manipulators, no lighting, no animation, no brightness knobs. Sounds are counted, not
  heard.
- X-Plane's graphics run on Metal with OpenGL for plugins beside it; here is plain OpenGL.
- The network is closed: weather, charts and SimBrief answer nothing.
- Frame rate: only what the plugins cost, not what X-Plane makes of it.

## How it is made

`xplm.c` and `xplm_draw.c` are the plugin library (what our plugins do not use is generated by `make_rest.py`, answers 0
and is reported as "not modelled"), `world.c` the aircraft, airport and weather, `bench.c` frames, scripts, random pilot
and report, `bench.py` builds and starts it, `accept.py` flies the acceptance and prints the table, `broken/` holds one small
plugin for each kind of fault. The plugins find the library at `ROOT/Resources/plugins/XPLM.framework/XPLM` because they ask
for it relative to the program. A new kind of check needs a broken plugin that shows it, and `prove` must find it.
