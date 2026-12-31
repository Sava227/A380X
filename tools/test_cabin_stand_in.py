#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""cabin_stand_in.py with a small made-up aircraft: a round fuselage with windows and one door, a red left and a blue right cabin wall, a green
strip as the frame of the cockpit door."""
import contextlib
import io
import math
import re
import tempfile
import unittest
from pathlib import Path

try:
    import numpy as np
    from PIL import Image
    import cabin_stand_in as c
except ImportError:                 # the build tools need them, a check of the finished aircraft does not
    np = None

RADIUS = 3.5


def obj(parts, texture='none.png'):
    """parts: (lines before, quads as four corners, texture place, lines after)"""
    points, index, body = [], [], []
    for before, quads, place, after in parts:
        first = len(index)
        for quad in quads:
            n = len(points)
            points += [f'VT {x:.4f} {y:.4f} {z:.4f} 0 1 0 {place[0]} {place[1]}' for x, y, z in quad]
            index += [n, n + 1, n + 2, n, n + 2, n + 3]
        body += [*before, f'TRIS {first} {len(index) - first}', *after]
    return '\n'.join(['I', '800', 'OBJ', '', f'TEXTURE {texture}', f'POINT_COUNTS {len(points)} 0 0 {len(index)}', *points,
                      *(f'IDX {i}' for i in index), *body, ''])


def wall(x, low, high, aft, front):
    return [(x, low, aft), (x, low, front), (x, high, front), (x, high, aft)]


def fuselage(radius=lambda z: RADIUS):
    """Quads of 1 m around a circle, seen from outside; without windows (half a metre above the middle on both sides) and the door"""
    quads, at = [], [2 * math.pi * k / 64 for k in range(65)]
    for z in range(-22, 31):
        for a, b in zip(at, at[1:]):
            y = 3.35 + RADIUS * math.sin((a + b) / 2)
            if (3.6 < y < 4.2 and z % 2) or (z == 20 and 1.5 < y < 3.3 and math.cos(a) > 0):
                continue
            quads.append([(radius(h) * math.cos(k), 3.35 + radius(h) * math.sin(k), h) for k, h in ((a, z), (b, z), (b, z + 1), (a, z + 1))])
    return quads


@unittest.skipIf(np is None, 'needs numpy and Pillow')
class StandIn(unittest.TestCase):
    frame = [(0.84, 2, 30.7), (0.84, 3.9, 30.7), (0.9, 3.9, 30.7), (0.9, 2, 30.7)]
    lamp = 3.427                    # 6 cm inside the skin

    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        cls.root = root = Path(cls.folder.name)
        for name in ('objects/exterior/fuselage', 'objects/interior/cabin', 'objects/interior/cabin-seats', 'textures'):
            (root / name).mkdir(parents=True)
        Image.fromarray(np.array([[[200, 20, 20], [20, 20, 200], [20, 200, 20], [20, 200, 20]]], np.uint8).repeat(4, 0)).save(root / 'textures/colours.png')
        door = (['ANIM_begin', 'ANIM_rotate 0 1 0 0 -90 0 1 sim/flightmodel2/misc/door_open_ratio[3]'], [wall(3.45, 1.6, 3.4, 20, 21)], (0, 0), ['ANIM_end'])
        shade = (['ANIM_begin', 'ANIM_hide 0 0.5 a380x/xp12/cabin/shade_ratio[0]'], [wall(2.9, 1, 6, -21, 30)], (0.6, 0.5), ['ANIM_end'])
        (root / 'objects/exterior/fuselage/a380x_fuse1.obj').write_text(obj([([], fuselage(), (0, 0), [])]))
        (root / 'objects/exterior/fuselage/a380x_fuse2.obj').write_text(obj([door]))
        (root / 'objects/exterior/fuselage/a380x_fuse3.obj').write_text(obj([([], [wall(3.5, 3, 3.01, 0, 0.01)], (0, 0), [])]))
        lamp = [wall(cls.lamp, 3, 3.1, 10.1, 10.3), wall(-cls.lamp, 3, 3.1, 10.1, 10.3)[::-1]]
        (root / 'objects/exterior/fuselage/a380x_accessories.obj').write_text(obj([([], lamp, (0, 0), [])]))
        (root / 'objects/exterior/fuselage/a380x_pax_windows.obj').write_text(obj([([], [wall(3.49, 3.7, 4.1, 5, 5.5)], (0, 0), [])]))
        (root / 'objects/interior/cabin/walls.obj').write_text(obj([(['ATTR_no_cull'], [wall(2.5, 1, 6, -21, 30)], (0.1, 0.5), []),
                                                                   ([], [wall(-2.5, 1, 6, -21, 30)], (0.35, 0.5), []),
                                                                   ([], [cls.frame], (0.6, 0.5), [])], '../../../textures/colours.png'))
        (root / 'objects/interior/cabin-seats/shades.obj').write_text(obj([shade], '../../../textures/colours.png'))
        with contextlib.redirect_stdout(io.StringIO()) as said:
            c.make(str(root), str(root))
        cls.said = said.getvalue()
        cls.open = (root / 'objects' / c.FOLDER / (c.NAME + '.obj')).read_text()
        cls.closed = (root / 'objects' / c.FOLDER / (c.NAME + '_closed.obj')).read_text()
        cls.picture = np.asarray(Image.open(root / c.PICTURE))

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def colour(self, z, degrees):
        """What is painted at this height above the middle, on the left (0) to the right (180) side"""
        return tuple(self.picture[255 - int(degrees / 360 * 256), int((z - c.AFT) / (c.FRONT - c.AFT) * c.TUBE)])

    def test_the_picture_shows_the_cabin_of_its_side(self):
        self.assertEqual(self.picture.shape, (256, 1024, 3))
        for z in (-15, 0.5, 10, 25):
            for left, right in ((3, 177), (20, 160), (355, 185)):
                self.assertGreater(self.colour(z, left)[0], 150)
                self.assertLess(max(self.colour(z, left)[1:]), 40)
                self.assertGreater(self.colour(z, right)[2], 150)
                self.assertLess(max(self.colour(z, right)[:2]), 40)
        self.assertFalse((self.picture[:, :c.TUBE, 1] > 40).any(), 'a shade that is up is not in the picture')
        self.assertTrue((self.picture[:, c.TUBE:-8] == self.picture[:, c.TUBE - 1:c.TUBE]).all(), 'the plain colours keep away from it')

    def test_doorways_and_the_bottom_are_dark(self):
        self.assertIn('1 doorways', self.said)
        self.assertEqual(self.colour(20.5, 350), c.DARK)
        self.assertNotEqual(self.colour(20.5, 190), c.DARK)
        self.assertNotEqual(self.colour(19.5, 350), c.DARK)
        for z in (-20, 0, 29):
            self.assertEqual(self.colour(z, 270), c.DARK)
        self.assertTrue((self.picture[128:, -8:] == c.DARK).all())
        self.assertEqual((c.DARK_AT[0] * 1024, c.DARK_AT[1] < 0.5), (1020, True))

    def shapes(self, text, ratio):
        """The triangles that X-Plane draws at this value of a380x/xp12/hide/stand_in"""
        points = np.array([line.split()[1:4] for line in text.split('\n') if line.startswith('VT')], float)
        index = np.array([i for line in text.split('\n') if line.startswith('IDX') for i in line.split()[1:]], int)
        drawn, hidden = [], False
        for line in text.split('\n'):
            word = line.split() or ['']
            if word[0] == 'ANIM_hide':
                self.assertEqual(word[3], 'a380x/xp12/hide/stand_in')
                hidden = float(word[1]) <= ratio <= float(word[2])
            elif word[0] == 'ANIM_end':
                hidden = False
            elif word[0] == 'TRIS' and not hidden:
                drawn.append(points[index[int(word[1]):int(word[1]) + int(word[2])]].reshape(-1, 3, 3))
        return np.concatenate(drawn)

    def test_it_comes_ring_by_ring(self):
        covers, whole = self.shapes(self.open, 0), self.shapes(self.open, 1)
        self.assertEqual(len(covers), 2 * len(c.COVERS), 'at 0, also without the plugin, only the gaps of the back wall are closed')
        self.assertTrue((covers[:, :, 2] > 30.6).all())
        self.assertEqual(self.open.count('\tTRIS') + 1, self.open.count('TRIS '), 'the rest is hidden')
        self.assertEqual(self.closed.count('TRIS '), 1)
        n = [len(self.shapes(self.open, k / 100)) for k in range(101)]
        self.assertEqual(n, sorted(n))
        steps = np.diff(n)
        self.assertLessEqual(steps.max(), 2 * c.RINGS_AT_ONCE * (c.AROUND + len(c.UNDER + c.OVER) + 2) + c.AROUND, 'never more than two groups at once')
        self.assertGreater((steps > 0).sum(), 28)
        self.assertEqual(n[100], len(whole))
        self.assertEqual(len(self.shapes(self.open, 0.9985)), n[100] - 12, 'the room behind the cockpit door comes last, with its frame')

    def test_the_tube_is_whole_and_inside_of_the_skin(self):
        for text in (self.open, self.closed):
            p = self.shapes(text, 1).reshape(-1, 3)
            tube = p[p[:, 2] < 29.7]
            r = np.hypot(tube[:, 0], tube[:, 1] - c.AXIS)
            self.assertLess(r.max(), RADIUS - 0.004)
            near = np.degrees(np.arctan2(abs(tube[:, 1] - c.AXIS), abs(tube[:, 0])))[(r > RADIUS - 0.03) & (tube[:, 1] > c.FLOOR + 0.01)]
            self.assertLess(abs(near[:, None] - (11.25, 22.5, 33.75)).min(1).max(), 0.05, 'only the ledges come closer')
            self.assertAlmostEqual(tube[:, 2].min(), c.AFT, places=3)
            self.assertGreaterEqual(tube[:, 1].min(), c.FLOOR - 1e-6)
            edge = np.abs(tube[(np.abs(tube[:, 1] - c.FLOOR) < 1e-4) & (r < RADIUS - 0.03), 0]).max()
            self.assertAlmostEqual(edge, math.sqrt((RADIUS - c.INSET) ** 2 - (c.AXIS - c.FLOOR) ** 2), delta=0.01, msg='at the floor it is as wide as the skin')
            side = tube[(tube[:, 1] > c.FLOOR + 0.01)]
            r = np.hypot(side[:, 0], side[:, 1] - c.AXIS)
            self.assertGreater(r[r > 0].min(), RADIUS - 0.08, 'the door lies 5 cm deeper than the skin')

    def test_seen_from_outside_and_the_second_file_from_inside_as_well(self):
        for text, inside in ((self.open, False), (self.closed, True)):
            t = self.shapes(text, 1)
            t = t[(t[:, :, 2].max(1) < 29.7) & (np.ptp(t[:, :, 2], 1) > 0)]
            t = t[~self.ledges(t)]
            m = t.mean(1) - (0, c.AXIS, 0)
            out = (np.cross(t[:, 2] - t[:, 0], t[:, 1] - t[:, 0])[:, :2] * m[:, :2]).sum(1) > 0
            self.assertEqual((out.sum(), (~out).sum()), (len(t) // (2 if inside else 1), len(t) // 2 if inside else 0))
        self.assertNotIn('ANIM', self.closed)

    def ledges(self, t):
        return (np.hypot(t[:, :, 0], t[:, :, 1] - c.AXIS) > RADIUS - 0.03).any(1) & (t[:, :, 2].max(1) < 29.7)

    def test_one_does_not_look_past_it_from_above_or_below(self):
        for text in (self.open, self.closed):
            t = self.shapes(text, 1)
            t = t[self.ledges(t) & (t[:, :, 1].max(1) > c.FLOOR + 0.01)]
            r, turned = np.hypot(t[:, :, 0], t[:, :, 1] - c.AXIS), np.degrees(np.arctan2(t[:, :, 1] - c.AXIS, t[:, :, 0])).mean(1)
            self.assertLess(r.min(), RADIUS - c.INSET + 0.001, 'they begin at the tube')
            self.assertGreater(np.median(r.max(1)), RADIUS - 0.008, 'and end at the skin,')
            self.assertGreater(r.max(1).min(), RADIUS - 0.056, 'at the door 5 cm deeper')
            up = np.cross(t[:, 2] - t[:, 0], t[:, 1] - t[:, 0])[:, 1]
            for at, seen_from in ((22.5, 1), (-22.5, 1), (33.75, -1), (-11.25, -1)):         # under and over the windows of the upper and the main deck
                for one in (abs(turned - at) < 0.1, abs(abs(turned) - 180 + abs(at)) < 0.1):
                    one = one & ((turned > 0) == (at > 0))
                    self.assertEqual(one.sum(), 2 * round((c.FRONT - c.AFT) / c.STEP))
                    self.assertTrue((up[one] * seen_from > 0).all())
                    wide = abs(up[one]).sum() / 2 / (c.FRONT - c.AFT) - (c.INSET - c.GAP) * math.cos(math.radians(at))
                    self.assertGreater(wide, -0.0002, 'no gaps')
                    self.assertLess(wide, 0.002, 'wider only at the lamp and at the door')
        points = np.array([line.split()[1:] for line in self.open.split('\n') if line.startswith('VT')], float)
        whole = round((c.FRONT - c.AFT) / c.STEP) + 1
        rim = points[whole * (c.AROUND + 1):][:10 * whole].reshape(whole, 10, 8)
        for k, corner in enumerate(c.UNDER + c.OVER):
            self.assertTrue((rim[:, k, 3:] == points[:whole * (c.AROUND + 1)].reshape(whole, -1, 8)[:, corner, 3:]).all(), 'in the colour of the tube')

    def narrow(self):
        """The skin of a fuselage that gets narrow in nose and tail, and its radius"""
        radius = lambda z: RADIUS - 0.003 * max(0, z - 14) ** 2 - 0.004 * max(0, -8 - z) ** 2
        return np.array([(q[a], q[b], q[d]) for q in fuselage(radius) for a, b, d in ((0, 1, 2), (0, 2, 3))]), radius

    def test_it_follows_the_skin_where_the_fuselage_gets_narrow(self):
        """A tube farther away from the skin leaves a gap beside the ledges, and one sees the sky through the windows"""
        skin, radius = self.narrow()
        for rings, inset in zip(c.tube(skin), (c.INSET, c.GAP)):
            far = np.array([radius(z) for z in rings[:, 0, 2]])[:, None] - np.hypot(rings[:, :, 0], rings[:, :, 1] - c.AXIS)
            side = rings[:, :, 1] > c.FLOOR + 0.01
            self.assertLess(far[side].max(), inset + 0.004)
            self.assertGreater(far[side].min(), inset - 0.004)

    def test_one_does_not_look_past_it_over_the_sill_of_an_open_door(self):
        """Each flat look from outside that would go down through the floor close to the skin ends on the tube or on the ledge at its lower edge"""
        random, (skin, radius) = np.random.default_rng(380), self.narrow()
        rings, rim = c.tube(skin)
        middle, edge = rings[:, 0, 2], [math.sqrt((radius(z) - c.GAP) ** 2 - (c.AXIS - c.FLOOR) ** 2) for z in rings[:, 0, 2]]
        for closed in (False, True):
            points, _, _, groups = c.model(rings, rim, np.zeros((0, 3, 3)), closed)
            t = points[np.concatenate([tris for tris, _ in groups])]
            t = t[(t[:, :, 1].min(1) < c.FLOOR + 0.5) & (t[:, :, 2].max(1) < 29.7)]
            for side in (1, -1):
                for z in np.arange(c.AFT + 0.05, 29, 0.1):
                    near = t[(t[:, :, 2].min(1) < z + 1) & (t[:, :, 2].max(1) > z - 1) & (t[:, :, 0].max(1) * side > 0)]
                    b, c_ = near[:, 1] - near[:, 0], near[:, 2] - near[:, 0]
                    normal = np.cross(c_, b)                                            # X-Plane shows the clockwise side
                    size, k = np.maximum((normal * normal).sum(1), 1e-18), 12
                    up, turned = random.uniform(0.05, 0.45, k), random.uniform(-0.7, 0.7, k)          # flatter than the wall
                    at = np.stack([side * (np.interp(z, middle, edge) - 0.012 - 0.1 * random.random(k) ** 2), np.full(k, c.FLOOR), np.full(k, z)], 1)
                    away = np.stack([side * np.cos(up) * np.cos(turned), np.sin(up), np.cos(up) * np.sin(turned)], 1)
                    towards = away @ normal.T
                    with np.errstate(divide='ignore', invalid='ignore'):
                        far = ((near[:, 0] - at[:, None]) * normal).sum(2) / towards
                        hit = at[:, None] + far[:, :, None] * away[:, None] - near[:, 0]
                        u, v = -(np.cross(hit, c_) * normal).sum(2) / size, -(np.cross(b, hit) * normal).sum(2) / size
                        seen = ((far > -1e-6) & (towards > 0) & (u > -1e-5) & (v > -1e-5) & (u + v < 1 + 1e-5)).any(1)
                    self.assertTrue(seen.all(), (at[~seen], away[~seen]))

    def test_it_stays_behind_the_lamps_in_the_skin(self):
        """They are sunk deeper than the tube is: it would cover them, also with everything shut"""
        for text in (self.open, self.closed):
            t = self.shapes(text, 1)
            b, c_ = t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]
            normal = np.cross(c_, b)
            for side in (1, -1):
                for y, z in ((3.001, 10.101), (3.001, 10.299), (3.05, 10.2), (3.099, 10.101), (3.099, 10.299)):
                    eye, way = np.array((side * 5, y, z)), np.array((-side, 0, 0))
                    with np.errstate(divide='ignore', invalid='ignore'):
                        far = ((t[:, 0] - eye) * normal).sum(1) / (normal @ way)
                        hit, size = eye + far[:, None] * way - t[:, 0], (normal * normal).sum(1)
                        u, v = -(np.cross(hit, c_) * normal).sum(1) / size, -(np.cross(b, hit) * normal).sum(1) / size
                    seen = (far > 0) & (normal @ way < 0) & (u >= 0) & (v >= 0) & (u + v <= 1)
                    self.assertGreater(far[seen].min(), 5 - self.lamp + 0.005, (y, z))
                    self.assertLess(far[seen].min(), 5 - self.lamp + 0.04, 'right behind it')

    def test_the_cockpit_door_opens_into_a_dark_room(self):
        places = np.array([line.split()[1:] for line in self.open.split('\n') if line.startswith('VT')], float)
        frame = np.abs(places[:, 6:] - c.FRAME_AT).max(1) < 1e-4
        room = places[(places[:, 2] > 29.85) & ~frame]
        self.assertTrue((np.abs(room[:, 6:] - c.DARK_AT) < 1e-4).all())
        self.assertEqual((room[:, 0].max(), room[:, 2].max()), (1.3, 30.715))
        self.assertTrue((places[~frame, 3:6] == (0, -1, 0)).all(), 'the sun lights nothing of it')
        # The opening is x 0.32..0.89, y 1.96..3.91 at z 30.72, with the gaps beside the leaf: from every place in the cockpit one looks into the room
        t = self.shapes(self.open, 1)
        t = t[(np.abs(t[:, :, 2] - 29.9) < 1e-6).any(1)]
        corner, sides = t[:, 0], (t[:, 1] - t[:, 0], t[:, 2] - t[:, 0])
        normal = np.cross(sides[1], sides[0])
        for eye in ((0.53, 3.2, 32.01), (-0.53, 3.2, 32.01), (0, 3.5, 31.2), (0.6, 3.6, 30.9), (-1.2, 3.0, 31.4), (1.2, 2.2, 31.0)):
            for x in np.linspace(0.32, 0.89, 7):
                for y in np.linspace(1.96, 3.91, 9):
                    way = np.array((x, y, 30.72)) - eye
                    with np.errstate(divide='ignore', invalid='ignore'):
                        far = ((corner - eye) * normal).sum(1) / (normal @ way)
                        at = np.asarray(eye) + far[:, None] * way - corner
                        u, v = ((np.cross(a, b) * normal).sum(1) / (normal * normal).sum(1) for a, b in ((sides[1], at), (at, sides[0])))
                    self.assertTrue(((far > 1) & (normal @ way < 0) & (u >= -1e-6) & (v >= -1e-6) & (u + v <= 1 + 1e-6)).any(), (eye, x, y))

    def test_the_frame_of_the_cockpit_door_is_a_copy(self):
        self.assertIn('2 triangles of the frame', self.said)
        for text in (self.open, self.closed):
            places = np.array([line.split()[1:] for line in text.split('\n') if line.startswith('VT')], float)
            frame = places[np.abs(places[:, 6:] - c.FRAME_AT).max(1) < 1e-4]
            self.assertEqual({tuple(p) for p in frame[:, :3]}, set(self.frame))
            self.assertTrue((frame[:, 3:6] == (0, 0, 1)).all(), 'the light of the cockpit falls on it')
            t = self.shapes(text, 1)
            t = t[(t[:, :, 2] == 30.7).all(1)]
            self.assertTrue((np.cross(t[:, 2] - t[:, 0], t[:, 1] - t[:, 0])[:, 2] > 0).all(), 'and one sees it from there')
        self.assertLess(np.abs(self.picture[:128, -8:].astype(int) - (20, 200, 20)).max(), 2)

    def test_files(self):
        for text in (self.open, self.closed):
            self.assertIsNone(re.search(r'\d[eE][-+]?\d', text))
            path = re.search(r'^TEXTURE (.*)$', text, re.M)[1]
            self.assertTrue((self.root / 'objects' / c.FOLDER / path).is_file())
            points, index = (int(v) for v in re.search(r'^POINT_COUNTS (\d+) 0 0 (\d+)$', text, re.M).groups())
            self.assertEqual((text.count('\nVT '), len(re.findall(r'^IDX10', text, re.M)) * 10 + len(re.findall(r'^IDX ', text, re.M))), (points, index))
        with contextlib.redirect_stdout(io.StringIO()):
            c.make(str(self.root), str(self.root))
        self.assertEqual((self.root / 'objects' / c.FOLDER / (c.NAME + '.obj')).read_text(), self.open, 'it does not take itself for the cabin')
        self.assertTrue((np.asarray(Image.open(self.root / c.PICTURE)) == self.picture).all())

    def test_an_aircraft_without_a_fuselage(self):
        skin = np.zeros((1, 3, 3))
        with self.assertRaises(SystemExit) as stop:
            c.tube(skin)
        self.assertIn('no fuselage skin at z -20.6', str(stop.exception))


if __name__ == '__main__':
    unittest.main()
