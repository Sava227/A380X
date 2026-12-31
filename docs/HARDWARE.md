# Hardware: autopilot panels, quadrants, home cockpits

A panel that sends X-Plane's standard commands works the A380 at once: nothing has to be changed in X-Plane's settings. For
rotary switches there is one command for each position.

## How to assign

X-Plane, **Settings > Joystick** (or **Keyboard**): press the button, then search for a word of the command, for example
`autobrake` or `ND range`.

* The switches of the cockpit have commands `a380x/xp12/...`. Their texts name the panel first: "ND range CAPT: 40".
* A rotary switch with fixed positions: give each position its own command from the list of direct positions below.
* A knob: use either X-Plane's command or the A380's own one, not both. Both together are two steps.
* The altitude knob turns 1000 ft a step after start, as the ring on the FCU says. `a380x/xp12/fcu/altitude_step_100` makes it
  100 ft.

## Autopilot panels

The A380 presses its own FCU buttons, with their lights, sounds and refusals. A command that ends in `_on` or `_arm` never
switches off what is on already, however often and in which order a panel sends it.

| X-Plane's command | Typical label | What the A380 does |
| --- | --- | --- |
| `sim/autopilot/airspeed_up`, `_down`; `heading_up`, `_down`; `altitude_up`, `_down`; `vertical_speed_up`, `_down`; `nose_up`, `_down` | knobs | one step of the FCU knob for each step, also when turned fast |
| `sim/autopilot/heading` | HDG | pulls the heading knob: selected heading |
| `sim/autopilot/hdg_nav`, `gpss` | NAV | pushes the heading knob: NAV, the flight plan |
| `sim/autopilot/approach` | APR | APPR |
| `sim/autopilot/back_course`, `NAV` | REV, LOC | LOC |
| `sim/autopilot/altitude_hold` | ALT | ALT |
| `sim/autopilot/vertical_speed` | VS | pulls the V/S knob |
| `sim/autopilot/level_change`, `altitude_arm` | FLC, LVL CHG | pulls the altitude knob: open climb or descent |
| `sim/autopilot/vnav`, `FMS` | VNAV | pushes the altitude knob: managed climb or descent |
| `sim/autopilot/airspeed_sync` | SPD | takes the present speed and pulls the speed knob |
| `sim/autopilot/spd_intv` | SPD INTV | pulls the speed knob, or pushes it when the speed is selected already |
| `sim/autopilot/heading_hold`, `wing_leveler` | HDG HOLD | takes the present heading and pulls the heading knob |
| `sim/autopilot/servos_toggle` | AP | AP1 on, or the engaged autopilot off |
| `sim/autopilot/autothrottle_toggle`; `autothrottle_on`, `_arm`, `_off` | A/T, IAS | A/THR |
| `sim/autopilot/fdir_toggle`; `fdir_on` | FD | FD |
| `sim/autopilot/take_off_go_around` | TO/GA | go-around: in flight, with the flaps out. On the ground take-off thrust is set with the levers |
| `sim/autopilot/servos_off_any` and the other "off" commands; `priority_pb_left`, `_right` | red button | autopilot off; the second press ends the warning |

A Honeycomb Bravo with X-Plane's own profile sends HDG, NAV, APR, REV, ALT, VS, IAS and AP as in this table.

**Displays.** From the first use of such a panel X-Plane's dials (`sim/cockpit2/autopilot/airspeed_dial_kts_mach`,
`heading_dial_deg_mag_pilot`, `altitude_dial_ft`, `vvi_dial_fpm`) show what the FCU windows show. A program that writes a dial
turns the knob of the A380. A managed speed is shown in knots.

**Lights.** The autopilot tells X-Plane its lateral and vertical mode, for the HDG, NAV, APR, ALT and VS lights. For AP and
A/THR see "What is not possible". Software that can read any dataref finds everything here (0 or 1):
`a380x/xp12/fcu/ap1_active`, `a380x/xp12/fcu/ap2_active`, `a380x/xp12/fcu/athr_active`, `a380x/xp12/fcu/fd_active`,
`a380x/xp12/fcu/loc_active`, `a380x/xp12/fcu/approach_active`, `a380x/xp12/fcu/altitude_hold_active`; the values are
`a380x/xp12/fcu/selected_speed`, `a380x/xp12/fcu/selected_heading`, `a380x/xp12/fcu/selected_altitude`,
`a380x/xp12/fcu/selected_vertical_speed`, and with `a380x/xp12/fcu/speed_managed` = 1 the window shows dashes.

## Other standard commands

| X-Plane's command | What the A380 does |
| --- | --- |
| `sim/flight_controls/brakes_1_auto`, `brakes_2_auto`, `brakes_3_auto`, `brakes_max_auto` | AUTO BRK LO, 2, 3, HI |
| `sim/flight_controls/brakes_off_auto`; `brakes_up_auto`, `brakes_dn_auto` | AUTO BRK DISARM; one position up or down |
| `sim/flight_controls/brakes_rto_auto` | RTO on the ground, BTV in flight |
| `sim/systems/wipers_up`, `wipers_dn`; `wipers2_up`, `wipers2_dn` | WIPER of the captain; of the first officer |
| `sim/starters/eng_mode_crank`, `eng_mode_norm`, `eng_mode_start` | ENG START selector CRANK, NORM, IGN START |
| `sim/starters/engage_starter_1` to `_4`; `sim/engines/engage_starters` | ENG MASTER 1 to 4 ON; all four ON |
| `sim/starters/shut_down_1` to `_4`; `sim/starters/shut_down` | ENG MASTER 1 to 4 OFF; all four OFF |
| `sim/flight_controls/brakes_toggle_regular` (key B) | up to 5 kt PARK BRK fully set or released; faster: X-Plane brakes as usual |
| `sim/instruments/EFIS_mode_up`, `EFIS_mode_dn`; `EFIS_copilot_mode_up`, `EFIS_copilot_mode_dn` | ND mode, ARC included |

Flaps, speed brakes, landing gear, trim, parking brake, lights, battery, generators, APU, barometer, ND range and EFIS keys,
transponder and audio panel follow X-Plane's standard commands too.

## Direct positions

`a380x/xp12/` + switch + position, for example `a380x/xp12/center_right/autobrake_btv`.

| Switch | Positions |
| --- | --- |
| `center_right/autobrake_` | `disarm` `btv` `lo` `2` `3` `hi` |
| `center_right/antiskid_` | `off` `on` |
| `efis/captain/mode_`, `efis/first_officer/mode_` | `ls` `vor` `nav` `arc` `plan` |
| `efis/captain/range_`, `efis/first_officer/range_` | `zoom` `10` `20` `40` `80` `160` `320` `640` |
| `efis/captain/baro_`, `efis/first_officer/baro_` | `hpa` `inhg` |
| `fcu/altitude_step_` | `100` `1000` |
| `eng_master/1_`, `eng_master/2_`, `eng_master/3_`, `eng_master/4_` | `off` `on` |
| `eng_start/selector_` | `crank` `norm` `start` |
| `adirs/ir1_mode_`, `adirs/ir2_mode_`, `adirs/ir3_mode_` | `off` `nav` `att` |
| `elec/bat_selector_` | `ess` `apu` `off` `bat1` `bat2` |
| `elec/lights/nose_` | `off` `taxi` `to` |
| `elec/lights/strobe_`, `cockpit/logo_lt_`, `ovhd/seat_belts_`, `ovhd/no_mobile_` | `off` `auto` `on` |
| `cockpit/wing_lt_`, `cockpit/rwy_turn_off_`, `cockpit/storm_lt_` | `off` `on` |
| `cockpit/stby_compass_lt_` | `off` `ice` `compass` |
| `cockpit/emer_exit_lt_` | `off` `arm` `on` |
| `ovhd/ann_lt_` | `test` `bright` `dim` |
| `wipers/captain_`, `wipers/first_officer_` | `off` `slow` `fast` |
| `cockpit/xbleed_` | `shut` `auto` `open` |
| `switching/att_hdg_`, `switching/air_data_` | `captain` `norm` `first_officer` |
| `switching/fms_` | `both_on_2` `norm` `both_on_1` |

Pushbuttons have a `_toggle` command, those of the ELEC panel also `_on` and `_off`.

**Thrustmaster TCA quadrant:** nothing to assign. ENG 1 and ENG 2 (3 and 4 on the second quadrant) are ENG MASTER, the mode knob
is ENG START. When the flyPad's throttle calibration has two levers for four engines, ENG 1 moves ENG MASTER 1 and 2, ENG 2 moves
3 and 4; this works on the ground, in flight use the cockpit. If a switch stood at ON while the aircraft was loaded, move it to
OFF and ON. Faster than 5 kt OFF works after half a second, and switches that go OFF at the very same moment do nothing: you hear
why. So a loose contact or a plug that comes out does not stop your engines. The PARK BRK knob only holds the brakes while it is
turned; for the real handle assign `sim/flight_controls/park_brake_set` and `sim/flight_controls/park_brake_release`.

## Transponder and audio panel

The SURV page, the radio panels and X-Plane's own transponder and audio panel show the same. Whoever changed last wins: a pilot
client, a panel or the cockpit. That goes for the transponder mode, the transmitter (COM 1 or COM 2), reception and volume.
A program that repeats one transponder mode every few seconds gets it, but the selections on the SURV page (TCAS, altitude
reporting) stay as they are: they count again when the program has stopped, from the next lift-off or touchdown.
Without electrical power the cockpit changes nothing there.

## When the aircraft refuses

The screen and both tablets say in one sentence why, for example "AP1 not engaged: the sidestick is 55 % off centre". What
dropped out by itself is told before a refusal that still waits. The same refusal comes again after five seconds at the
earliest; `Log.txt` has all of them.

## What is not possible

* The AP and A/THR lights of panels that read only X-Plane's own autopilot stay dark: that autopilot must stay off here.
* A course knob sets X-Plane's VOR course, which the ND shows in VOR mode. The course of an ILS comes with the ILS.
* Yaw damper, control wheel steering, bank limit and half bank do not exist on this FCU.
* The push-to-talk switches of the cockpit work with xPilot. For another client assign that client's own command.
* The levers of a quadrant are axes of X-Plane, see [THRUST_LEVERS.md](THRUST_LEVERS.md).
* WinWing, Logitech and other panels that bring their own software: if it sends X-Plane's commands, the tables above apply. If
  it has a profile for each aircraft, use the names above in it. Such devices were not at hand for a test.
