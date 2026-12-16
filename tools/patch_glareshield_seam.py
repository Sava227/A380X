#!/usr/bin/env python3
"""Close the see-through slit between the glareshield front face and the main instrument panel.

In panel_a380_cockpit_mip02_4k.obj's plane z~32.951 the lower edge of the glareshield front face
(mip01, y 2.834-2.840) and the top edge of the panel face (mip02, y ~2.830) leave a 4-9 mm slit
across |x| < 0.66 m with nothing behind it, so the outside shows as a thin white line from both
seats (in-sim report 2026-12-16). This adds one double-sided strip 9 mm behind the slit (z 32.960),
textured with a shadow-grey texel of mip02's own atlas. Its bottom edge follows mip02's top edge,
which drops at the outboard corners. Ray-cast check from both eyes: it fills every slit pixel and
hides no existing surface.

Patches the object in place, backs up by content hash, and is idempotent.

    python3 tools/patch_glareshield_seam.py --aircraft output/A380X-XP12 [--backup <dir>] [--dry-run]
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path

OBJ = 'objects/interior/cockpit-panels/panel_a380_cockpit_mip02_4k.obj'
MARKER = '# A380X GLARESHIELD SEAM V1'
Z, TOP, U, V = 32.960, 2.850, 0.54736, 0.06445
PROFILE = [(0.0, 2.826), (0.60, 2.826), (0.625, 2.821), (0.645, 2.8135), (0.656, 2.8135)]  # (|x|, bottom y)


def strip() -> tuple[list[str], list[int]]:
    """VT rows and local indices of the strip: aft-facing (-z) side, then forward-facing side."""
    pts = [(-x, y) for x, y in reversed(PROFILE[1:])] + PROFILE
    vts, idx = [], []
    for nz in (-1, 1):
        base = len(vts)
        for x, y in pts:
            vts += [f'VT\t{x:.4f}\t{y:.4f}\t{Z:.4f}\t0\t0\t{nz}\t{U}\t{V}',
                    f'VT\t{x:.4f}\t{TOP:.4f}\t{Z:.4f}\t0\t0\t{nz}\t{U}\t{V}']
        for k in range(len(pts) - 1):
            a, c = base + 2 * k, base + 2 * k + 2
            idx += [a, c, c + 1, a, c + 1, a + 1] if nz < 0 else [a, c + 1, c, a, a + 1, c + 1]
    return vts, idx


def patch(text: str) -> tuple[str, int]:
    if MARKER in text:
        return text, 0
    lines = text.split('\n')
    counts = [n for n, row in enumerate(lines) if row.split()[:1] == ['POINT_COUNTS']]
    if len(counts) != 1:
        raise ValueError('expected one POINT_COUNTS')
    _, nvt, nl, nlt, nidx = lines[counts[0]].split()
    nvt, nidx = int(nvt), int(nidx)
    kind = [row.split()[:1] for row in lines]
    last_vt = max(n for n, k in enumerate(kind) if k == ['VT'])
    last_idx = max(n for n, k in enumerate(kind) if k in (['IDX'], ['IDX10']))
    if last_vt > last_idx:
        raise ValueError('VT rows after IDX rows')
    vts, idx = strip()
    lines[counts[0]] = f'POINT_COUNTS\t{nvt + len(vts)}\t{nl}\t{nlt}\t{nidx + len(idx)}'
    lines[last_idx + 1:last_idx + 1] = [f'IDX\t{nvt + i}' for i in idx]
    lines[last_vt + 1:last_vt + 1] = vts
    while lines and lines[-1] == '':
        lines.pop()
    lines += ['', MARKER, f'TRIS\t{nidx}\t{len(idx)}', '']
    return '\n'.join(lines), len(idx) // 3


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--aircraft', type=Path, required=True)
    parser.add_argument('--backup', type=Path)
    parser.add_argument('--dry-run', action='store_true')
    args = parser.parse_args()
    path = args.aircraft / OBJ
    old = path.read_text()
    new, tris = patch(old)
    if not args.dry_run and new != old:
        if args.backup:
            args.backup.mkdir(parents=True, exist_ok=True)
            (args.backup / f'{path.name}.{hashlib.sha256(old.encode()).hexdigest()[:16]}').write_text(old)
        tmp = path.with_name('.' + path.name + '.tmp')
        tmp.write_text(new)
        tmp.replace(path)
    print(json.dumps({'seam_triangles': tris}))
    return 0


if __name__ == '__main__':
    sys.exit(main())
