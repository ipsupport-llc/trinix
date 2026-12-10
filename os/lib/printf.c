/* printf.c - the printf family (split from stdio.c). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <math.h>
#include "fpconv.h"

long __fmt64(char *buf, long long *a, long base, long is_signed, long upper);

/* ---- printf ---- */

struct sink { FILE *f; char *s; long cap, n; };

static void out(struct sink *k, int c)
{
    if (k->f) putc(c, k->f);
    else if (k->n < k->cap - 1) k->s[k->n] = c;
    k->n++;
}

static void pad(struct sink *k, int c, int n) { while (n-- > 0) out(k, c); }

/* %e %f %g: the machine's exact decimal digits (fpconv.h), rounded
 * half to even */

static void emit_float(struct sink *k, char *body, int len, int width, int left, int zero, char sign)
{
    int total = len + (sign != 0);
    if (!left && !zero) pad(k, ' ', width - total);
    if (sign) out(k, sign);
    if (!left && zero) pad(k, '0', width - total);
    for (int i = 0; i < len; i++) out(k, body[i]);
    if (left) pad(k, ' ', width - total);
}

static void fmt_float(struct sink *k, double v, int c, int prec, int width, int left, int zero, char sign, int alt)
{
    long x;
    int up = c == 'E' || c == 'F' || c == 'G', sg, cls, g = c == 'g' || c == 'G', n, i;
    char small[80], *dig, *body;
    long cap;
    if (prec < 0) prec = 6;
    if (g && prec == 0) prec = 1;
    if (v != v || v == HUGE_VAL || v == -HUGE_VAL) {
        char *t = v != v ? (up ? "NAN" : "nan") : (up ? "INF" : "inf");
        emit_float(k, t, 3, width, left, 0, v < 0 ? '-' : sign);
        return;
    }
    if (g) {                                   /* pick the style by the exponent */
        cap = __fp_digits_len(&v, 'e', prec);
        dig = cap < 80 ? small : malloc(cap);
        __fp_digits(&v, 'e', prec, dig, &x, &sg);
        if (dig != small) free(dig);
        if (x < -4 || x >= prec) { c = up ? 'E' : 'e'; prec = prec - 1; }
        else { c = 'f'; prec = prec - 1 - (int)x; }
    }
    int mode = c == 'f' || c == 'F' ? 'f' : 'e';
    int nd = mode == 'e' ? prec + 1 : prec;
    cap = __fp_digits_len(&v, mode, nd);
    dig = malloc(cap);
    body = malloc(cap + 16);
    cls = __fp_digits(&v, mode, nd, dig, &x, &sg);
    n = 0;
    if (mode == 'f') {
        long len = (long)strlen(dig), ip = x;    /* digits before the point */
        if (ip > 0) for (i = 0; i < ip; i++) body[n++] = dig[i];
        else body[n++] = '0';
        if (prec > 0 || alt) body[n++] = '.';
        for (i = 0; i < prec; i++) {
            long j = ip + i;                     /* index into dig */
            body[n++] = j < 0 ? '0' : j < len ? dig[j] : '0';
        }
    } else {
        body[n++] = dig[0];
        if (prec > 0 || alt) body[n++] = '.';
        for (i = 1; i <= prec; i++) body[n++] = dig[i];
        body[n++] = up ? 'E' : 'e';
        body[n++] = x < 0 ? '-' : '+';
        if (x < 0) x = -x;
        char e[12];
        int ne = 0;
        do { e[ne++] = (char)('0' + x % 10); x = x / 10; } while (x);
        if (ne < 2) e[ne++] = '0';
        while (ne > 0) body[n++] = e[--ne];
    }
    if (g && !alt) {                           /* %g drops trailing zeros */
        int ep = n;
        for (i = 0; i < n; i++) if (body[i] == 'e' || body[i] == 'E') ep = i;
        int dot = -1;
        for (i = 0; i < ep; i++) if (body[i] == '.') dot = i;
        if (dot >= 0) {
            int end = ep;
            while (end > dot + 1 && body[end - 1] == '0') end--;
            if (end == dot + 1) end = dot;
            memmove(body + end, body + ep, n - ep);
            n = end + (n - ep);
        }
    }
    (void)cls;
    emit_float(k, body, n, width, left, zero, sg < 0 ? '-' : sign);
    free(dig);
    free(body);
}

#ifndef __trivm__
/* %a on a binary machine: 0x1.hhhp+d (fpconv.h's __fp_hex), the zeros
 * of a 0 flag after the 0x */
static void fmt_hex(struct sink *k, double v, int c, int prec, int width, int left, int zero, char sign, int alt)
{
    char body[48];
    int up = c == 'A', n, i;
    if (v < 0 || (v == 0 && 1 / v < 0)) { sign = '-'; v = -v; }
    if (v != v || v == HUGE_VAL) {
        emit_float(k, v != v ? (up ? "NAN" : "nan") : (up ? "INF" : "inf"), 3, width, left, 0, v != v ? 0 : sign);
        return;
    }
    n = __fp_hex(&v, prec, up, body);
    if (alt && body[1] != '.') {                 /* %#a: always a point */
        memmove(body + 2, body + 1, n);
        body[1] = '.';
        n++;
    }
    int total = n + 2 + (sign != 0);
    if (!left && !zero) pad(k, ' ', width - total);
    if (sign) out(k, sign);
    out(k, '0');
    out(k, up ? 'X' : 'x');
    if (!left && zero) pad(k, '0', width - total);
    for (i = 0; i < n; i++) out(k, body[i]);
    if (left) pad(k, ' ', width - total);
}
#endif

static int doprint(struct sink *k, char *fmt, va_list ap)
{
    char num[64];
    for (; *fmt; fmt++) {
        if (*fmt != '%') { out(k, *fmt); continue; }
        fmt++;
        int left = 0, zero = 0, plus = 0, space = 0, width = 0, prec = -1, alt = 0;
        for (;; fmt++) {
            if (*fmt == '-') left = 1;
            else if (*fmt == '0') zero = 1;
            else if (*fmt == '+') plus = 1;
            else if (*fmt == ' ') space = 1;
            else if (*fmt == '#') alt = 1;
            else break;
        }
        if (*fmt == '*') { width = va_arg(ap, int); fmt++; if (width < 0) { left = 1; width = -width; } }
        else while (*fmt >= '0' && *fmt <= '9') width = width * 10 + *fmt++ - '0';
        if (*fmt == '.') {
            fmt++;
            prec = 0;
            if (*fmt == '*') { prec = va_arg(ap, int); fmt++; }
            else while (*fmt >= '0' && *fmt <= '9') prec = prec * 10 + *fmt++ - '0';
        }
        int longs = 0;
        while (*fmt == 'l' || *fmt == 'h' || *fmt == 'z' || *fmt == 'j' || *fmt == 't' || *fmt == 'q' || *fmt == 'L') {
            if (*fmt == 'l') longs++;
            if (*fmt == 'j' || *fmt == 'q') longs = 2;
#ifndef __trivm__
            if ((*fmt == 'z' || *fmt == 't') && !longs) longs = 1;   /* size_t, ptrdiff_t: a long */
#endif
            fmt++;
        }
        int c = *fmt;
        if (longs >= 2 && (c == 'd' || c == 'i' || c == 'u' || c == 'x' || c == 'X' || c == 'o')) {
            long long v = va_arg(ap, long long);
            char digits[70];
            int base = c == 'x' || c == 'X' ? 16 : c == 'o' ? 8 : 10;
            int n = (int)__fmt64(digits, &v, base, c == 'd' || c == 'i', c == 'X');
            int neg = digits[0] == '-', nd = n - neg;
            char sign = neg ? '-' : plus ? '+' : space ? ' ' : 0;
            int zeros = prec > nd ? prec - nd : 0;
            int len = nd + zeros + (sign != 0);
            if (!left && !zero) pad(k, ' ', width - len);
            if (sign) out(k, sign);
            if (!left && zero) pad(k, '0', width - len);
            pad(k, '0', zeros);
            for (int i = neg; i < n; i++) out(k, digits[i]);
            if (left) pad(k, ' ', width - len);
            continue;
        }
        if (c == 's') {
            char *s = va_arg(ap, char *);
            if (!s) s = "(null)";
            int len = (int)strlen(s);
            if (prec >= 0 && len > prec) len = prec;
            if (!left) pad(k, ' ', width - len);
            for (int i = 0; i < len; i++) out(k, s[i]);
            if (left) pad(k, ' ', width - len);
            continue;
        }
        if (c == 'c') {
            if (!left) pad(k, ' ', width - 1);
            out(k, va_arg(ap, int));
            if (left) pad(k, ' ', width - 1);
            continue;
        }
        if (c == 'd' || c == 'i' || c == 'u' || c == 'x' || c == 'X' || c == 'o' || c == 'p') {
            long v = va_arg(ap, long);
            int base = c == 'x' || c == 'X' || c == 'p' ? 16 : c == 'o' ? 8 : 10;
            int neg = 0, n = 0;
            char *digits = c == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
#ifdef __trivm__
            if (v < 0) { neg = 1; v = -v; }
            do { num[n++] = digits[v % base]; v /= base; } while (v);
#else
            /* LP64: without l the argument is an int (its register holds
             * it sign-extended); u, x, X, o and p print unsigned */
            unsigned long u = (unsigned long)v;
            if (!longs && c != 'p') u = c == 'd' || c == 'i' ? (unsigned long)(long)(int)v : (unsigned int)v;
            if ((c == 'd' || c == 'i') && (long)u < 0) { neg = 1; u = -u; }
            do { num[n++] = digits[u % base]; u /= base; } while (u);
#endif
            while (n < prec) num[n++] = '0';
            char sign = neg ? '-' : plus ? '+' : space ? ' ' : 0;
            int len = n + (sign != 0);
            if (!left && !zero) pad(k, ' ', width - len);
            if (sign) out(k, sign);
            if (!left && zero) pad(k, '0', width - len);
            while (n > 0) out(k, num[--n]);
            if (left) pad(k, ' ', width - len);
            continue;
        }
        if (c == 'f' || c == 'F' || c == 'g' || c == 'G' || c == 'e' || c == 'E') {
            double v = va_arg(ap, double);
            fmt_float(k, v, c, prec, width, left, zero, plus ? '+' : space ? ' ' : 0, alt);
            continue;
        }
#ifndef __trivm__
        if (c == 'a' || c == 'A') {
            double v = va_arg(ap, double);
            fmt_hex(k, v, c, prec, width, left, zero, plus ? '+' : space ? ' ' : 0, alt);
            continue;
        }
#endif
        if (c == '%') { out(k, '%'); continue; }
        if (!c) break;
        out(k, '%');
        out(k, c);
    }
    if (!k->f && k->cap > 0) k->s[k->n < k->cap ? k->n : k->cap - 1] = 0;
    return (int)k->n;
}

int vfprintf(FILE *f, char *fmt, va_list ap)
{
    struct sink k;
    k.f = f; k.s = 0; k.cap = 0; k.n = 0;
    flockfile(f);                      /* one call's output stays together */
    int r = doprint(&k, fmt, ap);
    funlockfile(f);
    return r;
}

int vsnprintf(char *s, size_t n, char *fmt, va_list ap)
{
    struct sink k;
    k.f = 0; k.s = s; k.cap = n; k.n = 0;
    return doprint(&k, fmt, ap);
}

int vsprintf(char *s, char *fmt, va_list ap) { return vsnprintf(s, 1000000000, fmt, ap); }
int vprintf(char *fmt, va_list ap) { return vfprintf(stdout, fmt, ap); }

int printf(char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vfprintf(stdout, fmt, ap);
    va_end(ap);
    return r;
}

int fprintf(FILE *f, char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vfprintf(f, fmt, ap);
    va_end(ap);
    return r;
}

int sprintf(char *s, char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsprintf(s, fmt, ap);
    va_end(ap);
    return r;
}

int snprintf(char *s, size_t n, char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(s, n, fmt, ap);
    va_end(ap);
    return r;
}

