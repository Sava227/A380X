# SPDX-License-Identifier: GPL-3.0-or-later
"""One version for everything, and the Aircraft Check: what has to agree between the build scripts, the plugins, the flyPad's
page and the report (native/a380x_version.h, native/avionics/a380x_check.*, xp-kit-flypad/src/settings/Check.tsx)."""
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import aircraft_version
import avionics_provider

ROOT = Path(__file__).resolve().parents[1]
AVIONICS = ROOT / 'native/avionics'
FLYPAD = AVIONICS / 'xp-kit-flypad'
RULES = (AVIONICS / 'a380x_check.h').read_text(encoding='utf-8')
PLUGIN = (AVIONICS / 'a380x_check.inc').read_text(encoding='utf-8')
PAGE = (FLYPAD / 'src/settings/Check.tsx').read_text(encoding='utf-8')
TEXTS = (FLYPAD / 'patches/check.mjs').read_text(encoding='utf-8')
# The plugin, what starts it, what builds it
PLUGINS = {
    'A380XAvionics': ('avionics/a380x_avionics.c', 'avionics/a380x_avionics.c', 'avionics/build.py'),
    'A380XAFS': ('afs/afs_plugin.c', 'afs/a380x_afs_wire.h', 'afs/build.py'),
    'A380XGround': ('ground/A380XGround.c', 'ground/A380XGround.c', 'ground/build.sh'),
    'A380XTrim': ('trim/plugin.c', 'trim/plugin.c', 'trim/build.py'),
    'A380XDoors': ('doors/A380XDoors.c', 'doors/A380XDoors.c', 'doors/build.sh'),
    'A380XOIT': ('oit/src/oit_xplm.c', 'oit/src/oit_xplm.c', 'oit/build.sh'),
    'A380XAileronDatarefs': ('aileron_datarefs/aileron_datarefs.c', 'aileron_datarefs/aileron_datarefs.c', 'aileron_datarefs/build.py')}
# A few lines of Windows for the two functions of a380x_check.inc that ask it for the account's name
WINDOWS = r'''#include <locale.h>
#include <wchar.h>
#include "a380x_check.h"
#define IBM 1
#define CP_UTF8 65001
typedef unsigned long DWORD;
static int MultiByteToWideChar(int page, int how, const char *s, int n, wchar_t *to, int size) { (void)page; (void)how; (void)n; return (int)mbstowcs(to, s, (size_t)size) + 1; }
static int WideCharToMultiByte(int page, int how, const wchar_t *s, int n, char *to, int size, void *a, void *b) { (void)page; (void)how; (void)n; (void)a; (void)b; return (int)wcstombs(to, s, (size_t)size) + 1; }
static DWORD GetEnvironmentVariableW(const wchar_t *name, wchar_t *to, int size) { return wcscmp(name, L"USERPROFILE") ? 0 : (DWORD)mbstowcs(to, "C:\\Users\\Zoë Grün", (size_t)size); }
#define getenv(name) (strcmp(name, "USERPROFILE") ? NULL : "C:\\Users\\Zo\xeb Gr\xfcn")
FUNCTIONS
int main(void)
{
    static ChkPrivate p;
    char out[200];
    if (!setlocale(LC_CTYPE, "en_US.UTF-8")) return 1;
    chk_hide_variable(&p, "USERPROFILE", "[name]");
    chk_clean(&p, "Zoë Grün, Grün; Zo\xeb", out, sizeof out);
    return puts(out) < 0;
}
'''


def native(name):
    return (ROOT / 'native' / name).read_text(encoding='utf-8')


def c_text(source):
    """C puts neighbouring texts together."""
    return re.sub(r'"\s*\n\s*"', '', source)


def flypad():
    """The built page with FlyByWire's texts and names, and our own sources, which may be newer."""
    own = [p for folder in ('patches', 'src') for p in (FLYPAD / folder).rglob('*') if p.suffix in ('.mjs', '.ts', '.tsx')]
    return '\n'.join(p.read_text(encoding='utf-8') for p in [FLYPAD / 'dist/efb.html', *own])


def sources():
    for pattern in ('*.c', '*.h', '*.inc', '*.rs'):
        for path in (ROOT / 'native').rglob(pattern):
            if not path.name.startswith(('test_', '.')) and path.name not in ('a380x_check.inc', 'a380x_check.h') and 'target' not in path.parts:
                yield path.read_text(encoding='utf-8', errors='replace')


class BuildReports(unittest.TestCase):
    def test_what_travels_with_the_aircraft_does_not_name_the_home_folder(self):
        for name in ('afs/build.py', 'trim/build.py'):       # the commands in their reports hold every path
            self.assertRegex(native(name), r"""json\.dumps\(report, ?indent=2\)\.replace\(str\(Path\.home\(\)\), ?['"]~['"]\)""", name)


class OneVersion(unittest.TestCase):
    def test_the_file_is_the_one_place(self):
        text = (ROOT / 'VERSION').read_text(encoding='utf-8').strip()
        self.assertEqual(aircraft_version.version(), text)
        self.assertEqual(aircraft_version.flags(), [f'-DA380X_VERSION="{text}"'])
        self.assertFalse(any(text in source for source in sources()))

    def test_a_build_without_the_file_works(self):
        with tempfile.TemporaryDirectory() as folder:
            project = Path(folder)
            self.assertEqual((aircraft_version.version(project), aircraft_version.flags(project)), ('', []))
            for strange in (b'', b'\n', b'two words', b'1.0"; rm', b'\xff\xfe1', b'x' * 60):
                (project / 'VERSION').write_bytes(strange)
                self.assertEqual(aircraft_version.flags(project), [], strange)
            (project / 'VERSION').write_bytes(b'1.2.3-beta.4\r\n')
            self.assertEqual(aircraft_version.version(project), '1.2.3-beta.4')
        self.assertIn('#define A380X_VERSION "unknown"', native('a380x_version.h'))

    def test_every_plugin_says_it(self):
        listed = re.findall(r'\{"(\w+)", "([^"]+)", "[^"]+"\}', RULES.split('chk_plugins[CHKP_COUNT] = {')[1].split('};')[0])
        self.assertEqual({name for name, _ in listed}, set(PLUGINS))
        self.assertEqual(set(aircraft_version.PLUGINS), set(PLUGINS))
        for name, signature in listed:
            start, says_signature, build = map(native, PLUGINS[name])
            self.assertEqual(re.findall(r'a380x_version_start\(\s*"(\w+)"', start), [name])
            self.assertIn(f'"{signature}"', says_signature)
            self.assertRegex(build, r'aircraft_version\.flags\(\)|aircraft_version\.py --flag')
            text = re.search(rf'a380x_version_start\(\s*"{name}"\s*,\s*(\w+)', start)
            self.assertRegex(start[:text.start()], rf'(?:strcpy\(|snprintf\(){text[1]}\b')              # the description is there before it

    def test_the_display_helpers_say_it(self):
        for name in ('a380x_xpkit_host.m', 'a380x_xpkit_host_win.cpp'):
            self.assertIn('a380x_version_text', (AVIONICS / name).read_text(encoding='utf-8'))
        self.assertEqual((AVIONICS / 'build.py').read_text(encoding='utf-8').count('*aircraft_version.flags()'), 2)     # plugin, Mac helper
        self.assertIn('*aircraft_version.flags()', (ROOT / 'tools/build_windows_display_host.py').read_text(encoding='utf-8'))
        # who builds from the sources in the Windows package gets the same version
        packed = (ROOT / 'tools/package_windows_avionics.py').read_text(encoding='utf-8')
        self.assertTrue("'VERSION'" in packed and "'native/a380x_version.h'" in packed)

    def test_a_finished_aircraft(self):
        def program(*versions):
            return b'\x7f' + b'\0'.join(b'A380X version: ' + v.encode() + b'\0 (%s)' for v in versions)
        with tempfile.TemporaryDirectory() as folder:
            aircraft = Path(folder)
            files = [aircraft / 'plugins' / n / s / f'{n}.xpl' for n in PLUGINS for s in ('mac_x64', 'win_x64')]
            files += [aircraft / 'plugins' / n for n in aircraft_version.HELPERS]
            self.assertEqual(aircraft_version.check(aircraft)[1], False)
            for path in files:
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(program('1.0', '1.0'))
            lines, same = aircraft_version.check(aircraft)
            self.assertTrue(same)
            self.assertEqual(len(lines), len(files))
            self.assertEqual(aircraft_version.mixed(aircraft), [])
            for wrong, says in ((program('1.1'), '1.1'), (program('1.0', '1.1'), '1.0 and 1.1'), (b'an older build', 'no version'), (program('unknown'), 'unknown')):
                files[5].write_bytes(wrong)
                lines, same = aircraft_version.check(aircraft)
                self.assertFalse(same)
                self.assertEqual(len([line for line in lines if says in line]), 1, says)
                self.assertEqual(aircraft_version.mixed(aircraft), lines)
            files[5].unlink()
            self.assertFalse(aircraft_version.check(aircraft)[1])
            self.assertEqual(aircraft_version.mixed(aircraft), [])                # an aircraft for one system only
            for path in files:
                path.write_bytes(b'an older build')
            self.assertFalse(aircraft_version.check(aircraft)[1])
            self.assertEqual(aircraft_version.mixed(aircraft), [])                # from before the versions: nothing is mixed

    def test_no_log_of_this_computer_is_given_away(self):
        for name in ('a380x_xpkit_host.m', 'a380x_xpkit_host_win.cpp'):                    # where the helpers write it: beside themselves
            self.assertIn('display-host.log', (AVIONICS / name).read_text(encoding='utf-8'))
        logs = [f'plugins/{Path(helper).parent}/display-host.log' for helper in aircraft_version.HELPERS]
        with tempfile.TemporaryDirectory() as folder:
            self.assertEqual(aircraft_version.logs(Path(folder)), [])
            for log in logs:
                (Path(folder) / log).parent.mkdir(parents=True)
                (Path(folder) / log).write_text('started, and folders of this computer')
            self.assertEqual(aircraft_version.logs(Path(folder)), logs)
            said = subprocess.run([sys.executable, ROOT / 'tools/aircraft_version.py', folder], capture_output=True, text=True)
            self.assertEqual(said.returncode, 1)
            self.assertIn(logs[0], said.stderr)


class AircraftCheck(unittest.TestCase):
    def test_what_the_rows_name_is_there(self):
        rows = c_text(RULES + PLUGIN)
        commands = set(re.findall(r'The command (a380x/xp12/[a-z0-9_/]+)', rows))
        self.assertEqual(len(commands), 2)
        missing = {c for c in commands if c not in avionics_provider.AVIONICS_COMMANDS}
        everything = list(sources())
        self.assertEqual({c for c in missing if not any(c in text for text in everything)}, set())
        tablet = flypad()
        for label in ('Cockpit Screens', 'X-Plane Options', 'Sim Options', 'Throttle Detents', 'Write Report'):
            self.assertTrue(label in rows, label)
            self.assertTrue(re.search(rf'[\'"`]{label}', tablet), label)
        self.assertTrue((ROOT / 'config/fcu-calibration.ini').is_file())
        self.assertIn('a380x/xp12/check/report', avionics_provider.AVIONICS_COMMANDS)
        self.assertIn('XPLMCreateCommand("a380x/xp12/check/report"', PLUGIN)

    def test_the_crash_memory_stands_before_it(self):
        """The check asks with #ifdef whether the aircraft remembers a crash: behind it the row "Last Session" would be missing without a word."""
        main = (AVIONICS / 'a380x_avionics.c').read_text(encoding='utf-8')
        self.assertIn('#ifdef A380X_CRASH_PARTS_INC', PLUGIN)
        self.assertLess(main.find('#include "a380x_crash_parts.inc"'), main.index('#include "a380x_check.inc"'))
        memory = AVIONICS / 'a380x_crash_parts.inc'
        self.assertIn('#define A380X_CRASH_PARTS_INC', memory.read_text(encoding='utf-8') if memory.is_file() else '#define A380X_CRASH_PARTS_INC')

    def test_plain_words(self):
        for text in re.findall(r'chk_say\(r, CHK_\w+, "(.*?)"[,)]', c_text(RULES)):
            self.assertNotRegex(text, r'!|dataref|xpl\b', text)
        for text in re.findall(r"^    'XP\.Check\.\w+': '(.*)',$", TEXTS, re.M):
            self.assertNotIn('!', text)
            self.assertRegex(text, r'^[\x20-\x7e]+$')

    def test_page_and_plugin_speak_the_same(self):
        self.assertIn('typedef enum { CHK_UNKNOWN, CHK_OK, CHK_LOOK } ChkState;', RULES)
        self.assertEqual(re.findall(r"word: 'XP\.Check\.(\w+)'", PAGE), ['NotKnown', 'Ok', 'Look'])
        words = dict(re.findall(r"^    'XP\.Check\.(\w+)': '(.*)',$", TEXTS, re.M))
        self.assertEqual([words['NotKnown'], words['Ok'], words['Look']], re.findall(r'"([^"]+)"', RULES.split('chk_state_names[] = {')[1].split('}')[0]))
        used = set(re.findall(r'XP\.Check\.([A-Z]\w+)', PAGE + TEXTS.split('texts:')[0])) | set(re.findall(r"'([A-Z][A-Za-z]+)'", PAGE.split('const words =')[1].split(';')[0]))
        self.assertEqual(used, set(words))
        for action in re.findall(r"post\('check (\w+)'", PAGE):
            self.assertIn(f'!strcmp(a->arg[0], "{action}")', PLUGIN)
        for key in re.findall(r'frame\.check\?\.(\w+)', PAGE):
            self.assertRegex(PLUGIN, rf'a380x_efbj_(string|int|bool|array)\(j, "{key}"')
        self.assertIn(re.search(r'#define CHK_REPORT "([^"]+)"', PLUGIN)[1], words['Written'])


class Report(unittest.TestCase):
    def test_its_values_exist(self):
        names = set()
        for folder, values in re.findall(r'\{"[^"]+",\s*"([^"]*)",\s*"([^"]+)", \d', c_text(PLUGIN.split('chk_values[] = {')[1].split('};')[0])):
            names |= {folder + name for name in values.split()}
        self.assertGreater(len(names), 100)
        # 0 to 1, as its two decimals promise: lever_position is the number of a detent, 1 at rest
        self.assertTrue('a380x/xp12/speedbrake/handle_position' in names and 'a380x/xp12/speedbrake/lever_position' not in names)
        ours = {n for n in names if n.startswith('a380x/')} - set(avionics_provider.AVIONICS_DATAREFS)
        everything = list(sources())
        # written out, or put together from its folder and its last part
        lost = {n for n in ours if not any(n in t or (n.rsplit('/', 1)[0] + '/' in t and f'"{n.rsplit("/", 1)[1]}"' in t) for t in everything)}
        self.assertEqual(lost, set())
        catalog = next((p / 'Resources/plugins/DataRefs.txt' for p in ROOT.parents if (p / 'Resources/plugins/DataRefs.txt').is_file()), None)
        if catalog:                                              # the project lies inside X-Plane's folder
            known = {line.split()[0] for line in catalog.read_text(errors='replace').splitlines() if line.strip()}
            self.assertEqual({n for n in names if n.startswith('sim/')} - known, set())

    def test_no_setting_that_is_personal(self):
        shown = re.findall(r'"([A-Z0-9_]+)"', PLUGIN.split('chk_settings[] = {')[1].split('};')[0])
        self.assertGreater(len(shown), 25)
        personal = re.compile(r'USERID|USERNAME|LOGON|TOKEN|SESSION|PASS|_IP$|_KEY$|CODE|CALLSIGN|PORT$')
        self.assertEqual([name for name in shown if personal.search(name)], [])
        saved = flypad() + '\n'.join(sources())
        self.assertEqual([name for name in shown if name not in saved], [])
        # every code that a pilot can type into the flyPad is searched for in the report
        hidden = re.findall(r'"(\w+)"', PLUGIN.split('*const codes[] = {')[1].split('}')[0])
        self.assertEqual({n for n in re.findall(r'\b[A-Z0-9_]*(?:USERID|LOGON_KEY)\b', saved) if n.startswith('CONFIG_')}, set(hidden))

    @unittest.skipUnless(shutil.which('clang') and sys.platform != 'win32', 'needs clang')
    def test_a_windows_account_beyond_ascii(self):
        """X-Plane's texts are UTF-8, getenv() speaks Windows' own code page: the name has to be hidden in both spellings."""
        functions = PLUGIN[PLUGIN.index('static void chk_hide_last('):PLUGIN.index('static void chk_hide_all(')]
        with tempfile.TemporaryDirectory() as folder:
            source, program = Path(folder) / 'account.c', Path(folder) / 'account'
            source.write_text(WINDOWS.replace('FUNCTIONS', functions), encoding='utf-8')
            subprocess.run(['clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-I', AVIONICS, source, '-o', program], check=True)
            self.assertEqual(subprocess.run([program], capture_output=True).stdout, b'[name], [name]; [name]\n')

    def test_only_one_way_into_the_file(self):
        self.assertEqual(len(re.findall(r'f(?:printf|puts|write)\s*\(', PLUGIN)), 1)
        self.assertRegex(PLUGIN, r'chk_clean\(&chk\.hidden, line, clean, sizeof clean\);\s+fprintf\(chk\.out, "%s\\n", clean\);')


if __name__ == '__main__':
    unittest.main()
