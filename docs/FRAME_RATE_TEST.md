# Frame rate test

flyPad, **Settings > X-Plane Options > Frame Rate Test**. One press measures on the pilot's own computer what two settings give, and the
page says in a sentence what limits the frame rate there.

| Compared | With |
| --- | --- |
| Passenger Cabin: Automatic | Always |
| Cockpit Screens: 20 pictures a second | Full |

Other settings cost next to nothing or need the aircraft to be loaded again. The aircraft without a cabin, the simple displays, or a dark
PFD and ND leave one pair.

## How it measures

- 5 seconds to look where it should be measured, then for each pair Always, Automatic, Automatic, Always: a scene that slowly changes
  cancels out. After each change 1 second to settle, then 4 seconds of measuring. Both pairs take 44 seconds, one takes 24.
- Frames a second = frames / real seconds of a clock of its own. Hiccups are left out: frames that take one and a half usual frames longer
  than usual, by the measure of the slower setting for both, or a hiccup would count on one side only. More than a second of them, and that
  part says nothing.
- How sure the result is follows from the two times of a setting, from what the scene does within each part, and from the unrest of the
  frames. Sure within 1 %: a number. Less, but the difference is clearly larger: a range. Below 2 %: no difference. Everything else: not
  certain.
- It can overlook a scene that changes and changes back in the very seconds of one setting. A second test shows it.

It needs the 3-D cockpit view with a still head, X-Plane running, and an aircraft that stands or flies straight and level above 3,000 ft.
Anything else ends it, and the page says what. The parts that were finished stay.

**The saved settings are never touched.** The plugin asks for the other setting anew in every frame (`hide_trial`, `screen_rate_trial`).
When nobody asks any more, whatever the reason, the pilot's own setting counts again after two frames at most.

## The advice

It comes from `sim/time/gpu_time_per_frame_sec_approx`, which X-Plane calls a rough estimate. From 85 % of a frame the graphics card is
the limit, up to 70 % the processor or a frame rate limit; in between, or with a value that cannot be true, the page says nothing about it.
At 60, 30 or another usual rate, both times the same to within 0.05 %, and nothing that was measured is faster: the monitor or a limit holds
it. A frame that misses the monitor's beat counts as the two or three beats that it took. Where many do, the page says nothing about the
limit, as the graphics card then waits for the monitor, not for the processor.

## For testers

The result is one line in Log.txt and in the report (Settings > About > Aircraft Check > Write Report), with both times of each setting:
`A380X frame rate test: cabin Always 28.2 28.2, Automatic 34.5 34.5: +22 %; screens Full 34.5 34.5, 20 a second 35.2 35.2: +2 %; graphics
card 94 % of a frame`. The numbers of this example are made up.

Source: `native/avionics/a380x_fps_test.h` (rules), `a380x_fps_test.inc` (X-Plane), `xp-kit-flypad/src/settings/FrameTest.tsx` (page).
Tests: `test_part_fps_test.c` flies 28 make-believe scenes 400 times each, `test_part_fps_test_plugin.c` ends the test in 24 ways.
X-Plane has not been started with it yet.
