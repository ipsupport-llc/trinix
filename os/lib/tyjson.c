/* tyjson.c - Tryton's json (os/include/tryton.h, docs/TRYTON-LIB.md).
 *
 * dumps() writes a value by its static type code with CPython's
 * formatting (separators, indent, sort_keys, ensure_ascii). loads()
 * parses as CPython's scanner does (the same JSONDecodeError texts and
 * positions), then builds the value the program's type asks for: an
 * object becomes a dict[str, V], an array a list[T]. A document of
 * another shape, null, or a number with a fraction or exponent (a float)
 * is a value CPython would return but Tryton cannot hold: the program
 * stops (TypeError), so `except` cannot hide the difference. */
#include <stdlib.h>
#include <string.h>
#include <tryton.h>
#include <tytext.h>

#define WORDMAX 3812798742493L

typedef struct Sb { char *s; long n, cap; } Sb;

static void add(Sb *b, char *p, long n)
{
    if (b->n + n + 1 > b->cap) {
        long c = b->cap ? b->cap * 2 : 64;
        while (c < b->n + n + 1) c *= 2;
        char *v = ty_gcleaf(c);
        if (b->n) memcpy(v, b->s, b->n);
        b->s = v;
        b->cap = c;
    }
    memcpy(b->s + b->n, p, n);
    b->n += n;
    b->s[b->n] = 0;
}

static void adds(Sb *b, char *s) { add(b, s, strlen(s)); }
static void addc(Sb *b, long c) { char t[1]; t[0] = (char)c; add(b, t, 1); }

/* ---- dumps ---- */
typedef struct Fmt { long indent, sort, ascii; char *isep, *ksep; } Fmt;

static void jescape(Sb *b, long c)
{
    static char hex[] = "0123456789abcdef";
    char u[6];
    u[0] = '\\'; u[1] = 'u';
    for (int i = 5; i >= 2; i--, c /= 16) u[i] = hex[c % 16];
    add(b, u, 6);
}

static void jstr(Sb *b, char *s, long ascii)
{
    addc(b, '"');
    for (; *s; s += ty_textwidth(s)) {
        long c = ty_textpoint(s);
        if (c == '"') adds(b, "\\\"");
        else if (c == '\\') adds(b, "\\\\");
        else if (c == '\n') adds(b, "\\n");
        else if (c == '\r') adds(b, "\\r");
        else if (c == '\t') adds(b, "\\t");
        else if (c == 8) adds(b, "\\b");
        else if (c == 12) adds(b, "\\f");
        else if (c < 32 || (ascii && c > 126)) {
#ifndef __trivm__
            if (c >= 0x10000) {
                c -= 0x10000;
                jescape(b, 0xd800 + c / 1024);
                c = 0xdc00 + c % 1024;
            }
#endif
            jescape(b, c);
        } else add(b, s, ty_textwidth(s));
    }
    addc(b, '"');
}

static void newline(Sb *b, Fmt *f, long level)
{
    if (f->indent < 0) return;
    addc(b, '\n');
    for (long i = 0; i < f->indent * level; i++) addc(b, ' ');
}

static void dump(Sb *b, long v, char *tc, Fmt *f, long level);

/* a dict's entries in order, or sorted by key */
static TyList *entries(TyDict *d, Fmt *f, char *ktc)
{
    TyList *l = ty_dlist(d, 2);
    if (f->sort) {
        char *t = ty_gcleaf(strlen(ktc) + 4);
        strcpy(t, "(");
        strcat(t, ktc);
        strcat(t, "i)");           /* by key: the values do not take part */
        TyList *keys = ty_lnew(l->len);
        for (long i = 0; i < l->len; i++) ty_lappend(keys, (long)ty_lit(2, ((TyList *)l->v[i])->v[0], i));
        ty_lsort(keys, t);
        TyList *s = ty_lnew(l->len);
        for (long i = 0; i < l->len; i++) ty_lappend(s, l->v[((TyList *)keys->v[i])->v[1]]);
        l = s;
    }
    return l;
}

static void dump(Sb *b, long v, char *tc, Fmt *f, long level)
{
    if (*tc == 'i') adds(b, ty_str(v, "i"));
    else if (*tc == 'b') adds(b, v ? "true" : "false");
    else if (*tc == 's') jstr(b, (char *)v, f->ascii);
    else if (*tc == 'L' || *tc == '(') {
        TyList *l = (TyList *)v;
        char *et = tc + 1;
        if (!l->len) { adds(b, "[]"); return; }
        addc(b, '[');
        for (long i = 0; i < l->len; i++) {
            if (i) adds(b, f->isep);
            newline(b, f, level + 1);
            dump(b, l->v[i], et, f, level + 1);
            if (*tc == '(') et = ty_tcnext(et);
        }
        newline(b, f, level);
        addc(b, ']');
    } else if (*tc == 'D') {
        TyDict *d = (TyDict *)v;
        char *kt = tc + 1, *vt = ty_tcnext(tc + 1);
        if (!d->len) { adds(b, "{}"); return; }
        TyList *l = entries(d, f, kt);
        addc(b, '{');
        for (long i = 0; i < l->len; i++) {
            TyList *kv = (TyList *)l->v[i];
            if (i) adds(b, f->isep);
            newline(b, f, level + 1);
            if (*kt == 's') jstr(b, (char *)kv->v[0], f->ascii);
            else { addc(b, '"'); adds(b, *kt == 'b' ? (kv->v[0] ? "true" : "false") : ty_str(kv->v[0], "i")); addc(b, '"'); }
            adds(b, f->ksep);
            dump(b, kv->v[1], vt, f, level + 1);
        }
        newline(b, f, level);
        addc(b, '}');
    } else ty_fatal("TypeError", "json.dumps(): a value JSON cannot hold");
}

/* json.dumps(v, indent=..., sort_keys=..., ensure_ascii=..., separators=...);
 * hasindent 0: indent=None; seps: a tuple of two str, or 0 */
char *ty_jdumps(long v, char *tc, long hasindent, long indent, long sort, long ascii, TyList *seps)
{
    Fmt f;
    Sb b;
    memset(&b, 0, sizeof b);
    f.indent = hasindent ? (indent < 0 ? 0 : indent) : -1;
    f.sort = sort;
    f.ascii = ascii;
    f.isep = seps ? (char *)seps->v[0] : hasindent ? "," : ", ";
    f.ksep = seps ? (char *)seps->v[1] : ": ";
    dump(&b, v, tc, &f, 0);
    return b.s ? b.s : "";
}

/* ---- loads ---- */
typedef struct P { char *s; long pos; } P;

static void ws(P *p)
{
    while (p->s[p->pos] == ' ' || p->s[p->pos] == '\t' || p->s[p->pos] == '\n' || p->s[p->pos] == '\r') p->pos++;
}

/* JSONDecodeError(msg: line L column C (char P)) */
static void fail(P *p, char *msg, long pos)
{
    long line = 1, start = 0;
    for (long i = 0; i < pos; i++)
        if (p->s[i] == '\n') { line++; start = i + 1; }
    long col = ty_textcount(p->s + start, pos - start) + 1;
    long offset = ty_textcount(p->s, pos);
    char *m = ty_scatn(7, msg, ": line ", ty_str(line, "i"), " column ", ty_str(col, "i"), " (char ", ty_str(offset, "i"));
    ty_raise(ty_exarg("JSONDecodeError", (long)ty_scat(m, ")"), "s"));
}

static void stop(char *what, char *tc)
{
    ty_fatal("TypeError", ty_scatn(4, "json.loads(): the document has ", what, " where the program's type has code ", tc));
}

static int ishex(long c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static long hexv(long c) { return c <= '9' ? c - '0' : c <= 'F' ? c - 'A' + 10 : c - 'a' + 10; }

/* a string at p->pos (the opening quote); build: a str, or 0 */
static char *jstring(P *p, int build)
{
    long start = p->pos, k = 0, e = start + 1;
    while (p->s[e] && p->s[e] != '"') e += p->s[e] == '\\' && p->s[e + 1] ? 2 : 1;
    char *out = build ? ty_gcleaf(e - start + 1) : 0;         /* escapes only shrink */
    p->pos++;
    for (;;) {
        long c = (unsigned char)p->s[p->pos];
        if (!c) fail(p, "Unterminated string starting at", start);
        if (c == '"') { p->pos++; break; }
        if (c < 32) fail(p, "Invalid control character at", p->pos);
        if (c != '\\') { if (build) out[k++] = (char)c; p->pos++; continue; }
        long e = (unsigned char)p->s[p->pos + 1];
        long v = e == '"' ? '"' : e == '\\' ? '\\' : e == '/' ? '/' : e == 'b' ? 8 : e == 'f' ? 12 :
                 e == 'n' ? '\n' : e == 'r' ? '\r' : e == 't' ? '\t' : -1;
        if (!e) fail(p, "Unterminated string starting at", start);
        if (e == 'u') {
            v = 0;
            for (int i = 2; i < 6; i++) {
                long h = (unsigned char)p->s[p->pos + i];
                if (!ishex(h)) fail(p, "Invalid \\uXXXX escape", p->pos + 1);
                v = v * 16 + hexv(h);
            }
            p->pos += 6;
            if (v >= 0xd800 && v < 0xdc00 && p->s[p->pos] == '\\' && p->s[p->pos + 1] == 'u') {
                long w = 0, ok = 1;
                for (int i = 2; i < 6; i++) {
                    long h = (unsigned char)p->s[p->pos + i];
                    if (!ishex(h)) { ok = 0; break; }
                    w = w * 16 + hexv(h);
                }
                if (ok && w >= 0xdc00 && w < 0xe000) { v = 0x10000 + (v - 0xd800) * 1024 + (w - 0xdc00); p->pos += 6; }
            }
        } else {
            if (v < 0) fail(p, "Invalid \\escape", p->pos);
            p->pos += 2;
        }
        if (build) {
            if (!v) ty_fatal("ValueError", "json.loads(): \\u0000 (NUL), which a Tryton str cannot hold");
#ifdef __trivm__
            if (v > 9841) ty_fatal("ValueError", "json.loads(): a character above 9841, which a Tryton str cannot hold");
#else
            if (v >= 0xd800 && v < 0xe000) ty_fatal("ValueError", "json.loads(): an unpaired surrogate, which a Tryton str cannot hold");
#endif
            k += ty_textput(out + k, v);
        }
    }
    if (build) out[k] = 0;
    return out;
}

static long value(P *p, char *tc);

/* a number: an int, or a float, which Tryton has not */
static long number(P *p, char *tc)
{
    long i = p->pos, v = 0, neg = 0, big = 0;
    char *s = p->s;
    if (s[i] == '-') { neg = 1; i++; }
    if (s[i] < '0' || s[i] > '9') fail(p, "Expecting value", p->pos);
    if (s[i] == '0') i++;
    else while (s[i] >= '0' && s[i] <= '9') {
        long d = s[i++] - '0';
        if (v > (WORDMAX - d) / 10) big = 1;
        else v = v * 10 + d;
    }
    int fl = 0;
    if (s[i] == '.' && s[i + 1] >= '0' && s[i + 1] <= '9') { fl = 1; i += 2; while (s[i] >= '0' && s[i] <= '9') i++; }
    if (s[i] == 'e' || s[i] == 'E') {
        long j = i + 1;
        if (s[j] == '+' || s[j] == '-') j++;
        if (s[j] >= '0' && s[j] <= '9') { fl = 1; i = j; while (s[i] >= '0' && s[i] <= '9') i++; }
    }
    p->pos = i;
    if (!tc) return 0;
    if (fl) ty_fatal("TypeError", "json.loads(): a float, and Tryton v1 has no floats");
    if (*tc != 'i') stop("an int", tc);
    if (big) ty_fatal("OverflowError", "json.loads(): an int beyond a Tryton int (3^27)");
    return neg ? -v : v;
}

static int word(P *p, char *w)
{
    long n = strlen(w);
    if (strncmp(p->s + p->pos, w, n)) return 0;
    p->pos += n;
    return 1;
}

/* tc 0: only check the syntax */
static long value(P *p, char *tc)
{
    long c = (unsigned char)p->s[p->pos];
    if (c == '"') {
        if (tc && *tc != 's') stop("a string", tc);
        return (long)jstring(p, tc != 0);
    }
    if (c == '{') {
        TyDict *d = 0;
        char *vt = 0;
        if (tc) {
            if (*tc != 'D') stop("an object", tc);
            d = ty_dnew(tc);
            vt = ty_tcnext(tc + 1);
        }
        p->pos++;
        ws(p);
        if (p->s[p->pos] == '}') { p->pos++; return (long)d; }
        for (;;) {
            if (p->s[p->pos] != '"') fail(p, "Expecting property name enclosed in double quotes", p->pos);
            char *k = jstring(p, tc != 0);
            ws(p);
            if (p->s[p->pos] != ':') fail(p, "Expecting ':' delimiter", p->pos);
            p->pos++;
            ws(p);
            long v = value(p, vt);
            if (tc) ty_dset(d, (long)k, v);
            ws(p);
            if (p->s[p->pos] == '}') { p->pos++; return (long)d; }
            if (p->s[p->pos] != ',') fail(p, "Expecting ',' delimiter", p->pos);
            long comma = p->pos++;
            ws(p);
            if (p->s[p->pos] == '}') fail(p, "Illegal trailing comma before end of object", comma);
        }
    }
    if (c == '[') {
        TyList *l = 0;
        if (tc) {
            if (*tc != 'L') stop("an array", tc);
            l = ty_lnew(0);
        }
        p->pos++;
        ws(p);
        if (p->s[p->pos] == ']') { p->pos++; return (long)l; }
        for (;;) {
            long v = value(p, tc ? tc + 1 : 0);
            if (tc) ty_lappend(l, v);
            ws(p);
            if (p->s[p->pos] == ']') { p->pos++; return (long)l; }
            if (p->s[p->pos] != ',') fail(p, "Expecting ',' delimiter", p->pos);
            long comma = p->pos++;
            ws(p);
            if (p->s[p->pos] == ']') fail(p, "Illegal trailing comma before end of array", comma);
        }
    }
    if (word(p, "true") || word(p, "false")) {
        if (tc && *tc != 'b') stop("true or false", tc);
        return p->s[p->pos - 1] == 'e' && p->s[p->pos - 2] == 'u';
    }
    if (word(p, "null")) { if (tc) stop("null (None)", tc); return 0; }
    if (word(p, "NaN") || word(p, "Infinity") || word(p, "-Infinity")) {
        if (tc) ty_fatal("TypeError", "json.loads(): a float, and Tryton v1 has no floats");
        return 0;
    }
    if (c == '-' || (c >= '0' && c <= '9')) return number(p, tc);
    fail(p, "Expecting value", p->pos);
    return 0;
}

/* json.loads(s) as the type tc: the syntax first (CPython's errors come
 * before any difference of shape), then the value */
long ty_jloads(char *s, char *tc)
{
    P p;
    for (int pass = 0; pass < 2; pass++) {
        p.s = s;
        p.pos = 0;
        ws(&p);
        long v = value(&p, pass ? tc : 0);
        ws(&p);
        if (p.s[p.pos]) fail(&p, "Extra data", p.pos);
        if (pass) return v;
    }
    return 0;
}
