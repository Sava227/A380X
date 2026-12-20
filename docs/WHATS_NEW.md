# What's new

## 20 December 2026

**Please read first:** this update was tested offline only (unit tests, a simulated flight bench, page tests). It has not been
flown in X-Plane yet, and the Windows version has not been run on a Windows PC. Treat the first flight as a test flight, and
keep your `Log.txt` if something goes wrong: X-Plane overwrites it at the next start.

**How to get it:** open the A380X Installer and press **Update**. Only the files that changed are downloaded. X-Plane must be closed.

### Flying

- **Fly-by-wire and autopilot:** our own control law and autopilot, both softer than before. The up and down wiggle is gone in our tests.
- **Autoland:** the aircraft flares and stays on the centreline through the roll-out. LAND, FLARE and ROLL OUT show on the PFD.
- **Take-off and engines:** FLEX no longer gives too little thrust, the take-off trim follows the centre of gravity, and the engines accelerate more realistically.

### Ram air turbine (new)

- A modelled turbine with doors under the left wing. It spins slower at lower speed.
- It comes out by itself **only in flight**, when all engines or all main electrical power are lost. RAT MAN ON (guarded) always extends it.
- At 140 kt or more it feeds the emergency network: captain's displays, engine and warning display, standby instrument, autopilot 1. Below that the batteries take over.
- To stow it on the ground: flyPad, Ground, Services, **Stow RAT**. Details: [RAT.md](RAT.md).

### flyPad

- Both tablets run FlyByWire's A380X flyPad, with extra pages for doors and slides and for announcements. Tap a dark tablet to wake it.
- Boarding and refuelling run in real time. Choose Fast or Instant on the Ground page if you don't want to wait.
- Enter your SimBrief ID in Settings. Use an empty weight of 277.0 t in your SimBrief airframe.
- Some cabin announcements are silent in the public version. Details: [EFB_DEVELOPMENT.md](EFB_DEVELOPMENT.md).

### Ground handling

- 39 own vehicles, with chocks and cones, made for this aircraft: stairs, catering, loaders, fuel, power, air, water and a tug. They replace X-Plane's own. Details: [GROUND_EQUIPMENT.md](GROUND_EQUIPMENT.md).

### Displays, systems and lights

- MFD: new WIND page. Vertical display: the missing waypoints are there. ND: waypoints, VOR, NDB, constraints, airports and the DIR TO line are drawn.
- 233 failures to choose from, with their ECAM messages. The ECAM control panel keys (CLR, RCL and the others) work again. Details: [FAILURES.md](FAILURES.md).
- Corrected cockpit lights and knobs, and new lamp glow on the exterior lights.

### Known limits

- Values typed on the MFD's FCU backup page do nothing while our autopilot is flying.
- The aircraft holds 255.5 t of fuel; the flyPad's Fuel page goes up to 259.8 t.
- The flyPad's landing calculation is our own estimate.
