"""Regression checks for the supplied saved ACF's serialization."""
import re
import struct
import tempfile
import unittest
from pathlib import Path
import hide_objects
import make_no_cabin_acf
from cockpit_draw_order import cockpit_decal_order_errors
from etacs_camera import PANEL_GROUP
from test_hide_objects import aircraft_file
from avionics_provider import AVIONICS_DATAREFS
from validate_aircraft import (acf_attachments, cabin_errors, native_panel_declaration,
                              cockpit_attachment_alignment_errors, validate, DOORS_DATAREFS, DOORS_VALUES, OIT_DEVICES,
                              MFD_SCREENS_ATTACHMENT, MFD_SCREENS_ANCHOR)


class SavedAcfTests(unittest.TestCase):
    def test_numeric_attachment_order_survives_lexical_property_order(self):
        text='\n'.join(f'P _obja/{index}/_v10_att_file_stl {path}' for index,path in (
            (0,'exterior/fuselage.obj'),
            (10,'interior/cockpit-panels/decal_labels.obj'),
            (2,'interior/cockpit-panels/panel_base.obj')))
        rows=acf_attachments(text)
        self.assertEqual([int(index) for index,_ in rows],[0,2,10])
        self.assertEqual(cockpit_decal_order_errors([path for _,path in rows]),[])

    def test_saved_empty_hidden_native_group_needs_no_generator_comment(self):
        for name in ('AVIONIC','AVIONICS'):
            self.assertTrue(native_panel_declaration(f'GROUP A380 NATIVE {name}\n  LOCKED\n  HIDE\nEND_GROUP\n'))

    def test_missing_flags_unrelated_groups_and_added_instruments_are_rejected(self):
        empty='GROUP A380 NATIVE AVIONIC\n  LOCKED\n  HIDE\nEND_GROUP\n'
        for value in ('',empty.replace('HIDE',''),empty.replace('A380 NATIVE AVIONIC','OTHER'),
                      empty+'gen_LED\n',empty.replace('HIDE','HIDE\n  gen_LED')):
            self.assertFalse(native_panel_declaration(value))

    def test_exactly_the_taxi_camera_may_follow_the_native_group(self):
        empty='GROUP A380 NATIVE AVIONIC\n  LOCKED\n  HIDE\nEND_GROUP\n'
        self.assertTrue(native_panel_declaration(empty+PANEL_GROUP))
        self.assertTrue(native_panel_declaration((empty+PANEL_GROUP).replace('\n','\r\n')))
        for value in (PANEL_GROUP,PANEL_GROUP+empty,empty+PANEL_GROUP*2,empty+PANEL_GROUP+'gen_LED\n',
                      empty+PANEL_GROUP.replace('EFIS_camera camera.png','EFIS_camera camera.png\n  gen_LED'),
                      empty+PANEL_GROUP.replace('POS 512','POS 0'),empty+PANEL_GROUP.replace('EFIS_camera','EFIS_horizon')):
            self.assertFalse(native_panel_declaration(value),value)

    def test_original_generator_marker_remains_supported(self):
        self.assertTrue(native_panel_declaration('# A380X FBW AVIONICS PLUGIN OWNS PFD, ND, EWD, FCU AND EFB REGIONS\n'))


class PluginsWithoutManifestTests(unittest.TestCase):
    native = Path(__file__).resolve().parents[1] / 'native'

    def test_the_doors_have_exactly_the_values_of_their_source(self):
        source = (self.native / 'doors/A380XDoors.c').read_text(encoding='utf-8')
        self.assertEqual({'a380x/xp12/' + name for name in DOORS_VALUES},
                         {name for name in re.findall(r'"(a380x/xp12/\w+/\w+)"', re.sub(r'(?s)cmd_names.*?\}\};', '', source))
                          if not re.search(rf'(?:FindDataRef|CreateCommand)\("{name}"', source)})
        for name, count in (('cabin/shade', 'SHADES'), ('cabin/bin', 'BINS'), ('doors/slide_ratio', 'SLIDES'), ('gear/height_m', 'GEAR_N')):
            self.assertIn(f'#define {count} {DOORS_VALUES[name]}\n', source)
        self.assertIn('a380x/xp12/gear/height_m[4]', DOORS_DATAREFS)
        self.assertNotIn('a380x/xp12/gear/height_m[5]', DOORS_DATAREFS)
        self.assertIn('a380x/xp12/surfaces/aileron_ground_up', DOORS_DATAREFS)

    def test_the_oit_has_exactly_the_devices_of_its_source(self):
        source = (self.native / 'oit/src/oit_xplm.c').read_text(encoding='utf-8')
        self.assertIn('"a380x.xp12.oit.%s", side_name[k]', source)
        sides = re.search(r'side_name\[\w*\] = \{([^}]*)\}', source).group(1)
        self.assertEqual(list(OIT_DEVICES), ['a380x.xp12.oit.' + side for side in re.findall(r'"(\w+)"', sides)])


class CockpitAttachmentTests(unittest.TestCase):
    controls = 'interior/cockpit-controls/controls.obj'

    def fixture(self, controls_yaw='180'):
        return (f'P _obja/0/_v10_att_file_stl {self.controls}\n'
                f'P _obja/0/_v10_att_psi_ref {controls_yaw}\n'
                f'P _obja/1/_v10_att_file_stl {MFD_SCREENS_ATTACHMENT}\n'
                'P _obja/1/_v10_att_psi_ref 180\n')

    def test_current_acf_regression_rotated_controls_is_rejected(self):
        errors = cockpit_attachment_alignment_errors(self.fixture('0'), self.controls)
        self.assertTrue(any('_v10_att_psi_ref' in e and 'misaligned' in e for e in errors))

    def test_matching_attachment_and_wrapped_angles_are_valid(self):
        for yaw in ('180', '-180', '540'):
            self.assertEqual(cockpit_attachment_alignment_errors(self.fixture(yaw), self.controls), [])

    def test_translation_and_parent_mismatches_are_rejected(self):
        for suffix in ('_v10_att_z_acf_prt_ref', '_v10_att_body', '_v10_att_gear', '_v10_att_wing'):
            text = self.fixture() + f'P _obja/0/{suffix} 3\n'
            self.assertTrue(cockpit_attachment_alignment_errors(text, self.controls), suffix)

    def test_visible_backing_catches_both_screen_and_controls_rotated(self):
        text = self.fixture('0').replace('_obja/1/_v10_att_psi_ref 180', '_obja/1/_v10_att_psi_ref 0')
        text += (f'P _obja/2/_v10_att_file_stl {MFD_SCREENS_ANCHOR}\n'
                 'P _obja/2/_v10_att_psi_ref 180\n')
        errors = cockpit_attachment_alignment_errors(text, self.controls)
        self.assertEqual(len(errors), 2)

    def test_missing_screen_is_left_to_existing_attachment_validation(self):
        self.assertEqual(cockpit_attachment_alignment_errors(
            f'P _obja/0/_v10_att_file_stl {self.controls}\n', self.controls), [])

    def test_invalid_transform_rejected(self):
        self.assertTrue(cockpit_attachment_alignment_errors(self.fixture('nan'), self.controls))


    def test_axis_switch_datarefs_are_checked(self):
        """SEAT BELTS and NO MOBILE: a manipulator that steps through a range of a dataref"""
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'objects/interior').mkdir(parents=True)
            (root / 'A380X-XP12.acf').write_text('P _obja/0/_v10_att_file_stl interior/switches.obj\nP _obja/0/_obj_flags 2048\n')
            (root / 'datarefs.txt').write_text('sim/cockpit2/switches/no_smoking int y enum\n')
            line = 'ATTR_manip_axis_switch_up_down up_down 0 2 1 0 {} NO MOBILE - OFF / AUTO / ON'
            def errors(manipulator):
                (root / 'objects/interior/switches.obj').write_text(f'I\n800\nOBJ\n\nPOINT_COUNTS 0 0 0 0\n{manipulator}\n')
                return [e for e in validate(root, root / 'datarefs.txt')['errors'] if 'manipulator' in e]
            self.assertEqual(errors(line.format('sim/cockpit2/switches/no_smoking')), [])
            self.assertIn('not in native catalog', errors(line.format('sim/cockpit2/switches/no_smokin'))[0])
            self.assertIn('malformed axis-switch', errors('ATTR_manip_axis_switch_up_down up_down 0 2 1 sim/cockpit2/switches/no_smoking')[0])

    def test_rain_glass(self):
        """the cockpit windows (docs/COCKPIT_GLASS.md): how the glass is attached, its rain pictures, and what moves wipers and heat"""
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'objects').mkdir()
            (root / 'datarefs.txt').write_text('sim/cockpit2/ice/ice_window_heat_on_window int[4] y boolean\n')
            for name in ('clear', 'wiped'):
                (root / f'objects/{name}.png').write_bytes(b'\x89PNG\r\n\x1a\n' + struct.pack('>I4s2I5B', 13, b'IHDR', 256, 256, 8, 6, 0, 0, 0))
            def errors(flags=8194, wiped='wiped.png', sweep='a380x/xp12/wipers/captain_sweep', heat='sim/cockpit2/ice/ice_window_heat_on_window[1]', row=''):
                (root / 'A380X-XP12.acf').write_text(f'P _obja/0/_v10_att_file_stl glass.obj\nP _obja/0/_obj_flags {flags}\n{row}')
                (root / 'objects/glass.obj').write_text(
                    f'I\n800\nOBJ\nTEXTURE clear.png\nRAIN_scale 0.5\nWIPER_texture {wiped}\nTHERMAL_source2 1 45 {heat}\n'
                    f'WIPER_param {sweep} 0.0 1.0 0.02\nPOINT_COUNTS 0 0 0 0\n')
                return [e for e in validate(root, root / 'datarefs.txt')['errors'] if e.startswith('glass.obj')]
            self.assertEqual([e for e in errors() if 'captain_sweep' not in e], [])
            self.assertTrue(any('captain_sweep' in e and 'verified provider' in e for e in errors()))         # nobody in this aircraft moves it
            self.assertTrue(any('8194' in e for e in errors(flags=8)))
            self.assertTrue(any('_obj_hide_dataref' in e for e in errors(row='P _obja/0/_obj_hide_dataref some/value\n')))   # X-Plane stops at a warning
            self.assertTrue(any('gone.png' in e for e in errors(wiped='gone.png')))
            self.assertTrue(any('ice_window_heat_on_windo' in e for e in errors(heat='sim/cockpit2/ice/ice_window_heat_on_windo[1]')))


class TextureMemoryTests(unittest.TestCase):
    """docs/TEXTURES.md: what every computer has to hold in video memory"""
    def aircraft(self, root, *objects):
        """objects: (name, flags, width of its RGBA texture)"""
        (root / 'objects').mkdir()
        (root / 'A380X-XP12.acf').write_text(''.join(f'P _obja/{i}/_obj_flags {flags}\nP _obja/{i}/_v10_att_file_stl {name}.obj\n'
                                                     for i, (name, flags, _width) in enumerate(objects)))
        for name, _flags, width in objects:
            (root / f'objects/{name}.obj').write_text(f'I\n800\nOBJ\nTEXTURE {name}.png\nPOINT_COUNTS 0 0 0 0\n')
            (root / f'objects/{name}.png').write_bytes(b'\x89PNG\r\n\x1a\n' + struct.pack('>I4s2I5B', 13, b'IHDR', width, width, 8, 6, 0, 0, 0))

    def test_hi_res_only_with_small_lettering(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self.aircraft(root, ('decal_labels', 13, 2048), ('cabin_seat', 13, 1024), ('cabin_wall', 9, 1024), ('wing', 24, 4096))
            result = validate(root)
            self.assertEqual([e for e in result['errors'] if 'hi-res' in e], [
                'cabin_seat.obj: "hi-res" in the ACF without small lettering; run texture_sets.py everyone, or add it to LETTERING there'])
            self.assertEqual(result['texture_memory_mb'], {'total': 29, 'never_lowered': 7})
            (root / 'A380X-XP12.acf').write_text((root / 'A380X-XP12.acf').read_text().replace('1/_obj_flags 13', '1/_obj_flags 9'))
            result = validate(root)
            self.assertEqual((result['errors'], result['texture_memory_mb']['never_lowered']), ([], 5))
            (root / 'objects/wing.dds').write_bytes(b'DDS ')
            self.assertEqual(validate(root)['errors'], ['wing.obj: DDS overrides portable PNG: wing.png'])

    def test_limits(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            self.aircraft(root, ('decal_a', 13, 16384), ('wing_a', 24, 16384), ('wing_b', 24, 16384), ('wing_c', 24, 16384))
            self.assertEqual(validate(root)['errors'], [
                'all textures need 1365 MB of video memory, at most 1300: docs/TEXTURES.md',
                'the textures X-Plane can never lower ("hi-res") need 341 MB of video memory, at most 320: docs/TEXTURES.md'])


class CabinTests(unittest.TestCase):
    """docs/NO_CABIN.md: the switches of the objects and the aircraft file without a cabin"""
    published = {name for name in AVIONICS_DATAREFS if name.startswith(hide_objects.HIDE)}

    def test_the_switches_and_their_provider(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'A380X-XP12.acf').write_bytes(aircraft_file().encode('latin1'))
            errors = cabin_errors(root, aircraft_file(), self.published)
            self.assertIn('A380X-XP12.acf: interior/cargo/holds.obj: _obj_hide_dataref is missing, should be a380x/xp12/hide/cargo; run tools/hide_objects.py', errors)
            text = hide_objects.apply(aircraft_file())
            (root / 'A380X-XP12.acf').write_bytes(text.encode('latin1'))
            self.assertEqual(cabin_errors(root, text, self.published), ['A380X-XP12_NoCabin.acf is missing: run tools/make_no_cabin_acf.py'])
            (root / 'A380X-XP12_NoCabin.acf').write_bytes(make_no_cabin_acf.convert(text).encode('latin1'))
            self.assertEqual(cabin_errors(root, text, self.published), [])
            self.assertEqual(cabin_errors(root, text, self.published - {'a380x/xp12/hide/slides'}), ['_obj_hide_dataref has no verified provider: a380x/xp12/hide/slides'])
            self.assertEqual(len(cabin_errors(root, text, self.published - {'a380x/xp12/hide/far'})), len(hide_objects.FAR))
            (root / 'A380X-XP12_NoCabin.acf').write_bytes(b'by hand')
            self.assertEqual(cabin_errors(root, text, self.published), ['A380X-XP12_NoCabin.acf is old: run tools/make_no_cabin_acf.py'])

    def test_a_whole_aircraft(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            text = hide_objects.apply(aircraft_file())
            empty = 'I\n800\nOBJ\n\nPOINT_COUNTS 0 0 0 0\n'
            for values in (*hide_objects.read(text).values(), {hide_objects.FILE: hide_objects.CLOSED}):
                path = root / 'objects' / values[hide_objects.FILE]
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(empty)
            (root / 'A380X-XP12.acf').write_bytes(text.encode('latin1'))
            (root / 'A380X-XP12_NoCabin.acf').write_bytes(make_no_cabin_acf.convert(text).encode('latin1'))
            def about(*words): return [e for e in validate(root)['errors'] if any(word in e for word in words)]
            self.assertEqual(about('NoCabin', 'hide_objects', 'stand_in'), [])
            self.assertEqual(len(about('no verified provider')), 11, 'four values and seven distances: this package has no plugin')
            closed = root / 'objects' / hide_objects.CLOSED
            closed.write_text(empty.replace('0 0 0 0', '3 0 0 0'))
            self.assertEqual(about('stand_in'), [f'{hide_objects.CLOSED}: vertex/index count mismatch [3, 0, 0, 0] vs 0/0'])
            closed.unlink()
            self.assertEqual(about('stand_in'), [f'Missing object: {hide_objects.CLOSED}'])
            for path, errors in ((MFD_SCREENS_ATTACHMENT, 0), (f'interior/cockpit-panels/{hide_objects.FAR[6][0]}.obj', 1), ('interior/cabin/cabin_floor.obj', 1)):
                (root / 'objects' / path).parent.mkdir(parents=True, exist_ok=True)
                (root / 'objects' / path).write_text(empty + 'ATTR_cockpit_device a380x.xp12.pfd.captain 1 19 1\n')
                self.assertEqual(len([e for e in about('live display') if e.startswith(path)]), errors, path)


if __name__=='__main__':unittest.main()
