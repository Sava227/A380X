# Native Flight Warning System (FWS)

The A380X port runs a C translation of the pinned FlyByWire A380X FWS
(`systems-host/CpiomC/FlightWarningSystem/`, revision in `native/avionics/a380x_fws_tables.json`).
It drives the lower EWD (memos, limitations, ECAM procedures, normal checklists, STS / FAILURE
PENDING), the MASTER WARN / CAUT lights and their aurals, and the engine attention getters.

| Part | Files | Ports | Doc |
| --- | --- | --- | --- |
| ECAM texts | `tools/build_fws_tables.py` -> `a380x_fws_tables.h` (+ `.json` manifest) | `EcamMessages/*` (996 abnormal procedures, 14 checklists, 132 memos, 34 limitations, 337 INOP SYS, 51 INFO) | `docs/FWS_ECL.md` |
| Line generator | `a380x_fws_lines.c/.h` | `ProcedureLinesGenerator.ts` | `docs/FWS_ECL.md` |
| ECL | `a380x_fws_ecl.c/.h` | `FwsNormalChecklists`, `FwsAbnormalSensed` (class), `FwsAbnormalNonSensed`, ECP keys, EWD `Wd*` composition | `docs/FWS_ECL.md` |
| Signals | `a380x_fws_signals.c/.h` | `FwsCore` signals, `FwsFlightPhases`, `FwsMemos`, `ewdAbnormalSensed` (126 FBW alerts + 74 port extensions + 5 deferred), `FwsLimitations`, `FwsInopSys`, `FwsInformation`, `FwsSystemDisplayLogic` | `docs/FWS_SIGNALS.md` |
| Core | `a380x_fws.c/.h` | `FwsCore.update()` alert life cycle (5468-6155) | this file |
| X-Plane boundary | `a380x_fws_adapter.inc` | inputs, ECP / master pb taps, EWD + glareshield outputs | this file |
| WD renderer | `a380x_ewd_wd.inc` | `FormattedFwcText`, `WdMemos`, `WdLimitations`, `EclLine` | `docs/EWD_DEVELOPMENT.md` |

## Cycle (each flight loop, while DC ESS or DC 2 supplies an FWS)

1. ECP keys are sampled (`fws_ecl_buttons`).
2. Signals update from `FwsInputs` (flight phase, memos, alert conditions, sensed items).
3. MASTER CAUT / WARN pushbutton effects.
4. `fws_ecl_clear_and_recall` (CLR / RCL), then the alert life cycle: new alerts (phase
   inhibition, 0.6 s monitor confirmation, `notActiveWhenItemActive`), presented / cleared /
   recalled procedure maps with sensed item fusion, deferred procedures, CRC and single-chime
   requests, master warning / caution latches, STS lists, ECAM SFAIL.
5. `fws_ecl_update` (normal / abnormal / non-sensed checklists, EWD orchestration).
6. `fws_ewd_view` fills `EwdData.wd`; the glareshield lights read the master outputs.

## Cockpit boundary

* Inputs: native A380 electrical network and ELEC panel, APU ECB, ADIRS, center-right brakes and
  gear, FCU guidance (AP / FD / A/THR, FMA), native FMS, and stock X-Plane datarefs (engines, fuel,
  hydraulics, bleed, pressurization, doors, lights, transponder, failures) - field by field in
  `docs/FWS_SIGNALS.md`. TLA uses the calibrated lever detents (`ewd_lever_tla`).
* ECP keys: pass-through taps on `a380x/xp12/ecam/sd/{clear_left, clear_right, recall, recall_last, emergency_cancel,
  checklist, check_left, check_right, up, down, abnormal_procedures, to_config}`; the SD module's own placeholder
  checklist / alert list is disabled while the FWS runs. X-Plane calls the newest "before" handler first and stops at
  the first one that returns 0: the key animation and the SD are registered after the FWS, so both must return 1.
* SD pages (`sda_fws_pages`, FBW `FwsSystemDisplayLogic`): the page of the first failure, STATUS after the last title is
  cleared, else the automatic page of the flight phase, until a page key selects another one.
* Supply: FWS 1 from DC ESS, FWS 2 from DC 2, as in FBW. They start when the EWD is lit and then run without it.
* MASTER WARN / CAUT: taps on `a380x/xp12/glareshield/master_{warning,caution}_{left,right}`; the
  glareshield lamps follow the FWS outputs (non-cancellable warnings stay lit).
* AP / A/THR instinctive disconnect: taps on `a380x/xp12/fcu/ap_disconnect`, `athr_disconnect`.

## Port deviations (core)

* Activated abnormal NON-sensed procedures use FBW's default item vectors (all shown, none checked,
  all active), level 1, no SD page, no inhibition and no monitor delay.
* No CPIOM / FWS self-test delay: the FWS starts when the EWD is lit, or 60 s after its supply without one.
* ECL deferred auto display: take-off power = any TLA >= 35 degrees.
* EMER CANC (not in FBW) silences every aural and puts both master lights out; the title stays. RCL LAST acts as RCL.
* 93 alerts follow a failure of `docs/FAILURES.md` directly (`a380x_fws_failures.inc`). FBW defines no logic for 33 of
  them: their level, phases and SD page are ours.

## Tests

`native/avionics/build.py` runs `tools/build_fws_tables.py --check`, compiles every FWS source with
MinGW warnings, and runs `test_fws_lines`, `test_fws_ecl`, `test_fws_signals` and `test_fws_core`
(life cycle over the real modules: memos, ENG 1 FIRE presented with MASTER WARN / CRC / SFAIL,
resolution, C/L checklists, unpowered reset).
