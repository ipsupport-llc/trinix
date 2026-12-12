/* ir/cfg.c - a function's control flow: successors and predecessors
 * from the terminators, reverse postorder from the entry (blocks it
 * does not reach keep rpo -1 and are not emitted), immediate dominators
 * (Cooper, Harvey and Kennedy's iteration) and loop depth (a back edge
 * is one to a dominator; its natural loop's blocks go one deeper).
 */
#include "../trc.h"
#include "ir.h"

int *ir_rpo, ir_nrpo;                   /* blocks in reverse postorder */

static void addpred(int b, int p)
{
    struct block *x = &F.b[b];
    if (x->npred == x->cpred) {
        x->cpred = x->cpred ? 2 * x->cpred : 4;
        x->pred = ir_realloc(x->pred, x->cpred * sizeof(int));
        if (!x->pred) fatal("out of memory", 0);
    }
    x->pred[x->npred++] = p;
}

static int *post, npost, *seen;

static void dfs(int b)
{
    /* iterative: a stack of (block, next successor) */
    int *st = ir_malloc(2 * (F.nb + 1) * sizeof(int)), sp = 0;
    if (!st) fatal("out of memory", 0);
    st[sp++] = b;
    st[sp++] = 0;
    seen[b] = 1;
    while (sp) {
        int x = st[sp - 2], k = st[sp - 1];
        if (k < F.b[x].nsucc) {
            st[sp - 1]++;
            int y = F.b[x].succ[k];
            if (!seen[y]) { seen[y] = 1; st[sp++] = y; st[sp++] = 0; }
            continue;
        }
        post[npost++] = x;
        sp -= 2;
    }
    free(st);
}

static int intersect(int a, int b)
{
    while (a != b) {
        while (F.b[a].rpo > F.b[b].rpo) a = F.b[a].idom;
        while (F.b[b].rpo > F.b[a].rpo) b = F.b[b].idom;
    }
    return a;
}

int ir_dominates(int a, int b)
{
    while (b >= 0 && b != a) {
        if (F.b[b].idom == b) return 0;
        b = F.b[b].idom;
    }
    return b == a;
}

void ir_cfg(void)
{
    for (int i = 0; i < F.nb; i++) {
        struct block *b = &F.b[i];
        b->nsucc = 0;
        b->npred = 0;
        b->rpo = -1;
        b->idom = -1;
        b->depth = 0;
    }
    for (int o = 0; o < F.norder; o++) {
        int i = F.order[o];
        struct block *b = &F.b[i];
        if (!b->n) {                                /* an empty block falls through: it cannot here */
            struct ins *p = &(b->ins = ir_realloc(b->ins, (b->cap = b->cap ? b->cap : 1) * sizeof(struct ins)))[0];
            memset(p, 0, sizeof *p);
            p->op = I_JMP;
            p->d = p->a = p->b = -1;
            p->t2 = -1;
            p->t1 = o + 1 < F.norder ? F.order[o + 1] : -1;
            if (p->t1 < 0) { p->op = I_RET; }
            b->n = 1;
        }
        struct ins *t = &b->ins[b->n - 1];
        if (t->op == I_JMP) b->succ[b->nsucc++] = t->t1;
        else if (t->op == I_BR) {
            b->succ[b->nsucc++] = t->t1;
            if (t->t2 != t->t1) b->succ[b->nsucc++] = t->t2;
        } else if (t->op != I_RET) fatal("internal: a block without a terminator", cur_func);
    }
    free(post);
    free(seen);
    post = ir_malloc((F.nb + 1) * sizeof(int));
    seen = ir_calloc(F.nb + 1, sizeof(int));
    if (!post || !seen) fatal("out of memory", 0);
    npost = 0;
    dfs(F.order[0]);
    free(ir_rpo);
    ir_rpo = ir_malloc((npost + 1) * sizeof(int));
    ir_nrpo = npost;
    for (int k = 0; k < npost; k++) {
        ir_rpo[k] = post[npost - 1 - k];
        F.b[ir_rpo[k]].rpo = k;
    }
    for (int k = 0; k < ir_nrpo; k++) {
        int i = ir_rpo[k];
        if (!F.b[i].placed) fatal("internal: a jump to a label that is never defined", cur_func);
        for (int s = 0; s < F.b[i].nsucc; s++) addpred(F.b[i].succ[s], i);
    }
    /* dominators */
    int entry = ir_rpo[0];
    F.b[entry].idom = entry;
    for (int changed = 1; changed;) {
        changed = 0;
        for (int k = 1; k < ir_nrpo; k++) {
            int i = ir_rpo[k], nd = -1;
            for (int p = 0; p < F.b[i].npred; p++) {
                int q = F.b[i].pred[p];
                if (F.b[q].idom < 0) continue;
                nd = nd < 0 ? q : intersect(q, nd);
            }
            if (nd >= 0 && F.b[i].idom != nd) { F.b[i].idom = nd; changed = 1; }
        }
    }
    /* loops: for a back edge t -> h (h dominates t), the blocks that
     * reach t without passing h */
    int *stack = ir_malloc((F.nb + 1) * sizeof(int)), *in = ir_calloc(F.nb + 1, sizeof(int)), gen = 0;
    if (!stack || !in) fatal("out of memory", 0);
    for (int k = 0; k < ir_nrpo; k++) {
        int t = ir_rpo[k];
        for (int s = 0; s < F.b[t].nsucc; s++) {
            int h = F.b[t].succ[s];
            if (!ir_dominates(h, t)) continue;
            gen++;
            int sp = 0;
            in[h] = gen;
            F.b[h].depth++;
            if (t != h && in[t] != gen) { in[t] = gen; stack[sp++] = t; F.b[t].depth++; }
            while (sp) {
                int x = stack[--sp];
                for (int p = 0; p < F.b[x].npred; p++) {
                    int y = F.b[x].pred[p];
                    if (in[y] == gen) continue;
                    in[y] = gen;
                    F.b[y].depth++;
                    stack[sp++] = y;
                }
            }
        }
    }
    free(stack);
    free(in);
}
