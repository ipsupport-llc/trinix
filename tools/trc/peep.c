/* peep.c - a peephole pass over a function body, before it is written.
 *
 * trc computes every expression into the accumulator and then moves it
 * where it goes, so the body is full of (trivm's mnemonics)
 *
 *     MUL  r1, r9, r10          ->      MUL  r12, r9, r10
 *     MOV  r12, r1
 *
 * When the value left in the accumulator is never read afterwards, the
 * instruction can write its destination itself and the move goes.
 * "Never read" is checked along every path from the move: through
 * labels, into both sides of a branch, along jumps, until the
 * accumulator is written again. The end of the body reads it (it holds
 * the return value), and anything the target's table does not know
 * counts as a read, so the pass only ever leaves a sequence alone when
 * in doubt.
 *
 * This file is the engine; what each mnemonic does is the target's
 * table (peep.h; trivm_peep.c).
 */
#include "trc.h"
#include "peep.h"

static struct pline *L;
static int nl, *vis, gen;

static void parse(struct pline *p);
void peep_parse(struct pline *p) { parse(p); }

static void parse(struct pline *p)
{
    char *s = p->s;
    p->narg = 0;
    p->op[0] = 0;
    p->target = -1;
    if (p->len > 0 && s[0] != ' ' && s[p->len - 1] == ':') { p->label = 1; return; }
    int i = 0;
    while (i < p->len && s[i] == ' ') i++;
    int k = 0;
    while (i < p->len && s[i] != ' ' && k < 11) p->op[k++] = s[i++];
    p->op[k] = 0;
    if (i < p->len && s[i] != ' ') { p->op[0] = '?'; p->op[1] = 0; return; }   /* too long: unknown */
    while (i < p->len && s[i] == ' ') i++;
    int n = p->len - i;
    if (n >= (int)sizeof p->buf) { p->op[0] = '?'; p->op[1] = 0; return; }
    memcpy(p->buf, s + i, n);
    p->buf[n] = 0;
    char *q = p->buf;
    while (*q && p->narg < 4) {
        p->arg[p->narg++] = q;
        char *c = strchr(q, ',');
        if (!c) break;
        *c = 0;
        q = c + 1;
        while (*q == ' ') q++;
    }
    if (p->narg > 0) {                      /* trim the last operand */
        char *e = p->arg[p->narg - 1] + strlen(p->arg[p->narg - 1]);
        while (e > p->arg[p->narg - 1] && e[-1] == ' ') *--e = 0;
    }
}

static int find_label(char *name)
{
    int n = (int)strlen(name);
    for (int i = 0; i < nl; i++)
        if (L[i].label && L[i].len == n + 1 && !strncmp(L[i].s, name, n)) return i;
    return -1;
}

/* can the accumulator be read on some path that starts at line i? */
static int acc_live(int i, int depth)
{
    if (depth > 40) return 1;
    for (; i < nl; i++) {
        struct pline *p = &L[i];
        if (p->dead) continue;
        if (p->label) {
            if (vis[i] == gen) return 0;    /* this path was looked at already */
            vis[i] = gen;
            continue;
        }
        int k = pk_kind(p);
        if (k == PK_JUMP) {
            if (p->target < 0) return 1;
            i = p->target - 1;
            continue;
        }
        if (k == PK_BRANCH) {                /* a branch may test the accumulator itself */
            if (pk_acc_use(p) == 1 || p->target < 0 || acc_live(p->target, depth + 1)) return 1;
            continue;
        }
        int u = pk_acc_use(p);
        if (u == 1) return 1;
        if (u == 2) return 0;
    }
    return 1;                                /* the end of the body: the return value */
}

/* can register r be read on some path that starts at line i? */
static int reg_live(int i, char *r, int depth)
{
    if (depth > 40) return 1;
    for (; i < nl; i++) {
        struct pline *p = &L[i];
        if (p->dead) continue;
        if (p->label) {
            if (vis[i] == gen) return 0;
            vis[i] = gen;
            continue;
        }
        int k = pk_kind(p);
        if (k == PK_JUMP) {
            if (p->target < 0) return 1;
            i = p->target - 1;
            continue;
        }
        int u = pk_reg_use(p, r);
        if (u != 0) return u != 2;
        if (k == PK_BRANCH && (p->target < 0 || reg_live(p->target, r, depth + 1))) return 1;
    }
    return pk_live_at_end(r);
}

/* operand o names register r: 1 exactly, 2 as an address base "N(r)" */
static int names_reg(char *o, char *r)
{
    int n = (int)strlen(o), m = (int)strlen(r);
    if (!strcmp(o, r)) return 1;
    return n > m + 2 && o[n - 1] == ')' && o[n - m - 2] == '(' && !strncmp(o + n - m - 1, r, m) ? 2 : 0;
}

/* MOV R, X (R a scratch register) and, a few lines on, the first line
 * that reads R: it reads X instead, when nothing in between touches R
 * or writes X; the move goes when R is not read after that line */
static int propagate(void)
{
    int changed = 0;
    for (int i = 0; i + 1 < nl; i++) {
        struct pline *a = &L[i];
        if (a->dead || a->label || !pk_is_move(a) || a->narg != 2) continue;
        char *r = a->arg[0], *x = a->arg[1];
        if (!pk_scratch(r) || !pk_plain_reg(x) && !pk_scratch(x) || !strcmp(r, x)) continue;
        if (pk_reg_use(a, r) < 0) return 0;      /* the target does not tell */
        int j = i + 1, steps = 0, ok = 0;
        for (; j < nl && steps < 12; j++) {
            struct pline *b = &L[j];
            if (b->dead) continue;
            if (b->label || pk_kind(b) == PK_JUMP) break;
            steps++;
            int u = pk_reg_use(b, r);
            if (u == 1) { ok = 1; break; }
            if (u != 0 || pk_kind(b) != PK_OTHER) break;
            int ux = pk_reg_use(b, x);            /* X may change on the way: an instruction the table
                                                   * does not know as only reading it */
            if (ux == 2 || ux == 1 && !pk_reads_only(b) && !(pk_writes_first(b) && b->narg && strcmp(b->arg[0], x)))
                break;
        }
        if (!ok) continue;
        struct pline *b = &L[j];
        int wf = pk_kind(b) == PK_OTHER && pk_writes_first(b);
        if (!wf && !pk_reads_only(b)) continue;   /* it might write R: leave it */
        char line[200];
        int k = snprintf(line, sizeof line, "        %s", b->op);
        for (int q = 0; q < b->narg && k < (int)sizeof line; q++) {
            char *o = b->arg[q];
            int how = q == 0 && wf && !strcmp(o, r) ? 0 : names_reg(o, r);
            int n = (int)strlen(o);
            if (how == 1) k += snprintf(line + k, sizeof line - k, "%s %s", q ? "," : "", x);
            else if (how == 2) k += snprintf(line + k, sizeof line - k, "%s %.*s(%s)", q ? "," : "", n - (int)strlen(r) - 2, o, x);
            else k += snprintf(line + k, sizeof line - k, "%s %s", q ? "," : "", o);
        }
        if (k >= (int)sizeof line - 1) continue;
        int dest_r = wf && b->narg && !strcmp(b->arg[0], r);
        gen++;
        int live = !dest_r && reg_live(j + 1, r, 0);
        if (!live && pk_kind(b) == PK_BRANCH) { gen++; live = b->target < 0 || reg_live(b->target, r, 0); }
        if (live) continue;
        a->dead = 1;
        char *old = b->repl;
        b->repl = strdup(line);
        b->s = b->repl;
        b->len = k;
        parse(b);
        if (pk_kind(b) != PK_OTHER && b->narg > 0) b->target = find_label(b->arg[b->narg - 1]);
        free(old);
        changed = 1;
    }
    return changed;
}

/* "N(r)": the displacement and the base register (into base); 0 if not */
static int based(char *o, long *disp, char *base, int size)
{
    int n = (int)strlen(o);
    char *p = strchr(o, '('), *e;
    if (!p || n < 4 || o[n - 1] != ')' || p == o) return 0;
    *disp = strtol(o, &e, 10);
    if (e != p || (int)(o + n - 1 - (p + 1)) >= size) return 0;
    memcpy(base, p + 1, o + n - 1 - (p + 1));
    base[o + n - 1 - (p + 1)] = 0;
    return 1;
}

static int next_live(int i)
{
    for (i++; i < nl; i++) if (!L[i].dead) return L[i].label ? -1 : i;
    return -1;
}

/* the one memory operand of a load or store: its index, -1 if none */
static int mem_operand(struct pline *p)
{
    if (pk_kind(p) != PK_OTHER || !(pk_writes_first(p) || pk_reads_only(p))) return -1;
    int at = -1;
    for (int k = 0; k < p->narg; k++)
        if (strchr(p->arg[k], '(')) { if (at >= 0) return -1; at = k; }
    return at;
}

static void set_line(struct pline *p, char *line, int k)
{
    char *old = p->repl;
    p->repl = strdup(line);
    p->s = p->repl;
    p->len = k;
    parse(p);
    free(old);
}

/* rewrite operand q of p as "disp(base)" */
static int rebase(struct pline *p, int q, long disp, char *base)
{
    char line[200];
    int k = snprintf(line, sizeof line, "        %s", p->op);
    for (int j = 0; j < p->narg && k < (int)sizeof line; j++) {
        if (j == q) k += snprintf(line + k, sizeof line - k, "%s %ld(%s)", j ? "," : "", disp, base);
        else k += snprintf(line + k, sizeof line - k, "%s %s", j ? "," : "", p->arg[j]);
    }
    if (k >= (int)sizeof line - 1) return 0;
    set_line(p, line, k);
    return 1;
}

static int fits12(long v) { return v >= -2048 && v <= 2047; }

/* the register is named by an operand of p other than q */
static int named_elsewhere(struct pline *p, int q, char *r)
{
    for (int k = 0; k < p->narg; k++) {
        if (k == q) continue;
        if (names_reg(p->arg[k], r)) return 1;
    }
    return 0;
}

/* an address computed by an add folds into the displacement:
 *
 *     ADDI t, b, k ; LD x, d(t)              ->  LD x, d+k(b)
 *     ADDI t, i, k ; ADD a, p, t ; LD x, d(a) ->  ADD a, p, i ; LD x, d+k(a)
 *
 * when the register the add wrote is read nowhere after (p[i + 1]) */
static int fold_addr(void)
{
    int changed = 0;
    for (int i = 0; i < nl; i++) {
        struct pline *a = &L[i];
        if (a->dead || a->label || pk_add_kind(a) != 1) continue;
        char *t = a->arg[0], *b = a->arg[1], *e;
        long k = strtol(a->arg[2], &e, 10);
        if (*e || !pk_plain_reg(t) && !pk_scratch(t) || pk_reg_use(a, t) < 0) continue;
        int j = next_live(i);
        if (j < 0) continue;
        struct pline *m = &L[j];
        int q = mem_operand(m);
        long d;
        char base[16];
        if (q >= 0 && based(m->arg[q], &d, base, sizeof base) && !strcmp(base, t) && fits12(d + k) &&
            !named_elsewhere(m, q, t) && strcmp(t, b)) {
            int redefined = pk_writes_first(m) && q != 0 && !strcmp(m->arg[0], t);
            gen++;
            if (!redefined && reg_live(j + 1, t, 0)) continue;
            if (!rebase(m, q, d + k, b)) continue;
            a->dead = 1;
            changed = 1;
            continue;
        }
        if (pk_add_kind(m) != 2) continue;          /* ADD a, p, t (or a, t, p) */
        int side = !strcmp(m->arg[2], t) ? 2 : !strcmp(m->arg[1], t) ? 1 : 0;
        if (!side || !strcmp(m->arg[1], m->arg[2])) continue;
        int c = next_live(j);
        if (c < 0) continue;
        struct pline *x = &L[c];
        char *ar = m->arg[0];
        int qx = mem_operand(x);
        if (qx < 0 || !based(x->arg[qx], &d, base, sizeof base) || strcmp(base, ar) || !fits12(d + k)) continue;
        int ar_redef = pk_writes_first(x) && qx != 0 && !strcmp(x->arg[0], ar);
        int other = 0;                               /* ar read by x other than as the base */
        for (int q2 = 0; q2 < x->narg; q2++) if (q2 != qx && names_reg(x->arg[q2], ar) && !(q2 == 0 && ar_redef)) other = 1;
        if (other) continue;
        if (strcmp(t, ar)) {                         /* t: not read by x, dead after it */
            int u = pk_reg_use(x, t);
            if (u == 1) continue;
            if (u == 0) { gen++; if (reg_live(c + 1, t, 0)) continue; }
        }
        if (!ar_redef) { gen++; if (reg_live(c + 1, ar, 0)) continue; }
        char line[200];
        int n = snprintf(line, sizeof line, "        %s %s, %s, %s", m->op, ar, side == 1 ? b : m->arg[1], side == 2 ? b : m->arg[2]);
        if (n >= (int)sizeof line - 1) continue;
        if (!rebase(x, qx, d + k, ar)) continue;
        set_line(m, line, n);
        a->dead = 1;
        changed = 1;
    }
    return changed;
}

/* the pass: returns the new body (or body itself when nothing changed) */
char *peephole(char *body, long *n)
{
    static int off = -1;
    if (off < 0) off = getenv("TRC_NOPEEP") != 0;   /* to tell a peephole bug from a code generator's */
    if (off) return body;
    nl = 0;
    for (long i = 0; i < *n; i++) if (body[i] == '\n') nl++;
    if (nl < 2) return body;
    L = calloc(nl, sizeof(struct pline));
    vis = calloc(nl, sizeof(int));
    if (!L || !vis) fatal("out of memory", 0);
    long pos = 0;
    for (int i = 0; i < nl; i++) {
        L[i].s = body + pos;
        while (body[pos] != '\n') pos++;
        L[i].len = (int)(body + pos - L[i].s);
        pos++;
        parse(&L[i]);
    }
    for (int i = 0; i < nl; i++)
        if (pk_kind(&L[i]) != PK_OTHER && L[i].narg > 0)
            L[i].target = find_label(L[i].arg[L[i].narg - 1]);
    int changed = 0, again = 1;
    for (int round = 0; again && round < 8; round++) {
    again = 0;
    if (propagate()) changed = again = 1;
    if (pk_reg_use(&L[0], "a0") >= 0 && fold_addr()) changed = again = 1;
    /* MOV acc, X then an instruction that reads acc only as a source:
     * it reads X itself, and the move goes when acc is not read after */
    for (int i = 0; i + 1 < nl; i++) {
        struct pline *a = &L[i], *b = &L[i + 1];
        if (a->dead || b->dead || a->label || b->label) continue;
        if (!pk_is_move(a) || a->narg != 2 || !pk_is_acc(a->arg[0]) || !pk_plain_reg(a->arg[1])) continue;
        if (pk_kind(b) != PK_OTHER || !pk_writes_first(b) || b->narg < 2 || pk_is_move(b) && pk_is_acc(b->arg[0])) continue;
        char *acc = a->arg[0], *x = a->arg[1];
        int alen = (int)strlen(acc), uses = 0, bad = 0;
        for (int j = 0; j < b->narg; j++) {
            char *o = b->arg[j];
            int n = (int)strlen(o);
            int whole = !strcmp(o, acc);
            int based = n > alen + 2 && o[n - 1] == ')' && o[n - alen - 2] == '(' && !strncmp(o + n - alen - 1, acc, alen);
            if (j == 0) { if (based) bad = 1; continue; }
            if (whole || based) uses++;
        }
        if (bad || !uses) continue;
        int dest_acc = !strcmp(b->arg[0], acc);
        gen++;
        if (!dest_acc && acc_live(i + 2, 0)) continue;
        char line[200];
        int k = snprintf(line, sizeof line, "        %s %s", b->op, b->arg[0]);
        for (int j = 1; j < b->narg && k < (int)sizeof line; j++) {
            char *o = b->arg[j];
            int n = (int)strlen(o);
            if (!strcmp(o, acc)) k += snprintf(line + k, sizeof line - k, ", %s", x);
            else if (n > alen + 2 && o[n - 1] == ')' && o[n - alen - 2] == '(' && !strncmp(o + n - alen - 1, acc, alen))
                k += snprintf(line + k, sizeof line - k, ", %.*s(%s)", n - alen - 2, o, x);
            else k += snprintf(line + k, sizeof line - k, ", %s", o);
        }
        if (k >= (int)sizeof line - 1) continue;
        a->dead = 1;
        free(b->repl);
        b->repl = strdup(line);
        b->s = b->repl;
        b->len = k;
        parse(b);
        changed = again = 1;
    }
    for (int i = 0; i + 1 < nl; i++) {
        struct pline *a = &L[i], *m = &L[i + 1];
        if (a->dead || m->dead || a->label || m->label) continue;
        if (!pk_is_move(m) || m->narg != 2 || !pk_is_acc(m->arg[1]) || !pk_plain_reg(m->arg[0]) ||
            pk_is_acc(m->arg[0])) continue;
        if (!pk_writes_first(a) || a->narg < 1 || !pk_is_acc(a->arg[0])) continue;
        gen++;
        if (acc_live(i + 2, 0)) continue;
        char line[200];
        int k = snprintf(line, sizeof line, "        %s %s", a->op, m->arg[0]);
        for (int j = 1; j < a->narg; j++) k += snprintf(line + k, sizeof line - k, ", %s", a->arg[j]);
        if (k >= (int)sizeof line - 1) continue;
        m->dead = 1;
        if (pk_is_move(a) && a->narg == 2 && !strcmp(a->arg[1], m->arg[0])) a->dead = 1;   /* MOV rX, rX */
        else {
            char *old = a->repl;
            a->repl = strdup(line);
            a->s = a->repl;
            a->len = k;
            parse(a);
            free(old);
        }
        changed = again = 1;
    }
    }
    if (!changed) { free(L); free(vis); return body; }
    char *out = malloc(*n + 1), *o = out;
    if (!out) fatal("out of memory", 0);
    for (int i = 0; i < nl; i++) {
        if (L[i].dead) continue;
        memcpy(o, L[i].s, L[i].len);
        o += L[i].len;
        *o++ = '\n';
    }
    *o = 0;
    *n = o - out;
    for (int i = 0; i < nl; i++) free(L[i].repl);
    free(L);
    free(vis);
    free(body);
    return out;
}
