/* SPDX-License-Identifier: GPL-3.0-or-later
 * The flyPad's local charts (a380x_efb_charts.c) on generated PDF, PNG and JPG files in a temporary folder: listing,
 * names, pictures, drawn pages, refusals, both tablets at once and the time they take from the main thread. macOS.
 *
 *   clang -std=c11 -Wall -Wextra test_efb_charts.c a380x_efb_charts.c -framework CoreGraphics -framework ImageIO
 *         -framework CoreFoundation -o test_efb_charts
 */
#include "a380x_efb_charts.h"

#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

static char folder[900];
static double longest_call;     /* s the main thread spent in one call */
static const char *answer, *reason;
static size_t answer_size;

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec / 1e9; }
static int get(int slot, const char *what)
{
    double t = now();
    int started = a380x_charts_get(slot, what);
    longest_call = fmax(longest_call, now() - t);
    return started;
}
static int finished(int slot)
{
    double end = now() + 30.0, t;
    int state = 0;
    answer = reason = NULL;
    answer_size = 0;
    while (!state && now() < end) {
        usleep(2000);
        t = now();
        state = a380x_charts_poll(slot, &answer, &answer_size, &reason);
        longest_call = fmax(longest_call, now() - t);
    }
    return state;
}
static int ask(int slot, const char *what) { return get(slot, what) ? finished(slot) : 0; }
static int refused(int slot, const char *what, const char *why) { return ask(slot, what) == -1 && reason && strstr(reason, why) != NULL; }

/* ---- Files ---------------------------------------------------------------------------------------------- */
static const char *path_of(const char *name)
{
    static char path[2][1400];
    static int turn;
    turn = !turn;
    snprintf(path[turn], sizeof path[0], "%s/%s", folder, name);
    return path[turn];
}
static void write_file(const char *name, const void *data, size_t size)
{
    FILE *f = fopen(path_of(name), "wb");
    if (!f) { perror(name); exit(1); }
    fwrite(data, 1, size, f);
    fclose(f);
}
static long file_size(const char *name) { struct stat st; return stat(path_of(name), &st) ? -1 : (long)st.st_size; }
/* A picture: white, a red corner at the top left, noise where a large file is wanted */
static void write_picture(const char *name, CFStringRef type, int w, int h, int noise)
{
    CGColorSpaceRef colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef c = CGBitmapContextCreate(NULL, (size_t)w, (size_t)h, 8, (size_t)w * 4, colors, (CGBitmapInfo)kCGImageAlphaNoneSkipLast);
    unsigned char *p = (unsigned char *)CGBitmapContextGetData(c);
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path_of(name), (CFIndex)strlen(path_of(name)), false);
    CGImageDestinationRef out = CGImageDestinationCreateWithURL(url, type, 1, NULL);
    CGImageRef image;
    int x, y;
    for (y = 0; y < h; ++y) for (x = 0; x < w; ++x, p += 4) {
        int red = x < w / 5 && y < h / 5;
        p[0] = noise && !red ? (unsigned char)arc4random() : 255;
        p[1] = red ? 0 : noise ? (unsigned char)arc4random() : 255;
        p[2] = red ? 0 : noise ? (unsigned char)arc4random() : 255;
    }
    image = CGBitmapContextCreateImage(c);
    CGImageDestinationAddImage(out, image, NULL);
    CHECK(CGImageDestinationFinalize(out));
    CGImageRelease(image); CFRelease(out); CFRelease(url); CGContextRelease(c); CGColorSpaceRelease(colors);
}
/* A PDF of pages with a red square in the lower left corner of their (crop) box, as a chart program writes it */
typedef struct { const char *media, *crop; int rotate, x, y; } Page;
static void write_pdf(const char *name, const Page *pages, int count)
{
    char body[8192];
    size_t at[32], n = 0;
    int i, objects = 2 + 2 * count;
    n += (size_t)snprintf(body + n, sizeof body - n, "%%PDF-1.4\n");
    at[1] = n; n += (size_t)snprintf(body + n, sizeof body - n, "1 0 obj\n<</Type/Catalog/Pages 2 0 R>>\nendobj\n");
    at[2] = n; n += (size_t)snprintf(body + n, sizeof body - n, "2 0 obj\n<</Type/Pages/Count %d/Kids[", count);
    for (i = 0; i < count; ++i) n += (size_t)snprintf(body + n, sizeof body - n, "%d 0 R ", 3 + 2 * i);
    n += (size_t)snprintf(body + n, sizeof body - n, "]>>\nendobj\n");
    for (i = 0; i < count; ++i) {
        char draw[80];
        int size = snprintf(draw, sizeof draw, "1 0 0 rg %d %d 60 60 re f", pages[i].x, pages[i].y);
        at[3 + 2 * i] = n;
        n += (size_t)snprintf(body + n, sizeof body - n, "%d 0 obj\n<</Type/Page/Parent 2 0 R/MediaBox[%s]%s%s%s/Rotate %d/Contents %d 0 R>>\nendobj\n",
                              3 + 2 * i, pages[i].media, pages[i].crop ? "/CropBox[" : "", pages[i].crop ? pages[i].crop : "", pages[i].crop ? "]" : "", pages[i].rotate, 4 + 2 * i);
        at[4 + 2 * i] = n;
        n += (size_t)snprintf(body + n, sizeof body - n, "%d 0 obj\n<</Length %d>>\nstream\n%s\nendstream\nendobj\n", 4 + 2 * i, size, draw);
    }
    at[0] = n;
    n += (size_t)snprintf(body + n, sizeof body - n, "xref\n0 %d\n0000000000 65535 f \n", objects + 1);
    for (i = 1; i <= objects; ++i) n += (size_t)snprintf(body + n, sizeof body - n, "%010zu 00000 n \n", at[i]);
    n += (size_t)snprintf(body + n, sizeof body - n, "trailer\n<</Size %d/Root 1 0 R>>\nstartxref\n%zu\n%%%%EOF\n", objects + 1, at[0]);
    write_file(name, body, n);
}
static void write_locked_pdf(const char *name)
{
    const void *keys[2] = {kCGPDFContextUserPassword, kCGPDFContextOwnerPassword}, *values[2] = {CFSTR("secret"), CFSTR("secret")};
    CFDictionaryRef info = CFDictionaryCreate(NULL, keys, values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path_of(name), (CFIndex)strlen(path_of(name)), false);
    CGRect box = CGRectMake(0, 0, 300, 400);
    CGContextRef c = CGPDFContextCreateWithURL(url, &box, info);
    CGPDFContextBeginPage(c, NULL);
    CGPDFContextEndPage(c);
    CGPDFContextClose(c);
    CGContextRelease(c); CFRelease(url); CFRelease(info);
}

/* ---- Answers -------------------------------------------------------------------------------------------- */
static int px_w, px_h;
static unsigned char *pixels;      /* RGBX of the last decoded answer, rows from the top */
static int decode(void)
{
    CFDataRef data = answer ? CFDataCreate(NULL, (const UInt8 *)answer, (CFIndex)answer_size) : NULL;
    CGImageSourceRef source = data ? CGImageSourceCreateWithData(data, NULL) : NULL;
    CGImageRef image = source ? CGImageSourceCreateImageAtIndex(source, 0, NULL) : NULL;
    free(pixels);
    pixels = NULL;
    px_w = image ? (int)CGImageGetWidth(image) : 0;
    px_h = image ? (int)CGImageGetHeight(image) : 0;
    if (image && (pixels = (unsigned char *)calloc((size_t)px_w * (size_t)px_h, 4)) != NULL) {
        CGColorSpaceRef colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGContextRef c = CGBitmapContextCreate(pixels, (size_t)px_w, (size_t)px_h, 8, (size_t)px_w * 4, colors, (CGBitmapInfo)kCGImageAlphaNoneSkipLast);
        CGContextDrawImage(c, CGRectMake(0, 0, px_w, px_h), image);
        CGContextRelease(c); CGColorSpaceRelease(colors);
    }
    CGImageRelease(image);
    if (source) CFRelease(source);
    if (data) CFRelease(data);
    return pixels != NULL;
}
/* The colour at a place given in parts of the picture, from its top left corner: 'r' red, 'w' white, '?' other */
static char colour(double x, double y)
{
    const unsigned char *p = pixels + ((size_t)(y * (px_h - 1)) * (size_t)px_w + (size_t)(x * (px_w - 1))) * 4;
    return p[0] > 230 && p[1] < 40 && p[2] < 40 ? 'r' : p[0] > 245 && p[1] > 245 && p[2] > 245 ? 'w' : '?';
}
static int corners(const char *wanted)   /* top left, top right, bottom left, bottom right */
{
    return colour(0.03, 0.03) == wanted[0] && colour(0.97, 0.03) == wanted[1] && colour(0.03, 0.97) == wanted[2] &&
           colour(0.97, 0.97) == wanted[3] && colour(0.5, 0.5) == 'w';
}
static int is_type(const char *type) { return answer_size > 8 && !memcmp(answer, !strcmp(type, "PNG") ? "\x89PNG" : "\xFF\xD8\xFF", !strcmp(type, "PNG") ? 4 : 3); }

int main(void)
{
    static const Page pages[] = {
        {"0 0 595 842", NULL, 0, 0, 0}, {"0 0 842 595", NULL, 0, 0, 0}, {"0 0 595 842", NULL, 90, 0, 0},
        {"0 0 595 842", NULL, 180, 0, 0}, {"0 0 595 842", NULL, 270, 0, 0}, {"0 0 900 900", "100 200 500 800", 0, 100, 200},
        {"-50 -50 1950 350", NULL, 0, -50, -50},
    };
    const char *tmp = getenv("TMPDIR");
    char root[600];
    double t, reducing;
    int i;
    snprintf(root, sizeof root, "%s/a380x-charts-XXXXXX", tmp && tmp[0] ? tmp : "/tmp");
    if (!mkdtemp(root)) { perror("temporary folder"); return 1; }
    snprintf(folder, sizeof folder, "%s/A380X charts", root);

    /* no folder, and one that cannot be made */
    a380x_charts_init("");
    CHECK(refused(0, "charts", "cannot be opened"));
    a380x_charts_init("/nonexistent/A380X charts");
    CHECK(refused(0, "charts", "cannot be opened") && a380x_charts_poll(0, NULL, NULL, NULL) == -1);

    /* the first listing makes the folder */
    a380x_charts_init(folder);
    CHECK(a380x_charts_poll(0, NULL, NULL, NULL) == 0 && a380x_charts_poll(2, NULL, NULL, NULL) == 0);
    CHECK(ask(0, "charts") == 1 && !strcmp(answer, "{\"files\":[],\"more\":0}"));
    CHECK(answer_size == strlen(answer) && file_size("") > 0);

    mkdir(path_of("EGLL"), 0777);
    mkdir(path_of("EGLL/deeper"), 0777);
    mkdir(path_of(".hidden folder"), 0777);
    mkdir(path_of("Z\xC3\xBCrich"), 0777);
    write_pdf("EGLL/10-10 pages.pdf", pages, 7);
    write_pdf("EGLL/10-2 \"one\" page.PDF", pages, 1);
    write_pdf("EGLL/deeper/no.pdf", pages, 1);
    write_pdf(".hidden folder/no.pdf", pages, 1);
    write_pdf(".no.pdf", pages, 1);
    write_file("broken.pdf", "%PDF-1.4\nnothing", 16);
    write_locked_pdf("locked.pdf");
    write_picture("Z\xC3\xBCrich/Boden\\plan.png", CFSTR("public.png"), 500, 400, 0);
    write_picture("photo.JPEG", CFSTR("public.jpeg"), 500, 400, 0);
    write_picture("large.png", CFSTR("public.png"), 2000, 1500, 1);
    write_picture("wide.png", CFSTR("public.png"), 6000, 4000, 0);
    write_file("notes.txt", "no chart", 8);
    write_file("fake.png", "no picture at all", 17);
    write_file("empty.jpg", "", 0);
    write_file("no\nname.png", "x", 1);
    symlink(path_of("large.png"), path_of("link.png"));
    symlink(path_of("EGLL"), path_of("OMDB"));
    write_picture("finder.png", CFSTR("public.png"), 50, 40, 0);
    chflags(path_of("finder.png"), UF_HIDDEN);

    CHECK(ask(0, "charts") == 1);
    CHECK(answer && !strcmp(answer, "{\"files\":[[\"broken.pdf\",\"PDF\",0],[\"EGLL/10-2 \\\"one\\\" page.PDF\",\"PDF\",1],"
                            "[\"EGLL/10-10 pages.pdf\",\"PDF\",7],[\"empty.jpg\",\"IMAGE\",1],[\"fake.png\",\"IMAGE\",1],"
                            "[\"large.png\",\"IMAGE\",1],[\"locked.pdf\",\"PDF\",0],[\"photo.JPEG\",\"IMAGE\",1],"
                            "[\"wide.png\",\"IMAGE\",1],[\"Z\xC3\xBCrich/Boden\\\\plan.png\",\"IMAGE\",1]],\"more\":0}"));
    if (failures) fprintf(stderr, "%s\n", answer ? answer : "(none)");

    /* pictures: as they are, reduced when large, refused when they are none */
    CHECK(ask(0, "chart/9/1") == 1 && is_type("PNG") && (long)answer_size == file_size("Z\xC3\xBCrich/Boden\\plan.png"));
    CHECK(decode() && px_w == 500 && px_h == 400 && corners("rwww"));
    CHECK(ask(0, "chart/7/1") == 1 && is_type("JPEG") && (long)answer_size == file_size("photo.JPEG"));
    CHECK(file_size("large.png") > 3 * 1024 * 1024);
    t = now();
    CHECK(ask(0, "chart/5/1") == 1 && decode() && px_w == 2000 && px_h == 1500 && (long)answer_size < file_size("large.png"));
    reducing = now() - t;
    CHECK(colour(0.05, 0.05) == 'r' && colour(0.15, 0.15) == 'r');
    CHECK(ask(0, "chart/8/1") == 1 && is_type("PNG") && decode() && px_w == 2600 && px_h == 1733 && corners("rwww"));
    CHECK(refused(0, "chart/4/1", "not a PNG or JPG"));
    CHECK(refused(0, "chart/3/1", "empty"));

    /* pages: 1700 pixels px_h, upright, only the crop box */
    CHECK(ask(0, "chart/2/1") == 1 && is_type("PNG") && decode() && px_h == 1700 && px_w == 1202 && corners("wwrw"));
    CHECK(answer_size < 100000);
    CHECK(ask(0, "chart/2/2") == 1 && decode() && px_h == 1700 && px_w == 2406 && corners("wwrw"));
    CHECK(ask(0, "chart/2/3") == 1 && decode() && px_h == 1700 && px_w == 2406 && corners("rwww"));
    CHECK(ask(0, "chart/2/4") == 1 && decode() && px_h == 1700 && px_w == 1202 && corners("wrww"));
    CHECK(ask(0, "chart/2/5") == 1 && decode() && px_h == 1700 && px_w == 2406 && corners("wwwr"));
    CHECK(ask(0, "chart/2/6") == 1 && decode() && px_h == 1700 && px_w == 1134 && corners("wwrw"));
    CHECK(ask(0, "chart/2/7") == 1 && decode() && px_w == 2600 && px_h == 520 && corners("wwrw"));
    CHECK(refused(0, "chart/2/8", "no such page"));
    CHECK(refused(0, "chart/0/1", "damaged"));
    CHECK(refused(0, "chart/6/1", "password"));

    /* only listed files: no path, no position outside the list, nothing exchanged meanwhile */
    CHECK(refused(0, "chart/10/1", "Refresh"));
    CHECK(refused(0, "chart/-1/1", "Refresh"));
    CHECK(refused(0, "chart/2/0", "Refresh"));
    CHECK(refused(0, "chart/2/1/..", "Refresh"));
    CHECK(refused(0, "chart/../secret.png", "Refresh"));
    CHECK(refused(1, "chart/0/1", "Refresh"));                /* this tablet has no listing yet */
    unlink(path_of("photo.JPEG"));
    CHECK(refused(0, "chart/7/1", "no longer there"));
    symlink(path_of("large.png"), path_of("photo.JPEG"));
    CHECK(refused(0, "chart/7/1", "no longer there"));
    unlink(path_of("photo.JPEG"));
    rename(path_of("EGLL"), path_of("EGLL real"));
    symlink(path_of("EGLL real"), path_of("EGLL"));
    CHECK(refused(0, "chart/2/1", "no longer there"));
    unlink(path_of("EGLL"));
    rename(path_of("EGLL real"), path_of("EGLL"));

    /* both tablets at once, each with its own list */
    write_picture("0 first.png", CFSTR("public.png"), 300, 200, 0);
    CHECK(get(1, "charts") && get(0, "chart/2/2") && !get(0, "chart/2/1"));
    CHECK(finished(1) == 1 && strstr(answer, "{\"files\":[[\"0 first.png\",\"IMAGE\",1],[\"broken.pdf\"") == answer);
    CHECK(finished(0) == 1 && decode() && px_w == 2406);
    CHECK(ask(1, "chart/0/1") == 1 && decode() && px_w == 300 && refused(0, "chart/0/1", "damaged"));
    CHECK(ask(1, "charts") == 1 && strstr(answer, "10-10 pages.pdf\",\"PDF\",7]"));   /* page counts are kept */
    a380x_charts_free(1);
    CHECK(a380x_charts_poll(1, NULL, NULL, NULL) == 0);

    /* more files than a list holds */
    mkdir(path_of("many"), 0777);
    for (i = 0; i < 1010; ++i) {
        char name[40];
        snprintf(name, sizeof name, "many/%d.png", i);
        write_file(name, "x", 1);
    }
    t = now();
    CHECK(ask(0, "charts") == 1 && strstr(answer, "],\"more\":20}") && strstr(answer, "[\"many/9.png\",\"IMAGE\",1],[\"many/10.png\""));
    t = now() - t;

    /* the aircraft is unloaded while a worker runs */
    CHECK(get(0, "charts") && get(1, "chart/3/1"));
    a380x_charts_shutdown();
    CHECK(a380x_charts_poll(0, NULL, NULL, NULL) == 0 && a380x_charts_poll(1, NULL, NULL, NULL) == 0);
    CHECK(longest_call < reducing / 4);       /* the work is done elsewhere, also on a busy computer */

    free(pixels);
    for (i = 0; i < 1010; ++i) { char name[40]; snprintf(name, sizeof name, "many/%d.png", i); unlink(path_of(name)); }
    {
        static const char *const made[] = {
            "many", "EGLL/10-10 pages.pdf", "EGLL/10-2 \"one\" page.PDF", "EGLL/deeper/no.pdf", "EGLL/deeper", "EGLL",
            ".hidden folder/no.pdf", ".hidden folder", ".no.pdf", "broken.pdf", "locked.pdf", "Z\xC3\xBCrich/Boden\\plan.png",
            "Z\xC3\xBCrich", "large.png", "wide.png", "notes.txt", "fake.png", "empty.jpg", "no\nname.png", "link.png", "OMDB",
            "finder.png", "0 first.png", ""
        };
        for (i = 0; i < (int)(sizeof made / sizeof made[0]); ++i) CHECK(!remove(path_of(made[i])));
        CHECK(!rmdir(root));
    }
    if (failures) { fprintf(stderr, "%d EFB chart check(s) failed\n", failures); return 1; }
    printf("EFB charts: listing (order, hidden files, links, %d files in %.0f ms), pictures as they are and reduced, PDF pages "
           "upright at 1700 px, refusals, two tablets and unloading passed (reducing a picture %.0f ms, longest call on the main thread %.2f ms)\n",
           1000, t * 1000.0, reducing * 1000.0, longest_call * 1000.0);
    return 0;
}
