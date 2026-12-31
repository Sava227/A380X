#!/usr/bin/env python3
"""Cockpit lights: main panel floods, dome, reading lights and console / floor lights as X-Plane 12 spill lights.

Testers found the flood and dome lights dead (2026-12-15): the glareshield FLOOD knobs only fed Plane Maker's 3-D
spot lights, and the overhead STORM, READING LT and CONSOLE & FLOOR LT controls drove nothing. This object holds
parameterised spill lights (LIGHT_PARAM airplane_generic_pm, as Laminar's A330 cockpit) on generic lights 4-12,
which A380XAvionics sets from the controls (a380x_elec_adapter.inc eln_ext_lights):
    4 / 5   CAPT / F/O main panel flood   FLOOD knob (glareshield underside), STORM = full
    6       dome                           STORM (the cockpit model has no DOME switch)
    7 / 8   CAPT / F/O reading light      READING LT knob
    9 / 10  CAPT / F/O console and floor  CONSOLE & FLOOR LT: OFF / DIM / BRT
    11      pedestal flood                 PEDESTAL FLOOD LT (pedestal), STORM = full
    12      ambient                        AMBIENT LT (pedestal)
The pedestal's MAIN PNL FLOOD LT raises 4 and 5 together.

Positions are in the frame of objects/interior/cockpit-controls/a380x_cockpit_controls.obj (attached with psi 180 at
z 115.108 ft; +x = captain side, +z = forward, floor y 1.96, ceiling y 3.9, display faces z 32.9), measured from the
installed panel, display, ceiling and floor objects.

    python3 tools/cockpit_lights.py --aircraft <aircraft folder>      writes the OBJ and attaches it to the .acf
"""
from __future__ import annotations

import argparse
import math
from pathlib import Path

OBJ = "objects/interior/cockpit/a380x_cockpit_lights.obj"
ACF_FILE = "interior/cockpit/a380x_cockpit_lights.obj"
WARM = (1.0, 0.88, 0.70)
READING = (1.0, 0.93, 0.82)

# name, generic index, position (x y z), aim point or direction, cone half angle (deg), intensity (cd), colour
LIGHTS = [
    ("CAPT main panel flood", 4, (0.46, 2.86, 32.83), ("at", (0.46, 2.55, 32.93)), 65, 20, WARM),
    ("F/O main panel flood", 5, (-0.46, 2.86, 32.83), ("at", (-0.46, 2.55, 32.93)), 65, 20, WARM),
    ("dome", 6, (0.0, 3.86, 31.55), ("dir", (0.0, -0.99, 0.14)), 80, 150, WARM),
    ("CAPT reading light", 7, (0.55, 3.62, 31.90), ("at", (0.55, 2.47, 32.45)), 22, 40, READING),
    ("F/O reading light", 8, (-0.55, 3.62, 31.90), ("at", (-0.55, 2.47, 32.45)), 22, 40, READING),
    ("CAPT console and floor", 9, (0.92, 2.35, 32.15), ("dir", (0.0, -1.0, 0.0)), 75, 5, WARM),
    ("F/O console and floor", 10, (-0.92, 2.35, 32.15), ("dir", (0.0, -1.0, 0.0)), 75, 5, WARM),
    ("pedestal flood", 11, (0.0, 3.50, 32.10), ("at", (0.0, 2.40, 32.30)), 24, 60, WARM),
    ("ambient", 12, (0.0, 3.86, 31.90), ("dir", (0.0, -1.0, 0.0)), 85, 40, WARM),
]


def num(v: float) -> str:
    text = f"{v:.6f}".rstrip("0").rstrip(".")
    return "0" if text in ("-0", "") else text


def direction(pos, aim):
    kind, v = aim
    d = [b - a for a, b in zip(pos, v)] if kind == "at" else list(v)
    n = math.sqrt(sum(c * c for c in d))
    return [c / n for c in d]


def build() -> str:
    out = ["I", "800", "OBJ", "", "POINT_COUNTS\t0\t0\t0\t0", "",
           "# cockpit spill lights: tools/cockpit_lights.py (generic lights 4-12, A380XAvionics eln_ext_lights)"]
    for name, index, pos, aim, half, cd, rgb in LIGHTS:
        d = direction(pos, aim)
        out.append(f"# {name}")
        out.append("LIGHT_PARAM\tairplane_generic_pm " + " ".join(
            [*map(num, pos), *map(num, rgb), str(index), f"{cd}cd", *map(num, d), num(math.cos(math.radians(half)))]))
    return "\n".join(out) + "\n"


def add_to_acf(acf: str) -> str:
    if ACF_FILE in acf:
        return acf
    lines = acf.split("\n")
    at = next(i for i, l in enumerate(lines) if l.startswith("P _obja/count "))
    n = int(lines[at].split()[2])
    keys = [("_obj_flags", "9"), ("_v10_att_body", "-1"), ("_v10_att_file_stl", ACF_FILE), ("_v10_att_gear", "-1"),
            ("_v10_att_phi_ref", "0.000000000"), ("_v10_att_psi_ref", "180.000000000"),
            ("_v10_att_the_ref", "0.000000000"), ("_v10_att_wing", "-1"), ("_v10_att_x_acf_prt_ref", "0.000000000"),
            ("_v10_att_y_acf_prt_ref", "0.000000000"), ("_v10_att_z_acf_prt_ref", "115.108001709"),
            ("_v10_is_internal", "1"), ("_v10_steers_with_gear", "0")]
    lines[at:at + 1] = [f"P _obja/{n}/{k} {v}" for k, v in keys] + [f"P _obja/count {n + 1}"]
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--aircraft", type=Path, required=True)
    ap.add_argument("--obj-only", action="store_true", help="write the OBJ, leave the .acf alone")
    args = ap.parse_args()
    out = args.aircraft / OBJ
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(build(), encoding="latin-1")
    print("wrote", out)
    if not args.obj_only:
        acf = args.aircraft / "A380X-XP12.acf"      # A380X-XP12_NoCabin.acf is made from it (make_no_cabin_acf.py)
        text = acf.read_text(encoding="latin-1")
        new = add_to_acf(text)
        if new != text:
            acf.write_text(new, encoding="latin-1")
            print("attached to", acf.name)
        else:
            print(acf.name, "already has it")


if __name__ == "__main__":
    main()
