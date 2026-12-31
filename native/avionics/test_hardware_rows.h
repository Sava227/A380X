/* SPDX-License-Identifier: GPL-3.0-or-later
 * For the tests that run a real switch module: the direct positions of a380x_hardware.h must be where that switch really has them.
 * Each control is turned with its own two commands from the first position to the last. */
#ifndef TEST_HARDWARE_ROWS_H
#define TEST_HARDWARE_ROWS_H
#include "a380x_hardware.h"

/* How many controls of the table live in the module under test (0: none was found, the caller knows how many it wants). */
static int test_hardware_rows(void (*press)(XPLMCommandRef))
{
    int i, n, rows = 0;
    (void)a380x_hw_dial; (void)a380x_hw_commands;       /* the rest of the header is not used here */
    for (i = 0; i < (int)(sizeof(a380x_hw_selectors) / sizeof(a380x_hw_selectors[0])); ++i) {
        const A380XHwSelector *row = &a380x_hw_selectors[i];
        XPLMDataRef state = row->how == A380X_HW_TURN ? XPLMFindDataRef(row->state) : NULL;
        XPLMCommandRef down = state ? XPLMFindCommand(row->down) : NULL, up = state ? XPLMFindCommand(row->up) : NULL;
        char word[24];
        int count = 0;
        if (!down || !up) continue;
        while (a380x_hw_word(row->keys, count, 0, word, sizeof(word))) ++count;
        if (down == up) {
            int was = XPLMGetDatai(state);
            assert(count == 2 && (was == 0 || was == 1));
            press(up); assert(XPLMGetDatai(state) == !was);
            press(up); assert(XPLMGetDatai(state) == was);
        } else {
            for (n = 0; n < 8; ++n) press(down);
            for (n = 0; n < count; ++n) { assert(XPLMGetDatai(state) == n); press(up); }
            assert(XPLMGetDatai(state) == count - 1);
        }
        ++rows;
    }
    return rows;
}
#endif
