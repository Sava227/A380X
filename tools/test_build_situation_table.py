#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""tools/build_situation_table.py (docs/SITUATIONS.md): what a programmer is told about a new variable, the proposals, wrong lists,
X-Plane's values, and that a file of one version of the plugin is understood by the next one. Needs clang and dwarfdump (macOS)."""
import contextlib, io, shutil, subprocess, sys, tempfile, unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_situation_table as tool

NATIVE = Path(__file__).resolve().parent.parent / 'native'
FORMAT = NATIVE / 'afs/a380x_situation_fmt.h'
COCKPIT = '''#include <stddef.h>
typedef void *Handle;
typedef struct { double course; int mode; char leg[8]; } Route;
static struct { Route route; Handle ref; int armed[2]; float timer; } nav;
static Route *active;
static const int table[3] = {1, 2, 3};
static Handle menu;
int use(void) { static int last; return ++last + nav.armed[0] + table[1] + (menu != NULL) + (active != NULL); }
'''
TABLET = 'static struct { int page; } tab;\nint tablet(void) { return tab.page; }\n'
AUTOPILOT = 'static double held;\ndouble pilot(void) { return held; }\n'
LISTS = {'avionics/situation_avionics.txt': 'S nav      # the route\nS active\nN use().last  edge\n',
         'avionics/situation_tablet.txt': 'N tab  the page shown\n', 'afs/situation_autopilot.txt': 'S held\n',
         'avionics/situation_xplane_values.txt': 'F sim/fuel float[9]\nC sim/knob int\n'}
DATAREFS = 'I 1200 Mon\nsim/fuel\tfloat[9]\ty\tkgs\tfuel\nsim/knob\tint\ty\tenum\ta knob\nsim/read\tint\tn\tenum\tto look at\n'


class ProjectLists(unittest.TestCase):
    def test_a_new_name_is_noticed(self):   # a pattern for what all names of a plugin begin with would decide about it in silence
        for name, new in (('avionics/situation_avionics.txt', 'new_mode fmsa_new_mode fwsa.new_mode fctl.new_mode hyda.new_mode'),
                          ('avionics/situation_tablet.txt', 'new_mode efb_new_mode fp_new_mode'), ('afs/situation_autopilot.txt', 'new_mode g_new_mode')):
            listing = tool.Listing(NATIVE / name)
            for n in new.split(): self.assertFalse(listing.left_out(n), '%s: a pattern hides %s' % (name, n))


@unittest.skipUnless(shutil.which('dwarfdump') and shutil.which('clang'), 'needs clang and dwarfdump')
class SituationTable(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.top = Path(folder.name)
        self.native = self.top / 'native'
        for name in ('native/avionics', 'native/afs', 'sdk/CHeaders/XPLM'): (self.top / name).mkdir(parents=True)
        self.put(**{'avionics/a380x_avionics.c': COCKPIT, 'avionics/a380x_efb.c': TABLET, 'afs/afs_plugin.c': AUTOPILOT, **LISTS})
        (self.top / 'DataRefs.txt').write_text(DATAREFS)

    def put(self, **files):
        for name, text in files.items(): (self.native / name).write_text(text)

    def add(self, name, text): (self.native / name).write_text((self.native / name).read_text() + text)
    def list(self, name='avionics/situation_avionics.txt'): return (self.native / name).read_text()

    def run_tool(self, *more):   # (it is content, what it says)
        out = io.StringIO()
        try:
            with contextlib.redirect_stdout(out): tool.main(['--sdk', str(self.top / 'sdk'), '--native', str(self.native), *more])
        except SystemExit as e: return False, out.getvalue() + str(e.code)
        return True, out.getvalue()

    def test_everything_decided(self):
        good, said = self.run_tool('--write', '--datarefs', str(self.top / 'DataRefs.txt'))
        self.assertTrue(good, said)
        self.assertIn('a380x_avionics.c: 2 variables saved, 2 types, 7 fields, 1 of them left out (table is new)', said)
        self.assertIn("2 values of X-Plane, as in its DataRefs.txt", said)
        table = (self.native / 'avionics/a380x_situation_table.h').read_text()
        for part in ('{"nav", sizeof(*(&nav)) / 1', '{"active", sizeof(*(active)) / 1', '"armed", offsetof', '#define SIT_LAYOUT 0x'): self.assertIn(part, table)
        self.assertIn('{\'F\', "sim/fuel"}', (self.native / 'avionics/a380x_situation_values.h').read_text())
        date = (self.native / 'avionics/a380x_situation_table.h').stat().st_mtime_ns
        self.assertNotIn('table is new', self.run_tool('--write')[1])
        self.assertEqual(date, (self.native / 'avionics/a380x_situation_table.h').stat().st_mtime_ns)      # nothing is compiled again for nothing

    def test_new_variables(self):   # each with its name, type, size, place and a proposal; all of them in one run
        self.add('avionics/a380x_avionics.c', '''static struct { int mode, page; } hold;   /* what the HOLD page is doing */
static float wiper_timer;
static double winds[4][2]; static struct { Handle a, b, c; int n; } refs;
double more(void) { static float before; return ++before + hold.mode + wiper_timer + winds[1][1] + refs.n; }
''')
        self.put(**{'avionics/a380x_other.c': 'static int chosen;\nint other(void) { static char text[80]; return ++chosen + text[0]; }\n'})
        self.add('afs/afs_plugin.c', 'static int armed;\nint more(void) { return armed; }\n')
        good, said = self.run_tool()
        self.assertFalse(good)
        proposed = 'proposed for native/avionics/situation_avionics.txt:   '
        for part in ('8 variables nobody has decided',
                     'native/avionics/a380x_avionics.c:9\n    hold   (struct of 2 members: mode, page, 8 bytes)\n'
                     '    ' + proposed + 'S hold                        # what the HOLD page is doing\n',
                     'native/avionics/a380x_avionics.c:10\n    wiper_timer   (float, 4 bytes)\n    ' + proposed + 'N wiper_timer          a timer\n',
                     '    winds   (double[4][2], 64 bytes)\n    ' + proposed + 'S winds\n',
                     '    refs   (struct of 4 members: a, b, c, n, 32 bytes)\n    ' + proposed + 'N refs                 mostly handles\n',
                     '    more().before   (float, 4 bytes)\n    ' + proposed + 'N more().before        what was seen or sent last\n',
                     'native/avionics/a380x_other.c:1\n    a380x_other.c:chosen   (int, 4 bytes)\n'
                     '    ' + proposed + 'N a380x_other.c:chosen PLEASE DECIDE, a pilot may miss it\n',
                     '    a380x_other.c:other().text   (char[80], 80 bytes)\n',
                     'native/afs/afs_plugin.c:3\n    armed   (int, 4 bytes)\n    proposed for native/afs/situation_autopilot.txt:   S armed\n',
                     'What to do: one line for each', '--propose', 'docs/SITUATIONS.md'): self.assertIn(part, said)
        self.put(**{'avionics/a380x_other.c': '#include <pthread.h>\nstatic pthread_mutex_t lock;\nstatic int job, answer;\n'
                                              'int other(void) { return pthread_mutex_lock(&lock) + job + answer; }\n'})
        good, said = self.run_tool('--propose')
        self.assertIn('    a380x_other.c:answer   (int, 4 bytes)\n', said)
        self.assertEqual([line[:20] for line in self.list().splitlines() if 'a380x_other' in line], ['N a380x_other.c:*   '])   # one for the whole thread
        for name in ('table', 'menu'): self.assertNotIn('    %s ' % name, said)      # constant, or only a handle: nobody has to say anything

    def test_proposals_are_written(self):
        before = self.list()
        self.add('avionics/a380x_avionics.c', 'static int flap_mode, seen_count; int more(void) { return flap_mode + seen_count; }\n')
        good, said = self.run_tool('--propose')
        self.assertFalse(good)      # a proposal is no decision: the build stops once, so that somebody reads them
        self.assertIn('2 proposals written into', said)
        self.assertTrue(self.list().startswith(before))
        self.assertIn('# ---- proposed by build_situation_table.py: please read each line, then move it to its place\n', self.list())
        self.assertIn('\nS flap_mode\n', self.list())
        self.assertIn('\nN seen_count           what was seen or sent last\n', self.list())
        good, said = self.run_tool('--write')
        self.assertTrue(good, said)
        self.assertIn('"flap_mode"', (self.native / 'avionics/a380x_situation_table.h').read_text())

    def test_part_of_a_struct(self):
        self.put(**{'avionics/situation_avionics.txt': LISTS['avionics/situation_avionics.txt'].replace('S nav ', 'S nav.route ')})
        good, said = self.run_tool()
        self.assertFalse(good)
        self.assertIn('2 variables nobody has decided', said)      # the rest of it has to be decided as well
        self.assertIn('    nav.armed   (int[2], 8 bytes)\n    proposed for native/avionics/situation_avionics.txt:   S nav.armed\n', said)
        self.assertIn('N nav.timer            a timer', said)
        self.add('avionics/situation_avionics.txt', 'S nav.armed key names[%d]\nN nav.*  read again\n')
        self.put(**{'avionics/a380x_avionics.c': COCKPIT.replace('int use', 'static const char *const names[2] = {"a", "b"};\nint use')})
        good, said = self.run_tool('--write')
        self.assertTrue(good, said)
        self.assertIn('static const char *av_key2(int i) { return names[i]; }', (self.native / 'avionics/a380x_situation_table.h').read_text())

    def test_wrong_lists(self):   # all of it in one run, each with the line of the list
        self.put(**{'avionics/a380x_avionics.c': COCKPIT + 'typedef struct { union { int a; float b; } u; int bits : 3; int good; } Mixed;\n'
                                                          'static Mixed mixed; int more(void) { return mixed.good; }\n'})
        self.add('avionics/situation_avionics.txt', 'S gone\n- Route.colour\nS mixed\nS menu\n')
        good, said = self.run_tool()
        self.assertFalse(good)
        for part in ('situation_avionics.txt:4: S gone: not in the source (any more)', 'situation_avionics.txt:5: - Route.colour: no saved struct has that field',
                     'Mixed.u is a union and cannot be saved: put "- Mixed.u" into situation_avionics.txt', 'Mixed.bits: a bit field',
                     'situation_avionics.txt:7: S menu: a pointer or a union cannot be saved'): self.assertIn(part, said)
        for line, why in (('N nav', 'say why it is not saved'), ('save nav', 'not understood')):
            self.put(**{'avionics/situation_avionics.txt': '# a comment\n' + line + '\n'})
            self.assertIn('situation_avionics.txt:2: ' + why, self.run_tool()[1])
        self.put(**{'avionics/situation_avionics.txt': LISTS['avionics/situation_avionics.txt'] + 'S mixed\n- Mixed.u\n- Mixed.bits\n'})
        self.assertIn('a bit field', self.run_tool()[1])

    def test_old_names_are_shown(self):   # an N line for something that is gone does no harm
        self.add('avionics/situation_avionics.txt', 'N old_page  the page shown\n')
        good, said = self.run_tool()
        self.assertTrue(good, said)
        self.assertIn('nothing has that name (any more): old_page (line 4)', said)

    def test_a_feature_that_may_be_missing(self):   # S? and -? are quiet without it, and work with it
        self.add('avionics/situation_avionics.txt', 'S? cam\nS? nav.wind\n-? Camera.zoom\n')
        good, said = self.run_tool('--write')
        self.assertTrue(good, said)
        self.assertIn('a380x_avionics.c: 2 variables saved', said)
        self.add('avionics/a380x_avionics.c', 'typedef struct { int view; float zoom; } Camera;\nstatic Camera cam; int more(void) { return cam.view; }\n')
        good, said = self.run_tool('--write')
        self.assertTrue(good, said)
        self.assertIn('a380x_avionics.c: 3 variables saved, 3 types, 9 fields, 2 of them left out', said)

    def test_moments_of_the_clock(self):   # X-Plane's clock begins again with X-Plane: saved, they would lie hours ahead
        self.add('avionics/a380x_avionics.c', '''float XPLMGetElapsedTime(void);
static struct { struct { int on; float since, until; } lamp[2]; float quiet; } box;
static float retry_mark, span, knob;
void more(int k)
{
    float now = XPLMGetElapsedTime();
    if (now > retry_mark) retry_mark = now + 1;
    span = now - box.quiet;
    box.lamp[k].since = (float)now; box.quiet = XPLMGetElapsedTime() + 5.0f;
}
void turn(float at) { float now = at * 2; box.lamp[0].until = at + 3; knob = now; }
#include "a380x_says.h"
static Says says;
void frame(void) { float now = XPLMGetElapsedTime(); says.wall = now; again(&says, 2); }
''')
        self.put(**{'avionics/a380x_says.h': '''typedef struct { float wall, until[3], left; } Says;    /* the clock goes on into another file, through a pointer */
static void again(Says *s, int k)
{
    if (s->wall < s->until[k]) return;
    s->until[k] = s->wall + 30.0f; s->left = s->until[k] - s->wall;
}
'''})
        good, said = self.run_tool()
        self.assertIn('    retry_mark   (float, 4 bytes)\n    proposed for native/avionics/situation_avionics.txt:   '
                      "N retry_mark           a moment of X-Plane's clock\n", said)
        for name in ('span', 'knob'): self.assertIn('S %s\n' % name, said)
        lists = self.list()
        self.add('avionics/situation_avionics.txt', 'S box\nS retry_mark\nS span\nS knob\nS says\n')
        good, said = self.run_tool()
        self.assertFalse(good)
        for part in ("S retry_mark: a380x_avionics.c:15 sets retry_mark to a moment of X-Plane's clock, which begins again with X-Plane: put it under N\n",
                     'S box: a380x_avionics.c:17 sets box.lamp.since to a moment', 'leave the field out with "- lamp.since"\n', 'with "- box.quiet"\n',
                     'S says: a380x_avionics.c:22 sets says.wall to a moment', 'with "- Says.wall"\n',
                     'Says.until: a380x_says.h:5 sets s.until to a moment', 'with "- Says.until"\n'): self.assertIn(part, said)
        self.assertEqual(said.count("X-Plane's clock"), 5, said)      # a span of time and other values may be saved
        self.put(**{'avionics/situation_avionics.txt': lists + "S box\n- lamp.since\n- box.quiet\nN retry_mark  X-Plane's clock\n"
                                                              'S span\nS knob\nS says\n- Says.wall\n- Says.until\n'})
        good, said = self.run_tool('--write')
        self.assertTrue(good, said)

    def test_a_plugin_without_the_displays(self):   # avionics/build.py without --xpkit: their variables are the end of the tables, and it is left out
        lists = self.list()
        self.add('avionics/a380x_avionics.c', '''#ifdef A380X_XPKIT
typedef struct { int page, zoom; } Shown;
static Shown shown[2];
int display(void) { return shown[1].page; }
#endif
static double left;
double later(void) { return left; }
''')
        self.put(**{'avionics/situation_avionics.txt': 'S shown key names[%d]\n' + lists + 'S left\n'})
        good, said = self.run_tool('--write')
        self.assertTrue(good, said)
        self.assertIn('4 variables saved, 3 types, 9 fields', said)
        program = self.top / 'count.c'
        program.write_text('''#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const char *const names[] = {"left", "right"};
#include "%s"
#include "%s"
#include "%s"
int main(void) {
    int i;
    printf("%%d types", av_module.n_types);
    for (i = 0; i < av_module.n_roots; ++i)
        printf(", %%s%%s", av_module.roots[i].name, av_module.address(i) || !strcmp(av_module.roots[i].name, "active") ? "" : " NOWHERE");
    printf(", %%s", av_module.address(i) ? "MORE" : "end"); return 0; }
''' % (FORMAT, self.native / 'avionics/a380x_avionics.c', self.native / 'avionics/a380x_situation_table.h'))
        for flags, says in (([], '2 types, nav, active, left, end'), (['-DA380X_XPKIT=1'], '3 types, nav, active, left, shown, end')):
            done = subprocess.run(['clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-unused', *flags, str(program), '-o', str(self.top / 'count')],
                                  capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stderr)
            self.assertEqual(subprocess.run([str(self.top / 'count')], capture_output=True, text=True).stdout, says)
        cockpit = COCKPIT.replace('float timer; } nav', 'float timer;\n#ifdef A380X_XPKIT\n    int zoom;\n#endif\n} nav')
        self.put(**{'avionics/situation_avionics.txt': lists, 'avionics/a380x_avionics.c': cockpit})
        good, said = self.run_tool()
        self.assertFalse(good)
        self.assertIn('avionics/a380x_avionics.c:6: nav.zoom is only there with A380X_XPKIT, but a saved struct has to be the same in every plugin', said)

    def test_values_of_xplane(self):
        self.put(**{'avionics/situation_xplane_values.txt': 'F sim/fuel float\nC sim/fuel float[9]\nC sim/fuel float[9]\nQ sim/knob int\nC sim/none int\n'
                                                            'C sim/read int\nC sim/knob\nC sim/knob text\nC sim/knob int\n'})
        good, said = self.run_tool('--datarefs', str(self.top / 'DataRefs.txt'))
        self.assertFalse(good)
        for n, why in ((1, 'X-Plane has it as float[9]'), (3, 'twice'), (4, 'the use is one of'), (5, "not in X-Plane's DataRefs.txt"),
                       (6, 'X-Plane does not let it be written'), (7, 'three words are needed'), (8, 'not a type of X-Plane')):
            self.assertRegex(said, r'situation_xplane_values\.txt:%d: .*%s' % (n, why.replace('[', r'\[')))
        for n in (2, 9): self.assertNotIn('situation_xplane_values.txt:%d:' % n, said)

    def test_a_source_that_does_not_compile(self):
        self.add('avionics/a380x_efb.c', 'int broken(\n')
        good, said = self.run_tool()
        self.assertFalse(good)
        self.assertIn('the sources do not compile', said)
        self.assertIn('a380x_efb.c:3', said)

    def test_the_next_version_reads_the_file(self):   # found by name: other order, other types, a field more, one less, a longer list
        main = '''#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "%s"
#include "%s"
#include "%s"
'''
        old = COCKPIT.replace('static Route *active', 'static Route there = {90.5, 3, "RWY"}, *active')
        new = old
        for before, after in (('typedef struct { double course; int mode; char leg[8]; } Route;',
                               'typedef struct { char leg[12]; long long mode; int added; float course; } Route;'),
                              ('armed[2]; float timer;', 'timer; int armed[3];'), ('{90.5, 3, "RWY"}', '{"", 0, 7, 0}')):
            new = new.replace(before, after)
        write = '''int main(int argc, char **argv) {
    SitBuf b = {0}; unsigned char *snap = malloc(sit_snapshot_size(&av_module)); FILE *f = fopen(argv[1], "wb"); (void)argc;
    active = &there; nav.route.course = 271.25; nav.route.mode = 5; strcpy(nav.route.leg, "KLAX"); nav.armed[1] = 9; nav.timer = 4;
    sit_snapshot(&av_module, snap); sit_write(&b, &av_module, snap); fwrite(b.p, 1, b.n, f); return fclose(f) || b.bad; }
'''
        read = '''int main(int argc, char **argv) {
    static unsigned char data[65536]; SitIn in = {0}; SitRead r = {0}; SitReport rep; FILE *f = fopen(argv[1], "rb"); (void)argc;
    in.p = data; in.n = fread(data, 1, sizeof data, f); fclose(f);
    active = &there; nav.armed[2] = 77;
    if (!sit_read_parse(&r, &in, av_module.name)) return 1;
    sit_read_try(&r, &av_module, &rep); sit_read_apply(&r, &av_module); sit_read_free(&r);
    printf("%g %lld %s %d | %d %d | %g %lld %s %d | %d", nav.route.course, nav.route.mode, nav.route.leg, nav.route.added, nav.armed[1], (int)nav.timer,
           active->course, active->mode, active->leg, active->added, rep.rejected_blocks);
    return 0; }
'''
        said = ''
        for name, source, program in (('old', old, write), ('new', new, read)):
            self.put(**{'avionics/a380x_avionics.c': source})
            good, text = self.run_tool('--write')
            self.assertTrue(good, text)
            c, binary = self.top / (name + '.c'), self.top / name
            c.write_text(main % (FORMAT, self.native / 'avionics/a380x_avionics.c', self.native / 'avionics/a380x_situation_table.h') + program)
            done = subprocess.run(['clang', '-std=c11', '-w', str(c), '-o', str(binary)], capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stderr)
            done = subprocess.run([str(binary), str(self.top / 'file')], capture_output=True, text=True)
            self.assertEqual(done.returncode, 0, done.stdout + done.stderr)
            said = done.stdout
        self.assertEqual(said, '271.25 5 KLAX 0 | 9 4 | 90.5 3 RWY 7 | 0')


if __name__ == '__main__':
    result = unittest.main(exit=False).result
    if not result.wasSuccessful(): sys.exit(1)
    print('situation table tool: %d tests passed' % (result.testsRun - len(result.skipped)))
