/* a380x_json_number() against printf: millions of values of every size, the same text. */
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#if defined(__GNUC__) && !defined(__clang__)   /* GCC/MinGW only: Apple clang rejects the unknown warning under -Werror */
#pragma GCC diagnostic ignored "-Wformat-truncation"
#endif
#include "a380x_json_number.h"
static long n;
static void same(double v, int d)
{
    char a[64], b[64];
    int k = a380x_json_number(a, v, d);
    snprintf(b, sizeof b, "%.*g", d, v);
    if (strcmp(a, b) || k != (int)strlen(b)) { printf("%.17g with %d digits: %s, printf %s\n", v, d, a, b); exit(1); }
    ++n;
}
static void fixed(double v)
{
    char a[400], b[400];
    for (int d = 0; d <= 6; ++d) {
        int k = a380x_json_fixed(a, v, d);
        snprintf(b, sizeof b, "%.*f", d, v);
        if (strcmp(a, b) || k != (int)strlen(b)) { printf("%.17g with %d places: %s, printf %s\n", v, d, a, b); exit(1); }
        ++n;
    }
}
#define BOTH(size, ...) do { char a[200], b[200]; int x, y; memset(a, 7, sizeof a); memset(b, 7, sizeof b); \
    x = a380x_format(a, size, __VA_ARGS__); y = snprintf(b, size, __VA_ARGS__); assert(x == y && !memcmp(a, b, size)); ++n; } while (0)
int main(void)
{
    static const double edge[] = {0, -0.0, 1, -1, 0.5, 0.1, 0.01, 0.001, 0.0009999, 0.00100000005, 9.9999999999, 9.99999999996, 99999.95, 999999.5, 999999.4,
        0.09999999999999, 1e9, 9999999999.0, 9999999998.5, 9999999999.4, 1e10, 1e15, 1e-300, 1e300, 17179869183.0, 123456.5, 0.125, 2.5, 1.0000000005, 359.99999999999};
    unsigned long long x = 88172645463325252ULL;
    for (unsigned i = 0; i < sizeof edge / sizeof *edge; ++i) for (int d = 1; d <= 15; ++d) { same(edge[i], d); same(-edge[i], d); fixed(edge[i]); fixed(-edge[i]); }
    for (long i = 0; i < 1500000; ++i) {
        double v;
        x ^= x << 13; x ^= x >> 7; x ^= x << 17;
        v = (double)(x >> 11) / 9007199254740992.0 * pow(10, (double)(x % 17) - 5);
        if (x & 64) v = -v;
        if ((x & 0x300) == 0) v = (double)(float)v;
        if ((x & 0xc00) == 0) v = floor(v * 1000) / 1000;
        same(v, 10); same(v, 6);
        if (!(i & 3)) fixed(v);
    }
    BOTH(200, "plain"); BOTH(200, "%s/%d:%u,%c%%", "name", -2147483647 - 1, 4294967295u, 'x');
    BOTH(200, "[%.1f,%.2f,%.10g,%.0f]%s", 1.25, -0.001, 3.14159265358979, 17179869183.0, "");
    BOTH(200, "%.17g %04x %s", 0.1, 255, "falls back"); BOTH(200, "%s %5d", "falls back late", 3);
    BOTH(8, "%s", "1234567"); BOTH(8, "%s", "12345678"); BOTH(8, "abc%d", 123456);
    printf("JSON numbers: %ld texts equal to printf's passed\n", n);
    return 0;
}
