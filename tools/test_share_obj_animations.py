#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""share_obj_animations.py: small cases, deliberate damage, every fault found so far, and random objects, all compared by
an interpreter of its own (written from the OBJ8 rules, not from the tool). Real objects, converted in memory only:

    test_share_obj_animations.py --aircraft <aircraft>            the 18 objects the tool converts
    test_share_obj_animations.py <file.obj or folder> [...]
"""
import contextlib
import io
import os
import random
import re
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import share_obj_animations as tool
from validate_aircraft import cockpit_region_quad_bounds

# ---- the interpreter: plays an object for many values of every dataref at once
DATA = ('VT', 'VLINE', 'VLIGHT', 'IDX', 'IDX10')
# attribute -> the part of the state it sets; one that is not here is a part of its own
STATE = {'ATTR_' + word: words.split()[0] for words in (
    'blend no_blend shadow_blend', 'hard hard_deck no_hard', 'light_level light_level_reset', 'draped no_draped',
    'cockpit no_cockpit cockpit_region cockpit_device cockpit_lit_only', 'solid_camera no_solid_camera', 'cull no_cull',
    'draw_enable draw_disable', 'shadow no_shadow', 'depth no_depth', 'shade_flat shade_smooth', 'hud_glass hud_reset')
    for word in words.split()}
REFINE = ('ATTR_manip_wheel', 'ATTR_manip_keyframe', 'ATTR_axis_detented', 'ATTR_axis_detent_range')      # of the manipulator before
MOVES = ('ANIM_trans', 'ANIM_rotate', 'ANIM_trans_begin', 'ANIM_rotate_begin')


def commands(data):
    """bytes -> (table and header lines, [words of every command]); only blanks, tabs and line ends part words"""
    head, body = [], []
    for line in data.decode('latin-1').split('\n'):
        words = [w for w in re.split('[ \t\r]+', line) if w]
        if words and words[0][0] != '#':
            (body if body or re.match('ANIM_|ATTR_|TRIS|LINES|LIGHT|MAGNET|EMITTER|SMOKE|IF', words[0]) else head).append(words)
    return head, body


def marks(body):
    """every dataref with the values at which something changes"""
    out, name = {}, None
    for w in body:
        if w[0] in ('ANIM_trans', 'ANIM_rotate'):
            k = 7 if w[0] == 'ANIM_trans' else 6
            if len(w) > k + 2:
                out.setdefault(w[k + 2], set()).update(map(float, w[k:k + 2]))
        elif w[0] in ('ANIM_show', 'ANIM_hide'):
            out.setdefault(w[3], set()).update(map(float, w[1:3]))
        elif w[0] in MOVES:
            name = w[-1]
            out.setdefault(name, set())
        elif w[0] in ('ANIM_trans_key', 'ANIM_rotate_key', 'ANIM_keyframe_loop') and name:
            out[name].add(float(w[1]))
    return out


def choose(found, rounds, rng):
    """for every dataref: each limit and just beside it, between them, far outside, then random values"""
    values = {}
    for name in sorted(found):
        m = sorted(found[name]) or [0.0]
        span = max(m[-1] - m[0], 1.0)
        some = [0.0, 1e6, -1e6] + [v for a in m for v in (a, np.nextafter(a, -np.inf), np.nextafter(a, np.inf))]
        some += [rng.uniform(a, b) for a, b in zip(m, m[1:])]
        rng.shuffle(some)
        values[name] = np.array([some[i] if i < len(some) else rng.uniform(m[0] - span, m[-1] + span) for i in range(rounds)])
    return values


def table(keys, v, loop):
    """keys: [[value, numbers...]]; past the ends the slope of the outer pair goes on, as in X-Plane"""
    keys = np.array(keys, float)
    v = np.mod(v, loop) if loop else v
    if len(keys) < 2:
        return np.repeat(keys[:, 1:], len(v), 0) if len(keys) else np.zeros((len(v), 3))
    i = np.clip(np.searchsorted(keys[:, 0], v) - 1, 0, len(keys) - 2)
    a, b = keys[i], keys[i + 1]
    step = b[:, 0] - a[:, 0]
    t = np.where(step == 0, v >= b[:, 0], (v - a[:, 0]) / np.where(step == 0, 1, step))
    return a[:, 1:] + (b - a)[:, 1:] * t[:, None]


def matrix(axis, p):
    """a movement by p, or a turn by p degrees around the axis; one matrix for every value"""
    m = np.zeros((len(p), 4, 4)) + np.eye(4)
    if axis is None:
        m[:, :3, 3] = p[:, :3]
        return m
    n = np.linalg.norm(axis)
    if n:
        x, y, z = axis / n
        k = np.array([[0, -z, y], [z, 0, -x], [-y, x, 0]])
        r = np.radians(p[:, 0])[:, None, None]
        m[:, :3, :3] = np.eye(3) + np.sin(r) * k + (1 - np.cos(r)) * (k @ k)
    return m


def play(body, values):
    """[(what, first, count, frame, seen, state, manipulator, LOD, conditions)] in drawing order. seen holds three readings of
    hide and show, because the format's description leaves room: a show brings back what the group around it has hidden; it
    does not; what was hidden once stays hidden. Attributes stay in force after ANIM_end."""
    rounds = len(next(iter(values.values()), [0]))
    value = lambda name: values.setdefault(name, np.zeros(rounds))
    yes = np.ones(rounds, bool)
    m, seen, above = np.zeros((rounds, 4, 4)) + np.eye(4), (yes, yes, yes), yes
    state, manip, lod, conditions, stack, out, cache = {}, (), (), (), [], [], {}
    i = 0
    while i < len(body):
        w = body[i]
        k = w[0]
        if k == 'ANIM_begin':
            stack.append((m, seen, above))
            above = above & seen[1]
            seen = (seen[0], yes, seen[2])
        elif k == 'ANIM_end':
            m, seen, above = stack.pop()
        elif k in MOVES:
            j, loop, keys = i, 0, []
            if k.endswith('_begin'):
                while not body[j][0].endswith('_end'):
                    j += 1
                    if body[j][0].endswith('_key'):
                        keys.append(body[j][1:])
                    elif body[j][0] == 'ANIM_keyframe_loop':
                        loop = float(body[j][1])
                axis, name = None if 'trans' in k else w[1:4], w[-1]
            elif k == 'ANIM_trans':
                axis, name = None, w[9] if len(w) > 9 else 'none'
                keys = [w[7:8] + w[1:4], w[8:9] + w[4:7]] if len(w) > 8 and float(w[7]) != float(w[8]) else [['0'] + w[1:4]]
            else:
                axis, name = w[1:4], w[8] if len(w) > 8 else 'none'
                keys = [w[6:7] + w[4:5], w[7:8] + w[5:6]] if len(w) > 7 and float(w[6]) != float(w[7]) else [['0'] + w[4:5]]
            if j + 1 < len(body) and body[j + 1][0] == 'ANIM_keyframe_loop':
                j += 1
                loop = float(body[j][1])
            step = repr((axis, name, keys, loop))
            if step not in cache:
                cache[step] = matrix(None if axis is None else np.array(axis, float), table(keys, value(name), loop))
            m = m @ cache[step]
            i = j
        elif k in ('ANIM_hide', 'ANIM_show'):
            loop = float(body[i + 1][1]) if i + 1 < len(body) and body[i + 1][0] == 'ANIM_keyframe_loop' else 0
            v = np.mod(value(w[3]), loop) if loop else value(w[3])
            hit = (v >= float(w[1])) & (v <= float(w[2]))
            show = k == 'ANIM_show'
            seen = (np.where(hit, show, seen[0]), np.where(hit, show, seen[1]), seen[2] & (~hit | show))
        elif k == 'ANIM_keyframe_loop':
            pass                                     # read with the animation it belongs to
        elif k == 'IF':
            conditions += (tuple(w),)
        elif k == 'ENDIF':
            conditions = conditions[:-1]
        elif k == 'ATTR_LOD':
            lod = tuple(w)
            out.append((' '.join(w), 0, 1, m, (yes,) * 3, (), (), lod, conditions))
        elif k.startswith('ATTR_manip_') and k not in REFINE:
            manip = () if k == 'ATTR_manip_none' else ((' '.join(w), m, seen[0]),)
        elif k in REFINE:
            manip += ((' '.join(w), m, seen[0]),)
        elif k.startswith('ATTR_'):
            state[STATE.get(k, k)] = ' '.join(w)
        else:                                        # drawn or placed: triangles, lines, lights, smoke, magnets, emitters
            what, first, size = (k, int(w[1]), int(w[2])) if k == 'TRIS' else (' '.join(w), 0, 1)
            if size:
                out.append((what, first, size, m, (seen[0], above & seen[1], seen[2]), tuple(sorted(state.items())), manip, lod, conditions))
        i += 1
    if stack:
        raise ValueError('ANIM_begin without ANIM_end')
    return out + [('end', 0, 1, m, (yes,) * 3, tuple(sorted(state.items())), manip, lod, conditions)]


def differs(before, after, rounds=64, seed=1):
    """'' or the first difference between two objects (bytes): tables, order, position, visibility, attributes, manipulators"""
    (head_a, a), (head_b, b) = commands(before), commands(after)
    if head_a != head_b:
        return 'header or tables'
    found = marks(a)
    if set(marks(b)) - set(found):
        return 'another dataref'
    values = choose(found, max(rounds, 8 + 4 * max(map(len, found.values()), default=0)), random.Random(seed))
    a, b = play(a, dict(values)), play(b, dict(values))
    i = j = used_a = used_b = 0
    checked = set()
    while i < len(a) and j < len(b):
        x, y = a[i], b[j]
        if x[0] != y[0] or x[1] + used_a != y[1] + used_b:
            return 'order: %s %d, %s %d' % (x[0], x[1] + used_a, y[0], y[1] + used_b)
        if (i, j) not in checked:
            checked.add((i, j))
            if not np.array_equal(x[3], y[3]):
                return 'position of %s %d' % x[:2]
            if not all(map(np.array_equal, x[4], y[4])):
                return 'visibility of %s %d' % x[:2]
            if x[5] != y[5]:
                return 'attributes of %s %d: %s' % (*x[:2], sorted(set(x[5]) ^ set(y[5])))
            if len(x[6]) != len(y[6]) or any(p[0] != q[0] or not np.array_equal(p[1], q[1]) or not np.array_equal(p[2], q[2])
                                             for p, q in zip(x[6], y[6])):
                return 'manipulator of %s %d' % x[:2]
            if x[7:] != y[7:]:
                return 'LOD or condition of %s %d' % x[:2]
        step = min(x[2] - used_a, y[2] - used_b)     # one run of triangles may be two in the other file
        used_a, used_b = used_a + step, used_b + step
        if used_a == x[2]:
            i, used_a = i + 1, 0
        if used_b == y[2]:
            j, used_b = j + 1, 0
    return '' if i == len(a) and j == len(b) else 'one of them draws more'


# ---- small objects
HEAD = ['A\n', '800\n', 'OBJ\n', '\n', 'VT\t0 0 0 0 0 1 0 0\n', 'IDX\t0\n']
T1 = ['ANIM_trans_begin\ttable\n', 'ANIM_trans_key\t0\t0 0 0\n', 'ANIM_trans_key\t1\t0 0.5 0\n', 'ANIM_trans_end\n']
T2 = ['ANIM_rotate_begin\t1 0 0\tseat\n', 'ANIM_rotate_key\t0\t0\n', 'ANIM_rotate_key\t1\t40\n', 'ANIM_rotate_end\n']
T3 = ['ANIM_trans\t0 0 0 0 0 1 0 1 slide\n']
ZERO = ['ANIM_trans\t0 0 0 0 0 0 0 1 nothing\n']
HIDE, SHOW = ['ANIM_hide\t0 0.5 door\n'], ['ANIM_show\t0.4 1 lamp\n']


def group(*parts):
    return ['ANIM_begin\n'] + sum(parts, []) + ['ANIM_end\n']


def tris(a, b):
    return ['TRIS\t%d %d\n' % (a, b)]


def notes(lines):
    return sorted(x.strip() for x in lines if x.lstrip().startswith('#'))


class Case(unittest.TestCase):
    def convert(self, body, saves=None):
        """The new command lines; the picture is compared, a second run and the comments too."""
        old = HEAD + body
        new, before, after = tool.improve(old)
        self.assertEqual(differs(''.join(old).encode('ascii', 'surrogateescape'), ''.join(new).encode('ascii', 'surrogateescape')), '')
        self.assertEqual(new[:len(HEAD)], HEAD)
        self.assertEqual(notes(new), notes(old))
        self.assertEqual(tool.improve(new)[0], new, 'a second run changes the file again')
        if saves is not None:
            self.assertEqual((before[0], after[0]), saves)
        self.after = after
        return new[len(HEAD):]


class SmallCases(Case):
    def test_shared_empty_and_still(self):
        # a shared table, one part with an animation of its own, an empty group, an animation that never moves
        self.convert(group(T1, tris(0, 3)) + group(T1, T2, tris(3, 3)) + group(T1, T2) + group(ZERO, tris(6, 3)) + group(T1, tris(9, 3)), (7, 3))
        self.assertEqual(self.after[1], 3)

    def test_nothing_crosses_an_attribute(self):
        new = self.convert(group(T1, tris(0, 3)) + ['ATTR_light_level\t0 1 lamp\n'] + group(T1, tris(3, 3)) + group(T1, ['ATTR_manip_none\n']))
        self.assertEqual(self.after[0], 2)
        self.assertIn('ATTR_light_level\t0 1 lamp\n', new)

    def test_hides_are_shared_and_parts_joined(self):
        self.convert(group(HIDE, tris(0, 3)) + ['# a comment\n'] + group(HIDE, tris(3, 3)) + group(HIDE, T1, tris(6, 3)))
        self.assertEqual((self.after[0], self.after[2]), (2, 2))

    def test_animation_behind_the_last_part(self):
        # it does nothing; one between two parts moves the second only
        self.convert(group(T1, tris(0, 3), T2, tris(3, 3), T1), (3, 2))

    def test_light_manipulator_and_condition(self):
        # a group with nothing but a light, a drag axis in a moving frame, triangles that only some settings draw
        self.convert(group(T1, ['LIGHT_NAMED\tairplane_beacon 0 1 0\n']) + group(T1, T2, ['ATTR_manip_drag_axis\thand 1 0 0 0 1 seat Seat\n'], tris(0, 3),
                     ['ATTR_manip_none\n']) + ['IF GLOBAL_LIGHTING\n'] + group(T1, tris(3, 3)) + ['ENDIF\n', 'ATTR_LOD\t0 100\n'] + group(T1, tris(3, 3)), (5, 4))

    def test_what_cannot_be_read_is_refused(self):
        for bad in (['ANIM_end\n'], ['ANIM_begin\n'], group(['ANIM_new 1\n']), group(T1[:2]), group(T1[:1] + tris(0, 3) + T1[1:]),
                    group(['ANIM_rotate 1 0 0 x 0 0 1 seat\n'], tris(0, 3)), group(['ANIM_trans 0 0\n'], tris(0, 3)), ['TRIS\ta b\n']):
            with self.assertRaises((ValueError, IndexError), msg=bad):
                tool.improve(HEAD + bad)


class Faults(Case):
    """Mistakes of the first version, each shown on 23 Dec 2026."""

    def test_displays_stay_as_they_are(self):
        # validate_aircraft.py found no PFD and ND any more: two screens behind one hide had become one TRIS of twelve
        quad = ['VT\t0 0 0 0 0 1 %s\n' % uv for uv in ('0 0', '0 .5', '.5 .5', '.5 0', '.5 .5', '.5 1', '1 1', '1 .5')]
        head = quad + ['IDX\t%d\n' % i for i in (0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7)]
        body = (['ATTR_cockpit_region\t0\n'] + tris(0, 6) + tris(6, 6) + group(HIDE, tris(0, 6)) + ['# marker\n'] + group(HIDE, tris(6, 6))
                + ['ATTR_no_cockpit\n'] + group(['ATTR_cockpit_device\tpfd 1 0 1\n'], tris(0, 6), ['ATTR_no_cockpit\n']) + group(HIDE, tris(0, 6)) + group(HIDE, tris(6, 6)))
        new = tool.improve(HEAD[:4] + head + body)[0]
        self.assertEqual(new, HEAD[:4] + head + body[:-6] + ['TRIS\t0\t12\n', 'ANIM_end\n'])       # only the ordinary parts behind them share
        self.assertEqual(cockpit_region_quad_bounds(''.join(new)), [(0, 0, .5, .5), (.5, .5, 1, 1)] * 2)

    def test_comments_stay(self):
        # other tools leave a comment to know that they were here
        self.convert(group(['# in an empty group\n'], T1) + group(T1[:2] + ['# in a table\n'] + T1[2:], tris(0, 3)) + group(ZERO[:0], ['# in a group without animation\n'], tris(3, 3)))

    def test_a_second_run_finds_nothing(self):
        # the first two share three animations, and only then is the third a neighbour that shares one
        self.convert(group(T1, T2, T3, tris(0, 3)) + group(T1, T2, T3, tris(6, 3)) + group(T1, tris(9, 3)), (7, 3))

    def test_hide_and_show_of_one_group_stay_together(self):
        self.convert(group(HIDE, SHOW, tris(0, 3)) + group(HIDE, tris(3, 3)) + group(HIDE, T1, tris(6, 3), SHOW, tris(9, 3)))
        split = group(HIDE, group(SHOW, tris(0, 3)))
        self.assertNotEqual(tool.canonical(tool.parse(split)), tool.canonical(tool.parse(group(HIDE, SHOW, tris(0, 3)))))

    def test_lines_are_copied(self):
        # tabs, blanks, line ends, numbers and a comment behind a command: only a joined TRIS is new
        body = ['  ANIM_begin\r\n'] + ['\t' + x[:-1] + '\r\n' for x in T1] + ['\tTRIS\t0  3\r\n', '  ANIM_end\r\n', 'ANIM_begin\r\n'] \
            + [x[:-1] + ' \r\n' for x in T1] + ['TRIS 3 3\r\n', 'TRIS\t6\t3 # eye\r\n', 'ANIM_end\r\n', 'TRIS\t9 3']
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder, 'x.obj')
            path.write_bytes(''.join(HEAD + body).encode())
            self.assertEqual(self.run_tool('--write', path)[0], 0)
            new = path.read_bytes().decode()
        self.assertEqual(new, ''.join(HEAD + body[:5] + ['\tTRIS\t0\t6\r\n', 'TRIS\t6\t3 # eye\r\n', '  ANIM_end\r\n', 'TRIS\t9 3\n']))

    def run_tool(self, *arguments):
        out = io.StringIO()
        with mock.patch.object(sys, 'argv', ['share_obj_animations.py', *map(str, arguments)]), contextlib.redirect_stdout(out):
            code = tool.main()
        return code, out.getvalue()

    def test_tooltips_in_other_languages(self):
        # the last byte of two of these letters is 0x85 and 0xA0: as Latin-1 a line end and a blank
        line = 'ATTR_manip_command\thand sim/x \u0437\u0430\u043f\u0430\u0445 \u00c5 voil\u00e0\n'
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder, 'x.obj')
            path.write_text(''.join(HEAD + group(T1, tris(0, 3)) + group(T1, [line], tris(3, 3))), encoding='utf-8')
            code, out = self.run_tool('--write', path)
            self.assertEqual((code, tool.improve(tool.read(path))[2][0]), (0, 1), out)
            self.assertIn(line.encode(), path.read_bytes())

    def test_one_bad_file_does_not_stop_the_others(self):
        good, bad = ''.join(HEAD + group(T1, tris(0, 3)) + group(T1, tris(3, 3))), ''.join(HEAD + group(['ANIM_trans 0 0 0 0 0 zero 0 1 x\n'], tris(0, 3)))
        with tempfile.TemporaryDirectory() as folder:
            for name, text in (('a.obj', bad), ('b.obj', good)):
                Path(folder, name).write_text(text)
            code, out = self.run_tool('--write', folder, Path(folder, 'missing.obj'))
            self.assertEqual((code, out.count('LEFT ALONE')), (1, 2), out)
            self.assertEqual(Path(folder, 'a.obj').read_text(), bad)
            self.assertNotEqual(Path(folder, 'b.obj').read_text(), good)

    def test_full_disk_and_file_rights(self):
        text = ''.join(HEAD + group(T1, tris(0, 3)) + group(T1, tris(3, 3)))
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder, 'x.obj')
            path.write_text(text)
            path.chmod(0o664)
            for step in ('replace', 'fsync'):
                with mock.patch.object(tool.os, step, side_effect=OSError(28, 'No space left on device')):
                    code, out = self.run_tool('--write', path)
                self.assertEqual((code, path.read_text(), os.listdir(folder)), (1, text, ['x.obj']), out)
            self.assertEqual(self.run_tool('--write', path)[0], 0)
            self.assertEqual((os.listdir(folder), path.stat().st_mode & 0o777), (['x.obj'], 0o664))

    def test_aircraft(self):
        text = ''.join(HEAD + group(T1, tris(0, 3)) + group(T1, tris(3, 3)))
        with tempfile.TemporaryDirectory() as folder:
            paths = [Path(folder, 'objects', name) for name in tool.COSTLY]
            other = Path(folder, 'objects/other.obj')
            for path in paths + [other]:
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text)
            code, out = self.run_tool('--aircraft', folder, '--dry-run')
            self.assertEqual((code, len(paths), {p.read_text() for p in paths}), (0, 18, {text}))
            self.assertIn('18 files can be converted, 0 left alone', out)
            self.assertNotIn(folder, out)
            paths[3].unlink()
            code, out = self.run_tool('--aircraft', folder)
            self.assertEqual(code, 1)
            self.assertIn('LEFT ALONE ' + os.path.join(*tool.COSTLY[3].split('/')), out)
            self.assertIn('17 files converted, 1 left alone', out)
            self.assertEqual(other.read_text(), text)
            paths[3].write_text(text)
            self.assertIn('1 files converted, 0 left alone', self.run_tool('--aircraft', folder)[1])      # after a tool that ran too late
            before = [p.read_bytes() for p in paths]
            code, out = self.run_tool('--aircraft', folder)
            self.assertEqual((code, out.count('nothing to do'), [p.read_bytes() for p in paths]), (0, 18, before))
        for wrong in ([], ['--aircraft', folder], ['--aircraft', '.', 'x.obj']):
            with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
                self.run_tool(*wrong)


class Damage(unittest.TestCase):
    """The tool's own proof and the interpreter above must notice every kind of mistake."""

    def test_damage_is_noticed(self):
        lamp = 'ATTR_shiny_rat\t1\n'
        old = group(T1, tris(0, 3)) + [lamp] + group(T1, T2, tris(3, 3)) + group(HIDE, tris(6, 3))
        cases = {
            'key changed': [x.replace('0.5 0', '0.6 0') for x in old],
            'animations swapped': group(T1, tris(0, 3)) + [lamp] + group(T2, T1, tris(3, 3)) + group(HIDE, tris(6, 3)),
            'part lost': [x for x in old if x != 'TRIS\t3 3\n'],
            'order changed': group(HIDE, tris(6, 3)) + group(T1, tris(0, 3)) + [lamp] + group(T1, T2, tris(3, 3)),
            'attribute moved': [lamp] + [x for x in old if x != lamp],
            'attribute lost': [x for x in old if x != lamp],
            'hide lost': [x for x in old if x != HIDE[0]],
            'hide becomes show': [x.replace('hide', 'show') for x in old],
            'part outside its group': group(T1) + tris(0, 3) + old[old.index(lamp):],
        }
        for name, lines in cases.items():
            self.assertNotEqual(tool.canonical(tool.parse(lines)), tool.canonical(tool.parse(old)), name)
            self.assertNotEqual(differs(''.join(HEAD + old).encode(), ''.join(HEAD + lines).encode()), '', name)

    def test_interpreter(self):
        # a hand-made case with known numbers: up 0.5 m, then the pivot turns by 40 degrees around x; hidden up to 0.5
        body = [x.split() for x in group(T1, T2, HIDE, tris(0, 3))]
        (_, _, _, m, seen, *_), _ = play(body, {'table': np.array([1., 3.]), 'seat': np.array([1., -1.]), 'door': np.array([.5, .6])})
        np.testing.assert_allclose(m[:, :3, 3], [[0, .5, 0], [0, 1.5, 0]])
        np.testing.assert_allclose(m[:, 1, 2], [-np.sin(np.radians(40)), np.sin(np.radians(40))])
        self.assertEqual([list(s) for s in seen], [[False, True]] * 3)


class RandomObjects(Case):
    """Everything the format allows, in any order: 400 objects."""
    LINES = ('ATTR_light_level 0 1 b[3]', 'ATTR_light_level_reset', 'ATTR_manip_none', 'ATTR_manip_command hand a/cmd Do it  now', 'ATTR_manip_drag_axis hand 1 0 0 0 1 a Drag',
             'ATTR_manip_wheel 0.1', 'ATTR_axis_detent_range 0 1 0.5', 'ATTR_cockpit_device dev 2 0 1', 'ATTR_no_cockpit', 'ATTR_poly_os 2', 'ATTR_no_blend 0.5', 'ATTR_blend', 'ATTR_draped',
             'ATTR_no_draped', 'ATTR_hard concrete', 'ATTR_solid_camera', 'ATTR_no_shadow', 'ATTR_draw_disable', 'ATTR_draw_enable', 'ATTR_layer_group objects 1', 'ATTR_new_thing 4',
             'LIGHT_NAMED airplane_beacon 0 1 2', 'LIGHT_PARAM full 1 2 3 0.5', 'MAGNET pad xpad 0 0 0 0 0 0', 'EMITTER smoke 0 1 0 0 0 0 1', 'LINES 0 2', 'SMOKE_BLACK 0 0 0 1',
             '# note 1', '# A380X FEEDBACK V1 x', '', '  ')

    def animation(self, r):
        ref, blank, zero = r.choice(('a', 'a/two', 'b[3]', 'none')), r.choice(' \t'), r.random() < .2
        n = lambda: '0' if zero else r.choice(('0', '-0', '0.0', '1', '-1', '0.5', '2.25', '.5', '10', '1e-3'))
        kind, loop = r.randrange(5), ['ANIM_keyframe_loop 2'] if r.random() < .15 else []
        low, high = sorted(r.choice((-1, 0, .5, 1, 2)) for _ in 'ab')
        if kind == 0:
            return [blank.join(['ANIM_trans', *(n() for _ in range(6)), *(['0', '1', ref] if r.random() < .8 else [])])]
        if kind == 1:
            return [blank.join(['ANIM_rotate', '0', '0.6', '0.8', n(), n(), '0', '1', ref])]
        if kind == 2:
            return ['%s %g %g %s' % (r.choice(('ANIM_hide', 'ANIM_hide', 'ANIM_show')), low, high, ref)] + loop
        word, size = ('ANIM_trans', 3) if kind == 3 else ('ANIM_rotate', 1)
        keys = ['%s_key %g %s' % (word, v, ' '.join(n() for _ in range(size))) for v in sorted(r.choice((-1, 0, 0, 1, 2, 5)) for _ in range(r.randrange(1, 5)))]
        if loop and r.random() < .5:
            keys, loop = keys + loop, []
        if r.random() < .1:
            keys.insert(1, '# in a table')
        return [word + ('_begin ' if size == 3 else '_begin 0 1 0 ') + ref, *keys, word + '_end'] + loop

    def groups(self, r, depth=0):
        pool = [self.animation(r) for _ in range(3)]
        chain, out = [r.choice(pool) for _ in range(r.randrange(5))], []
        for _ in range(r.randrange(1, 6)):
            out += ['ANIM_begin'] + sum(chain[:r.randrange(len(chain) + 1)], [])
            for _ in range(r.randrange(5)):
                k = r.random()
                if k < .4:
                    size = 3 * r.randrange(4)
                    out.append('TRIS\t%d %d' % (self.at, size))
                    self.at += size + 3 * (r.random() < .1)
                elif k < .55:
                    out += r.choice(pool)
                elif k < .7 or depth > 2:
                    out.append(r.choice(self.LINES))
                else:
                    out += self.groups(r, depth + 1)
            out += ['ANIM_end'] + [r.choice(self.LINES)] * (r.random() < .2)
        return out

    def test_random_objects(self):
        saved = 0
        for seed in range(400):
            r, self.at = random.Random(seed), 0
            body = self.groups(r) + (['ATTR_LOD 0 100', 'IF GLOBAL_LIGHTING'] + self.groups(r) + ['ENDIF'] if r.random() < .3 else [])
            with self.subTest(seed=seed):
                old = tool.count(tool.parse(tool.split_lines('\n'.join(body))))
                self.convert(tool.split_lines('\n'.join(body)))
                saved += old[0] - self.after[0]
        self.assertGreater(saved, 2000)


def real(paths):
    """Real objects through the tool (in memory) and the interpreter."""
    sys.setrecursionlimit(100000)
    bad = seen = 0
    for path in paths:
        lines = tool.read(path)
        if not any(x.lstrip().startswith('ANIM_begin') for x in lines):
            continue
        new, before, after = tool.improve(lines)
        problem = differs(''.join(lines).encode('ascii', 'surrogateescape'), ''.join(new).encode('ascii', 'surrogateescape'), 256)
        if not problem and tool.improve(new)[0] != new:
            problem = 'a second run changes it again'
        if not problem and notes(lines) != notes(new):
            problem = 'a comment is lost'
        bad += bool(problem)
        seen += 1
        print('%-9s %6d -> %5d animations  %s %s' % ('DIFFERENT' if problem else 'the same', before[0], after[0], os.path.basename(path), problem), flush=True)
    print('%d objects, %d different' % (seen, bad))
    return 1 if bad else 0


if __name__ == '__main__':
    if sys.argv[1:2] == ['--aircraft'] and len(sys.argv) == 3:
        sys.exit(real(os.path.join(sys.argv[2], 'objects', name) for name in tool.COSTLY))
    if sys.argv[1:] and not sys.argv[1].startswith('-'):
        sys.exit(real(tool.files(sys.argv[1:])))
    unittest.main()
