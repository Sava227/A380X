# Display frame rate and ND resolution (2026-11-29)

This responds to GitHub issue #21: the PFD runs smoothly at first, then drops to about 3 fps after an hour. It also
covers the request for better frame rates on all displays and a sharper ND.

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
