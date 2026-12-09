/* ir/ra.c - registers for the IR's virtual registers, by graph colouring
 * (Chaitin and Briggs: simplify, optimistic select, spill and retry).
 *
 * The nodes are the virtual registers and the machine registers the
 * calling convention names, which are precoloured: a call defines
 * every caller-saved one, so a value live across a call interferes
 * with them all and gets a callee-saved one. Two registers interfere
 * when one is defined while the other is live after it (a move's
 * source excepted). Moves bias the choice of colour: a virtual register
 * takes its partner's colour when it is free, and a move between two
 * registers of one colour disappears at emission (this is the
 * coalescing). A register that finds no colour is spilled: a frame slot,
 * a load before each use and a store after each definition, into
 * temporaries of their own; then the whole allocation runs again.
 *
 * The colours, the clobbered and callee-saved sets and the spill
 * base are the target's (mach.c); its scratch register (riscv64's
 * t6, x86-64's r11) is not among the colours.
 */
#include "../trc.h"
#include "ir.h"

extern int *ir_rpo, ir_nrpo;

#define K (IRT->ncolours)

static int allocatable(int r)
{
    for (int k = 0; k < K; k++) if (IRT->colours[k] == r) return 1;
    return 0;
}

static int is_s(int r)
{
    for (int k = 0; k < IRT->ncsaved; k++) if (IRT->csaved[k] == r) return 1;
    return 0;
}

/* ---- the registers an instruction reads and writes ---- */

/* the registers p reads, into u (room for 16: a call reads at most the
 * eight argument registers and its address); a phi's are p->uses */
int ir_ins_uses(struct ins *p, int *u)
{
    int n = 0;
    switch (p->op) {
    case I_LI: case I_LA: case I_JMP: case I_NOP: break;
    case I_CALL:
        for (int k = 0; k < p->nuses; k++) u[n++] = p->uses[k];
        if (p->a >= 0) u[n++] = p->a;
        break;
    case I_RET:
        for (int k = 0; k < p->nuses; k++) u[n++] = p->uses[k];
        break;
    case I_PHI:                         /* as many as the block has predecessors: callers that
                                         * meet phis (opt.c) read p->uses themselves */
        break;
    default:
        if (p->a >= 0) u[n++] = p->a;
        if (p->b >= 0) u[n++] = p->b;
    }
    return n;
}

int ir_ins_defs(struct ins *p, int *d)
{
    if (p->op == I_CALL) {
        int n = 0;
        for (int k = 0; k < IRT->nclobbered; k++) d[n++] = IRT->clobbered[k];
        return n;
    }
    int n = 0;
    if (p->d >= 0) d[n++] = p->d;
    return n + IRT->extra_defs(p, d + n);
}

/* ---- nodes ---- */

static int *idx, nidx;                  /* register -> node, -1 when not tracked */
static int *reg_of, n;                  /* node -> register */
static int W;                           /* words per live set */

static int tracked(int r) { return r >= IR_PHYS || (r != IRT->zero && allocatable(r)); }

static int node(int r)
{
    if (r < 0 || r >= nidx || !tracked(r)) return -1;
    return idx[r];
}

/* edges: a hash set of pairs, and adjacency lists */
static unsigned long *eh;
static long ecap, ecount;
static int **adj, *nadj, *cadj;

static void add_adj(int a, int b)
{
    if (nadj[a] == cadj[a]) {
        cadj[a] = cadj[a] ? 2 * cadj[a] : 8;
        adj[a] = ir_realloc(adj[a], cadj[a] * sizeof(int));
        if (!adj[a]) fatal("out of memory", 0);
    }
    adj[a][nadj[a]++] = b;
}

static int edge_find(unsigned long key, int insert)
{
    if (!ecap) return 0;                            /* no conflicts yet */
    unsigned long h = key * 0x9E3779B97F4A7C15UL;
    long m = ecap - 1, i = (long)(h >> 20) & m;
    while (eh[i]) {
        if (eh[i] == key) return 1;
        i = (i + 1) & m;
    }
    if (insert) { eh[i] = key; ecount++; }
    return 0;
}

static void edge(int a, int b)
{
    if (a == b || a < 0 || b < 0) return;
    if (a > b) { int t = a; a = b; b = t; }
    if (a < IR_PHYS && b < IR_PHYS) return;         /* two machine registers */
    if (2 * (ecount + 1) > ecap) {
        unsigned long *old = eh;
        long oc = ecap;
        ecap = ecap ? 2 * ecap : 1 << 16;
        eh = ir_calloc(ecap, sizeof(unsigned long));
        if (!eh) fatal("out of memory", 0);
        ecount = 0;
        for (long i = 0; i < oc; i++) if (old[i]) edge_find(old[i], 1);
        free(old);
    }
    unsigned long key = (unsigned long)a * 4294967296UL + (unsigned long)b + 1;   /* a < b < 2^32 */
    if (edge_find(key, 1)) return;
    add_adj(a, b);
    add_adj(b, a);
}

static int interferes(int a, int b)
{
    if (a > b) { int t = a; a = b; b = t; }
    unsigned long key = (unsigned long)a * 4294967296UL + (unsigned long)b + 1;   /* a < b < 2^32 */
    return edge_find(key, 0);
}

/* moves, for the colour bias */
static int **mv, *nmv, *cmv;

static void add_move(int a, int b)
{
    if (a < 0 || b < 0 || a == b) return;
    for (int s = 0; s < 2; s++) {
        int x = s ? b : a, y = s ? a : b;
        if (nmv[x] == cmv[x]) {
            cmv[x] = cmv[x] ? 2 * cmv[x] : 4;
            mv[x] = ir_realloc(mv[x], cmv[x] * sizeof(int));
            if (!mv[x]) fatal("out of memory", 0);
        }
        mv[x][nmv[x]++] = y;
    }
}

static double *cost;
static char *nospill;                   /* spill code's own temporaries */
static int ncap_nospill;

static void free_graph(void)
{
    for (int i = 0; i < n; i++) { free(adj[i]); free(mv[i]); }
    free(adj); free(nadj); free(cadj); free(mv); free(nmv); free(cmv);
    free(eh); eh = 0; ecap = ecount = 0;
    free(cost); free(reg_of); free(idx);
}

#define SET(s, i) ((s)[(i) / 64] |= 1UL << ((i) % 64))
#define CLR(s, i) ((s)[(i) / 64] &= ~(1UL << ((i) % 64)))
#define GET(s, i) (((s)[(i) / 64] >> ((i) % 64)) & 1)

static void build(void)
{
    /* nodes: the machine registers 0..IR_PHYS-1 (only the allocatable
     * ones are ever used), then each virtual register the function names */
    nidx = F.ntmp;
    idx = ir_malloc(nidx * sizeof(int));
    reg_of = ir_malloc((nidx + IR_PHYS) * sizeof(int));
    if (!idx || !reg_of) fatal("out of memory", 0);
    for (int r = 0; r < nidx; r++) idx[r] = -1;
    n = 0;
    for (int r = 0; r < IR_PHYS; r++) { idx[r] = n; reg_of[n++] = r; }
    int u[48], d[48];
    for (int k = 0; k < ir_nrpo; k++) {
        struct block *b = &F.b[ir_rpo[k]];
        for (int i = 0; i < b->n; i++) {
            int nu = ir_ins_uses(&b->ins[i], u), nd = ir_ins_defs(&b->ins[i], d);
            for (int j = 0; j < nu + nd; j++) {
                int r = j < nu ? u[j] : d[j - nu];
                if (r >= IR_PHYS && idx[r] < 0) { idx[r] = n; reg_of[n++] = r; }
            }
        }
    }
    W = (n + 63) / 64;
    adj = ir_calloc(n, sizeof(int *)); nadj = ir_calloc(n, sizeof(int)); cadj = ir_calloc(n, sizeof(int));
    mv = ir_calloc(n, sizeof(int *)); nmv = ir_calloc(n, sizeof(int)); cmv = ir_calloc(n, sizeof(int));
    cost = ir_calloc(n, sizeof(double));
    if (!adj || !nadj || !cadj || !mv || !nmv || !cmv || !cost) fatal("out of memory", 0);

    /* liveness per block, to a fixed point */
    for (int k = 0; k < ir_nrpo; k++) {
        struct block *b = &F.b[ir_rpo[k]];
        free(b->in); free(b->out);
        b->in = ir_calloc(W, sizeof(unsigned long));
        b->out = ir_calloc(W, sizeof(unsigned long));
        if (!b->in || !b->out) fatal("out of memory", 0);
    }
    unsigned long *live = ir_malloc(W * sizeof(unsigned long));
    if (!live) fatal("out of memory", 0);
    for (int changed = 1; changed;) {
        changed = 0;
        for (int k = ir_nrpo - 1; k >= 0; k--) {
            struct block *b = &F.b[ir_rpo[k]];
            memset(live, 0, W * sizeof(unsigned long));
            for (int s = 0; s < b->nsucc; s++) {
                struct block *c = &F.b[b->succ[s]];
                for (int w = 0; w < W; w++) live[w] |= c->in[w];
            }
            if (memcmp(live, b->out, W * sizeof(unsigned long))) memcpy(b->out, live, W * sizeof(unsigned long));
            for (int i = b->n - 1; i >= 0; i--) {
                int nd = ir_ins_defs(&b->ins[i], d), nu = ir_ins_uses(&b->ins[i], u);
                for (int j = 0; j < nd; j++) { int x = node(d[j]); if (x >= 0) CLR(live, x); }
                for (int j = 0; j < nu; j++) { int x = node(u[j]); if (x >= 0) SET(live, x); }
            }
            if (memcmp(live, b->in, W * sizeof(unsigned long))) {
                memcpy(b->in, live, W * sizeof(unsigned long));
                changed = 1;
            }
        }
    }

    /* conflicts, moves and spill costs */
    for (int k = 0; k < ir_nrpo; k++) {
        struct block *b = &F.b[ir_rpo[k]];
        double wgt = 1;
        for (int q = 0; q < b->depth && q < 6; q++) wgt *= 8;
        memcpy(live, b->out, W * sizeof(unsigned long));
        for (int i = b->n - 1; i >= 0; i--) {
            struct ins *p = &b->ins[i];
            int nd = ir_ins_defs(p, d), nu = ir_ins_uses(p, u);
            int msrc = p->op == I_MOV ? node(p->a) : -1;
            if (p->op == I_MOV) add_move(node(p->d), msrc);
            for (int j = 0; j < nd; j++) {
                int x = node(d[j]);
                if (x < 0) continue;
                cost[x] += wgt;
                for (int w = 0; w < W; w++) {
                    unsigned long bits = live[w];
                    for (int t = 0; bits; t++, bits >>= 1) {      /* trc compiles this too: no builtins */
                        if (!(bits & 1)) continue;
                        int y = w * 64 + t;
                        if (y != x && y != msrc) edge(x, y);
                    }
                }
            }
            for (int j = 0; j < nd; j++) { int x = node(d[j]); if (x >= 0) CLR(live, x); }
            for (int j = 0; j < nu; j++) { int x = node(u[j]); if (x >= 0) { SET(live, x); cost[x] += wgt; } }
        }
        /* registers live into the entry block were never defined (an
         * uninitialised variable, the arguments): they conflict with
         * one another there */
        if (k == 0)
            for (int x = 0; x < n; x++) if (GET(live, x)) for (int y = x + 1; y < n; y++) if (GET(live, y)) edge(x, y);
    }
    free(live);
}

/* ---- coalescing ----
 *
 * Two nodes a move joins and that do not conflict become one before
 * colouring, when that cannot make the graph harder to colour: the
 * merged node has fewer than K neighbours of K or more conflicts
 * (Briggs), or, merging into a machine register, every neighbour of
 * the virtual one already conflicts with it or has few conflicts
 * (George). */

static int *alias;

static int rep_of(int x)
{
    while (alias[x] != x) x = alias[x] = alias[alias[x]];
    return x;
}

static int degree(int x)
{
    int d = 0;
    for (int k = 0; k < nadj[x]; k++) {
        int y = adj[x][k];
        if (alias[y] == y) d++;
    }
    return d;
}

static void coalesce(void)
{
    alias = ir_malloc(n * sizeof(int));
    if (!alias) fatal("out of memory", 0);
    for (int x = 0; x < n; x++) alias[x] = x;
    for (int changed = 1; changed;) {
        changed = 0;
        for (int x = IR_PHYS; x < n; x++) {
            if (alias[x] != x) continue;
            for (int k = 0; k < nmv[x]; k++) {
                int a = rep_of(x), b = rep_of(mv[x][k]);
                if (a == b || interferes(a, b)) continue;
                if (b < IR_PHYS && !allocatable(reg_of[b])) continue;
                if (a < IR_PHYS && b < IR_PHYS) continue;
                int keep = a < IR_PHYS ? a : b < IR_PHYS ? b : a, gone = keep == a ? b : a;
                if (keep < IR_PHYS) {                   /* George */
                    int ok = 1;
                    for (int j = 0; j < nadj[gone] && ok; j++) {
                        int t = adj[gone][j];
                        if (alias[t] != t) continue;
                        if (degree(t) >= K && !interferes(t, keep)) ok = 0;
                    }
                    if (!ok) continue;
                } else {                                /* Briggs */
                    int big = 0;
                    for (int s2 = 0; s2 < 2; s2++) {
                        int z = s2 ? gone : keep;
                        for (int j = 0; j < nadj[z]; j++) {
                            int t = adj[z][j];
                            if (alias[t] != t) continue;
                            if (s2 && interferes(t, keep)) continue;
                            if (degree(t) >= K) big++;
                        }
                    }
                    if (big >= K) continue;
                }
                alias[gone] = keep;
                cost[keep] += cost[gone];
                for (int j = 0; j < nadj[gone]; j++) {
                    int t = adj[gone][j];
                    if (alias[t] == t) edge(keep, t);
                }
                for (int j = 0; j < nmv[gone]; j++) add_move(keep, mv[gone][j]);
                changed = 1;
            }
        }
    }
}

/* ---- colouring ---- */

static int *colour;

static int colour_ok(int x, int c)
{
    for (int k = 0; k < nadj[x]; k++) {
        int y = adj[x][k];
        if (colour[y] == c) return 0;
    }
    return 1;
}

/* returns the nodes that found no colour (spilled), -1 terminated */
static int *select_colours(void)
{
    int *deg = ir_calloc(n, sizeof(int)), *removed = ir_calloc(n, sizeof(int)), *stack = ir_malloc(n * sizeof(int));
    int *queue = ir_malloc(n * sizeof(int)), *spilled = ir_malloc((n + 1) * sizeof(int));
    colour = ir_malloc(n * sizeof(int));
    if (!deg || !removed || !stack || !queue || !spilled || !colour) fatal("out of memory", 0);
    int sp = 0, qh = 0, qt = 0, remaining = 0, ns = 0;
    for (int x = 0; x < n; x++) {
        colour[x] = reg_of[x] < IR_PHYS ? reg_of[x] : -1;
        if (reg_of[x] < IR_PHYS || alias[x] != x) { removed[x] = 1; continue; }
        remaining++;
        for (int k = 0; k < nadj[x]; k++) {
            int y = adj[x][k];
            if (alias[y] == y && (reg_of[y] >= IR_PHYS || allocatable(reg_of[y]))) deg[x]++;
        }
        if (deg[x] < K) queue[qt++] = x;
    }
    char *inq = ir_calloc(n, 1);
    for (int i = 0; i < qt; i++) inq[queue[i]] = 1;
    while (remaining) {
        int x = -1;
        while (qh < qt) {
            int y = queue[qh++];
            if (!removed[y]) { x = y; break; }
        }
        if (x < 0) {                                /* everything left is of high degree: the cheapest goes */
            double best = 0;
            for (int y = 0; y < n; y++) {
                if (removed[y]) continue;
                double c = nospill && reg_of[y] < ncap_nospill && nospill[reg_of[y]] ? 1e30 : cost[y] / (deg[y] + 1);
                if (x < 0 || c < best) { x = y; best = c; }
            }
        }
        removed[x] = 1;
        remaining--;
        stack[sp++] = x;
        for (int k = 0; k < nadj[x]; k++) {
            int y = adj[x][k];
            if (removed[y]) continue;
            if (--deg[y] < K && !inq[y]) { inq[y] = 1; queue[qt++] = y; }
        }
    }
    while (sp) {
        int x = stack[--sp], c = -1;
        for (int k = 0; k < nmv[x] && c < 0; k++) {             /* a move partner's colour */
            int y = rep_of(mv[x][k]), pc = colour[y];
            if (pc >= 0 && allocatable(pc) && colour_ok(x, pc)) c = pc;
        }
        for (int k = 0; k < K && c < 0; k++) if (colour_ok(x, IRT->colours[k])) c = IRT->colours[k];
        colour[x] = c;
        if (c < 0) spilled[ns++] = x;
    }
    for (int x = IR_PHYS; x < n; x++) if (alias[x] != x) colour[x] = colour[rep_of(x)];
    spilled[ns] = -1;
    free(deg); free(removed); free(stack); free(queue); free(inq);
    return spilled;
}

/* ---- spilling ---- */

static void mark_nospill(int r)
{
    if (r >= ncap_nospill) {
        int c = ncap_nospill ? ncap_nospill : 4096;
        while (c <= r) c *= 2;
        nospill = ir_realloc(nospill, c);
        if (!nospill) fatal("out of memory", 0);
        memset(nospill + ncap_nospill, 0, c - ncap_nospill);
        ncap_nospill = c;
    }
    nospill[r] = 1;
}

static void spill(int r)
{
    long slot = be_frame_slot(8);
    for (int k = 0; k < ir_nrpo; k++) {
        struct block *b = &F.b[ir_rpo[k]];
        struct ins *old = b->ins;
        int on = b->n;
        b->ins = 0; b->n = 0; b->cap = 0;
        int save = F.cur;
        F.cur = ir_rpo[k];
        for (int i = 0; i < on; i++) {
            struct ins p = old[i];
            int u[48];
            int nu = ir_ins_uses(&p, u), uses_r = 0;
            for (int j = 0; j < nu; j++) if (u[j] == r) uses_r = 1;
            if (uses_r) {
                int t = ir_tmp();
                mark_nospill(t);
                struct ins *l = ir_add(I_LOAD);
                l->d = t; l->a = IRT->fp; l->sub = 8; l->imm = slot;
                if (p.a == r) p.a = t;
                if (p.b == r) p.b = t;
                for (int j = 0; j < p.nuses; j++) if (p.uses[j] == r) p.uses[j] = t;
            }
            int t2 = -1;
            if (p.d == r) { t2 = ir_tmp(); mark_nospill(t2); p.d = t2; }
            *ir_add(p.op) = p;
            if (t2 >= 0) {
                struct ins *s = ir_add(I_STORE);
                s->a = IRT->fp; s->b = t2; s->sub = 8; s->imm = slot;
            }
        }
        free(old);
        F.cur = save;
    }
}

void ir_regalloc(int *saved, int *nsaved)
{
    if (nospill) memset(nospill, 0, ncap_nospill);  /* temporaries are numbered per function */
    for (int round = 0;; round++) {
        build();
        coalesce();
        int *sp = select_colours();
        if (sp[0] < 0) { free(sp); break; }
        if (round > 30) fatal("internal: register allocation does not converge", cur_func);
        for (int k = 0; sp[k] >= 0; k++)
            for (int x = IR_PHYS; x < n; x++) if (rep_of(x) == sp[k]) spill(reg_of[x]);
        free(sp);
        free(colour);
        free(alias);
        free_graph();
    }
    /* rewrite every register to its colour */
    int used[IR_PHYS] = { 0 };
    for (int k = 0; k < ir_nrpo; k++) {
        struct block *b = &F.b[ir_rpo[k]];
        for (int i = 0; i < b->n; i++) {
            struct ins *p = &b->ins[i];
            int *f[3] = { &p->d, &p->a, &p->b };
            for (int j = 0; j < 3; j++) {
                int r = *f[j];
                if (r >= IR_PHYS) { int x = node(r); *f[j] = x >= 0 ? colour[x] : IRT->scratch; }
                if (*f[j] >= 0) used[*f[j]] = 1;
            }
            for (int j = 0; j < p->nuses; j++) {
                int r = p->uses[j];
                if (r >= IR_PHYS) { int x = node(r); p->uses[j] = x >= 0 ? colour[x] : IRT->scratch; }
            }
        }
    }
    *nsaved = 0;
    for (int r = 0; r < IR_PHYS; r++) if (used[r] && is_s(r)) saved[(*nsaved)++] = r;
    free(colour);
    free(alias);
    free_graph();
}
