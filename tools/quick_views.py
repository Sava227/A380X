#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Sixteen ready cockpit views for the A380X (docs/COCKPIT_VIEWS.md).

X-Plane keeps the quick views (sim/view/quick_look_0 ... 19, number pad 0 ... 9) in <aircraft file>_prefs.txt. This
writes the A380X's views there, and the same ones into the list of X-Camera, for every aircraft file in the folder. A
number under which the pilot has stored a view stays as it is, and so does an X-Camera list with views of his own.

    python3 quick_views.py <aircraft folder>            add the views (X-Plane closed: it writes the file when it ends)
    python3 quick_views.py <aircraft folder> --check    report, write nothing; exit code 1 when views are missing
    python3 quick_views.py --header <file>              the same text for the installer (installer/core/a3i_views.h)
"""
from __future__ import annotations

import argparse
import os
import re
import sys
from pathlib import Path

AIRCRAFT = "A380X-XP12*.acf"                # each aircraft file has its own two lists
PREFS, CAMERA = "{}_prefs.txt", "X-Camera_{}.csv"
EMPTY = "I\n10 Version\n"                   # the beginning of X-Plane's file; what is not in it has X-Plane's own value

# number, name, metres right / up / back of the aircraft's centre of gravity, heading (right +), pitch (up +).
# Made for a field of view of 60 to 75 degrees: tools/test_quick_views.py holds what each one has to show.
VIEWS = (
    (0, "Captain", -0.530352, 2.346960, -27.129639, 0.0, -16.0),
    (1, "Captain PFD and ND", -0.464, 1.978, -27.655, 0.0, -19.0),
    (2, "Pedestal", 0.0, 2.342, -26.943, 0.0, -60.0),
    (3, "Captain MFD and keyboard", -0.175, 2.208, -27.383, 0.0, -58.0),
    (4, "Captain flyPad", -0.740, 2.130, -27.380, -52.0, -29.0),
    (5, "FCU", 0.0, 2.280, -27.440, 0.0, -20.0),
    (6, "First officer", 0.530352, 2.346960, -27.129639, 0.0, -16.0),
    (7, "All displays", 0.0, 2.300, -26.923, 0.0, -23.5),
    (8, "Overhead panel front", 0.0, 1.901, -27.128, 0.0, 65.0),
    (9, "Overhead panel rear", 0.0, 2.099, -26.697, 0.0, 65.0),
    (10, "Observer", 0.0, 2.420, -26.350, 0.0, -12.0),
    (11, "First officer PFD and ND", 0.464, 1.978, -27.655, 0.0, -19.0),
    (12, "Radio panels and ECAM panel", 0.0, 2.041, -27.304, 0.0, -80.0),
    (13, "First officer MFD and keyboard", 0.175, 2.208, -27.383, 0.0, -58.0),
    (14, "First officer flyPad", 0.740, 2.130, -27.380, 52.0, -29.0),
    (15, "Centre panel", 0.043, 1.992, -27.615, 0.0, -19.0),
)


def block(view: tuple) -> str:
    """One view as X-Plane writes it. The last six lines belong to views from outside: usual values, not used here."""
    n, _, x, y, z, psi, the = view
    return f"_iql_view_type_{n} v_3dc\n" + "".join(f"_iql_{key}_{n} {value:.6f}\n" for key, value in (
        ("pe_x", x), ("pe_y", y), ("pe_z", z), ("look_os_psi", psi % 360.0), ("look_os_the", the), ("zoom_rat", 1.0),
        ("circ_psi", 0.0), ("circ_the", -10.0), ("circ_dis", 120.0), ("pscroll_x_pix", 0.0), ("pscroll_y_pix", 0.0)))


def missing(text: str) -> list[tuple]:
    """The views whose number is still free in the text of a file of X-Plane; none when it is another file."""
    if not re.match(r"[^\n]*\n[^\n]*Version[^\n]*\n", text):
        return []
    taken = {int(n) for n in re.findall(r"^_iql_view_type_(\d+) ", text, re.M)}
    return [view for view in VIEWS if view[0] not in taken]


def add_to_prefs(text: str) -> str:
    """The text with the views for all free numbers, where X-Plane has them: behind the line _hobs_time."""
    views = missing(text)
    if not views:
        return text
    lines = text.splitlines(keepends=True)
    eol = "\r\n" if lines[1].endswith("\r\n") else "\n"
    at = next((i + 1 for i, line in enumerate(lines) if line.startswith("_hobs_time")), 2)
    head = "".join(lines[:at])
    return head + ("" if head.endswith("\n") else eol) + "".join(map(block, views)).replace("\n", eol) + "".join(lines[at:])


def add_to_camera(text: str) -> str:
    """The X-Camera rows; only when the list still holds nothing but the one view it was shipped with."""
    rows = text.splitlines()
    if len(rows) != 2 or not rows[1].startswith("Cockpit,Pilot View,1,"):
        return text
    tail = rows[1].split(",")[8:]
    return "\n".join([rows[0]] + [",".join(["Cockpit", name, str(n + 1)] + [f"{value:.6f}" for value in place] + tail)
                                  for n, name, *place in VIEWS]) + "\n"


def header() -> str:
    body = ",\n".join("\n".join(f'    "{line}\\n"' for line in block(view).splitlines()) for view in VIEWS)
    return ("/* SPDX-License-Identifier: GPL-3.0-or-later\n"
            " * The ready cockpit views, one string each. Written by tools/quick_views.py --header: do not edit. */\n"
            f"static const char *const a3i_views[] = {{\n{body}}};\n")


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("aircraft", type=Path, nargs="?")
    p.add_argument("--check", action="store_true")
    p.add_argument("--header", type=Path)
    a = p.parse_args(argv)
    if a.header:
        a.header.write_bytes(header().encode("ascii"))
        return 0
    names = sorted(file.stem for file in a.aircraft.glob(AIRCRAFT)) if a.aircraft else []
    if not names:
        p.error(f"no aircraft file {AIRCRAFT} there")
    without = 0
    for name in names:
        for path, change in ((a.aircraft / PREFS.format(name), add_to_prefs), (a.aircraft / CAMERA.format(name), add_to_camera)):
            if path.is_file():
                old = path.read_bytes().decode("utf-8", "surrogateescape")
            elif change is add_to_prefs:
                old = EMPTY                                     # X-Plane has not written it yet
            else:
                continue                                        # X-Camera makes its list when it is installed
            new = change(old)
            if new == old:
                print(f"{path.name}: nothing to add")
                continue
            without += 1
            added = len(missing(old)) if change is add_to_prefs else len(VIEWS)
            if not a.check:
                temporary = path.with_name(path.name + ".new")
                temporary.write_bytes(new.encode("utf-8", "surrogateescape"))
                os.replace(temporary, path)
            print(f"{path.name}: {added} views " + ("missing" if a.check else "added"))
    return 1 if a.check and without else 0


if __name__ == "__main__":
    sys.exit(main())
