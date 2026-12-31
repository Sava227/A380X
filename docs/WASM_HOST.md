# FlyByWire A380X WASM modules in X-Plane (A380XWasm)

FlyByWire's A380X runs its systems as WebAssembly modules inside MSFS. The `A380XWasm` plugin runs the same
compiled modules in X-Plane 12 under wasmtime, against an emulated MSFS API. It's the approach of the A350 port
(`msfs-host`), extended for FlyByWire. Source: `native/wasm` (Rust workspace).

| Module (from the package's `panel.cfg`) | What it is | Gauge |
|---|---|---|
| `systems.wasm` | FBW's Rust systems: electrics, hydraulics, pneumatics, fuel, brakes, autobrake, gear, ... | `systems` |
| `fbw.wasm` | Fly-by-wire laws, autopilot and autothrust (C++/Simulink) | `fbw` |
| `fadec-a380x.wasm` | Engines / FADEC | `Gauge_Fadec` |
| `extra-backend-a380x.wasm` | Lighting presets, aircraft presets, pushback | `Gauge_Extra_Backend` |
| `terronnd.wasm` | Terrain on the ND (renders; off by default) | `terronnd` |

The displays (PFD, ND, MFD, EWD, SD, flyPad) are FBW's JavaScript and run in the display helper (xp-kit).

## Using it

1. Drop the FlyByWire A380X MSFS package folder (`flybywire-aircraft-a380-842`, the compiled aircraft, not
   the source) on **A380X WASM Import.app** (macOS) or on `a380x-wasm-tool.exe` (Windows). From a shell:
   `a380x-wasm-tool import <package> [--aircraft <X-Plane A380X folder>] [--plugins <dir>]`.
2. The tool does the following:
   - checks the package (FlyByWire Simulations, A380X);
   - copies what the modules use (about 6 MB of the 4 GB) into `plugins/A380XWasm/msfs` in MSFS layout;
   - installs the plugin (`mac_x64` universal, `win_x64`), `simvars.lua` and `config.json` (your edited ones
     are kept);
   - test-runs every module outside X-Plane and writes `report.json`;
   - checks the sound files against the ones the FBW sound pack was built from;
   - records everything in `import.json`.
3. Start X-Plane with the A380X. Log.txt shows `A380X WASM:` lines: the modules started, after 600 frames the
   time per module, and on exit the simvars without a mapping and the writes the modules asked for.

Undo: `a380x-wasm-tool uninstall` removes `plugins/A380XWasm`, only if `import.json` shows the tool made it.

## How it works

- **One shared L:var store and one shared world** (`msfs-host/src/world.rs`) for all modules, as in MSFS:
  - SimConnect client data areas by name;
  - named events: `TransmitClientEvent[_EX1]` reaches every module that mapped the name;
  - numeric key events to every `register_key_event_handler_EX1` handler;
  - CommBus messages between modules;
  - `H:` events for the JS.
- **MSFS 2020 gauge callbacks** (`<name>_gauge_callback(ctx, service, data)`):
  - install: PRE/POST_INSTALL (2, 3), PRE/POST_INITIALIZE (4, 5);
  - every frame: PRE/POST_UPDATE (6, 7) and PRE/POST_DRAW (10, 11), with `sGaugeDrawData`;
  - kill: PRE/POST_KILL (12, 13).
  - FBW's modules step in PRE_DRAW. A 1x1 gauge (the backend modules) runs its whole frame in `update`.
- **SimConnect.**
  - `SimConnect_CallDispatch` registers the module's DispatchProc, which is then called with every message
    each frame (FBW's `msfs-rs` calls it once).
  - The OPEN message arrives on the next frame. Delivering it during `SimConnect_Open` re-entered msfs-rs's
    executor, and it panicked.
  - `L:NAME` items in data definitions are L:vars.
  - `SIMCONNECT_RECV_ID_EVENT_EX1` is 27.
- **`execute_calculator_code`** is the full RPN language (`rpn.rs`): reads, writes, `K:` and `H:` events.

### X-Plane side (`crates/a380x-wasm`)

- **A:vars** come from `simvars.lua`. It maps each MSFS simvar to a dataref (scale, offset, index) or to a Lua
  function, in base units, and can be edited without a rebuild. It has 242 entries: the A350 port's generic
  set plus the A380X work list.
- **Who flies** (since 2026-12-20): A380XAvionics' own law moves the surfaces and trims (docs/FLIGHT_CONTROLS.md);
  FlyByWire's modules keep the hydraulics and the other systems. `config.json "owns"` therefore has no
  `flight_controls`, `pitch_trim`, `spoilers` and `brakes` (the own braking law and BTV brake), no `engines` and
  `autopilot` (A380XAFS), and since 2026-12-23 no `steering`: FlyByWire's pedals turn the nose wheel by the full
  angle whatever the speed, which X-Plane's tyres follow, about 24° at 60 kt. The spoilers belong
  to the surfaces: FlyByWire's PRIMs see a sidestick at rest while our autopilot banks, answer with roll spoilers,
  and their mean would reach X-Plane as speed brake. Adding `flight_controls` gives
  the surfaces to FlyByWire's laws again, which works as follows. A plugin built before 2026-12-20 takes the
  surfaces whatever the file says: A380XAvionics then hands them back once, within a minute after loading, with
  `a380x/wasm/toggle_flight_controls`; pressing the command again gives them to FlyByWire.
- **When FlyByWire flies** (`"owns"` has `flight_controls`, `"shadow": false`; `crates/a380x-wasm/src/fctl.rs`):
  - X-Plane's yoke ratios go to the modules every frame as the MSFS axis events, sign reversed: −16384 is full
    aft, full right roll and full right pedal (the A350 port's check; FBW's `SIDESTICK_POSITION_X/Y = −input`).
  - The chain then runs as in MSFS: `fbw.wasm` (the PRIM/SEC laws) computes actuator orders, and `systems.wasm`
    (the hydraulic actuators) writes `AILERON` / `ELEVATOR` / `RUDDER POSITION`.
  - Those writes become X-Plane's control positions through the artificial-stability channel, as the C law does:
    `override_artstab` with artstab = order − pilot input.
  - MSFS's sense matches X-Plane's: + is right roll, trailing edge up and nose right. This comes from FBW's own
    sums (the roll feedback adds right − left elevator and spoiler terms; the elevator maps 30° TE up to +1).
  - The elevator is rescaled to the ACF's up/down travel.
  - When FBW takes over, the A380XAvionics C law is switched off with `a380x/xp12/fbw/toggle`. When FBW gives up
    (plugin stop, `a380x/wasm/toggle_flight_controls`, or the surfaces stop coming), A380XAvionics switches its law
    on again itself, at the moment the `flight_controls` bit falls (`wasm_gave` in `a380x_fctl.inc`). A380XWasm
    cannot do it: `a380x/xp12/fbw/enabled` says that the laws exist and always reads 1.
  - While the autopilot's servos fly, the corrections are zero.
  - `"shadow": true` applies nothing.
- **The other systems** (`config.json "owns"`, since 2026-12-01; docs/WASM_TAKEOVER_PLAN.md has each one):
  - `a380x/wasm/owns` is the bitmask of the systems FlyByWire runs. A module that stops takes only its own systems
    with it (`link.rs still_owned`): without `fbw` the flight controls, displays, engines, autopilot, spoilers and
    pitch trim go back; without `Gauge_Fadec` the engines and the fuel; without `systems` or
    `Gauge_Extra_Backend` all of them.
    A380XAvionics reads it every frame and each matching C system stands down: it releases its X-Plane overrides
    and stops writing X-Plane, while its cockpit controls keep working. A380XTrim does the same for pitch trim.
  - `systems.lua` (editable, no rebuild) is the glue per system: the cockpit's switches into FlyByWire's L:vars
    and events before the modules run, FlyByWire's outputs to X-Plane after them, and X-Plane's reaction to the
    sim events the modules fire. Since 2026-12-24 also the temperature, X BLEED and cabin pressure knobs, the FIRE
    pushbuttons and the pilot's fuel transfers (docs/SWITCH_EFFECTS.md, with what FlyByWire's modules make of them).
  - A380XAvionics sends what it holds internally through the link: the thrust levers' TLA, the flap and speed
    brake levers, AUTO BRK, the tiller, the gear lever, the FCU (FlyByWire v2024.1's FCU is JavaScript, so the
    C FCU stays the FCU and sends fcu.js's targets and mode events) and its FMS's guidance (`A32NX_FG_*`).
  - Where X-Plane needs a lever or handle, A380XAvionics writes it from FlyByWire's result: flap handle from
    `A32NX_FLAPS_CONF_INDEX`, speed brake from the spoiler deflections, gear handle from the lever request, the
    wheels from `A32NX_NOSE_WHEEL_POSITION`, the buses (and so the display power) from `ELEC_*_BUS_IS_POWERED`,
    the hydraulic pressures. The plugin itself writes the throttles (`ENGN_thro_use`), the brakes
    (`l/r_brake_add`), the trim and the fuel tanks.
- **The simulator store** (`msfs-host/src/simstore.rs`): what the modules write and X-Plane has no dataref for
  is kept and read back, as in MSFS (FlyByWire writes the throttle position and reads it back).
- **MSFS's fuel system** (`msfs-host/src/fuel.rs`): the package's `[FUEL_SYSTEM]` (16 tanks, 172 lines, 59
  valves, 25 pumps, 46 triggers) runs on the store with its events and simvars; the flight file sets its
  state. The engines' collector tanks are kept full by the feed pumps through the LP valves; FlyByWire's FADEC
  burns from them. X-Plane's 8 tanks map to FlyByWire's 11; a jump in X-Plane's fuel (loading) reads to the
  FADEC as a flyPad refuel, with what was loaded as `A32NX_FUEL_DESIRED`: FlyByWire's own refuelling starts at the
  same word and fills up to it. FlyByWire's fuel management (FQMS) is JavaScript: a stand-in keeps the feed tanks
  topped up from inner, mid, trim and outer tanks.
- **Events:** a module's own SimConnect event no longer comes back to it (the msfs-rs priority rule), so
  systems.wasm's re-fired brake axes aren't taken for pedal input.
- **Start state:** `[LocalVars.0]` of the package's flight file (config `start_flt`, default `runway.FLT`, 257 L:vars:
  batteries auto, IRs in NAV, ...), then `A32NX_IS_READY = 1` and `A32NX_START_STATE`, as MSFS and FBW's JS do.
  The import copies the `.FLT` files with the `.cfg` files.
- **Attitude and rate signs** (the A350 base mapping had two wrong; fixed 2026-12-01). FBW reads
  `θ = −PLANE PITCH DEGREES`, `φ = −PLANE BANK DEGREES`, `p = −ROTATION VELOCITY BODY Z`,
  `q = −BODY X` and `r = +BODY Y`.
  - In MSFS, pitch and pitch rate are nose-down positive, and bank and roll rate are left positive.
  - X-Plane's `theta`, `phi`, `P` and `Q` are therefore negated, and `R` is not.
  - The A350 mapping fed `P` and `Q` unsigned, which would have turned the laws' rate damping into divergence.
  - Sideslip (`INCIDENCE BETA`) is computed from the body velocities in the standard sense.
- **Every FBW L:var is a dataref** `a380x/fbw/L/<NAME>` (double, read/write).
- **Turn rates** reach FlyByWire as `STRUCT BODY ROTATION VELOCITY / ACCELERATION` (three doubles); the host fills
  them from the `BODY X / Y / Z` simvars. Until 2026-12-20 they were zero, so the laws flew without rate damping.
- **A module that has stopped gets no more messages.** Before 2026-12-31 the simulator's data went on into its queue, which
  nobody read any more: about half a gigabyte an hour. `SimConnect::forget_unread` also limits the queue of a module that runs
  but does not ask for its messages.
- **No path of the builder's computer is in the plugin**: `build.sh` maps them away and refuses a file that still holds one.
- **A gauge call may take 5 s** (`CALL_BUDGET`). It was 250 ms; in truth about 60 ms, because each of the four modules
  had its own ticker for the clock they share (measured on the test bench on 2026-12-24: with the program held for 90 ms
  modules ended, with 40 ms they did not). `fbw.wasm` writes a flight recorder
  (`work/<date>.fdr`, compressed) on every flight: one slow disk write while X-Plane loaded scenery ended the
  module for the rest of both flights of 18 and 19 December, with its last orders frozen. The recorder's files now
  go to the null device. With a plugin built before that, take the write permission from the `work` folder
  (`AircraftStates` inside stays writable): the module then runs without its recorder.
- **The first seconds after loading** (found on the test bench on 2026-12-24):
  - FlyByWire's network has no power in its first moments. With running engines the inertial references lost their alignment
    in them, for eight minutes on the ground and for the whole flight in the air. Until its main buses have had power, for 10 s
    at most, what our own network feeds stays on (`a380x_elec_adapter.inc`).
  - Its gear lever starts DOWN. For 5 s X-Plane's handle is the lever (`a380x_center_right.inc`); before, the gear came out when
    the aircraft was loaded in the air.
- **Gross weight and centre of gravity:** its fuel computer waits for the ZFW of FlyByWire's FMS and shows "--" all flight long, so
  the display pages take ours (`a380x_wasm_display.inc`).
- **Height of the destination:** its cabin pressure descends the cabin to `A32NX_FM1_LANDING_ELEVATION`. Nobody wrote it until
  2026-12-24, so the cabin went to sea level: after a landing at Johannesburg (5,558 ft) it stood at 3,450 ft with 1.0 psi too much.
  `a380x_wasm_feed.inc` sends the height from our FMS, or "no value" without a destination (`test_part_wasm_feed.c`).
- **Outside pressure after a jump** (a saved flight, another place on the map): its cabin needs minutes to follow, so
  `systems.lua` (`air_outside`) gives the modules what a cabin has at that height and lets it fall to the real pressure
  within three minutes; put from the air onto the ground they get the last 500 feet of an approach
  (`tools/bench/scripts/cabin.txt`).
- **Status datarefs:** `a380x/wasm/running` (gauges running), `a380x/wasm/ms_per_frame`, `a380x/wasm/lvars`,
  `a380x/wasm/flight_controls` (1 while FBW flies).

## Checks before X-Plane

- **`a380x-wasm-tool flytest <package>`.** An A380 airborne at 250 kt with engines running and the `runway.FLT`
  state. FBW comes alive: green and yellow hydraulics at about 5,100 psi, DC ESS powered, PRIM 1 healthy.
  Half right stick gives `AILERON POSITION` +0.59 (with +0.06 rudder turn coordination), half aft stick gives
  `ELEVATOR POSITION` +0.64, and half right pedal gives `RUDDER POSITION` +0.33. The pitch trim sign: under aft
  stick the auto-trim moves the THS (`ELEVATOR TRIM POSITION`) from +0.38 to +1.50 deg, so + is nose up, as
  X-Plane's `elevator_trim`.
- **`xplane/test_plugin_host.c`.** Loads the real `A380XWasm.xpl` with the XPLM functions it imports, a dataref
  store (the same airborne state, an in-flight cockpit) and a stand-in for the C law. FBW takes over (C law off,
  override owned). The takeover: the ownership mask is the one of the plugin's `config.json`, X-Plane's 147 t fuel load
  stays (146.7 t after the burn), the throttle override is held and TOGA opens the throttle through FlyByWire's
  N1 loop, trim and brakes are written, the link answers (L:var get, a 2,400-L:var delta), no Lua errors.
  Half right stick gives an X-Plane roll order (yoke + artstab) of +0.65, half aft stick a pitch order of +0.89.
  The cockpit's switches: CKPT temperature and X BLEED arrive, ENG 1 FIRE takes generator 1 and its bleed air away
  and gives them back, the cabin descends with the V/S asked for in MAN, OUTR TK XFR moves fuel out of the outer tank.
  Fuel loaded later stays, at once and in the steps of a refuelling in real time.
  The toggle command hands back and takes over again, and disabling the plugin hands everything back. It passes
  on the plugin installed in Latest.
- **Pause:** nothing runs while X-Plane is paused.

## Measured (probe, FBW A380X Stable 2024.1.0, outside X-Plane)

| | |
|---|---|
| Gauges running after 300 frames | 6 of 6, no traps, no unknown MSFS functions called |
| L:vars registered | 2,284 |
| Time per frame | systems 0.55 ms, fbw 0.14 ms, fadec 0.02 ms, extras 0.006 ms, terronnd 0.006 ms |
| systems per frame | ~210 A:var reads, ~1,240 L:var writes, 10 SetDataOnSimObject, 4 events |
| Work list | 579 A:vars (indices counted; 164 distinct), 35 written, 225 named events |

## Not done yet

- **Not flown in X-Plane yet.** The flight test and the host test check signs and hand-over, not handling:
  X-Plane's A380 aerodynamics are not MSFS's, so the laws' gains meet a different aircraft. First flight: watch
  Log.txt (`flight controls:` lines) and keep `a380x/wasm/toggle_flight_controls` on a key. The plugin builds for macOS (universal) and Windows (x64) and exports
  `XPluginStart`, `XPluginEnable`, `XPluginDisable`, `XPluginStop` and `XPluginReceiveMessage`. It has never
  been loaded.
- **The takeover has not flown either.** Each system is checked offline (docs/WASM_TAKEOVER_PLAN.md). In
  X-Plane, Log.txt's `ownership a380x/wasm/owns` line names what FlyByWire runs; A380XAvionics logs the mask it
  sees. A system that misbehaves goes back to A380XAvionics by taking its name out of `config.json "owns"`.
- **FlyByWire's JavaScript** (displays aside): its FMS, FQMS fuel management and cabin systems don't run. The
  C FMS and the fuel stand-in take their place.
- **Numeric key events.** `trigger_key_event` ids (`gauges.h` KEY_*) aren't named. Only one, 67073, was seen
  (12 times in 300 frames).
- **Sounds.** The package's Wwise files are byte-identical to the ones the FBW sound pack was built from, so the
  engine, APU and click pack is current. The other FBW sound events (spoilers, detents, seat motors, fire
  buttons, ...) aren't ported.
