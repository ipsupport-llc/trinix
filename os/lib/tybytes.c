/* tybytes.c - Tryton's bytes (os/include/tryton.h, docs/TRYTON.md):
 * one byte (0..255) per element, with Python's methods and messages.
 * A str holds one code point per tryte; encode and decode convert it
 * from and to UTF-8. On a byte machine (CHAR_BIT 8: riscv64) a str is
 * UTF-8 text itself, as its literals, files and input are there: UTF-8
 * decoding checks the bytes and keeps them, encoding copies them. */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <tryton.h>
#include <tytext.h>

/* bytes and text: never scanned by the collector */
static void *balloc(long n) { return ty_gcleaf(n); }

static TyBytes *mk(unsigned char *v, long n)
{
    TyBytes *b = ty_gcalloc(sizeof(TyBytes));
    b->len = n;
    b->v = v;
    return b;
}

TyBytes *ty_blit(char *s, long n) { return mk((unsigned char *)s, n); }

TyBytes *ty_bnew(long n)
{
    unsigned char *v = balloc(n);
    memset(v, 0, n);
    return mk(v, n);
}

/* os.urandom(n): n bytes from /dev/urandom (one byte per tryte there) */
TyBytes *ty_urandom(long n)
{
    if (n < 0) ty_fatal("ValueError", "negative argument not allowed");
    TyBytes *b = ty_bnew(n);
    int fd = open("/dev/urandom", O_RDONLY);
    long got = 0, r = 0;
    char buf[64];
    while (fd >= 0 && got < n && (r = read(fd, buf, n - got < 64 ? n - got : 64)) > 0)
        for (long i = 0; i < r; i++) b->v[got++] = (unsigned char)(buf[i] & 255);
    if (fd >= 0) close(fd);
    if (got < n) ty_fatal("OSError", "cannot read /dev/urandom");
    return b;
}

static TyBytes *bcopy_(unsigned char *s, long n)
{
    TyBytes *b = ty_bnew(n);
    memcpy(b->v, s, n);
    return b;
}

long ty_blen(TyBytes *b) { return b->len; }

long ty_bget(TyBytes *b, long i) { return b->v[ty_index_of(i, b->len, "index out of range")]; }

TyBytes *ty_bslice(TyBytes *b, long lo, long hi, long step, long has)
{
    long k = ty_slice_ix(b->len, &lo, hi, &step, has);
    TyBytes *r = ty_bnew(k);
    for (long i = 0; i < k; i++) r->v[i] = b->v[lo + i * step];
    return r;
}

TyBytes *ty_bcat(TyBytes *a, TyBytes *b)
{
    TyBytes *r = ty_bnew(a->len + b->len);
    memcpy(r->v, a->v, a->len);
    memcpy(r->v + a->len, b->v, b->len);
    return r;
}

TyBytes *ty_brep(TyBytes *b, long n)
{
    if (n < 0) n = 0;
    TyBytes *r = ty_bnew(b->len * n);
    for (long i = 0; i < n; i++) memcpy(r->v + i * b->len, b->v, b->len);
    return r;
}

long ty_bcmp(TyBytes *a, TyBytes *b)
{
    for (long i = 0; i < a->len && i < b->len; i++)
        if (a->v[i] != b->v[i]) return (long)a->v[i] - (long)b->v[i];
    return a->len - b->len;
}

static char hexd[] = "0123456789abcdef";

char *ty_brepr(TyBytes *b)
{
    long q = '\'', dq = 0, sq = 0, o = 0;
    for (long i = 0; i < b->len; i++) {
        if (b->v[i] == '\'') sq = 1;
        if (b->v[i] == '"') dq = 1;
    }
    if (sq && !dq) q = '"';
    char *s = balloc(b->len * 4 + 4);
    s[o++] = 'b';
    s[o++] = (char)q;
    for (long i = 0; i < b->len; i++) {
        long c = b->v[i];
        if (c == q || c == '\\') { s[o++] = '\\'; s[o++] = (char)c; }
        else if (c == '\t') { s[o++] = '\\'; s[o++] = 't'; }
        else if (c == '\n') { s[o++] = '\\'; s[o++] = 'n'; }
        else if (c == '\r') { s[o++] = '\\'; s[o++] = 'r'; }
        else if (c < 32 || c >= 127) {
            s[o++] = '\\'; s[o++] = 'x'; s[o++] = hexd[c / 16]; s[o++] = hexd[c % 16];
        } else s[o++] = (char)c;
    }
    s[o++] = (char)q;
    s[o] = 0;
    return s;
}

static long at(TyBytes *b, TyBytes *sub, long from)
{
    for (long i = from; i + sub->len <= b->len; i++)
        if (!memcmp(b->v + i, sub->v, sub->len)) return i;
    return -1;
}

long ty_bfind(TyBytes *b, TyBytes *sub, long index)
{
    long i = at(b, sub, 0);
    if (i < 0 && index) ty_fail("ValueError", "subsection not found");
    return i;
}

long ty_bcount(TyBytes *b, TyBytes *sub)
{
    long n = 0, i = 0;
    if (!sub->len) return b->len + 1;
    while ((i = at(b, sub, i)) >= 0) { n++; i += sub->len; }
    return n;
}

static long byteval(long v)
{
    if (v < 0 || v > 255) ty_fail("ValueError", "byte must be in range(0, 256)");
    return v;
}

long ty_bhas(TyBytes *b, long byte)
{
    byteval(byte);
    for (long i = 0; i < b->len; i++) if (b->v[i] == byte) return 1;
    return 0;
}

TyBytes *ty_bfromlist(TyList *l)
{
    TyBytes *r = ty_bnew(l->len);
    for (long i = 0; i < l->len; i++) {
        if (l->v[i] < 0 || l->v[i] > 255) ty_fail("ValueError", "bytes must be in range(0, 256)");
        r->v[i] = (unsigned char)l->v[i];
    }
    return r;
}

TyBytes *ty_bzeros(long n)
{
    if (n < 0) ty_fail("ValueError", "negative count");
    return ty_bnew(n);
}

TyList *ty_btolist(TyBytes *b)
{
    TyList *l = ty_lnew(b->len);
    for (long i = 0; i < b->len; i++) ty_lappend(l, b->v[i]);
    return l;
}

/* ---- codecs: ascii, utf-8, latin-1 ---- */
enum { C_ASCII, C_UTF8, C_LATIN1 };

/* CPython's names for them and the usual aliases, any case, - or _ */
static int codec(char *enc)
{
    static const char *names[] = { "ascii", "us-ascii", "646", 0, "utf-8", "utf8", "u8", "utf", 0,
                                   "latin-1", "latin1", "latin", "l1", "iso-8859-1", "iso8859-1", "8859", "cp819", 0 };
    char k[24];
    long n = 0;
    for (; enc[n] && n < 23; n++) {
        char c = enc[n];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c == '_' || c == ' ') c = '-';
        k[n] = c;
    }
    k[n] = 0;
    if (!enc[n])
        for (int i = 0, kind = 0; kind < 3; i++) {
            if (!names[i]) { kind++; continue; }
            if (!strcmp(k, names[i])) return kind;
        }
    char *m = balloc(strlen(enc) + 40);
    strcpy(m, "unknown encoding: ");
    strcat(m, enc);
    ty_fail("LookupError", m);
    return 0;
}

static const char *codec_name[] = { "ascii", "utf-8", "latin-1" };

/* the error handler, looked up only when an error comes (as CPython):
 * 0 strict, 1 ignore, 2 replace */
static int handler(char *errors)
{
    if (!strcmp(errors, "strict")) return 0;
    if (!strcmp(errors, "ignore")) return 1;
    if (!strcmp(errors, "replace")) return 2;
    char *m = balloc(strlen(errors) + 40);
    strcpy(m, "unknown error handler name '");
    strcat(m, errors);
    strcat(m, "'");
    ty_fail("LookupError", m);
    return 0;
}

static void decode_err(char *enc, TyBytes *b, long pos, long end, char *why)
{
    char *m = balloc(strlen(why) + 80), num[16];
    strcpy(m, "'");
    strcat(m, enc);
    strcat(m, "' codec can't decode byte 0x");
    if (end == pos + 1) {
        num[0] = hexd[b->v[pos] / 16];
        num[1] = hexd[b->v[pos] % 16];
        num[2] = 0;
        strcat(m, num);
        strcat(m, " in position ");
        strcat(m, ty_str(pos, "i"));
    } else {
        strcpy(m, "'");
        strcat(m, enc);
        strcat(m, "' codec can't decode bytes in position ");
        strcat(m, ty_str(pos, "i"));
        strcat(m, "-");
        strcat(m, ty_str(end - 1, "i"));
    }
    strcat(m, ": ");
    strcat(m, why);
    char *args = balloc(b->len * 4 + strlen(enc) + strlen(why) + 80);
    strcpy(args, ty_repr((long)enc, "s"));
    strcat(args, ", ");
    strcat(args, ty_brepr(b));
    strcat(args, ", ");
    strcat(args, ty_str(pos, "i"));
    strcat(args, ", ");
    strcat(args, ty_str(end, "i"));
    strcat(args, ", ");
    strcat(args, ty_repr((long)why, "s"));
    ty_raise(ty_exnew("UnicodeDecodeError", m, args));
}

/* code point v onto s at *n: UTF-8 on a byte machine, a tryte on trivm */
static void put_point(char *s, long *n, long v)
{
#if CHAR_BIT == 8
    if (v < 0x80) s[(*n)++] = (char)v;
    else if (v < 0x800) { s[(*n)++] = (char)(0xC0 + v / 64); s[(*n)++] = (char)(0x80 + v % 64); }
    else if (v < 0x10000) {
        s[(*n)++] = (char)(0xE0 + v / 4096);
        s[(*n)++] = (char)(0x80 + v / 64 % 64);
        s[(*n)++] = (char)(0x80 + v % 64);
    } else {
        s[(*n)++] = (char)(0xF0 + v / 262144);
        s[(*n)++] = (char)(0x80 + v / 4096 % 64);
        s[(*n)++] = (char)(0x80 + v / 64 % 64);
        s[(*n)++] = (char)(0x80 + v % 64);
    }
#else
    if (v > 9841) ty_fail("ValueError", "decode(): a character above 9841, which a tryte cannot hold");
    s[(*n)++] = (char)v;
#endif
}

/* b as text in encoding enc; errors: strict (UnicodeDecodeError),
 * ignore (the bad bytes left out) or replace (U+FFFD for each run
 * CPython reports: above a tryte on trivm, so ValueError there) */
char *ty_bdecode2(TyBytes *b, char *enc, char *errors)
{
    int kind = codec(enc);
    char *s = balloc(b->len * 4 + 1);
    long n = 0;
    for (long i = 0; i < b->len;) {
        long c = b->v[i], len = 1, v = c, k, bad = -1;
        char *why = 0;
        if (kind == C_LATIN1 || c < 0x80) len = 1;
        else if (kind == C_ASCII) bad = i + 1, why = "ordinal not in range(128)";
        else if (c >= 0xC2 && c < 0xE0) len = 2, v = c - 0xC0;
        else if (c >= 0xE0 && c < 0xF0) len = 3, v = c - 0xE0;
        else if (c >= 0xF0 && c < 0xF5) len = 4, v = c - 0xF0;
        else bad = i + 1, why = "invalid start byte";
        for (k = 1; bad < 0 && k < len; k++) {
            if (i + k >= b->len) { bad = b->len; why = "unexpected end of data"; break; }
            long d = b->v[i + k];
            /* the second byte's range rules out overlong forms and surrogates */
            long lo = 0x80, hi = 0xBF;
            if (k == 1 && c == 0xE0) lo = 0xA0;
            if (k == 1 && c == 0xED) hi = 0x9F;
            if (k == 1 && c == 0xF0) lo = 0x90;
            if (k == 1 && c == 0xF4) hi = 0x8F;
            if (d < lo || d > hi) { bad = i + k; why = "invalid continuation byte"; break; }
            v = v * 64 + d - 0x80;
        }
        if (bad >= 0) {
            int h = handler(errors);
            if (h == 0) { decode_err((char *)codec_name[kind], b, i, bad, why); return 0; }
            if (h == 2) put_point(s, &n, 0xFFFD);
            i = bad;
            continue;
        }
        if (!v) ty_fatal("ValueError", "decode(): NUL, which a Tryton str cannot hold");
#if CHAR_BIT == 8
        if (kind == C_UTF8) { for (k = 0; k < len; k++) s[n++] = (char)b->v[i + k]; }
        else put_point(s, &n, v);
#else
        put_point(s, &n, v);
#endif
        i += len;
    }
    s[n] = 0;
    return s;
}

char *ty_bdecode(TyBytes *b, char *enc) { return ty_bdecode2(b, enc, "strict"); }

#ifndef __trivm__
char *ty_textcheck(char *s)
{
    for (char *p = s; *p;) {
        if ((unsigned char)*p < 0x80) { p++; continue; }
        long n = ty_textwidth(p);
        if (n == 1) return ty_bdecode(ty_blit(s, strlen(s)), "utf-8");
        p += n;
    }
    return s;
}
#endif

static void encode_err(const char *enc, long limit, char *s, long c, long pos, long end)
{
    char *range = limit == 128 ? "ordinal not in range(128)" : "ordinal not in range(256)";
    char *m = balloc(120);
    if (end == pos + 1) {
        char h[11];
        long n = c < 256 ? 2 : c < 65536 ? 4 : 8;
        h[0] = '\\';
        h[1] = n == 2 ? 'x' : n == 4 ? 'u' : 'U';
        h[n + 2] = 0;
        for (long i = n + 1; i >= 2; i--, c /= 16) h[i] = hexd[c % 16];
        strcpy(m, "'");
        strcat(m, enc);
        strcat(m, "' codec can't encode character '");
        strcat(m, h);
        strcat(m, "' in position ");
        strcat(m, ty_str(pos, "i"));
    } else {
        strcpy(m, "'");
        strcat(m, enc);
        strcat(m, "' codec can't encode characters in position ");
        strcat(m, ty_str(pos, "i"));
        strcat(m, "-");
        strcat(m, ty_str(end - 1, "i"));
    }
    strcat(m, ": ");
    strcat(m, range);
    char *r = ty_repr((long)s, "s");
    char *args = balloc(strlen(r) + 100);
    strcpy(args, "'");
    strcat(args, enc);
    strcat(args, "', ");
    strcat(args, r);
    strcat(args, ", ");
    strcat(args, ty_str(pos, "i"));
    strcat(args, ", ");
    strcat(args, ty_str(end, "i"));
    strcat(args, ", '");
    strcat(args, range);
    strcat(args, "'");
    ty_raise(ty_exnew("UnicodeEncodeError", m, args));
}

/* s in encoding enc; errors: strict (UnicodeEncodeError for the run of
 * characters the codec has no byte for), ignore or replace ('?') */
TyBytes *ty_sencode2(char *s, char *enc, char *errors)
{
    int kind = codec(enc);
    long n = strlen(s);
#if CHAR_BIT == 8
    if (kind == C_UTF8) return ty_blit(s, n);       /* already UTF-8 */
#endif
    long o = 0, limit = kind == C_ASCII ? 128 : 256, chars = 0;
    unsigned char *v = balloc(kind == C_UTF8 ? n * 3 : n);
    for (char *p = s; *p; chars++) {
        long w = ty_textwidth(p), c = ty_textpoint(p);
        if (kind == C_UTF8) {
            if (c < 0x80) v[o++] = (unsigned char)c;
            else if (c < 0x800) {
                v[o++] = (unsigned char)(0xC0 + c / 64);
                v[o++] = (unsigned char)(0x80 + c % 64);
            } else {
                v[o++] = (unsigned char)(0xE0 + c / 4096);
                v[o++] = (unsigned char)(0x80 + c / 64 % 64);
                v[o++] = (unsigned char)(0x80 + c % 64);
            }
        } else if (c < limit) v[o++] = (unsigned char)c;
        else {
            int h = handler(errors);
            if (h == 0) {
                char *q = p;
                long run = 0;
                do { q += ty_textwidth(q); run++; } while (*q && ty_textpoint(q) >= limit);
                encode_err(codec_name[kind], limit, s, c, chars, chars + run);
            }
            if (h == 2) v[o++] = '?';
        }
        p += w;
    }
    return mk(v, o);
}

TyBytes *ty_sencode(char *s, char *enc) { return ty_sencode2(s, enc, "strict"); }

char *ty_bhex(TyBytes *b)
{
    char *s = balloc(b->len * 2 + 1);
    for (long i = 0; i < b->len; i++) {
        s[2 * i] = hexd[b->v[i] / 16];
        s[2 * i + 1] = hexd[b->v[i] % 16];
    }
    s[b->len * 2] = 0;
    return s;
}

static int hexval(long c)
{
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'a' && c <= 'f') return (int)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return (int)(c - 'A' + 10);
    return -1;
}

static int isspc(long c) { return c == ' ' || (c >= 9 && c <= 13); }

TyBytes *ty_bfromhex(char *s)
{
    long n = strlen(s), o = 0;
    TyBytes *r = ty_bnew(n / 2 + 1);
    for (long i = 0; i < n;) {
        if (isspc((unsigned char)s[i])) { i++; continue; }
        int h = hexval((unsigned char)s[i]), l = i + 1 < n ? hexval((unsigned char)s[i + 1]) : -2;
        if (h < 0 || l == -1) {
            char *m = balloc(80);
            strcpy(m, "non-hexadecimal number found in fromhex() arg at position ");
            strcat(m, ty_str(h < 0 ? i : i + 1, "i"));
            ty_fail("ValueError", m);
        }
        if (l < 0) ty_fail("ValueError", "fromhex() arg must contain an even number of hexadecimal digits");
        r->v[o++] = (unsigned char)(h * 16 + l);
        i += 2;
    }
    r->len = o;
    return r;
}

TyList *ty_bsplit(TyBytes *b, TyBytes *sep) { return ty_bsplitn(b, sep, -1); }

/* bytes.split(sep, maxsplit), as str's */
TyList *ty_bsplitn(TyBytes *b, TyBytes *sep, long max)
{
    TyList *l = ty_lnew(0);
    long i = 0, n = b->len, cuts = 0;
    if (!sep) {
        for (;;) {
            while (i < n && isspc(b->v[i])) i++;
            if (i >= n) return l;
            if (max >= 0 && cuts == max) { ty_lappend(l, (long)bcopy_(b->v + i, n - i)); return l; }
            cuts++;
            long e = i;
            while (e < n && !isspc(b->v[e])) e++;
            ty_lappend(l, (long)bcopy_(b->v + i, e - i));
            i = e;
        }
    }
    if (!sep->len) ty_fail("ValueError", "empty separator");
    for (;;) {
        long e = max >= 0 && cuts == max ? -1 : at(b, sep, i);
        if (e < 0) { ty_lappend(l, (long)bcopy_(b->v + i, n - i)); return l; }
        cuts++;
        ty_lappend(l, (long)bcopy_(b->v + i, e - i));
        i = e + sep->len;
    }
}

TyBytes *ty_bjoin(TyBytes *sep, TyList *xs)
{
    long n = 0, o = 0;
    for (long i = 0; i < xs->len; i++) n += ((TyBytes *)xs->v[i])->len + (i ? sep->len : 0);
    TyBytes *r = ty_bnew(n);
    for (long i = 0; i < xs->len; i++) {
        TyBytes *x = (TyBytes *)xs->v[i];
        if (i) { memcpy(r->v + o, sep->v, sep->len); o += sep->len; }
        memcpy(r->v + o, x->v, x->len);
        o += x->len;
    }
    return r;
}

TyBytes *ty_bstrip(TyBytes *b, long how)
{
    long a = 0, e = b->len;
    if (how & 1) while (a < e && isspc(b->v[a])) a++;
    if (how & 2) while (e > a && isspc(b->v[e - 1])) e--;
    return bcopy_(b->v + a, e - a);
}

TyBytes *ty_bcase(TyBytes *b, long upper)
{
    TyBytes *r = bcopy_(b->v, b->len);
    for (long i = 0; i < r->len; i++) {
        if (upper && r->v[i] >= 'a' && r->v[i] <= 'z') r->v[i] -= 32;
        if (!upper && r->v[i] >= 'A' && r->v[i] <= 'Z') r->v[i] += 32;
    }
    return r;
}

TyBytes *ty_breplace(TyBytes *b, TyBytes *old, TyBytes *new_)
{
    TyList *parts;
    if (!old->len) {
        /* new before every byte and at the end */
        parts = ty_lnew(b->len + 2);
        ty_lappend(parts, (long)ty_bnew(0));
        for (long i = 0; i < b->len; i++) ty_lappend(parts, (long)bcopy_(b->v + i, 1));
        ty_lappend(parts, (long)ty_bnew(0));
    } else parts = ty_bsplit(b, old);
    return ty_bjoin(new_, parts);
}

long ty_bstarts(TyBytes *b, TyBytes *p) { return p->len <= b->len && !memcmp(b->v, p->v, p->len); }

long ty_bends(TyBytes *b, TyBytes *p) { return p->len <= b->len && !memcmp(b->v + b->len - p->len, p->v, p->len); }

long ty_bis(TyBytes *b, long kind)
{
    if (!b->len) return 0;
    for (long i = 0; i < b->len; i++) {
        long c = b->v[i];
        if (kind == 0 && !(c >= '0' && c <= '9')) return 0;
        if (kind == 1 && !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) return 0;
        if (kind == 2 && !isspc(c)) return 0;
    }
    return 1;
}

/* ---- base 27 (tryton.b27encode, b27decode) ----
 * The bytes as one big-endian number in base 27, at a fixed width: the
 * fewest digits that hold any value of that many bytes (54 for 32
 * bytes). The digits are 0-9 and 17 lower-case consonants without l q s
 * z: safe in file names, one case only, no 0/o, 1/l/i, 2/z, 5/s, 9/q
 * look-alikes, no vowels (no words), and in ASCII order, so names of
 * one width sort as their numbers. tests/ty/tryton.py is the same for
 * CPython. */
static char b27[] = "0123456789bcdfghjkmnprtvwxy";

/* the digits of n bytes of 0xff in base 27 */
static long b27width(long n)
{
    unsigned char *v = ty_gcleaf(n + 1);
    long w = 0, nz = n;
    memset(v, 255, n);
    while (nz) {
        long rem = 0;
        nz = 0;
        for (long j = 0; j < n; j++) {
            long cur = rem * 256 + v[j];
            v[j] = (unsigned char)(cur / 27);
            rem = cur % 27;
            if (v[j]) nz = 1;
        }
        w++;
    }
    return w;
}

char *ty_b27enc(TyBytes *b)
{
    long n = b->len, w = b27width(n);
    unsigned char *v = ty_gcleaf(n + 1);
    char *out = ty_gcleaf(w + 1);
    if (n) memcpy(v, b->v, n);
    out[w] = 0;
    for (long i = w - 1; i >= 0; i--) {
        long rem = 0;
        for (long j = 0; j < n; j++) {
            long cur = rem * 256 + v[j];
            v[j] = (unsigned char)(cur / 27);
            rem = cur % 27;
        }
        out[i] = b27[rem];
    }
    return out;
}

TyBytes *ty_b27dec(char *s)
{
    long len = strlen(s), n = 0;
    while (b27width(n) < len) n++;
    if (b27width(n) != len) ty_fail("ValueError", "b27decode(): a length that b27encode does not give");
    TyBytes *b = ty_bzeros(n);
    for (char *p = s; *p; p++) {
        long c = (unsigned char)*p;
        if (c >= 'A' && c <= 'Z') c += 32;
        char *d = c ? strchr(b27, (int)c) : 0;
        if (!d) {
            char t[2];
            t[0] = *p;
            t[1] = 0;
            ty_fail("ValueError", ty_scatn(3, "b27decode(): ", ty_repr((long)ty_scat(t, ""), "s"), " is not a base-27 digit"));
        }
        long carry = d - b27;
        for (long j = n - 1; j >= 0; j--) {
            long cur = b->v[j] * 27 + carry;
            b->v[j] = (unsigned char)(cur % 256);
            carry = cur / 256;
        }
        if (carry) ty_fail("ValueError", "b27decode(): the value does not fit the length");
    }
    return b;
}
