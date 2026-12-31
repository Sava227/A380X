/* SPDX-License-Identifier: GPL-3.0-or-later
 * The FIRE and CARGO SMOKE panels of the A380 without X-Plane calls (docs/SWITCH_EFFECTS.md): what lights, which agent
 * bottle can be used, and what a released FIRE pushbutton takes from its engine. Generator, bleed air, hydraulics and
 * the FUEL page read the released pushbutton themselves; only the fuel that is left in the line is counted here.
 *
 * Units 0-3 are the engines, 4 the APU. Bottles: two for each engine, one for the APU, two shared by the cargo holds. */
#ifndef A380X_FIRE_PANEL_H
#define A380X_FIRE_PANEL_H
#include <string.h>

enum { A380X_FIRE_UNITS = 5, A380X_FIRE_AGENTS = 9 };      /* agents: engine 1 agent 1, 2, engine 2 agent 1, ... APU */
#define A380X_FIRE_LINE_KG 6.0                    /* fuel between the LP valve and the burner */
#define A380X_FIRE_BOTTLE1_S 60.0                 /* cargo: the first bottle is empty after a minute, */
#define A380X_FIRE_BOTTLE2_S (240.0 * 60.0)       /* the second one is metered over four hours */

typedef struct {
    double dt;
    unsigned char power, test, cargo_test;        /* power: any DC bus; FIRE TEST and CARGO SMOKE TEST held */
    unsigned char fire[A380X_FIRE_UNITS], released[A380X_FIRE_UNITS];
    unsigned char agent_pb[A380X_FIRE_AGENTS];    /* as pressed in the cockpit, 1 = in */
    unsigned char cargo_smoke[2], cargo_pb[2];    /* FWD, AFT (with the bulk hold) */
    double burn_kgs[4];
} A380XFireIn;

typedef struct {
    unsigned char used[A380X_FIRE_AGENTS], cargo_used[2];  /* discharged bottles; which hold got the cargo bottles */
    unsigned char red[A380X_FIRE_UNITS], squib[A380X_FIRE_AGENTS], disch[A380X_FIRE_AGENTS];
    unsigned char smoke[2], bottle[2], no_fuel[4];         /* bottle: BTL 1, BTL 2 empty; no_fuel: the line has run dry */
    double cargo_s, line_used_kg[4];                       /* burnt since the LP valve closed */
} A380XFirePanel;

/* New bottles. The agent pushbuttons have to come out as well, or they are used up at once. */
static inline void a380x_fire_panel_refill(A380XFirePanel *s)
{
    memset(s->used, 0, sizeof(s->used));
    s->cargo_used[0] = s->cargo_used[1] = 0;
    s->cargo_s = 0.0;
}

/* lp_open: position of the four engine LP valves (a380x_fuel_panel.h). */
static inline void a380x_fire_panel_update(A380XFirePanel *s, const A380XFireIn *in, const double lp_open[4])
{
    int a, u, k;
    for (u = 0; u < A380X_FIRE_UNITS; ++u) s->red[u] = in->power && (in->fire[u] || in->test);
    for (a = 0; a < A380X_FIRE_AGENTS; ++a) {
        int armed = in->power && in->released[a / 2];      /* agent 8 is the APU's: unit 4 */
        if (armed && in->agent_pb[a]) s->used[a] = 1;
        s->squib[a] = armed || (in->power && in->test);
        s->disch[a] = s->used[a] || (in->power && in->test);
    }
    for (k = 0; k < 2; ++k) {
        if (in->power && in->cargo_pb[k] && !s->cargo_used[0] && !s->cargo_used[1]) { s->cargo_used[k] = 1; s->cargo_s = 0.0; }
        s->smoke[k] = in->power && (in->cargo_smoke[k] || in->cargo_test);
    }
    if (s->cargo_used[0] || s->cargo_used[1]) s->cargo_s += in->dt;
    s->bottle[0] = s->cargo_s >= A380X_FIRE_BOTTLE1_S || (in->power && in->cargo_test);
    s->bottle[1] = s->cargo_s >= A380X_FIRE_BOTTLE2_S || (in->power && in->cargo_test);
    for (u = 0; u < 4; ++u) {                     /* a closed LP valve lets the engine run until the line is empty */
        if (!in->released[u] || lp_open[u] > 0.5) s->line_used_kg[u] = 0.0;
        else if (s->line_used_kg[u] < A380X_FIRE_LINE_KG && in->burn_kgs[u] > 0.0) s->line_used_kg[u] += in->burn_kgs[u] * in->dt;
        s->no_fuel[u] = s->line_used_kg[u] >= A380X_FIRE_LINE_KG;
    }
}
/* The pushbutton position the cockpit should have: it springs back while it is not armed and stays in once used. */
static inline int a380x_fire_agent_pb(const A380XFirePanel *s, int a) { return s->used[a]; }
#endif
