/* trivm/alloc.c - registers by liveness over a finished trivm function
 * (rv64/alloc.c's pass for the ternary machine; docs/TOOLCHAIN.md).
 *
 * regs.c gives the hottest variables a callee-saved home (r9..r14,
 * r16..r23) for their whole scope and leaves the rest in frame slots.
 * Once the body is written (and the peephole has run) this pass sees the
 * whole function and reassigns:
 *
 *   candidates  every callee-saved home the body names, and every word
 *               slot of the frame (a local, a switch value) that is only
 *               read with LDW and written with STW at its own offset off
 *               fp, and whose address is never taken (no ADDI x, fp, N
 *               into it); parameters stay where the caller put them;
 *   liveness    per line, backwards over labels, jumps and branches, to
 *               a fixed point;
 *   conflicts   two candidates live at the same line, or one written
 *               while the other is live after it;
 *   registers   a candidate not live across a call takes a scratch
 *               register the body never names (r8 down to r2), the
 *               others a callee-saved one; the heaviest uses (weighted
 *               by loop depth) choose first; a slot with nothing left,
 *               or not worth a new callee-saved register, stays.
 *
 * A promoted slot's store becomes MOV R, x and each load MOV x, R. MOV
 * is an ADDI and sets nz, a load or store does not: a slot whose access
 * is followed by a branch on an earlier flag stays in memory.
 *
 * The pass leaves the function as it was when it meets what it does not
 * know: an unknown mnemonic, a directive other than .extern, fp used
 * other than as a base or in ADDI (an indexed access off fp), a pair
 * instruction (D*: rN and rN+1), an unresolved jump, or more lines and
 * candidates than its fixed bound. Everything is computed the same on
 * any host (self-hosting compares trc's output byte for byte): no
 * addresses, weights capped well inside a trivm word.
 *
 * Off by default: with it, Lua built for trivm reads its script's first
 * character wrong in the pkg suite (2026-12-08), not yet explained.
 * TRC_ALLOC=1 turns it on, TRC_NOALLOC=1 off.
 */
#include "../trc.h"
#include "../peep.h"
#include "trivm.h"

#define MAXC 256                        /* candidates */
#define MAXCELLS 4000000                /* lines times candidates: past it the body stays */
#define NREG 27                         /* r0..r26 (sp, fp, lr are r24..r26) */
#define FP 25

static struct pline *L;
static int nl;
/* sets of candidates, a byte each; row i of a table is at i * nc */
static char *use, *def, *in, *outs, *conf;
static int **succ, *nsucc;

/* ---- registers by name ---- */

static int regno(char *s, int n)
{
    if (n == 2 && !strncmp(s, "sp", 2)) return 24;
    if (n == 2 && !strncmp(s, "fp", 2)) return 25;
    if (n == 2 && !strncmp(s, "lr", 2)) return 26;
    if (n < 2 || n > 3 || s[0] != 'r') return -1;
    int v = 0;
    for (int k = 1; k < n; k++) {
        if (s[k] < '0' || s[k] > '9') return -1;
        v = v * 10 + s[k] - '0';
    }
    return v < NREG ? v : -1;
}

static void regname(char *buf, int size, int r)
{
    if (r == 24) snprintf(buf, size, "sp");
    else if (r == 25) snprintf(buf, size, "fp");
    else if (r == 26) snprintf(buf, size, "lr");
    else snprintf(buf, size, "r%d", r);
}

/* the register an operand names: "r3" or "-6(r3)"; *based: the second.
 * -2: a based operand whose displacement is not a number */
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
            if (e != p) return -2;
        }
        return regno(p + 1, (int)(o + n - 1 - (p + 1)));
    }
    return regno(o, n);
}

/* opreg for operand k of p, -1 where the position holds no register */
static int argreg(struct pline *p, int k, int *based, long *disp)
{
    *based = 0;
    if (!tv_reg_operand(p, k)) return -1;
    return opreg(p->arg[k], based, disp);
}

static int is_home(int r) { return (r >= 9 && r <= 14) || (r >= 16 && r <= 23); }

static int mnem(struct pline *p, char *m) { return !strcmp(p->op, m); }

static int is_call(struct pline *p) { return mnem(p, "CALL") || mnem(p, "JALR"); }
static int is_load(struct pline *p) { return mnem(p, "LDW") && p->narg == 2; }
static int is_store(struct pline *p) { return mnem(p, "STW") && p->narg == 2; }

/* the instruction certainly sets nz (docs/ISA.md); one not listed is
 * taken as leaving it, which keeps a later branch's flag "live" */
static int sets_nz(struct pline *p)
{
    static char *ok[] = { "ADD", "SUB", "MUL", "DIV", "MOD", "SHL", "CMP", "TMIN", "TMAX", "TMUL", "TSUM",
                          "TDOT", "ADDI", "MULI", "DIVI", "MODI", "SHLI", "CMPI", "TEXT", "TINS", "MOV", 0 };
    for (int k = 0; ok[k]; k++) if (mnem(p, ok[k])) return 1;
    return 0;
}

/* can a branch read the flag as it is after line i (before a setter)? */
static int nz_live_after(int i)
{
    for (int j = i + 1; j < nl; j++) {
        struct pline *p = &L[j];
        if (p->label || p->op[0] == '.') continue;
        if (mnem(p, "B")) return 1;
        if (mnem(p, "J")) return 1;                 /* not followed: as if read */
        if (sets_nz(p)) return 0;
    }
    return 0;                                       /* the epilogue reads no flag */
}

/* ---- sets ---- */

#define ROW(t, i) ((t) + (long)(i) * nc)

/* ---- candidates ---- */

enum { C_REG, C_SLOT };
static struct cand {
    int kind;
    int reg;                            /* C_REG: its register now */
    long off;                           /* C_SLOT: its offset off fp */
    int bad;                            /* C_SLOT: not promotable */
    int cross;                          /* live across a call */
    long weight;
    int to;                             /* the register it gets, -1 none */
} C[MAXC];
static int nc;

static int slot_of(struct tv_obj *objs, int nobj, long off)
{
    for (int k = 0; k < nobj; k++)
        if (off >= objs[k].off && off < objs[k].off + (objs[k].size + 2) / 3 * 3) return k;
    return -1;
}

/* the line is a load or store of a candidate slot: its index, else -1 */
static int slot_access(struct pline *p)
{
    if (!(is_load(p) || is_store(p))) return -1;
    int b;
    long d;
    if (opreg(p->arg[1], &b, &d) != FP || !b) return -1;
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
    use = def = in = outs = conf = 0;
    succ = 0;
    nsucc = 0;
}

/* operand o with registers renamed */
static void rename_op(char *buf, int size, char *o, int *map)
{
    int b;
    int r = opreg(o, &b, 0);
    char rn[8];
    if (r < 0 || map[r] < 0) { snprintf(buf, size, "%s", o); return; }
    regname(rn, sizeof rn, map[r]);
    if (!b) { snprintf(buf, size, "%s", rn); return; }
    char *p = strchr(o, '(');
    snprintf(buf, size, "%.*s(%s)", (int)(p - o), o, rn);
}

/* the callee-saved registers a body names; a line the parser does not
 * understand (an operand too long for it) may name one, and then
 * regs.c's own record, which the body cannot have outgrown (alloc()
 * leaves such a body as it was), decides */
static void scan_saved(char *body, long n, int *saved, int *nsaved)
{
    int named[NREG];
    struct pline p;
    for (int r = 0; r < NREG; r++) named[r] = 0;
    for (long pos = 0; pos < n;) {
        memset(&p, 0, sizeof p);
        p.s = body + pos;
        while (pos < n && body[pos] != '\n') pos++;
        p.len = (int)(body + pos - p.s);
        pos++;
        peep_parse(&p);
        if (!p.label && (p.op[0] == '?' || !p.op[0])) { *nsaved = regs_saved(saved); return; }
        for (int k = 0; k < p.narg; k++) {
            int b, r = argreg(&p, k, &b, 0);
            if (r >= 0) named[r] = 1;
        }
    }
    *nsaved = 0;
    for (int r = 0; r < NREG; r++) if (is_home(r) && named[r]) saved[(*nsaved)++] = r;
}

static char *alloc(char *body, long *n, struct tv_obj *objs, int nobj);

char *tv_alloc(char *body, long *n, struct tv_obj *objs, int nobj, int *saved, int *nsaved)
{
    body = alloc(body, n, objs, nobj);
    scan_saved(body, *n, saved, nsaved);
    return body;
}

static char *alloc(char *body, long *n, struct tv_obj *objs, int nobj)
{
    static int off = -1;                /* off by default for now (docs/TOOLCHAIN.md): TRC_ALLOC=1 */
    if (off < 0) off = getenv("TRC_ALLOC") == 0 || getenv("TRC_NOALLOC") != 0;
    nl = 0;
    for (long i = 0; i < *n; i++) if (body[i] == '\n') nl++;
    if (off || regs_off() || nl == 0) return body;
    L = calloc(nl, sizeof *L);
    succ = calloc(nl, sizeof(int *));
    nsucc = calloc(nl, sizeof(int));
    if (!L || !succ || !nsucc) fatal("out of memory", 0);
    long pos = 0;
    for (int i = 0; i < nl; i++) {
        L[i].s = body + pos;
        while (body[pos] != '\n') pos++;
        L[i].len = (int)(body + pos - L[i].s);
        pos++;
        peep_parse(&L[i]);
        succ[i] = malloc(2 * sizeof(int));
        if (!succ[i]) fatal("out of memory", 0);
    }

    /* what the body names; anything not understood ends the pass */
    int named[NREG], slots_ok = 1;
    for (int r = 0; r < NREG; r++) named[r] = 0;
    nc = 0;
    for (int i = 0; i < nl; i++) {
        struct pline *p = &L[i];
        if (p->label) continue;
        if (p->op[0] == '.') {
            if (strcmp(p->op, ".extern")) { cleanup(); return body; }
            continue;
        }
        if (p->op[0] == '?' || !p->op[0]) { cleanup(); return body; }
        if (p->op[0] == 'D' && !mnem(p, "DIV") && !mnem(p, "DIVI")) { cleanup(); return body; }
        for (int k = 0; k < p->narg; k++) {
            int b;
            long d;
            int r = argreg(p, k, &b, &d);
            if (r == -2) { cleanup(); return body; }
            if (r < 0) continue;
            named[r] = 1;
            if (r == FP && !b && !(mnem(p, "ADDI") && k == 1 && p->narg == 3)) slots_ok = 0;   /* fp as a value */
        }
    }
    for (int r = 0; r < NREG; r++)
        if (is_home(r) && named[r]) {
            memset(&C[nc], 0, sizeof C[nc]);
            C[nc].kind = C_REG;
            C[nc].reg = r;
            C[nc++].to = -1;
        }
    if (slots_ok)
        for (int k = 0; k < nobj && nc < MAXC; k++) {
            if (objs[k].size != 3) continue;
            memset(&C[nc], 0, sizeof C[nc]);
            C[nc].kind = C_SLOT;
            C[nc].off = objs[k].off;
            C[nc++].to = -1;
        }
    /* which slots are only loaded and stored whole at their own offset */
    for (int i = 0; slots_ok && i < nl; i++) {
        struct pline *p = &L[i];
        if (p->label || p->op[0] == '.') continue;
        for (int k = 0; k < p->narg; k++) {
            int b;
            long d;
            if (argreg(p, k, &b, &d) != FP) continue;
            if (!b) {                           /* ADDI x, fp, N: the object at N escapes */
                long v = strtol(p->arg[2], 0, 10);
                int o = slot_of(objs, nobj, v);
                if (o >= 0) for (int c = 0; c < nc; c++) if (C[c].kind == C_SLOT && C[c].off == objs[o].off) C[c].bad = 1;
                continue;
            }
            int o = slot_of(objs, nobj, d);
            if (o < 0) continue;
            for (int c = 0; c < nc; c++) {
                if (C[c].kind != C_SLOT || C[c].off != objs[o].off) continue;
                int b0, r0 = k == 1 ? argreg(p, 0, &b0, 0) : -1;
                if (d != C[c].off || k != 1 || !(is_load(p) || is_store(p)) || r0 < 0 || b0 || r0 == FP || r0 >= 24)
                    C[c].bad = 1;
                else if (nz_live_after(i)) C[c].bad = 1;
            }
        }
    }
    {
        int k = 0;
        for (int c = 0; c < nc; c++)
            if (!(C[c].kind == C_SLOT && C[c].bad)) { if (k != c) memcpy(&C[k], &C[c], sizeof C[k]); k++; }
        nc = k;
    }
    if (nc == 0 || (long)nl * nc > MAXCELLS) { cleanup(); return body; }
    use = calloc((long)nl * nc, 1);
    def = calloc((long)nl * nc, 1);
    in = calloc((long)nl * nc, 1);
    outs = calloc((long)nl * nc, 1);
    conf = calloc((long)nc * nc, 1);
    if (!use || !def || !in || !outs || !conf) fatal("out of memory", 0);

    /* control flow; loop depth for the weights */
    int *depth = calloc(nl, sizeof(int));
    if (!depth) fatal("out of memory", 0);
    for (int i = 0; i < nl; i++) {
        struct pline *p = &L[i];
        if (p->label || p->op[0] == '.') { addsucc(i, i + 1); continue; }
        int k = tv_pk_kind(p);
        if (k == PK_JUMP || k == PK_BRANCH) {
            int t = p->narg ? find_label(p->arg[p->narg - 1]) : -1;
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
        if (p->label || p->op[0] == '.') continue;
        long w = 1;
        for (int d = 0; d < depth[i] && d < 6; d++) w *= 8;
        int sa = slot_access(p);
        for (int c = 0; c < nc; c++) {
            if (C[c].kind == C_SLOT) {
                if (c != sa) continue;
                if (is_load(p)) ROW(use, i)[c] = 1; else ROW(def, i)[c] = 1;
                if (C[c].weight < 100000000) C[c].weight += w;
                continue;
            }
            int mentioned = 0;
            for (int k = 0; k < p->narg; k++) {
                int b;
                if (argreg(p, k, &b, 0) == C[c].reg) mentioned = 1;
            }
            if (!mentioned) continue;
            if (C[c].weight < 100000000) C[c].weight += w;
            if (sa >= 0) {                      /* the data register of a slot access */
                if (is_load(p)) ROW(def, i)[c] = 1; else ROW(use, i)[c] = 1;
                continue;
            }
            char rn[8];
            regname(rn, sizeof rn, C[c].reg);
            int u = tv_pk_reg_use(p, rn);
            if (u == 2) ROW(def, i)[c] = 1; else ROW(use, i)[c] = 1;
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
        if (L[i].label || L[i].op[0] == '.') continue;
        for (int c = 0; c < nc; c++) {
            char *li = ROW(in, i), *lo = ROW(outs, i), *cc = ROW(conf, c);
            if (li[c]) for (int d = 0; d < nc; d++) if (li[d]) cc[d] = 1;
            if (ROW(def, i)[c])
                for (int d = 0; d < nc; d++) if (lo[d]) { cc[d] = 1; ROW(conf, d)[c] = 1; }
            if (is_call(&L[i]) && lo[c]) C[c].cross = 1;
        }
    }

    /* registers, the heaviest first: the homes, then slots */
    int order[MAXC], no = 0;
    for (int pass = 0; pass < 2; pass++) {
        int first = no;
        for (int c = 0; c < nc; c++) if ((C[c].kind == C_REG) == (pass == 0)) order[no++] = c;
        for (int a = first + 1; a < no; a++)
            for (int b = a; b > first && C[order[b]].weight > C[order[b - 1]].weight; b--) {
                int t = order[b]; order[b] = order[b - 1]; order[b - 1] = t;
            }
    }
    static int callers[] = { 8, 7, 6, 5, 4, 3, 2 };
    static int callees[] = { 9, 10, 11, 12, 13, 14, 16, 17, 18, 19, 20, 21, 22, 23 };
    int sused[NREG];
    for (int r = 0; r < NREG; r++) sused[r] = 0;
    for (int q = 0; q < no; q++) {
        int c = order[q], taken[NREG];
        for (int r = 0; r < NREG; r++) taken[r] = 0;
        for (int d = 0; d < nc; d++) if (d != c && C[d].to >= 0 && ROW(conf, c)[d]) taken[C[d].to] = 1;
        int r = -1;
        if (!C[c].cross)
            for (int k = 0; k < 7 && r < 0; k++) if (!named[callers[k]] && !taken[callers[k]]) r = callers[k];
        for (int k = 0; k < 14 && r < 0; k++) if (sused[callees[k]] && !taken[callees[k]]) r = callees[k];
        if (r < 0 && (C[c].kind == C_REG || C[c].weight >= 3))
            for (int k = 0; k < 14 && r < 0; k++) if (!taken[callees[k]]) r = callees[k];
        if (r < 0 && C[c].kind == C_REG) { cleanup(); return body; }   /* cannot happen: 14 for at most 14 */
        C[c].to = r;
        if (r >= 0 && is_home(r)) sused[r] = 1;
    }

    /* rewrite */
    int map[NREG];
    for (int r = 0; r < NREG; r++) map[r] = -1;
    for (int c = 0; c < nc; c++) if (C[c].kind == C_REG) map[C[c].reg] = C[c].to;
    long cap = *n * 2 + 256, len = 0;
    char *out = malloc(cap);
    if (!out) fatal("out of memory", 0);
    for (int i = 0; i < nl; i++) {
        struct pline *p = &L[i];
        if (len + 1024 > cap) {
            cap = cap * 2;
            out = realloc(out, cap);
            if (!out) fatal("out of memory", 0);
        }
        if (p->label || p->op[0] == '.') { len += snprintf(out + len, cap - len, "%.*s\n", p->len, p->s); continue; }
        char ops[4][sizeof p->buf];
        for (int k = 0; k < p->narg; k++)
            if (tv_reg_operand(p, k)) rename_op(ops[k], sizeof ops[k], p->arg[k], map);
            else snprintf(ops[k], sizeof ops[k], "%s", p->arg[k]);
        int sa = slot_access(p);
        if (sa >= 0 && C[sa].to >= 0) {
            char R[8];
            regname(R, sizeof R, C[sa].to);
            if (is_load(p)) len += snprintf(out + len, cap - len, "        MOV %s, %s\n", ops[0], R);
            else len += snprintf(out + len, cap - len, "        MOV %s, %s\n", R, ops[0]);
            continue;
        }
        if (mnem(p, "MOV") && p->narg == 2 && !strcmp(ops[0], ops[1])) continue;   /* became a move to itself */
        len += snprintf(out + len, cap - len, "        %s", p->op);
        for (int k = 0; k < p->narg; k++) len += snprintf(out + len, cap - len, "%s %s", k ? "," : "", ops[k]);
        len += snprintf(out + len, cap - len, "\n");
    }
    cleanup();
    free(body);
    *n = len;
    return out;
}
