/* tyrt.c - the Tryton runtime (os/include/tryton.h, docs/TRYTON.md):
 * Python's meaning for integer division, strings, lists and printing.
 * Builds with trc (in libc) and with the host cc (tests/ty/run.sh). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <tryton.h>
#include <tytext.h>
#include "typrint.h"

/* every block here is text: never scanned by the collector */
static void *ty_alloc(long n) { return ty_gcleaf(n); }

/* ---- int ---- */
long ty_floordiv(long a, long b)
{
    if (!b) ty_fail("ZeroDivisionError", "division by zero");
    long q = a / b;
    if (q * b != a && (a < 0) != (b < 0)) q--;
    return q;
}

long ty_mod(long a, long b)
{
    if (!b) ty_fail("ZeroDivisionError", "division by zero");
    long r = a % b;
    if (r && (r < 0) != (b < 0)) r += b;
    return r;
}

long ty_pow(long a, long b)
{
    long r = 1;
    if (b < 0) ty_fatal("ValueError", "negative exponent: the result would be a float (no floats in Tryton v1)");
    while (b) {
        if (b % 2) r *= a;
        b /= 2;
        if (b) a *= a;
    }
    return r;
}

long ty_abs(long a) { return a < 0 ? -a : a; }

long ty_checkstep(long step)
{
    if (!step) ty_fail("ValueError", "range() arg 3 must not be zero");
    return step;
}

/* ---- a growing string ---- */
typedef struct { char *s; long n, cap; } Sb;

static void sb_addn(Sb *b, char *s, long n)
{
    if (b->n + n + 1 > b->cap) {
        long c = b->cap ? b->cap * 2 : 16;
        while (c < b->n + n + 1) c *= 2;
        char *p = ty_alloc(c);
        if (b->n) memcpy(p, b->s, b->n);
        b->s = p;
        b->cap = c;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}

static void sb_add(Sb *b, char *s) { sb_addn(b, s, strlen(s)); }
static void sb_addc(Sb *b, long c) { char t[1]; t[0] = (char)c; sb_addn(b, t, 1); }
static char *sb_done(Sb *b) { if (!b->s) return ""; return b->s; }

static char *ty_itoa(long v)
{
    char buf[32];
    int i = 31;
    long u = v < 0 ? -v : v;
    buf[i] = 0;
    do { buf[--i] = (char)('0' + u % 10); u /= 10; } while (u);
    if (v < 0) buf[--i] = '-';
    long n = 32 - i;
    char *p = ty_alloc(n);
    memcpy(p, buf + i, n);
    return p;
}

/* ---- any value, by type code ---- */
char *ty_tcnext(char *tc)
{
    if (*tc == 'L' || *tc == 'S' || *tc == 'K' || *tc == 'V' || *tc == 'I') return ty_tcnext(tc + 1);
    if (*tc == 'D') return ty_tcnext(ty_tcnext(tc + 1));
    if (*tc == '(') {
        tc++;
        while (*tc != ')') tc = ty_tcnext(tc);
    }
    return tc + 1;
}

long ty_cmp(long a, long b, char *tc)
{
    if (*tc == 'y') return ty_bcmp((TyBytes *)a, (TyBytes *)b);
    if (*tc == '(') {
        TyList *x = (TyList *)a, *y = (TyList *)b;
        tc++;
        for (long i = 0; i < x->len; i++, tc = ty_tcnext(tc)) {
            long c = ty_cmp(x->v[i], y->v[i], tc);
            if (c) return c;
        }
        return 0;
    }
    if (*tc == 'x' || *tc == 'o') return a != b;
    if (*tc == 'D' || *tc == 'S') return !ty_deq((TyDict *)a, (TyDict *)b);   /* == and != only */
    if (*tc == 's') {
        unsigned char *x = (unsigned char *)a, *y = (unsigned char *)b;
        while (*x && *x == *y) { x++; y++; }
        return (long)*x - (long)*y;
    }
    if (*tc == 'L') {
        TyList *x = (TyList *)a, *y = (TyList *)b;
        for (long i = 0; i < x->len && i < y->len; i++) {
            long c = ty_cmp(x->v[i], y->v[i], tc + 1);
            if (c) return c;
        }
        return x->len - y->len;
    }
    return a < b ? -1 : a > b;
}

static void repr_to(Sb *b, long v, char *tc);

static void srepr_to(Sb *b, char *s)
{
    long q = '\'';
    if (strchr(s, '\'') && !strchr(s, '"')) q = '"';
    sb_addc(b, q);
    for (; *s; s += ty_textwidth(s)) {
        long c = ty_textpoint(s);
        if (c == q || c == '\\') { sb_addc(b, '\\'); sb_addc(b, c); }
        else if (c == '\n') sb_add(b, "\\n");
        else if (c == '\t') sb_add(b, "\\t");
        else if (c == '\r') sb_add(b, "\\r");
        else if (!ty_printable(c)) {
            char h[11];
            long n = c < 256 ? 2 : c < 65536 ? 4 : 8;
            h[0] = '\\';
            h[1] = n == 2 ? 'x' : n == 4 ? 'u' : 'U';
            h[n + 2] = 0;
            for (long i = n + 1; i >= 2; i--, c /= 16) h[i] = "0123456789abcdef"[c % 16];
            sb_add(b, h);
        } else sb_addn(b, s, ty_textwidth(s));
    }
    sb_addc(b, q);
}

static void repr_to(Sb *b, long v, char *tc)
{
    if (*tc == 's') srepr_to(b, (char *)v);
    else if (*tc == 'y') sb_add(b, ty_brepr((TyBytes *)v));
    else if (*tc == 'x') {
        TyExc *e = (TyExc *)v;
        if (e->repr) sb_add(b, e->repr);
        else {
            sb_add(b, e->cls);
            sb_addc(b, '(');
            sb_add(b, e->args);
            sb_addc(b, ')');
        }
    } else if (*tc == '(') {
        TyList *l = (TyList *)v;
        sb_addc(b, '(');
        tc++;
        for (long i = 0; i < l->len; i++, tc = ty_tcnext(tc)) {
            if (i) sb_add(b, ", ");
            repr_to(b, l->v[i], tc);
        }
        sb_add(b, l->len == 1 ? ",)" : ")");
    }
    else if (*tc == 'D') {
        TyDict *d = (TyDict *)v;
        char *vt = ty_tcnext(tc + 1);
        long n = 0;
        sb_addc(b, '{');
        for (long i = 0; i < d->used; i++) {
            long *p = d->ent + i * TY_DENT;
            if (!p[0]) continue;
            if (n++) sb_add(b, ", ");
            repr_to(b, p[2], tc + 1);
            sb_add(b, ": ");
            repr_to(b, p[3], vt);
        }
        sb_addc(b, '}');
    } else if (*tc == 'K' || *tc == 'V' || *tc == 'I') {
        /* dict_keys([...]): the list of the view's elements */
        TyDict *d = (TyDict *)v;
        char *kt = tc + 2, *vt = ty_tcnext(tc + 2);
        long n = 0;
        sb_add(b, *tc == 'K' ? "dict_keys([" : *tc == 'V' ? "dict_values([" : "dict_items([");
        for (long i = 0; i < d->used; i++) {
            long *p = d->ent + i * TY_DENT;
            if (!p[0]) continue;
            if (n++) sb_add(b, ", ");
            if (*tc == 'I') sb_addc(b, '(');
            if (*tc != 'V') repr_to(b, p[2], kt);
            if (*tc == 'I') sb_add(b, ", ");
            if (*tc != 'K') repr_to(b, p[3], vt);
            if (*tc == 'I') sb_addc(b, ')');
        }
        sb_add(b, "])");
    } else if (*tc == 'S') {
        ty_fatal("TypeError", "a set cannot be printed in Tryton (CPython shows its hash order)");
    } else if (*tc == 'L') {
        TyList *l = (TyList *)v;
        sb_addc(b, '[');
        for (long i = 0; i < l->len; i++) {
            if (i) sb_add(b, ", ");
            repr_to(b, l->v[i], tc + 1);
        }
        sb_addc(b, ']');
    } else sb_add(b, ty_str(v, tc));
}

char *ty_repr(long v, char *tc)
{
    Sb b;
    b.s = 0; b.n = b.cap = 0;
    repr_to(&b, v, tc);
    return sb_done(&b);
}

char *ty_str(long v, char *tc)
{
    if (*tc == 's') return (char *)v;
    if (*tc == 'b') return v ? "True" : "False";
    if (*tc == 'i') return ty_itoa(v);
    if (*tc == 'x') return ((TyExc *)v)->str;
    return ty_repr(v, tc);
}

void ty_print(long v, char *tc) { fputs(ty_str(v, tc), stdout); }
void ty_puts(char *s) { fputs(s, stdout); }

long ty_minmax(long a, long b, char *tc, long max)
{
    long c = ty_cmp(b, a, tc);
    return (max ? c > 0 : c < 0) ? b : a;
}

/* ---- str ---- */
#ifndef __trivm__
long ty_textcount(const char *s, long n)
{
    long count = n;
    for (long i = 0; i < n; i++)
        if (((unsigned char)s[i] & 0xc0) == 0x80) count--;
    return count;
}
#endif

long ty_slen(char *s) { return ty_textcount(s, strlen(s)); }
long ty_strue(char *s) { return *s != 0; }

static char *snew(char *s, long n)
{
    char *p = ty_alloc(n + 1);
    memcpy(p, s, n);
    p[n] = 0;
    return p;
}

char *ty_scat(char *a, char *b)
{
    long n = strlen(a), m = strlen(b);
    if (!m) return a;
    if (!n) return b;
    char *p = ty_alloc(n + m + 1);
    memcpy(p, a, n);
    memcpy(p + n, b, m + 1);
    return p;
}

char *ty_scatn(long n, ...)
{
    va_list ap;
    Sb b;
    b.s = 0; b.n = b.cap = 0;
    va_start(ap, n);
    for (long i = 0; i < n; i++) sb_add(&b, va_arg(ap, char *));
    va_end(ap);
    return sb_done(&b);
}

char *ty_srep(char *s, long n)
{
    Sb b;
    b.s = 0; b.n = b.cap = 0;
    long m = strlen(s);
    for (long i = 0; i < n; i++) sb_addn(&b, s, m);
    return sb_done(&b);
}

#ifdef __trivm__
static char chr1[256][2];
#else
static char chr1[128][2];
#endif

char *ty_chr(long c)
{
    if (c < 0 || c > 0x10ffff) ty_fail("ValueError", "chr() arg not in range(0x110000)");
    if (!c) ty_fatal("ValueError", "chr(0): NUL is not in Tryton v1 strings");
#ifdef __trivm__
    if (c > 9841) ty_fatal("ValueError", "chr() arg not in range (a tryte holds 1..9841)");
#else
    if (c >= 0xd800 && c < 0xe000) ty_fatal("ValueError", "chr(): a surrogate is not a Unicode scalar value");
#endif
    if (c < (long)(sizeof chr1 / sizeof chr1[0])) {
        chr1[c][0] = (char)c;
        return chr1[c];
    }
    char t[4];
    long n = ty_textput(t, c);
    return snew(t, n);
}

long ty_index_of(long i, long n, char *what)
{
    if (i < 0) i += n;
    if (i < 0 || i >= n) ty_fail("IndexError", what);
    return i;
}

/* s points to the start of a code point, and i counts code points. */
static char *advance(char *s, long i)
{
#ifdef __trivm__
    return s + i;
#else
    while (i > 0 && *s) {
        if ((unsigned char)*s < 0x80) s++;
        else s += ty_textwidth(s);
        i--;
    }
    return s;
#endif
}

#ifndef __trivm__
char *ty_snext(char *s, long *offset)
{
    s += *offset;
    *offset += ty_textwidth(s);
    return ty_chr(ty_textpoint(s));
}
#endif

char *ty_sindex(char *s, long i)
{
#ifdef __trivm__
    i = ty_index_of(i, strlen(s), "string index out of range");
    return ty_chr((unsigned char)s[i]);
#else
    if (i < 0) i = ty_index_of(i, ty_slen(s), "string index out of range");
    char *p = advance(s, i);
    if (!*p) ty_fail("IndexError", "string index out of range");
    return ty_chr(ty_textpoint(p));
#endif
}

/* Python's slice.indices(): has bit 1 lo, 2 hi, 4 step. Returns the
 * count, the start in *lo and the step in *step. */
long ty_slice_ix(long n, long *lo, long hi, long *step, long has)
{
    long st = has & 4 ? *step : 1, a = *lo, b = hi;
    if (!st) ty_fail("ValueError", "slice step cannot be zero");
    if (!(has & 1)) a = st < 0 ? n - 1 : 0;
    else if (a < 0) { a += n; if (a < 0) a = st < 0 ? -1 : 0; }
    else if (a >= n) a = st < 0 ? n - 1 : n;
    if (!(has & 2)) b = st < 0 ? -1 : n;
    else if (b < 0) { b += n; if (b < 0) b = st < 0 ? -1 : 0; }
    else if (b >= n) b = st < 0 ? n - 1 : n;
    *lo = a;
    *step = st;
    if (st > 0) return a < b ? (b - a - 1) / st + 1 : 0;
    return b < a ? (a - b - 1) / -st + 1 : 0;
}

char *ty_sslice(char *s, long lo, long hi, long step, long has)
{
    long n = strlen(s);
    long len = ty_textcount(s, n);
    long k = ty_slice_ix(len, &lo, hi, &step, has);
    if (!k) return "";
#ifndef __trivm__
    if (len != n) {
        char *p = advance(s, lo);
        if (step == 1) return snew(p, advance(p, k) - p);
        Sb b;
        b.s = 0; b.n = b.cap = 0;
        for (long i = 0; i < k; i++) {
            sb_addn(&b, p, ty_textwidth(p));
            if (i + 1 == k) break;
            if (step > 0) p = advance(p, step);
            else for (long j = 0; j > step; j--) p = ty_textprev(p);
        }
        return sb_done(&b);
    }
#endif
    char *p = ty_alloc(k + 1);
    for (long i = 0; i < k; i++) p[i] = s[lo + i * step];
    p[k] = 0;
    return p;
}

long ty_ord(char *s)
{
    if (!s[0] || s[ty_textwidth(s)]) {
        Sb b;
        b.s = 0; b.n = b.cap = 0;
        sb_add(&b, "ord() expected a character, but string of length ");
        sb_add(&b, ty_itoa(ty_slen(s)));
        sb_add(&b, " found");
        ty_fail("TypeError", b.s);
    }
    return ty_textpoint(s);
}

long ty_scontains(char *s, char *sub) { return strstr(s, sub) != 0; }

long ty_sfind(char *s, char *sub)
{
    char *p = strstr(s, sub);
    return p ? ty_textcount(s, p - s) : -1;
}

/* str.find/index/count with optional code point bounds. An out-of-range
 * positive start stays out of range even for an empty needle. */
long ty_ssearch(char *s, char *sub, long lo, long hi, long has, long mode)
{
    long found = -1, count = 0;
    if (!has && mode != 2) found = ty_sfind(s, sub);
    else {
        long len = ty_slen(s);
        if (!(has & 2) || hi > len) hi = len;
        if (hi < 0) { hi += len; if (hi < 0) hi = 0; }
        if (lo < 0) { lo += len; if (lo < 0) lo = 0; }
        if (lo <= hi) {
            if (!*sub) {
                found = lo;
                count = hi - lo + 1;
            } else {
                char *start = advance(s, lo);
                char *end = advance(start, hi - lo);
                long m = strlen(sub);
                for (char *p = start; end - p >= m;) {
                    p = strstr(p, sub);
                    if (!p || end - p < m) break;
                    if (mode != 2) { found = lo + ty_textcount(start, p - start); break; }
                    count++;
                    p += m;
                }
            }
        }
    }
    if (mode == 2) return count;
    if (mode == 1 && found < 0) ty_fail("ValueError", "substring not found");
    return found;
}

long ty_sindexof(char *s, char *sub) { return ty_ssearch(s, sub, 0, 0, 0, 1); }

TyList *ty_slist(char *s)
{
    TyList *l = ty_lnew(ty_slen(s));
    for (; *s; s += ty_textwidth(s)) ty_lappend(l, (long)ty_chr(ty_textpoint(s)));
    return l;
}

long ty_int(char *s)
{
    char *p = s;
    long v = 0, neg = 0, nd = 0;
    while (*p == ' ' || (*p >= 9 && *p <= 13)) p++;
    if (*p == '-' || *p == '+') neg = *p++ == '-';
    for (; *p; p++) {
        if (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); nd++; }
        else if (*p == '_' && nd && p[1] >= '0' && p[1] <= '9') continue;
        else break;
    }
    while (*p == ' ' || (*p >= 9 && *p <= 13)) p++;
    if (!nd || *p) {
        Sb b;
        b.s = 0; b.n = b.cap = 0;
        sb_add(&b, "invalid literal for int() with base 10: ");
        srepr_to(&b, s);
        ty_fail("ValueError", b.s);
    }
    return neg ? -v : v;
}

char *ty_sjoin(char *sep, TyList *xs)
{
    Sb b;
    b.s = 0; b.n = b.cap = 0;
    for (long i = 0; i < xs->len; i++) {
        if (i) sb_add(&b, sep);
        sb_add(&b, (char *)xs->v[i]);
    }
    return sb_done(&b);
}

/* Python's white space (str.isspace). */
static long isws(long c)
{
    if (c < 128) return c == ' ' || (c >= 9 && c <= 13) || (c >= 28 && c <= 31);
    return c == 0x85 || c == 0xa0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200a) || c == 0x2028 ||
           c == 0x2029 || c == 0x202f || c == 0x205f || c == 0x3000;
}

/* case and the is... tests know ASCII only: fail loudly beyond it */
static void ascii_only(char *s, char *what)
{
    for (; *s; s += ty_textwidth(s))
        if (ty_textpoint(s) >= 128 && !isws(ty_textpoint(s))) {
            Sb b;
            b.s = 0; b.n = b.cap = 0;
            sb_add(&b, what);
            sb_add(&b, " of text beyond ASCII is not in Tryton v1");
            ty_fatal("NotImplementedError", b.s);
        }
}

TyList *ty_ssplit(char *s, char *sep) { return ty_ssplitn(s, sep, -1); }

/* str.split(sep, maxsplit): at most max cuts (max < 0: all), as Python:
 * by white space the rest after the last cut keeps its trailing spaces */
TyList *ty_ssplitn(char *s, char *sep, long max)
{
    TyList *l = ty_lnew(0);
    long cuts = 0;
    if (!sep) {
        for (;;) {
            while (*s && isws(ty_textpoint(s))) s += ty_textwidth(s);
            if (!*s) return l;
            if (max >= 0 && cuts == max) { ty_lappend(l, (long)snew(s, strlen(s))); return l; }
            cuts++;
            char *e = s;
            while (*e && !isws(ty_textpoint(e))) e += ty_textwidth(e);
            ty_lappend(l, (long)snew(s, e - s));
            s = e;
        }
    }
    long m = strlen(sep);
    if (!m) ty_fail("ValueError", "empty separator");
    for (;;) {
        char *e = max >= 0 && cuts == max ? 0 : strstr(s, sep);
        if (!e) { ty_lappend(l, (long)snew(s, strlen(s))); return l; }
        cuts++;
        ty_lappend(l, (long)snew(s, e - s));
        s = e + m;
    }
}

char *ty_sstrip(char *s, long how)
{
    char *end = s + strlen(s);
    if (how & 1) while (s < end && isws(ty_textpoint(s))) s += ty_textwidth(s);
    if (how & 2) while (s < end) {
        char *last = ty_textprev(end);
        if (!isws(ty_textpoint(last))) break;
        end = last;
    }
    return snew(s, end - s);
}

char *ty_scase(char *s, long upper)
{
    ascii_only(s, upper ? "upper()" : "lower()");
    long n = strlen(s);
    char *p = snew(s, n);
    for (long i = 0; i < n; i++) {
        if (upper && p[i] >= 'a' && p[i] <= 'z') p[i] = p[i] - 32;
        if (!upper && p[i] >= 'A' && p[i] <= 'Z') p[i] = p[i] + 32;
    }
    return p;
}

long ty_sstarts(char *s, char *p) { return !strncmp(s, p, strlen(p)); }

long ty_sends(char *s, char *p)
{
    long n = strlen(s), m = strlen(p);
    return m <= n && !strcmp(s + n - m, p);
}

char *ty_sreplace(char *s, char *old, char *new_)
{
    Sb b;
    long m = strlen(old);
    b.s = 0; b.n = b.cap = 0;
    if (!m) {
        sb_add(&b, new_);
        for (; *s; s += ty_textwidth(s)) {
            sb_addn(&b, s, ty_textwidth(s));
            sb_add(&b, new_);
        }
        return sb_done(&b);
    }
    for (;;) {
        char *e = strstr(s, old);
        if (!e) { sb_add(&b, s); return sb_done(&b); }
        sb_addn(&b, s, e - s);
        sb_add(&b, new_);
        s = e + m;
    }
}

long ty_sis(char *s, long kind)
{
    if (kind != 2) ascii_only(s, kind ? "isalpha()" : "isdigit()");
    if (!*s) return 0;
    for (; *s; s += ty_textwidth(s)) {
        long c = ty_textpoint(s);
        if (kind == 0 && !(c >= '0' && c <= '9')) return 0;
        if (kind == 1 && !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) return 0;
        if (kind == 2 && !isws(c)) return 0;
    }
    return 1;
}
