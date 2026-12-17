# Weight & balance, take-off speeds and THS

## Using it

1. Load the aircraft on the flyPad: **Loading → Payload** (or **OFP → Load payload & fuel**) and fuel.
2. **flyPad → Loading → Weight & balance** shows the ZFW CG, the T.O (gross-weight) CG on a 23–48 %MAC scale with
   the take-off trim band, and the THS for take-off (`UP 3.6°`). Home shows the CG too.
3. **MFD → FMS → ACTIVE → INIT → CPNY F-PLN REQUEST → INSERT\*** also enters **ZFW / ZFWCG** of the loaded aircraft.
4. Select the departure runway (F-PLN → departure), then **PERF → T.O → CPNY T.O REQUEST**. It fills **V1 / VR / V2,
   FLAPS and THS FOR** (the take-off CG). The X-Plane log line `A380X T.O perf:` lists the inputs and the runway needed.
   A runway that is too short still gets CONF 3 speeds and the MFD message **CHECK T.O DATA**.

## Weight & balance (`native/avionics/a380x_wb.c`)

FlyByWire's A380 loadsheet (`a380_systems` airframe / payload / fuel): moments about FBW's datum (feet, + forward),
`%MAC = -100 (x - 21.09) / 40.35`.

| Mass | Arm |
| --- | --- |
| Empty aircraft (X-Plane `acf_m_empty`) | 6.47 ft (FBW `operating_empty_position`, 36.2 %MAC) |
| Passengers, 84 kg each | seat-weighted arm of their cabin class over FBW's 14 stations: F upper fwd, J upper mid + aft, W main fwd, Y main mid 1 + mid 2 + aft |
| Bags, 20 kg per passenger | forward / aft hold by hold size |
| Freight | FWD / AFT / BULK hold arm |
| Fuel, X-Plane tanks 0–8 | the ACF tank positions mapped onto FBW's frame by the wing-tank centroid and the trim tank |

The split comes from the flyPad's last applied load while X-Plane's payload still equals it; otherwise the payload is
treated as evenly seated passengers (the flyPad says so). The ACF has no payload stations, so X-Plane's own flight-model
CG does not follow the cabin; the W&B CG is used for the FMS (FQMS CG: F / S speeds), the FWS
**F/CTL PITCH TRIM/FMS/CG DISAGREE** check and the THS.

Datarefs: `a380x/xp12/wb/zfw_kg`, `zfw_cg_pct`, `gw_kg`, `gw_cg_pct`, `to_ths_deg`, `split_from_flypad`.

## THS

FlyByWire `PitchTrimUtils.cgToPitchTrim`: CG < 29 % → 5.8° up; 29–34.5 % → 5.8 − (CG − 29)·56/275; 34.5–43 % →
4.68 − (CG − 34.5)·243/425; > 43 % → 0.18° down.

## Take-off speeds (`native/avionics/a380x_toperf.c`)

No certified A380 take-off data is public: FlyByWire has no A380 calculator and SimBrief's TLR section is empty for the
A380 profile. The calculator therefore uses the certification method on FlyByWire's A380 stall data:

| Speed | Rule |
| --- | --- |
| VS1g | FBW VLS (CONF 1+F / 2 / 3, CG, mass) / 1.23 |
| V2 | max(1.13 VS1g, 1.10 VMCA) (CS/FAR 25.107) |
| VR | max(V2 − 10 kt, 1.05 VMCA) |
| V1 | balanced field: accelerate-stop = continued take-off with one engine out, within [VMCG, VR] |

Field lengths: 4 × 310 kN take-off thrust, flat rated to ISA + 15, × 0.80 for speed lapse and drag; rolling friction
0.02; braking 0.36 g dry / 0.22 g wet with 2 s at V1; 50 % headwind / 150 % tailwind credit; runway slope; density
altitude from QNH and OAT. The all-engine distance is factored 1.15. FLAPS: the lowest of 1+F / 2 / 3 that fits.

Calibration (ISA, sea level, dry):

| Check | Model | Reference |
| --- | --- | --- |
| 575 t field length | 2 942 m (CONF 2) | published A380 take-off field length ≈ 2 950–3 000 m |
| 500 t speeds | 134 / 140 / 150 (CONF 2) | line figure 130 / 140 / 150 |

Assumed (unpublished): VMCA 123 kt (FBW's A380 VMCL), VMCG 118 kt, both scaled with the square root of the thrust ratio.
Inputs come from the FMS ACTIVE plan (departure runway: length, threshold elevation, true bearing, gradient; TAXI fuel)
and X-Plane (`sim/weather/aircraft/temperature_ambient_deg_c`, `qnh_pas`, `wind_now_*`, `sim/weather/region/runway_friction`).
The navdata has no clearway / stopway: TODA = ASDA = TORA = the runway length.

Not modelled: FLEX / derated thrust, contaminated runways, obstacle and climb-gradient limits, improved climb.
Tests: `test_toperf.c` (24 checks).

## VD vertical path

FCOM DSC-31-20-40-20: in a managed vertical mode the FMS trajectory is solid green; in a selected mode (OP CLB,
OP DES, V/S, FPA) the aircraft's own trajectory (current V/S, level-off at the FCU altitude:
`a380x_fmgc_vd_trajectory`, `state.nav.vda` -> `a32nx_fms_vertical_actual_profile`) is solid and the FMS
trajectory dashed. Flight-plan waypoints ahead (green diamond + ident, TO waypoint white) with their altitude
constraints, and the pseudo waypoints, are published as `vdSymbols_L/R` from `state.nav.route[].vd/cst`.

The ND's vertical display draws FlyByWire's `a32nx_fms_vertical_target_profile`: the plugin sends `state.nav.vd`
(`a380x_xpkit_nd_data.inc`: the aircraft, then the FMGC predicted altitude at each waypoint and pseudo waypoint ahead,
missed approach excluded) and `xp-kit-nd/fmgc-vd-layer.js` publishes it (on change, 4 Hz at most, and every second unchanged: the VD only repaints on new data). Check:
`tools/vd_layer_check.js`.

The waypoint altitudes are `a380x_fmgc_predictions`: the climb follows the T/C model (the current rate, or 2200 ft/min
at sea level, decaying to zero at 43 000 ft), levels off below AT / AT OR BELOW climb constraints until they are
passed and at the cruise level; from the T/D (and in DES) the FMGC descent profile. Test: `test_fmgc_guidance.c`
`test_climb_predictions`.
