#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Draw our own aircraft as the two taxi cameras see it (docs/TAXI_CAMERA.md).

X-Plane's camera instrument shows the world without the aircraft it sits on, so the plugin lays these pictures over it:
from the fin the fuselage and, below it, the wings in nine flap positions; from the belly the nose gear in 29 steering
angles. They come from the aircraft's own objects and textures, its painted livery turned into plain white paint.

  etacs_overlay.py <aircraft folder> <output folder>      writes wings.a3ov, fuselage.a3ov and nose_gear.a3ov
  etacs_overlay.py --show <folder with these files> <picture.png>      to look at them

The finished files live in native/avionics/etacs/ and go to plugins/A380XAvionics/etacs/ of the aircraft. Make them again
after a change of the model; it takes about a minute.
"""
from __future__ import annotations

import argparse
import math
import struct
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
from typing import NamedTuple

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'blender'))
from obj8_preview import load_obj8  # noqa: E402

WIDTH = 768                                     # a pixel is a PFD unit, about as sharp as the camera's own picture
FIELD_OF_VIEW = 79.4
SAMPLES = 4                                     # across and down in every pixel
NEAR = 1.                                       # metres: closer things are not drawn


class View(NamedTuple):
    """A camera of etacs_pose in native/avionics/a380x_etacs.h: metres in the axes of the aircraft's objects (x left,
    y up, z forward), degrees down, and the height of its pane."""
    camera: tuple
    down: float
    height: int


FIN = View((0., 15., -27.35), 34.6, 531)
BELLY = View((0., -1.71, 22.), 17.1, 209)
FUSELAGE = ('fuselage/a380x_accessories', 'fuselage/a380x_fuse1', 'fuselage/a380x_fuse2', 'fuselage/a380x_fuse3')
WINGS = ('wings/a380x_wing1', 'wings/a380x_wing2', 'wings/a380x_wing1_2', 'wings/a380x_wing2_2',
         'wings/a380x_eng_lh', 'wings/a380x_eng_rh', 'wings/a380x_pylons')
NOSE_GEAR = ('gear-nose/gear_nose_a380_exterior_nlg', 'gear-nose/gear_nose_a380_exterior_tyres')
PAINTED = ('a380x_fuse', 'a380x_eng_')          # these carry the livery

# Flaps and slats (a380x/xp12/flaps/flap_anim_ratio, slat_anim_ratio) in equal steps of the flaps, as the plugin counts
# them: on the way out, then where they rest in 1+F, 2, 3 and FULL (a380x_flaps_demand_fppu).
FLAPS = ((0., 0.), (.125, .15), (.25, .3), (.375, .45), (.5, .6), (.636, .875), (.765, .875), (.878, 1.), (1., 1.))
STEERING = tuple(range(-70, 71, 5))             # degrees to the right
STRUT = .11                                     # metres: so far in, the tyres stand on the ground

SUN = np.array((.35, .86, -.36)) / math.sqrt(.35 ** 2 + .86 ** 2 + .36 ** 2)
AMBIENT = .55


def plain_white(rgba):
    """All paint, coloured or bright, becomes the same white; dirt, windows and door edges, dark and grey, stay."""
    rgb = rgba[..., :3].astype(np.float32)
    high, low = rgb.max(-1), rgb.min(-1)
    grey = rgb @ np.array((.3, .59, .11), np.float32)
    paint = np.clip(np.maximum(((high - low) / np.maximum(high, 1.) - .05) / .08, (grey - 180.) / 40.), 0., 1.)
    out = rgba.copy()
    out[..., :3] = np.rint(grey + (240. - grey) * paint)[..., None]
    return out


class Mesh:
    """An object of the aircraft, its animations at the given values."""
    def __init__(self, path, values, reduce):
        obj = load_obj8(path, values=values)
        with open(path) as stream:
            self.normals = np.array([line.split()[4:7] for line in stream if line.startswith('VT')], float)
        self.points = np.frombuffer(obj.positions, float).reshape(-1, 3)
        self.uv = np.frombuffer(obj.uv, float).reshape(-1, 2)
        self.indices = np.frombuffer(obj.indices, np.uint32).astype(int)
        self.draws = obj.draws
        if path.stem == 'a380x_fuse3':          # the skin under the fin is flat: light it as the round crown beside it
            x, y, z = self.points.T
            skin = (np.abs(x) < 1.02) & (y > 5.4) & (z < -18.) & (self.normals[:, 1] > .8)
            self.normals[skin, 0] = x[skin] * np.interp(z[skin], (-25., -19.), (.5, .35))
            self.normals[skin, 1] = np.sqrt(1. - self.normals[skin, 0] ** 2 - self.normals[skin, 2] ** 2)
        image = Image.open((path.parent / obj.texture).resolve()).convert('RGBA')
        self.texture = np.asarray(image.reduce(reduce) if min(image.size) > 1000 else image)
        if path.name.startswith(PAINTED):
            self.texture = plain_white(self.texture)

    def triangles(self):
        """For every draw call: corners, light and texture coordinates of its triangles."""
        for draw in self.draws:
            matrix = np.array(draw.matrix).reshape(4, 4)
            corner = self.indices[draw.start:draw.start + draw.count].reshape(-1, 3)
            normal = self.normals[corner] @ matrix[:3, :3].T
            normal /= np.maximum(np.linalg.norm(normal, axis=-1, keepdims=True), 1e-9)
            light = AMBIENT * (.775 + .225 * normal[..., 1]) + (1 - AMBIENT) * np.maximum(normal @ SUN, 0.)
            yield self.points[corner] @ matrix[:3, :3].T + matrix[:3, 3], light, self.uv[corner]


def sample(texture, u, v):
    """Bilinear, repeating; v counts from the bottom as in OBJ8."""
    height, width = texture.shape[:2]
    x, y = (u % 1.) * width - .5, (1. - v % 1.) * height - .5
    x0, y0 = np.floor(x).astype(int), np.floor(y).astype(int)
    fx, fy = (x - x0)[:, None], (y - y0)[:, None]
    row, below, x1 = y0 % height, (y0 + 1) % height, (x0 + 1) % width
    x0 %= width
    return ((texture[row, x0] * (1 - fx) + texture[row, x1] * fx) * (1 - fy)
            + (texture[below, x0] * (1 - fx) + texture[below, x1] * fx) * fy)


def clip_near(corners):
    """Triangles (n, 3, values), the third value the depth: only what lies in front of the camera."""
    front = corners[..., 2] > NEAR
    parts = [corners[front.all(1)]]
    for count in (1, 2):                        # corners in front: one leaves a triangle, two a quadrangle
        some = corners[front.sum(1) == count]
        odd = np.argmax(front[front.sum(1) == count] == (count == 1), 1)        # the corner that is alone, first
        a, b, c = np.moveaxis(np.take_along_axis(some, ((odd[:, None] + np.arange(3)) % 3)[..., None], 1), 1, 0)
        ab, ac = (a + (to - a) * ((NEAR - a[:, 2:3]) / (to[:, 2:3] - a[:, 2:3])) for to in (b, c))
        parts += [np.stack((a, ab, ac), 1)] if count == 1 else [np.stack((ab, b, c), 1), np.stack((ab, c, ac), 1)]
    return np.concatenate(parts)


class Canvas:
    """A z-buffered picture of a view."""
    def __init__(self, view):
        self.view, self.width, self.height = view, WIDTH * SAMPLES, view.height * SAMPLES
        self.focal = self.width / 2 / math.tan(math.radians(FIELD_OF_VIEW / 2))
        self.colour = np.zeros((self.height * self.width, 3), np.float32)
        self.depth = np.full(self.height * self.width, np.inf, np.float32)

    def draw(self, points, light, uv, texture):
        q, down = points - np.array(self.view.camera), math.radians(self.view.down)
        c, s = math.cos(down), math.sin(down)
        v = clip_near(np.stack((-q[..., 0], q[..., 1] * c + q[..., 2] * s, q[..., 2] * c - q[..., 1] * s, light, uv[..., 0], uv[..., 1]), -1))
        near = 1. / v[..., 2]
        x, y = self.width / 2 + self.focal * v[..., 0] * near, self.height / 2 - self.focal * v[..., 1] * near
        area = (x[:, 1] - x[:, 0]) * (y[:, 2] - y[:, 0]) - (x[:, 2] - x[:, 0]) * (y[:, 1] - y[:, 0])
        left, right = (np.clip(edge, 0, self.width).astype(int) for edge in (np.floor(x.min(1) - .5), np.ceil(x.max(1) + .5)))
        top, bottom = (np.clip(edge, 0, self.height).astype(int) for edge in (np.floor(y.min(1) - .5), np.ceil(y.max(1) + .5)))
        size = (right - left) * (bottom - top)
        seen = np.flatnonzero((size > 0) & (np.abs(area) > 1e-9))
        ends, start = np.cumsum(size[seen]), 0
        while start < len(seen):                # some triangles at a time, all pixels of their frames at once
            stop = max(start + 1, int(np.searchsorted(ends, (ends[start - 1] if start else 0) + 3_000_000)))
            some = seen[start:stop]
            start = stop
            t = np.repeat(some, size[some])
            k = np.arange(len(t)) - np.repeat(np.cumsum(size[some]) - size[some], size[some])
            wide = (right - left)[t]
            px, py = left[t] + k % wide, top[t] + k // wide
            dx, dy = x[t] - (px + .5)[:, None], y[t] - (py + .5)[:, None]
            a = (dx[:, 1] * dy[:, 2] - dx[:, 2] * dy[:, 1]) / area[t]
            b = (dx[:, 2] * dy[:, 0] - dx[:, 0] * dy[:, 2]) / area[t]
            inside = (a >= 0) & (b >= 0) & (a + b <= 1)
            t, a, b, pixel = t[inside], a[inside], b[inside], (py * self.width + px)[inside]
            share = np.stack((a, b, 1 - a - b), 1) * near[t]
            depth = 1. / share.sum(1)
            shade, u, w = np.einsum('ij,ijk,i->ki', share, v[t][:, :, 3:], depth)
            rgba = sample(texture, u, w)
            solid = rgba[:, 3] >= 128
            pixel, depth, rgb = pixel[solid], depth[solid].astype(np.float32), rgba[solid, :3] * shade[solid, None]
            np.minimum.at(self.depth, pixel, depth)
            first = self.depth[pixel] == depth
            self.colour[pixel[first]] = rgb[first]

    def picture(self):
        """RGBA rows from the top, the colours multiplied by alpha."""
        shape = (self.view.height, SAMPLES, WIDTH, SAMPLES)
        out = np.empty((self.view.height, WIDTH, 4))
        out[..., :3] = self.colour.reshape(*shape, 3).mean((1, 3))
        out[..., 3] = 255. * np.isfinite(self.depth).reshape(shape).mean((1, 3))
        return np.clip(np.rint(out), 0, 255).astype(np.uint8)


def render(job):
    """One picture: the aircraft folder, a view, objects of the aircraft and the values of their animations."""
    aircraft, view, names, values, reduce = job
    canvas = Canvas(view)
    for name in names:
        mesh = Mesh(aircraft / 'objects/exterior' / f'{name}.obj', values, reduce)
        for points, light, uv in mesh.triangles():
            canvas.draw(points, light, uv, mesh.texture)
    return canvas.picture()


def used(pictures, across=True):
    """The part of the pane with something in any of the pictures, one empty pixel around it: x, y, width, height."""
    alpha = np.max([picture[..., 3] for picture in pictures], 0)
    rows, columns = np.flatnonzero(alpha.any(1)), np.flatnonzero(alpha.any(0))
    top, bottom = max(rows[0] - 1, 0), min(rows[-1] + 2, alpha.shape[0])
    left, right = (max(columns[0] - 1, 0), min(columns[-1] + 2, alpha.shape[1])) if across else (0, alpha.shape[1])
    return int(left), int(top), int(right - left), int(bottom - top)


def write(path, pictures, place):
    """For a380x_etacs_overlay_read: "A3OV", width, height, number of pictures, their place in the pane, the pictures."""
    x, y, width, height = place
    data = struct.pack('<4s5I', b'A3OV', width, height, len(pictures), x, y)
    path.write_bytes(data + b''.join(picture[y:y + height, x:x + width].tobytes() for picture in pictures))
    print(f'{path.name}: {len(pictures)} x {width} x {height} pixels at {x}, {y}; {path.stat().st_size / 1e6:.1f} MB')


def read(path):
    data = path.read_bytes()
    magic, width, height, count, x, y = struct.unpack('<4s5I', data[:24])
    if magic != b'A3OV' or len(data) != 24 + 4 * width * height * count:
        raise ValueError(f'{path} is damaged')
    return np.frombuffer(data, np.uint8, offset=24).reshape(count, height, width, 4), (x, y, width, height)


def make(aircraft, output):
    gear = {f'sim/flightmodel2/gear/deploy_ratio[{leg}]': 1. for leg in range(5)}
    strut = {**gear, 'sim/flightmodel2/gear/tire_vertical_deflection_mtr[0]': STRUT}
    flaps = [{'a380x/xp12/flaps/flap_anim_ratio': flap, 'a380x/xp12/flaps/slat_anim_ratio': slat} for flap, slat in FLAPS]
    # The fuselage is in the pictures of the wings too, so that no gap can open between the two.
    jobs = ([(aircraft, FIN, FUSELAGE, gear, 4), (aircraft, FIN, WINGS, flaps[0], 4), (aircraft, FIN, WINGS, flaps[-1], 4)]
            + [(aircraft, FIN, FUSELAGE + WINGS, position, 4) for position in flaps]
            + [(aircraft, BELLY, NOSE_GEAR, {**strut, 'a380x/xp12/gear/steer_vis_deg[0]': float(angle)}, 2) for angle in STEERING])
    with ProcessPoolExecutor(6) as pool:
        fuselage, up, full, *rest = pool.map(render, jobs)
    output.mkdir(parents=True, exist_ok=True)
    write(output / 'wings.a3ov', rest[:len(FLAPS)], used((up, full), across=False))
    write(output / 'fuselage.a3ov', [fuselage], used([fuselage]))
    write(output / 'nose_gear.a3ov', rest[len(FLAPS):], used(rest[len(FLAPS):]))


def show(folder, picture):
    """Flaps up and full from the fin, five angles of the nose wheels from the belly, on the grey of a taxiway."""
    def over(canvas, name, number, left=0, top=0):
        pictures, (x, y, width, height) = read(folder / name)
        part = canvas[top + y:top + y + height, left + x:left + x + width]
        part[:] = pictures[number][..., :3] + part * (1. - pictures[number][..., 3:] / 255.)
    canvas = np.full((FIN.height * 2 + BELLY.height, WIDTH, 3), (104., 106., 112.))
    for row, number in enumerate((0, len(FLAPS) - 1)):
        over(canvas, 'wings.a3ov', number, top=row * FIN.height)
        over(canvas, 'fuselage.a3ov', 0, top=row * FIN.height)
    for column, angle in enumerate((-70, -35, 0, 35, 70)):
        over(canvas, 'nose_gear.a3ov', STEERING.index(angle), left=(column - 2) * 150, top=2 * FIN.height)
    Image.fromarray(np.clip(np.rint(canvas), 0, 255).astype(np.uint8)).save(picture)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--show', action='store_true', help='make a picture of finished files')
    parser.add_argument('source', type=Path, help='the aircraft folder; with --show the folder of the files')
    parser.add_argument('output', type=Path, help='the folder for the files; with --show the picture')
    args = parser.parse_args(argv)
    (show if args.show else make)(args.source, args.output)


if __name__ == '__main__':
    main()
