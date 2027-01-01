# Smooth cockpit displays on Windows

**Not proven:** the shipped `A380XDisplayHost.exe` has not run on a Windows PC in this form. It is built on a Mac; its
decisions are tested there, its calls into Windows only by the compiler and by reading. Two programs it is made from were
measured on Windows, inside X-Plane: the C# helper, and the C++ helper with one picture per simulator frame.

## What was wrong

1. `A380XDisplayHost.exe` (`a380x_xpkit_host_win.cpp`) took every picture as a PNG, which the browser encoded and the
   helper decoded and rescaled, one display after the other: about 5 pictures a second on each display.
2. `xpkit_sd_publish()` sent the lower ECAM new values only every 0.25 s.

## The two ways of a picture

| | Direct | Snapshot |
|---|---|---|
| Who makes it | Windows itself (Windows.Graphics.Capture), as soon as the page has changed | The browser, as a PNG, when asked |
| Pictures a second | As many as the simulator sends new values | About 5 on each display |
| Needs | Windows 10 version 1903 or newer, a graphics driver that works | Only WebView2 |

Every display begins with snapshots and takes the direct pictures as soon as the first one comes.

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

**Together with the snapshots (above).** The queue stands between a finished direct picture and the shared memory, for PFD
and ND only. A snapshot empties it first, and before a comparison the newest picture goes to the shared memory at once, so an
old picture never follows a newer one. `XpkitPace::newest()` and `clear()` do this. The numbers in this section are Astaa16's,
measured with the helper before it could change to snapshots by itself; the joined helper has not run on a Windows PC.

## All displays stay on the graphics card

Each PFD/ND picture (7 to 10 MB, four for every simulator frame) was read back into main memory, copied twice and sent to
the graphics card again on X-Plane's main thread. Now the helper copies it into a texture that the plugin's OpenGL samples
directly (`a380x_xpkit_slots.inc`, `GL_EXT_memory_object_win32`): four textures for the PFD and ND, three for the MFD, SD and
flyPad. macOS already shares its pictures. The MFD is captured at 768 x 1024, the size of its page (shared memory version 12:
plugin and helper must be of the same build).

It is used only after the plugin has opened the textures and read a known pattern back from them. Otherwise (other graphics
card, missing extension, an older helper or plugin) the old way goes on, and Log.txt says why: `PFD-L pictures shared on the
graphics card` or `... through main memory (reason)`. `A380X_XPKIT_NO_SHARING` in Windows, with any value, turns it off.

X-Plane 12.4.4, Ryzen 7 9700X, RTX 5060, EDDF 25L, cockpit view, VSync off. Both ways in turn in the same roll (about 16 to
29 kt), six rounds of 4.5 s each:

| | Through main memory | Shared |
|---|---|---|
| Frame time, median | 26.2 ms (38 fps) | 21.4 ms (47 fps) |
| ND pictures a second | 37.8 | 45.9 |

Every round was faster, by 4.2 to 5.2 ms. The helper still needs about one processor core for the web pages. After the
helper was killed, and after the aircraft was reloaded, all displays were shared again.

### Computers with two graphics cards

Windows chooses a card for each program. On a laptop with an RTX 3080 and Intel graphics X-Plane ran on the first and the helper on
the other, so every picture went through main memory: `... (the displays are drawn by another graphics card than X-Plane)`. Now the
plugin asks OpenGL for its card and starts the helper with its number in `A380X_XPKIT_CARD` (`a380x_xpkit_card.h`). The capture and
WebView2 (`--use-adapter-luid`) both use it. When OpenGL cannot say at the start, the first refused picture starts the helper again,
once, on the right card. A card that is not there, or cannot be used, leaves the choice to Windows as before.

Ryzen 7 9700X with its own Radeon graphics and an RTX 5060, parked at EDDF, 12 s of samples of X-Plane's main thread:

| Displays drawn by | Pictures | Avionics plugin |
|---|---|---|
| Radeon (asked for with `A380X_XPKIT_CARD`) | Through main memory | 14.0 % |
| RTX 5060, as the plugin chooses | Shared | 7.3 % |

Not tested: a laptop whose screen is connected to the slower card.

### The avionics plugin below 11 % of every frame

- A lock or unlock of a picture makes X-Plane's thread wait for the driver's. All displays do it at one moment, the first draw of
  a frame, and a picture that did not change stays locked.
- The FCU and EFIS panel windows (some 4,000 dots) stay in a buffer of the graphics card while their values are the same
  (`gb_keep_begin()` in `a380x_gl_batch.h`).
- Terrain probes, the SD's values and the weather image wait or do less in a frame that is busy already
  (`a380x_frame_load.h`), for two frames at most. What the PFD and ND show is never put off.
- The helper runs its pages in at most three renderer processes, and FlyByWire's own airport map, which our layer covers, gives
  its hidden canvases back (`xp-kit-nd/oans-xwb-layer.js`). Turning Skia Graphite off saves another 200 MB, but with the airport map
  one PFD picture in ten was late: it stays on.

Same computer, every frame measured inside the plugin: all of its callbacks and draws, waits included.

| | Frames | Mean | 99 % below | Worst | Above 11 % |
|---|---|---|---|---|---|
| Rolling, airport map | 786 | 5.8 % | 7.5 % | 8.8 % | 0 |
| In the air, 49 s | 2352 | 6.2 % | 8.9 % | 11.6 % | 1 |

Display program with the airport map: 1.9 GB of memory (2.3 before) and 1.0 GB of graphics memory (1.1).

Not tested: X-Plane on AMD or Intel graphics, a restart of the graphics driver, a full flight.

**macOS** had its pictures on the graphics card already (IOSurface). Of this it has the kept panel windows (in a buffer for each,
without the ring), `a380x_frame_load.h`, the faster number texts, the MFD at the size of its page and the airport map's hidden
canvases. Written and checked on a Windows PC: the drawing path gives the same pixels there (`test_gl_keep.c` with `-DIBM=0`).
It has not been built or flown on a Mac. Plugin, helper and `nd.html` need one build, as on Windows. **Linux:** docs/LINUX.md.

## When direct pictures fail

A display changes back to snapshots by itself. `a380x_xpkit_picture.h` decides, and `display-host.log` gets one line for
each display.

| What happens | What the display does |
|---|---|
| Windows cannot do it, or `A380X_XPKIT_PNG_CAPTURE` is set | Snapshots, all displays |
| Black pictures, or quite different from a snapshot, twice in a row | Snapshots until the helper ends |
| No picture in the first 4 seconds; a call into Windows fails; the graphics driver starts again | Snapshots. New attempt after 1 second, 1 minute, then every 10 minutes |
| The page went on and no picture came (monitor off, PC locked) | The same. A new attempt is shown only when its pictures follow the page |
| The last picture of a burst was lost | The snapshot is shown, half a second later; direct pictures stay |

How it knows: the page is held still for about half a second and its picture compared with a snapshot, in squares of 16 x 16
pixels. This happens 2 seconds after the start, every 20 seconds while the display is dark, and later only when no picture
has come for a while (at most every 10 seconds for PFD and ND, every minute for the others) or the newest one is black. A
display that moves all the time is held once.

**The helper itself ends.** The plugin starts it again, as before (`a380x_xpkit_supervisor.h`). When it was lost twice in
one session of X-Plane (it ended by itself, or the watchdog ended it), all later ones take snapshots only, and Log.txt says
so in one line. The plugin sets `A380X_XPKIT_PNG_CAPTURE` for the helper alone. Who wants snapshots from the start sets this
variable in Windows, with any value.

**A page fails.** It is opened again, three times. After that a PFD or ND ends the helper, so that the plugin starts it
afresh. When the browser's graphics process fails, the browser repairs itself; before, all displays stopped until the
watchdog came.

## What a tester should look at

`display-host.log` lies beside `A380XDisplayHost.exe` in `plugins/A380XAvionics/win_x64`. Please send it together with
X-Plane's Log.txt.

```
A380X version: ... (A380XDisplayHost), started 2026-12-31 14:30
Pictures: direct from Windows, where they pass the comparison with a snapshot (Windows build 22631, NVIDIA GeForce RTX 3060)
State 14:30:31: PFD-L direct, 1042+2 pictures, 41.3 % lit; PFD-R direct, 1040+2 pictures, 41.3 % lit; ND-L direct, ...
```

A `State` line comes 30 seconds after the start, then every 5 minutes and at a normal end.

| In the line | |
|---|---|
| `direct`, `snapshots (reason)` | The way in use now, and why |
| `1042+2 pictures` | Direct pictures + snapshots since the start |
| `41.3 % lit` | How much of the display is not dark. 0.0 on a display that is switched on is a fault |
| `page not loaded` | The page never reported that it is ready |
| `plugin fetched`, `drew` | NDs only: what reached the plugin and the cockpit |

Worth a look: do PFD and ND move smoothly, does each display come on, does it still follow after the monitor was off or the
PC locked, and does the log name a display that went back to snapshots?

## How the C++ helper differs from the C# one

| | C# (measured) | C++ (shipped) | Why |
|---|---|---|---|
| Threads | Windows calls in for each picture, on threads of its own | One thread looks every 2 ms; one more for each PFD and ND only hands finished pictures over | Little to lock. One ND picture takes 0.4 ms to convert on an M1 Pro, 240 a second would be a tenth of a core |
| Graphics device | One for each display | One for all, protected for several threads | Less memory |
| Reading a picture | Waits for the graphics card | `Flush`, then asks without waiting | A busy card must not hold up the other displays. Without `Flush` the copy could lie unsent |
| Way into the shared memory | Convert, then copy | Convert straight into it (PFD and ND: through the queue) | Half the memory traffic |
| Black, wrong or old pictures | An old one: capture again, three times, then PNG. Black ones of a moving page go unnoticed | The table above | A display must not stay black |
| Values of PFD and ND | Read once for the four pages | The same (before, nine times in every round) | |
| More than 60 pictures a second (`MinUpdateInterval`) | Asked for | Asked for | Windows 11 24H2 allows 60 otherwise |
| Page that does not take its values | Opened again, three times | The same, asked 10 times a second at most | |

The order of the methods and the identifiers of the Windows interfaces were compared with public documentation
(`MinUpdateInterval` with the published bindings of other projects). A picture is marked complete by an even number that
changes only then, and `xpkit_acquire()` on Windows always uses the picture it copied.

## Build

- `tools/build_windows_display_host.py`, as part of `native/avionics/build.py --xpkit-windows`, builds the helper on a Mac
  with MinGW. The build stops when the finished program names a folder of the computer it was built on, in one-byte or
  two-byte text.
- `windows_display_host/A380XDisplayHost.cs` is kept as the reference. `build.ps1` builds it on Windows if the C++ helper
  misbehaves. It understands the same command line and the same variable.
- MinGW 14's WinRT headers define `IReference<BYTE>` and `IReference<boolean>` twice; the helper skips the unused one.
- Tests: `test_part_picture.c` (both ways, every fault of the table, colours), `test_xpkit_supervisor.c`,
  `test_windows_display_wire.cpp`, `tools/test_build_windows_display_host.py`.

## Measured with the C# program

| Display | Before | After |
|---|---|---|
| PFD | 5 a second | 54-58 a second |
| ND | 5 a second | 60 a second |
| MFD, SD | 5-6 a second | 20 a second |
| Processor, all helper processes | 1.6 cores | 3.5 cores |

These were measured without X-Plane. In X-Plane (EDDF, rolling up to 106 kt, 35-38 fps) the PFD and ND got 35-39 pictures
a second, the SD 17-19, with the binaries of build 0.2.0-alpha.20261224 and the plugin changes patched in. The numbers of the
next step are under "One picture per simulator frame".

A computer with four cores: flyPad, Settings > X-Plane Options, Cockpit Screens at 20 or 15. The page of a display is
painted, and its picture taken, only when the plugin sends new values, so the setting limits everything that follows
([DISPLAY_PERFORMANCE.md](DISPLAY_PERFORMANCE.md#the-setting)).

Open: the captain's ND was blank on one flight with an earlier version of the C# helper. It could not be reproduced and the
cause is not known. Now a display in that state goes back to snapshots, and the log says why.
