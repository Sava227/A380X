# What the overhead switches do

Every switch, knob and pushbutton of the AIR, CARGO AIR COND, VENT, CABIN PRESS, CARGO SMOKE, ANTI ICE, FUEL, HYD, ELEC,
FIRE and ENG panels, what it does in the real aircraft, what our screens showed before 24 December 2026 and what they show
now. "The real aircraft" is what FlyByWire's models, pages and procedures describe; where that says nothing, the last
column says so. The controls that still change nothing have their own table with the reason.

## Who shows what

Two sources can fill the SD pages, and they never contradict each other:

1. **FlyByWire's systems plugin runs** (`plugins/A380XWasm`, `a380x/wasm/owns` includes the displays). Its bleed air,
   air conditioning, cabin pressure, electrics and hydraulics are the values on the pages. Until now several of our
   switches never reached it; `native/wasm/xplane/systems.lua` passes them on now, so its own model does the work.
2. **It does not run** (no package, Windows without the import, a stopped module). Three small models of our own do it:
   `a380x_air.h`, `a380x_fuel_panel.h`, `a380x_fire_panel.h`. They follow what FlyByWire's module was measured to do.

Our models run in both cases (0.3 microseconds and 16 values read a frame; the slow parts ten times a second), because the
lamps, the ECAM and the fuel panel use them too. Each of those takes FlyByWire's value where it has one. FUEL pumps, valves
and transfers are always ours: FlyByWire's fuel logic is JavaScript that does not run here.
Time stands still for them in pause and replay and runs faster with X-Plane's acceleration; a picture that takes longer than a
second (loading, a computer that slept) counts as one second.

A failure from the flyPad (bleed, pack, hot air or isolation valve, fan, heater, feed pump, cargo smoke) moves the same valves and
temperatures as the switch would.

Lamps: OFF, ON, MAN, OVRD and DISC follow the pushbutton, FAULT its failure ([OVERHEAD_LAMPS.md](OVERHEAD_LAMPS.md)); only
what is different is named below.

## AIR

| Control | Real aircraft | Before | Now |
| --- | --- | --- | --- |
| ENG 1-4 BLEED | Closes the engine's PR and HP valves. In AUTO the crossbleed valves open and the neighbour feeds the duct. | PR valve closed at once; the crossbleed valves stood as X-Plane's two isolation valves, the pressure stayed at 40 or fell to 0 | Valves move in a second; crossbleed opens by itself; the duct gets 36 psi from the neighbour, precooler and pack follow |
| X BLEED CLOSE / AUTO / OPEN | CLOSE and OPEN override the automatic control of the three crossbleed valves | **Nothing read the selector** | BLEED page: all three valves close or open. With ENG 1 BLEED off and CLOSE, duct 1 empties and the pack loses that flow control valve |
| APU BLEED | Opens the APU valve when AVAIL; the engines' valves close, crossbleed opens | Valve jumped, crossbleed stayed | Valve in a second, ducts 36 psi, high pack flow; it closes with APU FIRE |
| PACK 1, PACK 2 | Closes both flow control valves of the pack; the other pack takes over part of the flow | Valve and flow 0 or 0.5, outlet always 24 C | Valves in a second, flow 0.5, or 0.63 when it works alone; outlet temperature moves, the cabin follows in minutes |
| AIR FLOW MAN / LO / NORM / HI | Sets the fresh air flow | ECAM items only | Also the flow on the BLEED page (0.5, 0.4, 0.5, 0.6). FlyByWire's module ignores the selector: see below |
| HOT AIR 1, 2 | Closes the hot air valve; without trim air every zone gets the air of the coldest one | Always open | Valve in four seconds, amber on COND and BLEED; with both off the zones fall towards the pack air |
| CKPT temperature | 18 to 30 C for the cockpit | **No reader**: always 24 C | The cockpit goes to the selected temperature, 6 degrees in about three minutes |
| CABIN temperature, PURS SEL | 18 to 30 C for both decks; PURS SEL leaves it to the cabin crew | **No reader**: always 24 C | Both decks follow; PURS SEL (both ends of the knob) means 24 C |
| RAM AIR | Opens the emergency ram air inlets to the mixer | E/WD said RAM AIR ON, the SD showed it closed | Inlets open on COND, the ECAM item agrees; with the packs off and the cabin unpressurised the outside air cools the cabin |
| CABIN AIR EXTRACT | OVRD opens the cabin air extract valve | ECAM item only | Valve opens on COND and CAB PRESS; in flight the outflow valves close and the cabin climbs. DITCHING closes it |

## CARGO AIR COND and VENT

| Control | Real aircraft | Before | Now |
| --- | --- | --- | --- |
| FWD, BULK ISOL VALVES | Isolates the hold from the ventilation | Always green | Valves amber and closed on COND; the hold drifts to the temperature around it |
| FWD, BULK TEMP REGUL | 5 to 25 C for the hold | **No reader**: always 15 C | The hold goes to the selection. FWD cannot get colder than the pack air; BULK can only be heated |
| BULK HEATER | Off: the bulk hold is not heated | Lamp only | The hold goes to the cabin air that passes it |
| CAB FANS | Off: no recirculation | Lamp only, fan bit always set | Fan bit in the CPIOM word; the zones follow more slowly, the four fans on COND (two pairs below the holds) turn amber |
| VENT AVNCS EXTRACT | OVRD opens the avionics' overboard valve partly | Lamp and ECAM items; both pages drew the valve closed for ever | The valve opens partly on COND and CAB PRESS (OVBD); DITCHING closes it |

## CABIN PRESS

| Control | Real aircraft | Before | Now |
| --- | --- | --- | --- |
| CABIN ALT MODE MAN, TRGT | The cabin goes to the altitude set with the knob | Lamp only; the page said AUTO | MAN on CAB PRESS. The target starts at the present cabin altitude; a click is 100 ft, 500 ft when turned quickly. The cabin follows with up to 500 ft/min |
| CABIN V/S MODE MAN, TRGT | The cabin climbs or descends with the V/S set with the knob | Lamp only; the page said AUTO | MAN on CAB PRESS. A click is 50 ft/min (250 quickly), -1500 to +2500 ft/min. Never above 8.8 psi, never above the aircraft |
| DITCHING | Closes all openings below the flotation line, packs off | Lamp only | Outflow valves 0, pack valves closed (amber), hot air, isolation, ram air, extract and avionics valves closed |

Back in AUTO the cabin returns to the automatic one without a jump. The ECAM warnings and the CRUISE page use the same cabin.

## CARGO SMOKE

| Control | Real aircraft | Before | Now |
| --- | --- | --- | --- |
| FWD, AFT DISCH | SMOKE light for the hold; one press discharges both bottles there, the second one slowly | SMOKE in the test only | SMOKE with the failures "cargo smoke" (AFT also for the bulk hold); both bottles go to the hold that is used first |
| TEST | Tests both detection loops and squibs | SMOKE | SMOKE, BTL 1, BTL 2 |
| BTL 1, BTL 2 lights | The bottle is empty | Dark | BTL 1 a minute after the discharge, BTL 2 after four hours |

SMOKE also stands in the hold concerned on the COND page: forward, aft or bulk.

## ANTI ICE and PROBE & WINDOW HEAT

| Control | Real aircraft | Before and now |
| --- | --- | --- |
| ENG 1-4 | Nacelle anti ice, memo, lower N1 limit | X-Plane's valve; ENG A-ICE memo, N1 limit on the E/WD, MFD PERF page. No change was needed |
| WING | Wing anti ice from the bleed air, memo | X-Plane's valve; WING A-ICE memo, N1 limit. No change was needed. No SD page draws it |
| PROBE & WINDOW HEAT | Heats probes and windows on the ground before the first engine start | X-Plane's window heat; the ON light shows it, no page does |

## FUEL

| Control | Real aircraft | Before | Now |
| --- | --- | --- | --- |
| FEED TK 1-4 MAIN | Main pump off: the standby pump takes over | The pump vanished from the page, nothing ran instead | The main pump turns amber, the standby pump appears and runs. With both off the engine goes on by gravity |
| FEED TK 1-4 STBY | Standby pump | **Not modelled** | Runs when the main pump is off, failed or without power (green); amber as long as it is switched off |
| OUTR, MID, INR, TRIM TK pumps | The tank's pumps; without them its fuel stays | Lamp only; the page showed X-Plane's tank pumps | Amber when off. With all pumps of a tank off its fuel stays there; with one of the two inner pumps off the other one works |
| CROSSFEED 1-4 | Opens that crossfeed valve | All four from X-Plane's selector | Each one by itself, three seconds, OPEN light when it is really open; memo CROSSFEED OPEN |
| OUTR, MID, INR, TRIM TK XFR | MAN pumps the tank into the feed tanks | Lamp only | Pumps and transfer valves on the FUEL page, fuel really moves (6 kg/s a pump, never over a full feed tank); memos OUTR TK XFR IN PROG, FWD XFR IN PROGRESS |
| EMER OUTR TK XFR | Gravity transfer from the outer tanks | Lamp only | Both emergency valves open, up to 4 kg/s a side |
| JETTISON ARM, ACTIVE | Both: fuel leaves at both wings from the transfer tanks | Lamp only | In flight: valves open, OPEN light, JETTISON on the page (white), 150 t an hour from all transfer tanks whose pumps run, memo JETTISON IN PROGRESS. The feed tanks stay full. Not on the ground |

## HYD and ELEC

Both panels had real models already: [HYDRAULICS.md](HYDRAULICS.md), [ELEC_PANEL.md](ELEC_PANEL.md) and
[ELEC_SYSTEM.md](ELEC_SYSTEM.md). Checked again, with two gaps closed.

| Control | On the screens |
| --- | --- |
| ENG 1-4 PUMP A, B | HYD page pump amber, section pressure falls, ECAM; systems at 5000 psi while one pump of the system works |
| ENG 1-4 PUMP DISC | Both pumps of the engine disconnected for the flight, DISC light |
| ELEC PUMPS ON, OFF | Pump runs (triangle green); memo G ELEC PMP A CTL while it runs by hand, amber and an ECAM alert when it is off or has no pressure |
| BAT 1, 2, ESS, APU | ELEC DC page, power of screens and lamps |
| GEN 1-4, APU GEN A, B, EXT 1-4 | ELEC AC page: source, contactors, buses, loads |
| DRIVE 1-4 | Generator disconnected for the flight, DISC light |
| AC ESS FEED | ALTN takes AC ESS from AC 4 instead of AC 1 |
| BUS TIE | OFF keeps the two sides apart: a bus without its own source stays dark on ELEC AC, DC 1 and DC 2 no longer help each other |
| GALLEY, PAX SYS, COMMERCIAL 1, 2 | **New**: the generators' load falls from 20 to 10 % a bus on ELEC AC (13 % while only two sources run and the main galleys are off by themselves). Before: always 20 % |
| RAT MAN ON | Emergency generator on ELEC AC ([RAT.md](RAT.md)) |
| ENG FIRE pushbutton | **New**: the engine's generator leaves the network. The hydraulic fire valve closed before, too |

## FIRE

| Control | Real aircraft | Before | Now |
| --- | --- | --- | --- |
| FIRE 1-4, red light | Lights with a fire of that engine and in the test | **No red light** | The caps light red, dimmed with ANN LT DIM |
| FIRE 1-4, released | Closes fuel LP valve, bleed, hydraulic fire valve; generator off; FADEC off; squibs armed | Hydraulic fire valve only | All of it. SQUIB lights at once; FUEL page LP valve amber and closed after three seconds; ENGINE page XX; BLEED valves closed; the engine burns what is left in the line (6 kg, about 10 s at cruise power, up to half a minute at idle) and stops, also with ENG MASTER ON |
| AGENT 1, 2 | Discharges the bottle when armed | DISCH from the pushbutton position, also unarmed | Springs back when not armed; discharged: DISCH, for good. The fire goes out as before ([FAILURES.md](FAILURES.md)) |
| FIRE APU, AGENT | Stops the APU, closes its fuel and bleed | Nothing | The APU stops at once with its MASTER SW, generator and bleed go, SQUIB, DISCH |
| FIRE TEST | Lights every fire indication | SQUIB, warning | FIRE lights, SQUIB, DISCH, the FIRE lights at the ENG MASTER switches, warning |

Pushed in again, everything comes back except used bottles. New bottles come with a new flight and with "Repair all" on the
flyPad's failures page. A new flight also pushes the FIRE pushbuttons in and switches JETTISON off, so that nothing the last one left
behind stops its engines or takes its fuel; all other switches stay as they were.

## ENG

| Control | On the screens |
| --- | --- |
| ENG START selector, ENG MASTER, MAN START 1-4 | Start valve, igniters and engine on ENGINE and E/WD (`a380x_eng_start.inc`); MAN START motors or starts the engine |
| FADEC GND PWR 1-4 | **New**: with engines off that engine's column on ENGINE and E/WD shows values instead of XX. Before: always as if released |

## DOOR page and the bottom of every page

* **GWCG** at the bottom of every page: the weight and balance of the flyPad and FMS (`a380x/xp12/wb/gw_cg_pct`). It was always
  two dashes.
* **Cockpit windows**: an opened sliding window is amber on DOOR. They were always closed.
* **CRUISE page**: DELTA P, CAB V/S and CAB ALT came straight from X-Plane, so they were another cabin than the one on CAB PRESS as
  soon as FlyByWire's systems ran or a CABIN PRESS switch was used. The whole AIR part is FlyByWire's now: the same cabin as on CAB
  PRESS, AUTO, the V/S gauge and no LDG ELEVN in MAN, the altitude red above 9550 ft, and the temperatures of cockpit, both decks and
  both holds.
* **DELTA P** on CAB PRESS: an amber XX stood over the number all the time. FlyByWire writes the class `hide` in lower case,
  which only its simulator takes for `Hide`.

## What stays without effect, and why

| Control | Why |
| --- | --- |
| TRIM TK FEED | The panel has the legend, but the cockpit model has no control there |
| VENT COOLG, AVNCS GND COOLG, OVHT COND FANS | Light only. No page draws the galley and avionics cooling, FlyByWire has no variable for it, and nothing of ours could overheat |
| REFUEL, AUTO GND XFR (ground service panel) | Light only. Refuelling is done on the flyPad; a second way would load fuel nobody ordered |
| MAN START ALTN | Light only. It is the way around a failed start control that nobody simulates |
| ELMU | Light only. The computer behind it switches the galleys off when there is too little power; that happens here with or without it |
| GALLEY, PAX SYS, COMMERCIAL, with FlyByWire's systems | Its module knows the pushbuttons, but its generator loads do not contain the galleys |
| AIR FLOW, with FlyByWire's systems | Its module (v2024.1) gives 0.5 at every position. The ECAM reads the selector |
| RAM AIR temperature, with FlyByWire's systems | Its module opens the inlets on the page only; the cabin temperature does not follow |
| CROSSFEED on X-Plane's fuel | X-Plane 12 feeds its engines from every tank that is switched on; valves and memo are right, imbalance does not grow as it would |
| X BLEED CLOSE during an engine start | X-Plane's starters take the air of any source. The valves are drawn as they are |
| CABIN ALT and V/S MAN, EXTRACT on X-Plane's own cabin | X-Plane's cabin stays automatic, so that a forgotten switch cannot hurt anybody and other add-ons see a normal cabin. Screens and warnings follow the switches |
| The two mid tanks | One tank in X-Plane: which side is used is remembered here, the aircraft does not become lopsided |

Without FlyByWire's fuel system X-Plane drains all tanks at the same time (its engines are connected to every tank), so the
transfer pumps are drawn running from the take-off on. With it, the feed tanks are fed one group after the other.
X-Plane keeps feed tank 2 and the left inner tank in one tank, feed tank 3 and the right inner tank in another. The feed tank is
shown full as long as the inner one has fuel and a pump; fuel that is unloaded or jettisoned leaves the inner one.

## How fast it happens

### FlyByWire's module, measured (v2024.1, outside X-Plane, `native/wasm/xplane/test_plugin_host.c` and a probe)

| What | Result |
| --- | --- |
| CKPT 24 to 30 C, once a minute | 21.9, 25.4, 28.7, 30.8, 31.5, 31.4 (starts below 24) |
| CABIN HOT to PURS SEL, once a minute | 30.3, 27.1, 24.3, 22.9, 22.7, 23.0 |
| Both packs off, 10 minutes in cruise | main deck 24 to 21.1, cockpit 30 to 23.2, forward hold 25 to 19.4, bulk 20.2 to 18.3 |
| HOT AIR 1 off / both off | all zones 18.4 / cockpit 17.0, main deck 15.2, forward hold 12.6, bulk 15.7 |
| Isolation valves off, 500 s | forward hold 25 to 18.6, bulk to 15.4 |
| Hot day (38 C), APU bleed on, every 90 s | main deck 37.1, 32.4, 28.6, 25.7, 23.7, 23.1, 23.4 |
| ENG BLEED | 40 psi and 198 to 216 C; at idle 33 psi and 141 C with the HP valve open |
| ENG 1 BLEED off | AUTO: crossbleed open in 1 s, duct 36 psi. CLOSE: 37 to 34 psi in 60 s, one flow control valve closes, the other gives 0.76 |
| X BLEED OPEN, CLOSE | all three valves open, closed (`systems.lua` helps: the module only moves them in AUTO) |
| ENG 1 FIRE released | PR valve closed, generator 0 V, contactor open, hydraulic fire valve closed; pushed in: 115 V again |
| APU FIRE released | bleed closed, generator 0, N 100 to 90 in 5 s, to 17 in 25 s |
| Cabin | EXTRACT climbs with 6400 ft/min; ALT MAN 3000 ft with 500 ft/min; V/S MAN -400 with -400 |
| OUTR TK XFR in MAN | 20 kg in 10 s left the outer tank at 2 kg/s, the feed tank got it |

### Our own model, for computers without it

| What | Result |
| --- | --- |
| CKPT 24 to HOT, once a minute | 28.0, 29.3, 29.8, 29.9, 30.0 |
| CKPT HOT to COLD, once a minute | 26.8, 24.4, 22.4, 20.9, 19.6, 18.7, 18.2, 18.1, 18.0 |
| Both packs off, 10 minutes in cruise | main deck 24 to 22.4 |
| Both hot air valves off | main deck 22.3 after 2 minutes, 19.4 after 16 |
| Hot day (38 C), APU bleed on, every 90 s | main deck 34.6, 30.0, 26.6, 24.6, 24.1, 24.0 |
| Cold day (-15 C), the same | 2.7, 15.9, 22.2, 23.6, 23.9; without air again 20.8 after 5, 17.9 after 10, 5.9 after 40 minutes |
| ENG 1 BLEED off | AUTO: crossbleed open in 1 s, duct 34 to 36 psi. CLOSE: 20, 16, 12, 10, 8, 6 psi every 10 s |

An aircraft that starts with running engines has the selected temperatures, a cold one those of the weather. Both are looked at again
during the first five seconds of a flight, because X-Plane's weather and engines may arrive a moment after it.

## What is touched in X-Plane

Nothing, until the pilot asks for it:

* `sim/flightmodel/weight/m_fuel`: the fuel of XFR MAN, EMER OUTR TK XFR and JETTISON. Where FlyByWire has the fuel,
  `systems.lua` moves it in FlyByWire's tanks instead.
* `sim/cockpit2/fuel/fuel_tank_pump_on` of the outer, mid and trim tanks: off while every pump of that tank is off, on again
  afterwards. A tank that was off for another reason stays off.
* `sim/operation/override/override_mixture` and `ENGN_mixt`: from the moment the line behind a released FIRE pushbutton is empty with
  its ENG MASTER still ON until the pushbutton is pushed in again. The other engines keep what their MASTER says.
* X-Plane's APU switch goes to OFF with the APU FIRE pushbutton.

All of it is given back when the plugin is disabled or stopped, and at a new flight. If X-Plane does not allow a write, the aircraft flies
on as before and Log.txt says it once.

## Assumptions of our own

FlyByWire's sources and pages say nothing about these; they are plain engineering guesses and easy to change in the headers:
15 kVA of the 30 on each main AC bus for galleys and cabin, transfer pump 6 kg/s, gravity transfer 4 kg/s, jettison 150 t/h, 6 kg of fuel between LP valve and burner, first cargo bottle
60 s, second one 240 minutes, large fuel valves 3 s, isolation, ram air and extract valves 2 s, the thermal time constants
(400 s with the supply air, 3000 s through the wall), 8.8 psi highest cabin pressure in MAN, leakage of the cabin without packs
60 ft/min for each psi, avionics overboard valve "partly open" in OVRD.

## Files

| Part | File |
| --- | --- |
| Air, temperatures, manual cabin | `native/avionics/a380x_air.h`, test `test_part_air.c` |
| Fuel panel | `native/avionics/a380x_fuel_panel.h`, test `test_part_fuel_panel.c` |
| Fire and cargo smoke | `native/avionics/a380x_fire_panel.h`, test `test_part_fire_panel.c` |
| X-Plane side | `native/avionics/a380x_switch_effects.inc`, test `test_part_switch_effects.c` (a mock of X-Plane, with failures and lamps) |
| SD pages | `native/avionics/a380x_sd_data.inc` (`test_sd_data.c`), page edits `tools/patch_xp_kit_sd.py` version 5 (`tools/test_patch_xp_kit_sd.py`) |
| FlyByWire's systems | `native/wasm/xplane/systems.lua`, test `test_plugin_host.c` with the real plugin |
| Red FIRE caps, knob names in the cockpit | `tools/switch_effects.py --aircraft <aircraft>`, test `tools/test_switch_effects.py` |
| Generator, APU, loads | `native/avionics/a380x_elec_adapter.inc` (`test_elec_adapter.c`), `a380x_elec.c` (`test_elec.c`) |
| FIRE lights at the ENG MASTER switches in the test | `native/avionics/a380x_cockpit_feedback.inc` |
| ECAM | `native/avionics/a380x_fws_adapter.inc`, `a380x_fws_signals.c` (`test_fws_signals.c`), `a380x_ewd_data.inc` (`test_ewd_data.c`) |

`tools/switch_effects.py` writes `textures/interior/cockpit-panels/fire_pushbuttons_lit.png`, gives the five caps their light in
`panel_a380_cockpit_ovhd_knobs_fire_4k.obj` and corrects five tooltips in `a380x_cockpit_controls.obj` (the knobs were called "zone"
and "LDG ELEV"). It runs after the other object tools and before `tools/command_names.py`; a second run changes nothing.

### Datarefs

All read-only unless noted, all with the prefix `a380x/xp12/`.

* `air/`: `prv_open[4]`, `hpv_open[4]`, `crossbleed_open[3]` (left, centre, right), `apu_bleed_open`, `duct_psi[4]`, `precooler_c[4]`,
  `pack_valve_open[4]`, `pack_flow[4]`, `pack_outlet_c[2]`, `hot_air_open[2]`, `ram_air_open`, `extract_open`, `outflow_open`, `zone_c[18]`
  (cockpit, main deck 1-8, upper deck 1-7, forward hold, bulk hold), `ags_word`, `tcs_word`, `vcs_word`, `cabin_manual`,
  `cabin_altitude_ft`, `cabin_vs_fpm`, `cabin_diff_psi`, `cabin_alt_target_ft`, `cabin_vs_target_fpm`.
* `fuel/`: `valve_open[60]` (index = FlyByWire's valve number), `pump_running[20]`, `pump_on[20]` (feed 1-4 main and standby, outer
  left, mid left forward and aft, inner left forward and aft, outer right, mid right, inner right, trim left and right),
  `tank_kg[11]` and `transfer_kgs[11]` (left outer, feed 1, left mid, left inner, feed 2, feed 3, right inner, right mid, feed 4,
  right outer, trim), `jettison`, `fbw_tank_kg[11]` (written by `systems.lua`).
* `fire/`: `cargo_smoke[3]` (forward, aft, bulk), `lamp/eng1` to `lamp/eng4`, `lamp/apu` (0 to 1).

There are no new commands: the switches had theirs already.

## Check in the simulator

1. Cruise, SD COND: turn CKPT to HOT. The number rises within a minute and stays at 30.
2. SD BLEED: ENG 1 BLEED off. The crossbleed valves open, duct 1 stays near 36 psi. X BLEED CLOSE: they close.
3. SD CAB PRESS: CABIN ALT MODE to MAN, turn TRGT. The cyan ring moves, the cabin follows. Back to AUTO: no jump. SD CRUISE shows the
   same numbers.
4. SD FUEL: both FEED TK 1 pumps off, then CROSSFEED 1 on. TRIM TK XFR to MAN: the trim tank loses fuel, the feed tanks gain.
5. In flight JETTISON ARM and ACTIVE: FOB falls by about 2.5 t a minute.
6. FIRE TEST: five red caps. Then the failure "Engine 1 fire": cap 1 red, warning; press it out: SQUIB, generator 1 off on ELEC AC, LP valve 1
   closed on FUEL, the engine stops; AGENT 1: DISCH, the fire goes out.
7. APU running: press its FIRE pushbutton out. It stops, the ON light of its MASTER SW goes out.
8. At the gate with ground power and the engines off, SD ENGINE: FADEC GND PWR 1. Column 1 of ENGINE shows values, the others XX.
9. Failure "Aft cargo smoke": SMOKE light of AFT, warning, SMOKE in the aft hold on COND. AFT DISCH: the smoke goes out, BTL 1 lights after
   a minute.
