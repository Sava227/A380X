# Airport map: the reader

The NDs draw an airport map in the range **ZOOM** (OANS). It is made from X-Plane's own scenery. This page is about the part
that reads the scenery. How the map looks and works is in [ND_TERRAIN.md](ND_TERRAIN.md).

## For pilots

- The map works on every Mac. Nothing has to be installed for it.
- Only the **buildings** need Python 3 on a Mac, because they come from OpenStreetMap. The map does not wait for them: they
  appear a few seconds later. STATUS says `BUILDINGS  READING`, then their number, `NONE`, or `NONE (NEEDS PYTHON 3)`.
  Python from python.org, from Homebrew or with Apple's developer tools is found by itself.
- On Windows the aircraft brings its own Python. The map and its buildings come together there.
- The aircraft shows the nearest airport. If that is a heliport or a seaplane base, it shows the next airport within 20 NM.

When there is no map, the ND says why, in amber:

| Text on the ND | What it means | `DISPLAY AIRPORT` reads it again |
|---|---|---|
| `NOT IN THE SCENERY` | No scenery pack that is switched on has this airport, or its drive is not connected | no use |
| `NO RUNWAY IN THE SCENERY` | A heliport or a seaplane base | no use |
| `TOO LARGE TO READ` | Beyond the limits below (Mac). No real airport comes near them | no use |
| `SCENERY CANNOT BE READ` | A scenery file is there but cannot be opened, for example without permission | yes |
| `READING TOOK TOO LONG` | More than 60 seconds (Mac) | yes |
| `MAP READER FAILED` | Anything else | yes |

- Every reason is also one line in `Log.txt`: `A380X xp-kit: Airport map ZZZZ: in no scenery pack`.
- The aircraft never tries again by itself. It would fail again, and every try takes a processor for seconds. When both NDs
  ask for the same airport at the same time, one try is the answer for both (Mac).
- If you choose an airport that cannot be shown, the map that was there comes back, with the reason for four seconds.
- When the ND says `DISPLAY AIRPORT TRIES AGAIN`, the key is set to that airport. Choose another one, and the text goes away.

## How it works

| | Mac | Windows |
|---|---|---|
| Finds the airport | `native/avionics/a380x_airport_block.h` (C) | `tools/nd_airport_preview.py` |
| Makes the map | `native/avionics/xp-kit-nd/airport-reader.js` in JavaScriptCore, a part of macOS | `tools/nd_airport_preview.py` |
| Started by | `a380x_xpkit_airport.inc`: the display helper starts itself as `A380XDisplayHost --airport` | `a380x_xpkit_host_win.cpp`: `python.exe airport_worker.py` |
| Buildings | `airport_worker.py --buildings`, later and on its own | with the map |

- The reader is a **process of its own** on the Mac. Only a process can be stopped when it takes too long or too much
  memory, and neither its memory nor a crash stays with the displays.
- It runs with the normal priority. With a lower one, two seconds become a minute when the simulator uses all processors.
- The display helper keeps four maps, and so does each ND's page. A map goes to the page as text and through `JSON.parse`.
  As a piece of script the page took three to five times as long, and it draws nothing meanwhile.
- `A380X_PYTHON` (environment variable) names the Python for the buildings. A path that does not exist means: no Python.
  That is how to try the aircraft as a Mac without Python has it.
- Python from python.org has no certificates until its user runs an extra step, and its requests fail. So every Python gets those
  of macOS (`SSL_CERT_FILE=/etc/ssl/cert.pem`), if nothing else is set.

### Which airport is taken

The first scenery pack in the order of `scenery_packs.ini` that has the airport **with a runway**. A pack with only its name
(static aircraft, vehicles) is passed over. Two airports of X-Plane's file can have the same code, so the best one is taken:

1. its ICAO code and X-Plane's own code are both right,
2. its ICAO code is right,
3. its ICAO code is right, but the airport is closed (`[X]`),
4. only X-Plane's own code is right,
5. only the local code is right, and no other pack has a better one. Example: a Dutch heliport has Adelaide's code YPAD.

### Limits

| | |
|---|---|
| Time | 60 s. X-Plane's largest airports need one to four, on a busy Mac. A disk that gives 10 MB a second needs 40 |
| Memory | 400 MB. X-Plane's largest airports need less than 60 MB |
| Rows of one airport, and its finished map | 16 MB each. The largest are 1.3 MB and 4.3 MB |
| Reader whose displays are gone | ends when it wants to answer, after two minutes at the latest |

These are the limits on the Mac. A reader that cannot be ended, because a disk gives no answer at all, is left behind: the ND gets its
text in time, and other airports are read meanwhile. Windows ends its reader after 60 s too, with the buildings in that time, or at
16 MB of map; the ND then says `MAP READER FAILED`.

A row that cannot be right (no number, a place off the earth, a runway longer than 20 km) is left out, not the whole map.

## Changing something

**What changes in one reader changes in the other.** `native/avionics/test_airport_reader.py` runs in every Mac build and
compares both, value by value: not nearly the same numbers but the same bits.

- `test_data/airports/*.dat`: 20 invented airports, each with its own difficulty (holes, curves, displaced thresholds, date
  line, south pole, closed and shared codes, broken rows, old text encodings).
- 60 random airports, the same ones in every run. In every third one rows are damaged.
- the numbers and tables of both readers, and how they round halves,
- an airport across the edge of the pieces in which the file is read, every kind of line end and blank,
- the search alone with the compiler's checks for memory and arithmetic, on a disk that fails, and while the file is replaced,
- the display helper itself: without Python, with one that cannot be started, with one that has buildings, what it gets
  for its request, and that one failed try is the answer for both NDs.

```sh
python3 native/avionics/test_airport_reader.py                                   # builds a helper by itself
python3 native/avionics/test_airport_reader.py <A380XDisplayHost> <X-Plane> 60   # and 60 real airports, and all custom sceneries
cd tools && python3 -m unittest test_nd_airport_preview                          # the Python reader alone (Windows)
cd tools && python3 -m unittest test_windows_airport_reader                      # how the Windows helper runs it, on any system
node native/avionics/test_oans_cover.mjs                                         # what the page says and asks when there is no map
```

When you write in both readers: the same operations in the same order, `sqrt(x*x + y*y)` and not `hypot`, no `**` and no
`sum()` with fractions, Python's rounding (a half goes to the even digit), and a `Map` where Python has a dictionary.

## What was measured

The ten airports with the most rows in X-Plane's file, one after the other on a busy Mac (Apple M1 Pro, load 35, Python 3.9.6).
Seconds until the reader has the map, in brackets the seconds of processor time, then the memory in MB. No buildings, no network.
The new reader ran twice, and the better run counts.

| | New reader | MB | Python, as it is now | MB | Python before | MB |
|---|---|---|---|---|---|---|
| LTFM Istanbul | 1.4 (0.8) | 49 | 4.6 (1.7) | 64 | 24.5 (8.5) | 60 |
| ZGGG Guangzhou | 3.7 (2.3) | 56 | 8.4 (3.1) | 66 | 48.3 (14.6) | 62 |
| KDTW Detroit | 2.5 (0.7) | 42 | 6.3 (1.6) | 61 | 16.0 (4.5) | 56 |
| LFPG Paris | 2.8 (1.1) | 48 | 3.5 (1.4) | 63 | 16.1 (8.6) | 73 |
| RKSI Seoul | 2.1 (1.4) | 39 | 3.3 (2.1) | 55 | 12.9 (10.1) | 59 |
| ZBAD Beijing Daxing | 1.1 (0.9) | 37 | 2.5 (1.9) | 57 | 11.0 (7.8) | 54 |
| ZSPD Shanghai | 1.8 (1.4) | 38 | 6.4 (2.7) | 63 | 34.7 (10.8) | 62 |
| KORD Chicago | 2.9 (0.8) | 51 | 5.2 (1.7) | 57 | 23.9 (7.3) | 61 |
| KMIA Miami | 2.8 (1.0) | 39 | 8.6 (2.7) | 54 | 29.4 (10.1) | 52 |
| ZUCK Chongqing | 2.4 (1.7) | 39 | 5.6 (2.6) | 58 | 26.9 (10.1) | 58 |
| **all ten** | **23 (12)** | up to 56 | **54 (22)** | up to 66 | **244 (92)** | up to 73 |

- **The same result:** all 38,886 airports of X-Plane 12's own file (31,281 maps, 7,605 without a runway, 101.7 million values) and 16
  installed scenery packs, and not one value differs. For all of them Python took 529 s and the new reader 47 s.
- **The displays:** the longest pause of an ND while the map of Paris arrives was 87 to 133 ms, before 230 to 261 ms. A normal ND had
  pauses of 62 to 97 ms on the same busy Mac.
- **What it costs otherwise:** nothing is read while no ND is in the range ZOOM. A map that is shown costs what it did before.
  The page of an ND keeps four maps. After X-Plane's 50 largest airports one after the other it needed 180 MB (130 to 145 before
  the first one). When every map stayed for the rest of the flight it was 330 MB, and 4 MB more with each airport. Both
  numbers are those after WebKit's clean-up. Between two of them a page can have 200 MB more for a while.

## Not done

- Heliports are read one by one until an airport comes, with about a second of processor time each. Above a city with many
  of them the map comes late (54 heliports in Los Angeles) or not at all (in São Paulo the 64 nearest are all heliports).
  Before the change such a place never had a map.
- The buildings of a Mac without Python. They need a request to OpenStreetMap and its answer cut to the airport.
- A map from scenery that X-Plane itself does not have as an airport.
- Brake-to-vacate has its own search for the airport's runways (`a380x_xwb_btv_adapter.inc`) and takes the first airport with a
  code. For the 54 codes that two airports share, that can be the wrong one of the two.
- Not yet seen in the simulator.
