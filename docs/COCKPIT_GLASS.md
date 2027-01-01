# Cockpit windows: glass, rain, ice, wipers, heat

The six cockpit windows have glass. Rain runs over it, ice grows on it, the wipers clear it, and from outside it reflects the
sky. X-Plane draws rain and ice; what it needs for that is one object, `objects/exterior/fuselage/a380x_cockpit_glass.obj`, and
the systems behind it. Seen from the seat the glass takes 4 % of the light.

## For the pilot

| | |
| --- | --- |
| WIPER OFF / SLOW / FAST | 112 and 158 strokes a minute (one way each), the beat of the wiper sounds. At OFF the blade finishes its turn and lies below the windshield, where neither pilot sees it. In a pause the blades stand still. The captain's wiper works on the ram air turbine, the first officer's does not |
| What a wiper clears | the part of the windshield that its rubber really crosses. The rest stays wet, as on the aircraft |
| PROBE & WINDOW HEAT | pushbutton out: AUTO. The windows and all probes are heated while an engine runs and in flight. Pushbutton in, ON lit: also before the engine start |
| Ice on a window | is gone after 45 s of heat (windshields) or 60 s (side windows), in the middle first, at the edges last |
| A window that stays frozen | has no supply, or its heating failed: flyPad > Failures > Window Heat is the captain's windshield |
| Sliding windows | take their glass along when they are opened |
| Settings > X-Plane Options > Window Glass | takes the glass away and brings it back, at once and for the next flights. The command `a380x/xp12/windows/glass_toggle` does the same from a key |

With the glass switched off there is no rain on the windows either. The heat and the wipers go on.

## PROBE & WINDOW HEAT

`native/avionics/a380x_windows.h` decides, `a380x_windows.inc` reads and writes. Sixteen heaters of X-Plane are switched: four windows
(`sim/cockpit2/ice/ice_window_heat_on_window`: the captain's windshield, the first officer's, the windows on the left, those on
the right) and three each of pitot, static, AOA and TAT.

- **AUTO** heats while an engine runs or the aircraft is off the ground. The TAT probes are heated in flight only.
- **ON** does the same on the ground without an engine.
- **Supply**: left side AC 1 or AC ESS, right side AC 2, standby probes AC 1. No manual at hand names the buses; this follows
  the wipers. On the ram air turbine the captain's windshield, left windows and probes stay heated.
- A window heater with an X-Plane failure (`rel_ice_window_heat`, `_cop`, `_l_side`, `_r_side`) stays cold. X-Plane applies the failures
  of the probes itself.

The heaters are looked at four times a second, and only a switch that stands wrong is written. The pushbutton has a position of
its own, `a380x/xp12/ovhd/pb/probes_window_heat`; the cap and the ON lamp show it. X-Plane's keys for window heat and for the
captain's pitot heat turn this pushbutton, so an assigned key keeps working. The position is saved with the other overhead
pushbuttons of a situation.

## The glass

`tools/build_cockpit_glass.py` makes all of it from the aircraft's own files; nothing is drawn by hand and nothing comes from
another aircraft.

```
python3 tools/build_cockpit_glass.py --check <aircraft>        says what is missing, exit code 1; writes nothing
python3 tools/build_cockpit_glass.py --in-place <aircraft>     X-Plane and Plane Maker closed, after a copy of the aircraft
python3 tools/build_cockpit_glass.py <aircraft> <folder>       only the files that change, into another folder
```

All files are ready before the first one is put in its place, and the aircraft file comes last: with a full disk nothing changes. A
second run changes nothing. Run it again when the fuselage, the window frames or the wipers were changed: a mark in the object
remembers what it was made from.

1. **Openings.** The skin `a380x_fuse1.obj` has exactly six holes around the cockpit. Their outlines are the open edges of its
   triangles.
2. **Surfaces.** A smooth surface goes through the edge of each window: the windshields 1 mm below the skin, under the metal ring
   that holds them, the other four in the middle of their frames. The normals come from the formula, not from the triangles, so a
   reflection has no kinks. 3,549 triangles, all with the front outside, 1,917 points.
3. **Row in the aircraft file.** The last object, attached like the window frames, `_obj_flags 8194` (glass, outside, with rain: the
   value of X-Plane's own aircraft). No `_obj_hide_dataref`: X-Plane does not allow one on glass with rain outside, ignores it and
   stops at a warning whenever the aircraft is loaded. The object hides itself. In Plane Maker's electrical system only the
   first of the four windows had a supply (X-Plane's A330 gives one to all four); the others get the same 4 A from the same bus. A
   value that somebody has set stays.
4. **Pushbutton.** Its cap and lamp follow `a380x/xp12/ovhd/pb/probes_window_heat` in three cockpit objects.
5. **Sounds.** An older sound pack takes the wipers and the sliding windows from switches of X-Plane that nothing moves here: they
   are silent. Its four sources get the datarefs that `tools/fbw_sound_pack.py` writes today. The player looks for them once more
   when the aircraft is loaded, because these datarefs are registered after the player has started.

| Picture in `textures/exterior/fuselage/` | |
| --- | --- |
| `a380x_cockpit_glass.png`, 1024 | nearly clear glass; black under the metal ring, where the sky would show between ring and lining |
| `a380x_cockpit_glass_wiper.png`, 1024 | red: where the captain's rubber is at which part of its sweep (1 at rest to 255 at the end, 0 never), green: the first officer's |
| `a380x_cockpit_glass_heat.png`, 256 | the heated films: red and green the windshields, blue and alpha the other windows of a side |

The wiper picture is worked out from the key table of our blades and from their rubber. When the value of a point equals
`a380x/xp12/wipers/captain_sweep`, the rubber stands on that point.

The heated films follow the switches `ice_window_heat_on_window[0..3]`. Our plugin puts a switch on only when the heater has a supply
and has not failed, so the picture does not depend on X-Plane's own electrical system.

`RAIN_scale 0.48` makes a drop as large as on X-Plane's own airliners (scale divided by texture per metre). `TRIS_break` between
the windows keeps a drop on its window. All windows have the same scale in the pictures.

**Without the plugin there is no glass**: the object hides itself while `glass_shown` is 0, which is also the value of a dataref
that does not exist. Nobody has to look through something that nothing controls.

## Cost

One draw call for each window, 3,549 triangles, about 3 MB of video memory. Rain itself is a setting of X-Plane. Switched off,
the object is not drawn at all. The plugin reads 20 values four times a second.

## Datarefs and commands

| | |
| --- | --- |
| `a380x/xp12/windows/glass_shown`, `glass_hidden` | 1 while there is glass, and the opposite; read only |
| `a380x/xp12/ovhd/pb/probes_window_heat` | the pushbutton: 0 AUTO, 1 ON; can be written; also a command that presses it |
| `a380x/xp12/windows/glass_toggle` | command: glass off and on again |
| `a380x/xp12/wipers/captain_sweep`, `first_officer_sweep` | the blades, 0 at rest to 1 |

The setting is `CONFIG_WINDOW_GLASS` in `Output/preferences/A380X-XP12_flypad.prf`.

## Tests

| | |
| --- | --- |
| `native/avionics/test_part_windows.c` | heat, supply, failures, keys, the switch, missing datarefs, the motion of the wipers |
| `native/avionics/test_part_wipers.c` | the wipers as the cockpit runs them: selectors, speeds, supply, pause, another aircraft, nothing left at the end |
| `tools/test_build_cockpit_glass.py` | panes, normals, winding, pictures, the row, a second run, on a small aircraft made by the test. With `A380X_AIRCRAFT=<aircraft>` also on the real one: the rubber never touches the glass, the metal ring lies on it, no glass between the pilots and the screens |
| `tools/validate_aircraft.py` | a rain glass must be attached with 8194 or 8195, its pictures must be there, somebody must provide what moves wipers and heat |
| `tools/efb_page_check.script` | the switch on the tablet |

To look at in the simulator: whether the drops have the right size, how fast they dry behind the blade (`WIPER_param` ... 0.02 is the
width of the rubber), how strong the reflections are from inside at night (`GLOBAL_specular`), and whether 4 % of tint is right
(`DARKER` in the tool).

Sources: Laminar Research's pages about the OBJ8 file format and about rain, ice and wipers (developer.x-plane.com); the text files of
X-Plane's own airliners for the header lines and the attachment.
