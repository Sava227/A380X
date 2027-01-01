#!/usr/bin/env python3
"""Build and test the aircraft-local FBW-derived avionics plugin.

The build uses the official X-Plane SDK and produces a universal macOS plugin
plus a Windows x86-64 plugin.  It never launches or modifies X-Plane.
"""
from __future__ import annotations

import argparse
import base64
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys as _sys
import tempfile


HERE = Path(__file__).resolve().parent
_sys.path.insert(0, str(HERE.parents[1] / "tools"))
import aircraft_version   # the text of VERSION, for the plugins and the display helpers

PLUGIN = HERE / "a380x_avionics.c"
CORE = HERE / "a380x_avionics_core.c"
CORE_HEADER = HERE / "a380x_avionics_core.h"
ADIRS = HERE / "a380x_adirs.c"
ADIRS_TEST = HERE / "test_adirs.c"
ADIRS_ADAPTER_TEST = HERE / "test_adirs_adapter.c"
ADIRS_WINDOW_TEST = HERE / "test_adirs_window.c"
ELEC_TEST = HERE / "test_elec_panel.c"
ELEC_ADAPTER_TEST = HERE / "test_elec_panel_adapter.c"
# A380 electrical network (phase 2): XPLM-free core + flyPad preset tables, adapter a380x_elec_adapter.inc.
ELEC_NETWORK_SOURCES = [HERE / "a380x_elec.c", HERE / "a380x_elec_presets.c"]
# Native Flight Warning System (docs/FWS_ECL.md, docs/FWS_SIGNALS.md): XPLM-free C11 core; tables are
# generated from the pinned FBW EcamMessages by tools/build_fws_tables.py; adapter a380x_fws_adapter.inc.
FWS_SOURCES = [HERE / name for name in ("a380x_fws.c", "a380x_fws_signals.c", "a380x_fws_ecl.c", "a380x_fws_lines.c")]
FWS_TESTS = {"lines": (HERE / "test_fws_lines.c", ["a380x_fws_lines.c"]),
             "ecl": (HERE / "test_fws_ecl.c", ["a380x_fws_lines.c", "a380x_fws_ecl.c"]),
             "signals": (HERE / "test_fws_signals.c", ["a380x_fws_signals.c"]),
             "core": (HERE / "test_fws_core.c", ["a380x_fws.c", "a380x_fws_signals.c", "a380x_fws_ecl.c", "a380x_fws_lines.c"]),
             "failures": (HERE / "test_fws_failures.c", ["a380x_fws.c", "a380x_fws_signals.c", "a380x_fws_ecl.c", "a380x_fws_lines.c"])}
ELEC_NETWORK_TEST = HERE / "test_elec.c"
ELEC_NETWORK_ADAPTER_TEST = HERE / "test_elec_adapter.c"
# Overhead annunciator lamps (docs/OVERHEAD_LAMPS.md): XPLM-free logic a380x_ovhd_lamps.h, generated table
# a380x_ovhd_lamps_table.h (tools/ovhd_lamps_contract.py), X-Plane adapter a380x_ovhd_lamps.inc.
OVHD_TEST = HERE / "test_ovhd_lamps.c"
OVHD_ADAPTER_TEST = HERE / "test_ovhd_lamps_adapter.c"
# L/G GRVTY panel (docs/LG_GRVTY.md): XPLM-free core a380x_lg_grvty.h, X-Plane adapter a380x_lg_grvty.inc
# (tested together with the production center-right adapter against a mock XPLM).
LG_GRVTY_TEST = HERE / "test_lg_grvty.c"
RMP_TEST = HERE / "test_rmp.c"
LG_GRVTY_ADAPTER_TEST = HERE / "test_lg_grvty_adapter.c"
# Thrust / reverse levers, FADEC rating + FLEX, instinctive disconnect (docs/THRUST_LEVERS.md): XPLM-free
# cores a380x_detent_lever.h + a380x_thrust.h, adapters a380x_cockpit_lever.inc + a380x_thrust.inc (tested
# against a mock XPLM linked with the vendored FBW FADEC tables); the detent click is synthesized by
# tools/build_detent_click.py.
THRUST_TEST = HERE / "test_thrust.c"
THRUST_ADAPTER_TEST = HERE / "test_thrust_adapter.c"
DETENT_CLICK = HERE / "sounds/thrust_detent_click.wav"
# FLAPS lever + FBW SFCC + FPPU flap/slat drives (docs/FLAPS_LEVER.md): XPLM-free core a380x_flaps.h, adapter
# a380x_flaps.inc (tested against a mock XPLM; the stock flap commands it intercepts are checked below).
FLAPS_TEST = HERE / "test_flaps.c"
FLAPS_ADAPTER_TEST = HERE / "test_flaps_adapter.c"
# SPEED BRAKE lever + FBW PRIM speed brake / ground spoilers (docs/SPEED_BRAKE.md): XPLM-free core
# a380x_speedbrake.h, adapter a380x_speedbrake.inc (tested against a mock XPLM; the stock speed brake commands it
# intercepts are checked below). It reuses the thrust detent click.
SPEEDBRAKE_TEST = HERE / "test_speedbrake.c"
AUTOBRAKE_TEST = HERE / "test_autobrake.c"      # A380 BCU autobrake core a380x_autobrake.h (FBW A380AutobrakeController)
BTV_TEST = HERE / "test_xwb_btv.c"              # brake to vacate, ROW/ROP a380x_xwb_btv.h (Project XWB port)
XPKIT_SUPERVISOR = HERE / "a380x_xpkit_supervisor.h"           # display helper restart / watchdog policy
XPKIT_SUPERVISOR_TEST = HERE / "test_xpkit_supervisor.c"
XPKIT_PACE = HERE / "a380x_xpkit_pace.hpp"                       # Windows host: one PFD/ND picture per simulator frame
XPKIT_PACE_TEST = HERE / "test_xpkit_pace.cpp"
SPEEDBRAKE_ADAPTER_TEST = HERE / "test_speedbrake_adapter.c"
SPEEDBRAKE_SOURCES = [HERE / "a380x_speedbrake.h", HERE / "a380x_speedbrake.inc"]
FCTL_TEST = HERE / "test_fctl.c"
FCTL_ADAPTER_TEST = HERE / "test_fctl_adapter.c"
FCTL_SOURCES = [HERE / "a380x_fctl.h", HERE / "a380x_law.h", HERE / "a380x_fctl.inc", HERE / "a380x_flight_rec.inc",
                HERE.parent / "afs" / "a380x_motion.h"]   # law, X-Plane side, flight recorder, the clock shared with A380XAFS
DETENT_CLICK_GENERATOR = HERE.parent.parent / "tools/build_detent_click.py"
EFB = HERE / "a380x_efb.c"
EFB_HEADER = HERE / "a380x_efb.h"
FAILURES = HERE / "a380x_failures.c"             # every failure of the aircraft (docs/FAILURES.md), table a380x_failures_table.h
FAILURES_TEST = HERE / "test_failures.c"
# Tablets (docs/EFB_DEVELOPMENT.md): XPLM-free cores a380x_efb_core.c and a380x_efb_flypad.h, adapter a380x_efb_web.inc +
# a380x_efb_flypad.inc + a380x_efb_device.inc (tested against a mock XPLM with the cockpit-device API), xp-kit transport
# a380x_xpkit_efb.inc. The page is FlyByWire's A380X flyPad, xp-kit-flypad/ (built by build.mjs there); it runs here
# against the adapter in the same WebKit as in the aircraft (tools/efb_session.m, tools/efb_page_check.script).
EFB_CORE = HERE / "a380x_efb_core.c"
EFB_CORE_TEST = HERE / "test_efb_core.c"
EFB_FLYPAD_TEST = HERE / "test_efb_flypad.c"
EFB_ANNOUNCE_TEST = HERE / "test_efb_announce.c"   # flyPad ANNOUNCEMENTS core a380x_efb_announce.h
# The pilot's own charts (worker thread); macOS draws the PDF pages.
EFB_CHARTS = HERE / "a380x_efb_charts.c"
EFB_CHARTS_TEST = HERE / "test_efb_charts.c"
EFB_CHARTS_MAC = [str(EFB_CHARTS), "-framework", "CoreGraphics", "-framework", "ImageIO", "-framework", "CoreFoundation"]
# SimBrief (docs/SIMBRIEF.md): JSON reader + OFP model (XPLM-free), HTTPS fetch thread (libcurl / WinHTTP);
# the company F-PLN uplink is a380x_simbrief_uplink.inc (unity build), the flyPad side a380x_efb_web.inc.
SIMBRIEF_SOURCES = [HERE / name for name in ("a380x_json.c", "a380x_simbrief.c", "a380x_simbrief_net.c")]
SIMBRIEF_TEST = HERE / "test_simbrief.c"
SIMBRIEF_FIXTURE = HERE / "testdata/simbrief_ofp.json"
SIMBRIEF_UPLINK_TEST = HERE / "test_simbrief_uplink.c"   # on the X-Plane navigation data, like the closed-loop flight
PERF_SOURCES = [HERE / "a380x_wb.c", HERE / "a380x_toperf.c"]   # weight & balance, T.O speeds (a380x_perf_adapter.inc)
PERF_TEST = HERE / "test_toperf.c"
EFB_ADAPTER_TEST = HERE / "test_efb_adapter.c"
EFB_PAGE_SOURCES = [p for p in sorted((HERE / "xp-kit-flypad").rglob("*")) if p.is_file() and not p.name.startswith(".")]
EFB_SESSION = HERE.parent.parent / "tools/efb_session.m"
EFB_PAGE_CHECK = HERE.parent.parent / "tools/efb_page_check.script"
JSC = Path("/System/Library/Frameworks/JavaScriptCore.framework/Versions/Current/Helpers/jsc")
TEST = HERE / "test_avionics_core.c"
GUIDANCE = HERE / "a380x_guidance.c"
AURALS = HERE / "a380x_aurals.c"
XPKIT_SURFACE = HERE / "a380x_xpkit_surface.c"   # macOS zero-copy display frames (xp-kit protocol v9)
AURALS_TEST = HERE / "test_aurals.c"
FBW_SOUND_TEST = HERE / "test_fbw_sound.c"
FBW_SOUND_ADAPTER_TEST = HERE / "test_fbw_sound_adapter.c"
GUIDANCE_TEST = HERE / "test_guidance.c"
# Closed-loop managed flight (FMS + FMGC + guidance + FBW laws + point-mass aircraft) on the installed
# simulator's CIFP; the X-Plane root is derived from --datarefs, else the test reports SKIPPED.
FMGC_FLIGHT_TEST = HERE / "test_fmgc_flight.c"
# LAND/FLARE/ROLL OUT, RETARD, SRS GA, yaw lease (unity include of a380x_guidance.c) and its tests.
AUTOLAND_SOURCES = [HERE / "a380x_autoland.h", HERE / "a380x_autoland.inc", HERE / "a380x_autoland_adapter.inc"]
AUTOLAND_TEST = HERE / "test_autoland.c"
AUTOLAND_SIM_TEST = HERE / "test_autoland_sim.c"
PFD_TEST = HERE / "test_pfd_render.c"
EFB_TEST = HERE / "test_efb_render.c"
ADAPTER_TEST = HERE / "test_fcu_adapter.c"
FCU_MOTION_TEST = HERE / "test_fcu_motion.c"
FCU_LIGHT_TEST = HERE / "test_fcu_lighting.c"
CONTROL_LIFECYCLE_TEST = HERE / "test_control_lifecycle.c"
CLOCK_RENDER_TEST = HERE / "test_clock_render.c"
EFIS_TEST = HERE / "test_efis.c"
EFIS_ND_TEST = HERE / "test_efis_nd.c"
EFIS_AIRPORT_TEST = HERE / "test_efis_airport.c"
# TERRAIN on ND (docs/ND_TERRAIN.md): XPLM-free core a380x_terrain.h, adapter a380x_terrain_adapter.inc (mock XPLM
# probes + software GL: native image / TERR box / pointer readout), web layer xp-kit-nd/terrain-layer.js checked
# with JavaScriptCore on the adapter's own states, nd.html patch tools/patch_xp_kit_nd.py.
TERRAIN_TEST = HERE / "test_terrain.c"
TERRAIN_ADAPTER_TEST = HERE / "test_terrain_adapter.c"
TERRAIN_LAYER = HERE / "xp-kit-nd/terrain-layer.js"
TERRAIN_LAYER_CHECK = HERE.parent.parent / "tools/terrain_layer_check.js"
TERRAIN_PATCH = HERE.parent.parent / "tools/patch_xp_kit_nd.py"
TERRAIN_PATCH_TEST = HERE.parent.parent / "tools/test_patch_xp_kit_nd.py"
TERRAIN_SCENARIOS = ("arc", "rose", "peaks", "approach", "taws")
# TAWS look-ahead alerting (docs/ND_TERRAIN.md "Terrain alerts"): XPLM-free a380x_taws.h on synthetic terrain.
TAWS_TEST = HERE / "test_taws.c"
# The FBW PFD's blinking warnings (PULL UP / TERRAIN ...) need CSS animations on the native frame clock:
# xp-kit/animation-clock.js, inserted into the reused pfd.html by tools/patch_xp_kit_pfd.py.
PFD_ANIMATION_CLOCK = HERE / "xp-kit/animation-clock.js"
PFD_PATCH = HERE.parent.parent / "tools/patch_xp_kit_pfd.py"
PFD_PATCH_TEST = HERE.parent.parent / "tools/test_patch_xp_kit_pfd.py"
# FMGC pseudo waypoints on the web ND: layer xp-kit-nd/fmgc-pwp-layer.js (inserted by tools/patch_xp_kit_nd.py),
# checked with JavaScriptCore on the closed-loop flight's ND states (test_fmgc_flight writes nav.route +
# nav.pseudo with the plugin's serializer); the native NDs draw the same list (a380x_nd_pwp.inc).
PWP_LAYER = HERE / "xp-kit-nd/fmgc-pwp-layer.js"
PWP_LAYER_CHECK = HERE.parent.parent / "tools/pwp_layer_check.js"
# Flight plan, option symbols and vertical display of the web ND (docs/ND_TERRAIN.md "Flight plan and options"):
# test_xpkit_nd_data.c writes the plugin's states for a plan, a DIR TO and HDG, tools/fpln_layer_check.js runs the page's
# layers on them with JavaScriptCore.
ND_DATA_TEST = HERE / "test_xpkit_nd_data.c"
FPLN_LAYER = HERE / "xp-kit-nd/fpln-layer.js"
FPLN_LAYER_CHECK = HERE.parent.parent / "tools/fpln_layer_check.js"
FPLN_CHECK_LAYERS = [HERE / "xp-kit-nd" / name for name in (
    "terrain-layer.js", "fmgc-pwp-layer.js", "fmgc-offset-layer.js", "btv-layer.js", "vd-layer.js", "fpln-layer.js")]
EWD_DATA_TEST = HERE / "test_ewd_data.c"
EWD_RENDER_TEST = HERE / "test_ewd_render.c"
EWD_FONT = HERE / "fonts/FBW-Display-EIS-A380.ttf"
EWD_FONT_HEADER = HERE / "a380x_ewd_font.h"
EWD_FONT_GENERATOR = HERE.parent.parent / "tools/build_ewd_font.py"
EWD_FONT_SHA256 = "85a25cece2241ab8939b11869dce762c43f2b65fc4a47d8ec9038688fa2085c4"
FCU_FONTS = {HERE / "fonts/A380X_FCU.ttf": "fab287f184145206289a04085758e1a6f19c8330b89649ba7fc59f072c049490",
             HERE / "fonts/Poppins-SemiBold.ttf": "ae660e6c947afd38446cc19f2acfe2101fd6574fd6f1ae4640d249a3c87470fb"}
FCU_FONT_HEADER = HERE / "a380x_fcu_font.h"
FCU_FONT_GENERATOR = HERE.parent.parent / "tools/build_fcu_font.py"
FCU_RENDER_TEST = HERE / "test_fcu_render.c"
# ISIS 1 (standby flight display): XPLM-free core a380x_isis.inc + X-Plane adapter a380x_isis_adapter.inc.
ISIS_TEST = HERE / "test_isis.c"
CONTROL_MOTION_TEST = HERE / "test_control_motion.c"
ENG_FAN_TEST = HERE / "test_eng_fan.c"
WING_FLEX_TEST = HERE / "test_wing_flex.c"
ENG_WOBBLE_TEST = HERE / "test_eng_wobble.c"
GL_BATCH_TEST = HERE / "test_gl_batch.c"
JSON_NUMBER_TEST = HERE / "test_json_number.c"
FRAME_LOAD_TEST = HERE / "test_frame_load.c"
# test_gl_keep.c needs Windows and a graphics card: by hand, its first lines say how.
HYD_TEST = HERE / "test_hyd.c"   # A380 hydraulics (a380x_hyd.h)
# In front of every C file: numbers always with a point, files with any name (docs/PORTABLE_FILES_AND_NUMBERS.md).
PORTABLE = ["-include", str(HERE / "a380x_portable.h")]
COMMA_LOCALE = HERE / "test_comma_locale.c"
ISIS_ADAPTER = HERE / "a380x_isis_adapter.inc"
ISIS_FONT = HERE / "fonts/ISISFontTemporary.ttf"
ISIS_FONT_SHA256 = "e936f34e42474d0d084adba49378f672a743e596a9c2e6694f12fce3014e86cc"
ISIS_FONT_HEADER = HERE / "a380x_isis_font.h"
ISIS_FONT_GENERATOR = HERE.parent.parent / "tools/build_isis_font.py"
EWD_FADEC_SOURCES = [HERE / "a380x_ewd_fadec.cpp", HERE / "vendor/ewd_fadec/Fadec.cpp"]
CXX_SOURCES = [*EWD_FADEC_SOURCES, HERE / "a380x_fbw_laws.cpp", *[
    HERE / "vendor/fbw" / name for name in
    ("A380FgOuterLoops.cpp", "rt_modd.cpp", "look1_binlxpw.cpp")]]
# Native MFD + FMS (docs/mfd-spec/09-port-integration.md section 1.1). XPLM-free C11 core; the
# X-Plane boundary is a380x_mfd_adapter.inc + a380x_fms_adapter.inc (+ a380x_mfd_systems_host.inc).
MFD_CORE_SOURCES = [HERE / name for name in (
    "a380x_mfd_draw.c", "a380x_mfd_ui.c", "a380x_mfd.c", "a380x_mfd_formats.c", "a380x_fms_messages.c",
    "a380x_fms_speeds.c", "a380x_fms.c", "a380x_navdata.c", "a380x_fms_fpln.c", "a380x_fmgc_guidance.c",
    "a380x_mfd_pages.c", "a380x_sd.c", "a380x_cpdlc.c", "a380x_cpdlc_box.c", "a380x_cpdlc_demo.c")]
MFD_PAGE_MODULES = ("data", "init", "fuel", "sec", "perf", "fpln", "fpln_rev", "position", "surv",
                    "atccom", "cpdlc", "fcubkup")
# Hoppie's ACARS protocol (docs/CPDLC.md): worker thread, libcurl / WinHTTP. Checked against servers on 127.0.0.1.
ACARS_NET = HERE / "a380x_acars_net.c"
ACARS_TESTS = (("test_acars_net", "fake_acars.py"), ("test_acars_flight", "fake_station.py"))
MFD_ADAPTER_TEST = HERE / "test_mfd_adapter.c"
# What the flyPad reads from the FMS and the settings the FMS follows: a380x_fms_adapter.inc, mocked SDK.
FMS_ADAPTER_TEST = HERE / "test_fms_adapter.c"
SD_ADAPTER_TEST = HERE / "test_sd_adapter.c"
# Live FBW SD page variables (docs/SD_PAGES.md): a380x_sd_data.inc, mocked-dataref test.
SD_DATA_TEST = HERE / "test_sd_data.c"
MFD_TEST_DATA = HERE / "test_data"
MFD_FONT_HEADER = HERE / "a380x_mfd_font.h"
MFD_FONT_GENERATOR = HERE.parent.parent / "tools/build_mfd_font.py"
# Situations (docs/SITUATIONS.md): the tables of what a file keeps, made from the sources at every build; the whole plugin with the
# autopilot in a make-believe X-Plane; the finished library, which a start of X-Plane takes out of the memory and puts back.
SITUATION_TABLES = HERE.parent.parent / "tools/build_situation_table.py"
SITUATION_TABLES_TEST = HERE.parent.parent / "tools/test_build_situation_table.py"
SITUATION_TEST = HERE / "test_situation_plugin.c"
SITUATION_RESTART_TEST = HERE / "test_situation_restart.c"
# (test source, kind): "core" = pure C unit test, "navdata" = gets the fixture directory,
# "render" = writes PPM previews into its own directory. Optional page tests run when present.
MFD_TESTS = (("test_mfd_formats", "core"), ("test_fms_core", "core"), ("test_navdata", "navdata"),
             ("test_fmgc_guidance", "core"),
             ("test_mfd_ui", "core"), ("test_mfd_render", "render"), ("test_sd", "render"))
MFD_OPTIONAL_TESTS = (("test_mfd_pages_a", "render"), ("test_mfd_page_perf", "render"),
                      ("test_mfd_page_fpln", "render"), ("test_mfd_pages_h", "render"),
                      ("test_mfd_pages_cpdlc", "render"), ("test_sd_mailbox", "render"))
# Parts of the plugin with one test program each: test_part_<name>.c, found by its name. A line "/* with: a380x_json.c */"
# in it names more sources of this folder. It runs with an empty folder of its own as its only argument.
PART_TESTS = sorted(p for p in HERE.glob("test_part_*.c"))
EXTRA_INPUTS = [*PART_TESTS, ACARS_NET, *[HERE / f"{name}.c" for name, _ in ACARS_TESTS], TERRAIN_TEST, TERRAIN_ADAPTER_TEST, TAWS_TEST, PFD_ANIMATION_CLOCK, TERRAIN_LAYER, PWP_LAYER, HERE / "xp-kit/bridge.js", HERE / "xp-kit-nd/native-bridge.js",
    FMGC_FLIGHT_TEST, EFB_CORE, EFB_CORE_TEST, EFB_FLYPAD_TEST, EFB_ANNOUNCE_TEST, EFB_CHARTS, EFB_CHARTS_TEST, EFB_ADAPTER_TEST, FAILURES, FAILURES_TEST, EFB_SESSION, EFB_PAGE_CHECK, *SIMBRIEF_SOURCES, SIMBRIEF_TEST, SIMBRIEF_FIXTURE, SIMBRIEF_UPLINK_TEST, *PERF_SOURCES, PERF_TEST, HERE / "a380x_perf_adapter.inc", *EFB_PAGE_SOURCES, *FWS_SOURCES, *(test for test, _ in FWS_TESTS.values()), HERE / "test_xpkit_nd_input.c", HERE / "a380x_xpkit_host.m", HERE / "test_xpkit_host.c", HERE / "test_xpkit_zero_copy.c", XPKIT_SURFACE, ADIRS, ADIRS_TEST, ADIRS_ADAPTER_TEST, ADIRS_WINDOW_TEST, ELEC_TEST, ELEC_ADAPTER_TEST, *ELEC_NETWORK_SOURCES, ELEC_NETWORK_TEST, ELEC_NETWORK_ADAPTER_TEST, OVHD_TEST, OVHD_ADAPTER_TEST, LG_GRVTY_TEST, LG_GRVTY_ADAPTER_TEST, THRUST_TEST, THRUST_ADAPTER_TEST, DETENT_CLICK, FLAPS_TEST, FLAPS_ADAPTER_TEST, SPEEDBRAKE_TEST, SPEEDBRAKE_ADAPTER_TEST, *SPEEDBRAKE_SOURCES, FCTL_TEST, FCTL_ADAPTER_TEST, *FCTL_SOURCES, GUIDANCE, GUIDANCE_TEST, *AUTOLAND_SOURCES, AUTOLAND_TEST, AUTOLAND_SIM_TEST, AURALS, AURALS_TEST, BTV_TEST, XPKIT_SUPERVISOR, XPKIT_SUPERVISOR_TEST, XPKIT_PACE, XPKIT_PACE_TEST, FBW_SOUND_TEST, FBW_SOUND_ADAPTER_TEST, PFD_TEST, EFB_TEST, ADAPTER_TEST, CONTROL_LIFECYCLE_TEST, CLOCK_RENDER_TEST, EFIS_TEST, EFIS_ND_TEST, EFIS_AIRPORT_TEST,
    EWD_DATA_TEST, EWD_RENDER_TEST, FCU_MOTION_TEST, FCU_LIGHT_TEST, ISIS_TEST, CONTROL_MOTION_TEST, ENG_FAN_TEST, WING_FLEX_TEST, ENG_WOBBLE_TEST, GL_BATCH_TEST, JSON_NUMBER_TEST, FRAME_LOAD_TEST, HYD_TEST,
    HERE.parent / "afs" / "a380x_afs_wire.h",   # A380XAFS wire format (a380x_afs_link.inc)
    HERE / "test_afs_unit.c",   # A380XAFS as one more source of test_part_panels.c
    HERE.parent / "afs" / "a380x_spool.h",      # how fast the engines may follow (a380x_thrust.inc, shared with A380XAFS)
    HERE / "xp-kit-nd/airport-reader.js", HERE / "test_airport_reader.py",   # the NDs' airport map without Python (Mac)
    HERE.parent / "ground" / "a380x_ground_model.h",   # ground services: times, doors (a380x_efb_flypad.h)
    HERE.parent / "a380x_version.h",   # one version for everything
    HERE.parent / "ground" / "upper_bridge.h",         # the jet bridge to the upper deck: its plan and its way (a380x_jetway.h)
    HERE.parent / "ground" / "bridge_room.h",          # room for the ground vehicles beside bridges (a380x_jetway.inc)
    *CXX_SOURCES, *[p for p in HERE.glob("*.h") if not p.name.startswith("._")],
    *[p for p in HERE.glob("*.inc") if not p.name.startswith("._")],
    *MFD_CORE_SOURCES, MFD_ADAPTER_TEST, FMS_ADAPTER_TEST, SD_ADAPTER_TEST, SD_DATA_TEST,
    ND_DATA_TEST, FPLN_LAYER, FPLN_LAYER_CHECK, HERE / "xp-kit-nd/vd-layer.js",
    SITUATION_TABLES, SITUATION_TABLES_TEST, SITUATION_TEST, SITUATION_RESTART_TEST, HERE.parent / "afs" / "a380x_situation_fmt.h",
    *HERE.glob("situation_*.txt"),
    *[HERE / f"{name}.c" for name, _ in MFD_TESTS],
    *[p for p in MFD_TEST_DATA.rglob("*") if p.is_file() and not p.name.startswith("._")],
    *HERE.glob("sounds/*.pcm"), COMMA_LOCALE,
    *[p for directory in ("vendor/fbw", "vendor/ewd_fadec", "fonts")
      for p in (HERE / directory).glob("*") if p.is_file() and not p.name.startswith("._")]]
EXPORTS = {"XPluginStart", "XPluginStop", "XPluginEnable", "XPluginDisable",
           "XPluginReceiveMessage"}


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, default=HERE / "dist")
    parser.add_argument("--datarefs", type=Path, help="Optional installed simulator DataRefs.txt for raw-input contract verification")
    parser.add_argument("--clang", default="clang")
    parser.add_argument("--mingw", default="/opt/homebrew/bin/x86_64-w64-mingw32-gcc")
    parser.add_argument("--xpkit", action="store_true", help="Build aircraft-local macOS xp-kit PFD, ND/OANS and MFD renderers")
    parser.add_argument("--xpkit-windows", action="store_true", help="Also build the Windows WebView2 host and seven-view native display integration")
    parser.add_argument("--webview2-sdk", type=Path, default=HERE.parent.parent/'build/sdk/webview2/1.0.3537.50')
    parser.add_argument("--json-header", type=Path, default=HERE.parent.parent/'build/sdk/json/json.hpp')
    parser.add_argument("--xpkit-assets", type=Path, help="Reuse byte-verified installed native display assets for a native-code-only change")
    parser.add_argument("--ecam-source", type=Path, help="Authored cockpit glTF for all physical ECAM page/action/SD-brightness control meshes")
    parser.add_argument("--eng-button", action="store_true", help="Stage ENG-only physical button animation and green indicator for the current cockpit")
    parser.add_argument("--allow-missing-pages", action="store_true",
                        help="Incremental integration build: link only the MFD page modules that exist")
    parser.add_argument("--skip-tests", default="",
                        help="Comma-separated optional MFD page tests to leave out (incremental builds only)")
    parser.add_argument("--skip-pages", default="",
                        help="Comma-separated MFD page modules to leave out (incremental builds only)")
    args = parser.parse_args()
    if args.xpkit_assets and not args.xpkit:
        parser.error('--xpkit-assets requires --xpkit')
    if args.xpkit_windows and not args.xpkit:
        parser.error('--xpkit-windows requires --xpkit so the original display assets are packaged')
    if args.eng_button and not (args.xpkit and args.ecam_source):
        parser.error('--eng-button requires --xpkit and --ecam-source')
    if platform.system() != "Darwin":
        parser.error("This build orchestrator requires macOS for the universal Mac slice")
    sdk, output = args.sdk.resolve(), args.output_dir.absolute()
    if output.exists() or output.is_symlink():
        parser.error("Output directory already exists; select a fresh staging path")
    skipped_pages = {name for name in args.skip_pages.split(",") if name}
    if skipped_pages and not args.allow_missing_pages:
        parser.error("--skip-pages requires --allow-missing-pages")
    mfd_pages = [name for name in MFD_PAGE_MODULES
                 if (HERE / f"a380x_mfd_page_{name}.c").is_file() and name not in skipped_pages]
    missing_pages = [name for name in MFD_PAGE_MODULES if name not in mfd_pages]
    if missing_pages and not args.allow_missing_pages:
        parser.error(f"Missing MFD page modules: {missing_pages} (use --allow-missing-pages for an incremental build)")
    mfd_page_sources = [HERE / f"a380x_mfd_page_{name}.c" for name in mfd_pages]
    mfd_page_flags = [f"-DA380X_MFD_HAVE_PAGE_{name.upper()}=1" for name in mfd_pages if name != "data"]
    MFD_SOURCES = [*MFD_CORE_SOURCES, *mfd_page_sources]
    skipped_tests = {name for name in args.skip_tests.split(",") if name}
    if skipped_tests and not args.allow_missing_pages:
        parser.error("--skip-tests requires --allow-missing-pages")
    mfd_optional_tests = [(name, kind) for name, kind in MFD_OPTIONAL_TESTS
                          if (HERE / f"{name}.c").is_file() and name not in skipped_tests]
    headers = sdk / "CHeaders/XPLM"
    framework = sdk / "Libraries/Mac/XPLM.framework/XPLM"
    import_library = sdk / "Libraries/Win/XPLM_64.lib"
    header_names = ("XPLMCamera.h", "XPLMDataAccess.h", "XPLMDefs.h", "XPLMDisplay.h",
                    "XPLMGraphics.h", "XPLMPlugin.h", "XPLMProcessing.h",
                    "XPLMUtilities.h", "XPLMMenus.h", "XPLMSound.h", "XPLMNavigation.h", "XPLMScenery.h", "XPLMPlanes.h")
    inputs = [headers / name for name in header_names]
    for path in [*inputs, framework, import_library, PLUGIN, CORE, CORE_HEADER, EFB, EFB_HEADER, TEST,
                 EWD_FONT, EWD_FONT_HEADER, EWD_FONT_GENERATOR, DETENT_CLICK_GENERATOR, ISIS_FONT, ISIS_FONT_HEADER, ISIS_FONT_GENERATOR, *FCU_FONTS, FCU_FONT_HEADER, FCU_FONT_GENERATOR, FCU_RENDER_TEST, MFD_FONT_HEADER, MFD_FONT_GENERATOR, *MFD_SOURCES, *EXTRA_INPUTS,
                 TERRAIN_LAYER_CHECK, TERRAIN_PATCH, TERRAIN_PATCH_TEST, PFD_PATCH, PFD_PATCH_TEST]:
        if not path.is_file():
            parser.error(f"Missing build input: {path}")
    clang = shutil.which(args.clang)
    mingw = shutil.which(args.mingw)
    objdump = shutil.which(args.mingw.removesuffix("gcc") + "objdump")
    if not all((clang, mingw, objdump, shutil.which("codesign"), shutil.which("lipo"))):
        parser.error("Missing clang, MinGW gcc/objdump, codesign, or lipo")
    vendor_manifest = json.loads((HERE / "vendor/fbw/manifest.json").read_text())
    for row in vendor_manifest["files"]:
        if digest(HERE / "vendor/fbw" / row["filename"]) != row["sha256"]:
            parser.error(f"Imported FBW source changed: {row['filename']}")
    ewd_fadec_manifest = json.loads((HERE / "vendor/ewd_fadec/manifest.json").read_text())
    if ewd_fadec_manifest["revision"] != vendor_manifest["revision"]:
        parser.error("EWD FADEC and FBW guidance source revisions disagree")
    for row in [*ewd_fadec_manifest["files"], *ewd_fadec_manifest.get("local_files", [])]:
        if "filename" in row and digest(HERE / "vendor/ewd_fadec" / row["filename"]) != row["sha256"]:
            parser.error(f"Imported EWD FADEC source changed: {row['filename']}")
    if digest(EWD_FONT) != EWD_FONT_SHA256:
        parser.error("Imported FBW EIS font differs from the pinned source")
    fcu_header_text = FCU_FONT_HEADER.read_text()
    for fcu_font, fcu_hash in FCU_FONTS.items():
        if digest(fcu_font) != fcu_hash or f"{fcu_font.name} SHA-256: {fcu_hash}" not in fcu_header_text:
            parser.error(f"FCU font or its embedded atlas differs from the pinned source: {fcu_font.name}")
    if (digest(ISIS_FONT) != ISIS_FONT_SHA256
            or f"ISISFontTemporary.ttf SHA-256: {ISIS_FONT_SHA256}" not in ISIS_FONT_HEADER.read_text()[:2048]):
        parser.error("ISIS font or its embedded atlas differs from the pinned FBW source")
    recorded_font_hash = re.search(r"Font SHA-256: ([0-9a-f]{64})", EWD_FONT_HEADER.read_text())
    if not recorded_font_hash or recorded_font_hash.group(1) != EWD_FONT_SHA256:
        parser.error("Embedded EWD font atlas does not identify the pinned source font")
    # A variable nobody has decided about (saved with a flight or not) ends the build here, with its name, its place and what to do.
    # The autopilot's table is made as well: its plugin is in the test of the situations.
    tables = subprocess.run([_sys.executable, "-I", str(SITUATION_TABLES), "--sdk", str(sdk), "--write", "--clang", clang,
                             *(["--datarefs", str(args.datarefs)] if args.datarefs else [])], text=True, capture_output=True)
    if tables.returncode:
        raise SystemExit(tables.stderr + tables.stdout)
    output.mkdir(parents=True)
    commands: list[dict[str, object]] = []

    # The compilers work side by side, on half of the processor's cores: a command that needs a file one of them is still
    # making (a test program, an object file) waits for it. Everything else runs one after the other, as written here.
    compilers = concurrent.futures.ThreadPoolExecutor(max(2, (os.cpu_count() or 2) // 2))
    making: dict[str, concurrent.futures.Future] = {}

    def execute(command: list[str], row: dict[str, object], needs: list[concurrent.futures.Future]) -> str:
        for future in needs:
            future.result()
        # A test program gets the process that another add-on may leave: with a locale that writes 2,345 (test_comma_locale.c).
        test = command[0].startswith(f"{output}{os.sep}")
        completed = subprocess.run(command, text=True, capture_output=True,
                                   env={**os.environ, "DYLD_INSERT_LIBRARIES": str(comma_locale)} if test else None)
        row.update(stdout=completed.stdout, stderr=completed.stderr, returncode=completed.returncode)
        if completed.returncode:
            raise RuntimeError(f"Command failed ({completed.returncode}): {command!r}\n"
                               f"{completed.stdout}{completed.stderr}")
        return completed.stdout

    def run(command: list[str]) -> str:
        # Compiled for the warnings only: both compilers say "may not fit" of the library's own snprintf and sscanf alone.
        if command[0] == mingw and "-c" in command or "-fsyntax-only" in command:
            command = [word for word in command if word not in PORTABLE]
        row: dict[str, object] = {"argv": command}
        commands.append(row)
        needs = [making[word] for word in command if word in making]
        if command[0] in (clang, mingw) and "-o" in command:      # their output is only a file
            making[command[command.index("-o") + 1]] = compilers.submit(execute, command, row, needs)
            return ""
        return execute(command, row, needs)

    def beside(command: list[str]) -> concurrent.futures.Future:
        """A long test, while the others run: its result() is what it prints."""
        row: dict[str, object] = {"argv": command}
        commands.append(row)
        return compilers.submit(execute, command, row, [making[word] for word in command if word in making])

    def compiled() -> None:
        """Everything the compilers were given is there, or this fails."""
        for future in making.values():
            future.result()

    warnings = ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", *PORTABLE]
    run([_sys.executable, str(HERE.parent.parent / "tools/check_portable.py")])
    comma_locale = output / "test_comma_locale.dylib"
    run([clang, *warnings, "-dynamiclib", str(COMMA_LOCALE), "-o", str(comma_locale)])
    compiled()
    test_binary = output / "test_avionics_core"
    run([clang, *warnings, str(CORE), str(TEST), "-lm", "-o", str(test_binary)])
    test_result = run([str(test_binary)]).strip()

    adirs_test_binary = output / "test_adirs"
    run([clang, *warnings, str(ADIRS), str(ADIRS_TEST), "-lm", "-o", str(adirs_test_binary)])
    adirs_result = run([str(adirs_test_binary)]).strip()
    adirs_adapter_binary = output / "test_adirs_adapter"
    adirs_window_binary = output / "test_adirs_window"
    for source, binary in ((ADIRS_ADAPTER_TEST, adirs_adapter_binary), (ADIRS_WINDOW_TEST, adirs_window_binary)):
        run([clang, *warnings, "-Wno-deprecated-declarations", "-DAPL=1", "-DXPLM200=1", "-DXPLM300=1", "-DXPLM301=1", "-I", str(headers),
             str(source), str(ADIRS), "-lm", "-o", str(binary)])
    adirs_adapter_result = run([str(adirs_adapter_binary)]).strip()
    adirs_window_result = run([str(adirs_window_binary)]).strip()
    adirs_contracts = run([str(adirs_adapter_binary), "--contracts"]).splitlines()
    elec_binary = output / "test_elec_panel"
    run([clang, *warnings, str(ELEC_TEST), "-lm", "-o", str(elec_binary)])
    elec_result = run([str(elec_binary)]).strip()
    elec_adapter_binary = output / "test_elec_panel_adapter"
    run([clang, *warnings, "-Wno-deprecated-declarations", "-DAPL=1", "-DXPLM200=1", "-DXPLM210=1", "-DXPLM300=1",
         "-DXPLM301=1", "-DXPLM400=1", f'-DELEC_TEST_ROOT="{HERE}"', "-I", str(headers),
         str(ELEC_ADAPTER_TEST), "-lm", "-o", str(elec_adapter_binary)])
    elec_adapter_result = run([str(elec_adapter_binary)]).strip()
    elec_contracts = run([str(elec_adapter_binary), "--contracts"]).splitlines()
    for source in FWS_SOURCES:   # gcc-only warnings must not first appear at the Windows link
        run([mingw, *warnings, "-c", str(source), "-o", str(output / (source.stem + "_win_check.o"))])
    run([_sys.executable, str(HERE.parent.parent / "tools/build_fws_tables.py"), "--check"])
    fws_test_results = {}
    for name, (test, sources) in FWS_TESTS.items():
        binary = output / test.stem
        run([clang, *warnings, str(test), *[str(HERE / source) for source in sources], "-lm", "-o", str(binary)])
        fws_test_results[name] = run([str(binary)]).strip().splitlines()[-1]
    for source in ELEC_NETWORK_SOURCES:   # gcc-only warnings must not first appear at the Windows link
        run([mingw, *warnings, "-c", str(source), "-o", str(output / (source.stem + "_win_check.o"))])
    elec_network_binary = output / "test_elec"
    run([clang, *warnings, str(ELEC_NETWORK_TEST), *map(str, ELEC_NETWORK_SOURCES), "-lm", "-o", str(elec_network_binary)])
    elec_network_result = run([str(elec_network_binary)]).strip()
    elec_network_adapter_binary = output / "test_elec_adapter"
    run([clang, *warnings, "-Wno-deprecated-declarations", "-DAPL=1", "-DXPLM200=1", "-DXPLM210=1", "-DXPLM300=1",
         "-DXPLM301=1", "-DXPLM400=1", f'-DELEC_TEST_ROOT="{HERE}"', "-I", str(headers),
         str(ELEC_NETWORK_ADAPTER_TEST), *map(str, ELEC_NETWORK_SOURCES), "-lm", "-o", str(elec_network_adapter_binary)])
    elec_network_adapter_result = run([str(elec_network_adapter_binary)]).strip()
    elec_network_contracts = run([str(elec_network_adapter_binary), "--contracts"]).splitlines()
    ovhd_binary = output / "test_ovhd_lamps"
    run([clang, *warnings, str(OVHD_TEST), "-lm", "-o", str(ovhd_binary)])
    ovhd_result = run([str(ovhd_binary)]).strip()
    ovhd_adapter_binary = output / "test_ovhd_lamps_adapter"
    run([clang, *warnings, "-Wno-deprecated-declarations", "-DAPL=1", "-DXPLM200=1", "-DXPLM210=1", "-DXPLM300=1",
         "-DXPLM301=1", "-DXPLM400=1", f'-DELEC_TEST_ROOT="{HERE}"', "-I", str(headers),
         str(OVHD_ADAPTER_TEST), *map(str, ELEC_NETWORK_SOURCES), "-lm", "-o", str(ovhd_adapter_binary)])
    ovhd_adapter_result = run([str(ovhd_adapter_binary)]).strip()
    ovhd_contracts = run([str(ovhd_adapter_binary), "--contracts"]).splitlines()
    lg_grvty_binary = output / "test_lg_grvty"
    run([clang, *warnings, str(LG_GRVTY_TEST), "-lm", "-o", str(lg_grvty_binary)])
    lg_grvty_result = run([str(lg_grvty_binary)]).strip().splitlines()[-1]
    rmp_binary = output / "test_rmp"
    run([clang, *warnings, str(RMP_TEST), "-lm", "-o", str(rmp_binary)])
    rmp_result = run([str(rmp_binary)]).strip().splitlines()[-1]
    run([mingw, *warnings, "-c", str(RMP_TEST), "-o", str(output / "test_rmp_win_check.o")])
    # gcc-only warnings must not first appear at the Windows link (the adapter itself is compiled
    # with -Werror into win.xpl by the unity build below).
    run([mingw, *warnings, "-c", str(LG_GRVTY_TEST), "-o", str(output / "test_lg_grvty_win_check.o")])
    lg_grvty_adapter_binary = output / "test_lg_grvty_adapter"
    run([clang, *warnings, "-Wno-deprecated-declarations", "-DAPL=1", "-DXPLM200=1", "-DXPLM210=1", "-DXPLM300=1",
         "-DXPLM301=1", "-DXPLM400=1", "-I", str(headers), str(LG_GRVTY_ADAPTER_TEST), "-lm",
         "-o", str(lg_grvty_adapter_binary)])
    lg_grvty_adapter_result = run([str(lg_grvty_adapter_binary)]).strip()
    lg_grvty_contracts = run([str(lg_grvty_adapter_binary), "--contracts"]).splitlines()
    lg_grvty_stock_commands = [line[2:] for line in lg_grvty_contracts if line.startswith("X ")]
    engine_start_binary = output / "test_eng_start_adapter"
    run([clang, *warnings, str(HERE / "test_eng_start_adapter.c"), "-lm", "-o", str(engine_start_binary)])
    engine_start_result = run([str(engine_start_binary)]).strip()
    run([mingw, *warnings, "-c", str(HERE / "test_eng_start_adapter.c"), "-o", str(output / "test_eng_start_win_check.o")])
    thrust_binary = output / "test_thrust"
    run([clang, *warnings, str(THRUST_TEST), "-lm", "-o", str(thrust_binary)])
    thrust_result = run([str(thrust_binary)]).strip().splitlines()[-1]
    # gcc-only warnings must not first appear at the Windows link (the cores are header-only).
    run([mingw, *warnings, "-c", str(THRUST_TEST), "-o", str(output / "test_thrust_win_check.o")])
    detent_click_check = run([_sys.executable, str(DETENT_CLICK_GENERATOR), "--check"]).strip()
    flaps_binary = output / "test_flaps"
    run([clang, *warnings, str(FLAPS_TEST), "-lm", "-o", str(flaps_binary)])
    flaps_result = run([str(flaps_binary)]).strip().splitlines()[-1]
    # gcc-only warnings must not first appear at the Windows link (the core is header-only).
    run([mingw, *warnings, "-c", str(FLAPS_TEST), "-o", str(output / "test_flaps_win_check.o")])
    apu_binary = output / "test_apu_pw980"   # FBW PW980 APU N / N2 (a380x_apu_pw980.h)
    run([clang, *warnings, str(HERE / "test_apu_pw980.c"), "-lm", "-o", str(apu_binary)])
    run([str(apu_binary)])
    run([mingw, *warnings, "-c", str(HERE / "test_apu_pw980.c"), "-o", str(output / "test_apu_pw980_win_check.o")])
    flaps_adapter_binary = output / "test_flaps_adapter"
    run([clang, *warnings, "-Wno-deprecated-declarations", "-DAPL=1", "-DXPLM200=1", "-DXPLM210=1", "-DXPLM300=1",
         "-DXPLM301=1", "-DXPLM400=1", "-I", str(headers), str(FLAPS_ADAPTER_TEST), "-lm",
         "-o", str(flaps_adapter_binary)])
    flaps_adapter_result = run([str(flaps_adapter_binary)]).strip()
    flaps_contracts = run([str(flaps_adapter_binary), "--contracts"]).splitlines()
    flaps_stock_commands = [line[2:] for line in flaps_contracts if line.startswith("X ")]
    autobrake_binary = output / "test_autobrake"
    run([clang, *warnings, str(AUTOBRAKE_TEST), "-lm", "-o", str(autobrake_binary)])
    autobrake_result = run([str(autobrake_binary)]).strip().splitlines()[-1]
    if autobrake_result != "autobrake core tests passed":
        raise RuntimeError("A380 autobrake core test failed: " + autobrake_result)
    run([mingw, *warnings, "-c", str(AUTOBRAKE_TEST), "-o", str(output / "test_autobrake_win_check.o")])
    btv_binary = output / "test_xwb_btv"
    run([clang, *warnings, str(BTV_TEST), "-lm", "-o", str(btv_binary)])
    btv_result = run([str(btv_binary)]).strip().splitlines()[-1]
    run([mingw, *warnings, "-c", str(BTV_TEST), "-o", str(output / "test_xwb_btv_win_check.o")])
    supervisor_binary = output / "test_xpkit_supervisor"
    run([clang, *warnings, str(XPKIT_SUPERVISOR_TEST), "-o", str(supervisor_binary)])
    supervisor_result = run([str(supervisor_binary)]).strip().splitlines()[-1]
    if not supervisor_result.startswith("Display helper supervision:") or not supervisor_result.endswith("passed"):
        raise RuntimeError("display helper supervision test failed: " + supervisor_result)
    run([mingw, *warnings, "-c", str(XPKIT_SUPERVISOR_TEST), "-o", str(output / "test_xpkit_supervisor_win_check.o")])
    speedbrake_binary = output / "test_speedbrake"
    run([clang, *warnings, str(SPEEDBRAKE_TEST), "-lm", "-o", str(speedbrake_binary)])
    speedbrake_result = run([str(speedbrake_binary)]).strip().splitlines()[-1]
    # gcc-only warnings must not first appear at the Windows link (the core is header-only).
    run([mingw, *warnings, "-c", str(SPEEDBRAKE_TEST), "-o", str(output / "test_speedbrake_win_check.o")])
    speedbrake_adapter_binary = output / "test_speedbrake_adapter"
    run([clang, *warnings, "-Wno-deprecated-declarations", "-DAPL=1", "-DXPLM200=1", "-DXPLM210=1", "-DXPLM300=1",
         "-DXPLM301=1", "-DXPLM400=1", f'-DSPEEDBRAKE_TEST_ROOT="{HERE}"', "-I", str(headers),
         str(SPEEDBRAKE_ADAPTER_TEST), "-lm", "-o", str(speedbrake_adapter_binary)])
    speedbrake_adapter_result = run([str(speedbrake_adapter_binary)]).strip()
    speedbrake_contracts = run([str(speedbrake_adapter_binary), "--contracts"]).splitlines()
    speedbrake_stock_commands = [line[2:] for line in speedbrake_contracts if line.startswith("X ")]
    # Flight-control laws and steering (docs/FLIGHT_CONTROLS.md): core closed-loop bench + adapter.
    fctl_binary = output / "test_fctl"
    run([clang, *warnings, str(FCTL_TEST), "-lm", "-o", str(fctl_binary)])
    fctl_result = run([str(fctl_binary)]).strip().splitlines()[-1]
    run([mingw, *warnings, "-c", str(FCTL_TEST), "-o", str(output / "test_fctl_win_check.o")])
    fctl_adapter_binary = output / "test_fctl_adapter"
    run([clang, *warnings, "-Wno-deprecated-declarations", "-DAPL=1", "-DXPLM200=1", "-DXPLM210=1", "-DXPLM300=1",
         "-DXPLM301=1", "-DXPLM400=1", "-I", str(headers), str(FCTL_ADAPTER_TEST), "-lm", "-o", str(fctl_adapter_binary)])
    with tempfile.TemporaryDirectory() as recorder:   # the flight recorder writes <folder>/Output/A380X-XP12_flight_data.bin
        (Path(recorder) / "Output").mkdir()
        fctl_adapter_result = run([str(fctl_adapter_binary), recorder]).strip()
    fctl_contracts = run([str(fctl_adapter_binary), "--contracts"]).splitlines()

    def compile_laws(compiler, flags, suffix):
        objects = []
        for source in CXX_SOURCES:
            obj = output / (source.stem + suffix + ".o")
            run([compiler, "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                 "-fvisibility=hidden", *flags, "-c", str(source), "-o", str(obj)])
            objects.append(str(obj))
        return objects

    mac_laws = compile_laws(clang, ["-arch", "arm64", "-arch", "x86_64",
                                    "-mmacosx-version-min=11.0"], "_mac")
    mac_ewd_fadec = [obj for source, obj in zip(CXX_SOURCES, mac_laws) if source in EWD_FADEC_SOURCES]
    windows_laws = compile_laws(mingw, [], "_win")
    # The plugins themselves: they take longest, so the compilers have them while the tests below run.
    common = [*warnings, "-Wno-deprecated-declarations", "-fvisibility=hidden",
              "-DXPLM200=1", "-DXPLM210=1", "-DXPLM300=1", "-DXPLM400=1", "-DXPLM410=1",
              "-DA380X_XPAP_DEFAULT=0",   # AP/A/THR: the native FCOM / FBW guidance by default (user request 2026-11-30)
              "-DA380X_XPAP_DATAREF=1",   # a380x/xp12/afs/xplane_autopilot = 1: X-Plane's autopilot (a380x_xpap_bridge.inc)
              *aircraft_version.flags(), *mfd_page_flags, "-I", str(headers)]
    mac = output / "mac.xpl"
    mac_halves = {arch: output / f"mac-{arch}.xpl" for arch in ("arm64", "x86_64")}
    for arch, half in mac_halves.items():
        run([clang, *common, *(["-DA380X_XPKIT=1"] if args.xpkit else []), "-DAPL=1", "-arch", arch,
             "-mmacosx-version-min=11.0", "-dynamiclib", str(PLUGIN), str(CORE), str(EFB), str(FAILURES), str(EFB_CORE), str(EFB_CHARTS), str(GUIDANCE), str(AURALS), str(ADIRS),
             *([str(XPKIT_SURFACE)] if args.xpkit else []),
             *map(str, ELEC_NETWORK_SOURCES), *map(str, FWS_SOURCES),
             *map(str, MFD_SOURCES), str(ACARS_NET), *map(str, SIMBRIEF_SOURCES), *map(str, PERF_SOURCES), *mac_laws, "-lc++", "-lcurl",
             "-F", str(sdk / "Libraries/Mac"), "-framework", "XPLM",
             "-framework", "OpenGL", "-framework", "IOSurface", "-framework", "CoreFoundation", "-framework", "CoreGraphics", "-framework", "ImageIO",
             "-Wl,-install_name,A380XAvionics.xpl",
             "-o", str(half)])
    windows = output / "win.xpl"
    run([mingw, *common, *(["-DA380X_XPKIT=1"] if args.xpkit_windows else []), "-DIBM=1", "-shared", str(PLUGIN), str(CORE), str(EFB), str(FAILURES), str(EFB_CORE), str(EFB_CHARTS), str(GUIDANCE), str(AURALS), str(ADIRS),
         *map(str, ELEC_NETWORK_SOURCES), *map(str, FWS_SOURCES),
         *map(str, MFD_SOURCES), str(ACARS_NET), *map(str, SIMBRIEF_SOURCES), *map(str, PERF_SOURCES), *windows_laws, "-static", "-lstdc++", "-lwinpthread",
         str(import_library), "-lopengl32", "-lwinhttp", "-static-libgcc", "-lm",
         "-Wl,--exclude-all-symbols", "-o", str(windows)])
    run([clang, *common, *(["-DA380X_XPKIT=1", str(XPKIT_SURFACE)] if args.xpkit else []), "-DAPL=1", "-fsyntax-only",      # all without the header: does each text fit? (see run)
         *[word for word in commands[-1]["argv"] if word.endswith(".c")], "-o", str(output / "mac_check")])
    for source in (PLUGIN, CORE, FAILURES, GUIDANCE, AURALS, ADIRS, ACARS_NET):   # and gcc, those it has not yet looked at
        run([mingw, *common, *(["-DA380X_XPKIT=1"] if args.xpkit_windows else []), "-DIBM=1", "-c", str(source), "-o", str(output / (source.stem + "_win_check.o"))])
    ewd_data_binary = output / "test_ewd_data"
    run([clang, *warnings, "-DAPL=1", "-DXPLM200=1", "-I", str(headers),
         str(EWD_DATA_TEST), *mac_ewd_fadec, "-lc++", "-lm", "-o", str(ewd_data_binary)])
    ewd_data_result = run([str(ewd_data_binary)]).strip()
    thrust_adapter_binary = output / "test_thrust_adapter"
    run([clang, *warnings, "-Wno-deprecated-declarations", "-DAPL=1", "-DXPLM200=1", "-DXPLM210=1", "-DXPLM300=1",
         "-DXPLM301=1", "-DXPLM400=1", f'-DTHRUST_TEST_ROOT="{HERE}"', "-I", str(headers),
         str(THRUST_ADAPTER_TEST), str(EFB_CORE), *mac_ewd_fadec, "-lc++", "-lm", "-o", str(thrust_adapter_binary)])
    thrust_adapter_files = output / "thrust-adapter-test"
    thrust_adapter_files.mkdir(exist_ok=True)
    thrust_adapter_result = run([str(thrust_adapter_binary), str(thrust_adapter_files)]).strip()
    thrust_contracts = run([str(thrust_adapter_binary), "--contracts"]).splitlines()
    ewd_render_binary = output / "test_ewd_render"
    run([clang, *warnings, str(EWD_RENDER_TEST), "-lm", "-o", str(ewd_render_binary)])
    ewd_previews = [output / f"ewd-{state}.svg" for state in ("inactive", "live", "warning")]
    ewd_render_result = run([str(ewd_render_binary), *map(str, ewd_previews)]).strip()
    font_data_uri = "data:font/ttf;base64," + base64.b64encode(EWD_FONT.read_bytes()).decode("ascii")
    for preview in ewd_previews:
        svg = preview.read_text()
        if svg.count("EWD_FONT_DATA_URI") != 1:
            raise RuntimeError(f"EWD preview missing its font placeholder: {preview}")
        preview.write_text(svg.replace("EWD_FONT_DATA_URI", font_data_uri))
    guidance_test_binary = output / "test_guidance"
    run([clang, *warnings, str(CORE), str(GUIDANCE), str(GUIDANCE_TEST),
         *mac_laws, "-lc++", "-lm", "-o", str(guidance_test_binary)])
    guidance_result = run([str(guidance_test_binary)]).strip()
    autoland_test_binary = output / "test_autoland"
    run([clang, *warnings, str(CORE), str(GUIDANCE), str(AUTOLAND_TEST),
         *mac_laws, "-lc++", "-lm", "-o", str(autoland_test_binary)])
    autoland_result = run([str(autoland_test_binary)]).strip().splitlines()[-1]
    # Closed-loop LFBO 14R approach-to-stop bench on a simplified airframe (not X-Plane's flight model).
    autoland_sim_binary = output / "test_autoland_sim"
    run([clang, *warnings, str(CORE), str(GUIDANCE), str(AUTOLAND_SIM_TEST),
         *mac_laws, "-lc++", "-lm", "-o", str(autoland_sim_binary)])
    autoland_sim_report = run([str(autoland_sim_binary)]).strip()
    (output / "autoland-bench.txt").write_text(autoland_sim_report + "\n")
    for source in (AUTOLAND_TEST, AUTOLAND_SIM_TEST):   # gcc-only warnings must not first appear at the Windows link
        run([mingw, *warnings, "-c", str(source), "-o", str(output / (source.stem + "_win_check.o"))])
    aurals_test_binary = output / "test_aurals"
    run([clang, *warnings, str(AURALS), str(AURALS_TEST), "-lm", "-o", str(aurals_test_binary)])
    aurals_result = run([str(aurals_test_binary)]).strip().splitlines()[-1]
    fbw_sound_test_binary = output / "test_fbw_sound"
    run([clang, *warnings, str(FBW_SOUND_TEST), "-lm", "-o", str(fbw_sound_test_binary)])
    fbw_sound_result = run([str(fbw_sound_test_binary)]).strip().splitlines()[-1]
    fbw_sound_adapter_binary = output / "test_fbw_sound_adapter"
    fbw_sound_scratch = output / "fbw-sound-adapter-test"
    fbw_sound_scratch.mkdir(exist_ok=True)
    run([clang, *warnings, "-Wno-deprecated-declarations", "-DAPL=1", "-DXPLM200=1", "-DXPLM210=1", "-DXPLM300=1",
         "-DXPLM301=1", "-DXPLM400=1", "-I", str(headers), str(FBW_SOUND_ADAPTER_TEST), "-lm",
         "-o", str(fbw_sound_adapter_binary)])
    fbw_sound_adapter_result = run([str(fbw_sound_adapter_binary), str(fbw_sound_scratch)]).strip().splitlines()[-1]
    jobs = []
    for test in PART_TESTS:
        more = re.search(r"/\* with: ([\w./ ]+) \*/", test.read_text())
        run([clang, *warnings, "-Wno-deprecated-declarations", "-DAPL=1", "-DXPLM200=1", "-DXPLM210=1", "-DXPLM300=1", "-DXPLM301=1",
             "-DXPLM400=1", "-I", str(headers), str(test), *[str(HERE / name) for name in (more.group(1).split() if more else [])],
             "-lm", "-o", str(output / test.stem)])
    for test in PART_TESTS:      # some take half a minute: four at a time
        folder = output / f"{test.stem}-files"
        folder.mkdir()
        commands.append({"argv": [str(output / test.stem), str(folder)]})
        jobs.append((commands[-1]["argv"], commands[-1], [making[str(output / test.stem)]]))
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        part_results = {test.stem.removeprefix("test_part_"): said.strip().splitlines()[-1]
                        for test, said in zip(PART_TESTS, pool.map(lambda job: execute(*job), jobs))}
    pfd_test_binary = output / "test_pfd_render"
    run([clang, *warnings, str(CORE), str(PFD_TEST), "-lm", "-o", str(pfd_test_binary)])
    pfd_result = run([str(pfd_test_binary), str(output / "pfd-climb.svg"),
                      str(output / "pfd-approach.svg"), str(output / "fcu-selected.svg"),
                      str(output / "fcu-managed.svg"), str(output / "efis-cp.svg"), str(output / "efis-nd.svg")]).strip()
    fcu_render_binary = output / "test_fcu_render"
    run([clang, *warnings, str(FCU_RENDER_TEST), "-lm", "-o", str(fcu_render_binary)])
    fcu_render_result = run([str(fcu_render_binary), str(output)]).strip()
    for preview in (output / "pfd-climb.svg", output / "pfd-approach.svg", output / "nd-fbw-arc.svg",
                    output / "nd-fbw-rose.svg", output / "nd-fbw-plan.svg", output / "nd-fbw-pwp.svg"):
        preview.write_text(preview.read_text().replace("PFD_FONT_DATA_URI",font_data_uri))
    isis_binary = output / "test_isis"
    isis_preview_dir = output / "isis-previews"
    isis_preview_dir.mkdir()
    run([clang, *warnings, str(ISIS_TEST), "-lm", "-o", str(isis_binary)])
    isis_result = run([str(isis_binary), str(isis_preview_dir)]).strip()
    try:
        from PIL import Image
        for ppm in sorted(isis_preview_dir.glob("isis-*.ppm")):
            Image.open(ppm).save(ppm.with_suffix(".png"), optimize=True)
            ppm.unlink()
    except ImportError:
        pass
    isis_previews = [{"file": path.name, "sha256": digest(path)}
                     for path in sorted(isis_preview_dir.iterdir()) if not path.name.startswith("._")]
    efb_test_binary = output / "test_efb_render"
    run([clang, *warnings, "-Wno-deprecated-declarations", "-DAPL=1", "-I", str(headers),
         str(EFB_TEST), str(CORE), str(EFB_CORE), *map(str, SIMBRIEF_SOURCES), str(PERF_SOURCES[0]), *EFB_CHARTS_MAC, "-lcurl", "-lm",
         "-o", str(efb_test_binary)])
    efb_result = run([str(efb_test_binary), str(output)]).strip()
    # The failures: one table for the plugin, the page's list is written from it
    run([_sys.executable, str(HERE.parent.parent / "tools/build_failures_list.py"), "--check"])
    failures_binary = output / "test_failures"
    run([clang, *warnings, "-Wno-deprecated-declarations", "-DAPL=1", "-DXPLM200=1", "-DXPLM210=1", "-DXPLM300=1", "-I", str(headers),
         str(FAILURES), str(FAILURES_TEST), "-lm", "-o", str(failures_binary)])
    run([str(failures_binary)])
    # Web EFB: XPLM-free core, then the production adapter against a mock XPLM with cockpit devices.
    efb_core_binary = output / "test_efb_core"
    run([clang, *warnings, str(EFB_CORE_TEST), str(EFB_CORE), "-lm", "-o", str(efb_core_binary)])
    efb_core_result = run([str(efb_core_binary)]).strip()
    efb_flypad_binary = output / "test_efb_flypad"
    run([clang, *warnings, str(EFB_FLYPAD_TEST), "-lm", "-o", str(efb_flypad_binary)])
    efb_flypad_result = run([str(efb_flypad_binary)]).strip()
    efb_announce_binary = output / "test_efb_announce"
    run([clang, *warnings, str(EFB_ANNOUNCE_TEST), "-o", str(efb_announce_binary)])
    efb_announce_result = run([str(efb_announce_binary)]).strip().splitlines()[-1]
    efb_charts_binary = output / "test_efb_charts"
    run([clang, *warnings, str(EFB_CHARTS_TEST), *EFB_CHARTS_MAC, "-o", str(efb_charts_binary)])
    efb_charts_result = run([str(efb_charts_binary)]).strip().splitlines()[-1]
    simbrief_binary = output / "test_simbrief"
    run([clang, *warnings, str(SIMBRIEF_TEST), str(SIMBRIEF_SOURCES[0]), str(SIMBRIEF_SOURCES[1]), "-lm", "-o", str(simbrief_binary)])
    simbrief_result = run([str(simbrief_binary), str(SIMBRIEF_FIXTURE)]).strip()
    for source in (*SIMBRIEF_SOURCES, SIMBRIEF_TEST):   # gcc-only warnings must not first appear at the Windows link
        run([mingw, *warnings, "-c", str(source), "-o", str(output / (source.stem + "_win_check.o"))])
    acars_results = {}
    for name, server in ACARS_TESTS:
        run([clang, *warnings, "-DA380X_ACARS_TEST", str(HERE / f"{name}.c"), str(ACARS_NET), str(HERE / "a380x_cpdlc.c"), "-lcurl", "-lm",
             "-o", str(output / name)])
        acars_results[name] = run([_sys.executable, "-B", str(MFD_TEST_DATA / "acars" / server), str(output / name)]).strip().splitlines()[-1]
    toperf_binary = output / "test_toperf"
    run([clang, *warnings, "-I", str(HERE), str(PERF_TEST), *map(str, PERF_SOURCES), str(HERE / "a380x_fms_speeds.c"), "-lm",
         "-o", str(toperf_binary)])
    toperf_result = run([str(toperf_binary)]).strip()
    for source in (*PERF_SOURCES, PERF_TEST):
        run([mingw, *warnings, "-I", str(HERE), "-c", str(source), "-o", str(output / (source.stem + "_win_check.o"))])
    for name, sources in (("test_to_trim", ["test_to_trim.c", "a380x_wb.c"]), ("test_to_report", ["test_to_report.c"])):
        binary = output / name
        run([clang, *warnings, "-I", str(HERE), *[str(HERE / s) for s in sources], "-lm", "-o", str(binary)])
        run([str(binary)])
        run([mingw, *warnings, "-I", str(HERE), "-c", str(HERE / sources[0]), "-o", str(output / f"{name}_win_check.o")])
    for source in (EFB_CORE, EFB_CORE_TEST, EFB_FLYPAD_TEST, EFB_CHARTS):   # gcc-only warnings must not first appear at the Windows link
        run([mingw, *warnings, "-c", str(source), "-o", str(output / (source.stem + "_win_check.o"))])
    run([mingw, *warnings, "-Wno-deprecated-declarations", "-DIBM=1", "-DXPLM200=1", "-DXPLM210=1", "-DXPLM300=1",
         "-DXPLM400=1", "-DXPLM410=1", "-I", str(headers), "-c", str(EFB), "-o", str(output / "a380x_efb_win_check.o")])
    efb_adapter_binary = output / "test_efb_adapter"
    # A380X_NET_OFFLINE: the checks' web answers are files in their own folder, never the internet
    run([clang, *warnings, "-Wno-deprecated-declarations", "-DAPL=1", "-DA380X_NET_OFFLINE", "-I", str(headers), str(EFB_ADAPTER_TEST),
         str(CORE), str(EFB_CORE), *map(str, SIMBRIEF_SOURCES), str(PERF_SOURCES[0]), *EFB_CHARTS_MAC, "-lcurl", "-lm", "-o", str(efb_adapter_binary)])
    efb_checks = output / "efb-checks"
    efb_checks.mkdir()
    efb_adapter_result = run([str(efb_adapter_binary), str(efb_checks)]).strip().splitlines()[-1]
    efb_contracts = run([str(efb_adapter_binary), "--contracts"]).splitlines()
    # Situations, while the page is looked at below. The functions of X-Plane that the make-believe one does not have do nothing.
    unused = output / "xplm_unused.c"
    unused.write_text("".join(f"__attribute__((weak)) long {name}(void) {{ return 0; }}\n" for name in sorted({
        name for path in headers.glob("*.h") for name in re.findall(r"^XPLM_API\s+[\w\s*]*?\b(XPLM\w+)\s*\(", path.read_text(errors="replace"), re.M)})))
    test_flags = [clang, *PORTABLE, "-std=gnu11", "-w", "-O0", "-DAPL=1", *(f"-DXPLM{version}=1" for version in (200, 210, 300, 301, 400, 410)),
                  "-DA380X_XPAP_DEFAULT=0", "-DA380X_XPAP_DATAREF=1", "-DA380X_XPKIT=1", "-DA380X_NET_OFFLINE", *mfd_page_flags, "-I", str(headers)]
    afs = HERE.parent / "afs"
    situation_afs = output / "situation_afs.o"
    run([*test_flags, *(f"-DXPlugin{entry}=afs_XPlugin{entry}" for entry in ("Start", "Stop", "Enable", "Disable", "ReceiveMessage")),
         "-c", str(afs / "afs_plugin.c"), "-o", str(situation_afs)])
    situation_binary, situation_files = output / "test_situation_plugin", output / "situation-files"
    situation_files.mkdir()
    left_out = {PLUGIN, *(HERE / f"a380x_mfd_page_{name}.c" for name in missing_pages)}
    run([*test_flags, str(SITUATION_TEST), *(str(p) for p in sorted(HERE.glob("a380x_*.c")) if p not in left_out),
         *(str(p) for p in sorted(afs.glob("afs_*.c")) if p.name != "afs_plugin.c"), str(situation_afs), str(unused), *mac_laws, "-lc++", "-lcurl",
         *(word for name in ("OpenGL", "IOSurface", "CoreFoundation", "CoreGraphics", "ImageIO") for word in ("-framework", name)),
         "-o", str(situation_binary)])
    situation_test = beside([str(situation_binary), str(situation_files), str(MFD_TEST_DATA / "navdata"), str(args.datarefs or "-")])
    restart_root = output / "situation-restart"                    # the finished plugin finds its X-Plane where the real one has it
    restart_xplane = restart_root / "Resources/plugins/XPLM.framework/XPLM"
    restart_host = restart_root / "a/b/c/host"
    for path in (restart_xplane, restart_host):
        path.parent.mkdir(parents=True)
    run([*test_flags, "-dynamiclib", "-install_name", "@executable_path/../../../Resources/plugins/XPLM.framework/XPLM",
         str(SITUATION_RESTART_TEST), str(unused), "-framework", "OpenGL", "-o", str(restart_xplane)])
    run([*test_flags, "-DSITUATION_HOST", str(SITUATION_RESTART_TEST), str(restart_xplane), "-o", str(restart_host)])
    restart_test = beside([str(restart_host), str(mac_halves[platform.machine()]), str(restart_root), str(MFD_TEST_DATA / "navdata")])
    situation_tables_test = beside([_sys.executable, "-B", str(SITUATION_TABLES_TEST)])
    # The page itself, on both tablets: every page opens, shows the aircraft's values and logs no error
    _sys.path.insert(0, str(HERE.parent.parent / "tools"))
    from package_xp_kit_cockpit import package_efb
    efb_page = output / "efb-page"
    package_efb(efb_page)
    efb_session = output / "efb_session"
    run([clang, "-fobjc-arc", "-Wall", "-framework", "Cocoa", "-framework", "WebKit", str(EFB_SESSION), "-o", str(efb_session)])
    (efb_page / "prefs").mkdir()
    run([str(efb_session), str(efb_page / "efb.html"), str(efb_adapter_binary), str(efb_page / "prefs"), str(EFB_PAGE_CHECK),
         str(output / "efb-previews")])
    efb_page_result = "every page opened on both tablets without an error"
    from avionics_provider import SITUATION_COMMANDS
    if re.findall(r'\{"(a380x/xp12/situation/\w+)", "', (HERE / "a380x_situation_ui.inc").read_text()) != list(SITUATION_COMMANDS):
        raise RuntimeError("The commands of the situations disagree with tools/avionics_provider.py")
    situations = {"tables": tables.stdout.strip().splitlines(), "tables_test_result": situation_tables_test.result().strip(),
                  "whole_plugin_test_result": situation_test.result().strip().splitlines(),
                  "restart_test_result": restart_test.result().strip().splitlines(), "commands": list(SITUATION_COMMANDS),
                  "behaviour": "docs/SITUATIONS.md", "simulator_tested": False}
    for folder in (situation_files, restart_root):
        shutil.rmtree(folder)
    adapter_test_binary = output / "test_fcu_adapter"
    run([clang, *warnings, "-DAPL=1", "-DXPLM200=1", "-DXPLM300=1", "-I", str(headers), str(ADAPTER_TEST), str(GUIDANCE), str(HERE / "a380x_fms_speeds.c"), str(CORE),
         *mac_laws, "-lc++", "-lm", "-o", str(adapter_test_binary)])
    adapter_result = run([str(adapter_test_binary)]).strip()
    fcu_mechanical_results = {}
    for source in (FCU_MOTION_TEST, FCU_LIGHT_TEST, CONTROL_MOTION_TEST, ENG_FAN_TEST, WING_FLEX_TEST, ENG_WOBBLE_TEST, GL_BATCH_TEST, JSON_NUMBER_TEST, FRAME_LOAD_TEST, HYD_TEST):
        binary = output / source.stem
        run([clang, *warnings, str(source), "-lm", "-o", str(binary)])
        fcu_mechanical_results[source.stem] = run([str(binary)]).strip()
    control_lifecycle_binary = output / "test_control_lifecycle"
    run([clang, *warnings, "-DAPL=1", "-DXPLM200=1", "-I", str(headers),
         str(CONTROL_LIFECYCLE_TEST), "-lm", "-o", str(control_lifecycle_binary)])
    control_lifecycle_result = run([str(control_lifecycle_binary)]).strip()
    clock_render_binary = output / "test_clock_render"
    run([clang, *warnings, str(CLOCK_RENDER_TEST), "-o", str(clock_render_binary)])
    clock_render_result = run([str(clock_render_binary), str(output / "clock.svg")]).strip()
    efis_test_binary = output / "test_efis"
    run([clang, *warnings, "-DAPL=1", "-DXPLM200=1", "-DXPLM300=1", "-I", str(headers),
         str(EFIS_TEST), "-lm", "-o", str(efis_test_binary)])
    efis_result = run([str(efis_test_binary)]).strip()
    efis_contracts = run([str(efis_test_binary), "--contracts"]).splitlines()
    nd_test_binary = output / "test_efis_nd"
    run([clang, *warnings, str(EFIS_ND_TEST), "-lm", "-o", str(nd_test_binary)])
    nd_result = run([str(nd_test_binary)]).strip()
    airport_test_binary = output / "test_efis_airport"
    run([clang, *warnings, str(EFIS_AIRPORT_TEST), "-lm", "-o", str(airport_test_binary)])
    airport_result = run([str(airport_test_binary)]).strip()
    # TERRAIN on ND: core (also gcc -Werror), adapter + native drawing, web states/previews, JS layer, page patch.
    terrain_binary = output / "test_terrain"
    run([clang, *warnings, str(TERRAIN_TEST), "-lm", "-o", str(terrain_binary)])
    terrain_lines = run([str(terrain_binary)]).strip().splitlines()
    run([mingw, *warnings, "-c", str(TERRAIN_TEST), "-o", str(output / "test_terrain_win_check.o")])
    taws_binary = output / "test_taws"
    run([clang, *warnings, str(TAWS_TEST), "-lm", "-o", str(taws_binary)])
    taws_lines = run([str(taws_binary)]).strip().splitlines()
    run([mingw, *warnings, "-c", str(TAWS_TEST), "-o", str(output / "test_taws_win_check.o")])
    terrain_adapter_binary = output / "test_terrain_adapter"
    run([clang, *warnings, "-Wno-deprecated-declarations", "-DAPL=1", "-DXPLM200=1", "-DXPLM210=1", "-DXPLM300=1",
         "-DXPLM301=1", "-DXPLM400=1", "-DXPLM410=1", "-I", str(headers), str(TERRAIN_ADAPTER_TEST), "-lm",
         "-o", str(terrain_adapter_binary)])
    terrain_adapter_lines = run([str(terrain_adapter_binary)]).strip().splitlines()
    terrain_dir = output / "nd-terrain"
    terrain_dir.mkdir()
    for scenario in TERRAIN_SCENARIOS:
        run([str(terrain_adapter_binary), "--json", scenario, str(terrain_dir / f"{scenario}.json")])
        pam = terrain_dir / f"{scenario}-native.pam"
        run([str(terrain_adapter_binary), "--capture", scenario, str(pam)])
        try:
            from PIL import Image
            raw = pam.read_bytes()
            end = raw.index(b"ENDHDR\n") + 7
            header = dict(line.split(b" ", 1) for line in raw[:end].split(b"\n")[1:-2])
            size = (int(header[b"WIDTH"]), int(header[b"HEIGHT"]))
            image = Image.frombytes("RGBA", size, raw[end:end + size[0] * size[1] * 4])
            flat = Image.new("RGBA", size, (0, 0, 0, 255)); flat.alpha_composite(image)
            flat.convert("RGB").save(pam.with_suffix(".png"), optimize=True)
            pam.unlink()
        except ImportError:
            pass
    terrain_previews = [{"file": f"nd-terrain/{p.name}", "sha256": digest(p)}
                        for p in sorted(terrain_dir.iterdir()) if p.is_file() and not p.name.startswith("._")]
    terrain_layer_result = None
    if JSC.exists():
        terrain_layer_result = run([str(JSC), str(TERRAIN_LAYER_CHECK), "--", str(HERE / "xp-kit/bridge.js"),
                                    str(HERE / "xp-kit-nd/native-bridge.js"), str(TERRAIN_LAYER),
                                    *[str(terrain_dir / f"{s}.json") for s in TERRAIN_SCENARIOS]]).strip().splitlines()[-1]
        if not terrain_layer_result.startswith("TERRAIN LAYER OK"):
            raise RuntimeError("ND terrain layer check failed: " + terrain_layer_result)
    patch_test = subprocess.run([_sys.executable, "-m", "unittest", "discover", "-s", str(TERRAIN_PATCH_TEST.parent),
                                 "-p", TERRAIN_PATCH_TEST.name], text=True, capture_output=True)
    commands.append({"argv": patch_test.args, "stdout": patch_test.stdout, "stderr": patch_test.stderr,
                     "returncode": patch_test.returncode})
    if patch_test.returncode:
        raise RuntimeError("ND page terrain patch tests failed:\n" + patch_test.stdout + patch_test.stderr)
    terrain_patch_result = patch_test.stderr.strip().splitlines()[-1]
    pfd_patch_test = subprocess.run([_sys.executable, "-m", "unittest", "discover", "-s", str(PFD_PATCH_TEST.parent),
                                     "-p", PFD_PATCH_TEST.name], text=True, capture_output=True)
    commands.append({"argv": pfd_patch_test.args, "stdout": pfd_patch_test.stdout, "stderr": pfd_patch_test.stderr,
                     "returncode": pfd_patch_test.returncode})
    if pfd_patch_test.returncode:
        raise RuntimeError("PFD page animation clock patch tests failed:\n" + pfd_patch_test.stdout + pfd_patch_test.stderr)
    pfd_patch_result = pfd_patch_test.stderr.strip().splitlines()[-1]
    contracts = run([str(adapter_test_binary), "--contracts"]).splitlines()

    # ---- MFD / FMS core: objects once (host arch, no XPLM include path = proves XPLM-free) ----
    mfd_objects = []
    mfd_object_dir = output / "mfd-objects"
    mfd_object_dir.mkdir()
    for source in MFD_SOURCES:
        obj = mfd_object_dir / (source.stem + ".o")
        run([clang, *warnings, *mfd_page_flags, "-c", str(source), "-o", str(obj)])
        mfd_objects.append(str(obj))
    for source in MFD_SOURCES:   # gcc-only warnings must not first appear at the Windows link
        run([mingw, *warnings, *mfd_page_flags, "-c", str(source), "-o", str(mfd_object_dir / (source.stem + "_win.o"))])
    mfd_previews_root = output / "mfd-previews"
    mfd_test_results = {}
    mfd_previews = []
    for name, kind in [*MFD_TESTS, *mfd_optional_tests]:
        binary = output / name
        run([clang, *warnings, *mfd_page_flags, str(HERE / f"{name}.c"), *mfd_objects, "-lm", "-o", str(binary)])
        argv = [str(binary)]
        if kind == "navdata":
            argv.append(str(MFD_TEST_DATA / "navdata"))
        elif kind == "render":
            preview_dir = mfd_previews_root / name
            preview_dir.mkdir(parents=True)
            argv.append(str(preview_dir))
        lines = run(argv).strip().splitlines()
        mfd_test_results[name] = lines[-1] if lines else ""
        if kind == "render":
            mfd_previews.extend({"file": f"{name}/{p.name}", "sha256": digest(p)}
                                for p in sorted(preview_dir.iterdir()) if p.is_file() and not p.name.startswith("._"))
    fmgc_flight_binary = output / "test_fmgc_flight"
    fmgc_core_objects = [obj for obj in mfd_objects if Path(obj).stem in (
        "a380x_fms", "a380x_fms_speeds", "a380x_fms_messages", "a380x_mfd_formats", "a380x_fms_fpln",
        "a380x_navdata", "a380x_fmgc_guidance")]
    run([clang, *warnings, str(FMGC_FLIGHT_TEST), str(CORE), str(GUIDANCE), *fmgc_core_objects, *mac_laws,
         "-lc++", "-lm", "-o", str(fmgc_flight_binary)])
    xplane_root = args.datarefs.resolve().parents[2] if args.datarefs else Path("/nonexistent")
    pwp_fixture_dir = output / "nd-pwp"
    pwp_fixture_dir.mkdir()
    fmgc_flight_output = run([str(fmgc_flight_binary), str(xplane_root), str(output / "fmgc-flight.csv"), str(pwp_fixture_dir)])
    (output / "fmgc-flight.txt").write_text(fmgc_flight_output)
    fmgc_flight_result = fmgc_flight_output.strip().splitlines()[-1]
    simbrief_uplink_binary = output / "test_simbrief_uplink"
    run([clang, *warnings, "-I", str(HERE), str(SIMBRIEF_UPLINK_TEST), str(SIMBRIEF_SOURCES[0]), str(SIMBRIEF_SOURCES[1]),
         *fmgc_core_objects, "-lm", "-o", str(simbrief_uplink_binary)])
    simbrief_uplink_result = run([str(simbrief_uplink_binary), str(xplane_root), str(SIMBRIEF_FIXTURE)]).strip().splitlines()[-1]
    pwp_fixtures = sorted(pwp_fixture_dir.glob("pwp-*.json"))
    pwp_layer_result = None
    if JSC.exists() and pwp_fixtures:
        pwp_layer_result = run([str(JSC), str(PWP_LAYER_CHECK), "--", str(HERE / "xp-kit/bridge.js"),
                                str(HERE / "xp-kit-nd/native-bridge.js"), str(TERRAIN_LAYER), str(PWP_LAYER),
                                *[str(p) for p in pwp_fixtures]]).strip().splitlines()[-1]
        if not pwp_layer_result.startswith("PWP LAYER OK"):
            raise RuntimeError("ND pseudo-waypoint layer check failed: " + pwp_layer_result)
    mfd_adapter_binary = output / "test_mfd_adapter"
    run([clang, *warnings, "-Wno-deprecated-declarations", "-DAPL=1", "-DXPLM200=1", "-DXPLM210=1",
         "-DXPLM300=1", "-DXPLM301=1", "-DXPLM400=1", "-DXPLM410=1", *mfd_page_flags, "-I", str(headers),
         str(MFD_ADAPTER_TEST), *mfd_objects, "-lm", "-o", str(mfd_adapter_binary)])
    mfd_adapter_result = run([str(mfd_adapter_binary)]).strip()
    mfd_contracts = run([str(mfd_adapter_binary), "--contracts"]).splitlines()
    fms_adapter_binary = output / "test_fms_adapter"
    run([clang, *warnings, "-Wno-deprecated-declarations", "-DAPL=1", "-DXPLM200=1", "-DXPLM210=1",
         "-DXPLM300=1", "-DXPLM301=1", "-DXPLM400=1", "-DXPLM410=1", *mfd_page_flags, "-I", str(headers),
         str(FMS_ADAPTER_TEST), str(EFB_CORE), str(SIMBRIEF_SOURCES[0]), *mfd_objects, "-lm", "-o", str(fms_adapter_binary)])
    fms_adapter_result = run([str(fms_adapter_binary), str(output / "fms-adapter"), str(xplane_root)]).strip().splitlines()[-1]
    nd_data_binary = output / "test_xpkit_nd_data"
    run([clang, *warnings, "-Wno-unused-function", "-Wno-deprecated-declarations", "-DAPL=1", "-DXPLM200=1", "-DXPLM210=1",
         "-DXPLM300=1", "-DXPLM301=1", "-DXPLM400=1", "-DXPLM410=1", *mfd_page_flags, "-I", str(headers),
         str(ND_DATA_TEST), str(EFB_CORE), str(SIMBRIEF_SOURCES[0]), *mfd_objects, "-lm", "-o", str(nd_data_binary)])
    nd_states = output / "nd-flight-plan"
    nd_data_result = run([str(nd_data_binary), str(nd_states)]).strip().splitlines()[-1]
    fpln_layer_results = []
    for side in ("1", "2") if JSC.exists() else ():
        fpln_layer_results.append(run([str(JSC), str(FPLN_LAYER_CHECK), "--", side, str(nd_states), str(HERE / "xp-kit/bridge.js"),
                                       str(HERE / "xp-kit-nd/native-bridge.js"), *map(str, FPLN_CHECK_LAYERS)]).strip().splitlines()[-1])
        if not fpln_layer_results[-1].startswith("FLIGHT PLAN LAYER OK"):
            raise RuntimeError("ND flight plan layer check failed: " + fpln_layer_results[-1])
    sd_adapter_binary = output / "test_sd_adapter"
    run([clang, *warnings, "-Wno-deprecated-declarations", "-DAPL=1", "-DXPLM200=1", "-DXPLM210=1",
         "-DXPLM300=1", "-DXPLM301=1", "-DXPLM400=1", "-DXPLM410=1", *mfd_page_flags, "-I", str(headers),
         str(SD_ADAPTER_TEST), *mfd_objects, "-lm", "-o", str(sd_adapter_binary)])
    sd_adapter_result = run([str(sd_adapter_binary)]).strip()
    sd_contracts = run([str(sd_adapter_binary), "--contracts"]).splitlines()
    sd_data_flags = ["-Wno-deprecated-declarations", "-DXPLM200=1", "-DXPLM210=1", "-DXPLM300=1", "-DXPLM301=1",
                     "-DXPLM400=1", "-DXPLM410=1", "-I", str(headers)]
    sd_data_binary = output / "test_sd_data"
    run([clang, *warnings, "-DAPL=1", *sd_data_flags, str(SD_DATA_TEST), "-lm", "-o", str(sd_data_binary)])
    sd_data_result = run([str(sd_data_binary)]).strip()
    sd_data_contracts = run([str(sd_data_binary), "--contracts"]).splitlines()
    # gcc-only warnings (format-truncation) must not first appear in a Windows xp-kit build
    run([mingw, *warnings, "-DIBM=1", "-DSDD_COMPILE_ONLY", *sd_data_flags, "-c", str(SD_DATA_TEST),
         "-o", str(output / "test_sd_data_win_check.o")])
    fms_adapter_source = "".join((HERE / name).read_text() for name in ("a380x_fms_adapter.inc", "a380x_mfd_systems_host.inc"))
    fms_raw = set(re.findall(r'FMSA_RAW\(\s*"(sim/[^"\n]+)"', fms_adapter_source))
    if not fms_raw:
        raise RuntimeError("No FMS raw-input contracts were discovered")
    fms_dataref_names = {"a380x/xp12/fms/" + name for name in
                         re.findall(r'(?<!define )FMSR(?:_I)?\(\s*([a-z0-9_]+)\s*\)', fms_adapter_source)}
    fms_dataref_names |= {"a380x/xp12/fms/" + name for name in
                          re.findall(r'FMSR_(?:AS|CTL)\(\s*"([a-z0-9_]+)"', fms_adapter_source)}
    surv_dataref_names = {"a380x/xp12/surv/" + name for name in
                          re.findall(r'(?<!define )SURVR\(\s*"([a-z0-9_]+)"', fms_adapter_source)}
    center_right_raw = {
        name
        for filename in ("a380x_clock.inc", "a380x_center_right.inc")
        for name in re.findall(r'XPLMFindDataRef\(\s*"(sim/[^"\n]+)"', (HERE / filename).read_text())
    }
    ewd_input_contracts = re.findall(r'EWD_INPUT\(\s*"([^"\n]+)"', (HERE / "a380x_ewd_data.inc").read_text())
    ewd_raw = {name for name in ewd_input_contracts if name.startswith("sim/")}
    if not ewd_raw:
        raise RuntimeError("No EWD raw-input contracts were discovered")
    isis_source = ISIS_ADAPTER.read_text()
    isis_raw = set(re.findall(r'^\s*"(sim/[^"\n]+)",?$', isis_source, re.M))
    if len(isis_raw) != 24:
        raise RuntimeError("ISIS raw-input contracts were not discovered")
    raw_inputs = sorted({line[2:] for line in [*contracts, *efis_contracts, *adirs_contracts, *elec_contracts,
                                               *elec_network_contracts, *ovhd_contracts] if line.startswith("R ")}
                        | center_right_raw | ewd_raw | fms_raw | isis_raw
                        | {line[2:] for line in lg_grvty_contracts if line.startswith("R ")}
                        | {line[2:] for line in thrust_contracts if line.startswith("R ")}
                        | {line[2:] for line in flaps_contracts if line.startswith("R ")}
                        | {line[2:] for line in speedbrake_contracts if line.startswith("R ")}
                        | {line[2:] for line in sd_contracts if line.startswith("R ")}
                        | {line[2:] for line in sd_data_contracts if line.startswith("R ")}
                        | {line[2:] for line in efb_contracts if line.startswith("R ")})
    if args.datarefs:
        raw_catalog = {line.split()[0] for line in args.datarefs.read_text().splitlines() if line.strip()}
        missing_raw = set(raw_inputs) - raw_catalog
        if missing_raw:
            raise RuntimeError(f"Missing installed raw inputs: {sorted(missing_raw)}")
    installed_commands_verified = None
    if args.datarefs and args.datarefs.with_name("Commands.txt").is_file():
        # Stock commands the L/G GRVTY adapter intercepts or issues (landing_gear_*, emer_on/off).
        commands_catalog = args.datarefs.with_name("Commands.txt")
        command_names = {line.split()[0] for line in commands_catalog.read_text(errors="replace").splitlines()
                         if line.strip()}
        missing_commands = (set(lg_grvty_stock_commands) | set(flaps_stock_commands)
                            | set(speedbrake_stock_commands)) - command_names
        if missing_commands:
            raise RuntimeError(f"Missing installed stock commands: {sorted(missing_commands)}")
        installed_commands_verified = str(commands_catalog)

    # Keep package/manipulator declarations identical to the native registry.
    import sys
    sys.path.insert(0, str(HERE.parent.parent / "tools"))
    from avionics_provider import (KCCU_COMMANDS, KCCU_DATAREFS, MFD_COMMANDS, MFD_DATAREFS, FMS_DATAREFS,
                                   MFD_DEVICES, SURV_DATAREFS, SD_COMMANDS, SD_DATAREFS, SD_DEVICES)
    from isis_cockpit_device import ISIS_COMMANDS, ISIS_DATAREFS, ISIS_DEVICES, ISIS_CHANNELS
    def isis_array(array):
        body = re.search(array + r"\[[A-Z_]*\][^=]*=\s*\{([^}]*)\}", isis_source)
        return tuple(re.findall(r'"([a-z0-9_/.]+)"', body.group(1))) if body else ()
    def isis_names(array):
        return tuple(prefix + name for prefix in isis_array("isis_unit_prefixes") for name in isis_array(array))
    if (isis_names("isis_command_names") != ISIS_COMMANDS or isis_names("isis_ref_names") != ISIS_DATAREFS
            or isis_array("isis_device_ids") != ISIS_DEVICES):
        raise RuntimeError("ISIS native registry disagrees with cockpit provider contract")
    if ({line[2:] for line in sd_contracts if line.startswith("C ")} != set(SD_COMMANDS)
            or {line[2:] for line in sd_contracts if line.startswith("D ")} != set(SD_DATAREFS)
            or {line[2:] for line in sd_contracts if line.startswith("V ")} != set(SD_DEVICES)):
        raise RuntimeError("ECAM SD native registry disagrees with cockpit provider contract")
    sd_geometry = None
    eng_button_geometry = None
    if args.ecam_source:
        from sd_cockpit_device import controls_patch
        source = args.ecam_source.resolve()
        patch = output / "sd-controls.obj"
        patch.write_text(controls_patch(source))
        sd_geometry = {"source": str(source), "source_sha256": digest(source),
                       "controls_patch": patch.name, "controls_sha256": digest(patch)}
        if args.eng_button:
            from ecam_button_geometry import prepare_eng_geometry
            aircraft=HERE.parent.parent/'output/A380X-XP12'
            changes,eng_button_geometry=prepare_eng_geometry(source,aircraft)
            rows=[]
            for relative,encoded in changes.items():
                staged=output/'eng-button'/relative
                staged.parent.mkdir(parents=True,exist_ok=True)
                staged.write_text(encoded)
                rows.append({'path':relative,'file':str(staged.relative_to(output)),
                             'base_sha256':digest(aircraft/relative),'sha256':digest(staged)})
            eng_button_geometry['files']=rows
            eng_button_geometry['textures']=[{'path':eng_button_geometry[key],
                'sha256':digest(aircraft/eng_button_geometry[key])}
                for key in ('selection_atlas','selection_atlas_lit')]
            eng_button_geometry['source_sha256']=digest(source)
            eng_button_geometry['press_seconds']=.10
            eng_button_geometry['return_seconds']=.15
    from avionics_provider import ADIRS_COMMANDS, ADIRS_DATAREFS, CENTER_RIGHT_COMMANDS, CENTER_RIGHT_DATAREFS, CLOCK_COMMANDS, CLOCK_DATAREFS, COCKPIT_DOOR_COMMANDS, COCKPIT_DOOR_DATAREFS, EFIS_COMMANDS, EFIS_DATAREFS, DU_COMMANDS, DU_DATAREFS, FCU_COMMANDS, FCU_DATAREFS, FCU_MOTION_DATAREFS, FCU_LIGHT_DATAREFS, PFD_DATAREFS
    if ({line[2:] for line in adirs_contracts if line.startswith("C ")} | {"a380x/xp12/adirs/window_toggle"} != set(ADIRS_COMMANDS)
            or {line[2:] for line in adirs_contracts if line.startswith("D ")} != set(ADIRS_DATAREFS)):
        raise RuntimeError("ADIRS registry disagrees with cockpit provider contract")
    from avionics_provider import GRVTY_COMMANDS, GRVTY_DATAREFS, THRUST_COMMANDS, THRUST_DATAREFS, FILES as PROVIDER_FILES
    if ([line[2:] for line in thrust_contracts if line.startswith("C ")] != list(THRUST_COMMANDS)
            or [line[2:] for line in thrust_contracts if line.startswith("D ")] != list(THRUST_DATAREFS)):
        raise RuntimeError("Thrust-lever native registry disagrees with tools/avionics_provider.py")
    if not any(source.endswith(DETENT_CLICK.name) for source, _ in PROVIDER_FILES):
        raise RuntimeError("The thrust detent click is not packaged by tools/avionics_provider.py FILES")
    if ([line[2:] for line in lg_grvty_contracts if line.startswith("C ")] != list(GRVTY_COMMANDS)
            or [line[2:] for line in lg_grvty_contracts if line.startswith("D ")] != list(GRVTY_DATAREFS)):
        raise RuntimeError("L/G GRVTY native registry disagrees with tools/avionics_provider.py")
    from avionics_provider import FLAPS_COMMANDS, FLAPS_DATAREFS
    if ([line[2:] for line in flaps_contracts if line.startswith("C ")] != list(FLAPS_COMMANDS)
            or [line[2:] for line in flaps_contracts if line.startswith("D ")] != list(FLAPS_DATAREFS)):
        raise RuntimeError("FLAPS native registry disagrees with tools/avionics_provider.py")
    from avionics_provider import SPEEDBRAKE_COMMANDS, SPEEDBRAKE_DATAREFS
    if ([line[2:] for line in speedbrake_contracts if line.startswith("C ")] != list(SPEEDBRAKE_COMMANDS)
            or [line[2:] for line in speedbrake_contracts if line.startswith("D ")] != list(SPEEDBRAKE_DATAREFS)):
        raise RuntimeError("SPEED BRAKE native registry disagrees with tools/avionics_provider.py")
    from avionics_provider import FCTL_COMMANDS, FCTL_DATAREFS
    if ([line[2:] for line in fctl_contracts if line.startswith("C ")] != list(FCTL_COMMANDS)
            or [line[2:] for line in fctl_contracts if line.startswith("D ")] != list(FCTL_DATAREFS)):
        raise RuntimeError("Flight-control native registry disagrees with tools/avionics_provider.py")
    from elec_panel_contract import COMMANDS as ELEC_COMMANDS, DATAREFS as ELEC_DATAREFS, SOUND_FILES as ELEC_SOUNDS
    if ({line[2:] for line in elec_contracts if line.startswith("C ")} != set(ELEC_COMMANDS)
            or {line[2:] for line in elec_contracts if line.startswith("D ")} != set(ELEC_DATAREFS)
            or [line[2:] for line in elec_contracts if line.startswith("S ")] != list(ELEC_SOUNDS)):
        raise RuntimeError("ELEC panel native registry or sound set disagrees with tools/elec_panel_contract.py")
    from elec_system_contract import (COMMANDS as ELEC_NETWORK_COMMANDS, DATAREFS as ELEC_NETWORK_DATAREFS,
                                      INTERCEPTED_COMMANDS as ELEC_NETWORK_INTERCEPTS)
    if ([line[2:] for line in elec_network_contracts if line.startswith("C ")] != list(ELEC_NETWORK_COMMANDS)
            or [line[2:] for line in elec_network_contracts if line.startswith("D ")] != list(ELEC_NETWORK_DATAREFS)
            or [line[2:] for line in elec_network_contracts if line.startswith("I ")] != list(ELEC_NETWORK_INTERCEPTS)
            or set(ELEC_NETWORK_DATAREFS) & set(ELEC_DATAREFS)):
        raise RuntimeError("ELEC network native registry disagrees with tools/elec_system_contract.py")
    from ovhd_lamps_contract import COMMANDS as OVHD_COMMANDS, DATAREFS as OVHD_DATAREFS, emit_c_table
    if (HERE / "a380x_ovhd_lamps_table.h").read_text() != emit_c_table():
        raise RuntimeError("a380x_ovhd_lamps_table.h is stale: python3 tools/ovhd_lamps_contract.py --emit-c")
    if ([line[2:] for line in ovhd_contracts if line.startswith("C ")] != list(OVHD_COMMANDS)
            or [line[2:] for line in ovhd_contracts if line.startswith("D ")] != list(OVHD_DATAREFS)
            or set(OVHD_DATAREFS) & (set(ELEC_DATAREFS) | set(ELEC_NETWORK_DATAREFS))):
        raise RuntimeError("Overhead lamp native registry disagrees with tools/ovhd_lamps_contract.py")
    from cockpit_feedback_contract import emit_c_table as feedback_table
    if (HERE / "a380x_cockpit_feedback_table.h").read_text() != feedback_table():
        raise RuntimeError("a380x_cockpit_feedback_table.h is stale: python3 tools/cockpit_feedback_contract.py --emit-c")
    from cockpit_feedback_contract import RMP_KEYS, RMP_KNOBS
    rmp_source = (HERE / "a380x_rmp_adapter.inc").read_text()
    rmp_keys = re.findall(r'"([a-z0-9_]+)"', rmp_source.split("rmp_key_names[] = {", 1)[1].split("};", 1)[0])
    rmp_knobs = re.findall(r'"([a-z0-9_]+)"', rmp_source.split("rmp_knob_names[RMP_KNOB_COUNT] = {", 1)[1].split("};", 1)[0])
    if rmp_keys != [key for _node, key in RMP_KEYS] or rmp_knobs != [ch for _node, ch in RMP_KNOBS]:
        raise RuntimeError("RMP native key / knob names disagree with tools/cockpit_feedback_contract.py")
    adapter = (HERE / "a380x_fcu_adapter.inc").read_text()
    command_names = {"a380x/xp12/fcu/" + name for name in re.findall(r'FCUC\("([^"\n]+)"', adapter)}
    dataref_names = {"a380x/xp12/fcu/" + name for name in re.findall(r'FCUR\("([^"\n]+)"', adapter)}
    registered_commands = {line[2:] for line in contracts if line.startswith("C ")}
    registered_datarefs = {line[2:] for line in contracts if line.startswith("D ")}
    if (len(FCU_COMMANDS) != len(set(FCU_COMMANDS)) or len(FCU_DATAREFS) != len(set(FCU_DATAREFS))
            or command_names != set(FCU_COMMANDS) or dataref_names != set(FCU_DATAREFS)
            or registered_commands != command_names or registered_datarefs != dataref_names):
        raise RuntimeError("FCU native registry disagrees with cockpit provider contract")
    if ({line[2:] for line in contracts if line.startswith("M ")} != set(FCU_MOTION_DATAREFS)
            or {line[2:] for line in contracts if line.startswith("L ")} != set(FCU_LIGHT_DATAREFS)):
        raise RuntimeError("FCU motion/light registry disagrees with cockpit provider contract")
    calibration_source = HERE.parent.parent / 'config/fcu-calibration.ini'
    shutil.copyfile(calibration_source, output / 'fcu-calibration.ini')
    if ({line[2:] for line in contracts if line.startswith("P ")} != set(PFD_DATAREFS)
            or len(PFD_DATAREFS) != len(set(PFD_DATAREFS))):
        raise RuntimeError("PFD native registry disagrees with cockpit provider contract")
    if ({line[2:] for line in efis_contracts if line.startswith("C ")} != set(EFIS_COMMANDS)
            or {line[2:] for line in efis_contracts if line.startswith("D ")} != set(EFIS_DATAREFS)):
        raise RuntimeError("EFIS native registry disagrees with cockpit provider contract")
    clock = (HERE / "a380x_clock.inc").read_text()
    clock_commands = {"a380x/xp12/clock/" + name
                      for name in re.findall(r'CLOCK_CMD\("([^"\n]+)"', clock)}
    clock_datarefs = {"a380x/xp12/clock/" + name
                      for name in re.findall(r'CLOCK_REF\("([^"\n]+)"', clock)}
    if (len(CLOCK_COMMANDS) != len(set(CLOCK_COMMANDS))
            or len(CLOCK_DATAREFS) != len(set(CLOCK_DATAREFS))
            or clock_commands != set(CLOCK_COMMANDS)
            or clock_datarefs != set(CLOCK_DATAREFS)):
        raise RuntimeError("Clock native registry disagrees with cockpit provider contract")
    center_right = (HERE / "a380x_center_right.inc").read_text()
    center_right_commands = {"a380x/xp12/center_right/" + name
        for name in re.findall(r'CR_CMD\("([^"\n]+)"', center_right)}
    center_right_datarefs = {"a380x/xp12/center_right/" + name
        for name in re.findall(r'CR_REF\("([^"\n]+)"', center_right)}
    if (center_right_commands != set(CENTER_RIGHT_COMMANDS)
            or center_right_datarefs != set(CENTER_RIGHT_DATAREFS)):
        raise RuntimeError("Center-right native registry disagrees with cockpit provider contract")
    cockpit_door = (HERE / "a380x_cockpit_door.inc").read_text()
    for command in COCKPIT_DOOR_COMMANDS:
        if cockpit_door.count('XPLMCreateCommand("' + command + '"') != 1:
            raise RuntimeError("Cockpit-door native command registry disagrees with provider contract")
    for dataref in COCKPIT_DOOR_DATAREFS:
        if cockpit_door.count('XPLMRegisterDataAccessor(\n        "' + dataref + '"') != 1:
            raise RuntimeError("Cockpit-door native dataref registry disagrees with provider contract")
    du_source = (HERE / "a380x_du.inc").read_text()
    du_channels = re.findall(r'\{"(captain_[a-z_]+|first_officer_[a-z_]+)", 1\.0f', du_source)
    du_commands = {f"a380x/xp12/du/{channel}_{direction}"
                   for channel in du_channels for direction in ("up", "down")}
    du_datarefs = {f"a380x/xp12/du/{channel}" for channel in du_channels}
    if (len(du_channels) != 8 or len(du_channels) != len(set(du_channels))
            or du_commands != set(DU_COMMANDS) or du_datarefs != set(DU_DATAREFS)):
        raise RuntimeError("DU native registry disagrees with cockpit provider contract")

    if ({line[2:] for line in mfd_contracts if line.startswith("C ")} != set(KCCU_COMMANDS) | set(MFD_COMMANDS)
            or {line[2:] for line in mfd_contracts if line.startswith("D ")} != set(KCCU_DATAREFS) | set(MFD_DATAREFS)
            or {line[2:] for line in mfd_contracts if line.startswith("V ")} != {device for device, _ in MFD_DEVICES}
            or fms_dataref_names != set(FMS_DATAREFS) or len(FMS_DATAREFS) != len(set(FMS_DATAREFS))
            or surv_dataref_names != set(SURV_DATAREFS)):
        raise RuntimeError("MFD native registry disagrees with cockpit provider contract")
    from avionics_provider import EFB_COMMANDS, JETWAY_COMMANDS, JETWAY_DATAREFS, TURNAROUND_COMMANDS
    from efb_cockpit_devices import (EFB_CHANNELS, EFB_COMMANDS as EFB_DEVICE_COMMANDS, EFB_DATAREFS as EFB_DEVICE_DATAREFS,
                                     EFB_DEVICES, EFB_DEVICE_SIZE)
    if ({line[2:] for line in efb_contracts if line.startswith("C ")} != set(EFB_COMMANDS) | set(EFB_DEVICE_COMMANDS) | set(JETWAY_COMMANDS) | set(TURNAROUND_COMMANDS)
            or {line[2:] for line in efb_contracts if line.startswith("D ")}
            != set(EFB_DEVICE_DATAREFS) | {"a380x/xp12/efb/native_available"} | set(JETWAY_DATAREFS)
            or [line[2:] for line in efb_contracts if line.startswith("V ")] != list(EFB_DEVICES)):
        raise RuntimeError("EFB native registry disagrees with tools/efb_cockpit_devices.py / avionics_provider")

    run(["lipo", "-create", *map(str, mac_halves.values()), "-output", str(mac)])
    for half in mac_halves.values():
        half.unlink()
    run(["codesign", "--force", "--sign", "-", str(mac)])
    run(["codesign", "--verify", "--strict", str(mac)])
    architectures = run(["lipo", "-archs", str(mac)]).split()
    if set(architectures) != {"arm64", "x86_64"}:
        raise RuntimeError(f"Unexpected macOS architectures: {architectures}")
    for arch in architectures:
        symbols = run(["nm", "-arch", arch, "-gjU", str(mac)]).split()
        if set(symbol.removeprefix("_") for symbol in symbols) != EXPORTS:
            raise RuntimeError(f"Unexpected exported macOS symbols: {symbols}")

    xpkit_manifest = None
    nd_input_result = None
    zero_copy_result = None
    airport_reader_result = None
    if args.xpkit:
        nd_input_binary=output / "test_xpkit_nd_input"
        run([clang,*warnings,"-Wno-unused-function","-Wno-deprecated-declarations","-DAPL=1",
             "-DXPLM200=1","-DXPLM210=1","-DXPLM300=1","-DXPLM400=1","-DXPLM410=1",
             "-I",str(headers),str(HERE / "test_xpkit_nd_input.c"),"-o",str(nd_input_binary)])
        nd_input_result=run([str(nd_input_binary)]).strip()
        from package_xp_kit_cockpit import package, reuse_verified_assets
        if args.xpkit_assets:reuse_verified_assets(args.xpkit_assets,output/'xp-kit')
        else:package(output / "xp-kit")
        host = output / "A380XDisplayHost"
        run([clang, *warnings, *aircraft_version.flags(), "-fobjc-arc", "-arch", "arm64", "-arch", "x86_64",
             "-mmacosx-version-min=11.0", str(HERE / "a380x_xpkit_host.m"),
             "-framework", "Cocoa", "-framework", "WebKit", "-framework", "CoreGraphics", "-framework", "Accelerate",
             "-framework", "IOSurface", "-framework", "JavaScriptCore", "-o", str(host)])
        run(["codesign", "--force", "--sign", "-", str(host)])
        run(["codesign", "--verify", "--strict", str(host)])
        # Its reader of the airport maps against the one in Python, value by value (docs/AIRPORT_MAP_READER.md)
        airport_reader_result = run([_sys.executable, "-B", str(HERE / "test_airport_reader.py"), str(host)]).strip()
        # Protocol v9 zero-copy frames: the plugin's GL capability probe (a380x_xpkit_surface.h) in a legacy
        # CGL context, success and forced failure. The full helper run is test_xpkit_zero_copy <helper> ...
        zero_copy_binary = output / "test_xpkit_zero_copy"
        run([clang, *warnings, "-I", str(HERE), str(HERE / "test_xpkit_zero_copy.c"), str(XPKIT_SURFACE), "-framework", "OpenGL",
             "-framework", "IOSurface", "-framework", "CoreFoundation", "-o", str(zero_copy_binary)])
        zero_copy_result = run([str(zero_copy_binary), "--probe"]).strip()
        xpkit_manifest = json.loads((output / "xp-kit/manifest.json").read_text())
        xpkit_manifest["helper_sha256"] = digest(host)
        xpkit_manifest["architectures"] = run(["lipo", "-archs", str(host)]).split()

    windows_headers = run([objdump, "-p", str(windows)])
    windows_format = run([objdump, "-f", str(windows)])
    if "pei-x86-64" not in windows_format:
        raise RuntimeError("Windows plugin is not PE x86-64")
    table = windows_headers.split("[Ordinal/Name Pointer] Table", 1)
    if len(table) != 2:
        raise RuntimeError("Cannot locate Windows export names")
    names = set()
    for line in table[1].splitlines():
        if line.strip().startswith("["):
            names.add(line.split()[-1])
        elif names and line.strip():
            break
    if names != EXPORTS:
        raise RuntimeError(f"Unexpected Windows exports: {sorted(names)}")
    dlls = [line.split(":", 1)[1].strip() for line in windows_headers.splitlines()
            if "DLL Name:" in line]
    allowed = {"xplm_64.dll", "opengl32.dll", "kernel32.dll", "msvcrt.dll",
               "api-ms-win-crt-heap-l1-1-0.dll",
               "api-ms-win-crt-convert-l1-1-0.dll",
               "api-ms-win-crt-environment-l1-1-0.dll",
               "api-ms-win-crt-private-l1-1-0.dll",
               "api-ms-win-crt-runtime-l1-1-0.dll",
               "api-ms-win-crt-stdio-l1-1-0.dll",
               "api-ms-win-crt-string-l1-1-0.dll",
               "api-ms-win-crt-math-l1-1-0.dll",
               "api-ms-win-crt-time-l1-1-0.dll",
               # MFD core (2026-10-07): qsort (navdata CIFP sort) and localeconv (locale-independent
               # number formats). Same Universal CRT (ucrtbase.dll) as the API sets above; present on
               # Windows 10+ and with the UCRT redistributable. No new runtime library.
               "api-ms-win-crt-utility-l1-1-0.dll",
               "api-ms-win-crt-locale-l1-1-0.dll",
               # AFS diagnostics log (2026-11-09): rename/remove rotate Output/A380X-XP12_AFS.log. Same
               # Universal CRT (ucrtbase.dll), no new runtime library.
               "api-ms-win-crt-filesystem-l1-1-0.dll",
               # SimBrief OFP fetch (2026-11-30, a380x_simbrief_net.c): WinHTTP, a Windows system DLL since
               # Windows 2000 (System32); no redistributable.
               "winhttp.dll"}
    if not {name.lower() for name in dlls} <= allowed:
        raise RuntimeError(f"Unexpected Windows dependencies: {dlls}")
    # With a380x_portable.h in front of every C source the finished plugin calls none of the functions it replaces.
    around = {"fopen", "rename", "remove", "unlink", "_unlink", "mkdir", "_mkdir", "rmdir", "_rmdir", "access", "_access", "_stat64i32",
              "strtod", "strtof", "atof"} & {line.split()[-1] for line in windows_headers.splitlines() if line.strip()}
    if around:
        raise RuntimeError(f"The Windows plugin goes around a380x_portable.h: {sorted(around)}")

    windows_manifest = None
    if args.xpkit_windows:
        from build_windows_display_host import build as build_windows_host
        windows_manifest=build_windows_host(args.webview2_sdk,args.json_header,output/'windows-host',mingw,clang)

    compiled()
    report = {
        "format": 1,
        "version": aircraft_version.version(),
        "parts": part_results,
        "xp_kit_nd_input_test_result": nd_input_result,
        "xp_kit_zero_copy_probe_test_result": zero_copy_result,
        "xp_kit_airport_reader_test_result": airport_reader_result,
        "source_revision": "2baa2b35eadaf4c78e172ce41bbe6b40b4aeafb2",
        "logic_sources": [
            "fbw-a380x/src/systems/instruments/src/PFD/FMADefinitions.ts",
            "fbw-a380x/src/wasm/fbw_a380/src/model/A380FgOuterLoops.cpp",
            "fbw-a380x/src/wasm/fbw_a380/src/model/A380FcuComputer.cpp",
            "fbw-a380x/src/wasm/fbw_a380/src/model/A380PrimComputerFg.cpp",
            "fbw-a380x/src/systems/instruments/src/PFD/PFD.tsx",
            "fbw-a380x/src/systems/instruments/src/PFD/PFDUtils.tsx",
            "fbw-a380x/src/systems/instruments/src/PFD/AttitudeIndicatorHorizon.tsx",
            "fbw-a380x/src/systems/instruments/src/PFD/AttitudeIndicatorFixed.tsx",
            "fbw-a380x/src/systems/instruments/src/PFD/SpeedIndicator.tsx",
            "fbw-a380x/src/systems/instruments/src/PFD/AltitudeIndicator.tsx",
            "fbw-a380x/src/systems/instruments/src/PFD/HeadingIndicator.tsx",
            "fbw-a380x/src/systems/instruments/src/PFD/VerticalSpeedIndicator.tsx",
            "fbw-a380x/src/systems/instruments/src/PFD/LowerArea.tsx",
            "src/systems/systems-host/CpiomC/FlightWarningSystem/FwsFlightPhases.ts",
            "fbw-a32nx/src/systems/instruments/src/EFB/Service/TODCalculator.ts",
            "fbw-a380x/src/systems/instruments/src/EFB/Assets/Checklists/checklists.json5",
            "fbw-common/src/systems/instruments/src/EFB/Efb.tsx",
            "fbw-common/src/systems/instruments/src/EFB/Assets/Theme.css",
            "fbw-common/src/systems/instruments/src/EFB/ToolBar/ToolBar.tsx",
            "fbw-common/src/systems/instruments/src/EFB/Dashboard/Dashboard.tsx",
            "fbw-a380x/src/systems/instruments/src/EWD/EWD.tsx",
            "fbw-a380x/src/systems/instruments/src/EWD/style.scss",
            "fbw-a380x/src/systems/instruments/src/EWD/elements/EngineGauge.tsx",
            "fbw-a380x/src/systems/instruments/src/EWD/elements/ThrustGauge.tsx",
            "fbw-a380x/src/systems/instruments/src/EWD/elements/N1.tsx",
            "fbw-a380x/src/systems/instruments/src/EWD/elements/EGT.tsx",
            "fbw-a380x/src/systems/instruments/src/EWD/elements/WdMemos.tsx",
            "fbw-a380x/src/systems/instruments/src/MsfsAvionicsCommon/definitions.scss",
            "fbw-a380x/src/systems/systems-host/CpiomC/FlightWarningSystem/FwsMemos.ts",
            "fbw-a380x/src/wasm/fadec_a380x/src/Fadec/EngineControl_A380X.cpp",
            "fbw-a380x/src/systems/instruments/src/MFD/MFD.tsx",
            "fbw-a380x/src/systems/instruments/src/MFD/FMC/FlightManagementComputer.ts",
            "fbw-a380x/src/systems/instruments/src/MFD/FMC/FmcAircraftInterface.ts",
            "fbw-a380x/src/systems/instruments/src/MFD/pages/FMS",
            "fbw-a380x/src/systems/instruments/src/MFD/pages/common",
            "fbw-a380x/src/systems/instruments/src/MFD/shared",
            "fbw-common/src/systems/fmgc/src/flightplanning",
        ],
        "stock_xplane_efis_modes_consumed": True,
        "pfd_design_reference": {
            "product": "FlyByWire A380X",
            "scope": ("Original xp-kit library PFDs via aircraft-local WebKit renderer on macOS; native fallback on other platforms"
                      if args.xpkit else "open-source PFD coordinate geometry, symbology, and display algorithms translated to native OpenGL"),
            "source_revision": "2baa2b35eadaf4c78e172ce41bbe6b40b4aeafb2",
            "runtime_dependency": False,
            "imported_files": [],
        },
        "proprietary_reference": {
            "product": "FlightFactor A350",
            "scope": "observation only; not an implementation source",
            "runtime_dependency": False,
            "imported_files": [],
        },
        "display_targets": [
            "captain_pfd", "first_officer_pfd", "captain_nd", "first_officer_nd",
            "ewd", "captain_efb", "first_officer_efb", "fcu", "captain_efis", "first_officer_efis",
            "captain_mfd", "first_officer_mfd",
        ],
        "xplm_api": "XPLM410",
        "minimum_xplane": "12.1.0",
        "mock_test_result": test_result,
        "adirs_test_result": adirs_result,
        "adirs_adapter_test_result": adirs_adapter_result,
        "adirs_window_test_result": adirs_window_result,
        "adirs_commands": list(ADIRS_COMMANDS), "adirs_datarefs": list(ADIRS_DATAREFS),
        "elec_panel_test_result": elec_result,
        "elec_panel_adapter_test_result": elec_adapter_result,
        "elec_network_test_result": elec_network_result,
        "fws_test_results": fws_test_results,
        "elec_network_adapter_test_result": elec_network_adapter_result,
        "elec_network": {"commands": list(ELEC_NETWORK_COMMANDS), "datarefs": list(ELEC_NETWORK_DATAREFS),
                         "intercepted_stock_commands": list(ELEC_NETWORK_INTERCEPTS),
                         "fbw_source": "fbw-a380x/src/wasm/systems/a380_systems/src/electrical",
                         "preset_source": "fbw-a380x/src/base/flybywire-aircraft-a380-842/config/a380x/a380-842/aircraft_preset_procedures.xml",
                         "spec": "docs/ELEC_SYSTEM_SPEC.md", "behaviour": "docs/ELEC_SYSTEM.md"},
        "ovhd_lamps_test_result": ovhd_result,
        "ovhd_lamps_adapter_test_result": ovhd_adapter_result,
        "lg_grvty_test_result": lg_grvty_result,
        "rmp_test_result": rmp_result,
        "lg_grvty_adapter_test_result": lg_grvty_adapter_result,
        "lg_grvty": {"commands": list(GRVTY_COMMANDS), "datarefs": list(GRVTY_DATAREFS),
                     "raw_inputs": [line[2:] for line in lg_grvty_contracts if line.startswith("R ")],
                     "stock_commands": lg_grvty_stock_commands,
                     "installed_commands_verified": installed_commands_verified,
                     "fbw_source": ["fbw-a380x/src/base/flybywire-aircraft-a380-842/SimObjects/AirPlanes/FlyByWire_A380X/"
                                    "attachments/flybywire/Part_Interior_Cockpit/model/behaviour/mip.xml",
                                    "fbw-a380x/src/wasm/systems/a380_systems/src/hydraulic/mod.rs "
                                    "A380GravityExtension, A380GearHydraulicController",
                                    "fbw-common/src/wasm/systems/systems/src/hydraulic/landing_gear.rs",
                                    "fbw-a380x/src/systems/systems-host/CpiomC/FlightWarningSystem/"
                                    "FwsAbnormalSensed.ts 320700001"],
                     "xplane_gear_mapping": "gear_handle_down held while >= 1 turn; >= 3 turns: gear_handle_down=1 "
                                            "and sim/flight_controls/landing_gear_emer_on; below 1 turn: "
                                            "gear_handle_down = crew lever, then landing_gear_emer_off",
                     "behaviour": "docs/LG_GRVTY.md", "simulator_tested": False},
        "engine_start_test_result": engine_start_result,
        "thrust_test_result": thrust_result,
        "thrust_adapter_test_result": thrust_adapter_result,
        "thrust_levers": {"commands": list(THRUST_COMMANDS), "datarefs": list(THRUST_DATAREFS),
                          "raw_inputs": [line[2:] for line in thrust_contracts if line.startswith("R ")],
                          "fbw_source": ["fbw-a380x/src/base/flybywire-aircraft-a380-842/SimObjects/AirPlanes/FlyByWire_A380X/"
                                         "attachments/flybywire/Part_Interior_Cockpit/model/behaviour/legacy/generated/"
                                         "A32NX_Interior_Engine.xml FBW_ENGINE_Lever_Throttle_SubTemplate2",
                                         "fbw-a380x/src/wasm/fbw_a380/src/FlyByWireInterface.cpp mappingTable3d, updateFadec",
                                         "fbw-a380x/src/wasm/fbw_a380/src/model/A380FadecComputer.cpp (+ _data.cpp)",
                                         "fbw-a380x/src/wasm/fadec_a380x/src/Fadec/EngineControl_A380X.cpp updateThrustLimits",
                                         "fbw-a380x/src/wasm/fadec_a380x/src/Fadec/ThrustLimits_A380X.hpp limitN1 (FLEX)",
                                         "fbw-a380x/src/systems/instruments/src/MFD/FMC/FlightManagementComputer.ts "
                                         "initSimVars ATHR_RESET_DISABLE"],
                          "detent_click": {"file": DETENT_CLICK.name, "sha256": digest(DETENT_CLICK),
                                           "generator": {"file": "tools/build_detent_click.py",
                                                         "sha256": digest(DETENT_CLICK_GENERATOR)},
                                           "check": detent_click_check, "synthesized": True},
                          "engine_command": "FBW FADEC N1 command as the IDLE..TOGA N1 fraction of X-Plane's throttle "
                                            "(override_throttles + ENGN_thro_use) while A/THR is not active",
                          "behaviour": "docs/THRUST_LEVERS.md", "simulator_tested": False},
        "flaps_test_result": flaps_result,
        "flaps_adapter_test_result": flaps_adapter_result,
        "flaps_lever": {"commands": list(FLAPS_COMMANDS), "datarefs": list(FLAPS_DATAREFS),
                        "raw_inputs": [line[2:] for line in flaps_contracts if line.startswith("R ")],
                        "stock_commands": flaps_stock_commands,
                        "installed_commands_verified": installed_commands_verified,
                        "fbw_source": ["fbw-a380x/src/wasm/systems/a380_systems/src/hydraulic/sfcc/mod.rs "
                                       "SlatFlapControlComputer (generate_configuration, status/position words)",
                                       "fbw-a380x/src/wasm/systems/a380_systems/src/hydraulic/sfcc/flaps_channel.rs, "
                                       "slats_channel.rs (demanded FPPU angles)",
                                       "fbw-a380x/src/wasm/systems/a380_systems/src/hydraulic/mod.rs "
                                       "FLAP/SLAT_FPPU_TO_SURFACE_ANGLE_*, FlapSlatAssembly parameters",
                                       "fbw-common/src/wasm/systems/systems/src/hydraulic/flap_slat.rs FlapSlatAssembly",
                                       "fbw-common/src/wasm/systems/systems/src/hydraulic/command_sensor_unit.rs CSU",
                                       "fbw-a380x/src/wasm/fbw_a380/src/model/A380PrimComputerFctl.cpp aileron droop",
                                       "fbw-a380x/src/systems/instruments/src/PFD/LowerArea.tsx SlatsFlapsDisplay",
                                       "fbw-a380x/src/systems/shared/src/PerformanceConstants.ts VfeF1..VfeFF"],
                        "xplane_flap_mapping": "flap_handle_request_ratio = FBW FlapsConf / 6 on the seven-detent "
                                               "ACF (tools/flaps_lever_cockpit.py ACF_CHANGES)",
                        "behaviour": "docs/FLAPS_LEVER.md", "simulator_tested": False},
        "flight_controls_test_result": fctl_result,
        "flight_controls_adapter_test_result": fctl_adapter_result,
        "flight_controls": {"commands": list(FCTL_COMMANDS), "datarefs": list(FCTL_DATAREFS),
                            "raw_inputs": [line[2:] for line in fctl_contracts if line.startswith("R ")],
                            "law_source": "original port law from the published Airbus normal-law description "
                                          "(docs/FLIGHT_CONTROLS.md); not FBW PRIM code",
                            "behaviour": "docs/FLIGHT_CONTROLS.md", "simulator_tested": False},
        "autobrake_test_result": autobrake_result,
        "btv_test_result": btv_result,
        "xpkit_supervisor_test_result": supervisor_result,
        "speedbrake_test_result": speedbrake_result,
        "speedbrake_adapter_test_result": speedbrake_adapter_result,
        "speed_brake": {"commands": list(SPEEDBRAKE_COMMANDS), "datarefs": list(SPEEDBRAKE_DATAREFS),
                        "raw_inputs": [line[2:] for line in speedbrake_contracts if line.startswith("R ")],
                        "stock_commands": speedbrake_stock_commands,
                        "installed_commands_verified": installed_commands_verified,
                        "fbw_source": ["fbw-a380x/src/wasm/fbw_a380/src/model/A380PrimComputerFctl.cpp (+ _data.cpp): "
                                       "speed_brake_command_deg, inhibition latch, ground_spoilers_armed/out, "
                                       "phased_lift_dumping, spoiler_lift_active, per-panel speed brake gains",
                                       "fbw-a380x/src/wasm/fbw_a380/src/model/A380PrimComputerGeneralLogic.cpp "
                                       "flap_handle_index",
                                       "fbw-a380x/src/wasm/fbw_a380/src/SpoilersHandler.cpp, FlyByWireInterface.cpp "
                                       "(speed_brake_lever_pos = -0.05 when armed)",
                                       "fbw-a380x/src/wasm/fbw_a380/src/fcdc/Fcdc.cpp discrete word 4 bits 27/28",
                                       "Part_Interior_Cockpit/model/behaviour/legacy/generated/A32NX_Interior_Handling.xml "
                                       "FBW_HANDLING_Lever_Spoilers_Template (ARM 0 / RET 1 / 1/2 2 / FULL 3), "
                                       "A380_COCKPIT_LOD00.gltf clip lever_speed_brake"],
                        "detent_click": {"file": DETENT_CLICK.name, "reused": True},
                        "xplane_speedbrake_mapping": "speedbrake_ratio = mean FBW panel order / 45 deg in flight, "
                                                     "/ 50 deg on the ground (never -0.5); acf_autosbrkEQ 0 while driven",
                        "behaviour": "docs/SPEED_BRAKE.md", "simulator_tested": False},
        "ovhd_lamps": {"commands": list(OVHD_COMMANDS), "datarefs": list(OVHD_DATAREFS),
                       "contract": "tools/ovhd_lamps_contract.py", "behaviour": "docs/OVERHEAD_LAMPS.md",
                       "fbw_source": "Part_Interior_Cockpit/model/A380_Cockpit_Behavior.xml SEQ_POWERED, SEQ1/SEQ2 codes"},
        "elec_panel": {"commands": list(ELEC_COMMANDS), "datarefs": list(ELEC_DATAREFS), "sounds": list(ELEC_SOUNDS),
                       "sound_provenance": json.loads((HERE / "sounds/elec_sounds_provenance.json").read_text())},
        "guidance_test_result": guidance_result,
        "autoland_test_result": autoland_result,
        "autoland_bench": {"result": autoland_sim_report.splitlines()[-1], "report": "autoland-bench.txt",
                           "airframe": "simplified bench model, not the X-Plane flight model",
                           "runway": "LFBO 14R, X-Plane 12 default navdata", "simulator_tested": False},
        "aurals_test_result": aurals_result,
        "fbw_sound_test_result": fbw_sound_result,
        "fbw_sound_adapter_test_result": fbw_sound_adapter_result,
        "pfd_render_test_result": pfd_result,
        "fcu_render_test_result": fcu_render_result,
        "efb_render_test_result": efb_result,
        "efb": {"cockpit_devices": [line[2:] for line in efb_contracts if line.startswith("V ")],
                "commands": list(EFB_DEVICE_COMMANDS), "datarefs": list(EFB_DEVICE_DATAREFS),
                "device_texels": list(EFB_DEVICE_SIZE), "lighting_channels": list(EFB_CHANNELS),
                "core_test_result": efb_core_result, "adapter_test_result": efb_adapter_result,
                "flypad_test_result": efb_flypad_result, "announce_test_result": efb_announce_result,
                "charts_test_result": efb_charts_result,
                "simbrief_test_result": simbrief_result, "acars_test_results": acars_results,
                "page_check_result": efb_page_result, "page_check_engine": "macOS WebKit (tools/efb_session.m)",
                "raw_inputs": [line[2:] for line in efb_contracts if line.startswith("R ")],
                "geometry": "tools/efb_cockpit_devices.py (applied by tools/install_xp_kit_cockpit.py)",
                "design": "FlyByWire A380X flyPad (native/avionics/xp-kit-flypad)", "behaviour": "docs/EFB_DEVELOPMENT.md",
                "simulator_tested": False},
        "situations": situations,
        "fcu_adapter_test_result": adapter_result,
        "fcu_mechanical_test_results": fcu_mechanical_results,
        "control_lifecycle_test_result": control_lifecycle_result,
        "clock_render_test_result": clock_render_result,
        "efis_test_result": efis_result,
        "efis_nd_test_result": nd_result,
        "efis_airport_test_result": airport_result,
        "nd_terrain": {"core_test_result": terrain_lines[-1], "core_measurements": terrain_lines[:-1],
                       "adapter_test_result": terrain_adapter_lines[-1], "adapter_measurements": terrain_adapter_lines[:-1],
                       "web_layer_check_result": terrain_layer_result, "page_patch_test_result": terrain_patch_result,
                       "previews": terrain_previews, "behaviour": "docs/ND_TERRAIN.md",
                       "fbw_source": ["flybywiresim/simbridge@f5932323 apps/server/src/terrain/processing/gpu/rendering/navigationdisplay.ts",
                                      "flybywiresim/simbridge@f5932323 apps/server/src/terrain/processing/navigationdisplayrenderer.ts",
                                      "flybywiresim/simbridge@f5932323 apps/server/src/terrain/processing/gpu/patterns/scanlinemode.ts",
                                      "flybywiresim/aircraft@2b2612f9 fbw-common/src/systems/instruments/src/ND/TerrainMapThresholds.tsx",
                                      "flybywiresim/aircraft@2b2612f9 fbw-a380x/src/wasm/fbw_a380/src/model/A380FcuComputer.cpp (WX/TERR overlay)",
                                      "flybywiresim/aircraft@2b2612f9 fbw-a380x/src/systems/systems-host/Misc/EfisTawsBridge.ts (terrOnNd)"],
                       "colour_reference": "Honeywell MK V/MK VII EGPWS Pilot's Guide 060-4241-000 Rev H, TAD colour table",
                       "taws_lookahead": {"test_result": taws_lines[-1], "measurements": taws_lines[:-1],
                                          "references": ["Honeywell MK V/MK VII EGPWS Pilot's Guide 060-4241-000 Rev H, Terrain Look Ahead Alerting",
                                                         "EASA CS ACNS.E.TAWS.015 Table 1 / FAA TSO-C151 required terrain clearance"],
                                          "outputs": ["PULL UP loop (taws_warning), optional terrain_ahead.wav (taws_caution)",
                                                      "L:A32NX_EGPWS_ALERT_1/2_DISCRETE_WORD_1 bits 12 PULL UP / 13 TERRAIN",
                                                      "solid yellow / red threat cells on both NDs, TERR pop-up"],
                                          "pfd_animation_clock_patch_test_result": pfd_patch_result,
                                          "simulator_tested": False},
                       "simulator_tested": False},
        "ewd_data_test_result": ewd_data_result,
        "ewd_render_test_result": ewd_render_result,
        "sd_render_test_result": mfd_test_results["test_sd"],
        "sd_adapter_test_result": sd_adapter_result,
        "sd_data_test_result": sd_data_result,
        "ecam_sd": {"cockpit_devices": list(SD_DEVICES), "commands": list(SD_COMMANDS),
                    "datarefs": list(SD_DATAREFS), "pages": ["ENGINE","APU","BLEED","COND","PRESS","DOOR","ELEC AC","ELEC DC","FUEL","WHEEL","HYD","F/CTL","CB","CRUISE","STATUS","VIDEO"],
                    "native_only": True,"full_fws":False,"unavailable_inputs":"XX / amber; no preview fixtures", "geometry": sd_geometry,
                    "eng_button":eng_button_geometry},
        "isis": {"cockpit_devices": list(ISIS_DEVICES), "commands": list(ISIS_COMMANDS),
                 "datarefs": list(ISIS_DATAREFS), "lighting_channels": ISIS_CHANNELS, "texels": [1024, 1024],
                 "fbw_source": "fbw-a380x/src/systems/instruments/src/ISISlegacy",
                 "units": ["ISIS 1 (SFD at load)", "ISIS 2 (SND at load)"],
                 "raw_inputs": sorted(isis_raw), "test_result": isis_result, "previews": isis_previews,
                 "font": {"upstream_path": "fbw-a380x/src/base/flybywire-aircraft-a380-842/html_ui/Fonts/fbw-a380x/ISISFontTemporary.ttf",
                          "sha256": digest(ISIS_FONT),
                          "embedded_atlas": {"file": ISIS_FONT_HEADER.name, "sha256": digest(ISIS_FONT_HEADER)},
                          "generator": {"file": "tools/build_isis_font.py", "sha256": digest(ISIS_FONT_GENERATOR)}}},
        "ewd_input_contracts": ewd_input_contracts,
        "ewd_render_previews": [{"file": path.name, "sha256": digest(path)} for path in ewd_previews],
        "ewd_font": {
            "upstream_path": "fbw-a380x/src/fonts/FBW-Display-EIS-A380.ttf",
            "source_revision": vendor_manifest["revision"],
            "sha256": digest(EWD_FONT),
            "embedded_atlas": {"file": EWD_FONT_HEADER.name, "sha256": digest(EWD_FONT_HEADER)},
            "generator": {"file": "tools/build_ewd_font.py", "sha256": digest(EWD_FONT_GENERATOR)},
        },
        "efis_commands": list(EFIS_COMMANDS), "efis_datarefs": list(EFIS_DATAREFS),
        "mfd_ui_test_result": mfd_test_results["test_mfd_ui"],
        "mfd_formats_test_result": mfd_test_results["test_mfd_formats"],
        "fms_core_test_result": mfd_test_results["test_fms_core"],
        "fmgc_guidance_test_result": mfd_test_results["test_fmgc_guidance"],
        "fmgc_closed_loop_flight_result": fmgc_flight_result,
        "simbrief_uplink_test_result": simbrief_uplink_result,
        "toperf_test_result": toperf_result,
        "fmgc_nd_pseudo_waypoints": {
            "web_layer": {"file": "xp-kit-nd/fmgc-pwp-layer.js", "sha256": digest(PWP_LAYER)},
            "web_layer_check_result": pwp_layer_result,
            "flight_states": [{"file": f"nd-pwp/{p.name}", "sha256": digest(p)} for p in pwp_fixtures],
            "native_preview": "nd-fbw-pwp.svg",
        },
        "navdata_test_result": mfd_test_results["test_navdata"],
        "mfd_render_test_result": mfd_test_results["test_mfd_render"],
        "mfd_page_test_results": {name: mfd_test_results[name] for name, _ in mfd_optional_tests},
        "mfd_adapter_test_result": mfd_adapter_result,
        "fms_adapter_test_result": fms_adapter_result,
        "nd_flight_plan": {
            "test_result": nd_data_result,
            "web_layer": {"file": "xp-kit-nd/fpln-layer.js", "sha256": digest(FPLN_LAYER)},
            "web_layer_check_results": fpln_layer_results,
        },
        "mfd_render_previews": mfd_previews,
        "mfd_page_modules": mfd_pages,
        "mfd_missing_page_modules": missing_pages,
        "mfd_font": {
            "embedded_atlas": {"file": MFD_FONT_HEADER.name, "sha256": digest(MFD_FONT_HEADER)},
            "generator": {"file": "tools/build_mfd_font.py", "sha256": digest(MFD_FONT_GENERATOR)},
            "source_sha256": re.findall(r"SHA-256: ([0-9a-f]{64})", MFD_FONT_HEADER.read_text()[:8192]),
        },
        "kccu_commands": list(KCCU_COMMANDS), "kccu_datarefs": list(KCCU_DATAREFS),
        "mfd_commands": list(MFD_COMMANDS), "mfd_datarefs": list(MFD_DATAREFS),
        "fms_datarefs": list(FMS_DATAREFS), "surv_datarefs": list(SURV_DATAREFS),
        "cockpit_devices": [{"id": device, "name": name, "width": 768, "height": 1024}
                            for device, name in MFD_DEVICES],
        "raw_inputs": raw_inputs,
        "installed_datarefs_verified": str(args.datarefs) if args.datarefs else None,
        "fcu_commands": list(FCU_COMMANDS), "fcu_datarefs": list(FCU_DATAREFS),
        "fcu_motion_datarefs": list(FCU_MOTION_DATAREFS), "fcu_light_datarefs": list(FCU_LIGHT_DATAREFS),
        "fcu_calibration": {"file":"fcu-calibration.ini", "sha256":digest(output/'fcu-calibration.ini'),
                            "factory_ratios":"linear source-TLA mapping assumption; verify hardware detents"},
        "pfd_datarefs": list(PFD_DATAREFS),
        "imported_fbw_laws": json.loads((HERE / "vendor/fbw/manifest.json").read_text()),
        "imported_ewd_fadec": ewd_fadec_manifest,
        "simulator_tested": False,
        "xp_kit_native_pfd": xpkit_manifest,
        "xp_kit_native_windows": windows_manifest,
        "sdk_root": str(sdk),
        "sdk_inputs": [{"path": str(path.relative_to(sdk)), "sha256": digest(path)}
                       for path in [*inputs, framework, import_library]],
        "sources": [{"name": os.path.relpath(path.resolve(), HERE), "sha256": digest(path)}
                    for path in (PLUGIN, CORE, CORE_HEADER, EFB, EFB_HEADER, TEST, Path(__file__), *EXTRA_INPUTS,
                                 *mfd_page_sources, *[HERE / f"{name}.c" for name, _ in mfd_optional_tests])],
        "binaries": [
            {"file": mac.name, "sha256": digest(mac), "bytes": mac.stat().st_size,
             "architectures": architectures},
            {"file": windows.name, "sha256": digest(windows), "bytes": windows.stat().st_size,
             "architectures": ["x86_64"], "dependencies": dlls},
        ],
        "commands": commands,
    }
    text = json.dumps(report, indent=2) + "\n"
    for folder, name in ((output, "<build>"), (HERE.parent.parent, "<source>"), (sdk, "<sdk>"), (Path.home(), "~")):
        text = text.replace(json.dumps(str(folder))[1:-1], name)   # the report goes out with the aircraft
    (output / "build-report.json").write_text(text)
    print(test_result)
    print(f"Staged A380X avionics plugin: {output}")


if __name__ == "__main__":
    main()
