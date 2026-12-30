# Smooth cockpit displays on Windows

## What was wrong

1. `A380XDisplayHost.exe` (`a380x_xpkit_host_win.cpp`) took every picture as a PNG, which the browser encoded and the
   helper decoded and rescaled, one display after the other: about 5 pictures a second on each display.
2. `xpkit_sd_publish()` sent the lower ECAM new values only every 0.25 s.

## What changed

1. `native/avionics/windows_display_host/A380XDisplayHost.cs` is a new Windows helper. Each display has its own
   Windows.Graphics.Capture session, so the picture comes straight from the graphics card. If that is not available it
   falls back to PNG. It uses the same command line, shared memory (protocol 10 and 11), pages and log file.
   `frame_seq` changes only when a picture is complete and is never odd.
2. The helper reloads a page that fails to run, restarts a capture that no longer follows its page, and writes a `State`
   line for all displays to `display-host.log`.
3. `xpkit_sd_publish()` follows its 45 ms cycle, about 20 a second.
4. `xpkit_acquire()` on Windows always uses the picture it copied. Before, it was dropped when the helper finished the
   next one during the copy, which could hold a display up. macOS keeps the check.

## One picture per simulator frame

The ND's airport map still moved in jumps while taxiing and rolling. The pictures follow the monitor's 60 Hz, not the
simulator, and the plugin only took one that was ready early in the frame, so some frames got none and others lost one.

1. The helper keeps finished PFD/ND pictures in a short queue and hands over exactly one at each new simulator frame
   (`a380x_xpkit_pace.hpp`; the C# reference has the same queue). A picture that is always waiting is dropped, so the
   delay does not grow.
2. On Windows the plugin redraws a live PFD/ND every frame and takes the newest picture while drawing. macOS is unchanged.

Install the plugin and the helper together: the new helper with an old plugin is worse than before.

Same 22 s takeoff roll at EDDF 25L, 25 to 149 kt, captain's ND:

| | Before | After |
|---|---|---|
| Simulator frames a second | 39.5 | 38.3 |
| ND pictures shown a second | 19.2 | 38.1 |
| Frames in which the map moved exactly one step | 7 % | 99 % |
| Longest standstill | 8 frames | none |

The cost is about one simulator frame of extra delay (46 to 84 ms at 27 fps). These X-Plane numbers come from the C#
helper and the 0.2.0-alpha.20261224 plugin with the same change patched in. The PFD's rate and more than 60 fps were not
measured. `test_xpkit_pace.cpp` checks the queue at 25-50 fps.

The C++ helper was also run outside X-Plane, on a test bench that publishes states as the plugin does (11 s each).
Share of simulator frames with exactly one new captain's ND picture:

| Helper | 37 fps | 27 fps |
|---|---|---|
| C++ before | 58 % | not run |
| C++ now | 90 % and 97 % (two runs) | 100 % |
| C# now | 99 % | not run |

No picture was lost any more. The rest is updates the C++ helper skips: one thread serves all nine displays, and the
first officer's ND, served last, got 29-32 a second at 37 fps.

The packaged Windows pair (plugin built from this source, C++ helper) in X-Plane, against the pair packaged before it.
Same roll at EDDF 25L, 24 to 150 kt, 22 s:

| | Before | Now |
|---|---|---|
| Simulator frames a second | 39.0 | 38.5 |
| ND pictures shown a second | 31.6 | 38.0 |
| Frames in which the map moved exactly one step | 38 % | 98 % |
| Longest standstill | 3 frames | none |
| Position to cockpit delay, median | 60 ms | 59 ms |

A second roll after a pause gave 99 %. Not tested: more than 60 fps, a full flight.

`A380XAvionics.xpl` and `A380XDisplayHost.exe` for Windows were rebuilt on Windows, not by the macOS build; see
`windows_rebuild` in `build-report.json`. The next full macOS build replaces them and that entry.

## Build and packaging

- The shipped helper is `a380x_xpkit_host_win.cpp` again, now with the same Windows.Graphics.Capture path (one capture
  session per display window, polled every 2 ms from the main loop, BGRA -> RGBA, `frame_seq` never odd). It is
  cross-built from macOS by `tools/build_windows_display_host.py` as part of `native/avionics/build.py --xpkit-windows`,
  so there is no Windows-only step. PNG snapshots remain the fallback (API missing, no picture within 3 s, a failed
  frame, or `A380X_XPKIT_PNG_CAPTURE` set); a display that sends no picture for 2 s (PFD/ND) or 5 s gets one PNG
  snapshot and a fresh capture session at most every 10 s / 60 s.
- `windows_display_host/A380XDisplayHost.cs` (the C# version these numbers were measured with) is kept as the reference.
  `build.ps1` still builds it on Windows if the C++ port misbehaves.
- MinGW 14's WinRT headers define `IReference<BYTE>` and `IReference<boolean>` twice; the helper skips the unused one.

## Measured

| Display | Before | After |
|---|---|---|
| PFD | 5 a second | 54-58 a second |
| ND | 5 a second | 60 a second |
| MFD, SD | 5-6 a second | 20 a second |
| Processor, all helper processes | 1.6 cores | 3.5 cores |

These were measured without X-Plane. In X-Plane (EDDF, rolling up to 106 kt, 35-38 fps) the PFD and ND got 35-39 pictures
a second, the SD 17-19. Those tests used the binaries of build 0.2.0-alpha.20261224 with the plugin changes patched in.
The plugin source has since been compiled; the C++ capture port has since run in X-Plane (see above).

Open: the captain's ND was blank on one flight with an earlier version of the helper. It could not be reproduced and the
cause is not known. If it happens again, the `State` lines in `display-host.log` show which part failed.