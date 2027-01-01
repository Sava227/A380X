/* SPDX-License-Identifier: GPL-3.0-or-later
 * Numbers of the display data as text, as printf's %.<digits>g writes them (digits 1..15), several times faster: some 600 of them go to
 * the displays for every frame of the simulator. What is outside the usual range goes to printf itself. */
#ifndef A380X_JSON_NUMBER_H
#define A380X_JSON_NUMBER_H
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static inline int a380x_json_digits(char *to, uint64_t n)
{
    char t[20];
    int k = 0, i;
    do { t[k++] = (char)('0' + n % 10); n /= 10; } while (n);
    for (i = 0; i < k; ++i) to[i] = t[k - 1 - i];
    return k;
}
/* to: 40 characters. Returns the length. */
static inline int a380x_json_number(char *to, double value, int digits)
{
    static const double ten[19] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18};
    const double a = fabs(value);
    char *p = to;
    if (!(a >= 1e-3) || digits < 1 || digits > 15 || a >= ten[digits] - 1.0) {
        if (a == 0.0 && !signbit(value)) { to[0] = '0'; to[1] = 0; return 1; }
        return snprintf(to, 40, "%.*g", digits, value);
    }
    if (value < 0) *p++ = '-';
    if (a == floor(a)) { p += a380x_json_digits(p, (uint64_t)a); *p = 0; return (int)(p - to); }
    {
        int whole = a >= 1.0 ? 1 : a >= 0.1 ? 0 : a >= 0.01 ? -1 : -2;   /* digits before the point; negative: zeros behind it */
        int places, k;
        double scaled, half;
        uint64_t n, unit;
        if (a >= 1.0) while (a >= ten[whole]) ++whole;
        places = digits - whole;
        scaled = a * ten[places];
        n = (uint64_t)scaled;
        half = scaled - (double)n - 0.5;
        if (fabs(half) < 1e-3 || digits > 12) return snprintf(to, 40, "%.*g", digits, value);   /* too near the middle to round here */
        if (half > 0) ++n;
        unit = (uint64_t)ten[places];
        p += a380x_json_digits(p, n / unit);
        n %= unit;
        if (n) {
            char *f;
            *p++ = '.';
            f = p;
            for (k = places - 1; k >= 0; --k) { f[k] = (char)('0' + n % 10); n /= 10; }
            p += places;
            while (p[-1] == '0') --p;
        }
        *p = 0;
        return (int)(p - to);
    }
}
/* As printf's %.<places>f, places 0..6. to: 340 characters (a huge number goes to printf). */
static inline int a380x_json_fixed(char *to, double value, int places)
{
    static const double ten[7] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6};
    const double a = fabs(value);
    char *p = to;
    double scaled, part;
    uint64_t n, unit;
    int k;
    if (!(a < 1e9) || places < 0 || places > 6) return snprintf(to, 340, "%.*f", places, value);
    scaled = a * ten[places];
    n = (uint64_t)scaled;
    part = scaled - (double)n - 0.5;
    if (fabs(part) < 1e-3) return snprintf(to, 340, "%.*f", places, value);
    if (part > 0) ++n;
    if (signbit(value)) *p++ = '-';
    unit = (uint64_t)ten[places];
    p += a380x_json_digits(p, n / unit);
    if (places) {
        *p++ = '.';
        n %= unit;
        for (k = places - 1; k >= 0; --k) { p[k] = (char)('0' + n % 10); n /= 10; }
        p += places;
    }
    *p = 0;
    return (int)(p - to);
}
/* vsnprintf for %s %d %u %c %% %.Nf and %.Ng; any other format goes to vsnprintf as a whole. */
static inline int a380x_vformat(char *to, size_t size, const char *format, va_list args)
{
    char number[340];
    size_t n = 0;
    const char *f = format;
    va_list again;
    va_copy(again, args);
    while (*f) {
        const char *text = number;
        int length, digits = -1;
        if (*f != '%') {
            const char *e = strchr(f, '%');
            text = f; length = (int)(e ? (size_t)(e - f) : strlen(f)); f += length;
        } else {
            ++f;
            if (*f == '.' && f[1] >= '0' && f[1] <= '9') {
                digits = 0;
                for (++f; *f >= '0' && *f <= '9' && digits < 100; ++f) digits = 10 * digits + (*f - '0');
            }
            if (*f == 's' && digits < 0) { text = va_arg(args, const char *); if (!text) goto other; length = (int)strlen(text); }
            else if (*f == 'd' && digits < 0) {
                const int v = va_arg(args, int);
                number[0] = '-';
                length = (v < 0) + a380x_json_digits(number + (v < 0), (uint64_t)(v < 0 ? -(int64_t)v : v));
            }
            else if (*f == 'u' && digits < 0) length = a380x_json_digits(number, va_arg(args, unsigned));
            else if (*f == 'c' && digits < 0) { number[0] = (char)va_arg(args, int); length = 1; }
            else if (*f == '%' && digits < 0) { number[0] = '%'; length = 1; }
            else if (*f == 'f' && digits >= 0) length = a380x_json_fixed(number, va_arg(args, double), digits);
            else if (*f == 'g' && digits > 0) length = a380x_json_number(number, va_arg(args, double), digits);
            else goto other;
            ++f;
        }
        if (n + (size_t)length >= size) goto other;      /* too long: printf cuts it and tells the length */
        memcpy(to + n, text, (size_t)length);
        n += (size_t)length;
    }
    if (n >= size) goto other;
    to[n] = 0;
    va_end(again);
    return (int)n;
other:
    {
        const int r = vsnprintf(to, size, format, again);
        va_end(again);
        return r;
    }
}
#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 3, 4)))
#endif
static inline int a380x_format(char *to, size_t size, const char *format, ...)
{
    va_list args;
    int r;
    va_start(args, format);
    r = a380x_vformat(to, size, format, args);
    va_end(args);
    return r;
}
#endif
