#!/usr/bin/env python3
"""Overhead toggle levers: the right position for every value, and the click area on the lever (docs/OVERHEAD_SWITCHES.md).

SEAT BELTS and NO MOBILE: X-Plane's switches/fasten_seat_belts and switches/no_smoking hold three positions, 0 OFF,
1 AUTO, 2 ON (DataRefs.txt says "boolean"; Laminar's MD-82 md80_swithces.lua:19-20 names them). The export keyed the
levers on 0 / 0.5 / 1, and X-Plane extrapolates past the last key: with the sign ON (2) the lever stood 68.5 degrees
off the panel normal, flat on its own legend (user photo 2026-12-23). The three authored poses now sit on 0, 1 and 2.
STROBE gets the AUTO position of its legend: the plugin's a380x/xp12/elec/lights/strobe_switch instead of X-Plane's
on / off switch. EVAC has two positions, as its legend and FlyByWire: the pose between them had no legend.
Each of these levers, BEACON, NAV and LAND also gets an equal key beyond each end: no value can push it past its stop.

Clicks: the two signs step up / down (upper half +1, lower half -1) instead of X-Plane's toggle command, STROBE as NOSE
does, and the seven click meshes that stayed at one pose now move with their lever.

    python3 tools/sign_switches.py --aircraft <aircraft> [--dry-run]                      (X-Plane closed)

Needs the plugin with strobe_switch (2026-12-23): an older one leaves STROBE at OFF. Run after light_switch_animations.py
(it asserts the exported LAND / NOSE keys), also on a new export. A second run changes nothing.
"""
from __future__ import annotations

import argparse
from pathlib import Path

SW, LIGHTS = "sim/cockpit2/switches/", "a380x/xp12/elec/lights/"
SEAT, MOBILE = SW + "fasten_seat_belts", SW + "no_smoking"
BEACON, NAV, LAND = SW + "beacon_on", SW + "navigation_lights_on", SW + "landing_lights_on"
STROBE_XP, STROBE, NOSE = SW + "strobe_lights_on", LIGHTS + "strobe_switch", LIGHTS + "nose_switch"
EVAC = "a380x/xp12/cockpit/evac_capt"
# lever dataref: the values its authored poses belong on
POSES = {SEAT: (0, 1, 2), MOBILE: (0, 1, 2), STROBE: (0, 1, 2), EVAC: (0, 0.5, 1), BEACON: (0, 1), NAV: (0, 1), LAND: (0, 1)}
KNOWN = {(0, 1), (0, 0.5, 1), (0, 1, 2)}                 # what an export or an earlier run has there
PANEL = "objects/interior/cockpit-panels/panel_a380_cockpit_ovhd_knobs_4k.obj"
CLICKS = "objects/interior/cockpit-controls/a380x_cockpit_controls.obj"
MARK = "# A380X LEVER CLICK V1 "
STEP = "ATTR_manip_axis_switch_up_down\tup_down\t0\t2\t1\t0\t{}\t{} - OFF / AUTO / ON"
UP_DOWN = f"ATTR_manip_command_switch_up_down\tup_down\t{LIGHTS}strobe_up\t{LIGHTS}strobe_down\tSTROBE - OFF / AUTO / ON"
SIGN = ((0, 0), (1, 22.467996), (2, 45.296978))

# id: (words that find its manipulator line, new manipulator line or None = keep, lever dataref, pivot,
#      turn about +x from the pose the click mesh was exported at: (value, degrees) ...)
CLICK = {
    "seat_belts": (("sim/systems/seatbelt_sign_toggle", SEAT), STEP.format(SEAT, "SEAT BELTS"), SEAT,
                   ("-0.03569", "3.33932", "32.52911"), SIGN),
    "no_mobile": (("sim/systems/no_smoking_toggle", MOBILE), STEP.format(MOBILE, "NO MOBILE"), MOBILE,
                  ("-0.07056", "3.33946", "32.52882"), SIGN),
    "strobe": (("sim/lights/strobe_lights_toggle", LIGHTS + "strobe_up"), UP_DOWN, STROBE,
               ("0.13452", "3.35616", "32.492088"), ((0, 0), (1, 25.999971), (2, 51.999942))),
    "beacon": (("sim/lights/beacon_lights_toggle",), None, BEACON,
               ("0.1019", "3.35632", "32.49226"), ((0, 0), (1, 49.083122))),
    "nav": (("sim/lights/nav_lights_toggle",), None, NAV,
            ("0.06918", "3.35619", "32.492538"), ((0, 0), (1, 49.083122))),
    "land": (("sim/lights/landing_lights_on",), None, LAND,
             ("0.06882", "3.33899", "32.529049"), ((0, -51.463755), (1, 0))),
    "nose": ((LIGHTS + "nose_up",), None, NOSE,
             ("0.03675", "3.33941", "32.528919"), ((0, -51.693749), (1, -25.693778), (2, 0))),
}


def num(v: float) -> str:
    t = f"{v:.6f}".rstrip("0").rstrip(".")
    return "0" if t in ("-0", "") else t


def guarded(keys: list[tuple[float, str]]) -> list[tuple[float, str]]:
    """The first and last pose once more, one span beyond the ends (the exporter's "clamp", blender/animation_sampling.py):
    X-Plane extrapolates with the outer pair of keys, and that pair is now flat."""
    span = keys[-1][0] - keys[0][0]
    return [(keys[0][0] - span, keys[0][1]), *keys, (keys[-1][0] + span, keys[-1][1])]


def patch_levers(text: str) -> tuple[str, int]:
    lines, out, n, i = text.split("\n"), [], 0, 0
    while i < len(lines):
        line = lines[i]
        i += 1
        f = line.split()
        if f[:1] != ["ANIM_rotate_begin"] or f[-1] not in (*POSES, STROBE_XP):
            out.append(line)
            continue
        j = i
        while lines[j].split()[:1] == ["ANIM_rotate_key"]:
            j += 1
        keys = [(float(w[1]), w[2]) for w in (l.split() for l in lines[i:j])]
        if len(keys) > 3 and keys[0][1] == keys[1][1] and keys[-1][1] == keys[-2][1]:
            keys = keys[1:-1]                                                    # guarded already
        ref = STROBE if f[-1] == STROBE_XP else f[-1]
        if tuple(v for v, _pose in keys) not in KNOWN or len(keys) != len(POSES[ref]):
            raise ValueError(f"line {i}: unexpected keys {keys} for {ref}")
        tab = line[:len(line) - len(line.lstrip())]
        keys = guarded([(v, pose) for v, (_old, pose) in zip(POSES[ref], keys)])
        new = [line.replace(f[-1], ref), *(f"{tab}ANIM_rotate_key\t{num(v)}\t{pose}" for v, pose in keys)]
        n += new != lines[i - 1:j]
        out += new
        i = j
    return "\n".join(out), n


def patch_clicks(text: str) -> tuple[str, int]:
    lines, n = text.split("\n"), 0
    for name, (words, manipulator, ref, (x, y, z), turns) in CLICK.items():
        if MARK + name in lines:
            i = lines.index(MARK + name)
            end = lines.index("ANIM_end", i) + 1
        else:
            at = [k for k, l in enumerate(lines) if l.startswith("ATTR_manip_") and set(words) & set(l.split("\t"))]
            if len(at) != 1 or not lines[at[0] + 1].startswith("TRIS\t") or lines[at[0] + 2] != "ATTR_manip_none":
                raise ValueError(f"{name}: expected one manipulator with one TRIS, found lines {at}")
            i, end = at[0], at[0] + 3
        old = lines[i:end]
        manip, tris = [l for l in old if l.startswith(("ATTR_manip_", "TRIS\t")) and l != "ATTR_manip_none"]
        back = "\t".join(v[1:] if v[0] == "-" else "-" + v for v in (x, y, z))
        lines[i:end] = new = [
            MARK + name, "ANIM_begin", f"ANIM_trans\t{x}\t{y}\t{z}\t{x}\t{y}\t{z}", f"ANIM_rotate_begin\t1\t0\t0\t{ref}",
            *(f"ANIM_rotate_key\t{num(v)}\t{a}" for v, a in guarded([(float(v), num(a)) for v, a in turns])),
            "ANIM_rotate_end", f"ANIM_trans\t{back}\t{back}", manipulator or manip, tris, "ATTR_manip_none", "ANIM_end"]
        n += new != old
    text, evac = patch_levers("\n".join(lines))          # EVAC's click area already moved with the lever: its keys only
    return text, n + evac


def payload(text: str) -> str:
    return "".join(l for l in text.splitlines(keepends=True)
                   if l.startswith(("VT\t", "IDX\t", "IDX10\t", "TEXTURE", "POINT_COUNTS")))


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--aircraft", type=Path, required=True)
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()
    staged = []                                                                  # both checked before either is written
    for relative, patch, levers in ((PANEL, patch_levers, POSES), (CLICKS, patch_clicks, (EVAC,))):
        path = args.aircraft / relative
        text = path.read_bytes().decode("latin-1")
        new, n = patch(text)
        missing = [ref for ref in levers if f"\t{ref}\n" not in new]
        if missing or payload(new) != payload(text) or patch(new) != (new, 0):
            raise SystemExit(f"{relative}: {'no lever for ' + ', '.join(missing) if missing else 'check failed'}, nothing written")
        print(f"{relative}: {n} levers patched")
        if n:
            staged.append((path, new))
    for path, new in staged if not args.dry_run else ():
        tmp = path.with_name(path.name + ".tmp-switches")
        tmp.write_bytes(new.encode("latin-1"))
        tmp.replace(path)


if __name__ == "__main__":
    main()
