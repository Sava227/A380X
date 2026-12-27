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
The plugin source has since been compiled; the C++ capture port has not been run on Windows yet.

Open: the captain's ND was blank on one flight with an earlier version of the helper. It could not be reproduced and the
cause is not known. If it happens again, the `State` lines in `display-host.log` show which part failed.