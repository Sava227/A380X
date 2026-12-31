# A380XAFS: custom AP / FD / A/THR for the A380X (X-Plane 12)

A standalone X-Plane plugin (`plugins/A380XAFS`, signature `a380x.afs`) that implements the A380 Auto Flight
System's flight guidance:
- AP1/AP2, the FDs and the A/THR.
- The FCU selected / managed split.
- FM lateral and vertical guidance along the flight plan (SID, en route, STAR, approach, missed approach, holds).
- ILS approach, autoland, roll-out and go-around.
- Alpha floor, speed protection and the FMA.

It is derived from the ATA 22 Level I manual (L1W06161, *A380 Technical Training Manual, ATA 22 Auto Flight*).
Behaviour the manual does not describe is marked `TODO` in the code, with the Airbus-consistent choice made.
It does not use FlyByWire's autopilot and does not depend on the A380XWasm plugin.

**Integration choice:** a C plugin on the X-Plane SDK. The A380X's FCU, thrust levers and native FMS are already
C plugins, and only a compiled plugin can run the guidance and control laws every frame, before the flight model.
It gets direct dataref, command and XPLMNavigation access. It runs on X-Plane 11.50+ and 12 with no Python or Lua
runtime.

Page numbers below are the printed `Page N` footers of the manual. In a PDF viewer, page N is page N + 4.

---

## 1. What the manual says, and how it is implemented

### Architecture (p.2, p.4, p.6, p.12)

| Manual | Implementation |
|---|---|
| AFS = Flight Envelope (FE) + Flight Guidance (FG) + Flight Management (FM) (p.2). | FE: `afs_fg.c` characteristic-speed limits and alpha floor. FG: `afs_fg.c` modes, `afs_laws.c` laws. FM guidance: `afs_lnav.c`, `afs_vnav.c` on the plan from `afs_plan.c`. |
| The FCU gives short-term orders, the MFD/KCCU long-term orders (p.4, p.22). | The FCU is A380XAvionics' FCU. This plugin handles its commands `a380x/xp12/fcu/*` without consuming them, so the knobs still animate. The flight plan comes from the native FMS (MFD). |
| The AFS acts through the flight controls and the FADECs. Sidesticks and levers do not move (p.4, p.14). | **AP:** a load factor, a bank angle and a sideslip on the state wire, which the flight law of A380XAvionics flies (`docs/FLIGHT_CONTROLS.md`). The sidesticks and the pedals stay where they are. Only without A380XAvionics the plugin moves a virtual sidestick (`sim/joystick/yoke_*_ratio` under the override). **A/THR:** `ENGN_thro_use` under `override_throttles`. The physical levers stay where the pilot put them. |
| "The A/THR does not manage a throttle displacement but a thrust value" (p.12). | The A/THR commands thrust directly, capped by the thrust the lever position allows (`engine_command_N`, the FADEC ceiling of the lever). |

### AP (p.14, p.22)

| Rule | Page | Code |
|---|---|---|
| The AP engages only 5 s after lift-off, through the FCU AP pushbuttons. | p.14, p.22 | `ap_engage_ok()` |
| Only one AP at a time; the last one selected is the one engaged. | p.22 | `ap_engage()` |
| Both APs only in approach and go-around (after APPR is pressed). | p.14, p.22 | `dual_ap_allowed()`; leaving approach drops one AP. |
| Disengagement by the instinctive pb, sidestick or pedal force ("unlocking"), or the FCU pb. | p.14 | Events `AFS_EV_AP_INSTINCTIVE` and `AFS_EV_AP1/2`, plus the takeover detection on the physical axes (`takeover_stick`, `takeover_pedal`). |
| Automatic disengagement on failure or protection, e.g. overspeed. | p.14 | No power, another add-on holding the flight controls, attitude limits, VMO + `ap_off_overspeed`, an angle of attack above alpha floor. The same refuse the engagement, so that an AP never engages for one frame. |
| AP functions: attitude, flight level hold, autoland with roll-out, go-around, yaw order in takeoff and landing. | p.14 | Lateral, vertical, LAND/FLARE/ROLL OUT, SRS GA. Yaw is used only for ALIGN and ROLL OUT. |
| During the roll-out both APs stay engaged; the pilots disengage them at low speed. | p.22 | ROLL OUT keeps AP1+AP2. |

### FD (p.14, p.22)

| Rule | Page | Code |
|---|---|---|
| The FD engages automatically at power-up. | p.14, p.22 | `fd1 = fd2 = 1` at initialisation. |
| No FD bars until takeoff; they appear when TOGA/FLX is set. | p.14, p.22 | `fd_valid` = 0 on the ground before takeoff thrust. |
| With the AP engaged the FD shows the AP orders; without the AP, the guidance orders. | p.14 | The same law output feeds both. |
| FD engagement status is on the FMA. | p.14 | Column E (state wire `fd1`/`fd2`). |

### A/THR (p.14, p.15, p.22)

| Rule | Page | Code |
|---|---|---|
| Engagement: automatically at TOGA/FLX for takeoff and go-around, or with the FCU A/THR pb. | p.15, p.22 | `athr_engage()` |
| Takeoff: levers at TOGA, or FLX/MCT with a flex temperature, give A/THR engaged but **not active**. | p.22 | Above CL the lever sets the thrust. |
| At the thrust reduction altitude the FM asks for CL (LVR CLB). In CL the A/THR becomes **active**. | p.22 | `lvr_clb` → FMA A3 LVR CLB; active when the levers are at or below CL. |
| RETARD: the levers go to idle before touchdown and the A/THR disengages. | p.22, p.14 | RETARD at `retard_height` in autoland; the A/THR goes off when all levers are at idle. |
| Disengagement by the instinctive pb on the outer levers, the FCU pb, all levers at idle, both inner levers in reverse, or a failure. | p.15 | `athr_disengage()` callers. |
| Alpha floor: the FE detection makes the A/THR command TOGA, even if it was off. | p.10, p.14 | `afloor` → A.FLOOR, then TOGA LK. |
| The speed reference is limited by the FE characteristic speeds (VLS, VMAX, VFE). | p.23 | `speed_target()` clamps. |
| Managed speed = knob pushed (FM target). Selected speed = knob pulled (FCU target). | p.23 | `AFS_EV_SPD_PUSH` / `AFS_EV_SPD_PULL` |

### Guidance (p.20, p.22)

| Rule | Page | Code |
|---|---|---|
| Selected = pilot targets on the FCU (knob pulled). Managed = targets from the FM (knob pushed). | p.22 | HDG/TRK vs NAV; OP CLB/OP DES/V/S/FPA vs CLB/DES; selected vs managed speed. |
| The FM builds the lateral plan (navigation database) and the vertical plan (altitude, speed and time constraints), sequences both, and computes lateral and vertical steering orders and the thrust demand followed by the FG. | p.20 | `afs_lnav.c`: legs to paths, turn anticipation, sequencing, holds. `afs_vnav.c`: constraint profile and descent path. Sequencing is written back to the FMS. |
| Landing capability is computed during the whole flight and shown on the FMA. | p.15 | APPR1 / LAND2 / LAND3 SINGLE / LAND3 DUAL from AP count and ILS. **The real sensor-redundancy logic is TODO.** |

### Modes (FMA columns)

**Thrust (A1/A2):**
- MAN TOGA / MAN GA SOFT / MAN FLX / MAN MCT / MAN THR (engaged, not active).
- SPEED / MACH, THR CLB, THR IDLE, THR MCT, THR LVR.
- A.FLOOR, TOGA LK.

**A3 messages:** LVR CLB, LVR MCT, LVR ASYM, THR LK (the PFD shows LVR CLB / MCT / ASYM through the ATS FMA
word).

**Vertical (B1/B2):**
- SRS, CLB, OP CLB, DES, OP DES.
- ALT*, ALT, ALT CST*, ALT CST, ALT CRZ.
- V/S, FPA, G/S*, G/S; LAND, FLARE, ROLL OUT (landing flags shown across the vertical and lateral columns).
- Arms: CLB, DES, ALT, G/S, LAND.

**Lateral (C1/C2):**
- RWY, RWY TRK, NAV, HDG, TRACK, LOC*, LOC, GA TRK.
- Arms: NAV, LOC.

**Capability (D):** APPR1, LAND2, LAND3 SINGLE, LAND3 DUAL. **Engagement status (E):** AP1/AP2, 1FD2, A/THR
(blue when engaged but not active).

### Transitions that are not in the manual

The manual does not describe these. They follow Airbus practice and every one is a `TODO` in `afs_fg.c`:
- Basic modes HDG-V/S (or TRK-FPA) with the present values when an AP/FD engages without a mode.
- NAV arms on the ground with a flight plan and engages at 30 ft.
- SRS on the ground at takeoff thrust, with target V2 + 10. With an engine out: the speed it had when the engine failed, V2 at
  least and V2 + 15 at most.
- Levers that simply stay at TOGA past the acceleration altitude are not a go-around, even with the gear down.
- CLB/DES need NAV; without NAV the ALT push gives OP CLB/OP DES.
- ALT CST at a constraint, and CLB/DES resuming when it is sequenced.
- ALT* reverts to V/S if the FCU altitude changes during the capture.
- Discontinuity or end of route: NAV → HDG with a mode-reversion flag.
- Managed speed lost: selected speed = present speed.
- LOC and G/S capture laws.
- LAND below 400 ft locks the modes; only a go-around changes them.
- FLARE between 30 and 75 ft (where the exponential flare meets the sink rate), ALIGN at 35 ft, RETARD at 30 ft (autoland).
- LAND, FLARE and ROLL OUT stay through a bounce.
- Go-around: TOGA in flight with slats/flaps out and an approach mode gives SRS GA + GA TRK. NAV engages above
  100 ft.
- THR LK after an FCU-pb disconnection, until a lever moves.
- Speed protection in V/S, FPA and DES-below-path.

---

## 2. Files

| File | Content |
|---|---|
| `afs_config.h` | **The single config section:** every dataref and command name (tagged `[XP]` standard, `[A380]` this aircraft, `[AFS]` own), the flight-plan source, the TLA detents, and **all gains and limits** (`AFS_GAINS`). |
| `afs_core.h` | Types: sensors, FCU, mode enums, the state machine state, outputs. |
| `afs_fg.c` | The FG state machine: engagement, FCU events, lateral / vertical / thrust modes, transitions and reversions, protections, landing capability, FMA and outputs. |
| `afs_lnav.c` | FM lateral guidance. ARINC 424 legs IF, TF, CF, DF, FA, FC, FD, FM, CA, CD, CI, CR, VA, VD, VI, VM, VR, AF, RF, HA, HF, HM (PI: see the TODOs). Fly-by turn anticipation, overfly, sequencing, hold entries and racetrack. |
| `afs_vnav.c` | FM vertical guidance: the constraint profile (`@`, `+`, `-`, `B`) and the descent path. |
| `afs_laws.c` | Control laws: FPA → load factor, limited in size and in rate; bank; the flare; the virtual sidestick as fallback; the A/THR speed loop (gain-scheduled, complementary-filtered). |
| `afs_plan.c` | Flight-plan sources: the native FMS wire, or X-Plane's FMS (XPLMNavigation). |
| `afs_geo.c` | Great-circle geometry. |
| `afs_plugin.c` | The X-Plane boundary: datarefs, commands, override leases, own datarefs, gains.ini, logging. |
| `a380x_afs_wire.h` | The wire format shared with A380XAvionics (flight plan and runway in, state and orders out). |
| `a380x_motion.h` | Simulated time and body rates, shared with A380XAvionics. |
| `test/afs_sim.c` | Closed-loop simulator of the modes: 6 flights, 110 checks. |
| `test/test_plugin.c` | The plugin against a mock XPLM: leases, commands, sources, state wire, flight law, gains (62 checks). |
| `test/flight_bench.c` | The autopilot and the flight law of A380XAvionics on a strip model of the aircraft (`bench_airframe.h`): cruise modes, 15 automatic landings, flying by hand (110 checks). |
| `build.py` | Runs the three tests, then builds the universal Mac and Windows `A380XAFS.xpl` and `build-report.json`. |

### Changes to A380XAvionics (`native/avionics`)

| File | Change |
|---|---|
| `a380x_afs_link.inc` | Reads `a380x/afs/wire/state`, checks magic, version, size and the heartbeat (stale after 1 s). |
| `a380x_afs_fpln.inc` | Publishes the ACTIVE flight plan as `a380x/afs/wire/fpln`: ARINC 424 legs, effective constraints, FM speeds and altitudes. Applies `a380x/afs/wire/sequence_to` to the ACTIVE plan. |
| FMGC | Stops sequencing the plan itself while the AFS runs (`external_sequencer`). |
| FCU adapter | Lights, displays, FMA words and FD bars come from the AFS state. The FCU's own AP/FD/A/THR stands down and is reset when the AFS goes away. |
| Thrust | Publishes the per-lever FADEC ceiling and leaves `ENGN_thro_use` to the AFS while it drives. |
| FCU authority | X-Plane's AP buttons map to the AFS. |
| XP-Kit | LVR CLB / MCT / ASYM in the ATS FMA word; the FM altitude constraint; the yaw bar. |

If A380XAFS is not loaded, A380XAvionics works exactly as before.

---

## 3. Install

1. Close X-Plane.
2. Copy `A380XAFS/{mac_x64,win_x64}/A380XAFS.xpl`, `README.md` and `build-report.json` to the aircraft's
   `plugins/A380XAFS/`. X-Plane loads plugins from the aircraft's own folder; nothing else is needed.
3. Install the `A380XAvionics.xpl` of the same build with it: the two share the order wire (version 2), and an AFS
   with an older A380XAvionics, or the other way round, falls back to the virtual sidestick.
4. With A380XWasm in the aircraft, `plugins/A380XWasm/config.json` `owns` must not contain `autopilot`, `engines`,
   `flight_controls`, `pitch_trim`, `spoilers` or `brakes`: the AFS gives its orders to A380XAvionics' flight law.
   FlyByWire's modules keep the hydraulics, electrics, fuel, gear, flaps, steering, air data and displays.
5. In X-Plane, `Log.txt` shows these lines when it works:
   - `A380X AFS: started`, `enabled`, `flight plan source: native FMS`
   - `A380XAFS takes over the AP/FD/A-THR`

**To build from source:**
```bash
python3 native/afs/build.py --sdk <X-Plane SDK> --output <fresh folder>
```
MinGW-w64 is needed for the Windows binary.

### Controls

| Function | Commands |
|---|---|
| FCU (knobs, AP1, AP2, A/THR, LOC, APPR, FD) | As before (`a380x/xp12/fcu/*`). |
| AP instinctive disconnect (joystick button) | `sim/autopilot/servos_off_any` or `a380x/xp12/fcu/ap_disconnect` |
| A/THR instinctive disconnect | `sim/autopilot/autothrottle_off` or `a380x/xp12/fcu/athr_disconnect` |

X-Plane's own AP commands (`servos_toggle`, `autothrottle_toggle` / `_on` / `_arm`, `fdir_toggle`) are taken over and
act as the matching FCU pushbuttons: "on" never switches off, and `servos_toggle` switches off the AP that is engaged,
AP1 or AP2. X-Plane's autopilot is kept off with `override_autopilot` and is never engaged. The other commands of
autopilot panels, and X-Plane's dials, are A380XAvionics' part (`docs/HARDWARE.md`). For the NAV, APPR and ALT lights of
such panels this plugin writes the mode in use to X-Plane's `heading_mode` and `altitude_mode`.

### What it tells the pilot

When the AP, the A/THR or a mode does not engage, or drops out without an order of the pilot, one sentence says what
happened, the measured value and what to do, for example `AP1 not engaged: the sidestick is 55 % off centre. ...`.
It is in `a380x/afs/notice` (text), `a380x/afs/notice_serial` counts the sentences. A380XAvionics shows it on the screen
and on both tablets; `Log.txt` has all of them. The same refusal comes again after 5 seconds at the earliest, AP1 and AP2 each
for themselves. Several sentences follow each other every 2 seconds; what dropped out is told at once, before the refusals that
still wait. The pilot's own disconnection and normal mode changes say nothing.

The FCU targets can be set to a value: `a380x/afs/fcu/speed_kt`, `mach`, `heading_deg`, `altitude_ft`, `vs_fpm`, `fpa_deg`
(writable; A380XAvionics uses them for the MFD's FCU BKUP page and for hardware panels).

### Flight-plan source (swappable)

| `a380x/afs/fpln_source` | Meaning |
|---|---|
| `0` AUTO (default) | The native FMS while A380XAvionics publishes `a380x/afs/wire/fpln`, otherwise X-Plane's FMS. |
| `1` NATIVE | Only the native FMS: full ARINC 424 legs, constraints, holds. |
| `2` X-PLANE | Only X-Plane's FMS: entries become TF legs with an at-altitude (`@`) constraint. No leg types, no speed constraints. |

Read-only `a380x/afs/fpln_source_active` says which source is in use. The compile-time default is
`AFS_FPLN_SOURCE_DEFAULT` in `afs_config.h`.

**Assumption:** with X-Plane's FMS, the entries are the route as flown.

### Tuning in flight

- Every gain is a writable dataref `a380x/afs/gain/<name>`. Use DataRefTool, or DataRefEditor's edit field.
- Commands:
  - `a380x/afs/gains_save` writes `plugins/A380XAFS/gains.ini`, which is read at every start.
  - `a380x/afs/gains_default` restores the defaults.
  - `a380x/afs/gains_reload` re-reads the file.
  - `a380x/afs/reset` resets the AFS.
- Values are clamped to the min/max in `afs_config.h`.

**A/THR gains:**

| Gain | Meaning |
|---|---|
| `athr_kv` | Acceleration demand per kt of error. |
| `athr_acc_max` | Acceleration limit. |
| `athr_wc` | Thrust-loop crossover. |
| `athr_rate` | Throttle rate limit. |
| `athr_mode_rate` | Rate toward the fixed thrust of THR CLB / MCT / IDLE. |
| `athr_t0_kn`, `athr_lapse` | Gain schedule (thrust and density lapse). |
| `athr_accel_tau` | Filter of the measured speed rate. |
| `spd_cf_tau` | Gust rejection (complementary filter). |

**Lateral gains:** `bank_max`, `bank_turn`, `roll_rate_max`, `xtk_tlook`, `xtk_icpt_max`, `loc_tlook`.

**Vertical gains:** `fpa_k`, `nz_max`, `alt_k`, `alt_cap_*`, `gs_k`, `des_*`, `flare_*`.

**Live state:** 38 `a380x/afs/debug/*` datarefs, e.g. `lat_mode`, `vert_mode`, `thr_mode`, `speed_target_kt`,
`throttle_cmd`, `xtk_nm`, `to_leg`, `dtg_nm`, `path_alt_ft`, `loc_dev_deg`, `gs_dev_ft`.

### Datarefs to confirm in DataRefTool

`[A380]` datarefs are published by A380XAvionics, not by X-Plane:

| Name | Use |
|---|---|
| `a380x/xp12/thrust/tla_1..4` | Lever angle in degrees: IDLE 0, CL 25, FLX/MCT 35, TOGA 45, reverse < 0. |
| `a380x/xp12/thrust/engine_command_1..4` | The FADEC throttle the lever allows (the A/THR ceiling). |
| `a380x/xp12/fcu/*` | FCU commands. |
| `a380x/afs/wire/fpln` (data), `a380x/afs/wire/sequence_to` (int) | The flight-plan wire. |
| `a380x/afs/wire/state` | Published by this plugin; read by A380XAvionics for the FCU, PFD and FMA. |

Every other name in `afs_config.h` is a standard X-Plane 12 dataref or command.

---

## 4. Assumptions, deviations from the manual, unimplemented features

The manual is a Level I overview: it names functions and engagement rules but gives **no numbers and no laws**.
Every value below is a tunable gain or a `TODO` in the code.

**Values not in the manual (all tunable):**
- Bank limits: 25° in HDG/TRK/NAV, 17° from FL280 up. Turns and holds are planned with 90 % of the limit at that altitude.
  With an engine out 15° up to 10 kt below the manoeuvring speed (green dot; VLS + 20 with slats) and all of it from 3 kt
  below; 8° in RWY TRK and GA TRK.
- Roll rate 3°/s, 4°/s on the localizer, built up gently.
- Load-factor limits: 0.07 g; 0.10 g on the glide slope and while the elevator holds the speed; 0.20 g in SRS and
  go-around; 0.25 g in the flare. Each has a rate limit too.
- SRS: pitch limit 18°, V2 + 10.
- Alpha-floor AoA: 11.8° clean, 12.6° with slats/flaps, inhibited below 100 ft RA and above M 0.6 (all three are Airbus-consistent guesses).
- AP takeover thresholds: stick or pedal more than 40 % of the way from the centre to the stop (0.20 of the whole axis).
- Overspeed disconnection at VMO + 6 kt.
- With an engine out the AP goes off when the bank stays 20° away from its order for 4 s or runs 6° further away. With both
  engines of one side out, slow and at TOGA, rudder and ailerons are at their stops: only the pilot can take thrust away.
- FCU preview time 10 s.
- FCU power-up altitude 5000 ft.
- Mode-reversion flash 10 s.
- A/THR disconnect warning 9 s.

**Flight-phase laws (TODO):**
- **Flare, ALIGN, ROLL OUT:** an exponential flare (τ 4.2 s, aimed at 110 fpm; about 170 fpm on the bench), RETARD at
  30 ft, a sideslip of up to 8° that turns the nose onto the runway with the bank into the wind, then rudder and nose
  wheel on heading and centreline. The A380 values are unknown.
- **Centreline:** from 8.7 to 2.9 km before the threshold the AFS changes from the localizer to the runway of the flight
  plan (threshold and course from the navigation data). Some localizers in X-Plane's data do not lie on the runway: at WMKK
  32R the course is 0.18° off, 12 m at the touchdown point. In 57 cases the two are more than 40 m apart (offset localizers
  up to 4°, such as KDTW 22R, and wrong data), and there the scenery agrees with the runway data, not with the localizer.
  A380XAvionics sends the frequencies of the runway's own localizers: with another one tuned (a parallel runway) the AFS
  follows the beam alone. The runway is kept from LAND to the end of ROLL OUT, because the FMS clears its plan 30 s after
  the touchdown. `flight_bench -ils < list` flies any list of localizers (name, antenna past the threshold in m, beside the
  centreline in m, beam minus runway in degrees); all 256 of X-Plane's that lie 10 m or more beside the runway pass.
- **An engine out:** the flight law feeds the rudder (docs/FLIGHT_CONTROLS.md). The rudder also pushes the aircraft sideways, so
  it flies straight with about 1° of bank on the approach and 4° in a go-around. The AFS measures the bank that does not turn
  the aircraft and adds it in every lateral mode (5° at most), so track and localizer are held without an offset. The bank limit
  is 15° when slow (8° in RWY TRK and GA TRK), but LOC* keeps its 25°: its turn begins where only they are enough.
- **TOGA in the flare:** SRS and GA TRK stay when the wheels touch; the flight law holds the attitude until the aircraft flies
  again. With an engine out the AP works rudder and nose wheels meanwhile (track and yaw rate, not the centreline).
- **Touch-and-go:** take-off thrust after the touchdown ends LAND, RETARD and ROLL OUT and begins a new take-off.
- **Managed descent:** a constant `des_fpa` (2.8°) behind each constraint. **The FM's idle path and deceleration
  segments are not modelled (TODO).**
- **Holds:** the leg time is 1 min at or below 14 000 ft and 1.5 min above, at true airspeed. There is no wind
  correction of the outbound leg (TODO).
- **Leg types:**
  - PI (procedure turn) is not flown; the inbound leg after it is captured (TODO).
  - Altitude constraint codes other than `@`, `+`, `-`, `B` are ignored (TODO).
  - Time constraints are not flown.

**Approach and landing:**
- **Landing capability:** derived from the AP count and the ILS. The A380's redundancy logic is not in the manual
  (TODO).
- **ILS:** the AFS uses NAV1's frequency to find the localizer and glide slope in X-Plane's navigation database. It
  computes the deviations geometrically. NAV1's flags give validity. **NAV1 must be tuned to the ILS.**
- **Yaw bar on the PFD:** the scale is −20 × the pedal order (TODO: confirm).

**Not implemented:**
- TCAS mode.
- Windshear and low-energy warnings (FE, p.10).
- EXPED.
- Engine-out MCT logic beyond the lever detent (TODO).
- FLS / FLS and RNAV approaches (F-G/S, F-LOC enumerations exist but are not engaged).
- Back-course LOC.
- Automatic selected-speed IAS/Mach changeover (TODO).
- The ground SRS bar (centred until rotation, TODO).

**Other behaviour:**
- **TRUE/MAG:** the AFS flies magnetic heading (FCU HDG). The TRUE pb is only shown.
- **`autothrottle_on`** is a toggle (the FCU A/THR pb), not a pure "on".
- **Thrust lever detents:** the AFS trusts A380XAvionics' TLA values. Without them it falls back to X-Plane's
  throttle ratio (detents approximated).

---

## 5. Offline test results (`build-report.json` has the exact output)

`afs_sim` passes 137/137 checks across seven flights:

| Flight | Results |
|---|---|
| 1. Takeoff and SID | SRS, LVR CLB and A/THR active after CL, NAV at 30 ft, an "at or below 5000" constraint met with ALT CST. Straight-leg cross-track 0.06 nm max; fly-by corners 0.56 nm max. |
| 2. A/THR speed hold | Calm: 0 kt mean error, 0 throttle reversals in 60 s, 0 kt overshoot, settles in 18 s (250 kt) and 24 s (M.84). Gusts: 0.9 kt air-path error, 9 reversals per 60 s, no hunting. Slow-spool engines and approach speed also pass. |
| 3. STAR and approach | Seven constraints met within 3 ft. RF leg 0.01 nm. LOC ≤ 0.027°, G/S ≤ 2.6 ft. LAND3 DUAL. Touchdown −110 fpm. Roll-out 2.7 m. A/THR off at idle after RETARD. |
| 4. Go-around | Go-around at 200 ft: SRS GA + GA TRK → NAV, both APs kept. Missed approach. Hold entered, racetrack 0.01 nm. |
| 5. Protections and disconnects | Alpha floor → TOGA LK; instinctive pbs; sidestick takeover with warning; last-selected AP; levers at idle; VMO + 6. |
| 6. Selected guidance | HDG turns (bank 29.9° max), OP CLB, OP DES (THR IDLE), V/S −1500 (128 fpm max error), altitude captures, selected SPD, TRK/FPA. Fast descents whose speed brakes go in after the altitude is caught: AP1 stays on, never through the altitude. |
| 7. An engine out | SRS speed after a failure below V2, at V2 and above V2 + 15; levers left at TOGA; bank limit 15° when slow; the AP goes off when the bank cannot be held, on four engines it does not. |

`flight_bench` passes 186/186 checks. Automatic landings touch down at about 170 fpm in calm air, 205 fpm with 25 kt of
crosswind and up to 420 fpm in strong turbulence, within 2 m of the centreline without turbulence. With `-engines` it also
flies go-arounds, alpha floor and engine failures (469/469): with an engine out the bank stays within 10° and the track within
10° in a go-around from 390 t up, 14° when the wheels touch. Automatic landings in calm air touch down within 1 m of the centreline,
3 m when the engine fails at 60 ft, 5 m when it fails at 100 ft in 30 kt of crosswind.

`test_plugin` passes 69/69 checks:
- With the flight law ready, the AP takes no yoke override and the sidestick does not move; the AP disconnects when the
  law is gone for half a second.
- Override leases are taken only while needed and restored to the value found.
- X-Plane's AP is switched off without a self-disconnect.
- FCU commands are not consumed; X-Plane AP commands are.
- The native wire is preferred, with fallback to X-Plane's FMS; sequencing goes both ways.
- The state wire header and heartbeat are correct.
- Gains datarefs and gains.ini save / default / reload work.

**Not yet flown in X-Plane.**

---

## 6. Sim test checklist

Watch the `a380x/afs/debug/*` datarefs in DataRefTool and the `A380X AFS:` lines in `Log.txt`.

### Before the flight

1. **Load:** Log.txt shows `A380X AFS: enabled` and `flight plan source: native FMS`.
2. **Power-up:** FD1/FD2 lit with no FD bars on the ground.
3. **Flight plan:** enter a flight plan with a SID and STAR in the MFD. Set V1/VR/V2, FLEX, THR RED/ACC, the
   cruise level, and an FCU altitude.

### Takeoff and climb

4. **Takeoff:**
   - Set the levers to FLX/MCT. Expected FMA: MAN FLX, SRS, RWY, NAV armed (blue), A/THR blue (engaged, not
     active), and FD bars.
   - Try AP1 on the ground: refused, with `AP1 not engaged: the aircraft is on the ground. ...` on the screen, on the
     tablets and in the log.
   - At 30 ft: NAV.
   - 5 s after lift-off, AP1 engages.
5. **Thrust reduction:** at THR RED, LVR CLB shows. Set the levers to CL: THR CLB / CLB, A/THR white (active).
   The levers stay in CL.
6. **SID:**
   - The aircraft flies the CA, DF and TF legs.
   - It turns before fly-by fixes (anticipation) and after overfly fixes.
   - `to_leg` advances on the MFD F-PLN, and `xtk_nm` stays below 0.1 nm on straight legs.
7. **Constraints:** an "at or below" constraint gives ALT CST, then CLB resumes after the fix. ALT* then ALT at the
   FCU altitude.

### Cruise

8. **Cruise:** ALT CRZ at the cruise level, MACH.
9. **Speed hold (A/THR):**
   - Pull the speed knob and dial ±20 kt: SPEED with no overshoot beyond a few kt, settling in about 20 s.
   - `throttle_cmd` must not oscillate.
   - Push the knob: the managed speed returns.
   - In turbulence the throttle moves smoothly; if it hunts, lower `athr_kv` or `athr_wc`.
10. **Selected modes:**
    - Pull HDG: HDG, the aircraft turns the short way at 30° max bank. Push HDG: NAV re-engages when in capture
      range.
    - V/S: pull and dial −1500: V/S held, then ALT* / ALT.
    - TRK/FPA pb: TRACK / FPA.

### Descent and approach

11. **Descent:**
    - Push ALT with a lower FCU altitude: DES, THR IDLE or SPEED.
    - The STAR constraints are met within about 100 ft (`des_submode`, `path_alt_ft`).
    - OP DES with the knob pulled.
12. **ILS approach:**
    - NAV1 must show the ILS frequency.
    - Press APPR: LOC and G/S armed. AP2 can now be engaged (AP1+AP2).
    - LOC*, then LOC, then G/S*, then G/S. LAND3 DUAL (or LAND2/APPR1) in column D.
    - Below 400 ft: LAND.
13. **Autoland:** FLARE near 40–60 ft, RETARD at 20 ft. Set the levers to idle: A/THR off. ROLL OUT on the
    centreline. Disengage the APs at low speed.

### Go-around and disconnects

14. **Go-around:**
    - On another approach, at 200 ft set the levers to TOGA: MAN TOGA, SRS GA, GA TRK. Both APs stay engaged.
    - Above 100 ft: NAV on the missed approach.
    - LVR CLB, then levers to CL; the missed-approach altitude is captured.
    - A hold in the missed approach is flown as a racetrack.
15. **AP disconnect:**
    - Instinctive button (bound to `servos_off_any`): AP off and warning; a second press cancels it.
    - A firm sidestick input disconnects the AP.
    - The FCU AP pb toggles.
    - Overspeed disconnects the AP.
16. **A/THR disconnect:**
    - Instinctive button: A/THR off.
    - FCU pb while active: THR LK (thrust frozen) until a lever moves.
    - All levers at idle: off.
    - Alpha floor (slow down with the AP off): A.FLOOR, then TOGA LK.
17. **Hand-back:**
    - Disable A380XAFS in the Plugin Admin: every override is released and A380XAvionics' own AP/FD/A/THR
      returns.
    - `Log.txt` shows `disabled: every override released`.
18. **Engine failure** (X-Plane's failure window, an outer engine first):
    - At V1: hold the centreline with the pedals, rotate, feet off the pedals, hold the wings level. AP on above 400 ft.
    - On the approach with an engine out, at 200 ft levers to TOGA: the AP stays on, bank within about 10°, the track comes back.
    - ILS with an engine out down to the runway.

---

## 7. Remaining work

To continue without redoing anything:
1. **Fly the checklist** and tune the gains in flight. Send the `Log.txt` `A380X AFS:` lines and the debug
   datarefs for anything off.
2. FM idle descent path with deceleration segments, and time constraints.
3. PI legs, constraint codes C/G/H/I/J/V/X/Y, wind-corrected holds.
4. Engine-out logic (MCT, LVR MCT), windshear / low-energy (FE), TCAS mode.
5. FLS / RNAV approaches (F-LOC / F-G/S), back course.
6. The real landing-capability redundancy logic.
7. Confirm the PFD yaw-bar scale and the A380 bank and load-factor limits against better data than the Level I
   manual.
