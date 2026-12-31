#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Test bench: flies the finished plugin files of the aircraft without X-Plane (docs/TEST_BENCH.md).

  bench.py make  ROOT AIRCRAFT          build the bench, make the pretended X-Plane folder ROOT with a copy of AIRCRAFT
  bench.py run   ROOT SCRIPT [options]  fly a script (scripts/*.txt), network closed; the report is in ROOT/report
  bench.py prove ROOT                   show with broken plugins that each check finds its fault

Nothing of X-Plane is copied, started or written: its data folders are links, and the runs cannot write into them."""
import argparse
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
FLAGS = "-std=c11 -O1 -g -Wall -Wextra -Werror -Wno-deprecated-declarations -fvisibility=hidden".split()
LIBRARY = "@executable_path/../../../Resources/plugins/XPLM.framework/XPLM"
SANDBOX = """(version 1)
(allow default)
; no network: neither addresses nor names; the plugin and its display helper talk on this Mac only
(deny network-outbound (remote ip))
(allow network-outbound (remote ip "localhost:*"))
(deny network-outbound (literal "/private/var/run/mDNSResponder"))
(deny mach-lookup (global-name "com.apple.dnssd.service"))
(deny process-exec (literal "/usr/bin/open"))
(deny file-write* (subpath "{xplane}"))
"""


PLUGIN_MACROS = ["-DAPL=1", "-DIBM=0", "-DLIN=0", "-DXPLM200", "-DXPLM210", "-DXPLM300", "-DXPLM301", "-DXPLM302", "-DXPLM303", "-DXPLM400", "-DXPLM410", "-DXPLM411", "-DXPLM420"]

def folders(args) -> tuple[pathlib.Path, pathlib.Path]:
    """X-Plane's folder and the SDK: given, or found above this file."""
    places = [pathlib.Path(p) for p in (args.xplane, os.environ.get("XPLANE")) if p] + list(HERE.parents)
    xplane = next((p for p in places if (p / "Resources/plugins/DataRefs.txt").exists()), None)
    if not xplane:
        sys.exit("X-Plane's folder is not known: --xplane")
    places = [pathlib.Path(p) for p in (args.sdk, os.environ.get("XPLANE_SDK")) if p]
    sdk = next((p for p in places if (p / "CHeaders/XPLM").is_dir()), None)
    if not sdk:
        found = sorted(xplane.glob("Aircraft/*/source/*/SDK/CHeaders/XPLM"))
        sdk = found[0].parents[1] if found else sys.exit("the X-Plane SDK is not known: --sdk")
    return xplane.resolve(), sdk


def build(root: pathlib.Path, sdk: pathlib.Path) -> None:
    objects = root / "objects"
    objects.mkdir(parents=True, exist_ok=True)
    include = [f"-I{HERE}", f"-I{sdk}/CHeaders/XPLM", f"-I{sdk}/CHeaders/Widgets"]
    rest, parts = objects / "rest.c", []
    for source in [HERE / n for n in ("xplm.c", "xplm_draw.c", "world.c", "bench.c")] + [rest]:
        if source == rest:
            source.write_text(subprocess.run([sys.executable, HERE / "make_rest.py", sdk, *parts], check=True, capture_output=True, text=True).stdout, encoding="utf-8")
        made = objects / (source.stem + ".o")   # always anew: the flight model belongs to the project and changes without us
        subprocess.run(["clang", *FLAGS, *include, "-c", source, "-o", made], check=True)
        parts.append(made)
    library, program = root / "Resources/plugins/XPLM.framework/XPLM", root / "Bench.app/Contents/MacOS/bench"
    library.parent.mkdir(parents=True, exist_ok=True)
    program.parent.mkdir(parents=True, exist_ok=True)
    frameworks = [w for n in ("OpenGL", "CoreFoundation", "CoreGraphics", "ImageIO") for w in ("-framework", n)]
    subprocess.run(["clang", "-dynamiclib", "-install_name", LIBRARY, *parts, "-o", library, *frameworks], check=True)
    subprocess.run(["clang", *FLAGS, HERE / "main.c", library, "-o", program], check=True)
    subprocess.run(["clang", "-dynamiclib", *FLAGS, HERE / "patience.c", "-o", f"{program}.patience.dylib"], check=True)
    widgets = root / "Resources/plugins/XPWidgets.framework/XPWidgets"
    widgets.parent.mkdir(exist_ok=True)
    link(library, widgets)


def link(target: pathlib.Path, place: pathlib.Path) -> None:
    if place.is_symlink() or place.exists():
        if place.is_symlink() and os.readlink(place) == str(target):
            return
        place.unlink()
    place.parent.mkdir(parents=True, exist_ok=True)
    place.symlink_to(target)


def clone(source: pathlib.Path, place: pathlib.Path) -> None:
    place.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(["cp", "-cR", source, place], check=True)


def copy_aircraft(source: pathlib.Path, place: pathlib.Path) -> None:
    """Files that are written are clones; big folders that are only read are links."""
    work = place / "plugins/A380XWasm/work"   # read-only in the aircraft, as the owner's copy is
    if work.exists() and not work.is_symlink():
        work.chmod(0o755)
    if place.exists():
        shutil.rmtree(place)
    place.mkdir(parents=True)
    for p in source.iterdir():
        if p.is_dir() and p.name != "plugins":
            link(p, place / p.name)
        elif p.is_file():
            clone(p, place / p.name)
    for plugin in sorted((source / "plugins").iterdir()):
        if not (plugin / "mac_x64" / f"{plugin.name}.xpl").exists():
            continue
        for p in plugin.iterdir():
            if p.name == "win_x64":
                continue
            if p.name == "work":   # FlyByWire's modules write here; its old flight records stay away
                work.mkdir(parents=True)
                for q in p.iterdir():
                    if q.suffix != ".fdr":
                        clone(q, work / q.name)
                work.chmod(p.stat().st_mode & 0o777)
            elif p.is_dir() and p.name != "mac_x64":
                link(p, place / "plugins" / plugin.name / p.name)
            else:
                clone(p, place / "plugins" / plugin.name / p.name)
    for page in place.glob("plugins/*/mac_x64/xp-kit/*.html"):
        text = page.read_text(encoding="utf-8")
        if "Content-Security-Policy" not in text:   # a page without its own rule could ask the network through the system's web program
            rule = "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'self' data: blob: file: 'unsafe-inline' 'unsafe-eval'; connect-src 'none'\">"
            page.write_text(re.sub(r"(<head[^>]*>)", lambda m: m.group(1) + rule, text, count=1), encoding="utf-8")


def runway_lists(xplane: pathlib.Path, lists: pathlib.Path) -> None:
    import math
    runways, airports, head = [], [], None
    with open(xplane / "Global Scenery/Global Airports/Earth nav data/apt.dat", encoding="utf-8", errors="replace") as f:
        for line in f:
            if line.startswith(("1 ", "1\t", "16 ", "17 ")):
                w = line.split(None, 5)
                head = [w[4], float(w[1]), w[5].strip() if len(w) > 5 else "", False]
            elif line.startswith("100 ") and head:
                w = line.split()
                one, two = (w[8], float(w[9]), float(w[10])), (w[17], float(w[18]), float(w[19]))
                if not head[3]:
                    airports.append(f"{head[0]} {(one[1] + two[1]) / 2:.6f} {(one[2] + two[2]) / 2:.6f} {head[1]:.0f} {head[2]}")
                    head[3] = True
                c = math.cos(math.radians(one[1]))
                north, east = (two[1] - one[1]) * 111319.0, (two[2] - one[2]) * 111319.0 * c
                course, length = math.degrees(math.atan2(east, north)) % 360, math.hypot(north, east)
                for a, b, h, back in ((one, two, course, w[11]), (two, one, (course + 180) % 360, w[20])):
                    share = float(back) / length if length else 0   # displaced threshold
                    runways.append(f"{head[0]} {a[0]} {a[1] + (b[1] - a[1]) * share:.8f} {a[2] + (b[2] - a[2]) * share:.8f} {head[1] * 0.3048:.2f} {h:.3f} {length:.0f} {b[1]:.8f} {b[2]:.8f}")
    (lists / "runways.txt").write_text("\n".join(runways) + "\n", encoding="utf-8")
    (lists / "airports.txt").write_text("\n".join(airports) + "\n", encoding="utf-8")


def model_list(aircraft: pathlib.Path, lists: pathlib.Path) -> None:
    """Names the objects and the sound file of the aircraft ask X-Plane for."""
    names: dict[tuple[str, str], str] = {}
    parts: dict[pathlib.Path, str] = {}
    for acf in sorted(aircraft.glob("*.acf")):   # with and without cabin
        for o in sorted(set(re.findall(r"_v10_att_file_stl (\S.*)", acf.read_text(encoding="latin1")))):
            parts.setdefault(aircraft / "objects" / o.strip(), acf.name)
        parts.setdefault(acf.with_name(acf.stem + "_cockpit.obj"), acf.name)
    for path, user in parts.items():
        if not path.exists():
            names[("F", path.name)] = user
            continue
        data = path.read_bytes()
        for line in data[max(data.rfind(b"\nIDX"), 0):].decode("latin1").splitlines():
            w = line.split()
            if not w:
                continue
            if w[0] == "ATTR_cockpit_device":
                names[("S", w[1])] = path.name
            elif w[0].startswith(("ANIM_", "ATTR_manip_", "ATTR_light_level", "LIGHT_")):
                kind = "C" if w[0].startswith("ATTR_manip_command") else "D"
                for x in w[1:]:
                    if re.fullmatch(r"(sim|a380x)/[\w./-]+(\[\d+\])?", x):
                        names.setdefault((kind, re.sub(r"\[\d+\]$", "", x)), path.name)
    for sound in aircraft.glob("fmod/*.snd"):
        for x in re.findall(r"\b(?:sim|a380x)/[\w./-]+", sound.read_text(encoding="latin1")):
            names.setdefault(("E", x), sound.name)   # a value or a command
    (lists / "model.txt").write_text("".join(f"{k} {n} {f}\n" for (k, n), f in sorted(names.items())), encoding="utf-8")


def make(args) -> int:
    root, source = pathlib.Path(args.root).resolve(), pathlib.Path(args.aircraft).resolve()
    xplane, sdk = folders(args)
    if xplane == root or (root / "X-Plane.app").exists():
        sys.exit("the pretended folder must not be X-Plane's own")
    lists = root / "lists"
    for p in (lists, root / "Output/preferences", root / "report"):
        p.mkdir(parents=True, exist_ok=True)
    build(root, sdk)
    for name in ("Resources/default data", "Resources/default scenery", "Resources/plugins/DataRefs.txt", "Resources/plugins/Commands.txt", "Custom Data", "Global Scenery", "Custom Scenery"):
        if (xplane / name).exists():
            link(xplane / name, root / name)
    for name in ("earth_nav.dat", "earth_fix.dat"):
        own = xplane / "Custom Data" / name
        link(own if own.exists() else xplane / "Resources/default data" / name, lists / name)
    link(HERE / "scripts", root / "scripts")
    if not (lists / "runways.txt").exists():
        runway_lists(xplane, lists)
    copy_aircraft(source, root / "Aircraft/A380X")
    model_list(source, lists)
    (root / "bench.sb").write_text(SANDBOX.format(xplane=xplane), encoding="utf-8")
    print("made", root)
    return 0


def start(root: pathlib.Path, words: list[str], limit: float, env: dict | None = None, quiet: bool = False) -> int:
    command = ["nice", "-n", "5", "sandbox-exec", "-f", str(root / "bench.sb"), str(root / "Bench.app/Contents/MacOS/bench"), *words]
    run = subprocess.Popen(command, env={**os.environ, **(env or {})}, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL if quiet else None, stderr=subprocess.DEVNULL if quiet else None)
    try:
        return run.wait(timeout=limit)
    except subprocess.TimeoutExpired:
        run.terminate()
        run.wait()
        print(f"stopped after {limit:.0f} s")
        return 124


def faults(report: pathlib.Path) -> list[dict]:
    path = report / "faults.jsonl"
    return [json.loads(line) for line in path.read_text(encoding="utf-8", errors="replace").splitlines()] if path.exists() else []


def run(args) -> int:
    root = pathlib.Path(args.root).resolve()
    report = root / "report" / (args.name or pathlib.Path(args.script).stem + (f"_{args.seed}" if args.seed else ""))
    shutil.rmtree(report, ignore_errors=True)
    report.mkdir(parents=True)
    output = root / "Output"
    if not args.keep and (root / "bench.sb").exists() and not output.is_symlink():   # what the last pilot set must not decide this flight
        shutil.rmtree(output, ignore_errors=True)
    (output / "preferences").mkdir(parents=True, exist_ok=True)
    before = {p: (p.stat().st_mtime, p.stat().st_size) for p in files(root)}
    words = ["--script", args.script, "--out", str(report)]
    for name in ("acf", "only", "skip", "hour", "seed", "rate", "uneven", "seconds", "running"):
        if getattr(args, name):
            words += [f"--{name}", str(getattr(args, name))]
    words += ["--talk"] * args.talk + ["--real-time"] * args.real_time + ["--guard"] * args.guard + ["--clock"] * args.clock + ["--turned"] * args.turned + ["--early"] * args.early + ["--variation-east"] * args.variation_east
    env = {"MallocScribble": "1", "MallocPreScribble": "1", "MallocGuardEdges": "1"} if args.scribble else None
    code = start(root, words, args.limit, env)
    if (root / "Log.txt").exists():
        shutil.copyfile(root / "Log.txt", report / "Log.txt")
    asked: dict[str, list[str]] = {}
    for f in faults(report):
        if f["kind"].startswith("the aircraft asks"):
            asked.setdefault(f"{f['kind']} ({f['first']})", []).append(f["what"])
        else:
            print(f"  {f['plugin']}: {f['kind']}: {f['what']}  x{f['count']}  ({f['first']}) while {f['during']}")
    for what, names in asked.items():
        print(f"  {what}: {len(names)}: {', '.join(names[:12])}{' ...' if len(names) > 12 else ''}")
    changed = [p for p in files(root) if report not in p.parents and before.get(p) != (p.stat().st_mtime, p.stat().st_size) and p.name != "Log.txt"]
    print("written:", ", ".join(f"{p.relative_to(root)} ({p.stat().st_size} bytes)" for p in changed) or "nothing")
    return code


def files(root: pathlib.Path) -> list[pathlib.Path]:
    return [pathlib.Path(d) / n for top in ("Output", "Aircraft") for d, _, names in os.walk(root / top) for n in names if not (pathlib.Path(d) / n).is_symlink()] + [p for p in root.iterdir() if p.is_file()]


def prove(args) -> int:
    """Every broken plugin alone in an aircraft without other plugins: the bench must find its faults."""
    root = pathlib.Path(args.root).resolve()
    _, sdk = folders(args)
    place, bad = root / "broken", 0
    place.mkdir(exist_ok=True)
    for source in sorted((HERE / "broken").glob("*.c")):
        text = source.read_text(encoding="utf-8")
        wanted = re.findall(r"^ \* FINDS (.+)$", text, flags=re.M)
        names = [source.stem, f"{source.stem}_2"][:2 if re.search(r"^ \* TWICE", text, flags=re.M) else 1]
        report, words = root / "report/broken", []
        for name in names:
            subprocess.run(["clang", "-bundle", "-O1", "-g", "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-command-line-argument", "-Wno-deprecated-declarations", *PLUGIN_MACROS, f"-I{sdk}/CHeaders/XPLM", "-framework", "OpenGL",
                            source, root / "Resources/plugins/XPLM.framework/XPLM", "-o", place / f"{name}.xpl"], check=True)
            words += ["--plugin", str(place / f"{name}.xpl")]
        shutil.rmtree(report, ignore_errors=True)
        report.mkdir(parents=True)
        script = re.findall(r"^ \* SCRIPT (.+)$", text, flags=re.M)
        (report / "script.txt").write_text("\n".join(script or ["wait 3"]) + "\n", encoding="utf-8")
        hang = re.search(r"^ \* HANG (\d+)", text, flags=re.M)
        words += ["--script", str(report / "script.txt"), "--out", str(report), *(["--hang", hang[1]] if hang else []), *(["--guard"] if re.search(r"^ \* GUARD", text, flags=re.M) else [])]
        start(root, words, 120, quiet=True)
        found = [f"{f['kind']}: {f['what']}" for f in faults(report) if not f["kind"].startswith("the aircraft asks")]
        for want in wanted:
            ok = not found if want == "nothing" else any(want in f for f in found)
            bad += not ok
            print("PASS" if ok else "FAIL", source.stem, "->", want, "" if ok else f"(found: {found})")
    shutil.rmtree(place)
    print("all faults of the broken plugins were found" if not bad else f"{bad} faults were NOT found")
    return bad != 0


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    s = p.add_subparsers(dest="what", required=True)
    for name, function, places in (("make", make, ("root", "aircraft")), ("run", run, ("root", "script")), ("prove", prove, ("root",))):
        q = s.add_parser(name)
        q.set_defaults(function=function)
        for x in places:
            q.add_argument(x)
        q.add_argument("--xplane")
        q.add_argument("--sdk")
        if name == "run":
            q.add_argument("--name", help="folder of the report below ROOT/report")
            q.add_argument("--acf", help="another aircraft file, for example Aircraft/A380X/A380X-XP12_NoCabin.acf")
            q.add_argument("--only", help="plugins to load, others stay out")
            q.add_argument("--skip", help="plugins to leave out, for example A380XWasm")
            q.add_argument("--hour", type=float, help="time of day, UTC")
            q.add_argument("--seed", type=int, help="what the random pilot does (scripts/random.txt)")
            q.add_argument("--rate", type=float, help="frames in a second at the start (30); fewer make a run shorter")
            q.add_argument("--uneven", type=float, help="how unequal the frames are, in percent; some take much longer (0)")
            q.add_argument("--running", choices=("runway", "air"), help="the flight begins with running engines, on the runway or ten miles before it (otherwise cold and dark)")
            q.add_argument("--early", action="store_true", help="the script begins with the first frame, not after two seconds")
            q.add_argument("--keep", action="store_true", help="with the settings and files the last run left in the pretended Output folder (otherwise a fresh one)")
            q.add_argument("--turned", action="store_true", help="load the plugins in the opposite order")
            q.add_argument("--variation-east", action="store_true", help="X-Plane tells the magnetic variation with east as + (otherwise west: Laminar does not say)")
            q.add_argument("--seconds", type=float, help="real time after which the bench ends the flight in good order (exit code 5)")
            q.add_argument("--limit", type=float, default=900, help="seconds until the run is stopped by force")
            for x in ("talk", "real-time", "clock", "guard", "scribble"):
                q.add_argument(f"--{x}", action="store_true")
    args = p.parse_args()
    return args.function(args)


if __name__ == "__main__":
    raise SystemExit(main())
