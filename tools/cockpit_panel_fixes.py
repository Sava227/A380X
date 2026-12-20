#!/usr/bin/env python3
"""Tester fixes on the installed cockpit objects (no FBW glTF needed). Every function is idempotent.

1. EFIS range knobs: the two baked green ZOOM squares of the panel legend decal are lit at every range.  The live
   EFIS SELECTOR lamps (a380x_cockpit_controls.obj) already show ZOOM, so the baked ones are dropped.
2. RTO ARM: FBW's key mesh is only the frame of the key, so a click on its face hit nothing.  A click face is added.
3. RMP reception knobs: the frosted pointer of each cap glows green while the knob is out (lit texture, same UVs).
4. Panel legends: the glareshield follows its own INTEG knob, everything else (main panel, pedestal, overhead, side) the
   pedestal INTEG LT knob, both dark without electrical power (a380x/xp12/lighting/legend_glareshield, legend_panel).
5. ACCUS REINFLATE (pedestal, next to PARK BRK): the button had no click spot at all although its command works.
6. The four pedestal light knobs get their printed names as tooltips.

    python3 tools/cockpit_panel_fixes.py --aircraft <aircraft> [--out <dir>] [--check]
"""
from __future__ import annotations

import argparse
import re
from pathlib import Path

import numpy as np

PANELS = "objects/interior/cockpit-panels/"
DECAL = PANELS + "decal_a380x_cockpit_decal_emis.obj"
MIP03 = PANELS + "panel_a380_cockpit_mip03_4k.obj"
RMP_KNOBS = PANELS + "panel_a380_cockpit_pedestal_knobs01_4k.obj"
CONTROLS = "objects/interior/cockpit-controls/a380x_cockpit_controls.obj"
KNOB_LIT = "../../../textures/interior/cockpit-panels/rmp_knob_pointer_lit.png"
OLD_REF = "a380x/xp12/lighting/integral"                                  # the glareshield knob itself (its motion keeps it)
GLARE_REF, PANEL_REF = "a380x/xp12/lighting/legend_glareshield", "a380x/xp12/lighting/legend_panel"
MARK = "# A380X PANEL FIX V1 "
# lit texel block of the baked ZOOM squares (one green cell of a380x_cockpit_decal_emis_lit.png)
ZOOM_UV = ((0.6415, 0.1470), (0.6470, 0.1520))
# RTO ARM key frame, measured from its 216 indices: right -x, up and the normal toward the crew of the brake panel
UP, NORMAL = np.array([0, 0.9407128632, 0.3392039343]), np.array([0, 0.3392039343, -0.9407128632])
RTO_CENTRE, RTO_HALF = np.array([-0.145605, 2.711995, 32.928241]), 0.0085
# ACCUS REINFLATE: plunger 14.6 mm wide in a 20.5 mm hole of the pedestal (panel_a380_cockpit_pedestal_knobs02_4k.obj)
ACCU_UP, ACCU_NORMAL = np.array([0, 0.0800000000, 0.9967948636]), np.array([0, 0.9967948636, -0.0800000000])
ACCU_CENTRE, ACCU_HALF = np.array([0.1333, 2.3943, 32.0417]), 0.0095


def fmt(v: float) -> str:
    return f"{v:.10f}".rstrip("0").rstrip(".") or "0"


def arrays(lines):
    """Vertex rows (x y z nx ny nz u v) and the index list of an OBJ8."""
    vt = np.array([[float(x) for x in l.split()[1:9]] for l in lines if l.startswith("VT")])
    idx = np.array([int(x) for l in lines if l.startswith("IDX") for x in l.split()[1:]])
    return vt, idx


def drop_baked_zoom(text: str) -> str:
    """Remove the top-level two-triangle draws whose faces are the green ZOOM squares of the EFIS range knobs."""
    lines = text.split("\n")
    vt, idx = arrays(lines)
    depth, out, dropped = 0, [], 0
    (u0, v0), (u1, v1) = ZOOM_UV
    for l in lines:
        w = l.split()
        if w and w[0] == "ANIM_begin": depth += 1
        elif w and w[0] == "ANIM_end": depth -= 1
        elif w and w[0] == "TRIS" and w[2] == "6" and depth == 0:
            uv = vt[idx[int(w[1]):int(w[1]) + 6]][:, 6:8]
            if (uv[:, 0] > u0).all() and (uv[:, 0] < u1).all() and (uv[:, 1] > v0).all() and (uv[:, 1] < v1).all():
                dropped += 1
                continue
        out.append(l)
    if dropped not in (0, 2):
        raise ValueError(f"expected two baked ZOOM squares, found {dropped}")
    return "\n".join(out)


def append_quad(lines, corners, normal, uv=((0, 0),) * 4) -> int:
    """Append one quad (bottom left, bottom right, top right, top left as the crew see it); its first index."""
    row = next(i for i, l in enumerate(lines) if l.startswith("POINT_COUNTS"))
    p = lines[row].split()
    nv, ni = int(p[1]), int(p[4])
    last_vt = max(i for i, l in enumerate(lines) if l.startswith("VT"))
    last_idx = max(i for i, l in enumerate(lines) if l.startswith("IDX"))
    lines[last_idx + 1:last_idx + 1] = [f"IDX\t{nv + k}" for k in (0, 2, 1, 0, 3, 2)]      # clockwise from the front
    lines[last_vt + 1:last_vt + 1] = ["VT\t" + "\t".join(map(fmt, (*c, *normal, *t))) for c, t in zip(corners, uv)]
    lines[row] = "\t".join(["POINT_COUNTS", str(nv + 4), p[2], p[3], str(ni + 6)])
    return ni


def face(centre, half, up):
    x = np.array([1.0, 0, 0])                                                              # +x: the crew's left
    return [centre + half * (a * x + b * up) for a, b in ((1, -1), (-1, -1), (-1, 1), (1, 1))]


def rto_click_face(text: str) -> str:
    """Put a click face over the whole RTO ARM key, under the key's own command and travel."""
    if MARK + "RTO" in text: return text
    lines = text.split("\n")
    at = next(i for i, l in enumerate(lines) if l.startswith("ATTR_manip_command") and "center_right/rto_toggle" in l)
    tris = next(i for i in range(at, at + 12) if lines[i].split()[:1] == ["TRIS"])
    start = append_quad(lines, face(RTO_CENTRE, RTO_HALF, UP), NORMAL)
    tris += 4 + 6
    assert lines[tris].split()[:1] == ["TRIS"]
    lines[tris + 1:tris + 1] = [MARK + "RTO click face", f"TRIS\t{start}\t6"]
    return "\n".join(lines)


def accus_click_face(text: str) -> str:
    """Add the missing click spot of ACCUS REINFLATE after RTO ARM's (still inside the draw-disabled block)."""
    if MARK + "ACCUS" in text: return text
    lines = text.split("\n")
    start = append_quad(lines, face(ACCU_CENTRE, ACCU_HALF, ACCU_UP), ACCU_NORMAL)
    at = next(i for i, l in enumerate(lines) if l.startswith("ATTR_manip_command") and "center_right/rto_toggle" in l)
    end = next(i for i in range(at, len(lines)) if lines[i] == "ATTR_manip_none")
    lines[end + 1:end + 1] = [MARK + "ACCUS REINFLATE click face",
                              "ATTR_manip_command\tbutton\ta380x/xp12/center_right/accus_reinflate\t"
                              "ACCUS REINFLATE - hold: pump up the park brake accumulator",
                              f"TRIS\t{start}\t6", "ATTR_manip_none"]
    return "\n".join(lines)


KNOB_LABELS = {"pedestal_panel_lt": "INTEG LT - panel legends", "pedestal_glareshield_lt": "MAIN PNL FLOOD LT",
               "pedestal_flood_lt": "PEDESTAL FLOOD LT", "pedestal_ambient_lt": "AMBIENT LT"}


def light_knob_labels(text: str) -> str:
    """Tooltips as tools/cockpit_feedback_contract.py now has them (they were 'Panel lighting' and so on)."""
    for key, label in KNOB_LABELS.items():
        p = f"a380x/xp12/cockpit/{key}"
        head = f"ATTR_manip_command_knob\trotate_small\t{p}_up\t{p}_down\t"
        if text.count(head) != 1: raise ValueError(f"{key}: {text.count(head)} click targets")
        at = text.index(head) + len(head)
        text = text[:at] + label + text[text.index("\n", at):]
    return text


def light_rmp_pointers(text: str) -> str:
    """Give the RMP knob object a lit texture (black but for the pointers) and each cap its channel's lamp."""
    if "TEXTURE_LIT" in text: return text
    lines = text.split("\n")
    at = next(i for i, l in enumerate(lines) if l.startswith("TEXTURE ") or l.startswith("TEXTURE\t"))
    lines.insert(at + 1, f"TEXTURE_LIT {KNOB_LIT}")
    out, caps, i = [], 0, 0
    while i < len(lines):
        m = re.match(r"(\s*)# A380X FEEDBACK V1 rmp(\d)_(\w+)_knob KNOB_RMP_\d_\w+_SEQ1$", lines[i])
        if not m:
            out.append(lines[i]); i += 1
            continue
        tab, n, ch = m.groups()
        depth, j = 0, i + 1
        while True:                                                                        # the cap's own ANIM block
            k = lines[j].split()[:1]
            depth += (k == ["ANIM_begin"]) - (k == ["ANIM_end"])
            j += 1
            if depth == 0: break
        out += [lines[i], f"{tab}ATTR_light_level\t0\t1\ta380x/xp12/rmp/{n}/lamp/{ch}_rx", *lines[i + 1:j],
                f"{tab}ATTR_light_level_reset"]
        caps += 1
        i = j
    if caps != 36: raise ValueError(f"expected 36 RMP knob caps, found {caps}")
    return "\n".join(out)


def on_glareshield(c) -> bool:
    return 2.88 < c[1] < 3.15 and c[2] < 32.86 and abs(c[0]) < 0.78                         # the overhead is above y 3.3


def split_integral(text: str, all_panel: bool = False) -> str:
    """The legends off the glareshield take PANEL_REF; those on it keep GLARE_REF."""
    if PANEL_REF in text: return text
    if all_panel: return text.replace(OLD_REF, PANEL_REF)
    lines = text.split("\n")
    vt, idx = arrays(lines)
    out, ref, shown, i, n = [], None, None, 0, {True: 0, False: 0}
    while i < len(lines):
        w = lines[i].split()
        if w[:1] == ["ATTR_light_level"]:
            ref = shown = w[3]
            if ref != OLD_REF: out.append(lines[i])                                        # else set with the next draw
            i += 1
            continue
        if w[:1] not in (["ANIM_begin"], ["TRIS"]) or ref != OLD_REF:
            out.append(lines[i]); i += 1
            continue
        j, depth = i, 0
        while True:
            k = lines[j].split()[:1]
            depth += (k == ["ANIM_begin"]) - (k == ["ANIM_end"])
            j += 1
            if depth == 0: break
        block = lines[i:j]
        where = [on_glareshield(c) for l in block if l.split()[:1] == ["TRIS"]
                 for s, c_ in [map(int, l.split()[1:3])] for c in vt[idx[s:s + c_]][:, :3].reshape(-1, 3, 3).mean(1)]
        own = any(l.split()[:1] == ["ATTR_light_level"] for l in block)                    # surveillance lamps
        if where and not own:
            if len(set(where)) != 1: raise ValueError(f"line {i + 1}: a draw spans the glareshield and another panel")
            want = GLARE_REF if where[0] else PANEL_REF
            n[where[0]] += 1
            if want != shown:
                out.append(f"ATTR_light_level 0 1 {want}"); shown = want
        out += block
        if own: raise ValueError(f"line {i + 1}: a light level inside an animation")
        i = j
    if not n[True] or not n[False]: raise ValueError(f"unexpected legend split {n}")
    return "\n".join(out)


STEPS = {DECAL: lambda t: split_integral(drop_baked_zoom(t)), MIP03: lambda t: split_integral(t, all_panel=True),
         CONTROLS: lambda t: light_knob_labels(accus_click_face(rto_click_face(t))), RMP_KNOBS: light_rmp_pointers}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--aircraft", type=Path, required=True)
    ap.add_argument("--out", type=Path, help="write the changed objects here instead of into the aircraft")
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    for rel, step in STEPS.items():
        text = (a.aircraft / rel).read_text(encoding="latin-1")
        new = step(text)
        assert step(new) == new, rel
        print(f"{Path(rel).name}: {'unchanged' if new == text else 'changed'}")
        if not a.check and new != text:
            dst = (a.out or a.aircraft) / rel
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.write_text(new, encoding="latin-1")


if __name__ == "__main__":
    main()
