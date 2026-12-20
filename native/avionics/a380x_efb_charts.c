/* SPDX-License-Identifier: GPL-3.0-or-later
 * The pilot's own charts for the flyPad: see a380x_efb_charts.h. */
#include "a380x_efb_charts.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#if defined(__APPLE__)
#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>
#endif

#define CH_SLOTS 2
#define CH_FILES 1000                       /* charts in one listing */
#define CH_SCAN 20000                       /* directory entries looked at */
#define CH_NAME 1600                        /* "<subfolder>/<file>" in UTF-8 */
#define CH_FILE_MAX (256ll * 1024 * 1024)   /* bytes of a file that is opened */
#define CH_AS_IS (3ll * 1024 * 1024)        /* a picture up to this size goes to the page as it is ... */
#define CH_PIXELS 20e6                      /* ... unless the page would need too much memory to show it */
#define CH_PIXELS_MAX 200e6                 /* ... or this module to reduce it */
#define CH_PDF_HEIGHT 1700.0                /* pixels of a drawn page: readable in the full screen view */
#define CH_PDF_WIDTH 2600.0
#define CH_REDUCED 2600                     /* longer side of a reduced picture */
#define CH_TOO_MANY "This picture has too many pixels. Save it smaller than 5000 x 4000."

typedef struct { char *name; int pdf, pages; long long size, time; } ChFile;   /* time: last change */
typedef struct { ChFile *file; int count, room, more; } ChList;
typedef struct {
    pthread_t thread;
    int running;           /* main thread: a worker was started and not joined */
    int state;             /* main thread: 0 idle, 1 busy, 2 done, 3 failed */
    int worker_done;       /* under ch_lock; the worker writes the rest before it */
    int index, page;       /* the request: index -1 = the listing */
    char error[120];
    char *data;
    size_t size;
    ChList list;           /* this tablet's last listing: the other one cannot change what an index means */
} ChSlot;

static pthread_mutex_t ch_lock = PTHREAD_MUTEX_INITIALIZER;
static ChSlot ch_slot[CH_SLOTS];
static char ch_folder[1400];
static atomic_int ch_abort;       /* the aircraft is unloaded: a running listing ends early */

static int ch_fail(ChSlot *s, const char *why) { snprintf(s->error, sizeof s->error, "%s", why); return 0; }

/* ---- Names ---------------------------------------------------------------------------------------------- */
static int ch_lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int ch_digit(int c) { return c >= '0' && c <= '9'; }
static int ch_ends(const char *name, const char *end)
{
    size_t n = strlen(name), m = strlen(end), i;
    if (n <= m) return 0;
    for (i = 0; i < m; ++i) if (ch_lower((unsigned char)name[n - m + i]) != end[i]) return 0;
    return 1;
}
/* Valid UTF-8 without control characters: the name goes to the page as JSON text */
static int ch_name_ok(const char *name)
{
    const unsigned char *s = (const unsigned char *)name;
    if (!*s || *s == '.') return 0;
    while (*s) {
        int more = *s < 0x80 ? 0 : *s >= 0xC2 && *s < 0xE0 ? 1 : *s >= 0xE0 && *s < 0xF0 ? 2 : *s >= 0xF0 && *s < 0xF5 ? 3 : -1;
        if (more < 0 || *s < 0x20 || *s == 0x7F || *s == '/' || (more == 1 && *s == 0xC2 && s[1] < 0xA0) ||
            (*s == 0xE0 && s[1] < 0xA0) || (*s == 0xED && s[1] > 0x9F) || (*s == 0xF0 && s[1] < 0x90) || (*s == 0xF4 && s[1] > 0x8F))
            return 0;
        for (++s; more > 0; --more, ++s) if ((*s & 0xC0) != 0x80) return 0;
    }
    return 1;
}
/* "10-2" before "10-10": digits compare by their value, letters without their case, a folder before its neighbours */
static int ch_compare(const void *pa, const void *pb)
{
    const char *na = ((const ChFile *)pa)->name, *nb = ((const ChFile *)pb)->name;
    const unsigned char *a = (const unsigned char *)na, *b = (const unsigned char *)nb;
    while (*a && *b) {
        if (ch_digit(*a) && ch_digit(*b)) {
            size_t la = 0, lb = 0;
            int order;
            while (*a == '0') ++a;
            while (*b == '0') ++b;
            while (ch_digit(a[la])) ++la;
            while (ch_digit(b[lb])) ++lb;
            if (la != lb) return la < lb ? -1 : 1;
            if ((order = memcmp(a, b, la)) != 0) return order;
            a += la; b += lb;
        } else {
            int ca = *a == '/' ? 1 : ch_lower(*a), cb = *b == '/' ? 1 : ch_lower(*b);
            if (ca != cb) return ca - cb;
            ++a; ++b;
        }
    }
    return *a ? 1 : *b ? -1 : strcmp(na, nb);
}

/* ---- Listing -------------------------------------------------------------------------------------------- */
static void ch_list_free(ChList *l)
{
    int i;
    for (i = 0; i < l->count; ++i) free(l->file[i].name);
    free(l->file);
    memset(l, 0, sizeof *l);
}
static void ch_list_add(ChList *l, const char *sub, const char *name, long long size, long long time)
{
    int pdf = ch_ends(name, ".pdf");
    char path[CH_NAME];
    ChFile *f;
    if (!pdf && !ch_ends(name, ".png") && !ch_ends(name, ".jpg") && !ch_ends(name, ".jpeg")) return;
    if (!ch_name_ok(name) || snprintf(path, sizeof path, "%s%s%s", sub ? sub : "", sub ? "/" : "", name) >= (int)sizeof path) return;
    if (l->count == l->room) {
        int room = l->room ? l->room * 2 : 64;
        ChFile *more = (ChFile *)realloc(l->file, (size_t)room * sizeof *more);
        if (!more) return;
        l->file = more;
        l->room = room;
    }
    f = &l->file[l->count];
    if (!(f->name = (char *)malloc(strlen(path) + 1))) return;
    strcpy(f->name, path);
    f->pdf = pdf;
    f->pages = !pdf;
    f->size = size;
    f->time = time;
    ++l->count;
}

#if defined(_WIN32)
typedef HANDLE ChHandle;
#define CH_NONE INVALID_HANDLE_VALUE
static long long ch_64(DWORD high, DWORD low) { return (long long)(((unsigned long long)high << 32) | low); }
/* <folder>\<name>, links and hidden files refused by their attributes */
static int ch_path(const char *name, wchar_t *out, int room)
{
    char path[sizeof ch_folder + CH_NAME];
    wchar_t *c;
    snprintf(path, sizeof path, "%s%s%s", ch_folder, name[0] ? "\\" : "", name);
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, out, room)) return 0;
    for (c = out; *c; ++c) if (*c == L'/') *c = L'\\';
    return 1;
}
static int ch_make_folder(void)
{
    wchar_t path[2048];
    DWORD what;
    if (!ch_path("", path, 2048)) return 0;
    CreateDirectoryW(path, NULL);
    what = GetFileAttributesW(path);
    return what != INVALID_FILE_ATTRIBUTES && (what & FILE_ATTRIBUTE_DIRECTORY);
}
static void ch_scan(ChList *l, const char *sub, int *seen)
{
    wchar_t path[2048];
    WIN32_FIND_DATAW e;
    HANDLE d;
    if (!ch_path(sub ? sub : "", path, 2040)) return;
    wcscat(path, L"\\*");
    if ((d = FindFirstFileW(path, &e)) == INVALID_HANDLE_VALUE) return;
    do {
        char name[CH_NAME];
        if (e.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, e.cFileName, -1, name, sizeof name, NULL, NULL)) continue;
        if (!(e.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            ch_list_add(l, sub, name, ch_64(e.nFileSizeHigh, e.nFileSizeLow), ch_64(e.ftLastWriteTime.dwHighDateTime, e.ftLastWriteTime.dwLowDateTime));
        else if (!sub && ch_name_ok(name)) ch_scan(l, name, seen);
    } while (!ch_abort && ++*seen < CH_SCAN && FindNextFileW(d, &e));
    FindClose(d);
}
static ChHandle ch_open(const char *name, long long *size)
{
    wchar_t path[2048], *cut;
    BY_HANDLE_FILE_INFORMATION info;
    HANDLE f;
    if (!ch_path(name, path, 2048)) return CH_NONE;
    if (strchr(name, '/') && (cut = wcsrchr(path, L'\\')) != NULL) {
        DWORD what;
        *cut = 0;
        what = GetFileAttributesW(path);
        *cut = L'\\';
        if (what == INVALID_FILE_ATTRIBUTES || (what & FILE_ATTRIBUTE_REPARSE_POINT)) return CH_NONE;
    }
    f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                    FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (f == INVALID_HANDLE_VALUE) return CH_NONE;
    if (!GetFileInformationByHandle(f, &info) || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
        CloseHandle(f);
        return CH_NONE;
    }
    *size = ch_64(info.nFileSizeHigh, info.nFileSizeLow);
    return f;
}
static size_t ch_read(ChHandle f, void *out, long long at, size_t n)
{
    OVERLAPPED where;
    DWORD got = 0;
    memset(&where, 0, sizeof where);
    where.Offset = (DWORD)at;
    where.OffsetHigh = (DWORD)(at >> 32);
    return ReadFile(f, out, n > 0x10000000u ? 0x10000000u : (DWORD)n, &got, &where) ? got : 0;
}
static void ch_close(ChHandle f) { CloseHandle(f); }
#else
typedef int ChHandle;
#define CH_NONE (-1)
static int ch_make_folder(void)
{
    struct stat st;
    if (mkdir(ch_folder, 0777) && errno != EEXIST) return 0;
    return !stat(ch_folder, &st) && S_ISDIR(st.st_mode);
}
static void ch_scan_open(ChList *l, int dir, const char *sub, int *seen)
{
    DIR *d = dir >= 0 ? fdopendir(dir) : NULL;
    struct dirent *e;
    struct stat st;
    if (!d) { if (dir >= 0) close(dir); return; }
    while (!ch_abort && (*seen)++ < CH_SCAN && (e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.' || fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW)) continue;
#if defined(__APPLE__)
        if (st.st_flags & UF_HIDDEN) continue;
#endif
        if (S_ISREG(st.st_mode)) ch_list_add(l, sub, e->d_name, (long long)st.st_size, (long long)st.st_mtime);
        else if (!sub && S_ISDIR(st.st_mode) && ch_name_ok(e->d_name))
            ch_scan_open(l, openat(dirfd(d), e->d_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC), e->d_name, seen);
    }
    closedir(d);
}
static void ch_scan(ChList *l, const char *sub, int *seen) { ch_scan_open(l, open(ch_folder, O_RDONLY | O_DIRECTORY | O_CLOEXEC), sub, seen); }
/* Opened from folder to file without following links, so that what is read is what was listed */
static ChHandle ch_open(const char *name, long long *size)
{
    const char *slash = strchr(name, '/');
    int root = open(ch_folder, O_RDONLY | O_DIRECTORY | O_CLOEXEC), dir = root, f = -1;
    struct stat st;
    if (root < 0) return CH_NONE;
    if (slash) {
        char sub[CH_NAME];
        snprintf(sub, sizeof sub, "%.*s", (int)(slash - name), name);
        dir = openat(root, sub, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    }
    if (dir >= 0) f = openat(dir, slash ? slash + 1 : name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (dir >= 0 && dir != root) close(dir);
    close(root);
    if (f >= 0 && (fstat(f, &st) || !S_ISREG(st.st_mode))) { close(f); f = -1; }
    if (f >= 0) *size = (long long)st.st_size;
    return f;
}
static size_t ch_read(ChHandle f, void *out, long long at, size_t n)
{
    ssize_t got = pread(f, out, n, (off_t)at);
    return got > 0 ? (size_t)got : 0;
}
static void ch_close(ChHandle f) { close(f); }
#endif

/* ---- PDF pages and large pictures (macOS) --------------------------------------------------------------- */
#if defined(__APPLE__)
typedef struct { ChHandle file; } ChSource;
static size_t ch_source_read(void *info, void *out, off_t at, size_t n) { return ch_read(((ChSource *)info)->file, out, (long long)at, n); }
static void ch_source_release(void *info) { ch_close(((ChSource *)info)->file); free(info); }
/* Takes the file over: it is closed with the provider. Read piece by piece, never mapped: a file that changes
 * meanwhile is a damaged chart, not a crash. */
static CGDataProviderRef ch_provider(ChHandle file, long long size)
{
    static const CGDataProviderDirectCallbacks calls = {0, NULL, NULL, ch_source_read, ch_source_release};
    ChSource *s = (ChSource *)malloc(sizeof *s);
    CGDataProviderRef p;
    if (!s) { ch_close(file); return NULL; }
    s->file = file;
    if (!(p = CGDataProviderCreateDirect(s, (off_t)size, &calls))) ch_source_release(s);
    return p;
}
static CGPDFDocumentRef ch_pdf_open(ChHandle file, long long size)
{
    CGDataProviderRef p = ch_provider(file, size);
    CGPDFDocumentRef d = p ? CGPDFDocumentCreateWithProvider(p) : NULL;
    CGDataProviderRelease(p);
    return d;
}
static int ch_pdf_pages(const char *name)
{
    long long size = 0;
    ChHandle file = ch_open(name, &size);
    CGPDFDocumentRef d;
    size_t pages;
    if (file == CH_NONE) return 0;
    if (size <= 0 || size > CH_FILE_MAX) { ch_close(file); return 0; }
    d = ch_pdf_open(file, size);
    pages = d && CGPDFDocumentIsUnlocked(d) ? CGPDFDocumentGetNumberOfPages(d) : 0;
    CGPDFDocumentRelease(d);
    return pages < 100000 ? (int)pages : 0;
}

static CFMutableDataRef ch_encode(CGImageRef image, CFStringRef type, double quality)
{
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    CGImageDestinationRef out = data ? CGImageDestinationCreateWithData(data, type, 1, NULL) : NULL;
    CFNumberRef q = CFNumberCreate(NULL, kCFNumberDoubleType, &quality);
    const void *key = kCGImageDestinationLossyCompressionQuality, *value = q;
    CFDictionaryRef how = q ? CFDictionaryCreate(NULL, &key, &value, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks) : NULL;
    int ok = 0;
    if (out) {
        CGImageDestinationAddImage(out, image, how);
        ok = CGImageDestinationFinalize(out);
        CFRelease(out);
    }
    if (how) CFRelease(how);
    if (q) CFRelease(q);
    if (data && !ok) { CFRelease(data); data = NULL; }
    return data;
}
/* PNG or JPEG, whichever is smaller: line drawings are PNG, shaded relief and photographs JPEG */
static int ch_answer(ChSlot *s, CGContextRef ctx)
{
    CGImageRef image = CGBitmapContextCreateImage(ctx);
    CFMutableDataRef png = image ? ch_encode(image, CFSTR("public.png"), 1.0) : NULL;
    CFMutableDataRef jpeg = image ? ch_encode(image, CFSTR("public.jpeg"), 0.85) : NULL;
    CFMutableDataRef best = !jpeg || (png && CFDataGetLength(png) <= CFDataGetLength(jpeg)) ? png : jpeg;
    if (best && (s->data = (char *)malloc((size_t)CFDataGetLength(best))) != NULL) {
        s->size = (size_t)CFDataGetLength(best);
        memcpy(s->data, CFDataGetBytePtr(best), s->size);
    }
    if (png) CFRelease(png);
    if (jpeg) CFRelease(jpeg);
    CGImageRelease(image);
    return s->data ? 1 : ch_fail(s, "Out of memory");
}
static CGContextRef ch_canvas(size_t w, size_t h)
{
    CGColorSpaceRef colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef ctx = CGBitmapContextCreate(NULL, w, h, 8, 0, colors, (CGBitmapInfo)kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Host);
    CGColorSpaceRelease(colors);
    if (!ctx) return NULL;
    CGContextSetRGBFillColor(ctx, 1, 1, 1, 1);
    CGContextFillRect(ctx, CGRectMake(0, 0, (CGFloat)w, (CGFloat)h));
    CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
    return ctx;
}
static int ch_pdf(ChSlot *s, ChHandle file, long long size)
{
    CGPDFDocumentRef d = ch_pdf_open(file, size);
    CGPDFPageRef page;
    CGContextRef ctx = NULL;
    CGRect box;
    double w, h, scale;
    int turn, ok;
    if (!d) return ch_fail(s, "This PDF file is damaged.");
    if (!CGPDFDocumentIsUnlocked(d)) {
        CGPDFDocumentRelease(d);
        return ch_fail(s, "This PDF is protected by a password.");
    }
    page = CGPDFDocumentGetPage(d, (size_t)s->page);   /* counts from 1 */
    box = page ? CGRectStandardize(CGPDFPageGetBoxRect(page, kCGPDFCropBox)) : CGRectZero;
    turn = page ? (CGPDFPageGetRotationAngle(page) % 360 + 360) % 360 / 90 : 0;
    w = turn % 2 ? box.size.height : box.size.width;
    h = turn % 2 ? box.size.width : box.size.height;
    if (w > 0 && h > 0) {
        scale = CH_PDF_HEIGHT / h;
        if (w * scale > CH_PDF_WIDTH) scale = CH_PDF_WIDTH / w;
        ctx = ch_canvas((size_t)(w * scale + 0.999), (size_t)(h * scale + 0.999));
    }
    if (ctx) {
        CGContextScaleCTM(ctx, scale, scale);
        /* the page's own rotation, clockwise in quarters (CGPDFPageGetDrawingTransform does not enlarge) */
        if (turn == 0) CGContextTranslateCTM(ctx, -CGRectGetMinX(box), -CGRectGetMinY(box));
        else if (turn == 1) CGContextConcatCTM(ctx, CGAffineTransformMake(0, -1, 1, 0, -CGRectGetMinY(box), CGRectGetMaxX(box)));
        else if (turn == 2) CGContextConcatCTM(ctx, CGAffineTransformMake(-1, 0, 0, -1, CGRectGetMaxX(box), CGRectGetMaxY(box)));
        else CGContextConcatCTM(ctx, CGAffineTransformMake(0, 1, -1, 0, CGRectGetMaxY(box), -CGRectGetMinX(box)));
        CGContextClipToRect(ctx, box);
        CGContextDrawPDFPage(ctx, page);
        ok = ch_answer(s, ctx);
        CGContextRelease(ctx);
    } else ok = ch_fail(s, page ? "This page cannot be drawn." : "This PDF has no such page.");
    CGPDFDocumentRelease(d);
    return ok;
}
/* A picture too large for the page, at the size the full screen view can use, upright as its camera data says */
static int ch_reduce(ChSlot *s, ChHandle file, long long size)
{
    CGDataProviderRef p = ch_provider(file, size);
    CGImageSourceRef source = p ? CGImageSourceCreateWithDataProvider(p, NULL) : NULL;
    int side = CH_REDUCED, ok = 0;
    CFNumberRef longest = CFNumberCreate(NULL, kCFNumberIntType, &side);
    const void *keys[3] = {kCGImageSourceCreateThumbnailFromImageAlways, kCGImageSourceCreateThumbnailWithTransform, kCGImageSourceThumbnailMaxPixelSize};
    const void *values[3] = {kCFBooleanTrue, kCFBooleanTrue, longest};
    CFDictionaryRef how = longest ? CFDictionaryCreate(NULL, keys, values, 3, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks) : NULL;
    CGImageRef image = source && how ? CGImageSourceCreateThumbnailAtIndex(source, 0, how) : NULL;
    CGContextRef ctx = image ? ch_canvas(CGImageGetWidth(image), CGImageGetHeight(image)) : NULL;
    if (ctx) {
        CGContextDrawImage(ctx, CGRectMake(0, 0, (CGFloat)CGImageGetWidth(image), (CGFloat)CGImageGetHeight(image)), image);
        ok = ch_answer(s, ctx);
        CGContextRelease(ctx);
    } else ch_fail(s, "This picture is damaged.");
    CGImageRelease(image);
    if (how) CFRelease(how);
    if (longest) CFRelease(longest);
    if (source) CFRelease(source);
    CGDataProviderRelease(p);
    return ok;
}
#else
static int ch_pdf_pages(const char *name) { (void)name; return 0; }
static int ch_pdf(ChSlot *s, ChHandle file, long long size)
{
    (void)size;
    ch_close(file);
    return ch_fail(s, "PDF charts need macOS. Save the page as PNG or JPG.");
}
static int ch_reduce(ChSlot *s, ChHandle file, long long size)
{
    ch_close(file);
    if (size > CH_AS_IS) snprintf(s->error, sizeof s->error, "This picture is too large (%.1f MB). Save it below 3 MB.", size / 1048576.0);
    else ch_fail(s, CH_TOO_MANY);
    return 0;
}
#endif

/* ---- Requests ------------------------------------------------------------------------------------------- */
typedef struct { char *text; size_t len, cap; int ok; } ChText;
static void ch_put(ChText *t, const char *s)
{
    size_t n = strlen(s);
    if (t->len + n + 1 > t->cap) {
        size_t cap = (t->len + n + 1) * 2 + 4096;
        char *more = t->ok ? (char *)realloc(t->text, cap) : NULL;
        if (!more) { t->ok = 0; return; }
        t->text = more;
        t->cap = cap;
    }
    memcpy(t->text + t->len, s, n + 1);
    t->len += n;
}
static int ch_listing(ChSlot *s)
{
    ChList old = s->list, list;
    ChText t = {NULL, 0, 0, 1};
    int seen = 0, i, k;
    memset(&s->list, 0, sizeof s->list);
    memset(&list, 0, sizeof list);
    if (!ch_folder[0] || !ch_make_folder()) {
        ch_list_free(&old);
        return ch_fail(s, "The folder X-Plane 12 > Output > A380X charts cannot be opened.");
    }
    ch_scan(&list, NULL, &seen);
    if (list.count) qsort(list.file, (size_t)list.count, sizeof *list.file, ch_compare);
    while (list.count > CH_FILES) { free(list.file[--list.count].name); ++list.more; }
    ch_put(&t, "{\"files\":[");
    for (i = 0, k = 0; i < list.count && !ch_abort; ++i) {
        ChFile *f = &list.file[i];
        const char *c;
        char tail[32], one[3] = {'\\', 0, 0};
        if (f->pdf) {   /* both lists are sorted: an unchanged PDF is not opened again to count its pages */
            while (k < old.count && ch_compare(&old.file[k], f) < 0) ++k;
            f->pages = k < old.count && !strcmp(old.file[k].name, f->name) && old.file[k].size == f->size &&
                       old.file[k].time == f->time ? old.file[k].pages : ch_pdf_pages(f->name);
        }
        ch_put(&t, i ? ",[\"" : "[\"");
        for (c = f->name; *c; ++c) { one[1] = *c; ch_put(&t, *c == '"' || *c == '\\' ? one : one + 1); }
        snprintf(tail, sizeof tail, "\",\"%s\",%d]", f->pdf ? "PDF" : "IMAGE", f->pages);
        ch_put(&t, tail);
    }
    {
        char tail[40];
        snprintf(tail, sizeof tail, "],\"more\":%d}", list.more);
        ch_put(&t, tail);
    }
    ch_list_free(&old);
    s->list = list;
    s->data = t.text;
    s->size = t.len;
    return t.ok ? 1 : ch_fail(s, "Out of memory");
}

static unsigned ch_u16(const unsigned char *p) { return (unsigned)p[0] << 8 | p[1]; }
/* Pixels of a PNG or JPEG from its header, 0 = neither */
static double ch_pixels(const unsigned char *d, size_t n)
{
    size_t at = 2;
    if (n >= 24 && !memcmp(d, "\x89PNG\r\n\x1a\n", 8))
        return (ch_u16(d + 16) * 65536.0 + ch_u16(d + 18)) * (ch_u16(d + 20) * 65536.0 + ch_u16(d + 22));
    if (n < 4 || d[0] != 0xFF || d[1] != 0xD8) return 0;
    while (at + 9 < n && d[at] == 0xFF) {   /* the frame header: C0..CF without the tables C4, C8, CC */
        unsigned m = d[at + 1];
        if (m == 0xFF) { ++at; continue; }
        if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) return (double)ch_u16(d + at + 5) * ch_u16(d + at + 7);
        at += 2 + ch_u16(d + at + 2);
    }
    return 0;
}
static int ch_picture(ChSlot *s)
{
    const ChFile *f;
    ChHandle file;
    long long size = 0;
    double pixels;
    unsigned char *data;
    size_t got = 0, n = 0, want;
    if (s->index >= s->list.count) return ch_fail(s, "The list of charts has changed. Refresh it.");
    f = &s->list.file[s->index];
    if ((file = ch_open(f->name, &size)) == CH_NONE) return ch_fail(s, "This file is no longer there. Refresh the list.");
    if (size <= 0 || size > CH_FILE_MAX) {
        ch_close(file);
        return ch_fail(s, size > 0 ? "This file is larger than 256 MB." : "This file is empty.");
    }
    if (f->pdf) return ch_pdf(s, file, size);
    want = (size_t)(size > CH_AS_IS ? CH_AS_IS : size);
    if (!(data = (unsigned char *)malloc(want))) { ch_close(file); return ch_fail(s, "Out of memory"); }
    while (got < want && (n = ch_read(file, data + got, (long long)got, want - got)) > 0) got += n;
    pixels = ch_pixels(data, got);
    if (got < want || pixels <= 0) {
        free(data);
        ch_close(file);
        return ch_fail(s, got < want ? "This file cannot be read." : "This file is not a PNG or JPG picture.");
    }
    if (size > CH_AS_IS || pixels > CH_PIXELS) {
        free(data);
        if (pixels <= CH_PIXELS_MAX) return ch_reduce(s, file, size);
        ch_close(file);
        return ch_fail(s, CH_TOO_MANY);
    }
    ch_close(file);
    s->data = (char *)data;
    s->size = got;
    return 1;
}
static void *ch_worker(void *arg)
{
    ChSlot *s = (ChSlot *)arg;
    int ok = s->index < 0 ? ch_listing(s) : ch_picture(s);
    if (ok) s->error[0] = 0;
    else { free(s->data); s->data = NULL; s->size = 0; }
    pthread_mutex_lock(&ch_lock);
    s->worker_done = 1;
    pthread_mutex_unlock(&ch_lock);
    return NULL;
}
static void ch_join(ChSlot *s)
{
    if (!s->running) return;
    pthread_join(s->thread, NULL);
    s->running = 0;
}

/* ---- API ------------------------------------------------------------------------------------------------ */
void a380x_charts_init(const char *folder)
{
    a380x_charts_shutdown();
    snprintf(ch_folder, sizeof ch_folder, "%s", folder && strlen(folder) < sizeof ch_folder ? folder : "");
#if defined(_WIN32)
    {   /* The files' names are kept in UTF-8, so the folder is too: X-Plane may give it in the system's code page. */
        wchar_t wide[2048];
        if (ch_folder[0] && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, ch_folder, -1, wide, 2048) &&
            (!MultiByteToWideChar(CP_ACP, 0, ch_folder, -1, wide, 2048) ||
             !WideCharToMultiByte(CP_UTF8, 0, wide, -1, ch_folder, sizeof ch_folder, NULL, NULL))) ch_folder[0] = 0;
    }
#endif
}

void a380x_charts_shutdown(void)
{
    int i;
    ch_abort = 1;
    for (i = 0; i < CH_SLOTS; ++i) {
        ch_join(&ch_slot[i]);
        free(ch_slot[i].data);
        ch_list_free(&ch_slot[i].list);
        memset(&ch_slot[i], 0, sizeof ch_slot[i]);
    }
    ch_abort = 0;
}

int a380x_charts_get(int slot, const char *what)
{
    pthread_attr_t attr;
    ChSlot *s;
    char end;
    int index = -1, page = 0, ok;
    if (slot < 0 || slot >= CH_SLOTS || !what || ch_slot[slot].state == 1) return 0;
    s = &ch_slot[slot];
    ch_join(s);
    a380x_charts_free(slot);
    if (strcmp(what, "charts") && (sscanf(what, "chart/%6d/%5d%c", &index, &page, &end) != 2 || index < 0 || page < 1)) {
        ch_fail(s, "The list of charts has changed. Refresh it.");
        s->state = 3;
        return 1;
    }
    s->index = index;
    s->page = page;
    s->worker_done = 0;
    if (pthread_attr_init(&attr)) return 0;
    pthread_attr_setstacksize(&attr, 4u << 20);   /* nested drawings in a PDF need more than the 512 kB of macOS */
    ok = !pthread_create(&s->thread, &attr, ch_worker, s);
    pthread_attr_destroy(&attr);
    s->running = s->state = ok;
    return ok;
}

int a380x_charts_poll(int slot, const char **data, size_t *size, const char **error)
{
    ChSlot *s;
    int done;
    if (slot < 0 || slot >= CH_SLOTS) return 0;
    s = &ch_slot[slot];
    if (s->state == 1) {
        pthread_mutex_lock(&ch_lock);
        done = s->worker_done;
        pthread_mutex_unlock(&ch_lock);
        if (!done) return 0;
        ch_join(s);
        s->state = s->data ? 2 : 3;
    }
    if (s->state == 2) { if (data) *data = s->data; if (size) *size = s->size; return 1; }
    if (s->state == 3) { if (error) *error = s->error; return -1; }
    return 0;
}

void a380x_charts_free(int slot)
{
    ChSlot *s;
    if (slot < 0 || slot >= CH_SLOTS) return;
    s = &ch_slot[slot];
    if (s->state == 1) return;     /* still running: its answer is dropped by the next a380x_charts_get / shutdown */
    free(s->data);
    s->data = NULL;
    s->size = 0;
    s->error[0] = 0;
    s->state = 0;
}
