/* tystr.c - the str methods of Tryton beyond tyrt.c's core ones.
 * Positions and widths count code points on every machine; on riscv64
 * text is UTF-8, on trivm one code point is one tryte. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tryton.h>
#include <tytext.h>

typedef struct { char *s; long n, cap; } Sb;

static void sb_addn(Sb *b, char *s, long n)
{
    if (b->n + n + 1 > b->cap) {
        long c = b->cap ? b->cap * 2 : 16;
        while (c < b->n + n + 1) c *= 2;
        char *p = ty_gcleaf(c);
        if (b->n) memcpy(p, b->s, b->n);
        b->s = p;
        b->cap = c;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}

static void sb_add(Sb *b, char *s) { sb_addn(b, s, strlen(s)); }
static char *sb_done(Sb *b) { return b->s ? b->s : ""; }

static char *snew(char *s, long n)
{
    char *p = ty_gcleaf(n + 1);
    memcpy(p, s, n);
    p[n] = 0;
    return p;
}

static void sb_addcp(Sb *b, long c)
{
    char t[4];
    long n = ty_textput(t, c);
    sb_addn(b, t, n);
}

/* ljust (0), rjust (1), center (2): width in code points, fill one
 * code point. CPython's center puts the odd extra character on the
 * right when the width is even, on the left when it is odd. */
char *ty_sjustify(char *s, long width, char *fill, long mode)
{
    if (ty_slen(fill) != 1) ty_fail("TypeError", "The fill character must be exactly one character long");
    long len = ty_slen(s);
    if (width <= len) return s;
    long marg = width - len, left = 0;
    if (mode == 1) left = marg;
    else if (mode == 2) left = marg / 2 + (marg & width & 1);
    long fc = ty_textpoint(fill);
    Sb b;
    b.s = 0; b.n = b.cap = 0;
    for (long i = 0; i < left; i++) sb_addcp(&b, fc);
    sb_add(&b, s);
    for (long i = left; i < marg; i++) sb_addcp(&b, fc);
    return sb_done(&b);
}

char *ty_szfill(char *s, long width)
{
    long len = ty_slen(s);
    if (width <= len) return s;
    long zeros = width - len;
    Sb b;
    b.s = 0; b.n = b.cap = 0;
    long sign = *s == '+' || *s == '-';
    if (sign) sb_addn(&b, s, 1);
    for (long i = 0; i < zeros; i++) sb_addcp(&b, '0');
    sb_add(&b, s + sign);
    return sb_done(&b);
}

static void no_unicode_case(char *s, char *what)
{
    for (; *s; s += ty_textwidth(s))
        if (ty_textpoint(s) >= 128) {
            char *m = ty_gcleaf(strlen(what) + 60);
            strcpy(m, what);
            strcat(m, " of text beyond ASCII is not in Tryton v1");
            ty_fatal("NotImplementedError", m);
        }
}

static long alpha(long c) { return c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z'; }
static long upperc(long c) { return c >= 'A' && c <= 'Z'; }
static long lowerc(long c) { return c >= 'a' && c <= 'z'; }
static long toupperc(long c) { return lowerc(c) ? c - 32 : c; }
static long tolowerc(long c) { return upperc(c) ? c + 32 : c; }

/* ASCII title case: a word starts after a non-letter; apostrophes,
 * digits and underscores are separators, as CPython's examples show. */
char *ty_stitle(char *s)
{
    no_unicode_case(s, "title()");
    Sb b;
    b.s = 0; b.n = b.cap = 0;
    long inword = 0;
    for (; *s; s += ty_textwidth(s)) {
        long c = ty_textpoint(s);
        if (!alpha(c)) {
            inword = 0;
            sb_addcp(&b, c);
        } else {
            sb_addcp(&b, inword ? tolowerc(c) : toupperc(c));
            inword = 1;
        }
    }
    return sb_done(&b);
}

char *ty_scapitalize(char *s)
{
    no_unicode_case(s, "capitalize()");
    Sb b;
    b.s = 0; b.n = b.cap = 0;
    long first = 1;
    for (; *s; s += ty_textwidth(s)) {
        long c = ty_textpoint(s);
        if (alpha(c)) c = first ? toupperc(c) : tolowerc(c);
        first = 0;
        sb_addcp(&b, c);
    }
    return sb_done(&b);
}

char *ty_sswapcase(char *s)
{
    no_unicode_case(s, "swapcase()");
    Sb b;
    b.s = 0; b.n = b.cap = 0;
    for (; *s; s += ty_textwidth(s)) {
        long c = ty_textpoint(s);
        if (upperc(c)) c = tolowerc(c);
        else if (lowerc(c)) c = toupperc(c);
        sb_addcp(&b, c);
    }
    return sb_done(&b);
}

/* kind 3 isupper, 4 islower, 5 isalnum */
long ty_siscase(char *s, long kind)
{
    no_unicode_case(s, kind == 3 ? "isupper()" : kind == 4 ? "islower()" : "isalnum()");
    if (!*s) return 0;
    long cased = 0, bad = 0;
    for (; *s; s += ty_textwidth(s)) {
        long c = ty_textpoint(s);
        if (kind == 5) {
            if (!alpha(c) && !(c >= '0' && c <= '9')) return 0;
            continue;
        }
        if (!alpha(c)) continue;
        cased = 1;
        if (kind == 3 && lowerc(c)) bad = 1;
        if (kind == 4 && upperc(c)) bad = 1;
    }
    return kind == 5 ? 1 : cased && !bad;
}

static void nonempty(char *sep)
{
    if (!*sep) ty_fail("ValueError", "empty separator");
}

/* partition (0) and rpartition (1), as a three-element TyList tuple */
TyList *ty_spartition(char *s, char *sep, long rev)
{
    nonempty(sep);
    char *p = 0;
    if (!rev) p = strstr(s, sep);
    else {
        long m = strlen(sep);
        for (char *q = s; (q = strstr(q, sep)); q++) p = q;
    }
    if (!p) {
        return rev ? ty_lit(3, (long)"", (long)"", (long)s) : ty_lit(3, (long)s, (long)"", (long)"");
    }
    long m = strlen(sep);
    return ty_lit(3, (long)snew(s, p - s), (long)sep, (long)snew(p + m, strlen(p + m)));
}

static long linebreak(long c)
{
    return c == '\n' || c == '\r' || c == '\v' || c == '\f' || (c >= 0x1c && c <= 0x1e) ||
           c == 0x85 || c == 0x2028 || c == 0x2029;
}

TyList *ty_ssplitlines(char *s, long keep)
{
    TyList *l = ty_lnew(0);
    char *start = s, *p = s;
    while (*p) {
        long c = ty_textpoint(p);
        long w = ty_textwidth(p);
        if (!linebreak(c)) { p += w; continue; }
        char *after = p + w;
        if (c == '\r' && *after == '\n') after++;
        ty_lappend(l, (long)snew(start, (keep ? after : p) - start));
        start = p = after;
    }
    if (p != start) ty_lappend(l, (long)snew(start, p - start));
    return l;
}

char *ty_sremoveprefix(char *s, char *p)
{
    long n = strlen(p);
    return !strncmp(s, p, n) ? s + n : s;
}

char *ty_sremovesuffix(char *s, char *p)
{
    long n = strlen(s), m = strlen(p);
    if (m > n || strcmp(s + n - m, p)) return s;
    return snew(s, n - m);
}
