/* SPDX-License-Identifier: GPL-3.0-or-later
 * a380x_fws_failures.inc: alerts that follow the list of active failures (FwsInputs.failed[], a380x_failures.inc).
 * Included by a380x_fws_signals.c. The tables come from FlyByWire's FwsAbnormalSensed.ts; the item logic is ported by hand. */
typedef struct {
    unsigned *out;
    int max, n;
} FwssListOut;
typedef struct { unsigned alert; unsigned char need; int f[5]; } FwssFailAlert;   /* active when "need" of the failures f[] are */
static const FwssFailAlert fwss_fail_alerts[] = {
    {211800009u, 1, {21501}},
    {211800010u, 1, {21502}},
    {211800023u, 4, {21001, 21002, 21003, 21004}},
    {211800025u, 1, {21011}},
    {211800026u, 1, {21009}},
    {211800027u, 1, {21010}},
    {211800029u, 1, {21007}},
    {211800031u, 1, {21008}},
    {211800032u, 1, {21005}},
    {211800033u, 1, {21006}},
    {211800035u, 1, {21001, 21002, 21003, 21004}},
    {211800043u, 3, {21001, 21002, 21003, 21004}},
    {211800044u, 2, {21001, 21002, 21003, 21004}},
    {213800005u, 1, {21503}},
    {220800013u, 1, {22001}},
    {221800001u, 1, {22100}},
    {221800002u, 1, {22101}},
    {221800003u, 1, {22102}},
    {221800004u, 2, {22100, 22102}},
    {221800005u, 2, {22101, 22102}},
    {221800006u, 3, {22100, 22101, 22102}},
    {230800012u, 1, {23002}},
    {230800013u, 1, {23003}},
    {230800014u, 1, {23004}},
    {230800015u, 2, {23002, 23003}},
    {230800016u, 2, {23002, 23004}},
    {230800017u, 2, {23003, 23004}},
    {230800018u, 3, {23002, 23003, 23004}},
    {240800044u, 1, {24508}},
    {240800045u, 1, {24509}},
    {240800046u, 1, {24510}},
    {240800047u, 1, {24511}},
    {260800002u, 2, {26015, 26016}},
    {260800003u, 1, {26015}},
    {260800004u, 1, {26016}},
    {260800013u, 2, {26007, 26008}},
    {260800014u, 2, {26009, 26010}},
    {260800015u, 2, {26011, 26012}},
    {260800016u, 2, {26013, 26014}},
    {260800017u, 1, {26007}},
    {260800018u, 1, {26008}},
    {260800019u, 1, {26009}},
    {260800020u, 1, {26010}},
    {260800021u, 1, {26011}},
    {260800022u, 1, {26012}},
    {260800023u, 1, {26013}},
    {260800024u, 1, {26014}},
    {260800025u, 1, {26006}},
    {260800045u, 1, {26501}},
    {260800046u, 1, {26502}},
    {260800047u, 1, {26503}},
    {271800009u, 3, {27000, 27001, 27002}},
    {271800013u, 1, {27006}},
    {271800014u, 1, {27007}},
    {271800015u, 2, {27006, 27007}},
    {271800036u, 1, {27000}},
    {271800037u, 1, {27001}},
    {271800038u, 1, {27002}},
    {271800056u, 1, {27506}},
    {271800058u, 1, {27003}},
    {271800059u, 1, {27004}},
    {271800060u, 1, {27005}},
    {271800068u, 1, {27507}},
    {281800073u, 1, {28508}},
    {314800007u, 1, {31104}},
    {314800008u, 1, {31100}},
    {314800009u, 1, {31101}},
    {320800058u, 1, {32509}},
    {320800063u, 1, {32510, 32511, 32512, 32513, 32514}},
    {340800011u, 1, {34517}},
    {340800034u, 1, {34513}},
    {340800035u, 1, {34514}},
    {340800036u, 2, {34513, 34514}},
    {340800039u, 1, {34515, 34516}},
    {341800020u, 1, {34005}},
    {341800021u, 1, {34006}},
    {341800022u, 2, {34005, 34006}},
    {701800013u, 1, {73500}},
    {701800014u, 1, {73501}},
    {701800015u, 1, {73502}},
    {701800016u, 1, {73503}},
    {701800077u, 1, {79504}},
    {701800078u, 1, {79505}},
    {701800079u, 1, {79506}},
    {701800080u, 1, {79507}},
    {701800113u, 1, {72508}},
    {701800114u, 1, {72509}},
    {701800115u, 1, {72510}},
    {701800116u, 1, {72511}},
    {701800141u, 1, {78500}},
    {701800142u, 1, {78501}},
    {701800149u, 1, {78502}},
    {701800150u, 1, {78503}},
};
typedef struct { unsigned alert; FwsListKind kind; unsigned id; } FwssFailList;
static const FwssFailList fwss_fail_lists[] = {
    {211800009u, FWS_LIST_INOP_ALL, 210300009u},
    {211800010u, FWS_LIST_INOP_ALL, 210300010u},
    {211800023u, FWS_LIST_INOP_ALL, 210300012u},
    {211800023u, FWS_LIST_INFO, 210200001u},
    {211800025u, FWS_LIST_INOP_ALL, 210300013u},
    {211800026u, FWS_LIST_INOP_ALL, 210300014u},
    {211800027u, FWS_LIST_INOP_ALL, 210300013u},
    {211800027u, FWS_LIST_INOP_ALL, 210300015u},
    {211800029u, FWS_LIST_INOP_ALL, 210300016u},
    {211800031u, FWS_LIST_INOP_ALL, 210300017u},
    {211800031u, FWS_LIST_INOP_ALL, 210300018u},
    {211800031u, FWS_LIST_INFO, 210200002u},
    {211800031u, FWS_LIST_INFO, 210200003u},
    {211800032u, FWS_LIST_INOP_ALL, 210300019u},
    {211800032u, FWS_LIST_INOP_ALL, 210300020u},
    {211800032u, FWS_LIST_INFO, 210200001u},
    {211800033u, FWS_LIST_INOP_ALL, 210300019u},
    {211800033u, FWS_LIST_INOP_ALL, 210300020u},
    {211800033u, FWS_LIST_INFO, 210200001u},
    {211800035u, FWS_LIST_REDUND_LOSS, 210300025u},
    {211800043u, FWS_LIST_INOP_ALL, 210300027u},
    {211800043u, FWS_LIST_INFO, 210200001u},
    {211800044u, FWS_LIST_INOP_ALL, 210300026u},
    {211800044u, FWS_LIST_INFO, 210200001u},
    {213800005u, FWS_LIST_LIM_ALL, 210400003u},
    {213800005u, FWS_LIST_LIM_PFD, 210400004u},
    {221800001u, FWS_LIST_REDUND_LOSS, 221300001u},
    {221800001u, FWS_LIST_INFO, 220200001u},
    {221800002u, FWS_LIST_REDUND_LOSS, 221300002u},
    {221800002u, FWS_LIST_INFO, 220200002u},
    {221800003u, FWS_LIST_REDUND_LOSS, 221300003u},
    {221800004u, FWS_LIST_INOP_ALL, 221300004u},
    {221800005u, FWS_LIST_INOP_ALL, 221300005u},
    {221800006u, FWS_LIST_INOP_ALL, 221300006u},
    {221800006u, FWS_LIST_INOP_ALL, 340300003u},
    {221800006u, FWS_LIST_INFO, 220200003u},
    {260800002u, FWS_LIST_INOP_ALL, 260300001u},
    {260800003u, FWS_LIST_REDUND_LOSS, 260300025u},
    {260800004u, FWS_LIST_REDUND_LOSS, 260300026u},
    {260800013u, FWS_LIST_INOP_ALL, 260300010u},
    {260800014u, FWS_LIST_INOP_ALL, 260300011u},
    {260800015u, FWS_LIST_INOP_ALL, 260300012u},
    {260800016u, FWS_LIST_INOP_ALL, 260300013u},
    {260800017u, FWS_LIST_REDUND_LOSS, 260300014u},
    {260800018u, FWS_LIST_REDUND_LOSS, 260300015u},
    {260800019u, FWS_LIST_REDUND_LOSS, 260300016u},
    {260800020u, FWS_LIST_REDUND_LOSS, 260300017u},
    {260800021u, FWS_LIST_REDUND_LOSS, 260300018u},
    {260800022u, FWS_LIST_REDUND_LOSS, 260300019u},
    {260800023u, FWS_LIST_REDUND_LOSS, 260300020u},
    {260800024u, FWS_LIST_REDUND_LOSS, 260300021u},
    {260800025u, FWS_LIST_LIM_ALL, 260400002u},
    {260800025u, FWS_LIST_LIM_PFD, 260400002u},
    {271800009u, FWS_LIST_INOP_ALL, 220300007u},
    {271800009u, FWS_LIST_INOP_ALL, 220300024u},
    {271800056u, FWS_LIST_INOP_ALL, 270300004u},
    {271800058u, FWS_LIST_REDUND_LOSS, 270300005u},
    {271800058u, FWS_LIST_INFO, 270200001u},
    {271800059u, FWS_LIST_INOP_ALL, 270300002u},
    {271800059u, FWS_LIST_INFO, 270200001u},
    {271800060u, FWS_LIST_INOP_ALL, 270300003u},
    {271800060u, FWS_LIST_REDUND_LOSS, 270300006u},
    {271800060u, FWS_LIST_INFO, 270200001u},
    {271800068u, FWS_LIST_INOP_ALL, 290100007u},
    {314800008u, FWS_LIST_REDUND_LOSS, 310300002u},
    {314800009u, FWS_LIST_REDUND_LOSS, 310300003u},
    {320800058u, FWS_LIST_INOP_ALL, 320300019u},
    {341800020u, FWS_LIST_INOP_ALL, 340300039u},
    {341800021u, FWS_LIST_INOP_ALL, 340300040u},
    {341800022u, FWS_LIST_INOP_ALL, 340300044u},
    {701800141u, FWS_LIST_INOP_ALL, 700300001u},
    {701800142u, FWS_LIST_INOP_ALL, 700300002u},
    {701800149u, FWS_LIST_INOP_ALL, 700300001u},
    {701800150u, FWS_LIST_INOP_ALL, 700300002u},
};

static int fwss_failed(const FwsInputs *in, int id)
{
    int i;
    for (i = 0; i < in->n_failed && i < FWS_MAX_FAILED; i++)
        if (in->failed[i] == id)
            return 1;
    return 0;
}

/* Flight control computer i (PRIM 1-3 = 0..2, SEC 1-3 = 3..5). FwsCore: not healthy = failed or pushbutton OFF. */
static int fwss_fcc_pb(const FwsInputs *in, int i) { return i < 3 ? in->prim_pb_on[i] : in->sec_pb_on[i - 3]; }
static int fwss_fcc_bad(const FwsInputs *in, int i) { return !fwss_fcc_pb(in, i) || fwss_failed(in, 27000 + i); }
static int fwss_fcc_fault(const FwsSignals *s, int i)
{
    const FwsInputs *in = &s->in;
    int n = i % 3, p112 = s->flight_phase == 1 || s->flight_phase == 12;
    int bus = !in->elec_valid || (n == 0 ? in->dc_ess_powered : n == 1 ? in->dc2_powered : in->dc1_powered);   /* FBW: 108PH, DC 2, DC 1 */
    return !(p112 && !fwss_fcc_pb(in, i)) && fwss_fcc_bad(in, i) && bus;
}

/* sec/primNOffThenOnMemoryNode: the pushbutton was set OFF, then ON, while the fault is there */
static void fwss_update_fcc(FwsSignals *s)
{
    int i;
    for (i = 0; i < 6; i++) {
        unsigned char bit = (unsigned char)(1u << i);
        int on = fwss_fcc_pb(&s->in, i) != 0;
        if (!fwss_fcc_fault(s, i))
            s->fcc_cycled = (unsigned char)(s->fcc_cycled & ~bit);
        else if (on && !(s->fcc_pb_prev & bit))
            s->fcc_cycled = (unsigned char)(s->fcc_cycled | bit);
        s->fcc_pb_prev = (unsigned char)(on ? s->fcc_pb_prev | bit : s->fcc_pb_prev & ~bit);
    }
}

static void fwss_eval_failed(const FwsSignals *s, int index, FwsAlertEval *e)
{
    const FwsInputs *in = &s->in;
    const unsigned id = fwss_alerts[index].id;
    const int gnd = s->aircraft_on_ground, p112 = s->flight_phase == 1 || s->flight_phase == 12;
    const int p1 = fwss_fcc_bad(in, 0), p2 = fwss_fcc_bad(in, 1), p3 = fwss_fcc_bad(in, 2), all_prim = p1 && p2 && p3;
    size_t i;
    int k, n = 0;

    for (i = 0; i < sizeof fwss_fail_alerts / sizeof fwss_fail_alerts[0]; i++)
        if (fwss_fail_alerts[i].alert == id)
            break;
    if (i == sizeof fwss_fail_alerts / sizeof fwss_fail_alerts[0])
        return;
    for (k = 0; k < 5; k++)
        n += fwss_fail_alerts[i].f[k] && fwss_failed(in, fwss_fail_alerts[i].f[k]);
    ACTIVE(n >= fwss_fail_alerts[i].need);
    fwss_items_all(e, fwss_alerts[index].n_items);
    switch (id) {
    case 211800009u: case 211800010u: e->items_checked[1] = !in->pack_pb_on[id - 211800009u]; break;
    case 211800026u: e->items_checked[0] = !in->cargo_isol_pb_on[1]; break;
    case 211800029u: e->items_checked[0] = !in->cargo_isol_pb_on[0]; break;
    case 213800005u: for (k = 6; k < 12; k++) e->items_to_show[k] = 0; break;   /* FBW: manual system not available */
    case 221800004u: case 221800005u: {
        int a = fwss_failed(in, 22100), b = fwss_failed(in, 22101), c = fwss_failed(in, 22102), two = id == 221800005u;
        SH(two ? a && b : a && c, two ? b && c : a && b, 0, 1);
        CK(1, 1, 1, 0);
        break;
    }
    case 221800006u: e->items_checked[0] = 1; e->items_checked[4] = in->taws_flap_off; break;
    case 230800018u: e->items_to_show[3] = e->items_to_show[4] = 0; break;
    case 240800044u: case 240800045u: case 240800046u: case 240800047u:
        e->items_checked[0] = in->drive_disc[id - 240800044u];
        e->items_checked[1] = !in->gen_pb_on[id - 240800044u];
        break;
    case 260800025u: {
        int f = !in->fire_test_pb, g = f && gnd, fast = 0, off = 1, bat = 1;
        e->active = (unsigned char)(e->active || in->fire_test_pb);
        for (k = 0; k < 3; k++)
            fast |= (in->adr_cas_valid[k] && in->adr_cas_kt[k] > 250) || (in->adr_mach_valid[k] && in->adr_mach[k] > 0.55f);
        for (k = 0; k < 4; k++) {
            off &= !in->eng_master_on[k];
            bat &= !in->bat_pb_auto[k];
        }
        SH(f && fast, f, f, f, f, g, g, g, g, g, g, g, g, g, g, g, g, g);
        CK(0, in->gear_lever_down, 0, 0, 0, s->tla_idle_all_cache, 0, in->park_brake_set, 0, 0, off, 0, 0, !in->evac_command,
           !in->apu_master_on, bat, 0, 0);
        break;
    }
    case 271800009u:
        /* FlyByWire: FCDC word 1 bit 15. Ours: all PRIMs gone, or the law itself went to DIRECT (X-Plane does not follow its orders, or
         * another add-on holds the controls). The PFD shows the law; without this line the pilot was never told in words. */
        ACTIVE((all_prim || !in->normal_law) && !p112);
        SH(1, 1, 1, fwss_fcc_bad(in, 3) && fwss_fcc_bad(in, 4) && fwss_fcc_bad(in, 5));
        CK(0, 0, 0, 0);
        break;
    case 271800036u: case 271800037u: case 271800038u: {
        int c = (int)(id - 271800036u), cyc = (s->fcc_cycled >> c) & 1, off = !fwss_fcc_pb(in, c), two = p1 + p2 + p3 >= 2, p23 = p2 && p3 && !gnd;
        ACTIVE(fwss_fcc_fault(s, c));
        if (c == 1) {
            SH(s->phase1112_more_than_1min, 1, 1, in->dc_eha_powered, !in->dc_eha_powered, two, p23, p23, all_prim, all_prim, 1);
            CK(0, cyc, cyc, off, !off, 1, 1, 1, 1, 1, 1);
        } else {
            SH(s->phase1112_more_than_1min, 1, 1, 1, two, p23, p23, all_prim, all_prim, 1);
            CK(0, cyc, cyc, off, 1, 1, 1, 1, 1, 1);
        }
        break;
    }
    case 271800058u: case 271800059u: case 271800060u: {
        int c = 3 + (int)(id - 271800058u), cyc = (s->fcc_cycled >> c) & 1, off = !fwss_fcc_pb(in, c);
        ACTIVE(fwss_fcc_fault(s, c));
        if (c == 4) {
            SH(s->phase1112_more_than_1min, 1, 1, in->dc_eha_powered, !in->dc_eha_powered, 1);
            CK(1, cyc, cyc, off, !off, 1);
        } else {
            SH(s->phase1112_more_than_1min, 1, 1, 1, 1);
            CK(1, cyc, cyc, off, 1);
        }
        break;
    }
    case 341800020u: case 341800021u: {
        int other = fwss_failed(in, id == 341800020u ? 34006 : 34005);
        SH(!other, other, other);
        CK(0, 0, 0);
        break;
    }
    default: break;
    }
}

static void fwss_l(FwssListOut *o, unsigned id);
static void fwss_list_failed(const FwsSignals *s, unsigned id, FwsListKind k, FwssListOut *o)
{
    const FwsInputs *in = &s->in;
    size_t i;
    for (i = 0; i < sizeof fwss_fail_lists / sizeof fwss_fail_lists[0]; i++)
        if (fwss_fail_lists[i].alert == id && fwss_fail_lists[i].kind == k)
            fwss_l(o, fwss_fail_lists[i].id);
    if (id >= 271800058u && id <= 271800060u && k == FWS_LIST_INOP_ALL) {
        int s1 = fwss_fcc_bad(in, 3), s2 = fwss_fcc_bad(in, 4), s3 = fwss_fcc_bad(in, 5);
        fwss_l(o, s1 && s2 && s3 ? 290100011u : 290100001u);
        if (s1 && s3)
            fwss_l(o, 270300004u);
    }
}
