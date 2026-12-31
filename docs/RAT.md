# Ram air turbine (RAT)

The A380 has no hydraulic RAT: the turbine drives the 70 kVA emergency generator (EMER GEN), and that feeds the
emergency electrical network. Source: A380 level I, ATA 24, pages 50 to 57. The logic is in `native/avionics/a380x_elec.c`
(`rat_update`, `a380x_eln_rat_show`), its X-Plane side in `a380x_elec_adapter.inc`, the 3D model in `tools/build_rat.py`.

## When it comes out

| | |
|---|---|
| By itself | In flight only: off the ground for 3 s, and either AC 1 to 4 are all lost for 0.5 s (LMES) or all four engines are out for 1.5 s (TEFO). Main power, or a running engine, must have been there since the aircraft was loaded. |
| RAT MAN ON (guarded, EMER ELEC PWR) | Any time, also on the ground, while the ESS hot battery bus lives. It is a press; nothing stays pressed. |
| Never by itself | On the ground: cold and dark spawn, engines and batteries switched off after a flight, strong wind, take-off roll, a short bounce. |

It is out after 2 s. The crew cannot take it in again. **On the ground, standing still,** it goes back into its bay (about
10 s, the rotor lines up with the leg first) with:

* flyPad, Ground, Services: **Stow RAT** (the button is there only while the turbine is not in its bay);
* the command `a380x/xp12/elec/rat_stow`;
* any flyPad aircraft preset.

A new aircraft load or another airport puts it into its bay at once.

## Speed

The air speed (equivalent airspeed, not an instrument: a blocked pitot tube does not stop it) turns the turbine. Below
25 kt it stands. Up to 140 kt it speeds up with the air; from 140 kt on the blade pitch governs it at 3,060 to 3,400 rpm,
still a little faster in faster air. The emergency generator supplies from 88 % of the governed speed and drops out
below 82 %, so it carries the network at 140 kt and more. Slower than that the batteries take over.

On the screen the single blades are drawn up to about 60 % of the blur, and discs after that. The rotation shown is never
more than 50 degrees per picture, so it never seems to turn backwards.

## What it supplies

| Powered | Dark |
|---|---|
| AC ESS, AC EMER, DC ESS (with BAT 1 and BAT ESS), the flight part of DC ESS, AC EHA and DC EHA | AC 1 to 4, DC 1, DC 2, galleys, ground service buses |
| Captain's PFD, ND and MFD, E/WD, ISIS | F/O displays, SD |
| PRIM 1, SEC 1, FCU channel 1, FMS 1, AP 1 | PRIM 2 and 3, SEC 2 and 3, AP 2 |
| Captain's flood and reading lights, dome light, ECAM panel | F/O, pedestal, console and ambient lights, all exterior lights |
| Captain's wiper, F/O OIT, TAWS | F/O wiper, captain's OIT, weather radar |
| Heat of the captain's windshield, left windows and probes | Heat of the right side and of the standby probes |

Slower than 140 kt, on the batteries alone, AC ESS is lost too; AC EMER lives on the static inverter.

X-Plane's own exterior lights are switched off through its light failures
(`sim/operation/failures/rel_lites_nav|strobe|beac|taxi|land` = 6). The cockpit switches stay where they are. The failures
are repaired when main power is back, when another aircraft is loaded and when the plugin is disabled. A light failed by
X-Plane or by the pilot before is left alone.

Window and probe heat follow the buses: [COCKPIT_GLASS.md](COCKPIT_GLASS.md).

## With FlyByWire's systems (A380XWasm)

FlyByWire has a RAT of its own, which never goes in again. Ours is the one that counts for the 3D model, the SD, the
warnings and the emergency buses. FlyByWire's main buses (AC 1 to 4) decide whether main power is lost; they must have been
powered once, and stay lost for 1.5 s in flight. `systems.lua` passes our extension in flight to FlyByWire as its MAN ON.

## Datarefs and command (`a380x/xp12/elec/`)

| Name | |
|---|---|
| `rat/state` | 0 in its bay, 1 coming out, 2 out, 3 being stowed |
| `rat/stow_ratio` | 0 in, 1 out (doors 0 to 0.30, leg 0.16 to 1) |
| `rat/rpm` | speed of the turbine |
| `rat/rotor_deg`, `rat/pitch_deg`, `rat/blur_ratio` | what the 3D model shows |
| `rat/can_stow` | 1 = on the ground, standing still, turbine out |
| `rat_stow` (command) | into its bay |

## 3D model

`tools/build_rat.py <aircraft> <output>` makes `a380x_rat.obj` (leg, gearbox, hub, two blades, bay), `a380x_rat_blur.obj`
(three spin discs), `a380x_wing1.obj` (the wing with the two bay doors hinged, cut out of the skin of the inner left
flap track fairing) and the textures. `--acf <in> <out>` adds the two objects to the aircraft file. The `a380x_wing1.obj`
it reads must be the one without hinged doors.

## Checks

`test_elec.c` (`test_rat`): the logic without X-Plane. `test_elec_adapter.c` (`test_rat`): the same with X-Plane's
datarefs, the lights, the command, presets and FlyByWire's buses.
