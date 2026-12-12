/* lex.c - trc's tokenizer: raw tokens from a stack of open files,
 * interned names, errors, and the token stream the parser reads
 * (next, peek, accept, expect, slurp_block). The preprocessor is in
 * cpp.c: next() takes its tokens from pp_next(). */
#include "trc.h"

struct src {
    FILE *f;               /* or 0, and the text is in text */
    char *text;
    long tpos;
    char *name, *dir;
    int line, c, bol;
    struct tok *saved;     /* lookahead token read before an #include */
    int pb[8], npb;        /* pushed-back characters (stdio allows one) */
    struct src *prev;
};

static struct src *src;
struct tok *pending;      /* pushed-back / expanded tokens */
struct tok *rawpeek;
static struct tok *peektok;
struct tok *tok;
int byte_char, int32_conv;
char *incdirs[MAXINCDIRS];
int nincdirs;
int nerrors;

/* ---- interning ---- */

#define IHASH 4096
struct istr { char *s; struct istr *next; };
static struct istr *itab[IHASH];

static int shash(char *s)
{
    long h = 0;
    while (*s) {
        long c = *s;
        if (c < 0) c = -c;
        h = (h * 31 + c) % 1000003;
        s++;
    }
    return (int)(h % IHASH);
}

char *intern(char *s)
{
    int h = shash(s);
    struct istr *p;
    for (p = itab[h]; p; p = p->next)
        if (!strcmp(p->s, s)) return p->s;
    p = xalloc(sizeof(struct istr));
    p->s = xstrdup(s);
    p->next = itab[h];
    itab[h] = p;
    return p->s;
}

/* ---- diagnostics ---- */

static char *where_file(void) { return tok ? tok->file : src ? src->name : "?"; }
static int where_line(void) { return tok ? tok->line : src ? src->line : 0; }

void error(char *msg, char *arg)
{
    fprintf(stderr, "%s:%d: error: %s%s%s\n", where_file(), where_line(), msg,
            arg ? " " : "", arg ? arg : "");
    nerrors++;
    if (nerrors > 20) exit(1);
}

/* a diagnostic that does not stop the compile (#warning) */
void warning_at(char *file, int line, char *msg, char *arg)
{
    fprintf(stderr, "%s:%d: warning: %s%s%s\n", file, line, msg, arg ? " " : "", arg ? arg : "");
}

void warning(char *msg, char *arg) { warning_at(where_file(), where_line(), msg, arg); }

void fatal(char *msg, char *arg)
{
    error(msg, arg);
    exit(1);
}

/* ---- character input ---- */

static int rd(void)
{
    if (src->npb > 0) return src->pb[--src->npb];
    if (!src->f) return src->text[src->tpos] ? (unsigned char)src->text[src->tpos++] : EOF;
    return getc(src->f);
}

static void unrd(int c)
{
    if (c == EOF) return;
    if (src->npb >= 8) fatal("internal: pushback overflow", 0);
    src->pb[src->npb++] = c;
}

static int rawc(void)
{
    int c = rd();
    if (c == '\\') {
        int d = rd();
        if (d == '\n') { src->line++; return rawc(); }
        if (d == '\r') {                  /* a CRLF file's splice (decNumber) */
            int e = rd();
            if (e == '\n') { src->line++; return rawc(); }
            unrd(e);
        }
        unrd(d);
    }
    return c;
}

static int cur(void) { return src->c; }

static void adv(void)
{
    if (src->c == '\n') { src->line++; src->bol = 1; }
    src->c = rawc();
}

void lex_open(char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) fatal("cannot open", path);
    if (src) { src->saved = rawpeek; rawpeek = 0; }
    /* an #include on the last line of the main file: the lookahead past
     * the directive already hit its end; the included text comes first */
    else if (rawpeek && rawpeek->kind == T_EOF) rawpeek = 0;
    struct src *s = xalloc(sizeof(struct src));
    s->f = f;
    s->name = intern(path);
    s->line = 1;
    s->bol = 1;
    char *d = xstrdup(path);
    char *sl = strrchr(d, '/');
    if (sl) sl[1] = 0; else d[0] = 0;
    s->dir = d;
    s->prev = src;
    src = s;
    s->c = rawc();
}

struct tok *mktok(int kind)
{
    struct tok *t = xalloc(sizeof(struct tok));
    memset(t, 0, sizeof(struct tok));
    t->kind = kind;
    t->line = src ? src->line : 0;
    t->file = src ? src->name : "";
    return t;
}

int isalpha_(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
int isdigit_(int c) { return c >= '0' && c <= '9'; }

/* one character of a literal; decodes escapes and host UTF-8 */
static long lit_char(void)
{
    long c = cur();
    adv();
    if (c == '\\') {
        c = cur();
        adv();
        if (c == 'n') return 10;
        if (c == 't') return 9;
        if (c == 'r') return 13;
        if (c == 'e') return 27;
        if (c == 'a') return 7;
        if (c == 'b') return 8;
        if (c == 'f') return 12;
        if (c == 'v') return 11;
        if (c == 'x') {
            long v = 0;
            for (;;) {
                int d = cur();
                if (isdigit_(d)) v = v * 16 + d - '0';
                else if (d >= 'a' && d <= 'f') v = v * 16 + d - 'a' + 10;
                else if (d >= 'A' && d <= 'F') v = v * 16 + d - 'A' + 10;
                else break;
                adv();
            }
            return T->unit_trytes || v < 128 ? v : RAW_BYTE + v % 256;
        }
        if (c >= '0' && c <= '7') {
            long v = c - '0';
            int k = 0;
            while (k < 2 && cur() >= '0' && cur() <= '7') { v = v * 8 + cur() - '0'; adv(); k++; }
            return T->unit_trytes || v < 128 ? v : RAW_BYTE + v % 256;
        }
        return c;
    }
    if (c < 0 || c >= 128) {
        /* host bytes of a UTF-8 sequence (char may be signed) */
        long b = c < 0 ? c + 256 : c;
        int more = 0;
        if (b >= 0xC0 && b < 0xE0) { more = 1; c = b - 0xC0; }
        else if (b >= 0xE0 && b < 0xF0) { more = 2; c = b - 0xE0; }
        else if (b >= 0xF0 && b < 0xF8) { more = 3; c = b - 0xF0; }
        else if (b >= 128 && b < 0xC0) return b;   /* stray continuation */
        else return c;                              /* guest codepoint */
        while (more > 0) {
            long d = cur();
            if (d < 0) d = d + 256;
            if (d < 128 || d >= 0xC0) break;
            c = c * 64 + d - 128;
            adv();
            more--;
        }
    }
    return c;
}

static char *puncts[] = {
    "...", "<<=", ">>=", "->", "++", "--", "<<", ">>", "<=", ">=", "==", "!=",
    "&&", "||", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "##", 0
};

/* text read as if it were a file called name, before what is open:
 * the -D definitions as "#define NAME VALUE" lines, as gcc does */
void lex_open_text(char *name, char *text)
{
    if (src) { src->saved = rawpeek; rawpeek = 0; }
    struct src *s = xalloc(sizeof(struct src));
    memset(s, 0, sizeof *s);
    s->text = xstrdup(text);
    s->name = intern(name);
    s->line = 1;
    s->bol = 1;
    s->dir = xstrdup("");
    s->prev = src;
    src = s;
    s->c = rawc();
}

static struct tok *lex_raw(void)
{
    char buf[512];
    int n, sp = 0;
    for (;;) {
        if (!src) return mktok(T_EOF);
        int c = cur();
        if (c == EOF) {
            struct src *s = src;
            if (s->f) fclose(s->f);
            src = s->prev;
            if (!src) return mktok(T_EOF);
            if (src->saved) { struct tok *t = src->saved; src->saved = 0; return t; }
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v' || c == '\n') { adv(); sp = 1; continue; }
        if (c == '/') {
            int d = rd();
            if (d == '/') {
                while (cur() != '\n' && cur() != EOF) adv();
                sp = 1;
                continue;
            }
            if (d == '*') {
                adv();
                for (;;) {
                    if (cur() == EOF) break;
                    if (cur() == '*') { adv(); if (cur() == '/') { adv(); break; } }
                    else adv();
                }
                sp = 1;
                continue;
            }
            unrd(d);
        }
        break;
    }
    struct tok *t = mktok(T_PUNCT);
    t->space = sp;
    t->bol = src->bol;
    src->bol = 0;
    int c = cur();
    if (isalpha_(c) || c < 0 || c >= 128) {
        n = 0;
        while ((isalpha_(cur()) || isdigit_(cur()) || cur() < 0 || cur() >= 128) && n < 500) {
            buf[n++] = (char)cur();
            adv();
        }
        buf[n] = 0;
        t->kind = T_ID;
        t->s = intern(buf);
        return t;
    }
    int isnum = isdigit_(c);
    if (c == '.') { int d = rd(); unrd(d); isnum = isdigit_(d); }
    if (isnum) {
        long v = 0, dexp = 0;
        struct cval w;
        int base = 10, nd = 0, bad8 = 0, real = 0, isf = 0, ns = 0;
        char dd[520], sp[520];                     /* decimal digits; spelling */
        w.lo = 0;
        w.hi = 0;
        if (c == '0') {
            adv();
            sp[ns++] = '0';
            if (cur() == 'x' || cur() == 'X') { base = 16; adv(); sp[ns++] = 'x'; }
            else base = 8;
        }
        for (;;) {
            int d = cur(), dv;
            if (isdigit_(d)) dv = d - '0';
            else if (base == 16 && d >= 'a' && d <= 'f') dv = d - 'a' + 10;
            else if (base == 16 && d >= 'A' && d <= 'F') dv = d - 'A' + 10;
            else break;
            if (dv >= base) {
                if (base == 8 && dv < 10) bad8 = 1;    /* fine in 09.5 */
                else error("bad digit in number", 0);
            }
            v = v * base + dv;
            cv_digit(&w, base, dv);                /* exact 64-bit limbs */
            if (nd < 500) dd[nd++] = (char)d; else dexp++;
            if (ns < 500) sp[ns++] = (char)d;
            adv();
        }
        if (base != 16 && (cur() == '.' || cur() == 'e' || cur() == 'E')) {
            /* a real literal: exact decimal digits, which the target
             * converts to its format when the parser types it */
            real = 1;
            if (cur() == '.') {
                adv();
                if (ns < 500) sp[ns++] = '.';
                while (isdigit_(cur())) {
                    if (nd < 500) { dd[nd++] = (char)cur(); dexp--; }
                    if (ns < 500) sp[ns++] = (char)cur();
                    adv();
                }
            }
            if (cur() == 'e' || cur() == 'E') {
                long ev = 0;
                int es = 1;
                if (ns < 500) sp[ns++] = 'e';
                adv();
                if (cur() == '+' || cur() == '-') { if (cur() == '-') es = -1; if (ns < 500) sp[ns++] = (char)cur(); adv(); }
                if (!isdigit_(cur())) error("bad exponent in number", 0);
                while (isdigit_(cur())) {
                    if (ev < 100000) ev = ev * 10 + cur() - '0';
                    if (ns < 500) sp[ns++] = (char)cur();
                    adv();
                }
                dexp = dexp + es * ev;
            }
            while (cur() == 'f' || cur() == 'F' || cur() == 'l' || cur() == 'L') {
                if (cur() == 'f' || cur() == 'F') isf = 1;
                if (ns < 500) sp[ns++] = (char)cur();
                adv();
            }
        }
        if (real) {
            int z = 0;
            while (z < nd && dd[z] == '0') z++;
            dd[nd] = 0;
            sp[ns] = 0;
            t->kind = T_NUM;
            t->val = 0;
            t->rdig = xstrdup(dd + z);
            t->rexp = dexp;
            t->s = intern(sp);                     /* for # and ## */
            t->slen = isf ? 24 : 8;                /* 8: real, 16: float */
            return t;
        }
        if (bad8) error("bad digit in number", 0);
        int uns = 0, longs = 0;
        while (cur() == 'l' || cur() == 'L' || cur() == 'u' || cur() == 'U') {
            if (cur() == 'u' || cur() == 'U') uns = 1; else longs++;
            if (ns < 500) sp[ns++] = (char)cur();
            adv();
        }
        sp[ns] = 0;
        t->kind = T_NUM;
        t->s = intern(sp);                         /* for # and ## */
        t->val = v;
        t->w_lo = w.lo;
        t->w_hi = w.hi;
        /* 2: larger than a 27-trit word holds (3812798742493); 4: LL, 32: L */
        t->slen = uns + ((w.hi > 887 || (w.hi == 887 && w.lo > 3162750941L)) ? 2 : 0) +
                  (longs >= 2 ? 4 : longs ? 32 : 0);
        return t;
    }
    if (c == '\'') {
        adv();
        t->kind = T_NUM;
        t->val = 0;
        if (cur() != '\'' && cur() != '\n') t->val = lit_char();
        if (t->val >= RAW_BYTE) t->val -= RAW_BYTE;      /* '\xff': the byte */
        if (cur() == '\'') adv(); else error("unterminated character constant", 0);
        return t;
    }
    if (c == '"') {
        long tmp[4096];
        n = 0;
        adv();
        while (cur() != '"' && cur() != '\n' && cur() != EOF) {
            if (n >= 4095) fatal("string literal too long", 0);
            tmp[n++] = lit_char();
        }
        if (cur() == '"') adv(); else error("unterminated string", 0);
        t->kind = T_STR;
        t->str = xalloc((n + 1) * sizeof(long));
        memcpy(t->str, tmp, n * sizeof(long));
        t->slen = n;
        return t;
    }
    for (int i = 0; puncts[i]; i++) {
        char *p = puncts[i];
        if (p[0] != c) continue;
        /* match the rest by peeking raw characters */
        int len = (int)strlen(p), ok = 1;
        int got[3];
        int ng = 0;
        for (int k = 1; k < len; k++) {
            int d = rd();
            got[ng++] = d;
            if (d != p[k]) { ok = 0; break; }
        }
        while (ng > 0) unrd(got[--ng]);
        if (!ok) continue;
        for (int k = 1; k < len; k++) rd();
        adv();
        t->s = intern(p);
        return t;
    }
    buf[0] = (char)c;
    buf[1] = 0;
    adv();
    t->s = intern(buf);
    return t;
}

struct tok *raw_next(void)
{
    if (rawpeek) { struct tok *t = rawpeek; rawpeek = 0; return t; }
    return lex_raw();
}

struct tok *raw_peek(void)
{
    if (!rawpeek) rawpeek = lex_raw();
    return rawpeek;
}

/* rest of the directive line */
struct tok *line_tokens(void)
{
    struct tok *head = 0, *tail = 0;
    for (;;) {
        struct tok *p = raw_peek();
        if (p->kind == T_EOF || p->bol) break;
        p = raw_next();
        p->next = 0;
        if (tail) tail->next = p; else head = p;
        tail = p;
    }
    return head;
}

void next(void)
{
    if (peektok) { tok = peektok; peektok = 0; return; }
    tok = pp_next();
}

struct tok *peek(void)
{
    if (!peektok) peektok = pp_next();
    return peektok;
}

/* Read a brace-balanced block starting at tok (a "{"), fully expanded,
 * and push it back so the parser reads the same tokens again. Returns a
 * copy of the block as a list (n tokens) for a look-ahead scan. */
struct tok *slurp_block(long *n)
{
    struct tok *head = 0, *tail = 0, *t = tok;
    long depth = 0, k = 0;
    for (;;) {
        struct tok *c = copy_tok(t);
        c->noexp = 1;
        if (tail) tail->next = c; else head = c;
        tail = c;
        k++;
        if (t->kind == T_EOF) break;
        if (t->kind == T_PUNCT && t->s[0] == '{' && !t->s[1]) depth++;
        if (t->kind == T_PUNCT && t->s[0] == '}' && !t->s[1] && --depth == 0) break;
        if (peektok) { t = peektok; peektok = 0; }
        else t = pp_next();
    }
    /* replay: tok stays, the rest goes back in front of pending. The
     * caller must scan the list before the parser reads on, since
     * reading unlinks the tokens. */
    if (head->next) push_list(head->next, tail);
    *n = k;
    return head;
}

int is(char *s) { return tok->kind == T_PUNCT && !strcmp(tok->s, s); }

int accept(char *s)
{
    if (is(s)) { next(); return 1; }
    return 0;
}

void expect(char *s)
{
    if (!accept(s)) {
        char buf[64];
        snprintf(buf, sizeof buf, "'%s' before '%s'", s,
                 tok->kind == T_EOF ? "end of file" : tok->s ? tok->s : "literal");
        error("expected", buf);
        if (tok->kind != T_EOF) next();
    }
}
