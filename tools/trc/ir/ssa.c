/* ir/ssa.c - into SSA form and out of it.
 *
 * In: every virtual register defined more than once (a variable, the
 * result of && or ?:) gets a phi in the blocks of its definitions'
 * iterated dominance frontier where it is live (Cytron et al., pruned by
 * liveness), then each definition a new name, uses renamed down the
 * dominator tree. A use no definition reaches (an uninitialised
 * variable) reads the zero register. Machine registers are not renamed.
 *
 * Out: a phi becomes copies at the end of its predecessors, through
 * temporaries so that the copies of one edge act at once (the swap
 * problem); an edge from a block with two successors into one with
 * several predecessors is split first, so the copies run on that edge
 * only. The register allocator's move bias then removes most of them.
 */
#include "../trc.h"
#include "ir.h"

extern int *ir_rpo, ir_nrpo;

static int *vix, nvix;                  /* register -> variable index, -1 */
static int *vreg, nv;                   /* variable -> register */
static unsigned long **livein;          /* per block, over variables */
static int VW;

#define BSET(s, i) ((s)[(i) / 64] |= 1UL << ((i) % 64))
#define BGET(s, i) (((s)[(i) / 64] >> ((i) % 64)) & 1)

static int var(int r) { return r >= 64 && r < nvix ? vix[r] : -1; }

static struct ins *insert_front(int b, int op)
{
    struct block *x = &F.b[b];
    if (x->n == x->cap) {
        x->cap = x->cap ? 2 * x->cap : 8;
        x->ins = ir_realloc(x->ins, x->cap * sizeof(struct ins));
        if (!x->ins) fatal("out of memory", 0);
    }
    memmove(x->ins + 1, x->ins, x->n * sizeof(struct ins));
    x->n++;
    struct ins *p = &x->ins[0];
    memset(p, 0, sizeof *p);
    p->op = op;
    p->d = p->a = p->b = -1;
    p->t1 = p->t2 = -1;
    return p;
}

/* operands of p that are virtual registers it reads */
static int reads(struct ins *p, int **o)
{
    int n = 0;
    if (p->op == I_PHI) return 0;
    if (p->op == I_LI || p->op == I_LA || p->op == I_JMP || p->op == I_NOP) return 0;
    if (p->op == I_RET) return 0;
    if (p->a >= 0) o[n++] = &p->a;
    if (p->b >= 0) o[n++] = &p->b;
    return n;
}

static void liveness(void)
{
    VW = (nv + 63) / 64;
    livein = ir_calloc(F.nb, sizeof(unsigned long *));
    unsigned long **liveout = ir_calloc(F.nb, sizeof(unsigned long *));
    unsigned long *gen = ir_calloc(VW, sizeof(unsigned long)), *kill = ir_calloc(VW, sizeof(unsigned long));
    if (!livein || !liveout || !gen || !kill) fatal("out of memory", 0);
    unsigned long **G = ir_calloc(F.nb, sizeof(unsigned long *)), **Kl = ir_calloc(F.nb, sizeof(unsigned long *));
    for (int k = 0; k < ir_nrpo; k++) {
        int bi = ir_rpo[k];
        struct block *b = &F.b[bi];
        livein[bi] = ir_calloc(VW, sizeof(unsigned long));
        liveout[bi] = ir_calloc(VW, sizeof(unsigned long));
        G[bi] = ir_calloc(VW, sizeof(unsigned long));
        Kl[bi] = ir_calloc(VW, sizeof(unsigned long));
        for (int i = 0; i < b->n; i++) {
            int *o[3], n = reads(&b->ins[i], o);
            for (int j = 0; j < n; j++) {
                int v = var(*o[j]);
                if (v >= 0 && !BGET(Kl[bi], v)) BSET(G[bi], v);
            }
            int v = var(b->ins[i].d);
            if (v >= 0) BSET(Kl[bi], v);
        }
    }
    for (int changed = 1; changed;) {
        changed = 0;
        for (int k = ir_nrpo - 1; k >= 0; k--) {
            int bi = ir_rpo[k];
            struct block *b = &F.b[bi];
            for (int w = 0; w < VW; w++) {
                unsigned long o = 0;
                for (int s = 0; s < b->nsucc; s++) o |= livein[b->succ[s]][w];
                liveout[bi][w] = o;
                unsigned long in = G[bi][w] | (o & ~Kl[bi][w]);
                if (in != livein[bi][w]) { livein[bi][w] = in; changed = 1; }
            }
        }
    }
    for (int k = 0; k < ir_nrpo; k++) { int bi = ir_rpo[k]; free(liveout[bi]); free(G[bi]); free(Kl[bi]); }
    free(liveout); free(G); free(Kl); free(gen); free(kill);
}

/* ---- in ---- */

static int **stk, *nstk, *cstk;

static void push(int v, int r)
{
    if (nstk[v] == cstk[v]) {
        cstk[v] = cstk[v] ? 2 * cstk[v] : 4;
        stk[v] = ir_realloc(stk[v], cstk[v] * sizeof(int));
        if (!stk[v]) fatal("out of memory", 0);
    }
    stk[v][nstk[v]++] = r;
}

static int top(int v) { return nstk[v] ? stk[v][nstk[v] - 1] : IRT->zero; }

void ir_ssa(void)
{
    /* the variables: registers defined more than once */
    nvix = F.ntmp;
    vix = ir_malloc(nvix * sizeof(int));
    int *ndef = ir_calloc(nvix, sizeof(int));
    if (!vix || !ndef) fatal("out of memory", 0);
    for (int r = 0; r < nvix; r++) vix[r] = -1;
    for (int k = 0; k < ir_nrpo; k++) {
        struct block *b = &F.b[ir_rpo[k]];
        for (int i = 0; i < b->n; i++) if (b->ins[i].d >= 64) ndef[b->ins[i].d]++;
    }
    nv = 0;
    vreg = ir_malloc(nvix * sizeof(int));
    for (int r = 64; r < nvix; r++) if (ndef[r] > 1 || (r < IR_TMP && ndef[r])) { vix[r] = nv; vreg[nv++] = r; }
    free(ndef);
    if (!nv) { free(vix); free(vreg); return; }
    liveness();

    /* dominance frontiers */
    int **df = ir_calloc(F.nb, sizeof(int *)), *ndf = ir_calloc(F.nb, sizeof(int)), *cdf = ir_calloc(F.nb, sizeof(int));
    for (int k = 0; k < ir_nrpo; k++) {
        int b = ir_rpo[k];
        if (F.b[b].npred < 2) continue;
        for (int p = 0; p < F.b[b].npred; p++) {
            int run = F.b[b].pred[p];
            while (run != F.b[b].idom && run >= 0) {
                int dup = 0;
                for (int j = 0; j < ndf[run]; j++) if (df[run][j] == b) dup = 1;
                if (!dup) {
                    if (ndf[run] == cdf[run]) { cdf[run] = cdf[run] ? 2 * cdf[run] : 4; df[run] = ir_realloc(df[run], cdf[run] * sizeof(int)); }
                    df[run][ndf[run]++] = b;
                }
                if (run == F.b[run].idom) break;
                run = F.b[run].idom;
            }
        }
    }

    /* phis: per variable, a worklist of the blocks defining it */
    int *has = ir_calloc(F.nb, sizeof(int)), *work = ir_calloc(F.nb, sizeof(int)), *onw = ir_calloc(F.nb, sizeof(int));
    int stamp = 0;
    for (int v = 0; v < nv; v++) {
        stamp++;
        int nw = 0;
        for (int k = 0; k < ir_nrpo; k++) {
            int bi = ir_rpo[k];
            struct block *b = &F.b[bi];
            for (int i = 0; i < b->n; i++) if (b->ins[i].d == vreg[v]) { if (onw[bi] != stamp) { onw[bi] = stamp; work[nw++] = bi; } break; }
        }
        while (nw) {
            int x = work[--nw];
            for (int j = 0; j < ndf[x]; j++) {
                int y = df[x][j];
                if (has[y] == stamp || !BGET(livein[y], v)) continue;
                has[y] = stamp;
                struct ins *p = insert_front(y, I_PHI);
                p->d = vreg[v];
                p->nuses = F.b[y].npred;
                p->uses = ir_malloc((p->nuses + 1) * sizeof(int));
                for (int k = 0; k < p->nuses; k++) p->uses[k] = vreg[v];
                if (onw[y] != stamp) { onw[y] = stamp; work[nw++] = y; }
            }
        }
    }
    free(has); free(work); free(onw);
    for (int b = 0; b < F.nb; b++) free(df[b]);
    free(df); free(ndf); free(cdf);

    /* renaming down the dominator tree (an explicit stack) */
    int *kids = ir_calloc(F.nb, sizeof(int)), *first = ir_malloc(F.nb * sizeof(int)), *nextk = ir_malloc(F.nb * sizeof(int));
    for (int b = 0; b < F.nb; b++) first[b] = -1;
    for (int k = ir_nrpo - 1; k >= 1; k--) {
        int b = ir_rpo[k], p = F.b[b].idom;
        nextk[b] = first[p];
        first[p] = b;
        kids[p]++;
    }
    stk = ir_calloc(nv, sizeof(int *)); nstk = ir_calloc(nv, sizeof(int)); cstk = ir_calloc(nv, sizeof(int));
    int *pushed = ir_malloc(F.nb * sizeof(int)), *mark = ir_malloc(nv * sizeof(int));
    int *st = ir_malloc(2 * (F.nb + 1) * sizeof(int)), sp = 0;
    int **saved = ir_calloc(F.nb, sizeof(int *));
    st[sp++] = ir_rpo[0];
    st[sp++] = 0;
    while (sp) {
        int b = st[sp - 2], phase = st[sp - 1];
        struct block *x = &F.b[b];
        if (phase == 0) {
            st[sp - 1] = 1;
            /* remember the stack depths, to pop on the way back */
            saved[b] = ir_malloc(nv * sizeof(int));
            for (int v = 0; v < nv; v++) saved[b][v] = nstk[v];
            for (int i = 0; i < x->n; i++) {
                struct ins *p = &x->ins[i];
                if (p->op != I_PHI) {
                    int *o[3], n = reads(p, o);
                    for (int j = 0; j < n; j++) {
                        int v = var(*o[j]);
                        if (v >= 0) *o[j] = top(v);
                    }
                }
                int v = var(p->d);
                if (v >= 0) {
                    int nr = ir_tmp();
                    push(v, nr);
                    p->d = nr;
                }
            }
            for (int s = 0; s < x->nsucc; s++) {
                int y = x->succ[s], pk = -1;
                for (int k = 0; k < F.b[y].npred; k++) if (F.b[y].pred[k] == b) pk = k;
                for (int i = 0; i < F.b[y].n && F.b[y].ins[i].op == I_PHI; i++) {
                    struct ins *p = &F.b[y].ins[i];
                    int v = var(p->uses[pk]);
                    if (v >= 0) p->uses[pk] = top(v);
                }
            }
            for (int c = first[b]; c >= 0; c = nextk[c]) { st[sp++] = c; st[sp++] = 0; }
            continue;
        }
        for (int v = 0; v < nv; v++) nstk[v] = saved[b][v];
        free(saved[b]);
        sp -= 2;
    }
    free(saved); free(st); free(pushed); free(mark); free(kids); free(first); free(nextk);
    for (int v = 0; v < nv; v++) free(stk[v]);
    free(stk); free(nstk); free(cstk);
    for (int k = 0; k < ir_nrpo; k++) free(livein[ir_rpo[k]]);
    free(livein);
    free(vix); free(vreg);
}

/* ---- out ---- */

static int split(int from, int to)
{
    int e = ir_block();
    struct block *eb = &F.b[e];
    eb->ins = ir_malloc(4 * sizeof(struct ins));
    eb->cap = 4;
    eb->n = 1;
    memset(&eb->ins[0], 0, sizeof(struct ins));
    eb->ins[0].op = I_JMP;
    eb->ins[0].d = eb->ins[0].a = eb->ins[0].b = -1;
    eb->ins[0].t1 = to;
    eb->ins[0].t2 = -1;
    struct block *fb = &F.b[from];
    struct ins *t = &fb->ins[fb->n - 1];
    if (t->t1 == to) t->t1 = e;
    if (t->t2 == to) t->t2 = e;
    /* lay it out right after from */
    F.order = ir_realloc(F.order, (F.norder + 1) * sizeof(int));
    int at = 0;
    while (at < F.norder && F.order[at] != from) at++;
    memmove(F.order + at + 2, F.order + at + 1, (F.norder - at - 1) * sizeof(int));
    F.order[at + 1] = e;
    F.norder++;
    F.corder = F.norder;
    eb->placed = 1;
    return e;
}

/* insert before block b's terminator */
static struct ins *before_end(int b, int op)
{
    struct block *x = &F.b[b];
    if (x->n == x->cap) {
        x->cap = x->cap ? 2 * x->cap : 8;
        x->ins = ir_realloc(x->ins, x->cap * sizeof(struct ins));
        if (!x->ins) fatal("out of memory", 0);
    }
    x->ins[x->n] = x->ins[x->n - 1];
    x->n++;
    struct ins *p = &x->ins[x->n - 2];
    memset(p, 0, sizeof *p);
    p->op = op;
    p->d = p->a = p->b = -1;
    p->t1 = p->t2 = -1;
    return p;
}

void ir_unssa(void)
{
    int nb = F.nb;
    for (int bi = 0; bi < nb; bi++) {
        struct block *b = &F.b[bi];
        if (b->rpo < 0 || !b->n || b->ins[0].op != I_PHI) continue;
        int np = b->npred;
        int *preds = ir_malloc(np * sizeof(int));
        memcpy(preds, b->pred, np * sizeof(int));
        for (int k = 0; k < np; k++) {
            int p = preds[k];
            if (F.b[p].nsucc > 1) p = split(p, bi);
            b = &F.b[bi];
            int nphi = 0;
            while (nphi < b->n && b->ins[nphi].op == I_PHI) nphi++;
            /* the edge's copies d_i = s_i act at once: emit one whose
             * destination no pending copy still reads; a cycle left
             * over goes through a temporary */
            int *dst = ir_malloc((nphi + 1) * sizeof(int)), *src = ir_malloc((nphi + 1) * sizeof(int)), np2 = 0;
            for (int i = 0; i < nphi; i++) {
                int sv = b->ins[i].uses[k];
                if (sv == b->ins[i].d) continue;
                dst[np2] = b->ins[i].d;
                src[np2++] = sv;
            }
            while (np2) {
                int pick = -1;
                for (int i = 0; i < np2 && pick < 0; i++) {
                    int busy = 0;
                    for (int j = 0; j < np2; j++) if (j != i && src[j] == dst[i]) busy = 1;
                    if (!busy) pick = i;
                }
                if (pick < 0) {                         /* a cycle: free one destination */
                    int t = ir_tmp();
                    struct ins *c = before_end(p, I_MOV);
                    c->d = t;
                    c->a = dst[0];
                    for (int j = 0; j < np2; j++) if (src[j] == dst[0]) src[j] = t;
                    continue;
                }
                struct ins *c = before_end(p, I_MOV);
                c->d = dst[pick];
                c->a = src[pick];
                dst[pick] = dst[np2 - 1];
                src[pick] = src[np2 - 1];
                np2--;
            }
            free(dst);
            free(src);
            b = &F.b[bi];
        }
        free(preds);
        b = &F.b[bi];
        int nphi = 0;
        while (nphi < b->n && b->ins[nphi].op == I_PHI) { free(b->ins[nphi].uses); nphi++; }
        memmove(b->ins, b->ins + nphi, (b->n - nphi) * sizeof(struct ins));
        b->n -= nphi;
    }
    ir_cfg();
}
