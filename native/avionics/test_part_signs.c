/* SPDX-License-Identifier: GPL-3.0-or-later
 * SEAT BELTS and NO MOBILE switches (a380x_signs.h): the three positions and FlyByWire's rule for the seat belt sign in AUTO.
 */
#include "a380x_signs.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    int gear;
    assert(a380x_sign_position(0) == A380X_SIGN_OFF && a380x_sign_position(1) == A380X_SIGN_AUTO && a380x_sign_position(2) == A380X_SIGN_ON);
    assert(a380x_sign_position(-1) == A380X_SIGN_OFF && a380x_sign_position(7) == A380X_SIGN_ON);
    for (gear = 0; gear < 2; ++gear) {
        /* OFF and ON are what they say, whatever the aircraft does */
        assert(!a380x_seat_belt_sign(A380X_SIGN_OFF, 90.0f, 23.0f, gear) && a380x_seat_belt_sign(A380X_SIGN_ON, 0.0f, 0.0f, gear));
        /* AUTO: never with the engines stopped */
        assert(!a380x_seat_belt_sign(A380X_SIGN_AUTO, 0.0f, 23.0f, gear) && !a380x_seat_belt_sign(A380X_SIGN_AUTO, 10.0f, 23.0f, gear));
    }
    /* a flight in AUTO: engine start at the gate, climb with slats out, clean, slats 1 on the approach, gear down */
    assert(a380x_seat_belt_sign(A380X_SIGN_AUTO, 19.0f, 0.0f, 1));
    assert(a380x_seat_belt_sign(A380X_SIGN_AUTO, 90.0f, 20.0f, 0));
    assert(!a380x_seat_belt_sign(A380X_SIGN_AUTO, 85.0f, 0.0f, 0) && !a380x_seat_belt_sign(A380X_SIGN_AUTO, 85.0f, 18.9f, 0));
    assert(a380x_seat_belt_sign(A380X_SIGN_AUTO, 40.0f, 19.0f, 0) && a380x_seat_belt_sign(A380X_SIGN_AUTO, 40.0f, 0.0f, 1));
    puts("Overhead signs: OFF, AUTO and ON, seat belt sign in AUTO passed");
    return 0;
}
