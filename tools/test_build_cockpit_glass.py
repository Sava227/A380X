#!/usr/bin/env python3
"""build_cockpit_glass: the panes lie in the openings and face outwards, the picture of the wiped area belongs to the blades, the row in
the aircraft file, the pushbutton, a second run. On a small aircraft made here; with A380X_AIRCRAFT=<aircraft> the same on that one, and
whether the glass keeps clear of the blades and of everything the pilots look at inside."""
import contextlib
import io
import math
import os
import re
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import numpy as np
from PIL import Image

import build_cockpit_glass as G

LIVE = Path(os.environ.get('A380X_AIRCRAFT', ''))
OPENING = {'front': .689, 'side': .532, 'aft': .450}                             # m2, as the tool knows them


# ------------------------------------------------------------------------------------------------- a small aircraft: six holes in a skin
def unit(v):
    return np.asarray(v, float) / np.linalg.norm(v)


def turned(points, axis, degrees):
    """points turned about an axis through 0, right-handed as X-Plane does it"""
    a, t = unit(axis), math.radians(degrees)
    return points * math.cos(t) + np.cross(a, points) * math.sin(t) + np.outer(points @ a, a) * (1 - math.cos(t))


class Maker:
    """collects triangles and writes them as an OBJ8 file"""

    def __init__(self):
        self.points, self.index, self.commands, self.first = [], [], [], 0

    def add(self, triangles):
        self.points += [q for t in triangles for q in t]
        self.index += range(len(self.index), len(self.points))

    def part(self, *before, after=()):
        count = len(self.index) - self.first
        self.commands += [*before, f'TRIS {self.first} {count}', *after]
        self.first += count

    def text(self):
        return '\n'.join(['I', '800', 'OBJ', '', f'POINT_COUNTS {len(self.points)} 0 0 {len(self.index)}',
                          *('VT ' + ' '.join(f'{x:.6f}' for x in (*p, 0, 1, 0, 0, 0)) for p in self.points),
                          *(f'IDX {i}' for i in self.index), *self.commands, ''])


def band(outer, inner):
    """the triangles between two rings, clockwise as seen against the direction in which the rings run counter-clockwise"""
    n = len(outer)
    return [t for i in range(n) for j in ((i + 1) % n,) for t in ((outer[i], inner[i], inner[j]), (outer[i], inner[j], outer[j]))]


def small_aircraft(root: Path, end='\n'):
    skin, frame, blades = Maker(), Maker(), []
    turn = np.linspace(0, 2 * math.pi, 48, endpoint=False)
    outline = np.stack([np.sign(np.cos(turn)) * abs(np.cos(turn)) ** .5 * .55, np.sign(np.sin(turn)) * abs(np.sin(turn)) ** .5 * .40], 1)
    for kind, side, middle, out in [(k, s, (s * m[0], *m[1:]), (s * o[0], *o[1:])) for k, m, o in (
            ('front', (.72, 3.0, 33.2), (.45, .60, .66)), ('side', (1.62, 3.05, 32.55), (.85, .35, .40)), ('aft', (1.80, 3.1, 31.75), (.96, .25, .1))) for s in (1, -1)]:
        out = unit(out)
        up = unit(np.array((0, 1, 0)) - out * out[1])
        right, edges = np.cross(up, out), np.roll(outline, -1, 0)
        flat = outline * (OPENING[kind] / (abs((outline[:, 0] * edges[:, 1] - outline[:, 1] * edges[:, 0]).sum()) / 2)) ** .5
        reach = np.linalg.norm(flat, axis=1)[:, None]

        def ring(by, lift=0.):                                                    # the outline that much smaller, lifted off the skin
            q = flat * (1 - by / reach)
            return middle + np.outer(q[:, 0], right) + np.outer(q[:, 1], up) + out * (lift - .03 * (q[:, 0] ** 2)[:, None])      # a little curved
        skin.add(band(ring(-.12), ring(0)))
        if kind == 'front':
            frame.add(band(ring(-.02, .003), ring(.05, .003)))                    # the metal ring on the skin
            pivot = np.array(middle) - up * .42 + right * side * .1 + out * .004
            for a, b in ((-.004, .004), (.012, .016)):                            # the rubber, and a rod beside it
                near, far = (.10, .54) if a < 0 else (.0, .20)
                frame_corners = [pivot + up * y + right * x + out * .003 for x, y in ((a, near), (a, far), (b, far), (b, near))]
                blades.append((side, pivot, out, [(frame_corners[0], frame_corners[1], frame_corners[2]), (frame_corners[0], frame_corners[2], frame_corners[3])]))
        else:
            depth = .06 if kind == 'side' else .028
            frame.add(band(ring(depth, .004), ring(depth + .002, -.004)))         # the inner edge of the frame, outer and inner side
    frame.part()
    skin.part('# the skin')
    for side in (1, -1):
        mine = [b for b in blades if b[0] == side]
        _side, pivot, axis, _t = mine[0]
        for _side, _pivot, _axis, triangles in mine:
            frame.add(triangles)
        there, back = (' '.join(f'{x:.6f}' for x in (*p, *p)) for p in (pivot, -pivot))
        frame.part('ANIM_begin', f'ANIM_trans {there}', 'ANIM_rotate_begin ' + ' '.join(f'{x:.6f}' for x in axis) + f' {G.SWEEP[side]}', 'ANIM_rotate_key 0 -20',
                   'ANIM_rotate_key 0.5 5', 'ANIM_rotate_key 1 30', 'ANIM_rotate_end', f'ANIM_trans {back}', after=['ANIM_end'])
        frame.add([((side * 1.6, 2.6, 32.), (side * 1.6, 2.7, 32.), (side * 1.6, 2.6, 32.1))])
        frame.part('ANIM_begin', f'ANIM_trans 0 0 0 0 0 -0.5 0 1 {G.SLIDES[side]}', after=['ANIM_end'])
    seat = ('_v10_att_phi_ref 0', '_v10_att_psi_ref 180', '_v10_att_the_ref 0', '_v10_att_x_acf_prt_ref 0', '_v10_att_y_acf_prt_ref 1.5')
    rows = [(G.SKIN, 24, 100.), (Path('objects/other.obj'), 0, 0.), (G.FRAME, 8, 100. + 1. / .3048)]
    lines = ['I', '1200 Version', 'ACF', '', 'PROPERTIES_BEGIN', *(f'P acf/{key}/rel_dice_window_heat{i} {v}' for key, v in (('_esys_amperage', '0.000000000'), ('_esys_bus_bit_add', '0')) for i in range(4))]
    lines[5] = 'P acf/_esys_amperage/rel_dice_window_heat0 7.000000000'
    lines[9] = 'P acf/_esys_bus_bit_add/rel_dice_window_heat0 2'
    for n, (path, flags, z) in enumerate(rows):
        lines += [f'P _obja/{n}/_obj_flags {flags}', f'P _obja/{n}/_v10_att_file_stl {path.relative_to("objects").as_posix()}', *(f'P _obja/{n}/{q}' for q in seat),
                  f'P _obja/{n}/_v10_att_z_acf_prt_ref {z:.9f}', f'P _obja/{n}/_v10_is_internal {int(n == 2)}', f'P _obja/{n}/_v10_steers_with_gear 0']
    lines += [f'P _obja/count {len(rows)}', 'P _wing/count 0', 'PROPERTIES_END', '']
    button = '\n'.join(['ANIM_begin', f'ANIM_trans_begin\t{G.SWITCHED}', 'ANIM_trans_key\t0\t0 0 0', 'ANIM_trans_key\t1\t0 -0.001 0', 'ANIM_trans_end',
                        f'ATTR_manip_command\tbutton\t{G.CLICKED}\tPROBES/WINDOW HEAT - old words', 'ATTR_manip_command\tbutton\tsim/ice/wing_tai_tog\tWING', 'TRIS 0 0', 'ANIM_end', ''])
    # the two objects do not share their zero: the skin stands one metre further forward in the aircraft file and further back in its own
    skin_text, frame_text = skin.text(), frame.text()
    skin_text = '\n'.join(f'VT {" ".join(q[:2])} {float(q[2]) - 1:.6f} {" ".join(q[3:])}' if (q := line[3:].split()) and line.startswith('VT') else line for line in skin_text.split('\n'))
    for path, text in ((G.ACF, end.join(lines)), (G.SKIN, skin_text), (G.FRAME, frame_text), *((p, button) for p in G.BUTTON)):
        (root / path).parent.mkdir(parents=True, exist_ok=True)
        (root / path).write_bytes(text.encode('ascii'))


# ----------------------------------------------------------------------------------------------------------------------------- the checks
def run(*arguments):
    said = io.StringIO()
    with contextlib.redirect_stdout(said):
        code = G.main([str(a) for a in arguments])
    return code, said.getvalue()


def apply(root: Path):
    """the changes of the aircraft without touching it: path -> bytes, and the aircraft with them, read by the same names"""
    result, _notes = G.changes(root)
    return result, staticmethod(lambda path: result[path] if path in result else (root / path).read_bytes())


class Glass:
    """what every aircraft must have; root() names it"""

    @classmethod
    def setUpClass(cls):
        cls.result, cls.read = apply(cls.root())
        old = (cls.root() / G.ACF).read_text('latin-1')
        cls.skin, cls.frame = (G.Mesh(cls.read(path).decode('latin-1'), move) for path, move in ((G.SKIN, G.shift(old)), (G.FRAME, 0.)))
        cls.text = cls.read(G.GLASS).decode('ascii')
        cls.glass = G.Mesh(cls.text)
        cls.panes = G.panes(cls.skin, cls.frame)
        vt = np.array([line.split()[1:] for line in cls.text.split('\n') if line.startswith('VT')], float)
        cls.normal, cls.uv = vt[:, 3:6], vt[:, 6:8]
        cls.parts = [cls.glass.index[int(q[1]):int(q[1]) + int(q[2])].reshape(-1, 3) for q in cls.glass.commands if q[0] == 'TRIS']

    def picture(self, name):
        return np.asarray(Image.open(io.BytesIO(self.read(G.PICTURES / name))))

    def test_six_panes_face_out_and_fill_their_openings(self):
        holes = G.openings(self.skin)
        self.assertEqual(len(self.parts), 6)
        for part, pane, corners in zip(self.parts, self.panes, holes.values()):
            a, b, c = (self.glass.point[part[:, k]] for k in range(3))
            face = np.cross(b - a, c - a)
            self.assertTrue((np.linalg.norm(face, axis=1) > 1e-9).all())                         # no triangle without an area
            outward = (self.normal[part].sum(1) * face).sum(1)
            self.assertTrue((outward < 0).all())                                                 # clockwise from outside, all of them
            self.assertTrue(((self.normal[part] * pane.out).sum(2) > .97).all())
            np.testing.assert_allclose(np.linalg.norm(self.normal[part], axis=2), 1, atol=2e-5)
            area = np.linalg.norm(face, axis=1).sum() / 2
            hole = OPENING[pane.kind]
            self.assertTrue(.88 * hole < area < 1.005 * hole, (pane.kind, area))
            uv, _height = pane.flat(self.glass.point[np.unique(part)])
            self.assertTrue(G.within(uv, pane.opening).all())
            self.assertLess(G.to_edge(pane.edge, pane.opening).max(), .015)                      # no gap: the frames cover far more

    def test_smooth_and_in_place(self):
        for part, pane in zip(self.parts, self.panes):
            edge = {}
            for t in part:
                for k in range(3):
                    edge.setdefault(frozenset((t[k], t[(k + 1) % 3])), []).append(t)
            face = {tuple(t): unit(np.cross(self.glass.point[t[2]] - self.glass.point[t[0]], self.glass.point[t[1]] - self.glass.point[t[0]])) for t in part}
            bends = [np.degrees(np.arccos(np.clip(face[tuple(a)] @ face[tuple(b)], -1, 1))) for a, b in (v for v in edge.values() if len(v) == 2)]
            self.assertLess(max(bends), 6.)                                                      # the curve of the fuselage (radius 2 m), no kink
            self.assertEqual({len(v) for v in edge.values()}, {1, 2})
            self.assertEqual(sum(len(v) == 1 for v in edge.values()), len(pane.edge))            # one border, no holes
            if pane.kind == 'front':                                                             # a windshield lies in the skin; the ring covers its rim
                corners = np.array([q for q in np.unique(np.round(self.skin.point, 5), axis=0) if abs((q - pane.origin) @ pane.out) < .1])
                uv, height = pane.flat(corners)
                rim = G.to_edge(uv, pane.opening) < 1e-3
                below = height[rim] - pane.height(uv[rim])
                self.assertTrue(rim.sum() >= 40 and (below > -.001).all() and (below < .006).all(), (below.min(), below.max()))

    def test_header_and_animations(self):
        lines = self.text.split('\n')
        head = [line.split() for line in lines[:lines.index(next(line for line in lines if line.startswith('VT')))]]
        self.assertEqual([q[0] for q in head if q and q[0] in ('TEXTURE', 'RAIN_scale', 'THERMAL_texture', 'WIPER_texture', 'BLEND_GLASS')],
                         ['TEXTURE', 'RAIN_scale', 'THERMAL_texture', 'WIPER_texture', 'BLEND_GLASS'])
        self.assertEqual([q[1:] for q in head if q[:1] == ['WIPER_param']], [[G.SWEEP[1], '0.0', '1.0', '0.02'], [G.SWEEP[-1], '0.0', '1.0', '0.02']])
        self.assertEqual([(q[1], q[3]) for q in head if q[:1] == ['THERMAL_source2']], [(str(n), f'sim/cockpit2/ice/ice_window_heat_on_window[{n}]') for n in range(4)])
        for q in head:
            if q and q[0].endswith(('texture', 'TEXTURE')):
                self.assertIn(Path(os.path.normpath(G.GLASS.parent / q[1])), self.result if self.result else [Path(os.path.normpath(G.GLASS.parent / q[1]))])
        commands = lines[max(i for i, line in enumerate(lines) if line.startswith('IDX')) + 1:]
        self.assertEqual([q for q in commands if q][:2], ['ANIM_begin', f'ANIM_hide -1000000 0.5 {G.SHOWN}'])      # without the plugin: no glass
        self.assertEqual(sum(q == 'TRIS_break' for q in commands), 5)
        self.assertEqual((commands.count('ANIM_begin'), commands.count('ANIM_end')), (3, 3))
        self.assertFalse(any('e-' in line or 'e+' in line for line in lines if line.startswith(('VT', 'ANIM', 'RAIN', 'WIPER'))))
        for side in (1, -1):                                                                     # the window that opens takes its glass along
            self.assertEqual(self.glass.moved_by(G.SLIDES[side])[0][1:], self.frame.moved_by(G.SLIDES[side])[0])

    def test_panes_keep_apart_in_the_pictures(self):
        size = self.picture(G.COLOUR).shape[0]
        self.assertTrue((self.uv > 0).all() and (self.uv < 1).all())
        boxes = [(self.uv[np.unique(p)].min(0) * size, self.uv[np.unique(p)].max(0) * size) for p in self.parts]
        for i, (low, high) in enumerate(boxes):
            for low2, high2 in boxes[:i]:
                self.assertGreater(max((low2 - high).max(), (low - high2).max()), 7)              # pixels; a drop never runs over
        for part in self.parts:                                                                  # all with the same scale, none mirrored
            a, b, c = (self.glass.point[part[:, k]] for k in range(3))
            u, v, w = (self.uv[part[:, k]] for k in range(3))
            flat = ((v - u)[:, 0] * (w - u)[:, 1] - (v - u)[:, 1] * (w - u)[:, 0]) / 2
            solid = np.linalg.norm(np.cross(b - a, c - a), axis=1) / 2
            self.assertTrue((flat < 0).all())
            np.testing.assert_allclose(-flat.sum() / solid.sum(), G.UV_PER_METRE ** 2, rtol=.03)

    def test_wiped_area_belongs_to_the_blades(self):
        """The rubber is turned here as X-Plane turns it; the glass under its middle must have the value of its sweep, at every moment."""
        picture = self.picture(G.WIPED)
        for pane in self.panes[:2]:
            channel = 0 if pane.side > 0 else 1
            chain, parts = self.frame.moved_by(G.SWEEP[pane.side])
            pivot = np.array(next(q for q in chain if q[0] == 'ANIM_trans')[1:4], float)
            axis = np.array(next(q for q in chain if q[0] == 'ANIM_rotate_begin')[1:4], float)
            keys = np.array([q[1:3] for q in chain if q[0] == 'ANIM_rotate_key'], float)
            rubber = G.Wiper.rubber(self.frame, parts) - pivot
            tip = rubber - rubber.mean(0)
            long_way = np.linalg.svd(tip)[2][0]
            line = rubber.mean(0) + np.outer(np.linspace(-.9, .9, 60) * abs(tip @ long_way).max(), long_way)
            met = 0
            for sweep in np.linspace(0, 1, 21):
                at = turned(line, axis, np.interp(sweep, *keys.T)) + pivot
                foot = at - np.outer(((at - pane.origin) @ pane.out - pane.height(pane.flat(at)[0])) / (unit(axis) @ pane.out), unit(axis))
                uv = pane.flat(foot)[0]
                on = G.within(uv, pane.edge) & (G.to_edge(uv, pane.edge) > .01)
                pixel = (uv[on] * G.UV_PER_METRE + pane.corner) * picture.shape[0]
                value = picture[picture.shape[0] - 1 - pixel[:, 1].astype(int), pixel[:, 0].astype(int)]
                met += on.sum()
                if on.any():
                    self.assertLess(abs(value[:, channel] - (1 + 254 * sweep)).max(), 6, (pane.side, sweep))
                self.assertTrue((value[:, 1 - channel] == 0).all())                               # the other pilot's blade does not wipe here
            self.assertGreater(met, 600)                                                         # it really goes over the glass
            row, column, uv = G.pixels(pane, picture.shape[0])
            mine = picture[row, column, channel]
            self.assertTrue(.15 < (mine[G.within(uv, pane.edge)] > 0).mean() < .8)               # a part of the glass stays wet
        self.assertFalse(picture[..., 2:].any())

    def test_clear_and_heated(self):
        colour, heat = self.picture(G.COLOUR), self.picture(G.HEAT)
        for n, pane in enumerate(self.panes):
            row, column, uv = G.pixels(pane, colour.shape[0])
            middle = G.within(uv, pane.edge) & (G.to_edge(uv, pane.edge) > .12)
            self.assertTrue((colour[row[middle], column[middle], 3] <= .05 * 255).all())          # takes at most a twentieth of the light
            row, column, uv = G.pixels(pane, heat.shape[0])
            glass = G.within(uv, pane.edge)
            mine = n if n < 2 else 2 + (pane.side < 0)
            self.assertGreater(heat[row[glass], column[glass], mine].min(), 60)                   # no spot stays frozen
            self.assertGreater(heat[row[glass], column[glass], mine].max(), 230)
            self.assertFalse(np.delete(heat[row, column], mine, 1).any())                         # nor does another window's switch heat it

    def test_row_in_the_aircraft_file(self):
        text = self.read(G.ACF).decode('latin-1')
        rows = G.attached(text)
        n = G.row_of(rows, G.GLASS)
        self.assertEqual((rows[n]['_obj_flags'], rows[n]['_v10_is_internal']), ('8194', '0'))
        self.assertNotIn('_obj_hide_dataref', rows[n])                                            # X-Plane warns about it on rain glass
        frame = rows[G.row_of(rows, G.FRAME)]
        for key in ('x_acf_prt_ref', 'y_acf_prt_ref', 'z_acf_prt_ref', 'psi_ref', 'the_ref', 'phi_ref'):
            self.assertEqual(rows[n]['_v10_att_' + key], frame['_v10_att_' + key])
        self.assertEqual(G.patch_acf(text), (text, []))
        for key in G.SUPPLY:
            self.assertTrue(all(float(q) > 0 for q in re.findall(rf'^P {key}[0-3] (\S+)', text, re.M)))

    def test_the_pushbutton_shows_itself(self):
        for path in G.BUTTON:
            text = self.read(path).decode('latin-1')
            self.assertNotIn(G.SWITCHED, text)
            self.assertIn(G.PUSHBUTTON, text)
            self.assertEqual(G.patch_button(text), (text, 0))


class SmallAircraft(Glass, unittest.TestCase):
    @classmethod
    def root(cls):
        return Path(cls.folder.name)

    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        small_aircraft(cls.root())
        super().setUpClass()

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def test_everything_is_new(self):
        self.assertEqual(set(self.result), {G.ACF, G.GLASS, G.PICTURES / G.COLOUR, G.PICTURES / G.WIPED, G.PICTURES / G.HEAT, *G.BUTTON})

    def test_what_somebody_has_set_stays(self):
        text = self.read(G.ACF).decode()
        for line in ('P acf/_esys_amperage/rel_dice_window_heat0 7.000000000', 'P acf/_esys_bus_bit_add/rel_dice_window_heat0 2',
                     'P acf/_esys_amperage/rel_dice_window_heat1 4.000000000', 'P acf/_esys_bus_bit_add/rel_dice_window_heat3 1', 'P _obja/count 4'):
            self.assertIn(line + '\n', text)
        self.assertIn(f'ATTR_manip_command\tbutton\t{G.CLICKED}\t{G.TOOLTIP}\n', self.read(G.BUTTON[0]).decode())
        self.assertIn('ATTR_manip_command\tbutton\tsim/ice/wing_tai_tog\tWING\n', self.read(G.BUTTON[0]).decode())


@unittest.skipUnless((LIVE / G.ACF).is_file(), 'A380X_AIRCRAFT names no aircraft')
class ThisAircraft(Glass, unittest.TestCase):
    @classmethod
    def root(cls):
        return LIVE

    def triangles(self):
        return self.glass.point[np.concatenate(self.parts)]

    def test_the_metal_ring_lies_on_the_windshields(self):
        corners = self.frame.point[self.frame.triangles(self.frame.still())]
        for pane in self.panes[:2]:
            uv, height = pane.flat(corners.reshape(-1, 3))
            over = np.concatenate([uv, (height - pane.height(uv))[:, None]], 1).reshape(-1, 3, 3)
            turn = np.cross(over[:, 1] - over[:, 0], over[:, 2] - over[:, 0])
            lift = over[..., 2]
            level = turn[:, 2] < -.97 * np.linalg.norm(turn, axis=1) - 1e-12                     # its face; the rounded inner edge ends on the glass
            ring = (abs(lift) < .009).all(1) & level & G.within(over[:, :, :2].mean(1), pane.edge)
            self.assertGreater(-turn[ring, 2].sum() / 2, .1)                                     # m2 of metal
            self.assertGreater(lift[ring].min(), .0003)                                          # clear of the glass, or it would shine through

    def test_blades_never_touch_the_glass(self):
        for pane in self.panes[:2]:
            chain, parts = self.frame.moved_by(G.SWEEP[pane.side])
            pivot = np.array(next(q for q in chain if q[0] == 'ANIM_trans')[1:4], float)
            axis = np.array(next(q for q in chain if q[0] == 'ANIM_rotate_begin')[1:4], float)
            keys = np.array([q[1:3] for q in chain if q[0] == 'ANIM_rotate_key'], float)
            rubber = G.Wiper.rubber(self.frame, parts) - pivot
            for sweep in np.linspace(0, 1, 41):
                uv, height = pane.flat(turned(rubber, axis, np.interp(sweep, *keys.T)) + pivot)
                on = G.within(uv, pane.edge)
                gap = height[on] - pane.height(uv[on])
                if on.any():
                    self.assertTrue((gap > .002).all() and gap.min() < .012, (pane.side, sweep, gap.min(), gap.max()))

    def test_the_view_inside_stays_free(self):
        """No glass between the eyes of the pilots and the screens, the glareshield or the pedestal."""
        rows = G.attached((LIVE / G.ACF).read_text('latin-1'))
        screens = [n for n, row in rows.items() if row['_v10_att_file_stl'].endswith(('a380x_mfd_screens.obj', 'a380x_cockpit_controls.obj'))]
        self.assertTrue(screens)
        a, b, c = self.triangles().transpose(1, 0, 2)
        for n in screens:
            move = (float(rows[G.row_of(rows, G.FRAME)]['_v10_att_z_acf_prt_ref']) - float(rows[n]['_v10_att_z_acf_prt_ref'])) * .3048
            seen = np.unique(np.round(G.Mesh((LIVE / 'objects' / rows[n]['_v10_att_file_stl']).read_text('latin-1'), move).point, 2), axis=0)
            seen = seen[(seen[:, 1] < 2.95) & (seen[:, 1] > 1.6) & (seen[:, 2] > 31.6)]           # what stands below the windows in front of the pilots
            seen = seen[::max(1, len(seen) // 400)]
            for eye in ((.5304, 3.2004, 32.0064), (-.5304, 3.2004, 32.0064)):
                for target in seen:
                    ray = target - eye                                                           # Moeller and Trumbore, every triangle at once
                    p = np.cross(ray, c - a)
                    det = ((b - a) * p).sum(1)
                    det[abs(det) < 1e-12] = 1e-12
                    u = ((eye - a) * p).sum(1) / det
                    q = np.cross(eye - a, b - a)
                    v, t = (q @ ray) / det, ((c - a) * q).sum(1) / det
                    self.assertFalse(((u >= 0) & (v >= 0) & (u + v <= 1) & (t > 0) & (t < 1)).any(), tuple(target))


class Files(unittest.TestCase):
    """which files are written, and when; the pictures are only small ones here"""

    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        for paint in ('paint_colour', 'paint_wiped', 'paint_heat'):
            small = mock.patch.object(G, paint, return_value=np.zeros((4, 4, 4), np.uint8))
            small.start()
            self.addCleanup(small.stop)
        self.root = Path(self.folder.name) / 'aircraft'
        small_aircraft(self.root)

    def contents(self):
        return {p.relative_to(self.root): p.read_bytes() for p in self.root.rglob('*') if p.is_file()}

    def test_in_place_twice_and_check(self):
        before = self.contents()
        self.assertEqual(run('--check', self.root)[0], 1)
        self.assertEqual(self.contents(), before)                                                # looking changes nothing
        self.assertIn('8 files written', run('--in-place', self.root)[1])
        after = self.contents()
        self.assertEqual(run('--in-place', self.root), (0, 'Nothing to change\n'))
        self.assertEqual(run('--check', self.root), (0, 'cockpit glass: complete\n'))
        self.assertEqual(self.contents(), after)
        (self.root / G.PICTURES / G.WIPED).unlink()                                              # one lost file: all four are made again
        self.assertEqual(run('--check', self.root)[0], 1)
        run('--in-place', self.root)
        self.assertEqual(self.contents(), after)

    def test_a_moved_frame_makes_a_new_glass(self):
        run('--in-place', self.root)
        frame = self.root / G.FRAME
        frame.write_text(frame.read_text().replace('ANIM_rotate_key 1 30', 'ANIM_rotate_key 1 31'))
        self.assertEqual(run('--check', self.root)[0], 1)

    def test_output_folder(self):
        before, out = self.contents(), Path(self.folder.name) / 'out'
        self.assertEqual(run(self.root, out)[0], 0)
        self.assertEqual(self.contents(), before)
        self.assertEqual(len([p for p in out.rglob('*') if p.is_file()]), 8)
        for wrong in (self.root, self.root / 'inside'):
            with self.assertRaisesRegex(SystemExit, 'inside the aircraft'):
                run(self.root, wrong)

    def test_a_full_disk_or_a_file_in_use(self):
        before, write, replace, order = self.contents(), Path.write_bytes, os.replace, []

        def full(path, data):
            if path.name.startswith(G.WIPED):
                write(path, data[:100])
                raise OSError(28, 'No space left on device')
            return write(path, data)
        with mock.patch.object(Path, 'write_bytes', full), self.assertRaisesRegex(SystemExit, 'Nothing written: .*No space'):
            run('--in-place', self.root)
        self.assertEqual(self.contents(), before)

        def locked(part, path):
            if path.name.startswith(G.WIPED):
                raise PermissionError(13, 'Permission denied')
            replace(part, path)
        with mock.patch.object(os, 'replace', locked), self.assertRaisesRegex(SystemExit, 'Not finished, run this again: .*Permission'):
            run('--in-place', self.root)
        self.assertEqual((self.contents()[G.ACF], [n for n in self.contents() if n.suffix == '.part']), (before[G.ACF], []))
        with mock.patch.object(os, 'replace', lambda part, path: (order.append(path.name), replace(part, path))):
            run('--in-place', self.root)
        self.assertEqual((order[-1], run('--check', self.root)[0]), (G.ACF.name, 0))              # it names the glass, so it comes last

    def test_other_objects_may_follow(self):
        run('--in-place', self.root)
        acf = self.root / G.ACF
        text = acf.read_text().replace('P _obja/count 4', 'P _obja/4/_obj_flags 0\nP _obja/4/_v10_att_file_stl later.obj\nP _obja/count 5')
        acf.write_text(text)
        self.assertEqual(run('--check', self.root)[0], 0)                                        # another tool's object after ours
        acf.write_text(text.replace('_obj_flags 8194', '_obj_flags 8'))
        self.assertIn('object 3 corrected', run('--in-place', self.root)[1])
        self.assertEqual(acf.read_text(), text)

    def test_the_hide_line_of_an_older_version_goes(self):
        run('--in-place', self.root)
        acf = self.root / G.ACF
        text = acf.read_text()
        acf.write_text(text.replace('P _obja/3/_obj_flags 8194\n', 'P _obja/3/_obj_flags 8194\nP _obja/3/_obj_hide_dataref a380x/xp12/windows/glass_hidden\n'))
        self.assertNotEqual(acf.read_text(), text)
        self.assertEqual(run('--check', self.root)[0], 1)
        self.assertIn('object 3 corrected', run('--in-place', self.root)[1])
        self.assertEqual(acf.read_text(), text)

    def test_an_older_sound_pack_follows_the_cockpit(self):
        dead = 'dref sim/cockpit2/switches/generic_lights_switch'
        old = '\n'.join(['A380X-FBW-SOUND 2', f'SRC WIN_CPT {dead} 100 1', f'SRC WIN_FO {dead} 101 1', f'SRC WIPER_CPT {dead} 102 2', f'SRC WIPER_FO {dead} 103 2',
                         f'SRC SEAT_H {dead} 108 2', 'COND WIPER_CPT ge 1.5', ''])
        pack = self.root / G.SOUNDS
        pack.parent.mkdir(parents=True)
        pack.write_text(old)
        self.assertIn('9 files written', run('--in-place', self.root)[1])
        self.assertEqual(pack.read_text(), old.replace(f'{dead} 100 1', f'dref {G.SLIDES[1]} -1 1').replace(f'{dead} 101 1', f'dref {G.SLIDES[-1]} -1 1')
                         .replace(f'{dead} 102 2', 'dref a380x/xp12/wipers/captain_selector -1 1').replace(f'{dead} 103 2', 'dref a380x/xp12/wipers/first_officer_selector -1 1'))
        self.assertEqual(run('--in-place', self.root), (0, 'Nothing to change\n'))
        made = (Path(G.__file__).parent / 'fbw_sound_pack.py').read_text()                       # a new pack has the same sources
        for source, dataref in G.HEARD.items():
            self.assertIn(f'src("{source}", "dref", "{dataref}", -1, 1.0)', made)

    def test_windows_line_ends_stay(self):
        small_aircraft(self.root, end='\r\n')
        run('--in-place', self.root)
        text = (self.root / G.ACF).read_bytes().decode()
        self.assertEqual(text.count('\n'), text.count('\r\n'))
        self.assertIn('P _obja/3/_obj_flags 8194\r\n', text)

    def test_what_is_wrong_is_said_and_nothing_is_written(self):
        def refused(path, old, new, said):
            keep = (self.root / path).read_bytes()
            text = keep.decode()
            self.assertIn(old, text)
            (self.root / path).write_text(text.replace(old, new))
            before = self.contents()
            with self.assertRaisesRegex(SystemExit, said):
                run('--in-place', self.root)
            self.assertEqual(self.contents(), before)
            (self.root / path).write_bytes(keep)
        refused(G.ACF, 'P _obja/count 3', 'P _obja/count 4', 'not numbered')
        refused(G.ACF, 'windshield_frame', 'windshield_frme', 'not attached')
        refused(G.ACF, 'P _obja/2/_v10_att_psi_ref 180', 'P _obja/2/_v10_att_psi_ref 0', 'not attached alike')
        refused(G.FRAME, 'captain_sweep', 'captain_swept', 'captain_sweep moves has changed')
        refused(G.SKIN, 'TRIS 0 ', 'ANIM_begin\nTRIS 0 ', 'need at least one|0 of the 6|openings')
        with self.assertRaises(SystemExit):
            run('--check', self.root / 'nowhere')

    def test_a_blade_that_moves_otherwise_is_refused(self):
        text = (self.root / G.FRAME).read_text()
        G.Wiper(G.Mesh(text), 1)
        for old, new in (('ANIM_rotate_end\n', 'ANIM_rotate_end\nANIM_trans 0.5 0 0 0.5 0 0 0 0\n'), ('ANIM_rotate_key 0.5 5\nANIM_rotate_key 1 30\n', ''),
                         ('ANIM_rotate_begin', 'ANIM_trans_begin')):
            self.assertIn(old, text)
            with self.assertRaisesRegex(ValueError, 'the motion by a380x/xp12/wipers/captain_sweep has changed'):
                G.Wiper(G.Mesh(text.replace(old, new)), 1)

    def test_groups_that_share_animations(self):
        """tools/share_obj_animations.py puts what neighbours have in common into an outer group: the same parts, the same glass."""
        plain = G.Mesh((self.root / G.FRAME).read_text())
        text = (self.root / G.FRAME).read_text()
        at = text.index('ANIM_rotate_begin')
        end = text.index('ANIM_end', at)
        nested = G.Mesh(text[:at] + 'ANIM_begin\n' + text[at:end] + 'ANIM_end\nANIM_end' + text[end + 8:])
        self.assertEqual(plain.moved_by(G.SWEEP[1])[0], nested.moved_by(G.SWEEP[1])[0])


class Numbers(unittest.TestCase):
    def test_no_exponents(self):
        self.assertEqual([G.number(v) for v in (4.7e-07, -1e-9, 1.5, -2., 100., 0.)], ['0', '0', '1.5', '-2', '100', '0'])


if __name__ == '__main__':
    unittest.main()
