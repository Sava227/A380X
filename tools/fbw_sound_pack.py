#!/usr/bin/env python3
"""FlyByWire A380X sound pack for the plugin sound player (native/avionics/a380x_fbw_sound.h / .inc):
engines (Trent 972), APU, aircraft systems (electrical, packs, hydraulic pumps, flaps / slats, gear, doors,
windows, wipers, cabin calls), environment (cabin and cockpit wind, touchdown, ground roll) and cockpit clicks.

Inputs (made in October by tools/sound_fbw_stage.py and tools/sound_port_map.py):
  fmod/a380x-sound-port-map.json   every FBW event's layers, loop points, RTPC curves, emitters, X-Plane
                                   triggers, datarefs and cockpit-control bindings
  build/fbw-sounds-stage/wav/      the decoded FBW media (PCM16 WAV)

Output (<out>, installed as plugins/A380XAvionics/sounds/fbw):
  events.txt       the runtime description the plugin parses (format below)
  clips/*.wav      PCM16 clips; loops are cut to their Wwise loop region, positioned (3D) clips are mono
  provenance.json  sources, hashes, the rights notice

    python3 tools/fbw_sound_pack.py --port-map fmod/a380x-sound-port-map.json \
        --wav build/fbw-sounds-stage/wav --out <dir> [--providers tools]

events.txt, one record per line, whitespace separated (names never contain spaces):
  A380X-FBW-SOUND 2
  SRC <name> dref <dataref> <index|-1> <scale>       value = dataref[index] * scale
  SRC <name> deriv <src> <tau_s>                       smoothed d/dt of another source (per second)
  SRC <name> max <src> <src>
  SRC <name> setting <id> <default>                    plugin setting (a380x/xp12/sound/<id>)
  SRC <name> lvar <L:var> <fallback src|-> <scale>     FlyByWire L:var from A380XWasm; the fallback while missing
  SRC <name> sum <scale> <src> ...                     (up to 6 sources)
  SRC <name> abs <src> <scale>
  SRC <name> latch <src> <gate>                        follows src; holds its value from the frame gate rises
  SRC <name> spool <N> <running> <throttle> <target idle> <X-Plane full> <target full> <default X-Plane idle>
                                                       X-Plane N2 on FlyByWire's N3 scale (learned X-Plane idle)
  CLIP <file> <channels> <rate> <loop 0|1>
  EVENT <name> <while|enter|control> <category>
  EMIT <x> <y> <z>                                     metres from the CG, aircraft axes (+x right, +y up, +z aft)
  COND <src> <ge|gt|le|lt|in|out> <a> [<b>]            all COND of an event are ANDed
  COND <src> det <n> <d1> ... <dn>                     enter: a detent is reached (within 0.01)
  COND <src> chg                                       enter: the value moved by 0.5 or more (every change)
  LAYER <clip> <vol_db> <pitch_cents> <ext 0|1> <inside 0|1> <outside 0|1> <att_max_m> <group>
  ATT <n> (<x> <y> <shape>)*n                          distance -> volume ("linear gain - 1"), last LAYER
  CURVE <src> <vol|pitch|lpf|hpf> <n> (<x> <y> <shape>)*n   last LAYER (lpf / hpf: Wwise filter values 0..100)
  CTRL <press|release> cmd <command> <x> <y> <z>
  CTRL <change> dref <dataref> <index> <x> <y> <z>
  END
Layer group 0 plays with the event; group 1 layers are alternatives (one picked at random per trigger).
Curve shapes: 0 Linear 1 Log3 2 Exp3 3 Log1 4 Exp1 5 Sine 6 SineRecip 7 SCurve 8 InvSCurve 9 Constant.

The FBW audio is local development material: FlyByWire's licence names code (GPLv3) and 3D assets
(CC BY-NC 4.0) but not audio, so its redistribution rights are unconfirmed (fmod/README.md). Do not
publish the pack until FlyByWire confirms them.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import os
import struct
import sys
import wave
from array import array
from pathlib import Path

SHAPES = {"Linear": 0, "Log3": 1, "Exp3": 2, "Log1": 3, "Exp1": 4, "Sine": 5, "SineRecip": 6, "SCurve": 7,
          "InvSCurve": 8, "Constant": 9}
DEFAULT_CG = (0.0, 0.8534, 30.2081)      # port map "coordinates": xyz_cg_m = xyz_ref_m - default CG
CATEGORIES = ("engines", "apu", "cockpit_controls", "systems", "environment")
# Clicks the plugin already makes itself (thrust levers, speed brake lever) or with no X-Plane state; sounds
# another part of the aircraft already plays (the seat-belt chime: a380x_aurals; the cabin crew's landing
# announcement: the flyPad announcements); the A320 CALLS AFT pushbutton the A380 overhead lacks (its CALLS
# pushbuttons drive cockpit_cabin_call_fwd).
SKIP_EVENTS = {"detent", "IdleDetent", "revlever", "Spoiler0", "Spoiler50", "Spoiler100", "SpoilerARM",
               "SpoilerDISARM", "seatmotorback", "seatmotordown", "seatmotorfwd", "seatmotorstop", "seatmotorup",
               "tablein", "tableout", "light_switch_seatbelt", "cabin_crew_seats_landing", "cockpit_cabin_call_aft"}
# Port-map events marked needs_port_state whose state this pack now has (a FlyByWire L:var or an A380X dataref).
PORTED_NEEDS = {"cabingroll380", "epump1", "epump2", "epump3", "epump4", "windowopen380", "cockpit_cabin_call_fwd"}
# FlyByWire's FADEC (EngineControl_A380X.cpp) passes the sim's N1 through and uses the sim's N2 as N3 (+0.7);
# its idle N3 is Table1502_A380X::iCN3 = 63 at sea level, its take-off CN3 97.8. X-Plane's own idle N2 is learned
# by the player and mapped to that scale, so the Wwise N2 curves (0..70, start-up to idle) line up.
FBW_IDLE_N3, FBW_FULL_N3, XP_FULL_N2 = 63.7, 98.0, 100.0
# The ELEC panel already plays FBW's pushbutton clicks for its own buttons (a380x_elec_panel.inc).
SKIP_CONTROL_PREFIXES = ("a380x/xp12/elec/",)

SOURCES: dict[str, tuple] = {}


def src(name: str, *spec) -> str:
    SOURCES.setdefault(name, spec)
    return name


def engine_sources(e: int) -> None:
    src(f"N1_{e}", "dref", "sim/flightmodel2/engines/N1_percent", e, 1.0)
    src(f"N2X_{e}", "dref", "sim/flightmodel2/engines/N2_percent", e, 1.0)
    src(f"RUN_{e}", "dref", "sim/flightmodel/engine/ENGN_running", e, 1.0)
    src(f"THR_{e}", "dref", "sim/flightmodel/engine/ENGN_thro_use", e, 1.0)
    src(f"N2_{e}", "spool", f"N2X_{e}", f"RUN_{e}", f"THR_{e}", FBW_IDLE_N3, XP_FULL_N2, FBW_FULL_N3, FBW_IDLE_N3)
    src(f"N1D_{e}", "deriv", f"N1_{e}", 0.5)
    src(f"N2D_{e}", "deriv", f"N2_{e}", 0.5)
    src(f"N12_{e}", "max", f"N1_{e}", f"N2_{e}")
    src(f"FF_{e}", "dref", "sim/cockpit2/engine/indicators/fuel_flow_kg_sec", e, 3600.0)
    src(f"REV_{e}", "dref", "sim/flightmodel2/engines/thrust_reverser_deploy_ratio", e, 100.0)


def common_sources() -> None:
    src("TAS", "dref", "sim/flightmodel/position/true_airspeed", -1, 1.9438445)
    src("IAS", "dref", "sim/flightmodel/position/indicated_airspeed", -1, 1.0)
    src("AGL", "dref", "sim/flightmodel/position/y_agl", -1, 3.2808399)
    src("APU_N", "dref", "sim/cockpit2/electrical/APU_N1_percent", -1, 1.0)
    src("APU_ND", "deriv", "APU_N", 0.5)
    src("APU_FLAP", "dref", "a380x/xp12/apu/flap_open_ratio", -1, 100.0)
    src("APU_MASTER", "dref", "a380x/xp12/apu/master_on", -1, 1.0)
    src("APU_CONT", "dref", "a380x/xp12/elec/contactor/10KA_5KA", -1, 1.0)
    src("STICK_LOCK", "dref", "a380x/xp12/glareshield/priority", -1, 1.0)
    src("FLAP_HANDLE", "dref", "sim/cockpit2/controls/flap_handle_request_ratio", -1, 1.0)
    src("GEAR_HANDLE", "dref", "a380x/xp12/center_right/gear_lever", -1, 1.0)
    src("SND_INT_ENGINE", "setting", "interior_engine_volume", 0.0)
    src("SND_EXT_MASTER", "setting", "exterior_volume", 0.0)


def system_sources() -> None:
    """Sources of the systems / environment events: FlyByWire's own trigger L:vars (sound.xml) read from
    A380XWasm, each with the A380X / X-Plane dataref that stands in while the WASM host is absent."""
    src("SND_INT_WIND", "setting", "interior_wind_volume", 0.0)
    src("GS", "dref", "sim/flightmodel/position/groundspeed", -1, 1.9438445)          # kt (GROUND VELOCITY)
    src("RHO", "dref", "sim/weather/rho", -1, 1.0)                                     # kg/m3 (AMBIENT DENSITY)
    src("ON_GROUND", "dref", "sim/flightmodel/failures/onground_any", -1, 1.0)
    # touchdown: the vertical speed (ft/min) held from the frame the wheels touch, so the sink rate picks hard or
    # medium once (FlyByWire: SIM ON GROUND rises, by the radio vertical speed)
    src("VS_FPM", "dref", "sim/flightmodel/position/local_vy", -1, 196.850394)
    src("TD_FPM", "latch", "VS_FPM", "ON_GROUND")
    for g in range(5):
        src(f"GEAR{g}", "dref", "sim/flightmodel2/gear/deploy_ratio", g, 1.0)
    src("GEAR_TOTAL", "sum", 0.2, "GEAR0", "GEAR1", "GEAR2", "GEAR3", "GEAR4")     # GEAR TOTAL PCT EXTENDED, 0..1
    src("GEAR_TOTAL_D", "deriv", "GEAR_TOTAL", 0.2)
    # GEAR ANIMATION POSITION:0 (0..100: 50 extended, above 50 compressed): nose deploy x 50, +50 on the ground
    src("GEAR0_DEP50", "dref", "sim/flightmodel2/gear/deploy_ratio", 0, 50.0)
    src("GEAR0_GND50", "dref", "sim/flightmodel2/gear/on_ground", 0, 50.0)
    src("GEAR0_ANIM", "sum", 1.0, "GEAR0_DEP50", "GEAR0_GND50")
    src("WOW", "lvar", "A32NX_GROUND_WEIGHT_ON_WHEELS_RATIO", "ON_GROUND", 1.0)
    src("SLAT_PCT", "dref", "sim/flightmodel2/controls/slat1_deploy_ratio", -1, 100.0)  # LEADING EDGE FLAPS LEFT PERCENT
    for name, ref in (("FLAP", "flap1_deploy_ratio"), ("SLAT", "slat1_deploy_ratio")):
        src(f"{name}R", "dref", f"sim/flightmodel2/controls/{ref}", -1, 1.0)
        src(f"{name}R_D", "deriv", f"{name}R", 0.1)
        src(f"{name}_MOVE_X", "abs", f"{name}R_D", 5000.0)                            # >= 0.5: |d/dt| > 1e-4 / s
    src("FLAPS_MOVING", "lvar", "A32NX_IS_FLAPS_MOVING", "FLAP_MOVE_X", 1.0)
    src("SLATS_MOVING", "lvar", "A32NX_IS_SLATS_MOVING", "SLAT_MOVE_X", 1.0)
    for n in range(1, 5):
        src(f"AC{n}_X", "dref", f"a380x/xp12/elec/bus/ac{n}_powered", -1, 1.0)
        src(f"AC{n}", "lvar", f"A32NX_ELEC_AC_{n}_BUS_IS_POWERED", f"AC{n}_X", 1.0)
    src("AC_ANY", "sum", 1.0, "AC1", "AC2", "AC3", "AC4")
    src("K6PB3_X", "dref", "a380x/xp12/elec/contactor/6PB3", -1, 1.0)
    src("K6PB3", "lvar", "A32NX_ELEC_CONTACTOR_6PB3_IS_CLOSED", "K6PB3_X", 1.0)
    for n in range(1, 5):
        src(f"KXG{n}_X", "dref", f"a380x/xp12/elec/contactor/990XG{n}", -1, 1.0)
        src(f"KXG{n}", "lvar", f"A32NX_ELEC_CONTACTOR_990XG{n}_IS_CLOSED", f"KXG{n}_X", 1.0)
    src("KXG_SUM", "sum", 1.0, "KXG1", "KXG2", "KXG3", "KXG4")
    # pack flow (kg/s): FlyByWire's pneumatic model only (no X-Plane equivalent: silent without the WASM host).
    # sound.xml binds packs 3 / 4 to A32NX_PNEU_PACK_2_FLOW_VALVE_FLOW_RATE, an A320 name the A380 systems never
    # write; the A380's pack 2 valve 1 is used.
    src("PACK1_FLOW", "lvar", "A32NX_PNEU_PACK_1_FLOW_VALVE_1_FLOW_RATE", "-", 1.0)
    src("PACK2_FLOW", "lvar", "A32NX_PNEU_PACK_2_FLOW_VALVE_1_FLOW_RATE", "-", 1.0)
    for pump in ("YA", "YB", "GA", "GB"):
        src(f"EPUMP_{pump}", "lvar", f"A32NX_HYD_{pump}_EPUMP_RPM", "-", 1.0)
    src("DOOR_LOCKED", "dref", "a380x/xp12/cockpit_door/locked", -1, 1.0)
    src("WIN_CPT", "dref", "a380x/xp12/cockpit/captain_sliding_window", -1, 1.0)
    src("WIN_FO", "dref", "a380x/xp12/cockpit/first_officer_sliding_window", -1, 1.0)
    src("WIPER_CPT", "dref", "a380x/xp12/wipers/captain_selector", -1, 1.0)          # 0 OFF, 1 SLOW, 2 FAST
    src("WIPER_FO", "dref", "a380x/xp12/wipers/first_officer_selector", -1, 1.0)
    src("CALL_MECH", "dref", "a380x/xp12/cockpit/calls_mech_pressed", -1, 1.0)
    src("CALL_EMER", "dref", "a380x/xp12/ovhd/pb/calls_emer", -1, 1.0)
    for name in ("all", "main_deck", "upper_deck", "purs", "rest_main", "rest_fwd"):
        src(f"CALL_{name.upper()}", "dref", f"a380x/xp12/cockpit/calls_{name}_pressed", -1, 1.0)
    src("CALL_ANY", "sum", 1.0, "CALL_ALL", "CALL_MAIN_DECK", "CALL_UPPER_DECK", "CALL_PURS", "CALL_REST_MAIN",
        "CALL_REST_FWD")


def rtpc_source(rtpc: str, e: int | None) -> str | None:
    """Port map RTPC -> pack source (None: not portable through XPLMSound)."""
    per_engine = {"SIMVAR_TURB_ENG_N1": "N1", "SIMVAR_TURB_ENG_N2": "N2", "SIMVAR_TURB_ENG_N1_DERIVED": "N1D",
                  "SIMVAR_TURB_ENG_REVERSE_NOZZLE_PERCENT": "REV"}
    if rtpc in per_engine:
        return None if e is None else f"{per_engine[rtpc]}_{e}"
    return {"SIMVAR_AIRSPEED_TRUE": "TAS", "SIMVAR_AIRSPEED_INDICATED": "IAS", "SIMVAR_PLANE_ALT_ABOVE_GROUND": "AGL",
            "SIMVAR_APU_PCT_RPM": "APU_N", "SIMVAR_APU_PCT_RPM_DERIVED": "APU_ND",
            "SIMVAR_GROUND_VELOCITY": "GS", "SIMVAR_AMBIENT_DENSITY": "RHO",
            "SIMVAR_GEAR_ANIMATION_POSITION": "GEAR0_ANIM", "SIMVAR_GEAR_TOTAL_PCT_EXTENDED_DERIVED": "GEAR_TOTAL_D",
            "SIMVAR_LEADING_EDGE_FLAPS_LEFT_PERCENT": "SLAT_PCT",
            "LOCALVAR_A32NX_INTERIOR_ENG_VOLUME": "SND_INT_ENGINE",
            "LOCALVAR_A32NX_INTERIOR_WIND_VOLUME": "SND_INT_WIND",
            "LOCALVAR_A32NX_EXTERIOR_VOLUME": "SND_EXT_MASTER"}.get(rtpc)


def engine_of(name: str) -> int | None:
    for e in range(4):
        if name.startswith(f"Engine_{e + 1}_"):
            return e
    return 0 if name in ("ac1", "ac2") else None


def trigger(name: str) -> tuple[str, list[list]]:
    """Event kind and conditions, translated from the port map's X-Plane trigger expressions."""
    e = engine_of(name)
    if name.endswith(("_Front", "_FrontExt", "_Front_Ext", "_Rear")):
        return "while", [[f"N12_{e}", "gt", 0.05]]
    if name.endswith("_Start"):
        return "while", [[f"N2_{e}", "ge", 1.0]]
    if name.endswith("_FF"):
        return "while", [[f"N2_{e}", "ge", 1.0], [f"FF_{e}", "ge", 1.0]]
    table = {
        "ac1": ("enter", [["N2_0", "in", 51.0, 52.0]]),
        "ac2": ("enter", [["N2_0", "in", 52.0, 53.0]]),
        "apubass": ("while", [["APU_N", "ge", 2.0]]),
        "apubassout": ("while", [["APU_N", "ge", 2.0]]),
        "apubass2": ("while", [["APU_N", "ge", 1.0]]),
        "apurun": ("while", [["APU_N", "ge", 1.0]]),
        "apurun380ext": ("while", [["APU_N", "ge", 1.0]]),
        "apuwhine": ("while", [["APU_N", "ge", 1.0]]),
        "apuwhine2": ("while", [["APU_N", "ge", 1.0]]),
        "apuwhineext": ("while", [["APU_N", "ge", 1.0]]),
        "apuwhineext2": ("while", [["APU_N", "ge", 1.0]]),
        "apuflapopen": ("while", [["APU_MASTER", "ge", 0.5], ["APU_FLAP", "lt", 99.0]]),
        "apuflapopenext": ("while", [["APU_FLAP", "in", 1.0, 99.0]]),
        "apuflapopenfull": ("enter", [["APU_FLAP", "ge", 99.5]]),
        "apuflapopenfullext": ("enter", [["APU_FLAP", "ge", 99.5]]),
        # FBW posts these whenever APU N is in 75..95(97) %, start-up included; here only while it falls.
        "apushut": ("enter", [["APU_N", "in", 75.0, 95.0], ["APU_ND", "lt", -0.2]]),
        "apushutdownext": ("enter", [["APU_N", "in", 75.0, 97.0], ["APU_ND", "lt", -0.2]]),
        "apustartinit": ("enter", [["APU_N", "ge", 1.0]]),
        "apustartinitext_01": ("while", [["APU_N", "in", 1.0, 55.0]]),
        "startcontactors": ("enter", [["APU_CONT", "ge", 0.5]]),
        "startcontactorsdc": ("enter", [["APU_CONT", "lt", 0.5]]),
        "APLock": ("enter", [["STICK_LOCK", "ge", 0.5]]),
        "APUnlock": ("enter", [["STICK_LOCK", "lt", 0.5]]),
        "flapnotch": ("enter", [["FLAP_HANDLE", "det", 0.0, 0.25, 0.5, 0.75, 1.0]]),
        "gearleverclick": ("enter", [["GEAR_HANDLE", "out", 0.0, 0.4]]),
    }
    table.update(SYSTEM_TRIGGERS)
    return table.get(name, ("control", []))


# Systems / environment: FlyByWire's sound.xml triggers (port map xplane_trigger / fbw_xml.triggers) in the pack's
# sources. A sound.xml range entered on a non-continuous event is an enter (one-shot), a continuous one a while.
SYSTEM_TRIGGERS: dict[str, tuple] = {
    # wind: AIRSPEED INDICATED >= 1 / GEAR TOTAL PCT EXTENDED >= 0.01
    "380cabinwind": ("while", [["IAS", "ge", 1.0]]),
    "cockpitwind380": ("while", [["IAS", "ge", 1.0]]),
    "380Geardownwind": ("while", [["GEAR_TOTAL", "ge", 0.01]]),
    # touchdown: SIM ON GROUND rises, by the sink rate (FlyByWire: <= -351 hard, -350 .. -151 medium)
    "a380cabtouchhard": ("enter", [["ON_GROUND", "ge", 0.5], ["TD_FPM", "le", -351.0]]),
    "medtouch380": ("enter", [["ON_GROUND", "ge", 0.5], ["TD_FPM", "in", -350.0, -151.0]]),
    # ground roll: A32NX_GROUND_WEIGHT_ON_WHEELS_RATIO >= 0.001 with the gear down; nose gear compressed
    "cabingroll380": ("while", [["WOW", "ge", 0.001], ["GEAR_TOTAL", "ge", 0.99]]),
    "Centerthump380": ("while", [["GEAR0_ANIM", "ge", 51.0], ["GEAR_TOTAL", "ge", 0.99]]),
    "noseroll380": ("while", [["GEAR0_ANIM", "ge", 51.0], ["GEAR_TOTAL", "ge", 0.99]]),
    "NWheelSpinAboveGround380": ("enter", [["GEAR0_ANIM", "le", 60.0]]),
    # packs: A32NX_PNEU_PACK_n_FLOW_VALVE_1_FLOW_RATE >= 0.005 (cockpit 0.001); shut: the flow stops
    "a380pack1ext": ("while", [["PACK1_FLOW", "ge", 0.005]]),
    "a380pack2ext": ("while", [["PACK1_FLOW", "ge", 0.005]]),
    "a380pack3ext": ("while", [["PACK2_FLOW", "ge", 0.005]]),
    "a380pack4ext": ("while", [["PACK2_FLOW", "ge", 0.005]]),
    "cabinpacks380": ("while", [["PACK1_FLOW", "ge", 0.005]]),
    "cockpitpacks380": ("while", [["PACK1_FLOW", "ge", 0.001]]),
    "pack1extshut": ("enter", [["PACK1_FLOW", "lt", 0.005]]),
    "pack2extshut": ("enter", [["PACK2_FLOW", "lt", 0.005]]),
    # electrical: A32NX_ELEC_AC_n_BUS_IS_POWERED, the battery / external power contactors
    "frontcabfan": ("while", [["AC1", "ge", 0.5]]),
    "AEVC380": ("while", [["AC1", "ge", 0.5]]),
    "TR380": ("while", [["AC1", "ge", 0.5]]),
    "bat1": ("while", [["K6PB3", "ge", 0.5]]),
    "contactor": ("enter", [["KXG_SUM", "chg"]]),
    "acbus1": ("enter", [["AC1", "ge", 0.5]]),
    "acbus1_01": ("enter", [["AC1", "ge", 0.5]]),
    "acbus2": ("enter", [["AC2", "ge", 0.5]]),
    "acbus3": ("enter", [["AC3", "ge", 0.5]]),
    "acbus3_01": ("enter", [["AC3", "ge", 0.5]]),
    "acbus4": ("enter", [["AC4", "ge", 0.5]]),
    # hydraulics: A32NX_HYD_<pump>_EPUMP_RPM >= 3500
    "epump1": ("while", [["EPUMP_YA", "ge", 3500.0]]),
    "epump2": ("while", [["EPUMP_YB", "ge", 3500.0]]),
    "epump3": ("while", [["EPUMP_GA", "ge", 3500.0]]),
    "epump4": ("while", [["EPUMP_GB", "ge", 3500.0]]),
    # high lift: A32NX_IS_FLAPS_MOVING / A32NX_IS_SLATS_MOVING
    "flaps380": ("while", [["FLAPS_MOVING", "ge", 0.5]]),
    "flaps380stop": ("enter", [["FLAPS_MOVING", "lt", 0.5]]),
    "slats380": ("while", [["SLATS_MOVING", "ge", 0.5]]),
    "slats380stop": ("enter", [["SLATS_MOVING", "lt", 0.5]]),
    # gear: GEAR TOTAL PCT EXTENDED; the retraction loop plays while in transit (its volume follows the rate)
    "380gmain": ("enter", [["GEAR_TOTAL", "le", 0.95]]),
    "380gup": ("while", [["GEAR_TOTAL", "in", 0.1, 0.9]]),
    "nosedownlock380": ("enter", [["GEAR_TOTAL", "ge", 0.999]]),
    "noselock380": ("enter", [["GEAR_TOTAL", "le", 0.001]]),
    # wipers (CIRCUIT POWER SETTING 75 slow / 100 fast; CIRCUIT ON 0: park), powered by any AC bus
    "wiper_slowL": ("while", [["WIPER_CPT", "in", 0.5, 1.5], ["AC_ANY", "ge", 0.5]]),
    "wiper_slowR": ("while", [["WIPER_FO", "in", 0.5, 1.5], ["AC_ANY", "ge", 0.5]]),
    "wiper_fastL": ("while", [["WIPER_CPT", "ge", 1.5], ["AC_ANY", "ge", 0.5]]),
    "wiper_fastR": ("while", [["WIPER_FO", "ge", 1.5], ["AC_ANY", "ge", 0.5]]),
    "wiper_parkL": ("enter", [["WIPER_CPT", "lt", 0.5]]),
    "wiper_parkR": ("enter", [["WIPER_FO", "lt", 0.5]]),
    # cockpit door (A32NX_COCKPIT_DOOR_LOCKED), cabin calls (PUSH_OVHD_CALLS_*, A32NX_CALLS_EMER_ON)
    "cockpitdoorclosed": ("enter", [["DOOR_LOCKED", "ge", 0.5]]),
    "cockpitdooropen": ("enter", [["DOOR_LOCKED", "lt", 0.5]]),
    "mechhorn": ("while", [["CALL_MECH", "ge", 0.5]]),
    "emercabincall": ("enter", [["CALL_EMER", "ge", 0.5], ["AC1", "ge", 0.5]]),
    "cockpit_cabin_call_fwd": ("enter", [["CALL_ANY", "ge", 0.5], ["AC1", "ge", 0.5]]),
}
# Events played once per instance (the captain's and the first officer's sliding window: CPT_ / FO_SLIDING_WINDOW).
INSTANCES: dict[str, list] = {
    "windowopen380": [("cpt", "enter", [["WIN_CPT", "ge", 0.01]], 1.0), ("fo", "enter", [["WIN_FO", "ge", 0.01]], -1.0)],
    "windowclose380": [("cpt", "enter", [["WIN_CPT", "le", 0.99]], 1.0), ("fo", "enter", [["WIN_FO", "le", 0.99]], -1.0)],
}


def load_known(providers: Path | None, datarefs_txt: Path | None) -> tuple[set, set]:
    datarefs, commands = set(), set()
    if providers:
        sys.path.insert(0, str(providers))
        import avionics_provider as ap  # noqa: E402
        datarefs |= set(ap.AVIONICS_DATAREFS)
        commands |= set(ap.AVIONICS_COMMANDS)
    if datarefs_txt and datarefs_txt.exists():
        for line in datarefs_txt.read_text(errors="ignore").splitlines()[1:]:
            name = line.split("\t", 1)[0].strip()
            if name.startswith("sim/"):
                datarefs.add(name)
        commands_txt = datarefs_txt.with_name("Commands.txt")   # X-Plane's command list sits next to it
        if commands_txt.exists():
            for line in commands_txt.read_text(errors="ignore").splitlines():
                name = line.split(None, 1)[0].strip() if line.strip() else ""
                if name.startswith("sim/"):
                    commands.add(name)
    return datarefs, commands


class Clips:
    def __init__(self, wav_dir: Path, out: Path) -> None:
        self.wav_dir, self.out, self.index, self.list, self.sources = wav_dir, out, {}, [], {}
        (out / "clips").mkdir(parents=True, exist_ok=True)

    def get(self, layer: dict, mono: bool) -> int:
        media = layer["media_id"]
        loop = bool(layer["loop"])   # Wwise Loop 0 = infinite; without loop_frames the whole file loops
        key = (media, loop, mono)
        if key in self.index:
            return self.index[key]
        src_path = self.wav_dir / f"{media}.wav"
        with wave.open(str(src_path), "rb") as w:
            channels, width, rate, frames = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
            if width != 2:
                raise SystemExit(f"{src_path}: not PCM16")
            pcm = array("h", w.readframes(frames))
        if sys.byteorder != "little":
            pcm.byteswap()
        if loop and layer.get("loop_frames"):
            a, b = layer["loop_frames"]
            a, b = max(0, int(a)), min(frames, int(b) + 1)
            pcm = pcm[a * channels:b * channels]
        if mono and channels == 2:
            pcm = array("h", ((pcm[i] + pcm[i + 1]) // 2 for i in range(0, len(pcm), 2)))
            channels = 1
        name = f"{media}{'L' if loop else ''}{'m' if mono else ''}.wav"
        with wave.open(str(self.out / "clips" / name), "wb") as w:
            w.setnchannels(channels); w.setsampwidth(2); w.setframerate(rate)
            data = pcm
            if sys.byteorder != "little":
                data = array("h", pcm); data.byteswap()
            w.writeframes(data.tobytes())
        self.sources[str(media)] = hashlib.sha256(src_path.read_bytes()).hexdigest()
        self.index[key] = len(self.list)
        self.list.append((f"clips/{name}", channels, rate, int(loop)))
        return self.index[key]


def fmt(v: float) -> str:
    return f"{v:.6g}"


def curve_line(points: list) -> str:
    parts = [str(len(points))]
    for x, y, shape in points:
        parts += [fmt(float(x)), fmt(float(y)), str(SHAPES.get(shape, 0))]
    return " ".join(parts)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--port-map", required=True, type=Path)
    ap.add_argument("--wav", required=True, type=Path)
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--providers", type=Path, help="tools folder with avionics_provider.py (checks names)")
    ap.add_argument("--datarefs", type=Path, help="X-Plane DataRefs.txt (checks sim/ names)")
    args = ap.parse_args()
    port = json.loads(args.port_map.read_text())
    known_drefs, known_cmds = load_known(args.providers, args.datarefs)
    args.out.mkdir(parents=True, exist_ok=True)
    clips = Clips(args.wav, args.out)
    common_sources()
    for e in range(4):
        engine_sources(e)
    system_sources()
    lines, report = [], {"events": 0, "layers": 0, "controls": 0, "skipped_events": [], "dropped_controls": [],
                         "curves_not_ported": 0, "filter_curves": 0, "by_category": {}}
    for ev in port["events"]:
        name, category = ev["event"], ev["category"]
        if category not in CATEGORIES:
            continue
        if (ev.get("status") != "ready" and name not in PORTED_NEEDS) or name in SKIP_EVENTS:
            report["skipped_events"].append(name)
            continue
        kind, conds = trigger(name)
        if name in INSTANCES:
            kind, conds = INSTANCES[name][0][1], INSTANCES[name][0][2]
        if kind == "control" and category in ("systems", "environment"):
            report["skipped_events"].append(name)   # no trigger written for it
            continue
        ctrls = []
        if kind == "control":
            for c in ev["controls"]:
                edge = "press" if c["edge"].startswith("on") else "release"
                ref = [v - d for v, d in zip(c["xyz_ref_m"], DEFAULT_CG)]
                if c["command"]:
                    if c["command"].startswith(SKIP_CONTROL_PREFIXES) or (known_cmds and c["command"] not in known_cmds):
                        report["dropped_controls"].append(c["command"]); continue
                    ctrls.append(f"CTRL {edge} cmd {c['command']} {fmt(ref[0])} {fmt(ref[1])} {fmt(ref[2])}")
                elif c["dataref"]:
                    base, _, idx = c["dataref"].partition("[")
                    if known_drefs and base not in known_drefs:
                        report["dropped_controls"].append(c["dataref"]); continue
                    if edge == "release":
                        continue   # a dataref change is one click (the press edge carries it)
                    ctrls.append(f"CTRL change dref {base} {int(idx.rstrip(']')) if idx else -1} "
                                 f"{fmt(ref[0])} {fmt(ref[1])} {fmt(ref[2])}")
            if not ctrls:
                report["skipped_events"].append(name)
                continue
        e = engine_of(name)
        if e is None:   # e.g. the APU: FBW binds "TURB ENG N1:2" (engine 2 masks it)
            for binding in (ev.get("fbw_xml") or {}).get("rtpc_bindings", []):
                m = re.match(r"TURB ENG N[12]:([1-4]) ", binding)
                if m:
                    e = int(m.group(1)) - 1
                    break
        body = []
        for layer in ev["layers"]:
            ext = layer["bus"] != "xplm_AudioInterior"
            group = 1 if any(p.get("type") == "RanSeqCntr" for p in layer["container_path"]) else 0
            clip = clips.get(layer, mono=ext)
            props = layer["static_props"]
            body.append(f"LAYER {clip} {fmt(float(props.get('Volume', 0.0)))} {fmt(float(props.get('Pitch', 0.0)))} "
                        f"{int(ext)} {int(layer['audible_inside'])} {int(layer['audible_outside'])} "
                        f"{fmt(float(layer.get('attenuation_max_m') or 0.0))} {group}")
            if layer.get("attenuation_volume_dry"):
                body.append("ATT " + curve_line(layer["attenuation_volume_dry"]))
            for curve in layer["rtpc_curves"]:
                param = {"Volume": "vol", "Pitch": "pitch", "LPF": "lpf", "HPF": "hpf"}.get(curve["param"])
                source = rtpc_source(curve["rtpc"], e)
                if source and name.endswith("_Start") and curve["rtpc"] == "SIMVAR_TURB_ENG_N1_DERIVED":
                    source = f"N2D_{e}"   # FBW binds d/dt N2 to this RTPC for Engine_n_Start
                if not param or not source or (param == "vol" and curve["scaling"] != "dB"):
                    report["curves_not_ported"] += 1
                    continue
                body.append(f"CURVE {source} {param} " + curve_line(curve["points"]))
                report["filter_curves"] += param in ("lpf", "hpf")
        emitter = ev.get("emitter") or {}
        instances = INSTANCES.get(name) or [("", kind, conds, 1.0)]
        for suffix, kind, conds, mirror in instances:
            lines.append(f"EVENT {name}{'_' + suffix if suffix else ''} {kind} {category}")
            if emitter.get("xyz_cg_m"):
                x, y, z = emitter["xyz_cg_m"]
                lines.append(f"EMIT {fmt(x * mirror)} {fmt(y)} {fmt(z)}")
            for c in conds:
                if c[1] == "det":
                    lines.append(f"COND {c[0]} det {len(c) - 2} " + " ".join(fmt(v) for v in c[2:]))
                else:
                    lines.append("COND " + " ".join([c[0], c[1]] + [fmt(v) for v in c[2:]]))
            lines += body
            lines += ctrls
            lines.append("END")
            report["events"] += 1
            report["layers"] += len(ev["layers"])
            report["controls"] += len(ctrls)
            report["by_category"][category] = report["by_category"].get(category, 0) + 1
    header = ["A380X-FBW-SOUND 2"]
    for name, spec in SOURCES.items():
        header.append("SRC " + " ".join([name] + [fmt(v) if isinstance(v, float) else str(v) for v in spec]))
    for path, channels, rate, loop in clips.list:
        header.append(f"CLIP {path} {channels} {rate} {loop}")
    (args.out / "events.txt").write_text("\n".join(header + lines) + "\n")
    provenance = {
        "origin": "FlyByWire A380X sound set (flybywiresim aircraft-large-files, FBW_A320_NEO_{1,2,3}.PC.PCK), decoded "
                  "with vgmstream by tools/sound_fbw_stage.py; events, curves and bindings from "
                  "fmod/a380x-sound-port-map.json; packed by tools/fbw_sound_pack.py.",
        "rights_notice": "FlyByWire's licence names code (GPLv3) and 3D assets (CC BY-NC 4.0) but not audio: redistribution "
                         "rights for these sounds are unconfirmed. Local development material: do not publish until "
                         "FlyByWire confirms the audio licence.",
        "processing": "Loops cut to their Wwise loop region (whole file when none); clips played positioned (exterior bus) mixed to mono; "
                      "no other change. Wwise LPF / HPF curves are played as FMOD filters by the plugin.",
        "summary": report | {"clips": len(clips.list)},
        "media_sha256": clips.sources,
    }
    (args.out / "provenance.json").write_text(json.dumps(provenance, indent=1) + "\n")
    size = sum(f.stat().st_size for f in (args.out / "clips").iterdir())
    print(f"events {report['events']} {report['by_category']}, layers {report['layers']}, controls {report['controls']}, "
          f"clips {len(clips.list)} ({size / 1e6:.1f} MB), filter curves {report['filter_curves']}, "
          f"curves not ported {report['curves_not_ported']}, skipped {len(report['skipped_events'])}, "
          f"dropped controls {len(report['dropped_controls'])}, sources {len(SOURCES)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
