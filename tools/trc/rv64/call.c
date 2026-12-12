/* rv64_call.c - the riscv64 back end: calls, assignments, ++ and --.
 *
 * Calls follow the psABI (docs/TOOLCHAIN-RV64.md §3.2): arguments in
 * 8-byte slots, the first eight in a0..a7 and the rest on the stack at
 * 0(sp), 8(sp), ...; a struct of up to 8 bytes takes one slot, up to 16
 * two (possibly a7 and the stack), a larger one is passed as the address
 * of a copy the caller makes. A struct result of up to 16 bytes comes
 * back in a0:a1, a larger one through a hidden first argument. Variadic
 * arguments are passed like named ones. Every argument is evaluated
 * into a spill slot first (right to left), then the registers and the
 * stack slots are loaded, so nested calls never disturb them.
 */
#include "../trc.h"
#include "rv64.h"

static long slots_of(struct type *t)
{
    if (t->kind == TY_STRUCT) return t->size > 16 ? 1 : t->size > 8 ? 2 : 1;
    return 1;
}

/* argument slot k gets register r from spill slot (or memory) */
static void to_slot(long k, char *ld, long off, int base)
{
    if (k < 8) { rv_mem(ld, RA0 + (int)k, off, base); return; }
    rv_mem(ld, RT0, off, base);
    rv_mem("SD", RT0, 8 * (k - 8), RSP);
}

void rv_call(struct node *n)
{
    struct node *args[64], *f = n->a;
    int nargs = 0, base = rv_depth, direct = f->kind == N_VAR && f->sym->kind == S_FUNC;
    long k = 0, sret = 0, rsize = n->ty->kind == TY_STRUCT ? n->ty->size : 0;
    for (struct node *a = n->args; a; a = a->next) {
        if (nargs >= 64) fatal("too many arguments", 0);
        args[nargs++] = a;
    }
    if (!direct) {                                  /* the function's address first */
        rv_expr(f);
        rv_push_mem(RA0);
    }
    for (int i = nargs - 1; i >= 0; i--) {
        struct node *a = args[i];
        if (a->ty->kind == TY_STRUCT) {             /* a copy, 8-aligned: its words are read */
            long tmp = rv_temp(a->ty->size > 16 ? a->ty->size : 16);
            rv_addr(a);
            rv_addi(RA1, RS0, tmp);
            rv_copy(a->ty->size, rv_align(a->ty));
        } else rv_expr(a);
        rv_push_mem(RA0);
    }
    if (rsize > 16) {                               /* the hidden result pointer: slot 0 */
        sret = rv_temp(rsize);
        rv_addi(RA0, RS0, sret);
        k = 1;
    }
    for (int i = 0; i < nargs; i++) {
        struct type *t = args[i]->ty;
        long off = rv_spill_slot(base + (direct ? 0 : 1) + (nargs - 1 - i));
        if (t->kind == TY_STRUCT && t->size <= 16) {
            rv_mem("LD", RT1, off, RS0);           /* the copy's address */
            to_slot(k, "LD", 0, RT1);
            if (t->size > 8) to_slot(k + 1, "LD", 8, RT1);
        } else to_slot(k, "LD", off, RS0);
        k += slots_of(t);
    }
    if (k > 8) rv_note_out(8 * (k - 8));
    rv_call_saves();                                /* the caller's waiting temporaries */
    if (direct) {
        f->sym->used = 1;
        emit("CALL %s", f->sym->asmname);
    } else {
        rv_mem("LD", RT2, rv_spill_slot(base), RS0);
        emit("JALR ra, 0(t2)");
    }
    rv_call_restores();
    rv_depth = base;
    if (sret) rv_addi(RA0, RS0, sret);
    else if (rsize) {                               /* a0:a1 into a temporary */
        long tmp = rv_temp(16);
        rv_mem("SD", RA0, tmp, RS0);
        rv_mem("SD", RA1, tmp + 8, RS0);
        rv_addi(RA0, RS0, tmp);
    }
}

/* ---- assignment ---- */

/* store a0 into the scalar variable v */
static void store_var(struct node *v)
{
    struct sym *s = v->sym;
    if (s->reg) { emit("MV %s, a0", rn(s->reg)); return; }
    if (s->kind == S_LOCAL) { rv_mem(rv_st(v->ty), RA0, s->off, RS0); return; }
    s->used = 1;
    emit("LA t0, %s", s->asmname);
    emit("%s a0, 0(t0)", rv_st(v->ty));
}

static int scalar_var(struct node *n) { return n->kind == N_VAR && !rv_is_aggr(n->ty); }

void rv_assign(struct node *n)
{
    struct node *a = n->a, *b = n->b;
    if (a->ty->kind == TY_STRUCT) {
        rv_expr(b);
        rv_push(RA0);
        rv_addr(a);
        emit("MV a1, a0");
        rv_pop(RA0);
        rv_copy(a->ty->size, rv_align(a->ty));
        return;
    }
    if (scalar_var(a)) {
        rv_expr(b);
        rv_conv(RA0, a->ty, decay(b->ty));
        store_var(a);
        return;
    }
    rv_addr(a);
    if (rv_simple(b)) {
        emit("MV a1, a0");
        rv_simple_into(b, RA0);
    } else {
        rv_push(RA0);
        rv_expr(b);
        rv_pop(RA1);
    }
    rv_conv(RA0, a->ty, decay(b->ty));
    emit("%s a0, 0(a1)", rv_st(a->ty));
}

/* the type a op= b computes in */
static struct type *op_type(struct node *n)
{
    struct type *ta = n->a->ty;
    if (ta->kind == TY_PTR) return ta;
    if (n->op == OP_SHL || n->op == OP_SHR) return promote(ta);
    return arith_conv(ta, decay(n->b->ty));
}

void rv_opassign(struct node *n)
{
    struct node *a = n->a;
    struct type *ot = op_type(n);
    if (scalar_var(a)) {
        rv_simple_into(a, RA0);
        rv_conv(RA0, ot, a->ty);
        rv_binop(n->op, ot, rv_uns(ot), n->b);
        rv_conv(RA0, a->ty, ot);
        store_var(a);
        return;
    }
    rv_addr(a);
    rv_push(RA0);
    emit("%s a0, 0(a0)", rv_ld(a->ty));
    rv_conv(RA0, ot, a->ty);
    rv_binop(n->op, ot, rv_uns(ot), n->b);
    rv_conv(RA0, a->ty, ot);
    rv_pop(RA1);
    emit("%s a0, 0(a1)", rv_st(a->ty));
}

/* ++ and --: post = the value is the old one; want = it is used. The
 * old value waits in t2 (nothing is evaluated in between) */
void rv_incdec(struct node *n, int post, int want)
{
    struct node *a = n->a;
    struct type *t = a->ty;
    int w = rv_size(t) == 4;
    if (scalar_var(a)) rv_simple_into(a, RA0);
    else {
        rv_addr(a);
        emit("MV t1, a0");
        emit("%s a0, 0(t1)", rv_ld(t));
    }
    if (post && want) emit("MV t2, a0");
    if (is_flt(t)) rv_fstep(t, n->val);
    else if (n->val >= -2048 && n->val <= 2047) emit("ADDI%s a0, a0, %ld", w ? "W" : "", n->val);
    else {
        emit("LI t0, %ld", n->val);
        emit("ADD%s a0, a0, t0", w ? "W" : "");
    }
    if (rv_size(t) < 4 && !is_flt(t)) rv_conv(RA0, t, tgt_ctype(CT_INT));
    if (scalar_var(a)) store_var(a);
    else emit("%s a0, 0(t1)", rv_st(t));
    if (post && want) emit("MV a0, t2");
}
