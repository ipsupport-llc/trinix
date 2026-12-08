/* rv64/alloc.c - registers by liveness over a finished riscv64 function.
 *
 * The code generator gives a variable a callee-saved home (regs.c) or a
 * frame slot, and keeps temporaries in slots across calls. Once the
 * body is written (and the peephole has run) this pass sees the whole
 * function, as QBE's register allocator sees its IL, and reassigns:
 *
 *   candidates  every s1..s11 the body names, and every scalar frame
 *               slot (a local, a parameter's argument slot, a spill or
 *               temporary slot) that is only loaded and stored at its
 *               own offset off s0, with one width, and whose address is
 *               never taken (no ADDI x, s0, N into it);
 *   liveness    per line, backwards over the control flow (labels,
 *               jumps, branches), to a fixed point;
 *   conflicts   two candidates live at the same line, or one written
 *               while the other is live after it;
 *   registers   a candidate that is not live across a call takes a
 *               caller-saved register the body never names (a2..a7,
 *               t0..t6), the others s1..s11; the heaviest uses (weighted
 *               by loop depth) choose first; a slot with nothing left,
 *               or not worth a new callee-saved register, stays in
 *               memory.
 *
 * A promoted slot's store becomes a move into its register, narrowed
 * the way its loads widen (SW then LW is ADDIW), and each load a move
 * out of it. The pass is conservative in what it does not understand:
 * an unknown mnemonic in the body, s0 used other than as a base or in
 * ADDI, or an unresolved jump leaves the function as it was; a line the
 * table does not know counts as reading every candidate it names.
 *
 * TRC_NOALLOC turns the pass off.
 */
#include "../trc.h"
#include "../peep.h"
#include "rv64.h"

#define MAXC 256                     /* candidates */

static struct pline *L;
static int nl;
/* sets of candidates, a byte each (trc's own source has no bit
 * operations: they are tritwise on trivm): per line use, def, in, out;
 * per candidate its conflicts; row i of a table is at i * nc */
static char *use, *def, *in, *outs, *conf;
static int **succ, *nsucc;

/* ---- registers by name ---- */

static char *rnames[] = { "zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0", "a1", "a2", "a3", "a4",
                          "a5", "a6", "a7", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "t3",
                          "t4", "t5", "t6" };

static int regno(char *s, int n)
{
    for (int r = 0; r < 32; r++)
        if ((int)strlen(rnames[r]) == n && !strncmp(rnames[r], s, n)) return r;
    return -1;
}

/* the register an operand names: "a0" or "8(a0)"; *based: the second */
static int opreg(char *o, int *based, long *disp)
{
    int n = (int)strlen(o);
    *based = 0;
    if (n > 2 && o[n - 1] == ')') {
        char *p = strchr(o, '(');
        if (!p) return -1;
        *based = 1;
        if (disp) {
            char *e;
            *disp = strtol(o, &e, 10);
            if (e != p) return -2;                 /* "sym(a0)" or such */
        }
        return regno(p + 1, (int)(o + n - 1 - (p + 1)));
    }
    return regno(o, n);
}

static int is_s(int r) { return r == 9 || (r >= 18 && r <= 27); }

static int mnem(struct pline *p, char *m) { return !strcmp(p->op, m); }

static int is_call(struct pline *p)
{
    return mnem(p, "CALL") || mnem(p, "JALR") || mnem(p, "TAIL") || mnem(p, "ECALL");
}

/* ---- sets ---- */

#define ROW(t, i) ((t) + (long)(i) * nc)
static void sput(char *s, int i) { s[i] = 1; }
static int sget(char *s, int i) { return s[i]; }

/* ---- candidates ---- */

enum { C_REG, C_SLOT };
static struct cand {
    int kind;
    int reg;                         /* C_REG: its register now */
    long off;                        /* C_SLOT: its offset off s0 */
    char ld[8], st[8];               /* C_SLOT: the load and store mnemonics */
    int bad;                         /* C_SLOT: not promotable */
    int cross;                       /* live across a call */
    long weight;
    int to;                          /* the register it gets, -1 none */
} C[MAXC];
static int nc;

static int width(char *m)
{
    if (!strcmp(m, "LD") || !strcmp(m, "SD")) return 8;
    if (!strcmp(m, "LW") || !strcmp(m, "LWU") || !strcmp(m, "SW")) return 4;
    if (!strcmp(m, "LH") || !strcmp(m, "LHU") || !strcmp(m, "SH")) return 2;
    if (!strcmp(m, "LB") || !strcmp(m, "LBU") || !strcmp(m, "SB")) return 1;
    return 0;
}

static int is_load(struct pline *p) { return p->op[0] == 'L' && width(p->op) && p->narg == 2; }
static int is_store(struct pline *p) { return p->op[0] == 'S' && width(p->op) && p->narg == 2 && strcmp(p->op, "SLL"); }

static int slot_of(struct rv_obj *objs, int nobj, long off)
{
    for (int k = 0; k < nobj; k++)
        if (off >= objs[k].off && off < objs[k].off + (objs[k].size + 7) / 8 * 8) return k;
    return -1;
}

/* the line is a load or store of a candidate slot: its index, else -1 */
static int slot_access(struct pline *p)
{
    if (!(is_load(p) || is_store(p))) return -1;
    int b;
    long d;
    if (opreg(p->arg[1], &b, &d) != 8 || !b) return -1;
    for (int c = 0; c < nc; c++) if (C[c].kind == C_SLOT && !C[c].bad && C[c].off == d) return c;
    return -1;
}

static int find_label(char *name)
{
    int n = (int)strlen(name);
    for (int i = 0; i < nl; i++)
        if (L[i].label && L[i].len == n + 1 && !strncmp(L[i].s, name, n)) return i;
    return -1;
}

/* ---- the pass ---- */

static void addsucc(int i, int j)
{
    if (j < 0 || j >= nl) return;
    succ[i][nsucc[i]++] = j;
}

static void cleanup(void)
{
    for (int i = 0; i < nl; i++) { free(L[i].repl); free(succ[i]); }
    free(L); free(use); free(def); free(in); free(outs); free(conf); free(succ); free(nsucc);
    L = 0;
}

/* operand o with registers renamed */
static void rename_op(char *buf, int size, char *o, int *map)
{
    int b;
    int r = opreg(o, &b, 0);
    if (r < 0 || map[r] < 0) { snprintf(buf, size, "%s", o); return; }
    if (!b) { snprintf(buf, size, "%s", rnames[map[r]]); return; }
    char *p = strchr(o, '(');
    snprintf(buf, size, "%.*s(%s)", (int)(p - o), o, rnames[map[r]]);
}

/* the callee-saved registers a body names */
static void scan_saved(char *body, long n, int *saved, int *nsaved)
{
    int named[32] = { 0 };
    struct pline p;
    for (long pos = 0; pos < n;) {
        memset(&p, 0, sizeof p);
        p.s = body + pos;
        while (pos < n && body[pos] != '\n') pos++;
        p.len = (int)(body + pos - p.s);
        pos++;
        peep_parse(&p);
        for (int k = 0; k < p.narg; k++) {
            int b, r = opreg(p.arg[k], &b, 0);
            if (r >= 0) named[r] = 1;
        }
    }
    *nsaved = 0;
    for (int r = 0; r < 32; r++) if (is_s(r) && named[r]) saved[(*nsaved)++] = r;
}

static char *alloc(char *body, long *n, struct rv_obj *objs, int nobj);

char *rv_alloc(char *body, long *n, struct rv_obj *objs, int nobj, int *saved, int *nsaved)
{
    body = alloc(body, n, objs, nobj);
    scan_saved(body, *n, saved, nsaved);
    return body;
}

static char *alloc(char *body, long *n, struct rv_obj *objs, int nobj)
{
    static int off = -1;
    if (off < 0) off = getenv("TRC_NOALLOC") != 0;
    nl = 0;
    for (long i = 0; i < *n; i++) if (body[i] == '\n') nl++;
    if (off || regs_off() || nl == 0) return body;
    L = calloc(nl, sizeof *L);
    use = def = in = outs = conf = 0;
    succ = calloc(nl, sizeof(int *)); nsucc = calloc(nl, sizeof(int));
    if (!L || !succ || !nsucc) fatal("out of memory", 0);
    long pos = 0;
    for (int i = 0; i < nl; i++) {
        L[i].s = body + pos;
        while (body[pos] != '\n') pos++;
        L[i].len = (int)(body + pos - L[i].s);
        pos++;
        peep_parse(&L[i]);
        succ[i] = malloc(2 * sizeof(int));
    }

    /* what the body names; anything not understood ends the pass */
    int named[32] = { 0 }, slots_ok = 1;
    nc = 0;
    for (int i = 0; i < nl; i++) {
        struct pline *p = &L[i];
        if (p->label) continue;
        if (p->op[0] == '?' || p->op[0] == '.' || !p->op[0]) { cleanup(); return body; }
        for (int k = 0; k < p->narg; k++) {
            int b;
            long d;
            int r = opreg(p->arg[k], &b, &d);
            if (r == -2) { cleanup(); return body; }
            if (r < 0) continue;
            named[r] = 1;
            if (r == 8 && !b && !(mnem(p, "ADDI") && k == 1)) slots_ok = 0;   /* s0 as a value */
        }
    }
    for (int r = 0; r < 32; r++)
        if (is_s(r) && named[r]) {
            C[nc].kind = C_REG;
            C[nc].reg = r;
            C[nc].to = -1;
            C[nc].cross = 0;
            C[nc++].weight = 0;
        }
    if (slots_ok)
        for (int k = 0; k < nobj && nc < MAXC; k++) {
            if (objs[k].size > 8) continue;
            memset(&C[nc], 0, sizeof C[nc]);
            C[nc].kind = C_SLOT;
            C[nc].off = objs[k].off;
            C[nc].to = -1;
            nc++;
        }
    /* which slots are only loaded and stored whole at their own offset */
    for (int i = 0; slots_ok && i < nl; i++) {
        struct pline *p = &L[i];
        if (p->label) continue;
        for (int k = 0; k < p->narg; k++) {
            int b;
            long d;
            if (opreg(p->arg[k], &b, &d) != 8) continue;
            if (!b) {                               /* ADDI x, s0, N: the object at N escapes */
                if (p->narg != 3) continue;
                long v = strtol(p->arg[2], 0, 10);
                int o = slot_of(objs, nobj, v);
                if (o >= 0) for (int c = 0; c < nc; c++) if (C[c].kind == C_SLOT && C[c].off == objs[o].off) C[c].bad = 1;
                continue;
            }
            int o = slot_of(objs, nobj, d);
            if (o < 0) continue;
            for (int c = 0; c < nc; c++) {
                if (C[c].kind != C_SLOT || C[c].off != objs[o].off) continue;
                int r0 = k == 1 ? opreg(p->arg[0], &b, 0) : -1;
                if (d != C[c].off || k != 1 || !(is_load(p) || is_store(p)) || r0 < 0 || b) { C[c].bad = 1; continue; }
                char *m = is_load(p) ? C[c].ld : C[c].st;
                if (m[0] && strcmp(m, p->op)) C[c].bad = 1;
                else strcpy(m, p->op);
            }
        }
    }
    for (int c = 0; c < nc; c++) {
        if (C[c].kind != C_SLOT || C[c].bad) continue;
        if (C[c].ld[0] && C[c].st[0] && width(C[c].ld) != width(C[c].st)) C[c].bad = 1;
        if (!C[c].ld[0] && !C[c].st[0]) C[c].bad = 1;          /* never used */
    }
    { int k = 0; for (int c = 0; c < nc; c++) if (!(C[c].kind == C_SLOT && C[c].bad)) C[k++] = C[c]; nc = k; }
    if (nc == 0) { cleanup(); return body; }
    use = calloc((long)nl * nc, 1); def = calloc((long)nl * nc, 1);
    in = calloc((long)nl * nc, 1); outs = calloc((long)nl * nc, 1);
    conf = calloc((long)nc * nc, 1);
    if (!use || !def || !in || !outs || !conf) fatal("out of memory", 0);

    /* control flow; loop depth for the weights */
    int *depth = calloc(nl, sizeof(int));
    if (!depth) fatal("out of memory", 0);
    for (int i = 0; i < nl; i++) {
        struct pline *p = &L[i];
        if (p->label) { addsucc(i, i + 1); continue; }
        int k = rv_pk_kind(p);
        if (mnem(p, "RET") || mnem(p, "JR") || mnem(p, "TAIL")) continue;
        if (k == PK_JUMP || k == PK_BRANCH) {
            int t = find_label(p->arg[p->narg - 1]);
            if (t < 0) { free(depth); cleanup(); return body; }
            addsucc(i, t);
            if (k == PK_BRANCH) addsucc(i, i + 1);
            if (t <= i) for (int j = t; j <= i; j++) depth[j]++;
            continue;
        }
        addsucc(i, i + 1);
    }

    /* uses and definitions */
    for (int i = 0; i < nl; i++) {
        struct pline *p = &L[i];
        if (p->label) continue;
        long w = 1;
        for (int d = 0; d < depth[i] && d < 6; d++) w *= 8;
        int sa = slot_access(p);
        for (int c = 0; c < nc; c++) {
            if (C[c].kind == C_SLOT) {
                if (c != sa) continue;
                if (is_load(p)) sput(ROW(use, i), c); else sput(ROW(def, i), c);
                C[c].weight += w;
                continue;
            }
            int mentioned = 0;
            for (int k = 0; k < p->narg; k++) {
                int b;
                if (opreg(p->arg[k], &b, 0) == C[c].reg) mentioned = 1;
            }
            if (!mentioned) continue;
            C[c].weight += w;
            if (sa >= 0) {                              /* the data register of a slot access */
                if (is_load(p)) sput(ROW(def, i), c); else sput(ROW(use, i), c);
                continue;
            }
            int u = rv_pk_reg_use(p, rnames[C[c].reg]);
            if (u == 2) sput(ROW(def, i), c); else sput(ROW(use, i), c);
        }
    }
    free(depth);

    /* liveness to a fixed point */
    for (int changed = 1; changed;) {
        changed = 0;
        for (int i = nl - 1; i >= 0; i--) {
            char *u = ROW(use, i), *d = ROW(def, i), *li = ROW(in, i), *lo = ROW(outs, i);
            for (int c = 0; c < nc; c++) {
                int o = 0;
                for (int k = 0; k < nsucc[i] && !o; k++) o = ROW(in, succ[i][k])[c];
                int v = u[c] || (o && !d[c]);
                if (v != li[c] || o != lo[c]) changed = 1;
                li[c] = (char)v;
                lo[c] = (char)o;
            }
        }
    }

    /* conflicts, and what lives across a call */
    for (int i = 0; i < nl; i++) {
        if (L[i].label) continue;
        for (int c = 0; c < nc; c++) {
            char *li = ROW(in, i), *lo = ROW(outs, i), *cc = ROW(conf, c);
            if (li[c]) for (int d = 0; d < nc; d++) if (li[d]) cc[d] = 1;
            if (ROW(def, i)[c])
                for (int d = 0; d < nc; d++) if (lo[d]) { cc[d] = 1; ROW(conf, d)[c] = 1; }
            if (is_call(&L[i]) && lo[c]) C[c].cross = 1;
        }
    }

    /* registers, the heaviest first: the s-register candidates, then slots */
    int order[MAXC], no = 0;
    for (int pass = 0; pass < 2; pass++) {
        int first = no;
        for (int c = 0; c < nc; c++) if ((C[c].kind == C_REG) == (pass == 0)) order[no++] = c;
        for (int a = first + 1; a < no; a++)
            for (int b = a; b > first && C[order[b]].weight > C[order[b - 1]].weight; b--) {
                int t = order[b]; order[b] = order[b - 1]; order[b - 1] = t;
            }
    }
    static int callers[] = { 17, 16, 15, 14, 13, 12, 31, 30, 29, 28, 7, 6, 5 };   /* a7..a2, t6..t0 */
    static int callees[] = { 9, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27 };          /* s1..s11 */
    /* coalescing: a caller-saved register the body names only in moves
     * to or from one s-register candidate can be that candidate's home
     * (a parameter arriving in a3, a value handed to a call in a2); the
     * moves become MV r, r and go */
    int partner[32];
    for (int r = 0; r < 32; r++) partner[r] = -1;
    for (int k = 0; k < 13; k++) {
        int r = callers[k], cand = -1, ok = named[r];
        if (r == 10 || r == 11) continue;
        for (int i = 0; ok && i < nl; i++) {
            struct pline *p = &L[i];
            if (p->label) continue;
            int names = 0;
            for (int q = 0; q < p->narg; q++) { int b; if (opreg(p->arg[q], &b, 0) == r) names = 1; }
            if (!names) continue;
            int x0, x1, b0, b1, other = -1;
            x0 = p->narg >= 2 ? opreg(p->arg[0], &b0, 0) : -1;
            x1 = p->narg >= 2 ? opreg(p->arg[1], &b1, 0) : -1;
            if (mnem(p, "MV") && p->narg == 2 && !b0 && !b1) other = x0 == r ? x1 : x0;
            else if (rv_pk_writes_first(p) && x0 >= 0 && x0 != r && !b0 && x1 == r && !b1) {
                other = x0;                       /* ADDIW s1, a3, 0: the parameter narrowed in place */
                for (int q = 2; q < p->narg; q++) { int b; if (opreg(p->arg[q], &b, 0) >= 0) other = -1; }
            }
            if (other < 0 || !is_s(other)) { ok = 0; break; }
            int oc = -1;
            for (int c = 0; c < nc; c++) if (C[c].kind == C_REG && C[c].reg == other) oc = c;
            if (oc < 0 || (cand >= 0 && cand != oc)) { ok = 0; break; }
            cand = oc;
        }
        if (ok && cand >= 0) partner[r] = cand;
    }
    int sused[32] = { 0 };
    for (int q = 0; q < no; q++) {
        int c = order[q], taken[32] = { 0 };
        for (int d = 0; d < nc; d++) if (d != c && C[d].to >= 0 && sget(ROW(conf, c), d)) taken[C[d].to] = 1;
        int r = -1;
        if (!C[c].cross)
            for (int k = 0; k < 13 && r < 0; k++) if (partner[callers[k]] == c && !taken[callers[k]]) r = callers[k];
        if (!C[c].cross)
            for (int k = 0; k < 13 && r < 0; k++) if (!named[callers[k]] && !taken[callers[k]]) r = callers[k];
        for (int k = 0; k < 11 && r < 0; k++) if (sused[callees[k]] && !taken[callees[k]]) r = callees[k];
        if (r < 0 && (C[c].kind == C_REG || C[c].weight >= 3))
            for (int k = 0; k < 11 && r < 0; k++) if (!taken[callees[k]]) r = callees[k];
        if (r < 0 && C[c].kind == C_REG) { cleanup(); return body; }   /* cannot happen: 11 for at most 11 */
        C[c].to = r;
        if (r >= 0 && is_s(r)) sused[r] = 1;
    }

    /* rewrite */
    int map[32];
    for (int r = 0; r < 32; r++) map[r] = -1;
    for (int c = 0; c < nc; c++) if (C[c].kind == C_REG) map[C[c].reg] = C[c].to;
    long cap = *n * 2 + 256, len = 0;
    char *out = malloc(cap);
    if (!out) fatal("out of memory", 0);
#define PUT(...) do { if (len + 1024 > cap) { cap *= 2; out = realloc(out, cap); if (!out) fatal("out of memory", 0); } \
                      len += snprintf(out + len, cap - len, __VA_ARGS__); } while (0)
    for (int i = 0; i < nl; i++) {
        struct pline *p = &L[i];
        if (p->label) { PUT("%.*s\n", p->len, p->s); continue; }
        char ops[4][sizeof p->buf];        /* an operand is never longer than the line */
        for (int k = 0; k < p->narg; k++) rename_op(ops[k], sizeof ops[k], p->arg[k], map);
        int sa = slot_access(p);
        if (sa >= 0 && C[sa].to >= 0) {
            char *R = rnames[C[sa].to], *x = ops[0];
            char *ld = C[sa].ld[0] ? C[sa].ld : !strcmp(C[sa].st, "SD") ? "LD" : !strcmp(C[sa].st, "SW") ? "LW" :
                       !strcmp(C[sa].st, "SH") ? "LH" : "LB";
            if (is_load(p)) { PUT("        MV %s, %s\n", x, R); continue; }
            if (!strcmp(ld, "LD")) PUT("        MV %s, %s\n", R, x);
            else if (!strcmp(ld, "LW")) PUT("        ADDIW %s, %s, 0\n", R, x);
            else if (!strcmp(ld, "LBU")) PUT("        ANDI %s, %s, 255\n", R, x);
            else {
                int sh = !strcmp(ld, "LWU") ? 32 : width(ld) == 2 ? 48 : 56;
                int sign = strcmp(ld, "LWU") && strcmp(ld, "LHU");
                PUT("        SLLI %s, %s, %d\n", R, x, sh);
                PUT("        %s %s, %s, %d\n", sign ? "SRAI" : "SRLI", R, R, sh);
            }
            continue;
        }
        if (mnem(p, "MV") && p->narg == 2 && !strcmp(ops[0], ops[1])) continue;    /* coalesced */
        PUT("        %s", p->op);
        for (int k = 0; k < p->narg; k++) PUT("%s %s", k ? "," : "", ops[k]);
        PUT("\n");
    }
#undef PUT
    cleanup();
    free(body);
    *n = len;
    return out;
}
