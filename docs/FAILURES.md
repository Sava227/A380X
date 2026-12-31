# Failures

233 failures in 21 ATA chapters, picked on the flyPad's Failures page, with and without A380XWasm.

* 183 act on the system they belong to: ours, or X-Plane's through its `rel_*` failures.
* 20 light the FAULT legend and bring the ECAM alert: packs, hot air valves, cargo isolation and heating, generator drives,
  feed pumps, APU bleed.
* 30 bring only the ECAM alert, because the system is not simulated in that detail: cabin and cargo fans, cabin pressure
  control, ROLL OUT, FMC, fire loops, main landing gear bay fire, FCDC, FLAP / SLAT SYS, ECP, nose wheel steering.
* 27 have no ECAM text, as on FlyByWire's aircraft: display units, ice protection, probe and window heat, VHF, engine bleeds,
  cockpit smoke, weather radar, APU, Battery ESS.

Packs, hot air and isolation valves, cabin and cargo fans, bulk heater, bleeds, feed pumps and cargo smoke also change the SD
pages: a failed pack closes its valves and the cabin gets warmer or colder ([SWITCH_EFFECTS.md](SWITCH_EFFECTS.md)).

| Part | File |
| --- | --- |
| The list: identifier, name, what is written, FlyByWire's identifiers, first alert | `native/avionics/a380x_failures_table.h`, **the one place to edit** |
| State of every failure, arming, random failures, fire bottles, Repair All | `a380x_failures.c/.h` (no other module is needed: tested against a mock X-Plane) |
| flyPad page | `xp-kit-flypad/src/overrides/a380-failures.ts`, written by `tools/build_failures_list.py` from the table |
| ECAM alerts that follow a failure directly | `a380x_fws_failures.inc` (93 alerts), the others follow the systems (`docs/FWS_SIGNALS.md`) |
| FlyByWire's systems | `wasm_send_failures` in `a380x_wasm_owns.inc` |

## A failure

* Identifier: FlyByWire's where it has one (`24020` = Generator 1), else ATA chapter * 1000 + 500 and up.
* `ref` is the dataref that is written: X-Plane's `sim/operation/failures/rel_*` (6 = inoperative, 0 = repaired) or an input
  of our own systems (`a380x/xp12/elec/fail/*`, `hyd/fail/*`, `ovhd/fail/*`, `adirs/*_failure`; 1 / 0). A failure set by
  somebody else, for example in X-Plane's own failure window, shows on the page as well. Without a `ref` the module keeps the
  state itself, and the system asks `a380x_failed(id)`.
* A system that needs more than its input back after a repair gets it in the repair hook (`hyda_repaired`: a closed leak also
  refills the reservoir).
* To add one: a row in the table, `tools/build_failures_list.py`, the effect (a dataref that a system reads, or
  `a380x_failed(id)`), and where FlyByWire's systems should know it, their identifiers in `fbw`.

## What the page does

* Pick a failure: it acts at once. Pick it again: repaired. Repair All repairs everything, also what X-Plane or another
  tool failed (`sim/operation/fix_all_systems`), and refills the reservoirs. Loading an aircraft or starting a new flight
  repairs our own systems and takes away what is armed.
* "Random: 1 in N h": in flight, one healthy system of the list fails on average once in N flight hours (never the rapid
  decompression). Off when X-Plane starts.
* `fail_arm <id> <mode> <value>` arms a failure: 1 after s, 2 above kt, 3 above ft, 4 below ft. The limit has to be crossed.
  There are no controls for it on the page yet.
* An engine or APU fire goes out 10 s after a bottle is discharged into it with the FIRE pushbutton released, 5 s with both.
  Cargo smoke goes out 10 s after its CARGO SMOKE pushbutton is pressed (aft and bulk share one). A bottle puts out one fire
  and stays empty: for the next one use AGENT 2. "Repair All" and a new flight bring new bottles.
  The lights and pushbuttons of these panels: [SWITCH_EFFECTS.md](SWITCH_EFFECTS.md).

## Seen on the ECAM

The FWS keeps quiet about some failures in some flight phases, as the aircraft does: a single TR, the static inverter, the
RAT, an APU generator, external power, a single feed pump, one fire loop, an electric hydraulic pump and a single radio
altimeter are not shown in flight. They wait for the ground, or for the second failure.

## With A380XWasm

FlyByWire's modules get the list of their own identifiers through their CommBus event `FBW_FAILURE_UPDATE`, on every change
and every 5 s (a module may load later). What they do not know (the buses of `elec/fail/*_bus*`) is taken off the bus power that
comes back from them (`eln_failed_buses_off`).

An A380XWasm built before 2026-12-20 does not have this message. Then our own models decide while such a failure is active: a
hydraulic system with a failure has at most the pressure of our model (`a380x_hyd.inc`), no bus has power that our electrical
network lost (`eln_update`), and the HYD and ELEC pages show our values (`wasm_display_value`). FlyByWire's own gear, flaps,
steering and fuel do not feel the failure there. The owner's aircraft has a newer one since 2026-12-31.
