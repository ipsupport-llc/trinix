/* ir/build.c - building a function's IR: blocks, labels, instructions.
 *
 * stmt.c writes labels and jumps through out.c; with the IR on, out.c
 * hands them here (struct out_hooks). A label is a block; a jump to a
 * label not yet seen makes its block, which the label later places in
 * the function's order. Code after a jump or return, before the next
 * label, goes to a fresh block nothing reaches. out_mark/out_cut (a
 * dropped `if (0)` branch) save and restore the order and the current
 * block's length.
 */
#include "../trc.h"
#include "ir.h"

struct irfn F;
int ir_on;

/* allocation that ends trc with "out of memory" instead of a crash */
void *ir_malloc(long n) { void *p = malloc(n > 0 ? n : 1); if (!p) fatal("out of memory", 0); return p; }
void *ir_calloc(long n, long size) { void *p = calloc(n > 0 ? n : 1, size); if (!p) fatal("out of memory", 0); return p; }
void *ir_realloc(void *q, long n) { void *p = realloc(q, n > 0 ? n : 1); if (!p) fatal("out of memory", 0); return p; }

static int *lab, nlab;                  /* label number -> block + 1 */
static struct { char *name; int b; } *named;
static int nnamed, cnamed;
static struct { int norder, cur, n; long total; } *marks;
static int nmarks, cmarks;
static long total;                      /* instructions added, for ir_since */

static void *grow(void *p, int *cap, int need, long size)
{
    if (need <= *cap) return p;
    int c = *cap ? *cap : 16;
    while (c < need) c *= 2;
    p = realloc(p, c * size);
    if (!p) fatal("out of memory", 0);
    memset((char *)p + *cap * size, 0, (c - *cap) * size);
    *cap = c;
    return p;
}

void ir_begin(void)
{
    ir_mach_init();                     /* the target's table (mach.c) */
    for (int i = 0; i < F.nb; i++) {
        for (int k = 0; k < F.b[i].n; k++) free(F.b[i].ins[k].uses);
        free(F.b[i].ins);
        free(F.b[i].pred);
        free(F.b[i].in);
        free(F.b[i].out);
    }
    free(F.b);
    free(F.order);
    memset(&F, 0, sizeof F);
    F.ntmp = IR_TMP;
    for (int i = 0; i < nlab; i++) lab[i] = 0;
    nnamed = 0;
    nmarks = 0;
    F.cur = ir_block();
    ir_place(F.cur);
}

int ir_tmp(void) { return F.ntmp++; }

int ir_block(void)
{
    F.b = grow(F.b, &F.cb, F.nb + 1, sizeof(struct block));
    struct block *b = &F.b[F.nb];
    memset(b, 0, sizeof *b);
    b->idom = -1;
    return F.nb++;
}

void ir_place(int b)
{
    F.order = grow(F.order, &F.corder, F.norder + 1, sizeof(int));
    F.order[F.norder++] = b;
    F.b[b].placed = 1;
    F.cur = b;
}

int ir_terminated(void);

struct ins *ir_add(int op)
{
    if (ir_terminated()) ir_place(ir_block());     /* nothing follows a terminator in its block */
    struct block *b = &F.b[F.cur];
    b->ins = grow(b->ins, &b->cap, b->n + 1, sizeof(struct ins));
    struct ins *p = &b->ins[b->n++];
    memset(p, 0, sizeof *p);
    p->op = op;
    p->d = p->a = p->b = -1;
    p->t1 = p->t2 = -1;
    total++;
    return p;
}

int ir_terminated(void)
{
    struct block *b = &F.b[F.cur];
    if (!b->n) return 0;
    int op = b->ins[b->n - 1].op;
    return op == I_JMP || op == I_BR || op == I_RET;
}

/* code after a terminator goes to a new block (unreachable unless a
 * label is placed: then that label's block) */
static void open(void)
{
    if (!ir_terminated()) return;
    ir_place(ir_block());
}

int ir_label_block(int l)
{
    if (l >= nlab) {
        int old = nlab;
        lab = grow(lab, &nlab, l + 1, sizeof(int));
        for (int i = old; i < nlab; i++) lab[i] = 0;
    }
    if (!lab[l]) lab[l] = ir_block() + 1;
    return lab[l] - 1;
}

/* the current block falls into b, which becomes current */
static void fall_into(int b)
{
    if (!ir_terminated()) ir_jump(b);
    if (F.b[b].placed) fatal("internal: label placed twice", 0);
    ir_place(b);
}

void ir_label(int l) { fall_into(ir_label_block(l)); }

void ir_jump(int b)
{
    open();
    struct ins *p = ir_add(I_JMP);
    p->t1 = b;
}

void ir_jump_label(int l) { ir_jump(ir_label_block(l)); }

/* a cmp b ? to : other (other -1: a new block, which becomes current) */
void ir_br(int cmp, int uns, int a, int b, int to, int other)
{
    open();
    int fall = other < 0 ? ir_block() : other;
    struct ins *p = ir_add(I_BR);
    p->sub = cmp;
    p->uns = uns;
    p->a = a;
    p->b = b;
    p->t1 = to;
    p->t2 = fall;
    if (other < 0) ir_place(fall);
}

int ir_named_block(char *name)
{
    for (int i = 0; i < nnamed; i++) if (named[i].name == name || !strcmp(named[i].name, name)) return named[i].b;
    named = grow(named, &cnamed, nnamed + 1, sizeof *named);
    named[nnamed].name = xstrdup(name);
    named[nnamed].b = ir_block();
    return named[nnamed++].b;
}

void ir_named(char *name) { fall_into(ir_named_block(name)); }

long ir_mark(void)
{
    marks = grow(marks, &cmarks, nmarks + 1, sizeof *marks);
    marks[nmarks].norder = F.norder;
    marks[nmarks].cur = F.cur;
    marks[nmarks].n = F.b[F.cur].n;
    marks[nmarks].total = total;
    return nmarks++;
}

int ir_since(long m) { return total != marks[m].total; }

void ir_cut(long m)
{
    for (int i = marks[m].norder; i < F.norder; i++) {
        struct block *b = &F.b[F.order[i]];
        b->placed = 0;
        b->n = 0;
    }
    F.norder = marks[m].norder;
    F.cur = marks[m].cur;
    F.b[F.cur].n = marks[m].n;
}

/* ---- small builders ---- */

int ir_li(long v)
{
    struct ins *p = ir_add(I_LI);
    p->d = ir_tmp();
    cv_set(&p->cv, v);
    return p->d;
}

int ir_licv(struct cval *c)
{
    struct ins *p = ir_add(I_LI);
    p->d = ir_tmp();
    p->cv = *c;
    return p->d;
}

int ir_mov(int a)
{
    struct ins *p = ir_add(I_MOV);
    p->d = ir_tmp();
    p->a = a;
    return p->d;
}

void ir_mov_to(int d, int a)
{
    struct ins *p = ir_add(I_MOV);
    p->d = d;
    p->a = a;
}

int ir_bin(int op, int w, int uns, int a, int b)
{
    struct ins *p = ir_add(op >= OP_EQ ? I_SET : I_BIN);
    p->d = ir_tmp();
    p->sub = op;
    p->w = w;
    p->uns = uns;
    p->a = a;
    p->b = b;
    return p->d;
}

int ir_bini(int op, int w, int uns, int a, long imm)
{
    struct ins *p = ir_add(op >= OP_EQ ? I_SETI : I_BINI);
    p->d = ir_tmp();
    p->sub = op;
    p->w = w;
    p->uns = uns;
    p->a = a;
    p->imm = imm;
    return p->d;
}

int ir_load(int bytes, int uns, int base, long off)
{
    struct ins *p = ir_add(I_LOAD);
    p->d = ir_tmp();
    p->sub = bytes;
    p->uns = uns;
    p->a = base;
    p->imm = off;
    return p->d;
}

void ir_store(int bytes, int val, int base, long off)
{
    struct ins *p = ir_add(I_STORE);
    p->sub = bytes;
    p->a = base;
    p->b = val;
    p->imm = off;
}

int ir_ext(int bits, int uns, int a)
{
    struct ins *p = ir_add(I_EXT);
    p->d = ir_tmp();
    p->sub = bits;
    p->uns = uns;
    p->a = a;
    return p->d;
}

/* ---- a listing, for TRC_IRDUMP ---- */

static char *opn[] = { "nop", "li", "la", "mov", "bin", "bini", "set", "seti", "ext", "neg", "not", "load", "store",
                       "fbin", "fcmp", "fneg", "ftruth", "fcvt", "call", "jmp", "br", "ret", "phi" };

static void vr(int r)
{
    if (r < 0) fprintf(stderr, " -");
    else if (r < 32) fprintf(stderr, " x%d", r);
    else if (r < IR_TMP) fprintf(stderr, " v%d", r - IR_VAR);
    else fprintf(stderr, " t%d", r - IR_TMP);
}

void ir_dump(char *title)
{
    fprintf(stderr, "== %s %s\n", cur_func ? cur_func : "?", title);
    for (int o = 0; o < F.norder; o++) {
        int bi = F.order[o];
        struct block *b = &F.b[bi];
        fprintf(stderr, "B%d:", bi);
        if (b->npred) { fprintf(stderr, "   ; preds"); for (int k = 0; k < b->npred; k++) fprintf(stderr, " B%d", b->pred[k]); }
        fprintf(stderr, "\n");
        for (int i = 0; i < b->n; i++) {
            struct ins *p = &b->ins[i];
            fprintf(stderr, "    %s.%d%s%s", opn[p->op], p->sub, p->w ? "w" : "", p->uns ? "u" : "");
            vr(p->d); vr(p->a); vr(p->b);
            if (p->op == I_LI) { long v; if (cv_get(&p->cv, &v)) fprintf(stderr, " #%ld", v); else fprintf(stderr, " #big"); }
            if (p->op == I_BINI || p->op == I_SETI || p->op == I_LOAD || p->op == I_STORE) fprintf(stderr, " #%ld", p->imm);
            if (p->sym) fprintf(stderr, " %s", p->sym);
            if (p->op == I_JMP || p->op == I_BR) fprintf(stderr, " ->B%d", p->t1);
            if (p->op == I_BR) fprintf(stderr, " else B%d", p->t2);
            for (int k = 0; k < p->nuses; k++) vr(p->uses[k]);
            fprintf(stderr, "\n");
        }
    }
}
