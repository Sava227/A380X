# The cockpit tablets: FlyByWire's A380X flyPad

Both cockpit tablets run the real flyPad of FlyByWire's A380X (flyPadOS 3), compiled from FlyByWire's source, on
X-Plane's aircraft. What FlyByWire's page gets from Microsoft Flight Simulator comes from our plugin instead, and what
this aircraft has in addition (announcements, doors and slides, sounds and more) has its own pages and buttons in the
same style.

How the page is built, changed and looked at without X-Plane: [native/avionics/xp-kit-flypad/README.md](../native/avionics/xp-kit-flypad/README.md).
This document says how the page and the plugin work together. The **ISCS floating window** is described at the end.

## 1. Architecture

```
 cockpit tablet glass (OBJ: ATTR_cockpit_device + ATTR_manip_device, 1440 x 1000 texels)
      |  touch: down / drag / up (device texels, bottom-left)        ^ texture
      v                                                              |
 a380x_efb.c  (EFB translation unit)                                 |
   a380x_efb_device.inc    cockpit devices, touch ring, page picture or native fallback drawing
   a380x_efb_web.inc       JSON frame per tablet, the actions of our own functions
   a380x_efb_flypad.inc/.h cabin, boarding, refuelling, services, tug, saved settings, web answers, fuel kept between flights
   a380x_efb_announce.inc  announcements and the purser
   a380x_efb_core.c        XPLM-free rules: doors and slides, entries, fuel tanks, JSON, action grammar
      |  a380x_efb_frame_json()        ^ a380x_efb_web_action()        ^ host.draw()/live()
      v                                |                               |
 a380x_avionics.c  -> a380x_xpkit_efb.inc  (publishes frames, drains the action rings)
      |  shared memory (a380x_xpkit_shared.h): efb[2] = JSON frame + action ring
      v                                ^
 A380XDisplayHost (macOS WebKit / Windows WebView2), views 7 and 8: xp-kit/efb.html?tablet=N
      |  __a380Efb.apply(frame) -> bridge -> FlyByWire's React page     postMessage("a380x-efb-action")
```

* **The aircraft is the plugin's.** Boarding, refuelling, doors, slides, tug, presets, failures, radios and settings
  live in the plugin. The page shows them and asks; the plugin checks every request again and says why it refuses
  (`fp.note`, shown as a message on the tablet that asked).
* **Two tablets, two pages.** Each tablet runs its own copy of the flyPad and has its own page, power state and charts.
  The aircraft, the saved settings, the checklist progress and the last SimBrief plan are shared.
* **The page starts black**, as FlyByWire's: a tap switches it on. The `power` command and the tablet's own Sleep and
  Power buttons work as in the flyPad.
* **Touch path.** X-Plane calls the device's touch callback. The plugin records each sample in order in a 32-event ring
  per tablet; the page replays new events as pointer, mouse and click events at that place (`src/bridge.ts`), including
  hover, focus, dragging and the flyPad's own keyboard. X-Plane 12.4 sends releases without a position: the gesture
  then ends where it last was.
* **No network, no files.** The page's content policy forbids every connection. SimBrief, weather, controllers and
  airport data are asked for through the plugin (`net`), which fetches them in a thread and hands them over in pieces
  (`blob`). Other requests of the page fail at once.
* **Cost.** A frame is built after every change and at least every 250 ms, and published only when its bytes differ. The
  helper takes a new picture only when the page changed. An idle tablet costs one picture every 3 s.
* **Fallback.** Without a living helper (missing, crashed, stale) the plugin draws its own simple flyPad
  (`a380x_efb_render.inc`). The helper is started again until it delivers pictures (DISPLAY_PERFORMANCE.md, "Helper recovery").

## 2. Files

| Area | Files |
| --- | --- |
| Page | `native/avionics/xp-kit-flypad/` (see its README): the bridge, patches to FlyByWire's pages, our pages, the built page in `dist/` |
| Plugin | `a380x_efb.c` with `a380x_efb_web.inc`, `a380x_efb_flypad.inc` / `.h`, `a380x_efb_announce.inc` / `.h`, `a380x_efb_device.inc`; rules in `a380x_efb_core.c/.h`; the pilot's charts `a380x_efb_charts.c/.h`; weight and balance `a380x_wb.c`; files in X-Plane's preferences `a380x_prefs_file.h` |
| Fallback renderer, ISCS window | `a380x_efb_render.inc`, `a380x_iscs.inc`, `a380x_efb_window.inc` |
| Transport | `a380x_xpkit_shared.h`, `a380x_xpkit_efb.inc`, `a380x_xpkit_adapter.inc`, helpers `a380x_xpkit_host.m` (macOS) and `a380x_xpkit_host_win.cpp` (Windows) |
| Packaging | `tools/package_xp_kit_cockpit.py` (`package_efb`: refuses a page that is older than its sources) |
| Geometry | `tools/efb_cockpit_devices.py` (applied by `tools/install_xp_kit_cockpit.py`) |
| Tests | `test_efb_core.c`, `test_efb_flypad.c`, `test_efb_adapter.c` (the plugin on a mock X-Plane), `test_efb_render.c`, `test_efb_announce.c`, `test_efb_charts.c`, `tools/efb_session.m` with `tools/efb_page_check.script` (the page in WebKit on the plugin's code, run by `build.py`), `tools/test_efb_page.py` (the packed page) |

## 3. The frame (plugin -> page)

One JSON object per tablet, built by `a380x_efb_frame_json()`, at most 98,304 bytes (normal: 12-30 KB, most of it saved
settings). A value that is not finite, or not known, is `null`. `src/vars.ts` turns the frame into FlyByWire's simulator
variables.

| Key | Content |
| --- | --- |
| `v`, `tablet`, `epoch`, `ack` | Format, tablet 0/1, start number of the plugin, highest action id processed |
| `power` | `want`: a counter and on/off; a new count asks this tablet to switch on or off (`power` command); `on`: this tablet's last known state, so that a page started again (after a crash of the display helper) comes back switched on |
| `touch` | `serial`, `events`: up to 32 `[seq, type, x, y]` (1 down, 0 move, 2 up; page pixels); `hover`: the mouse over the glass |
| `ac`, `weights` | Aircraft state (`phase`: the FWS flight phase 1-12), weights and limits in kg; `weights.cg.ths`: the stabiliser setting for take-off |
| `fuel` | 11 A380 tanks `[name, kg, capacity]`, `target`, `refuelling` |
| `doors` | `ratio[20]`, `want[20]` (where the door is going: X-Plane's door switch), `slides[16]` (1 = armed), counts `open`, `armed`, `emerOps` |
| `adirs`, `ground`, `radios`, `presets`, `sounds`, `gpwsVoice` | As their names say; units and orders in `a380x_efb_web.inc` |
| `failures`, `failure_hours` | `[id, state]` of every failure this X-Plane offers (0 healthy, 1 armed, 2 failed; `docs/FAILURES.md`); mean hours between random failures, 0 = off |
| `announce` | Announcement being played, the purser's line and answer |
| `ofp`, `settings` | State of the SimBrief request and the origin of the plan the plugin holds; brightness |
| `fp` | What only FlyByWire's page needs: clock, position, engines, switches, cabin (`pax`: 14 seat groups and 3 holds, on board and planned), CG (`wb`), vehicles (`svc`), tug (`push`), FMS values, messages (`note`), shared values (`lv`), saved settings (`store`), pieces of a web answer (`blob`), page commands (`nav`) |

## 4. Actions (page -> plugin)

`<id> <verb> [arg ...]`: the id has 1-9 digits, the verb is lower case, at most four arguments of 39 printable ASCII
characters, the whole line below 128 bytes. Anything else is refused and counted in `a380x/xp12/efb/actions_rejected`.

**FlyByWire's page** (`a380x_efb_flypad.inc`)

| Verb | Arguments | Effect |
| --- | --- | --- |
| `fp` | name, number | Writes one of the variables below |
| `seat`, `hold` | group or hold, seats as bits or kg | The planned cabin; ignored while boarding runs |
| `store` | pieces of `KEY=value` | A saved setting. Both tablets share them; they are kept in `Output/preferences/A380X-XP12_flypad.prf` |
| `lv` | `XP_...`, number | A value both tablets share and that is not saved (checklist progress) |
| `net`, `blob` | id, what / offset | Asks for a web answer (SimBrief plan, weather, controllers), an airport of the FMS or a chart file, then for its next piece |

**This aircraft's own functions** (`a380x_efb_web.inc`, `a380x_efb_announce.inc`)

| Verb | Arguments | Effect |
| --- | --- | --- |
| `doors` | open / close | All doors, on the ground only; they open only while the aircraft stands and no tug is attached (FlyByWire's rule), and a door with an armed slide stays closed. One door: `fp dooropen`, `fp doorclose` |
| `slide`, `slides` | door 0/1 / arm, disarm | Escape slides; arming needs a closed door |
| `emerops` | 0/1 | EMERGENCY OPS: doors with armed slides open, their slides deploy |
| `adirsalign` | | Quick Align of the IRs in NAV |
| `service` | gpu / chocks / rat | Ground power units, wheel chocks, the ram air turbine back into its bay (RAT.md) |
| `fail`, `fail_clear` | id 0/1 | Failure on or off; repair everything |
| `fail_arm`, `fail_random` | id mode value; hours | Arm a failure (no controls on the page yet); random failures, 0 = off |
| `radio` | swap1/2, guard, ident, stby1/2 freq, squawk code, mode | COM and transponder. The mode is kept in the values of the MFD's SURV page (`a380x/xp12/surv/…`), so MFD, RMP and tablets agree |
| `vol`, `gpws` | id 0-100 / restore; voice new/old | X-Plane's volumes, the GPWS voice |
| `thr` | THRUST_LEVERS.md | The throttle calibration (`a380x_throttle_cal.inc`; frame object `thr`) |
| `pa`, `pastop`, `purser` | id / order | Announcements |
| `simbrief` | fms | The plan on the tablet to the FMS |
| `map` | current / low / high | X-Plane's own map |

The names of `fp` (`fp_variable()`; numbers only):

| Names | Meaning |
| --- | --- |
| `fuel`, `refuel` | Planned fuel (kg), start 1 / stop 0 |
| `board`, `paxkg`, `bagkg` | Boarding start 1 / stop 0, weight of a passenger and of the baggage each has |
| `preset`, `expedite`, `lightload`, `lightsave`, `aligntime` | Aircraft state 1-5 (0 stops it), fast loading, light presets 1-8, IR alignment time 0 real, 1 instant, 2 fast |
| `svcjet`, `svcstairs`, `svcbags`, `svccater`, `svcfuel`, `svcgpu`, `svcasu`, `svcacu`, `svcwater`, `dooropen`, `doorclose` | Ground vehicles 1 call / 0 away; a door by its number in `doors.ratio` |
| `pushsys`, `pushstate`, `pushhdg`, `pushspd`, `parkbrk` | Pushback system, tug call (FlyByWire's `K:TOGGLE_PUSHBACK`), direction and speed 0-200 (100 = none), parking brake |
| `com1`, `com1s`, `simrate` | Frequencies in kHz; simulation rate 1 faster / 0 slower |
| `typing`, `screen`, `checklists`, `storerev` | What the page tells about itself: an input has the keyboard, the tablet shows its pages, the Checklists page is open, settings received |

## 5. Loading, refuelling and the ground

These follow FlyByWire's A380 ([guide](https://docs.flybywiresim.com/aircraft/a380x/feature-guides/loading-fuel-weight/)),
on X-Plane's aircraft:

* **Cabin:** FlyByWire's 14 seat groups (484 seats, one bit each) and 3 holds. Instant loads at once; Fast and Real need
  the aircraft standing with all engines off. Every 0.5 s or 5 s, one passenger boards through each open door that is
  used for boarding (M1L, M2L, M4L, M5L, U1L; one altogether when none is open) and 60 kg of cargo goes into the holds.
* **X-Plane's payload** is one number (`m_fixed`), so the aircraft weighs what the page shows, but X-Plane's own centre
  of gravity does not follow the seats. Our weight and balance (`a380x_wb.c`, FlyByWire's loadsheet) gives the CG to
  the page, the FMS and the take-off trim.
* **Fuel:** Real takes 48.6 kg/s, Fast five times that; both need the aircraft standing with the engines off. X-Plane has
  nine tanks, shown as the A380's eleven.
* **Fuel kept between flights:** what is on board when the aircraft stands with an engine off is saved per livery
  (`Output/preferences/A380X-XP12_fuel.prf`). The next cold start on the ground with that livery gets it back, unless the
  fuel was changed in X-Plane's own window in between. Settings > Realism switches it off.
* **Services:** our own vehicles (GROUND_EQUIPMENT.md); the jet bridges are the airport's two and our own to the upper deck (JET_BRIDGES.md). The plugin keeps every service's
  state (called, there, leaving), the vehicles are drawn from it, and the doors open when a vehicle has arrived.
* **Pushback:** FlyByWire's tug model: 15 ft/s at full speed, steering by the nose wheel up to 70 degrees. The tug moves the
  aircraft only while it is attached, on the ground, with the parking brake released; the page's line shows the path.

## 6. The pages

The toolbar has FlyByWire's pages in FlyByWire's order, then our three, then Settings. What this aircraft adds is marked **+**.

| Page | Content, and what differs from FlyByWire's A380X |
| --- | --- |
| **Dashboard** | Flight card with the SimBrief import, reminders. **+** "Load into FMS" sends the plan to the MFD (INIT then shows RECEIVED CPNY F-PLN), the ADIRS with their remaining time and Quick Align, a reminder when a door is open with the beacon on |
| **Dispatch** | OFP and Overview with this aircraft's livery, airline and limits. **+** "Load into FMS" |
| **Ground > Services** | The vehicles and doors as FlyByWire's; the buttons show what the plugin knows, so both tablets agree. **+** air starter, air conditioning, water & lavatory, wheel chocks, "All Doors & Slides" |
| **Ground > Fuel** | Tank capacities are those of the aircraft file. A block fuel above them is cut to the capacity, with a message |
| **Ground > Payload** | As FlyByWire's guide describes it, including seats by tapping the cabin and typed cargo. **+** "THS for take-off", a note when the load is above X-Plane's limit |
| **Ground > Turnaround +** | Departure, Arrival and Stop at one press, with the list of steps ([TURNAROUND.md](TURNAROUND.md)) |
| **Ground > Pushback** | FlyByWire's tug and map; the map is a grid, because X-Plane gives no airport picture. **+** "Before Pushback": doors, slides, chocks, beacon |
| **Performance** | Top of Descent and Temperature Correction are FlyByWire's. **+** Landing: FlyByWire has no A380 data, ours is an estimate and says so ([LANDING_PERF.md](LANDING_PERF.md)) |
| **Navigation & Charts** | Local Files shows the pilot's own charts from `Output/A380X charts` (PDF on macOS only, PNG, JPG; one level of folders), Pinned Charts. **From**, **To** and **Altn** look for the airport's code in the folder and file names: a folder `EGLL` holds the charts of Heathrow. LIDO, FAA and Navigraph charts need services of MSFS and are left out. **+** X-Plane's own map |
| **Air Traffic Control** | Controllers near the aircraft (VATSIM or IVAO) and COM 1. **+** COM 2, swap and 121.500 buttons, transponder code, mode and IDENT. Without a list the page says why |
| **Failures** | FlyByWire's page with the 233 failures of this aircraft in 21 ATA chapters (`docs/FAILURES.md`). **+** number active, "Random", "Repair All" |
| **Checklists** | FlyByWire's A380 lists. Both tablets share the progress; a new flight clears it. With Settings > Realism > Autofill Checklists the items tick from the aircraft's state |
| **Presets** | Aircraft states run through our electrical network (`a380x_elec_presets.c`); eight lighting presets. **+** Situations: the whole flight, saved and loaded ([SITUATIONS.md](SITUATIONS.md)) |
| **Doors & Slides +** | All 20 doors and 16 slides on the aircraft's outline, open or close all, arm or disarm all, EMERGENCY OPS (section 7) |
| **Announcements +** | The captain's and the purser's recordings, the call to the purser ([Announcements](#announcements)) |
| **Flight Report +** | The flight from stand to stand, the landing drawn to scale, and a logbook of the last 200 flights ([FLIGHT_REPORT.md](FLIGHT_REPORT.md)) |
| **Settings** | FlyByWire's pages without the rows of services that only MSFS has. **+** Audio: X-Plane's ten volumes and the GPWS voice. **+** Realism: Keep Fuel Between Flights. **+** Sim Options: Throttle Detents ([THRUST_LEVERS.md](THRUST_LEVERS.md)). **+** ATSU / AOC: the datalink service ([CPDLC.md](CPDLC.md)). **+** X-Plane Options: display rate, passenger cabin, frame rate test ([FRAME_RATE_TEST.md](FRAME_RATE_TEST.md)), textures, head shake, taxi camera, window glass. **+** About: [Aircraft Check](#aircraft-check) |
| **Quick Controls** | Align ADIRS is the aircraft's Quick Align and says why when it cannot; Finish Boarding, on-screen keyboard, Pause at T/D, simulation rate, brightness, Sleep, Power |

**Settings that act in other modules** (all read with `a380x_efb_setting()`):

| Setting | Effect |
| --- | --- |
| Thrust reduction, acceleration and engine-out acceleration height | Defaults of the next departures in the FMS |
| Weight unit | Tablets, MFD and ISCS window (kg or lb). The ECAM system display stays in kg and the airport map in metres |
| Automatic call-outs | Which heights the GPWS computer calls (`CONFIG_A380X_FWC_RADIO_AUTO_CALL_OUT_PINS`; here all by default) |
| Default barometer unit, ISIS metric altitude and baro unit | EFIS panels at the start of a flight (Auto: by the nearest airport), ISIS |
| DMC self test, ADIRS align time, boarding time | How long these take |
| Separate tiller, sync of EFIS and audio panels | Nose wheel steering by its own axis; both pilots' panels follow each other |
| T/D Pause | FlyByWire's `TodGuidance.ts`: pauses once per flight before the top of descent, and above the transition altitude when the autopilot leaves the flight plan before that |
| Automatic Step Climb | In cruise the FMS sets and starts each planned step 20 NM ahead (`fmsa_step_...` in `a380x_fms_adapter.inc`). Without it the MFD only says STEP AHEAD |
| Exterior, engine and wind volume | This aircraft's own sounds |

Left out because X-Plane or this aircraft has no counterpart: SimBridge, GSX, Telex, Navigraph account, error reports,
calculated ILS, flight data recorder, pilot seat, cabin lighting, ECL soft keys, the MSFS route import, OANS performance mode.

## 7. Doors and escape slides

* **Native state.** Slide state for the 16 passenger doors (`door_open_ratio` order: M1L M1R … M5R,
  U1L … U3R) lives in `slide_armed[16]`. It is published as `a380x/xp12/efb/slide_armed` (int[16])
  and `slides_armed_count`.
* **An armed door cannot be opened, by any path.** The plugin registers a "before" handler on
  `sim/flight_controls/door_toggle_1..16`. While a door's slide is armed and the door is closed, the
  handler vetoes the command (status: "Disarm the … slide before opening the door"). This covers the
  EFB, the ISCS window, the legacy ALL DOORS button and key bindings.
* **An open door cannot be armed.** Arming needs `door_open_ratio <= 0.01`, so a moving door counts
  as open. If a door is opened by a path that cannot be vetoed (a direct dataref write, another
  plugin), its slide is disarmed at the next flight loop, so the state never shows "open and armed".
* **EMERGENCY OPS** (`emerops 0|1`) lifts the veto: an armed door opens and its slide deploys. The flyPad asks before it
  is switched on.
* **The page Doors & Slides** (`xp-kit-flypad/src/pages/Doors.tsx`) sends `fp dooropen <i>` / `fp doorclose <i>`. They
  name the wanted state, so a second tap, or one on the other tablet, cannot turn the door round as `door <NAME>` (a
  toggle) would. `fp dooropen` disarms the slide of an armed door; the page therefore offers it only when the slide is
  disarmed or EMERGENCY OPS is on.
* **Cargo and cockpit doors have no slides.**
* **Arm all / Disarm all** exist on the page and as the commands `a380x/xp12/efb/slides_arm_all` /
  `slides_disarm_all`. Arm all leaves open doors disarmed and says how many.
* **Presets.**
  * Cold & dark and Turnaround disarm all slides.
  * Ready for pushback, taxi and take-off arm the slides of every closed door.
  * With the A380 network this happens when `a380x/xp12/elec/preset/done` changes while no preset
    is active. Without it, the legacy X-Plane command presets apply it directly.
* **SD DOOR page.**
  * FBW's DoorPage passes `LIGHT BEACON ON` to every door as a TODO proxy for "slide armed".
  * The SD frame now publishes `L:A380X_SLIDE_ARMED:<n>` per door.
  * The version 2 bundle edit makes each CabinDoor prefer that per-door value. When it is absent,
    the FBW proxy still applies. The door shows "S" only when the slide is armed and the door is
    not open, exactly as in FBW.
* **FWS.** The native FWS has no slide variables. FBW's A380 FWS defines no slide alert, so nothing
  is fed there. The door-open alerts (MAIN nL/R NOT CLOSED) keep using `door_open_ratio`.

## 8. Saved files, commands and datarefs

* **Saved files** (`Output/preferences`). Each is written to a temporary file first, so a full disk leaves the old one.

  | File | Content |
  | --- | --- |
  | `A380X-XP12_flypad.prf` | The flyPad's settings by FlyByWire's own names, one `KEY value` per line; both tablets share them. Other modules read them with `a380x_efb_setting()` |
  | `A380X-XP12_fuel.prf` | The fuel of the last flight, per livery |
  | `A380X-XP12_throttle.prf` | The throttle calibration (THRUST_LEVERS.md) |
  | `A380X-XP12_acars.prf` | The datalink service, its private code, the D-ATIS source ([CPDLC.md](CPDLC.md)) |
  | `A380X-XP12_efb.prf`, `A380X-XP12_simbrief.prf` | The GPWS voice, the SimBrief pilot ID |

* **Commands.** `a380x/xp12/efb/page/<dashboard|dispatch|ground|performance|navigation|atc|failures|checklists|presets|settings>`
  show that page on both tablets; `next_page` goes through them. `action_3` completes the next
  checklist item; the other `action_` commands are the buttons of the simple page and do nothing while
  FlyByWire's page is shown. `power` and `toggle` switch the tablets on and off; `captain/popup` and `first_officer/popup` open a tablet in
  a window of its own; `window_toggle`, `window_open` and `window_close` are the ISCS window. `slides_arm_all`,
  `slides_disarm_all` and `emergency_ops_toggle` work as their buttons.
* **Datarefs** (read-only): `slide_armed` (int[16]), `slides_armed_count`, `doors_open_count`, `emergency_ops`; for checks
  `devices_active`, `captain|first_officer/device_bound`, `captain|first_officer/web_live`, `actions_processed`,
  `actions_rejected`, `touch_events`, `native_available`. `a380x/xp12/pushback/nw_strg_disc` and `steer_deg` tell the
  other modules that the tug steers the nose wheel. The helper's state: `a380x/xp12/xpkit/captain_efb_active`,
  `first_officer_efb_active` and their `_presented_frames`.
* The cockpit-device contract (devices, commands, datarefs) is stored as `efb_devices` in the avionics provider
  manifest. `build.py` checks the plugin against `tools/efb_cockpit_devices.py` and `avionics_provider.EFB_COMMANDS`.

## 9. Geometry and installation

* **Devices.** `a380x.xp12.efb.captain` and `.first_officer`.
  * Each is 1440 x 1000 texels, twice the old 720 x 500 atlas region. The aspect is 1.44; the
    measured glass is 1.427.
  * Lighting channels 24 and 25 (14-23 are taken).
* **Quads.** They use the measured `EFB_SCREEN_SURFACES` corners, with UV (0,0) at the device's
  bottom-left, the same convention as the PFD/ND/MFD devices.
  * The visible quad goes in `a380x_mfd_screens.obj`, 3 mm in front of the glass (like the old
    atlas face).
  * The draw-disabled `ATTR_manip_device` (cursor `button`) touch quad goes in
    `a380x_cockpit_controls.obj`, 4 mm in front.
* **Retired.** The two cockpit-region atlas EFB faces and the 34 legacy atlas touch regions (10 tabs,
  6 actions and power per tablet). They are commented out with a `# A380X EFB DEVICE V1 RETIRED`
  prefix. No vertex, index or other draw moves; new geometry is appended. The edit is idempotent
  (`# A380X NATIVE EFB DEVICE QUADS V1`). It refuses an object that does not contain exactly two
  atlas faces and 34 legacy regions.
* **Install.** `tools/install_xp_kit_cockpit.py` applies the geometry together with the plugin, like
  the PFD/ND/SD/ISIS device quads. It verifies the EFB contract and the page hash, and writes the
  two objects all-or-nothing: if a later write fails, the first is restored. `--check-only` reports
  the objects that would change and their sha256 after the change.
* **Validator.** `tools/validate_aircraft.py` expects 0 atlas EFB faces when the provider declares
  `efb_devices` (2 without it), plus one touch quad and one visible quad per EFB device with the
  declared bus/channel.
* **Dry run.** `install_xp_kit_cockpit.py <build> --check-only --stage-dir <new dir>` writes the
  objects and provider manifest an installation would write, and prints their before/after
  sha256. `tools/validate_aircraft_overlay.py <aircraft> --stage-dir <dir> --file <rel>=<staged>`
  then validates the live tree with those files overlaid in-process, without copying the aircraft.

### Install order

1. Quit X-Plane.
2. Run `python3 tools/install_xp_kit_cockpit.py <build dir>`. This one step installs:
   * the macOS plugin and the `A380XDisplayHost` helper;
   * the xp-kit assets, including `efb.html`, its fonts and the SD bundle with the slides edit;
   * both cockpit objects, with the EFB geometry;
   * the provider manifest (`efb_devices`) and the build report.

   Backups go to `build/backups/xp-kit-cockpit-<timestamp>`.
3. Windows only: a Windows kit built with `--xpkit-windows` and packaged by
   `tools/package_windows_avionics.py` / `install_windows_avionics.py`. It carries the EFB devices
   and the WebView2 EFB views. Without it, Windows tablets have no device (see section 12).

## 10. Licences

The page is FlyByWire's work under the GNU General Public License 3, compiled from the revision named in the page's
README; its libraries are under MIT, ISC, BSD or the GPL, its fonts under the SIL Open Font License 1.1. The built page
carries the notices, [ATTRIBUTION.md](ATTRIBUTION.md) lists them. Whoever passes the page on must offer its source: the
folder `native/avionics/xp-kit-flypad` together with FlyByWire's revision.

## 11. Verification (offline)

| Check | Where |
| --- | --- |
| Rules, entries, fuel tanks, JSON writer (NaN is null, overflow, nesting), action grammar | `test_efb_core.c` |
| Seat groups, holds, boarding and refuelling steps, tug, saved settings, fuel of the last flight | `test_efb_flypad.c` |
| The whole tablet on a mock X-Plane: devices, touch, doors and slides, presets, loading, services, pushback, radios, failures, sounds, checklists, settings, web answers, frames with missing values, reload | `test_efb_adapter.c` |
| Announcements and purser; own charts; weight and balance; take-off figures | `test_efb_announce.c`, `test_efb_charts.c`, `test_toperf.c` |
| Fallback renderer and ISCS window | `test_efb_render.c` |
| The page in WebKit on the plugin's own code, driven by touches | `native/avionics/build.py` (`tools/efb_session.m` with `tools/efb_page_check.script`) |
| The packed page: its files, hashes and licences | `tools/test_efb_page.py` |
| Geometry and touch mapping | `tools/test_efb_cockpit_devices.py` |
| Shared memory (C and Python, every view's scaled size), Windows C/C++ layout | `tools/test_xp_kit_transport.py`, `tools/build_windows_display_host.py` |
| The real display helper shows the page and returns its actions | `test_xpkit_host.c` |

The C files are compiled by clang and, for Windows, by MinGW with all warnings as errors. The page has also been gone
through in Chromium, the engine of the Windows tablets, with a window that never has the keyboard focus, as there.

## 12. Not verified in the simulator

The new page has not run inside X-Plane yet. Check there:

1. **Load.** `Log.txt` shows no EFB device error; `a380x/xp12/efb/devices_active` and both `device_bound` are 1, and
   `a380x/xp12/xpkit/captain_efb_active` is 1 after the helper has started.
2. **Picture.** Both tablets are black until tapped, then show the flyPad upright and filling the glass. The brightness
   follows Settings > flyPad and the quick controls.
3. **Touch.** Taps land where the finger points; sliders and the cabin follow the mouse; a release outside the glass
   still ends a tap. A tap shows its effect after 100-250 ms.
4. **Typing.** A field on the tablet takes the computer's keys while it is open, X-Plane's shortcuts get them otherwise.
5. **Ground.** Our vehicles arrive when called (the whole list is in GROUND_EQUIPMENT.md); the tug moves the aircraft without fighting
   X-Plane's own ground model; boarding and refuelling change the aircraft's weight.
6. **Doors and slides.** Arm M1L, then try to open it from the tablet, the ISCS window and a key for
   `sim/flight_controls/door_toggle_1`: it stays closed. The SD DOOR page shows "S" on armed, closed doors.
7. **Fallback.** Kill `A380XDisplayHost`: both tablets switch to the plugin's own drawing within about 3 s, and the
   page returns after the helper has been started again.
8. **Windows.** The page, the plugin and the helper are built and checked here on a Mac; they have not run on a Windows
   PC with this page.

Limits: X-Plane reports no state for its own jet bridges, so without openSAM the tablet shows what was asked for (JET_BRIDGES.md).
Boarding does not move X-Plane's own centre of gravity. PDF charts are drawn on macOS only; on Windows, pictures
(PNG, JPG) are shown.

## 13. ISCS floating window

Open the window from the top-level **ISCS > Open / Close** menu, or bind `a380x/xp12/efb/window_toggle`.
It has eight tabs:

* Startup/Situations
* A/C + Sim Config
* Loading/Perfo
* Ground Services
* Fault Scenarios
* Sounds/Addons
* Joystick/Actions
* Settings/Accounts

It shares the native aircraft data and commands with the tablets, including the slide rule: its door
buttons and ALL 20 DOORS keep armed doors closed. CG position, deicing, ADIRU alignment,
random-fault scheduling, external account logins and a full take-off calculator lack a backing model
there and are labelled unavailable. Simulator-configuration switches hold session-local UI state, except
METRIC UNITS: it is the flyPad's weight unit (`CONFIG_USING_METRIC_UNIT`), both follow each other, and the
window shows its weights in KG or LB accordingly.

## Aircraft Check

Settings > About > Aircraft Check, and one version for everything. How a pilot uses it: [REPORTING.md](REPORTING.md).

* **Rows.** `a380x_check.h` (no X-Plane in it) says one sentence and one of three states for each of 13 parts of the aircraft; in
  doubt "Not known". A row without a sentence is left out: "Last Session" while the crash memory (`a380x_crash_parts.inc`, included
  before `a380x_check.inc`) knows nothing. `a380x_check.inc` collects the facts. A new row needs an entry in `CHKR_...` and in
  `chk_row_names`, a function that `chk_rows()` calls, and its fact in `ChkFacts` and `chk_collect()`; page and report show it by
  themselves.
* **Page.** `src/settings/Check.tsx`, texts in `patches/check.mjs`. Frame object `check`: `version`, `report` (0 none, 1 written,
  2 being written, -1 it cannot be written), `when`, `mixed` (files of different versions: the status bar turns red and leads to the
  page, as FlyByWire's does for damaged files), and only while that tablet's page is open `rows`. Actions `check open` (the page says
  so every two seconds) and `check report`.
* **Report.** `Output/A380X-XP12_report.txt`, also without a page: command `a380x/xp12/check/report`, "Write Fault Report" in
  X-Plane's Aircraft menu. Every line goes through `chk_put()`, which takes out folders, names, addresses, numbers and codes. A
  line that is too long loses its last word, too, and ends with "...": half a code would not be recognised. A setting is shown only
  when its name is in `chk_settings`: never put one there that holds a name, a code or free text.
* **Cost.** Page closed: two additions per frame, a few values once a second. Page open: one look a second, and up to 128 kB of
  `Log.txt` per frame until its end is reached.
* **Version.** Every build script gives the text of the file `VERSION` to its compiler (`tools/aircraft_version.py`). Each plugin says
  it in `Log.txt` (`A380X version: 0.2.0-beta.20261231 (A380XGround)`) and in its description, the display helper in `display-host.log`
  beside it. Where they differ, the first row names the part and the pilot is told once. So after a change of `VERSION` build **all
  seven plugins and both display helpers** again, also the two that seldom change: `native/doors/build.sh` and
  `native/aileron_datarefs/build.py` (`--without-lua` where the project's `tests/` and `FlyWithLua/` are not there). Prove it with
  `python3 tools/aircraft_version.py <aircraft folder>`; `tools/validate_aircraft.py` refuses an aircraft with different versions.
  `aircraft_version.py` also refuses one that holds a `display-host.log`: the helper writes it where the aircraft is flown, and it can
  name folders of that computer. Delete it before the aircraft is given away.
* **Tests.** `test_part_check.c`, `test_part_check_adapter.c`, `tools/test_aircraft_check.py`, `tools/efb_page_check.script`.

## Announcements

The flyPad page **Announcements** (megaphone). Everything plays on X-Plane's interior bus, one recording at a time: a new
one replaces the running one, a second tap or **Stop** ends it. The bar at the top of all three tabs shows what is heard
now and the time left. A recording that is not installed is shown disabled ("Not installed").
The public aircraft carries silent 10 ms files instead of the recordings: its buttons look normal but nothing is heard.

| Tab | Content |
|---|---|
| **Pilot** | Captain to the cabin in flight: cruising altitude, flight information, landing preparation, final approach; diversion, medical emergency. |
| **Purser** | The interphone with the purser (below), the purser's own cabin announcements (welcome, descent, safety demonstration), and the switch EMERGENCY OPS, the same as on Doors & Slides. |
| **Ground** | Captain to the cabin on the ground: welcome aboard, boarding complete, safety demonstration, cabin crew preparation, doors closing; after landing, thank you. |

### The purser

- **Call Purser** gets a random **"Yes?"** or **"All ears"**. The purser then stays on the line for 60 s after the last
  word; the page counts them down.
- **Orders:** only while the purser is on the line. The page shows the purser's words, also when the recording is missing.

  | Order | Purser's answer | Effect |
  |---|---|---|
  | **Yes** | "Affirmative" | Answers the question about the slides (below) |
  | **Cancel** | "Affirmative" | Takes the question back, nothing opens |
  | **Boarding Status** | "Captain, boarding is complete"; "Boarding is not complete yet" (text only) while somebody the Payload page plans is missing | – |
  | **Prepare the Cabin** | "Affirmative" | – |
  | **Arm Slides** | "Affirmative" | Arms the slides of all closed doors |
  | **Disarm Slides** | "Affirmative" | Disarms all slides |
  | **Evacuate** | see below | see below |
  | **Thank You** | "Good day" | Ends the call |

- **Evacuate:** on the ground only, after a confirmation on the page.
  - With **EMERGENCY OPS** on: "Affirmative". The doors with armed slides open and their slides deploy. Doors without an
    armed slide, the cargo doors and the cockpit door stay as they are; with no slide armed nothing opens, and the tablet
    says so.
  - With it off, the purser cannot open the emergency slides alone. The purser asks **"Are we going to use the
    emergency slides?"** and nothing opens. **Yes** then evacuates if EMERGENCY OPS has been selected meanwhile;
    otherwise **"Sir, I can't open the doors"**, and the question stays open. It ends with the call.

### Files

- Code: `native/avionics/a380x_efb_announce.h` (XPLM-free table and purser rules, `test_efb_announce.c`) and
  `a380x_efb_announce.inc` (playback, actions `pa <id>` / `pastop` / `purser <order>`, frame object `announce`).
- Frame object `announce`: `playing` (id of the recording, "" none), `remain` (s), `line` (the purser is on the line),
  `lineLeft` (s), `asked` (the question about the slides is open), `said` (the purser's last words), `emerOps`,
  `absent` (ids without a recording on this installation), `missing` (how many).
- Page: `xp-kit-flypad/src/pages/Announcements.tsx`, texts in `xp-kit-flypad/patches/pages.mjs`.
- Recordings: `tools/build_announcements.py` converts the owner's MP3s into
  `plugins/A380XAvionics/sounds/announcements/*.wav` (PCM16 mono 22.05 kHz, peak −1 dBFS, with `provenance.json`):
  - captain PAs: the "Edited" set, which has the PA chimes;
  - purser replies: `Interraction A380/Capt-purser`;
  - purser PAs: `Interraction A380/Purser`.
- What the recordings say (speech recognition on the Mac, 2026-12-18) decides which one is used for what:
  - **"05-DOORS CLOSING"** holds two announcements glued together: the cross-check of the doors, then the one at
    cruising altitude. `cut_from` / `cut_to` in the table of `a380x_efb_announce.h` leave the other one out, so both can
    be played on their own; the file itself stays whole.
  - **"21-AFTER LANDING"** is split into two files: "welcome to your destination, remain seated" and "thank you for
    choosing …".
  - **`falsealert.mp3`** says "Are we going to use the emergency slides?", **`doornotopened.mp3`** "Sir, I can't open
    the doors". CANCEL has no recording of its own and is answered with "Affirmative".
