"""The tablet page (FlyByWire's A380X flyPad with our X-Plane bridge): offline package, and that every action the page
can send is one the plugin knows. The page itself runs against the plugin code in tools/efb_session.m (build.py does
that with tools/efb_page_check.script)."""
import hashlib
from pathlib import Path
import re
import shutil
import tempfile
import unittest
from unittest import mock

import package_xp_kit_cockpit as kit

ROOT = Path(__file__).resolve().parents[1]
NATIVE = ROOT / 'native/avionics'
PAGE = NATIVE / 'xp-kit-flypad'


class OfflinePackage(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.folder = Path(self.temporary.name)

    def test_package_is_complete_and_offline(self):
        digest = kit.package_efb(self.folder)
        html = (self.folder / 'efb.html').read_text()
        self.assertEqual(hashlib.sha256(html.encode()).hexdigest(), digest)
        for name, source in kit.EFB_FILES.items():
            self.assertEqual((self.folder / name).read_bytes(), (PAGE / source).read_bytes(), name)
        self.assertEqual(html.count(kit.EFB_POLICY), 1)
        self.assertNotIn('/*FLYPAD_', html)
        self.assertEqual(html.count('</script'), 1)
        self.assertNotIn('<!--', html)
        self.assertNotRegex(html, r'<(?:script|link|iframe|img)[^>]*(?:src|href)="https?:')
        css = html[html.index('<style>'):html.index('</style>')]
        fonts = set(re.findall(r'url\("?(Fonts/[^")]+)', css))
        self.assertEqual(fonts, {'Fonts/efb/' + name for name in kit.EFB_FONTS if name.endswith('.ttf')})
        for url in re.findall(r'url\("?([^")]{1,60})', css):
            self.assertTrue(url.startswith(('Fonts/efb/', 'data:')), url)

    def test_licences(self):
        kit.package_efb(self.folder)
        notice = (self.folder / 'flypad-notice.txt').read_text()
        for text in ('FlyByWire Simulations', 'GNU General Public License', 'github.com/Sava227/A380X', 'not\nan official'):
            self.assertIn(text, notice)
        self.assertIn(re.search(r"FBW_REVISION = '([0-9a-f]{40})'", (PAGE / 'build.mjs').read_text())[1], notice)
        self.assertEqual((self.folder / 'Fonts/efb/OFL.txt').read_text().count('SIL OPEN FONT LICENSE Version 1.1'), 1)
        libraries = (self.folder / 'flypad-licenses.txt').read_text()
        for name in ('react 17', 'redux 4', '@microsoft/msfs-sdk 2', 'lodash 4'):
            self.assertIn('\n' + name, libraries)
        licences = set(re.findall(r'^\S+ \d\S* \(([^)]+)\)$', libraries, re.M))
        self.assertTrue(licences and licences <= {'MIT', 'ISC', 'BSD-2-Clause', 'BSD-3-Clause', 'GPL-3.0', '0BSD', 'Apache-2.0'}, licences)

    def test_a_page_older_than_its_sources_is_refused(self):
        copy = self.folder / 'copy'
        shutil.copytree(PAGE, copy)
        with mock.patch.object(kit, 'EFB_SOURCE', copy):
            kit.package_efb(self.folder / 'good')
            with (copy / 'src/vars.ts').open('a') as changed:
                changed.write('\n')
            with self.assertRaisesRegex(ValueError, 'built again.*src/vars.ts'):
                kit.package_efb(self.folder / 'bad')

    def test_view_contract(self):
        self.assertEqual(kit.NINE_VIEWS, [*kit.SEVEN_VIEWS, 'captain_efb', 'first_officer_efb'])
        source = (NATIVE / 'a380x_xpkit_shared.h').read_text()
        for line in ('#define XPKIT_VIEWS 9', '#define XPKIT_EFB_W 1440', '#define XPKIT_EFB_H 1000'):
            self.assertIn(line, source)


class Actions(unittest.TestCase):
    """The page names its actions in plain text ('fp board 1', 'slide M1L 1'); the plugin refuses an unknown one, and the
    pilot would see nothing happen."""
    @staticmethod
    def plugin():
        web = (NATIVE / 'a380x_efb_web.inc').read_text()
        pad = (NATIVE / 'a380x_efb_flypad.inc').read_text()
        verbs = web[web.index('static int efb_execute('):web.index('void a380x_efb_web_action(')] + pad
        announce = (NATIVE / 'a380x_efb_announce.inc').read_text()
        known = set(re.findall(r'!strcmp\(v, "([a-z_]+)"\)', verbs)) | set(re.findall(r'!strcmp\(a->verb, "([a-z_]+)"\)', announce))
        # the parts outside a380x_efb.c (A380XEfbPart): the key is the verb
        known |= {key for path in NATIVE.glob('a380x_*.inc') for key in re.findall(r'\bA380XEfbPart \w+ = \{"([a-z_]+)"', path.read_text())}
        variables = set(re.findall(r'!strcmp\(name, "([a-z0-9]+)"\)', pad)) | set(
            re.findall(r'"(svc[a-z]+)"', pad))
        return known, variables

    def test_every_action_of_the_page_is_known(self):
        known, variables = self.plugin()
        self.assertTrue({'fp', 'seat', 'hold', 'store', 'slide', 'fail'} <= known)
        self.assertTrue({'fuel', 'board', 'svcjet', 'pushhdg'} <= variables)
        texts = {path.relative_to(PAGE).as_posix(): path.read_text()
                 for folder in ('src', 'patches') for path in (PAGE / folder).rglob('*')
                 if path.suffix in ('.ts', '.tsx', '.mjs')}
        used, sent = set(), set()
        for name, text in texts.items():
            for variable, more in re.findall(r"""['"`]fp ([a-z0-9]+)( |\$|['"`])""", text):
                # `fp door${open ? 'close' : 'open'} n`: one of the plugin's begins with it
                self.assertTrue(any(v.startswith(variable) for v in variables) if more == '$' else variable in variables,
                                (name, variable))
                used.add(variable)
            for verb in re.findall(r"""\b(?:post|act)\(\s*['"`]([a-z_]+)(?= |\$|['"`])""", text):
                self.assertIn(verb, known, name)
                sent.add(verb)
        self.assertTrue({'fuel', 'refuel', 'board', 'screen', 'storerev'} <= used, used)
        self.assertTrue({'fp', 'store', 'blob', 'service'} <= sent, sent)


if __name__ == '__main__':
    unittest.main()
