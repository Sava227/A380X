# SPDX-License-Identifier: GPL-3.0-or-later
"""Reads an OBJ8 file for the tests in this folder: is it whole, and where does every triangle stand at given dataref values?"""
import numpy as np


def rotation(axis, degrees):
    a = np.asarray(axis, float); a = a / np.linalg.norm(a); t = np.radians(degrees)
    k = np.array([[0, -a[2], a[1]], [a[2], 0, -a[0]], [-a[1], a[0], 0]]); m = np.eye(4)
    m[:3, :3] = np.eye(3) + np.sin(t) * k + (1 - np.cos(t)) * k @ k
    return m


def shift(v):
    m = np.eye(4); m[:3, 3] = v
    return m


class Obj8:
    def __init__(self, path):
        self.vertices, self.indices, self.commands, self.head = [], [], [], {}
        with open(path, encoding='ascii') as f: lines = f.read().splitlines()
        for line in lines:
            p = line.split()
            if not p or p[0].startswith('#'): continue
            if p[0] == 'VT': self.vertices.append([float(x) for x in p[1:9]])
            elif p[0] in ('IDX', 'IDX10'): self.indices += [int(x) for x in p[1:]]
            elif p[0].startswith(('TEXTURE', 'GLOBAL', 'POINT', 'NORMAL')): self.head[p[0]] = p[1:]
            else: self.commands.append(p)
        self.vertices = np.array(self.vertices); self.indices = np.array(self.indices)

    def faults(self):
        """What a reader of the file would stumble over."""
        out, depth, end, count = [], 0, 0, self.head['POINT_COUNTS']
        if len(self.vertices) != int(count[0]) or len(self.indices) != int(count[3]): out.append('POINT_COUNTS')
        if self.indices.min() < 0 or self.indices.max() >= len(self.vertices): out.append('index')
        if not np.isfinite(self.vertices).all(): out.append('number')
        if self.vertices[:, 6:].min() < -0.001 or self.vertices[:, 6:].max() > 1.001: out.append('picture')
        for p in self.commands:
            if p[0] == 'ANIM_begin': depth += 1
            elif p[0] == 'ANIM_end': depth -= 1
            elif p[0] == 'ATTR_LOD' and depth: out.append('LOD in an animation')
            elif p[0] == 'TRIS':
                if int(p[1]) != end or int(p[2]) % 3: out.append('TRIS')
                end = int(p[1]) + int(p[2])
            if depth < 0: out.append('ANIM_end')
        return out + (['ANIM_begin'] if depth else []) + (['TRIS end'] if end != len(self.indices) else [])

    def lights(self): return {p[1] for p in self.commands if p[0].startswith('LIGHT')}
    def levels(self): return [(float(p[1]), float(p[2])) for p in self.commands if p[0] == 'ATTR_LOD']

    def refs(self):
        return {w for p in self.commands for w in p if w.startswith(('a380x/', 'sim/'))}

    def draw(self, values, distance=10.0):
        """[(corners of the triangles n x 3 x 3, datarefs that move them)] as drawn at `distance`"""
        m, hidden, refs, stack, out, level, i = np.eye(4), False, (), [], [], None, 0

        def at(keys, name):
            v = values[name]; xs = [k for k, _ in keys]
            return np.array([np.interp(v, xs, [y[j] for _, y in keys]) for j in range(len(keys[0][1]))])
        while i < len(self.commands):
            p = self.commands[i]; k = p[0]
            if k == 'ATTR_LOD': level = float(p[1]), float(p[2])
            elif k == 'ANIM_begin': stack.append((m, hidden, refs))
            elif k == 'ANIM_end': m, hidden, refs = stack.pop()
            elif k == 'ANIM_trans': m = m @ shift([float(x) for x in p[1:4]])      # the kit only writes fixed ones
            elif k in ('ANIM_trans_begin', 'ANIM_rotate_begin'):
                keys, i = [], i + 1
                while not self.commands[i][0].endswith('_end'):
                    q = self.commands[i]; i += 1
                    if q[0].endswith('_key'): keys.append((float(q[1]), [float(x) for x in q[2:]]))
                v = at(keys, p[-1]); m = m @ (shift(v) if k == 'ANIM_trans_begin' else rotation([float(x) for x in p[1:4]], v[0])); refs += (p[-1],)
            elif k in ('ANIM_hide', 'ANIM_show'):
                if float(p[1]) <= values[p[3]] <= float(p[2]): hidden = k == 'ANIM_hide'
            elif k == 'TRIS' and not hidden and (level is None or level[0] <= distance < level[1]):
                t = self.vertices[self.indices[int(p[1]):int(p[1]) + int(p[2])], :3]
                out.append(((t @ m[:3, :3].T + m[:3, 3]).reshape(-1, 3, 3), refs))
            i += 1
        return out
