# Display frame rate and ND resolution (2026-11-29)

This responds to GitHub issue #21: the PFD runs smoothly at first, then drops to about 3 fps after an hour. It also
covers the request for better frame rates on all displays and a sharper ND.

What the aircraft costs X-Plane, and the flyPad setting for the display rate:
[23 December 2026](#23-december-2026-the-frame-rate-of-the-simulator).

## How the displays are drawn

The PFDs, NDs, MFDs, ECAM SD and flyPads are FlyByWire's web pages. Each page runs in its own WebKit view inside
`A380XDisplayHost`. The helper:
1. applies the aircraft state the plugin publishes (shared memory);
2. takes a WebKit snapshot;
3. hands the pixels to the plugin, using zero-copy IOSurface frames on macOS.

The helper's windows are placed off-screen.

## What was wrong

- **Hidden-page throttling.** Because the windows are off-screen, WebKit treats every display page as a hidden page:
  - DOM timers are throttled, and the throttling increases the longer the page stays hidden
    (`HiddenPageDOMTimerThrottlingAutoIncreases`);
  - each WebContent process can be App-Napped;
  - rendering updates of an occluded window are deferred.

  A cockpit display is never hidden. This fits a display that is fine at first and degrades after a long time. It
  was not reproduced outside X-Plane: a 35-minute soak of the old helper without the simulator stayed steady, PFD
  49–59 fps and ND 34–38 fps.
- **Frame pacing.** The PFD/ND views polled for new state at 60 Hz. A capture taking 17–25 ms then waited for the
  next poll, so each frame lost up to 16 ms.

## What changed (`native/avionics/a380x_xpkit_host.m`)

- **Pages kept active.** Every view now turns off WebKit's hidden-page DOM timer throttling, its auto-increase and
  the visibility-based process suppression. It also sets `inactiveSchedulingPolicy = None` (macOS 14+) and disables
  window occlusion detection. The private switches are used only if WebKit has them (`respondsToSelector`). All
  five exist on macOS 26.4, and each switch applied is printed once on the helper's stderr.
- **No idle wait between frames.** When a PFD/ND frame finishes and the simulator has already published a newer
  state, the next frame starts at once.

## Measured

`tools/soak_xp_kit_displays.py` drives a real helper with a moving flight state at 60 Hz (pitch, roll, heading,
speed, altitude, position):

| Helper | ND capture | PFD fps (L/R) | ND fps (L/R) |
|---|---|---|---|
| installed (before) | 1152×1536 | 49–59 | 34–38 |
| new | 1152×1536 | 59 | 55 |
| new | **1344×1792 (now the default)** | 59 | 47 |

The ND default is now 7/4 of its 768×1024 layout (`a380x_du_scale.h`), up from 3/2: 36 % more pixels, and still
about 10 fps faster than before. These are helper-only measurements, made on this Mac without X-Plane running; in
the simulator the GPU is shared, so expect lower numbers.

## Helper recovery: the flyPad switched to the old (native) version

**Seen in X-Plane, 2026-11-29, 15:36, with the Announce page open.** The Mac had run out of disk space (X-Plane's
log: `TEX_cache: failed to write blob`; macOS was purging storage) and was short of memory. The helper's main thread
then stood still for 15 s (macOS log: its last WebKit call at 15:36:51, nothing until the kill). The plugin killed
it and restarted it three times. On the busy Mac each restart needed 11-12 s just to create its first WebKit page
(0.5 s normally). The watchdog of a *running* helper (15 s) applied to them, because the previous helper's frame
counter was not zero, so each was killed before its first frame. After three restarts in 50 s the plugin gave up
for the rest of the session: native PFD/ND and the native flyPad (the old ISCS-style tablet), although the Mac
recovered a minute later. Nothing in the Announce page itself was involved.

What changed (`native/avionics/a380x_xpkit_supervisor.h`, tested by `test_xpkit_supervisor.c`, which replays this
session; `a380x_xpkit_adapter.inc`, `a380x_xpkit_efb.inc`, `a380x_xpkit_host.m`):

| Before | Now |
|---|---|
| A restart had 15 s for its first frame | 90 s (the startup allowance), on every start |
| 3 restarts, then native until the plugin is re-enabled | 3 quick restarts (2 s), then retries after 30 s, 60 s ... every 5 min; the web displays and flyPad return by themselves |
| The budget was never renewed | 2 min of frames renew it |
| PFD/ND froze on their last frame during every restart | At most 10 s, then the native PFD/ND until the new helper's frames arrive |
| The flyPad switched to native after 1 s without a frame | After 3 s (short stalls keep the page) |
| Frames went through a 67 MB file in `/tmp`, written all the time | An unlinked, memory-only shared memory object handed to the helper as descriptor 3 (`fd:3`); no disk use, nothing left behind after a crash. The `/tmp` file stays as a fallback, and the helper still accepts a file path (tests, tools) |

Only a helper that reports it cannot run here (exit status 2-9: arguments, shared memory, protocol version, Windows
WebView2 setup) ends the attempts. The log now says `display helper delivering frames again` when it recovers.

## Not done

- **No smoothing between frames.** A display shows the state of the frame it was captured from. With the higher
  frame rate the motion is steadier, but no animation is interpolated.
- **No long run in X-Plane yet.** A flight of more than an hour is needed to confirm the fix for issue #21.
- **Logging for that check:** the plugin's `nd_profile` counters and `A380XDisplayHost` stderr (the switches
  applied) are the places to look.

# 23 December 2026: the frame rate of the simulator

## What the aircraft costs

Two samples of 5 s of the running simulator, parked, on an M1 Pro with 16 GB (macOS 26.4, X-Plane 12.4.4), before the
changes below:

| Per frame | Outside view | Cockpit |
|---|---|---|
| Frame / graphics processor | 44.6 / 44.2 ms | 53.9 / 50.7 ms |
| Share of the graphics processor: X-Plane / display helper | 96 / 2.7 % | 89 / 9.4 % |
| Main thread: flight loops of our plugins | 6.4 ms | 5.9 ms |
| Main thread: main panel (EWD, FCU, EFIS panels, clock) | 0 | 7.1 ms |
| Main thread: the other cockpit screens | 2.9 ms | 3.3 ms |
| Main thread: animation steps of the 3D objects | 2.5 ms | 3.6 ms |

On this Mac the graphics processor is the limit, so only what the display helper takes from it costs frames. On a PC
that waits for one processor core, the milliseconds of X-Plane's main thread count. The animation steps are the subject of
[OBJECT_ANIMATIONS.md](OBJECT_ANIMATIONS.md).

## What changed

| | Before | Now |
|---|---|---|
| Main panel (`a380x_avionics.c`) | 4,123 drawing blocks a frame | One batch, 135 draws. Offline 1.9 to 0.4-0.5 ms, the picture identical |
| RMP 1-3, rudder trim display | Drawn in every frame, outside too | When the picture changes, and once a second |
| ISIS | 30 pictures a second | The same, in one batch: 0.24 to 0.12 ms |
| PFD, ND and ISIS from far outside | As in the cockpit | 4 a second when the camera is more than 75 m away. Not for a screen in a window of its own |
| Display helper on the Mac, 20 pictures a second | 10.5-11.3 % of the graphics processor | 4 %. WebKit paints the PFD and ND pages with the processor, which costs about half a core more |
| Airport map on both NDs | 6-7 pictures a second, 4.5 cores | 20 pictures a second, under 2 cores, 220 MB less for each ND. FlyByWire's own map is no longer painted below ours |
| Display helper on Windows | Captured an unchanged PFD and ND again and again | Only a new picture, and twice a second in a pause |
| `XPLMFindNavAid`: 6-8 ms for each search, in one frame | 388 an hour in cruise, four in one frame; every 2 s on the ground | Four in the first frame of a flight, then none for the nearest airport. OIT, autopilot and autoland search only when the place, the frequency or the runway has changed |

The nearest airport (brake-to-vacate, airport map, pressure unit, terrain warnings) comes from the ND's list of the 64
nearest airports, filled with 512 navaids a frame. Helipads and seaplane bases are not in it: at KLAX a helipad is
nearer than the airport itself, and in Sao Paulo they fill the list. The list is made anew after a jump of more than
100 nm. Tests: `test_part_nav_scan.c`, `test_xpkit_nd_data.c`.

An airport map that finishes loading while the simulator is paused now also appears on the Mac.

## The setting

flyPad, Settings > X-Plane Options, **Cockpit Screens (pictures per second)**: Full (as delivered), 30, 20 or 15. So many
PFD and ND pictures a second, or one for every frame of the simulator when it has fewer. Full is every frame, up to 75.
(The simpler PFD and ND that stand in while the display helper does not run are drawn in every frame.)
The plugin follows it at once (`a380x_screen_rate.inc`, tested by `test_part_screens.c`). It is saved as
`CONFIG_A380X_DISPLAY_RATE` in `Output/preferences/A380X-XP12_flypad.prf`; anything but a number from 5 to 75 is Full.

The setting limits the helper too, on both systems: a page is painted, and its picture taken, only when the plugin sends new values.

| Screen | New values, thus pictures | From more than 75 m outside |
|---|---|---|
| PFD, ND | At the rate of the setting | 4 a second |
| Lower ECAM | About 10 a second on the Mac, 20 on Windows; never more often than the setting | 4 a second |
| MFD | Only when the page changes, looked at 22 times a second. The moving cursor is drawn by the plugin | The same |
| flyPad | When something on it changes. It is asked 20 times a second whether something moves by itself | The same |

What the helper needs, four displays, X-Plane closed (CPU in percent of one core):

| Pictures a second | 60 | 30 | 20 | 4 |
|---|---|---|---|---|
| Processor | 396 % | 302 % | 214 % | 53 % |
| Graphics processor | 7.4 % | 6.3 % | 4.2 % | 0.7 % |

With 60 a second asked for on a busy Mac, the new way of painting reached 45 to 53 PFD and 34 to 38 ND pictures, the old
one about 55 and 45. Below about 40 there is no difference.

### The lower ECAM on the Mac

It had 4 pictures a second, which jumped. What the helper with its WebKit processes needs for it (M1 Pro, X-Plane closed,
the other displays standing still, percent of one core; the first column is the helper without any new SD picture):

| Page, all values moving | 0 | 4 a second | 10 a second | 20 a second |
|---|---|---|---|---|
| CRUISE | 24 | 21 | 25 | 34 |
| ENGINE | 18 | 23 | 39 | 59 |
| F/CTL | 19 | 26 | 43 | 65 |

The graphics processor takes at most 2 %. Making the values takes the plugin 0.13 ms each time. So the Mac gets about 10 a
second instead of 4, for 0.04 to 0.17 of a core more. How smooth that looks has to be seen in the cockpit. Windows keeps 20, the rate that was measured there
([SMOOTH_DISPLAYS_WINDOWS.md](SMOOTH_DISPLAYS_WINDOWS.md)). A key of the ECAM panel is answered at once.

## How to measure again

- **In the simulator:** `python3 tools/gpu_share.py` shows how much of the graphics processor X-Plane and the display
  helper take (Apple silicon). For the frame itself: `sim/time/gpu_time_per_frame_sec_approx` and X-Plane's own frame
  rate display. Same place, weather and view before and after.
- **On any pilot's computer:** flyPad, Settings > X-Plane Options > Frame Rate Test (docs/FRAME_RATE_TEST.md). Its line in Log.txt
  and in the report has the numbers.
- **The helper alone,** X-Plane and browsers closed: `python3 tools/soak_xp_kit_displays.py <folder with A380XDisplayHost
  and xp-kit> --rate 20 --shared fd --minutes 1 --interval 10 --output soak.jsonl`, and `tools/gpu_share.py` beside it.
- **With the airport map:** set `mode=3, range=0, zoom=2` in both entries of `state['nav']['controls']`, and start with
  `A380X_PYTHON=/nothing` in the environment: the map then has no buildings. With Python the reader asks OpenStreetMap
  for the buildings of an airport it has not seen before and saves them in X-Plane's `Output/caches`.
- **Main panel:** `tools/panel_batch_pixels.c` draws it in random states directly and in one batch, compares every pixel
  and times both. Run it after every change of the EWD, FCU, EFIS panel or clock drawing.

## Not known yet

- X-Plane has not been started with these changes. The "before" values were measured in the simulator or with the helper
  alone, the "now" values only outside the simulator. How many frames a second it gains there is an expectation.
- The Windows helper was compiled on a Mac; its data format and its choice between two ways of taking pictures were
  tested there. Nobody has run it on Windows ([SMOOTH_DISPLAYS_WINDOWS.md](SMOOTH_DISPLAYS_WINDOWS.md)).
- Looked at and left alone: the weather radar sweeps without a pause (0.25 ms a frame). Its picture does not move with
  the aircraft between two sweeps, so a pause would let it lag behind in a turn.
