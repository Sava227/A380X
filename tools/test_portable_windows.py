"""native/avionics/a380x_portable.h as MinGW compiles it for Windows, really run: tools/windows_on_mac.c says how."""
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
HEADER = HERE.parent / "native/avionics/a380x_portable.h"
SOURCE = HERE / "windows_on_mac.c"
MINGW = shutil.which("x86_64-w64-mingw32-gcc") or "/opt/homebrew/bin/x86_64-w64-mingw32-gcc"
FLAGS = ["-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror"]


def missing():
    if sys.platform != "darwin" or not Path(MINGW).exists():
        return "needs a Mac with MinGW"
    return "" if subprocess.run(["arch", "-x86_64", "/usr/bin/true"], capture_output=True).returncode == 0 else "needs Rosetta"


@unittest.skipIf(missing(), missing())
class PortableWindows(unittest.TestCase):
    def test_the_windows_half_in_a_real_dll(self):
        with tempfile.TemporaryDirectory() as folder:
            def run(*command):
                result = subprocess.run([*map(str, command)], capture_output=True, encoding="utf-8", errors="replace", cwd=folder)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                return result.stdout
            # the tests, a second source of the same plugin, and the same calls with MinGW's own functions
            for name, how in (("tests", ["-include", HEADER]), ("second", ["-DSECOND", "-include", HEADER]), ("plain", ["-DPLAIN"])):
                run(MINGW, *FLAGS, "-Wno-format-truncation", *how, "-c", SOURCE, "-o", name + ".o")
            run(MINGW, "-shared", "-nostartfiles", "-static-libgcc", "-e", "DllMainCRTStartup", "tests.o", "second.o", "plain.o", "-o", "test.dll")
            run("clang", *FLAGS, "-Wno-format-nonliteral", "-arch", "x86_64", SOURCE, "-liconv", "-o", "loader")
            (Path(folder) / "disk").mkdir()
            self.assertIn("passed", run(Path(folder) / "loader", "test.dll", Path(folder) / "disk"))


if __name__ == "__main__":
    unittest.main()
