/* ir/lower.c - the byte machines' be_* hooks under the IR: expression
 * trees and statements become IR (build.c), a function at its end
 * goes through the passes, the register allocator and emission.
 *
 * The values are the text back ends' (rv64/ops.c, x86_64/ops.c, one
 * representation on both): int and unsigned int sign-extended from
 * 32 bits, unsigned char and short zero-extended, signed ones
 * sign-extended, 64-bit types as they are, a float's bits in the
 * register (sign-extended on riscv64, zero-extended on x86-64: the
 * target's fext), a struct-typed expression its address. Each
 * function here returns the register holding its value in that form.
 * The frame is the text back end's (its frame.c lays it out:
 * argument save area, locals, temporaries) off the target's frame
 * base; registers, the calling convention and those frame facts
 * come from the target's table (mach.c).
 *
 * No call here takes two arguments that each add instructions: C leaves
 * the order of their evaluation open (clang goes left to right, trc
 * right to left), and the IR, so the output, would depend on the
 * compiler trc was built with; rv64self wants it byte for byte the same.
 * Such values go into locals first, in the order meant.
 */
#include "../trc.h"
#include "ir.h"

#define X0 (IRT->zero)                  /* a register reading 0 */
#define SP (IRT->sp)
#define S0 (IRT->fp)                    /* the frame base */
#define A0 (IRT->retregs[0])            /* the result's first word */
#define ARG(k) (IRT->argregs[k])        /* argument register k */

static struct type *rettype_of;
static struct sym *fn_of;
static long *sw_vreg;                   /* each switch's value register and type */
static struct type **sw_type;
static int nsw, csw;

static int lexpr(struct node *n);
static void lcond(struct node *n, int to, int jump_if);

static int rsize(struct type *t) { return IRT->size(t); }
static int runs(struct type *t) { return IRT->uns(t); }
static int is_w(struct type *t) { return IRT->size(t) == 4; }

static int fits12(long v) { return ir_fits_imm(v); }

/* x + v (a frame address, an offset) */
static int addi(int x, long v)
{
    if (!v) return x == S0 || x == SP ? ir_bini(OP_ADD, 0, 0, x, 0) : x;
    if (fits12(v)) return ir_bini(OP_ADD, 0, 0, x, v);
    return ir_bin(OP_ADD, 0, 0, x, ir_li(v));
}

static int load_t(struct type *t, int base, long off)
{
    if (IRT->is_aggr(t)) return addi(base, off);
    int s = rsize(t);
    return ir_load(s, (s < 4 && runs(t)) || (s == 4 && is_flt(t) && IRT->fext), base, off);
}

static void store_t(struct type *t, int v, int base, long off) { ir_store(rsize(t), v, base, off); }

/* ---- conversions ---- */

static int fkind(struct type *t)
{
    if (is_flt(t)) return is_dbl(t) ? IRK_D : IRK_F;
    int s = rsize(t), u = runs(t);
    if (s == 8) return u ? IRK_U64 : IRK_I64;
    if (s == 4) return u ? IRK_U32 : IRK_I32;
    return IRK_I64;                                 /* char, short, _Bool: already extended */
}

static int lfcvt(int v, int to, int from)
{
    struct ins *p = ir_add(I_FCVT);
    p->d = ir_tmp();
    p->a = v;
    p->sub = to;
    p->imm = from;
    return p->d;
}

static int ftruth(int v, struct type *t, int eq)
{
    struct ins *p = ir_add(I_FTRUTH);
    p->d = ir_tmp();
    p->a = v;
    p->fd = is_dbl(t);
    p->sub = eq;
    return p->d;
}

static int conv(int v, struct type *dst, struct type *src);

static int fconv(int v, struct type *dst, struct type *src)
{
    if (dst->kind == TY_VOID) return v;
    if (is_flt(dst) && is_flt(src)) return is_dbl(dst) == is_dbl(src) ? v : lfcvt(v, fkind(dst), fkind(src));
    if (is_flt(dst)) return lfcvt(v, fkind(dst), fkind(src));
    if (dst->kind == TY_INT && dst->ct == CT_BOOL) return ftruth(v, src, 0);
    if (!is_int(dst)) { error("cannot convert a floating-point value to this type", 0); return v; }
    if (rsize(dst) >= 4) return lfcvt(v, fkind(dst), fkind(src));
    return conv(lfcvt(v, IRK_I32, fkind(src)), dst, tgt_ctype(CT_INT));
}

static int conv(int v, struct type *dst, struct type *src)
{
    if (!dst || !src) return v;
    if (is_flt(dst) || is_flt(src)) return fconv(v, dst, src);
    if (dst->kind == TY_VOID || dst->kind == TY_STRUCT || dst->kind == TY_ARRAY || dst->kind == TY_FUNC) return v;
    int ds = rsize(dst), du = runs(dst), ss = rsize(src), su = runs(src);
    if (dst->kind == TY_INT && dst->ct == CT_BOOL) {
        if (!(src->kind == TY_INT && src->ct == CT_BOOL)) return ir_bini(OP_NE, 0, 0, v, 0);
        return v;
    }
    if (ds == 8) return ss == 4 && su ? ir_ext(32, 1, v) : v;
    if (ds == 4) return ss == 8 ? ir_ext(32, 0, v) : v;
    if (ds == 2) return ss > 2 || (ss == 2 && du != su) || (du && !su) ? ir_ext(16, du, v) : v;
    if (ss > 1 || du != su) return ir_ext(8, du, v);
    return v;
}

/* ---- copies ---- */

/* size bytes from address src to dst, in units the alignment allows */
static void lcopy(int src, int dst, long size, long align)
{
    long u = 8;
    while (u > 1 && (align % u || size % u)) u = u / 2;
    if (size / u <= 16) {
        for (long i = 0; i + u <= size; i += u) {
            if (!fits12(i)) { src = addi(src, i); dst = addi(dst, i); size -= i; i = 0; }
            ir_store((int)u, ir_load((int)u, 0, src, i), dst, i);
        }
        return;
    }
    int s = ir_mov(src), d = ir_mov(dst), end = ir_bin(OP_ADD, 0, 0, src, ir_li(size));
    int loop = ir_block();
    ir_jump(loop);
    ir_place(loop);
    ir_store((int)u, ir_load((int)u, 0, s, 0), d, 0);
    ir_mov_to(s, ir_bini(OP_ADD, 0, 0, s, u));
    ir_mov_to(d, ir_bini(OP_ADD, 0, 0, d, u));
    ir_br(OP_LT, 1, s, end, loop, -1);
}

/* ---- leaves ---- */

static int var_reg(struct sym *s) { return s->kind == S_LOCAL && s->reg ? IR_VAR + s->reg : 0; }

static int cnum(struct node *n)
{
    struct cval c;
    long v;
    num_cval(n, &c);
    if (rsize(n->ty) == 4) cv_wrap(&c, &c, 32, 0);
    if (cv_get(&c, &v)) return ir_li(v);
    return ir_licv(&c);
}

static int fconst(struct node *n)
{
    struct cval c;
    if (is_dbl(n->ty)) { c.lo = n->w_lo; c.hi = n->w_hi; }
    else {
        cv_set(&c, n->w_lo);
        cv_wrap(&c, &c, 32, IRT->fext);
    }
    return ir_licv(&c);
}

static int la(char *sym)
{
    struct ins *p = ir_add(I_LA);
    p->d = ir_tmp();
    p->sym = sym;
    return p->d;
}

static int leaf(struct node *n)
{
    if (n->kind == N_NUM) return cnum(n);
    if (n->kind == N_FNUM) return fconst(n);
    if (n->kind == N_STR) {
        char buf[32];
        snprintf(buf, sizeof buf, ".S%d", n->strid);
        return la(intern(buf));
    }
    struct sym *s = n->sym;
    if (s->kind == S_LOCAL) {
        if (s->reg) return IR_VAR + s->reg;
        return load_t(n->ty, S0, s->off);
    }
    s->used = 1;
    int a = la(s->asmname);
    return IRT->is_aggr(n->ty) ? a : load_t(n->ty, a, 0);
}

static int laddr(struct node *n)
{
    switch (n->kind) {
    case N_VAR:
        if (n->sym->reg) error("internal: address of a register variable", n->sym->name);
        if (n->sym->kind == S_LOCAL) return addi(S0, n->sym->off);
        n->sym->used = 1;
        return la(n->sym->asmname);
    case N_DEREF: return lexpr(n->a);
    case N_MEMBER: return addi(laddr(n->a), n->val);
    case N_STR: return leaf(n);
    }
    if (n->ty->kind == TY_STRUCT) return lexpr(n);
    error("cannot take the address of this expression", 0);
    return ir_li(0);
}

/* ---- operators ---- */

static int log2_exact(long v)
{
    if (v <= 0 || (v & (v - 1))) return -1;
    int k = 0;
    while ((1L << k) != v) k++;
    return k;
}

/* a op 2^k for a signed or unsigned operand, as shifts and masks */
static int pow2(int op, int w, int uns, int a, long v)
{
    int k = log2_exact(v), bits = w ? 32 : 64;
    if (op == OP_MUL) return ir_bini(OP_SHL, w, 0, a, k);
    if (uns) {
        if (op == OP_DIV) return ir_bini(OP_SHR, w, 1, a, k);
        if (fits12(v - 1)) return ir_bini(OP_AND, 0, 0, a, v - 1);
        return ir_bini(OP_SHR, 0, 1, ir_bini(OP_SHL, 0, 0, a, 64 - k), 64 - k);
    }
    int t = ir_bini(OP_SHR, w, 1, ir_bini(OP_SHR, w, 0, a, bits - 1), bits - k);
    if (op == OP_DIV) return ir_bini(OP_SHR, w, 0, ir_bin(OP_ADD, w, 0, a, t), k);
    int q = ir_bini(OP_SHL, w, 0, ir_bini(OP_SHR, w, 0, ir_bin(OP_ADD, w, 0, a, t), k), k);
    return ir_bin(OP_SUB, w, 0, a, q);
}

/* a op b, a already of type ot */
static int binop(int op, struct type *ot, int uns, int a, struct node *b)
{
    int w = is_w(ot);
    long v;
    struct type *bt = decay(b->ty);
    if (b->kind == N_NUM && IRT->const_rep(b, op == OP_SHL || op == OP_SHR ? bt : ot, &v)) {
        if (op == OP_SHL || op == OP_SHR) {
            if (v >= 0 && v < (w ? 32 : 64)) return ir_bini(op, w, uns, a, v);
        } else if ((op == OP_ADD || op == OP_AND || op == OP_OR || op == OP_XOR) && fits12(v)) {
            return ir_bini(op, op == OP_ADD && w, uns, a, v);
        } else if (op == OP_SUB && (v >= -2047 && v <= 2048)) {
            return ir_bini(OP_ADD, w, uns, a, -v);
        } else if ((op == OP_EQ || op == OP_NE || op == OP_LT) && fits12(v)) {
            return ir_bini(op, 0, uns, a, v);
        } else if ((op == OP_MUL || op == OP_DIV || op == OP_MOD) && v > 1 && log2_exact(v) > 0 &&
                   log2_exact(v) < (w ? 31 : 62)) {
            return pow2(op, w, uns, a, v);
        }
    }
    int bv = lexpr(b);
    if (op != OP_SHL && op != OP_SHR) bv = conv(bv, ot, bt);
    return ir_bin(op, w, uns, a, bv);
}

static int fbin(int op, struct type *ot, int a, struct node *b)
{
    int bv = conv(lexpr(b), ot, decay(b->ty));
    struct ins *p = ir_add(op >= OP_EQ ? I_FCMP : I_FBIN);
    if (op < OP_EQ && op > OP_DIV) { error("invalid floating-point operator", 0); }
    p->d = ir_tmp();
    p->sub = op;
    p->fd = is_dbl(ot);
    p->a = a;
    p->b = bv;
    return p->d;
}

static int bin(struct node *n)
{
    struct type *ot = n->ty;
    if (n->op >= 100) { error("ternary builtin on a binary target (use <tern.h>)", 0); return ir_li(0); }
    if (is_flt(n->a->ty) || is_flt(n->b->ty)) {
        struct type *t = decay(n->a->ty);
        return fbin(n->op, t, lexpr(n->a), n->b);
    }
    if (n->op >= OP_EQ && n->op <= OP_GE) IRT->cmp_operands(n, &ot);
    else if (n->op == OP_SHL || n->op == OP_SHR) ot = n->ty;
    int a = conv(lexpr(n->a), ot, decay(n->a->ty));
    return binop(n->op, ot, runs(ot), a, n->b);
}

/* ---- assignment ---- */

static int scalar_var(struct node *n) { return n->kind == N_VAR && !IRT->is_aggr(n->ty); }

static void store_var(struct node *v, int x)
{
    struct sym *s = v->sym;
    if (s->kind == S_LOCAL && s->reg) { ir_mov_to(IR_VAR + s->reg, x); return; }
    if (s->kind == S_LOCAL) { store_t(v->ty, x, S0, s->off); return; }
    s->used = 1;
    store_t(v->ty, x, la(s->asmname), 0);
}

static int assign(struct node *n)
{
    struct node *a = n->a, *b = n->b;
    if (a->ty->kind == TY_STRUCT) {
        int src = lexpr(b), dst = laddr(a);
        lcopy(src, dst, a->ty->size, IRT->align(a->ty));
        return dst;
    }
    if (scalar_var(a)) {
        int v = conv(lexpr(b), a->ty, decay(b->ty));
        store_var(a, v);
        return v;
    }
    int p = laddr(a);
    int v = conv(lexpr(b), a->ty, decay(b->ty));
    store_t(a->ty, v, p, 0);
    return v;
}

static struct type *op_type(struct node *n)
{
    struct type *ta = n->a->ty;
    if (ta->kind == TY_PTR) return ta;
    if (n->op == OP_SHL || n->op == OP_SHR) return promote(ta);
    return arith_conv(ta, decay(n->b->ty));
}

static int opassign(struct node *n)
{
    struct node *a = n->a;
    struct type *ot = op_type(n);
    int p = -1, old;
    if (scalar_var(a)) old = leaf(a);
    else {
        p = laddr(a);
        old = load_t(a->ty, p, 0);
    }
    int x = conv(old, ot, a->ty);
    int r = is_flt(ot) ? fbin(n->op, ot, x, n->b) : binop(n->op, ot, runs(ot), x, n->b);
    r = conv(r, a->ty, ot);
    if (p < 0) store_var(a, r);
    else store_t(a->ty, r, p, 0);
    return r;
}

static int incdec(struct node *n, int post)
{
    struct node *a = n->a;
    struct type *t = a->ty;
    int p = -1, old, v;
    if (scalar_var(a)) old = leaf(a);
    else {
        p = laddr(a);
        old = load_t(t, p, 0);
    }
    if (post) old = ir_mov(old);                    /* a register variable changes below */
    if (is_flt(t)) {
        struct cval one;
        if (is_dbl(t)) cv_set(&one, n->val > 0 ? 4607182418800017408L : -4616189618054758400L);
        else cv_set(&one, n->val > 0 ? 1065353216L : -1082130432L);
        int k = ir_licv(&one);                      /* before ir_add: adding may move the block's array */
        struct ins *q = ir_add(I_FBIN);
        q->d = ir_tmp();
        q->sub = OP_ADD;
        q->fd = is_dbl(t);
        q->a = old;
        q->b = k;
        v = q->d;
    } else if (fits12(n->val)) v = ir_bini(OP_ADD, is_w(t), 0, old, n->val);
    else v = ir_bin(OP_ADD, is_w(t), 0, old, ir_li(n->val));
    if (rsize(t) < 4 && !is_flt(t)) v = conv(v, t, tgt_ctype(CT_INT));
    if (p < 0) store_var(a, v);
    else store_t(t, v, p, 0);
    return post ? old : v;
}

/* ---- calls ---- */

static long slots_of(struct type *t)
{
    if (t->kind == TY_STRUCT) return t->size > 16 ? 1 : t->size > 8 ? 2 : 1;
    return 1;
}

static void to_slot(long k, int v, int *uses, int *nu)
{
    if (k < IRT->nargregs) { ir_mov_to(ARG((int)k), v); uses[(*nu)++] = ARG((int)k); return; }
    ir_store(8, v, SP, 8 * (k - IRT->nargregs));
}

static int call(struct node *n)
{
    struct node *args[64], *f = n->a;
    int vals[64], nargs = 0, direct = f->kind == N_VAR && f->sym->kind == S_FUNC, fv = -1;
    long k = 0, sret = 0, rsz = n->ty->kind == TY_STRUCT ? n->ty->size : 0;
    for (struct node *a = n->args; a; a = a->next) {
        if (nargs >= 64) fatal("too many arguments", 0);
        args[nargs++] = a;
    }
    if (!direct) fv = lexpr(f);
    for (int i = nargs - 1; i >= 0; i--) {
        struct node *a = args[i];
        if (a->ty->kind == TY_STRUCT) {
            long tmp = IRT->temp(a->ty->size > 16 ? a->ty->size : 16);
            int dst = addi(S0, tmp);
            lcopy(laddr(a), dst, a->ty->size, IRT->align(a->ty));
            vals[i] = dst;
        } else vals[i] = lexpr(a);
    }
    int uses[8], nu = 0, sretv = -1;
    if (rsz > 16) {
        sret = IRT->temp(rsz);
        sretv = addi(S0, sret);
        k = 1;
    }
    /* struct words first (loads), then the moves into the argument registers */
    int words[64][2];
    for (int i = 0; i < nargs; i++) {
        struct type *t = args[i]->ty;
        if (t->kind == TY_STRUCT && t->size <= 16) {
            words[i][0] = ir_load(8, 0, vals[i], 0);
            words[i][1] = t->size > 8 ? ir_load(8, 0, vals[i], 8) : -1;
        }
    }
    if (sretv >= 0) to_slot(0, sretv, uses, &nu);
    for (int i = 0; i < nargs; i++) {
        struct type *t = args[i]->ty;
        if (t->kind == TY_STRUCT && t->size <= 16) {
            to_slot(k, words[i][0], uses, &nu);
            if (t->size > 8) to_slot(k + 1, words[i][1], uses, &nu);
        } else to_slot(k, vals[i], uses, &nu);
        k += slots_of(t);
    }
    if (k > IRT->nargregs) IRT->note_out(8 * (k - IRT->nargregs));
    struct ins *p = ir_add(I_CALL);
    if (direct) {
        f->sym->used = 1;
        p->sym = f->sym->asmname;
    } else p->a = fv;
    p->uses = ir_malloc(8 * sizeof(int));
    for (int i = 0; i < nu; i++) p->uses[i] = uses[i];
    p->nuses = nu;
    F.calls = 1;
    if (sret) return addi(S0, sret);
    if (rsz) {
        long tmp = IRT->temp(16);
        ir_store(8, A0, S0, tmp);
        ir_store(8, IRT->retregs[1], S0, tmp + 8);
        return addi(S0, tmp);
    }
    if (n->ty->kind == TY_VOID) return X0;
    return ir_mov(A0);
}

/* ---- expressions ---- */

static int lexpr(struct node *n)
{
    int l1, l2, r;
    switch (n->kind) {
    case N_NUM: case N_STR: case N_VAR: case N_FNUM:
        return leaf(n);
    case N_DEREF:
        if (n->a->kind == N_BIN && n->a->op == OP_ADD && n->a->b->kind == N_NUM && !n->a->b->big &&
            fits12(n->a->b->val) && is_ptr(n->a->ty))
            return load_t(n->ty, lexpr(n->a->a), n->a->b->val);
        return load_t(n->ty, lexpr(n->a), 0);
    case N_MEMBER: return load_t(n->ty, laddr(n->a), n->val);
    case N_ADDR:
        if (n->a->kind == N_VAR && n->a->ty->kind == TY_FUNC) { n->a->sym->used = 1; return la(n->a->sym->asmname); }
        return laddr(n->a);
    case N_CAST: return conv(lexpr(n->a), n->ty, decay(n->a->ty));
    case N_NEG: {
        int v = conv(lexpr(n->a), n->ty, n->a->ty);
        struct ins *p = ir_add(is_flt(n->ty) ? I_FNEG : I_NEG);
        p->d = ir_tmp();
        p->a = v;
        p->w = is_w(n->ty);
        p->fd = is_flt(n->ty) && is_dbl(n->ty);
        return p->d;
    }
    case N_TNOT: {
        int v = conv(lexpr(n->a), n->ty, n->a->ty);
        struct ins *p = ir_add(I_NOT);
        p->a = v;
        p->d = ir_tmp();
        return p->d;
    }
    case N_NOT: {
        int v = lexpr(n->a);
        if (is_flt(n->a->ty)) return ftruth(v, n->a->ty, 1);
        return ir_bini(OP_EQ, 0, 0, v, 0);
    }
    case N_LAND: case N_LOR:
        r = ir_tmp();
        l1 = ir_block();
        l2 = ir_block();
        lcond(n, l1, 0);
        ir_mov_to(r, ir_li(1));
        ir_jump(l2);
        ir_place(l1);
        ir_mov_to(r, ir_li(0));
        ir_jump(l2);
        ir_place(l2);
        return r;
    case N_BIN: return bin(n);
    case N_COND:
        r = ir_tmp();
        l1 = ir_block();
        l2 = ir_block();
        lcond(n->a, l1, 0);
        ir_mov_to(r, conv(lexpr(n->b), n->ty, decay(n->b->ty)));
        ir_jump(l2);
        ir_place(l1);
        ir_mov_to(r, conv(lexpr(n->c), n->ty, decay(n->c->ty)));
        ir_jump(l2);
        ir_place(l2);
        return r;
    case N_ASSIGN: return assign(n);
    case N_OPASSIGN: return opassign(n);
    case N_PREINC: return incdec(n, 0);
    case N_POSTINC: return incdec(n, 1);
    case N_CALL: return call(n);
    case N_COMMA:
        ir_void(n->a);
        return lexpr(n->b);
    }
    error("internal: unknown node", 0);
    return ir_li(0);
}

void ir_expr(struct node *n) { lexpr(n); }

void ir_void(struct node *n)
{
    switch (n->kind) {
    case N_COMMA: ir_void(n->a); ir_void(n->b); return;
    case N_CAST:
        if (n->ty->kind == TY_VOID) { ir_void(n->a); return; }
        break;
    }
    lexpr(n);
}

/* ---- conditions ---- */

static int flip(int op)
{
    return op == OP_EQ ? OP_NE : op == OP_NE ? OP_EQ : op == OP_LT ? OP_GE :
           op == OP_GE ? OP_LT : op == OP_GT ? OP_LE : OP_GT;
}

/* branch to block `to` when n is true (jump_if) or false; else fall
 * into a new block */
static void lcond(struct node *n, int to, int jump_if)
{
    int skip;
    struct cval c;
    switch (n->kind) {
    case N_NUM:
        num_cval(n, &c);
        if ((!cv_iszero(&c)) == jump_if) {
            ir_jump(to);
            ir_place(ir_block());
        }
        return;
    case N_NOT: lcond(n->a, to, !jump_if); return;
    case N_LAND:
        if (!jump_if) { lcond(n->a, to, 0); lcond(n->b, to, 0); return; }
        skip = ir_block();
        lcond(n->a, skip, 0);
        lcond(n->b, to, 1);
        ir_jump(skip);
        ir_place(skip);
        return;
    case N_LOR:
        if (jump_if) { lcond(n->a, to, 1); lcond(n->b, to, 1); return; }
        skip = ir_block();
        lcond(n->a, skip, 1);
        lcond(n->b, to, 0);
        ir_jump(skip);
        ir_place(skip);
        return;
    case N_BIN:
        if (n->op >= OP_EQ && n->op <= OP_GE && !is_flt(n->a->ty) && !is_flt(n->b->ty)) {
            struct type *ot;
            long v;
            IRT->cmp_operands(n, &ot);
            int a = conv(lexpr(n->a), ot, decay(n->a->ty)), b;
            if (n->b->kind == N_NUM && IRT->const_rep(n->b, ot, &v) && v == 0) b = X0;
            else b = conv(lexpr(n->b), ot, decay(n->b->ty));
            ir_br(jump_if ? n->op : flip(n->op), runs(ot), a, b, to, -1);
            return;
        }
        break;
    }
    int v = lexpr(n);
    if (is_flt(n->ty)) {
        v = ftruth(v, n->ty, 1);
        ir_br(jump_if ? OP_EQ : OP_NE, 0, v, X0, to, -1);
        return;
    }
    ir_br(jump_if ? OP_NE : OP_EQ, 0, v, X0, to, -1);
}

void ir_cond(struct node *n, int label, int jump_if) { lcond(n, ir_label_block(label), jump_if); }

/* ---- statements ---- */

void ir_return(struct node *e, struct type *rettype)
{
    if (rettype && rettype->kind == TY_STRUCT) {
        int src = lexpr(e);
        if (rettype->size > 16) {
            int dst = ir_load(8, 0, S0, IRT->sret_home());
            lcopy(src, dst, rettype->size, IRT->align(rettype));
            ir_mov_to(A0, dst);
            return;
        }
        long tmp = IRT->temp(16);
        int t = addi(S0, tmp);
        lcopy(src, t, rettype->size, IRT->align(rettype));
        int w1 = ir_load(8, 0, S0, tmp + 8), w0 = ir_load(8, 0, S0, tmp);
        ir_mov_to(IRT->retregs[1], w1);
        ir_mov_to(A0, w0);
        return;
    }
    int v = lexpr(e);
    if (rettype) v = conv(v, rettype, decay(e->ty));
    if (rettype && rettype->kind != TY_VOID) ir_mov_to(A0, v);
}

long ir_switch_value(struct node *v)
{
    int r = ir_mov(lexpr(v));
    if (nsw == csw) {
        csw = csw ? 2 * csw : 64;
        sw_vreg = ir_realloc(sw_vreg, csw * sizeof(long));
        sw_type = ir_realloc(sw_type, csw * sizeof(struct type *));
        if (!sw_vreg || !sw_type) fatal("out of memory", 0);
    }
    sw_vreg[nsw] = r;
    sw_type[nsw++] = v->ty;
    return r;
}

void ir_switch(long slot, long *vals, int *labels, int n, int deflabel)
{
    struct type *t = 0;
    for (int i = 0; i < nsw; i++) if (sw_vreg[i] == slot) t = sw_type[i];
    if (!t) fatal("internal: a switch without its value", cur_func);
    for (int i = 0; i < n; i++) {
        struct cval c;
        long v;
        cv_set(&c, vals[i]);
        if (rsize(t) <= 4) cv_wrap(&c, &c, 32, 0);
        int k = cv_get(&c, &v) && !v ? X0 : ir_licv(&c);
        ir_br(OP_EQ, 0, (int)slot, k, ir_label_block(labels[i]), -1);
    }
    ir_jump_label(deflabel);
}

void ir_switch_lt(long slot, long val, int label)
{
    struct type *t = 0;
    for (int i = 0; i < nsw; i++) if (sw_vreg[i] == slot) t = sw_type[i];
    if (!t) fatal("internal: a switch without its value", cur_func);
    struct cval c;
    long v;
    cv_set(&c, val);
    if (rsize(t) <= 4) cv_wrap(&c, &c, 32, 0);
    int k = cv_get(&c, &v) && !v ? X0 : ir_licv(&c);
    ir_br(OP_LT, 0, (int)slot, k, ir_label_block(label), -1);
}

void ir_goto(char *name) { ir_jump(ir_named_block(name)); }

int ir_jump_line(char *buf, int size, int l) { (void)size; (void)l; buf[0] = 0; return 0; }

void ir_local_init(long off, struct type *t, struct item *items, int n, int reg)
{
    if (t->kind == TY_ARRAY || t->kind == TY_STRUCT)
        for (long i = 0; i < t->size; i += 8) {
            if (fits12(off + i)) ir_store(8, X0, S0, off + i);
            else ir_store(8, X0, addi(S0, off + i), 0);
        }
    for (int i = 0; i < n; i++) {
        struct item *it = &items[i];
        long o = off + it->off;
        if (it->str) {
            long cap = it->cap >= 0 ? it->cap : it->slen + 1;
            for (long k = 0; k < it->slen && k < cap; k++) {
                int c = it->str[k] ? ir_li(it->str[k]) : X0;
                if (fits12(o + k)) ir_store(1, c, S0, o + k);
                else ir_store(1, c, addi(S0, o + k), 0);
            }
            continue;
        }
        struct node *e = it->expr;
        if (it->ty->kind == TY_STRUCT) {
            int src = laddr(e), dst = addi(S0, o);
            lcopy(src, dst, it->ty->size, IRT->align(it->ty));
            continue;
        }
        int v = conv(lexpr(e), it->ty, decay(e->ty));
        if (reg) ir_mov_to(IR_VAR + reg, v);
        else if (fits12(o)) store_t(it->ty, v, S0, o);
        else store_t(it->ty, v, addi(S0, o), 0);
    }
}

/* regs.c's homes: as many as it hands out, numbered from 1 */
int ir_nregs(void) { return 200; }
int ir_regnum(int i) { return i + 1; }

/* ---- functions ---- */

static void h_label(int l) { ir_label(l); }
static void h_jump(int l) { ir_jump_label(l); }
static void h_named(char *name) { ir_named(name); }
static long h_mark(void) { return ir_mark(); }
static int h_since(long m) { return ir_since(m); }
static void h_cut(long m) { ir_cut(m); }
static struct out_hooks hooks = { h_label, h_jump, h_named, h_mark, h_since, h_cut };

static int body_block;

void ir_func_begin(struct sym *fn)
{
    ir_begin();
    fn_of = fn;
    rettype_of = fn->ty->base;
    struct type *rt = rettype_of;
    F.ret_two = rt && rt->kind == TY_STRUCT && rt->size > 8 && rt->size <= 16;
    nsw = 0;
    body_block = ir_block();                        /* block 0 gets the parameters at the end */
    ir_place(body_block);
    out_hook = &hooks;
}

long ir_param_home(struct type *t) { return be_param_home(t); }

/* rd = rs as a load of a value of type t would leave it */
static int narrowed(int rs, struct type *t)
{
    int s = rsize(t);
    if (s == 8) return rs;
    if (s == 4) return ir_ext(32, is_flt(t) && IRT->fext, rs);
    return ir_ext(s * 8, runs(t), rs);
}

void ir_func_end(struct sym *fn, int ret_label, struct sym **pregs, int npregs)
{
    struct type *rt = rettype_of;
    int nonvoid = rt && rt->kind != TY_VOID;
    if (fn->name == intern("main")) ir_mov_to(A0, ir_li(0));
    else if (nonvoid && !ir_terminated()) {         /* falling off the end: the result is undefined */
        ir_mov_to(A0, X0);
        if (F.ret_two) ir_mov_to(IRT->retregs[1], X0);
    }
    ir_label(ret_label);
    struct ins *r = ir_add(I_RET);
    r->uses = ir_malloc(2 * sizeof(int));
    if (nonvoid) r->uses[r->nuses++] = A0;
    if (F.ret_two) r->uses[r->nuses++] = IRT->retregs[1];
    out_hook = 0;

    /* the entry: parameters into their homes, then the body */
    F.cur = 0;
    if (IRT->zero >= IR_PHYS) {                   /* no zero register: define the pseudo */
        struct ins *z = ir_add(I_LI);
        z->d = IRT->zero;
        cv_set(&z->cv, 0);
    }
    long sa = IRT->frame_sa();
    int variadic = IRT->frame_variadic();
    int inreg[8] = { 0 };
    for (int k = 0; k < npregs; k++) {
        long off = pregs[k]->off;
        if (off < 0 && off >= -sa && !variadic) inreg[(off + sa) / 8] = 1;
    }
    for (long k = 0; k < sa / 8; k++) {
        if (inreg[k]) continue;
        struct type *t = variadic ? 0 : IRT->frame_ptype(-sa + 8 * k);
        int bytes = t && t->kind != TY_STRUCT ? rsize(t) : 8;
        ir_store(bytes, ARG((int)k), S0, -sa + 8 * k);
    }
    for (int k = 0; k < npregs; k++) {
        long off = pregs[k]->off;
        int home = IR_VAR + pregs[k]->reg;
        if (off < 0 && off >= -sa && inreg[(off + sa) / 8])
            ir_mov_to(home, narrowed(ARG((int)((off + sa) / 8)), pregs[k]->ty));
        else ir_mov_to(home, load_t(pregs[k]->ty, S0, off));
    }
    long from, to, size, align;
    for (int k = 0; IRT->frame_bigp(k, &from, &to, &size, &align); k++)
    {
        int src = ir_load(8, 0, S0, from), dst = addi(S0, to);
        lcopy(src, dst, size, align);
    }
    ir_jump(body_block);

    if (getenv("TRC_IRDUMP")) ir_dump("lowered");
    ir_cfg();
    if (!getenv("TRC_NOSSA")) {
        ir_ssa();
        ir_opt();
        ir_unssa();
        if (getenv("TRC_IRDUMP")) ir_dump("optimized");
    }
    int saved[32], nsaved;
    ir_regalloc(saved, &nsaved);
    if (getenv("TRC_IRDUMP")) ir_dump("allocated");
    IRT->emit(fn, saved, nsaved);
}
