/* call.c - the x86-64 back end: calls, assignments, ++ and --
 * (riscv64's call.c translated; docs/PORT-X86-64.md §2).
 *
 * Calls follow the System V AMD64 psABI for integers: arguments in
 * 8-byte slots, the first six in rdi, rsi, rdx, rcx, r8, r9 and the
 * rest on the stack at 0(rsp), 8(rsp), ...; a struct of up to 8 bytes
 * takes one slot, up to 16 two, a larger one is passed as the
 * address of a copy the caller makes; a float or double travels as
 * its bit pattern in those registers. A struct result of up to 16
 * bytes comes back in rax:rdx, a larger one through a hidden first
 * argument. Variadic arguments are passed like named ones. Every
 * argument is evaluated into a spill slot first (right to left),
 * then the registers and the stack slots are loaded, so nested calls
 * never disturb them.
 */
#include "../trc.h"
#include "x86_64.h"

static int argreg[6] = { RDI, RSI, RDX, RCX, R8R, R9R };

static long slots_of(struct type *t)
{
    if (t->kind == TY_STRUCT) return t->size > 16 ? 1 : t->size > 8 ? 2 : 1;
    return 1;
}

/* argument slot k gets the 8 bytes at off(base) */
static void to_slot(long k, long off, int base)
{
    if (k < 6) { x_ldq(argreg[k], off, base); return; }
    x_ldq(XT0, off, base);
    x_stq(XT0, 8 * (k - 6), XRSP);
}

void x_call(struct node *n)
{
    struct node *args[64], *f = n->a;
    int nargs = 0, base = x_depth, direct = f->kind == N_VAR && f->sym->kind == S_FUNC;
    long k = 0, sret = 0, rsize = n->ty->kind == TY_STRUCT ? n->ty->size : 0;
    for (struct node *a = n->args; a; a = a->next) {
        if (nargs >= 64) fatal("too many arguments", 0);
        args[nargs++] = a;
    }
    if (!direct) {                                  /* the function's address first */
        x_expr(f);
        x_push(RAX);
    }
    for (int i = nargs - 1; i >= 0; i--) {
        struct node *a = args[i];
        if (a->ty->kind == TY_STRUCT) {             /* a copy, 8-aligned: its words are read */
            long tmp = x_temp(a->ty->size > 16 ? a->ty->size : 16);
            x_addr(a);
            x_lea(RCX, RBP, tmp);
            x_copy(a->ty->size, x_align(a->ty));
        } else x_expr(a);
        x_push(RAX);
    }
    if (rsize > 16) {                               /* the hidden result pointer: slot 0 */
        sret = x_temp(rsize);
        x_lea(RDI, RBP, sret);
        k = 1;
    }
    for (int i = 0; i < nargs; i++) {
        struct type *t = args[i]->ty;
        long off = x_spill_slot(base + (direct ? 0 : 1) + (nargs - 1 - i));
        if (t->kind == TY_STRUCT && t->size <= 16) {
            x_ldq(XT1, off, RBP);                   /* the copy's address */
            to_slot(k, 0, XT1);
            if (t->size > 8) to_slot(k + 1, 8, XT1);
        } else to_slot(k, off, RBP);
        k += slots_of(t);
    }
    if (k > 6) x_note_out(8 * (k - 6));
    if (direct) {
        f->sym->used = 1;
        emit("CALL %s", f->sym->asmname);
    } else {
        x_ldq(XT0, x_spill_slot(base), RBP);
        emit("CALL %s", xr(XT0));
    }
    x_depth = base;
    if (sret) x_lea(RAX, RBP, sret);
    else if (rsize) {                               /* rax:rdx into a temporary */
        long tmp = x_temp(16);
        x_stq(RAX, tmp, RBP);
        x_stq(RDX, tmp + 8, RBP);
        x_lea(RAX, RBP, tmp);
    }
}

/* ---- assignment ---- */

/* store rax into the scalar variable v */
static void store_var(struct node *v)
{
    struct sym *s = v->sym;
    if (s->reg) { x_mov(s->reg, RAX); return; }
    if (s->kind == S_LOCAL) { x_stmem(RAX, v->ty, s->off, RBP); return; }
    s->used = 1;
    emit("LA %s, %s", xr(XT0), s->asmname);
    x_stmem(RAX, v->ty, 0, XT0);
}

static int scalar_var(struct node *n) { return n->kind == N_VAR && !x_is_aggr(n->ty); }

void x_assign(struct node *n)
{
    struct node *a = n->a, *b = n->b;
    if (a->ty->kind == TY_STRUCT) {
        x_expr(b);
        x_push(RAX);
        x_addr(a);
        emit("MOVQ %s, %s", xr(RCX), xr(RAX));
        x_pop(RAX);
        x_copy(a->ty->size, x_align(a->ty));
        return;
    }
    if (scalar_var(a)) {
        x_expr(b);
        x_conv(RAX, a->ty, decay(b->ty));
        store_var(a);
        return;
    }
    x_addr(a);
    if (x_simple(b)) {
        emit("MOVQ %s, %s", xr(RCX), xr(RAX));
        x_simple_into(b, RAX);
    } else {
        x_push(RAX);
        x_expr(b);
        x_pop(RCX);
    }
    x_conv(RAX, a->ty, decay(b->ty));
    x_stmem(RAX, a->ty, 0, RCX);
}

/* the type a op= b computes in */
static struct type *op_type(struct node *n)
{
    struct type *ta = n->a->ty;
    if (ta->kind == TY_PTR) return ta;
    if (n->op == OP_SHL || n->op == OP_SHR) return promote(ta);
    return arith_conv(ta, decay(n->b->ty));
}

void x_opassign(struct node *n)
{
    struct node *a = n->a;
    struct type *ot = op_type(n);
    if (scalar_var(a)) {
        x_simple_into(a, RAX);
        x_conv(RAX, ot, a->ty);
        x_binop(n->op, ot, x_uns(ot), n->b);
        x_conv(RAX, a->ty, ot);
        store_var(a);
        return;
    }
    x_addr(a);
    x_push(RAX);
    x_ldmem(RAX, a->ty, 0, RAX);
    x_conv(RAX, ot, a->ty);
    x_binop(n->op, ot, x_uns(ot), n->b);
    x_conv(RAX, a->ty, ot);
    x_pop(RCX);
    x_stmem(RAX, a->ty, 0, RCX);
}

/* ++ and --: post = the value is the old one; want = it is used. The
 * old value waits in rsi (nothing is evaluated in between); a memory
 * operand's address waits in r11 */
void x_incdec(struct node *n, int post, int want)
{
    struct node *a = n->a;
    struct type *t = a->ty;
    int w = x_size(t) == 4;
    if (scalar_var(a)) x_simple_into(a, RAX);
    else {
        x_addr(a);
        emit("MOVQ %s, %s", xr(XT1), xr(RAX));
        x_ldmem(RAX, t, 0, XT1);
    }
    if (post && want) emit("MOVQ %s, %s", xr(RSI), xr(RAX));
    if (is_flt(t)) x_fstep(t, n->val);
    else if (n->val == 1 || n->val == -1) emit("%s%s %s", n->val > 0 ? "INC" : "DEC", w ? "L" : "Q", xr(RAX));
    else emit("ADD%s %s, %ld", w ? "L" : "Q", xr(RAX), n->val);
    if (w && !is_flt(t)) emit("MOVSLQ %s, %s", xr(RAX), xr(RAX));
    if (x_size(t) < 4 && !is_flt(t)) x_conv(RAX, t, tgt_ctype(CT_INT));
    if (scalar_var(a)) store_var(a);
    else x_stmem(RAX, t, 0, XT1);
    if (post && want) emit("MOVQ %s, %s", xr(RAX), xr(RSI));
}
