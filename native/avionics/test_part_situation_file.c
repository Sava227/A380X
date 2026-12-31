/* SPDX-License-Identifier: GPL-3.0-or-later
 * The situation file (docs/SITUATIONS.md): damaged files are refused as a whole, files of older and newer versions are read by
 * name, names, turns, the list, "load this next", and the disk when it is full, locked or the computer's clock jumps.
 * argument: an empty folder */
#include "a380x_situation_disk.h"
#include <signal.h>
#include <sys/resource.h>
static int bad;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); ++bad; } } while (0)
#define F(T, f, n, t, k) {#f, offsetof(T, f), sizeof(((T *)0)->f) / (n), n, t, k}

/* ---- a struct in two versions ---- */
typedef struct { double a; int b[5]; char c[12]; void *p; } Old;
typedef struct { short x; float y; } OldLeg;
typedef struct { double a; int gone; int legs_n; OldLeg leg[4]; } OldPlan;
typedef struct { double x, y; } NewLeg;                                        /* wider numbers */
typedef struct { int added; float a; int legs_n; NewLeg leg[3]; } NewPlan;     /* another order, a new field, one leg less */
static Old t = {1.5, {1, 2, 3, 4, 5}, "hello", &t};
static OldPlan old_plan;
static NewPlan new_plan;
static int old_sw[4] = {11, 12, 13, 14}, new_sw[5] = {1, 2, 3, 4, 5};          /* another order, one gone, two new */
static const char *old_key(int i) { static const char *const k[] = {"apu", "fuel", "gone", "seat"}; return k[i]; }
static const char *new_key(int i) { static const char *const k[] = {"seat", "new1", "apu", "fuel", "new2"}; return k[i]; }
static const SitField t_f[] = {F(Old, a, 1, -1, 'f'), F(Old, b, 5, -1, 'i'), F(Old, c, 12, -1, 'i'), F(Old, p, 1, -1, 'p')};
static const SitField ol_f[] = {F(OldLeg, x, 1, -1, 'i'), F(OldLeg, y, 1, -1, 'f')};
static const SitField op_f[] = {F(OldPlan, a, 1, -1, 'f'), F(OldPlan, gone, 1, -1, 'i'), F(OldPlan, legs_n, 1, -1, 'i'), F(OldPlan, leg, 4, 1, 's')};
static const SitField nl_f[] = {F(NewLeg, x, 1, -1, 'f'), F(NewLeg, y, 1, -1, 'f')};
static const SitField np_f[] = {F(NewPlan, added, 1, -1, 'i'), F(NewPlan, a, 1, -1, 'f'), F(NewPlan, legs_n, 1, -1, 'i'), F(NewPlan, leg, 3, 1, 's')};
static const SitType t_t[] = {{"T", sizeof(Old), t_f, 4}};
static const SitType op_t[] = {{"Plan", sizeof(OldPlan), op_f, 4}, {"Leg", sizeof(OldLeg), ol_f, 2}};
static const SitType np_t[] = {{"Plan", sizeof(NewPlan), np_f, 4}, {"Leg", sizeof(NewLeg), nl_f, 2}};
static const SitRoot t_r[] = {{"t", sizeof(Old), 1, 0, 's', 0}};
static const SitRoot old_r[] = {{"plan", sizeof(OldPlan), 1, 0, 's', 0}, {"sw", 4, 4, -1, 'i', old_key}};
static const SitRoot new_r[] = {{"plan", sizeof(NewPlan), 1, 0, 's', 0}, {"sw", 4, 5, -1, 'i', new_key}};
static void *t_a(int i) { return i ? NULL : &t; }
static void *old_a(int i) { return i ? (void *)old_sw : &old_plan; }
static void *new_a(int i) { return i ? (void *)new_sw : &new_plan; }
static const SitModule t_m = {"m", t_t, 1, t_r, 1, t_a}, old_m = {"v", op_t, 2, old_r, 2, old_a}, new_m = {"v", np_t, 2, new_r, 2, new_a};

static int pass(const SitModule *from, const SitModule *to, SitReport *rep, const char *leave)   /* a file of from is read by to */
{
    static unsigned char snap[512];
    SitBuf b = {0};
    SitIn in = {0};
    SitRead r;
    int ok;
    sit_snapshot(from, snap); sit_write(&b, from, snap);
    in.p = b.p; in.n = b.n;
    ok = sit_read_parse(&r, &in, "v") && in.i == in.n;
    if (ok) { sit_read_try(&r, to, rep); if (leave) sit_read_leave(&r, leave); sit_read_apply(&r, to); }
    sit_read_free(&r); free(b.p);
    return ok;
}
static void versions(void)
{
    SitReport rep;
    int i;
    for (i = 0; i < 3; ++i) { old_plan.leg[i].x = (short)(i + 1); old_plan.leg[i].y = 0.5f * i; }
    old_plan.a = 7.25; old_plan.gone = 9; old_plan.legs_n = 3; new_plan.added = 77;
    CHECK(pass(&old_m, &new_m, &rep, NULL) && rep.blocks == 2 && !rep.rejected_blocks && rep.missing_fields == 3);
    CHECK(new_plan.added == 77 && new_plan.a == 7.25f && new_plan.legs_n == 3 && new_plan.leg[2].x == 3.0 && new_plan.leg[2].y == 1.0);
    CHECK(new_sw[0] == 14 && new_sw[1] == 2 && new_sw[2] == 11 && new_sw[3] == 12 && new_sw[4] == 5);   /* new switches stay */
    old_plan.leg[3].x = 4; old_plan.legs_n = 4;                    /* more legs than there is room for: the plan stays as it is */
    CHECK(pass(&old_m, &new_m, &rep, NULL) && rep.blocks == 1 && rep.rejected_blocks == 1 && !strcmp(rep.first_rejected, "plan") && new_plan.legs_n == 3);
    new_sw[0] = 40; new_sw[2] = 10; new_plan.leg[0].x = 70000.0;   /* too big for the old version's short */
    CHECK(pass(&new_m, &old_m, &rep, NULL) && rep.rejected_blocks == 1 && old_plan.legs_n == 4);
    CHECK(old_sw[0] == 10 && old_sw[1] == 12 && old_sw[2] == 13 && old_sw[3] == 40);
    new_plan.leg[0].x = 12.0; old_sw[0] = 1;
    CHECK(pass(&new_m, &old_m, &rep, "sw") && !rep.rejected_blocks && old_plan.legs_n == 3 && old_plan.leg[0].x == 12 && old_plan.gone == 9 && old_sw[0] == 1);
}
static void container(void)
{
    static unsigned char snap[sizeof(Old)];
    SitBuf b = {0}, d = {0};
    SitSection s[SIT_MAX_SECTIONS];
    SitReport rep;
    SitRead r;
    SitIn in = {0};
    char text[512], v[32];
    unsigned char *q;
    size_t i;
    int k, n;
    sit_snapshot(&t_m, snap); sit_write(&d, &t_m, snap);
    sit_file_begin(&b, "name=TEST ONE\nfrom=LSZH\nto=WSSS\n", 2);
    sit_file_section(&b, "XPLANE", 1, "sim/a 1\n", 8); sit_file_section(&b, "AVIONICS", 1, d.p, d.n);
    sit_file_end(&b);
    n = sit_file_parse(b.p, b.n, text, sizeof text, s);
    CHECK(n == 2 && sit_text(text, "to", v, sizeof v) && !strcmp(v, "WSSS") && !sit_text(text, "nam", v, sizeof v) && !strcmp(s[1].tag, "AVIONICS"));
    memset(t.b, 0, sizeof t.b); t.a = 0.0; t.c[0] = 0;
    in.p = s[1].p; in.n = s[1].n;
    CHECK(sit_read_parse(&r, &in, "m")); sit_read_try(&r, &t_m, &rep);
    CHECK(t.a == 0.0 && rep.blocks == 1);                          /* trying changes nothing */
    sit_read_apply(&r, &t_m); sit_read_free(&r);
    CHECK(t.a == 1.5 && t.b[4] == 5 && !strcmp(t.c, "hello") && t.p == &t);
    CHECK((q = (unsigned char *)malloc(b.n)) != NULL);
    for (i = 0; i < b.n; ++i) { memcpy(q, b.p, b.n); n = sit_file_parse(q, i, text, sizeof text, s); CHECK(n < 1); }   /* cut off anywhere */
    for (i = 0; i < b.n; ++i) for (k = 0; k < 8; ++k) {            /* any bit */
        memcpy(q, b.p, b.n); q[i] ^= (unsigned char)(1u << k);
        n = sit_file_parse(q, b.n, text, sizeof text, s);
        CHECK(n < 1);
    }
    memcpy(q, b.p, b.n); q[8] = 2;
    CHECK(sit_file_parse(q, b.n, text, sizeof text, s) == SIT_NEWER);
    q[0] = 'B';
    CHECK(sit_file_parse(q, b.n, text, sizeof text, s) == SIT_NO_FILE && sit_file_parse(q, 7, text, sizeof text, s) == SIT_DAMAGED);
    free(q); free(b.p); free(d.p);
}
static void values(void)
{
    const float f[3] = {1.5f, -2.0f, 3e30f};
    const int32_t i = -7;
    const double d = 51.4775123456789;
    SitBuf b = {0};
    SitNamed v;
    size_t n;
    sit_value_put(&b, "sim/a", 'f', 3, f); sit_value_put(&b, "sim/b", 'i', 1, &i);
    sit_value_put_d(&b, "place/lat", d); sit_value_put_d(&b, "ett", NAN); sit_value_put(&b, "mfd/0", 'b', 15, "fms/data/status");
    CHECK(sit_value_find(b.p, b.n, "sim/a", &v) && v.count == 3 && !memcmp(v.p, f, 12));
    CHECK(sit_value_find(b.p, b.n, "sim/b", &v) && !memcmp(v.p, &i, 4) && sit_value_find(b.p, b.n, "mfd/0", &v) && v.count == 15);
    CHECK(sit_value_d(b.p, b.n, "place/lat", 0) == d && sit_value_d(b.p, b.n, "place/lon", 9) == 9 && sit_value_d(b.p, b.n, "sim/b", 9) == 9
        && sit_value_d(b.p, b.n, "ett", 9) == 9);
    CHECK(sit_value_find(b.p, b.n, "sim/a", &v) && sit_value_num(&v, 1, 9) == -2.0 && sit_value_num(&v, 3, 9) == 9);     /* a number, whatever its type */
    CHECK(sit_value_find(b.p, b.n, "sim/b", &v) && sit_value_num(&v, 0, 9) == -7.0 && sit_value_find(b.p, b.n, "place/lat", &v) && sit_value_num(&v, 0, 9) == d);
    CHECK(sit_value_find(b.p, b.n, "ett", &v) && sit_value_num(&v, 0, 9) == 9 && sit_value_find(b.p, b.n, "mfd/0", &v) && sit_value_num(&v, 0, 9) == 9);
    for (n = 0; n < b.n; ++n) {                                    /* cut off anywhere: nothing is read outside (address checker) */
        unsigned char *q = (unsigned char *)malloc(n + 1);
        SitIn s = {0};
        memcpy(q, b.p, n); s.p = q; s.n = n;
        while (sit_value_next(&s, &v)) ;
        free(q);
    }
    free(b.p);
}
static void names(void)
{
    static SitEntry all[200], out[SIT_LIST_MAX];
    SitEntry e;
    char o[SIT_NAME_ROOM], text[256];
    double clock_s;
    int i, n, k;
    CHECK(sit_name(" My+flight 1 ", o, 40) && !strcmp(o, "My flight 1") && sit_name("EGLL-EGCC FL350_2", o, 40));
    CHECK(!sit_name("", o, 40) && !sit_name("   ", o, 40) && !sit_name("../x", o, 40) && !sit_name("a/b", o, 40) && !sit_name("a\\b", o, 40)
        && !sit_name("a.b", o, 40) && !sit_name("C:x", o, 40));
    CHECK(!sit_name("con", o, 40) && !sit_name("LPT1", o, 40) && sit_name("CONC", o, 40) && sit_name("COMA", o, 40) && sit_name("LPT", o, 40));
    CHECK(sit_name("123456789012345678901234567890123456789", o, 40) && !sit_name("1234567890123456789012345678901234567890", o, 40));
    CHECK(sit_automatic("AUTOSAVE 3") == 1 && sit_automatic("autosave ground") == 1 && sit_automatic("Last Flight") == 1
        && sit_automatic("Before loading 2") == 2 && !sit_automatic("AUTOSAVE") && !sit_automatic("MY AUTOSAVE 1"));
    sit_entry(&e, "X", "from=EGLL\nto=OMDB\nground=0\nalt_ft=33012\nstd=1\nias_kt=285\nsaved=1\nserial=12\n");
    sit_where(&e, o, sizeof o); CHECK(!strcmp(o, "FL330") && e.serial == 12 && !strcmp(e.to, "OMDB"));
    e.std = 0; e.alt_ft = 3449; sit_where(&e, o, sizeof o); CHECK(!strcmp(o, "3400 FT"));
    e.ground = 1; sit_where(&e, o, sizeof o); CHECK(!strcmp(o, "GND"));
    /* turns: the missing one, else the oldest by its number; never the one that is being loaded */
    memset(all, 0, sizeof all);
    strcpy(all[0].name, "AUTOSAVE 1"); all[0].serial = 30; strcpy(all[1].name, "AUTOSAVE 3"); all[1].serial = 10;
    sit_turn(SIT_TURN_AUTOSAVE, all, 2, NULL, o); CHECK(!strcmp(o, "AUTOSAVE 2"));
    strcpy(all[2].name, "AUTOSAVE 2"); all[2].serial = 20;
    sit_turn(SIT_TURN_AUTOSAVE, all, 3, NULL, o); CHECK(!strcmp(o, "AUTOSAVE 3"));
    sit_turn(SIT_TURN_BEFORE, all, 3, "BEFORE LOADING", o); CHECK(!strcmp(o, "BEFORE LOADING 2"));
    strcpy(all[3].name, "BEFORE LOADING"); all[3].serial = 5; strcpy(all[4].name, "BEFORE LOADING 2"); all[4].serial = 6;
    sit_turn(SIT_TURN_BEFORE, all, 5, "BEFORE LOADING 2", o); CHECK(!strcmp(o, "BEFORE LOADING"));
    sit_turn(SIT_TURN_BEFORE, all, 5, "before loading", o); CHECK(!strcmp(o, "BEFORE LOADING 2"));
    /* the list: 5 old automatic files and 150 of the pilot */
    for (i = 5; i < 155; ++i) { snprintf(all[i].name, sizeof all[i].name, "Mine %d", i); all[i].serial = 100 + i; }
    n = sit_list(all, 155, out);
    for (i = k = 0; i < n; ++i) { k += sit_automatic(out[i].name) != 0; CHECK(!i || out[i].serial < out[i - 1].serial); }
    CHECK(n == SIT_LIST_MAX && k == 5 && !strcmp(out[0].name, "Mine 154"));
    /* "load this next": this run of X-Plane only, and not for long */
    CHECK(sit_note(text, sizeof text, "EGLL-OMDB FL330", 4711, 1000.5) && sit_note_read(text, 4711, 1010.0, o, 40) && !strcmp(o, "EGLL-OMDB FL330"));
    CHECK(!sit_note_read(text, 4712, 1010.0, o, 40) && !sit_note_read(text, 4711, 999.0, o, 40) && !sit_note_read(text, 4711, 1181.0, o, 40)
        && !sit_note_read("", 4711, 1010.0, o, 40));
    CHECK(sit_note(text, sizeof text, "../../x", 4711, 1000.5) && !sit_note_read(text, 4711, 1010.0, o, 40));
    CHECK(sit_note(text, sizeof text, "..\\x", 4711, 1000.5) && !sit_note_read(text, 4711, 1010.0, o, 40));
    CHECK(sit_note(text, sizeof text, "M\xc3\xbcnchen + zur\xc3\xbc" "ck (2)", 4711, 1000.5) && sit_note_read(text, 4711, 1010.0, o, 40)      /* renamed on the computer */
        && !strcmp(o, "M\xc3\xbcnchen + zur\xc3\xbc" "ck (2)"));
    for (i = 0, clock_s = 0.0; i < 20000; ++i, clock_s += 0.05)      /* the plugin that is loaded again from inside the start reads it in the same moment */
        CHECK(sit_note(text, sizeof text, "A", 1, clock_s) && sit_note_read(text, 1, clock_s, o, 40) && sit_note_read(text, 1, (float)clock_s, o, 40));
}
static int put(const char *folder, const char *name, long long serial, long long saved, size_t fill)
{
    char head[200], path[SIT_PATH_ROOM];
    unsigned char *p = (unsigned char *)calloc(1, fill + 1);
    SitBuf b = {0};
    int ok;
    snprintf(head, sizeof head, "name=%s\nserial=%lld\nfrom=EGLL\nto=OMDB\nground=0\nalt_ft=33000\nstd=1\nsaved=%lld\n", name, serial, saved);
    sit_file_begin(&b, head, 1); sit_file_section(&b, "VALUES", 1, p, fill); sit_file_end(&b);
    ok = sit_path(folder, name, SIT_END, path) && sit_disk_write(path, b.p, b.n);
    free(p); free(b.p);
    return ok;
}
static void disk(const char *folder)
{
    char where[1200], path[SIT_PATH_ROOM], name[SIT_NAME_ROOM], turn[SIT_NAME_ROOM];
    SitEntry *all, out[SIT_LIST_MAX];
    struct rlimit was, small;
    unsigned char *p;
    size_t n;
    FILE *f;
    int i, k;
    snprintf(where, sizeof where, "%s/A380X situations \xC3\xBC", folder);              /* made when it is needed; a name with an umlaut */
    CHECK(sit_disk_list(where, &all) == 0 && !all && !put(where, "One", 1, 1, 10));
    sit_mkdir(where); sit_mkdir(where);
    CHECK(put(where, "One", 1, 1700000000, 100000) && put(where, "AUTOSAVE 1", 2, 1700000300, 10) && sit_exists(where, "One") && !sit_exists(where, "Two"));
    snprintf(path, sizeof path, "%s/not one of ours%s", where, SIT_END); f = fopen(path, "wb"); CHECK(f); fputs("hello", f); fclose(f);
    snprintf(path, sizeof path, "%s/readme.txt", where); f = fopen(path, "wb"); CHECK(f); fputs("hello", f); fclose(f);
    CHECK(sit_disk_list(where, &all) == 2); free(all);
    /* the clock jumps back by ten years: the new file is the newest all the same, and takes the right place in the ring */
    CHECK(put(where, "AUTOSAVE 2", 3, 1400000000, 10) && put(where, "AUTOSAVE 3", 4, 1400000300, 10));
    k = sit_disk_list(where, &all); CHECK(k == 4);
    sit_turn(SIT_TURN_AUTOSAVE, all, k, NULL, turn); CHECK(!strcmp(turn, "AUTOSAVE 1"));
    CHECK(sit_list(all, k, out) == 4 && !strcmp(out[0].name, "AUTOSAVE 3") && !strcmp(out[3].name, "One")); free(all);
    /* a full disk: the old file stays whole, nothing is left lying about */
    getrlimit(RLIMIT_FSIZE, &was); small = was; small.rlim_cur = 5000; signal(SIGXFSZ, SIG_IGN); setrlimit(RLIMIT_FSIZE, &small);
    k = put(where, "One", 9, 1700000900, 100000);
    setrlimit(RLIMIT_FSIZE, &was);
    CHECK(!k); snprintf(path, sizeof path, "%s/One%s.tmp", where, SIT_END); CHECK((f = fopen(path, "rb")) == NULL);
    CHECK(sit_path(where, "One", SIT_END, path));
    p = sit_disk_read(path, &n);
    CHECK(p && n > 100000);
    if (p) {
        SitSection s[SIT_MAX_SECTIONS];
        char text[SIT_HEAD_TEXT];
        CHECK(sit_file_parse(p, n, text, sizeof text, s) == 1 && sit_text_int(text, "serial") == 1);
        free(p);
    }
    /* a folder that cannot be written */
    chmod(where, 0555); CHECK(!put(where, "Two", 10, 1, 10) && !put(where, "One", 10, 1, 10) && !sit_note_leave(where, "One", 1, 1.0)); chmod(where, 0755);
    CHECK(!sit_exists(where, "Two") && sit_exists(where, "One"));
    /* the note: used once, and never when it cannot be taken away */
    CHECK(sit_note_leave(where, "One", 77, 5.0) && sit_note_take(where, 77, 6.0, name, sizeof name) && !strcmp(name, "One")
        && !sit_note_take(where, 77, 6.0, name, sizeof name));
    CHECK(sit_note_leave(where, "One", 77, 5.0)); chmod(where, 0555); CHECK(!sit_note_take(where, 77, 6.0, name, sizeof name)); chmod(where, 0755);
    CHECK(sit_note_gone(where) && sit_note_gone(where) && !sit_note_take(where, 77, 6.0, name, sizeof name));
    for (i = 0; i < 3; ++i) {
        static const char *const gone[] = {"One", "AUTOSAVE 1", "AUTOSAVE 2"};
        CHECK(sit_path(where, gone[i], SIT_END, path) && sit_remove(path) && !sit_remove(path));
    }
    CHECK(sit_disk_list(where, &all) == 1); free(all);
}
int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    container(); versions(); values(); names(); disk(argv[1]);
    printf("situation file: damage, versions, values, names, list, full and locked disk, clock jump: %s\n", bad ? "FAILED" : "passed");
    return bad != 0;
}
