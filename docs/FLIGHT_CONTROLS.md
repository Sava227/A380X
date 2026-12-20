# Flight controls: fly-by-wire laws and steering

The avionics plugin runs the A380's PRIM control laws and its nosewheel / body-wheel steering in place of
X-Plane's direct stick-to-surface link.

* Modes, protections, sidestick and steering: `native/avionics/a380x_fctl.h`, header-only and XPLM-free, tested by
  `test_fctl.c`.
* The flight law itself, from an order to the surfaces: `native/avionics/a380x_law.h`. The sidestick and the
  autopilot (A380XAFS, `native/afs`) use the same one.
* X-Plane adapter: `native/avionics/a380x_fctl.inc`, tested by `test_fctl_adapter.c`.
* Law and autopilot together, from the take-off to the automatic landing: `native/afs/test/flight_bench.c`.
* Flight recorder: `native/avionics/a380x_flight_rec.inc`, read with `tools/read_flight_data.py`.

This is simulation software. The law is an original port law written from the public Airbus normal-law
description, not FlyByWire's PRIM code. Sources:

* [FlyByWire A32NX normal-law protections](https://docs.flybywiresim.com/pilots-corner/a32nx/a32nx-advanced-guides/protections/overview/).
  The FlyByWire A380X beginner guide refers to this page because the A380's protections are similar.
* The FlyByWire A380X briefing pages:
  * the sidesticks have no force feedback;
  * the THS is controlled by the computers in normal and alternate law and by the trim switch on the
    ground and in direct law.
* Airbus training material as summarised on those pages and on SKYbrary.

The structure and the limits are Airbus'. The gains are port values for X-Plane's flight model.

## How it reaches X-Plane

| Channel | Mechanism |
|---|---|
| Pilot input | `sim/joystick/yoke_*_ratio`, exactly as X-Plane reads joystick, mouse or keyboard. No input path is taken away. |
| Pitch, roll and yaw in the air | X-Plane's artificial-stability channel: `override_artstab` + `artstab_*_ratio` = order − pilot input, so X-Plane's flight controls receive the law's order. |
| Takeoff pitch path | Send matched captain/right-side pitch orders to X-Plane before the flight model and retain the installed aircraft’s stock FBW setting. The controller neither overwrites the pilot input nor acquires joystick or control-surface overrides. |
| X-Plane's own Airbus law | Held in direct while this law flies (`rel_airbus_direct`, `acf_auto_trimEQ` = 0) and given back to X-Plane afterwards. Two laws one behind the other made the aircraft hunt. |
| Autopilot | A380XAFS sends a load factor, a bank angle and a sideslip (`a380x/afs/wire/state`), and this law flies them. The sidestick and the pedals in the cockpit do not move. `a380x/xp12/fbw/afs_orders` = 1 tells A380XAFS that the law takes orders; without it the autopilot does not engage. X-Plane's autopilot and the older AP of this plugin keep their own path (`override_joystick_pitch/roll`): the law adds nothing then and follows, so a disconnect is bumpless. |
| Auto-trim | `sim/cockpit2/controls/elevator_trim`, within the ACF's stabiliser range. A380XTrim allows manual trim only on the ground or in direct law (`a380x/xp12/fbw/normal_law`). |
| Steering | `override_wheel_steer` + `tire_steer_actual_deg`. The nose gear is the most forward gear; the body gears are the main gears inboard of the wing gears. |

The module never takes an override another plugin already holds. Steering stands down while
BetterPushback is connected (`bp/connected`, `bp/started`). In replay, on plugin disable and on aircraft
reload everything is released.

## From an order to the surfaces (`a380x_law.h`)

Every order goes the same way, whoever gives it:

1. **Reference.** The order is limited in size and in rate and passes a second-order model, so it describes a motion
   an aircraft of 400 t can follow.
2. **Surfaces from a model.** Elevator, aileron and rudder for exactly this motion are computed from speed, Mach, mass,
   fuel and moments of inertia. Most of the deflection is therefore known in advance.
3. **Slow correction.** Attitude and rate errors against the reference are corrected with a low bandwidth
   (about 1.5 rad/s).

Why: X-Plane runs the law once per frame, so at 15 to 25 frames/s it sees its own orders 0.1 to 0.25 s late. The fast
rate loop used before hunted there, which was the nodding with the autopilot (elevator at 2.9 Hz in a recording of
2026-12-19). The load factor is never fed back quickly, because the elevator's own lift moves it the wrong way first. Gusts
move the aircraft and not the reference, so the surfaces stay quiet in turbulence.

The law counts X-Plane's simulated time. When the simulator cannot keep up and slows the world down, the law slows
down with it. X-Plane 12.4 sometimes reports pitch, roll or yaw rates of exactly 0; the rate then comes from the change
of attitude (`native/afs/a380x_motion.h`).

## Pitch: normal law

* **Sidestick** = load-factor demand.
  * Full aft: +2.5 g clean, +2.0 g with flaps. Full forward: −1 g clean, 0 g with flaps.
  * The input has a 3 % deadband, then a half-linear, half-cubic curve for fine control near neutral.
* **Stick released**: 1 g, and the flight path angle is held one second after the release. Pitch is
  compensated in turns up to 33° bank.
* **Auto-trim**: the THS unloads the elevator. It stops in the protections, beyond 33° bank, outside 0.5..1.5 g and in
  flare.
* **Modes**:
  * Ground mode is direct outside manual takeoff rotation.
  * Manual takeoff rotation uses closed-loop pitch-rate command. It activates on
    a settled ground roll with takeoff power, valid flight data, sufficient IAS
    and groundspeed, and aft stick. It stops on power reduction or loss of
    normal-law authority; at liftoff, flight law blends from the last issued
    rotation order. The ground controller measures elapsed simulator time so
    its target slew and error integration don't speed up at low frame rates.
    Its response settings live in the same C tuning profile as airborne pitch and
    roll. The paired pitch channel yields to autopilot, active copilot pitch,
    foreign artstab and broader control overrides. Rotation does not change the
    roll or yaw paths.
  * The simulator's initial activation gates are 105 kt IAS and 80 kt
    groundspeed; entered V_R is a test reference, not a software gate. Airbus
    documents a pitch-rate target and a normal rotation reference of 3°/s, not
    these gates or the simulator stick-to-rate scale. See
    [Airbus: A Focus on the Takeoff Rotation](https://flightsafety.airbus.com/2021/01/18/a-focus-on-the-takeoff-rotation/).
    During positive manual rotation, the tail-strike limiter reduces the pitch-rate
    target as predicted runway clearance shrinks. It uses the installed model's
    tail geometry, dry terrain samples and main/nose gear contacts. If the
    geometry, contact or time history is invalid, the rotation law continues
    without the limiter; aft-stick modulation does not restrict nose-down input.
    No PFD cue, public dataref, or separate actuator is added.
  * At lift-off the flight law starts from the order the rotation had reached and from the measured load factor and
    pitch rate, so the elevator does not jump.
  * Flare mode starts below 100 ft RA when descending: the attitude at entry is memorised and lowered 2°
    over 8 s, so the pilot must flare. The stick turns this attitude, 5°/s at full deflection. A climb above 120 ft
    returns to the flight law. An automatic landing does not use this mode: A380XAFS flies the flare.
  * After the main gear has touched, the nose is lowered at about 1°/s, at most 2°/s, unless the pilot holds it.
  * Once in flare, main-gear contact no longer switches the law to ground.
    The same latched flare command runs until the nose wheels have been
    continuously confirmed on ground for 0.12 s. The simulator implementation
    permits a brief main-gear bounce; loss of valid flight data, go-around
    or a longer airborne gap clears the latch. The timing and radio-altitude
    thresholds are simulator choices, not Airbus parameters. Airbus documents
    the flare-to-nose-contact behavior in
    [A380 Development of the Flight Controls, Part 1](https://flightsafety.airbus.com/2012/01/14/a380-development-of-the-flight-controls/).

### Protections

| Protection | Behaviour |
|---|---|
| Load factor | Within the limits above (soft feedback on the measured nz). |
| Pitch attitude | +30° nose up (+25° in CONF FULL), −15° nose down; the pitch rate fades as the limit nears. |
| High angle of attack | Above α prot the stick commands α: released = α prot, full aft = α max. Auto-trim stops, bank limit 45°. |
| Alpha floor | Between α prot and α max, or full aft stick in α protection; from liftoff to the flare, below M 0.6. Sends A.FLOOR to the A/THR (TOGA). |
| High speed | From VMO+6 / MMO+0.01, anticipated with the 5 s speed trend. Nose-down authority fades to zero by VMO+16 / MMO+0.04 and a nose-up demand grows. Trim frozen; bank limit 40°, a released stick returns wings level. |

α prot / α max are port values below the installed model's 15° stall-warning AoA (X-Plane body AoA):

| FLAPS | 0 | 1 | 2 | 3 | FULL |
|---|---|---|---|---|---|
| α prot | 10.3° | 11.5° | 11.5° | 11° | 10.5° |
| α max | 13° | 14.5° | 14.5° | 14° | 13.5° |

Above M 0.5 both are reduced by 6° per Mach.

## Roll and yaw

* **Sidestick** = roll-rate demand, maximum 15°/s, built up at 9°/s² at most.
* **Stick released**: the bank is held up to 33°; beyond 33° the aircraft returns to 33°.
* **Stick held beyond 33°**: spiral stability adds a counter-rate, so full stick ends at 67°.
* **Bank limit**: 67°, or 45° in high-AoA protection and 40° in high-speed protection.
* **Yaw**: the pedals command sideslip in airborne manual Normal law with usable beta feedback,
  gradually blending in a closed-loop response. Damping and turn coordination remain in the
  model. A second pilot's substantial input, AP, unavailable feedback, or foreign control ownership
  yields the FC yaw path; ground steering and the reversion path are separate. See Airbus's
  [Use of Rudder](https://safetyfirst.airbus.com/use-of-rudder/) and
  [A380 Development of the Flight Controls, Part 2](https://flightsafety.airbus.com/2012/07/14/a380-development-of-the-flight-controls2/).
  The simulated stick-to-sideslip map is 8° per normalized clean pedal and 10° with flaps, not
  published A380 limits. A timing-dependent inverse compensates for the small stock mode-2
  reversion toward pedal order; it does not change the aircraft file or allocate surfaces.

## Direct law

The simulator evaluates the three ADR and IR units independently of the display source selectors.
An available ADR with coherent modeled airspeed, Mach and angle of attack, and an available IR
with valid attitude, permit Normal law. Exhausting either required class switches to Direct:
no native protections or auto-trim, with manual trim available. A cleared hard IR fault still
requires re-alignment. This is a simulator reversion policy, not the certified law transition or
voting matrix; Alternate law, sensor disagreement logic and independent standby/backup control
paths are not reproduced here. See Airbus's
[Safety Beyond Standard](https://www.airbus.com/en/newsroom/stories/2023-10-safety-beyond-standard)
for the distinction between Normal and degraded laws.

## Steering

| Input | Authority |
|---|---|
| Hand wheel (tiller) | ±70°: full up to 20 kt, zero at 70 kt. |
| Rudder pedals | ±6°: full up to 40 kt, zero at 130 kt. |
| Pedals without a hardware tiller | Also steer the full ±70° up to 10 kt, blended out by 30 kt (keyboard or twist-grip pilots), unless the tiller is separated from the pedals (below). |
| Body-wheel steering | Opposite to the nose gear: once the nose wheel is beyond 20° below 20 kt, up to 15° at 70°. |
| Pushback tug of the flyPad (GROUND_EQUIPMENT.md) | Turns the nose wheels; tiller and pedals are disconnected and the body gears stay straight. |

The pilots' figures for the A380 are about 70° by tiller and 6–7° by pedals, with the rudder doing the
work above about 60 kt.

The actuators are rate limited: nose gear 20°/s, body gear 5°/s. In flight the nose wheel is centred.

A hardware tiller is an axis assigned to X-Plane's **Nosewheel tiller**. Keyboard users can bind the held
commands `a380x/xp12/steering/tiller_left` and `tiller_right`: the virtual tiller moves at 1.5/s and
springs back to centre.

### Tiller separated from the pedals

The flyPad setting **Separate Tiller from Rudder Inputs** (Settings > Realism, `REALISTIC_TILLER_ENABLED`,
off by default) steers as the real aircraft does: the pedals turn the nose wheels 6° at most, and the large
angles come from the tiller alone, whether an axis is assigned or not. Without an axis, bind the two tiller
commands to keys or buttons, or leave the setting off.

While A380XWasm steers, FlyByWire's own steering applies the setting; it is sent as
`L:A32NX_REALISTIC_TILLER_ENABLED`. FlyByWire heeds the tiller only with the setting on: with the setting off
the pedals steer the full angle, and a tiller axis and the two commands do nothing.

### Pushback tug

While the flyPad's tug is attached, on the ground, the nose wheels follow the tug whoever steers otherwise: this
law, FlyByWire's steering, or neither because the steering is off or the aircraft is not powered. The wheels
start from the angle they have and move at the rates above. After the disconnect they go back to the order of the
steering in the same way. The ECAM shows N/W STEER DISC meanwhile.

## Datarefs and commands

| Kind | Name | Meaning |
|---|---|---|
| Command | `a380x/xp12/fbw/toggle` | Laws on/off (off = X-Plane's direct controls). |
| Command | `a380x/xp12/steering/toggle` | Steering on/off (off = X-Plane's own steering). |
| Command | `a380x/xp12/steering/tiller_left`, `tiller_right` | Hold to turn the keyboard tiller. |
| int | `a380x/xp12/fbw/enabled` | 1 = the module runs. |
| int | `a380x/xp12/fbw/normal_law` | 1 = normal law (read by A380XTrim). |
| int | `a380x/xp12/fbw/law` | 0 off, 1 normal, 2 direct. |
| int | `a380x/xp12/fbw/mode` | 0 ground, 1 flight, 2 flare. |
| int | `a380x/xp12/fbw/protections` | Bits: 1 α, 2 high speed, 4 pitch attitude, 8 bank, 16 load factor, 32 α floor. |
| int | `a380x/xp12/fbw/auto_trim` | 1 = auto-trim active. |
| int | `a380x/xp12/fbw/afs_orders` | 1 = normal law, ready for the orders of A380XAFS. |
| int | `a380x/xp12/fbw/afs_flies` | 1 = the law flies them now. |
| float, writable | `a380x/xp12/fbw/gain/<name>` | The gains of the flight law, for tuning in flight (`A380X_LAW_GAINS` in `a380x_law.h`, with limits and units). A change lasts until the aircraft is loaded again. |
| int, writable | `a380x/xp12/fbw/recorder` | 1 = the flight recorder writes (the normal state), 0 = off. |
| int | `a380x/xp12/steering/active` | 1 = the steering override is owned. |
| float | `a380x/xp12/fbw/nz_command` | Load-factor demand, g. |
| float | `a380x/xp12/fbw/pitch_rate_command`, `roll_rate_command` | Rate demands, deg/s. |
| float | `a380x/xp12/fbw/alpha_prot`, `alpha_max` | Current α limits, deg. |
| float | `a380x/xp12/steering/nose_deg`, `body_deg` | Steering angles, deg, + right. |
| float | `a380x/xp12/steering/tiller` | Tiller input −1..1. |
| int, read | `a380x/xp12/pushback/nw_strg_disc` | From the flyPad: 1 = its tug is attached. |
| float, read | `a380x/xp12/pushback/steer_deg` | From the flyPad: the nose wheel angle of its tug, deg, + right. |

Law changes and protection entries are written to `Log.txt` and to `Output/A380X-XP12_AFS.log`.

## Verification and limits

`test_fctl` covers the modes, the autopilot's orders, direct law, protections, the steering schedule and the pushback
tug. `test_fctl_adapter` checks the X-Plane side against a mock XPLM.

`flight_bench` (`native/afs/test`, run by `native/afs/build.py`) flies the law and the autopilot together on a strip
model of this aircraft (`bench_airframe.h`: wing, tail, controls, gear, engines and inertia from the aircraft file) at
15 to 60 frames/s:

* by hand: hands off, pulls, turns, full roll, full aft stick at idle, full forward stick;
* take-offs from 380 to 560 t and landings by hand;
* autopilot: level flight, turns, climbs and altitude captures, speed changes, calm and in turbulence;
* 15 automatic landings with crosswind, head- and tailwind, sloping runways, turbulence and a localizer that does not
  lie on the centreline.

The strip model has the aircraft's geometry, not X-Plane's flight model. A real flight is judged with the recorder:

```
tools/read_flight_data.py "<X-Plane folder>"
```

It prints, for every stretch with the autopilot and by hand, the load factor, pitch rate and how often elevator and
ailerons turned round, and the vertical speed, pitch and bank of every touchdown. The files are
`Output/A380X-XP12_flight_data.bin` and `.previous.bin`, 12 MB each at most; they contain no position.

The sidestick, the pedals and the rotation are tuned in `a380x_fctl_tuning` (`a380x_fctl.h`), the response in the air in
`A380X_LAW_GAINS` (`a380x_law.h`). All are X-Plane calibration values, not Airbus specifications.

Not modelled:

* alternate law (only normal and direct);
* engine-failure compensation;
* low-energy (SPEED SPEED SPEED) and windshear protection;
* per-PRIM redundancy.


### Rotation actuator validation

The stock Plane Maker FBW mode filters the artificial stability pitch channel
on the ground. The rotation adapter uses the paired pitch-only FC orders
during the manual takeoff rotation and its handover, without changing the
aircraft file or acquiring the pilot, copilot, autopilot or surface overrides.
A parked SDK phase experiment observed .1005 normalized reversion at a
.05025 s simulator step; the bounded inverse of that step is a simulator
calibration, not an Airbus parameter. Other axes and the non-rotation
actuator path are unchanged.

On the unchanged stock ACF, five KPDX cards covered taxi, rejected takeoff,
and light, nominal, and heavy rotations across three flap settings. The three
takeoff cards measured median pitch rates of 2.18–2.59°/s for the same 0.68
aft input, without requiring a programmed V_R. A separate climb-through card
checked the end of the liftoff blend. A same-ACF airborne comparison found no
regression in the evaluated manual inputs, Off response, or stock autopilot
and flight-director behavior. These are simulator observations, not Airbus
handling limits.


### Takeoff tail-clearance validation

On the same stock ACF, a matched nominal KPDX test pair at 0.68 aft input
lifted off without any tail-limit activation. Stock and protected median pitch
rates were 2.28 and 2.12°/s; the separate terrain probe measured minima of
1.925 and 1.921 m while the mains remained loaded.

A deliberately early, near-full-stick sensitivity test with aft trim was not
scored against the nominal pitch-rate band. Only the protected run intervened,
at a logged clearance of 1.64 m with positive closure while the mains were
still loaded. Across three matched IAS samples it reduced the pitch-rate
demand by 0.47–0.87°/s; measured peak rotation rate fell from 5.36 to 4.78°/s.
Both flights lifted off. The proxy cleared the runway, but is a dry
simulator geometry measurement, not a collision-mesh or Airbus clearance
specification. The control thresholds are X-Plane tuning values.
