#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""A380X ground equipment: the 18 objects that A380XGround (native/ground) draws around the parked aircraft, and their texture.

Everything is made here from numbers: no library object, no photograph, no maker's name. Sizes are those of the usual
vehicles of each kind; the footprints are the ones native/ground/a380x_ground_model.h plans with (wheelbase, reach, rest, top).

Usage: make_ground_equipment.py <out dir> [font.ttf]      writes a380x_gse_<type>.obj, a380x_gse{,_nml,_lit}.png
"""
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gse_kit import Atlas, BRIDGE, Kit, LAMPS, LIFT, Tile, font_tile, write  # noqa: E402

FONT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../native/avionics/xp-kit-flypad/Fonts/efb/Manrope-Bold.ttf')
PAINT = dict(white=(224, 226, 226), grey=(146, 150, 154), yellow=(232, 172, 16), orange=(218, 92, 22), red=(170, 26, 24), blue=(24, 62, 120),
             dark=(44, 46, 50), black=(22, 22, 24))


# ---------------------------------------------------------------- texture
def make_atlas(font):
    a = Atlas(2048)

    def stripes(w, h, c0, c1, step):
        return Tile(w, h, c0, 0.4).paint(lambda d, s: [d.polygon([(x * s, h * s), ((x + step) * s, h * s), ((x + step + h) * s, 0), ((x + h) * s, 0)], fill=255)
                                                       for x in range(-h - step, w, 2 * step)], colour=c1)
    # 512 high
    t = Tile(512, 512, (206, 210, 212), 0.55, 0.0, seed=3)                        # side wall of a truck body
    for x in range(0, 512, 64): t.rect(x, 0, x + 3, 512, height=-1.5, colour=(150, 154, 158))
    t.rect(0, 0, 512, 14, height=2, colour=(170, 174, 178), metal=0.6).rect(0, 470, 512, 512, height=2, colour=(90, 94, 98), metal=0.6)
    for x in range(0, 512, 64): t.rect(x + 6, 440, x + 58, 452, colour=(196, 24, 22) if x // 64 % 2 else (236, 236, 236), gloss=0.8)
    a.add('panel', t.dirt(0.35))
    t = Tile(512, 512, (34, 36, 40), 0.3, seed=5)                                 # the inside of a catering truck: trolleys
    for x in range(40, 472, 72):
        for y in (150, 330):
            t.rect(x, y, x + 64, y + 165, colour=(168, 172, 176), metal=0.7, gloss=0.5, height=3)
            t.rect(x + 6, y + 8, x + 58, y + 157, colour=(188, 192, 196), metal=0.7, height=1).rect(x + 26, y + 70, x + 38, y + 90, colour=(180, 30, 26)).rect(x + 8, y + 146, x + 56, y + 152, colour=(40, 40, 44))
    t.rect(0, 0, 512, 40, colour=(20, 20, 22)).rect(0, 498, 512, 512, colour=(90, 94, 96)).rect(150, 52, 362, 60, colour=(250, 246, 230), lit=(255, 244, 214))
    a.add('trolleys', t)
    t = Tile(512, 512, (176, 182, 186), 0.5, 0.75, seed=7)                        # side of an LD3 container
    for x in range(64, 512, 64): t.rect(x - 2, 20, x + 2, 492, height=2.5, colour=(150, 156, 160))
    for r in ((0, 0, 512, 22), (0, 490, 512, 512), (0, 0, 18, 512), (494, 0, 512, 512)): t.rect(*r, height=4, colour=(200, 204, 208), metal=0.8)
    for x in range(10, 512, 24):
        for y in (11, 501): t.disc(x, y, 3, height=1.5, colour=(120, 124, 128))
    t.rect(150, 70, 362, 120, colour=(236, 238, 238), metal=0.0)
    from PIL import ImageFont
    f = ImageFont.truetype(font, 62)
    t.paint(lambda d, s: d.text((256 * s, 95 * s), 'AKE 38042 XP', font=f, fill=255, anchor='mm'), colour=(24, 24, 28))
    t.rect(380, 340, 450, 420, colour=(232, 180, 30), metal=0).rect(388, 350, 442, 356, colour=(30, 30, 30)).rect(388, 364, 442, 368, colour=(30, 30, 30)).rect(388, 376, 430, 380, colour=(30, 30, 30))
    a.add('uld', t.dirt(0.2))
    t = Tile(512, 512, (72, 88, 108), 0.2, seed=11)                               # its canvas door
    for x in range(0, 512, 40): t.rect(x, 20, x + 14, 492, height=3, colour=(80, 98, 120))
    for x in (90, 250, 410): t.rect(x, 16, x + 16, 496, height=3, colour=(226, 150, 20), gloss=0.3)
    for y in (120, 300): t.rect(16, y, 496, y + 12, height=3, colour=(226, 150, 20), gloss=0.3)
    for r in ((0, 0, 512, 22), (0, 490, 512, 512), (0, 0, 18, 512), (494, 0, 512, 512)): t.rect(*r, height=5, colour=(200, 204, 208), metal=0.8, gloss=0.5)
    a.add('uld_door', t.dirt(0.2))
    # 256 high
    for i, (name, c) in enumerate(PAINT.items()):
        a.add(name, Tile(256 if i < 4 else 240, 240, c, 0.3 if name in ('dark', 'black') else 0.6, wear=0.022 if name == 'white' else 0.04, seed=20 + i).dirt(0.10), 2.4)
    t = Tile(256, 240, (216, 218, 218), 0.5, seed=31)                             # louvres
    for y in range(24, 216, 16): t.rect(18, y, 238, y + 8, colour=(58, 60, 64), height=-4, gloss=0.2).rect(18, y + 8, 238, y + 11, colour=(236, 238, 238), height=2)
    a.add('louver', t.rect(6, 6, 250, 10, height=-1.5, colour=(120, 122, 126)).rect(6, 230, 250, 234, height=-1.5, colour=(120, 122, 126)).dirt(0.25), 1.0)
    t = Tile(256, 240, (176, 180, 184), 0.5, 0.6, seed=33)                        # roller shutter
    for y in range(0, 240, 14): t.rect(0, y, 256, y + 3, height=-3, colour=(110, 114, 118)).rect(0, y + 7, 256, y + 9, height=2)
    a.add('shutter', t.rect(100, 214, 156, 222, colour=(40, 40, 44), metal=0).dirt(0.2))
    t = Tile(240, 240, (122, 126, 130), 0.45, 0.7, seed=35)                       # tear plate
    for i, x in enumerate(range(0, 240, 20)):
        for j, y in enumerate(range(0, 240, 20)):
            d = 1 if (i + j) % 2 else -1
            t.hgt += 0
            t.paint(lambda c, s, x=x, y=y, d=d: c.line([((x + 4) * s, (y + (4 if d > 0 else 16)) * s), ((x + 16) * s, (y + (16 if d > 0 else 4)) * s)], fill=255, width=3 * s), height=2.5, colour=(164, 168, 172))
    a.add('plate', t, 0.8)
    t = Tile(240, 240, (52, 54, 58), 0.35, 0.3, seed=37)                          # roller deck of a loader
    for y in range(8, 240, 30): t.rect(12, y, 228, y + 14, colour=(156, 160, 164), metal=0.85, gloss=0.6, height=5).rect(12, y + 5, 228, y + 8, colour=(206, 208, 210), metal=0.85, gloss=0.7, height=2)
    a.add('rollers', t.rect(0, 0, 10, 240, colour=(200, 150, 20), height=3).rect(230, 0, 240, 240, colour=(200, 150, 20), height=3), 1.4)
    t = Tile(128, 240, (30, 30, 32), 0.22, seed=39)                               # conveyor belt
    for y in range(0, 240, 30): t.rect(0, y, 128, y + 5, height=4, colour=(44, 44, 46))
    a.add('belt', t, 1.0)
    t = Tile(240, 240, (64, 66, 70), 0.4, 0.4, seed=41)                           # front wheel: rim with bolts; the tile's circle is the rim
    t.disc(120, 120, 119, colour=(196, 198, 200), metal=0.5, gloss=0.55).disc(120, 120, 119, 106, colour=(120, 122, 126), height=4)
    t.disc(120, 120, 92, 84, height=-3, colour=(140, 142, 146))
    for i in range(10):
        ang = math.radians(36 * i)
        t.disc(120 + 72 * math.cos(ang), 120 + 72 * math.sin(ang), 7, colour=(88, 90, 94), height=4, metal=0.8)
        t.disc(120 + 99 * math.cos(ang + 0.31), 120 + 99 * math.sin(ang + 0.31), 6, colour=(30, 30, 32), height=-4)
    a.add('rim_front', t.disc(120, 120, 38, colour=(150, 152, 156), height=6, metal=0.7).disc(120, 120, 22, colour=(60, 62, 66), height=4))
    t = Tile(240, 240, (30, 31, 34), 0.3, 0.3, seed=43)                           # rear wheel: deep rim
    t.disc(120, 120, 119, 100, colour=(176, 178, 182), metal=0.5, gloss=0.5, height=6).disc(120, 120, 100, colour=(66, 68, 72), height=-4)
    for i in range(10): t.disc(120 + 64 * math.cos(math.radians(36 * i)), 120 + 64 * math.sin(math.radians(36 * i)), 7, colour=(120, 122, 126), height=4, metal=0.8)
    a.add('rim_rear', t.disc(120, 120, 44, colour=(120, 122, 126), height=8, metal=0.6))
    # 120 high
    t = Tile(240, 120, (20, 28, 36), 0.96, seed=45)                               # window
    for y in range(120): t.col[y] += 0.16 * (1 - y / 120) ** 2
    t.paint(lambda d, s: d.polygon([(60 * s, 0), (110 * s, 0), (40 * s, 120 * s), (0, 120 * s), (0, 100 * s)], fill=255), colour=(44, 56, 66))
    for r in ((0, 0, 240, 5), (0, 115, 240, 120), (0, 0, 5, 120), (235, 0, 240, 120)): t.rect(*r, colour=(14, 14, 16), gloss=0.2, height=3)
    a.add('glass', t)
    t = Tile(240, 120, (30, 31, 33), 0.3, seed=47)                                # grille
    for y in range(8, 112, 16): t.rect(8, y, 232, y + 8, colour=(74, 76, 80), height=4)
    a.add('grille', t)
    t = Tile(240, 120, (120, 124, 128), 0.45, 0.6, seed=49)                       # stair tread, its nose at the bottom
    for x in range(0, 240, 10): t.rect(x, 0, x + 4, 100, height=3, colour=(150, 154, 158))
    a.add('step', t.rect(0, 100, 240, 120, colour=(238, 190, 20), metal=0, gloss=0.4))
    t = Tile(240, 120, (52, 54, 58), 0.4, seed=51)                                # operator's panel
    for x in (30, 74, 118): t.disc(x, 36, 18, colour=(232, 232, 226)).disc(x, 36, 18, 15, colour=(20, 20, 20), height=2).rect(x - 1, 22, x + 1, 38, colour=(180, 20, 20))
    for i, x in enumerate(range(20, 220, 22)): t.disc(x, 84, 7, colour=((200, 40, 30), (40, 160, 60), (230, 180, 30), (220, 220, 220))[i % 4], height=3)
    a.add('controls', t.rect(150, 18, 224, 56, colour=(30, 60, 50), lit=(40, 140, 90)).disc(210, 84, 13, colour=(210, 30, 24), height=5))
    for name, c, m, g in (('alu', (186, 190, 194), 0.8, 0.6), ('steel', (120, 124, 130), 0.85, 0.65), ('rubber', (28, 28, 30), 0.0, 0.2), ('seat', (34, 36, 42), 0.0, 0.15)):
        a.add(name, Tile(120, 120, c, g, m, 0.05, seed=53), 1.2)
    t = Tile(120, 120, (30, 30, 32), 0.2, seed=55)                                # tyre tread, around the wheel from left to right
    for y in (18, 46, 74, 102): t.rect(0, y, 120, y + 5, height=-5, colour=(14, 14, 15))
    for x in range(0, 120, 15): t.rect(x, 0, x + 3, 18, height=-4, colour=(16, 16, 17)).rect(x, 107, x + 3, 120, height=-4, colour=(16, 16, 17))
    a.add('tread', t)
    for name, c in (('duct', (236, 184, 26)), ('duct_blue', (40, 92, 150)), ('cable', (26, 26, 28))):
        t = Tile(60, 60, c, 0.35, seed=57)
        for y in range(0, 60, 15): t.rect(0, y, 60, y + 5, height=3, colour=tuple(int(v * 0.7) for v in c))
        a.add(name, t)
    t = Tile(120, 60, (60, 62, 66), 0.5, 0.5, seed=59)                            # lamps
    t.disc(34, 30, 24, colour=(236, 238, 240), gloss=0.95, lit=(255, 250, 232), height=3).disc(88, 30, 18, colour=(236, 238, 240), gloss=0.95, lit=(255, 250, 232), height=3)
    a.add('lamp_front', t)
    t = Tile(120, 60, (30, 30, 32), 0.5, seed=61)
    a.add('lamp_rear', t.rect(4, 6, 58, 54, colour=(150, 16, 14), gloss=0.9, lit=(255, 24, 16), height=3).rect(62, 6, 90, 54, colour=(220, 120, 20), gloss=0.9, height=3).rect(94, 6, 116, 54, colour=(220, 220, 220), gloss=0.9, height=3))
    a.add('lamp_work', Tile(60, 60, (40, 40, 44), 0.5, seed=63).rect(6, 6, 54, 54, colour=(240, 240, 236), gloss=0.95, lit=(255, 250, 235), height=2))
    a.add('beacon', Tile(60, 60, (232, 120, 10), 0.9, seed=65).rect(0, 0, 60, 60, lit=(255, 120, 0)))
    a.add('hazard', stripes(240, 60, (236, 182, 16), (22, 22, 24), 30), 1.0)
    a.add('redwhite', stripes(240, 60, (232, 232, 232), (186, 22, 20), 30), 1.0)
    for name, text, fg, bg in (('t_catering', 'CABIN CATERING', (24, 62, 120), (206, 210, 212)), ('t_fuel', 'HYDRANT DISPENSER', (240, 240, 240), (170, 26, 24)),
                               ('t_jet', 'JET A-1  FLAMMABLE  NO SMOKING', (240, 240, 240), (22, 22, 24)), ('t_gpu', 'GROUND POWER 400 Hz', (24, 24, 28), (224, 226, 226)),
                               ('t_asu', 'AIR START UNIT', (24, 24, 28), (232, 172, 16)), ('t_acu', 'PRE-CONDITIONED AIR', (240, 240, 240), (24, 62, 120)),
                               ('t_water', 'POTABLE WATER', (240, 240, 240), (24, 62, 120)), ('t_lav', 'LAVATORY SERVICE', (24, 24, 28), (224, 226, 226)),
                               ('t_stairs', 'PASSENGER STAIRS', (24, 62, 120), (224, 226, 226)), ('t_keep', 'KEEP CLEAR', (22, 22, 24), (232, 172, 16)), ('t_tug', 'TOW TRACTOR', (24, 24, 28), (224, 226, 226))):
        a.add(name, font_tile(text, fg, bg, font, 480, 48))
    return a


# ---------------------------------------------------------------- parts
def line(n, x, p, q, w=0.014, mat='dark'):
    """A seam on a side wall at x from (z, y) to (z, y)."""
    (za, ya), (zb, yb) = p, q
    l = math.hypot(zb - za, yb - ya); dz, dy = (yb - ya) / l * w / 2, -(zb - za) / l * w / 2
    n.quad((x, ya - dy, za - dz), (x, yb - dy, zb - dz), (x, yb + dy, zb + dz), (x, ya + dy, za + dz), mat)
    n.quad((x, ya + dy, za + dz), (x, yb + dy, zb + dz), (x, yb - dy, zb - dz), (x, ya - dy, za - dz), mat)


def side(n, x, z0, z1, y0, y1, mat, off=0.006):
    """A picture on a side wall: x = +-half width; readable from outside."""
    if x > 0: n.quad((x + off, y0, z1), (x + off, y0, z0), (x + off, y1, z0), (x + off, y1, z1), mat)
    else: n.quad((x - off, y0, z0), (x - off, y0, z1), (x - off, y1, z1), (x - off, y1, z0), mat)


def lamps(n, zf, zr, w, y=0.78, yr=0.72, size=1.0):
    n = n.placed()
    for s in (-1, 1):
        x = s * (w / 2 - 0.30)
        n.quad((x + 0.16 * size, y - 0.08 * size, zf - 0.006), (x - 0.16 * size, y - 0.08 * size, zf - 0.006), (x - 0.16 * size, y + 0.08 * size, zf - 0.006), (x + 0.16 * size, y + 0.08 * size, zf - 0.006), 'lamp_front')
        n.quad((x - 0.15, yr - 0.07, zr + 0.006), (x + 0.15, yr - 0.07, zr + 0.006), (x + 0.15, yr + 0.07, zr + 0.006), (x - 0.15, yr + 0.07, zr + 0.006), 'lamp_rear')
    on = n.shown(LAMPS, 0.5, 1.5)
    for s in (-1, 1):
        on.light('HGV_headlight', s * (w / 2 - 0.30), y, zf - 0.05); on.light('HGV_taillight', s * (w / 2 - 0.30), yr, zr + 0.05)


def cab(n, x0, x1, zf, depth, h, colour, floor=0.62, y_win=1.28, wheel_z=None, r=0.4, seams=True):
    """Forward-control cab: sloped windscreen, side windows, door seams, mirrors."""
    zb = zf + depth
    out = [(zf + 0.10, floor), (zf + 0.02, floor + 0.16), (zf + 0.02, y_win - 0.06), (zf + 0.30, h - 0.12), (zf + 0.46, h), (zb - 0.08, h), (zb, h - 0.08), (zb, floor)]
    n.prism(out, x0, x1, colour, edges={7: 'dark'})
    dz, dy = 0.28, h - 0.12 - (y_win - 0.06); l = math.hypot(dz, dy); oz, oy = -dy / l * 0.010, dz / l * 0.010
    at = lambda t: (zf + 0.02 + dz * t + oz, y_win - 0.06 + dy * t + oy)
    (za, ya), (zc, yc) = at(0.06), at(0.97)
    n.quad((x1 - 0.08, ya, za), (x0 + 0.08, ya, za), (x0 + 0.08, yc, zc), (x1 - 0.08, yc, zc), 'glass')
    for s, x in ((-1, x0 - 0.006), (1, x1 + 0.006)):
        p = [(zf + 0.24, y_win), (zb - 0.34, y_win), (zb - 0.34, h - 0.20), (zf + 0.46, h - 0.20)]
        if s > 0: n.quad((x, p[1][1], p[1][0]), (x, p[0][1], p[0][0]), (x, p[3][1], p[3][0]), (x, p[2][1], p[2][0]), 'glass')
        else: n.quad(*((x, y, z) for z, y in p), 'glass')
        if seams:
            for a, b in (((zf + 0.16, floor + 0.05), (zf + 0.16, y_win - 0.02)), ((zb - 0.26, floor + 0.05), (zb - 0.26, h - 0.14)), ((zf + 0.16, floor + 0.05), (zb - 0.26, floor + 0.05))): line(n, x, a, b)
            n.box(x - 0.02, x + 0.02, y_win - 0.16, y_win - 0.12, zb - 0.50, zb - 0.34, 'black')
        n.rod((x, y_win + 0.02, zf + 0.26), (x + s * 0.16, y_win + 0.10, zf + 0.14), 0.014, 'black', 5)
        n.bevel(x + s * 0.16 - 0.08, x + s * 0.16 + 0.08, y_win + 0.04, y_win + 0.42, zf + 0.08, zf + 0.15, 'black', 0.02)
        if wheel_z is not None:                                                   # wheel arch
            q = [(x + s * 0.002, r + r * 1.22 * math.sin(math.radians(t)), wheel_z + r * 1.22 * math.cos(math.radians(t))) for t in range(0, 181, 15)]
            n.poly([(a, max(b, floor), c) for a, b, c in q], (s, 0, 0), 'black')
    n.quad((x0 + 0.5, y_win + 0.1, zb + 0.006), (x1 - 0.5, y_win + 0.1, zb + 0.006), (x1 - 0.5, h - 0.25, zb + 0.006), (x0 + 0.5, h - 0.25, zb + 0.006), 'glass')


def truck(n, zf, zr, w, depth, h, wb, r, colour, tyre=0.28, tank=True):
    """Chassis with cab, wheels, lamps and beacon; the body comes on top of the frame (y 0.86)."""
    hw = w / 2
    cab(n, -hw + 0.04, hw - 0.04, zf, depth, h, colour, wheel_z=-wb if abs(-wb - (zf + depth / 2)) < depth / 2 + r else None, r=r)
    n.bevel(-hw, hw, 0.34, 0.66, zf - 0.02, zf + 0.22, 'dark', 0.05)
    n.quad((0.55, 0.80, zf + 0.012), (-0.55, 0.80, zf + 0.012), (-0.55, 1.14, zf + 0.012), (0.55, 1.14, zf + 0.012), 'grille')
    for s in (-1, 1):
        n.box(s * 0.44 - 0.06, s * 0.44 + 0.06, 0.58, 0.86, zf + 0.3, zr, 'dark', 'LRBTK')
        n.wheel(s * (hw - tyre / 2 - 0.01), -wb, r, tyre, steered=True)
        n.wheel(s * (hw - tyre / 2 - 0.01), 0.0, r, tyre, dual=True)
        n.guard(min(s * hw, s * (hw - 2 * tyre - 0.08)), max(s * hw, s * (hw - 2 * tyre - 0.08)), 0.0, r, r * 1.22, 'black', -80, 80, 7)
        n.box(min(s * (hw - 0.04), s * (hw - 0.36)), max(s * (hw - 0.04), s * (hw - 0.36)), 0.42, 0.47, zf + depth - 0.75, zf + depth - 0.30, 'plate')
        if tank and wb > 3.2:
            z0 = zf + depth + 0.25 if zf + depth > -wb + r else -wb + r + 0.35
            z1 = min(z0 + 1.0, -r - 0.25)
            if z1 - z0 > 0.35: n.rod((s * (hw - 0.30), 0.62, z0), (s * (hw - 0.30), 0.62, z1), 0.24, 'alu' if s < 0 else 'dark', 12, caps=True)
    n.rod((-hw + 0.3, r, 0), (hw - 0.3, r, 0), 0.10, 'dark', 8); n.rod((-hw + 0.3, r, -wb), (hw - 0.3, r, -wb), 0.07, 'dark', 8)
    n.box(-hw, hw, 0.40, 0.52, zr - 0.10, zr, 'redwhite')
    for s in (-1, 1): n.box(s * 0.7 - 0.04, s * 0.7 + 0.04, 0.5, 0.80, zr - 0.10, zr - 0.02, 'dark')
    n.box(-hw + 0.05, hw - 0.05, 0.62, 0.82, zr - 0.06, zr, 'dark')
    lamps(n, zf - 0.02, zr, w, 0.52, 0.72, 0.85)
    n.beacon(0, h, zf + depth * 0.6)


def lifted(n, rest, top):
    """What rides on the lifted platform; y = 0 is its floor."""
    return n.move(LIFT, [(rest, (0, rest, 0)), (top, (0, top, 0))])


# ---------------------------------------------------------------- vehicles
def stairs(k):
    n = k.obj(); rest, top = 3.2, 6.2
    truck(n, -5.4, 3.5, 2.3, 1.62, 2.36, 4.0, 0.40, 'white')
    y1, z1, z2, a0 = 0.46, 3.30, -3.42, 36.2
    keys = [rest + (top - rest) * i / 10 for i in range(11)]
    ang = lambda l: math.degrees(math.atan2(l - 0.05 - y1, z1 - z2)) - a0
    up = (0, math.cos(math.radians(a0)), -math.sin(math.radians(a0)))

    def flight(node, y, z, s0, s1, width, first, lift_):
        """Part of the stair: s = metres up the slope from the hinge at (y, z)."""
        f = node.placed(0, y, z, rx=a0)
        hw = width / 2
        for x in (-hw, hw):
            f.box(x - 0.035, x + 0.035, -0.20 + lift_, 0.09 + lift_, -s1, -s0, 'white')
            m = max(1, round((s1 - s0) / 1.25)); ps = [s0 + 0.10 + (s1 - s0 - 0.2) * i / m for i in range(m + 1)]
            tip = [(x, 0.09 + lift_ + up[1] * 0.98, -s + up[2] * 0.98) for s in ps]
            for s, t in zip(ps, tip): f.rod((x, 0.05 + lift_, -s), t, 0.02, 'alu', 5)
            f.rod(tip[0], tip[-1], 0.026, 'alu', 6)
            lo = [(x, 0.10 + lift_, -s0 - 0.1), (x, 0.10 + lift_, -s1 + 0.1)]; hi = [tuple(c + d * 0.70 for c, d in zip(p, up)) for p in lo]
            f.quad(lo[0], lo[1], hi[1], hi[0], 'white'); f.quad(lo[1], lo[0], hi[0], hi[1], 'white')
            mid = [tuple(c + d * 0.46 for c, d in zip(p, up)) for p in lo]; hi2 = [tuple(c + d * 0.60 for c, d in zip(p, up)) for p in lo]
            e = 0.008 if x > 0 else -0.008
            A, B, C, D = ((p[0] + e, p[1], p[2]) for p in (mid[0], mid[1], hi2[1], hi2[0]))
            f.quad(A, B, C, D, 'blue') if x > 0 else f.quad(B, A, D, C, 'blue')
        s = s0 + first
        while s < s1 - 0.05:
            t = f.placed(0, lift_, -s, rx=-a0)
            t.quad((-hw, 0, 0.15), (hw, 0, 0.15), (hw, 0, -0.15), (-hw, 0, -0.15), 'step')
            t.box(-hw, hw, -0.04, -0.001, -0.15, 0.15, 'alu', 'BK')
            s += 0.3215
    low = n.turn((1, 0, 0), LIFT, [(l, ang(l)) for l in keys], at=(0, y1, z1))
    flight(low, y1, z1, 0.05, 5.25, 1.72, 0.22, -0.10)
    p = lifted(n, rest, top)
    high = p.turn((1, 0, 0), LIFT, [(l, ang(l)) for l in keys], at=(0, -0.05, z2))
    flight(high, -0.05, z2, -5.10, -0.02, 1.52, 0.12, 0.0)
    # platform
    p.box(-1.15, 1.15, -0.17, 0, -5.46, z2, 'white', T='plate')
    p.rod((-1.15, -0.07, -5.46), (1.15, -0.07, -5.46), 0.07, 'rubber', 8, caps=True)
    for x in (-1.12, 1.12):
        p.rail([(x, 0, -4.35), (x, 0, z2 + 0.02)], 1.08, mat='alu', infill='white')      # the open door leaf needs the first metre
    for s in (-1, 1): p.rail([(s * 1.12, 0, z2), (s * 0.80, 0, z2)], 1.08, mat='alu', mid=False)
    for s in (-1, 1): side(p, s * 1.155, -5.40, z2 - 0.04, -0.15, 0.0, 't_stairs')
    # telescopic columns, frame and engine cover below the stair
    for x in (-0.95, 0.95):
        n.box(x - 0.09, x + 0.09, 0.80, 2.85, -3.66, -3.48, 'yellow')
        n.move(LIFT, [(rest, (0, 0, 0)), (top, (0, 1.5, 0))]).box(x - 0.07, x + 0.07, 0.90, 2.95, -3.64, -3.50, 'steel')
        p.box(x - 0.05, x + 0.05, -2.15, -0.15, -3.62, -3.52, 'steel')
    n.bevel(-0.75, 0.75, 0.86, 1.30, -3.35, -1.2, 'white', 0.05, L='louver', R='louver')
    n.box(-1.0, 1.0, 0.82, 0.88, -3.3, 2.6, 'plate')
    n.box(-0.95, 0.95, 0.30, 0.46, 2.9, 3.5, 'plate')
    for s in (-1, 1): n.box(s * 0.98 - 0.1, s * 0.98 + 0.1, 0.12, 0.8, 1.35, 1.55, 'yellow')
    return n


def catering(k, upper=False):
    n = k.obj()
    if upper: wb, zf, zr, b0, b1, rest, top, fold, ext, arms, w = 5.6, -6.9, 3.9, -3.4, 4.0, 1.30, 8.8, 2.5, (1.95, 3.79), 5.4, 2.5
    else: wb, zf, zr, b0, b1, rest, top, fold, ext, arms, w = 4.4, -5.8, 2.6, -3.7, 2.7, 1.10, 6.4, 2.35, (0.44,), 4.4, 2.5
    truck(n, zf, zr, 2.45, 1.75, 2.44, wb, 0.50 if upper else 0.45, 'white', 0.30)
    n.box(-0.72, 0.72, 0.84, 0.96, b0 + 0.15, b1 - 0.15, 'dark')
    n.scissor((-0.52, 0.52), (b0 + b1) / 2, 0.98, 0.13, rest, top, 2, arms)
    legs = n.move(LIFT, [(rest, (0, 0, 0)), (rest + 0.8, (0, -0.26, 0)), (top, (0, -0.26, 0))])
    for x in (-1.08, 1.08):
        for z in (b0 + 0.45, zr - 0.35) if not upper else (b0 + 0.45, 1.3, zr - 0.35):
            n.box(x - 0.09, x + 0.09, 0.50, 1.0, z - 0.09, z + 0.09, 'dark'); legs.box(x - 0.06, x + 0.06, 0.33, 0.95, z - 0.06, z + 0.06, 'steel'); legs.box(x - 0.16, x + 0.16, 0.26, 0.33, z - 0.16, z + 0.16, 'yellow')
    b = lifted(n, rest, top)
    b.bevel(-w / 2, w / 2, -0.13, 2.36, b0, b1, 'white', 0.05, L='panel', R='panel', K='shutter', F='white')
    b.box(-w / 2 + 0.1, w / 2 - 0.1, -0.135, -0.13, b0 + 0.1, b1 - 0.1, 'dark', 'B')
    for s in (-1, 1):
        side(b, s * w / 2, b0 + 0.9, b0 + 4.5, 1.42, 1.78, 't_catering')
        side(b, s * w / 2, b0 + 0.06, b1 - 0.06, 0.62, 0.78, 'blue', 0.004)
    b.quad((0.95, 0.02, b0 - 0.008), (-0.95, 0.02, b0 - 0.008), (-0.95, 2.1, b0 - 0.008), (0.95, 2.1, b0 - 0.008), 'trolleys')
    for s in (-1, 1): b.box(s * 1.02 - 0.05, s * 1.02 + 0.05, 0, 2.18, b0 - 0.05, b0, 'yellow')
    b.box(-1.07, 1.07, 2.12, 2.22, b0 - 0.05, b0, 'yellow')
    for s in (-1, 1): b.box(s * 0.8 - 0.1, s * 0.8 + 0.1, 2.40, 2.54, b0 - 0.02, b0 + 0.12, 'dark', F='lamp_work')
    # platform: stands upright before the body until the body is above the cab
    f = b.turn((1, 0, 0), LIFT, [(rest, 88), (2.85, 88), (4.05, 0), (top, 0)], at=(0, 0, b0 - 0.06))
    z0 = b0 - 0.06
    f.box(-1.10, 1.10, -0.11, 0, z0 - fold, z0, 'yellow', T='plate')
    for s in (-1, 1):
        r = f.turn((0, 0, 1), LIFT, [(rest, s * 88), (4.05, s * 88), (4.7, 0), (top, 0)], at=(s * 1.07, 0.02, 0))
        r.rail([(s * 1.07, 0.02, z0 - 0.06), (s * 1.07, 0.02, z0 - (fold - 0.12 if upper else fold - 0.65))], 1.06)
    z = z0 - fold
    for i, e in enumerate(ext):
        g = f.move(BRIDGE, [(0, (0, 0, 0)), (1, (0, 0, -e))])
        y = -0.018 * (i + 1); hw = 1.04 - 0.05 * i
        g.box(-hw, hw, y - 0.05, y, z + 0.02, z + fold - 0.35, 'alu', T='plate')
        if i == len(ext) - 1: g.rod((-hw, y - 0.03, z), (hw, y - 0.03, z), 0.05, 'rubber', 8, caps=True)
        if upper:
            o = g.shown(BRIDGE, 0.05, 1.5)
            for s in (-1, 1): o.rail([(s * (hw - 0.03), y, z + (0.95 if i else 0.05)), (s * (hw - 0.03), y, z + 1.9)], 1.04 - 0.03 * i)
    return n


def loader(k):
    n = k.obj(); rest, top = 0.80, 3.9
    for s in (-1, 1):
        x0, x1 = sorted((s * 1.46, s * 1.80))
        n.bevel(x0, x1, 0.22, 0.56, -7.3, 2.2, 'yellow', 0.04)
        side(n, s * 1.80, -3.4, 0.2, 0.28, 0.50, 't_keep')
        n.wheel(s * 1.24, -5.2, 0.27, 0.28, steered=True)                 # small ones: the platform comes down over them
        for z in (-0.65, 0.0, 0.65): n.wheel(s * 1.24, z, 0.27, 0.28)
        n.box(s * 1.62 - 0.12, s * 1.62 + 0.12, 0.04, 0.3, -6.9, -6.66, 'steel'); n.box(s * 1.62 - 0.12, s * 1.62 + 0.12, 0.04, 0.3, 1.75, 1.99, 'steel')
    n.box(-1.46, 1.46, 0.24, 0.40, -7.3, -6.9, 'yellow'); n.box(-1.46, 1.46, 0.24, 0.40, -4.3, -3.9, 'dark'); n.box(-1.46, 1.46, 0.24, 0.40, 1.8, 2.2, 'yellow', K='hazard')
    n.bevel(-1.80, -1.48, 0.56, 1.45, -3.6, -0.4, 'yellow', 0.04, L='louver')                      # engine and hydraulics beside the platform
    n.rod((-1.64, 1.4, -3.3), (-1.64, 1.95, -3.3), 0.05, 'steel', 8)
    n.scissor((-1.05, 1.05), -0.95, 0.42, 0.24, rest, top, 1, 5.5)
    n.scissor((-1.05, 1.05), -6.0, 0.42, 0.24, rest, top, 2, 3.4)
    m = lifted(n, rest, top)
    m.box(-1.42, 1.42, -0.22, 0, -4.10, 2.2, 'yellow', T='rollers', K='hazard')
    for s in (-1, 1): m.box(s * 1.38 - 0.04, s * 1.38 + 0.04, 0, 0.10, -4.0, 2.1, 'yellow')
    uld(m.placed(0, 0.02, 0.2, ry=90))
    b = m
    b.box(-1.35, 1.35, -0.22, 0.0, -8.12, -4.16, 'yellow', T='rollers')
    b.rod((-1.35, -0.07, -8.12), (1.35, -0.07, -8.12), 0.08, 'rubber', 8, caps=True)
    for s in (-1, 1): b.box(s * 1.31 - 0.04, s * 1.31 + 0.04, 0, 0.12, -7.6, -4.2, 'yellow')
    b.rail([(1.32, 0, -6.4), (1.32, 0, -4.3)], 1.05)
    # operator's stand
    o = b.placed(0, 0, 0.45)
    o.box(-1.95, -1.35, -0.16, -0.06, -6.70, -5.35, 'plate')
    for x, z in ((-1.91, -6.66), (-1.39, -6.66), (-1.91, -5.39), (-1.39, -5.39)): o.rod((x, -0.06, z), (x, 1.80, z), 0.025, 'dark', 5)
    o.bevel(-1.98, -1.32, 1.78, 1.86, -6.75, -5.30, 'yellow', 0.03)
    o.box(-1.91, -1.39, 0.80, 1.74, -6.68, -6.66, 'glass', 'FK'); side(o, -1.92, -6.62, -5.9, 0.80, 1.74, 'glass')
    o.box(-1.90, -1.40, -0.06, 0.78, -6.66, -6.62, 'yellow', 'FK'); o.box(-1.92, -1.89, -0.06, 0.78, -6.6, -5.45, 'yellow', 'LR')
    o.placed(-1.65, 0.80, -6.50, rx=25).box(-0.22, 0.22, 0, 0.06, -0.12, 0.18, 'dark', T='controls')
    o.box(-1.83, -1.47, -0.06, 0.42, -5.95, -5.60, 'seat'); o.box(-1.83, -1.47, 0.42, 0.95, -5.66, -5.60, 'seat')
    o.beacon(-1.65, 1.86, -5.6)
    lamps(n, -7.31, 2.2, 3.4, 0.40, 0.45, 0.8)
    return n


def uld(n):
    """LD3 container (AKE): base 1.56 x 1.53 m, 2.01 m wide with its slanted end, 1.63 m high; x = across, the overhang at + x."""
    x0, x1, xo, h, zh = -0.78, 0.78, 1.23, 1.63, 0.765
    shape = [(x0, 0.0), (x1, 0.0), (xo, 0.46), (xo, h), (x0, h)]
    for z, s in ((-zh, -1), (zh, 1)):
        w = xo - x0
        pts = [(x, y, z) for x, y in shape]
        n._add(pts, [(0, 0, s)] * 5, [n.kit.atlas.uv('uld' if s < 0 else 'uld_door', (x - x0) / w if s > 0 else (xo - x) / w, y / h) for x, y in shape], [(0, i, i + 1) for i in range(1, 4)])
    for i in range(5):
        (xa, ya), (xb, yb) = shape[i], shape[(i + 1) % 5]
        if i == 0: continue
        if i == 4: n.quad((xb, yb, -zh), (xb, yb, zh), (xa, ya, zh), (xa, ya, -zh), 'uld')
        else: n.quad((xa, ya, zh), (xa, ya, -zh), (xb, yb, -zh), (xb, yb, zh), 'uld' if i == 2 else 'alu')
    n.box(x0 - 0.01, x1 + 0.01, 0, 0.05, -zh - 0.01, zh + 0.01, 'alu', 'LRFK')


def belt_loader(k):
    n = k.obj(); rest, top = 1.30, 4.4
    n.bevel(-1.0, 1.0, 0.30, 0.78, -4.55, 1.8, 'yellow', 0.06, L='yellow')
    for s in (-1, 1):
        n.wheel(s * 0.88, -3.0, 0.33, 0.22, steered=True); n.wheel(s * 0.88, 0.0, 0.33, 0.22)
        for z in (-3.0, 0.0):
            q = [(s * 1.004, 0.33 + 0.42 * math.sin(math.radians(t)), z + 0.42 * math.cos(math.radians(t))) for t in range(0, 181, 15)]
            n.poly([(a, max(b, 0.30), c) for a, b, c in q], (s, 0, 0), 'black')
    # driver's place on the left
    n.box(-0.98, -0.56, 0.78, 1.10, -1.9, -1.45, 'seat'); n.box(-0.98, -0.56, 1.10, 1.62, -1.55, -1.45, 'seat')
    n.bevel(-0.98, -0.56, 0.78, 1.22, -3.1, -2.75, 'yellow', 0.04); n.placed(-0.77, 1.22, -2.92, rx=20).box(-0.19, 0.19, 0, 0.03, -0.12, 0.12, 'controls')
    n.rod((-0.77, 1.1, -2.75), (-0.77, 1.35, -2.50), 0.02, 'dark', 6)
    n.placed(-0.77, 1.36, -2.49, rx=-40, rz=90).lathe([(-0.015, 0.16, None), (-0.015, 0.19, None), (0.015, 0.19, None), (0.015, 0.16, None), (-0.015, 0.16, None)], None, 'black', 20)
    n.bevel(0.56, 0.98, 0.78, 1.15, -2.6, 0.6, 'yellow', 0.04, R='louver')
    for x, z in ((-0.97, -3.05), (-0.97, -1.48)): n.rod((x, 0.78, z), (x, 2.0 if z < -2 else 1.62, z), 0.02, 'dark', 5)
    # boom: turns about its rear end
    py, pz, L, keys = 0.95, 1.90, 8.74, [rest + (top - rest) * i / 8 for i in range(9)]
    rise = lambda l: math.degrees(math.asin((l - 0.12 - py) / L))
    b = n.turn((1, 0, 0), LIFT, [(l, rise(l)) for l in keys], at=(0, py, pz)).placed(0, py, pz)
    for s in (-1, 1):
        b.box(s * 0.47 - 0.03, s * 0.47 + 0.03, -0.12, 0.16, -L, 0.1, 'yellow')
        if s < 0: b.rail([(-0.50, 0.12, -L + 1.6), (-0.50, 0.12, -1.0)], 0.75, 0.018, 'yellow', 1.6, mid=False)
    b.box(-0.44, 0.44, -0.10, 0.12, -L + 0.06, 0.04, 'belt', 'TB')
    b.rod((-0.44, 0.01, -L + 0.06), (0.44, 0.01, -L + 0.06), 0.11, 'belt', 12); b.rod((-0.44, 0.01, 0.04), (0.44, 0.01, 0.04), 0.11, 'belt', 12)
    b.box(-0.52, 0.52, -0.10, 0.10, -L - 0.10, -L - 0.02, 'rubber')
    for z in (-2.0, -4.2, -6.4): b.box(-0.44, 0.44, -0.18, -0.12, z - 0.06, z + 0.06, 'dark')
    for x in (-0.30, 0.30):
        at = 4.6
        n.strut((x, 0.70, -0.9), lambda l: (py + at * math.sin(math.radians(rise(l))) - 0.12, pz - at * math.cos(math.radians(rise(l)))), keys, 1.45, 1.75, 0.055)
    n.box(-0.45, 0.45, 0.72, 0.92, 1.45, 1.78, 'dark')
    lamps(n, -4.56, 1.8, 1.9, 0.55, 0.55, 0.8)
    n.beacon(0.85, 1.15, 0.4)
    return n


def tractor(k):
    n = k.obj()
    n.prism([(-2.36, 0.30), (-2.40, 0.55), (-2.30, 0.92), (-1.25, 1.02), (-1.15, 0.62), (-1.15, 0.30)], -0.70, 0.70, 'white', edges={0: 'dark'})
    n.bevel(-0.72, 0.72, 0.28, 0.62, -1.2, 0.78, 'white', 0.04); n.bevel(-0.72, 0.72, 0.62, 0.98, -0.18, 0.78, 'white', 0.05, K='louver')
    n.box(-0.74, 0.74, 0.22, 0.34, -2.46, -2.34, 'dark'); n.box(-0.74, 0.74, 0.24, 0.40, 0.78, 0.82, 'hazard')
    n.quad((0.45, 0.50, -2.41), (-0.45, 0.50, -2.41), (-0.45, 0.80, -2.36), (0.45, 0.80, -2.36), 'grille')
    for s in (-1, 1):
        n.wheel(s * 0.62, -1.8, 0.33, 0.20, steered=True); n.wheel(s * 0.60, 0.0, 0.33, 0.24)
        for z in (-1.8, 0.0):
            q = [(s * (0.702 if z else 0.722), 0.33 + 0.41 * math.sin(math.radians(t)), z + 0.41 * math.cos(math.radians(t))) for t in range(0, 181, 15)]
            n.poly([(a, max(b, 0.30), c) for a, b, c in q], (s, 0, 0), 'black')
        n.box(min(s * 0.12, s * 0.60), max(s * 0.12, s * 0.60), 0.62, 0.88, -0.75, -0.25, 'seat'); n.box(min(s * 0.12, s * 0.60), max(s * 0.12, s * 0.60), 0.88, 1.36, -0.30, -0.20, 'seat')
        for a, b in (((s * 0.66, 0.98, -1.28), (s * 0.60, 1.86, -0.95)), ((s * 0.66, 0.98, 0.10), (s * 0.60, 1.86, 0.02))): n.rod(a, b, 0.025, 'dark', 5)
    n.bevel(-0.70, 0.70, 1.84, 1.90, -1.10, 0.20, 'white', 0.02)
    n.quad((0.62, 1.04, -1.27), (-0.62, 1.04, -1.27), (-0.57, 1.80, -0.99), (0.57, 1.80, -0.99), 'glass'); n.quad((-0.62, 1.04, -1.26), (0.62, 1.04, -1.26), (0.57, 1.80, -0.98), (-0.57, 1.80, -0.98), 'glass')
    n.box(-0.60, 0.60, 0.80, 1.00, -1.22, -1.08, 'dark', K='controls')
    n.rod((-0.36, 0.95, -1.08), (-0.36, 1.12, -0.92), 0.02, 'dark', 6)
    n.placed(-0.36, 1.13, -0.91, rx=-40, rz=90).lathe([(-0.015, 0.14, None), (-0.015, 0.17, None), (0.015, 0.17, None), (0.015, 0.14, None), (-0.015, 0.14, None)], None, 'black', 20)
    n.rod((0, 0.36, 0.78), (0, 0.36, 0.95), 0.05, 'steel', 8, caps=True)
    lamps(n, -2.42, 0.80, 1.5, 0.66, 0.80, 0.7)
    n.beacon(0, 1.90, -0.1)
    return n


def dolly(k):
    n = k.obj()
    for s in (-1, 1):
        n.box(s * 0.78 - 0.05, s * 0.78 + 0.05, 0.30, 0.44, -2.45, 0.42, 'yellow'); n.wheel(s * 0.62, -1.95, 0.20, 0.14); n.wheel(s * 0.62, 0.0, 0.20, 0.14)
    for z in (-2.40, -1.95, -1.0, 0.0, 0.37): n.box(-0.78, 0.78, 0.30, 0.42, z - 0.05, z + 0.05, 'yellow' if abs(z + 1) > 1.2 else 'dark')
    n.box(-0.80, 0.80, 0.43, 0.48, -2.45, 0.42, 'dark', T='rollers')
    for s in (-1, 1): n.box(s * 0.82 - 0.02, s * 0.82 + 0.02, 0.46, 0.60, -1.75, -0.25, 'yellow')
    n.rod((0, 0.30, -2.45), (0, 0.33, -3.42), 0.035, 'steel', 6); n.rod((-0.35, 0.30, -2.42), (0, 0.31, -2.95), 0.025, 'steel', 6); n.rod((0.35, 0.30, -2.42), (0, 0.31, -2.95), 0.025, 'steel', 6)
    n.rod((0, 0.25, 0.42), (0, 0.45, 0.42), 0.04, 'steel', 6)
    uld(n.placed(0, 0.49, -1.0))
    return n


def dispenser(k):
    n = k.obj(); rest, top = 2.2, 4.9
    truck(n, -5.2, 1.85, 2.35, 1.62, 2.35, 3.6, 0.42, 'white')
    n.box(-1.15, 1.15, 0.84, 0.94, -3.45, 1.8, 'plate')
    n.rod((0, 1.62, -3.30), (0, 1.62, -1.75), 0.60, 'white', 18, caps=True)                            # filter vessel
    for z in (-3.1, -1.95): n.rod((0, 1.62, z - 0.04), (0, 1.62, z + 0.04), 0.66, 'steel', 18, caps=True)
    n.rod((0.55, 1.0, -3.0), (0.55, 2.35, -3.0), 0.07, 'red', 8); n.rod((-0.55, 1.0, -2.2), (-0.55, 2.20, -2.2), 0.07, 'red', 8)
    for s in (-1, 1):
        n.bevel(min(s * 0.70, s * 1.16), max(s * 0.70, s * 1.16), 0.94, 1.45, -3.35, -1.75, 'red', 0.04); side(n, s * 1.16, -3.28, -1.82, 1.14, 1.32, 't_fuel')
        n.placed(s * 0.86, 1.62, 1.15).lathe([(-0.24, 0.62, None), (-0.20, 0.62, None), (-0.20, 0.44, None), (0.20, 0.44, 'cable'), (0.20, 0.62, None), (0.24, 0.62, None)], None, 'yellow', 20)
        n.placed(s * 0.86, 1.62, 1.15).lathe([(-0.18, 0.56, None), (0.18, 0.56, None)], None, 'cable', 20)
        for e in (-1, 1): n.placed(s * 0.86, 1.62, 1.15).face_disc(e * 0.245, 0.62, e, 'yellow')
        n.box(s * 0.86 - 0.3, s * 0.86 + 0.3, 0.94, 1.05, 0.7, 1.6, 'dark')
        side(n, s * 1.15, -3.0, -0.60, 0.67, 0.83, 't_jet')
    n.scissor((-0.42, 0.42), -0.30, 0.98, 0.12, rest, top, 2, 2.15, 'yellow')
    p = lifted(n, rest, top)
    p.box(-1.0, 1.0, -0.12, 0, -1.45, 0.85, 'yellow', T='plate')
    p.rail([(-0.97, 0, -1.42), (-0.97, 0, 0.82), (0.97, 0, 0.82), (0.97, 0, -1.42), (-0.97, 0, -1.42)], 1.05, infill=None)
    p.placed(0, 1.0, -1.28, rx=25).box(-0.35, 0.35, 0, 0.08, -0.12, 0.16, 'dark', T='controls')
    p.rod((0, 0, -1.3), (0, 1.0, -1.28), 0.04, 'dark', 6)
    for s in (-1, 1):                                                                                  # the hoses to the wing: 1 = right, -1 = left
        on = p.shown(BRIDGE, 0.5, 1.5) if s > 0 else p.shown(BRIDGE, -1.5, -0.5)
        for d in (-0.14, 0.14):
            on.hose([(s * 0.55 + d, 0.05, 0.60), (s * 0.60 + d, 0.75, 0.55), (s * 0.80 + d, 1.35, 0.30), (s * 0.98 + d, 1.72, 0.02)], 0.055, 'cable')
            on.rod((s * 0.98 + d, 1.60, 0.02), (s * 0.98 + d, 1.80, 0.0), 0.085, 'red', 10, caps=True)
    g = [n.shown(BRIDGE, 0.5, 1.5), n.shown(BRIDGE, -1.5, -0.5)]
    for on, s in zip(g, (-1, 1)):                                                                      # to the hydrant pit
        on.hose([(s * 0.9, 1.0, -1.6), (s * 1.35, 0.6, -1.5), (s * 1.75, 0.07, -1.1), (s * 2.3, 0.06, 0.2), (s * 2.6, 0.06, 1.5), (s * 2.6, 0.22, 2.0)], 0.06, 'cable')
        on.rod((s * 2.6, 0.0, 2.0), (s * 2.6, 0.30, 2.0), 0.16, 'red', 12, caps=True); on.rod((s * 2.6, 0.005, 2.0), (s * 2.6, 0.02, 2.0), 0.34, 'steel', 16, caps=True)
        for z in (1.6, 2.4): on.rod((s * 2.6, 0.0, z), (s * 2.6, 0.6, z), 0.02, 'yellow', 5)
        on.rod((s * 2.6, 0.55, 1.6), (s * 2.6, 0.55, 2.4), 0.02, 'red', 5)
    return n


def body(n, w, y0, y1, z0, z1, text, colour='white', louver='louver', stacks=()):
    """Machine housing: louvres, doors, name, exhausts."""
    hw = w / 2
    n.bevel(-hw, hw, y0, y1, z0, z1, colour, 0.06, K='louver')
    for s in (-1, 1):
        L = z1 - z0
        side(n, s * hw, z0 + 0.14, z0 + L * 0.46, y0 + 0.25, y1 - 0.42, louver); side(n, s * hw, z0 + L * 0.54, z1 - 0.14, y0 + 0.25, y1 - 0.42, louver)
        side(n, s * hw, z0 + L / 2 - 1.2, z0 + L / 2 + 1.2, y1 - 0.34, y1 - 0.10, text)
        side(n, s * hw, z0 + 0.07, z1 - 0.07, y0 + 0.04, y0 + 0.18, 'redwhite')
    for x, z in stacks:
        n.rod((x, y1 - 0.02, z), (x, y1 + 0.28, z), 0.09, 'steel', 10, caps=True); n.rod((x, y1 + 0.02, z), (x, y1 + 0.04, z), 0.14, 'dark', 10, caps=True)


def gpu(k):
    n = k.obj()
    truck(n, -4.1, 1.2, 2.05, 1.40, 2.20, 3.0, 0.40, 'white', 0.24, tank=False)
    n.box(-0.95, 0.95, 0.82, 0.90, -2.65, 1.15, 'dark')
    body(n, 2.0, 0.90, 2.05, -2.55, 1.12, 't_gpu', stacks=((0.6, 0.6),))
    n.box(-0.35, 0.35, 1.15, 1.6, -2.57, -2.55, 'dark', 'F', F='controls')
    for s in (-1, 1): n.placed(s * 1.0, 1.15, -2.0).lathe([(-0.02 if s > 0 else -0.10, 0.22, None), (0.10 if s > 0 else 0.02, 0.22, None)], None, 'cable', 20)
    # the cable to the receptacles behind the nose gear, aft of the tug's arms: 1 = the near unit, -1 = the far one (a380x_ground_model.h: gs_hook)
    for s, way in ((1, ((2.75, 0.04, -4.1), (3.55, 0.05, -4.62), (3.95, 1.15, -4.50), (4.06, 2.72, -4.09))),
                   (-1, ((1.50, 0.04, -4.1), (2.90, 0.04, -4.95), (6.30, 0.05, -4.98), (6.83, 1.15, -4.84), (6.96, 2.72, -4.43)))):
        on = n.shown(BRIDGE, 0.5, 1.5) if s > 0 else n.shown(BRIDGE, -1.5, -0.5)
        x, y, z = way[-1]
        for d in (0, 0.11):
            out = 1.75 if s > 0 else 1.45                  # the far one's lies between the two units
            on.hose([(1.0, 1.1, -2.0 + d), (out - 0.3, 0.5, -2.05 + d), (out, 0.04, -2.4 + d)] + [(q[0], q[1], q[2] + d) for q in way], 0.032, 'cable', 7, 6)
        on.box(x - 0.09, x + 0.09, y - 0.17, y + 0.08, z - 0.07, z + 0.17, 'yellow')
    return n


def asu(k):
    n = k.obj()
    truck(n, -4.9, 1.7, 2.35, 1.60, 2.40, 3.6, 0.45, 'white')
    n.box(-1.1, 1.1, 0.84, 0.92, -3.2, 1.65, 'dark')
    body(n, 2.3, 0.92, 2.45, -3.12, 1.62, 't_asu', 'yellow', stacks=((-0.7, 0.9), (0.7, 0.9), (0.0, -0.4)))
    on = n.shown(BRIDGE, 0.5, 1.5)
    for d in (0, 0.30):
        on.hose([(1.15, 1.0, -2.2 + d), (1.7, 0.45, -2.4 + d), (2.4, 0.11, -3.2 + d), (3.6, 0.10, -5.6 + d), (6.2, 0.10, -6.9 + d), (8.6, 0.12, -7.2 + d), (9.05, 0.95, -7.2 + d), (9.1, 2.42, -7.2 + d)], 0.095, 'duct', 9, 6)
        on.rod((9.1, 2.30, -7.2 + d), (9.1, 2.54, -7.2 + d), 0.13, 'steel', 10, caps=True)
    # beside jet bridges it stands at the right: along under the fuselage to the same two couplings
    on = n.shown(BRIDGE, -1.5, -0.5)
    for d in (0, 0.30):
        on.hose([(-1.15, 1.0, 0.55 + d), (-1.7, 0.45, 0.62 + d), (-2.5, 0.11, 0.70 + d), (-6.3, 0.10, 0.85 + d), (-9.2 + d, 0.10, 1.35 + d), (-10.45 + d, 0.10, 3.0), (-10.9 + d, 0.10, 6.6), (-11.3 + d, 0.10, 10.2),
                 (-12.05 + d, 0.11, 12.3), (-12.5 + d, 0.80, 13.25), (-12.5 + d, 2.42, 13.4)], 0.095, 'duct', 8, 4)
        on.rod((-12.5 + d, 2.30, 13.4), (-12.5 + d, 2.54, 13.4), 0.13, 'steel', 10, caps=True)
    return n


def acu(k):
    n = k.obj()
    truck(n, -5.1, 1.9, 2.35, 1.60, 2.36, 3.8, 0.45, 'white')
    n.box(-1.1, 1.1, 0.84, 0.92, -3.4, 1.85, 'dark')
    body(n, 2.3, 0.92, 2.30, -3.32, 1.82, 't_acu', 'blue', stacks=((0.75, 1.3),))
    for z in (-2.2, -0.9, 0.4): n.rod((0, 2.28, z), (0, 2.36, z), 0.50, 'dark', 18, caps=True); n.rod((0, 2.36, z), (0, 2.37, z), 0.42, 'grille', 18, caps=True)
    on = n.shown(BRIDGE, 0.5, 1.5)
    for d in (0.0, 0.62):
        on.hose([(1.15, 1.2, -2.3 + d), (1.55, 0.75, -2.6 + d * 0.8), (1.95 + d * 0.2, 0.26, -3.6 + d), (2.0 + d * 0.3, 0.24, -5.6), (1.9 + d, 0.26, -7.2), (1.8 + d, 0.75, -7.9), (1.8 + d, 2.3, -8.0)], 0.20, 'duct', 12, 6)
        on.rod((1.8 + d, 2.12, -8.0), (1.8 + d, 2.36, -8.0), 0.225, 'steel', 14, caps=True)
    # beside jet bridges it stands along the fuselage: to the same two couplings before it
    on = n.shown(BRIDGE, -1.5, -0.5)
    on.hose([(-1.15, 1.2, -1.68), (-1.6, 0.75, -1.95), (-2.15, 0.26, -2.95), (-2.4, 0.24, -5.5), (-2.42, 0.25, -8.3), (-2.4, 0.80, -9.3), (-2.4, 2.30, -9.5)], 0.20, 'duct', 12, 6)
    on.hose([(-1.15, 1.2, -2.3), (-1.42, 0.75, -2.7), (-1.72, 0.26, -3.7), (-1.88, 0.24, -5.9), (-1.88, 0.25, -8.9), (-2.12, 0.62, -9.85), (-2.4, 2.30, -10.12)], 0.20, 'duct', 12, 6)
    for z in (-9.5, -10.12): on.rod((-2.4, 2.12, z), (-2.4, 2.40, z), 0.225, 'steel', 14, caps=True)
    return n


def water(k):
    n = k.obj()
    truck(n, -4.7, 1.6, 2.2, 1.55, 2.30, 3.4, 0.40, 'white', 0.26)
    n.box(-1.0, 1.0, 0.84, 0.92, -3.05, 1.55, 'dark')
    n.bevel(-1.02, 1.02, 0.92, 2.18, -2.95, 0.55, 'white', 0.22)
    for s in (-1, 1): side(n, s * 1.02, -2.4, 0.0, 1.40, 1.64, 't_water')
    for z in (-2.2, -0.4): n.box(-1.035, 1.035, 0.92, 2.0, z - 0.03, z + 0.03, 'steel', 'LRFK')
    n.rod((0, 2.18, -1.3), (0, 2.28, -1.3), 0.24, 'steel', 14, caps=True)
    n.bevel(-1.0, 1.0, 0.92, 1.75, 0.65, 1.55, 'white', 0.05, K='controls', L='louver')
    n.placed(-0.98, 1.35, 1.1).lathe([(-0.10, 0.34, None), (0.0, 0.34, None)], None, 'duct_blue', 20); n.placed(-0.98, 1.35, 1.1).face_disc(-0.10, 0.34, -1, 'rim_rear')      # reel
    on = n.shown(BRIDGE, 0.5, 1.5)
    on.hose([(-1.04, 1.02, 1.1), (-1.5, 0.35, 0.8), (-1.75, 0.04, -0.4), (-1.8, 0.04, -3.4), (-1.65, 0.04, -6.4), (-1.5, 0.5, -8.0), (-1.51, 2.88, -8.2)], 0.035, 'duct_blue', 8, 6)
    on.rod((-1.51, 2.76, -8.2), (-1.51, 2.95, -8.2), 0.07, 'steel', 8, caps=True)
    return n


def lavatory(k):
    """Half cab at the left, the lifting basket beside it at the right front."""
    n = k.obj(); rest, top = 1.0, 3.0
    hw, zf, zr, wb, r = 1.10, -4.7, 1.8, 3.4, 0.40
    cab(n, -hw + 0.02, -0.06, zf, 1.6, 2.28, 'white', wheel_z=-wb, r=r)
    n.bevel(-hw, hw, 0.34, 0.66, zf - 0.02, zf + 0.22, 'dark', 0.05)
    for s in (-1, 1):
        n.box(s * 0.44 - 0.06, s * 0.44 + 0.06, 0.58, 0.86, zf + 0.2, zr, 'dark', 'LRBTK')
        n.wheel(s * (hw - 0.14), -wb, r, 0.26, steered=True); n.wheel(s * (hw - 0.14), 0.0, r, 0.26, dual=True)
        n.guard(min(s * hw, s * (hw - 0.6)), max(s * hw, s * (hw - 0.6)), 0.0, r, r * 1.22, 'black', -80, 80, 7)
    n.guard(0.2, hw, -wb, r, r * 1.2, 'black', -80, 80, 7)
    n.rod((-0.8, r, 0), (0.8, r, 0), 0.10, 'dark', 8); n.rod((-0.8, r, -wb), (0.8, r, -wb), 0.07, 'dark', 8)
    n.box(-hw, hw, 0.40, 0.52, zr - 0.10, zr, 'redwhite'); n.box(-hw + 0.05, hw - 0.05, 0.62, 0.82, zr - 0.06, zr, 'dark')
    lamps(n, zf - 0.02, zr, 2.2, 0.52, 0.72, 0.85); n.beacon(-0.58, 2.28, zf + 1.0)
    n.box(-1.0, 1.0, 0.84, 0.92, -3.05, zr - 0.05, 'dark')
    n.bevel(-1.05, 1.05, 0.92, 2.30, -2.75, 1.70, 'white', 0.16, K='shutter')
    for s in (-1, 1): side(n, s * 1.05, -1.9, 0.9, 1.50, 1.78, 't_lav'); side(n, s * 1.05, -2.55, 1.5, 1.04, 1.20, 'yellow')
    for z in (-1.5, 0.6): n.rod((0, 2.28, z), (0, 2.38, z), 0.26, 'steel', 14, caps=True)
    # mast and basket
    for x in (0.30, 0.86): n.box(x - 0.05, x + 0.05, 0.60, 2.95, -2.98, -2.86, 'yellow')
    b = lifted(n, rest, top)
    b.box(0.10, 1.06, -0.08, 0, -4.66, -3.06, 'yellow', T='plate')
    b.box(0.22, 0.94, -0.20, 1.15, -3.06, -2.99, 'yellow', 'LRFK')
    b.rail([(0.12, 0, -3.1), (0.12, 0, -4.64), (1.04, 0, -4.64), (1.04, 0, -3.1)], 1.05)
    on = b.shown(BRIDGE, 0.5, 1.5)
    on.hose([(0.58, 0.15, -3.2), (0.56, 0.75, -3.9), (0.25, 1.15, -4.75), (-0.10, 1.35, -5.35), (-0.25, 1.62, -5.57)], 0.065, 'cable', 9, 6)
    on.rod((-0.25, 1.50, -5.57), (-0.25, 1.70, -5.57), 0.11, 'steel', 10, caps=True)
    return n


def tug(k):
    """Towbarless tractor. Origin: the cradle = the nose gear's axle."""
    n = k.obj(); r = 0.60
    n.prism([(-8.36, 0.30), (-8.40, 0.95), (-8.25, 1.22), (-1.35, 1.62), (-1.20, 1.50), (-1.20, 0.30)], -1.48, 1.48, 'white', edges={5: 'dark'})
    for s in (-1, 1):
        x0, x1 = sorted((s * 1.48, s * 2.08))
        n.prism([(-5.95, 0.32), (-6.0, 0.9), (-5.9, 1.30), (-3.1, 1.48), (-3.0, 0.9), (-3.05, 0.32)], x0, x1, 'white')                  # side tanks between the wheels
        side(n, s * 2.08, -5.8, -3.2, 0.95, 1.19, 't_tug'); side(n, s * 2.08, -5.85, -3.15, 0.42, 0.58, 'redwhite')
        for z in (-7.0, -2.0): n.wheel(s * 1.76, z, r, 0.56, steered=z < -5)
        for z0, z1 in ((-7.72, -6.28), (-2.72, -1.28)):
            zc = (z0 + z1) / 2
            n.guard(x0, x1, zc, r, r * 1.18, 'white', -90, 90, 9)
            n.poly([(x0 if s > 0 else x1, max(0.32, r + r * 1.16 * math.sin(math.radians(t))), zc + r * 1.16 * math.cos(math.radians(t))) for t in range(0, 181, 15)], (s, 0, 0), 'black')
        n.bevel(x0, x1, 0.30, 0.95, -8.38, -7.78, 'white', 0.05)
        # arms beside the nose wheels
        a0, a1 = sorted((s * 0.98, s * 1.42))
        n.bevel(a0, a1, 0.12, 0.92, -1.25, 0.95, 'yellow', 0.05); side(n, s * 1.42, -1.0, 0.8, 0.40, 0.62, 'hazard')
        gate = n.turn((0, 1, 0), BRIDGE, [(0, s * 88), (1, 0)], at=(s * 1.10, 0.4, 0.80))
        gate.box(min(s * 0.08, s * 1.10), max(s * 0.08, s * 1.10), 0.22, 0.52, 0.74, 0.88, 'yellow')
    n.box(-0.95, 0.95, 0.08, 0.16, -1.2, -0.45, 'steel', T='plate'); n.box(-0.95, 0.95, 0.16, 0.9, -1.22, -1.12, 'rubber')
    # low cab at the far end: in front of the aircraft's nose
    cab(n, -1.42, 1.42, -8.20, 1.75, 2.30, 'white', floor=1.15, y_win=1.48, seams=False)
    n.quad((0.05, 1.45, -8.196), (-0.05, 1.45, -8.196), (-0.05, 2.16, -7.91), (0.05, 2.16, -7.91), 'white')
    n.box(-1.1, 1.1, 1.33, 1.50, -5.6, -4.1, 'dark', T='grille')
    n.bevel(-2.10, 2.10, 0.28, 0.62, -8.50, -8.30, 'dark', 0.06)
    n.quad((0.9, 0.70, -8.41), (-0.9, 0.70, -8.41), (-0.9, 1.05, -8.36), (0.9, 1.05, -8.36), 'grille')
    lamps(n, -8.51, -1.19, 3.2, 0.46, 1.30, 1.0)
    n.beacon(-0.9, 2.30, -7.2); n.beacon(0.9, 2.30, -7.2)
    return n


def chock(n, x, z, out, w=0.42, h=0.20, length=0.30):
    """A wheel chock whose steep face looks at the wheel: out = +1 it lies behind the wheel (+z), -1 in front."""
    n.prism([(z, 0.0), (z + out * length, 0.0), (z + out * length * 0.45, h), (z + out * 0.03, h * 0.96)], x - w / 2, x + w / 2, 'yellow', caps='hazard')


def chocks(k, axles, r, xs, rope):
    """Chocks before the first and behind the last wheels of a gear, joined by a rope. Origin: middle of the gear's tyres."""
    n = k.obj(); h = 0.20
    d = math.sqrt(r * r - (r - h) ** 2) * 0.97
    for x in xs:
        chock(n, x, axles[0] - d, -1); chock(n, x, axles[-1] + d, 1)
        n.hose([(x + rope, 0.10, axles[0] - d - 0.12), (x + rope * 1.5, 0.015, axles[0] - d + 0.35), (x + rope * 1.6, 0.015, (axles[0] + axles[-1]) / 2), (x + rope * 1.5, 0.015, axles[-1] + d - 0.35), (x + rope, 0.10, axles[-1] + d + 0.12)], 0.012, 'duct', 5, 4)
    return n


def cone(k):
    n = k.obj()
    n.bevel(-0.24, 0.24, 0.0, 0.05, -0.24, 0.24, 'black', 0.02)
    m = n.placed(0, 0, 0, rz=90)                         # the lathe's x axis points up
    m.lathe([(0.05, 0.165, 'orange'), (0.30, 0.125, 'white'), (0.42, 0.105, 'orange'), (0.52, 0.089, 'white'), (0.62, 0.073, 'orange'), (0.78, 0.045, 'orange'), (0.80, 0.0, None)], None, 'orange', 20)
    return n


def build(kit):
    return {
        'stairs': (stairs(kit), 'Passenger stairs'), 'catering': (catering(kit), 'Catering truck'), 'catering_upper': (catering(kit, True), 'Catering truck for the upper deck'),
        'loader': (loader(kit), 'Container loader'), 'belt_loader': (belt_loader(kit), 'Belt loader'), 'tractor': (tractor(kit), 'Baggage tractor'), 'dolly': (dolly(kit), 'Container dolly'),
        'dispenser': (dispenser(kit), 'Hydrant dispenser'), 'gpu': (gpu(kit), 'Ground power unit'), 'asu': (asu(kit), 'Air start unit'), 'acu': (acu(kit), 'Air conditioning unit'),
        'water': (water(kit), 'Water truck'), 'lavatory': (lavatory(kit), 'Lavatory truck'), 'tug': (tug(kit), 'Towbarless tractor'),
        'chocks_nose': (chocks(kit, (0.0,), 0.68, (-0.50, 0.50), 0.28), 'Nose gear chocks'),
        'chocks_wing': (chocks(kit, (-0.865, 0.865), 0.718, (-0.70, 0.70), 0.30), 'Wing gear chocks'),
        'chocks_body': (chocks(kit, (-1.655, 1.655), 0.718, (-0.72, 0.72), 0.30), 'Body gear chocks'),
        'cone': (cone(kit), 'Cone')}


def main(out, font=FONT):
    os.makedirs(out, exist_ok=True)
    atlas = make_atlas(font)
    total = 0
    for name, (node, title) in build(Kit(atlas)).items():
        v, t = write(node, os.path.join(out, f'a380x_gse_{name}.obj'), 'a380x_gse', 'A380X ground equipment: ' + title, 300 if name in ('cone', 'chocks_nose', 'chocks_wing', 'chocks_body') else 900)
        total += t
        print(f'{name:15s} {v:6d} vertices {t:6d} triangles')
    atlas.save(os.path.join(out, 'a380x_gse'))
    print(f'{total} triangles, atlas rows used {atlas.y + atlas.row} of {atlas.size}')


if __name__ == '__main__':
    main(*sys.argv[1:3])
