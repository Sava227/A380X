# SPDX-License-Identifier: GPL-3.0-or-later
"""The taxi camera in the aircraft file: the instrument, its files, the command for an existing aircraft."""
import contextlib
import io
from pathlib import Path
import re
import struct
import tempfile
import unittest

import avionics_panel_layout as layout
import etacs_camera as camera
from avionics_provider import AVIONICS_DATAREFS, EFIS_COMMANDS, ETACS_DATAREFS

AVIONICS = Path(__file__).resolve().parents[1] / 'native/avionics'
FEET = 0.3048
ACF_LINES = ('A', '1200 Version', 'P acf/_EFIS_camera_xyz/0 -1.738844991', 'P acf/_EFIS_camera_xyz/1 10.990813255',
             'P acf/_EFIS_camera_xyz/2 18.897638321', 'P acf/_EFIS_camera_xyz/count 3', 'P acf/_author J\xf6rg \xe9',
             'P acf/_camera_fov_zoom 60.000000000', 'P acf/_camera_offset_psi 0.000000000', 'P acf/_camera_offset_the 0.000000000',
             'P acf/_cgY 2.799999952', 'P acf/_cgZ 99.108001709', 'PANEL_3D_BEGIN', 'GROUP A380 NATIVE AVIONIC', '  LOCKED', '  HIDE',
             'END_GROUP', 'PANEL_3D_END', 'P acf/_after 1')
ACF = '\n'.join(ACF_LINES) + '\n'
OBJ = ('I\n800\nOBJ\nATTR_manip_command\tbutton\ta380x/xp12/efis/captain/ls_toggle\tCAPT LS\n'
       'ATTR_manip_command\tbutton\ta380x/xp12/efis/captain/taxi_toggle\tCAPT TAXI - ETACS unavailable\nTRIS 0 6\n'
       'ATTR_manip_command\tbutton\ta380x/xp12/efis/first_officer/taxi_toggle\tFO TAXI - ETACS unavailable\n')


class InstrumentTests(unittest.TestCase):
    def test_group_is_what_plane_maker_writes(self):
        self.assertEqual(camera.PANEL_GROUP.split('\n'), [
            'GROUP A380 ETACS CAMERA', '  SHOW_EQUAL 1.000000 a380x/xp12/etacs/camera_shown', '  GROUP_OPEN',
            '  EFIS_camera camera.png', '    POS 512.000000 872.000000', '    DATAREF ', '    LIGHT_MODE MECHANICAL',
            '    LIGHT_RHEOSTAT -1', '    BUS_SRC 1', '    KEY_FRAME 0.000000 0.000000 1.000000', '    KEY_FRAME 1.000000 1.000000',
            '', 'END_GROUP', ''])

    def test_plugin_and_tools_mean_the_same_rectangle_and_the_same_camera(self):
        header = (AVIONICS / 'a380x_etacs.h').read_text(encoding='utf-8')
        number = {name: float(value) for name, value in re.findall(r'^#define (ETACS_\w+) ([\d.]+)', header, re.M)}
        left, bottom, right, top = layout.ETACS_CAMERA_RECT
        self.assertEqual((number['ETACS_LEFT'], number['ETACS_BOTTOM'], number['ETACS_PX']), (left, bottom, right - left))
        self.assertEqual(right - left, top - bottom)
        self.assertEqual(layout.ETACS_CAMERA_POS, ((left + right) / 2, (bottom + top) / 2))
        belly = [float(v) for v in re.search(r'\{(0\.), *(-[\d.]+), *(-[\d.]+), *(-[\d.]+), *174\}', header).groups()]
        cg = {key: float(value) for key, value in re.findall(r'^P acf/(_cg[YZ]) ([\d.]+)$', ACF, re.M)}
        feet = [belly[0] / FEET, cg['_cgY'] + belly[1] / FEET, cg['_cgZ'] + belly[2] / FEET]
        for axis in range(3):
            self.assertAlmostEqual(camera.ACF_VALUES[f'acf/_EFIS_camera_xyz/{axis}'], feet[axis], delta=.01)
        self.assertEqual(camera.ACF_VALUES['acf/_camera_offset_the'], belly[3])
        self.assertEqual(camera.ACF_VALUES['acf/_camera_fov_zoom'], number['ETACS_FOV'])

    def test_plugin_registers_what_the_panel_and_the_provider_name(self):
        source = (AVIONICS / 'a380x_etacs.inc').read_text(encoding='utf-8')
        names = re.findall(r'"(a380x/xp12/etacs/\w+)"', source.split('etacs_out_names[ETO_COUNT] = {', 1)[1].split('};', 1)[0])
        self.assertEqual(tuple(names), ETACS_DATAREFS)
        self.assertTrue(set(ETACS_DATAREFS) <= set(AVIONICS_DATAREFS))
        self.assertIn(re.search(r'SHOW_EQUAL \S+ (\S+)', camera.PANEL_GROUP).group(1), ETACS_DATAREFS)
        self.assertTrue(set(camera.TAXI_COMMANDS) <= set(EFIS_COMMANDS))
        self.assertEqual(tuple(re.findall(r'\{"(\w+\.a3ov)", ETACS_', source)), camera.OVERLAY_NAMES)
        self.assertEqual(sorted(path.name for path in camera.OVERLAYS.iterdir()), sorted(camera.OVERLAY_NAMES))

    def test_no_display_of_the_panel_lies_in_the_camera(self):
        rects = []
        def collect(value):
            if len(value) == 4 and all(isinstance(v, int) for v in value):
                rects.append(value)
            else:
                for part in value:
                    collect(part)
        for name in dir(layout):
            if re.search(r'PANEL_RECTS?$', name) and name != 'EFB_PANEL_RECT':     # the retired flyPad target may
                collect(getattr(layout, name))
        self.assertGreater(len(rects), 20)
        left, bottom, right, top = layout.ETACS_CAMERA_RECT
        for a, b, c, d in rects:
            self.assertTrue(c <= left or a >= right or d <= bottom or b >= top, (a, b, c, d))
        self.assertTrue(0 <= left < right <= layout.PANEL_SIZE[0] and 0 <= bottom < top <= layout.PANEL_SIZE[1])

    def test_size_file_and_empty_artwork(self):
        files = camera.efis_files()
        self.assertEqual(files['camera.txt'], b'A\n750 version\ndx\tdy\t\tsize of display in pixels\n640\t640')
        from PIL import Image
        for name, size in (('camera.png', 640), ('camera-1.png', 10)):
            with Image.open(io.BytesIO(files[name])) as image:
                self.assertEqual((image.size, image.mode, image.getextrema()), ((size, size), 'RGBA', ((0, 0),) * 4))


class CommandTests(unittest.TestCase):
    def aircraft(self, folder: str, acf: str = ACF, obj: str = OBJ) -> Path:
        root = Path(folder) / 'aircraft'
        (root / camera.CONTROLS).parent.mkdir(parents=True)
        (root / camera.CONTROLS).write_bytes(obj.encode('latin-1'))
        (root / camera.ACF).write_bytes(acf.encode('latin-1'))
        return root

    @staticmethod
    def run_command(*arguments) -> tuple[int, str]:
        said = io.StringIO()
        with contextlib.redirect_stdout(said):
            code = camera.main([str(argument) for argument in arguments])
        return code, said.getvalue()

    @staticmethod
    def files(root: Path) -> dict[str, bytes]:
        return {str(path.relative_to(root)): path.read_bytes() for path in sorted(root.rglob('*')) if path.is_file()}

    def test_only_the_wanted_lines_change_and_a_second_run_changes_nothing(self):
        with tempfile.TemporaryDirectory() as folder:
            root, out = self.aircraft(folder), Path(folder) / 'out'
            before = self.files(root)
            self.assertEqual(self.run_command('--check', root)[0], 1)
            code, said = self.run_command(root, out)
            self.assertEqual((code, self.files(root)), (0, before))
            new = self.files(out)
            self.assertEqual(sorted(new), sorted([str(camera.ACF), str(camera.CONTROLS),
                *(f'{folder}/{name}' for folder in camera.EFIS_FOLDERS for name in camera.efis_files()),
                *(f'plugins/A380XAvionics/etacs/{name}' for name in camera.OVERLAY_NAMES)]))
            old_lines, new_lines = ACF.split('\n'), new[str(camera.ACF)].decode('latin-1').split('\n')
            at = new_lines.index(camera.GROUP_NAME)
            group = new_lines[at:at + 13]
            self.assertEqual('\n'.join(group) + '\n', camera.PANEL_GROUP)
            self.assertEqual((new_lines[at - 1], new_lines[at + 13]), ('END_GROUP', 'PANEL_3D_END'))
            del new_lines[at:at + 13]
            changed = [(a, b) for a, b in zip(old_lines, new_lines) if a != b]
            self.assertEqual(len(old_lines), len(new_lines))
            self.assertEqual([b for _, b in changed], ['P acf/_EFIS_camera_xyz/0 0.000000000', 'P acf/_EFIS_camera_xyz/1 -5.610000000',
                'P acf/_EFIS_camera_xyz/2 42.930000000', 'P acf/_camera_fov_zoom 79.400000000', 'P acf/_camera_offset_the -17.100000000'])
            obj = new[str(camera.CONTROLS)].decode('latin-1')
            self.assertEqual(obj, OBJ.replace('ETACS unavailable', 'taxi camera on the PFD'))
            self.assertEqual(said.count('\n'), 5 + 1 + 2 + 6 + 3 + 1)   # values, group, tooltips, files, pictures, summary
            code, _ = self.run_command('--in-place', root)
            self.assertEqual((code, self.files(root)), (0, {**before, **new}))
            self.assertEqual(self.run_command('--check', root), (0, 'taxi camera: complete\n'))
            self.assertEqual(self.run_command('--in-place', root), (0, 'Nothing to change\n'))
            self.assertEqual(self.run_command(root, Path(folder) / 'again'), (0, 'Nothing to change\n'))
            self.assertFalse((Path(folder) / 'again').exists())

    def test_numbers_as_the_simulator_saves_them_are_no_change(self):
        text, _ = camera.patch_acf(ACF)
        for value in ('-5.610000000', '42.930000000', '79.400000000', '-17.100000000'):
            nearest = struct.unpack('f', struct.pack('f', float(value)))[0]
            self.assertIn(value, text)
            text = text.replace(value, f'{nearest:.9f}')
        self.assertIn('79.400001526', text)
        self.assertEqual(camera.patch_acf(text), (text, []))

    def test_windows_line_ends_stay(self):
        text, _ = camera.patch_acf(ACF.replace('\n', '\r\n'))
        self.assertEqual(text.replace('\r\n', '\n'), camera.patch_acf(ACF)[0])
        self.assertEqual(text.count('\n'), text.count('\r\n'))
        self.assertEqual(camera.patch_acf(text), (text, []))
        obj, said = camera.patch_controls(OBJ.replace('\n', '\r\n'))
        self.assertEqual((obj.replace('\r\n', '\n'), len(said)), (camera.patch_controls(OBJ)[0], 2))

    def test_the_radar_and_mailbox_keys_no_longer_say_that_they_do_nothing(self):
        old = OBJ + ''.join(f'ATTR_manip_command\tbutton\ta380x/xp12/efis/{side}/wx_toggle\t{who} WX - weather radar INOP\n'
                            f'ATTR_manip_command\tbutton\ta380x/xp12/kccu/{side}/mailbox\t{who} KCCU - MAILBOX (no MFD function)\n'
                            for side, who in (('captain', 'CAPT'), ('first_officer', 'FO')))
        text, said = camera.patch_controls(old)
        self.assertNotIn('INOP', text)
        self.assertNotIn('no MFD function', text)
        self.assertIn('wx_toggle\tCAPT WX - weather radar\n', text)
        self.assertEqual(len(said), 6)
        self.assertEqual(camera.patch_controls(text), (text, []))

    def test_an_older_camera_group_of_ours_is_replaced(self):
        text, _ = camera.patch_acf(ACF)
        older = text.replace('POS 512.000000 872.000000', 'POS 192.000000 552.000000').replace('    BUS_SRC 1\n', '')
        patched, notes = camera.patch_acf(older)
        self.assertEqual((patched, len(notes)), (text, 1))
        self.assertIn('replaced', notes[0])
        self.assertEqual(camera.patch_acf(text.replace(camera.PANEL_GROUP, camera.PANEL_GROUP * 2))[0], text)

    def test_a_strange_aircraft_is_refused_and_nothing_is_written(self):
        foreign = ACF.replace('PANEL_3D_END', 'GROUP Mirror\n  EFIS_camera mirror.png\n    POS 1 1\nEND_GROUP\nPANEL_3D_END')
        for acf, obj in ((foreign, OBJ), (ACF.replace('P acf/_camera_fov_zoom', 'P acf/_other'), OBJ), (ACF + ACF_LINES[2] + '\n', OBJ),
                         (ACF.replace('PANEL_3D', 'PANEL_2D'), OBJ), (ACF, OBJ.replace('first_officer', 'someone'))):
            with tempfile.TemporaryDirectory() as folder:
                root = self.aircraft(folder, acf, obj)
                before = self.files(root)
                for arguments in ((root, Path(folder) / 'out'), ('--in-place', root)):
                    with self.assertRaises(SystemExit) as stop:
                        self.run_command(*arguments)
                    self.assertIn('Nothing written', str(stop.exception))
                self.assertEqual(self.files(root), before)
                self.assertFalse((Path(folder) / 'out').exists())

    def test_the_aircraft_is_changed_only_on_request(self):
        with tempfile.TemporaryDirectory() as folder:
            root = self.aircraft(folder)
            for arguments in ((root, root), (root, root / 'out'), (root,), ('--in-place', root, root), (Path(folder) / 'nothing', Path(folder) / 'out')):
                with self.assertRaises(SystemExit):
                    self.run_command(*arguments)


class PackageTests(unittest.TestCase):
    def test_a_packaged_camera_needs_its_group_and_all_nine_files(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            native = 'GROUP A380 NATIVE AVIONIC\n  LOCKED\n  HIDE\nEND_GROUP\n'
            self.assertEqual(camera.panel_errors(root, native), [])
            panel = native + camera.PANEL_GROUP
            self.assertEqual(len(camera.panel_errors(root, panel)), 9)
            for name in camera.EFIS_FOLDERS:
                camera.write_efis(root / name)
            (root / camera.OVERLAY_FOLDER).mkdir(parents=True)
            for name in camera.OVERLAY_NAMES:
                (root / camera.OVERLAY_FOLDER / name).write_bytes(b'')
            self.assertEqual(camera.panel_errors(root, panel), [])
            self.assertEqual(camera.panel_errors(root, panel.replace('\n', '\r\n')), [])
            (root / 'cockpit/EFIS/camera.txt').write_bytes(b'A\n750 version\ndx\tdy\t\tsize of display in pixels\n74\t64')
            self.assertEqual(camera.panel_errors(root, panel), ['Missing or different file of the taxi camera: cockpit/EFIS/camera.txt'])
            for wrong in (panel + camera.PANEL_GROUP, panel.replace('POS 512', 'POS 500'), native + '  EFIS_camera camera.png\n'):
                self.assertEqual(len(camera.panel_errors(root, wrong)), 1, wrong)


if __name__ == '__main__':
    unittest.main()
