/* SPDX-License-Identifier: GPL-3.0-or-later
 * The link between A380XAvionics (this C plugin) and A380XWasm (FlyByWire's WASM modules, native/wasm;
 * docs/WASM_HOST.md). A380XWasm is found by its signature; requests are X-Plane plugin messages whose param
 * points at one of the structs below (synchronous, X-Plane's main thread). The Rust side mirrors this file in
 * native/wasm/crates/a380x-wasm/src/link.rs.
 *
 * Ownership: A380XWasm publishes the int dataref a380x/wasm/owns, a bitmask of the systems FlyByWire runs. Each
 * C system whose bit is set stands down (releases its X-Plane overrides, stops writing); a missing dataref (no
 * A380XWasm, or it stopped) reads 0 and every C system runs as before.
 */
#ifndef A380X_WASM_LINK_H
#define A380X_WASM_LINK_H
#include <stdint.h>

#define A380X_WASM_SIGNATURE "org.a380x.xp12.fbw-wasm"
#define A380X_WASM_OWNS_DATAREF "a380x/wasm/owns"

/* a380x/wasm/owns bits */
#define A380X_WASM_OWNS_FLIGHT_CONTROLS (1u << 0)   /* ailerons, elevator, rudder (artstab bridge) */
#define A380X_WASM_OWNS_DISPLAYS        (1u << 1)   /* PFD/ND/SD/EWD read FlyByWire's L:vars first */
#define A380X_WASM_OWNS_ENGINES         (1u << 2)   /* thrust levers -> FADEC/A/THR -> X-Plane throttles; start */
#define A380X_WASM_OWNS_AUTOPILOT       (1u << 3)   /* FCU + AP/FD/A/THR laws in fbw.wasm */
#define A380X_WASM_OWNS_FUEL            (1u << 4)   /* MSFS fuel system emulation drives X-Plane's tanks */
#define A380X_WASM_OWNS_ELECTRICS       (1u << 5)
#define A380X_WASM_OWNS_HYDRAULICS      (1u << 6)
#define A380X_WASM_OWNS_GEAR            (1u << 7)
#define A380X_WASM_OWNS_FLAPS           (1u << 8)   /* flaps, slats */
#define A380X_WASM_OWNS_SPOILERS        (1u << 9)
#define A380X_WASM_OWNS_BRAKES          (1u << 10)  /* brakes, autobrake, BTV */
#define A380X_WASM_OWNS_STEERING        (1u << 11)
#define A380X_WASM_OWNS_ADIRS           (1u << 12)
#define A380X_WASM_OWNS_PITCH_TRIM      (1u << 13)

/* Plugin messages (X-Plane: plugin-defined ids above 0x00FFFFFF). */
#define A380X_WASM_MSG_LVARS_DELTA 0x0A380F01   /* param: A380XWasmDelta* */
#define A380X_WASM_MSG_LVAR_SET    0x0A380F02   /* param: A380XWasmSet* */
#define A380X_WASM_MSG_EVENT       0x0A380F03   /* param: A380XWasmEvent* */
#define A380X_WASM_MSG_LVAR_GET    0x0A380F04   /* param: A380XWasmGet* */
#define A380X_WASM_MSG_COMMBUS     0x0A380F05   /* param: A380XWasmCommBus* */

/* L:vars changed after `cursor` (0: all), as "NAME=value\n" lines (value: shortest exact decimal) in buf.
 * On return cursor is the revision to pass next time. When cap is too small nothing is written, len is the
 * size needed and more = 1 (cursor unchanged): grow buf and ask again. */
typedef struct {
    uint32_t size;      /* sizeof(A380XWasmDelta) */
    uint32_t more;
    uint64_t cursor;
    char *buf;
    uint32_t cap;
    uint32_t len;
} A380XWasmDelta;

/* Set an L:var (registered if new), e.g. a cockpit switch: A32NX_OVHD_ELEC_BAT_1_PB_IS_AUTO = 1. */
typedef struct {
    uint32_t size;
    uint32_t reserved;
    const char *name;   /* without "L:" */
    double value;
} A380XWasmSet;

/* Fire a K: event to every module that mapped it (and to key event handlers when id != 0), e.g.
 * A32NX.FCU_AP_1_PUSH, THROTTLE1_AXIS_SET_EX1, FLAPS_SET. ex1: deliver as SIMCONNECT_RECV_EVENT_EX1. */
typedef struct {
    uint32_t size;
    uint32_t ex1;
    const char *name;
    uint32_t data[5];
} A380XWasmEvent;

/* Read an L:var: found = 0 when FlyByWire never registered it. */
typedef struct {
    uint32_t size;
    int32_t found;
    const char *name;
    double value;
} A380XWasmGet;

/* Call FlyByWire's CommBus listeners, e.g. FBW_FAILURE_UPDATE with "[24020,27000]". len counts the final NUL: their
 * C++ side rejects a message that does not end with one. */
typedef struct {
    uint32_t size;
    uint32_t len;
    const char *name;
    const char *data;
} A380XWasmCommBus;

#endif
