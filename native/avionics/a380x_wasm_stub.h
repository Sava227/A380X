/* SPDX-License-Identifier: GPL-3.0-or-later
 * Stand-alone builds of a single system adapter (the test_*_adapter.c programs) have no A380XWasm link: every
 * C system runs (a380x/wasm/owns = 0). The plugin itself includes a380x_wasm_owns.inc first, which defines
 * A380X_WASM_OWNS_INC and the real functions. */
#ifndef A380X_WASM_OWNS_INC
#ifndef A380X_WASM_STUB_H
#define A380X_WASM_STUB_H
#include <stdint.h>
#include "a380x_wasm_link.h"
static inline int wasm_owned(uint32_t bit) { (void)bit; return 0; }
static inline int wasm_took(uint32_t bit) { (void)bit; return 0; }
static inline int wasm_gave(uint32_t bit) { (void)bit; return 0; }
static inline int wasm_link_up(void) { return 0; }
static inline void wasm_send_lvar(const char *name, double value) { (void)name; (void)value; }
static inline void wasm_send_event(const char *name, uint32_t d0, uint32_t d1) { (void)name; (void)d0; (void)d1; }
static inline double wasm_get_lvar(const char *name, double fallback) { (void)name; return fallback; }
static inline int wasm_display_value(const char *name, double *out) { (void)name; (void)out; return 0; }
static inline void wasm_display_word(double raw, double *value, int *valid) { (void)raw; *value = 0.0; *valid = 0; }
#endif
#endif
