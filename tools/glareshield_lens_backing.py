#!/usr/bin/env python3
"""Solid dark backing behind the glareshield pushbutton lenses (MASTER WARN / CAUT, SIDESTICK PRIORITY,
AUTO LAND, ATC MSG, both sides).

FBW models these keys as a frame ring (panel_a380_cockpit_pushbuttons01_4k.obj) with the legend decal as the
only cap surface (decal_a380_pushbutton_decal.obj). In the sim the lenses still drew pale / see-through - the
inside of the windshield frame showed through them (user sim checks 2026-11-24 .. 11-30) - after the matte
maps, solid drawing and the DDS mip-alpha fix. A real lens has an opaque body behind its legend: this adds
one quad per lens, BACK m behind the legend face, sampling a near-black texel of the body texture, inside the
key's existing press-motion block (so it travels with the key). The legend decal stays as it is.

Only VT / IDX are appended and one marker + TRIS line inserted per key; POINT_COUNTS is updated. Idempotent.

    python3 tools/glareshield_lens_backing.py --aircraft "<X-Plane>/Aircraft/A380X-XP12" [--dry-run]
"""
from __future__ import annotations

import argparse
from pathlib import Path

from cockpit_feedback import DEFAULT_SOURCE, EYE, Source, _cross, _dot, _sub, _unit, _vec

OBJ = "objects/interior/cockpit-panels/panel_a380_cockpit_pushbuttons01_4k.obj"
MARKER = "# A380X LENS BACKING V1"
KEYS = ("MASTERWARN", "MASTERCAUT", "SIDESTICK", "AUTOLAND", "ATCMSG")
BACK = 0.0005                   # m behind the legend face (away from the crew)
DARK_UV = (0.5156, 0.6797)      # image-132: 32x32 texels, RGB <= 45 (mean ~2), opaque


def lens_quad(source: Source, key: str):
    """Four corners (+ normal) of the rectangle covering the key's legend faces (SEQ1, SEQ2), BACK behind it."""
    tris = [t for seq in ("_SEQ1", "_SEQ2") if key + seq in source.names
            for _m, ts, _c in source.primitives(source.names[key + seq]) for t in ts]
    if not tris:
        raise ValueError(f"{key}: no legend face")
    normal = _unit(_cross(_sub(tris[0][1], tris[0][0]), _sub(tris[0][2], tris[0][0])))
    points = [p for t in tris for p in t]
    centre = tuple(sum(p[a] for p in points) / len(points) for a in range(3))
    if _dot(normal, _sub(EYE, centre)) < 0:
        normal = tuple(-n for n in normal)                     # toward the crew
    across = _unit(_sub((1.0, 0.0, 0.0), tuple(normal[a] * normal[0] for a in range(3))))
    up = _unit(_cross(normal, across))
    if up[1] < 0:
        up = tuple(-u for u in up)
    s = [_dot(_sub(p, centre), across) for p in points]
    t = [_dot(_sub(p, centre), up) for p in points]
    depth = min(_dot(_sub(p, centre), normal) for p in points) - BACK
    corner = lambda a, b: tuple(centre[k] + a * across[k] + b * up[k] + depth * normal[k] for k in range(3))
    return [corner(min(s), min(t)), corner(max(s), min(t)), corner(max(s), max(t)), corner(min(s), max(t))], normal


def quad_lines(corners, normal):
    """4 VT lines and 6 local indices, OBJ8 front (clockwise: cross product away from the crew) toward the crew."""
    vt = ["VT\t" + _vec((*c, *normal, *DARK_UV)) for c in corners]
    order = [0, 1, 2, 0, 2, 3]
    a, b, c = (corners[i] for i in order[:3])
    if _dot(_cross(_sub(b, a), _sub(c, a)), normal) > 0:
        order = [0, 2, 1, 0, 3, 2]
    return vt, order


def patch(text: str, source: Source) -> tuple[str, list[str]]:
    if MARKER in text:
        return text, []
    lines = text.split("\n")
    row = next(i for i, l in enumerate(lines) if l.startswith("POINT_COUNTS"))
    counts = list(map(int, lines[row].split()[1:]))
    last_vt = max(i for i, l in enumerate(lines) if l.startswith("VT"))
    last_idx = max(i for i, l in enumerate(lines) if l.startswith(("IDX\t", "IDX10\t")))
    if sum(l.startswith("VT") for l in lines) != counts[0]:
        raise ValueError("vertex count differs from POINT_COUNTS")
    new_vt, new_idx, inserts, done = [], [], {}, []
    for short in ("CS", "FO"):
        for key in KEYS:
            node = f"PUSH_GLARESHIELD_{short}_{key}"
            block = next((i for i, l in enumerate(lines) if l.strip().startswith("# A380X FEEDBACK V1 ")
                          and l.split()[-1] == node), None)
            if block is None:
                raise ValueError(f"{node}: no press-motion block")
            tris = next(i for i in range(block, block + 12) if lines[i].strip().startswith("TRIS"))
            corners, normal = lens_quad(source, node)
            vt, order = quad_lines(corners, normal)
            start = counts[3] + len(new_idx)
            new_idx.extend(counts[0] + len(new_vt) + k for k in order)
            new_vt.extend(vt)
            indent = lines[tris][:len(lines[tris]) - len(lines[tris].lstrip())]
            inserts[tris] = [f"{indent}{MARKER} {node}", f"{indent}TRIS\t{start}\t6"]
            done.append(node)
    out = []
    for i, l in enumerate(lines):
        if i == row:
            l = "POINT_COUNTS\t" + "\t".join(map(str, (counts[0] + len(new_vt), counts[1], counts[2],
                                                        counts[3] + len(new_idx))))
        out.append(l)
        if i == last_vt:
            out.extend(new_vt)
        if i == last_idx:
            out.extend(f"IDX\t{k}" for k in new_idx)
        out.extend(inserts.get(i, []))
    return "\n".join(out), done


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--aircraft", type=Path, required=True)
    parser.add_argument("--source", type=Path, default=DEFAULT_SOURCE)
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()
    path = args.aircraft / OBJ
    text = path.read_bytes().decode("latin-1")
    patched, done = patch(text, Source(args.source))
    if done and not args.dry_run:
        tmp = path.with_name(path.name + ".tmp-lens")
        tmp.write_bytes(patched.encode("latin-1"))
        tmp.replace(path)
    print(f"{path.name}: {len(done)} lens backings {'would be ' if args.dry_run else ''}added")


if __name__ == "__main__":
    main()
