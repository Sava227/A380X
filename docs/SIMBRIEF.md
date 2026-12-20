# SimBrief integration

The aircraft fetches your latest SimBrief OFP and uses it the way the real A380 uses a company flight plan,
following FlyByWire's A380X (`SimBriefUplinkAdapter`, `FlightManagementComputer.cpnyFplnRequest`,
`SimBriefConnector`).

## Using it

1. **flyPad → Settings → 3rd Party Options**: type your SimBrief user name or pilot ID. It is saved in
   `X-Plane 12/Output/preferences/A380X-XP12_simbrief.prf` and used by the flyPad and the FMS.
2. **flyPad → Dashboard → Import SimBrief Data**: both tablets show the flight; **Dispatch** has the OFP and its
   overview.
3. **flyPad → Ground → Fuel** and **Ground → Payload**: the cloud buttons fill in the planned fuel, passengers, bags and
   freight; then start refuelling and boarding.
4. **Flight plan**, either way:
   * **MFD FMS → ACTIVE → INIT → CPNY F-PLN REQUEST** (fetches the latest OFP), or
   * **flyPad → Dashboard → Load into FMS** (sends the OFP already on the tablet).

   The MFD shows **COMPANY F-PLN RECEIVED WAITING FOR INSERTION** and the button becomes **RECEIVED CPNY F-PLN**:
   open it and choose **INSERT\*** (or **CLEAR\***). The request for the ACTIVE plan is possible while no
   ACTIVE flight plan with FROM/TO exists, until the TAKEOFF phase (FBW and the aircraft stop it at engine start; the port
   allows it with engines running on the ground, so a runway spawn can use it). SEC INIT has its own button.
5. **Winds only**: **CPNY WIND REQUEST** on the MFD INIT or WIND page fetches the latest OFP for its winds, for the F-PLN that
   is already there (typed by hand, or inserted hours ago). When the OFP is for the same FROM / TO the MFD shows **COMPANY
   WIND DATA RECEIVED WAITING FOR INSERTION IN ACTIVE** (or IN SEC n) and the button becomes **RECEIVED CPNY WIND** with
   **INSERT\*** / **CLEAR\***; otherwise **RECEIVED COMPANY WIND DATA NOT VALID**. INSERT replaces the winds of the plan; from the
   climb on the climb winds stay. Not possible with a TMPY F-PLN and from the descent on.

## What INSERT\* loads

| Data | From the OFP | Where |
| --- | --- | --- |
| FROM / TO / ALTN | origin, destination, first alternate | INIT (city pair, ALTN) |
| Route | navlog: SID exit fix, airways with their termination fixes, DCT waypoints, lat/lon points, NAT tracks | F-PLN (en route; SID / STAR / approach are left to the crew, as FBW) |
| **STEP ALTs** | `general.stepclimb_string` (`LANOP/0300` = step to FL300 at LANOP) | VERT REV STEP ALTs on those waypoints |
| FLT NBR, CI, CRZ FL, TROPO | ATC callsign, cost index, initial altitude, average tropopause | INIT |
| TRANS ALT / TRANS FL | origin transition altitude, destination transition level | PERF |
| PAX, TAXI, RTE RSV, ALTN, FINAL, BLOCK | passengers, taxi, contingency, alternate, reserve, ramp fuel | FUEL & LOAD |
| ZFW / ZFWCG | the loaded aircraft's weight & balance, not the OFP estimate (docs/TAKEOFF_PERF.md) | FUEL & LOAD |
| Winds | navlog wind_data: 5 climb levels, 4 cruise levels per waypoint (initial + step levels, spread), 5 descent levels, SAT at CRZ FL, alternate wind | WIND page |

Same-named fixes resolve to the one nearest SimBrief's position. A fix or airway missing from X-Plane's navigation
data is left out (the X-Plane log names it) and the route keeps going.

## Code

| File | Role |
| --- | --- |
| `native/avionics/a380x_json.c` | Minimal JSON reader |
| `native/avionics/a380x_simbrief.c` | OFP model: fields (kg), route chunks, step climbs, winds (XPLM-free) |
| `native/avionics/a380x_simbrief_net.c` | HTTPS fetch on a worker thread (macOS libcurl, Windows WinHTTP), pilot ID storage |
| `native/avionics/a380x_simbrief_uplink.inc` | MFD CPNY F-PLN hooks and the INSERT\* build into the FMS |
| `native/avionics/a380x_efb_flypad.inc`, `xp-kit-flypad/src/network.ts` | The plan for the flyPad's pages (`net`, `blob`) and the action `simbrief fms` |
| `test_simbrief.c`, `test_simbrief_uplink.c` | Parser on `testdata/simbrief_ofp.json`; uplink on the real FMS and X-Plane navdata |

SimBrief is only contacted on a crew action (it asks clients not to poll), at
`https://www.simbrief.com/api/xml.fetcher.php?userid=<id>&json=1&client=a380x-xp12`.

SimBrief's take-off performance (TLR) is empty for the A380 profile: the take-off speeds come from the aircraft's own
calculator (MFD PERF T.O CPNY T.O REQUEST, docs/TAKEOFF_PERF.md). Not done: per-waypoint ALT/SPD constraints (SimBrief gives none).
