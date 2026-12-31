# Flight report and logbook

The flyPad page **Flight Report** shows the flight from stand to stand and what the landing was like: how softly the wheels
touched, and where. The logbook behind it keeps the last 200 flights.

It is quiet. Nothing pops up and nothing is said: the page waits until you open it, and after a landing the Dashboard has a
line "Last Landing" that leads to it. Nothing is sent anywhere. The logbook is a text file on your computer, without your name.

## This Flight

| | |
| --- | --- |
| From, to, flight number | from the FMS. The airports of the take-off and of the touchdown count more than the plan, so a diversion is written as it was flown |
| OUT, OFF, ON, IN | UTC: off the stand, wheels off the ground, touchdown, parked. In flight the aircraft on the line shows how much of the way is done |
| Block Time, Flight Time | OUT to IN, OFF to ON |
| Fuel Used | from OUT to IN, before that: so far |
| Take-off Roll | from where take-off thrust was set (below 40 kt) to where the wheels left the ground |
| Vertical Speed | of the wheels' first contact; of the hardest one when the aircraft bounced |
| Highest Load | within two seconds after a contact, averaged over about an eighth of a second as in an aircraft's recorder |
| Speed | indicated, at the touchdown; in brackets the difference to VAPP of the FMS |
| Headwind or Tailwind, Crosswind | at the touchdown, along and across the runway |
| Roll-out to 40 kt | from the touchdown |
| Bounces | off the runway for more than half a second and back within eight |
| The drawings | to scale: the runway from above with the main wheels' distance from the threshold, and from behind with their distance from the centre line |

Metres or feet, kilograms or pounds: as set on the flyPad. A number that is not known is "---".

| Landing | Vertical speed | Highest load |
| --- | --- | --- |
| Smooth | softer than 180 ft/min | and below 1.25 g |
| Normal | from 180 ft/min | or 1.25 g |
| Firm | from 360 ft/min | or 1.6 g |
| Hard | from 600 ft/min | or 2.0 g: "Have the aircraft inspected." |

## When a flight begins and ends

* It begins (OUT) when the aircraft moves with the parking brake released, pushed back or by itself.
* It is complete (IN) when the aircraft stands after the landing and two of these three are true: the parking brake is set, the
  engines are off, a passenger door is open.
* Touch-and-goes and full stops in between are landings of the same flight. The page shows the last one ("Last of 3 Landings").
* The next flight begins when the aircraft leaves the stand again. Until then the page shows the last one.
* It is not written into the logbook when the aircraft only taxied, was towed to another stand, crashed, or was put on the ground
  by hand (on X-Plane's map) instead of being landed. The same when it landed while the plugin was switched off (Plugin Admin):
  nobody saw how.
* When you load another flight or quit X-Plane after the landing, but before the aircraft is parked, it is written without IN.
* Paused or in a replay nothing is measured. When you move the aircraft, load it in the air or start a flight there, or when it
  took off while the plugin was switched off, the flight goes on, and the page says that it was interrupted and that some values
  may be missing.
* A saved situation that is flown to its end once more replaces its earlier entry.

The runways are those of the airport that brake to vacate has loaded. When they arrive after the touchdown (a diversion), the
drawings follow. When the runway stays unknown, or the aircraft touched the ground more than 60 m beside its centre line, the page
has the numbers of the landing without them. Where two runways cross, the way over the ground tells which one it was.

## Logbook

Twelve flights a page, the newest first; tap a flight to see its whole report. Above them: flights, block time, landings, and the
average vertical speed. **Delete Last Flight** and, in an opened flight, **Delete Flight** ask first. When there are 200 flights, a
new one takes the place of the oldest.

The file is `Output/preferences/A380X-XP12_logbook.prf`, one line for each flight, with semicolons between the columns, so a
spreadsheet reads it (semicolons and quotation marks in a flight number become spaces). Its first line has the names of the
columns; a flight looks like this:

```
1;2026-12-18;XP380;EDDF;25C;OMDB;30R;0;08:03:42;08:12:18;14:14:48;14:19:44;376;362;86000;14000;1404;154;454000;1;0;-142;1.18;...
```

It is read when the aircraft is loaded and written only while the aircraft stands, when another flight is loaded and when X-Plane
quits, never while it moves. It is written to a second file first, so a crash of the computer cannot leave half of it. A line that
is not one of ours is kept as it is. A file that is no logbook at all is left alone; the page then says that new flights are not
saved. Take the file with you to another computer to keep your logbook; delete it to begin a new one.

## For developers

| File | |
| --- | --- |
| `native/avionics/a380x_flight_report.h` | the flight, the ratings, the runway of a touchdown, the logbook and a line of its file. No X-Plane in it |
| `native/avionics/a380x_flight_report.inc` | X-Plane's numbers, the file, the tablet's part `report` |
| `native/avionics/test_part_flight_report.c` | the rules of this page, frame rates from 5 to 120, the place of a touchdown against a second calculation, broken files |
| `native/avionics/test_part_flight_report_adapter.c`, `test_flight_report_trip.h` | whole flights against a mock of X-Plane that counts every access to a file |
| `xp-kit-flypad/src/pages/FlightReport.tsx`, `TouchdownPicture.tsx` | the page and its drawings |
| `xp-kit-flypad/src/pages/Reminders.tsx`, `patches/report.mjs` | the line on the Dashboard; the texts |

**Vertical speed.** X-Plane's `local_vy` is measured along the Y axis of its scenery, which leans by half a degree 50 km from
where the scenery begins: 110 ft/min at 140 kt. So the velocity is taken along the true vertical at the aircraft, in the last frame
before the contact; in the frame of the contact the ground has already stopped it. The indicated vertical speed lags behind and
would flatter every landing.

**Place.** Metres on the WGS 84 ellipsoid from the threshold of the runway in use, right to 5 cm up to 78 degrees north and
south. A runway is straight and a parallel is not: without that the wheels would be half a metre beside their place at 50 degrees.
The main wheels are 5 m behind the position X-Plane gives.

**Speeds.** The aircraft flies when it has been off the ground for ten seconds with more than 80 kt, and has landed when it is below
60 kt after five seconds on the ground: by the airspeed or by the ground speed, because a pitot tube can be blocked and the wind can
blow with 60 kt.

**Frame.** `frame.report`, 0.2 KB, with the logbook open 2.6 KB:

| Field | |
| --- | --- |
| `state` | 0 no flight, 1 off the stand, 2 flying, 3 landed, 4 complete |
| `count` | flights in the logbook |
| `f` | this flight (or the last one): `[id, date, flight, from, runway, to, runway, interrupted, rating, numbers in the order of frp_numbers]`; `null` is not known |
| `way` | in flight: percent of the way from the take-off to the destination, -1 without a destination |
| `log` | only while the tablet shows the logbook: `page`, `pages`, `fault` (1 cannot be saved, 2 cannot be read), `minutes`, `landings`, `mean`, `last` (the newest flight) and the `rows` of the page |

| Action | |
| --- | --- |
| `report page <n>` | the page of the logbook this tablet shows, 0: closed |
| `report delete <id>` | deletes this flight. An id is never used again, so a second tablet cannot delete the wrong one |

**A saved situation** needs `frpa.r` and nothing else: plain data without pointers. Everything else is worked out anew.

**Cost.** 26 datarefs a frame and, in the air, two conversions of coordinates: 0.3 microseconds against the mock. The part of the
tablet is made when it is asked for (4 microseconds), the rows of the logbook only while it is open (50). Writing 200 flights takes
2 milliseconds, while the aircraft stands. In flight no file is opened.

**Without X-Plane.** The page check (`tools/efb_page_check.script`) flies with `adapter flight out`, `air`, `landed` or `in`, then
the vertical speed, the load, the metres behind the threshold and right of the centre line, the bounces and the runway;
`adapter flight fill 40` writes 40 flights, `adapter flight new` loads another one.

**Log.txt**, each with "A380X flight report:" in front: "landed on runway 30R, -142 ft/min, 1.18 g, 0 bounces.", "flight XP380, EDDF
to OMDB, is in the logbook.", and what is wrong with the file or with a missing dataref.
