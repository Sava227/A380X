# Ground equipment

Own vehicles, chocks and cones for this aircraft, called from the flyPad (Ground > Services), the ISCS and the old tablet's pages. Nothing
of X-Plane's own ground service is used except the airport's jet bridge (`sim/ground_ops/jetway`). Written on 20 Dec 2026, tested offline,
**not yet seen in X-Plane**.

| Part | Where |
|---|---|
| Plan: services, times, doors, places, ways | `native/ground/a380x_ground_model.h`, pure C, used by avionics and by the drawing plugin |
| Decisions: calls, refusals, doors, power, air, pushback | `native/avionics/a380x_efb_flypad.inc` (`fp_services_update`, `fp_ground_key`, `fp_push_update`) |
| State | `a380x/xp12/ground/in`, `a380x/xp12/ground/out` (float[11], read only) |
| Drawing | plugin `A380XGround` (`native/ground/A380XGround.c`): one `XPLMInstance` per vehicle, standing on the terrain |
| Models | `objects/ground/` in the aircraft, written by `tools/ground/make_ground_equipment.py` (with `gse_kit.py`) |
| Aircraft file | `tools/acf_settings.py`: X-Plane's own vehicles and chocks off, jet bridge points at the sills of M1L and M2L |

`in` and `out` are the whole state, so pause, simulation rate, a cancel on the way and a call back while leaving need no code in the plugin.
Avionics without the plugin works, the vehicles are just not seen. The plugin without this avionics draws nothing.
The plugin and the aircraft file belong together: without `_no_default_chocks 1` X-Plane's chocks stand inside ours.

Build: `XPLM_SDK=<sdk> sh native/ground/build.sh` (tests, then `out/mac.xpl` and `out/win.xpl`), installed as
`plugins/A380XGround/mac_x64/A380XGround.xpl` and `.../win_x64/A380XGround.xpl`.

## Services

| Index | Name | Page action | Comes / goes (s) | Doors (`door_open_ratio` index) | Vehicles |
|---|---|---|---|---|---|
| 0 | `GS_JETWAY` | `fp svcjet` | 15 / 10 | M1L (0) open on arrival, close at release | none: the airport's jet bridge, `sim/ground_ops/jetway` |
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
| Air conditioning | 8.9 | 15.3 | 90 | | hoses to the belly fairing |
| Water | 7.8 | -10.2 | 90 | | panel at (-0.40, -1.94, -8.69) |
| Lavatory | 4.7 | -21.6 | 55 | stand 1.6 below (0.28, -0.63, -18.20) | |
| Tug | 0 | 30.24 | 0 | | cradle at the nose wheel axle |
| Chocks | nose 0 / wing +-6.165 / body +-2.63 | 30.24 / 1.77 / -1.87 | 0 | | one object per gear |
| Cones | +-41.2, +-25.8 (2x), +-17.9, 3.4, 0 | -15.5, 6.4, -5.2, 11.6, 35.6, -38.9 | | | wing tips, engines, nose, tail |

Platforms follow the **live** height of the sill (`point_height()`, 0.5 s smoothing), because the aircraft sinks while it is loaded and fuelled.

## Ways

3.2 m/s, 0.9 m/s2, the last 4 m at 1 m/s; away from the aircraft the same backwards. The ways are lists of arcs and straights (`GS_F/GS_B/GS_FR/GS_FL/GS_BR/GS_BL`). Then the platform goes up (4-12 s), in the last quarter the bridge plate, hose or cable comes out
(`gs_view().raise`, `IV_LIFT`, `IV_BRIDGE`). Steered front wheels and turning wheels come from the same path (`curve`, `rolled`). The ways in are 27-56 m long; a vehicle appears at the start of its way and vanishes at the end of its way out.

Where they come from and the ground they sweep (footprints of the meshes, way in and out together; x + left, z + forward; the nose is at z 35.5, the tail at -37.9):

| Group | Starts at (x, z) | Sweeps x | Sweeps z |
|---|---|---|---|
| Stairs M1L / M2L | front left (29, 45) / (36, 35) | 2.8..38 | 6..48 |
| Air starter / air conditioning | front left (34, 37) / (38, 28) | 3.5..40 | 5..42 |
| Catering M2R / U1R, loader FWD | front right (-35..-39, 32..38) | -42..-2 | 2..45 |
| Train FWD (4 vehicles) | front right (-36..-46, 36) | -47..-13 | 16..45 |
| Ground power | front right (-25..-28, 43) | -29..1.5 | 29..45 |
| **Tug** | front **left** (28, 40), crosses ahead of the nose to x -14, backs onto the nose gear | -14..36 | 28..53 (way in up to 46) |
| Catering M5R, loader AFT, belt loader, train AFT | behind right (-23..-40, -38..-51) | -42..-1.5 | -62..-2 |
| Water, lavatory | behind left (24, -42) / (14, -52) | 0..25 | -56..-2 |
| Dispensers | behind (+-19.8, -41), leave forwards between the engines | +-18..50 | -43..26 |

The tug comes from the left because the vehicles it waits for leave on the right. If bridge columns get in its way at too many gates, the mirrored way is `{GS_F(34), GS_BL(6, 90), GS_B(4)}, {GS_F(5), GS_FR(8, 75), GS_F(22)}` (not checked against the two ground power units).

## Rules (decided in avionics)

| Event | What happens |
|---|---|
| Call while the aircraft rolls (0.5 kt or more) or flies | refused: "Ground services need the aircraft parked on the ground" (as today) |
| Call while the tug is there | refused (as today) |
| Jet bridge while the stairs are there, stairs while the bridge is there | refused with a text: both stand at M1L |
| Beacon switched **on** | stairs, cargo, catering, fuel, air conditioning, water leave. Jet bridge, ground power and air starter stay: they may be needed for the engine start |
| Aircraft rolls (0.5 kt or more) | everything leaves, its doors close at once; the electrics unplug at 1 m/s (`a380x_elec_adapter.inc:742`) |
| Tug called | everything leaves except ground power and air starter; the tug takes the nose gear when it is there **and** the others are gone (today: fixed 5 s) |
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
The generator is deterministic: a second run gave the same 21 files byte for byte.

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
| asu | 1 | 5806 | 3854 | 2.8 x 2.7 x 6.6 |
| acu | 1 | 6298 | 4362 | 2.8 x 2.6 x 7.0 |
| water | 1 | 4618 | 2764 | 2.6 x 2.5 x 6.3 |
| lavatory | 1 | 4476 | 2668 | 2.4 x 3.0 x 6.5 |
| tug | 1 | 3192 | 1754 | 4.2 x 2.5 x 10.3 |
| chocks nose / wing / body | 1 / 2 / 2 | 480 each | 368 each | 1.7 / 2.1 / 2.1 wide |
| cone | 10 | 552 | 278 | 0.5 x 0.8 |

43,208 triangles in the files, 71,360 for all 39 vehicles at once; 6.8 MB on disk.

* **One atlas for everything** (fewer state changes): `a380x_gse.png` 2048 x 2048, `a380x_gse_nml.png` (R, G = normal, B = metalness, A = gloss), `a380x_gse_lit.png` (lamps, displays). 1832 of 2048 rows used.
* Header: `TEXTURE`, `TEXTURE_LIT`, `TEXTURE_NORMAL`, `GLOBAL_specular 1.0`, `NORMAL_METALNESS`; `ATTR_LOD 0 900`, cones and chocks 300 m. Further away nothing is drawn.
* Driving lights and beacon: `HGV_headlight`, `HGV_taillight`, `HGV_roto_beacon_fwd/aft` inside `ANIM_hide` on `lamps`, and `ATTR_light_level 0 1 a380x/xp12/ground/v/lamps`. On only while something moves; always on the tug.
* No `ATTR_hard`: a hard surface under the aircraft's wheels would throw it.

## Traps

1. `tools/efb_cockpit_devices.py` lists the two datarefs; `build.py` refuses to build when the lists differ.
2. Instance datarefs are registered before the first object loads, the name list ends with NULL, always all of them.
3. No XPLM 4.2 functions: the plugin would not load in older versions. The shift of the local origin is handled in `anchors_follow_origin`.
4. Front faces of OBJ8 are clockwise; a vehicle looks along -Z (heading 0), the aircraft's objects along +Z.
5. The AFT loader, the belt loader and the M5R truck are 0.30-0.34 m apart. Do not widen them.
6. The parking brake does not send vehicles away: with chocks in, the crew releases it, and the pushback needs it released.
7. Buildings, jet bridge columns and other aircraft cannot be detected; the tug needs about 10 m of free ground ahead of the nose.
8. `ATTR_hard` must not be used: a hard surface under the wheels throws the aircraft.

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
