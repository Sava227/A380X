#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""build_engine_looks.py: what the objects show for every value of the plugin, the nod of the engines, the particle file, the .acf, a second
run, what it refuses. With A380X_AIRCRAFT=<aircraft> on the real objects: before the change they are built from it into a temporary folder,
after the change the installed ones are checked, also when share_obj_animations.py has simplified them."""
import io
import os
import re
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "blender")]
import build_engine_looks as B
import share_obj_animations as share
from obj8_preview import IDENTITY, interpolate, multiply, rotation, translation

LIVE = Path(os.environ.get("A380X_AIRCRAFT", ""))
BLADES, SPINNER = 53280, 21000


def draws(path, values):
    """[(engine-independent) index count, matrix, first index] of the triangles that show, and [emitter words, matrix]"""
    value = lambda ref: float(values.get(ref, 0.))
    m, hidden, stack, keys, out, emitters = IDENTITY, False, [], None, [], []
    with open(path, encoding="latin-1") as f:
        for line in f:
            if line[:2] in ("VT", "ID"):
                continue
            q = line.split()
            if not q:
                continue
            k = q[0]
            if k == "ANIM_begin":
                stack.append((m, hidden))
            elif k == "ANIM_end":
                m, hidden = stack.pop()
            elif k in ("ANIM_trans", "ANIM_rotate"):
                n = 3 if k == "ANIM_trans" else 1
                v = [float(x) for x in (q[1:7] if n == 3 else q[4:6])]
                r = q[7:10] if n == 3 else q[6:9]
                t = tuple(v[:n]) if len(r) < 3 or r[0] == r[1] else interpolate([(float(r[0]), tuple(v[:n])), (float(r[1]), tuple(v[n:]))], value(r[2]))
                m = multiply(m, translation(t) if n == 3 else rotation([float(x) for x in q[1:4]], t[0]))
            elif k in ("ANIM_rotate_begin", "ANIM_trans_begin"):
                keys, axis, ref = [], [float(x) for x in q[1:4]] if k == "ANIM_rotate_begin" else None, q[-1]
            elif k in ("ANIM_rotate_key", "ANIM_trans_key"):
                keys.append((float(q[1]), tuple(float(x) for x in q[2:])))
            elif k in ("ANIM_rotate_end", "ANIM_trans_end"):
                t = interpolate(keys, value(ref))
                m = multiply(m, rotation(axis, t[0]) if axis else translation(t))
            elif k in ("ANIM_hide", "ANIM_show"):
                if float(q[1]) <= value(q[3]) <= float(q[2]):
                    hidden = k == "ANIM_hide"
            elif k == "TRIS" and not hidden:
                out.append((int(q[2]), m, int(q[1])))
            elif k == "EMITTER":
                emitters.append((q[1:], m))
    return out, emitters


def mesh(path):
    """(corners, index) of an object"""
    text = Path(path).read_text(encoding="latin-1").split("\n")
    return B.np.array([l.split()[1:9] for l in text if l.startswith("VT")], float), B.np.array([k for l in text if l.startswith("IDX") for k in l.split()[1:]], int)


def at(m, p):
    return [sum(m[r * 4 + c] * p[c] for c in range(3)) + m[r * 4 + 3] for r in range(3)]


class EngineLooks(unittest.TestCase):
    def test_smear_keeps_the_paint(self):
        m = B.np.zeros((8, 256, 3))
        m[2:5, 40:70] = 1, .5, .1
        for degrees in B.SMEAR:
            s = B.smear(m, degrees)
            self.assertTrue(B.np.allclose(s.mean(1), m.mean(1)))                         # no paint is lost
            self.assertLessEqual(s.max(), 1.0001)
            middle = (s[3, :, 0] * B.np.arange(256)).sum() / s[3, :, 0].sum()
            if degrees < 90:
                self.assertAlmostEqual(middle, 54.5, delta=1.5)                          # and it stays where the sharp mark is
        self.assertLess(B.smear(m, 360).std(axis=1).max(), 1e-6)

    def test_veils_add_up_in_equal_steps(self):
        """15 steps of the four veils thicken evenly: what is left of the blades goes down by the same share each time"""
        whole = -B.math.log(1 - B.VEIL_END) / 15
        left = [B.math.prod(B.math.exp(-whole * 2 ** k) for k in range(B.VEILS) if n >> k & 1) for n in range(16)]
        for a, b in zip(left, left[1:]):
            self.assertAlmostEqual(b / a, B.math.exp(-whole))
        self.assertAlmostEqual(left[15], 1 - B.VEIL_END)

    def test_faces_are_clockwise_for_the_watcher(self):
        rings = [(1, 0, 0, 0, -1, 0), (2, 0, 0, 0, -1, 1)]
        for front in (True, False):
            v, i = B.ring_vertices(rings, 12), B.ring_faces(0, 2, 12, front)
            for k in range(0, len(i), 3):
                a, b, c = (B.np.array(v[j][:3]) for j in i[k:k + 3])
                self.assertEqual(B.np.cross(b - a, c - a)[1] > 0, front)       # clockwise from -y: the cross product points away

    def test_acf(self):
        block = lambda n, f, flag: "".join(f"P _obja/{n}/{k}\n" for k in (f"_obj_flags {flag}", f"_v10_att_file_stl {f}", "_v10_att_psi_ref 180.000000000"))
        text = "".join(f"P _engn/{e}/_exhaust_os_xyz/{a} 0.000000000\n" for e in range(4) for a in range(3)) + block(0, "exterior/wings/a380x_fans.obj", 24) \
            + block(1, "exterior/wings/a380x_rat_blur.obj", 24) + block(10, "exterior/wings/other.obj", 24) + "P _obja/count 11\nP after 1\n"
        for nl in ("\n", "\r\n"):
            with tempfile.TemporaryDirectory(dir=os.environ.get("A380X_TEST_TEMP_DIR")) as d:
                a, b = Path(d) / "a.acf", Path(d) / "b.acf"
                a.write_bytes(text.replace("\n", nl).encode())
                c = Path(d) / "c.acf"
                with redirect_stdout(io.StringIO()):
                    B.attach(a, b)
                    B.attach(b, c)
                self.assertEqual(b.read_bytes(), c.read_bytes())                                 # a second run changes nothing
                new = b.read_bytes().decode()
                self.assertEqual(new.count("\n"), new.count(nl))
                new = new.replace("\r\n", "\n")
                self.assertIn("P _obja/11/_v10_att_file_stl exterior/wings/a380x_fan_blur.obj\n", new)
                self.assertIn("P _obja/12/_v10_att_file_stl exterior/wings/a380x_engine_vapour.obj\n", new)
                self.assertIn("P _obja/count 13\nP after 1\n", new)
                for n, flags in ((0, 24), (1, 2), (10, 24), (11, 0), (12, 0)):                    # the new ones: outside, no shadow of their own
                    self.assertIn(f"P _obja/{n}/_obj_flags {flags}\n", new)
                self.assertIn("P _engn/3/_exhaust_os_xyz/1 -4.300000000\n", new)
                self.assertEqual(sorted(set(text.split("\n")) - set(new.split("\n"))), sorted(
                    [f"P _engn/{e}/_exhaust_os_xyz/{a} 0.000000000" for e in range(4) for a in (1, 2)] + ["P _obja/1/_obj_flags 24", "P _obja/count 11"]))
                # one of the two is there already, somebody else has set an exhaust and the flags of the disc: only what is missing is added
                a.write_bytes(text.replace("wings/other.obj", "wings/a380x_engine_vapour.obj").replace("_engn/2/_exhaust_os_xyz/1 0.000000000", "_engn/2/_exhaust_os_xyz/1 -2.000000000")
                              .replace("_obja/1/_obj_flags 24", "_obja/1/_obj_flags 18").replace("\n", nl).encode())
                with redirect_stdout(io.StringIO()):
                    B.attach(a, a)
                new = a.read_bytes().decode().replace("\r\n", "\n")
                self.assertEqual((new.count("a380x_engine_vapour.obj"), new.count("a380x_fan_blur.obj")), (1, 1))
                self.assertIn("P _obja/count 12\nP after 1\n", new)
                self.assertIn("P _obja/1/_obj_flags 18\n", new)
                self.assertIn("P _engn/2/_exhaust_os_xyz/1 -2.000000000\n", new)
                # no fans: refused, nothing written
                a.write_bytes(text.replace("a380x_fans.obj", "fans.obj").encode())
                with self.assertRaisesRegex(SystemExit, "a380x_fans.obj"):
                    B.attach(a, Path(d) / "d.acf")
                self.assertEqual(sorted(p.name for p in Path(d).iterdir()), ["a.acf", "b.acf", "c.acf"])


class Repeated(unittest.TestCase):
    """the six objects of the engines, small and made here: a second run, older looks, simplified objects, wrong ones"""
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(dir=os.environ.get("A380X_TEST_TEMP_DIR"))
        self.root = Path(self.tmp.name) / "aircraft"
        (self.root / B.WINGS).mkdir(parents=True)
        for name in B.NODDING:
            (self.root / B.WINGS / name).write_text(self.small(name))

    def tearDown(self):
        self.tmp.cleanup()

    @staticmethod
    def small(name):
        """an object of the right parts"""
        vt, ix, out = [], [], []
        for k in range(B.PARTS[name]):
            e = k * 4 // B.PARTS[name]
            out += ["ANIM_begin", "\t" + B.move([-x for x in B.LEAVE[e][0]]), "\t" + B.move((0, 0, 0)), "\t" + B.move(B.LEAVE[e][0])]
            if name == "a380x_fans.obj":
                out += [f"\tANIM_rotate\t0\t1\t0\t0\t360\t0\t360\t{B.SPIN}[{e}]", f"\tTRIS\t0\t{SPINNER if k % 2 else BLADES}"]
            elif name == "a380x_pylons.obj":                                                     # a plank from 3 m ahead of the spar to 6 m behind it
                x, y, z = B.LEAVE[e][1]
                vt += [f"VT\t{x + a}\t{y + b}\t{z + c}\t0\t-1\t0\t{a}\t{c}" for a, b, c in ((-.5, 0, 3), (.5, 0, 3), (-.5, 0, -6), (.5, 0, -6))]
                ix += [4 * k + i for i in (0, 1, 2, 1, 3, 2)]
                out.append(f"\tTRIS\t{6 * k}\t6")
            else:
                vt += [f"VT\t{a}\t{b}\t{k}\t0\t0\t1\t{a}\t{b}" for a, b in ((0, 0), (0, 1), (1, 0))]
                ix += [3 * k, 3 * k + 1, 3 * k + 2]
                out.append(f"\tTRIS\t{3 * k}\t3")
            out.append("ANIM_end")
        return "\n".join(["I", "800", "OBJ", "", f"POINT_COUNTS\t{len(vt)}\t0\t0\t{len(ix)}", ""] + vt + [f"IDX\t{i}" for i in ix] + out) + "\n"

    def run_tool(self):
        with redirect_stdout(io.StringIO()) as said:
            files, _, _ = B.engine_objects(str(self.root))
        return files, said.getvalue()

    def write(self, files):
        for name, content in files.items():
            (self.root / name).write_bytes(content)

    def test_second_run_and_older_looks(self):
        files, _ = self.run_tool()
        for name in B.NODDING:
            self.assertNotEqual(files[B.WINGS + name].decode(), self.small(name))
        self.write(files)
        self.assertEqual(self.run_tool()[0], files)
        # the looks of an earlier version: another pivot, another range, the pylon in one piece
        old = {n: re.sub(rb"-1\.5\t1\.5\t-1\.5\t1\.5", b"-3\t3\t-2\t2", c).replace(B.nod(1)[0].encode(), B.move((14.9, 2, 5)).encode()) for n, c in files.items()}
        with redirect_stdout(io.StringIO()):
            old[B.WINGS + "a380x_pylons.obj"] = "\n".join(B.nodding("a380x_pylons.obj", self.small("a380x_pylons.obj").split("\n"))).encode()
        self.assertTrue(all(old[n] != files[n] for n in files))
        self.write(old)
        self.assertEqual(self.run_tool()[0], files)
        # line ends stay as they were
        self.write({n: self.small(n[len(B.WINGS):]).replace("\n", "\r\n").encode() for n in files})
        self.assertEqual(self.run_tool()[0], {n: c.replace(b"\n", b"\r\n") for n, c in files.items()})

    def simplify(self, names=B.NODDING):
        for name in names:
            path = str(self.root / B.WINGS / name)
            share.save(path, share.improve(share.read(path))[0])

    def test_simplified_objects(self):
        """share_obj_animations.py is the last step on an aircraft; with the looks in it nothing has to be done any more"""
        self.write(self.run_tool()[0])
        self.simplify()
        now = {B.WINGS + name: (self.root / B.WINGS / name).read_bytes() for name in B.NODDING}
        files, said = self.run_tool()
        self.assertEqual(files, now)
        self.assertEqual(sorted(l for l in said.split("\n") if l), sorted(f"{name}: simplified since, with everything in it; stays" for name in B.NODDING if "_eng_" in name))
        self.assertLess(min(now[n].count(b"ANIM_begin") for n in now), 60)
        # without the looks: refused
        for name in B.NODDING:
            (self.root / B.WINGS / name).write_text(self.small(name))
        self.simplify()
        with self.assertRaisesRegex(SystemExit, r"a380x_eng_lh.obj: \d+ of 51 parts found\. Simplified by share_obj_animations\.py\? .*Nothing was written\."):
            self.run_tool()

    def test_shared_new_objects_stay(self):
        """share_obj_animations.py may go over the two new objects too: the next run leaves them as they are"""
        there = lambda: {n: (self.root / n).read_bytes() for n in new}
        with redirect_stdout(io.StringIO()):
            _, chains, _ = B.engine_objects(str(self.root))
        new = {B.WINGS + "a380x_fan_blur.obj": B.fan_blur(chains).text(["GLOBAL_no_shadow"]).encode(), **B.vapour(chains)}
        with redirect_stdout(io.StringIO()) as said:
            B.save(str(self.root), new)
            self.simplify(B.NEW)
            now = there()
            B.save(str(self.root), new)
            self.assertEqual(there(), now)
            B.save(str(self.root), {n: c.replace(b"\t99\t", b"\t98\t") for n, c in new.items()})      # another version of the tool
        self.assertEqual([n for n in new if new[n] != now[n]], [B.WINGS + n for n in B.NEW])
        self.assertEqual([l.split(",")[0] for l in said.getvalue().split("\n") if l], ["4 files written", "0 files written", "1 files written"])

    def test_refused_and_nothing_written(self):
        out = Path(self.tmp.name) / "out"
        for name, change, said in (("a380x_eng_cores_rh.obj", lambda t: t.replace("\tTRIS\t6\t3\nANIM_end\n", "ANIM_end\n", 1), "102 of 103 parts"),
                                   ("a380x_eng_rh.obj", lambda t: t.replace(B.move(B.LEAVE[2][0]), B.move((1, 2, 3)), 1), "does not hang on a pylon"),
                                   ("a380x_fans.obj", lambda t: t.replace(str(BLADES), "53000", 1), "neither blades nor spinner"),
                                   ("a380x_pylons.obj", lambda t: t.replace(B.move(B.LEAVE[0][0]), B.move((1, 2, 3))), "pylons of four engines"),
                                   ("a380x_pylons.obj", None, "No such file")):
            path = self.root / B.WINGS / name
            path.write_text(change(self.small(name))) if change else path.unlink()
            with self.assertRaisesRegex(SystemExit, name + ".*" + said + ".*Nothing was written"), redirect_stdout(io.StringIO()):
                B.build(str(self.root), str(out))
            path.write_text(self.small(name))
        self.assertFalse(out.exists())

    def test_the_pylon_is_cut_at_the_front_spar(self):
        self.write(self.run_tool()[0])
        path, still, nodding = self.root / B.WINGS / "a380x_pylons.obj", 0, 0
        for e in range(4):
            z = B.LEAVE[e][1][2]
            rest, now = (draws(path, v)[0] for v in ({}, {f"{B.PITCH}[{e}]": 1.5}))
            for (n, m, first), (_, o, _) in zip(rest, now):
                corners = [mesh(path)[0][i] for i in mesh(path)[1][first:first + n]]
                if m != o:
                    nodding += 1
                    self.assertAlmostEqual(min(c[2] for c in corners), z - B.SLEEVE, 5)
                    self.assertAlmostEqual(max(c[2] for c in corners), z + 3, 5)
                elif abs(corners[0][0] - B.LEAVE[e][1][0]) < 1:
                    still += 1
                    self.assertAlmostEqual(max(c[2] for c in corners), z, 5)
                    self.assertAlmostEqual(min(c[2] for c in corners), z - 6, 5)
        self.assertEqual((still, nodding), (4, 4))

    def test_save_writes_only_what_differs(self):
        out = Path(self.tmp.name) / "out"
        with redirect_stdout(io.StringIO()) as said:
            B.save(str(out), {"a/x.txt": b"1", "a/y.txt": b"2"})
            before = (out / "a/x.txt").stat().st_mtime_ns
            B.save(str(out), {"a/x.txt": b"1", "a/y.txt": b"3"})
        self.assertEqual(((out / "a/x.txt").stat().st_mtime_ns, (out / "a/y.txt").read_bytes()), (before, b"3"))
        self.assertEqual(said.getvalue().split("\n")[:2], ["2 files written, 0 were right already", "1 files written, 1 were right already"])
        self.assertEqual(sorted(p.name for p in (out / "a").iterdir()), ["x.txt", "y.txt"])


@unittest.skipUnless((LIVE / B.WINGS / "a380x_fans.obj").is_file(), "set A380X_AIRCRAFT")
class RealObjects(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(dir=os.environ.get("A380X_TEST_TEMP_DIR"))
        cls.root = LIVE
        if not (LIVE / B.WINGS / "a380x_fan_blur.obj").is_file():
            cls.root = Path(cls.tmp.name)
            with redirect_stdout(io.StringIO()):
                B.build(str(LIVE), str(cls.root))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def path(self, name):
        return self.root / B.WINGS / name

    def test_one_picture_for_every_value(self):
        for blur in range(17):
            for level in range(6):
                v = {f"{r}[{e}]": x for r, x in ((B.BLUR, blur), (B.LEVEL, level)) for e in range(4)}
                old = [c for c, _, _ in draws(self.path("a380x_fans.obj"), v)[0]]
                self.assertEqual(sorted(old), sorted([BLADES] * 4 * (blur < 16) + [SPINNER] * 4 * (level == 0)), (blur, level))
                new = [(first, count) for count, _, first in draws(self.path("a380x_fan_blur.obj"), v)[0]]
                self.assertEqual(len(new), 4 * ((level > 0) + (blur == 16) + (bin(blur).count("1") if blur < 16 else 0)), (blur, level))
                self.assertEqual(len(set(new)), len(new) // 4)                           # the same parts at all four engines
        self.assertEqual(len(draws(self.path("a380x_fan_blur.obj"), {})[0]), 0)           # without the plugin: nothing of it

    def test_sharp_and_smeared_spinner_stand_in_one_place(self):
        v = {f"{B.SPIN}[{e}]": 77. for e in range(4)} | {f"{B.MARK}[{e}]": 77. for e in range(4)}
        old = [m for c, m, _ in draws(self.path("a380x_fans.obj"), v)[0] if c == SPINNER]
        new = [m for _, m, _ in draws(self.path("a380x_fan_blur.obj"), v | {f"{B.LEVEL}[{e}]": 1 for e in range(4)})[0]]
        for a in old:
            best = min(max(abs(x - y) for x, y in zip(at(a, (0, -2.4 + (B.OUTBOARD_Y if abs(at(a, (0, 0, 0))[0]) > 20 else 0), .2)), at(b, (0, -2.4, .2)))) for b in new)
            self.assertLess(best, 2e-5)

    def test_engines_nod_about_their_pylons(self):
        lip = {0: (25.86, .2, 4.8), 1: (14.9, .05, 12.8), 2: (-14.9, .05, 12.8), 3: (-25.86, .2, 4.8)}
        shown = {f"{B.BLUR}[{e}]": 16 for e in range(4)} | {f"{B.LEVEL}[{e}]": 3 for e in range(4)}
        for name in (*B.NODDING, "a380x_fan_blur.obj", "a380x_engine_vapour.obj"):
            base = {} if name in B.NODDING else shown
            pick = lambda v: [m for part in draws(self.path(name), v) for m in [q[1] for q in part]]
            rest, moved = pick(base), 0
            for e in range(4):
                inverse_free = lambda m, r: any(abs(x - y) > 1e-7 for x, y in zip(m, r))
                for ref, sign in ((B.PITCH, 1), (B.YAW, -1)):
                    now = pick(base | {f"{ref}[{e}]": 1.})
                    for m, r in zip(now, rest):
                        if not inverse_free(m, r):
                            continue
                        moved += 1
                        n, o = B.np.array(m).reshape(4, 4), B.np.array(r).reshape(4, 4)
                        way = (n @ B.np.linalg.inv(o) @ B.np.array([*lip[e], 1]))[:3] - lip[e]
                        self.assertGreater(way[1 if sign > 0 else 0] * sign, .05, (name, e, ref))
                        pivot = B.LEAVE[e][1]
                        still = (n @ B.np.linalg.inv(o) @ B.np.array([*pivot, 1]))[:3] - pivot
                        self.assertLess(abs(still).max(), 1e-6)
            fixed = 4 if name == "a380x_pylons.obj" else 0                                # what lies behind the front spar stays with the wing
            self.assertEqual(moved, 2 * (len(rest) - fixed), name)                        # every other part rides on exactly one pylon

    def test_pylons_are_whole(self):
        """cut in two at the front spar, both parts together are the old pylon; the part ahead goes on inside the other one"""
        (v, i), parts = mesh(self.path("a380x_pylons.obj")), {}
        area = lambda t: B.np.linalg.norm(B.np.cross(v[t[:, 1], :3] - v[t[:, 0], :3], v[t[:, 2], :3] - v[t[:, 0], :3]), axis=1) / 2
        rest, now = (draws(self.path("a380x_pylons.obj"), {f"{B.PITCH}[{e}]": x for e in range(4)})[0] for x in (0., 1.))
        for (n, m, first), (_, o, _) in zip(rest, now):
            t = i[first:first + n].reshape(-1, 3)
            e = min(range(4), key=lambda k: abs(v[t[0, 0], 0] - B.LEAVE[k][1][0]))
            parts[e, m != o] = t
        for e in range(4):
            z, ahead, behind = B.LEAVE[e][1][2], parts[e, True], parts[e, False]
            self.assertLess(v[behind, 2].max(), z + 1e-5)
            self.assertGreater(v[ahead, 2].min(), z - B.SLEEVE - B.INSIDE - 1e-5)
            skin = ahead[v[ahead, 2].min(1) > z - 1e-5]
            edge = lambda t: {tuple(p) for p in v[t[abs(v[t, 2] - z) < 1e-5], :3].round(5)}
            self.assertGreater(len(edge(skin)), 40)
            self.assertEqual(edge(skin), edge(behind))                                    # not a gap at rest
            self.assertLess(len(edge(ahead[len(skin):]) - edge(behind)), 1 + len(edge(behind)) // 100)       # and the sleeve begins right there
            if self.root != LIVE:
                (a, b), old = mesh(LIVE / B.WINGS / "a380x_pylons.obj"), 0
                b = b.reshape(-1, 3)
                b = b[abs(a[b[:, 0], 0] - B.LEAVE[e][1][0]) < 3]
                old = (B.np.linalg.norm(B.np.cross(a[b[:, 1], :3] - a[b[:, 0], :3], a[b[:, 2], :3] - a[b[:, 0], :3]), axis=1) / 2).sum()
                self.assertAlmostEqual(area(skin).sum() + area(behind).sum(), old, delta=1e-4 * old)

    def test_smeared_spinner_has_the_outline_of_the_real_one(self):
        v, i = mesh(self.path("a380x_fans.obj"))
        first = next(f for n, m, f in draws(self.path("a380x_fans.obj"), {})[0] if n == SPINNER and abs(at(m, (0, 0, 0))[0] - 14.9) < .5)
        t = v[i[first:first + SPINNER], :3].reshape(-1, 3, 3)
        a, b = (B.np.concatenate([t[:, k] for k in ks]) for ks in ((0, 1, 2), (1, 2, 0)))
        for y, r in B.CONE[1:] + B.RING[1:-1]:
            c = (a[:, 1] - y) * (b[:, 1] - y) < 0
            p = a[c] + (b[c] - a[c]) * ((y - a[c, 1]) / (b[c, 1] - a[c, 1]))[:, None]
            self.assertAlmostEqual(B.np.hypot(p[:, 0], p[:, 2]).max(), r, delta=.004, msg=str(y))

    def test_paint_of_every_livery(self):
        from PIL import Image
        own = [Path(".")] + sorted({p.parents[3].relative_to(LIVE) for name in (B.PAINT, B.METAL) for p in LIVE.glob("liveries/*/" + B.TEX + name)})
        strip = lambda a, name: a[B.ROWS[name][0] + B.MARGIN:B.ROWS[name][1] - B.MARGIN, :, :3].astype(float)
        uv, _ = B.unroll(self.path("a380x_fans.obj").read_text(encoding="latin-1").split("\n"))

        def picture(path, size, mode):
            with Image.open(path) as im:
                self.assertEqual((im.size, im.mode), (size, mode))
                return B.np.asarray(im)
        for livery in own:
            there = lambda root, name: root / (livery if (root / livery / B.TEX / name).is_file() else "") / B.TEX / name
            a = picture(self.root / livery / B.TEX / "a380x_fan_blur.png", (B.W, B.H), "RGBA")
            mg = picture(there(self.root, "a380x_fan_blur_material_gloss.png"), (B.W // 2, B.H), "RGB").repeat(2, 1)
            self.assertEqual((self.root / livery / B.TEX / "a380x_fan_blur_material_gloss.png").is_file(), (LIVE / livery / B.TEX / B.METAL).is_file(), livery)
            # what comes back from the sharp spinner comes back from each smeared one: colour and brightness of the mark stay
            back = lambda colour, metal: (B.linear(colour) * (1 - metal / 255)).mean((0, 1))
            sharp = back(B.pixels(there(LIVE, B.PAINT), uv)[:B.CONE_ROWS], B.pixels(there(LIVE, B.METAL), uv)[:B.CONE_ROWS, :, :1])
            for k in range(5):
                smeared = back(strip(a, "mark%d" % (k + 1)), strip(mg, "mark%d" % (k + 1))[..., :1])
                self.assertLess(abs(smeared - sharp).max(), .04 * sharp.max() + 2e-4, (livery, k))
            self.assertGreater(strip(a, "mark1").std(axis=1).max(), 20, livery)
            self.assertLess(strip(a, "mark5").std(axis=1).max(), 2, livery)
            self.assertEqual(a[:B.ROWS["mark5"][1], :, 3].min(), 255)
            # the bright vanes behind the fan stand still: from .9 m on the disc hides them
            covers = a[B.ROWS["disc"][0] + B.MARGIN:B.ROWS["disc"][1] - B.MARGIN, :, 3].min(1)
            radius = B.np.linspace(B.FAN[0][0], B.FAN[-1][0], len(covers))
            self.assertGreaterEqual(covers[(radius > .9) & (radius < 1.4)].min(), 249)

    def test_second_run_changes_nothing(self):
        """the changed aircraft goes through the tool again (links only: nothing can be written into the aircraft)"""
        def links(name, files, root=self.root):
            for f in files:
                (Path(self.tmp.name) / name / f).parent.mkdir(parents=True, exist_ok=True)
                os.symlink(root / f, Path(self.tmp.name) / name / f)
            return str(Path(self.tmp.name) / name)
        made = [p.relative_to(self.root) for folder in (B.WINGS, B.TEX, "liveries/*/" + B.TEX) for p in self.root.glob(folder + "a380x_*") if "fan_blur" in p.name or "vapour" in p.name]
        made += [Path(B.WINGS + name) for name in B.NODDING]
        with redirect_stdout(io.StringIO()) as said:
            links("again", [Path(B.WINGS + name) for name in B.NODDING])
            B.build(links("again", [Path("textures"), Path("liveries")], LIVE), links("out", made))
        self.assertIn(f"\n0 files written, {len(made)} were right already\n", said.getvalue())

    def test_vapour(self):
        _, emitters = draws(self.path("a380x_engine_vapour.obj"), {})
        self.assertEqual(sorted((q[0], q[7]) for q, _ in emitters), sorted((n, str(e)) for n in ("intake_mist", "start_vapour") for e in range(4)))
        for q, m in emitters:
            place = (B.INTAKE if q[0] == "intake_mist" else B.NOZZLE)[int(q[7])]
            self.assertLess(max(abs(a - b) for a, b in zip(at(m, [float(x) for x in q[1:4]]), place)), 1e-4)
        text = self.path("a380x_engine_vapour.pss").read_text()
        self.assertTrue(text.startswith("A\n1200\nPARTICLE_SYSTEM\n") and text.endswith("END_PARTICLE_SYSTEM\n"))
        keys = [l.split()[0] for l in text.split("\n") if l and l[0] not in "\t" and l.split()[0] not in ("SLOT", "INTERP_MODE", "END_KEYFRAME_TABLE")]
        particle = ("PARTICLE NAME MAX_PARTICLES BILLBOARD_MODE BLEND_MODE TEX_CELLS_X TEX_CELLS_Y ANIM_CELL_START ANIM_CELL_COUNT ANIM_CELL_REPEAT ANIM_CELL_RANDOM ANIM_CELL_KF "
                    "SIZE_CURVE ALPHA_CURVE LENGTH_CURVE INTENSITY_CURVE DIFFUSE AMBIENT EMISSIVE TINT GRAVITY_CURVE TURBULENCE DRAG_CURVE SPIN_CURVE ELASTICITY COLLISION_MODE END_PARTICLE").split()
        emitter = ("EMITTER NAME EMIT_MODE SUB_EMITTER PARTICLE_TYPE EMIT_RATE INITIAL_SPEED ROTATION_SPEED INITIAL_HEADING INITIAL_PITCH DX DY DZ DLON DLAT DRAD INITIAL_ROTATION "
                   "INITIAL_SIZE INITIAL_ALPHA TIME_TO_LIVE HIDE_UNTIL_COLLIDE RANDOMIZE_ROLL THINNING END_SUB_EMITTER DATAREFS DREF DREF END_EMITTER").split()
        self.assertEqual(keys, ["A", "1200", "PARTICLE_SYSTEM", "TEXTURE"] + particle * 2 + emitter * 2 + ["TEX_CELLS_X", "TEX_CELLS_Y", "DATAREFS", "DREF", "END_PARTICLE_SYSTEM"])
        self.assertEqual(re.findall(r"^DREF (.+)$", text, re.M), [f"{B.MIST}[*]", f"{B.VAPOUR}[*]"])
        # few pictures at a time (each costs as much as the area it covers), never cut off, and none that appears or vanishes at once
        table = lambda key: [[[float(x) for x in l.split()] for l in q.split("\n") if re.match(r"\s*-?\d", l)] for q in re.findall(r"^\s*%s\n(.*?)END_KEYFRAME_TABLE" % key, text, re.M | re.S)]
        most = [rate[0][2] * life[0][2] for rate, life in zip(table("EMIT_RATE"), table("TIME_TO_LIVE"))]
        self.assertTrue(most[0] < 11 and most[1] < 120, most)
        for n, room in zip(most, re.findall(r"MAX_PARTICLES (\d+)", text)):
            self.assertLess(4 * n * 1.05 if n < 50 else 2 * n, int(room))
        mist, white = table("ALPHA_CURVE")
        self.assertEqual((mist[0][1], mist[-1][1], white[-1][1]), (0, 0, 0))


if __name__ == "__main__":
    unittest.main()
