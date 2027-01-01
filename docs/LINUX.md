# Linux

Nobody has flown the aircraft on Linux yet. This is the source side of it: the plugins can be built for Linux, and they have
the same savings in time as on Windows and macOS. No Linux build has been run in X-Plane; treat the first one as a test.

## Build

    python3 tools/build_linux.py --sdk <X-Plane SDK> --install <aircraft folder>

`--install` adds a folder `lin_x64` beside `mac_x64` and `win_x64` of each plugin. The script's first lines name the packages
it needs. It builds all seven plugins: A380XAvionics, A380XAFS, A380XAileronDatarefs, A380XDoors, A380XGround, A380XOIT and
A380XTrim. A380XWasm is not among them.

## What is different

There is no display helper for Linux, the program that shows FlyByWire's web pages on Windows and macOS. The plugin draws
every screen itself, as it does elsewhere when the helper cannot run:

| | Linux |
|---|---|
| PFD, ND, E/WD, ISIS, MFD, SD, FCU | drawn by the plugin |
| Airport map (OANS) on the ND | missing, it is a web page |
| flyPad | the plugin's own simpler pages |
| PDF charts | missing, as on Windows: PNG or JPG |

This also means that the display helper's memory (about 2 GB on Windows with the airport map) is not used.

## A display helper later

It would be a third one beside `a380x_xpkit_host.m` and `a380x_xpkit_host_win.cpp`, with a web view that draws out of sight
(WPE WebKit or CEF) and the shared memory of `a380x_xpkit_shared.h`. Its pictures can stay on the graphics card as on Windows:
the plugin's side is `GL_EXT_memory_object_fd` in place of `GL_EXT_memory_object_win32` (`a380x_xpkit_slots.inc`).

## What was checked

On a Windows PC only: every C file of the seven plugins goes through a compiler with the Linux branches on and stand-ins for
two missing headers, and the drawing path that Linux and macOS share gives the same pixels as the usual one on a real graphics
card (`test_gl_keep.c` with `-DIBM=0`). Not checked: the C library part of `a380x_portable.h`, linking, and everything in flight.
