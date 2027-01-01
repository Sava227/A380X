# Files and numbers in the plugins

For everybody who writes C for this aircraft. In short: **write `fopen`, `rename`, `snprintf`, `strtod` as always.** The
build puts one header in front of every C file, `native/avionics/a380x_portable.h`, and with it these names are safe. A
source file never includes it itself.

## What it is good for

**A comma instead of a point.** All plugins share X-Plane's process, and a process has one locale. As soon as any add-on
calls `setlocale(LC_ALL, "")` on a German, French or Russian computer, `snprintf("%.3f")` writes `2,345` and `strtod` stops
at the point. Without the header all displays and both flyPads then get text that is no JSON, `fcu-calibration.ini` counts as
broken (no thrust detents) and a SimBrief plan is refused. With it, our numbers always follow the "C" locale, and the
process's own locale stays as the other add-on wants it.

**A folder named "Flüge".** On Windows the usual file functions read a name in the system's code page, X-Plane gives UTF-8.
In a folder with an accent, Cyrillic or Chinese letters no file is found: saved settings, navigation data, calibration,
sounds. With the header the same functions take UTF-8.

## What to write

| You write | What happens |
| --- | --- |
| `snprintf` `vsnprintf` `sprintf` `vsprintf` `fprintf` `vfprintf` `printf` `sscanf` `vsscanf` `fscanf` `strtod` `strtof` `atof` `localeconv` | "C" locale on both systems, with the same digits: `"%.0f"` of 2.5 is 2 on Windows too. Return value, closing zero, `%zu`, `%lld` and the compiler's check of the format stay |
| `isdigit` `isspace` `isalnum` `iscntrl` `toupper` ... | only the letters of ASCII. In a foreign locale `isspace` takes half an "à" for a space |
| `fopen` `rename` `remove` `unlink` `mkdir` `rmdir` `stat` `access` `opendir` `readdir` `closedir` | Windows: names in UTF-8 (or, when they are none, in the code page), `/` or `\`, longer than 260 letters too, `errno` as usual. The Mac's own functions already do this |

- `XPLMEnableFeature("XPLM_USE_NATIVE_PATHS", 1)` comes first in `XPluginStart`, before anything asks X-Plane for a path. Until
  then a Mac gets one with colons (`XPLMPlugin.h`), which no function opens.
- `rename` replaces an existing file on Windows too, in one step. Save settings as `a380x_prefs_file.h` does.
- `mkdir(path, 0777)` compiles on both systems.
- `readdir` gives names in UTF-8. A name that UTF-8 cannot say (half a letter) is left out.
- The mode of `fopen` is handed on as it is: `"rb"` for everything we read ourselves, so that a text keeps its line ends.

## What not to write

`tools/check_portable.py` finds these, and `build.py` stops there. It takes half a second and runs on any copy:
`python3 tools/check_portable.py [<copy>]`. A place that is right as it is goes into its list `HARMLESS`, with the reason.

| Not | But |
| --- | --- |
| `setlocale`, `uselocale`, `_configthreadlocale` | nothing: the numbers are right already. It would change them for everybody else |
| `snprintf_l`, `_strtod_l`, `__stdio_common_...` | the usual name |
| `snprintf` as a pointer, or in brackets: `(snprintf)(...)` | a function of your own that calls it |
| `strcasecmp`, `strcoll`, `wcstod`, `strtold`, `asprintf`, `mbstowcs`, `iswspace` | your own loop with `toupper`; `strtod`; `snprintf`; `MultiByteToWideChar(CP_UTF8, ...)` |
| `%1$d`, `%b`, `%m`, `%n` in a text to write | the arguments in their order; no compiler says so, but Windows' library does not know them |
| `%ls`, `%lc`, `%S` in a text of bytes | `WideCharToMultiByte(CP_UTF8, ...)`, then `%s`. In the C locale a letter above 255 makes the whole call fail |
| `%Lf`, `%'d`, `swprintf` with a number, `strftime` with `%b` | `double`; digits in groups by hand; `snprintf` and then wide letters; a table of names |
| `open`, `fopen_s`, `_stat64`, `system`, `MoveFileExA`, `FindFirstFile`, `CreateFile` ... in Windows code | the usual names above |
| a wide name of your own (`_wfopen`, `CreateFileW`) | allowed in a file that converts from `CP_UTF8`. Best as `a380x_xpkit_windows.inc`: first strictly (`MB_ERR_INVALID_CHARS`), then `CP_ACP`. `LoadLibraryW` and `CreateProcessW` want `\` |

C++ does not get the header (its library needs the real names). In a plugin leave texts with numbers and files to a C file.
The display helpers `A380XDisplayHost` are programs of their own: nobody sets a locale there.

Python that runs on the pilot's computer (`tools/nd_airport_preview.py` reads the sceneries for the airport map) names the
encoding in every `open` and `read_text`: `encoding="utf-8", errors="replace"`. By itself Windows takes the code page.

A new plugin gets the header with two words in its build script, before the first `-c`:
`-include ../avionics/a380x_portable.h`. It also gets one more line, `clang -fsyntax-only` with the same flags and without
those two words (`native/doors/build.sh` shows both). The checker complains when one of them is missing. (`aileron_datarefs`
opens no file and reads no number and does without.)

## How it is checked

- `test_part_portable.c`: numbers and letters in German, French and Russian processes, and the Windows half on a small made-up
  Windows: UTF-8, code pages 1252, 1251 and 932, broken letters, long and relative names, `\\server\share`, every mode,
  missing files, `errno`, listings, no memory, eight threads at once.
- `build.py` runs **every** test program in a process that another add-on has switched to German (`test_comma_locale.c`,
  loaded in front of each). A number that goes around the header makes the test of its feature fail.
- `tools/test_check_portable.py` tries the checker on made-up plugins: each way around the header, and good code that it must
  leave alone.
- `tools/test_portable_windows.py` really runs what MinGW makes for Windows. `tools/windows_on_mac.c` becomes a DLL, and the
  same file is a loader that runs this DLL on a Mac, by Rosetta, in a Windows that is made up after Microsoft's pages: the
  options that go to Windows' library are those of MinGW's own functions, the texts are the same letter by letter, and files,
  folders, long names, code pages and errors do what they should. So does the crash memory (`a380x_crash_memory.h`), which
  opens its file itself. Without MinGW or Rosetta it is skipped.
- Both compilers check whether a text fits (`-Wformat-truncation`, "will always overflow") only for the library's own
  `snprintf` and `sscanf`. So every build script compiles its sources once more without the header, for this check only.

No real Windows has run it yet. What a tester should look at there: X-Plane in a folder such as
`D:\Flüge\X-Plane 12` (or a Cyrillic one); the displays start, `Log.txt` has no line "missing/invalid aircraft-local
fcu-calibration.ini", a setting of the flyPad is still there after a restart, the FMS finds its navigation data.

## Why it is made this way

- **No `setlocale` around our calls.** It is the process's, so another thread would write a point where it wants a comma.
- **Macros for numbers, real functions for files.** MinGW's `stdio.h` insists on declaring `snprintf` itself; `remove`,
  `access` and `stat` are names that structures use too.
- **As few other names as possible.** A header in front of every file must not take names away. So the old DOS names of
  Windows' `io.h` (`read`, `write`, `open`, `close`, `tell`, `eof` ...) are left out: a source may have its own `tell`, and who
  needs the library's one writes `_read`, `_close` and so on.
- **The "C" locale is made once**, by the first number, and swapped in with one atomic step. When there is no memory for it,
  the library uses the process's locale: as without the header, never worse.
- **Windows' library gets the options that MinGW gives it.** Without them it is an older one: exact halves always go up
  (`"%.1f"` of 0.25 is 0.3, on the Mac 0.2), and a text that is too long has no closing zero. (Windows 10 before version 2004
  rounds that way whatever one asks for, with and without the header.)
- **UTF-8 first, strictly, then the code page, for each part between two `/`.** X-Plane gives UTF-8 (every plugin asks for it
  with `XPLM_USE_NATIVE_PATHS`), but a scenery's name from `scenery_packs.ini` may be in the code page. Never cut at `\`: in
  Japanese and Chinese code pages that byte is also the second half of a letter.
- **Costs nothing.** Mac, nanoseconds for each call without and with the header: `snprintf("%.3f")` 121 and 121, `strtod` 15
  and 11, `sscanf("%lf %d")` 80 and 80, `isspace` with `toupper` 1.7 and 0.8. All the work of the avionics plugin for one
  picture takes 0.2 ms with and without it. On Windows the same library functions do the work as before, they only get the
  locale handed over.
- **Linux:** glibc has `strtod_l` but no `snprintf_l`. There the thread gets the "C" locale for the one call (`uselocale`),
  which no other thread notices. Nobody has flown a Linux build yet: docs/LINUX.md.
