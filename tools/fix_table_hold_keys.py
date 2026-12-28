#!/usr/bin/env python3
"""Tray tables that hung unfolded over the footwell while stowed.

The table, meal table and keyboard tray unfold in steps that start part-way through the travel (a table
slides out first, then unfolds from 0.667). X-Plane extrapolates a keyframe table past its first and last
key, so at 0 (stowed) those steps ran backwards, by up to 334 degrees.

Each table without a key at 0 or 1 gets one, equal to its first or last key. Only those lines are added;
every other line is untouched; re-running is a no-op. cockpit_feedback.py writes the same keys when the
objects are regenerated.

    python3 tools/fix_table_hold_keys.py --aircraft "<X-Plane>/Aircraft/A380X-XP12" [--dry-run]
"""
from __future__ import annotations

import argparse
import re
from pathlib import Path

REF = re.compile(rb"a380x/xp12/cockpit/(captain|first_officer)_(table|meal_table|keyboard)$")
KEY = re.compile(rb"(\s*ANIM_(?:trans|rotate)_key\s+)(\S+)(.*)$", re.S)
BEGIN, KEYS, END = ((b"ANIM_trans_" + w, b"ANIM_rotate_" + w) for w in (b"begin", b"key", b"end"))


def _at(line: bytes, value: bytes) -> bytes:
    head, _old, tail = KEY.match(line).groups()
    return head + value + tail


def fix_data(data: bytes) -> tuple[bytes, int]:
    out, keys, added = [], None, 0
    for line in data.splitlines(keepends=True):
        words = line.split()
        command = words[0] if words else b""
        if command in BEGIN:
            keys = [] if REF.match(words[-1]) else None
        elif keys is not None and command in KEYS:
            keys.append(line)
            continue
        elif keys is not None and command in END:
            if len(keys) > 1:
                first, last = (float(keys[i].split()[1]) for i in (0, -1))
                before = [_at(keys[0], b"0")] if first > 0 else []
                after = [_at(keys[-1], b"1")] if last < 1 else []
                added += len(before) + len(after)
                keys = before + keys + after
            out += keys
            keys = None
        out.append(line)
    return b"".join(out), added


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--aircraft", type=Path, required=True)
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()
    for path in sorted((args.aircraft / "objects/interior").rglob("*.obj")):
        fixed, added = fix_data(path.read_bytes())
        if added:
            print(f"{path.name}: {added} hold keys")
            if not args.dry_run:
                path.write_bytes(fixed)


if __name__ == "__main__":
    main()
