# Cockpit views

Sixteen places in the cockpit are ready: one key, and you see what you want to work with. They are X-Plane's own quick looks, so
nothing has to be installed and nothing moves your view by itself.

| Key | View | You see |
| --- | --- | --- |
| Number pad 0 | Captain | the window from the captain's seat, with PFD and ND below. This is the view for flying |
| Number pad 1 | Captain PFD and ND | both screens, large |
| Number pad 2 | Pedestal | from the keyboards to the parking brake: thrust levers, radio panels, speed brakes, flaps, trim |
| Number pad 3 | Captain MFD and keyboard | the MFD, with keyboard and trackball below |
| Number pad 4 | Captain flyPad | the tablet beside the captain |
| Number pad 5 | FCU | the panel below the window with the EFIS panels of both sides |
| Number pad 6 | First officer | as 0, from the right seat |
| Number pad 7 | All displays | FCU, all eight large screens and the standby instruments |
| Number pad 8 | Overhead panel front | lights, signs, APU, anti ice, ENG START, cabin pressure, air, electricity, fuel |
| Number pad 9 | Overhead panel rear | hydraulics, engine and APU fire, ADIRS, radio panel 3, RESET and maintenance |
| no key | 10 Observer | the whole cockpit from the third seat |
| no key | 11 First officer PFD and ND | |
| no key | 12 Radio panels and ECAM panel | both radio panels, ENG MASTER, ECAM panel, weather radar and TCAS, speed brake, flaps |
| no key | 13 First officer MFD and keyboard | |
| no key | 14 First officer flyPad | |
| no key | 15 Centre panel | standby instruments, engine display, landing gear lever, auto brake, brake pressure, clock |

**A key for 10 to 15**, or another key when your keyboard has no number pad: X-Plane, Settings, Keyboard (or Joystick), and
search for `quick_look`. The number at the end of the command is the number in the table: `sim/view/quick_look_12` is the view
with the radio panels. X-Plane's own description counts from 1, so it calls this one "location #13".

**Number pad 0, 1, 5 or 7 moves the rudder or the trim?** Then you have X-Plane's key set "FSX", which uses these four for that. Give
`quick_look_0`, `quick_look_1`, `quick_look_5` and `quick_look_7` other keys in the same way.

**A view of your own:** go there, then press Ctrl and the key of the number pad (`sim/view/quick_look_0_mem` and so on). It takes the
place of the ready one. 16 to 19 are free.

**Field of view:** the views are made for 60 to 75 degrees (X-Plane, Settings, Graphics, on a 16:9 screen). With more you see more around
the edges and everything is smaller. On a very wide screen (21:9) take 80 to 90 degrees.

**X-Camera:** its list for this aircraft has the same sixteen views.

## Where they come from

X-Plane keeps quick looks in `A380X-XP12_prefs.txt` in the aircraft folder, one file for each aircraft file. The A380X Installer adds the
views to it after an install or update. **A number under which you have stored a view stays yours**; only free numbers are filled. An
X-Camera list that you have changed is not touched either.

With the SkunkCrafts updater your file stays as it is and gets no new views. Use the tool below, or delete `A380X-XP12_prefs.txt` and
press Repair: then you have the ready views, without your own.

By hand, with X-Plane closed (it writes the file when it ends):

```
python3 tools/quick_views.py "<X-Plane 12>/Aircraft/A380X-XP12"            add them
python3 tools/quick_views.py "<X-Plane 12>/Aircraft/A380X-XP12" --check    only look
```

To get a ready view back after you have stored your own: delete the twelve lines `_iql_..._<number>` from the file and run the tool or the
installer's Update again.

## For maintainers

- The table `VIEWS` in `tools/quick_views.py` is the only source. After a change: `python3 tools/quick_views.py --header
  installer/core/a3i_views.h`, then run the tool on the aircraft folder that is published. `tools/test_quick_views.py` calculates where every
  screen and panel lies in the picture and fails when something the view promises is outside with a field of view of 60 degrees.
- Places are metres from the aircraft's centre of gravity: right, up, back. In the cockpit objects (x to the left, y up, z forward) that
  is (-x, y + 0.85344, 4.8768 - z). Whoever moves the centre of gravity in the aircraft file moves all views.
- The installer's part is `installer/core/a3i_views.c`; it follows the same rules as the tool.
