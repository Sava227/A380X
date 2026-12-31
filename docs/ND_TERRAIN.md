# TERRAIN on ND

The two NDs show the A380 TAWS terrain display (EGPWS-style colours relative to the aircraft, peaks
mode when well above the terrain, the TERR box with the highest/lowest elevation) built from X-Plane's
own scenery with terrain probes, plus a **simulator aid**: the elevation of the terrain under the ND
pointer, and **TAWS look-ahead terrain alerts** (caution / warning, see "Terrain alerts"). Status: built and tested off-simulator (mock XPLM, the real display helper); **not yet run in
X-Plane** (see "Verify in X-Plane").

## Using it

- Press **TERR** on the EFIS control panel (the existing pushbutton, command
  `a380x/xp12/efis/{captain,first_officer}/terr_toggle`, lamp `a380x/xp12/efis/<side>/terr`). On the
  A380 TERR and WX select the ND's single surveillance overlay: TERR replaces WX and the other way
  round, pressing the selected one clears it (FlyByWire `A380FcuComputer` `pSurvFilter` NONE/WX/TERR).
  No cockpit object was changed; no new command was needed.
- Terrain is shown in ARC and in ROSE LS/VOR/NAV, not in PLAN and not at the ZOOM (OANS) range
  (FlyByWire `EfisTawsBridge`: `terrOnNd = mode != PLAN && overlay == TERR && !terrFailed && ndAvail`).
  It also needs the ND unit on, ADIRS position and heading valid, the SURV panel WXR/TAWS SYS 1 or 2 and
  TERR SYS not OFF. With WXR/TAWS SYS OFF or no terrain probe the FBW ND shows its own **TERR INOP**;
  TERR SYS OFF shows FBW's **NO TERR AND WX DATA AVAILABLE** (both in the vertical display area).
- The picture is refreshed like the A380 display (FlyByWire SimBridge "scan-line" mode): a new frame
  every 1.1 s, revealed from the bottom of the map upwards over 0.6 s. Between sweeps the image keeps
  the position and heading it was made for, so in a turn it trails the symbols by up to one sweep.
- **Pointer elevation (simulator aid, not an A380 indication):** move the mouse over an ND's terrain
  area; a grey box beside the cursor reads `SIM ELEV 11380 FT` (one direct probe at that point, 10 ft
  steps), `SIM ELEV 0 FT SEA`, or `SIM ELEV NO DATA` where X-Plane has no scenery loaded. Shown only while
  that ND shows terrain. It is drawn by the plugin over the ND, like the yellow cursor.

| Colour (FBW pattern)              | Normal mode (relative to the aircraft)                      | Peaks mode (aircraft > 500 ft, gear down 250 ft, above all terrain in view) |
|-----------------------------------|-------------------------------------------------------------|------------------------------------------|
| red, high density (50 %)          | more than 2000 ft above                                      | -                                        |
| yellow, high density              | 1000 to 2000 ft above                                        | -                                        |
| yellow, low density (10.7 %)      | 500 ft (gear down 250 ft) below to 1000 ft above            | -                                        |
| green, high density               | 500 (250) to 1000 ft below                                   | middle band: from min(95th percentile, 65 % of the range) |
| green, low density                | 1000 to 2000 ft below                                        | lower band: from min(85th percentile, half the highest)   |
| green, solid                      | -                                                            | highest band: top 5 % of the elevation range              |
| cyan, low density (22 %)          | sea (X-Plane water, below 50 ft)                            | same                                      |
| magenta, high density             | no data: X-Plane has no scenery loaded there (probe missed) | same                                      |
| black                             | more than 2000 ft below, or below the runway cut-off        | below the lower band                      |
| solid yellow / solid red          | the terrain that causes a TAWS caution / warning (see "Terrain alerts") | - |

Descending faster than 1000 ft/min lowers the reference altitude by half the vertical speed (30 s of
look-ahead). Terrain within 400 ft of the nearest airport's elevation is black (200 ft within 1 NM, ramped
from 4 NM on a glide flatter than 3 degrees). TERR box: highest elevation over the bottom of the lowest
band, in hundreds of feet; the highest is red when it is in the red band, otherwise yellow (normal mode)
or green (peaks); the lowest is yellow when the green bands are squeezed out, otherwise green. The box is
hidden while no terrain is in view.

Sources of these rules: Honeywell MK V/MK VII EGPWS Pilot's Guide 060-4241-000 Rev H (TAD colour table,
peaks display, sea level, magenta unknown terrain, runway cut-off, 30 s descent bias, pop-up option);
FlyByWire SimBridge (exact thresholds, percentiles, TERR box modes, A380 patterns and sweep); FlyByWire
A380X ND bundle (`TerrainMapThresholds`, `EgpwcBusPublisher`, `AesuBusPublisher`, clip paths).

![ARC 40 NM, 6000 ft, pointer readout](nd-terrain-previews/web-arc-40nm-pointer.png)

Previews in `docs/nd-terrain-previews/`: `web-*` are frames of the real `A380XDisplayHost` (WebKit, the
FBW ND page with this layer) fed with states made by the plugin's own code from a synthetic world
(mountains, a lake, sea to the west, no scenery north of 45.55 N); the pointer readout and the yellow
cursor in the two `*-pointer` images are the plugin's native overlay composited for review (in X-Plane
they are drawn by the plugin over the device). `native-*` are the native renderer's terrain layer, TERR
box and readout drawn by the production GL code into a software rasterizer.

## How it works

`native/avionics/a380x_terrain.h` (XPLM-free core), `a380x_terrain_adapter.inc` (X-Plane boundary),
`a380x_terrain_render.inc` (native drawing), `a380x_xpkit_terrain.inc` (web state),
`xp-kit-nd/terrain-layer.js` (web layer), `tools/patch_xp_kit_nd.py` (page patch).

1. **Elevation cache.** One latitude/longitude grid of 192 x 192 nodes per selected range (node spacing =
   range / 62.5 NM = 8 ND pixels: 0.16 NM at 10 NM, 0.64 NM at 40 NM, 10.24 NM at 640 NM); both NDs share
   a range's grid; at most three grids (184 KB each). The grid follows the aircraft by integer shifts
   (keeps every sample still inside) and is rebuilt after a jump of more than half its size or 3 degrees
   of latitude. Each node is one `XPLMProbeTerrainXYZ` at `XPLMWorldToLocal(lat, lon)`, converted back with
   `XPLMLocalToWorld` to feet MSL; for spacings above 0.7 NM four probes at +-1/4 spacing, keeping the
   highest. `is_wet` below 50 ft is sea; a wet surface higher up (a lake) is terrain at that height. A
   probe that misses is "no data" and is tried again after 15 s (scenery loads as you fly).
2. **Probe scheduling.** Nearest first from the aircraft, the half-plane ahead first (pass 0), then the
   rest (pass 1), within 70 nodes; restarts just inside the reached frontier when the aircraft moves a
   node, from the centre after a heading change of more than 30 degrees, and every 10 s once finished.
3. **Frame budget.** `terrain_update` runs once per flight loop: the two displays (at most 2048 raster
   cells each) and the pointer probe first, then probing with what is left of 0.5 ms (at most 0.4 ms, 512
   nodes). The clock is read before every node, so a frame overruns by at most one node (1 or 4 probes).
4. **Raster and sweep.** Per ND an 8 x 8 px cell raster of the FBW A380 terrain image (ARC 95 x 63 cells
   from (6, 128), aircraft at (384, 626), 498 px = range; ROSE 85 x 32 cells from (45, 128), aircraft at
   (384, 384), 250 px = range / 2; FBW `arc-mode-wx-terr-clip` / `rose-mode-wx-terr-clip`). A cell takes the
   highest of the four surrounding nodes (FBW takes the highest of an 8 x 8 pixel patch); a missing node
   makes it "no data". Positions use exact great-circle points every 4 cells, interpolated between. The
   histogram (100 ft bins from -500 ft), bands, classes and TERR box follow FBW SimBridge.
5. **Web NDs (macOS WebKit, Windows WebView2 host).** The state JSON gains
   `"terrain":{"sys","terrOff","failed","overlay":[c,f],"nd":[{on,rev,mode,range,x0,y0,cols,rows,min,minMode,max,maxMode,peaks,overflow,cells}]}`,
   `cells` a run-length string (class letter + count). The shared-memory protocol (v9) is unchanged.
   `terrain-layer.js` (after `native-bridge.js`) draws it on a canvas inserted as the first child of the ND
   map container (under every FBW SVG/canvas symbol) at the capture scale, clipped by FBW's paths, with
   FBW's dot tiles anchored at the image origin; it sets the bundle's `L:A32NX_EGPWC_ND_<L|R>_TERRAIN_*`,
   `L:A32NX_WXR_TAWS_SYS_SELECTED`, `L:A32NX_GPWS_TERR_OFF`, `L:A32NX_TERR_<n>_FAILED`,
   `L:A380X_EFIS_<L|R>_ACTIVE_OVERLAY` (and `L:A32NX_WXR_<n>_FAILED` = 1: there is no weather radar, so a
   selected WX shows FBW's WXR INOP), and makes the helper capture when the raster revision changes.
   `package_nd` inlines the layer in a full ND build; for the reused verified page
   (`--xpkit-assets`) `reuse_verified_assets` inserts it with `tools/patch_xp_kit_nd.py` (known page hash,
   exact anchor, idempotent, refreshes an older layer) and records `nd_terrain_patch` and the new
   `nd.html` hash in the display manifest. The tool inserts an ordered list of layers (`LAYERS`): this one,
   then the FMGC pseudo-waypoint layer `fmgc-pwp-layer.js` (AUTOPILOT_DEVELOPMENT.md) and the others; `fpln-layer.js`
   ("Flight plan and options" below) must stay the last one. The record lists each layer's hash.
6. **Native NDs** (no web renderer: Windows without the WebView2 host, or a build without xp-kit): the
   same raster as one RGBA texture per ND (only changed rows re-uploaded), one quad under the map layers of
   `draw_nd` / `draw_nd_fbw`; the FBW TERR box on the 768 x 1024 layout, `TERR <max>/<min>` in the 180 x 234
   layout's status line.
7. **Pointer readout** (`nd_data.terrain_pointer`): the cursor position over the ND device
   (`XPLMIsCursorOverAvionics`) -> the terrain point for the live position and heading -> one probe when
   it moved (at most every 0.15 s; refreshed every 0.5 s) -> drawn after the cursor on the xp-kit ND
   device and on the native ND device. Pointer moves only redraw the device, never capture the web page.

Diagnostics (read-only datarefs): `a380x/xp12/terrain/probe_us` (average time per probe in the budgeted
loop), `frame_us`, `frame_us_max` (last 5 s), `probes_per_frame`, `probes_total`, `hits_total`,
`misses_total`, `captain_active`, `first_officer_active`, `captain_coverage`, `first_officer_coverage`
(cells in view with data), `captain_pointer_elevation_ft`, `first_officer_pointer_elevation_ft` (-9999
when none), `cache_kb`; TAWS: `taws_caution`, `taws_warning`, `taws_phase` (0 en route, 1 terminal,
2 approach, 3 departure), `taws_inhibit` (0 active, 1 off/no data, 2 ground, 3 low, 4 slow),
`taws_min_clearance_ft` (lowest predicted clearance over the terrain in the caution ribbon, 99999 when
inactive), `taws_time_to_conflict_s` (-1 none), `taws_required_clearance_ft`, `taws_lookahead_nm`,
`taws_eval_us`.

## Terrain alerts (TAWS look-ahead)

Forward-looking terrain alerting in the manner of the EGPWS "Terrain Look Ahead Alerting" (Honeywell MK
V/MK VII Pilot's Guide 060-4241-000 Rev H) with the required terrain clearances of EASA CS ACNS.E.TAWS.015
/ FAA TSO-C151. It is a model of the published behaviour, not Honeywell's algorithm. Core:
`native/avionics/a380x_taws.h` (XPLM-free, `test_taws.c`); adapter: `a380x_terrain_adapter.inc`.

- **Terrain data**: a dedicated 10 NM level of the elevation cache (0.16 NM nodes, probed out to about
  11 NM, ahead first), kept whenever TAWS is available and the position valid, whether or not an ND shows
  terrain (an ND at 10 NM shares it). It is first in the probing round robin within the same 0.4 ms
  budget. Water counts as sea level; no data never alerts.
- **Predicted path** (5 evaluations per second): from the position along the true track at the ground
  speed, turning at the current track rate (at most 90 degrees), and climbing or descending at the
  current inertial vertical speed (a climb counts at 80 %); X-Plane's geometric altitude (the EGPWS uses
  GPS altitude, so QNH errors do not matter). Two ribbons along it, 1/4 NM wide at the aircraft and
  splayed 3 degrees each side (plus up to 7 degrees more when turning).
- **Caution** when terrain in the ribbon is higher than the predicted altitude minus the required
  clearance within 60 s of flight (at most 8 NM); **warning** within 30 s. Required clearance: en route
  700 ft level / 500 ft climbing or descending (> 500 fpm), terminal (within 15 NM of the nearest
  airport) 350 / 300, approach (within 5 NM) 150 / 100, linear in between; departure (3 min after
  lift-off) 100 ft.
- **Near the runway**: terrain within 2.5 NM of the nearest airport and less than 150 ft above its
  elevation is the runway environment and never alerts; in the approach phase, descending towards the
  airport (its reference point ahead of the aircraft), the look-ahead ends 0.5 NM past that point, so
  the path continued below the runway never alerts on terrain beyond it; once the airport is behind
  (overflight, go-around) the full look-ahead applies again. Airport = nearest of the ND navaid cache,
  elevation probed.
- **Hysteresis**: an alert starts after conflicts in two consecutive evaluations (0.4 s) and ends 2 s
  after the last conflict.
- **Inhibits**: WXR/TAWS SYS OFF, TERR SYS OFF, no terrain probe or no valid position; on the ground;
  below 30 ft radio altitude; below 50 kt ground speed; on departure below 400 ft above the airport.
  GPWS SYS OFF inhibits the basic GPWS modes (1 to 5) only, as on the A380 (FCOM: TERR SYS OFF inhibits the
  terrain functions, GPWS SYS OFF the basic modes); WXR/TAWS SYS OFF inhibits both.
- **Outputs**: both NDs paint the terrain that caused the alert (each conflict point's cell and the
  eight around it) **solid yellow** (caution) or **solid red** (warning), within the normal sweep; the
  start of an alert selects TERR on both EFIS CPs (pop-up, replacing WX) if it was not selected; the PFD
  shows **PULL UP** (red, warning, also GPWS modes 1/2) or **TERRAIN** (amber, caution) at the FBW
  warning position (FBW PFD: `L:A32NX_EGPWS_ALERT_1_DISCRETE_WORD_1` bits 12/13, published for index 1
  and 2; native PFD the same texts, below STALL). The same word carries the amber texts of GPWS modes 1
  and 3 to 5 in bits 11 and 14 to 18, never together with these two (`docs/COCKPIT_AURALS.md`, "Amber
  GPWS alerts"); aurals: the PULL UP loop for the warning and an
  optional "TERRAIN AHEAD" sample for the caution (`docs/COCKPIT_AURALS.md`). There is no ECAM message
  for TAWS alerts on the A380, so none was added.
- **Blinking PFD warnings in the display helper**: FBW's PFD blinks these texts with a CSS animation
  (`Blink9Seconds`, 1 Hz for 9 s, starting transparent). The offscreen helper suspends the page's
  animation timeline, so they would never become visible (measured with the real helper: no PULL UP at
  all). `native/avionics/xp-kit/animation-clock.js` advances suspended CSS animations on the helper's
  native frame clock; `tools/patch_xp_kit_pfd.py` inserts it after the bridge of the verified installed
  `pfd.html` (anchored, idempotent, hash-checked, like the ND terrain patch) and a full PFD package
  inlines it. With it the real helper shows PULL UP blinking 1 Hz for 9 s, then steady, as FBW does. It
  also makes the PFD's other FBW blinking texts work; nothing else of the page changes.

Behaviour checked off-simulator (`test_taws`, synthetic terrain, 50 Hz flight, 5 Hz evaluation):

| Case | Result |
|---|---|
| Level 5000 ft at 250 kt towards a 6000 ft ridge | caution 59.6 s, warning 29.6 s before it |
| Same at 480 kt (8 NM look-ahead cap) | caution 59.8 s, warning 29.8 s |
| 1500 ft above the ridge / 500 ft above | none / caution and warning (clearance < 700 ft) |
| Climbing 1500 fpm towards it / level at the same height | none / alert |
| Descending 2500 fpm towards a plateau | caution after 25.6 s, warning after 55.6 s of flight |
| Valley, straight / turning 3 deg/s into its wall | none (min clearance 1500 ft) / caution after 0.4 s |
| 3-degree approach to 50 ft, a 600 ft hill 1 NM beside final | none (min clearance 474 ft) |
| Same approach 1100 ft low | caution, then warning |
| Same approach, a 600 ft hill 0.5 NM past the far runway end | none |
| Descending overflight of the airport towards a ridge 4 NM beyond | caution 64.8 s before the ridge |
| Departure climbing 2000 fpm towards 2500 ft hills | none |
| Ground, TAWS off, RA < 30 ft, < 50 kt, missing data, sea | none |
| Cost at 500 kt | 624 terrain samples, about 10 us per evaluation (5 per second) |

Through the adapter (`test_terrain_adapter`, the synthetic mountain world, 300 kt): no alert 2300 ft
above an 11,700 ft summit; caution at 9500 ft (conflict 36.5 s ahead) with 45 solid yellow cells on
each ND (ARC 20 NM) and TERR popped up on both (WX deselected); warning at 8000 ft (23 s ahead), 24 red
+ 40 yellow cells; alerts end 2 s after climbing away; all inhibits; PFD words 2048 / 4096. The JS layer
check draws the warning state's classes 9/10 solid and decodes the EGPWS word through the real bridge.

Known limits: the predicted path keeps the current vertical speed, so a descent towards a level-off
just above high terrain can give a caution before the level-off (a real EGPWS behaves similarly; it does
not know the selected altitude either). The terrain is the X-Plane mesh, without obstacles. The runway
logic uses the nearest airport reference point and its probed elevation, not runway thresholds.

## Measured (off-simulator)

All in `native/avionics/build.py` (results in `build-report.json` `nd_terrain`):

- Budget, simulated probe cost 1 / 5 / 20 / 100 us: 400 / 80 / 20 / 4 probes per frame, frame 400 us;
  real-time busy-waiting 5 us probe: worst probing frame 404 us; scheduler + cache store 0.1-0.2 us per node.
- Whole adapter (`test_terrain_adapter`, 5 us probes, 50 Hz, ARC 40 NM): forward area fully covered
  within 5 s (15,373 probes), worst `terrain_update` 483-505 us including the display builds.
- Raster: a whole ARC frame (lattice, 5985 cells, classes, box) 170-315 us when done at once; built over
  three frames of 2048 cells.
- Web state: about 1.4 KB per ND for the synthetic ARC 40 NM scene (run-length string 0.5-1.2 KB).
- Real helper, worst case (raster replaced at 25 Hz during 0.6 s of every 1.1 s, heading turning
  6 deg/s): ND capture 15.8 -> 16.2-16.7 ms, ND capture rate about 5 % lower (40.2 -> 38.3 and 37.9 ->
  36.0 fps), apply time unchanged; PFDs unchanged. Repeated runs without terrain differ by 2-3 fps.
- `tools/validate_aircraft.py` passes with this build overlaid (provider manifest updated as an install
  would; same two warnings as the unmodified aircraft).

## Verify in X-Plane

Only the simulator can show: the real cost of `XPLMProbeTerrainXYZ` (watch `probe_us`, `frame_us_max`);
how far X-Plane 12 has scenery loaded (beyond it the display is magenta, so at 160-640 NM a large part
of the ND can be magenta, where a real EGPWS would draw its database) - and whether probes there really
miss rather than hit a flat placeholder surface; whether the probed mesh, `is_wet` and the airport
elevations behave as assumed; the cockpit TERR key/lamp; the readout's legibility in the
3D cockpit; the Windows plugin at runtime (it is only cross-compiled and unit-tested here).

TAWS alerts, to check in flight: fly level at 2000-3000 ft above ground towards rising terrain (for
example out of a valley towards a ridge) and watch `a380x/xp12/terrain/taws_time_to_conflict_s`,
`taws_min_clearance_ft`, `taws_caution` / `taws_warning`: the caution about 60 s and the warning about
30 s before the terrain, the solid areas and the TERR pop-up on both NDs, PULL UP / TERRAIN on the PFDs
and the PULL UP loop; that normal approaches and departures at mountain airports (e.g. Innsbruck LOWI,
Queenstown NZQN) give no nuisance alerts; the probe cost with the extra level (`probe_us`,
`frame_us_max`); the alert inhibits with TERR SYS OFF.

## Not done / differences

- TAWS alerting is the look-ahead model above; not modelled: the terrain clearance floor and premature
  descent alert, obstacles, the "TERRAIN TERRAIN" / "OBSTACLE" voice variants and the
  TERR STBY / TERR FAULT logic. No "TERRAIN AHEAD" recording is supplied (optional sample).
- Data are X-Plane's scenery mesh, not a terrain database: no obstacles; at 80 NM and above each node is
  the highest of four point probes, so narrow peaks between them can be missed (a database cell keeps its
  maximum).
- The runway cut-off uses the nearest airport of the ND's navaid cache and its probed elevation
  (Honeywell: nearest runway). FlyByWire applies it to the destination only and in absolute feet.
- The box is hidden when no land is in view (FlyByWire would show values derived from an empty
  histogram).
- The vertical display shows X-Plane's scenery mesh as probed at 96 columns, not a database ("Vertical display" below);
  the native FBW-layout ND keeps its own VD profile.
- ROSE shows terrain ahead of the aircraft only, as FlyByWire's A380 clip path does.

## Provenance

Ported (GPL-3.0) from FlyByWire SimBridge `flybywiresim/simbridge@f5932323e2f21dd44a5fcfa3e3aab0cdb35b2f36`,
`apps/server/src/terrain/processing/{gpu/rendering/navigationdisplay.ts, navigationdisplayrenderer.ts,
gpu/patterns/scanlinemode.ts, generic/constants.ts}` (the A380 dot pattern map is reproduced as the three
periodic tiles it consists of, checked pixel for pixel). Behaviour references from
`flybywiresim/aircraft@2b2612f9e374bd5c280bbd57369da05f19b2f195`: `fbw-common/.../ND/TerrainMapThresholds.tsx`,
`fbw-a380x/src/wasm/fbw_a380/src/model/A380FcuComputer.cpp`, `fbw-a380x/src/systems/systems-host/Misc/EfisTawsBridge.ts`,
`fbw-common/src/wasm/terronnd`. Colour meanings: Honeywell 060-4241-000 Rev H. No Honeywell, Airbus or
FlyByWire terrain data is included.

## Flight plan and options (2026-12-20)

What the web ND draws of the flight plan comes from the plugin's `state.nav` (`a380x_xpkit_nd_data.inc`) and is turned into
FlyByWire's bus topics by `xp-kit-nd/fpln-layer.js`, the last layer of the page. It does the work of `EfisVectors.ts`,
`EfisSymbols.ts` and `FlightManagementComputer.ts updateVerticalPath()`, and replaces the `symbols`, `vectorsActive` and
`vectorsDashed` messages of `native-bridge.js` and the earlier layers. Plugin and page belong together: an older page on this
plugin shows no option symbols, and this page on an older plugin (no `state.nav.fm`) has the old map and no path on the VD.

- **Path:** the ACTIVE plan from the FROM waypoint on, solid green while NAV or LOC flies it, dashed in HDG / TRACK; RF and
  AF legs as arcs, holds as racetracks; the missed approach cyan, and only once the F-PLN page reaches it.
- **Temporary plan** (`state.nav.tmpy`): dashed yellow. A DIR TO that is not inserted yet starts at the aircraft. After
  the insertion it is the plan: T-P to the waypoint, solid green.
- **Symbols:** waypoints (the TO waypoint white), constraint circles (magenta met, amber missed, white in selected vertical
  modes), both runways, pseudo waypoints.
- **Option keys:** `controls[side].option` is FlyByWire's set of bits: CSTR 1, VORD 2, WPT 4, NDB 8, ARPT 16. WPT, VORD and
  NDB are one selection. `state.nav.opt[side]` has the nearest facilities of the FMS navigation database around the map
  (`a380x_nav_scan_*`, a search in slices of 40,000 records): up to 200 waypoints or 100 others, of which the page shows
  106, as FlyByWire. CSTR adds the altitude and speed constraints to the waypoints, FL above the transition altitude / level.
- **Checks:** `test_xpkit_nd_data.c` (the state on a real plan, a DIR TO and HDG) and `tools/fpln_layer_check.js` (the
  layers on the states that test wrote, with JavaScriptCore).

## Vertical display (2026-11-29, waypoints 2026-12-20)

The VD under the ND (ARC and ROSE NAV, not at the ZOOM range; FBW's own VerticalDisplay) shows:
- **Vertical path:** the managed path from the aircraft (`state.nav.vdProfile` -> `a32nx_fms_vertical_target_profile`) and,
  while climbing or descending, the path in the present mode to the FCU altitude (`state.nav.vdActual` ->
  `a32nx_fms_vertical_actual_profile`). FBW draws the second one solid and the first one dashed, also in CLB and DES. (An
  earlier note of this project quotes FCOM DSC-31-20-40-20 otherwise: the whole FMS trajectory solid in a managed vertical
  mode. For that, `tactical_path` returns without points in CLB and DES.) Both come from
  `a380x_fmgc_predictions`: the climb model of the T/C, level below AT and AT OR BELOW climb constraints, the FMGC descent
  profile from the T/D.
- **Waypoints** (`state.nav.pred` -> `vdSymbols_L/R`): those ahead on the active plan at their predicted altitude, with their
  altitude constraints, the destination runway, DECEL and the speed changes. `pred` is null for one frame after a change of
  the plan: the page keeps the previous picture.
- **Target altitude:** the FCU altitude (cyan), or the constraint that limits CLB / DES (magenta). The plugin sends
  `L:A32NX_FMA_VERTICAL_MODE` and `L:A32NX_FG_ALTITUDE_CONSTRAINT` (`xpkit_nd_fma_numbers`) after the values of fbw.wasm,
  whose own autopilot does not fly.
- **Terrain:** `a380x_xpkit_vd.inc` probes the scenery in 96 columns out to the VD range (ARC: the ND range, 10-160 NM;
  ROSE: half of it), along the flight plan while NAV or LOC flies it, else along the track, each column the highest of three
  points across +-range/80 (0.25-1 NM). 4 columns per publication and side: a new profile about three times a second, and
  only complete ones are sent. `xp-kit-nd/vd-layer.js` paints them behind FBW's VD canvas in the VD's own vertical range
  (`L:A32NX_VD_n_RANGE_LOWER/UPPER`): brown terrain, the sea cyan from 0 ft down, no data left open.

## Weather radar (2026-11-29)

**WX** on the EFIS CP (it replaces TERR, as on the A380) shows X-Plane 12's own weather on the ND:
- **Sampling** (`a380x_wxr.inc`): `XPLMGetWeatherAtLocation` is called at the aircraft altitude over the ND map in
  24 px cells. It runs as a sweep, at most 16 calls and 0.25 ms per frame (the call is not meant for heavy per-frame
  use), so a new picture comes every few seconds. The picture keeps the position it was made for.
- **Colours:** by precipitation rate, green / amber / red; inside a cumulonimbus layer, one step stronger; magenta
  where it is wet and turbulent.
- **Drawing:** `xp-kit-nd/wx-layer.js` draws solid cells under the map symbols, clipped like the TERRAIN image. It
  clears the bundle's WXR INOP while the radar works.

This is not a model of the A380 radar: there is no beam, tilt, gain, attenuation, predictive windshear or vertical
weather in the VD.

Neither the VD nor the radar has been checked in X-Plane yet. Both come from code paths tested off-simulator: the
plugin compiles, and the page layers pass the ND page patch tests.

## Traffic (2026-12-24)

Both NDs show the aircraft around us as FlyByWire's A380 does. X-Plane keeps one list for all of them (its own AI, online
networks and traffic add-ons, 63 at most), and X-Plane's own TCAS finds the advisories: nothing is computed twice. The rules
are in `a380x_tcas.h` (no X-Plane calls), `a380x_tcas.inc` reads X-Plane and publishes `state.nav.tcas`, and
`xp-kit-nd/traffic-layer.js` hands the list to FlyByWire's map.

![ARC 20 NM: two other aircraft, a proximate one, a TA and an RA](nd-terrain-previews/web-arc-20nm-traffic.png)

- **Symbols:** white outline = another aircraft; filled white = within 6 NM and 1200 ft; amber circle = traffic advisory (TA);
  red square = resolution advisory (RA). With it the height difference in hundreds of feet, above the symbol when it is
  higher and below it when it is lower, and an arrow from 500 ft/min of climb or descent on. A TA or RA beyond the edge of the
  map stays at the edge.
- **Switching on:** MFD SURV: XPDR AUTO, ALT RPTG ON, TCAS TA/RA. After a cold and dark start it is STBY. **TRAF** on the EFIS
  panel shows and hides the aircraft on that side. TAs and RAs are always shown, and the start of one selects TRAF on both
  sides (FlyByWire A380FcuComputer `traf_auto_activate`), not in a replay.
- **Where:** ARC and all three ROSE modes, 10 to 640 NM; not in PLAN and not in the airport view (ZOOM), as FlyByWire's.
  FlyByWire's page hides its map in ROSE LS and ROSE VOR, and the traffic with it; there the layer draws the same symbols.
- **Which:** at most 8, as FlyByWire: the most dangerous first, then the nearest. Within 60 NM ahead, 30 NM to the sides and
  20 NM behind; 2700 ft above and below, with ABV up to 9900 ft above, with BLW down to 9900 ft below. Left out: aircraft on
  the ground or slower than 30 kt, those lower than 360 ft above the ground while we are below 1750 ft, and those without
  an altitude.
- **Add-ons** that only move their aircraft: speed and vertical speed then come from two positions, one second apart. After a
  jump (new flight, replay) such an aircraft is back with the second reading.
- **Line at the lower edge:** TCAS STBY (white), TA ONLY (white: selected, below 1000 ft radio altitude, or during a PULL UP),
  TCAS (amber: no power, the transponder failed, no heading or altitude on the side selected with XPDR/TCAS SYS, no radio
  altitude).
- **PFD:** the red and green zones of the vertical speed scale during an RA, from X-Plane's `tcas_vs_bands`. FlyByWire's page
  makes them visible only for a corrective RA, so `L:A32NX_TCAS_RA_CORRECTIVE` is 1 during every RA; equal ends draw nothing.
  It has one red zone: of X-Plane's two, the one next to the needle is sent. An amber TCAS beside the scale says that it failed.
- **ECAM:** the memo TCAS STBY says the same as the ND, and the altitude alert is silent during an RA. The caution for a failed
  TCAS follows the transponder only.
- **Cost:** two values a frame, and nine short lists once a second. Nothing is drawn while there is no traffic.
- **Checks:** `test_part_tcas.c` (rules), `test_xpkit_nd_data.c` (60 aircraft, STBY, failures, pause, add-ons, a jump) and
  `tools/traffic_layer_check.js` (every mode and range on both sides, run by `tools/test_patch_xp_kit_nd.py`).

![PFD during an RA: descend, 1500 to 2000 ft/min](nd-terrain-previews/web-pfd-ra.png)

Not done: the spoken advisories, and the autopilot's TCAS mode (the pilot flies an RA by hand, with the zones on the PFD).
Not checked in X-Plane yet: the bands of its RAs, and how often it updates the aircraft of each add-on.

## Messages (2026-12-24)

`a380x_nd_lines.inc` finds them, `xp-kit-nd/messages-layer.js` gives them to FlyByWire's page.

- **Title** (green, top centre): the SID while a leg of the departure is flown; from the descent on, and in cruise within
  250 NM of the destination, the approach (`ILS25L`, `RNAV25R-Y(RNP)`). As FlyByWire's GuidanceController
  `updateEfisApproachMessage`.
- **FMS message** (lower edge): NAV PRIMARY (white) until it is cleared on the MFD, NAV PRIMARY LOST (amber) as long as it is
  lost.
- **RNP:** with 0.3 NM or less (an RNAV approach, the procedure's own value or the pilot's on MFD POSITION) the cross-track
  error beside the aircraft symbol is given in hundredths of a mile, as FlyByWire's. Other approaches have 0.5 and tenths.
- **RWY AHEAD:** taxiing at 1 to 40 kt, 7 s before the nose reaches a runway: RWY AHEAD on the PFDs, and in the airport view
  the runway in a yellow box with a flashing outline. Not for the runway the aircraft is on. The rule is FlyByWire's
  (`a380x_rwy_ahead.h`), with three differences: a runway that the aircraft is just leaving does not count (on a rapid exit it
  would show for up to 10 s); where runways meet, the one that comes first is named; and each is shown for 30 s at most, then not
  again before the way ahead was clear or another one came first (FlyByWire's begins anew after 30 s). The runways are those
  of the airport that the brake to vacate has loaded: on the ground the nearest within 40 km, in the air the destination. While
  a runway of another airport is selected on the airport map there is no RWY AHEAD here.
- **SET HOLD SPD** on the PFDs: a selected speed more than 5 kt off the holding speed, from the deceleration before the hold on.
- In the **airport view** the map covers FlyByWire's page, so `oans-xwb-layer.js` draws the TCAS and FMS lines itself. While it
  confirms an action of the pilot in the lower line (4 s), the FMS message waits.
- **Checks:** `test_part_rwy_ahead.c`, `test_xpkit_nd_data.c`, `tools/messages_layer_check.js`, `test_oans_cover.mjs`.

![Airport view: RWY AHEAD, TCAS STBY and an FMS message](nd-terrain-previews/web-airport-rwy-ahead.png)

## OANS map (2026-12-16)

**Now drawn by `native/avionics/xp-kit-nd/oans-xwb-layer.js`:** a JavaScript port of Project XWB's OANS (map, compass,
header, MAP DATA / LANDING / ARPT SEL / STATUS panel, context menu, BTV exits and ROW bars) on a canvas over the ND while
the range is ZOOM, from the worker's `xwb` block (`xwb_geometry`, a port of XWB build_geo: stand areas, stand labels,
vacate points). BTV state comes from `nav.btv` (exits as runway s/d paths); runway, exit, BTV STOP DISTANCE and LDG PERF
CODE go back as `a380x-nd-btv` (runway "EGLL27R/<code>"). No keyboard on the ND: airport and stop distance are picked from
lists. The TCAS line, the FMS message and RWY AHEAD are ours ("Messages" above). Not ported: traffic (FlyByWire's airport view
has none either), chrono, taxi route. The FlyByWire renderer described below still runs underneath (hidden).

The airport map is FlyByWire's OANS renderer fed with the airport from the X-Plane scenery
([AIRPORT_MAP_READER.md](AIRPORT_MAP_READER.md): the reader, and what the ND says when there is no map). Its look and
controls follow Project XWB 2.18.0 (MIT), whose colours come from pictures of the real A350 OANS.

- Zoom: 0.1, 0.25, 0.5, 1 and 2.5 NM (the figure on the ring; FlyByWire's internal ranges are twice that). It opens at 0.1.
- Pavement: a polygon is apron (dark) when its name says apron, ramp, gate, stand, park or cargo, or when a parking
  stand is inside it. Every other polygon is taxiway (light) with a brown shoulder. ATC taxi edges that cross an apron are
  drawn as light lanes, as wide as their ICAO class (A 7.5 m to F 25 m). Grass islands inside pavement stay black.
- Runways: light grey with a brown shoulder and white paint from the runway marking code: side stripes, centreline
  dashes, threshold bars, aiming points and touchdown-zone bars. There are no painted numbers or displaced-threshold
  arrows; the labels name the runway ends.
- Lines (0.1 and 0.25 NM only): yellow centrelines and stand lead-ins (line types 1, 7, 51, 57, 60), thin dashed
  yellow lanes (2, 8, 9, 52, 58, 59) and red hold lines (4, 5, 6, 54, 55, 56). Where the scenery has painted
  centrelines, the ATC taxi network only supplies taxiway names.
- Buildings: from OpenStreetMap, terminals cyan and other buildings blue. They are downloaded once per airport (up to
  40 s, on the first visit) and cached in `X-Plane 12/Output/caches/A380X OANS buildings/`. If the download fails, the map
  has no buildings, and the plugin tries again on the next visit. On a Mac they need Python 3 and appear after the map.
- Labels: in ARC, the runway and single-letter taxiway names stay at 1 and 2.5 NM. Names of the scenery are
  drawn in capitals without accents, because the display font has no other letters.
- Dragging the map: only in PLAN.

Not done: runway numbers painted on the surface, displaced-threshold arrows, stand areas, roads, and drawing lights where
a scenery has no painted lines.
