#!/usr/bin/env python3
"""tools/cockpit_feedback_contract.py and tools/cockpit_feedback.py."""
import math
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import cockpit_feedback as cf  # noqa: E402
import cockpit_feedback_contract as contract  # noqa: E402
from obj8_numbers import has_exponent  # noqa: E402

AIRCRAFT = ROOT / 'output/A380X-XP12'


class Contract(unittest.TestCase):
    def test_ids_and_datarefs_unique(self):
        ids = [c.id for c in contract.CONTROLS]
        self.assertEqual(len(ids), len(set(ids)))
        self.assertEqual(len(contract.DATAREFS), len(set(contract.DATAREFS)))
        self.assertTrue(all(ref.startswith('a380x/xp12/') for ref in contract.DATAREFS))
        self.assertTrue(all(cmd.startswith('a380x/xp12/') for cmd in contract.COMMANDS))

    def test_generated_table_is_current(self):
        table = (ROOT / 'native/avionics/a380x_cockpit_feedback_table.h').read_text()
        self.assertEqual(table, contract.emit_c_table())

    def test_kinds(self):
        for c in contract.CONTROLS:
            self.assertIn(c.kind, ('press', 'selector', 'switch', 'follow', 'static', 'toggle', 'rotary'))
            if c.kind in ('toggle', 'rotary'):
                self.assertTrue(0.0 <= c.initial <= 1.0 and c.travel >= 0.0, c.id)
            if c.kind == 'rotary':
                self.assertTrue(0.0 < c.step <= 1.0 and len(c.commands) in (0, 2), c.id)
            if c.kind == 'press':
                self.assertTrue(c.commands, c.id)
            if c.kind in ('selector', 'switch'):
                self.assertTrue(0 <= c.default < c.positions, c.id)
            if c.click and c.kind != 'follow':
                self.assertIsNotNone(contract.click_manipulator(c))

    def test_lamp_rules(self):
        from ovhd_lamps_contract import LEGENDS
        latches = {c.commands[0] for c in contract.CONTROLS if c.kind == 'press' and c.latch >= 0}
        presses = {c.dataref for c in contract.CONTROLS if c.kind == 'press'}
        for c in contract.CONTROLS:
            for lamp in c.lamps:
                if not lamp.rule:
                    continue
                rule, *args = lamp.rule.split(':')
                self.assertIn(rule, contract.LAMP_RULES, lamp.dataref)
                if rule == 'efis':
                    self.assertIn(args[0], ('0', '1'))
                    self.assertIn(args[1], contract.EFIS_FIELDS)
                elif rule in ('eng_fire', 'eng_fault'):
                    self.assertIn(int(args[0]), range(4))
                elif rule == 'pressed':
                    self.assertIn(args[0], presses)
                elif rule in ('latch_off', 'latch_on'):
                    self.assertIn(args[0], latches)
                self.assertIsNotNone(lamp.cell, lamp.dataref)
        # the painted cells are free of the overhead legend cells and of each other
        cells = [cell for _t, _c, cell in contract.EXTRA_LEGEND_CELLS.values()]
        self.assertEqual(len(cells), len(set(cells)))
        self.assertFalse(set(cells) & {cell for _t, _c, cell in LEGENDS.values()})

    def test_the_fire_test_lights_the_eng_master_fire_lights(self):
        source = (ROOT / 'native/avionics/a380x_cockpit_feedback.inc').read_text()
        key = [c.dataref for c in contract.CONTROLS if c.id == 'fire_test']
        self.assertEqual(source.count('r->arg : "%s";' % key[0]), 1)

    def test_hooked_commands_belong_to_other_modules(self):
        from avionics_provider import KCCU_COMMANDS, SD_COMMANDS
        from ovhd_lamps_contract import COMMANDS as OVHD_COMMANDS
        from avionics_provider import GLARESHIELD_COMMANDS
        others = (set(KCCU_COMMANDS) | set(SD_COMMANDS) | set(OVHD_COMMANDS) | set(contract.RMP_COMMANDS)
                  | set(GLARESHIELD_COMMANDS) | {'sim/oxy/crew_valve_toggle'})
        self.assertTrue(set(contract.hooked_commands()) <= others)
        self.assertNotIn('a380x/xp12/ecam/sd/engine', contract.hooked_commands())  # ENG keeps its own motion


@unittest.skipUnless(cf.DEFAULT_SOURCE.is_file(), 'FBW cockpit glTF not available')
class Motion(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = cf.Source(cf.DEFAULT_SOURCE)
        cls.by_id = {c.id: c for c in contract.CONTROLS}

    def test_press_runs_zero_to_one(self):
        m = cf.compile_motion(self.source, self.by_id['ecam_hyd'])
        stage = m['stages'][0]
        self.assertEqual(stage['kind'], 'translation')
        self.assertEqual((stage['values'][0], stage['values'][-1]), (0.0, 1.0))
        travel = sum(v * v for v in stage['poses'][-1]) ** .5
        self.assertTrue(0.0003 < travel < 0.002, travel)

    def test_selector_keys_are_detents(self):
        m = cf.compile_motion(self.source, self.by_id['switching_att_hdg'])
        stage = m['stages'][0]
        self.assertEqual(stage['kind'], 'rotation')
        self.assertEqual(stage['values'], [0.0, 1.0, 2.0])
        self.assertAlmostEqual(abs(stage['axis'][2]), 0.94, places=2)   # panel normal, not in-plane

    def test_switch_values_rise_with_the_lever(self):
        m = cf.compile_motion(self.source, self.by_id['captain_console_floor_lt'])
        self.assertEqual(sorted(m['stages'][0]['values']), [0.0, 1.0, 2.0])

    def test_emitted_numbers_have_no_exponent(self):
        for cid in ('ecam_hyd', 'switching_fms', 'eng1_master_decals', 'kccu_captain_a'):
            for line in cf.stage_lines(cf.compile_motion(self.source, self.by_id[cid])):
                self.assertFalse(has_exponent(line), line)

    def test_efis_option_bars_sit_beside_their_arrow(self):
        """The lit bar is on the key, clear of the printed arrow (it used to be a lit copy of the arrow)."""
        up = (0.0, 0.938 / math.hypot(0.347, 0.938), 0.347 / math.hypot(0.347, 0.938))
        span = lambda points: (min(p[1] * up[1] + p[2] * up[2] for p in points),
                               max(p[1] * up[1] + p[2] * up[2] for p in points))
        for short in ('CS', 'FO'):
            for key, _field in contract.EFIS_OPTION_KEYS:
                face = f'PUSH_EFIS_{short}_{key}_SEQ2'
                faces = lambda name: [p for _m, ts, _c in self.source.primitives(self.source.names[name])
                                      for t in ts for p in t]
                bar, arrow, body = span([p for t in cf._bar_triangles(self.source, face) for p in t]), \
                    span(faces(face)), span(faces(face.removesuffix('_SEQ2')))
                self.assertTrue(bar[0] > arrow[1] or bar[1] < arrow[0], face)            # not over the arrow
                self.assertTrue(body[0] < bar[0] and bar[1] < body[1], face)              # on the key
                self.assertEqual(bar[0] > arrow[1], key not in ('VOR', 'ADF', 'WX', 'TERR', 'TRAF'), face)

    def test_part_way_steps_hold_still_at_both_ends(self):
        stage = dict(kind='rotation', dataref='a380x/xp12/cockpit/captain_table', axis=(1.0, 0.0, 0.0),
                     pivot=(0.0, 0.0, 0.0), values=[0.5, 0.75], poses=[0.0, 90.0])
        keys = lambda s: [l.split('\t')[1:] for l in cf.stage_lines([s]) if l.startswith('ANIM_rotate_key')]
        self.assertEqual(keys(stage), [['0.5', '0'], ['0.75', '90']])
        self.assertEqual(keys(dict(stage, hold=(0.0, 1.0))), [['0', '0'], ['0.5', '0'], ['0.75', '90'], ['1', '90']])
        self.assertEqual(keys(dict(stage, values=[0.0, 1.0], hold=(0.0, 1.0))), [['0', '0'], ['1', '90']])

    def test_tables_hold_still_at_both_ends(self):
        for side in ('captain', 'first_officer'):
            for part in ('table', 'meal_table', 'keyboard'):
                motion = cf.compile_motion(self.source, self.by_id[f'{part}_{side}'])
                for node_stages in motion['nodes'].values():
                    for stage in (s for s in node_stages if len(s['values']) > 1):    # one key is constant
                        values = [v for v, _p in cf.held_keys(stage)]
                        self.assertEqual((values[0], values[-1]), (0.0, 1.0), (part, side))

    def test_foreign_quad_follows_key_once(self):
        stage = dict(kind='translation', dataref='a380x/xp12/glareshield/master_warning_left_pressed',
                     values=[0.0, 1.0], poses=[(0, 0, 0), (0, -0.001, 0)], times=[0, 1])
        motion = dict(stages=[stage], chain=lambda _i: [stage], face_index={'FACE_SEQ1': 7})
        text = '\n'.join(['# FCU ANNUNCIATOR FACE_SEQ1', 'ANIM_begin', 'ANIM_hide\t-0.5\t0.5\tlit', 'TRIS\t10\t6',
                          'ANIM_end', '# FCU ANNUNCIATOR OTHER_SEQ1', 'ANIM_begin', 'TRIS\t16\t6', 'ANIM_end'])
        face = lambda line: line.split()[-1]
        out, done = cf.follow_foreign_quads(text, {'FACE_SEQ1': motion}, face)
        self.assertEqual(done, ['FACE_SEQ1'])
        self.assertIn(f'{cf.MARKER} FOLLOW FACE_SEQ1\nANIM_begin\nANIM_trans_begin\t{stage["dataref"]}', out)
        self.assertIn('TRIS\t16\t6', out.split('OTHER_SEQ1')[1])          # other quads untouched
        again, done = cf.follow_foreign_quads(out, {'FACE_SEQ1': motion}, face)
        self.assertEqual((again, done), (out, []))                         # re-running is a no-op

    def test_pruned_control_takes_its_guard_along(self):
        def block(name, *inner):
            return [f"{cf.MARKER} CLICK {name}", "ANIM_begin", *inner, "ANIM_end"]
        gone = sorted(cf.REMOVED_CONTROL_IDS)[0]
        plain, kept = ["\tTRIS\t0\t6"], block("somebody_else", "TRIS\t12\t6")
        guarded = ["TRIS\t0\t6", "ANIM_begin", "ANIM_hide\t-1\t0.6\ta380x/xp12/guard", "TRIS\t6\t6", "ANIM_end", "ATTR_manip_none"]
        for inner in (plain, guarded, ["\tANIM_begin", "\tTRIS\t0\t6", "\tANIM_end"]):
            text, removed = cf.prune_clicks("\n".join(["A", *block(gone, *inner), *kept, "Z"]), [])
            self.assertEqual((text.split("\n"), removed), (["A", *kept, "Z"], [gone]))


@unittest.skipUnless((AIRCRAFT / cf.CONTROLS_OBJ).is_file(), 'installable aircraft not present')
class InstalledAircraft(unittest.TestCase):
    def test_every_clickable_control_has_a_target(self):
        text = (AIRCRAFT / cf.CONTROLS_OBJ).read_text(encoding='latin-1')
        for c in contract.CONTROLS:
            if contract.click_manipulator(c):
                self.assertIn(f'{cf.MARKER} CLICK {c.id}\n', text, c.id)
            for lamp in c.lamps:
                if lamp.cell is not None:
                    self.assertIn(f'{cf.MARKER} LAMP {c.id} {lamp.face}\n', text)

    def test_every_control_moves_visible_geometry(self):
        files = {p.name: p.read_text(encoding='latin-1') for d in cf.PANEL_DIRS for p in (AIRCRAFT / d).glob('*.obj')
                 if not p.name.startswith('._')}
        source = cf.Source(cf.DEFAULT_SOURCE) if cf.DEFAULT_SOURCE.is_file() else None
        if source is not None:
            motions = cf.link_motions(source, [cf.compile_motion(source, c) for c in contract.CONTROLS])
            owned = {m['control'].id for m in motions if cf.mesh_targets(source, m)}
            owns_mesh = owned.__contains__
        for c in contract.CONTROLS:
            if c.kind == 'static':
                continue
            if source is not None:   # a material with no exported OBJ (e.g. the RMP glass guard) has nothing to move
                materials = {m for i in source.descendants(source.names[c.node]) for m, _t, _n in source.primitives(i)}
                if not any(name.endswith(m + '.obj') for name in files for m in materials):
                    continue
                if not owns_mesh(c.id):   # moves only nodes below it that another control owns
                    continue
            self.assertTrue(any(f'{cf.MARKER} {c.id} ' in t for t in files.values()), c.id)

    def test_range_knobs_spin_on_one_axis(self):
        from fix_euler_knobs import MARKER as EULER
        knob = (AIRCRAFT / 'objects/interior/cockpit-panels/panel_a380_cockpit_mip_knob01_4k.obj').read_text(encoding='latin-1')
        self.assertEqual(knob.count(EULER), 2)
        for side in ('captain', 'first_officer'):
            self.assertEqual(knob.count(f'ANIM_rotate_begin\t') and
                             sum(1 for line in knob.splitlines()
                                 if line.strip().startswith('ANIM_rotate_begin') and line.endswith(f'{side}/range_index')), 1)

    def test_rmp_screens(self):
        text = (AIRCRAFT / cf.SCREENS_OBJ).read_text(encoding='latin-1')
        self.assertEqual(text.count(cf.RMP_MARKER), 1)
        for device in contract.RMP_DEVICES:
            self.assertEqual(text.count(f'ATTR_cockpit_device\t{device}\t'), 1)

    def test_rmp_pictures_are_not_mirrored(self):
        text = (AIRCRAFT / cf.SCREENS_OBJ).read_bytes().decode('latin-1')
        self.assertEqual(cf.unmirror_screens(text), text)

    def test_manifest_section(self):
        import json
        doc = json.loads((AIRCRAFT / cf.PROVIDER_MANIFEST).read_text())
        self.assertEqual(doc['cockpit_feedback']['commands'], list(contract.COMMANDS))
        self.assertEqual(doc['cockpit_feedback']['datarefs'], list(contract.DATAREFS))
        self.assertEqual(doc['cockpit_feedback']['rmp_commands'], list(contract.RMP_COMMANDS))
        self.assertEqual(doc['cockpit_feedback']['cockpit_devices'], list(contract.RMP_DEVICES))



class RmpScreenTests(unittest.TestCase):
    """Needs no aircraft: a screen on the pedestal and one on the overhead, whose picture has its top aft"""
    def text(self, top, normal):
        """crew right is -x; top: the z to which the top of the picture points"""
        rows = [f'VT\t{-.05 * (1 if u else -1)}\t0\t{.03 * top * (1 if v else -1)}\t0\t{normal}\t0\t{u}\t{v}' for u, v in ((0, 0), (0, 1), (1, 1), (1, 0))]
        return '\n'.join([*rows, *(f'IDX\t{i}' for i in (0, 1, 2, 0, 2, 3)), 'ATTR_cockpit_device\ta380x.xp12.rmp.3\t1\t30\t1', 'TRIS\t0\t6', ''])

    def test_pedestal_top_is_forward_and_overhead_top_is_aft(self):
        for top, normal in ((1, 1), (-1, -1)):
            right = self.text(top, normal)
            self.assertEqual(cf.unmirror_screens(right), right)
            wrong = self.text(-top, normal)
            fixed = cf.unmirror_screens(wrong)
            self.assertNotEqual(fixed, wrong)
            self.assertEqual(cf.unmirror_screens(fixed), fixed)
            places = lambda t: {tuple(map(float, q.split()[1:])) for q in t.splitlines() if q.startswith('VT')}
            self.assertEqual(places(fixed), places(right))


if __name__ == '__main__':
    unittest.main()
