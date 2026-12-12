/* tas.c - the assembler: source .tas -> relocatable object.
 *
 *   tas [--target=trivm|riscv64|x86_64] [-o out.o] in.tas
 *
 * Two passes over the file. Output is an object (docs/TOOLCHAIN.md)
 * that tld links. Written in the C subset trc compiles (self-hosting).
 * This file is the core: lines, labels, symbols, sections, .equ,
 * expressions, relocation records and the object's layout. What a
 * machine adds (instructions, its data directives, the units of its
 * object format) is the target's: tas_trivm.c for trivm (the default),
 * tas_rv64.c and tas_rv64d.c for riscv64 (TOOLCHAIN-RV64.md §3.6).
 *
 * A target that relaxes (riscv64: conditional branches out of reach
 * become an inverted branch over a jump) runs pass 1 again until no
 * statement changes its size; labels then move only in those repeats.
 *
 * Syntax, one statement per line, ';' starts a comment:
 *   label:                     local to this object unless .global
 *   .text .data .bss           switch section
 *   .global a, b   .extern c   export / import symbols
 *   .equ NAME, value           assembly-time constant
 *   OP operands, and the target's directives (trivm: .word .tryte
 *   .asciz .zero; every statement starts on a word boundary; riscv64:
 *   .byte .half .word .dword .zero .asciz .align)
 */
#include "tas.h"

struct sym *tab[HASH];
long *secbuf[NSEC];
long seccap[NSEC];
long secsz[NSEC];
long secalign[NSEC];
int cursec;
struct rel *rels;
int nrel;
static int relcap;
int pass, lineno, iter, stmtno;
static char *srcname;
/* without --target: the machine it runs on, in trinix; else trivm */
#if defined(__trinix__) && defined(__riscv)
static int target = TGT_RV64;
#elif defined(__trinix__) && defined(__x86_64__)
static int target = TGT_X86_64;
#else
static int target = TGT_TRIVM;
#endif

void die(char *msg, char *arg)
{
    fprintf(stderr, "tas: %s:%d: %s%s%s\n", srcname, lineno, msg,
            arg ? ": " : "", arg ? arg : "");
    exit(1);
}

static char *xstrdup(char *s)
{
    char *p = malloc(strlen(s) + 1);
    strcpy(p, s);
    return p;
}

static int hashstr(char *s)
{
    long h = 0;
    while (*s) {
        long c = *s;
        if (c < 0) c = -c;
        h = (h * 31 + c) % 1000003;
        s++;
    }
    return (int)(h % HASH);
}

struct sym *lookup(char *name, int create)
{
    int h = hashstr(name);
    struct sym *s;
    for (s = tab[h]; s; s = s->next)
        if (!strcmp(s->name, name)) return s;
    if (!create) return 0;
    s = malloc(sizeof(struct sym));
    memset(s, 0, sizeof(struct sym));
    s->name = xstrdup(name);
    s->sec = -1;
    s->next = tab[h];
    tab[h] = s;
    return s;
}

/* ---- output buffer ---- */

void put_unit(long v)
{
    int s = cursec;
    if (s == 2 && v) die("data in .bss (only zeros: .zero, .space)", 0);
    if (pass == 2 && s != 2) {
        if (secsz[s] >= seccap[s]) {
            long ncap = seccap[s] ? seccap[s] * 2 : 3000;
            long *nb = malloc(ncap * sizeof(long));
            if (secbuf[s]) { memcpy(nb, secbuf[s], secsz[s] * sizeof(long)); free(secbuf[s]); }
            secbuf[s] = nb;
            seccap[s] = ncap;
        }
        secbuf[s][secsz[s]] = v;
    }
    secsz[s]++;
}


int add_rel(int kind, struct sym *s, long add)
{
    if (pass != 2) return -1;
    if (nrel >= relcap) {
        int ncap = relcap ? relcap * 2 : 256;
        struct rel *n = malloc(ncap * sizeof(struct rel));
        if (rels) { memcpy(n, rels, nrel * sizeof(struct rel)); free(rels); }
        rels = n;
        relcap = ncap;
    }
    rels[nrel].sec = cursec;
    rels[nrel].off = secsz[cursec];
    rels[nrel].kind = kind;
    rels[nrel].s = s;
    rels[nrel].add = add;
    rels[nrel].anchor = -1;
    return nrel++;
}

/* ---- lexing helpers ---- */

char *skipws(char *p)
{
    while (*p == ' ' || *p == '\t') p++;
    return p;
}

void rtrim(char *p)
{
    int n = (int)strlen(p);
    while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\t' || p[n - 1] == '\r' ||
                     p[n - 1] == '\n'))
        p[--n] = 0;
}

int isid(int c) { return isalnum(c) || c == '_' || c == '.' || c == '$'; }

/* split operands at top-level commas (quotes respected) */
int split(char *p, char **out, int max)
{
    int n = 0, inq = 0;
    p = skipws(p);
    if (!*p) return 0;
    out[n++] = p;
    while (*p) {
        if (*p == '"') inq = !inq;
        else if (*p == '\\' && inq && p[1]) p++;
        else if (*p == ',' && !inq) {
            *p = 0;
            rtrim(out[n - 1]);
            if (n >= max) die("too many operands", 0);
            out[n++] = skipws(p + 1);
        }
        p++;
    }
    rtrim(out[n - 1]);
    return n;
}


long number(char *s, int *ok)
{
    long v = 0;
    int neg = 0;
    *ok = 1;
    if (*s == '-') { neg = 1; s++; }
    else if (*s == '+') s++;
    if (*s == '\'') {                  /* 'c' or '\c': one character, closed */
        if (s[1] == '\\') {
            int c = s[2];
            v = c == 'n' ? 10 : c == 't' ? 9 : c == 'r' ? 13 : c == '0' ? 0 : c;
            if (!c || s[3] != '\'' || s[4]) *ok = 0;
        } else {
            v = s[1];
            if (!s[1] || s[2] != '\'' || s[3]) *ok = 0;
        }
    } else if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
        if (!*s) *ok = 0;
        while (*s) {
            int c = tolower(*s);
            if (isdigit(c)) v = v * 16 + c - '0';
            else if (c >= 'a' && c <= 'f') v = v * 16 + c - 'a' + 10;
            else { *ok = 0; break; }
            s++;
        }
    } else {
        if (!isdigit(*s)) *ok = 0;
        while (*s) {
            if (!isdigit(*s)) { *ok = 0; break; }
            v = v * 10 + *s - '0';
            s++;
        }
    }
    return neg ? -v : v;
}

/* expression: number | sym | sym+num | sym-num.  Returns the numeric
 * part; *sp gets the symbol (0 for a plain number or .equ). */
long expr(char *s, struct sym **sp)
{
    char name[128];
    int ok, n = 0;
    long add = 0;
    *sp = 0;
    s = skipws(s);
    if (!isalpha(*s) && *s != '_' && *s != '.' && *s != '$') {
        long v = number(s, &ok);
        if (!ok) die("bad number", s);
        return v;
    }
    while (isid(*s) && n < 127) name[n++] = *s++;
    name[n] = 0;
    if (isid(*s)) die("name longer than 127 characters", name);
    s = skipws(s);
    if (*s == '+' || *s == '-') {
        add = number(skipws(s + 1), &ok);
        if (!ok) die("bad offset", s);
        if (*s == '-') add = -add;
    } else if (*s) die("bad expression", s);
    struct sym *y = lookup(name, 1);
    if (y->isequ) return y->val + add;
    *sp = y;
    return add;
}


void need(int n, int want, char *op)
{
    if (n != want) die("wrong operand count", op);
}


/* ---- the target ---- */

static void instr(char *mn, char *rest)
{
    stmtno++;
    switch (target) { case TGT_TRIVM: tv_instr(mn, rest); return; case TGT_RV64: rv_instr(mn, rest); return; case TGT_X86_64: x_instr(mn, rest); return; }
}

static int target_directive(char *d, char *rest)
{
    switch (target) { case TGT_TRIVM: return tv_directive(d, rest); case TGT_RV64: return rv_directive(d, rest); case TGT_X86_64: return x_directive(d, rest); }
    return 0;
}

/* a statement or a label starts here */
static void align(void)
{
    switch (target) { case TGT_TRIVM: tv_align(); return; case TGT_RV64: rv_align(); return; case TGT_X86_64: x_align(); return; }
}

/* after a pass 1: must it run again (a statement changed its size)? */
static int relax_again(void)
{
    switch (target) { case TGT_RV64: return rv_relax_again(); }
    return 0;
}

static void put_magic(FILE *f)
{
    switch (target) { case TGT_TRIVM: tv_put_magic(f); return; case TGT_RV64: rv_put_magic(f); return; case TGT_X86_64: x_put_magic(f); return; }
}

static void put_num(FILE *f, long v)
{
    switch (target) { case TGT_TRIVM: tv_put_num(f, v); return; case TGT_RV64: rv_put_num(f, v); return; case TGT_X86_64: x_put_num(f, v); return; }
}

static void put_name(FILE *f, char *s)
{
    switch (target) { case TGT_TRIVM: tv_put_str(f, s); return; case TGT_RV64: rv_put_str(f, s); return; case TGT_X86_64: x_put_str(f, s); return; }
}

static void put_units(FILE *f, long *u, long n)
{
    switch (target) { case TGT_TRIVM: tv_put_units(f, u, n); return; case TGT_RV64: rv_put_units(f, u, n); return; case TGT_X86_64: x_put_units(f, u, n); return; }
}

static void directive(char *d, char *rest)
{
    char *a[256];
    int n, i;
    struct sym *y;
    if (!strcmp(d, ".text")) { cursec = 0; return; }
    if (!strcmp(d, ".data")) { cursec = 1; return; }
    if (!strcmp(d, ".bss"))  { cursec = 2; return; }
    if (!strcmp(d, ".global") || !strcmp(d, ".globl") || !strcmp(d, ".export")) {
        n = split(rest, a, 256);
        for (i = 0; i < n; i++) lookup(a[i], 1)->global = 1;
        return;
    }
    if (!strcmp(d, ".extern")) {
        n = split(rest, a, 256);
        for (i = 0; i < n; i++) lookup(a[i], 1)->ext = 1;
        return;
    }
    if (!strcmp(d, ".equ") || !strcmp(d, ".set")) {
        n = split(rest, a, 256);
        need(n, 2, d);
        y = lookup(a[0], 1);
        long v = expr(a[1], &y);
        if (y) die(".equ value must be a number", a[1]);
        y = lookup(a[0], 1);
        if (pass == 1 && !iter && (y->isequ || y->sec >= 0)) die("duplicate symbol", a[0]);
        y->isequ = 1;
        y->val = v;
        return;
    }
    if (target_directive(d, rest)) return;
    die("unknown directive", d);
}

static void define_label(char *name)
{
    struct sym *s = lookup(name, 1);
    if (pass == 1) {
        if (!iter && (s->sec >= 0 || s->isequ)) die("duplicate symbol", name);
        s->sec = cursec;
        s->off = secsz[cursec];
    } else if (s->off != secsz[cursec] || s->sec != cursec) {
        die("internal: label moved between passes", name);
    }
}

static void line(char *s)
{
    char word[128];
    int inq = 0, n;
    char *p;
    for (p = s; *p; p++) {
        if (*p == '"') inq = !inq;
        else if (*p == '\\' && inq && p[1]) p++;
        else if (*p == ';' && !inq) { *p = 0; break; }
    }
    rtrim(s);
    p = skipws(s);
    for (;;) {
        if (!*p) return;
        n = 0;
        while (isid(*p) && n < 127) word[n++] = *p++;
        word[n] = 0;
        if (isid(*p)) die("name longer than 127 characters", word);
        if (!n) die("syntax error", p);
        if (*p == ':') {
            align();
            define_label(word);
            p = skipws(p + 1);
            continue;
        }
        break;
    }
    if (word[0] == '.') directive(word, p);
    else instr(word, p);
}

static void run_pass(int which)
{
    char buf[4096];
    FILE *f = fopen(srcname, "r");
    if (!f) { fprintf(stderr, "tas: cannot open %s\n", srcname); exit(1); }
    pass = which;
    lineno = 0;
    stmtno = 0;
    cursec = 0;
    for (int i = 0; i < NSEC; i++) secsz[i] = 0;
    while (fgets(buf, sizeof buf, f)) {
        lineno++;
        long n = strlen(buf);
        if (n == sizeof buf - 1 && buf[n - 1] != '\n') die("line longer than 4095 characters", 0);
        line(buf);
    }
    for (int i = 0; i < NSEC; i++) { cursec = i; align(); }
    fclose(f);
}


/* the object (docs/TOOLCHAIN.md; TOB3 on trivm, a word stream like TRX;
 * TOB8 on riscv64, bytes: TOOLCHAIN-RV64.md §3.7), its numbers and
 * section contents in the target's units */

static void write_obj(char *out, char *mod)
{
    FILE *f = fopen(out, "wb");
    struct sym *s;
    int i;
    long n;
    if (!f) { fprintf(stderr, "tas: cannot write %s\n", out); exit(1); }
    put_magic(f);
    put_name(f, mod);
    for (i = 0; i < 3; i++) {
        put_num(f, secsz[i]);
        if (target != TGT_TRIVM) put_num(f, secalign[i]);    /* TOB8: and its alignment */
    }
    for (n = 0, i = 0; i < HASH; i++)              /* symbols */
        for (s = tab[i]; s; s = s->next)
            if (!s->isequ && s->sec >= 0) n++;
    put_num(f, n);
    for (i = 0; i < HASH; i++)
        for (s = tab[i]; s; s = s->next) {
            if (s->isequ || s->sec < 0) continue;
            put_name(f, s->name);
            put_num(f, s->sec);
            put_num(f, s->off);
            put_num(f, s->global);
        }
    for (n = 0, i = 0; i < HASH; i++)              /* externals */
        for (s = tab[i]; s; s = s->next) {
            if (s->isequ || s->sec >= 0) continue;
            if (s->global) die("global symbol never defined", s->name);
            if (s->ext) n++;
        }
    put_num(f, n);
    for (i = 0; i < HASH; i++)
        for (s = tab[i]; s; s = s->next)
            if (!s->isequ && s->sec < 0 && s->ext) put_name(f, s->name);
    put_num(f, nrel);                             /* relocations */
    for (i = 0; i < nrel; i++) {
        struct rel *r = &rels[i];
        put_num(f, r->sec);
        put_num(f, r->off);
        put_num(f, r->kind);
        if (r->s->sec >= 0 && !r->s->global) {     /* local target: section + offset */
            put_num(f, r->s->sec);
            put_num(f, r->s->off + r->add);
        } else {
            put_num(f, -1);
            put_name(f, r->s->name);
            put_num(f, r->add);
        }
        if (r->anchor >= 0) put_num(f, r->anchor);     /* TOB8's LO12 kinds */
    }
    put_units(f, secbuf[0], secsz[0]);
    put_units(f, secbuf[1], secsz[1]);
    if (fclose(f) != 0) { fprintf(stderr, "tas: cannot write %s\n", out); exit(1); }
}

int main(int argc, char **argv)
{
    char *out = 0, *in = 0;
    char mod[128];
    int i;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc) out = argv[++i];
        else if (!strncmp(argv[i], "--target=", 9)) {
            if (!strcmp(argv[i] + 9, "trivm")) target = TGT_TRIVM;
            else if (!strcmp(argv[i] + 9, "riscv64")) target = TGT_RV64;
            else if (!strcmp(argv[i] + 9, "x86_64")) target = TGT_X86_64;
            else {
                fprintf(stderr, "tas: unknown target %s (known: trivm riscv64 x86_64)\n", argv[i] + 9);
                return 2;
            }
        }
        else if (argv[i][0] == '-') { fprintf(stderr, "usage: tas [--target=trivm|riscv64|x86_64] [-o out.o] in.tas\n"); return 2; }
        else in = argv[i];
    }
    if (!in) { fprintf(stderr, "usage: tas [--target=trivm|riscv64|x86_64] [-o out.o] in.tas\n"); return 2; }
    srcname = in;
    /* module name: basename without extension */
    char *b = strrchr(in, '/');
    b = b ? b + 1 : in;
    for (i = 0; b[i] && b[i] != '.' && i < 127; i++) mod[i] = b[i];
    mod[i] = 0;
    char defout[256];
    if (!out) {
        snprintf(defout, sizeof defout, "%s.o", mod);
        out = defout;
    }
    if (target == TGT_RV64) secalign[0] = 4;       /* instructions */
    if (target == TGT_X86_64) secalign[0] = 16;    /* instructions */
    for (i = 0; i < NSEC; i++) if (!secalign[i]) secalign[i] = 1;
    run_pass(1);
    while (relax_again()) {                         /* sizes only grow: this ends */
        iter++;
        run_pass(1);
    }
    run_pass(2);
    write_obj(out, mod);
    return 0;
}
