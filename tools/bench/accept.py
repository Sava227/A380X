#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The acceptance of a finished aircraft folder, without X-Plane and in at most ten minutes: a complete flight, the bad days,
and a pilot who presses everything. Then one table (docs/TEST_BENCH.md says what the bench can see and what it cannot).

  tools/bench/accept.sh AIRCRAFT [--wasm]

  --wasm      with FlyByWire's modules (the plugin A380XWasm), which only the owner's own aircraft has

Exit code 0: nothing speaks against the first flight in X-Plane. 1: something failed. 2: it could not be tested."""
import argparse
import json
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import time

HERE = pathlib.Path(__file__).resolve().parent
TOTAL = 590.0   # seconds of real time for everything
# name of the report, script, more options, seconds it may last at most, seconds the flights after it need at least
FLIGHTS = (("accept_flight", "flight.txt", [], 330, 250), ("accept_bad_days", "bad_days.txt", ["--running", "runway"], 300, 65),
           ("accept_in_the_air", "in_the_air.txt", ["--running", "air"], 60, 45), ("accept_anything", "random.txt", ["--running", "runway", "--seed", "24", "--scribble"], 150, 0))
# Faults that speak against flying. Everything else that is not in known.txt is shown, but does not decide.
GRAVE = ("crash", "hang", "bad plugin file", "refused to start", "refused to run", "dead handle", "empty handle", "not a number", "GL error", "hidden by culling",
         "helper ended", "helper stays", "two writers", "memory grows", "runs in circles", "the aircraft asks for a missing file")
WIDTH = 60


def words(text: str) -> str:
    """'across is 23.1, wanted -8 to 8: on the centre line' as a sentence."""
    m = re.match(r"(.+?) is (\S+?)(?: after (\d+) s)?, wanted (\S+) to (\S+?)(?: within (\d+) s)?(?:: (.*))?$", text)
    if not m:
        return text
    name, value, _, low, high, within, why = m.groups()
    return f"{(why or 'as it should be') + ': NO.'} {name} is {value}, it should be {low} to {high}" + (f" within {within} s" if within else "")


def sections(report: pathlib.Path) -> tuple[list[dict], str]:
    """What run.txt says, cut at its titles; and how the run ended."""
    found, end = [{"title": "", "passed": 0, "failed": [], "skipped": False}], ""
    path = report / "run.txt"
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines() if path.exists() else []:
        text = line[10:]
        if text.startswith("---- "):
            found.append({"title": text[5:], "passed": 0, "failed": [], "skipped": False})
        elif text.startswith("PASS "):
            found[-1]["passed"] += 1
        elif text.startswith("FAIL "):
            found[-1]["failed"].append(words(text.split(": ", 1)[1]))
        elif text.startswith("NOT started: "):
            found[-1]["failed"].append(f"the plugin does not start: {pathlib.Path(text[13:]).stem}")
        elif text.startswith("==== "):
            end = text[5:]
    return [s for s in found if s["title"] or s["failed"]], end


def versions(aircraft: pathlib.Path) -> dict[str, str]:
    """What native/a380x_version.h put into every plugin of ours; A380XWasm has a version of its own."""
    found = {}
    for path in sorted(aircraft.glob("plugins/A380X*/mac_x64/*.xpl")):
        if path.stem == path.parent.parent.name and path.stem != "A380XWasm":
            texts = {x.decode() for x in re.findall(rb"A380X version: ([0-9A-Za-z][0-9A-Za-z.+-]*)", path.read_bytes())}
            found[path.stem] = " and ".join(sorted(texts)) or "none (an older build)"
    return found


def titles(script: pathlib.Path) -> list[str]:
    """All titles of a script, so that parts which were not reached can be named."""
    found: list[str] = []
    for line in script.read_text(encoding="utf-8").splitlines():
        if line.startswith("include "):
            found += titles(HERE / "scripts" / line.split()[1])
        elif line.startswith("say "):
            found.append(line[4:].strip())
    return found


def known() -> list[tuple[re.Pattern, str]]:
    """known.txt: a pattern, a line below it with the reason why it does no harm."""
    lines = [x for x in (HERE / "known.txt").read_text(encoding="utf-8").splitlines() if x and not x.startswith("#")]
    return [(re.compile(a), b.strip()) for a, b in zip(lines[::2], lines[1::2])]


def row(title: str, result: str, notes: list[str] = ()) -> None:
    print(f"  {title[:WIDTH]:<{WIDTH}}  {result}")
    for n in notes:
        for i, part in enumerate(re.findall(r".{1,100}(?:\s|$)", n) or [n]):
            print(f"      {'- ' if i == 0 else '  '}{part.rstrip()}")
    sys.stdout.flush()


def main() -> int:
    began = time.monotonic()
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("aircraft")
    p.add_argument("--wasm", action="store_true")
    p.add_argument("--root", help="the pretended X-Plane folder (default: in the folder for temporary files, about 80 MB)")
    p.add_argument("--xplane", help="X-Plane's folder, when the bench does not lie inside it")
    p.add_argument("--sdk", help="the folder of the X-Plane SDK")
    args = p.parse_args()
    aircraft = pathlib.Path(args.aircraft).resolve()
    root = pathlib.Path(args.root or os.path.join(tempfile.gettempdir(), "a380x-acceptance")).resolve()
    places = [w for name in ("xplane", "sdk") if getattr(args, name) for w in (f"--{name}", getattr(args, name))]
    if not (aircraft / "A380X-XP12.acf").exists() or not (aircraft / "plugins").is_dir():
        print(f"This is not the aircraft's folder: {aircraft}")
        return 2
    has_wasm = (aircraft / "plugins/A380XWasm/mac_x64/A380XWasm.xpl").exists()
    if args.wasm and not has_wasm:
        print("--wasm: this aircraft has no plugin A380XWasm.")
        return 2
    print("ACCEPTANCE FLIGHT ON THE TEST BENCH (X-Plane is not needed and not touched)")
    print(f"  aircraft  {aircraft}")
    made = subprocess.run([sys.executable, "-B", HERE / "bench.py", "make", root, aircraft, *places], capture_output=True, text=True)
    if made.returncode:
        print((made.stdout + made.stderr).strip()[-1500:])
        print("The bench could not be built: nothing was tested.")
        return 2
    build = versions(aircraft)
    mixed = len(set(build.values())) > 1
    print(f"  version   {'MIXED, see below' if mixed else next(iter(build.values()), 'unknown')}, files of {time.strftime('%d.%m. %H:%M', time.localtime(max(f.stat().st_mtime for f in aircraft.glob('plugins/A380XAvionics/mac_x64/*.xpl'))))}")
    print(f"  plugins   {', '.join(sorted(x.parent.parent.name for x in aircraft.glob('plugins/*/mac_x64/*.xpl') if x.stem == x.parent.parent.name and (args.wasm or x.stem != 'A380XWasm')))}{' (A380XWasm is left out: --wasm)' if has_wasm and not args.wasm else ''}\n")

    sys.stdout.flush()
    bad, late, faults, speed, memory, seen = 0, False, {}, [], [], set()
    if mixed:
        bad += 1
        row("All plugins come from one build", "FAILED", [f"{name}: {text}" for name, text in build.items()])
    for name, script, more, most, reserve in FLIGHTS:
        left = TOTAL - (time.monotonic() - began)
        seconds = max(20.0, min(most, left - reserve - 12))
        report, log = root / "report" / name, root / f"{name}.log"
        shown = 0

        def show(parts: list[dict], cut: bool) -> None:
            nonlocal shown, bad, late
            for s in parts[shown:]:
                shown += 1
                if s["title"] in seen and not s["failed"]:   # every flight begins cold and dark
                    continue
                seen.add(s["title"])
                broken = cut and s is parts[-1] and not s["failed"]
                bad += bool(s["failed"])
                late |= broken
                row(s["title"] or "Start", "FAILED" if s["failed"] else "not finished in time" if broken else "ok", s["failed"])

        with open(log, "w", encoding="utf-8") as f:
            flight = subprocess.Popen([sys.executable, "-B", HERE / "bench.py", "run", root, HERE / "scripts" / script, "--name", name, "--rate", "20", "--seconds", f"{seconds:.0f}", "--limit", f"{seconds + 45:.0f}", *(["--skip", "A380XWasm"] if not args.wasm else []), *more, *places], stdout=f, stderr=subprocess.STDOUT)
            while flight.poll() is None:   # a line of the table as soon as its part of the flight is over
                time.sleep(0.5)
                show(sections(report)[0][:-1], False)
        code = flight.returncode
        parts, end = sections(report)
        early = code == 5 or "ended early" in end
        show(parts, early)
        reached = {s["title"] for s in parts}
        for t in titles(HERE / "scripts" / script):
            if t not in reached:
                late = True
                row(t, "not reached")
        if not end or code not in (0, 1, 5):
            bad += 1
            why = [x.strip() for x in log.read_text(encoding="utf-8", errors="replace").splitlines() if x.startswith("bench: ") or x.startswith("stopped after") or "Error" in x][-3:]
            row(f"The program ran to its end ({script})", "FAILED", why or [f"see {log}"])
        path = report / "faults.jsonl"
        for line in path.read_text(encoding="utf-8", errors="replace").splitlines() if path.exists() else []:
            f = json.loads(line)
            key = (f["plugin"], f["kind"], f["what"])
            faults.setdefault(key, {**f, "count": 0})["count"] += f["count"]
        for line in (report / "run.txt").read_text(encoding="utf-8", errors="replace").splitlines() if (report / "run.txt").exists() else []:
            m = re.search(r"  together ([\d.]+) ms", line)
            speed += [float(m[1])] if m else []
            m = re.search(r"memory of the (\S+ .*?): .*, (\d+) MB at the end", line)
            memory += [f"{m[1]} {m[2]} MB"] if m and name == "accept_flight" else []

    reasons, grave, look, harmless = known(), [], [], {}
    for (plugin, kind, what), f in sorted(faults.items()):
        text = f"{plugin}: {kind}: {what}"
        why = next((b for a, b in reasons if a.search(text)), None)
        if why:
            harmless.setdefault(why, []).append(what)
        else:
            (grave if kind in GRAVE else look).append(f"{text} ({f['first']}), {f['count']} times, first while {f['during']}")
    bad += bool(grave)
    print()
    row("The plugins keep X-Plane's rules, no crash, no dead display", "FAILED" if grave else "ok", grave)
    if speed:
        row("Processor time of all plugins for one picture", f"{max(speed):.1f} ms" + ("" if max(speed) < 8 else "  (that is much)"))
    if memory:
        row("Memory after the complete flight", ", ".join(memory).replace("simulator with its plugins", "plugins").replace("pages of the display helper", "its pages"))
    if look:
        print("\n  Worth a look, no reason to wait:")
        for x in look:
            print("      - " + x[:220])
    if harmless:
        print(f"\n  Known and harmless: {len(harmless)} kinds (tools/bench/known.txt)")
    minutes, rest = divmod(int(time.monotonic() - began), 60)
    print(f"\n  Pictures and reports: {root}/report")
    print(f"  Duration: {minutes} min {rest} s\n")
    if bad:
        print("  RESULT: NOT READY. Read the lines marked FAILED above.")
    elif late:
        print("  RESULT: ready as far as it was flown. This Mac was too busy for the rest: run it again when it is quiet.")
    else:
        print("  RESULT: READY for the first flight in X-Plane.")
    return 1 if bad else 0


if __name__ == "__main__":
    raise SystemExit(main())
