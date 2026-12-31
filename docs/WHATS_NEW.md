# What's new

## 31 December 2026: open beta

**Please read first:** this is a beta, so expect faults. The version of 24 December, on which it is built, was flown twice in X-Plane on a Mac: the
flight controls and the autopilot did what was ordered, and an automatic landing was soft. It also ran on a Windows PC at Frankfurt. What came
after that was tested offline only and has not been flown in X-Plane yet: the list right below.
Keep your `Log.txt` if something goes wrong: X-Plane overwrites it at the next start.
The flyPad can write a fault report for you: Settings, About, Aircraft Check.

**How to get it:** open the A380X Installer and press **Install**, or **Update** if you have an older version. X-Plane must be closed. Remove other
throttle scripts (X-Multithrottle, `throttle_sync.lua`): the aircraft now has its own calibration.

### New since the version that was flown

- **Wings:** the outer wings of the flight model stand 1.2 ft further ahead (by Fredgantz_A350). The aircraft lifts its nose a little more easily.
- **Tray tables** stay folded when they are stowed, on both sides (by Astaa16).
- **Cabin pressure after a start in the air:** the cabin begins at the pressure it would have at that height. Before, it began as on the ground.
- **Frame Rate Test** and **co-pilot callouts:** see below.
- **Windows displays** (by Astaa16): the pictures come straight from the graphics card, so the screens move much more smoothly. Astaa16 measured this with
  an earlier helper program; the one in this version has not been run on a Windows PC yet. A screen that stays black or stops changes back to the older,
  slower way by itself, and `display-host.log` says why.
- **Airport map on Windows** (by Astaa16): the map on the ND no longer jerks while you taxi and roll. Each frame of the
  simulator now gets exactly one new picture of PFD and ND. In Astaa16's test the map moved evenly in 98 % of the frames
  (38 % before). This version joins it with the change to the older way (above), and that pair has not run on a PC yet.
- **Lower ECAM screen:** new values about 10 times a second on the Mac and 20 times on Windows (before: 4). It follows the flyPad's setting for the
  cockpit screens.
- **Cockpit sounds in the public version:** buttons, switches, covers, levers and systems have sounds of our own, all computed. Nobody has heard them in
  X-Plane yet: please say if one is too loud or too soft. Call-outs and warnings without a recording use X-Plane's voices or the computer's voice.
- **Installer 2.3:** a broken download goes on where it stopped. It asks before it replaces a newer A380X, for example one from a zip, with an older one.
  If GitHub's monthly download limit is used up, it says so and keeps what it has.

### Where to find the new things

| New | Where |
| --- | --- |
| Jet bridges to both decks | flyPad: Ground, Services, Jet Bridge. Switch the beacon off first |
| Turnaround with one press | flyPad: Ground, Turnaround |
| Throttle calibration | flyPad: Settings, Sim Options, Throttle Detents |
| Cockpit screens' rate, passenger cabin, frame rate test, head shake, taxi camera, window glass, textures | flyPad: Settings, X-Plane Options |
| Co-pilot callouts | flyPad: Settings, Realism |
| Save a situation and continue another day | flyPad: Presets, Situations |
| CPDLC, D-ATIS | flyPad: Settings, ATSU / AOC; then the mailbox on the lower screen and ATCCOM on the MFD |
| Flight report and logbook | flyPad: Flight Report |
| Is everything all right with my installation? | flyPad: Settings, About, Aircraft Check |
| Taxi camera | TAXI on the EFIS panel, VIDEO on the ECAM panel |
| Ready cockpit views | number pad 0 to 9 |
| Engine display in a window | click the E/WD |
| The aircraft without a cabin | X-Plane's aircraft list: the A380X with "- no cabin" at the end of its name |

### Repaired

- **Steering:** the nose wheel and the body gear now steer the aircraft. In the versions of 17 to 20 December only the drawing of the nose wheel turned.
- **Fly-by-wire and autopilot:** their orders now reach the control surfaces in flight. In the versions of 17 to 20 December they did not: the
  elevator only followed the stick.
- **Autopilot and autoland** use the true vertical speed. Before, they used a value that was one second late and slightly tilted far from the
  centre of X-Plane's scenery.
- **Time acceleration:** at 16 times faster and less than about 16 frames per second the flight law and the autopilot stood still again and again,
  and the aircraft was lost after a few minutes. Now they work in every frame. If time runs too fast for your frame rate, the flyPad says so.
- **Go-around with an outer engine failed:** the aircraft stays near its track with 8 to 10 degrees of bank. Before, it rolled up to 48 degrees. A go-around
  in which the wheels touch the runway stays under control, too, with one engine failed and with all four.
- **Automatic landing in a strong crosswind:** the autopilot now keeps the wings level during the roll-out. Without that the aircraft tipped over on
  our bench from 30 kt; now it stays level up to 35 kt.
- **Go-around given up:** if you pull the levers back to idle on the runway after pressing TOGA, the autopilot goes off and your stick counts at once.
- **ECAM:** the engine page, the IGNITION memo and the engine dials follow the ENG START selector. BRAKES HOT appears above 300 °C.
  DIRECT LAW is announced whenever the flight law has fallen back to it.
- **Heading, track and wind** on the PFD, the NDs, the FCU and in the FMS come straight from X-Plane's magnetic and true heading now. Before, the local
  variation was added with a sign that X-Plane's documents do not tell: where it is large (California 13 degrees, Siberia 16) they may have been wrong.
- **ND:** the wind arrow no longer stands off by the local variation, its numbers count from true north as on the real aircraft, and the blue mark of the
  selected heading is there. While the FCU window shows dashes there is no blue mark on the PFD and the ND. **TRUE** on the FCU now changes the window, the
  marks and both displays together.
- **After the aircraft is loaded again** the speed brake lever is where it was, and armed ground spoilers stay armed. Before, it came back at 10 %.
- **Ground vehicles** are made at the moment in which X-Plane allows it. Before, X-Plane complained about them in `Log.txt`.
- **Fast descent to a selected altitude:** with speed brakes in, the autopilot could pass the maximum speed on the way into the level-off, switch itself off
  there and descend through the altitude. Now it flattens the path in time and the speed stays below the limit.
- **PFD:** RWY and RWY TRK are shown in the mode line during the take-off roll and after it. **E/WD:** long checklist lines are no longer cut too early
  when they hold a degree sign or a fixed space.
- **Second flight in one session:** loading the A380 again after another aircraft can no longer keep its displays from starting.
- **A new flight with the same aircraft starts clean:** a failure, a released FIRE pushbutton, open JETTISON, a running cockpit preset or an ATC message of
  the last flight no longer stays, and an aircraft you left cold and dark wakes up when the new flight begins in the air.
- **Cockpit presets:** the transponder goes to TA/RA, no ground power is called during the pushback or on the runway, and T.O CONFIG waits until the flaps
  are really there. A preset pressed during a turnaround waits until it is over.
- **Replay:** watching one no longer changes the flight phase of the FMS.
- **Another aircraft chosen while X-Plane's menu stands open:** cockpit sounds that still wait are ended before their memory goes.
- **Traffic:** when X-Plane loads another aircraft, your window shades, bins, slides and OIT terminals stay as they are.
- **flyPad messages:** when two parts of the aircraft speak at once you see both, no longer only the last one.
- **Decimal comma:** displays, flyPad, SimBrief plan and thrust detents keep working when another add-on switches X-Plane to a language that
  writes numbers with a comma. **Windows folders** may contain any letters, also umlauts and Cyrillic ones.

### Jet bridges to both decks

- One press brings the airport's bridges to the doors M1L and M2L, and a bridge of our own to the upper deck door U1L. The slides are disarmed, each
  door opens when its bridge is there, and passengers board on both decks. A second press closes the doors and sends everything away.
- **Switch the beacon off first:** the bridges wait for it.
- Good stands to try it: Singapore (WSSS) G19, G18 and E5, Istanbul (LTFM) A7, London Heathrow (EGLL) 303. The bridge to the upper deck fits at about
  five of six A380 stands with jet bridges in X-Plane's own airports; where it does not, the page tells you why. At some stands it waits until the other
  two have docked: then all three need about two minutes instead of one.
- Each door shows whether its bridge is parked, coming, docked or leaving, and one sentence says what it waits for. With the free plugin openSAM this
  is certain. Without it X-Plane reports nothing, so the page says "called": look before you board.
- openSAM's list of aircraft has a wrong second door for this A380. The flyPad offers to correct it and keeps the old file beside it. Load the
  aircraft again after that.
- The ground vehicles keep clear of the bridges, also of the one at the neighbouring stand, and the pushback tug waits until the bridges have left.
- Details: [JET_BRIDGES.md](JET_BRIDGES.md).
- **Sounds on the apron:** our own jet bridge and the ground vehicles are heard now: motors, warning beeper, engines, generator, brakes. They are
  computed, no recording is used. X-Plane's volume for the exterior sets how loud they are.
- **Turnaround:** one press for departure, and one after landing: bridges or stairs, power, cleaning, catering, fuel, cargo and passengers in the order
  of a real stand, with the numbers of your SimBrief plan. A full aircraft takes 55 minutes, *Fast* 11, *Instant* 3. *Ready at* begins just in time for
  the off-block time of your plan. What you press yourself always counts. Details: [TURNAROUND.md](TURNAROUND.md).

### Engines that look, sound and behave more naturally

- **The fans:** you can follow the blades while they turn slowly, then they become a soft disc, and the mark on the spinner smears into a ring in the
  colours of each livery. The engines nod a little on their pylons. In damp air at high power there is mist in the intakes, and a cold engine
  breathes out a short white cloud when it lights up. Details: [ENGINE_LOOKS.md](ENGINE_LOOKS.md).
- **The pace:** the engines need 7 to 8 seconds from idle to take-off thrust, slowly at first and then faster, as large engines do. A start of all
  four takes a little over two minutes, and engines 3 and 4 may be started together.
- **The readings:** N1, EGT, oil, vibration and nacelle temperature are on the A380's scale, and no two engines show exactly the same.
  Take-off N1 is about 84 %, no longer 100 %. Details: [ENGINE_BEHAVIOUR.md](ENGINE_BEHAVIOUR.md).
- **The sound:** the engines get louder with every step of thrust, turn at the A380's own fan speed and no longer boom. In climb and cruise you hear the
  air along the cockpit, and an open side window lets the engines in. Outside, distance and direction count, reversers build up with the engine speed, and
  a fly-by changes its pitch as it should. Changing the view no longer clicks, and warnings stay audible at take-off thrust. The public version now has
  engines and wind of its own, made by calculation, without any recording. Details: [ENGINE_SOUND.md](ENGINE_SOUND.md).

### Frame rate and memory

- The cockpit screens and the objects cost less. We expect 5 to 7 % more frames in the cockpit on a Mac, and more on computers whose processor is
  the limit. Not measured in X-Plane yet.
- If that is not enough: Settings, X-Plane Options, Cockpit Screens: 30, 20 or 15 pictures per second.
- **What you cannot see is no longer drawn:** the passenger cabin, the cargo holds, packed slides and small parts far away. In the cockpit with the door
  shut that is almost half of the 3D model. Passenger Cabin on the same page: Automatic, Always or Only Inside.
- **The aircraft without a cabin** is a second aircraft in the same folder, for computers with 16 GB of memory or less: 699 MB of object files to load
  instead of 1,158 MB. Same liveries, sounds and settings. Details: [NO_CABIN.md](NO_CABIN.md).
- **Frame Rate Test:** flyPad, Settings, X-Plane Options. One press measures in less than a minute what the automatic cabin and fewer screen pictures give
  on your own computer, and tells you whether the graphics card or the processor is the limit. Your settings stay as they are. Details:
  [FRAME_RATE_TEST.md](FRAME_RATE_TEST.md).
- **2K textures** for graphics cards with 8 GB or less: choose them in the A380X Installer 2.2, under Textures. They need about 0.7 GB less video
  memory; the lettering in the cockpit looks the same from the seat. Details: [TEXTURES.md](TEXTURES.md).

### flyPad

- **Throttle calibration:** *Detect Axis*: put the lever to idle, press again, then push it fully forward. Do this once for each lever, then set the
  detents. Details: [THRUST_LEVERS.md](THRUST_LEVERS.md).
- **Situations:** save the whole aircraft with its place, plan, switches and systems, and go on from there another day. Every five minutes it also saves
  one by itself, so after a crash of X-Plane press *Continue the Last Flight*. Your own throttle does not move with it: put it where the page says.
  Needs X-Plane 12.4. Details: [SITUATIONS.md](SITUATIONS.md).
- **Flight Report:** your flight from stand to stand with times and fuel, and how softly and where the wheels touched, with a drawing of the runway. A
  logbook keeps your last 200 flights. Nothing is sent anywhere. Details: [FLIGHT_REPORT.md](FLIGHT_REPORT.md).
- **Aircraft Check:** 13 parts of the aircraft with one plain sentence each. It says what to do when something is missing, blocked, switched off or held
  by another add-on. **Write Report** makes a file without names, codes or folders that you can send with `Log.txt`. If an update was only half
  installed, you are told. Details: [REPORTING.md](REPORTING.md).

### In the cockpit

- **Glass:** rain runs over the windows, ice grows on them and melts, and from outside they reflect the sky. The wipers clear exactly what their blades
  cross. Window and probe heat work by themselves with an engine running. Details: [COCKPIT_GLASS.md](COCKPIT_GLASS.md).
- **Taxi camera:** the belly and the fin camera on your PFD up to 60 kt, or on the lower screen. Details: [TAXI_CAMERA.md](TAXI_CAMERA.md).
- **Head shake:** the view moves a little on the runway, at touchdown, under the brakes and in turbulence. Off, Low, Normal or High on the flyPad.
  Details: [HEAD_SHAKE.md](HEAD_SHAKE.md).
- **CPDLC:** text messages with air traffic control through Hoppie (VATSIM, IVAO), SayIntentions.AI or BeyondATC, with the ATC mailbox, the ATCCOM
  pages and the ATC MSG light. A training mode works without a network. Details: [CPDLC.md](CPDLC.md).
- **Traffic:** both NDs show the aircraft around you with height difference and an arrow for climb or descent (TRAF on the EFIS panel). TCAS
  advisories bring red and green zones on the PFD.
- **RWY AHEAD** appears on the PFDs shortly before you taxi onto a runway. The ND names the departure or approach at the top.
- **Warnings you can trust:** no false PULL UP over hills before the runway any more. The PFD shows SINK RATE, TOO LOW GEAR, TOO LOW FLAPS and the
  others, and every new ECAM caution has one clean chime. The TAWS switches on the SURV page work.
- **System pages and fire panel** follow the overhead switches for air, cabin pressure, fuel and fire: valves take their time, JETTISON dumps fuel in
  flight, a released FIRE pushbutton shuts its engine off, and each fire bottle works once. Details: [SWITCH_EFFECTS.md](SWITCH_EFFECTS.md).
- **Airport map** (ND range ZOOM): works on every Mac without installing anything, appears in 1 to 4 seconds instead of 11 to 48, and says why when an
  airport has none. Only the buildings still need Python 3. Details: [AIRPORT_MAP_READER.md](AIRPORT_MAP_READER.md).
- **Overhead switches:** SEAT BELTS, NO MOBILE and STROBE have their AUTO position, and every lever stands beside its label. Click the upper or
  lower half of a lever, or turn the mouse wheel. Details: [OVERHEAD_SWITCHES.md](OVERHEAD_SWITCHES.md).
- **Ready views:** captain's seat, screens, pedestal, MFD, flyPad, FCU, right seat, all displays and overhead panel on the number pad. Views you have
  stored stay. Details: [COCKPIT_VIEWS.md](COCKPIT_VIEWS.md).
- **Co-pilot callouts** (off at first; Settings, Realism): the co-pilot calls thrust set, one hundred knots, rotate and positive climb at take-off, and
  spoilers, reverse, deceleration and seventy knots after landing, also when one of them is missing. The computer's own voice speaks, so X-Plane's
  text-to-speech must be on. Details: [COPILOT_CALLOUTS.md](COPILOT_CALLOUTS.md).
- **Two monitors:** new windows and pop-ups open on the monitor with the mouse, no longer across the gap between two.
- **Sounds that never came** (with the sound pack only): the chimes of the CALLS keys, the horn at the nose gear, seat motors, folding tables,
  the evacuation horn, wipers and sliding windows.

### Your hardware

- **The aircraft says why:** when the autopilot, the autothrust, an FCU mode, the autobrake, BTV or RTO does not engage, or drops out by itself, one
  sentence on the screen and on both tablets gives the reason and what to do.
- **Autopilot panels** that send X-Plane's standard commands work the A380's FCU without any settings. For rotary switches there are 113 new commands
  that set a switch straight to a position.
- The transponder and the radio panels follow X-Plane, hardware panels and pilot clients, and no longer flip back.
- **Engine switches:** ENG 1 to 4 of a Thrustmaster Airbus quadrant move ENG MASTER and start the engines, with nothing to set up. Key B or the
  brake button of a joystick sets the parking brake completely when the aircraft stands or rolls slowly.
- The list of all commands: [HARDWARE.md](HARDWARE.md). In X-Plane's settings all of them now have readable names; search for "a380x".

### Known limits

- The aircraft holds 255.5 t of fuel (the real one 259.8 t). Set 255.5 t as maximum fuel in your SimBrief airframe too.
- The flyPad's landing calculation is our own estimate.
- All announcements and the purser's voice are silent in the public version, because the recordings are not published. The purser's answers appear as text.
- CPDLC was tried with the training mode only, not with the real networks yet.
- Throttle calibration and hardware panels were tried with simulated devices only.

## 20 December 2026

**Please read first:** this update was tested offline only (unit tests, a simulated flight bench, page tests). It has not been
flown in X-Plane yet, and the Windows version has not been run on a Windows PC. Treat the first flight as a test flight, and
keep your `Log.txt` if something goes wrong: X-Plane overwrites it at the next start.

**How to get it:** open the A380X Installer and press **Update**. X-Plane must be closed.
This update downloads about 105 MB. If you edited `fcu-calibration.ini` or `plugins/A380XDoors/door_timing.ini`, keep a copy:
the update restores the original files. If you ever saved your own autopilot gains, delete `plugins/A380XAFS/gains.ini`.

### Flying

- **Fly-by-wire and autopilot:** our own control law and autopilot, both softer than before. The up and down wiggle is gone in our tests.
- **Autoland:** the aircraft flares and stays on the centreline through the roll-out. LAND, FLARE and ROLL OUT show on the PFD.
  Pull the thrust levers to idle at RETARD. **Switch the autopilot off before you leave the runway:** until then it steers, and your pedals do nothing.
- **Take-off and engines:** FLEX no longer gives too little thrust, the take-off trim follows the centre of gravity, and the engines accelerate more realistically.

### Ram air turbine (new)

- A modelled turbine with doors under the left wing. It spins slower at lower speed.
- It comes out by itself **only in flight**, when all engines or all main electrical power are lost. RAT MAN ON (guarded) always extends it.
- At 140 kt or more it feeds the emergency network: captain's displays, engine and warning display, standby instrument, autopilot 1. Below that the batteries take over.
- To stow it on the ground: flyPad, Ground, Services, **Stow RAT**. Details: [RAT.md](RAT.md).

### flyPad

- Both tablets run FlyByWire's A380X flyPad, with extra pages for doors and slides and for announcements. Tap a dark tablet to wake it.
- Boarding and refuelling run in real time. Choose Fast or Instant on the Ground page if you don't want to wait. Real and Fast need all engines off.
- Enter your SimBrief ID in Settings. Use an empty weight of 277.0 t in your SimBrief airframe.
- The Announcements page works, but all announcements and the purser's voice are silent in the public version, because the recordings are not published. The purser's answers appear as text.
- Details: [EFB_DEVELOPMENT.md](EFB_DEVELOPMENT.md).

### Ground handling

- 39 own vehicles, with chocks and cones, made for this aircraft: stairs, catering, loaders, fuel, power, air, water and a tug. Call them on the flyPad: Ground, Services.
  X-Plane's own trucks no longer come; the jet bridges to the main deck are the airport's. Details: [GROUND_EQUIPMENT.md](GROUND_EQUIPMENT.md).

### Displays, systems and lights

- MFD: new WIND page. Vertical display: the missing waypoints are there. ND: waypoints, VOR, NDB, constraints, airports and the DIR TO line are drawn.
  The EFIS keys switch them on; they are off at the start of a flight, and WPT, VOR D and NDB replace each other.
- 233 failures to choose from; 206 of them bring an ECAM message. The ECAM control panel keys (CLR, RCL and the others) work again. Details: [FAILURES.md](FAILURES.md).
- Corrected cockpit lights and knobs, and new lamp glow on the exterior lights.
