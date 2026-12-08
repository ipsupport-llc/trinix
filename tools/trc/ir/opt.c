/* ir/opt.c - the passes over the SSA form, in this order, twice:
 *
 *   copies     d = mov s (s virtual) and a phi whose arguments agree: the
 *              uses of d read s;
 *   constants  an operation on constants becomes the constant (the byte
 *              machines' semantics: W forms sign-extend, shifts take
 *              the low bits; a division by zero is left alone); one
 *              constant operand that fits the target's immediate makes
 *              the immediate form; a zero operand reads the zero
 *              register; an address x + c folds into a load's or
 *              store's displacement;
 *   GVN        an operation without side effects that a dominating block
 *              already computed is read from there (a scoped table down
 *              the dominator tree; commutative operands ordered);
 *   loads      within a block, a load of a frame slot (the frame base) loaded
 *              before or stored with eight bytes since, with no store
 *              that may reach it and no call between, is the value it
 *              got then; loads through pointers and of globals are never
 *              merged: trc drops the volatile qualifier, and a device
 *              register is reached that way;
 *   LICM       an operation without side effects whose operands are
 *              defined outside a loop moves to the loop's preheader (the
 *              one block outside it that jumps only to the header);
 *   dead code  an operation without side effects whose value nothing
 *              reads goes; loads stay (a device register may be one).
 *
 * A function that mentions volatile in its body (regs.c: regs_off) gets
 * no load forwarding at all (a volatile local lives in the frame).
 */
#include "../trc.h"
#include "ir.h"

extern int *ir_rpo, ir_nrpo;
int ir_dominates(int a, int b);

static int *rep, nrep;

static int find(int v)
{
    while (v >= 64 && v < nrep && rep[v] != v) {
        if (rep[v] >= 64 && rep[v] < nrep) rep[v] = rep[rep[v]];
        v = rep[v];
    }
    return v;
}

static void kill_ins(struct ins *p)
{
    if (p->op == I_PHI) free(p->uses);
    p->op = I_NOP;
    p->d = p->a = p->b = -1;
    p->uses = 0;
    p->nuses = 0;
}

static void subst(void)
{
    for (int k = 0; k < ir_nrpo; k++) {
        struct block *b = &F.b[ir_rpo[k]];
        for (int i = 0; i < b->n; i++) {
            struct ins *p = &b->ins[i];
            if (p->a >= 64) p->a = find(p->a);
            if (p->b >= 64) p->b = find(p->b);
            if (p->op == I_PHI) for (int j = 0; j < p->nuses; j++) if (p->uses[j] >= 64) p->uses[j] = find(p->uses[j]);
        }
    }
}

static void rep_init(void)
{
    free(rep);
    nrep = F.ntmp;
    rep = ir_malloc(nrep * sizeof(int));
    if (!rep) fatal("out of memory", 0);
    for (int i = 0; i < nrep; i++) rep[i] = i;
}

static int pure(int op)
{
    return op == I_LI || op == I_LA || op == I_BIN || op == I_BINI || op == I_SET || op == I_SETI || op == I_EXT ||
           op == I_NEG || op == I_NOT || op == I_FBIN || op == I_FCMP || op == I_FNEG || op == I_FTRUTH || op == I_FCVT;
}

/* ---- copies ---- */

static int copies(void)
{
    int changed = 0;
    for (int k = 0; k < ir_nrpo; k++) {
        struct block *b = &F.b[ir_rpo[k]];
        for (int i = 0; i < b->n; i++) {
            struct ins *p = &b->ins[i];
            if (p->op == I_MOV && p->d >= 64 && (p->a >= 64 || p->a == IRT->zero)) {
                if (p->a == IRT->zero) {                /* the zero register: the constant 0 */
                    p->op = I_LI;
                    cv_set(&p->cv, 0);
                    p->a = -1;
                    changed = 1;
                    continue;
                }
                rep[p->d] = find(p->a);
                kill_ins(p);
                changed = 1;
            } else if (p->op == I_PHI && p->d >= 64) {
                int same = -1, ok = 1;
                for (int j = 0; j < p->nuses; j++) {
                    int u = p->uses[j] >= 64 ? find(p->uses[j]) : p->uses[j];
                    if (u == p->d) continue;
                    if (same < 0) same = u;
                    else if (u != same) ok = 0;
                }
                if (ok && same >= 64) { rep[p->d] = same; kill_ins(p); changed = 1; }
            }
        }
    }
    subst();
    return changed;
}

/* ---- constants ---- */

static struct ins **defn;               /* register -> its defining instruction */

static void defs_map(void)
{
    free(defn);
    defn = ir_calloc(F.ntmp, sizeof(struct ins *));
    if (!defn) fatal("out of memory", 0);
    for (int k = 0; k < ir_nrpo; k++) {
        struct block *b = &F.b[ir_rpo[k]];
        for (int i = 0; i < b->n; i++) if (b->ins[i].d >= 64) defn[b->ins[i].d] = &b->ins[i];
    }
}

static int konst(int r, long *v)
{
    if (r == IRT->zero) { *v = 0; return 1; }
    if (r < 64 || !defn[r] || defn[r]->op != I_LI) return 0;
    return cv_get(&defn[r]->cv, v);
}

static int fits12(long v) { return ir_fits_imm(v); }

static long sext32(unsigned long x) { return (long)(int)(unsigned int)x; }

static int alu(int op, int w, int uns, long a, long b, long *r)
{
    unsigned long x = (unsigned long)a, y = (unsigned long)b, z;
    int sh = (int)(y & (w ? 31 : 63));
    switch (op) {
    case OP_ADD: z = x + y; break;
    case OP_SUB: z = x - y; break;
    case OP_MUL: z = x * y; break;
    case OP_DIV: case OP_MOD:
        if (w) {
            if (uns) {
                unsigned int p = (unsigned int)x, q = (unsigned int)y;
                if (!q) return 0;
                z = (unsigned long)(long)(int)(op == OP_DIV ? p / q : p % q);
            } else {
                int p = (int)x, q = (int)y;
                if (!q || (p == (-2147483647 - 1) && q == -1)) return 0;
                z = (unsigned long)(long)(op == OP_DIV ? p / q : p % q);
            }
        } else if (uns) {
            if (!y) return 0;
            z = op == OP_DIV ? x / y : x % y;
        } else {
            if (!b || (a == (-9223372036854775807L - 1) && b == -1)) return 0;
            z = (unsigned long)(op == OP_DIV ? a / b : a % b);
        }
        break;
    case OP_SHL: z = w ? (unsigned long)((unsigned int)x << sh) : x << sh; break;
    case OP_SHR:
        if (w) z = uns ? (unsigned long)((unsigned int)x >> sh) : (unsigned long)(long)((int)x >> sh);
        else z = uns ? x >> sh : (unsigned long)(a >> sh);
        break;
    case OP_AND: z = x & y; break;
    case OP_OR: z = x | y; break;
    case OP_XOR: z = x ^ y; break;
    case OP_EQ: z = x == y; break;
    case OP_NE: z = x != y; break;
    case OP_LT: z = uns ? x < y : a < b; break;
    case OP_LE: z = uns ? x <= y : a <= b; break;
    case OP_GT: z = uns ? x > y : a > b; break;
    case OP_GE: z = uns ? x >= y : a >= b; break;
    default: return 0;
    }
    *r = w && op < OP_EQ ? sext32(z) : (long)z;
    return 1;
}

static void to_li(struct ins *p, long v)
{
    p->op = I_LI;
    cv_set(&p->cv, v);
    p->a = p->b = -1;
    p->sub = p->w = p->uns = 0;
}

static int commutes(int op) { return op == OP_ADD || op == OP_MUL || op == OP_AND || op == OP_OR || op == OP_XOR || op == OP_EQ || op == OP_NE; }

static int consts(void)
{
    int changed = 0;
    defs_map();
    for (int k = 0; k < ir_nrpo; k++) {
        struct block *b = &F.b[ir_rpo[k]];
        for (int i = 0; i < b->n; i++) {
            struct ins *p = &b->ins[i];
            long x, y, r;
            int ka = p->a >= 0 && konst(p->a, &x), kb = p->b >= 0 && konst(p->b, &y);
            switch (p->op) {
            case I_BIN: case I_SET:
                if (ka && kb && alu(p->sub, p->op == I_BIN && p->w, p->uns, x, y, &r)) { to_li(p, r); changed = 1; break; }
                if (ka && !kb && commutes(p->sub)) {            /* the constant second */
                    int t = p->a; p->a = p->b; p->b = t;
                    long tv = x; x = y; y = tv;
                    ka = 0; kb = 1;
                }
                if (kb) {
                    int op = p->sub;
                    if (p->op == I_BIN && (op == OP_ADD || op == OP_AND || op == OP_OR || op == OP_XOR) && fits12(y) &&
                        !(op != OP_ADD && p->w)) { p->op = I_BINI; p->imm = y; p->b = -1; changed = 1; break; }
                    if (p->op == I_BIN && op == OP_SUB && (y >= -2047 && y <= 2048)) { p->op = I_BINI; p->sub = OP_ADD; p->imm = -y; p->b = -1; changed = 1; break; }
                    if (p->op == I_BIN && (op == OP_SHL || op == OP_SHR)) { p->op = I_BINI; p->imm = y & (p->w ? 31 : 63); p->b = -1; changed = 1; break; }
                    if (p->op == I_SET && (op == OP_EQ || op == OP_NE || op == OP_LT) && fits12(y)) { p->op = I_SETI; p->imm = y; p->b = -1; changed = 1; break; }
                    if (!y && p->b != IRT->zero) { p->b = IRT->zero; changed = 1; }
                }
                if (ka && !x && p->a != IRT->zero) { p->a = IRT->zero; changed = 1; }
                break;
            case I_BINI: case I_SETI:
                if (ka && alu(p->sub, p->op == I_BINI && p->w, p->uns, x, p->imm, &r)) { to_li(p, r); changed = 1; }
                else if (p->op == I_BINI && p->a >= 64 && defn[p->a] && defn[p->a]->op == I_BINI && defn[p->a]->sub == OP_ADD &&
                         p->sub == OP_ADD && !p->w && !defn[p->a]->w && fits12(p->imm + defn[p->a]->imm)) {
                    p->imm += defn[p->a]->imm;                  /* (a + c1) + c2 */
                    p->a = defn[p->a]->a;
                    changed = 1;
                }
                break;
            case I_EXT:
                if (ka) {
                    unsigned long u = (unsigned long)x;
                    if (p->sub == 1) r = x != 0;
                    else if (p->sub == 64) r = x;
                    else {
                        int s = 64 - p->sub;
                        r = p->uns ? (long)((u << s) >> s) : ((long)(u << s)) >> s;
                    }
                    to_li(p, r);
                    changed = 1;
                }
                break;
            case I_NEG:
                if (ka) { to_li(p, p->w ? sext32(0UL - (unsigned long)x) : (long)(0UL - (unsigned long)x)); changed = 1; }
                break;
            case I_NOT:
                if (ka) { to_li(p, ~x); changed = 1; }
                break;
            case I_STORE:
                if (kb && !y && p->b != IRT->zero) { p->b = IRT->zero; changed = 1; }
                /* fall through: the address */
            case I_LOAD:
                if (p->a >= 64 && defn[p->a] && defn[p->a]->op == I_BINI && defn[p->a]->sub == OP_ADD &&
                    !defn[p->a]->w && fits12(p->imm + defn[p->a]->imm)) {
                    p->imm += defn[p->a]->imm;                   /* load c2(x + c1): c1 + c2(x) */
                    p->a = defn[p->a]->a;
                    changed = 1;
                }
                break;
            case I_BR:
                if (ka && !x && p->a != IRT->zero) { p->a = IRT->zero; changed = 1; }
                if (kb && !y && p->b != IRT->zero) { p->b = IRT->zero; changed = 1; }
                break;
            }
        }
    }
    return changed;
}

/* ---- GVN ---- */

struct vn { struct ins key; int val; int blk; };
static struct vn *tab;
static long tcap, tcount;

static unsigned long hkey(struct ins *p)
{
    unsigned long h = (unsigned long)p->op * 31 + (unsigned long)p->sub;
    h = h * 31 + (unsigned long)(p->w * 4 + p->uns * 2 + p->fd);
    h = h * 1000003 + (unsigned long)p->a;
    h = h * 1000003 + (unsigned long)p->b;
    h = h * 1000003 + (unsigned long)p->imm;
    h = h * 1000003 + (unsigned long)p->cv.lo;
    h = h * 1000003 + (unsigned long)p->cv.hi;
    h = h * 31 + (unsigned long)p->sym;
    return h * 0x9E3779B97F4A7C15UL;
}

static int same(struct ins *a, struct ins *b)
{
    return a->op == b->op && a->sub == b->sub && a->w == b->w && a->uns == b->uns && a->fd == b->fd && a->a == b->a &&
           a->b == b->b && a->imm == b->imm && a->cv.lo == b->cv.lo && a->cv.hi == b->cv.hi && a->sym == b->sym;
}

static void normalize(struct ins *p)
{
    if ((p->op == I_BIN || p->op == I_SET) && commutes(p->sub) && p->a > p->b) { int t = p->a; p->a = p->b; p->b = t; }
}

static int gvn(void)
{
    int changed = 0;
    tcap = 1;
    long total = 0;
    for (int k = 0; k < ir_nrpo; k++) total += F.b[ir_rpo[k]].n;
    while (tcap < 2 * total + 16) tcap *= 2;
    tab = ir_calloc(tcap, sizeof(struct vn));
    if (!tab) fatal("out of memory", 0);
    tcount = 0;
    /* down the dominator tree: entries are valid in the blocks the
     * defining block dominates (checked at lookup) */
    int *first = ir_malloc(F.nb * sizeof(int)), *nextk = ir_malloc(F.nb * sizeof(int)), *st = ir_malloc((F.nb + 1) * sizeof(int));
    for (int b = 0; b < F.nb; b++) first[b] = -1;
    for (int k = ir_nrpo - 1; k >= 1; k--) { int b = ir_rpo[k], p = F.b[b].idom; nextk[b] = first[p]; first[p] = b; }
    int sp = 0;
    st[sp++] = ir_rpo[0];
    while (sp) {
        int bi = st[--sp];
        struct block *b = &F.b[bi];
        for (int i = 0; i < b->n; i++) {
            struct ins *p = &b->ins[i];
            if (!pure(p->op) || p->d < 64) continue;
            normalize(p);
            unsigned long h = hkey(p);
            long m = tcap - 1, j = (long)(h >> 17) & m, hit = -1;
            while (tab[j].val) {
                if (same(&tab[j].key, p) && ir_dominates(tab[j].blk, bi)) { hit = j; break; }
                j = (j + 1) & m;
            }
            if (hit >= 0) {
                rep[p->d] = tab[hit].val;
                kill_ins(p);
                changed = 1;
                continue;
            }
            if (2 * (tcount + 1) < tcap) {
                tab[j].key = *p;
                tab[j].val = p->d;
                tab[j].blk = bi;
                tcount++;
            }
        }
        for (int c = first[bi]; c >= 0; c = nextk[c]) st[sp++] = c;
    }
    free(first); free(nextk); free(st); free(tab);
    subst();
    return changed;
}

/* ---- loads ---- */

struct avail { int base; long off; int size, uns, val; };

static int overlap(struct avail *e, int base, long off, int size)
{
    if (e->base != base) return 1;
    return !(off + size <= e->off || e->off + e->size <= off);
}

static int loads(void)
{
    if (regs_off()) return 0;
    int changed = 0;
    struct avail av[64];
    for (int k = 0; k < ir_nrpo; k++) {
        struct block *b = &F.b[ir_rpo[k]];
        int na = 0;
        for (int i = 0; i < b->n; i++) {
            struct ins *p = &b->ins[i];
            if (p->op == I_CALL) { na = 0; continue; }
            if (p->op == I_LOAD) {
                if (p->a != IRT->fp) continue;      /* not a frame slot: always loaded */
                int hit = -1;
                for (int j = 0; j < na; j++)
                    if (av[j].base == p->a && av[j].off == p->imm && av[j].size == p->sub && (av[j].uns == p->uns || p->sub >= 4)) hit = j;
                if (hit >= 0 && p->d >= 64) {
                    rep[p->d] = av[hit].val;
                    kill_ins(p);
                    changed = 1;
                    continue;
                }
                if (p->d >= 64 && p->a != p->d && na < 64) {
                    av[na].base = p->a; av[na].off = p->imm; av[na].size = p->sub; av[na].uns = p->uns; av[na].val = p->d;
                    na++;
                }
                continue;
            }
            if (p->op == I_STORE) {
                int j = 0;
                for (int q = 0; q < na; q++) if (!overlap(&av[q], p->a, p->imm, p->sub)) av[j++] = av[q];
                na = j;
                if (p->a == IRT->fp && p->sub == 8 && p->b >= 64 && na < 64) {
                    av[na].base = p->a; av[na].off = p->imm; av[na].size = 8; av[na].uns = 0; av[na].val = p->b;
                    na++;
                }
                continue;
            }
            if (p->d >= 0 && p->d < 64) {           /* a machine register changes: entries based on it go */
                int j = 0;
                for (int q = 0; q < na; q++) if (av[q].base != p->d && av[q].val != p->d) av[j++] = av[q];
                na = j;
            }
        }
    }
    subst();
    return changed;
}

/* ---- loop-invariant code motion ---- */

static int licm(void)
{
    int changed = 0;
    char *in = ir_calloc(F.nb, 1);
    int *stack = ir_malloc((F.nb + 1) * sizeof(int));
    int *defblk = ir_malloc(F.ntmp * sizeof(int));
    if (!in || !stack || !defblk) fatal("out of memory", 0);
    for (int r = 0; r < F.ntmp; r++) defblk[r] = -1;
    for (int k = 0; k < ir_nrpo; k++) {
        int bi = ir_rpo[k];
        struct block *b = &F.b[bi];
        for (int i = 0; i < b->n; i++) if (b->ins[i].d >= 64) defblk[b->ins[i].d] = bi;
    }
    /* loops by back edge, from the last header in reverse postorder (inner loops first, mostly) */
    for (int k = ir_nrpo - 1; k >= 0; k--) {
        int t = ir_rpo[k];
        for (int s = 0; s < F.b[t].nsucc; s++) {
            int h = F.b[t].succ[s];
            if (!ir_dominates(h, t)) continue;
            memset(in, 0, F.nb);
            int sp = 0;
            in[h] = 1;
            if (!in[t]) { in[t] = 1; stack[sp++] = t; }
            while (sp) {
                int x = stack[--sp];
                for (int p = 0; p < F.b[x].npred; p++) {
                    int y = F.b[x].pred[p];
                    if (!in[y]) { in[y] = 1; stack[sp++] = y; }
                }
            }
            int pre = -1, outside = 0;
            for (int p = 0; p < F.b[h].npred; p++) {
                int y = F.b[h].pred[p];
                if (in[y]) continue;
                outside++;
                pre = y;
            }
            if (outside != 1 || F.b[pre].nsucc != 1) continue;
            for (int again = 1; again;) {
                again = 0;
                for (int x = 0; x < F.nb; x++) {
                    if (!in[x] || F.b[x].rpo < 0) continue;
                    struct block *b = &F.b[x];
                    for (int i = 0; i < b->n; i++) {
                        struct ins *p = &b->ins[i];
                        if (!pure(p->op) || p->d < 64) continue;
                        int ok = 1, ops[2] = { p->a, p->b };
                        for (int j = 0; j < 2; j++) {
                            int r = ops[j];
                            if (r < 0 || r == IRT->zero || r == IRT->sp || r == IRT->fp) continue;   /* zero, sp, the frame base do not change */
                            if (r < 64 || defblk[r] < 0 || in[defblk[r]]) ok = 0;
                        }
                        if (!ok) continue;
                        /* move before pre's terminator */
                        struct block *pb = &F.b[pre];
                        if (pb->n == pb->cap) {
                            pb->cap = pb->cap ? 2 * pb->cap : 8;
                            pb->ins = ir_realloc(pb->ins, pb->cap * sizeof(struct ins));
                            if (!pb->ins) fatal("out of memory", 0);
                        }
                        b = &F.b[x];
                        p = &b->ins[i];
                        pb->ins[pb->n] = pb->ins[pb->n - 1];
                        pb->ins[pb->n - 1] = *p;
                        pb->n++;
                        defblk[p->d] = pre;
                        p->op = I_NOP;
                        p->d = p->a = p->b = -1;
                        changed = again = 1;
                    }
                }
            }
        }
    }
    free(in); free(stack); free(defblk);
    return changed;
}

/* ---- dead code ---- */

static int dead(void)
{
    int changed = 0;
    int *uses = ir_calloc(F.ntmp, sizeof(int));
    if (!uses) fatal("out of memory", 0);
    int u[48];
    for (int k = 0; k < ir_nrpo; k++) {
        struct block *b = &F.b[ir_rpo[k]];
        for (int i = 0; i < b->n; i++) {
            struct ins *p = &b->ins[i];
            if (p->op == I_PHI) { for (int j = 0; j < p->nuses; j++) if (p->uses[j] >= 64) uses[p->uses[j]]++; continue; }
            int n = ir_ins_uses(p, u);
            for (int j = 0; j < n; j++) if (u[j] >= 64) uses[u[j]]++;
        }
    }
    for (int again = 1; again;) {
        again = 0;
        for (int k = ir_nrpo - 1; k >= 0; k--) {
            struct block *b = &F.b[ir_rpo[k]];
            for (int i = b->n - 1; i >= 0; i--) {
                struct ins *p = &b->ins[i];
                if (p->d < 64 || uses[p->d]) continue;
                if (!pure(p->op) && p->op != I_MOV && p->op != I_PHI) continue;
                if (p->op == I_PHI) { for (int j = 0; j < p->nuses; j++) if (p->uses[j] >= 64) uses[p->uses[j]]--; }
                else {
                    int n = ir_ins_uses(p, u);
                    for (int j = 0; j < n; j++) if (u[j] >= 64) uses[u[j]]--;
                }
                kill_ins(p);
                changed = again = 1;
            }
        }
    }
    free(uses);
    return changed;
}

static void compact(void)
{
    for (int k = 0; k < ir_nrpo; k++) {
        struct block *b = &F.b[ir_rpo[k]];
        int j = 0;
        for (int i = 0; i < b->n; i++) if (b->ins[i].op != I_NOP) b->ins[j++] = b->ins[i];
        b->n = j;
    }
}

void ir_opt(void)
{
    char *off = getenv("TRC_IROFF");         /* letters of passes to skip: c k g l m d */
    for (int round = 0; round < 2; round++) {
        rep_init();
        if (!off || !strchr(off, 'c')) copies();
        if (!off || !strchr(off, 'k')) { consts(); consts(); }
        if (!off || !strchr(off, 'c')) copies();
        if (!off || !strchr(off, 'g')) gvn();
        if (!off || !strchr(off, 'l')) loads();
        if (!off || !strchr(off, 'c')) copies();
        if (!off || !strchr(off, 'k')) consts();
        if (!off || !strchr(off, 'm')) licm();
        if (!off || !strchr(off, 'd')) dead();
        compact();
    }
    free(defn);
    defn = 0;
}
