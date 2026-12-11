/* Tryton's text formatting. Width and precision count code points. */
#include <limits.h>
#include <string.h>
#include <tryton.h>
#include <tytext.h>

static char *span(char *p, long n)
{
    char *s = ty_gcleaf(n + 1);
    memcpy(s, p, n);
    s[n] = 0;
    return s;
}

static char *pad(char *s, long width, long precision, char *fill, long fn, int align)
{
    long n = strlen(s), len = ty_textcount(s, n);
    if (precision >= 0 && precision < len) {
#ifdef __trivm__
        n = precision;
#else
        char *p = s;
        for (long i = 0; i < precision; i++) p += ty_textwidth(p);
        n = p - s;
#endif
        len = precision;
    }
    if (width <= len) return s[n] ? span(s, n) : s;
    long extra = width - len, left = align == '>' ? extra : align == '^' ? extra / 2 : 0;
    if (extra > (LONG_MAX - n - 1) / fn) ty_fail("OverflowError", "formatted string is too long");
    char *r = ty_gcleaf(n + extra * fn + 1);
    char *p = r;
    for (long i = 0; i < left; i++, p += fn) memcpy(p, fill, fn);
    memcpy(p, s, n);
    p += n;
    for (long i = left; i < extra; i++, p += fn) memcpy(p, fill, fn);
    *p = 0;
    return r;
}

static long decimal(char **p)
{
    long n = 0;
    while (**p >= '0' && **p <= '9') {
        long d = **p - '0';
        if (n > (LONG_MAX - d) / 10) ty_fail("ValueError", "Too many decimal digits in format string");
        n = n * 10 + d;
        (*p)++;
    }
    return n;
}

static int aligned(int c) { return c == '<' || c == '>' || c == '^'; }

char *ty_sformat(char *s, char *spec)
{
    if (!*spec) return s;
    char *p = spec, *fill = " ";
    long fn = ty_textwidth(p), flen = 1;
    int align = '<';
    if (aligned(p[fn])) {
        fill = p;
        flen = fn;
        align = p[fn];
        p += fn + 1;
    } else if (aligned(*p)) align = *p++;
    if (*p == '0' && fill != spec) fill = "0";
    long width = decimal(&p), precision = -1;
    if (*p == '.') {
        p++;
        if (*p < '0' || *p > '9') ty_fail("ValueError", "Format specifier missing precision");
        precision = decimal(&p);
    }
    if (*p == 's') p++;
    if (*p) ty_fatal("ValueError", "Tryton string formats support fill, alignment, width, precision and type s");
    return pad(s, width, precision, fill, flen, align);
}

/* Positional, string-valued fields of str.format(). */
char *ty_sfields(char *fmt, TyList *args)
{
    TyList *parts = ty_lnew(0);
    long next = 0, manual = 0;
    for (char *p = fmt; *p;) {
        char *start = p;
        while (*p && *p != '{' && *p != '}') p++;
        if (p != start) ty_lappend(parts, (long)span(start, p - start));
        if (!*p) break;
        if (p[0] == p[1]) {
            ty_lappend(parts, (long)ty_chr(*p));
            p += 2;
            continue;
        }
        if (*p++ == '}') ty_fail("ValueError", "Single '}' encountered in format string");
        long i;
        if (*p >= '0' && *p <= '9') {
            if (next) ty_fail("ValueError", "cannot switch from automatic field numbering to manual field specification");
            manual = 1;
            i = decimal(&p);
        } else {
            if (manual) ty_fail("ValueError", "cannot switch from manual field specification to automatic field numbering");
            i = next++;
        }
        int repr = 0;
        if (*p == '!' && (p[1] == 's' || p[1] == 'r')) {
            repr = p[1] == 'r';
            p += 2;
        }
        char *spec = "";
        if (*p == ':') {
            start = ++p;
            while (*p && *p != '}' && *p != '{') p++;
            spec = span(start, p - start);
        }
        if (*p != '}') ty_fatal("ValueError", "Tryton str.format() needs a positional string field");
        p++;
        if (i >= args->len)
            ty_fail("IndexError", ty_scatn(3, "Replacement index ", ty_str(i, "i"), " out of range for positional args tuple"));
        char *s = (char *)args->v[i];
        if (repr) s = ty_repr((long)s, "s");
        ty_lappend(parts, (long)ty_sformat(s, spec));
    }
    return ty_sjoin("", parts);
}

typedef struct Args { long v, i; char *tc; } Args;

static long take(Args *a, char **tc)
{
    *tc = a->tc;
    if (a->i == 0) ty_fail("TypeError", "not enough arguments for format string");
    if (a->i < 0) {
        a->i = 0;
        return a->v;
    }
    TyList *l = (TyList *)a->v;
    long v = l->v[l->len - a->i];
    a->tc = ty_tcnext(a->tc);
    a->i--;
    return v;
}

static long fieldnum(char **p, Args *a)
{
    if (**p != '*') return decimal(p);
    (*p)++;
    char *tc;
    long v = take(a, &tc);
    if (*tc != 'i' && *tc != 'b') ty_fail("TypeError", "* wants int");
    return v;
}

char *ty_spercent(char *fmt, long v, char *tc)
{
    TyList *parts = ty_lnew(0);
    Args a;
    a.v = v;
    a.i = *tc == '(' ? ((TyList *)v)->len : -1;
    a.tc = *tc == '(' ? tc + 1 : tc;
    for (char *p = fmt; *p;) {
        char *start = p;
        while (*p && *p != '%') p++;
        if (p != start) ty_lappend(parts, (long)span(start, p - start));
        if (!*p) break;
        if (*++p == '%') { p++; ty_lappend(parts, (long)"%"); continue; }
        int align = '>';
        while (*p && strchr("#0- +", *p)) {
            if (*p == '-') align = '<';
            p++;
        }
        long width = fieldnum(&p, &a), precision = -1;
        if (width < 0) {
            if (width == LONG_MIN) ty_fail("OverflowError", "width too big");
            align = '<';
            width = -width;
        }
        if (*p == '.') {
            p++;
            precision = fieldnum(&p, &a);
            if (precision < 0) precision = 0;
        }
        if (!*p) ty_fail("ValueError", "incomplete format");
        int kind = *p++;
        char *code;
        long item = take(&a, &code);
        char *s;
        if (kind == 's') s = ty_str(item, code);
        else if (kind == 'r') s = ty_repr(item, code);
        else if (kind == 'c') {
            if (*code == 'i' || *code == 'b') {
                if (item < 0 || item > 0x10ffff) ty_fail("OverflowError", "%c arg not in range(0x110000)");
                s = ty_chr(item);
            } else if (*code == 's' && ty_slen((char *)item) == 1) s = (char *)item;
            else { ty_fail("TypeError", "%c requires int or char"); return 0; }
            precision = -1;
        } else {
            ty_fatal("ValueError", "Tryton percent formatting supports %s, %r, %c and %%");
            return 0;
        }
        ty_lappend(parts, (long)pad(s, width, precision, " ", 1, align));
    }
    if (a.i) ty_fail("TypeError", "not all arguments converted during string formatting");
    return ty_sjoin("", parts);
}
