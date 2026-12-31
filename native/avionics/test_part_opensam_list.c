/* SPDX-License-Identifier: GPL-3.0-or-later
 * The correction of openSAM's list of aircraft (a380x_opensam_list.h) on made-up lists in a folder of the test: what may be corrected, what it looks like
 * afterwards, and that anything unexpected leaves the file untouched. */
#include <sys/stat.h>
#include <unistd.h>
#include "a380x_opensam_list.h"

static int errors, checks;
#define CHECK(expr) do { ++checks; if (!(expr)) { ++errors; fprintf(stderr, "line %d: %s\n", __LINE__, #expr); } } while (0)
#define OURS "Non-commercial open-source development build"
#define HEAD "# a list\n\nicao    fallback\nstudio  openSAM\ngpu_dref some/ref gt 20\n\n# first maker\nicao\tA21N\nstudio\tMaker\n\nicao\tA[0-9N]+X\nstudio\tMaker\n\nicao\tB73[0-9]+\n\n"
#define WRONG "icao A388\ndoor_2 -3.50 0.83 -12.50\n"
#define TAIL "\nicao B742\ndoor_2 -2.93 1.77 -14.40"

static char path[1200], kept[1300], part[1300];
static int there(const char *name) { FILE *f = fopen(name, "rb"); if (f) fclose(f); return f != NULL; }
static void put(const char *text, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(text, 1, n, f) != n) exit(2);
    fclose(f);
    remove(kept);
}
static int holds(const char *name, const char *text, size_t n)
{
    size_t m;
    char *t = sam_list_load(name, &m);
    int same = t && m == n && !memcmp(t, text, n);
    free(t);
    return same;
}
static SamList says(const char *t, const char *studio) { return sam_list_read(t, strlen(t), "A388", studio); }
/* The file stays as it is, and nothing else appears */
static void untouched(const char *text, size_t n)
{
    put(text, n);
    CHECK(sam_list_correct(path, "A388", OURS) == SAM_FIX_UNKNOWN);
    if (n && n <= SAM_LIST_MOST) CHECK(holds(path, text, n));
    CHECK(!there(kept) && !there(part));
}
static void untouched_text(const char *text) { untouched(text, strlen(text)); }

static void test_read(void)
{
    SamList l = says(HEAD WRONG TAIL, OURS);
    CHECK(l.says == SAM_LIST_WRONG && fabs(l.door2 + 12.50) < 1e-9 && l.at == strlen(HEAD));
    CHECK(says(HEAD TAIL, OURS).says == SAM_LIST_SILENT);
    CHECK(says("icao A388\n", OURS).says == SAM_LIST_SILENT);
    CHECK(says("icao A388\ndoor_2 -3.58 -0.06 -13.77", OURS).says == SAM_LIST_PLACE);                  /* the last entry, no line end */
    CHECK(says(HEAD "icao A38[0-9]\ndoor_2 1 2 -11\n\n" WRONG, OURS).door2 == -11.0);                  /* the first that fits */
    CHECK(says(HEAD "icao A388\nstudio Someone\ndoor_2 1 2 -11\n\n" WRONG, OURS).says == SAM_LIST_WRONG);
    CHECK(says(HEAD "icao A388\nstudio Non-comm\ndoor_2 1 2 -11\n\n" WRONG, OURS).door2 == -11.0);      /* "begins with" */
    CHECK(says("icao A388\ndoor_2 1 2 -10\ndoor_2 1 2 -11\n", OURS).door2 == -11.0);                    /* the later one */
    CHECK(says("door_2 1 2 -10\nicao A388\n#x\n", OURS).door2 == -10.0);
    CHECK(says("  icao \t A388  \r\n\tdoor_2   1\t2 -10 \r\n\r\n", OURS).door2 == -10.0);
    CHECK(says("icao (A388|A389)\ndoor_2 1 2 -10\n", OURS).says == SAM_LIST_UNCLEAR);                   /* a pattern we cannot read */
    CHECK(says("icao (A3|B7)\n\n" WRONG, OURS).says == SAM_LIST_UNCLEAR);
    CHECK(says("icao A[7-6N]+\n\n" WRONG, OURS).says == SAM_LIST_UNCLEAR);
    CHECK(says(WRONG "\nicao (A3|B7)\n", OURS).says == SAM_LIST_WRONG);                                   /* .. but it comes after ours */
    CHECK(says("icao A388\ndoor_2 one two\n", OURS).says == SAM_LIST_UNCLEAR);
    CHECK(says("", OURS).says == SAM_LIST_UNCLEAR);
    CHECK(sam_match("A[0-9N]+", 8, "A388") && sam_match("A[0-9N]+", 8, "A21N") && !sam_match("A[0-9N]+", 8, "B388") && !sam_match("A[0-9N]+", 8, "A"));
    CHECK(sam_match("A3.8", 4, "A388") && !sam_match("A3.8", 4, "A38") && sam_match("A38*", 4, "A388") && sam_match("A3889?", 6, "A388") && !sam_match("A38", 3, "A388"));
    CHECK(sam_match("A.*8", 4, "A388") && !sam_match("A.?8", 4, "A388") && sam_match(".+", 2, "A388"));
    CHECK(!sam_known("A3\\d+", 5) && !sam_known("[A", 2) && !sam_known("[]", 2) && !sam_known("+A", 2) && !sam_known("^A388$", 6));
}
static void test_correct(void)
{
    static const char ours[] = "icao A388\nstudio Non-commercial open-source\ndoor_1 -3.05 -0.21 -23.98\ndoor_2 -3.58 -0.06 -14.37\n\n", text[] = HEAD WRONG TAIL;
    char want[2000], crlf[2000], *t;
    size_t i, m, n = 0;
    put(text, strlen(text)); CHECK(sam_list_correct(path, "A388", OURS) == SAM_FIXED);
    snprintf(want, sizeof want, "%s%s%s", HEAD, ours, WRONG TAIL);
    CHECK(holds(path, want, strlen(want))); CHECK(holds(kept, text, strlen(text))); CHECK(!there(part));
    CHECK(says(want, OURS).says == SAM_LIST_PLACE && fabs(says(want, OURS).door2 + 14.37) < 1e-9 && says(want, "Someone").says == SAM_LIST_WRONG);
    CHECK(sam_list_read(want, strlen(want), "B742", OURS).door2 == -14.40 && sam_list_read(want, strlen(want), "A21N", "Maker").says == SAM_LIST_SILENT);
    remove(kept); CHECK(sam_list_correct(path, "A388", OURS) == SAM_FIX_UNKNOWN); CHECK(holds(path, want, strlen(want)) && !there(kept));      /* once is enough */
    put(WRONG, strlen(WRONG)); CHECK(sam_list_correct(path, "A388", OURS) == SAM_FIXED);                    /* nothing above, nothing below */
    snprintf(want, sizeof want, "%s%s", ours, WRONG); CHECK(holds(path, want, strlen(want)));
    put("# A380\n" WRONG, strlen("# A380\n" WRONG)); CHECK(sam_list_correct(path, "A388", OURS) == SAM_FIXED);
    put(WRONG, strlen(WRONG) - 1); CHECK(sam_list_correct(path, "A388", OURS) == SAM_FIXED);                /* the last line without its end */
    for (i = 0; i < strlen(text); ++i) { if (text[i] == '\n') crlf[n++] = '\r'; crlf[n++] = text[i]; }
    put(crlf, n); CHECK(sam_list_correct(path, "A388", OURS) == SAM_FIXED);                                 /* its line ends stay as they are */
    t = sam_list_load(path, &m); CHECK(t && m == n + strlen(ours) + 5);
    for (i = 0; t && i < m; ++i) if (t[i] == '\n') CHECK(i && t[i - 1] == '\r');
    free(t); CHECK(holds(kept, crlf, n));
}
static void test_untouched(void)
{
    static char big[SAM_LIST_MOST + 10];
    static const char zero[] = HEAD WRONG "\0" TAIL, text[] = HEAD WRONG TAIL;
    untouched_text("");
    untouched_text("this is something else\n");
    untouched_text(HEAD TAIL);
    untouched_text(HEAD "icao A388\ndoor_2 -3.58 0.15 -13.77\n" TAIL);                                      /* its author has repaired it himself */
    untouched_text(HEAD "icao A388\ndoor_2 -3.50 0.83 -12.60\n" TAIL);
    untouched_text(HEAD "icao A388\ndoor_1 -3 0 -24\ndoor_2 -3.50 0.83 -12.50\n" TAIL);                     /* somebody added a line */
    untouched_text(HEAD "icao A388\nstudio Non\ndoor_2 -3.50 0.83 -12.50\n" TAIL);
    untouched_text(HEAD "icao A38.\ndoor_2 -3.50 0.83 -12.50\n" TAIL);
    untouched_text("icao [A-Z][0-9]+\ndoor_2 1 2 3\n\n" WRONG);                                               /* another entry catches us before */
    untouched_text("icao (A3.*)\n\n" WRONG);                                                                  /* .. or may do so */
    untouched(zero, sizeof zero - 1);
    memset(big, '#', sizeof big); big[70] = '\n'; memcpy(big + 71, WRONG, strlen(WRONG)); untouched(big, sizeof big);
    put(text, strlen(text));
    CHECK(sam_list_correct(path, "A346", OURS) == SAM_FIX_UNKNOWN && sam_list_correct(path, "", OURS) == SAM_FIX_UNKNOWN); CHECK(holds(path, text, strlen(text)));
    CHECK(sam_list_correct(path, "A388", "Another studio") == SAM_FIX_UNKNOWN && holds(path, text, strlen(text)) && !there(kept));      /* the lines would not be for this aircraft */
    chmod(path, 0444); CHECK(sam_list_correct(path, "A388", OURS) == SAM_FIX_LOCKED); CHECK(holds(path, text, strlen(text)) && !there(kept)); chmod(path, 0644);
    mkdir(kept, 0755); CHECK(sam_list_correct(path, "A388", OURS) == SAM_FIX_LOCKED); CHECK(holds(path, text, strlen(text)) && !there(part)); rmdir(kept);      /* no copy, no change */
    remove(path); CHECK(sam_list_correct(path, "A388", OURS) == SAM_FIX_UNKNOWN && !there(path) && !there(kept));
}
static void test_aircraft(const char *folder)
{
    char acf[1200];
    SamAircraft a;
    FILE *f;
    snprintf(acf, sizeof acf, "%s/plane.acf", folder);
    CHECK(sam_aircraft(acf, &a) == 0 && isnan(a.door2));
    f = fopen(acf, "wb");
    if (!f) exit(2);
    fputs("I\r\n1200 Version\r\nP _x/1 2\r\nP acf/_ICAO A388\r\nP acf/_board_2/2 53.920000000\r\nP acf/_cgZ 99.108001709\r\nP acf/_cgZ_aft 104.6\r\nP acf/_studio " OURS "\r\n", f);
    fclose(f);
    CHECK(sam_aircraft(acf, &a) == 1 && !strcmp(a.icao, "A388") && !strcmp(a.studio, OURS) && fabs(a.door2 + 13.773) < 0.001);
    CHECK(!strncmp(a.studio, sam_lines[1] + 7, strlen(sam_lines[1] + 7)));      /* our lines are for our .acf */
    remove(acf);
}
int main(int argc, char **argv)
{
    char folder[1000];
    int i;
    if (argc < 2) return 2;
    for (i = 0; i < 2; ++i) {                                     /* also where X-Plane lies in a folder with special letters */
        snprintf(folder, sizeof folder, "%s%s", argv[1], i ? "/Fl\xC3\xBCge \xE4\xB8\xAD (2)" : "");
        if (i && mkdir(folder, 0755)) return 2;
        snprintf(path, sizeof path, "%s/planes.cfg", folder); snprintf(kept, sizeof kept, "%s" SAM_LIST_KEPT, path); snprintf(part, sizeof part, "%s.A380X-part", path);
        test_read(); test_correct(); test_untouched(); test_aircraft(folder);
        remove(path); remove(kept);
    }
    if (errors) { fprintf(stderr, "%d of %d checks failed\n", errors, checks); return 1; }
    printf("%d checks passed\n", checks);
    return 0;
}
