#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The pictures of our own aircraft for the taxi cameras: the tool's geometry, and the finished files in native/."""
import math
import re
import sys
import tempfile
import unittest
import unittest.mock
from pathlib import Path

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import etacs_overlay as overlay  # noqa: E402

NATIVE = Path(__file__).resolve().parents[1] / 'native/avionics'
BODY = (('wings.a3ov', overlay.FIN), ('fuselage.a3ov', overlay.FIN), ('nose_gear.a3ov', overlay.BELLY))


class Small(overlay.Canvas):
    """A canvas whose pictures are the triangles of one white texture, fully lit."""
    def paint(self, *triangles, light=1.):
        points = np.array(triangles, float)
        self.draw(points, np.full(points.shape[:2], light), np.zeros((*points.shape[:2], 2)), np.full((4, 4, 4), 255, np.uint8))
        return self.picture()


def seen_from(view, x, y, z):
    """Where a point of the aircraft is in the picture: written down once more, straight from the camera's geometry."""
    left, up, ahead = np.array((x, y, z), float) - view.camera
    down, focal = math.radians(view.down), 384 / math.tan(math.radians(overlay.FIELD_OF_VIEW / 2))
    depth = ahead * math.cos(down) - up * math.sin(down)
    return 384 - focal * left / depth, view.height / 2 - focal * (up * math.cos(down) + ahead * math.sin(down)) / depth


class Geometry(unittest.TestCase):
    def test_the_cameras_are_those_of_the_plugin(self):
        header = (NATIVE / 'a380x_etacs.h').read_text(encoding='utf-8')
        self.assertEqual(float(re.search(r'#define ETACS_FOV ([\d.]+)', header)[1]), overlay.FIELD_OF_VIEW)
        poses = re.findall(r'\{(0\.), +(-?[\d.]+), +(-?[\d.]+), +(-?[\d.]+), \d+\}', header)
        heights = re.search(r'etacs_pfd_pane\[ETACS_VIEWS\] = \{\{0\., (\d+)\.\}, \{231\., (\d+)\.\}\}', header).groups()
        for (x, y, z, pitch), height, view in zip(poses, heights, (overlay.BELLY, overlay.FIN), strict=True):
            # The datarefs count from the centre of gravity of the ACF, x right, y up, z aft; the objects x left, z forward.
            np.testing.assert_allclose((float(x), float(y) + .8534, 4.8768 - float(z)), np.array(view.camera) * (-1, 1, 1), atol=.001)
            self.assertEqual((-float(pitch), int(height)), (view.down, view.height))

    def test_a_point_is_where_the_camera_sees_it(self):
        for view, spot in ((overlay.FIN, (-9., 6., 5.)), (overlay.FIN, (3., 1., 20.)), (overlay.BELLY, (.8, -4., 30.2))):
            x, y, z = spot
            picture = Small(view).paint(((x - .3, y - .3, z), (x + .3, y - .3, z), (x, y + .6, z)))
            rows, columns = np.nonzero(picture[..., 3])
            weight = picture[rows, columns, 3].astype(float)
            at = ((columns + .5) @ weight / weight.sum(), (rows + .5) @ weight / weight.sum())
            np.testing.assert_allclose(at, seen_from(view, *spot), atol=.35)

    def test_the_nearer_thing_hides_the_other(self):
        far, near = (tuple((x, y, z) for x, y in ((-40, -40), (40, -40), (0, 60))) for z in (20., 10.))
        for order in ((far, near), (near, far)):
            canvas = Small(overlay.FIN)
            for triangle in order:
                picture = canvas.paint(triangle, light=1. if triangle is near else .5)
            self.assertEqual(picture[265, 384].tolist(), [255] * 4)

    def test_what_crosses_the_camera_is_cut_and_not_folded_over(self):
        # A floor from 30 m behind the camera to the horizon: everything below the horizon, nothing above it.
        view = overlay.BELLY
        floor = [(x, -4.6, z) for x, z in ((-9e3, -8.), (9e3, -8.), (-9e3, 9e3), (9e3, 9e3))]
        picture = Small(view).paint((floor[0], floor[1], floor[2]), (floor[1], floor[3], floor[2]))
        horizon = view.height / 2 - 384 / math.tan(math.radians(39.7)) * math.tan(math.radians(view.down))
        self.assertLess(horizon, 0)                           # the belly camera does not see it at all
        self.assertTrue((picture == 255).all())
        self.assertFalse(Small(view).paint([(x, y + 4., z) for x, y, z in floor[:3]]).any())      # and nothing of a ceiling

    def test_textures_are_read_between_their_pixels_and_repeat(self):
        texture = np.zeros((2, 2, 4), np.uint8)
        texture[0, 0] = 200                                   # the upper left one, its middle at u .25, v .75
        u, v = np.array(((.25, .75), (.5, .75), (.25, .5), (0., .75), (1.25, -1.25), (.75, .75), (.25, .25))).T
        np.testing.assert_allclose(overlay.sample(texture, u, v)[:, 0], (200, 100, 100, 100, 200, 0, 0))

    def test_edges_are_smooth_and_colours_multiplied_by_alpha(self):
        picture = Small(overlay.FIN).paint(((-9, 0, 20), (9, .3, 20), (0, 14, 20)), light=.5).astype(int)
        self.assertGreater(len(np.unique(picture[..., 3])), 10)
        self.assertLessEqual(np.abs(picture[..., :3] - picture[..., 3:] / 2).max(), 1)

    def test_paint_becomes_white_and_dirt_stays(self):
        colours = np.array([[(0, 50, 80, 255), (90, 200, 220, 255), (254, 254, 254, 255), (225, 235, 240, 200), (110, 110, 112, 255), (20, 20, 20, 7)]], np.uint8)
        self.assertEqual(overlay.plain_white(colours)[0].tolist(), [[240, 240, 240, 255]] * 3 + [[240, 240, 240, 200], [110, 110, 110, 255], [20, 20, 20, 7]])

    def test_a_file_comes_back(self):
        pictures = [np.random.default_rng(seed).integers(0, 255, (531, 768, 4), np.uint8) for seed in (1, 2, 3)]
        with tempfile.TemporaryDirectory() as folder, unittest.mock.patch('sys.stdout'):
            path = Path(folder) / 'x.a3ov'
            overlay.write(path, pictures, (300, 20, 70, 40))
            back, place = overlay.read(path)
            self.assertEqual(place, (300, 20, 70, 40))
            self.assertTrue(all((back[k] == pictures[k][20:60, 300:370]).all() for k in range(3)))
            path.write_bytes(path.read_bytes()[:-1])
            self.assertRaises(ValueError, overlay.read, path)

    def test_the_used_part_keeps_an_empty_edge(self):
        pictures = [np.zeros((209, 768, 4), np.uint8) for _ in range(2)]
        pictures[0][0:9, 100] = pictures[1][5, 200] = 255
        self.assertEqual(overlay.used(pictures), (99, 0, 103, 10))
        self.assertEqual(overlay.used(pictures, across=False), (0, 0, 768, 10))


class FinishedFiles(unittest.TestCase):
    """native/avionics/etacs/, made from the aircraft with tools/etacs_overlay.py."""
    def test_sizes_places_and_premultiplied_colours(self):
        for (name, view), count in zip(BODY, (len(overlay.FLAPS), 1, len(overlay.STEERING))):
            pictures, (x, y, width, height) = overlay.read(NATIVE / 'etacs' / name)
            self.assertEqual(len(pictures), count, name)
            self.assertTrue(x + width <= 768 and y + height <= view.height and height * count <= 4096, name)
            self.assertTrue((pictures[..., :3] <= pictures[..., 3:]).all(), name)
            for picture in pictures:                          # nothing is cut off, or it ends at the edge of the pane
                for edge, free in ((picture[:, 0], x > 0), (picture[:, -1], x + width < 768), (picture[-1], y + height < view.height)):
                    self.assertFalse(free and name != 'wings.a3ov' and edge.any(), name)

    def test_the_livery_is_plain_white(self):
        for name in ('wings.a3ov', 'fuselage.a3ov'):
            pictures, _ = overlay.read(NATIVE / 'etacs' / name)
            rgb = pictures[..., :3].astype(int)
            self.assertLess((rgb.max(-1) - rgb.min(-1)).max(), 60, name)
            self.assertLess(np.mean(rgb.max(-1) - rgb.min(-1) > 24), .002, name)          # lamps and stains
        body, _ = overlay.read(NATIVE / 'etacs/fuselage.a3ov')
        inside = body[0][body[0][..., 3] == 255][:, :3].mean(-1)
        self.assertGreater(np.percentile(inside, 10), 130)
        self.assertGreater(np.median(inside), 215)

    def test_neighbours_in_the_file_do_not_shine_through(self):
        # The pictures lie one below the other in a texture: at an edge the next one is half visible. There the wings must
        # be empty or behind the fuselage; the nose gear only ends at the top, which is the edge of the display.
        wings, (_, top, _, height) = overlay.read(NATIVE / 'etacs/wings.a3ov')
        body, (left, first, width, _) = overlay.read(NATIVE / 'etacs/fuselage.a3ov')
        for row in (0, -1):
            hidden = np.zeros(768, bool)
            hidden[left:left + width] = body[0][top - first + (height - 1 if row else 0)][:, 3] > 0
            self.assertFalse(wings[:, row, ~hidden, 3].any())
        gear, (_, y, _, _) = overlay.read(NATIVE / 'etacs/nose_gear.a3ov')
        self.assertEqual(y, 0)
        self.assertFalse(gear[:, -1].any())

    def test_flaps_and_wheels_move_the_right_way(self):
        wings, _ = overlay.read(NATIVE / 'etacs/wings.a3ov')
        lowest = [int(np.flatnonzero(picture[:, 200, 3])[-1]) for picture in wings]
        self.assertEqual(lowest, sorted(lowest))
        self.assertGreater(lowest[-1], lowest[0] + 10)
        gear, (x, _, width, _) = overlay.read(NATIVE / 'etacs/nose_gear.a3ov')
        self.assertLess(abs(x + width / 2 - 384), 2)
        light = gear[..., :3].sum(-1).astype(float)
        columns = np.arange(width) - (width - 1) / 2
        # Turned to the right, the bright rim of the right wheel looks at the camera; to the left that of the left wheel.
        side = [(light[k, 60:] > 330).sum(0) @ columns for k in range(len(gear))]
        self.assertTrue(side[-6] > 0 > side[5], (side[5], side[-6]))
        for turned in range(1, 15):                           # the two sides are like mirror images
            a, b = gear[14 + turned][..., 3] > 128, gear[14 - turned][:, ::-1, 3] > 128
            self.assertLess((a != b).mean(), .03, turned)

    def test_a_look_at_them(self):
        with tempfile.TemporaryDirectory() as folder:
            overlay.main(['--show', str(NATIVE / 'etacs'), f'{folder}/look.png'])
            with Image.open(f'{folder}/look.png') as picture:
                self.assertEqual(picture.size, (768, 2 * 531 + 209))


if __name__ == '__main__':
    unittest.main()
