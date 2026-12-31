# Engine behaviour

X-Plane computes the engines: speeds, thrust, fuel flow. What it does not have, or has like a small jet, is added around it
by our own code: the time a big engine needs to come up, a start as on the A380, four engines that are not one, and what the
crew reads of them. Steady thrust, fuel burn and speeds stay X-Plane's, so the flight model stays as calibrated
([A388_FLIGHTMODEL_ADAPTATION.md](A388_FLIGHTMODEL_ADAPTATION.md)).

## Coming up and going down

`native/afs/a380x_spool.h`, used by both programs that give thrust: the levers (`a380x_thrust.inc`) and the autothrust
(`afs_plugin.c`). It limits how fast the throttle that X-Plane gets may rise, as a FADEC meters the fuel: slowly while the core
is slow, faster later. Down it is quick: X-Plane's core takes its three seconds anyway, and in a take-off that is broken off every
second of thrust is runway.

| Sea level, standing | X-Plane alone | now | real engine |
| --- | --- | --- | --- |
| idle to 95 % of the thrust | 5.4 s | 7.5 to 7.8 s | must be there after 8 s in a go-around (CS 25.119) |
| steady 15 % to 95 % | 4.1 s | 5.1 to 5.3 s | 5.6 s (EASA type certificate data sheet E.012, note 12) |
| take-off thrust to 15 % | 3.2 s | 3.3 s | |

N1 after each second from idle, at take-off thrust ordered: before 26 30 41 60 85 95 99 %, now 26 28 33 41 52 66 83 95 98 %
(X-Plane's scale).

- **Four engines.** Each has its own pace (1.020, 0.970, 1.005, 1.000), its own place beside the common N1 (+0.17, -0.20, -0.03,
  +0.06 % N1) and its own idle (+0.29, +0.08, +0.20, +0.03 % N1). Together that is nothing: the thrust is the same within 0.02 %,
  and it does not turn the aircraft. At TOGA all four have exactly TOGA: none can be above the limit, so none is below. After ten
  hours of cruise engine 1 has burned about 230 kg more than the mean and engine 2 about 270 kg less, the left wing 80 kg less.
- **Small movements.** N1 wanders by about 0.05 % and trembles, up to 0.3 % when the air shakes the aircraft by 0.1 g.
- An engine that does not run gets its lever itself: starts, stops and failures stay X-Plane's.
- When the levers take over from the autothrust or the other way round, the new writer goes on from what the engines get at
  that moment. In a pause nothing moves. A new flight has the thrust of its levers at once.
- **Never below what the engine turns for.** Whatever took the thrust away for a moment (a replay, a bad value, idle in the flare
  before a go-around), the levers give at once what the core still has the speed for, from X-Plane's N1; only from there on it
  rises slowly. The autothrust begins from the order of the levers, not from what the engines have come up to: TOGA pushed for a
  second and pulled back to CL is climb thrust, as before.
- `A380X_SPOOL_UP_IDLE`, `A380X_SPOOL_UP_HALF` and `A380X_SPOOL_DOWN` are the three numbers to change if the engines feel too
  slow or too fast. The autothrust itself moves more slowly than they allow, so it is never held back; go-around, alpha floor and
  TOGA by hand are. In the flight bench a go-around at 100 ft and 390 t loses 38 ft instead of 35, at 50 ft 32 instead of 30;
  an engine failure at V1 with FLEX, the others pushed to TOGA, needs up to 27 m more to 35 ft; a take-off broken off at 150 kt
  and 560 t needs 3 to 21 m more.

## Starting

`native/avionics/a380x_eng_start.inc`, selector IGN START, ENG MASTER ON:

1. 1.7 s later the starter turns the engine with bleed air, X-Plane gives fuel and ignition.
2. At 50 % N2 the starter lets go and the engine comes up to idle by itself. Before, it kept turning until idle, and the next
   engine had to wait for it: about 200 s for the four. Now it is about 130 s with all four MASTERs ON at once, and about two and a
   half minutes when 3 and 4 follow after 1 and 2.
3. The next engine's starter follows at once. Two engines turn together when there is air for two: with two engines at idle
   (so 3 and 4, both MASTERs right after each other) or with the air starter unit of the flyPad. With the APU alone one at a time.
4. If an engine does not come up alone (a flight model with a weaker core), it gets its starter back at once, before the next one
   that has just begun to turn. Then, or if two do not gain speed together, the plugin says so in one line of `Log.txt` and does it
   for the rest of the session as it was before.
5. Without bleed air no starter turns. After two seconds the pilot reads why (APU not available, APU BLEED off, APU still running up,
   ducts empty): as a notice on the flyPad, or in X-Plane's message line while both tablets are dark. Once for every try; the same
   words are in `Log.txt`.

The flyPad's presets go on when the engines are at idle, not when they burn: READY FOR TAXI has the four at idle after about two and a
half minutes. X-Plane's own start commands work as before.

`Log.txt` has the times of every start: `A380X ENG START: engine 1 at idle (N2 69.1 %) 62.0 sim s after MASTER ON, starter off after
28.1 s`. A stop is X-Plane's own: N1 falls to half in 10 s and turns for more than a minute.

## What the crew reads

`native/avionics/a380x_engine_life.h` (the numbers) and `.inc` (X-Plane's side), twenty times a second, for the E/WD, the SD and
the FWS. Nothing of it goes back to X-Plane.

| Value | Before | Now |
| --- | --- | --- |
| N1 | X-Plane's scale: idle 26 %, climb 91 % beside a limit of 81 % | the A380's: a settled engine shows exactly the N1 its lever or the autothrust orders; idle 18.6 %, TOGA at the limit |
| THR | 17 % at idle | 4.2 to 4.6 %, as FlyByWire; the ring of the lever and IDLE are there |
| EGT | X-Plane's, up to 460 C, no peak | FlyByWire's engine: start peak about 450 C at 62 % N2, idle 370, take-off 755, cruise 690. The turbine is 10 to 20 C hotter in the first minutes of a take-off, rises ahead of the speed, and cools slowly after the stop. Below the amber 850 C with a healthy engine; X-Plane's own value shows when it burns |
| Oil temperature | X-Plane's | warms up: 40 C (the least for take-off power) a good two minutes after a start was begun at 15 C outside, five at -20 C; 77 C at idle, up to 115 C at take-off thrust; cools over hours |
| Oil pressure | from N2 | the same, higher while the oil is cold; gone within seconds when the oil pump fails |
| Vibration | 0.0 | N1, N2, N3 for themselves, 0.1 to 0.2 at idle, 0.2 to 0.5 at take-off thrust; the fan has its worst speed at 68 % N1, where the FADEC does not stay on the ground |
| Nacelle temperature | always 240 C | 125 C at idle, up to 255 C at take-off thrust |

The numbers of vibration and nacelle are invented to be plausible: no published values were found. The EGT is a fit to FlyByWire's
model (1,886 points, never more than 7 C apart). X-Plane's idle speed changes with the speed and the height; the plugin learns it
from every engine that has settled, at idle or with thrust (up to three quarters of the throttle, not in reverse). So idle always
shows the FADEC's idle, and thrust set by hand stands on the ring of its lever.

The E/WD has the start box from the first turn of the starter, AVAIL when the engine burns and has reached its idle speed, and nothing
more ten seconds later. An engine that does not burn never gets AVAIL, also when its starter turns it as fast as idle; after 120 s the
start is broken off and MASTER FAULT lights.

The digits live: in still air each changes by 0.1 every three to six seconds, in rough air (0.1 g) one or two times a second within
0.7 THR, never by more than 0.1 at once. At climb thrust N1 and THR stand still.

In a replay the readings follow the recorded engines, whatever the speed of the replay. Nothing is learnt from it, and afterwards they
go on from the engines of the flight. The ENGINES page of the information terminals (A380XOIT) and the take-off line in `Log.txt` show
this N1 too.

### Datarefs

Read-only, `float[4]`, `a380x/xp12/engine/`: `n1_percent`, `throttle_position_n1`, `egt_c`, `oil_temperature_c`, `oil_pressure_psi`,
`nacelle_temperature_c`, `vibration_n1`, `vibration_n2`, `vibration_n3`; `int` `autothrust_status` (0 off, 1 armed, 2 active). And
`a380x/xp12/eng_start/starting` (`int[4]`): 1 from the first turn of the starter until 10 s after idle (in a replay: until idle);
X-Plane's own flag ends when the starter lets go. While something they need is missing the arrays are empty, `Log.txt` says what, and
the displays take X-Plane's values as before. They are empty too while the plugin is switched off.

The SD page shows the second and third vibration and the nacelle temperature after version 4 of `tools/patch_xp_kit_sd.py`
([SD_PAGES.md](SD_PAGES.md)).

## Tests

`native/avionics/build.py` runs `test_part_spool.c` (the pace in front of X-Plane's engine as recorded, steady thrust, frame rates,
replay and other owners, a broken-off landing and take-off),
`test_part_engine_life.c` (a whole engine life, every weather, replays, a failed oil pump, thrust by hand, missing datarefs),
`test_eng_start_adapter.c` (starts, pairs, no air and what the pilot is told, a weak core, a replay), `test_elec_adapter.c` (presets
wait for idle), `test_thrust_adapter.c`, `test_ewd_data.c`, `test_sd_data.c` and `test_part_to_report_line.c`;
`native/afs/build.py` runs the flight bench a fourth time with X-Plane's engine at our pace, with go-arounds and alpha floor;
`native/oit/build.sh` runs `test_oit_n1.c`.

Not yet seen in X-Plane: the times of a start and of a pair, whether every engine comes up alone from 50 % N2, and how
the slower engines feel in a go-around by hand.
