/* SPDX-License-Identifier: GPL-3.0-or-later
 * Windows, computers with two graphics cards: which one X-Plane uses, told to the display helper when it is started.
 *
 * Windows chooses a card for each program by itself. On many laptops the helper got the processor's, X-Plane the fast one, and then
 * every picture of the displays goes through main memory on X-Plane's main thread. The plugin asks OpenGL for the card (LUID) and
 * gives it to the helper in this environment variable, as "high,low" in decimal: the form that WebView2's --use-adapter-luid takes.
 * One that the user has set himself stays.
 */
#ifndef A380X_XPKIT_CARD_H
#define A380X_XPKIT_CARD_H
#include <stdint.h>
#include <wchar.h>
#define XPKIT_CARD_ENV L"A380X_XPKIT_CARD"
#define XPKIT_CARD_TEXT 32
/* card: low and high half, as OpenGL gives them. 0: none (all zero) */
static inline int xpkit_card_write(const uint32_t card[2], wchar_t text[XPKIT_CARD_TEXT])
{
    text[0] = 0;
    return (card[0] || card[1]) && swprintf(text, XPKIT_CARD_TEXT, L"%ld,%lu", (long)(int32_t)card[1], (unsigned long)card[0]) > 0;
}
/* 1: text is a card and nothing else */
static inline int xpkit_card_read(const wchar_t *text, uint32_t card[2])
{
    wchar_t again[XPKIT_CARD_TEXT], *end;
    card[0] = card[1] = 0;
    if (!text || !*text) return 0;
    card[1] = (uint32_t)wcstol(text, &end, 10);
    if (*end == L',') card[0] = (uint32_t)wcstoul(end + 1, &end, 10);
    if (xpkit_card_write(card, again) && !wcscmp(text, again)) return 1;   /* no sign, space or overflow: it goes on a command line */
    card[0] = card[1] = 0;
    return 0;
}
#endif
