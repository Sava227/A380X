#!/usr/bin/env python3
"""Build and test the A380XAFS plugin (custom AP/FD/A-THR) into a fresh staging folder; never installs it.

  1. test/afs_sim.c       closed-loop simulator: SID/STAR/approach/autoland/go-around/hold, A/THR speed hold,
                          protections, selected modes (every check must pass)
  2. test/test_plugin.c   afs_plugin.c against a mock XPLM: override leases, command paths, flight-plan sources
                          and sequencing, state wire, gains datarefs and gains.ini
     test/flight_bench.c  the autopilot with the flight law of A380XAvionics (../avionics/a380x_fctl.h) on a strip
                          model of the aircraft: by hand, take-off, cruise modes, automatic landings
  3. A380XAFS/mac_x64/A380XAFS.xpl (arm64 + x86_64, ad-hoc signed) and, with MinGW, win_x64/A380XAFS.xpl
  4. build-report.json    test output, binaries, SHA-256 of every source

First afs_situation_table.h is made again from the sources (tools/build_situation_table.py, docs/SITUATIONS.md): a new variable that
nobody has decided about ends the build, with its name, its place and what to do.
"""
import argparse
import concurrent.futures
import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "tools"))
import aircraft_version

CORE = ["afs_geo.c", "afs_plan.c", "afs_lnav.c", "afs_vnav.c", "afs_laws.c", "afs_fg.c"]
HEADERS = ["afs_core.h", "afs_config.h", "a380x_afs_wire.h", "a380x_motion.h", "a380x_spool.h"]
AVIONICS = HERE.parent / "avionics"
SITUATION = ["afs_situation.inc", "a380x_situation_fmt.h", "afs_situation_table.h", "situation_autopilot.txt"]   # docs/SITUATIONS.md
LAW = ["a380x_fctl.h", "a380x_law.h"]   # A380XAvionics' flight law: only the flight bench compiles it here
FLAGS = ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-deprecated-declarations"]
XPLM = [*(f"-DXPLM{v}=1" for v in (200, 210, 300, 301, 302, 303, 400, 410)), *aircraft_version.flags()]

PORTABLE = ["a380x_portable.h", "a380x_portable_win.h"]   # in front of every C file: docs/PORTABLE_FILES_AND_NUMBERS.md
PLAIN, FLAGS = FLAGS, [*FLAGS, "-include", AVIONICS / PORTABLE[0]]


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--sdk", required=True, type=Path, help="X-Plane SDK root (CHeaders/, Libraries/)")
    p.add_argument("--output", required=True, type=Path, help="fresh staging directory")
    p.add_argument("--mingw", default=shutil.which("x86_64-w64-mingw32-gcc") or "/opt/homebrew/bin/x86_64-w64-mingw32-gcc",
                   help="MinGW-w64 gcc for the Windows build (skipped when missing)")
    a = p.parse_args()
    out, sdk = a.output.resolve(), a.sdk.resolve()
    if out.exists():
        p.error("choose a fresh staging directory")
    tables = subprocess.run([sys.executable, "-I", str(HERE.parent.parent / "tools/build_situation_table.py"), "--sdk", str(sdk), "--only", "afs", "--write"],
                            capture_output=True, text=True)
    if tables.returncode:
        raise SystemExit(tables.stderr + tables.stdout)
    out.mkdir(parents=True)
    evidence = []

    def run(argv, cwd=None):
        argv = list(map(str, argv))
        r = subprocess.run(argv, capture_output=True, text=True, cwd=cwd)
        evidence.append(dict(argv=argv, code=r.returncode, stdout=r.stdout[-20000:], stderr=r.stderr[-20000:]))
        if r.returncode:
            raise RuntimeError(f"{' '.join(argv)}\n{r.stdout}{r.stderr}")
        return r.stdout.strip()

    core = [HERE / n for n in CORE]
    headers = sdk / "CHeaders" / "XPLM"
    work = out / "tests"
    work.mkdir()

    run(["clang", *FLAGS, "-I", HERE, *core, HERE / "test" / "afs_sim.c", "-o", work / "afs_sim", "-lm"])
    run(["clang", *FLAGS, "-I", HERE, "-I", AVIONICS, *core, HERE / "test" / "flight_bench.c", "-o", work / "flight_bench", "-lm"])
    with concurrent.futures.ThreadPoolExecutor(3) as pool:      # independent of each other, a few seconds each
        sim, *flights = pool.map(run, [[work / "afs_sim"], [work / "flight_bench"], [work / "flight_bench", "-measured"],
                                       [work / "flight_bench", "-measured", "-engines"]])
    flights = "\n".join(flights)
    plug_dir = work / "fake-plugin"
    plug_dir.mkdir()
    run(["clang", *FLAGS, "-DAPL=1", *XPLM, "-I", headers, "-I", HERE, *core, HERE / "test" / "test_plugin.c",
         "-o", work / "test_plugin", "-lm"])
    boundary = run([work / "test_plugin", plug_dir])

    stage = out / "A380XAFS"
    (stage / "mac_x64").mkdir(parents=True)
    mac = stage / "mac_x64" / "A380XAFS.xpl"
    run(["clang", *FLAGS, "-DAPL=1", *XPLM, "-fvisibility=hidden", "-I", headers, "-I", HERE,
         "-arch", "arm64", "-arch", "x86_64", "-mmacosx-version-min=11.0", "-dynamiclib",
         *core, HERE / "afs_plugin.c", "-F", sdk / "Libraries" / "Mac", "-framework", "XPLM",
         "-Wl,-install_name,A380XAFS.xpl", "-o", mac])
    # for the warnings only: clang says "this field is too small" of the library's own snprintf and sscanf alone, not with the header
    run(["clang", *PLAIN, "-DAPL=1", *XPLM, "-I", headers, "-I", HERE, "-fsyntax-only", *core, HERE / "afs_plugin.c"])
    run(["codesign", "--force", "--sign", "-", mac])
    run(["codesign", "--verify", "--strict", mac])
    archs = run(["lipo", "-archs", mac]).split()
    assert set(archs) == {"arm64", "x86_64"}, archs
    exports = run(["nm", "-gU", "-arch", "arm64", mac])
    for sym in ("_XPluginStart", "_XPluginStop", "_XPluginEnable", "_XPluginDisable", "_XPluginReceiveMessage"):
        assert sym in exports, sym
    binaries = [dict(file="A380XAFS/mac_x64/A380XAFS.xpl", sha256=sha(mac), bytes=mac.stat().st_size, architectures=archs)]

    if a.mingw and Path(a.mingw).exists():
        (stage / "win_x64").mkdir()
        win = stage / "win_x64" / "A380XAFS.xpl"
        for flags in (PLAIN, FLAGS):   # first for the warnings only: gcc says "this text may not fit" of the library's own snprintf alone, not with the header
            run([a.mingw, *flags, "-DIBM=1", *XPLM, "-I", headers, "-I", HERE, "-shared", *core, HERE / "afs_plugin.c",
                 sdk / "Libraries" / "Win" / "XPLM_64.lib", "-static-libgcc", "-lm", "-Wl,--exclude-all-symbols", "-o", win])
        objdump = Path(a.mingw).with_name(Path(a.mingw).name.replace("gcc", "objdump"))
        pe = run([objdump, "-p", win]) if objdump.exists() else ""
        if pe:
            for sym in ("XPluginStart", "XPluginStop", "XPluginEnable", "XPluginDisable", "XPluginReceiveMessage"):
                assert sym in pe, sym
            dlls = sorted({line.split(":", 1)[1].strip() for line in pe.splitlines() if "DLL Name:" in line})
        else:
            dlls = []
        binaries.append(dict(file="A380XAFS/win_x64/A380XAFS.xpl", sha256=sha(win), bytes=win.stat().st_size,
                             architectures=["x86_64"], dependencies=dlls))
    else:
        print("MinGW not found: Windows binary skipped")

    shutil.copy2(HERE / "README.md", stage / "README.md")
    sources = [*CORE, *HEADERS, "../a380x_version.h", "afs_plugin.c", "test/afs_notes.h", "test/afs_sim.c", "test/test_plugin.c", "test/flight_bench.c", "test/bench_airframe.h",
               "build.py", "README.md"]
    report = dict(format=1, plugin="A380XAFS", version=aircraft_version.version(), signature="a380x.afs", staged_only=True, simulator_tested=False,
                  minimum_xplane="11.50 (XPLM 3.0 flight-loop API)", sim_test=sim.splitlines()[-1] if sim else "",
                  boundary_test=boundary, flight_bench=flights, binaries=binaries,
                  situation_table=tables.stdout.strip(), situation_hashes={n: sha(HERE / n) for n in SITUATION},
                  source_hashes={n: sha(HERE / n) for n in sources},
                  flight_law_hashes={n: sha(AVIONICS / n) for n in LAW},
                  portable_hashes={n: sha(AVIONICS / n) for n in PORTABLE},
                  sdk_inputs={str(Path(x).relative_to(sdk)): sha(x) for x in
                              [sdk / "Libraries" / "Mac" / "XPLM.framework" / "XPLM", sdk / "Libraries" / "Win" / "XPLM_64.lib"]
                              if Path(x).exists()},
                  commands=evidence)
    (out / "build-report.json").write_text(json.dumps(report, indent=2).replace(str(Path.home()), "~") + "\n")   # it travels with the aircraft
    shutil.rmtree(work)
    print(sim.splitlines()[-1] if sim else "")
    print(boundary)
    print(flights)
    print("Staged:", stage)


if __name__ == "__main__":
    main()
