A380X FOR X-PLANE 12 - OPEN BETA

A free Airbus A380-842. The model, the displays, the flyPad and many of the system rules come from FlyByWire's A380X. The
flight controls, the autopilot, the ground vehicles and the X-Plane side are our own. It is not made or approved by Airbus,
FlyByWire or Laminar Research, and it is not for real flying. What is new: changelog.txt in this folder.

INSTALLING BY HAND

1. Windows: right-click the zip before you unpack it, Properties, tick Unblock, OK. Otherwise Windows may block the plugins.
2. X-Plane must be closed. If X-Plane 12/Aircraft has an A380X-XP12 folder already, move it out of the Aircraft folder. Never
   unpack over it. Your own liveries and A380X-XP12_prefs.txt (your views) can be copied back from it afterwards.
3. Put this folder into X-Plane 12/Aircraft. It has to keep the name A380X-XP12.
4. Mac: open Terminal, type  xattr -cr  and a space, drag this folder into the window and press Return. This removes the mark
   that macOS gives to every download. If macOS says that a plugin cannot be opened or checked, press Done, never Move to
   Trash, close X-Plane and do this step again.

Later versions: the A380X Installer, github.com/Sava227/A380X, folder installer/download. It takes over a folder that you put
there by hand: press Update, and it loads only the files that changed. Your liveries, views and settings stay.

WHAT YOU NEED

- X-Plane 12.4 or later. Tested with 12.4.4 on a Mac; less often on Windows. Not for X-Plane 11, and not for Linux.
- Mac: macOS 11 or later, Intel or Apple. Windows: 10 or 11 (64-bit) with Microsoft Edge WebView2. Windows 11 has it; for
  Windows 10 it is a free download from Microsoft. Without it the displays are simple and the flyPad is an old one.
- A graphics card with more than 8 GB. With less: choose the 2K textures in the A380X Installer.
- 16 GB of memory or less: load the A380X with "- no cabin" at the end of its name. It is in the same folder.
- No other plugin. FlyWithLua is not needed. Take other throttle scripts out of X-Plane.

THE FIRST FLIGHT

1. Load the aircraft at a gate with the engines off. It starts cold and dark.
2. Overhead panel: BAT 1, ESS BAT, BAT 2 and APU BAT on. Tap the dark flyPad beside your seat. It wakes up.
3. flyPad, Settings, Sim Options, Throttle Detents: calibrate your thrust levers once. If they do not match the detents, the
   autothrust and FLEX cannot work.
4. In a hurry: flyPad, Presets, READY FOR TAXI. It starts everything, engines too. In your own time: follow
   docs/COLD_AND_DARK_TO_TAXI.md on GitHub.
5. MFD, INIT: flight number, FROM, TO, cost index and cruise level. Then departure, route, arrival, fuel and T.O PERF. With a
   SimBrief ID in the flyPad's settings most of it comes by itself.
6. flyPad, Ground: fuel, passengers, jet bridges to both decks (switch the beacon off first) and pushback. Real and Fast
   loading need all engines off.

Number pad 0 to 9: ready cockpit views. A click on a PFD or on the engine display opens it in a window of its own.
Keys and joystick buttons: in X-Plane's settings, search for "a380x". Worth a button:
  a380x/xp12/fcu/ap_disconnect  autopilot off        a380x/xp12/fcu/athr_disconnect  autothrust off

flyPad, Settings, X-Plane Options:
- Cockpit Screens: fewer pictures per second if your computer is slow
- Passenger Cabin: Only Inside gives more frames per second in outside views
- Frame Rate Test: measures in less than a minute what these two give on your computer
- Head Shake and Taxi Camera: on, off or how much

KNOWN LIMITS

- This is a beta: expect faults, and save your flight (flyPad, Presets, Situations). The version before it was flown on a
  Mac; what is new since then was tested without X-Plane only. changelog.txt says what that is.
- FlyByWire's own systems program and recordings, and Laminar's A330 sounds, are not in this folder, because nobody may pass
  them on. Our plugins compute the systems, the engines, the wind and the switches. Announcements are silent. The installer
  adds the A330 sounds (rain, doors, tyres) from your own X-Plane.
- Switches that FlyByWire marks INOP move, but have no system behind them.

IF SOMETHING IS WRONG

- flyPad, Settings, About, Aircraft Check: a row with "Look here" says what to do. Often that is all.
- Damaged or missing files: A380X Installer, Repair.
- Still wrong: press Write Report on that page. Without a flyPad: X-Plane's Aircraft menu, Write Fault Report.
- Take the files out of the X-Plane 12 folder before you start X-Plane again: Output/A380X-XP12_report.txt and Log.txt. If a
  screen stays dark or stands still, also display-host.log in plugins/A380XAvionics/mac_x64 or win_x64 of this folder. The
  report holds no names, codes or folders; Log.txt names the folders of your computer, perhaps with your name in them.
- Say what you did, what you saw and what you expected, and add the files. A picture helps.
- Report it at github.com/Sava227/A380X, Issues. More about it: docs/REPORTING.md on GitHub.

LICENCES

Free and non-commercial: this aircraft may not be sold. Model: FlyByWire Simulations, CC BY-NC 4.0. Code: FlyByWire and this
project, GPL-3.0. Aircraft file: from mSparks' 747-400, CC BY-NC-SA 4.0. All the rest, and where the source is: folder
licenses.
