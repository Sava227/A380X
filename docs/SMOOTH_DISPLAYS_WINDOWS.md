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

## Build and packaging: needs a step by hand

- Run `windows_display_host/build.ps1` on Windows 10/11. It uses the C# compiler that is part of Windows, no SDK.
- Put the resulting `A380XDisplayHost.exe` into `plugins/A380XAvionics/win_x64/`. **`tools/build_windows_display_host.py`
  still builds the old C++ helper**, and a package made with it has the choppy displays again.
- `version.txt` is built into the helper. It must hold the version of the plugins it ships with, otherwise the plugin
  reports files from different versions.
- Point 4 is only meant for the new helper.
- The files under `output/` are not rebuilt by this change.

## Measured

| Display | Before | After |
|---|---|---|
| PFD | 5 a second | 54-58 a second |
| ND | 5 a second | 60 a second |
| MFD, SD | 5-6 a second | 20 a second |
| Processor, all helper processes | 1.6 cores | 3.5 cores |

These were measured without X-Plane. In X-Plane (EDDF, rolling up to 106 kt, 35-38 fps) the PFD and ND got 35-39 pictures
a second, the SD 17-19. Those tests used the binaries of build 0.2.0-alpha.20261224 with the plugin changes patched in.
**The plugin source here has not been compiled yet.**

Open: the captain's ND was blank on one flight with an earlier version of the helper. It could not be reproduced and the
cause is not known. If it happens again, the `State` lines in `display-host.log` show which part failed.