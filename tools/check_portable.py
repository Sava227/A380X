#!/usr/bin/env python3
"""Finds code of the plugins that goes around native/avionics/a380x_portable.h: numbers that follow another add-on's
locale (2,345), files that Windows does not find in a folder named "Flüge". docs/PORTABLE_FILES_AND_NUMBERS.md says why
and what to write instead.

    python3 tools/check_portable.py [<another copy of the project>]

One line and exit code 0 when all is well, otherwise two lines for each place and exit code 1. build.py runs it.
Test programs are left out: they run on a Mac, in a process with the German locale.
"""
import functools
import re
import sys
from pathlib import Path

HEADER = "a380x_portable.h"
NUMBERS = set("snprintf vsnprintf sprintf vsprintf fprintf vfprintf printf sscanf vsscanf fscanf strtod strtof atof localeconv".split())
FILES = set("fopen rename remove unlink _unlink mkdir _mkdir rmdir _rmdir access _access stat opendir readdir closedir".split())
READS = NUMBERS - {n for n in NUMBERS if "printf" in n}
BOTH, WIN, MAC = 3, 1, 2      # the systems that compile a line

# Windows' own functions for files. With an A behind the name or nothing they read a path in the code page, with a W in wide letters.
WINDOWS = ("(?:MoveFile|CopyFile|FindFirstFile|GetFileAttributes|LoadLibrary|ShellExecute)(?:Ex)?|DeleteFile|CreateFile|CreateDirectory"
           "|RemoveDirectory|SetFileAttributes|FindNextFile|GetModuleFileName|GetTempPath|GetTempFileName|Get(?:Full|Long|Short)PathName"
           "|[SG]etCurrentDirectory|CreateProcess|SHGetFolderPath|ReplaceFile|(?:Get|Write)PrivateProfile[A-Za-z]+?|CreateHardLink"
           "|CreateSymbolicLink|URLDownloadToFile")
CALL, CALL_WITHOUT_TEXT, ANYTHING = r"\s*\(", r'\s*\((?!\s*")', ""
# (where it matters, the function's name, what stands behind it, what is wrong)
RULES = [(where, re.compile(name), re.compile(behind), why) for where, name, behind, why in (
    (BOTH, r"_?w?setlocale|uselocale|newlocale|duplocale|_create_locale|_configthreadlocale", CALL,
     "changes or makes a locale: all add-ons and threads share the process's"),
    (BOTH, r"\w*(?:printf|scanf|atof|strto[dfl]d?|strftime|strcoll)_l|__stdio_common_\w+", ANYTHING,
     "a locale by hand: the usual names already have the C locale"),
    (BOTH, r"v?asprintf|v?dprintf|vprintf|v?scanf|vfscanf|strtold|_v?sc?n?printf|\w*(?:printf|scanf)_s|strcoll|strxfrm|_?str(?:n?case|ni|i)cmp"
           r"|wcsto[df]|_?wtof|_?mbs?r?towcs?(?:_s|_l)?|_?wcs?r?tombs?(?:_s|_l)?|_?mbr?len|isw[a-z]+|tow(?:lower|upper|ctrans)|btowc|wctob", CALL,
     "follows the process's locale: use a name that the header covers"),
    (WIN, r"_?s?open|_s?open_s|_?w?fopen_s|_fsopen|_?w?freopen(?:_s)?|_?creat|_?chmod|_(?:f?stat|stati?)(?:32|64|i64)\w*|stat64|_?popen|system"
          r"|tmpfile|tmpnam|_?tempnam|_?mktemp|mkstemp|realpath|_fullpath|_?chdir|_?getcwd|_?utime|_?findfirst\w*|_?(?:spawn|exec)[lv]\w*", CALL,
     "a file's name in Windows' code page: use a function of the header"),
    (WIN, f"(?:{WINDOWS})A?", CALL_WITHOUT_TEXT, "a file's name in Windows' code page: use a function of the header"))]
WIDE = (WIN, re.compile(rf"_w(?:fopen|remove|rename|unlink|mkdir|rmdir|stat\w*|access|open|sopen)|wstat|(?:{WINDOWS})W"), re.compile(CALL),
        "a wide name, but the file converts nothing from UTF-8: use a function of the header")
TEXTS = [(BOTH, re.compile(what), why) for what, why in (      # with what stands in quotes
    (r'printf\s*\([^;]*?"[^"\n]*%[-+ #0-9.*]*L[aefgAEFG]', "%Lf: a long double means something else in Windows' library"),
    (r'printf\s*\([^;]*?"[^"\n]*%[-+ #0]*\'', "%' : there is no grouping in the C locale"),
    (r'printf\s*\([^;]*?"(?:[^"\n%]|%%|%(?!%|[bmn]|\d+\$))*%(?:[bmn]|\d+\$)', "%1$d, %b, %m, %n: no compiler says so, but Windows' library does not know them"),
    (r'(?<!w)(?:printf|scanf)\s*\([^;]*?"(?:[^"\n%]|%%|%(?!%|[-+ #0-9.*]*(?:l[sc[]|[SC])))*%[-+ #0-9.*]*(?:l[sc[]|[SC])',
     "%ls, %lc, %S, %C: in the C locale a letter above 255 makes the whole call fail: WideCharToMultiByte(CP_UTF8, ...)"),
    (r'wn?printf\s*\([^;]*?L"[^"\n]*%[-+ #0-9.*]*l?[aefgAEFG]', "a number in wide letters follows the process's locale"),
    (r'strftime\s*\([^;]*?"[^"\n]*%[EO]?[aAbBcEhOpPrxX]', "names of days and months, dates: in the language of the process's locale"))]
# C++ does not get the header. In a plugin it stays away from numbers in texts and from files; the display helpers are programs of
# their own, where nobody sets the locale, but they too get folders with any name.
CXX_WHY = f"a number in a text, and C++ has no {HEADER}: leave that to a C file"
CXX_FILES = (WIN, re.compile(r"[io]?fstream|fopen"), re.compile(ANYTHING), "a file's name in Windows' code page: _wfopen with a wide name")
CXX_NUMBERS = (BOTH, re.compile("|".join(sorted(READS)) + r"|to_string|sto[dfl]d?|[io]?stringstream|cout|cerr|imbue"), re.compile(ANYTHING), CXX_WHY)
CXX_TEXTS = [(BOTH, re.compile(r'printf\s*\([^;]*?"[^"\n]*%[-+ #0-9.*]*l?[aefgAEFG]'), CXX_WHY)]
HARMLESS = {("a380x_fbw_laws.cpp", "law output not finite")}      # (file, words of its text): only a line in the log


class Maybe:
    """What is known here about a condition: true, false or neither (None)"""
    def __init__(self, value): self.value = value
    def __and__(self, other): return Maybe(False if False in (self.value, other.value) else None if None in (self.value, other.value) else True)
    def __or__(self, other): return Maybe(True if True in (self.value, other.value) else None if None in (self.value, other.value) else False)
    def __invert__(self): return Maybe(None if self.value is None else not self.value)


CONDITION = re.compile(r"\s*#\s*(if|ifdef|ifndef|elif|else|endif)\b(.*)")
KNOWN = {WIN: ({"_WIN32", "_WIN64", "__MINGW32__", "__GNUC__", "IBM"}, {"APL", "LIN", "__APPLE__", "__linux__", "__clang__", "0"}),
         MAC: ({"__APPLE__", "__clang__", "__GNUC__", "APL"}, {"IBM", "LIN", "_WIN32", "_WIN64", "__MINGW32__", "__linux__", "0"})}


def holds(condition, system):
    """Whether #if <condition> lets the lines below through on this system; None = it depends on something else"""
    true, false = KNOWN[system]

    def known(m):
        word = m.group()
        return " T " if word in true or word.isdigit() and int(word) else " F " if word in false else " U "
    text = re.sub(r"\bdefined\s*\(?\s*(\w+)\s*\)?", r"\1", condition)
    text = re.sub(r"[\w']+\s*(?:==|!=|<=|>=|<|>)\s*[\w']+", " unknown ", text)
    text = re.sub(r"\w+(?:\s*\([^()]*\))?", known, text).replace("&&", "&").replace("||", "|").replace("!", "~")
    try:
        return eval(text, {"__builtins__": {}}, {"T": Maybe(True), "F": Maybe(False), "U": Maybe(None)}).value
    except Exception:
        return None


def systems(lines):
    """For each line the systems that may compile it"""
    stack, out = [], []      # of each open #if: the systems that are in now, and those that an #else would let in
    for line in lines:
        m = CONDITION.match(line)
        if m:
            word, rest = m.groups()
            if word in ("if", "ifdef", "ifndef"):
                stack.append((0, BOTH))
            if word == "endif":
                del stack[-1:]
            elif stack:
                now, left = 0, stack[-1][1]
                for system in (WIN, MAC):
                    answer = True if word == "else" else holds("!" * (word == "ifndef") + rest, system)
                    if left & system and answer is not False:
                        now |= system
                    if answer:
                        left &= ~system
                stack[-1] = (now, left)
        out.append(functools.reduce(lambda where, top: where & top[0], stack, BOTH))
    return out


PIECE = re.compile(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)


def without_comments(text, quotes):
    """The same lines without comments, and with `quotes` also without what stands in quotes"""
    def piece(m):
        s = m.group()
        return " " + "\n" * s.count("\n") if s[0] == "/" else s[0] + s[-1] if quotes else s
    return PIECE.sub(piece, text)


@functools.lru_cache(None)
def rules_for(word, kind, converts):
    rules = {"c": RULES + [WIDE] * (not converts), "c++": [RULES[0], CXX_FILES, CXX_NUMBERS], "helper": [RULES[0], CXX_FILES],
             "mac": [RULES[0]]}[kind]
    return [rule for rule in rules if rule[1].fullmatch(word)]


def look(path, shown, found, own=()):
    text = path.read_text(encoding="utf-8", errors="replace")
    code, texts = without_comments(text, True), without_comments(text, False)
    kind = "c" if path.suffix in (".c", ".h", ".inc") else "mac" if path.suffix in (".m", ".mm") else "helper" if "xpkit_host" in path.name else "c++"
    converts = bool(re.search(r"MultiByteToWideChar\s*\(\s*(?:CP_UTF8|65001)\b", code))
    lines, where, places = texts.split("\n"), None, set()

    def place(of, at, system, why):
        nonlocal where
        where = where or systems(code.split("\n"))
        n = of.count("\n", 0, at)
        if where[n] & system and not any(path.name == name and words in "\n".join(lines[n:n + 4]) for name, words in HARMLESS):
            places.add((n, why))

    for word in set(re.findall(r"[A-Za-z_]\w*", code)):
        ours = kind == "c" and word in NUMBERS | FILES
        rules = () if word in own and not ours else rules_for(word, kind, converts)
        for m in re.finditer(word + r"\b", code) if rules or ours else ():
            before = code[code.rfind("\n", 0, m.start()) + 1:m.start()]
            if re.search(r"\w$|(?:\.|->)\s*$|^\s*#\s*include|\bformat(?:__)?\s*\(\s*$", before):
                continue      # the end of a longer name, a member of something, a header's name, __attribute__((format(printf, 1, 2)))
            for system, _, behind, why in rules:
                if behind.match(code, m.end()):
                    place(code, m.start(), system, why)
            if ours and re.fullmatch(r"\s*#\s*(?:define|undef)\s+", before):
                place(code, m.start(), BOTH, "replaces a name of the header")
            elif ours and DECLARES.fullmatch(before) and REST.match(code, m.end()):
                place(code, m.start(), BOTH, "declares or defines a function of the header once more")
            elif ours and word in NUMBERS and not re.compile(CALL).match(code, m.end()):
                place(code, m.start(), BOTH, "the function itself instead of a call: that is the library's own, with the process's locale")
    for system, what, why in {"c": TEXTS, "c++": CXX_TEXTS}.get(kind, ()):
        for m in what.finditer(texts):
            place(texts, m.start(), system, why)
    found += [f"{shown}:{n + 1}: {why}\n    {lines[n].strip()[:150]}" for n, why in sorted(places)]


DECLARES = re.compile(r"(?:(?:extern|static|inline|const|unsigned|struct)\s+)*(?:char|int|double|float|FILE|DIR|lconv|dirent)\b[\s*]+")
REST = re.compile(r"\s*\([^=;{]*[;{]")
STATIC = re.compile(r"^\s*static\b[^;={}()]*?\b(\w+)\s*\(", re.M)
NEEDS = re.compile(r"(?<![\w.>])(" + "|".join(sorted(FILES | READS)) + r")\s*\(")


def main():
    root = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent)
    native, found, files, plugins = root / "native", [], 0, 0
    if not (native / "avionics" / HEADER).is_file():
        sys.exit(f"{native / 'avionics' / HEADER} is missing")
    for folder in sorted(p for p in native.iterdir() if p.is_dir() and p.name != "wasm"):      # that one is Rust: no locale, wide names
        sources = [p for p in sorted(folder.rglob("*")) if p.suffix in (".c", ".h", ".inc", ".cpp", ".hpp", ".cc", ".m", ".mm")
                   and not p.name.startswith(("._", "test_", "mock_", "fake_", "a380x_portable"))
                   and not {"test", "tests", "test_data", "dist", "out"} & set(p.relative_to(folder).parts[:-1])]
        if not any(p.suffix == ".c" for p in sources):
            continue
        plugins += 1
        files += len(sources)
        own = {name for p in sources for name in STATIC.findall(p.read_text(encoding="utf-8", errors="replace"))}      # its own open(door)
        for p in sources:
            look(p, p.relative_to(root), found, own)
        scripts = [p.read_text(encoding="utf-8") for p in (folder / "build.py", folder / "build.sh") if p.is_file()]
        if any("-include" in script and HEADER in script for script in scripts):
            if not any("-fsyntax-only" in script for script in scripts):
                found.append(f"{folder.relative_to(root)}: its build script never lets clang see the sources without {HEADER} (-fsyntax-only)\n"
                             "    only then it says that a text or a field is too small for what it gets")
        else:
            # a plugin that opens no file and reads no number may do without (aileron_datarefs)
            places = [f"{p.name}: {word}" for p in sources
                      for word in NEEDS.findall(without_comments(p.read_text(encoding="utf-8", errors="replace"), True))]
            if places:
                found.append(f"{folder.relative_to(root)}: its build script does not put {HEADER} in front (-include)\n"
                             f"    {len(places)} calls need it, the first in {places[0]}")
    if found:
        print("\n".join(found))
        sys.exit(f"{len(found)} places go around {HEADER} (docs/PORTABLE_FILES_AND_NUMBERS.md)")
    print(f"portable: {files} files of {plugins} plugins, none goes around {HEADER}")


if __name__ == "__main__":
    main()
