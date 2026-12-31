#!/usr/bin/env python3
"""fix_apu_switch_travel: APU START moves at 2 only, APU MASTER SW no deeper at 2 than at 1, nothing else moves with them."""
import unittest

from fix_apu_switch_travel import APU_MASTER, APU_START, REF, fix_text

ELSEWHERE = (0.3, 1.2, 30.1)


def block(where, *keys, tris=True):
    x, y, z = where
    return "\n".join(["\tANIM_begin", f"\tANIM_trans\t{x}\t{y}\t{z}\t{x}\t{y}\t{z}", f"\tANIM_trans_begin\t{REF}",
                      *(f"\tANIM_trans_key\t{v}\t0\t{y_move}\t0" for v, y_move in keys), "\tANIM_trans_end",
                      *(["\tTRIS\t0\t3"] if tris else []), "\tANIM_end"])


def obj(*blocks):
    return "\n".join(["I", "800", "OBJ", "", "POINT_COUNTS\t3\t0\t0\t3",
                      *("VT\t{}\t{}\t{}\t0\t1\t0\t0\t0".format(*APU_MASTER) for _ in range(3)), "IDX\t0", "IDX\t1", "IDX\t2", *blocks, ""])


def keys(text):
    return [line.split()[1:] for line in text.split("\n") if line.split()[:1] == ["ANIM_trans_key"]]


class ApuSwitchTravel(unittest.TestCase):
    def once(self, text):
        out, report = fix_text(text)
        again, rest = fix_text(out)
        self.assertEqual((again, set(rest.values())), (out, {0}))          # a second run changes nothing
        return out, report

    def test_master_cap_stays_at_its_stop_while_starting(self):
        out, report = self.once(obj(block(APU_MASTER, ("0", "-0.00094"), ("1", "-0.0020399999"))))
        self.assertEqual(report, {"start": 0, "frozen": 0, "master": 1})
        self.assertEqual(keys(out), [["0", "0", "-0.00094", "0"], ["1", "0", "-0.0020399999", "0"], ["2", "0", "-0.0020399999", "0"]])

    def test_legend_without_a_pivot_is_found_by_its_mesh(self):
        text = obj(block(APU_MASTER, ("0", "0"), ("1", "0.001"))).replace("\tANIM_trans\t", "\t# ")
        self.assertEqual(self.once(text)[1]["master"], 1)

    def test_blocks_without_a_mesh_and_other_places_stay(self):
        text = obj(block(APU_MASTER, ("0", "0"), ("1", "0.001"), tris=False), block(ELSEWHERE, ("0", "0"), ("1", "0.001")))
        self.assertEqual(self.once(text), (text, {"start": 0, "frozen": 0, "master": 0}))

    def test_start_and_strangers(self):
        out, report = self.once(obj(block(APU_START, ("0", "0"), ("2", "-0.0022")), block(ELSEWHERE, ("0", "0.5"), ("2", "0.4"))))
        self.assertEqual(report, {"start": 1, "frozen": 1, "master": 0})
        self.assertEqual(keys(out), [["0", "0", "0", "0"], ["1", "0", "0", "0"], ["2", "0", "-0.0022", "0"]])
        self.assertEqual(out.count("ANIM_trans_begin"), out.count("ANIM_trans_end"))


if __name__ == "__main__":
    unittest.main()
