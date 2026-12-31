# Jet bridges to both decks

One press calls every bridge of the stand: the airport's own ones to doors M1L and M2L, and a bridge of ours to door U1L on the upper
deck. Written on 23 and 24 December 2026, tested offline, **not yet seen in X-Plane**.

## For pilots

### Call them

1. Park, set the parking brake, shut the engines down and switch the **beacon off**.
2. flyPad, **Ground > Services > Jet Bridge**. One press is enough, also while the beacon is still on: the call is kept and carried out
   about 10 seconds after the beacon goes off.
3. The slides of M1L, M2L and U1L are disarmed, the bridges come, and each door opens when its bridge is there. Passengers then board
   through every open door, on both decks.

To send them away press the same button again. The doors shut first, then the upper deck bridge leaves, then the others. Do this
**before** you switch the beacon on: the airport's bridges leave with the beacon and do not wait for our doors.

A key or a joystick button can do the same: `a380x/xp12/jetway/call_or_send`. The switch for the upper deck bridge is
`a380x/xp12/jetway/upper_deck_toggle`.

### What the page shows

Between the button and the aircraft each door has a bar:

| Bar | |
| --- | --- |
| *parked* | a bridge can come to this door |
| *coming*, *leaving* | it moves |
| *docked* | it is at the door |
| *called*, dashed, amber | it was called, but nobody tells where it is (X-Plane without openSAM) |
| no bar | no bridge for this door here |

One sentence above the bars says what the bridges wait for, or why one does not come. X-Plane's `Log.txt` has every step in lines that begin
with "A380X jet bridges:".

### With openSAM and without

The free plugin openSAM moves the jet bridges of many sceneries, and X-Plane's own ones too. It tells which bridge stands at which door, so
*docked* is certain.

**Without openSAM** X-Plane moves its bridges itself and tells nobody how far they are, or whether one comes at all. The page then says
*called*, and the doors open after the time the bridges need (25 to 60 seconds). Look out of the window before you board. It is the same when openSAM
is there but its own setting for X-Plane 12's jetways is off.

* **No bridge came?** This amber button is on the page once their time is over. Press it, and once more within 10 seconds. It corrects our count and moves
  nothing. Then call again.
* X-Plane has only one command for "come" and "go". If you used X-Plane's own menu or a key for it, the tablet counts that too.
* If the aircraft rolled away while bridges were out, no door opens by itself until the count was corrected or the aircraft has flown.
  Whether X-Plane took its bridges back is not known then.

### The upper deck bridge

It is part of this aircraft, not of the scenery. It stands parked beside the airport's bridge while you taxi in and leaves from there. It
comes only where it fits: at about five of six A380 stands with jet bridges in X-Plane's own airports. The rest is too narrow, too far away or
built over. Good stands to see it: Singapore (WSSS) **G19**, **G18** and **E5**, Istanbul (LTFM) **A7**, London Heathrow (EGLL) **303**.

Where the airport's bridges and ours would cross, ours waits until the others are at their doors: it is there about two minutes after the call instead of
one. The switch **Upper deck bridge** on the page turns it off for good; then nothing is drawn or calculated for it.

You hear it, too: a quiet beeper and its electric drive while it moves, a soft contact at the door and the canopy's small motor; at the door it is silent.

### When a sentence appears

| Sentence | What to do |
| --- | --- |
| Beacon off first: the bridges wait for it | switch the beacon off, nothing else |
| Beacon off for 10 s first: the bridges are called in a few seconds | wait |
| No jet bridge at this stand | use the passenger stairs |
| No jet bridge reaches the aircraft here | stop closer to the stand's mark, or use the stairs |
| No room for the stairs at this stand: call the jet bridges | the parked bridges stand where the stairs would drive |
| ... stop 2 m further ahead | the aircraft stands a little too far back. It is only said when no other bridge is lost by it |
| No bridge came to door M2L (or M1L) | the bridge got stuck; send them away and call again |
| The bridges do not answer: try again, or use openSAM's own window | openSAM did not carry out the order three times |
| The upper deck cannot be reached at this stand | the airport's bridges are too far away for it |
| No room for the upper deck bridge at this stand | buildings or the other bridges are in the way |
| The upper deck bridge waits until engines 1 and 2 are off | shut them down |
| No upper deck bridge: X-Plane's jetway textures were not found | repair X-Plane's files with its installer |
| No upper deck bridge: the ground equipment plugin is not running | the folder `plugins/A380XGround` is missing or its plugin is switched off |
| EMERGENCY OPS is on: the slides stay armed and the doors shut | switch EMERGENCY OPS off on the tablet first |
| The aircraft moved: the bridges let go | it rolled more than 1 m while they were at the doors |
| The aircraft moved: call the bridges again when it stands | it rolled on before the call was carried out |
| The stairs stand at the doors: send them away first | the bridges and the stairs need the same doors |

### "M2L is wrong in openSAM. Correct it"

openSAM keeps a list of aircraft, `planes.cfg`. For every A380 it holds a second door that lies 1.3 m too far aft and 0.9 m too high for this
one, so the bridge docks beside M2L, and at many stands about a metre of it stands in our upper deck bridge. The amber button adds four lines
for this aircraft; other A380s keep theirs. The old file stays beside it as `planes.cfg.before-A380X`. Load the aircraft again after that. An
update of openSAM brings its own list back; the page then offers the correction again. Nothing is changed without that press, and nothing at
all when the file looks different from what we know.

## For maintainers

### Files

| File | |
| --- | --- |
| `native/avionics/a380x_jetway.h` | the follower: what the others tell, what to order next, the doors, the way of our bridge, the sentences. No X-Plane in it |
| `native/avionics/a380x_jetway.inc` | the X-Plane side, part of `a380x_efb.c`: values and commands, the worker, what is published, the part `jet` of the page |
| `native/avionics/a380x_apt_dat.h` | one way through all apt.dat files, shared with brake to vacate |
| `native/avionics/a380x_jetway_scenery.h` | fixed bridges and buildings from the scenery's `.dsf` tile |
| `native/avionics/a380x_opensam_list.h` | openSAM's `planes.cfg`: read it as openSAM does, correct it |
| `native/ground/upper_bridge.h` | geometry, planner, way and time law of our bridge, shared by both plugins |
| `native/ground/bridge_room.h` | where the ground vehicles stand beside bridges |
| `native/ground/a380x_upper_bridge.inc` | draws our bridge (plugin A380XGround, [GROUND_EQUIPMENT.md](GROUND_EQUIPMENT.md)) |
| `xp-kit-flypad/src/jetway.tsx`, `patches/jetway.mjs` | the bars, the sentence, the switch, the offer |

**Avionics decides everything, A380XGround only draws.** Each works without the other. The airport's bridges are never drawn or moved by
us, only asked for.

### Values between the two plugins (`a380x/xp12/ground/`)

| Name | Type | |
| --- | --- | --- |
| `upper/plan` | float[32] | `ub_plan_pack`; [0] is a serial number, 0 = no plan. It changes only while the bridge stands parked or is not shown |
| `upper/anchor_lat`, `upper/anchor_lon`, `upper/anchor_psi` | double | reference point and true heading of the aircraft the plan was made for |
| `upper/show` | int | 1 = draw it |
| `upper/way` | float | 0 parked, 1 before the last metres, 2 at the door |
| `upper/canopy` | float | 0 folded, 1 on the skin |
| `upper/lamps` | int | 1 while it moves, and 2 s before |
| `place` | int[11] | for each service of `a380x_ground_model.h` the place beside the bridges (`gs_room_places`), 0 = the usual one |
| `upper/status` | int, from A380XGround | about the last plan: 0 loading, 1 ready, 2 textures not found, 3 not copied, 4 object missing or damaged. Asked again at a new flight, a scenery load, and when a plan needs another object or colour |
| `upper/sill_m` | float, from A380XGround | height of the sill of U1L above the ground, NAN = unknown; only for the log |

To the page goes `frame.jet`: `by` 0 not known, 1 openSAM, 2 X-Plane alone; `stage` 0 away, 1 waits, 2 coming, 3 there, 4 leaving, 5 called; `door` [M1L, M2L,
U1L] 0 none, 1 can come, 2 coming, 3 there, 4 leaving, 5 called; `none` 1 = called, and their time is over: "No bridge came?" may be asked; `text`; `upper`;
`samfix` 0 nothing, 1 can be corrected, 2 corrected. It sends `jet call`, `jet send`, `jet upper 0|1`, `jet samfix`; `fp svcjet 0|1` does the same as send and
call.

### Who may order what

* Everything goes through `jetway_order(come)`: button, page, commands, old pages, tug.
* **Never "docked" unless somebody reported it.** Without a report the word is *called*.
* The pilot's wish is kept while something is in its way (beacon, a bridge that is still moving) and given up with a reason, never silently. A press that moves
  nothing is answered on the tablet, too (`j->answer`).
* The order "go" is also carried out when the bridges are still on their way, or when "come" went out half a second before: they arrive, turn round and leave.
* The beacon, openSAM's window, a key or another plugin may move the bridges at any time. We follow: doors shut, ours leaves faster.
* `EMERGENCY OPS`: no slide is disarmed and no door opened.
* The tug drives up while bridges leave, but takes the aircraft only when the doors are shut and all of them are away.
* Replay: nothing is ordered and nothing moves. Pause: our times stand still. A time step is never longer than 0.25 s of the clock.
* A new flight forgets everything, the airport as well: X-Plane and openSAM have put their bridges back, and the scenery may be another one. Until it has been
  read a call waits ("Looking for the bridges of this stand"). A situation file brings the list of services (`fp_services`) back after that. When "called"
  stands in it though we did not write it, it is the pilot's wish from the file, and the bridges are called as soon as the aircraft stands. Nothing else is
  kept: the stand is read and planned again.

### openSAM

Read from its public source (5.5.0-beta-4, checked against 5.6.0) and from `Log.txt`.

| Value | |
| --- | --- |
| `opensam/jetway/number` | bridges chosen; 0 while the beacon is on |
| `opensam/jetway/status` | 2 all docked, 1 can dock, -1 moving (not in which direction), 0 none **or beacon on** |
| `opensam/jetway/door/status[0..1]` | 1 = a bridge is docked at M1L / M2L. True with the beacon on, too |
| `opensam/manage_xp12_jetways` | 1 = it also moves X-Plane's own bridges |
| `opensam/api/jw/state` | since 5.6: 4 can dock, 5 docking, 6 docked, 7 undocking, 8 cannot |

* Only `openSAM/dock_jwy` and `openSAM/undock_jwy` are used. **Never `sim/ground_ops/jetway`**: openSAM drops it while the beacon is on, without a word.
* The beacon counts as off after 3 s. On arrival openSAM docks by itself 8 to 9 s after the beacon went off. An order of ours in the same half second
  would send the bridge back at once, so ours comes after `JET_DARK` = 10.5 s.
* It looks for bridges only after 10 s on the ground; before that "none" is no answer (`JET_SETTLED`).
* **False promise:** at 13 of 942 stands of size F the status is 1 though no bridge can be chosen (CYYC Gate 79, RJAA T2 Gate 96, LFPG Y09). Proof
  is only the change to -1 within a second. After two orders without it the stand counts as "no bridge reaches".
* With `manage_xp12_jetways` 0, or without that value in an older openSAM, it only passes our order on to X-Plane's toggle, and its -1 (for 15 s) and 2 are guesses. We
  then count the toggle ourselves and say *called*, as without openSAM (`jet_ask_guess`); its guess only tells us that somebody else pressed. At a stand with
  SAM's own bridges its values are true in both cases.
* It gives the foremost bridge to M1L and only then looks for M2L. From the order to the door 24 to 57 s, back 20 s, at most 49 s.
* It takes them back by itself when the beacon goes on (2.5 s later the first one moves; our doors need 8 s) and when the aircraft moves more than 1 m.
* `planes.cfg` is read each time an aircraft is **loaded**, not at a new flight with the same one (`a380x_efb_aircraft_loaded`): blocks end at an empty line
  or a `#` line, the first that fits counts, `studio` is "begins with".

**The four lines.** `door_1 -3.05 -0.21 -23.98`, `door_2 -3.58 -0.06 -14.37`, for `icao A388` and a `studio` that begins with
"Non-commercial open-source": change it here when the text in the `.acf` changes. M2L is 0.6 m forward of the middle of the door: the open
leaf then stays between the bellows, and our bridge finds room at a fifth more stands. X-Plane alone docks where `_board_2` of the `.acf` says, which is the
same place. The planner takes whichever applies (`jetway_second_door`): openSAM's list only when openSAM moves the bridge.

### X-Plane alone

* One command for all bridges, `sim/ground_ops/jetway`, a toggle, and no value that tells anything. We count its presses in a handler that comes before
  X-Plane's and lets every press through. It is only installed while openSAM does not move X-Plane's bridges.
* Each bridge has its door from the scenery's author: size code 0 to 3 = M1L, 10 to 13 = M2L.
* The doors open after `jet_seconds()`: 18 s and the way at 0.7 m/s, 25 to 60 s; of two bridges for one door the farther one counts, because nobody knows which
  comes. Where ours must wait for the others it starts 60 s after the call (`JET_BACK`).
* A second call while they are coming does nothing. Only when their time is over it asks "None at the door? Press again within 10 s" and corrects the count.
* Not known: whether X-Plane takes its bridges back when the aircraft rolls. Hence `doubt`: no door opens by itself after that.

### Which bridge reaches which door (`jet_forecast`)

Rows 1500 of apt.dat: place, parked heading, style, size (11-23, 14-29, 17-38, 20-47 m), length and cab heading. Cab pivot 2.8 m in front of the door.
openSAM's choice is `ub_opensam()` in `upper_bridge.h`: it ignores the door that the author gave a bridge, crosses no two and refuses pairs whose tunnels touch.
What stands more than 60 m east, west, north or south of the aircraft it does not see (`jetway_in_sight`; RKSI 267).

| | tunnel to its parked heading | cab to the tunnel | length |
| --- | --- | --- | --- |
| openSAM | -90 to +45 degrees | -90 to +70 | as the size says |
| X-Plane alone | -50 to +40 | -92.5 to +32.5 | up to 2.5 m more |

1861 stands of size F in X-Plane's own airports, the aircraft on the mark: openSAM serves M1L at 554 and M2L as well at 295 of them, X-Plane alone 548 and 241.
Who moves the bridges (`jetway_mover`) also decides which of them stay parked and stand in the way of ours: when that changes, ours is planned again.

### Our bridge: which tower, which way

On a worker thread, never in a frame:

1. `apt_walk` reads the apt.dat files in the order of `scenery_packs.ini`. The first pack that has an airport counts, later ones are skipped, as in X-Plane. 0.1 to
   0.7 s for all 383 MB. Read again after 5 km, a new flight or a scenery reload.
2. The stand is the place where the aircraft stands, or the one it turns into: up to 150 m ahead, 25 m to the side, 45 degrees. A stand's point in apt.dat
   is the nose wheel's, 25.29 m ahead of the reference point.
3. `jet_scenery_read` opens the airport's `.dsf` tile for fixed bridges and buildings (4 to 9 ms). Packed tiles (7z, many bought sceneries) cannot be read:
   planned as if there were nothing.
4. `ub_choose` picks tower, size, pose, parked place and way: about 0.05 s, 1.5 s at most, three times that on a busy computer. When nothing fits it is tried
   once more 2 m further ahead, only for the sentence to the pilot, which is not said when M1L or M2L would lose its bridge there. Of the 555 stands with
   bridges in reach about 470 get ours, whoever moves the bridges ([GROUND_EQUIPMENT.md](GROUND_EQUIPMENT.md); through both plugins 469 with openSAM, 465 with
   X-Plane alone). openSAM's wrong line for M2L leaves room at less than half of them: at 236 ours comes all the same, planned as for the `.acf`, and the two
   cabs overlap by 0.8 to 1.3 m until the list is corrected (the log: "overlaps the bridge at M2L"). When it only fits through fixed things the log says
   "touches the scenery".
5. `gs_room` finds the places for the ground vehicles (about 4 MB while it works). It gets the bridges on both sides: the neighbour's stands in the way of the tug,
   the dollies and the catering at 162 stands. The planner only knows those on the left.

A plan is good for 5 cm and 0.1 degrees. When the aircraft stops somewhere else than expected, `ub_replan` keeps the parked bridge where it stands if it can. The
bridge is shown until the aircraft is 300 m away or flies.

Sceneries whose bridges are not rows 1500 (SAM bridges, for example VTBS and EDDM) have no tower for ours: the main deck works through openSAM, the upper deck does
not.

**Cost.** Nothing goes on: five looks a second, about 100 calls to X-Plane a second at a stand and 80 in flight (with A380XGround 250 and 130), no memory traffic. While
our bridge moves: a few multiplications a frame. Our own code takes less than 1 us a frame on average and 0.04 ms at most (measured at Heathrow with 177 bridges
around, X-Plane's own answers not counted).

### Tests

| | |
| --- | --- |
| `test_part_jetway.c` | the follower against an openSAM and an X-Plane that behave as above, all orders at every moment, 600 long random games |
| `test_part_jetway_world.c` | the follower against a second model of both (`test_jetway_world.h`), written from their rules by somebody else: what the page says is compared with what the bridges do, 4000 random games |
| `test_part_jetway_chain.c` | both plugins together at eleven stands of real airports, for openSAM with the right and the wrong list, 5.6, with its setting off, and X-Plane alone: from the button until the cab touches the door and back; damaged files, missing values, threads |
| `test_part_jetway_adapter.c` | the X-Plane side: airports in files, a slow worker, doors that need 8 s, replay, pause, new flight, plugins that come and go |
| `test_part_jetway_scenery.c` | tiles in every encoding, 6000 damaged ones |
| `test_part_opensam_list.c` | the list: every unexpected content leaves the file as it is |
| `test_efb_adapter.c` (`test_jet_bridges`) | the whole tablet: page, commands, boarding, tug, stairs, EMERGENCY OPS |
| `tools/efb_page_check.script` | the page itself. `stand <bridges -1..2> <openSAM 0..2> <A380XGround -1..4>` makes a stand: 2 2 1 = two bridges, openSAM with the wrong list, all ready |

The openSAM of `test_part_jetway.c`, `test_part_jetway_adapter.c` and the tablet's test is `test_opensam_mock.h`.

### Only the simulator can show

| | How |
| --- | --- |
| Both decks at one stand | WSSS G19 (one airport bridge, both at once), then G18 and E5 (two; ours waits for them), LTFM A7 (without openSAM three at once). Beacon off, wait 10 s, call. Look from outside |
| Height and place at M2L | the same stand before and after the correction of openSAM's list. `Log.txt` must say "found door 2 in cfg_" with -3.58 |
| Open leaf and bellows | look at M1L and M2L from outside with the doors open |
| Does X-Plane open the doors itself? | openSAM removed, slides disarmed, Shift+G "Attach Jetway", watch `sim/cockpit2/switches/door_open[0]` and `[2]` |
| How long X-Plane's bridges need, and whether the beacon or an engine stops them | the same with a watch |
| Do X-Plane's bridges go back when the aircraft rolls? | openSAM removed, bridges docked, doors shut, push back 5 m, look out |
| Which of two door-1 bridges moves | openSAM removed, WSSS G21 or KIAD A24 |
| Is X-Plane's own menu counted? | openSAM removed, Shift+G "Attach Jetway": the page must say *called*. A key for the command is counted for certain |
| A false promise | CYYC Gate 79 with openSAM: the page says *parked*; call, and after 20 s it must say that no bridge reaches the aircraft |
| A third bridge stays parked | EDDF A66, EGKK 558 |
| A parked bridge near the wing while taxiing in | WSSS G18 from outside |
