#!/usr/bin/env python3
"""Build/test an independent staged universal Mac trim module (and, with MinGW-w64, win_x64/A380XTrim.xpl);
never installs it."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE.parents[1]/'tools'))
import aircraft_version

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--sdk',required=True,type=Path)
    p.add_argument('--output',required=True,type=Path)
    p.add_argument('--mingw',default=shutil.which('x86_64-w64-mingw32-gcc') or '/opt/homebrew/bin/x86_64-w64-mingw32-gcc',
                   help='MinGW-w64 gcc for the Windows build (skipped when missing)')
    a=p.parse_args();out=a.output.resolve();sdk=a.sdk.resolve()
    if out.exists():p.error('Choose a fresh staging directory')
    out.mkdir(parents=True)
    evidence=[]
    def run(argv):
        r=subprocess.run(list(map(str,argv)),capture_output=True,text=True)
        evidence.append(dict(argv=list(map(str,argv)),stdout=r.stdout,stderr=r.stderr,code=r.returncode))
        if r.returncode:raise RuntimeError(r.stdout+r.stderr)
        return r.stdout.strip()
    plain=['-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-deprecated-declarations',*aircraft_version.flags()]
    flags=[*plain,'-include',HERE.parent/'avionics/a380x_portable.h']   # in front of every C file: docs/PORTABLE_FILES_AND_NUMBERS.md
    core=run(['clang',*flags,HERE/'trim.c',HERE/'test_trim.c','-o',out/'test_trim'])
    del core
    test=run([out/'test_trim'])
    defs=['-DAPL=1',*[f'-DXPLM{v}=1' for v in (200,210,300,301,302,303,400,410)]]
    run(['clang',*flags,*defs,'-I',sdk/'CHeaders/XPLM',HERE/'trim.c',HERE/'test_plugin.c',
         '-o',out/'test_plugin'])
    adapter_test=run([out/'test_plugin'])
    binary=out/'A380XTrim.xpl'
    run(['clang',*flags,*defs,'-fvisibility=hidden','-I',sdk/'CHeaders/XPLM',
         '-arch','arm64','-arch','x86_64','-mmacosx-version-min=11.0','-dynamiclib',
         HERE/'trim.c',HERE/'plugin.c','-F',sdk/'Libraries/Mac','-framework','XPLM',
         '-framework','OpenGL','-Wl,-install_name,A380XTrim.xpl','-o',binary])
    # for the warnings only: clang says "this field is too small" of the library's own snprintf and sscanf alone, not with the header
    run(['clang',*plain,*defs,'-I',sdk/'CHeaders/XPLM','-fsyntax-only',HERE/'trim.c',HERE/'plugin.c'])
    run(['codesign','--force','--sign','-',binary]);run(['codesign','--verify','--strict',binary])
    archs=run(['lipo','-archs',binary]);assert set(archs.split())=={'arm64','x86_64'}
    win=None;win_dlls=[]
    if a.mingw and Path(a.mingw).exists():
        (out/'win_x64').mkdir()
        win=out/'win_x64'/'A380XTrim.xpl'
        for how in (plain,flags):   # first for the warnings only: gcc says "this text may not fit" of the library's own snprintf alone, not with the header
            run([a.mingw,*how,'-DIBM=1',*[f'-DXPLM{v}=1' for v in (200,210,300,301,302,303,400,410)],'-I',sdk/'CHeaders/XPLM',
                 '-shared',HERE/'trim.c',HERE/'plugin.c',sdk/'Libraries/Win/XPLM_64.lib','-lopengl32','-static-libgcc','-lm',
                 '-Wl,--exclude-all-symbols','-o',win])
        objdump=Path(a.mingw).with_name(Path(a.mingw).name.replace('gcc','objdump'))
        if objdump.exists():
            pe=run([objdump,'-p',win])
            for sym in ('XPluginStart','XPluginStop','XPluginEnable','XPluginDisable','XPluginReceiveMessage'):assert sym in pe,sym
            win_dlls=sorted({l.split(':',1)[1].strip() for l in pe.splitlines() if 'DLL Name:' in l})
    else:print('MinGW not found: Windows binary skipped')
    report=dict(format=1,version=aircraft_version.version(),staged_only=True,simulator_tested=False,minimum_xplane='12.1.0',
        test=test,adapter_test=adapter_test,architectures=archs.split(),sha256=hashlib.sha256(binary.read_bytes()).hexdigest(),
        windows=dict(file='win_x64/A380XTrim.xpl',sha256=hashlib.sha256(win.read_bytes()).hexdigest(),dependencies=win_dlls) if win else None,
        source_hashes={n:hashlib.sha256((HERE/n).read_bytes()).hexdigest()
                       for n in ('trim.h','trim.c','plugin.c','test_trim.c','test_plugin.c','build.py','../a380x_version.h',
                                 '../avionics/a380x_portable.h','../avionics/a380x_portable_win.h')},commands=evidence)
    (out/'build-report.json').write_text(json.dumps(report,indent=2).replace(str(Path.home()),'~')+'\n')   # it travels with the aircraft
    print(test);print(adapter_test);print('Staged:',out)

if __name__=='__main__':main()
