/* SPDX-License-Identifier: GPL-3.0-or-later
 * The Ground pages (Services, Fuel, Payload, Pushback) with this aircraft's numbers, states and additions
 * (src/ground.tsx), and what a finger needs where FlyByWire expects a mouse. */
const GROUND = 'fbw-common/src/systems/instruments/src/EFB/Ground/Pages';

/* FlyByWire's constants for the tanks, and their places in frame.fuel.tanks */
const TANKS = [['INNER_FEED', '7753.2', 4], ['OUTER_FEED', '7299.6', 1], ['INNER_TANK', '12189.4', 3], ['MID_TANK', '9632', 2],
  ['OUTER_TANK', '2731.5', 0], ['TRIM_TANK', '6260.3', 10]];
/* How often FlyByWire's payload page looks at the weights (ms) */
const WEIGHTS = [['ZFW', '1_553'], ['ZFW_DESIRED', '1_621'], ['GW', '1_741'], ['GW_DESIRED', '1_787'], ['ZFW_CG_PERCENT_MAC', '1_223'],
  ['ZFW_CG_PERCENT_MAC_DESIRED', '1_279'], ['GW_CG_PERCENT_MAC', '1_301'], ['GW_CG_PERCENT_MAC_DESIRED', '1_447']];

export default {
  patches: {
    [`${GROUND}/Fuel/A380_842/A380Fuel.tsx`]: [
      ['  TooltipWrapper,\n  SimpleInput,\n', '  TooltipWrapper,\n'],
      ['// Page is very WIP, needs to be cleaned up and refactored\n', "import { toast } from 'react-toastify';\nimport { aircraftLimit, NumberField as SimpleInput, tankCapacity } from '@xp/ground';\n"],
      ["t('Ground.Payload.TT.FillPayloadFromSimbrief')", "t('Ground.Fuel.TT.FillBlockFuelFromSimBrief')"],
      /* the capacities of the aircraft file; the plugin takes no more than they hold */
      ['const TOTAL_MAX_FUEL_KG = TOTAL_FUEL_GALLONS * FUEL_GALLONS_TO_KG;', "const TOTAL_MAX_FUEL_KG = aircraftLimit('maxFuel', TOTAL_FUEL_GALLONS * FUEL_GALLONS_TO_KG);"],
      ...TANKS.map(([name, gallons, tank]) => [`const [${name}_MAX_KG] = useState(${gallons} * FUEL_GALLONS_TO_KG);`, `const ${name}_MAX_KG = tankCapacity(${tank}, ${gallons} * FUEL_GALLONS_TO_KG);`]),
      /* the frame brings the tanks several times a second: a refused or finished refuelling shows at once */
      ...Array.from({ length: 11 }, (_, i) => [`QUANTITY:${i + 1}', 'Gallons', 2_000)`, `QUANTITY:${i + 1}', 'Gallons', 500)`]),
      ["'L:A32NX_TOTAL_FUEL_QUANTITY', 'Number', 2_000)", "'L:A32NX_TOTAL_FUEL_QUANTITY', 'Number', 500)"],
      ["'L:A32NX_FUEL_DESIRED', 'Kilograms', 2_000)", "'L:A32NX_FUEL_DESIRED', 'Kilograms', 500)"],
      ["'L:A32NX_REFUEL_STARTED_BY_USR', 'Bool', 2_000)", "'L:A32NX_REFUEL_STARTED_BY_USR', 'Bool', 250)"],
      /* each feed tank shows its own quantity: FlyByWire draws Feed 3 four times */
      ['feed1Percent={(Math.max(feedThreeGal', 'feed1Percent={(Math.max(feedOneGal'],
      ['feed2Percent={(Math.max(feedThreeGal', 'feed2Percent={(Math.max(feedTwoGal'],
      ['feed4Percent={(Math.max(feedThreeGal', 'feed4Percent={(Math.max(feedFourGal'],
      /* both quantities are kg whatever the unit on the display */
      ['curr * (1 / convertUnit) * (1 / FUEL_GALLONS_TO_KG)', 'curr * (1 / FUEL_GALLONS_TO_KG)'],
      ['    updateDesiredFuel(getSimbriefPlanRamp());\n',
        "    updateDesiredFuel(getSimbriefPlanRamp());\n    if (getSimbriefPlanRamp() > TOTAL_MAX_FUEL_KG)\n      toast.error(t('XP.Fuel.AboveCapacity', [{ fuel: `${Math.round(Units.kilogramToUser(TOTAL_MAX_FUEL_KG))} ${massUnitForDisplay}` }]));\n"],
      /* "Unavailable" follows the engines, not only the quantities */
      ['    gsxFuelSyncEnabled,\n    gsxFuelHoseConnected,\n  ]);', '    gsxFuelSyncEnabled,\n    gsxFuelHoseConnected,\n    refuelStartedByUser,\n  ]);'],
      ['[fuelDesiredKg, totalFuelWeightKg, refuelStartedByUser, gsxFuelSyncEnabled, gsxRefuelState, refuelRate]', '[fuelDesiredKg, totalFuelWeightKg, refuelStartedByUser, gsxFuelSyncEnabled, gsxRefuelState, refuelRate, isRefuelAllowed]'],
      ['[fuelDesiredKg, totalFuelWeightKg, refuelStartedByUser]);', '[fuelDesiredKg, totalFuelWeightKg, refuelStartedByUser, isRefuelAllowed]);'],
      ['border-theme-accentborder-2 absolute', 'border-2 border-theme-accent absolute'],
    ],
    [`${GROUND}/Payload/WideBody/A380Payload.tsx`]: [
      ["import { PayloadProps } from '../PayloadPage';", "import { PayloadProps } from '../PayloadPage';\nimport { PayloadLimit, TakeoffTrim, useBoardingSeconds, useEnginesRunning } from '@xp/ground';"],
      /* a plan in pounds with more passengers than seats loaded nobody */
      ['      setTargetPax(simbriefPax);\n', '      setTargetPax(simbriefPax > maxPax ? maxPax : simbriefPax);\n'],
      /* any engine, and at once: FlyByWire looks at engines 1 and 4 every six seconds */
      ["  const [eng1Running] = useSimVar('ENG COMBUSTION:1', 'Bool', 6_581);\n  const [eng4Running] = useSimVar('ENG COMBUSTION:4', 'Bool', 6_397);\n", '  const enginesRunning = useEnginesRunning();\n'],
      ['if (eng1Running || eng4Running || !isOnGround) {', 'if (enginesRunning || !isOnGround) {'],
      ['[eng1Running, eng4Running, isOnGround]', '[enginesRunning, isOnGround]'],
      /* the weights and the points of the chart follow the plan at once */
      ...WEIGHTS.map(([name, ms]) => [`'L:A32NX_AIRFRAME_${name}', 'number', ${ms})`, `'L:A32NX_AIRFRAME_${name}', 'number', 250)`]),
      /* CargoBar sends how full the hold is at the finger's place */
      ['Math.min(Math.max(0, e.nativeEvent.offsetX / cargoMap[cargoStation].progressBarWidth), 1)', 'e'],
      /* the time the plugin needs */
      ['  const remainingTimeString = () => {\n', '  const boardingSeconds = useBoardingSeconds(boardingRate);\n  const remainingTimeString = () => {\n'],
      ['Math.round(calculateBoardingTime / 60)', 'Math.floor(boardingSeconds / 60)'],
      ['const seconds = calculateBoardingTime % 60;', 'const seconds = boardingSeconds % 60;'],
      ["t('Ground.Fuel.TT.AircraftMustBeColdAndDarkToChangeRefuelTimes')", "t('Ground.Payload.TT.AircraftMustBeColdAndDarkToChangeBoardingTimes')"],
      ["                  {t('Ground.Payload.SelectItem.UpperDeck')}\n                </SelectItem>\n              </SelectGroup>\n", "                  {t('Ground.Payload.SelectItem.UpperDeck')}\n                </SelectItem>\n              </SelectGroup>\n              <PayloadLimit />\n"],
      ['<div className="col-1 border border-theme-accent">\n', '<div className="col-1 relative border border-theme-accent">\n'],
      ['              zfw={boardingStarted ? Math.round(zfw) : Math.round(zfwDesired)}\n            />\n',
        '              zfw={boardingStarted ? Math.round(zfw) : Math.round(zfwDesired)}\n            />\n            <TakeoffTrim cg={desiredGwCgMac} loaded={boardingStarted || Math.abs(desiredGwCgMac - gwCgMac) < 0.05} />\n'],
    ],
    [`${GROUND}/Payload/PayloadElements.tsx`]: [
      ["import { ProgressBar, t, TooltipWrapper, SimpleInput } from '@flybywiresim/flypad';", "import { ProgressBar, t, TooltipWrapper } from '@flybywiresim/flypad';\nimport { CargoTouch, NumberField as SimpleInput } from '@xp/ground';"],
      ['    <div className="cursor-pointer" onClick={(e) => onClickCargo(cargoId, e)}>\n', '    <CargoTouch width={cargoMap[cargoId].progressBarWidth} onShare={(share) => onClickCargo(cargoId, share)}>\n'],
      ["cargoMap[cargoId].progressBarWidth - 12}px)`,\n        }}\n      />\n    </div>\n", "cargoMap[cargoId].progressBarWidth - 12}px)`,\n        }}\n      />\n    </CargoTouch>\n"],
      /* the limits of the weights per passenger in the unit of the display */
      ['min={minPaxWeight}', 'min={Math.round(Units.kilogramToUser(minPaxWeight))}'],
      ['max={maxPaxWeight}', 'max={Math.round(Units.kilogramToUser(maxPaxWeight))}'],
      ['min={minBagWeight}', 'min={Math.round(Units.kilogramToUser(minBagWeight))}'],
      ['max={maxBagWeight}', 'max={Math.round(Units.kilogramToUser(maxBagWeight))}'],
    ],
    [`${GROUND}/Services/A380_842/A380Services.tsx`]: [
      ["import { ActionCreatorWithOptionalPayload } from '@reduxjs/toolkit';", "import { ActionCreatorWithOptionalPayload } from '@reduxjs/toolkit';\nimport { AirConditioningIcon, AirStarterIcon, AllDoorsLink, ChocksIcon, StowRat, toggleChocks, toggleService, useServiceButtons, WaterIcon } from '@xp/ground';"],
      ['  } = useAppSelector((state) => state.groundServicePage);', '    wheelChocksButtonState,\n    airStarterButtonState,\n    airConditioningButtonState,\n    waterButtonState,\n  } = useServiceButtons();'],
      /* a group whose names are longer than the room up to the page's edge moves towards the aircraft; FlyByWire squeezes
       * the icons and cuts the names */
      ["style={{ position: 'absolute', left: xl, right: xr, top: y }}", "style={{ position: 'absolute', left: xl, right: xr, top: y, width: 'max-content', transform: xl ? `translateX(min(0px, ${1286 - xl}px - 100%))` : `translateX(max(0px, 100% - ${1286 - xr!}px))` }}"],
      /* every door by its name */
      ["name={t('Ground.Services.DoorFwd')}\n          state={boarding1DoorButtonState}", "name={t('XP.Services.DoorM1L')}\n          state={boarding1DoorButtonState}"],
      ["name={t('Ground.Services.DoorFwd')}\n          state={boarding2DoorButtonState}", "name={t('XP.Services.DoorM2L')}\n          state={boarding2DoorButtonState}"],
      ["name={t('Ground.Services.DoorFwd')}\n          state={boarding3DoorButtonState}", "name={t('XP.Services.DoorU1L')}\n          state={boarding3DoorButtonState}"],
      ["name={t('Ground.Services.DoorCargo')}", "name={t('XP.Services.CargoFwd')}"],
      ["name={t('Ground.Services.DoorAft')}", "name={t('XP.Services.DoorM5R')}"],
      ['          <HandbagFill size={36} />\n        </GroundServiceButton>\n',
        "          <HandbagFill size={36} />\n        </GroundServiceButton>\n\n        <GroundServiceButton name={t('Ground.Services.WheelChocks')} state={wheelChocksButtonState} onClick={toggleChocks}>\n          <ChocksIcon />\n        </GroundServiceButton>\n"],
      /* what stands at the aircraft besides: air at the left side, water and lavatory at the rear */
      ['          <Truck size={36} />\n        </GroundServiceButton>\n',
        "          <Truck size={36} />\n        </GroundServiceButton>\n\n        <GroundServiceButton name={t('XP.Services.AirStarter')} state={airStarterButtonState} onClick={() => toggleService('asu', airStarterButtonState)}>\n          <AirStarterIcon size={36} />\n        </GroundServiceButton>\n\n        <GroundServiceButton name={t('XP.Services.AirConditioning')} state={airConditioningButtonState} onClick={() => toggleService('acu', airConditioningButtonState)}>\n          <AirConditioningIcon size={36} />\n        </GroundServiceButton>\n"],
      ['          <ArchiveFill size={36} />\n        </GroundServiceButton>\n',
        "          <ArchiveFill size={36} />\n        </GroundServiceButton>\n\n        <GroundServiceButton name={t('XP.Services.Water')} state={waterButtonState} onClick={() => toggleService('water', waterButtonState)}>\n          <WaterIcon size={36} />\n        </GroundServiceButton>\n"],
      ['<ServiceButtonWrapper xl={900} y={620} className="">', '<ServiceButtonWrapper xl={900} y={600} className="">'],
      /* the longer groups lie over the wing: its lines do not run through the names */
      ['rounded-xl border-2 border-theme-accent ${className}`}', 'rounded-xl border-2 border-theme-accent bg-theme-body ${className}`}'],
      ['      {/* TODO FIXME: Redesign chocks and security cones UI */}\n', '      <StowRat />\n      <AllDoorsLink />\n\n      {/* TODO FIXME: Redesign chocks and security cones UI */}\n'],
    ],
    [`${GROUND}/Pushback/PushbackPage.tsx`]: [
      ["import { PushbackMap } from './PushbackMap';", "import { PushbackMap } from './PushbackMap';\nimport { useTugAxis } from '@xp/ground';"],
      /* 3 releases the tug; written as a truth value it arrived as 1, and the tug stayed */
      ["'K:TOGGLE_PUSHBACK', 'bool'", "'K:TOGGLE_PUSHBACK', 'number'"],
      /* the pedals and the stick move the tug only when they are moved, not when they tremble */
      ["const [rudderPosition] = useSimVar('L:A32NX_RUDDER_PEDAL_POSITION', 'number', 50);", "const [rudderPosition, holdRudder] = useTugAxis('L:A32NX_RUDDER_PEDAL_POSITION', 100);"],
      ["const [elevatorPosition] = useSimVar('L:A32NX_SIDESTICK_POSITION_Y', 'number', 50);", "const [elevatorPosition, holdStick] = useTugAxis('L:A32NX_SIDESTICK_POSITION_Y', 1);"],
      ['  const stopMovement = () => {\n', '  const stopMovement = () => {\n    holdRudder();\n    holdStick();\n'],
      ['    setCmdSpdFactor(MathUtils.clamp(speed, -1, 1));\n', '    holdStick();\n    setCmdSpdFactor(MathUtils.clamp(speed, -1, 1));\n'],
      ['    setCmdHdgFactor(MathUtils.clamp(value, -1, 1));\n', '    holdRudder();\n    setCmdHdgFactor(MathUtils.clamp(value, -1, 1));\n'],
      /* two quick taps on the title opened FlyByWire's debug values */
      ["<p className=\"text-center\" onDoubleClick={() => setShowDebugInfo((old: any) => !old)}>\n                  {t('Pushback.SystemEnabledOn')}", "<p className=\"text-center\">\n                  {t('Pushback.SystemEnabledOn')}"],
      ["<p className=\"text-center\" onDoubleClick={() => setShowDebugInfo((old: any) => !old)}>\n                  {t('Pushback.SystemEnabledOff')}", "<p className=\"text-center\">\n                  {t('Pushback.SystemEnabledOff')}"],
    ],
    [`${GROUND}/Pushback/PushbackMap.tsx`]: [
      ["} from '../../../Store/features/pushback';", "} from '../../../Store/features/pushback';\nimport { gridStep } from '@xp/globals';\nimport { BeforePushback } from '@xp/ground';"],
      /* a finger on the zoom buttons does not move the map, and one that leaves the map lets go of it */
      ['          setMouseDown(true);\n', "          if ((e.target as Element).closest('button')) return;\n          setMouseDown(true);\n"],
      ['        onMouseUp={() => {\n', '        onMouseLeave={() => {\n          setMouseDown(false);\n          setDragging(false);\n        }}\n        onMouseUp={() => {\n'],
      ['        {/* Map Controls */}\n', "        <BeforePushback />\n        <div className=\"absolute bottom-6 left-6 z-30 rounded-md bg-theme-secondary px-3 py-1\">\n          {t('XP.Pushback.Grid', [{ step: String(gridStep(someConstant / mapRange)) }])}\n        </div>\n\n        {/* Map Controls */}\n"],
    ],
  },
  texts: {
    'Pushback.EnableSystemMessageBody': "This moves the aircraft from the flyPad. Do not use it together with X-Plane's own pushback or BetterPushback. The tug comes when the other vehicles have left.",
    'XP.Fuel.AboveCapacity': 'The block fuel of the flight plan is above the tank capacity: $fuel set',
    'XP.Payload.AboveLimit': "$excess above X-Plane's limit",
    'XP.Payload.TakeoffTrim': 'THS for take-off',
    'XP.Pushback.Before': 'Before Pushback',
    'XP.Pushback.BeaconOff': 'Beacon Off',
    'XP.Pushback.BeaconOn': 'Beacon On',
    'XP.Pushback.ChocksInPlace': 'Chocks in Place',
    'XP.Pushback.ChocksRemoved': 'Chocks Removed',
    'XP.Pushback.DoorsClosed': 'Doors Closed',
    'XP.Pushback.DoorsOpen': 'Doors Open',
    'XP.Pushback.Grid': '$step m grid',
    'XP.Pushback.SlidesArmed': 'Slides Armed',
    'XP.Pushback.SlidesDisarmed': 'Not All Slides Armed',
    'XP.Services.AirConditioning': 'Air Conditioning',
    'XP.Services.AirStarter': 'Air Starter',
    'XP.Services.AllDoors': 'All Doors & Slides',
    'XP.Services.CargoFwd': 'Cargo Fwd',
    'XP.Services.DoorM1L': 'Door M1L',
    'XP.Services.DoorM2L': 'Door M2L',
    'XP.Services.DoorM5R': 'Door M5R',
    'XP.Services.DoorU1L': 'Door U1L',
    'XP.Services.RatOut': 'RAT Extended',
    'XP.Services.RatStow': 'Stow RAT',
    'XP.Services.RatStowing': 'RAT Stowing',
    'XP.Services.Water': 'Water & Lavatory',
  },
};
