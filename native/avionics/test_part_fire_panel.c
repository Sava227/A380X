/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_fire_panel.h: red lights, squibs, bottles, the fuel left in the line and the cargo bottles. */
#include "a380x_fire_panel.h"
#include <stdio.h>

static int checks;
#define CHECK(x) do { ++checks; if (!(x)) { printf("test_part_fire_panel.c:%d: %s\n", __LINE__, #x); return 1; } } while (0)
static const double open_[4] = {1.0, 1.0, 1.0, 1.0};

static void run(A380XFirePanel *s, A380XFireIn *in, const double lp[4], double seconds)
{
    double t;
    for (t = 0.0; t < seconds - 1e-9; t += in->dt) a380x_fire_panel_update(s, in, lp);
}

static int engines(void)
{
    A380XFireIn in;
    A380XFirePanel s;
    double lp[4] = {1.0, 1.0, 1.0, 1.0};
    int a, u;
    memset(&in, 0, sizeof(in)); memset(&s, 0, sizeof(s));
    in.dt = 0.1; in.power = 1;
    for (u = 0; u < 4; ++u) in.burn_kgs[u] = 0.9;
    run(&s, &in, open_, 1.0);
    for (u = 0; u < A380X_FIRE_UNITS; ++u) CHECK(!s.red[u]);
    for (a = 0; a < A380X_FIRE_AGENTS; ++a) CHECK(!s.squib[a] && !s.disch[a]);
    in.agent_pb[2] = 1; run(&s, &in, open_, 1.0); CHECK(!s.used[2] && !a380x_fire_agent_pb(&s, 2));      /* not armed: nothing happens, it springs back */
    in.agent_pb[2] = 0;
    in.fire[1] = 1; run(&s, &in, open_, 0.1); CHECK(s.red[1] && !s.red[0] && !s.red[2] && !s.squib[2]);   /* fire: red, still not armed */
    in.released[1] = 1; run(&s, &in, open_, 0.1); CHECK(s.squib[2] && s.squib[3] && !s.squib[0] && !s.squib[8] && !s.disch[2]);
    in.agent_pb[2] = 1; run(&s, &in, open_, 0.1); CHECK(s.disch[2] && !s.disch[3] && s.squib[2] && a380x_fire_agent_pb(&s, 2));
    in.fire[1] = 0; in.agent_pb[2] = 0; run(&s, &in, open_, 0.1); CHECK(!s.red[1] && s.disch[2]);          /* the bottle stays empty */
    in.released[1] = 0; run(&s, &in, open_, 0.1); CHECK(!s.squib[2] && s.disch[2]);
    a380x_fire_panel_refill(&s); run(&s, &in, open_, 0.1); CHECK(!s.disch[2] && !s.used[2]);
    in.released[4] = 1; in.agent_pb[8] = 1; run(&s, &in, open_, 0.1); CHECK(s.disch[8] && s.squib[8] && !s.squib[7]);      /* the APU has one bottle */

    /* the line behind the closed LP valve feeds the engine for some seconds: 6 kg at 0.9 kg/s */
    memset(&s, 0, sizeof(s)); in.released[4] = in.agent_pb[8] = 0; in.released[2] = 1;
    lp[2] = 0.4; run(&s, &in, lp, 6.0); CHECK(!s.no_fuel[2]);
    run(&s, &in, lp, 1.0); CHECK(s.no_fuel[2] && !s.no_fuel[0] && !s.no_fuel[3]);
    in.released[2] = 0; run(&s, &in, lp, 0.1); CHECK(!s.no_fuel[2] && s.line_used_kg[2] == 0.0);    /* pushed in again: fuel again */
    in.released[2] = 1; in.burn_kgs[2] = 0.0; run(&s, &in, lp, 60.0); CHECK(!s.no_fuel[2]);     /* a stopped engine uses nothing */
    return 0;
}

static int test_buttons(void)
{
    A380XFireIn in;
    A380XFirePanel s;
    int a, u;
    memset(&in, 0, sizeof(in)); memset(&s, 0, sizeof(s));
    in.dt = 0.1; in.test = 1;
    run(&s, &in, open_, 0.1); CHECK(!s.red[0] && !s.squib[0] && !s.disch[0]);                   /* dark without power */
    in.power = 1; run(&s, &in, open_, 0.1);
    for (u = 0; u < A380X_FIRE_UNITS; ++u) CHECK(s.red[u]);
    for (a = 0; a < A380X_FIRE_AGENTS; ++a) CHECK(s.squib[a] && s.disch[a] && !s.used[a]);
    in.test = 0; run(&s, &in, open_, 0.1);
    for (a = 0; a < A380X_FIRE_AGENTS; ++a) CHECK(!s.squib[a] && !s.disch[a]);                   /* the test used no bottle */
    in.cargo_test = 1; run(&s, &in, open_, 0.1); CHECK(s.smoke[0] && s.smoke[1] && s.bottle[0] && s.bottle[1]);
    in.cargo_test = 0; run(&s, &in, open_, 0.1); CHECK(!s.smoke[0] && !s.smoke[1] && !s.bottle[0] && !s.bottle[1]);
    return 0;
}

static int cargo(void)
{
    A380XFireIn in;
    A380XFirePanel s;
    memset(&in, 0, sizeof(in)); memset(&s, 0, sizeof(s));
    in.dt = 0.1; in.power = 1; in.cargo_smoke[1] = 1;
    run(&s, &in, open_, 0.1); CHECK(!s.smoke[0] && s.smoke[1]);
    in.cargo_pb[1] = 1; run(&s, &in, open_, 0.1); in.cargo_pb[1] = 0; CHECK(s.cargo_used[1] && !s.cargo_used[0] && !s.bottle[0]);
    in.cargo_pb[0] = 1; run(&s, &in, open_, 1.0); CHECK(!s.cargo_used[0]);                       /* both bottles are gone to the other hold */
    run(&s, &in, open_, 60.0); CHECK(s.bottle[0] && !s.bottle[1]);
    in.dt = 1.0; run(&s, &in, open_, 4.0 * 3600.0); CHECK(s.bottle[1]);
    in.power = 0; run(&s, &in, open_, 1.0); CHECK(!s.smoke[1] && s.cargo_used[1]);
    return 0;
}

int main(void)
{
    if (engines() || test_buttons() || cargo()) return 1;
    printf("fire panel: red lights, squibs, bottles, line fuel, cargo bottles, tests, %d checks, 0 failed\n", checks);
    return 0;
}
