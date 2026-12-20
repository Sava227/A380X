#!/usr/bin/env python3
"""Lit texture of the RMP reception knobs: black, with the light pipe (pointer) of each cap in the lamps' green.

The pointer is found in the albedo: a capsule from the cap centre to its rim, 1.4 mm wide, at the angle (given below,
measured 2026-12-20 from image-163.png in each cap's own plane, from crew right toward the windshield) of each knob.
RMP 3 shares RMP 2's texels, so only RMP 1 and 2 are drawn.  python3 rmp_pointer_texture.py <knobs01 obj> <out png>
"""
import re
import sys

import numpy as np
from PIL import Image

SIZE, SUB = 2048, 4
HALF_WIDTH, RIM = 0.70e-3, 3.9e-3
GREEN = (36, 255, 110)                 # replaced by the atlas' GREEN_CELL colour when known
ANGLE = {"1_VHF1": 223, "1_VHF2": 232, "1_VHF3": 218, "1_HF1": 229, "1_HF2": 228, "1_TEL1": 231, "1_TEL2": 217, "1_INT": 224,
         "1_CAB": 221, "1_PA": 221, "1_VOICE": 226, "1_DUMMY": 226, "2_VHF1": 219, "2_VHF2": 218, "2_VHF3": 222, "2_HF1": 222,
         "2_HF2": 223, "2_TEL1": 214, "2_TEL2": 227, "2_INT": 220, "2_CAB": 223, "2_PA": 222, "2_VOICE": 222, "2_DUMMY": 222}


def main(obj, out, colour=GREEN):
    lines = open(obj, encoding="latin-1").read().split("\n")
    vt = np.array([[float(x) for x in l.split()[1:9]] for l in lines if l.startswith("VT")])
    idx = np.array([int(x) for l in lines if l.startswith("IDX") for x in l.split()[1:]])
    cover = np.zeros((SIZE, SIZE), np.float32)
    for i, l in enumerate(lines):
        m = re.search(r"KNOB_RMP_(\d_\w+)_SEQ1$", l)
        if not m or m.group(1) not in ANGLE: continue
        body = lines[i:i + 22]
        pivot = np.array([float(x) for x in next(b for b in body if b.split()[:1] == ["ANIM_trans"]).split()[1:4]])
        n = -np.array([float(x) for x in next(b for b in body if b.split()[:1] == ["ANIM_rotate_begin"]).split()[1:4]])
        s, c = map(int, next(b for b in body if b.split()[:1] == ["TRIS"]).split()[1:3])
        e1 = np.array([-1.0, 0, 0]); e1 -= n * (e1 @ n); e1 /= np.linalg.norm(e1)
        e2 = np.cross(e1, -n); e2 *= np.sign(e2[2]) or 1                                   # toward the windshield
        a = np.radians(ANGLE[m.group(1)]); d = np.cos(a) * e1 + np.sin(a) * e2; q = np.cross(n, d)
        v = vt[idx[s:s + c]].reshape(-1, 3, 8)
        for t in v:
            p = t[:, :3] - pivot; al, ac = p @ d, p @ q
            x, y = t[:, 6] * SIZE * SUB, (1 - t[:, 7]) * SIZE * SUB
            x0, x1, y0, y1 = int(x.min()) - 1, int(x.max()) + 2, int(y.min()) - 1, int(y.max()) + 2
            X, Y = np.meshgrid(np.arange(x0, x1) + .5, np.arange(y0, y1) + .5)
            den = (y[1] - y[2]) * (x[0] - x[2]) + (x[2] - x[1]) * (y[0] - y[2])
            if abs(den) < 1e-9: continue
            u = ((y[1] - y[2]) * (X - x[2]) + (x[2] - x[1]) * (Y - y[2])) / den
            w = ((y[2] - y[0]) * (X - x[2]) + (x[0] - x[2]) * (Y - y[2])) / den
            r = 1 - u - w
            A, C = u * al[0] + w * al[1] + r * al[2], u * ac[0] + w * ac[1] + r * ac[2]
            on = (u >= 0) & (w >= 0) & (r >= 0) & (np.hypot(np.minimum(A, 0), C) < HALF_WIDTH) & (np.hypot(A, C) < RIM)
            np.add.at(cover, ((Y[on] // SUB).astype(int), (X[on] // SUB).astype(int)), 1 / SUB ** 2)
    g = np.clip(cover, 0, 1)[..., None] * np.array(colour, float)
    Image.fromarray(np.rint(g).astype(np.uint8)).save(out, optimize=True)
    print(out, int((cover > 0).sum()), "texels")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2], tuple(map(int, sys.argv[3].split(","))) if len(sys.argv) > 3 else GREEN)
