#!/usr/bin/env python3
"""Clicks of the overhead toggle levers: one for every step, however the lever is moved (docs/OVERHEAD_SWITCHES.md).

The FlyByWire sound pack (private, docs/FBW_SOUNDS.md) clicked on X-Plane's toggle commands, which SEAT BELTS, NO MOBILE
and STROBE do not use any more (tools/sign_switches.py). The lever lines of the pack's `lswitch` event are replaced: the player
now listens to the value of each lever, so a click, a key, a hardware switch and the flyPad's presets all sound, once.

Other levers may click already, by their commands, in X-Plane's own sound engine: fmod/A380X-XP12.snd (docs/A330_SOUND_FILL.md)
has NOSE, LOGO, WING, RWY TURN OFF, STORM, STBY COMPASS, EMER EXIT LT, EVAC and ELT. The pack gets no line for a lever found
there, or it would click twice. Run the tool again when the pack or that list has changed.

    python3 tools/fbw_switch_clicks.py --aircraft <aircraft> [--dry-run]                  (X-Plane closed)

Text lines of sounds/fbw/events.txt only, no audio. A second run changes nothing; without the pack nothing is done. A
value that the plugin does not have (an older one) makes no sound and does no harm.
"""
from __future__ import annotations

import argparse
import re
from pathlib import Path

PACK = "plugins/A380XAvionics/sounds/fbw/events.txt"
FILL, FILL_BANK = "fmod/A380X-XP12.snd", "fmod/Master Bank.bank"      # X-Plane plays the list only with its bank
LIMIT = 720          # controls a plugin older than 2026-12-23 takes: one more and it refuses the whole pack
EVENT = "lswitch"
SW, LIGHTS, COCKPIT = "sim/cockpit2/switches/", "a380x/xp12/elec/lights/", "a380x/xp12/cockpit/"
# lever: its value, and where it sits in metres from the centre of gravity (+x right, +y up, +z aft). The pivot (x, y, z) in
# panel_a380_cockpit_ovhd_knobs_4k.obj is there at (-x, y - 0.8658, 4.8771 - z), as measured at the levers the pack had.
LEVERS = {
    LIGHTS + "strobe_switch": "-0.1345 2.4904 -27.615",
    SW + "beacon_on": "-0.1019 2.4905 -27.6152",
    SW + "navigation_lights_on": "-0.0692 2.4904 -27.6154",
    COCKPIT + "logo_lt": "-0.0365 2.4905 -27.6151",
    COCKPIT + "wing_lt": "-0.1344 2.4734 -27.6516",
    COCKPIT + "rwy_turn_off": "-0.1018 2.4736 -27.6519",
    SW + "landing_lights_on": "-0.0688 2.4732 -27.6519",
    LIGHTS + "nose_switch": "-0.0367 2.4736 -27.6518",
    SW + "fasten_seat_belts": "0.0357 2.4735 -27.652",
    SW + "no_smoking": "0.0706 2.4737 -27.6517",
    COCKPIT + "stby_compass_lt": "0.0285 2.4906 -27.615",
    COCKPIT + "storm_lt": "0.0612 2.4903 -27.615",
    COCKPIT + "emer_exit_lt": "0.1339 2.4737 -27.6515",
    COCKPIT + "evac_capt": "-0.2064 2.6027 -27.3574",
    COCKPIT + "elt": "-0.2044 2.7485 -27.0478",
}
# commands that moved a lever, now or in an earlier export: their click would come on top of the lever's
COMMANDS = {
    *(f"sim/lights/{light}_lights_toggle" for light in ("nav", "beacon", "strobe", "taxi", "landing")),
    "sim/lights/landing_lights_on", "sim/lights/landing_lights_off",
    "sim/systems/seatbelt_sign_toggle", "sim/systems/no_smoking_toggle",
    *(f"{LIGHTS}{lever}_{way}" for lever in ("nose", "strobe") for way in ("up", "down")),
    *(f"{lever}_{way}" for lever in LEVERS if lever.startswith(COCKPIT) for way in ("up", "down")),
}


def own_commands(lever: str) -> set[str]:
    """one position up, one down: the commands of the levers on the plugin's values"""
    name = lever.removesuffix("_switch")
    return {name + "_up", name + "_down"}


def filled(snd: str) -> set[str]:
    """levers that X-Plane's own sound engine clicks"""
    sounding = set(re.findall(r"^\s*EVENT_CMND_\w+\s+(\S+)", snd, re.MULTILINE))
    return {lever for lever in LEVERS if own_commands(lever) & sounding}


def patch(text: str, others: set[str] = frozenset()) -> tuple[str, int]:
    """(new text, controls in the pack); no line for the other levers, those that click elsewhere"""
    lines = text.split("\n")
    at = [i for i, line in enumerate(lines) if line.split()[:3] == ["EVENT", EVENT, "control"]]
    if len(at) != 1 or "END" not in lines[at[0]:]:
        raise ValueError(f"expected one event {EVENT} in {PACK}, found {len(at)}")
    end = lines.index("END", at[0])
    # CTRL <edge> <cmd|dref> <name> ...: every line of a lever goes, wherever the pack has one
    kept = [not (f[:1] == ["CTRL"] and len(f) > 3 and f[3] in COMMANDS | LEVERS.keys()) for f in (line.split() for line in lines)]
    first = next((i for i in range(at[0], end) if not kept[i]), end)
    clicks = [f"CTRL change dref {lever} -1 {where}" for lever, where in LEVERS.items() if lever not in others]
    out = [line for i, line in enumerate(lines[:first]) if kept[i]] + clicks + [line for i, line in enumerate(lines[first:], first) if kept[i]]
    return "\n".join(out), sum(line.startswith("CTRL ") for line in out)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--aircraft", type=Path, required=True)
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()
    path = args.aircraft / PACK
    if not path.is_file():
        print(f"no FlyByWire sound pack in {args.aircraft}: nothing to do")
        return
    text, snd = path.read_bytes().decode("utf-8"), args.aircraft / FILL
    others = filled(snd.read_text(encoding="utf-8", errors="replace")) if snd.is_file() and (args.aircraft / FILL_BANK).is_file() else set()
    new, controls = patch(text, others)
    if controls > LIMIT:
        raise SystemExit(f"{PACK}: {controls} controls, more than the {LIMIT} an older plugin takes; nothing written")
    print(f"{PACK}: {'nothing to change' if new == text else f'{len(LEVERS) - len(others)} levers click by their value'}, {controls} controls")
    if others:
        print(f"{FILL} already clicks for {', '.join(sorted(lever.rsplit('/', 1)[1] for lever in others))}")
    if new != text and not args.dry_run:
        tmp = path.with_name(path.name + ".tmp-switches")
        tmp.write_bytes(new.encode("utf-8"))
        tmp.replace(path)


if __name__ == "__main__":
    main()
