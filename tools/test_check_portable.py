"""tools/check_portable.py on made-up plugins: each way around the header is found at its line, and nothing else is."""
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
FLAGS = 'WARNINGS = ["-Wall", "-include", str(HERE / "a380x_portable.h")]; CHECK = ["-Wall", "-fsyntax-only"]\n'

# One place on each line, with a word of what the check says to it
BAD = {"native/avionics/bad.c": '''
int snprintf(char *out, size_t size, const char *format, ...);          //@ once more
extern double strtod(const char *text, char **end);                     //@ once more
static FILE *fopen(const char *path, const char *mode) { return 0; }    //@ once more
#define atof(text) 0                                                    //@ replaces
#undef sprintf                                                          //@ replaces
void a(void) { setlocale(LC_ALL, "C"); }                                //@ changes or makes a locale
void b(void) { snprintf_l(out, 9, NULL, "%f", 1.0); }                   //@ by hand
void c(void) { asprintf(&out, "%f", 1.0); }                             //@ follows the process's locale
void d(void) { if (!strcasecmp(x, y)) return; }                         //@ follows the process's locale
void q(void) { mbstowcs(wide, path, 99); wcsrtombs(out, &w, 99, 0); }   //@ follows the process's locale
void r(void) { if (iswspace(w)) w = towupper(w); }                      //@ follows the process's locale
void s(void) { snprintf(out, 9, "%d%% %2$d", 1, 2); }                   //@ does not know
void t(void) { snprintf(out, 9, "%d%%S \\"%-4ls\\"", 1, w); }             //@ above 255
void u(void) { if (sscanf(text, "%d %l[a-z]", &x, w) == 2) return; }    //@ above 255
int (*writer)(char *, size_t, const char *, ...) = snprintf;            //@ the function itself
void e(void) { (sprintf)(out, "%f", 1.0); }                             //@ the function itself
void f(void) { printf("%Lf", x); }                                      //@ long double
void g(void) { printf("%5.1f %'d", x, y); }                             //@ grouping
void h(void) { swprintf(wide, 9, L"%d %.2f", 1, 1.5); }                 //@ wide letters
void i(void) { strftime(out, 9, "%d %b %Y", tm); }                      //@ names of days
#if IBM
void j(void) { MoveFileExA(x, y, 1); }                                  //@ code page
void k(void) { LoadLibrary(path); }                                     //@ code page
void l(void) { FILE *f; fopen_s(&f, path, "r"); }                       //@ code page
void m(void) { FILE *f = _wfopen(wide, L"rb"); }                        //@ wide name
#elif defined(__APPLE__) && !defined(OTHER)
void n(void) { int f = open(path, 0); realpath(path, out); mkstemp(out); }
#endif
#ifndef __APPLE__
void o(void) { system("x"); }                                           //@ code page
#else
void p(void) { popen("x", "r"); }
#endif
''', "native/avionics/bad.cpp": '''
void a() { std::ifstream file(path); }                                  //@ code page
void b() { std::setlocale(LC_ALL, ""); }                                //@ changes or makes a locale
void c() { std::snprintf(out, 9, "%s %d", x, 1); }
void d() { std::snprintf(out, sizeof(out) - n,                          //@ number in a text
                         "%s %.1f", x, 1.0); }
void e() { std::string text = std::to_string(1.5); }                    //@ number in a text
''', "native/avionics/a380x_xpkit_host_win.cpp": '''
void a() { std::snprintf(out, 9, "%.1f", 1.0); FILE *f = _wfopen(wide, L"ab"); }
void b() { std::ofstream file(path); }                                  //@ code page
'''}
GOOD = {"native/avionics/good.c": '''
/* setlocale(LC_ALL, "") and MoveFileExA(x, y) in a comment */
#include <sys/stat.h>
struct stat st;
static const char *text = "strcasecmp( setlocale( _wfopen(";
void a(void) { FILE *f = fopen(path, "rb"); fprintf(f, "%.3f", 1.0); if (!stat(path, &st)) remove(path); }
void b(void) { list.remove(x); view->open(y); mkdir(path, 0777); LoadLibraryA("opengl32.dll"); strftime(out, 9, "%H:%M", tm); }
__attribute__((format(printf, 1, 2))) static void say(const char *format, ...);
static void open(int door) { say("door %d", door); }
void c(void) { snprintf(out, 9, "%d%%m %.1f%%n %%1$d", 1, 1.5); sscanf(text, "%d%n", &x, &n); }
void d(void) { swprintf(wide, 99, L"\\"%ls\\" %lu", name, id); snprintf(out, 9, "%d%%S %%ls %ld C %c", 1, 2L, 'C'); }
''', "native/avionics/good.inc": '''
static int wide(const char *p, wchar_t *o) { return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, p, -1, o, 9) > 0; }
static FILE *own(const char *p) { wchar_t w[9]; open(1); return wide(p, w) ? _wfopen(w, L"rb") : NULL; }
''', "native/quiet/plugin.c": '''
void a(void) { char line[99]; snprintf(line, sizeof line, "%.6f", 1.0); XPLMDebugString(line); }
''', "native/avionics/test_own.c": 'void a(void) { setlocale(LC_ALL, "de_DE"); }\n', "native/wasm/x.c": 'void a(void) { setlocale(LC_ALL, ""); }\n'}


class CheckPortable(unittest.TestCase):
    def check(self, files, header=True):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            for name, text in {**files, "native/avionics/build.py": FLAGS, **({"native/avionics/a380x_portable.h": ""} if header else {})}.items():
                (root / name).parent.mkdir(parents=True, exist_ok=True)
                (root / name).write_text(text)
            return subprocess.run([sys.executable, "-I", str(HERE / "check_portable.py"), folder], capture_output=True, text=True)

    def test_each_way_around_the_header_is_found(self):
        result = self.check({**GOOD, **BAD})
        found = dict(line.split(": ", 1) for line in result.stdout.splitlines() if line.startswith("native"))
        wanted = {f"{name}:{n}": line.split("//@ ")[1] for name, text in BAD.items() for n, line in enumerate(text.splitlines(), 1) if "//@" in line}
        self.assertEqual(sorted(found), sorted(wanted))
        for place, words in wanted.items():
            self.assertIn(words, found[place], place)
        self.assertEqual(result.returncode, 1)

    def test_a_plugin_that_is_built_without_the_header(self):
        result = self.check({"native/other/plugin.c": "void a(void) { double x = atof(text); }\n", "native/other/build.sh": "clang plugin.c\n"})
        self.assertEqual(result.stdout.splitlines(), ["native/other: its build script does not put a380x_portable.h in front (-include)",
                                                      "    1 calls need it, the first in plugin.c: atof"])
        self.assertEqual(result.returncode, 1)

    def test_a_plugin_whose_texts_no_compiler_measures(self):
        result = self.check({"native/other/plugin.c": "void a(void) { double x = atof(text); }\n", "native/other/build.sh": "clang -include ../avionics/a380x_portable.h plugin.c\n"})
        self.assertEqual(result.stdout.splitlines()[0], "native/other: its build script never lets clang see the sources without a380x_portable.h (-fsyntax-only)")
        self.assertEqual(result.returncode, 1)

    @unittest.skipUnless(shutil.which("clang") and sys.platform == "darwin", "needs the Mac's compiler")
    def test_why_the_build_looks_without_the_header_too(self):
        with tempfile.TemporaryDirectory() as folder:
            for line, fits in (('char o[8]; snprintf(o, 20, "%d", argc);', False), ('char o[4]; sscanf(argv[0], "%7s", o);', False),
                               ('char o[8]; snprintf(o, sizeof o, "%s", 1);', False), ('char o[20]; snprintf(o, 20, "%d", argc);', True)):
                source = Path(folder) / "fits.c"
                source.write_text(f"#include <stdio.h>\nint main(int argc, char **argv) {{ (void)argc; (void)argv; {line} return o[0]; }}\n")
                self.assertEqual(subprocess.run(["clang", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fsyntax-only", str(source)],
                                                capture_output=True).returncode == 0, fits, line)

    def test_nothing_else_is(self):
        result = self.check(GOOD)
        self.assertEqual((result.returncode, result.stderr), (0, ""), result.stdout)

    def test_a_copy_without_the_header_says_so(self):
        result = self.check(GOOD, header=False)
        self.assertEqual(result.returncode, 1)
        self.assertIn("a380x_portable.h is missing", result.stderr)

    def test_this_copy(self):
        result = subprocess.run([sys.executable, "-I", str(HERE / "check_portable.py")], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
