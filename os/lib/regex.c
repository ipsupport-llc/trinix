/* regex.c - POSIX regular expressions (regcomp/regexec/regerror/regfree).
 *
 * Basic and extended syntax: literals . [] [^] [:class:] ^ $ * + ?
 * {m,n} groups, alternation, back-references \1..\9; REG_ICASE,
 * REG_NEWLINE, REG_NOSUB, REG_NOTBOL, REG_NOTEOL. BRE also accepts the
 * common GNU extensions \+ \? \|, and both syntaxes the word
 * boundaries \< and \> (a word character is a letter, a digit or _;
 * isalpha() counts every character from 128 up as a letter).
 *
 * The pattern is parsed into a tree and matched by backtracking with
 * explicit continuations (frames live on the C stack). Matching is
 * leftmost with greedy repetition and first-alternative preference,
 * which agrees with POSIX leftmost-longest for the usual patterns.
 */
#include <regex.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

enum { R_CHAR = 1, R_ANY, R_SET, R_BOL, R_EOL, R_SEQ, R_ALT, R_REP, R_GROUP, R_BREF, R_EMPTY, R_BOW, R_EOW };

struct rnode {
    int type, c, neg, group, min, max;
    struct rnode **kids;
    int nkids;
    long *ranges;              /* R_SET: lo,hi pairs */
    int nranges;
    int classes[12];           /* R_SET: [:class:] flags */
};

struct rprog {
    struct rnode *root;
    int flags, ngroups;
};

/* ---------------- parsing ---------------- */

static char *P;
static int perr, pflags, pgroups;

static struct rnode *node(int type)
{
    struct rnode *n = calloc(1, sizeof(struct rnode));
    if (!n) { perr = REG_ESPACE; return 0; }
    n->type = type;
    return n;
}

static void add_kid(struct rnode *n, struct rnode *k)
{
    struct rnode **nk = malloc((n->nkids + 1) * sizeof(struct rnode *));
    for (int i = 0; i < n->nkids; i++) nk[i] = n->kids[i];
    nk[n->nkids++] = k;
    free(n->kids);
    n->kids = nk;
}

static void add_range(struct rnode *n, long lo, long hi)
{
    long *nr = malloc((n->nranges + 1) * 2 * sizeof(long));
    for (int i = 0; i < n->nranges * 2; i++) nr[i] = n->ranges[i];
    nr[n->nranges * 2] = lo;
    nr[n->nranges * 2 + 1] = hi;
    n->nranges++;
    free(n->ranges);
    n->ranges = nr;
}

static char *class_names[] = { "alpha", "digit", "alnum", "upper", "lower", "space",
                               "punct", "print", "graph", "cntrl", "xdigit", "blank", 0 };

static int in_class(int k, int c)
{
    switch (k) {
    case 0: return isalpha(c);
    case 1: return isdigit(c);
    case 2: return isalnum(c);
    case 3: return isupper(c);
    case 4: return islower(c);
    case 5: return isspace(c);
    case 6: return ispunct(c);
    case 7: return isprint(c);
    case 8: return isprint(c) && c != ' ';
    case 9: return iscntrl(c);
    case 10: return isxdigit(c);
    case 11: return c == ' ' || c == '\t';
    }
    return 0;
}

static struct rnode *bracket(void)
{
    struct rnode *n = node(R_SET);
    if (!n) return 0;
    P++;                                         /* '[' */
    if (*P == '^') { n->neg = 1; P++; }
    int first = 1;
    while (*P && (*P != ']' || first)) {
        first = 0;
        if (P[0] == '[' && P[1] == ':') {
            char *e = strstr(P + 2, ":]");
            if (!e) { perr = REG_ECTYPE; return n; }
            int k = 0, len = (int)(e - (P + 2));
            for (; class_names[k]; k++)
                if ((int)strlen(class_names[k]) == len && !strncmp(P + 2, class_names[k], len)) break;
            if (!class_names[k]) { perr = REG_ECTYPE; return n; }
            n->classes[k] = 1;
            P = e + 2;
            continue;
        }
        if (P[0] == '[' && (P[1] == '=' || P[1] == '.')) {
            int lc = P[2];
            char *e = P + 3;
            while (*e && !(e[0] == P[1] && e[1] == ']')) e++;
            if (!*e) { perr = REG_EBRACK; return n; }
            add_range(n, lc, lc);
            P = e + 2;
            continue;
        }
        long lo = *P++;
        if (P[0] == '-' && P[1] && P[1] != ']') {
            long hi = P[1];
            P += 2;
            if (hi < lo) { perr = REG_ERANGE; return n; }
            add_range(n, lo, hi);
        } else add_range(n, lo, lo);
    }
    if (*P != ']') { perr = REG_EBRACK; return n; }
    P++;
    return n;
}

static struct rnode *alternation(int depth);

/* an atom: returns 0 at the end of a branch */
static struct rnode *atom(int depth, int at_start)
{
    int ere = pflags & REG_EXTENDED;
    struct rnode *n;
    int c = *P;
    if (!c) return 0;
    if (ere) {
        if (c == '|' || (c == ')' && depth > 0)) return 0;
        if (c == '(') {
            P++;
            int g = ++pgroups;
            n = node(R_GROUP);
            n->group = g;
            add_kid(n, alternation(depth + 1));
            if (*P != ')') { perr = REG_EPAREN; return n; }
            P++;
            return n;
        }
        if ((c == '*' || c == '+' || c == '?') && at_start) { P++; n = node(R_CHAR); n->c = c; return n; }
        if (c == '{' && at_start) { P++; n = node(R_CHAR); n->c = c; return n; }
    } else {
        if (c == '\\' && (P[1] == '|' || (P[1] == ')' && depth > 0))) return 0;
        if (c == '\\' && P[1] == '(') {
            P += 2;
            int g = ++pgroups;
            n = node(R_GROUP);
            n->group = g;
            add_kid(n, alternation(depth + 1));
            if (!(P[0] == '\\' && P[1] == ')')) { perr = REG_EPAREN; return n; }
            P += 2;
            return n;
        }
        if (c == '*' && at_start) { P++; n = node(R_CHAR); n->c = '*'; return n; }
    }
    if (c == '.') { P++; return node(R_ANY); }
    if (c == '[') return bracket();
    if (c == '^' && (ere || at_start)) { P++; return node(R_BOL); }
    if (c == '$' && (ere || P[1] == 0 || (P[1] == '\\' && (P[2] == ')' || P[2] == '|')))) {
        P++;
        return node(R_EOL);
    }
    if (c == '\\' && P[1]) {
        int d = P[1];
        P += 2;
        if (d >= '1' && d <= '9') {
            n = node(R_BREF);
            n->group = d - '0';
            if (n->group > pgroups) perr = REG_ESUBREG;
            return n;
        }
        if (d == '<' || d == '>') return node(d == '<' ? R_BOW : R_EOW);   /* word boundaries */
        n = node(R_CHAR);
        n->c = d == 'n' ? '\n' : d == 't' ? '\t' : d;
        return n;
    }
    P++;
    n = node(R_CHAR);
    n->c = c;
    return n;
}

static int number(int *v)
{
    if (!isdigit(*P)) return 0;
    int n = 0;
    while (isdigit(*P)) n = n * 10 + *P++ - '0';
    *v = n;
    return 1;
}

/* postfix operators after an atom */
static struct rnode *repeat(struct rnode *a)
{
    int ere = pflags & REG_EXTENDED;
    for (;;) {
        int min, max;
        if (*P == '*') { P++; min = 0; max = -1; }
        else if (ere && *P == '+') { P++; min = 1; max = -1; }
        else if (ere && *P == '?') { P++; min = 0; max = 1; }
        else if (!ere && P[0] == '\\' && P[1] == '+') { P += 2; min = 1; max = -1; }
        else if (!ere && P[0] == '\\' && P[1] == '?') { P += 2; min = 0; max = 1; }
        else if ((ere && *P == '{' && isdigit(P[1])) || (!ere && P[0] == '\\' && P[1] == '{')) {
            P += ere ? 1 : 2;
            if (!number(&min)) { perr = REG_BADBR; return a; }
            max = min;
            if (*P == ',') { P++; if (!number(&max)) max = -1; }
            if (ere ? *P != '}' : !(P[0] == '\\' && P[1] == '}')) { perr = REG_EBRACE; return a; }
            P += ere ? 1 : 2;
            if (max >= 0 && max < min) { perr = REG_BADBR; return a; }
        } else return a;
        if (a->type == R_BOL || a->type == R_EOL || a->type == R_BOW || a->type == R_EOW) continue;
        struct rnode *r = node(R_REP);
        r->min = min;
        r->max = max;
        add_kid(r, a);
        a = r;
    }
}

static struct rnode *branch(int depth)
{
    struct rnode *s = node(R_SEQ);
    int start = 1;
    for (;;) {
        if (perr) return s;
        struct rnode *a = atom(depth, start);
        if (!a) break;
        start = a->type == R_BOL;
        a = repeat(a);
        add_kid(s, a);
    }
    return s;
}

static struct rnode *alternation(int depth)
{
    int ere = pflags & REG_EXTENDED;
    struct rnode *alt = node(R_ALT);
    for (;;) {
        add_kid(alt, branch(depth));
        if (perr) return alt;
        if (ere && *P == '|') { P++; continue; }
        if (!ere && P[0] == '\\' && P[1] == '|') { P += 2; continue; }
        break;
    }
    return alt->nkids == 1 ? alt->kids[0] : alt;
}

static void free_tree(struct rnode *n)
{
    if (!n) return;
    for (int i = 0; i < n->nkids; i++) free_tree(n->kids[i]);
    free(n->kids);
    free(n->ranges);
    free(n);
}

int regcomp(regex_t *re, char *pattern, int cflags)
{
    P = pattern;
    perr = 0;
    pflags = cflags;
    pgroups = 0;
    struct rnode *root = alternation(0);
    if (!perr && *P) perr = (pflags & REG_EXTENDED) && *P == ')' ? REG_EPAREN : REG_BADPAT;
    if (perr) { free_tree(root); return perr; }
    struct rprog *prog = malloc(sizeof(struct rprog));
    prog->root = root;
    prog->flags = cflags;
    prog->ngroups = pgroups;
    re->re_nsub = pgroups;
    re->re_prog = prog;
    return 0;
}

void regfree(regex_t *re)
{
    struct rprog *p = re->re_prog;
    if (!p) return;
    free_tree(p->root);
    free(p);
    re->re_prog = 0;
}

/* ---------------- matching ---------------- */

struct frame {
    struct rnode *n;
    int idx;                   /* SEQ: next child; REP: iterations done */
    char *mark;                /* REP: where this iteration started */
    int kind;                  /* 0 seq/rep step, 1 group end */
    struct frame *next;
};

static char *M_bol, *M_end;
static int M_flags, M_eflags;
static char *gs[10], *ge[10];

static int lower(int c) { return (M_flags & REG_ICASE) ? tolower(c) : c; }
static int wordc(int c) { return c == '_' || isalnum(c); }

static int set_has(struct rnode *n, int c)
{
    int in = 0;
    for (int i = 0; i < n->nranges && !in; i++) {
        long lo = n->ranges[2 * i], hi = n->ranges[2 * i + 1];
        if (c >= lo && c <= hi) in = 1;
        else if (M_flags & REG_ICASE) {
            int u = toupper(c), l = tolower(c);
            if ((u >= lo && u <= hi) || (l >= lo && l <= hi)) in = 1;
        }
    }
    for (int k = 0; k < 12 && !in; k++) if (n->classes[k] && in_class(k, c)) in = 1;
    if (n->neg && c == '\n' && (M_flags & REG_NEWLINE)) return 0;
    return n->neg ? !in : in;
}

static int match(struct rnode *n, char *s, struct frame *k);

static int cont(struct frame *k, char *s)
{
    if (!k) { M_end = s; return 1; }
    if (k->kind == 1) {                          /* close a group */
        int g = k->n->group;
        char *old = ge[g];
        ge[g] = s;
        if (cont(k->next, s)) return 1;
        ge[g] = old;
        return 0;
    }
    struct rnode *n = k->n;
    if (n->type == R_SEQ) {
        if (k->idx >= n->nkids) return cont(k->next, s);
        struct frame f;
        f.n = n;
        f.idx = k->idx + 1;
        f.kind = 0;
        f.next = k->next;
        return match(n->kids[k->idx], s, &f);
    }
    /* R_REP: one more iteration finished at s */
    int done = k->idx;
    if (s == k->mark && done > n->min) return 0;  /* empty iteration: stop looping */
    if (n->max < 0 || done < n->max) {
        struct frame f;
        f.n = n;
        f.idx = done + 1;
        f.mark = s;
        f.kind = 0;
        f.next = k->next;
        if (match(n->kids[0], s, &f)) return 1;
    }
    if (done >= n->min) return cont(k->next, s);
    return 0;
}

static int match(struct rnode *n, char *s, struct frame *k)
{
    int c = *s;
    switch (n->type) {
    case R_CHAR:
        if (c && lower(c) == lower(n->c)) return cont(k, s + 1);
        return 0;
    case R_ANY:
        if (c && !(c == '\n' && (M_flags & REG_NEWLINE))) return cont(k, s + 1);
        return 0;
    case R_SET:
        if (c && set_has(n, c)) return cont(k, s + 1);
        return 0;
    case R_BOL:
        if ((s == M_bol && !(M_eflags & REG_NOTBOL)) || ((M_flags & REG_NEWLINE) && s > M_bol && s[-1] == '\n'))
            return cont(k, s);
        return 0;
    case R_EOL:
        if ((!c && !(M_eflags & REG_NOTEOL)) || ((M_flags & REG_NEWLINE) && c == '\n')) return cont(k, s);
        return 0;
    case R_EMPTY:
        return cont(k, s);
    case R_BOW:                                  /* \<: a word starts at s */
        if (wordc(c) && (s == M_bol || !wordc(s[-1]))) return cont(k, s);
        return 0;
    case R_EOW:                                  /* \>: a word ends at s */
        if (s > M_bol && wordc(s[-1]) && !wordc(c)) return cont(k, s);
        return 0;
    case R_SEQ: {
        if (!n->nkids) return cont(k, s);
        struct frame f;
        f.n = n;
        f.idx = 1;
        f.kind = 0;
        f.next = k;
        return match(n->kids[0], s, &f);
    }
    case R_ALT:
        for (int i = 0; i < n->nkids; i++) if (match(n->kids[i], s, k)) return 1;
        return 0;
    case R_GROUP: {
        int g = n->group;
        char *os = gs[g], *oe = ge[g];
        struct frame f;
        gs[g] = s;
        f.n = n;
        f.kind = 1;
        f.next = k;
        if (match(n->kids[0], s, &f)) return 1;
        gs[g] = os;
        ge[g] = oe;
        return 0;
    }
    case R_REP: {
        struct frame f;
        f.n = n;
        f.idx = 1;
        f.mark = s;
        f.kind = 0;
        f.next = k;
        if ((n->max < 0 || n->max >= 1) && match(n->kids[0], s, &f)) return 1;
        if (n->min == 0) return cont(k, s);
        return 0;
    }
    case R_BREF: {
        int g = n->group;
        if (!gs[g] || !ge[g]) return 0;
        long len = ge[g] - gs[g];
        for (long i = 0; i < len; i++) if (!s[i] || lower(s[i]) != lower(gs[g][i])) return 0;
        return cont(k, s + len);
    }
    }
    return 0;
}

int regexec(regex_t *re, char *str, size_t nmatch, regmatch_t *pm, int eflags)
{
    struct rprog *p = re->re_prog;
    if (!p) return REG_BADPAT;
    M_bol = str;
    M_flags = p->flags;
    M_eflags = eflags;
    if (p->flags & REG_NOSUB) nmatch = 0;
    for (char *s = str;; s++) {
        for (int g = 0; g < 10; g++) { gs[g] = 0; ge[g] = 0; }
        if (match(p->root, s, 0)) {
            for (size_t i = 0; i < nmatch; i++) {
                if (i == 0) { pm[0].rm_so = s - str; pm[0].rm_eo = M_end - str; }
                else if (i < 10 && gs[i] && ge[i]) { pm[i].rm_so = gs[i] - str; pm[i].rm_eo = ge[i] - str; }
                else { pm[i].rm_so = -1; pm[i].rm_eo = -1; }
            }
            return 0;
        }
        if (!*s) break;
    }
    return REG_NOMATCH;
}

static char *errs[] = {
    "success", "no match", "invalid regular expression", "invalid collating element",
    "invalid character class", "trailing backslash", "invalid back reference",
    "unmatched [", "unmatched (", "unmatched {", "invalid interval", "invalid range",
    "out of memory", "invalid repetition"
};

size_t regerror(int err, regex_t *re, char *buf, size_t n)
{
    char *m = err >= 0 && err < 14 ? errs[err] : "regex error";
    size_t len = strlen(m) + 1;
    if (n) { strncpy(buf, m, n - 1); buf[n - 1] = 0; }
    return len;
}
