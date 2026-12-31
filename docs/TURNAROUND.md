# The turnaround at one press

One press does what otherwise takes the buttons of three pages: bridges or stairs, power, air, cleaning, catering, fuel, water, cargo and
passengers, in the order of a real stand. Written on 24 December 2026, tested offline, **not yet seen in X-Plane**.

## For pilots

flyPad, **Ground > Turnaround**.

| Button | |
| --- | --- |
| **Departure** | prepares the aircraft: everybody comes, fuel, cargo and passengers are loaded, everybody leaves, the doors shut. The last line is *Ready for pushback* |
| **Arrival** | bridges or stairs, power and air come, passengers and cargo leave. Press it when you like after landing: it waits, and says for what |
| **Stop** | nothing new begins, loading halts, what is outside stays there. Departure or Arrival goes on from there |

Both need a parked aircraft: standing, engines and beacon off, parking brake or chocks set, no tug, EMERGENCY OPS off. Two things stay your
own: the buttons EXT 1 to 4 overhead when the ground power is there (AVAIL), and the tug on the page Pushback.

For a key or a joystick button: `a380x/xp12/turnaround/departure`, `a380x/xp12/turnaround/arrival`, `a380x/xp12/turnaround/stop`.

### The numbers

With a SimBrief plan (Dashboard, *Import SimBrief Data*) its block fuel, passengers, bags and freight are loaded. **My targets** takes what you
have set on the pages Fuel and Payload instead; without a plan these are always used. The page says which numbers it takes, and of which
flight: after a landing load the plan of the next flight first. A plan with more passengers or cargo than there is room for is cut to what
fits. Numbers that are too heavy for the aircraft, or more fuel than the tanks take, are refused with a sentence.

Who and what is on board already stays there; only the difference comes or goes. So press Arrival after a flight before the next Departure, or
the last passengers fly once more: a line under the buttons reminds you.

### What happens in a departure

1. Jet bridges, where one can come to the aircraft, otherwise the stairs; neither when nobody has to get in or out. Ground power and air
   conditioning with them.
2. When the first bridge or the stairs are there: cabin cleaning, loaders, catering, fuel truck, water and lavatory trucks. Cleaning,
   catering and water are left out when passengers are on board already.
3. Fuel and cargo are loaded meanwhile. Passengers board when the cabin is clean and the catering is done, only through open doors with a
   bridge or stairs.
4. A truck that is done leaves; those that are still there at the end leave together with bridges, stairs and air, and the doors shut. Ground
   power stays until the tug comes.

With everything on board already one press only clears the stand and shuts the doors.

At the speed **Real** a full aircraft with 484 passengers needs about 55 minutes with three bridges and 61 with the stairs, an arrival about
30. A plan with 412 passengers: 50 minutes. **Fast** needs about 11 minutes, **Instant** 2: vehicles and bridges keep their own speed. The
two switches on the page are the ones of the pages Fuel and Payload. For comparison: Airbus gives 90 minutes for arrival and departure
together. When nobody can say how long it takes, the page shows no time.

**Ready at** (only with a plan that has an off-block time): the work begins so late that the aircraft is ready 5 minutes before that time.

### Your own press always counts

* A service you send away is not called again; the list then says *sent away by hand*. Call it again and the work goes on.
* What you have called before is taken as it stands there. A truck you call back stays until the end.
* Boarding or refuelling that you stop stays stopped. Boarding that you begin yourself does not wait for cleaning and catering, but for a
  door with a bridge or stairs.
* A newer SimBrief plan or another fuel target during the work counts at once, also while everybody is leaving. The Payload page takes other
  passengers or cargo only while nobody boards: press Stop, set them, press Departure.
* A load for the next flight that you set before or during an arrival is kept until everybody is off.

### When it stops by itself

| Sentence | What to do |
| --- | --- |
| Turnaround stopped: an engine runs (the beacon is on, the aircraft moves, the pushback tug is called, EMERGENCY OPS is on) | end that, press again |
| Turnaround stopped: no jet bridge comes, and there is no room for stairs | see [JET_BRIDGES.md](JET_BRIDGES.md), or park somewhere else |
| Turnaround stopped: no open door has a bridge or stairs | nobody could get in or out for 5 minutes: call them, open their doors, press again |
| Turnaround stopped: nothing went on for 10 minutes | should never come; press again |
| Not ready: fuel (cargo, passengers) not at the planned numbers. Press Departure to go on | something was stopped or sent away; the vehicles stay until it is done |
| Stopped: passengers (cargo) still on board. Press Arrival to go on | the same after a flight |
| Not ready for pushback: a door is still open (or what still stands at the aircraft) | shut it, or send it away |
| Too heavy: .. at take-off, .. are allowed | the new plan or targets are too much: lower them, press again |
| Ready for pushback. Your last targets are not loaded | you changed them when you had already begun to start. Beacon and engines off, press Departure again, or go without them |

While everybody leaves you may already start: beacon, engines and tug no longer stop it, only rolling away and EMERGENCY OPS do. The list
stays on the page until the aircraft moves or you go on by hand. A new flight or a loaded situation switches the turnaround off; what stands
at the aircraft then is taken over at the next press. X-Plane's `Log.txt` has the begin with its numbers and the end, in lines that begin with
"A380X turnaround:".

## For maintainers

| File | |
| --- | --- |
| `native/avionics/a380x_turnaround.h` | when what is ordered, the times, the list, the sentences. No X-Plane in it |
| `native/avionics/a380x_turnaround.inc` | the X-Plane side, part of `a380x_efb.c`: what it sees, the orders, the part `turn` of the page, the commands |
| `xp-kit-flypad/src/turnaround.tsx`, `patches/turnaround.mjs` | the page |
| `test_part_turnaround.c` | the rules on a small stand, with 600 random games |
| `test_turnaround_tablet.h`, `test_turnaround_pilot.h` | the same with the whole tablet behind it. The second plays an awkward pilot who compares every sentence with what stands there, and 30 random games |

* **It only decides when.** Every order goes through the function of its button (`fp_service`, `fp_refuel`, `fp_board`, `efb_door_go`), with
  their vetoes; a refusal of theirs is the note of the step. Two things are its own: which doors passengers may use while it works
  (`turn_doors`, asked by `fp_boarding_doors`), and that passengers or cargo wait (`FP_NO_PAX`, `FP_NO_CARGO` of `fp_cabin_step`).
* **Vehicles start only while no other one drives**, all that are due together: their ways cross, and only those that start in the same moment
  keep clear of each other. Bridges are not counted, the vehicles have places beside them.
* **Every wait ends:** the constants `TA_.._S`. Waits for bridges count the seconds of the clock, because bridges do not hurry with the time
  acceleration.
* **Whether a bridge can come** (`turn_bridge`) is known from openSAM, or from the airport's data as soon as they are read; until then it waits
  `TA_LOOK_S`. Only a door that the bridges' follower knows to be served counts for the passengers. Where nobody can tell (no airport data), a
  door counts that the pilot has opened himself, once the bridge has had its time.
* Times: `TA_CLEAN_S`, `TA_WATER_S`, `TA_CATER_S`, `TA_TROLLEY_S`, `TA_TROLLEYS`, from the turnaround charts of Airbus' planning manuals for
  the A340-600 and A350-900 (45 trolleys for 319 passengers, 5 min to get ready, 1.5 min a trolley, 60 l of water a minute), for three
  catering trucks. The chart of the A380 itself was not to be found on the web.
* To the page goes `frame.turn`: `phase` 0 off, 1 waits, 2 works, 3 clears the stand, 4 ended; `mode` 0 departure, 1 arrival; `good`; `text`;
  `left` seconds or -1; `takes` [departure, arrival] seconds if it were pressed now; `plan` 1 plan, 0 targets; `flight`; `num` [fuel or null,
  passengers, cargo] in kg; `cut`; `deny`; `at`; `off`, `ready` times; `hint` the reminder after a flight; `rows` [title, state, percent,
  seconds, note], state 0 later, 1 runs, 2 done, 3 stopped, 4 not possible or not needed. It sends `turn depart`, `turn arrive`, `turn stop`,
  `turn plan 0|1`, `turn at 0|1`.
* Nothing is saved. Off it costs 1.5 us in each of a tablet's four frames a second, at work 7 us, and 0.2 us in every frame of X-Plane (CPU time,
  measured offline without X-Plane's own calls).
