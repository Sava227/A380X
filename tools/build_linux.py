#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the aircraft's plugins for Linux (x86-64): docs/LINUX.md says what works there and what is missing.

    python3 tools/build_linux.py --sdk <X-Plane SDK> [--out linux-build] [--install <aircraft folder>]

Needs gcc and g++ (or clang), and the development files of OpenGL and libcurl:
    Debian, Ubuntu:  sudo apt install build-essential libgl-dev libcurl4-openssl-dev
    Fedora:          sudo dnf install gcc gcc-c++ mesa-libGL-devel libcurl-devel
    Arch:            sudo pacman -S base-devel libglvnd curl

The lists of files come from the build scripts of macOS and Windows, so that a new file is in all three.
--install puts each plugin into <aircraft>/plugins/<name>/lin_x64 and changes nothing else.
"""
import argparse
import importlib.util
import os
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import shlex
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
PROJECT = Path(__file__).resolve().parents[1]
NATIVE = PROJECT / 'native'
AVIONICS = NATIVE / 'avionics'
sys.path.insert(0, str(PROJECT / 'tools'))
import aircraft_version  # noqa: E402

WARN = ['-Wall', '-Wextra', '-Wno-deprecated-declarations', '-Wno-format-truncation']
WARN_CLANG = ['-Wno-unknown-warning-option']       # clang does not know the last one
XPLM = [f'-DXPLM{v}=1' for v in (200, 210, 300, 301, 303, 400, 410)]


def avionics_build():
    spec = importlib.util.spec_from_file_location('a380x_avionics_build', AVIONICS / 'build.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def script(name: str):
    path = NATIVE / name / 'build.py'
    spec = importlib.util.spec_from_file_location(f'a380x_{name}_build', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def plugins() -> dict:
    """name: C files, C++ files, flags, libraries"""
    b, afs = avionics_build(), script('afs')
    pages = [n for n in b.MFD_PAGE_MODULES if (AVIONICS / f'a380x_mfd_page_{n}.c').is_file()]
    oit = NATIVE / 'oit'
    return {
        # Without A380X_XPKIT: there is no display helper for Linux, the plugin draws every screen itself.
        'A380XAvionics': (
            [b.PLUGIN, b.CORE, b.EFB, b.FAILURES, b.EFB_CORE, b.EFB_CHARTS, b.GUIDANCE, b.AURALS, b.ADIRS, b.ACARS_NET,
             *b.ELEC_NETWORK_SOURCES, *b.FWS_SOURCES, *b.MFD_CORE_SOURCES,
             *[AVIONICS / f'a380x_mfd_page_{n}.c' for n in pages], *b.SIMBRIEF_SOURCES, *b.PERF_SOURCES],
            list(b.CXX_SOURCES),
            ['-DA380X_XPAP_DEFAULT=0', '-DA380X_XPAP_DATAREF=1',
             *[f'-DA380X_MFD_HAVE_PAGE_{n.upper()}=1' for n in pages if n != 'data']],
            ['-lGL', '-lcurl', '-lpthread']),
        'A380XAFS': ([NATIVE / 'afs' / n for n in (*afs.CORE, 'afs_plugin.c')], [], ['-DXPLM302=1', '-I', NATIVE / 'afs'], []),
        'A380XAileronDatarefs': ([NATIVE / 'aileron_datarefs' / n for n in ('aileron_datarefs.c', 'a380x_surface_motion.c')], [],
                                 ['-ffp-contract=off'], []),
        'A380XDoors': ([NATIVE / 'doors' / 'A380XDoors.c'], [], [], []),
        'A380XGround': ([NATIVE / 'ground' / 'A380XGround.c'], [], [], []),
        'A380XOIT': ([oit / 'src' / n for n in ('oit_core.c', 'oit_draw.c', 'oit_gl.c', 'oit_xplm.c')], [],
                     ['-I', oit / 'src', '-I', oit / 'gen', '-Wno-unused-parameter', '-Wno-missing-field-initializers'], ['-lGL']),
        'A380XTrim': ([NATIVE / 'trim' / n for n in ('trim.c', 'plugin.c')], [], ['-DXPLM302=1'], ['-lGL']),
    }


def run(command) -> str:
    result = subprocess.run([str(x) for x in command], capture_output=True, text=True)
    if result.returncode:
        raise SystemExit(f'{" ".join(map(str, command))}\n{result.stderr[-6000:]}')
    return result.stderr


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--sdk', type=Path, default=os.environ.get('XPLM_SDK'), help='folder with CHeaders and Libraries')
    parser.add_argument('--out', type=Path, default=Path('linux-build'))
    parser.add_argument('--cc', default='gcc')
    parser.add_argument('--cxx', default='g++')
    parser.add_argument('--only', help='one plugin')
    parser.add_argument('--install', type=Path, help='the aircraft folder')
    parser.add_argument('--no-library-check', action='store_true', help='a cross build without libGL and libcurl for Linux')
    args = parser.parse_args()
    if not args.sdk or not (args.sdk / 'CHeaders/XPLM/XPLMPlugin.h').is_file():
        parser.error('--sdk: the X-Plane SDK, with CHeaders/XPLM')
    cc, cxx = shlex.split(args.cc), shlex.split(args.cxx)
    if any(word in args.cc for word in ('clang', 'zig')):
        WARN.extend(WARN_CLANG)
    shared = ['-O2', '-fPIC', '-fvisibility=hidden', '-DLIN=1', *XPLM]
    headers = ['-I', args.sdk / 'CHeaders/XPLM']
    wanted = {n: p for n, p in plugins().items() if not args.only or n == args.only}
    if not wanted:
        parser.error(f'--only: one of {", ".join(plugins())}')
    for name, (c_files, cxx_files, flags, libraries) in wanted.items():
        objects = args.out / 'objects' / name
        objects.mkdir(parents=True, exist_ok=True)

        def compile_one(source: Path):
            target = objects / (source.name + '.o')
            if source.suffix == '.c':
                said = run([*cc, '-std=c11', *shared, *WARN, *aircraft_version.flags(), *flags, '-include', AVIONICS / 'a380x_portable.h',
                            *headers, '-c', source, '-o', target])
            else:
                said = run([*cxx, '-std=c++17', *shared, *WARN, '-c', source, '-o', target])
            return target, said

        with ThreadPoolExecutor(os.cpu_count() or 4) as pool:
            done = list(pool.map(compile_one, [*c_files, *cxx_files]))
        for _, said in done:
            if said:
                print(said, file=sys.stderr)
        result = args.out / name / 'lin_x64' / f'{name}.xpl'
        result.parent.mkdir(parents=True, exist_ok=True)
        # X-Plane brings XPLM itself, so the plugin does not name that library. The first link is the check that nothing is missing.
        link = [*(cxx if cxx_files else cc), '-shared', *[o for o, _ in done]]
        after = [*([] if args.no_library_check else libraries), '-lm', *(['-static-libstdc++', '-static-libgcc'] if cxx_files else [])]
        if not args.no_library_check:
            run([*link, args.sdk / 'Libraries/Lin/XPLM_64.so', *after, '-Wl,--no-undefined', '-o', objects / 'check.so'])
        run([*link, *after, '-o', result])
        print(f'{result}  {result.stat().st_size} bytes, {len(done)} files')
        if args.install:
            folder = args.install / 'plugins' / name
            if not folder.is_dir():
                raise SystemExit(f'{folder} is not there: is this the aircraft?')
            (folder / 'lin_x64').mkdir(exist_ok=True)
            shutil.copy2(result, folder / 'lin_x64' / f'{name}.xpl')
            print(f'   installed in {folder / "lin_x64"}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
