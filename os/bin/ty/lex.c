/* lex.c - Tryton tokens: Python's lexical rules for the v1 subset
 * (indentation, brackets join lines, string prefixes r/f/u). */
#include "ty.h"
#ifdef __trinix__
#include <tytext.h>
#else
#include "../../include/tytext.h"
#endif

char *srcname = "?";
Tok *toks;
int ntoks;
static int cap;

void err(int line, char *msg, char *arg)
{
    fprintf(stderr, "%s:%d: error: ", srcname, line);
    fprintf(stderr, msg, arg);
    fprintf(stderr, "\n");
    exit(1);
}

void *xalloc(long n)
{
    void *p = malloc(n);
    if (!p) { fprintf(stderr, "ty: out of memory\n"); exit(1); }
    memset(p, 0, n);
    return p;
}

char *xstrdup(char *s)
{
    long n = strlen(s);
    char *p = xalloc(n + 1);
    memcpy(p, s, n + 1);
    return p;
}

static char *sub(char *s, long n)
{
    char *p = xalloc(n + 1);
    memcpy(p, s, n);
    p[n] = 0;
    return p;
}

static void add(int k, int line, char *s, long n)
{
    if (ntoks == cap) {
        int c = cap ? cap * 2 : 256;
        Tok *t = xalloc(c * sizeof(Tok));
        if (ntoks) memcpy(t, toks, ntoks * sizeof(Tok));
        toks = t;
        cap = c;
    }
    toks[ntoks].k = k;
    toks[ntoks].line = line;
    toks[ntoks].s = s;
    toks[ntoks].n = n;
    ntoks++;
}

static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Python string escapes; returns the length written to out. mode: 1
 * raw, 2 bytes (NUL allowed, ASCII only, \\u and \\N not escapes) */
long unescape(char *s, long n, char *out, int mode, int line)
{
    long o = 0;
    int raw = mode & 1, bytes = mode & 2;
    for (long i = 0; i < n; i++) {
        if (o && !out[o - 1] && !bytes) err(line, "NUL characters in strings are not in Tryton v1 (C strings end at NUL)%s", "");
        int c = (unsigned char)s[i];
        if (bytes && (unsigned char)c >= 128) err(line, "bytes can only contain ASCII literal characters%s", "");
        if (c != '\\' || raw) {
            if (raw && c == '\\' && i + 1 < n) { out[o++] = '\\'; c = s[++i]; }
            out[o++] = (char)c;
            continue;
        }
        if (++i >= n) err(line, "bad escape at the end of a string%s", "");
        c = s[i];
        if (c == 'n') out[o++] = '\n';
        else if (c == 't') out[o++] = '\t';
        else if (c == 'r') out[o++] = '\r';
        else if (c == '\\') out[o++] = '\\';
        else if (c == '\'') out[o++] = '\'';
        else if (c == '"') out[o++] = '"';
        else if (c == 'a') out[o++] = 7;
        else if (c == 'b') out[o++] = 8;
        else if (c == 'f') out[o++] = 12;
        else if (c == 'v') out[o++] = 11;
        else if (c == '\n') continue;
        else if (bytes && (c == 'u' || c == 'N' || c == 'U')) { out[o++] = '\\'; out[o++] = (char)c; }
        else if (c == 'x' || c == 'u' || c == 'U') {
            int nd = c == 'x' ? 2 : c == 'u' ? 4 : 8;
            long v = 0;
            for (int k = 0; k < nd; k++) {
                int h = i + 1 < n ? hexval(s[i + 1]) : -1;
                if (h < 0 || v > 0x10ffff) err(line, "bad \\%s escape", c == 'x' ? "x" : "u");
                v = v * 16 + h;
                i++;
            }
#ifdef __trivm__
            if (!bytes && v > 9841) err(line, "character above 9841: a tryte cannot hold it%s", "");
#else
            if (v > 0x10ffff || (v >= 0xd800 && v < 0xe000))
                err(line, "escape is outside Unicode scalar values%s", "");
#endif
            if (bytes) out[o++] = (char)v;
            else o += ty_textput(out + o, v);
        } else if (c >= '0' && c <= '7') {
            long v = c - '0';
            for (int k = 0; k < 2 && i + 1 < n && s[i + 1] >= '0' && s[i + 1] <= '7'; k++) v = v * 8 + s[++i] - '0';
            if (bytes && v > 255) err(line, "invalid octal escape in a bytes literal (above \\377)%s", "");
            if (bytes) out[o++] = (char)v;
            else o += ty_textput(out + o, v);
        } else {
            if (c == 'N') err(line, "\\N escapes are not supported%s", "");
            out[o++] = '\\';
            out[o++] = (char)c;
        }
    }
    if (o && !out[o - 1] && !bytes) err(line, "NUL characters in strings are not in Tryton v1 (C strings end at NUL)%s", "");
#ifndef __trivm__
    if (!bytes) {
        out[o] = 0;
        for (long i = 0; i < o;) {
            long w = ty_textwidth(out + i);
            if (w == 1 && (unsigned char)out[i] >= 0x80) err(line, "invalid UTF-8 in string literal%s", "");
            i += w;
        }
    }
#endif
    return o;
}

static int isid(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || (c >= '0' && c <= '9'); }

static char *ops3[] = { "**=", "//=", ">>=", "<<=", "...", 0 };
static char *ops2[] = { "**", "//", "==", "!=", "<=", ">=", "<<", ">>", "+=", "-=", "*=", "/=", "%=",
                        "&=", "|=", "^=", "->", ":=", 0 };
static char ops1[] = "+-*/%<>=()[]{},:.;&|^~@!";

#define MAXWORD 3812798742493L      /* (3^27 - 1) / 2 */

void lex(char *src, int line0)
{
    char *p = src;
    int line = line0, depth = 0, bol = 1;
    int ind[100], nind = 1;
    ind[0] = 0;
    toks = 0;           /* a new array: f-string fields are lexed while the file's tokens are kept */
    ntoks = cap = 0;
    for (;;) {
        if (bol && depth == 0) {
            /* measure indentation; skip blank and comment lines */
            int col = 0;
            char *q = p;
            while (*q == ' ' || *q == '\t' || *q == '\f') { col = *q == '\t' ? (col / 8 + 1) * 8 : col + 1; q++; }
            if (*q == '#') { while (*q && *q != '\n') q++; }
            if (*q == '\n') { p = q + 1; line++; continue; }
            if (*q == '\r' && q[1] == '\n') { p = q + 2; line++; continue; }
            if (!*q) { p = q; break; }
            p = q;
            bol = 0;
            if (col > ind[nind - 1]) {
                if (nind == 100) err(line, "too deeply indented%s", "");
                ind[nind++] = col;
                add(K_INDENT, line, 0, 0);
            } else {
                while (col < ind[nind - 1]) { nind--; add(K_DEDENT, line, 0, 0); }
                if (col != ind[nind - 1]) err(line, "unindent does not match any outer indentation level%s", "");
            }
        }
        int c = *p;
        if (!c) break;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f') { p++; continue; }
        if (c == '#') { while (*p && *p != '\n') p++; continue; }
        if (c == '\\' && p[1] == '\n') { p += 2; line++; continue; }
        if (c == '\n') {
            p++;
            if (depth == 0) { add(K_NL, line, 0, 0); bol = 1; }
            line++;
            continue;
        }
        /* strings, with optional prefixes */
        {
            char *q = p;
            int raw = 0, f = 0, bytes = 0;
            while (*q == 'r' || *q == 'R' || *q == 'f' || *q == 'F' || *q == 'u' || *q == 'U' || *q == 'b' || *q == 'B') {
                if (*q == 'r' || *q == 'R') raw = 1;
                else if (*q == 'f' || *q == 'F') f = 1;
                else if (*q == 'b' || *q == 'B') bytes = 1;
                q++;
            }
            if ((*q == '\'' || *q == '"') && q - p <= 2) {
                if (bytes && f) err(line, "invalid string prefix: bytes f-strings are not Python%s", "");
                int quote = *q, triple = q[1] == quote && q[2] == quote;
                int sline = line;
                q += triple ? 3 : 1;
                char *start = q;
                for (;;) {
                    if (!*q) err(sline, "unterminated string literal%s", "");
                    if (*q == '\\' && q[1]) { if (q[1] == '\n') line++; q += 2; continue; }
                    if (*q == '\n') {
                        if (!triple) err(sline, "unterminated string literal%s", "");
                        line++;
                    }
                    if (*q == quote && (!triple || (q[1] == quote && q[2] == quote))) break;
                    q++;
                }
                long n = q - start;
                if (f) add(K_FSTR, sline, sub(start, n), raw);
                else {
                    char *out = xalloc(n + 1);
                    long m = unescape(start, n, out, raw | (bytes ? 2 : 0), sline);
                    out[m] = 0;
                    add(bytes ? K_BYTES : K_STR, sline, out, m);
                }
                p = q + (triple ? 3 : 1);
                continue;
            }
        }
        if (isid(c) && !(c >= '0' && c <= '9')) {
            char *q = p;
            while (isid(*q)) q++;
            add(K_NAME, line, sub(p, q - p), 0);
            p = q;
            continue;
        }
        if ((c >= '0' && c <= '9') || (c == '.' && p[1] >= '0' && p[1] <= '9')) {
            long v = 0, base = 10;
            char *q = p;
            if (c == '0' && (p[1] == 'x' || p[1] == 'X')) { base = 16; q += 2; }
            else if (c == '0' && (p[1] == 'o' || p[1] == 'O')) { base = 8; q += 2; }
            else if (c == '0' && (p[1] == 'b' || p[1] == 'B')) { base = 2; q += 2; }
            int nd = 0;
            for (;; q++) {
                int d = *q == '_' ? -2 : hexval(*q);
                if (d == -2) continue;
                if (d < 0 || d >= base) break;
                if (v > (MAXWORD - d) / base) err(line, "integer literal too large for a 27-trit word (max %s)", "3812798742493");
                v = v * base + d;
                nd++;
            }
            if (*q == '.' || ((*q == 'e' || *q == 'E') && base == 10) || *q == 'j' || *q == 'J')
                err(line, "floats are not in Tryton v1%s", "");
            if (!nd || isid(*q)) err(line, "invalid number literal%s", "");
            if (base == 10 && c == '0' && v != 0) err(line, "leading zeros in decimal integer literals are not permitted%s", "");
            add(K_NUM, line, 0, v);
            p = q;
            continue;
        }
        int done = 0;
        for (int i = 0; ops3[i]; i++)
            if (!strncmp(p, ops3[i], 3)) { add(K_OP, line, ops3[i], 0); p += 3; done = 1; break; }
        if (!done)
            for (int i = 0; ops2[i]; i++)
                if (!strncmp(p, ops2[i], 2)) { add(K_OP, line, ops2[i], 0); p += 2; done = 1; break; }
        if (!done && strchr(ops1, c)) {
            if (c == '(' || c == '[' || c == '{') depth++;
            if ((c == ')' || c == ']' || c == '}') && depth > 0) depth--;
            add(K_OP, line, sub(p, 1), 0);
            p++;
            done = 1;
        }
        if (!done) {
            char cs[2];
            cs[0] = (char)c; cs[1] = 0;
            err(line, "unexpected character '%s'", xstrdup(cs));
        }
    }
    if (ntoks && toks[ntoks - 1].k != K_NL && toks[ntoks - 1].k != K_DEDENT) add(K_NL, line, 0, 0);
    while (nind > 1) { nind--; add(K_DEDENT, line, 0, 0); }
    add(K_EOF, line, 0, 0);
}
