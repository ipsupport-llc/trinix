/* parse.c - expression parser for trc.
 * Builds node trees (arena allocated) with a type on every node (the
 * type rules, conversions and constant folding are conv.c's); the back
 * end turns them into code.
 */
#include "trc.h"

struct node *mk_node(int kind, struct type *ty)
{
    struct node *n = nalloc(sizeof(struct node));
    n->kind = kind;
    n->ty = ty;
    return n;
}

struct node *mk_num(long v)
{
    struct node *n = mk_node(N_NUM, ty_int);
    n->val = v;
    return n;
}

static int is_lvalue(struct node *n)
{
    return n->kind == N_VAR || n->kind == N_DEREF || n->kind == N_MEMBER;
}

static void need_lvalue(struct node *n)
{
    if (!is_lvalue(n)) error("not an lvalue", 0);
    else if (n->kind == N_VAR && n->ty->kind == TY_FUNC) error("cannot assign to a function", 0);
}

/* ---- string literals: collected per object, written by the back end ---- */

long *str_data[4096];
int str_len[4096];
int nstrings;

int new_string(long *s, int len)
{
    if (nstrings >= 4096) fatal("too many string literals", 0);
    long *c = xalloc((len + 1) * sizeof(long));
    memcpy(c, s, len * sizeof(long));
    str_data[nstrings] = c;
    str_len[nstrings] = len;
    return nstrings++;
}

/* ---- primary / postfix ---- */

static struct node *call_args(struct node *fn)
{
    struct type *ft = fn->ty;
    if (ft->kind == TY_PTR) ft = ft->base;
    if (ft->kind != TY_FUNC) error("called object is not a function", 0);
    struct node *n = mk_node(N_CALL, ft->kind == TY_FUNC ? ft->base : ty_int);
    struct node *tail = 0;
    struct param *pp = ft->kind == TY_FUNC && !ft->oldstyle ? ft->params : 0;
    n->a = fn;
    while (!is(")")) {
        struct node *a = assign_expr();
        if (pp) {                       /* convert to the prototype's type */
            struct type *pt = pp->ty;
            if ((pt->kind == TY_INT || pt->kind == TY_CHAR) && is_int(decay(a->ty)) &&
                (T->id == TGT_TRIVM ? (pt->wide != a->ty->wide || pt->umod != a->ty->umod ||
                                       pt->kind != a->ty->kind) : pt != a->ty))
                a = mk_cast(a, pt);
            else if ((is_flt(pt) || is_flt(a->ty)) && is_arith(pt) && is_arith(a->ty) && pt != a->ty)
                a = mk_cast(a, pt);
            pp = pp->next;
        } else if (is_flt(a->ty) && !is_dbl(a->ty)) {
            a = mk_cast(a, ty_double);      /* default promotion: float -> double */
        }
        if (tail) tail->next = a; else n->args = a;
        tail = a;
        n->nargs++;
        if (!accept(",")) break;
    }
    expect(")");
    return n;
}

static struct node *builtin_tritwise(int op)
{
    expect("(");
    struct node *a = assign_expr();
    expect(",");
    struct node *b = assign_expr();
    expect(")");
    struct node *n = mk_node(N_BIN, ty_int);
    n->op = op;
    n->a = a;
    n->b = b;
    return n;
}

/* __text(x, pos, len), __tins(x, v, pos, len): pos and len must be
 * constants; they become the instruction's immediate pos + 27*len */
static struct node *builtin_field(int op)
{
    struct node *a, *b = 0, *p, *l;
    int ok1 = 1, ok2 = 1;
    expect("(");
    a = assign_expr();
    if (op == 105) { expect(","); b = assign_expr(); }
    expect(",");
    p = assign_expr();
    expect(",");
    l = assign_expr();
    expect(")");
    long pos = eval_const(p, &ok1), len = eval_const(l, &ok2);
    if (!ok1 || !ok2) error("trit field position and length must be constants", 0);
    else if (pos < 0 || len < 1 || pos + len > 27) error("trit field outside the word", 0);
    struct node *n = mk_node(N_BIN, ty_int);
    n->op = op;
    n->a = a;
    n->b = b ? b : mk_num(0);
    n->val = pos + 27 * len;
    return n;
}

static struct node *primary(void)
{
    struct node *n;
    if (tok->kind == T_NUM) {
        n = mk_num(tok->val);
        n->w_lo = tok->w_lo;
        n->w_hi = tok->w_hi;
        if (tok->slen / 8 % 2) {        /* real literal: its digits, in the target's format */
            long lo, hi;
            struct type *ft = tok->slen / 16 % 2 ? ty_float : ty_double;
            tgt_fconst(tok->rdig, (int)strlen(tok->rdig), tok->rexp, 1, ft, &lo, &hi);
            n = mk_fnum(lo, hi, ft);
            next();
            return n;
        }
        n->big = tok->slen / 2 % 2;
        n->ty = tgt_lit_type(n, tok->slen % 2, tok->slen / 4 % 2 ? 2 : tok->slen / 32 % 2,
                             !tok->s || tok->s[0] != '0' || !tok->s[1]);
        if (!is_wide(n->ty) && T->id == TGT_TRIVM) n->big = 0;
        if (n->big && T->id != TGT_TRIVM) n->val = 1;   /* binary targets: the limbs are the value */
        next();
        return n;
    }
    if (tok->kind == T_STR) {
        /* static: 64 KB on the stack in every primary() made each level
         * of parentheses cost that much (nothing here recurses) */
        static long buf[8192];
        int len = 0;
        while (tok->kind == T_STR) {
            if (len + tok->slen >= 8192) fatal("string literal too long", 0);
            memcpy(buf + len, tok->str, tok->slen * sizeof(long));
            len += tok->slen;
            next();
        }
        len = tgt_str_units(buf, len, 8192);
        n = mk_node(N_STR, array_of(ty_char, len + 1));
        n->strid = new_string(buf, len);
        return n;
    }
    if (accept("(")) {
        /* each level is a dozen nested calls of this parser: far past
         * C's 63, a clear error before the stack runs out */
        static int depth;
        if (++depth > 256) fatal("expression nested too deep (more than 256 parentheses)", 0);
        n = expr();
        expect(")");
        depth--;
        return n;
    }
    if (tok->kind == T_ID) {
        char *name = tok->s;
        if (T->id != TGT_TRIVM && name[0] == '_' && name[1] == '_' && name[2] == 't' &&
            (!strcmp(name, "__tmin") || !strcmp(name, "__tmax") || !strcmp(name, "__tmul") ||
             !strcmp(name, "__tshl") || !strcmp(name, "__tdot") || !strcmp(name, "__tsum") ||
             !strcmp(name, "__text") || !strcmp(name, "__tins")))
            error("ternary builtin on a binary target (use <tern.h>)", name);
        if (!strcmp(name, "__tmin")) { next(); return builtin_tritwise(100); }
        if (!strcmp(name, "__tmax")) { next(); return builtin_tritwise(101); }
        if (!strcmp(name, "__tmul")) { next(); return builtin_tritwise(102); }
        if (!strcmp(name, "__tshl")) { next(); return builtin_tritwise(103); }
        if (!strcmp(name, "__tdot")) { next(); return builtin_tritwise(107); }
        if (!strcmp(name, "__tsum")) {                 /* one operand */
            next();
            expect("(");
            struct node *a = assign_expr();
            expect(")");
            struct node *n = mk_node(N_BIN, ty_int);
            n->op = 106;
            n->a = a;
            n->b = mk_num(0);
            return n;
        }
        if ((!strcmp(name, "__func__") || !strcmp(name, "__FUNCTION__")) && cur_func) {
            long buf[128];                        /* the function's name (C99 6.4.2.2) */
            int len = 0;
            for (char *c = cur_func; *c && len < 127; c++) buf[len++] = *c;
            next();
            n = mk_node(N_STR, array_of(ty_char, len + 1));
            n->strid = new_string(buf, len);
            return n;
        }
        if (!strcmp(name, "__builtin_va_first")) {  /* a variadic function's first unnamed argument */
            next();
            expect("(");
            expect(")");
            struct sym *s = add_sym(intern(".va_first"), S_LOCAL, ty_char);
            s->off = tgt_va_first();
            struct node *v = mk_node(N_VAR, ty_char);
            v->sym = s;
            n = mk_node(N_ADDR, ptr_to(ty_char));
            n->a = v;
            return n;
        }
        if (!strcmp(name, "__text")) { next(); return builtin_field(104); }
        if (!strcmp(name, "__tins")) { next(); return builtin_field(105); }
        struct sym *s = find_sym(name);
        next();
        if (!s) {
            if (is("(")) {
                /* C89's implicit int: allowed, but said - a module that called
                 * a kernel function that does not exist (kstrncmp) built
                 * clean and failed only at insmod */
                warning("implicit declaration of function", name);
                s = add_global(name, S_FUNC, func_type(ty_int));
                s->ty->oldstyle = 1;
                s->isextern = 1;
            } else {
                error("undeclared identifier", name);
                return mk_num(0);
            }
        }
        if (s->kind == S_ENUMC) return mk_num(s->val);
        if (s->kind == S_TYPEDEF) { error("unexpected type name", name); return mk_num(0); }
        s->used = 1;
        n = mk_node(N_VAR, s->ty);
        n->sym = s;
        return n;
    }
    error("expected expression before", tok->kind == T_EOF ? "end of file" : tok->s);
    next();
    return mk_num(0);
}

/* a fresh unnamed local of type t (for rewrites that need a temp) */
static int nhidden;
static struct node *hidden_local(struct type *t)
{
    char buf[32];
    snprintf(buf, sizeof buf, ".h%d", nhidden++);
    long off = be_frame_slot(t->size);
    struct sym *s = add_sym(intern(buf), S_LOCAL, t);
    s->off = off;
    struct node *n = mk_node(N_VAR, t);
    n->sym = s;
    return n;
}

static struct node *mk_deref(struct node *p)
{
    struct type *t = decay(p->ty);
    if (t->kind != TY_PTR) { error("dereferencing a non-pointer", 0); return p; }
    if (t->base->kind == TY_VOID) error("dereferencing void *", 0);
    if (t->base->kind == TY_FUNC) return p;      /* *fp is fp */
    struct node *n = mk_node(N_DEREF, t->base);
    n->a = p;
    return n;
}

static struct node *mk_member(struct node *s, char *name)
{
    if (s->ty->kind != TY_STRUCT) { error("member access on a non-struct", name); return s; }
    if (!s->ty->complete) { error("incomplete struct", s->ty->tag); return s; }
    struct member *m = find_member(s->ty, name);
    if (!m) { error("no such member", name); return s; }
    struct node *n = mk_node(N_MEMBER, m->ty);
    n->a = s;
    n->val = m->off;
    return n;
}

static struct node *postfix_ops(struct node *n);

static struct node *postfix(void) { return postfix_ops(primary()); }

static struct node *postfix_ops(struct node *n)
{
    for (;;) {
        if (accept("[")) {
            struct node *i = expr();
            expect("]");
            n = mk_deref(mk_bin(OP_ADD, n, i));
            continue;
        }
        if (accept("(")) { n = call_args(n); continue; }
        if (accept(".")) {
            if (tok->kind != T_ID) error("expected member name", 0);
            n = mk_member(n, tok->s);
            next();
            continue;
        }
        if (accept("->")) {
            if (tok->kind != T_ID) error("expected member name", 0);
            n = mk_member(mk_deref(n), tok->s);
            next();
            continue;
        }
        if (is("++") || is("--")) {
            int inc = is("++");
            next();
            need_lvalue(n);
            struct node *p = mk_node(N_POSTINC, n->ty);
            p->a = n;
            p->val = is_ptr(n->ty) ? elem_size(n->ty) : 1;
            if (!inc) p->val = -p->val;
            n = p;
            continue;
        }
        return n;
    }
}

int is_typename(void)
{
    if (tok->kind != T_ID) return 0;
    char *s = tok->s;
    if (!strcmp(s, "int") || !strcmp(s, "char") || !strcmp(s, "long") ||
        !strcmp(s, "short") || !strcmp(s, "void") || !strcmp(s, "struct") ||
        !strcmp(s, "enum") || !strcmp(s, "unsigned") || !strcmp(s, "signed") ||
        !strcmp(s, "const") || !strcmp(s, "volatile") || !strcmp(s, "static") ||
        !strcmp(s, "extern") || !strcmp(s, "typedef") || !strcmp(s, "register") ||
        !strcmp(s, "inline") || !strcmp(s, "auto") || !strcmp(s, "union") ||
        !strcmp(s, "_Bool") || !strcmp(s, "__uint8") || !strcmp(s, "__uint16") ||
        !strcmp(s, "restrict") || !strcmp(s, "__restrict") ||
        !strcmp(s, "float") || !strcmp(s, "double"))
        return 1;
    struct sym *y = find_sym(s);
    return y && y->kind == S_TYPEDEF;
}

static struct node *unary(void);

/* sizeof: an int on trivm (its size_t is long, which is int there),
 * unsigned long on the binary targets */
static struct node *mk_size(long size)
{
    struct node *n = mk_num(size);
    if (T->id != TGT_TRIVM) n->ty = tgt_ctype(CT_ULONG);
    return n;
}

/* -c and ~c of a constant on a binary target, exactly */
static struct node *fold_unary(int kind, struct node *n, struct type *rt)
{
    struct cval z, x, r, one;
    cv_set(&z, 0);
    num_cval(n, &x);
    tgt_convert(&x, n->ty, rt);
    tgt_fold(OP_SUB, &z, &x, rt, &r);
    if (kind == N_TNOT) {
        cv_set(&one, 1);
        x.lo = r.lo;
        x.hi = r.hi;
        tgt_fold(OP_SUB, &x, &one, rt, &r);
    }
    return mk_numcv(&r, rt);
}

static struct node *cast_expr(void)
{
    if (is("(")) {
        struct tok *p = peek();
        if (p->kind == T_ID) {
            /* is the token after '(' a type name? */
            struct tok *save = tok;
            tok = p;
            int t = is_typename();
            tok = save;
            if (t) {
                next();
                struct type *ty = abstract_type();
                expect(")");
                if (is("{")) return postfix_ops(compound_literal(ty));
                return mk_cast(cast_expr(), ty);
            }
        }
    }
    return unary();
}

static struct node *unary(void)
{
    struct node *n;
    if (is("++") || is("--")) {
        int inc = is("++");
        next();
        n = unary();
        need_lvalue(n);
        struct node *p = mk_node(N_PREINC, n->ty);
        p->a = n;
        p->val = is_ptr(n->ty) ? elem_size(n->ty) : 1;
        if (!inc) p->val = -p->val;
        return p;
    }
    if (accept("&")) {
        n = cast_expr();
        if (n->kind == N_VAR && n->ty->kind == TY_FUNC) { struct node *a = mk_node(N_ADDR, ptr_to(n->ty)); a->a = n; return a; }
        need_lvalue(n);
        struct node *a = mk_node(N_ADDR, ptr_to(n->ty));
        a->a = n;
        return a;
    }
    if (accept("*")) return mk_deref(cast_expr());
    if (accept("+")) return cast_expr();
    if (accept("-")) {
        n = cast_expr();
        if (is_flt(n->ty)) {
            if (n->kind == N_FNUM) {
                long lo, hi;
                tgt_fneg(n, &lo, &hi);
                return mk_fnum(lo, hi, n->ty);
            }
            struct node *m = mk_node(N_NEG, n->ty);
            m->a = n;
            return m;
        }
        struct type *rt = is_int(n->ty) ? promote(n->ty) : ty_int;
        if (n->kind == N_NUM && T->id != TGT_TRIVM && is_int(n->ty)) return fold_unary(N_NEG, n, rt);
        if (n->kind == N_NUM && !n->big && !rt->wide) { struct node *c = mk_num(wrap_const(-n->val, rt)); c->ty = rt; return c; }
        struct node *m = mk_node(N_NEG, rt);
        m->a = n;
        return m;
    }
    if (accept("~")) {
        n = cast_expr();
        if (is_flt(n->ty)) error("~ on a floating-point value", 0);
        struct type *rt = is_int(n->ty) ? promote(n->ty) : ty_int;
        if (n->kind == N_NUM && T->id != TGT_TRIVM && is_int(n->ty)) return fold_unary(N_TNOT, n, rt);
        if (n->kind == N_NUM && !n->big && !rt->wide) { struct node *c = mk_num(wrap_const(-n->val - 1, rt)); c->ty = rt; return c; }
        struct node *m = mk_node(N_TNOT, rt);
        m->a = n;
        return m;
    }
    if (accept("!")) {
        n = cast_expr();
        if (n->kind == N_NUM) return mk_num(!n->val);
        if (n->kind == N_FNUM) return mk_num(tgt_fiszero(n));
        struct node *m = mk_node(N_NOT, ty_int);
        m->a = n;
        return m;
    }
    if (tok->kind == T_ID && !strcmp(tok->s, "sizeof")) {
        next();
        if (is("(")) {
            struct tok *p = peek();
            struct tok *save = tok;
            tok = p;
            int t = is_typename();
            tok = save;
            if (t) {
                next();
                struct type *ty = abstract_type();
                expect(")");
                return mk_size(ty->size);
            }
        }
        n = unary();
        return mk_size(n->ty->size);
    }
    return postfix();
}

static int binop_prec(int *op)
{
    if (tok->kind != T_PUNCT) return -1;
    char *s = tok->s;
    if (!strcmp(s, "*")) { *op = OP_MUL; return 10; }
    if (!strcmp(s, "/")) { *op = OP_DIV; return 10; }
    if (!strcmp(s, "%")) { *op = OP_MOD; return 10; }
    if (!strcmp(s, "+")) { *op = OP_ADD; return 9; }
    if (!strcmp(s, "-")) { *op = OP_SUB; return 9; }
    if (!strcmp(s, "<<")) { *op = OP_SHL; return 8; }
    if (!strcmp(s, ">>")) { *op = OP_SHR; return 8; }
    if (!strcmp(s, "<")) { *op = OP_LT; return 7; }
    if (!strcmp(s, "<=")) { *op = OP_LE; return 7; }
    if (!strcmp(s, ">")) { *op = OP_GT; return 7; }
    if (!strcmp(s, ">=")) { *op = OP_GE; return 7; }
    if (!strcmp(s, "==")) { *op = OP_EQ; return 6; }
    if (!strcmp(s, "!=")) { *op = OP_NE; return 6; }
    if (!strcmp(s, "&")) { *op = OP_AND; return 5; }
    if (!strcmp(s, "^")) { *op = OP_XOR; return 4; }
    if (!strcmp(s, "|")) { *op = OP_OR; return 3; }
    if (!strcmp(s, "&&")) { *op = -1; return 2; }
    if (!strcmp(s, "||")) { *op = -2; return 1; }
    return -1;
}

static struct node *binary(int minprec)
{
    struct node *a = cast_expr();
    for (;;) {
        int op;
        int p = binop_prec(&op);
        if (p < minprec) return a;
        next();
        struct node *b = binary(p + 1);
        if (op == -1 || op == -2) {
            struct node *n = mk_node(op == -1 ? N_LAND : N_LOR, ty_int);
            n->a = a;
            n->b = b;
            a = n;
        } else a = mk_bin(op, a, b);
    }
}

struct node *cond_expr(void)
{
    struct node *c = binary(1);
    if (!accept("?")) return c;
    struct node *a = expr();
    expect(":");
    struct node *b = cond_expr();
    struct type *t = decay(a->ty);
    if (!is_ptr(t) && is_ptr(decay(b->ty))) t = decay(b->ty);
    if (a->ty->kind == TY_VOID) t = ty_void;
    if ((is_flt(a->ty) || is_flt(b->ty)) && is_arith(a->ty) && is_arith(b->ty)) {
        t = (is_dbl(a->ty) || is_dbl(b->ty)) ? ty_double : ty_float;
        if (a->ty != t) a = mk_cast(a, t);
        if (b->ty != t) b = mk_cast(b, t);
    } else if (is_int(a->ty) && is_int(b->ty) && a->ty != b->ty) {
        /* C11 6.5.15: the usual arithmetic conversions (n ? 1 : 2*i64
         * is a long long, and so is its int branch) */
        t = arith_conv(a->ty, b->ty);
        if (a->ty != t) a = mk_cast(a, t);
        if (b->ty != t) b = mk_cast(b, t);
    }
    struct node *n = mk_node(N_COND, t);
    n->a = c;
    n->b = a;
    n->c = b;
    return n;
}

static int assign_op(int *op)
{
    if (tok->kind != T_PUNCT) return 0;
    char *s = tok->s;
    if (!strcmp(s, "=")) { *op = 0; return 1; }
    if (!strcmp(s, "+=")) { *op = OP_ADD; return 1; }
    if (!strcmp(s, "-=")) { *op = OP_SUB; return 1; }
    if (!strcmp(s, "*=")) { *op = OP_MUL; return 1; }
    if (!strcmp(s, "/=")) { *op = OP_DIV; return 1; }
    if (!strcmp(s, "%=")) { *op = OP_MOD; return 1; }
    if (!strcmp(s, "<<=")) { *op = OP_SHL; return 1; }
    if (!strcmp(s, ">>=")) { *op = OP_SHR; return 1; }
    if (!strcmp(s, "&=")) { *op = OP_AND; return 1; }
    if (!strcmp(s, "|=")) { *op = OP_OR; return 1; }
    if (!strcmp(s, "^=")) { *op = OP_XOR; return 1; }
    return 0;
}

struct node *assign_expr(void)
{
    struct node *a = cond_expr();
    int op;
    if (!assign_op(&op)) return a;
    next();
    struct node *b = assign_expr();
    need_lvalue(a);
    if (a->ty->kind == TY_ARRAY) error("assignment to an array", 0);
    if ((is_flt(a->ty) || is_flt(b->ty) || (b->ty->wide && !a->ty->wide && !is_ptr(a->ty))) && op != 0) {
        /* a op= b with floating point, or a 64-bit b and a narrower a:
         * a = (type of a)(a op b), the lvalue's address taken once
         * through a hidden local (u32 += i64 added b's address) */
        struct node *lv = a, *pre = 0;
        if (a->kind != N_VAR) {
            struct node *p = hidden_local(ptr_to(a->ty));
            struct node *ad = mk_node(N_ADDR, ptr_to(a->ty));
            ad->a = a;
            pre = mk_node(N_ASSIGN, p->ty);
            pre->a = p;
            pre->b = ad;
            lv = mk_deref(p);
        }
        struct node *v = mk_bin(op, lv, b);
        struct node *n = mk_node(N_ASSIGN, a->ty);
        n->a = lv;
        n->b = v->ty != a->ty ? mk_cast(v, a->ty) : v;
        if (!pre) return n;
        struct node *c = mk_node(N_COMMA, a->ty);
        c->a = pre;
        c->b = n;
        return c;
    }
    if (op == 0) {
        if ((is_flt(a->ty) || is_flt(b->ty)) && a->ty != b->ty) {
            if (!is_arith(a->ty) || !is_arith(b->ty)) error("incompatible floating-point assignment", 0);
            else b = mk_cast(b, a->ty);
        }
        if ((a->ty->kind == TY_STRUCT) != (b->ty->kind == TY_STRUCT))
            error("incompatible struct assignment", 0);
        struct node *n = mk_node(N_ASSIGN, a->ty);
        n->a = a;
        n->b = b;
        return n;
    }
    if ((op == OP_ADD || op == OP_SUB) && is_ptr(a->ty)) {
        long sz = elem_size(a->ty);
        if (b->ty->wide) b = mk_cast(b, ty_int);          /* p += (long long)n */
        if (sz != 1) b = mk_bin(OP_MUL, index_int(b), mk_num(sz));
    }
    struct node *n = mk_node(N_OPASSIGN, a->ty);
    n->op = op;
    n->a = a;
    n->b = b;
    return n;
}

struct node *expr(void)
{
    struct node *a = assign_expr();
    while (accept(",")) {
        struct node *n = mk_node(N_COMMA, ty_int);
        n->a = a;
        n->b = assign_expr();
        n->ty = n->b->ty;
        a = n;
    }
    return a;
}
