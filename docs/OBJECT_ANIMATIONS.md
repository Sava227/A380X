# Object animations: less work, the same picture

`tools/share_obj_animations.py` rewrites the animation commands of the aircraft's 3D objects so that X-Plane has far fewer steps to work
out for every frame. Written on 23 Dec 2026, tested offline, **not yet seen in X-Plane**.

## In the simulator

- **Nothing looks or works differently.** Every part, screen, label, lamp and click area is where it was, with the same light, in the same
  drawing order.
- **X-Plane's main thread has less to do:** estimated 0.9 to 1.7 ms per frame in the cockpit and 0.8 to 1.2 ms outside. A computer whose
  processor is the limit gets about one frame per second more at 30. Where the graphics card is the limit, the frame rate stays.
- The 18 files are 19 MB smaller and load a little faster.

## Why there was so much work

The exporter wrote the complete chain of animations in front of every single part. Each of the 1,680 parts of the keyboard object repeats
the seven animations of the first officer's table, the wing repeats its bending in front of every panel, and 39 cockpit objects carry the
same 82 groups (301 steps) that draw nothing at all.

The tool

1. removes groups that draw and set nothing, and animations behind the last part of a group,
2. removes animations that never move anything (all values 0),
3. gives neighbouring groups that begin with the same animations one common group around them,
4. joins `TRIS` commands whose ranges follow each other directly.

It does not touch vertices, indices, attributes, lights, manipulators and comments, and never moves anything across an attribute. Every line
is copied byte for byte; only a joined `TRIS` is a new line. Everything about a display (`ATTR_cockpit_region`, `ATTR_cockpit_device`) stays
as it is, because the display tools and `validate_aircraft.py` know a screen by its own `TRIS` of six indices.

## Use

```
python3 tools/share_obj_animations.py --aircraft <aircraft> [--dry-run]      # the 18 objects below
python3 tools/share_obj_animations.py [--write] <file.obj or folder> [...]    # any others; without --write only a report
```

X-Plane closed. Each file is replaced at once or stays as it was, also when the disk is full. A file that is missing or cannot be read is named
("LEFT ALONE"), the others are converted, and the exit code is 1. It takes about four seconds.

**It is always the last step on the objects.**

- Tools that change an object look for the exporter's groups. Run them first, on unconverted objects.
- When a tool did run later, run this one again: it converts what is new, and changes nothing when there is nothing to do. `--dry-run`
  answers "0 files can be converted" when everything is done.
- There is no way back from a converted object. Keep the unconverted files; a new export starts from them.

To prove the result on the files at hand (about 20 seconds, writes nothing):

```
python3 tools/test_share_obj_animations.py --aircraft <aircraft>              # before the conversion
```

## The 18 objects

Together they hold 61 % of all animation steps that can be saved in the 134 attached objects, in 155 of 774 MB of files.

| Object (under `objects/`) | Steps | `TRIS` | MB |
| --- | --- | --- | --- |
| `interior/cockpit-panels/panel_a380_cockpit_keyboard2.obj` | 11,775 -> 38 | 1,680 -> 31 | 22.5 -> 12.2 |
| `interior/cockpit-panels/panel_a380_cockpit_seats02_4k.obj` | 4,905 -> 53 | 1,434 -> 64 | 13.9 -> 11.7 |
| `exterior/wings/a380x_eng_cores_lh.obj` | 1,648 -> 121 | 102 -> 39 | 6.5 -> 5.7 |
| `exterior/wings/a380x_wing1.obj` | 2,401 -> 933 | 145 -> 133 | 14.4 -> 14.0 |
| `exterior/wings/a380x_eng_cores_rh.obj` | 1,561 -> 132 | 103 -> 39 | 6.7 -> 6.0 |
| `exterior/wings/a380x_wing2.obj` | 2,211 -> 845 | 119 -> 107 | 13.8 -> 13.4 |
| `exterior/wings/a380x_wing1_2.obj` | 1,804 -> 606 | 112 -> 109 | 12.5 -> 12.2 |
| `exterior/wings/a380x_wing2_2.obj` | 1,606 -> 516 | 102 -> 95 | 11.8 -> 11.5 |
| `interior/cockpit/cockpit_a380_cockpit_sidewall_misc01_4k.obj` | 1,106 -> 42 | 111 -> 31 | 4.9 -> 4.5 |
| `interior/cockpit-panels/panel_a380_cockpit_keyboard.obj` | 1,167 -> 126 | 152 -> 119 | 12.8 -> 12.0 |
| `interior/cockpit-controls/a380x_cockpit_controls.obj` | 3,384 -> 2,526 | 1,894 | 17.1 -> 16.5 |
| `interior/cockpit-panels/panel_a380_cockpit_aft_misc05_4k.obj` | 713 -> 4 | 195 -> 7 | 4.0 -> 3.8 |
| `interior/cockpit-panels/panel_a380_cockpit_misc01_4k.obj` | 1,003 -> 304 | 131 -> 85 | 4.0 -> 3.8 |
| `interior/cockpit-panels/decal_a380x_cockpit_decal_emis.obj` | 1,138 -> 443 | 421 -> 419 | 3.0 -> 2.5 |
| `exterior/wings/a380x_eng_lh.obj` | 721 -> 26 | 51 -> 4 | 9.8 -> 9.6 |
| `exterior/wings/a380x_eng_rh.obj` | 710 -> 25 | 50 -> 4 | 9.5 -> 9.4 |
| `interior/cockpit-panels/panel_a380_cockpit_seats03_4k.obj` | 511 -> 21 | 64 -> 9 | 3.4 -> 3.2 |
| `interior/cockpit-panels/panel_a380_cockpit_sidewall01_4k.obj` | 501 -> 20 | 20 -> 11 | 3.4 -> 3.2 |
| **all** | **38,865 -> 6,781** | **6,886 -> 3,200** | **174 -> 155** |

The other 100 objects that could become better are large and gain little (the next one 447 steps in 62 MB). An object that an update changes
anyway can go through the tool as well: that costs no further download.

## Other tools and converted objects

| Tool | On converted objects |
| --- | --- |
| `validate_aircraft.py` | Same messages. Unused datarefs of removed groups no longer appear in its lists. |
| `install_xp_kit_cockpit.py` | Its display steps (ND, PFD, MFD, ISIS, EFB, ECAM) find their marks and change nothing. It refuses a build whose ENG button objects were made before the conversion ("ENG cockpit object changed after build"): build again. |
| `light_switch_animations.py`, `fix_apu_switch_travel.py`, `sign_switches.py`, `sd_mailbox_touch.py`, `etacs_camera.py` | Give the same picture as on the unconverted object. Run this tool again afterwards. |
| `hide_atlas_screens.py`, `cockpit_panel_fixes.py`, `cockpit_lights.py`, `light_legends_in_place.py`, `matte_glareshield_legends.py`, `patch_lamp_depth.py`, `patch_glareshield_seam.py`, `paint_feedback_legends.py`, `seat_lamp_quads.py`, `lower_label_decal.py`, `window_backing.py`, `exterior_light_looks.py`, `stage_fcu_shared_displays.py` | See that their work is done and change nothing. |
| `build_engine_looks.py` | Counts the parts of the engines and stops: run it before the conversion. |
| Tools that need FlyByWire's model (`--source`, `--fbw`, `--source-dir`): `cockpit_feedback.py`, `elec_cockpit_panel.py`, `ovhd_cockpit_lamps.py`, `fix_euler_knobs.py`, the lever, wing and engine tools ... | Only for a new export, on unconverted objects. In `a380x_cockpit_controls.obj` and `decal_a380x_cockpit_decal_emis.obj`, which most of them read, every comment still stands directly in front of its own `TRIS`; in the keyboards, seats and side walls the parts are joined and it does not. |

## Why the picture is the same

- **The tool's own proof**, before a file is written: for every run of triangles, light and attribute the complete chain of animations, read again
  from the new text. The slightest difference and the file stays as it is.
- **A second interpreter** in `tools/test_share_obj_animations.py`, written from the rules of the format and not from the tool. It plays both files
  with every limit of every key table, values just beside them, far outside and at random, and compares position, visibility, all attributes in
  force, manipulators with their own frame, LOD, conditions and order. Largest difference in the 18 objects, in all 138 animated objects of the
  aircraft and in 428 of X-Plane's own: 0.
- In single precision the order of the multiplications can matter: at most 0.02 mm.

What the public description of the format leaves open, and what the tool does about it:

- **A part that is shown inside a hidden group.** X-Plane's own MD-82 needs the reading "it is visible". The tool never moves an `ANIM_hide` away from an
  `ANIM_show` of the same group, so the other reading gives the same picture too.
- **Attributes stay in force after `ANIM_end`.** The 18 objects draw the same if they did not.
- **What X-Plane does with empty or equal groups when it loads an object** is not documented. If it drops the empty ones and merges the equal ones,
  the 18 files still save a third of the remaining steps and 28 % of the aircraft's draw calls: the lower number above.
- **How deep groups may lie in each other.** In the wings it is now 13 levels (before: 1). The escape slides always had 12, X-Plane's own A330 has 26.
