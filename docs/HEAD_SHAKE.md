# Head shake

In the 3-D cockpit the pilot's head moves a little with the aircraft: on the runway, under the brakes, at touchdown, in
rough air and in a buffet. It is small on purpose: the A380 weighs up to 575 t. 1 mm is about two pixels on the main panel,
0.04 degrees about one pixel outside (1920 pixels wide, 75 degrees).

## What moves the head

At the setting Normal. "rms" is the usual size of a continuous shake, "peak" the largest value of a single movement.

| When | What the head does |
| --- | --- |
| Taxi, take-off roll, landing roll | shakes up and down: 0.6 mm rms at 10 kt, 0.9 mm at 20 kt, 1.5 mm at 60 kt, 2.3 mm and 0.07 degrees at 140 kt; 3.5 times as much on grass, dirt and gravel |
| Slab joints, single bumps | on concrete 1.6 mm and 0.05 degrees every 7.5 m (up to 55 kt); elsewhere one in 12 to 72 m, 0.5 to 1.9 mm, less at high speed |
| Braking | goes forward and nods: 10 mm and 0.27 degrees at 2 m/s², 13 mm and 0.36 degrees at 3 m/s²; a steady braking is felt for a few seconds |
| Take-off thrust, turns, climbs | is left behind in the same way: back, to the outside, down |
| Touchdown | goes down and nods: 3.6 mm at 60 ft/min, 6.6 mm at 150, 12 mm and 0.47 degrees at 300, 19 mm at 500. The trucks after the first one and the nose wheel are felt on their own |
| Turbulence | 0.8 mm for each m/s² of vertical jolts, and a little roll. Calm air (0.05 m/s²) is not felt |
| Stall buffet | grows from alpha protection to alpha max: 2.5 mm rms |
| High-speed buffet | from Mach 0.90 to 0.94: 1.5 mm rms |
| Speed brakes | 1 mm rms at 300 kt with full speed brakes |
| Landing gear and flaps out | 0.5 mm rms at 170 kt; a knock of 3 mm when the nose gear locks |
| Take-off thrust, reversers on the ground | add about 0.4 mm. In flight the engines are not felt |
| Parked, or cruise in smooth air | nothing at all |

The head never leaves 12 mm sideways, 25 mm up and down, 20 mm fore and aft, 1.2 degrees of pitch and 0.8 degrees of roll.
The heading is never touched. When X-Plane's own G-loaded camera is on, braking, thrust, turns and climbs count half: X-Plane
adds its part. Touchdown, bumps and all that shakes stay as they are.

## Settings

flyPad, **Settings > X-Plane Options > Head Shake**. Both tablets share it, and it is kept for the next flight
(`CONFIG_HEAD_SHAKE` in `Output/preferences/A380X-XP12_flypad.prf`).

| Setting | |
| --- | --- |
| Auto (default) | Normal; Off while the plugin HeadShake or XPRealistic is running. The page then names the plugin |
| Off | |
| Low | half of Normal |
| Normal | |
| High | 1.7 times Normal |

The command `a380x/xp12/headshake/toggle` switches it off and back to the setting before (to Auto if the aircraft was loaded with
Off). Assign a key or a button to it in X-Plane's keyboard or joystick settings.

## Together with your own view control and other plugins

One rule prevents every fight: **the head is where the head shake left it, or somebody else moves it.** In the second case
nothing is written until the head has been still for three frames and 0.15 seconds. Then the shake goes on around the new
place, without a jump. Who moves the head again within a second gets twice that time, up to half a minute.

| | |
| --- | --- |
| Mouse, hat switch, keys | the view follows you at once. The head shake waits until you are done |
| Quick looks, the other pilot's seat and all other view commands | the shake is taken off the head before X-Plane stores or calls a view, so a saved view does not creep |
| TrackIR, Tobii, any head tracker | the tracker has the head. There is no head shake while it moves |
| X-Camera | the same: it waits while X-Camera moves the head or controls the camera |
| SimCoders HeadShake, XPRealistic | Auto stands back for them. If you choose Low, Normal or High yourself, ours only runs while theirs keeps the head still. For the A380's own effects set theirs to off for this aircraft |

Nothing is written to the head while the effect is off, in external views, in VR, in a replay, while X-Plane is paused, while
another plugin controls the camera, or when nothing shakes. The one thing that is still done then is to give the head back,
with a single write, if the shake is on it: before a view command, when a new flight begins or when X-Plane saves its
preferences (in the cockpit view, also while paused or in a replay), and when the plugin ends or is switched off.

## For developers

| File | |
| --- | --- |
| `native/avionics/a380x_head_shake.h` | the model (seven damped oscillators, steps of 5 ms at most) and the rule above (`a380x_head_mount`). No X-Plane in it |
| `native/avionics/a380x_head_shake.inc` | X-Plane's numbers, the setting, the commands |
| `native/avionics/test_part_head_shake.c` | the numbers of this page, frame rates from 5 to 120, bad numbers, the rule |
| `native/avionics/test_part_head_shake_adapter.c` | the same against a mock of X-Plane that counts every write to the head |
| `xp-kit-flypad/src/settings/HeadMovement.tsx`, `patches/headshake.mjs` | the row on the flyPad and its texts |

`a380x/xp12/headshake/status`: 0 nothing to do (off, or nothing shakes), 1 moves the head, 2 waits because somebody else moves
it, 3 not in the cockpit view (also VR, replay and a controlled camera), 4 off because another plugin does it. Paused in the
cockpit view it keeps its last value.

It reads 26 datarefs a frame while it is on. Off, it is one comparison; Auto also asks for the two plugins every two seconds.
Below 22 frames a second the fine buzz at 9 Hz fades out, below 17 the one at 7 Hz: the picture could not show them.

Log.txt gets one line when a dataref is missing, when a value is not a number, when the saved setting is none of the five (it
is Auto then), when Auto stands back, and when something has moved the head for ten seconds without a head tracker.

## What to look at in the simulator

Not flown yet. The numbers come from the tests, not from the eye.

1. Taxi at 10 and 20 kt: a fine shake, joints on concrete. Stop and set the parking brake: the picture must stand still, and the
   status dataref must go to 0.
2. Brake: the panel comes nearer and the view nods **down**. Thrust: the other way. Turn right: the view goes **left**. If one of
   them is the wrong way round, the sign of `g_axil` or `g_side` in `hsh_inputs` is wrong.
3. Look around with the mouse and the hat switch while it rolls: no resistance, no jump afterwards.
4. Store a quick look on the take-off roll and call it when parked: exactly the same picture as when it was stored.
5. The status dataref in the cockpit while rolling: 1. If it is always 2 without a tracker or camera plugin, X-Plane moves the head
   datarefs by itself; Log.txt then says so after ten seconds, and the effect does nothing.
6. After a long flight in rough air the view must be where you put it.
7. With X-Camera, HeadShake, XPRealistic and TrackIR, one at a time.
8. Is it too much or too little? One number each: `hs_k_...` for the sway, `HS_ADD` for the buzz, `hsh_levels` for the settings.
