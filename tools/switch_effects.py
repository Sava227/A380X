#!/usr/bin/env python3
"""The overhead's own side of docs/SWITCH_EFFECTS.md: red light in the FIRE pushbuttons, the printed names on the knobs.

1. The five FIRE pushbuttons (panel_a380_cockpit_ovhd_knobs_fire_4k.obj) had no light: the caps get a lit texture that
   this tool makes from their own picture (the clear parts glow red, the letters and the rim stay dark, everything else
   is black), and each cap follows its lamp, a380x/xp12/fire/lamp/<unit>. An older plugin has no such dataref: dark.
2. Five knobs carried a name that is not on the A380's panel (a380x_cockpit_controls.obj): AIR FLOW with its MAN position,
   CABIN, the two TRGT selectors and X BLEED CLOSE. An export has the new names already (tools/cockpit_feedback_contract.py).

    python3 tools/switch_effects.py --aircraft <aircraft> [--dry-run]                     (X-Plane closed)

A second run changes nothing. a380x_command_names.h comes from these names: run tools/command_names.py afterwards.
"""
from __future__ import annotations

import argparse
import io
import re
from pathlib import Path

import numpy as np
from PIL import Image

CAPS = "objects/interior/cockpit-panels/panel_a380_cockpit_ovhd_knobs_fire_4k.obj"
CONTROLS = "objects/interior/cockpit-controls/a380x_cockpit_controls.obj"
LIT_NAME = "fire_pushbuttons_lit.png"
LAMP = "a380x/xp12/fire/lamp/"
UNITS = ("apu", "eng1", "eng2", "eng3", "eng4")
CAP = re.compile(r"\s*# A380X FEEDBACK V1 fire_(apu|eng[1-4])_pb ")
SIZE = 1024                         # half the picture's size: 0.7 MB of video memory, letters still sharp (checked)
RED = (255, 40, 28)                 # between the red of the atlas lamps (SMOKE, EVAC) and FlyByWire's lit legends
CLEAR = 50                          # red of the clear plastic in the picture (letters 0..4, rim about 25, clear 50..55)
NAMES = {                           # tooltip on the aircraft: the panel's own words
    "PACK FLOW - LO / NORM / HI": "AIR FLOW - MAN / LO / NORM / HI",
    "FWD CABIN temperature": "CABIN temperature",
    "LDG ELEV - AUTO / manual": "CABIN ALT TRGT",
    "MAN V/S CTL": "CABIN V/S TRGT",
    "X BLEED - SHUT / AUTO / OPEN": "X BLEED - CLOSE / AUTO / OPEN",
}


def caps(lines: list[str]) -> dict[str, int]:
    """unit: line of its TRIS"""
    out = {}
    for i, line in enumerate(lines):
        m = CAP.match(line)
        if m:
            out[m.group(1)] = next(j for j in range(i, i + 12) if lines[j].split()[:1] == ["TRIS"])
    if sorted(out) != sorted(UNITS):
        raise ValueError(f"expected the caps of {', '.join(UNITS)}, found {', '.join(sorted(out)) or 'none'}")
    return out


def light_caps(text: str) -> str:
    lines = text.split("\n")
    lit = [l for l in lines if l.startswith("TEXTURE_LIT")]
    if lit and LIT_NAME not in lit[0]:
        raise ValueError(f"the FIRE caps have another lit texture already: {lit[0]}")
    for unit, i in sorted(caps(lines).items(), key=lambda c: -c[1]):
        want = f"ATTR_light_level\t0\t1\t{LAMP}{unit}"
        if lines[i - 1].strip() == want:
            continue
        if lines[i - 1].split()[:1] == ["ATTR_light_level"]:
            raise ValueError(f"line {i}: another light on the {unit} cap")
        tab = lines[i][:len(lines[i]) - len(lines[i].lstrip())]
        lines[i:i + 1] = [tab + want, lines[i], tab + "ATTR_light_level_reset"]
    if not lit:
        at = next(i for i, l in enumerate(lines) if l.split()[:1] == ["TEXTURE"])
        lines.insert(at + 1, f"TEXTURE_LIT {lines[at].split()[1].rsplit('/', 1)[0]}/{LIT_NAME}")
    return "\n".join(lines)


def lit_texture(text: str, picture: Image.Image) -> Image.Image:
    """The glow of the caps' own faces: how clear the plastic is in the picture, times red."""
    lines = text.split("\n")
    vt = np.array([l.split()[7:9] for l in lines if l.startswith("VT")], np.float64)
    idx = np.array([int(v) for l in lines if l.startswith("IDX") for v in l.split()[1:]])
    colour = np.asarray(picture.convert("RGB"), np.float32)
    size = colour.shape[0]
    if colour.shape[1] != size or size % SIZE:
        raise ValueError(f"unexpected picture of the FIRE caps: {colour.shape[1]} x {size}")
    cover = np.zeros((size, size), bool)
    for i in caps(lines).values():
        start, count = map(int, lines[i].split()[1:3])
        uv = vt[idx[start:start + count]].reshape(-1, 3, 2)
        for x, y in zip(uv[..., 0] * size, (1 - uv[..., 1]) * size):
            x0, x1, y0, y1 = (int(max(0, min(size, v))) for v in (x.min() - 1, x.max() + 2, y.min() - 1, y.max() + 2))
            den = (y[1] - y[2]) * (x[0] - x[2]) + (x[2] - x[1]) * (y[0] - y[2])
            if abs(den) < 1e-9:
                continue
            gx, gy = np.meshgrid(np.arange(x0, x1) + .5, np.arange(y0, y1) + .5)
            u = ((y[1] - y[2]) * (gx - x[2]) + (x[2] - x[1]) * (gy - y[2])) / den
            w = ((y[2] - y[0]) * (gx - x[2]) + (x[0] - x[2]) * (gy - y[2])) / den
            cover[y0:y1, x0:x1] |= (u >= -.02) & (w >= -.02) & (u + w <= 1.02)
    red = np.where(colour[..., 0] > 2 * colour[..., 1:].max(-1), colour[..., 0], 0)     # a grey neighbour never glows
    glow = np.clip(red / CLEAR, 0, 1) ** 1.5 * cover
    n = size // SIZE
    glow = glow.reshape(SIZE, n, SIZE, n).mean((1, 3))
    return Image.fromarray(np.rint(glow[..., None] * RED).astype(np.uint8))


def name_knobs(text: str) -> str:
    """The tooltip is the last column of a manipulator line."""
    out = []
    for line in text.split("\n"):
        head, tab, tip = line.rpartition("\t")
        out.append(head + tab + NAMES[tip] if tip in NAMES and head.startswith("ATTR_manip_") else line)
    text = "\n".join(out)
    missing = [new for new in NAMES.values() if f"\t{new}\n" not in text]
    if missing:
        raise ValueError(f"no knob for {', '.join(missing)}")
    return text


def payload(text: str) -> list[str]:
    return [l for l in text.split("\n") if l.startswith(("VT", "IDX", "POINT_COUNTS"))]


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--aircraft", type=Path, required=True)
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()
    staged = []                                                     # everything is made and checked before anything is written
    for relative, step in ((CAPS, light_caps), (CONTROLS, name_knobs)):
        path = args.aircraft / relative
        text = path.read_bytes().decode("latin-1")
        try:
            new = step(text)
        except ValueError as error:
            raise SystemExit(f"{relative}: {error}, nothing written")
        if payload(new) != payload(text) or step(new) != new:
            raise SystemExit(f"{relative}: check failed, nothing written")
        print(f"{relative}: {'already done' if new == text else 'changed'}")
        if new != text:
            staged.append((path, new.encode("latin-1")))
        if relative == CAPS:
            picture = path.parent / next(l.split()[1] for l in new.split("\n") if l.split()[:1] == ["TEXTURE"])
            lit, target = lit_texture(new, Image.open(picture)), picture.with_name(LIT_NAME)
            same = target.is_file() and np.array_equal(np.asarray(Image.open(target).convert("RGB")), np.asarray(lit))
            print(f"{target.name}: {'already done' if same else 'made'}")
            if not same:
                png = io.BytesIO()
                lit.save(png, "PNG", optimize=True)
                staged.insert(0, (target, png.getvalue()))          # the picture first: the object names it
    for path, data in staged if not args.dry_run else ():
        tmp = path.with_name(path.name + ".tmp-switch-effects")
        tmp.write_bytes(data)
        tmp.replace(path)


if __name__ == "__main__":
    main()
