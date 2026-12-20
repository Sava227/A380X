#!/usr/bin/env python3
"""How the exterior lights LOOK: billboards an eye can see from every side, and lit lenses for daylight.

tools/exterior_lights.py gives every lamp one billboard (_bb) with the aim, cone and colour of the light it throws (_pm).
X-Plane 12 draws a billboard with the luminance of RGB x cd x smoothstep(WIDTH, 1, cos(angle to DIR)) measured against
the exposure, so a beacon aimed straight up is 0 at the horizon, (1, 0, 0) at 3000 cd looks like 640 cd, and a landing
light is dark 12.5 deg off its axis. Laminar's A330 also draws lit lens meshes (ATTR_light_level .. <nits>); we had none.

This step works on the finished object (no FBW glTF): it rewrites the _bb lines only (the thrown light stays as approved
on 2026-11-27), adds a wide, weak billboard to every beam lamp and puts small lit lenses on the modelled lamp units.

    python3 exterior_light_looks.py --aircraft <aircraft> [--out <folder>]
"""
from __future__ import annotations

import argparse
from pathlib import Path

import numpy as np
from PIL import Image

OBJ = "objects/exterior/lights/a380x_ext_lights.obj"
TEX = "textures/exterior/lights/lamp_glow{}.png"
MARK = "# looks: exterior_light_looks.py"
# Laminar's static airliners (lights.txt airplane_nav_*_static_h): luminance 1, so the eye gets the full candela
RED, GREEN, WHITE = (4.37, 0.10, 0.04), (0.0, 1.36, 0.35), (1.39, 0.91, 0.77)
LAMP = (1.13, 0.98, 0.86)                       # the landing lamp colour (0.76 0.66 0.58) at luminance 1
OMNI = ((0.0, 0.0, 0.0), 1.0)                   # no direction, WIDTH 1: the same from every side (A330 beacons)
WIDE_CD, WIDE_HALF = 15000, 75                  # what is seen of a beam lamp from outside its beam


def cone(deg): return float(np.cos(np.radians(deg)))


def fmt(v):
    t = f"{float(v):.6f}".rstrip("0").rstrip(".")
    return "0" if t in ("", "-0") else t


def look(kind, rgb, d, width, cd):
    """(colour, candela, direction, WIDTH) of the billboard that shows this lamp."""
    if kind == "beacon": return RED, 40000, *OMNI
    if kind == "strobe":
        return ((1, 1, 1), 200000, *OMNI) if abs(d[0]) > 0.9 else ((1, 1, 1), 200000, d, width)      # wing tips / tail
    if kind == "nav":
        colour = RED if rgb[0] > 0.99 and rgb[1] < 0.1 else GREEN if rgb[0] < 0.1 else WHITE
        return colour, 5000, d, cone(80)
    return rgb, cd, d, width                                                                # beams keep theirs


# lit lenses, X-Plane's glTF frame (+x left, +z forward), measured on the installed meshes 2026-12-20; mirrored for the right
# group, colour cell (left, right), light dataref (left, right), nits, centre, facing, width, height (m), shape
NAV = "sim/flightmodel2/lights/nav_lights_brightness_ratio[0]"
STROBE = "sim/flightmodel2/lights/strobe_brightness_ratio[0]"
BEACON = "sim/flightmodel2/lights/beacon_brightness_ratio[0]"
LAND = "sim/flightmodel2/lights/landing_lights_brightness_ratio[{}]"
TAXI = "sim/flightmodel2/lights/taxi_lights_brightness_ratio[0]"
GEN = "sim/flightmodel2/lights/generic_lights_brightness_ratio[{}]"
PAIRS = [   # (group, cells, refs, nits, centre, facing, w, h, shape, lift along the facing)
    ("flex", "rg", (NAV, NAV), 7500, (38.7819, 2.7886, -11.1276), (0.1863, -0.004, 0.9825), 0.094, 0.088, "quad", 0.003),
    ("flex", "rg", (NAV, NAV), 7500, (38.7270, 2.7930, -11.0880), (1, 0, 0), 0.054, 0.088, "quad", 0.003),
    ("flex", "ww", (STROBE, STROBE), 100000, (38.5741, 2.7815, -10.9126), (0.8998, 0.0063, 0.4363), 0.160, 0.042, "quad", 0.003),
    ("flex", "ww", (NAV, NAV), 7500, (39.9120, 2.7200, -14.8700), (0, 0, -1), 0.050, 0.045, "dome", 0.0),
    ("body", "ll", (LAND.format(0), LAND.format(1)), 50000, (5.432, 0.168, 14.371), (0, -0.05, 1), 0.150, 0.150, "disc", -0.024),
    ("body", "ll", (LAND.format(0), LAND.format(1)), 50000, (5.433, 0.359, 14.371), (0, -0.05, 1), 0.150, 0.150, "disc", -0.024),
    ("body", "ll", (GEN.format(1), GEN.format(1)), 10000, (1.974, -1.031, 25.330), (0.568, -0.823, 0.009), 0.110, 0.055, "quad", 0.016),
    ("body", "ww", (GEN.format(2), GEN.format(2)), 10000, (3.358, 2.944, 24.690), (0.9723, 0.112, -0.2051), 0.090, 0.070, "quad", 0.0),
    ("body", "ww", (GEN.format(2), GEN.format(2)), 10000, (3.139, 1.357, 27.230), (0.9904, -0.04, -0.1321), 0.080, 0.060, "quad", 0.008),
    ("nose", "ll", (GEN.format(0), GEN.format(0)), 50000, (0.258, -1.493, 30.308), (0, -0.05, 1), 0.104, 0.104, "disc", 0.035),
    ("nose", "ll", (GEN.format(1), GEN.format(1)), 10000, (0.265, -2.011, 30.417), (0.642, -0.05, 0.765), 0.104, 0.104, "disc", 0.035),
]
SINGLES = [
    ("body", "w", NAV, 7500, (0, 3.655, -35.5), (0, 0, -1), 0.066, 0.070, "quad", 0.0),
    ("body", "w", STROBE, 100000, (0, 3.738, -35.5), (0, 0, -1), 0.066, 0.066, "quad", 0.0),
    ("body", "r", BEACON, 30000, (0.2897, 6.7569, 14.5772), (0.0757, 0.9971, 0), 0.090, 0.075, "dome", 0.0),
    ("body", "r", BEACON, 30000, (0.1231, -2.4295, 1.9340), (0, -1, 0), 0.090, 0.075, "dome", 0.0),
    ("nose", "l", TAXI, 50000, (0.003, -2.510, 30.707), (0, -0.1, 1), 0.104, 0.104, "disc", 0.035),
]
CELLS = "rgwl"
LIT = {"r": (255, 24, 10), "g": (0, 255, 90), "w": (255, 236, 216), "l": (255, 232, 204)}


def shape(kind, c, n, w, h, lift):
    """Vertices and triangles (outward) of a lens in the glTF frame; a dome is a half ellipsoid of height h."""
    n = np.asarray(n, float) / np.linalg.norm(n); c = np.asarray(c, float) + n * lift
    u = np.cross((0, 1, 0) if abs(n[1]) < 0.9 else (0, 0, 1), n); u /= np.linalg.norm(u); v = np.cross(n, u)
    if kind == "quad":
        pts = [(c + u * a * w / 2 + v * b * h / 2, n) for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
        return pts, [(0, 1, 2), (0, 2, 3)]
    seg = 16
    ang = np.arange(seg) * 2 * np.pi / seg
    if kind == "disc":
        pts = [(c, n)] + [(c + u * np.cos(a) * w / 2 + v * np.sin(a) * h / 2, n) for a in ang]
        return pts, [(0, 1 + k, 1 + (k + 1) % seg) for k in range(seg)]
    rings, pts, tri = 4, [], []
    for r in range(rings):
        e = r * np.pi / 2 / rings
        for a in ang:
            side = u * np.cos(a) + v * np.sin(a)
            m = side * np.cos(e) / (w / 2) + n * np.sin(e) / h
            pts.append((c + side * np.cos(e) * w / 2 + n * np.sin(e) * h, m / np.linalg.norm(m)))
    pts.append((c + n * h, n))
    for r in range(rings):
        for k in range(seg):
            a, b = r * seg + k, r * seg + (k + 1) % seg
            if r == rings - 1: tri.append((a, b, len(pts) - 1)); continue
            tri += [(a, b, b + seg), (a, b + seg, a + seg)]
    return pts, tri


def lenses():
    for g, cells, refs, nits, c, n, w, h, s, lift in PAIRS:
        for side, (cell, ref) in enumerate(zip(cells, refs)):
            m = np.array([1 if side == 0 else -1, 1, 1])
            yield (g + ("_L" if side == 0 else "_R") if g == "flex" else g), cell, ref, nits, shape(s, np.array(c) * m, np.array(n) * m, w, h, lift)
    for g, cell, ref, nits, c, n, w, h, s, lift in SINGLES:
        yield g, cell, ref, nits, shape(s, c, n, w, h, lift)


def rework(text: str) -> str:
    if MARK in text: return text
    vt, idx, draws = [], [], {}
    flip = np.array([-1.0, 1.0, -1.0])                                 # glTF frame -> the object's frame (X-Plane's own)
    for group, cell, ref, nits, (pts, tri) in lenses():
        base, start = len(vt), len(idx)
        uv = ((CELLS.index(cell) + 0.5) / len(CELLS), 0.5)
        vt += ["VT\t" + "\t".join(map(fmt, (*(p * flip), *(m * flip), *uv))) for p, m in pts]
        idx += [base + i for t in tri for i in (t[0], t[2], t[1])]      # OBJ8: clockwise from outside
        draws.setdefault(group, []).extend([
            "ANIM_begin", f"ANIM_hide\t-1\t0.004\t{ref}", f"ATTR_light_level\t0\t1\t{ref}\t{nits}",
            f"TRIS\t{start}\t{len(idx) - start}", "ATTR_light_level_reset", "ANIM_end"])
    out, group, flex, depth = [], "body", iter(("flex_L", "flex_R")), 0
    for l in text.split("\n"):
        w = l.split()
        if w[:1] == ["POINT_COUNTS"]:
            out += [f"TEXTURE\t../../../{TEX.format('')}", f"TEXTURE_LIT\t../../../{TEX.format('_LIT')}", "",
                    f"POINT_COUNTS\t{len(vt)}\t0\t0\t{len(idx)}", "", *vt, ""]
            full = len(idx) // 10 * 10
            out += ["IDX10\t" + "\t".join(map(str, idx[i:i + 10])) for i in range(0, full, 10)] + [f"IDX\t{i}" for i in idx[full:]]
            continue
        if w[:1] == ["#"] and "exterior_lights.py" in l:
            out += [l, MARK, *draws["body"]]
            continue
        if w[:1] == ["ANIM_begin"]:
            depth += 1
            if depth == 1: group = None
        elif w[:1] == ["ANIM_hide"] and depth == 1: group = "nose"
        elif w[:1] == ["ANIM_trans"] and depth == 1 and group is None: group = next(flex)
        elif w[:1] == ["ANIM_end"]:
            depth -= 1
            if depth == 0: out += ["\t" + d for d in draws[group]]; group = "body"
        if w[:1] == ["LIGHT_PARAM"] and w[1].endswith("_bb"):
            kind = w[1].split("_")[1]
            tab = l[:len(l) - len(l.lstrip())]
            pos, rgb, index, cd = w[2:5], tuple(map(float, w[5:8])), w[8], int(float(w[9][:-2]))
            d, width = tuple(map(float, w[10:13])), float(w[13])
            c, i, dd, ww = look(kind, rgb, d, width, cd)
            out.append(f"{tab}LIGHT_PARAM\t{w[1]} " + " ".join([*pos, *map(fmt, c), index, f"{i}cd", *map(fmt, dd), fmt(ww)]))
            if kind in ("landing", "taxi") or (kind == "generic" and index in ("0", "1")):
                out.append(f"{tab}LIGHT_PARAM\t{w[1]} " + " ".join([*pos, *map(fmt, LAMP), index, f"{WIDE_CD}cd", *map(fmt, d), fmt(cone(WIDE_HALF))]))
            continue
        out.append(l)
    return "\n".join(out)


def textures(root: Path):
    """16 px cells: red, green, white, lamp. The daylight colour is the lit one, so an unlit edge never looks black."""
    im = np.zeros((16, 16 * len(CELLS), 3), np.uint8)
    for k, c in enumerate(CELLS): im[:, 16 * k:16 * (k + 1)] = LIT[c]
    for suffix in ("", "_LIT"):
        p = root / TEX.format(suffix)
        p.parent.mkdir(parents=True, exist_ok=True)
        Image.fromarray(im).save(p)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--aircraft", type=Path, required=True)
    ap.add_argument("--out", type=Path)
    a = ap.parse_args()
    text = (a.aircraft / OBJ).read_text(encoding="latin-1")
    new = rework(text)
    assert rework(new) == new
    root = a.out or a.aircraft
    (root / OBJ).parent.mkdir(parents=True, exist_ok=True)
    (root / OBJ).write_text(new, encoding="latin-1")
    textures(root)
    print(f"{OBJ}: {text.count('LIGHT_PARAM')} -> {new.count('LIGHT_PARAM')} lights, {new.count('TRIS')} lit lenses")


if __name__ == "__main__":
    main()
