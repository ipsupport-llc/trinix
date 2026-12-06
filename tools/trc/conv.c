/* conv.c - trc's C type rules: the integer promotions and the usual
 * arithmetic conversions (by rank, signedness and precision, which the
 * target's types carry: target.c), casts and the folding of constants,
 * and the typing of binary operators, pointer arithmetic included.
 */
#include "trc.h"

struct node *mk_fnum(long lo, long hi, struct type *t)
{
    struct node *n = mk_node(N_FNUM, t);
    n->w_lo = lo;
    n->w_hi = is_dbl(t) ? hi : 0;
    return n;
}

/* exact value of an integer constant as decimal digits and a sign */
static int int_digits(struct node *n, char *buf, int *sign)
{
    struct cval c;
    char t[32];
    num_cval(n, &c);
    int k = cv_text(t, &c, n->ty->wide == 2), neg = t[0] == '-';
    *sign = neg ? -1 : 1;
    strcpy(buf, t + neg);
    return k - neg;
}

/* fold a constant into a floating type */
static struct node *fp_const(struct node *n, struct type *t)
{
    long lo, hi;
    if (n->kind == N_FNUM) {
        if (is_dbl(n->ty) == is_dbl(t)) return mk_fnum(n->w_lo, n->w_hi, t);
        tgt_fconv(n, t, &lo, &hi);
        return mk_fnum(lo, hi, t);
    }
    struct cval c;
    num_cval(n, &c);
    if (tgt_ffrom_int(&c, is_unsigned(n->ty), t, &lo, &hi)) return mk_fnum(lo, hi, t);
    char buf[40];
    int sign, k = int_digits(n, buf, &sign);
    tgt_fconst(buf, k, 0, sign, t, &lo, &hi);
    return mk_fnum(lo, hi, t);
}

/* a float constant whose integer part fits a word (no saturation) */
static int fnum_fits(struct node *n)
{
    long v = tgt_fto_long(n);
    return v < 3812798742493L && v > -3812798742493L;
}

struct node *mk_cast(struct node *n, struct type *t)
{
    if (is_flt(t) && (n->kind == N_FNUM || (n->kind == N_NUM && is_int(n->ty)))) return fp_const(n, t);
    if (T->id != TGT_TRIVM && n->kind == N_FNUM && (t->kind == TY_INT || t->kind == TY_CHAR || t->kind == TY_ENUM)) {
        struct cval v;                              /* binary targets: as the machine converts */
        if (t->ct == CT_BOOL) cv_set(&v, !tgt_fiszero(n));
        else tgt_fto_int(n, t, &v);
        if (t->size < 4) tgt_convert(&v, tgt_ctype(CT_INT), t);
        return mk_numcv(&v, t);
    }
    if (n->kind == N_FNUM && (t->kind == TY_INT || t->kind == TY_CHAR || t->kind == TY_ENUM) &&
        (!t->wide || fnum_fits(n))) {
        if (t->wide) return mk_cast(mk_num(tgt_fto_long(n)), t);
        struct node *c = mk_num(wrap_const(tgt_fto_long(n), t));
        c->ty = t;
        return c;
    }
    if (t->kind == TY_VOID) {
        struct node *c = mk_node(N_CAST, t);
        c->a = n;
        return c;
    }
    if (T->id != TGT_TRIVM && n->kind == N_NUM &&
        (t->kind == TY_INT || t->kind == TY_CHAR || t->kind == TY_PTR || t->kind == TY_ENUM)) {
        struct cval v;                              /* binary targets: exactly */
        num_cval(n, &v);
        tgt_convert(&v, n->ty, t);
        return mk_numcv(&v, t);
    }
    if (n->kind == N_NUM && t->wide && !is_flt(t)) {
        struct node *c = mk_num(n->val);
        c->ty = t;
        c->big = n->big;
        c->w_lo = n->w_lo;
        c->w_hi = n->w_hi;
        return c;
    }
    if (n->kind == N_NUM && n->big) {               /* wide constant -> narrow */
        struct cval v;
        num_cval(n, &v);
        tgt_convert(&v, n->ty, t);
        struct node *c = mk_num(cv_long(&v));
        c->ty = t;
        return c;
    }
    if (n->kind == N_NUM && (t->kind == TY_INT || t->kind == TY_CHAR || t->kind == TY_PTR || t->kind == TY_ENUM)) {
        struct node *c = mk_num(wrap_const(n->val, t));
        c->ty = t;
        return c;
    }
    struct node *c = mk_node(N_CAST, t);
    c->a = n;
    return c;
}

/* an index scaled by an element size is an address offset: no unsigned
 * wrap-around (an unsigned 32-bit multiply would need a helper) */
struct node *index_int(struct node *b)
{
    if (T->id != TGT_TRIVM)                         /* binary targets: a long offset */
        return b->ty->size < T->ptr_size ? mk_cast(b, tgt_ctype(CT_LONG)) : b;
    return is_unsigned(b->ty) && !is_wide(b->ty) ? mk_cast(b, ty_int) : b;
}

/* a constant of type t from its exact value: within a 27-trit word a
 * plain value, beyond it its limbs (binary targets' 64-bit constants) */
struct node *mk_numcv(struct cval *c, struct type *t)
{
    long v;
    struct node *n;
    if (cv_get(c, &v)) n = mk_num(v);
    else {
        n = mk_num(1);
        n->big = 1;
        n->w_lo = c->lo;
        n->w_hi = c->hi;
    }
    n->ty = t;
    return n;
}


/* x op y for host longs that a constant node holds, folded by the target */
static long fold(int op, long x, long y, struct type *t, int *ok)
{
    struct cval a, b, r;
    cv_set(&a, x);
    cv_set(&b, y);
    *ok = tgt_fold(op, &a, &b, t, &r);
    return cv_long(&r);
}

int is_unsigned(struct type *t) { return (t->kind == TY_INT || t->kind == TY_CHAR) && t->uns; }

/* a constant converted to type t (the target wraps it) */
long wrap_const(long v, struct type *t)
{
    struct cval c;
    cv_set(&c, v);
    tgt_convert(&c, 0, t);
    return cv_long(&c);
}

/* the integer promotions (C11 6.3.1.1): a type of lower rank than int
 * becomes int when int holds all its values, else unsigned int */
struct type *promote(struct type *t)
{
    if (!is_int(t) || t->kind == TY_ENUM) return is_int(t) ? ty_int : t;
    struct type *i = tgt_ctype(CT_INT);
    if (t->rank >= i->rank) return t;
    if (!t->uns || i->prec >= t->prec) return i;
    return tgt_ctype(CT_UINT);
}

/* the usual arithmetic conversions of two integer types (C11 6.3.1.8),
 * decided by rank, signedness and precision. On trivm, long is int and
 * an int holds every unsigned int value, so long vs unsigned int gives
 * unsigned int there and long on a 64-bit target. */
static struct type *arith_type(struct type *a, struct type *b)
{
    a = promote(a);
    b = promote(b);
    if (a == b) return a;
    if (a->uns == b->uns) return a->rank >= b->rank ? a : b;
    struct type *u = a->uns ? a : b, *s = a->uns ? b : a;
    if (u->rank >= s->rank) return u;
    if (s->prec >= u->prec) return s;
    return tgt_ctype(s->ct + 1);              /* the unsigned type of s's rank */
}

struct node *mk_bin(int op, struct node *a, struct node *b)
{
    struct type *ta = decay(a->ty), *tb = decay(b->ty);
    struct node *n;
    int ok;
    if (is_flt(ta) || is_flt(tb)) {
        /* floating point: both sides become double if either is, else
         * float; constants fold exactly (tools/trc/tfconv.c) */
        struct type *ft = (is_dbl(ta) || is_dbl(tb)) ? ty_double : ty_float;
        int cmp = op >= OP_EQ && op <= OP_GE;
        if (!is_arith(ta) || !is_arith(tb) || !(cmp || op == OP_ADD || op == OP_SUB || op == OP_MUL || op == OP_DIV)) {
            error("invalid operands to a floating-point operator", 0);
            return a;
        }
        if (ta != ft) a = mk_cast(a, ft);
        if (tb != ft) b = mk_cast(b, ft);
        if (a->kind == N_FNUM && b->kind == N_FNUM && !cmp) {
            long lo, hi;
            if (tgt_farith(op, a, b, ft, &lo, &hi))
                return mk_fnum(lo, hi, ft);
        }
        if (a->kind == N_FNUM && b->kind == N_FNUM && cmp && tgt_fcmp(op, a, b) >= 0)
            return mk_num(tgt_fcmp(op, a, b));
        n = mk_node(N_BIN, cmp ? ty_int : ft);
        n->op = op; n->a = a; n->b = b;
        return n;
    }
    if ((ta->wide || tb->wide) && is_int(ta) && is_int(tb) && !(a->kind == N_NUM && b->kind == N_NUM && !a->big && !b->big && 0)) {
        /* 64-bit arithmetic: both sides become the wide type; a shift
         * count stays a plain int */
        if (op == OP_SHL || op == OP_SHR) {
            if (tb->wide) b = mk_cast(b, ty_int);
            if (!ta->wide) return mk_bin(op, a, b);
            n = mk_node(N_BIN, ta);
            n->op = op; n->a = a; n->b = b;
            return n;
        }
        struct type *wt = arith_type(ta, tb);
        if (ta != wt) a = mk_cast(a, wt);
        if (tb != wt) b = mk_cast(b, wt);
        n = mk_node(N_BIN, op >= OP_EQ && op <= OP_GE ? ty_int : wt);
        n->uns = is_unsigned(wt) && op >= OP_EQ && op <= OP_GE;
        n->op = op; n->a = a; n->b = b;
        return n;
    }
    if (T->id != TGT_TRIVM && a->kind == N_NUM && b->kind == N_NUM && is_int(ta) && is_int(tb)) {
        struct type *ct = op == OP_SHL || op == OP_SHR ? promote(ta) : arith_type(ta, tb);
        struct cval x, y, r;
        num_cval(a, &x);
        num_cval(b, &y);
        tgt_convert(&x, ta, ct);
        if (op != OP_SHL && op != OP_SHR) tgt_convert(&y, tb, ct);
        if (tgt_fold(op, &x, &y, ct, &r)) return mk_numcv(&r, op >= OP_EQ && op <= OP_GE ? ty_int : ct);
    }
    if (ta->wide && is_ptr(tb) && op == OP_ADD) return mk_bin(op, mk_cast(a, ty_int), b);
    if (tb->wide && is_ptr(ta)) return mk_bin(op, a, mk_cast(b, ty_int));
    if (a->kind == N_NUM && b->kind == N_NUM && is_int(ta) && is_int(tb)) {
        struct type *ct = op == OP_SHL || op == OP_SHR ? promote(ta) : arith_type(ta, tb);
        long x = a->val, y = b->val;
        if (op >= OP_EQ && op <= OP_GE && is_unsigned(ct)) { x = wrap_const(x, ct); y = wrap_const(y, ct); }
        long v = fold(op, x, y, ct, &ok);
        struct type *rt = op >= OP_EQ && op <= OP_GE ? ty_int : ct;
        if (ok) { struct node *c = mk_num(wrap_const(v, rt)); c->ty = rt; return c; }
    }
    if (op == OP_ADD || op == OP_SUB) {
        if (is_ptr(ta) && is_int(tb)) {
            long sz = elem_size(ta);
            if (sz != 1) b = mk_bin(OP_MUL, index_int(b), mk_num(sz));
            n = mk_node(N_BIN, ta);
            n->op = op; n->a = a; n->b = b;
            return n;
        }
        if (op == OP_ADD && is_int(ta) && is_ptr(tb)) return mk_bin(OP_ADD, b, a);
        if (op == OP_SUB && is_ptr(ta) && is_ptr(tb)) {
            long sz = elem_size(ta);
            n = mk_node(N_BIN, T->id == TGT_TRIVM ? ty_int : tgt_ctype(CT_LONG));   /* ptrdiff_t */
            n->op = OP_SUB; n->a = a; n->b = b;
            if (sz != 1) n = mk_bin(OP_DIV, n, mk_num(sz));
            return n;
        }
    }
    if (op >= OP_EQ && op <= OP_GE) {
        if (!is_scalar(ta) || !is_scalar(tb)) error("comparing non-scalar values", 0);
        /* signed vs unsigned: the signed side converts (-1 > 0u) */
        if (is_int(ta) && is_int(tb)) {
            struct type *ct = arith_type(ta, tb);
            if (is_unsigned(ct)) {
                if (!is_unsigned(ta)) a = mk_cast(a, ct);
                if (!is_unsigned(tb)) b = mk_cast(b, ct);
            }
        }
        n = mk_node(N_BIN, ty_int);
        n->uns = is_int(ta) && is_int(tb) && is_unsigned(arith_type(ta, tb));   /* an unsigned compare */
    } else {
        if (!is_int(ta) || !is_int(tb)) error("invalid operands to arithmetic", 0);
        n = mk_node(N_BIN, (op == OP_SHL || op == OP_SHR) ? promote(ta) : arith_type(ta, tb));
    }
    n->op = op; n->a = a; n->b = b;
    return n;
}

static int eval_cv(struct node *n, struct cval *r);

/* a constant address: &((T *)0)->m and the like, as offsetof expands
 * (a member's offset added to a constant pointer) */
static int addr_cv(struct node *n, struct cval *r)
{
    struct cval base, off;
    switch (n->kind) {
    case N_MEMBER:
        if (!addr_cv(n->a, &base)) return 0;
        cv_set(&off, n->val);
        return tgt_fold(OP_ADD, &base, &off, tgt_ctype(CT_LONG), r);
    case N_DEREF:
        return eval_cv(n->a, r);
    }
    return 0;
}

/* the value of a constant expression, exact (cval), folded by the
 * target; 0 when it is not constant */
static int eval_cv(struct node *n, struct cval *r)
{
    struct cval x, y, one;
    int ok;
    cv_set(r, 0);
    switch (n->kind) {
    case N_NUM: num_cval(n, r); return 1;
    case N_CAST:
        ok = eval_cv(n->a, r);
        tgt_convert(r, 0, n->ty);
        return ok;
    case N_NEG: case N_TNOT:
        ok = eval_cv(n->a, &x);
        cv_set(&y, 0);
        tgt_fold(OP_SUB, &y, &x, n->ty, r);          /* -x */
        cv_set(&one, 1);
        if (n->kind == N_TNOT) { x.lo = r->lo; x.hi = r->hi; tgt_fold(OP_SUB, &x, &one, n->ty, r); }   /* ~x = -x - 1 */
        return ok;
    case N_NOT:
        ok = eval_cv(n->a, &x);
        cv_set(r, cv_iszero(&x));
        return ok;
    case N_ADDR:
        return addr_cv(n->a, r);
    case N_BIN:
        if (!eval_cv(n->a, &x) || !eval_cv(n->b, &y)) return 0;
        /* a comparison's type is int; an unsigned one compares as such */
        return tgt_fold(n->op, &x, &y, n->op >= OP_EQ && n->uns ? tgt_ctype(CT_ULLONG) : n->ty, r);
    case N_COND:
        if (!eval_cv(n->a, &x)) return 0;
        return eval_cv(cv_iszero(&x) ? n->c : n->b, r);
    case N_LAND: case N_LOR:
        eval_cv(n->a, &x);
        ok = eval_cv(n->b, &y);
        if (n->kind == N_LAND) cv_set(r, !cv_iszero(&x) && !cv_iszero(&y));
        else cv_set(r, !cv_iszero(&x) || !cv_iszero(&y));
        return ok;
    }
    return 0;
}

int eval_cval(struct node *n, struct cval *r) { return eval_cv(n, r); }

struct type *arith_conv(struct type *a, struct type *b) { return arith_type(a, b); }

long eval_const(struct node *n, int *ok)
{
    struct cval r;
    *ok = eval_cv(n, &r);
    return cv_long(&r);
}

long const_expr(void)
{
    int ok;
    struct node *n = cond_expr();
    long v = eval_const(n, &ok);
    if (!ok) error("constant expression required", 0);
    return v;
}
