#!/usr/bin/env python3
"""Mute X-Plane's built-in (legacy) engine, APU, click, flap, gear and avionics sounds when the FBW sound pack is installed
(docs/FBW_SOUNDS.md).

The A380 has no FMOD bank, so X-Plane plays its generic samples (Resources/sounds/engine, .../systems) for the
engines, starters, reversers, APU, panel clicks, flap and gear motors and the avionics fans. With the FBW A380X
pack in plugins/A380XAvionics/sounds/fbw the plugin plays those sounds itself (version 2 packs: the flap / slat
motors, the gear and its doors, the avionics ventilation); like silence_xplane_alerts.py this writes a 10 ms silent WAV of the same
name in <aircraft>/sounds/, which X-Plane uses instead of its own. Without the pack nothing is written (the
aircraft would be silent). X-Plane's tyre, touchdown-contact and weather sounds are kept.

    python3 silence_xplane_engine_sounds.py <aircraft folder>            write the silent overrides
    python3 silence_xplane_engine_sounds.py <aircraft folder> --check    report, write nothing
    python3 silence_xplane_engine_sounds.py <aircraft folder> --remove   delete them again (only our files)
"""
from __future__ import annotations

import argparse
import struct
import subprocess
import sys
from pathlib import Path

SOUNDS = (
    "engine/ENGINE_HI_BYPASS_JET_inn", "engine/ENGINE_HI_BYPASS_JET_out",
    "engine/STARTER_JET_inn", "engine/STARTER_JET_out",
    "engine/REVERSE_THRUST_inn", "engine/REVERSE_THRUST_out",
    "systems/APU", "systems/click",
    # X-Plane looks up engine and starter sounds per engine, not by the type name above.
    *(f"engine/{kind}{n}_{side}" for kind in ("engn", "star") for n in range(1, 5) for side in ("inn", "out")),
    "engine/AFTERBURNER_inn", "engine/AFTERBURNER_out",
)
# Played by version 2 packs only (systems events): muted only when the installed pack has them.
SOUNDS_V2 = ("systems/flap", "systems/gear", "systems/avionics")
PACK = Path("plugins/A380XAvionics/sounds/fbw/events.txt")
RATE = 44100
FRAMES = 441   # 10 ms


def silent_wav() -> bytes:
    data = b"\0\0" * FRAMES
    fmt = struct.pack("<HHIIHH", 1, 1, RATE, RATE * 2, 2, 16)   # PCM, mono, 16-bit
    return (b"RIFF" + struct.pack("<I", 4 + 8 + len(fmt) + 8 + len(data)) + b"WAVE"
            + b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"data" + struct.pack("<I", len(data)) + data)


def xplane_running() -> bool:
    return subprocess.run(["pgrep", "-x", "X-Plane"], capture_output=True).returncode == 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("aircraft", type=Path)
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--check", action="store_true")
    group.add_argument("--remove", action="store_true")
    args = parser.parse_args()
    if not any(args.aircraft.glob("*.acf")):
        sys.exit(f"not an aircraft folder (no .acf): {args.aircraft}")
    root = args.aircraft / "sounds"
    wav = silent_wav()
    pack_file = args.aircraft / PACK
    v2 = pack_file.is_file() and pack_file.read_text(errors="replace").startswith("A380X-FBW-SOUND 2")
    names = SOUNDS + SOUNDS_V2 if v2 or args.remove or args.check else SOUNDS
    state = {name: root / f"{name}.wav" for name in names}
    ours = [n for n, p in state.items() if p.is_file() and p.read_bytes() == wav]
    foreign = [n for n, p in state.items() if p.exists() and n not in ours]
    pack = pack_file.is_file()
    if args.check:
        print(f"{len(ours)}/{len(names)} muted in {root}; FBW pack {'installed (v2)' if v2 else 'installed' if pack else 'missing'}"
              + (f"; other files kept: {foreign}" if foreign else ""))
        return 0
    if xplane_running():
        sys.exit("X-Plane is running: close it first (X-Plane reads these files when the aircraft loads)")
    if args.remove:
        for name in ours:
            state[name].unlink()
        for d in {state[n].parent for n in ours}:
            if d.is_dir() and not any(d.iterdir()):
                d.rmdir()
        print(f"removed {len(ours)} silent overrides" + (f"; other files kept: {foreign}" if foreign else ""))
        return 0
    if not pack:
        sys.exit(f"no FBW sound pack in {args.aircraft / PACK.parent}: nothing muted (the engines would be silent)")
    written = 0
    for name, path in state.items():
        if name in foreign:
            continue   # never overwrite a sound someone else put there
        if name not in ours:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(wav)
            written += 1
    print(f"muted {len(names) - len(foreign)}/{len(names)} X-Plane engine/APU/click{'/flap/gear/avionics' if v2 else ''} sounds "
          f"in {root} ({written} written)"
          + (f"; other files kept: {foreign}" if foreign else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
