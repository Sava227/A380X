# Moving the A380X to FlyByWire's WASM: plan and progress

The user asked on 2026-12-01 to move every system from A380XAvionics (C) to FlyByWire's WASM (A380XWasm, Rust host):

1. connect X-Plane's inputs and the cockpit switches to FBW's variables;
2. connect FBW's outputs to X-Plane;
3. switch off the matching C system;
4. fly it to check.

That covers the displays, the cockpit switches, engines and thrust, the autopilot and FMS, and fuel. See
`WASM_HOST.md` for the host itself.

## Mechanism

- **The link** (`native/avionics/a380x_wasm_link.h`, `native/wasm/crates/a380x-wasm/src/link.rs`):
  - plugin messages: L:var deltas, L:var set, K: event, L:var get;
  - `a380x/wasm/owns`, a bitmask of the systems FBW runs. It is published only while the four backend gauges
    run, so a C system whose bit is set stands down, and a missing or zero mask means the C plugin runs
    everything.
- **config.json "owns":** the list of systems handed to FBW. `flight_controls` follows the artstab bridge.

## Status (2026-12-01)

Everything below is built and passes the offline checks (the C plugin's full build with all its tests, the A380XTrim
tests, `a380x-wasm-tool flytest`, `xplane/test_plugin_host.c` on the real plugin). None of it has run in X-Plane yet.

| Piece | How | Status |
|---|---|---|
| Flight controls | stick -> AXIS events; surfaces -> artstab; C law toggled off | done, host-tested |
| Link, ownership | `a380x_wasm_link.h` / `link.rs`; C reads `a380x/wasm/owns` each frame (`a380x_wasm_owns.inc`) | done |
| Cockpit switches -> FBW | `systems.lua` mirrors ~90 overhead / pedestal datarefs into FBW's `A32NX_OVHD_*` L:vars, fuel pump / valve events, pedals; `simvars.lua` answers the simvars FBW reads (ENG MASTER = `GENERAL ENG STARTER`, ENG START = `TURB ENG IGNITION SWITCH EX1`, GEN / APU GEN pbs, anti-ice, anti-skid). A380XAvionics sends what it holds internally (TLA, flap lever, speed brake lever, AUTO BRK, RTO, tiller, gear lever) | done |
| Engines / thrust | TLA -> `A32NX_AUTOTHRUST_TLA:n`; FBW's `GENERAL ENG THROTTLE LEVER POSITION` -> `ENGN_thro_use` with `override_throttles`; C FADEC command stands down; engine start stays the C's (X-Plane's starter physics, as MSFS's engine) | done, host-tested (TOGA opens the throttle through FBW's N1 loop) |
| Autopilot / FCU / FMS | v2024.1's FCU is JavaScript, so the C FCU stays the FCU and sends what fcu.js would: targets (`AUTOPILOT AIRSPEED/MACH HOLD VAR`, `ALTITUDE LOCK VAR`, `SPEED SLOT INDEX`, `L:A32NX_AUTOPILOT_HEADING/VS/FPA_SELECTED`, TRK/FPA) and mode events (`FCU_TO_AP_HDG_PUSH/PULL`, `FCU_TO_AP_VS_PULL`, `FCU_ALT_PUSH/PULL`, `FCU_AP_1/2_PUSH`, `FCU_ATHR_PUSH`, `FCU_LOC/APPR_PUSH`, disconnects); the native FMS feeds `A32NX_FG_*` / `A32NX_FM*` / speeds (`a380x_wasm_feed.inc`); the C guidance doesn't fly; AP / A/THR lights from FBW | done |
| Gear | lever -> `GEAR_SET`; X-Plane's handle follows FBW's lever request | done |
| Flaps | lever -> `A32NX_FLAPS_HANDLE_INDEX`; X-Plane's handle from FBW's `A32NX_FLAPS_CONF_INDEX` | done |
| Speed brake / spoilers | lever -> `SPOILERS_SET` / `SPOILERS_ARM_SET`; X-Plane's handle from FBW's mean spoiler deflection | done |
| Brakes | pedals -> `AXIS_*_BRAKE_SET`; parking brake -> `PARKING_BRAKE_SET` (systems.wasm rewrites `PARK_BRAKE_LEVER_POS` every tick, so the L:var can't be set); FBW's BCU force (its re-fired brake events) -> `l/r_brake_add`, but not while X-Plane's parking brake is set (the .acf traps brake pressure for the parking brake, `_hyd_park_brake_trap 1`); autobrake lights from FBW. The parking-brake dataref is `sim/flightmodel/controls/parkbrake` (`sim/cockpit2/controls/parking_brake_ratio` is deprecated) | done |
| Steering | tiller -> `AXIS_STEERING_SET`; the flyPad's Separate Tiller from Rudder Inputs -> `A32NX_REALISTIC_TILLER_ENABLED` (off: FBW ignores the tiller); X-Plane's nose / body wheels from `A32NX_NOSE_WHEEL_POSITION`, from the flyPad's tug while it is attached | done |
| Fuel | MSFS fuel system emulated (`msfs-host/src/fuel.rs`: 16 tanks, 172 lines, 59 valves, 25 pumps, 46 triggers from flight_model.cfg); X-Plane's tanks <-> FBW's 11; feed-tank stand-in for the JS FQMS | done, unit- and host-tested |
| Electrics | FBW's `ELEC_<bus>_BUS_IS_POWERED` replace the C network's result (DU power with boot / self-test, FCU, ISIS, X-Plane's battery / avionics switches follow) | done |
| Hydraulics | FBW's GREEN / YELLOW pressures for the C consumers and X-Plane's pumps | done |
| ADIRS | FBW's ADIRS runs from the mirrored knobs and pushbuttons and feeds FBW's displays; the C ADIRS still feeds the C-side consumers (no X-Plane writes to stop) | done |
| Displays | wherever A380XAvionics publishes an L:var to the display helper (PFD / ND numbers and words, SD frame), FBW's value of that name replaces it in every publication (`a380x_wasm_display.inc`); the FMA and FD bars come from FBW's `A32NX_FMA_*` / `A32NX_FLIGHT_DIRECTOR_*` translated into the PRIM FG words (`guidance_from_fbw`). First version (2026-12-01) added FBW's changes as extra entries: values alternated with the page's own each update and the PFD flickered (user report); fixed the same day | done |
| Pitch trim | THS sign checked (aft stick -> THS + = nose up, flytest); X-Plane's trim from FBW's THS; A380XTrim stands down and sends the trim switches to FBW | done |

Not covered: the EWD (native C, reads X-Plane's engines, which FBW's FADEC also reads), the native (non-xp-kit)
PFD's FMA (C enums), engine start sequencing by the FADEC (X-Plane's starter stays the C's), FBW's JavaScript
systems (FQMS transfers: a stand-in; the cabin / CPIOM JS logic: not run), the 0-hour X-Plane flight.

## C stand-down points (A380XAvionics, `native/avionics`; flight loop `a380x_avionics.c:316-429`, unity build)

Rule: the cockpit controls (levers, pushbuttons, knobs, their animation datarefs) keep running; only the system's
X-Plane writes and its "adopt X-Plane's value as a lever move" paths stop (else FlyByWire's output would come back as
a pilot input). On the bit's rising edge each system calls its existing release function.

| Bit | Where | Gate | Release |
|---|---|---|---|
| ENGINES | `thrust_levers_update` (`a380x_thrust.inc:326`) keeps running (tla_N, detents, animations); skip `thr_write_levers` (`:365`) and the adoption block (`:345-361`). `thrust_engines_update` (`a380x_avionics.c:390`) and `engs_update` (`:421`) skipped | owns & ENGINES | `thr_release_lease()`, `engs_release()` |
| AUTOPILOT | `update_guidance` (`a380x_fcu_adapter.inc:550`): after `:553-554` (knob motion, inputs) return; `fcu_authority_handler` (`a380x_fcu_authority.inc:46`), `fcu_authority_guard` (`:125`), `native_disconnect_handler` (`a380x_fcu_adapter.inc:295`) pass through; `fcu_command_handler` (`:216`) forwards to FlyByWire | owns & AUTOPILOT | `release_guidance_controls()`; X-Plane AP off (`servos_off_any`, `autothrottle_hard_off`) |
| FUEL | no per-frame C fuel system; EFB fuel load writes `m_fuel` once (`a380x_efb.c:351`) | — | — |
| ELECTRICS | `eln_update` (`a380x_elec_adapter.inc:597`): skip `a380x_eln_step` / `eln_slave_stock` / `eln_apu`; keep the panel (`elec_update`) and feed `a380x_power` (DU power) from FlyByWire's buses; stop consuming stock electrical commands (`:647-712`) | owns & ELECTRICS | — |
| HYDRAULICS | `hyda_update` (`a380x_hyd.inc:238`): X-Plane pump writes only with `native_bridge` (`:380-393`); `a380x_hyd_view` from FlyByWire | owns & HYDRAULICS | `native_bridge` = 0 |
| GEAR | `lgg_update` (`a380x_lg_grvty.inc:113`): keep `a380x_grvty_update`, skip `lgg_apply` (`:126-127`); lever `center_right/gear_toggle` is the cockpit | owns & GEAR | `lgg_release_controls()` |
| FLAPS | `flaps_update` (`a380x_flaps.inc:177`): keep lever tick and `flaps_feed`; skip adoption (`:197-201`) and SFCC write (`:213-216`) | owns & FLAPS | `flaps_release_controls()` |
| SPOILERS | `speedbrake_update` (`a380x_speedbrake.inc:259`): keep lever tick; skip adoption (`:285-289`) and computer + write (`:296-299`); `spb_auto_speedbrake(0)` | owns & SPOILERS | `speedbrake_release_controls()` |
| BRAKES | `center_right_update` (`a380x_center_right.inc:232`, also called from handlers): skip the X-Plane switch takeover (`:320-330`) and `center_right_autobrake_step` (`:331`) | owns & BRAKES | `center_right_brake_add(0)` |
| STEERING | `fctl_update` steering block (`a380x_fctl.inc:279-289`) | owns & STEERING | `fctl_release_steering()` |
| ADIRS | `adirs_update` (`a380x_adirs_adapter.inc:143`) keeps the knobs; `adirs_route` (`:115`) validity from FlyByWire's IRs (else `navigation_valid` stays 0 and the C guidance can't engage) | owns & ADIRS | — |
| PITCH_TRIM | auto-trim `a380x_fctl.inc:271`; A380XTrim plugin (`native/trim/plugin.c:209-221`) reads the mask itself | owns & PITCH_TRIM | — |
| DISPLAYS | DU power: `a380x_power` (`a380x_elec_power.h`), from `eln_publish`; FlyByWire buses → `eln.st.powered` → `a380x_eln_du_update` keeps boot / self-test | owns & DISPLAYS | — |

Note: `a380x/xp12/fbw/toggle` (the flight-control hand-over) also stops C steering (`a380x_fctl.h:195-202` returns
before `a380x_fctl_steering`), whatever the STEERING bit says.

## PFD inputs (2026-12-01, user report: no speed trend arrow, no ground sidestick cross)

An audit of the installed `pfd.html` (FlyByWire's newer PFD) found 209 L:vars and a set of MSFS A:vars it reads that
nothing published (the page reads 0): 105 of those L:vars FlyByWire's v2024.1 modules compute, 104 they don't. Fixed in
`a380x_xpkit_adapter.inc` (`xpkit_pfd_inputs`, the PRIM words) and `a380x_wasm_pfd_names.h`:
- the speed trend arrow: `L:A32NX_PRIM_n_SPEED_TREND` (kt in 10 s) from the native PFD's IAS trend;
- the ground sidestick cross: `GENERAL ENG COMBUSTION:1-4` (it shows on the ground with an engine running) and
  `L:A32NX_SIDESTICK_POSITION_X/Y` (FlyByWire's, else X-Plane's stick);
- the slip index (`ACCELERATION BODY X` in g on the ground, `INCIDENCE BETA` in flight), `INCIDENCE ALPHA`, the THS
  (`ELEVATOR TRIM POSITION`, radians), true heading / track, marker beacons, LS frequency / DME, aircraft position,
  V1 / VR, DH / MDA, the transition altitude, the DES speed margins;
- FlyByWire's values of the 100 PFD L:vars it computes (FCDC / PRIM law words, FMA, A/THR messages, SFCC, BTV, TCAS ...)
  in every publication while it owns the displays.
Checked on the installed page in a browser (the native host's frame clock driven by hand): the arrow and the cross
appear with the new inputs and not without; no console errors.

Second round (same day, user report: the values only newer FlyByWire computes stay blank; no ILS station letters):
- the LS block: the ident as a state string (`"strings":{"NAV IDENT:3":...}` from X-Plane's NAV1 id, applied by
  `xp-kit/animation-clock.js` through the bridge's `setString`), `L:A32NX_FM_LS_COURSE` (-1 hides the pointer),
  L/DEV requests; it shows while the EFIS LS pushbutton is on (`FCU_EFIS_L/R_DISCRETE_WORD_2` bit 14, 1-based as in
  FlyByWire's `bitValue`);
- `L:A32NX_FCU_EFIS_L/R_BARO` (inHg), the FD yaw bar (`YAW_FD_COMMAND`), the short-term managed speed, the transition
  level, FM healthy, the EGPWS words (PULL UP bit 12, TERRAIN bit 13), OANS word 1 (no RWY AHEAD model), CPIOMs;
- the lower area's FWS lines (`L:A32NX_PFD_MEMO_LINE_1-3`, `LIMITATIONS_LINE_1-8`, FlyByWire codes from the native
  FWS) and what the page needs to show them instead of MEMO NOT AVAIL / LIMITATIONS NOT AVAIL:
  `L:A32NX_FWS1/2_IS_HEALTHY` (the native FWS, as the SD) and `L:A32NX_AFDX_3_1/13_11/4_2/14_12_REACHABLE`
  (FlyByWire's, else 1).
Checked in a browser on the built page: ISFO 109.55 4.2 NM, the ILS scales and OM, QNH 29.92, PULL UP, APPR1.
Not provided: OANS RWY AHEAD, and the FCDC FG words 2/3, GAMMA A/T, RWY HDG MEMO, V STALL 1G and the preselected
speed (no data in v2024.1 or no consumer on this page).
