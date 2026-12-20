# Weight & balance, take-off speeds and THS

## Using it

1. Load the aircraft on the flyPad: **Ground → Payload** and **Ground → Fuel** (both fill in the SimBrief plan when one
   has been imported).
2. **Ground → Payload** shows ZFW, ZFW CG, GW and GW CG as planned and as loaded, the CG envelope, and the trim for
   take-off.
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

The split comes from the seats and holds loaded with the flyPad while X-Plane's payload still equals them; otherwise the
payload is treated as evenly seated passengers. The aircraft file has seven payload stations, but
X-Plane's own flight-model CG does not match the W&B; the W&B CG is used for the FMS (FQMS CG: F / S speeds), the FWS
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

Not modelled: contaminated runways, obstacle and climb-gradient limits, improved climb.
Tests: `test_toperf.c` (24 checks).

## VD vertical path

See "Vertical display" in ND_TERRAIN.md. The waypoint altitudes are `a380x_fmgc_predictions`: the climb follows the T/C model
(the current rate, or 2200 ft/min at sea level, decaying to zero at 43 000 ft), levels off below AT / AT OR BELOW climb
constraints until they are passed and at the cruise level; from the T/D (and in DES) the FMGC descent profile. Test:
`test_fmgc_guidance.c` `test_vertical_path`.
