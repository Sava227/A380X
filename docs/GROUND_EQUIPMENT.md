# Ground equipment

Own vehicles, chocks and cones for this aircraft, called from the flyPad (Ground > Services), the ISCS and the old tablet's pages, and our own
jet bridge to the upper deck. Nothing of X-Plane's own ground service is used except the airport's jet bridges to the main deck. Written on
20 Dec 2026; the upper bridge, the places beside jet bridges and the sounds on 24 Dec 2026. Tested offline, **not yet seen in X-Plane**.
Who calls the bridges, and when: [JET_BRIDGES.md](JET_BRIDGES.md).

| Part | Where |
|---|---|
| Plan: services, times, doors, places, ways | `native/ground/a380x_ground_model.h`, pure C, used by avionics and by the drawing plugin |
| Plan of the upper bridge: tower, pose, way, time; what must stay clear of what | `native/ground/upper_bridge.h`, pure C, used by both plugins |
| Room for the vehicles beside bridges | `native/ground/bridge_room.h`, pure C, asked by avionics once for each plan |
| Decisions: calls, refusals, doors, power, air, pushback | `native/avionics/a380x_efb_flypad.inc` (`fp_services_update`, `fp_ground_key`, `fp_push_update`) |
| State | `a380x/xp12/ground/in`, `a380x/xp12/ground/out` (float[11]), `a380x/xp12/ground/place` (int[11]), all read only; the bridge: `a380x/xp12/ground/upper/` |
| Drawing | plugin `A380XGround` (`native/ground/A380XGround.c`): one `XPLMInstance` per vehicle, standing on the terrain; the bridge: `a380x_upper_bridge.inc` |
| Sounds | `native/ground/a380x_ground_synth.h` (computes them, and the rules: what is how loud when; pure C), `a380x_ground_sound.inc` (plays them) |
| Models | `objects/ground/` in the aircraft, written by `tools/ground/make_ground_equipment.py` and `make_upper_bridge.py` (with `gse_kit.py`) |
| Aircraft file | `tools/acf_settings.py`: X-Plane's own vehicles and chocks off, jet bridge points at the sills of M1L and M2L |

`in`, `out` and `place` are the whole state, so pause, simulation rate, a cancel on the way and a call back while leaving need no code in the plugin.
Avionics without the plugin works, the vehicles are just not seen. The plugin without this avionics draws nothing.
The plugin and the aircraft file belong together: without `_no_default_chocks 1` X-Plane's chocks stand inside ours.

Build: `XPLM_SDK=<sdk> sh native/ground/build.sh` (tests, then `out/mac.xpl` and `out/win.xpl`), installed as
`plugins/A380XGround/mac_x64/A380XGround.xpl` and `.../win_x64/A380XGround.xpl`. The objects have tests of their own:
`python3 -m unittest discover -s tools/ground -p 'test_*.py'` (numpy, Pillow and a C compiler).

## Services

| Index | Name | Page action | Comes / goes (s) | Doors (`door_open_ratio` index) | Vehicles |
|---|---|---|---|---|---|
| 0 | `GS_JETWAY` | `fp svcjet` | | | the airport's bridges and ours: [JET_BRIDGES.md](JET_BRIDGES.md) |
| 1 | `GS_STAIRS` | `fp svcstairs` | 24 / 39 | M1L, M2L (0, 2) | 2 stairs trucks |
| 2 | `GS_BAGS` | `fp svcbags` | 48 / 41 | FWD, AFT, BULK (17, 18, 19): **open at the call, close 22.5 s after the release** (20 s doors that swing above the loaders) | 2 loaders, belt loader, 2 tractors, 5 dollies with ULDs |
| 3 | `GS_CATER` | `fp svccater` | 32 / 46 | M2R, M5R, U1R (3, 9, 11) | 2 main deck trucks, 1 upper deck truck |
| 4 | `GS_FUEL` | `fp svcfuel` | 29 / 27 | none | 2 hydrant dispensers |
| 5 | `GS_GPU` | `service gpu`, `fp svcgpu` | 23 / 24 | none | 2 ground power units |
| 6 | `GS_ASU` | `fp svcasu` (new) | 20 / 23 | none | air starter |
| 7 | `GS_ACU` | `fp svcacu` (new) | 21 / 27 | none | air conditioning |
| 8 | `GS_WATER` | `fp svcwater` (new) | 26 / 28 | none | water truck, lavatory truck |
| 9 | `GS_TUG` | `fp pushstate 0` | 24 / 22 | none | towbarless tug |
| 10 | `GS_CHOCKS` | `service chocks` | there or not | none | 5 chock sets, 10 cones; follows `sim/flightmodel2/gear/is_chocked` |

State of a service: `on` (wanted), `in` 0..1 (arrival done), `out` 0..1 (departure done). `in = 0` away, `in = 1, out = 0` at the aircraft. Cancelled on the way: `in` runs back. Called back while it leaves: `out` runs back. Nothing jumps.
Stairs and catering wait 8.5 s at the aircraft (`hold_s`) while the doors close (8 s).

## Places at the aircraft (metres, +x left, +z forward; heading clockwise from the nose)

"Edge" = the docking edge at the sill; the others give the rear axle (tug: the cradle).

| Vehicle | x | z | Heading | Platform to | Reason for the place |
|---|---|---|---|---|---|
| Stairs M1L | edge 3.01 | 28.83 | 98.9 | sill y 1.001 | square to the skin, which is turned 8.9 deg at M1 |
| Stairs M2L | edge 3.44 | 18.65 | 90 | 1.001 | |
| Catering M2R | edge -3.56 | 18.75 | -90 | 1.001 | |
| Catering upper U1R | edge -3.50 | **15.05** | -90 | 3.885 | 0.85 m ahead of the door's middle: the wing's leading edge is at z 15.1 there |
| Catering M5R | edge -3.18 | -18.55 | -80.3 | 1.001 | skin turned 9.7 deg |
| Loader FWD | edge -2.03 | 23.45 | -90 | -1.262 | |
| Loader AFT | edge -2.09 | -13.03 | -90 | -1.268 | |
| Belt loader BULK | edge -2.13 | -16.15 | -90 | -0.739 | |
| Tractor + 3 dollies | -14.6 | 33.2 | 0 | | train beside the FWD loader, dollies 3.6 / 7.1 / 10.6 m behind |
| Tractor + 2 dollies | -14.6 | -15.4 | 180 | | beside the AFT loader |
| Dispensers | 19.8 / -19.8 | 3.0 | 0 | 1.75 below the couplings at (18.82, 1.78, 3.00) | between the engines |
| GPU near / far | -4.6 / -7.5 | 33.4 | 180 | | receptacles at (-0.54, -1.49, 29.31) |
| Air starter | 8.4 | 23.6 | 90 | | between the two stairs |
| .. beside bridges | -11.0 | 27.9 | 0 | | between the FWD loader and the ground power units; hoses under the fuselage |
| Air conditioning | 8.9 | 15.3 | 90 | | hoses to the belly fairing |
| .. beside bridges | 3.3 | 23.0 | 180 | | close along the fuselage, under the cabs; the same couplings |
| Water | 7.8 | -10.2 | 90 | | panel at (-0.40, -1.94, -8.69) |
| Lavatory | 4.7 | -21.6 | 55 | stand 1.6 below (0.28, -0.63, -18.20) | |
| Tug | 0 | 30.24 | 0 | | cradle at the nose wheel axle; beside bridges only its way is another |
| Chocks | nose 0 / wing +-6.165 / body +-2.63 | 30.24 / 1.77 / -1.87 | 0 | | one object per gear |
| Cones | +-41.2, +-25.8 (2x), +-17.9, 3.4, 0 | -15.5, 6.4, -5.2, 11.6, 35.6, -38.9 | | | wing tips, engines, nose (not beside bridges: the air conditioning passes there), tail |

Platforms follow the **live** height of the sill (`point_height()`, 0.5 s smoothing), because the aircraft sinks while it is loaded and fuelled.

## Ways

3.2 m/s, 0.9 m/s2, the last 4 m at 1 m/s; away from the aircraft the same backwards. The ways are lists of arcs and straights (`GS_F/GS_B/GS_FR/GS_FL/GS_BR/GS_BL`). Then the platform goes up (4-12 s), in the last quarter the bridge plate, hose or cable comes out
(`gs_view().raise`, `IV_LIFT`, `IV_BRIDGE`). Steered front wheels and turning wheels come from the same path (`curve`, `rolled`). The ways in are 27-56 m long; a vehicle appears at the start of its way and vanishes at the end of its way out.

Where they come from and the ground they sweep (outlines in the table `gs_types`, way in and out together; x + left, z + forward; the nose is at z 35.5, the tail at -37.9):

| Group | Starts at (x, z) | Sweeps x | Sweeps z |
|---|---|---|---|
| Stairs M1L / M2L | front left (29, 45) / (33, 28) | 2.8..35 | 6..48 |
| Air starter / air conditioning | front left (32, 33) / (37, 25) | 3.5..39 | 5..38 |
| .. beside bridges | front right (-21, 37) / (-18, 41), ahead of the nose | -32..6 | 18..54 |
| Catering M2R / U1R, loader FWD | front right (-35..-39, 32..38) | -42..-2 | 2..45 |
| Train FWD (4 vehicles) | front right (-36..-46, 36) | -46..-13 | 17..45 |
| Ground power | front right (-25..-28, 43) | -29..1.5 | 29..45 |
| **Tug** | front **left** (28, 40), crosses ahead of the nose to x -14, backs onto the nose gear | -14..36 | 28..53 |
| .. beside bridges | front **right** (-32, 40), all of it backwards | -40..2.3 | 28..53 |
| Catering M5R, loader AFT, belt loader, train AFT | behind right (-23..-40, -38..-51) | -42..-2 | -62..-2 |
| Water, lavatory | behind left (24, -42) / (14, -52) | 0..25 | -56..-2 |
| Dispensers | behind (+-19.8, -41); the right one leaves forwards between the engines, the left one backwards, because bridges stand before it | -50..37 | -43..25 |

All services called at once, sent away at once, and the tug after them: no two vehicles touch (outlines without mirrors, looked at every 0.1 s; `test_ground_model.c`). The least is 0.14 m, between the
driver's stand of the AFT loader and the belt loader, both at the aircraft.
The start times in the table (`in_at`, `out_at`) are there for that: with other times the M5R truck drove through a dispenser, and the AFT loader through the belt loader.

## Beside jet bridges

The airport's bridges and ours stand where the air starter, the air conditioning and the tug come from. So those have a second row in `gs_vehicles[]` (`GS_BESIDE`), and all services change
together: the second places are free of the vehicles at second places, not of those at usual ones. `gs_room()` looks at every bridge parked, docked and in 48 places on each of
two lines between (their real way is not known), at ours in 90 places, and at every vehicle at its place and every 0.5 m of its way, with 0.55 m between them. It takes about
15 ms, on avionics' worker thread, once for each plan.

Its list of bridges is longer than the planner's: **both sides of the aircraft** (x -62..62, z -15..82, the 16 nearest to (0, 10)), also where the stand has no bridge itself. The neighbour's bridge is parked where
the tug, the front dolly train, the loaders and the catering drive: at 162 of the 555 stands below something of ours would go through it.

Its answer is one number for each service, `a380x/xp12/ground/place`:

| Bits | |
|---|---|
| 0 | 1 = the places beside bridges |
| 1-2, 3-4, .. | for the 1st, 2nd, .. row of the service in `gs_vehicles[]` (`gs_seen()`): 0 it drives, 1 a bridge is in its way: it is not seen to drive, but stands there when its time is over, 2 a bridge is at its very place: it is not seen at all |

A service keeps its number until it is away again (`gs_room_places()`). 0, or no such dataref: everything as usual. Power, air and the times do not depend on any of this.

* **Stairs** have no second place. `GsRoom.no_stairs` = the parked bridges stand where the stairs drive: avionics refuses them and says so. That is so at nearly every stand with bridges.
* The **tug** comes from the right beside bridges, through the way of catering, cargo and air conditioning: `gs_tug_may_come()` tells when these are gone.
* At 327 of the 555 stands of size F with bridges in X-Plane's own airports every vehicle is seen to come, stand and leave, at 365 where X-Plane moves the bridges. Elsewhere some only appear at their
  places, most often at the right, beside the neighbour's bridge: the front dolly train (97 stands), the tug (89), the upper deck's catering (73), the right dispenser (72), the air conditioning (40).
  Not seen at all: the left dispenser at 50 (a bridge stays parked between the engines, the right one is there), the front dolly train at 6, the air starter at 5.
* Air starter and air conditioning have two sets of hoses, both to the same couplings; `gs_hook()` chooses.

## Upper bridge

X-Plane has no moving bridge that reaches an upper deck. The parts of its fixed A380 bridge do not fit either: their legs stand where the stairs and legs of the bridge at M2L stand, and their canopy
leaves 0.7 m open at the top of U1L. So this is an object of our own, in the clothes of X-Plane's bridges. It stands on the tower of one of the airport's bridges, one level higher: its mast goes round the
airport's column, so no surface is shared.

`a380x_jetway.inc` (avionics) plans, times and decides. `A380XGround` knows none of the reasons; it makes a pose from three numbers and puts it on the ground.

### The plan (`upper_bridge.h`)

Everything is computed in the frame of a plan: metres, x + left of the aircraft's middle, z + forward, heights above the apron, the aircraft's reference point at z 4.95. An `UbAnchor` ties it to a place on the
earth: **the plan belongs to the stand, not to the aircraft**, the bridge stays when the aircraft goes.

| Function | |
| --- | --- |
| `ub_choose` | which tower, which of two lengths, which floor, pose at the door, parked place, way. Usually less than 10 ms, half a second at one of 100 stands, 1.5 s at most; 0.3 MB of the caller's memory (`UbWork`): for a worker thread |
| `ub_replan` | the aircraft has stopped beside its place: from the same tower and parked place to the door. Found in 97 of 100 cases at 0.5 m and 2 degrees, 95 at 1 m, 88 at 2 m. Otherwise avionics makes a new plan, and the parked bridge changes its place |
| `ub_opensam`, `ub_roles` | which bridges of the airport go to M1L and M2L, and which stay parked: see below |
| `ub_together` | may it move while the airport's bridges move, whatever they do? |
| `ub_schedule`, `ub_progress`, `ub_canopy` | seconds to way and canopy; let the seconds run backwards and it leaves |
| `ub_plan_pack`, `ub_plan_unpack` | the plan as float[32]; what cannot be drawn is refused |
| `ub_way`, `ub_drive`, `ub_wheels`, `ub_object` | way to pose, drive, wheels and the values of the object |

The way: 0 = parked, 1 = 2 m before the door, 2 = at the door. Everything is a function of it, so a pause, a low frame rate or a jump in time can break nothing. The drive under the legs turns on the spot where the way
has a corner, and its wheels roll exactly as far as the ground passes under them. To the door it needs 25 to 65 s, then 5 s for the canopy; the stairs go down with the canopy.

Room that is kept, in this order: 0.5 m beside and 0.25 m above everything, 5 m from the parked bridge to the aircraft that taxies in; else 0.25 m, 0.15 m and 3.5 m, then 2.5 m; at last the same as the second, but
through fixed lower bridges and walls of the scenery, as little as possible. Planned again beside its place 0.3 m to the aircraft are enough, in the end 0.1 m to the other bridges. The way keeps clear of the airport's
bridges where they park and where they dock, the parked place also of everything they may pass between the two, because their real way is not known. The search looks at 40 places of many ways; the one it takes is
looked at once more, in steps in which no part of the bridge moves more than 0.10 m.

**Who moves the airport's bridges decides which of them leave their places** (`UbOpt.who`), and one that stays parked is in our way all the time.

* `UB_OPENSAM`: of the bridges that reach a door the two that stand farthest forward, the first goes to M1L, the second to M2L. The aircraft half a metre to any side can change that, and a tower more than 60 m from its
  middle may be out of openSAM's sight: what is possible counts.
* `UB_XPLANE`: a bridge only goes to the door that its row in apt.dat names (size below 10: M1L, else M2L). Of two for one door nobody knows which.
* `UB_ANYBODY`: not known, all of it is possible: about 380 stands instead of 470. Avionics plans again when openSAM comes or goes.

Two bridges at one tower (LTFM, for aircraft on either side of it) are two bridges, each with its place and its way.

Of the 555 stands of size F with bridges in X-Plane's own airports **470 get the upper bridge with openSAM, 468 with X-Plane alone**. The others with openSAM: no room at the door 45, no free way 19, no room to park 15,
no tower in reach 6. At 244 of the 470 it has to wait until the airport's bridges have left their parked places, at 205 it may move together with them (X-Plane alone: 170, 269). At 69 its stairs stay folded, at 124 the
cab passes 1.5 m above the front of an engine. Of the 3259 stands of size E 2630 and 2641. (JET_BRIDGES.md counts a few less: there avionics reads the walls out of the scenery itself.)
That is with the airport's bridge 0.6 m forward of the middle of door M2L (`UbOpt.m2z`), where openSAM docks it after our correction of its list. In the middle of the door 397 and 408 stands are left, at the place in
openSAM's own list 242; there avionics lets the two cabs overlap instead.

The planner knows simple shapes only (boxes and discs with a height). They were compared with the real ones, triangle by triangle: our object, the aircraft with its doors open and X-Plane's bridges, parked, at the door and in
eight places between, at every fourth stand of size F and every thirtieth of size E. Least distance to the aircraft 0.74 m at the legs and 1.00 m at the tunnel, to the airport's bridges 0.36 m (E: 0.22 m at KPIT C59);
slats and a wing that bends change nothing. One thing is left out on purpose, because no tunnel could pass over it everywhere: the thin rail round the ladder on the roof of X-Plane's cab. It ends 29 cm below our tunnel at
CYYC Gate 35B, 27 cm at PAFA Gate 6 and touches it from below at WMKK C37. The open door swings 7 cm above the floor of our cab, 5 cm when the aircraft leans.

### The object (`tools/ground/make_upper_bridge.py`)

`python3 tools/ground/make_upper_bridge.py <out dir>` writes `a380x_upper_bridge_{s,l}{0..3}.obj`: s reaches 13.1 to 30.8 m, l 18.5 to 47.0 m; the digit is the style of apt.dat: 0 light, 1 light with glass, 2 dark, 3 dark
with glass. Origin on the ground at the tower's axis, the tunnel runs along -z. Three sections that slide, lifting legs, a drive that steers, stairs, a cab that stays level, a canopy cut to the skin at U1L.

| Value (`a380x/xp12/ground/j/..`) | |
| --- | --- |
| `floor` | floor at the tower above the ground there, m |
| `pitch` | tunnel, degrees, + cab end up |
| `length` | tower to cab pivot along the tunnel, m |
| `cab` | cab against the tunnel, degrees, + right |
| `legs` | floor above the ground at the legs, square to the tunnel, m |
| `steer` | drive against the tunnel, degrees |
| `wheel_l`, `wheel_r` | wheels, degrees |
| `stairs` | degrees below the tunnel, 0 = folded |
| `canopy` | 0 folded, 1 on the skin |
| `lamps` | 1 = beacons |

| | Triangles to 400 m / to 2500 m | Vertices | File |
| --- | --- | --- | --- |
| s solid / glass | 2512 / 698, 3268 / 818 | 6170, 7922 | 423, 541 KB |
| l solid / glass | 2524 / 710, 3664 / 878 | 6218, 8834 | 426, 603 KB |
| one of X-Plane's bridges | 3768 to 4704 | 8682 | |

One instance, about 30 draw calls for both levels of detail. Without a plan nothing is loaded, drawn or probed. While it moves: two terrain probes a frame; while it stands: four a second, and no new pose.

**Textures.** The objects ask for `jetway_1_*` and `jetway_2_*`, X-Plane's own pictures. They belong to Laminar Research and are **never part of this project, the package or the installer**. The plugin copies them on the
pilot's computer from `Resources/default scenery/airport scenery/textures` into `objects/ground/`, 128 KB in each frame, when a bridge of that colour is asked for the first time (2.6 MB on disk and a few MB of
memory). A copy that is the same is not written again; a new one is written beside the old one and takes its place when it is complete.

| `upper/status` | |
| --- | --- |
| 0 | loading, or nothing asked for |
| 1 | ready |
| 2 | X-Plane's texture is missing or damaged |
| 3 | the copy could not be written, and there is no old one |
| 4 | object missing or damaged, or a plan that cannot be read (parts of two versions of the aircraft) |

2, 3 and 4 give one line in `Log.txt` ("no bridge to the upper deck: ..") and are tried again at the next flight.

### On the ground (`a380x_upper_bridge.inc`)

* The tower, the drive and the foot of the stairs each stand on the terrain below them. A height more than 2.5 m off the apron is a roof that a scenery made solid: the apron counts.
* From way 0.6 on the cab's floor comes to 0.10 m below the **live** height of the sill and then follows it at 0.1 m/s while the aircraft is loaded. `upper/sill_m` tells the height above the apron.
* X-Plane moves and turns its local axes: the anchor is latitude, longitude and true heading, and it is put into local coordinates at the height of the ground (X-Plane's x and z depend on the height).
* Nothing is drawn in a replay.

### Tests

`test_upper_bridge.c` (in `build.sh`): the pose against numbers of another program; the shapes of X-Plane's bridge against points measured on it, also where a short one leans over; 43 real stands as a table, once with openSAM and
once with X-Plane alone, with every reason and with what openSAM does there (from another program); 400 places along every way against aircraft, walls and bridges, those that stay parked included; wheels that never slip and
speeds at 100 and 15 pictures a second; the aircraft 0.5 m and 2 degrees beside its place; the plan as floats; the vehicles beside each stand, with the neighbour's bridge at the right. `--plan` prints what was chosen.
`test_upper_walls.h`: stands between walls and fixed bridges, for the same test.
`test_ground_plugin.c`: the plugin with real files in a folder of its own: copy, interruption, no write access, damaged files, slope, roof, moving axes, replay, new flight, plugin off and on.
`tools/ground/test_upper_bridge.py`: the object drawn at the plugin's values: wheels and stairs on the ground, the floor's edge at the door, the canopy on the skin, everything inside the shapes the planner keeps clear, the same
numbers on both sides.

### Another style

1. `make_upper_bridge.py`: one more entry in `main()` (texture, glass or not). Another picture needs its own areas like `JetwayTexture.at`. A bridge of another shape: `bridge()`, and then the shapes in `ub_up_shapes()`; the test tells when they do not enclose it.
2. `ub_plan_unpack()` refuses a style above 3; `up.objects[8]`, `up.asked[8]` and `up_file()` count four of them.
3. Another picture: `up_prepare()` chooses the colour, `up_files[]` the files. A picture of our own is not copied, it lies beside the object.
4. The style comes from the airport's row in apt.dat (`UbTower.style`); avionics has to give the new number.

## Rules (decided in avionics)

| Event | What happens |
|---|---|
| Call while the aircraft rolls (0.5 kt or more) or flies | refused: "Ground services need the aircraft parked on the ground" (as today) |
| Call while the tug is there | refused (as today) |
| Jet bridges while the stairs are there, stairs while bridges are there or parked in their way | refused with a text |
| Beacon switched **on** | stairs, cargo, catering, fuel, air conditioning, water leave. Jet bridge, ground power and air starter stay: they may be needed for the engine start |
| Aircraft rolls (0.5 kt or more) | everything leaves, its doors close at once; the electrics unplug at 1 m/s (`a380x_elec_adapter.inc:742`) |
| Tug called | everything leaves except ground power and air starter; the tug takes the nose gear when it is there **and** the others are gone. Beside bridges it sets off when `gs_tug_may_come()` allows it |
| Parking brake released | **nothing, on purpose**: with chocks in, the crew releases it (brake cooling), and the pushback needs it released |
| Take-off, new flight, aircraft reloaded | cleared at once |
| Aircraft put elsewhere (more than 3 m from where it was called) | its vehicles are not drawn |
| Replay | nothing is drawn (the recording has no vehicles) |
| Pause, simulation rate | `fp_update` gives `sim_dt` = 0 in a pause, x rate otherwise: the vehicles stop or hurry with the simulation |
| Several monitors, external views | nothing to do: instances belong to the 3D scene and every view draws them |
| FlyByWire's own logic | draws nothing on the ground; its Wasm only reads PUSHBACK ATTACHED / EXTERNAL POWER, which do not change |

## Power and air

* **External Power** calls two ground power units. AVAIL comes on when they stand there, 23 s after the call; sending them away disconnects
  first. A connection made elsewhere (preset, turnaround start, hardware command) puts the units there at once. X-Plane's GPU truck is no
  longer requested.
* **Air Starter** opens `sim/cockpit2/bleedair/actuators/gpu_bleed` while the unit stands there, and the engines accept it as start air
  (`a380x_eng_start.inc`), so a start without the APU is possible.
* Air conditioning, water and lavatory are only shown.

## Doors (metres, object frame; even index = left)

| Door | Index L/R | Sill y | Skin abs(x) | z centre (from..to) | Sill above ground | Open leaf (covers the side **forward** of the opening) |
|---|---|---|---|---|---|---|
| M1 | 0 / 1 | 1.001 | 3.052 | 28.853 (28.158..29.548) | 5.13-5.27 | abs(x) 2.31..3.61 (3.80 on the way), z 29.08..30.87 |
| M2 | 2 / 3 | 1.001 | 3.579 | 18.650 (17.990..19.310) | 5.30-5.41 | 3.28..4.37 (4.56), z 18.95..20.57 |
| M3 | 4 / 5 | 1.001 | 3.571 | 2.439 (1.782..3.095) | 5.57 | over the wing |
| M4 | 6 / 7 | 1.001 | 3.565 | -9.655 (-10.311..-8.999) | 5.77 | 3.28..4.35, z -9.35..-7.74 |
| M5 | 8 / 9 | 1.001 | 3.330 | -18.587 (-19.244..-17.931) | 5.92 | 2.94..4.22 (4.31), z -18.27..-16.75 |
| U1 | 10 / 11 | 3.885 | 3.377 | 14.197 (13.542..14.852) | 8.26-8.35 | 2.60..3.93, z 14.82..16.17 |
| U2 | 12 / 13 | 3.882 | 3.363 | -5.205 (-5.860..-4.549) | 8.58 | |
| U3 | 14 / 15 | 3.880 | 3.364 | -14.097 (-14.752..-13.441) | 8.72 | |

Skin yaw: M1 +8.9 deg, M5 -9.7 deg. Door leaves come down to y 1.00-1.03 (main) and 3.89 (upper): platforms end just below the sill, and a rail or canopy on the forward side starts outboard of 3.9 m (M1), 4.6 m (M2, M4), 4.4 m (M5), 4.0 m (U1).

| Cargo door (all on the RIGHT, -x) | Index | z | Sill y / above ground | Open leaf |
|---|---|---|---|---|
| FWD | 17 | 21.876..25.022, centre 23.45 | -1.262 / 2.96-3.08 | x -6.32..-3.29, y 0.836..1.398 |
| AFT | 18 | centre -13.03 | -1.268 / 3.56 | x -6.28..-3.31, y 0.807..1.41 |
| BULK | 19 | centre -16.05 | -0.739..-0.053 / 4.14 | opens inward and up |

Door times: passenger 8 s, cargo 20 s (A380XDoors).

## Models

`gse_kit.py` (boxes, tubes, wheels, lattices, hoses, scissor lifts, atlas, OBJ8 writer) and `make_ground_equipment.py <out dir> [font]`. All shapes come from numbers: no library object, no photo, no maker's name or livery. The labels use Manrope Bold (OFL, already in the project).
The generator is deterministic: a second run gave the same 21 files byte for byte. `test_ground_equipment.py` compares the outlines with the table in C and looks where the hoses end.

| Type | Copies | Vertices | Triangles | Size w x h x l, platform down (m) |
|---|---|---|---|---|
| stairs | 2 | 5566 | 3176 | 2.7 x 4.3 x 9.0 |
| catering | 2 | 4930 | 2732 | 2.9 x 3.6 x 8.5 |
| catering_upper | 1 | 5430 | 3062 | 2.9 x 3.8 x 10.9 |
| loader | 2 | 5648 | 3170 | 3.8 x 2.8 x 10.4 |
| belt_loader | 1 | 3122 | 1766 | 2.0 x 2.0 x 9.0 |
| tractor | 2 | 2728 | 1500 | 1.5 x 2.1 x 3.4 |
| dolly (with ULD) | 5 | 2074 | 1106 | 2.1 x 2.1 x 3.9 |
| dispenser | 2 | 8454 | 5616 | 2.8 x 3.3 x 7.1 |
| gpu | 2 | 6418 | 4296 | 2.5 x 2.4 x 5.3 |
| asu | 1 | 7330 | 5206 | 2.8 x 2.7 x 6.6 |
| acu | 1 | 8286 | 6194 | 2.8 x 2.6 x 7.0 |
| water | 1 | 4618 | 2764 | 2.6 x 2.5 x 6.3 |
| lavatory | 1 | 4476 | 2668 | 2.4 x 3.0 x 6.5 |
| tug | 1 | 3192 | 1754 | 4.2 x 2.5 x 10.3 |
| chocks nose / wing / body | 1 / 2 / 2 | 480 each | 368 each | 1.7 / 2.1 / 2.1 wide |
| cone | 10 | 552 | 278 | 0.5 x 0.8 |

46,392 triangles in the files (one of two sets of hoses is drawn), about 71,000 for all 39 vehicles at once; 7.1 MB on disk.

* **One atlas for everything** (fewer state changes): `a380x_gse.png` 2048 x 2048, `a380x_gse_nml.png` (R, G = normal, B = metalness, A = gloss), `a380x_gse_lit.png` (lamps, displays). 1832 of 2048 rows used.
* Header: `TEXTURE`, `TEXTURE_LIT`, `TEXTURE_NORMAL`, `GLOBAL_specular 1.0`, `NORMAL_METALNESS`; `ATTR_LOD 0 900`, cones and chocks 300 m. Further away nothing is drawn.
* Driving lights and beacon: `HGV_headlight`, `HGV_taillight`, `HGV_roto_beacon_fwd/aft` inside `ANIM_hide` on `lamps`, and `ATTR_light_level 0 1 a380x/xp12/ground/v/lamps`. On only while something moves; always on the tug.
* No `ATTR_hard`: a hard surface under the aircraft's wheels would throw it.

## Sounds

Every vehicle and the upper bridge sound like what they do. All of it is computed by the plugin itself: there is no recording and no sound file. When the first
vehicle or bridge comes on the screen a thread computes all sounds, once, in about 0.1 s of processor time; before that nothing is computed. They take 1.24 MB,
while they are computed 2 MB.

| What | Heard | dB(A) at 7 m |
|---|---|---|
| Stairs, water, lavatory truck | diesel with 4 cylinders, 750 rpm at idle; higher and louder while it drives and lifts | 63 .. 72 |
| Catering, dispenser, trucks of the units | diesel with 6 cylinders, 650 rpm; air brakes when it stops | 65 .. 75 |
| Loaders, belt loader, tractors | diesel with 4 cylinders; loaders work hardest while they lift | 63 .. 76 |
| Tug | big diesel; idles with the nose gear on its cradle, works while it pushes | 70 .. 81 |
| Platforms | gear pump on the way up, quieter on the way down; a soft contact at the sill | 71 |
| Ground power | diesel at 1500 rpm and 400 Hz hum, from the moment it is connected until it is released | 76 |
| Air conditioning | the same engine, a blower, a compressor | 79 |
| Air starter | diesel at 1800 rpm, screw compressor, rushing air | 83 |
| Dollies | small wheels on concrete, loose iron; silent when they stand | 68 at full speed |
| Reversing | 1250 Hz, half a second on and off, only while the wheels turn backwards; never for a tug that holds the aircraft | 72 (87 at 1.2 m) |
| Upper bridge, drive | electric motor and gears, they follow the speed; rubber wheels below | 78 and 73 at 0.8 m/s |
| Upper bridge, beeper | 880 Hz, 0.3 s in every 1.25 s, from the flashing lamps until the canopy begins to move | 77 (94 at 1 m) |
| Upper bridge, legs, canopy | screws, while they move the cab by more than 8 mm/s; a little motor and cloth | 75, 69 |
| Upper bridge, contact | a soft bump of its rubber at the door | 67 |

An engine that is not needed at the aircraft idles for 4 s and is switched off: stairs, catering, tractors, and the trucks that carry power and air. Loaders, dispensers,
water, lavatory and the tug idle. A bridge that stands is silent. Two vehicles of a kind differ by up to 7 % in pitch and 2 dB.

**How loud.** Public figures: data sheets of ground power units say 72 to 75 dB(A) at 7 m, beside an aircraft on a mobile unit 77 to 83 were measured; IATA's AHM 910 allows ground
equipment 85 dB(A) at 4.6 m, that is 81 at 7 m; portable diesel compressors have 70 to 80 dB(A) at 7 m, and an air starter is four times as big; the quiet class of truck beepers has
87 dB(A) at 1.2 m; the European standard for passenger bridges (EN 12312-4) wants 80 to 100 dB(A) at 1 m, American bridges ring a bell of 98 dB at 3 m. What is not in this list is our
estimate. 106 dB(A) is full scale. Our engines at idle are 11 dB quieter on that scale than in reality: in the simulator they span 13 dB from idle to take-off, in reality more than 30,
so what is quieter than they are has to be lifted in the same way.

X-Plane's own surroundings, measured from the sound banks it ships with FMOD's public functions, dB(A) under full scale, against ours in the same way:

| 10, 20, 40 m away | X-Plane's | ours |
|---|---|---|
| Jet bridge that moves | -24, -23, -30: a high squeal of 1.5 to 4 kHz | -36, -41, -47, lower in pitch |
| Ground power | -36, -39, -45 | -32, -38, -45 |
| Reverse beeper | -36, -37, -43 | -42, -48, -54 |
| Beeper of the catering truck, of our bridge, while it sounds | -26, -31, -31 | -34, -40, -46 |
| Ambience of an airport, by day | -36 everywhere | |

So the bridge is nearly as loud as our ground power unit: heard well 20 m away through the ambience, at 40 m only just. The airport's bridges are some 12 to 18 dB louder but have next to nothing below
800 Hz; there ours is the louder one at the same distance, so its drive and its beeper are heard beside them.

The plugin takes the distance off itself: half as loud at twice the distance, from 3.5 m on. No document says which of FMOD's ways X-Plane uses, and with one of them a truck 40 m away would be 23 dB
too loud. So FMOD is told that nothing is taken off nearer than 2 km, and gives only the direction, 120 degrees wide: a truck beside the listener reaches his other ear too. The sounds play on the bus
of the aircraft's outside sounds, so X-Plane's slider for these and the flyPad's exterior volume act on them. Inside, the aircraft's sound bank muffles this bus by 10 dB(A), a shut fuselage takes
another 16 (engines) or 24 (beepers, pumps, motors); an open cockpit window or door gives back two thirds of that. All together they never get louder than -22 dB(A) under full scale; the aircraft's
warnings have -20 to -14.

Measured in the test's scene (ground power on, loaders and bridge arriving), loudest second, dB(A) under full scale: on the apron 12 m left of the nose -28, terrace 40 m ahead of the nose -42, captain with
shut windows -55, with an open side window -44. With every vehicle at work: captain -55, side window open -44, in the cabin -53, with an open door -47. For comparison our engines at idle: 60 m ahead -29,
captain -32.

**Who plays.** Six loops and two single sounds at most, the loudest at the camera first. One that plays gives way only to one that is 4 dB louder, and the bridge counts 5 dB more, so nothing
flutters. Loops begin and end at volume 0. Beyond hearing, in a pause, in a replay and with X-Plane's sound off nothing plays. FMOD gives up these sounds before any warning (priority 210 of 256).

**When something is missing.** X-Plane's sound functions are looked up by name. Without them (before X-Plane 12.04), without memory or a thread: no sounds, one line in Log.txt that begins with "A380X
ground equipment: no sounds", and everything else as ever. A sound that X-Plane refuses is tried again after 2 s, any sound no more than twice a second. One that X-Plane forgets without a word (its sound
system can be built anew) is missed within a second, from the answer to its volume, and begins again.

**The end of a sound.** X-Plane tells it once; its header does not say when. Until then FMOD may read the samples, so they stay in memory, even after the plugin was stopped; Log.txt says so in one line. Every
sound has a number that never comes again: an end that is told late takes no newer sound away.

Tests, both in `build.sh`: `test_ground_synth.c` (each loop: seam, peak, no direct current, spectrum; each vehicle from the call to the departure at three frame rates; `--table` prints the levels) and `test_ground_sound.c`
(the plugin against a sound system that is as strict as X-Plane's documents and really plays; what these leave open in every way: ends told at once or late, FMOD's three ways with distance; every failure above;
an hour with everything there; 200 random episodes with the address and undefined-behaviour checkers;
`--scene <folder>` prints the levels of the scene second by second and writes five wav files to listen to).

## Traps

1. `tools/efb_cockpit_devices.py` lists `in` and `out`, `tools/avionics_provider.py` the others (`JETWAY_DATAREFS`); `build.py` refuses to build when the lists differ.
2. Instance datarefs are registered before the first object loads, the name list ends with NULL, always all of them.
3. No XPLM 4.2 functions: the plugin would not load in older versions. The shift of the local origin is handled in `anchors_follow_origin`.
4. Front faces of OBJ8 are clockwise; a vehicle looks along -Z (heading 0), the aircraft's objects along +Z.
5. The AFT loader, the belt loader and the M5R truck are 0.14-0.34 m apart. Do not widen them.
6. The parking brake does not send vehicles away: with chocks in, the crew releases it, and the pushback needs it released.
7. Buildings and other aircraft are not looked at when vehicles drive; the tug needs about 10 m of free ground ahead of the nose. Jet bridges of apt.dat are looked at, on both sides: `gs_room()` needs its own list.
8. `ATTR_hard` must not be used: a hard surface under the wheels throws the aircraft.
9. `objects/ground/jetway_*` on a pilot's computer are copies of X-Plane's files: never commit or pack them, and an installer must not call them damage or delete them.
10. The numbers of `upper_bridge.h` and `make_upper_bridge.py` belong together, and so do the outlines in `gs_types` and the vehicles. The tests in `tools/ground` compare them.
11. No names like `near`, `far` or `small` in the headers: `windows.h` makes macros of them.
12. A bridge of the airport may stand a little elsewhere than `upper_bridge.h` thinks. Do not cut its room smaller than 0.25 m to win a few stands. (0.1 m only when it plans again for an aircraft that stands beside its place:
    the pilot has seen the bridge wait for him.)
13. A plan is made for the one who moves the airport's bridges. `ub_std` has nobody in it (`UB_ANYBODY`): safe, but a fifth of the stands is lost. Set `UbOpt.who`, and plan again when it changes.

## To look at in X-Plane (not done yet)

1. Gate with a jet bridge, cold and dark: call every service in turn, then all at once. Look at: standing on the ground, platform at the sill, no truck through a wing, engine or another truck, doors in time.
2. A sloping stand (the probe's pitch and roll), and a stand far from the scenery's reference point.
3. Load 100 % fuel and payload while the stairs stand there: the platform follows the sill down.
4. External Power: units drive in, AVAIL after 23 s, **no second GPU truck of X-Plane**; units leave and power goes when pressed again. Turnaround start: units are there at once.
5. Chocks: only ours are visible, and the aircraft does not roll on a slope with the brakes off (`_no_default_chocks 1`).
6. Pushback: others leave, tug arrives from the front left, turns with the nose wheel up to 70 deg, no lag or jitter at 30 fps; leaves when released.
7. Beacon on with stairs there: they leave. Taxi away with everything there: everything leaves, nothing is dragged along.
8. Replay of a turnaround: no vehicles, and they are back afterwards. Pause and 4x rate.
9. Night: beacons and headlights only while driving, lit parts not too bright, shadows.
10. Engine start on the air starter with the APU off.
11. Both configurations: with and without A380XWasm. Windows/Vulkan: plugin loads (Log.txt line "A380X ground equipment: ready").
12. Frame rate with all 39 vehicles against none.

The upper bridge:

13. WSSS G19, then G18, and LTFM A7, with openSAM and without it: call the bridges. Ours comes to U1L, no part of it touches the aircraft, the open door or another bridge; canopy on the skin, floor just below the sill.
14. The two bridges of the airport beside ours, docked: do they stand where `upper_bridge.h` thinks (heights 5.15 m and 5.30 m at the doors; at M2L 0.6 m forward of the door's middle with openSAM, in the middle with X-Plane alone)? Watch their way there, too.
15. The first call after installing: `jetway_1_*` or `jetway_2_*` appear in `objects/ground/`, the bridge is not grey or white. Rename one of X-Plane's: the tablet says why there is no bridge.
16. Camera at the cab with the tower behind it: the bridge does not vanish. Foot of the tower from near and from 200 m: no flicker where our mast goes round the column.
17. Glass bridge (OMDB, OTHH): look through both tunnels at the fuselage, by day and at night.
18. Taxi onto the stand: the parked bridge is there from 150 m on, and the wing passes it. Stop 0.5 m and 2 m beside the mark: it still comes, or it stays parked and the tablet says why.
19. Sloping stand: wheels, stairs and tower on the ground. Load 100 % fuel while it is docked: the floor follows.
20. Leave: the bridge goes back, stays while the aircraft is pushed, and is gone 300 m away.
21. Air starter and air conditioning beside bridges: hoses to the belly, nothing in the way of the stairs of the bridges.
22. UUEE 120A, all services and then the tug: nothing drives through the neighbour's bridge at the right; what cannot pass it stands there when its time is over.

The sounds:

23. Terrace or outside view at a stand: call the bridges. Beeps and drive while ours moves, a soft contact and the canopy's motor at the door, then silence. Is it heard beside the airport's own bridges, which are louder and higher?
24. Ground power, then the air starter: heard clearly outside, like a guess in the cockpit; open a side window, then a door. Move X-Plane's exterior volume and the flyPad's.
25. All services at once: the nearest are heard, nothing clicks, stutters or comes and goes. Walk through them with the free camera; no change of pitch while the camera flies past (Doppler).
26. Reversing beeps only while a truck really drives backwards. Pushback: the tug works harder while it pushes, without beeps.
27. Pause, replay, sound off and on, another airport, the aircraft loaded again, 16x rate: silent when it should be, and heard again afterwards.
28. Engines at idle with ground power still there: the engines cover it, the warnings are above everything.
