#!/usr/bin/env python3
"""Cockpit sounds whose switch came later than the sound pack: crew calls, seats, tables, the evacuation horn.

The FlyByWire sound pack (private, docs/FBW_SOUNDS.md) was made when these had no value in the plugin. Its list names switches of
X-Plane that nothing moves (sim/cockpit2/switches/generic_lights_switch[104] and up), so their sounds never came. This gives every
one of them the cockpit's own value. Wipers and sliding windows: tools/build_cockpit_glass.py.

    python3 tools/fbw_sound_switches.py --aircraft <aircraft> [--dry-run]                 (X-Plane closed)

Text lines of sounds/fbw/events.txt only, no audio. A second run changes nothing; without the pack nothing is done. A value that
the plugin does not have (an older one) makes no sound and does no harm.
"""
from __future__ import annotations

import argparse
import re
from pathlib import Path

PACK = "plugins/A380XAvionics/sounds/fbw/events.txt"
NOTHING = "sim/cockpit2/switches/generic_lights_switch"
COCKPIT, SURV = "a380x/xp12/cockpit/", "a380x/xp12/surv/"
LIMIT = 160          # sources the player takes (FS_MAX_SRC)
CALLS = ("all", "main_deck", "upper_deck", "purs", "rest_main", "rest_fwd")


def value(dataref: str, scale: str = "1") -> str:
    return f"dref {dataref} -1 {scale}"


def both(what: str, scale: str, dataref: str) -> list[tuple[str, str]]:
    """the captain's and the first officer's seat: one motor sound, whichever moves"""
    return [(f"{what}_CPT", value(f"{COCKPIT}captain_{dataref}")), (f"{what}_FO", value(f"{COCKPIT}first_officer_{dataref}")),
            (what, f"sum {scale} {what}_CPT {what}_FO")]


# source of the pack: the lines that take its place, helpers first
SOURCES = {
    "CALL_MECH": [("CALL_MECH", value(COCKPIT + "calls_mech_pressed"))],                 # the horn at the nose gear, while pressed
    "CALL_EMER": [("CALL_EMER", value("a380x/xp12/ovhd/pb/calls_emer"))],
    "CALL_ANY": [*((f"CALL_{name.upper()}", value(f"{COCKPIT}calls_{name}_pressed")) for name in CALLS),
                 ("CALL_ANY", "sum 1 " + " ".join(f"CALL_{name.upper()}" for name in CALLS))],
    "SEAT_FA": both("SEAT_FA", "-2", "seat_fwd_aft"),                                    # the cockpit's value grows aft, the pack's forward
    "SEAT_H": both("SEAT_H", "2", "seat_height"),
    "GPWS_OFF": [("GPWS_OFF", value(SURV + "gpws_sys_off"))],                            # MFD > SURV: no TOO LOW GEAR / FLAPS then
    "FLAPMODE_OFF": [("FLAPMODE_OFF", value(SURV + "flap_mode_off"))],
    "TABLE_CPT": [("TABLE_CPT", value(COCKPIT + "captain_table"))],
    "TABLE_FO": [("TABLE_FO", value(COCKPIT + "first_officer_table"))],
    "EVAC_HORN": [("EVAC_HORN", value(COCKPIT + "evac_horn"))],                          # EVAC COMMAND, until EVAC HORN SHUT OFF
}


def patch(text: str) -> tuple[str, list[str]]:
    """(new text, the sources that got a switch)"""
    heard: list[str] = []
    out: list[str] = []
    for line in text.split("\n"):
        found = re.fullmatch(rf"SRC (\w+) dref {re.escape(NOTHING)} \d+ \S+(\r?)", line)
        if not found or found[1] not in SOURCES:
            out.append(line)
            continue
        out += [f"SRC {name} {what}{found[2]}" for name, what in SOURCES[found[1]]]
        heard.append(found[1])
    names = [line.split()[1] for line in out if line.startswith("SRC ")]
    if len(names) != len(set(names)):
        raise ValueError(f"{PACK}: a source would be there twice")
    if len(names) > LIMIT:
        raise ValueError(f"{PACK}: {len(names)} sources, more than the {LIMIT} the player takes")
    return "\n".join(out), heard


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--aircraft", type=Path, required=True)
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()
    path = args.aircraft / PACK
    if not path.is_file():
        print(f"no FlyByWire sound pack in {args.aircraft}: nothing to do")
        return
    text = path.read_bytes().decode("utf-8")
    try:
        new, heard = patch(text)
    except ValueError as error:
        raise SystemExit(f"{error}; nothing written")
    print(f"{PACK}: " + (f"{len(heard)} sounds have their switch now: {', '.join(heard).lower()}" if heard else "nothing to change"))
    if heard and not args.dry_run:
        tmp = path.with_name(path.name + ".tmp-switches")
        tmp.write_bytes(new.encode("utf-8"))
        tmp.replace(path)


if __name__ == "__main__":
    main()
