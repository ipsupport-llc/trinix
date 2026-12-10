/* expr.c - the x86-64 back end: expressions and conditions
 * (riscv64's expr.c translated; docs/PORT-X86-64.md §2).
 *
 * x_expr leaves an expression's value in rax (a struct's address for
 * a struct); x_cond branches on one with CMPQ and a conditional
 * jump. Operands of a binary operator are converted to the
 * operation's type first (ops.c has the representation).
 */
#include "../trc.h"
#include "x86_64.h"
#include "../ir/ir.h"

int x_regof(struct node *n) { return n->kind == N_VAR && n->sym->kind == S_LOCAL ? n->sym->reg : 0; }

/* loadable into any register without touching another */
int x_simple(struct node *n) { return n->kind == N_NUM || n->kind == N_FNUM || n->kind == N_STR || n->kind == N_VAR; }

static void cnum(struct node *n, int r)
{
    struct cval c;
    num_cval(n, &c);
    if (x_size(n->ty) == 4) cv_wrap(&c, &c, 32, 0);   /* int and unsigned int: sign-extended */
    x_li(r, &c);
}

void x_simple_into(struct node *n, int r)
{
    if (n->kind == N_NUM) { cnum(n, r); return; }
    if (n->kind == N_FNUM) { x_fconst(n, r); return; }
    if (n->kind == N_STR) { emit("LA %s, .S%d", xr(r), n->strid); return; }
    struct sym *s = n->sym;
    if (s->kind == S_LOCAL) {
        if (s->reg) x_mov(r, s->reg);
        else if (x_is_aggr(n->ty)) x_lea(r, RBP, s->off);
        else x_ldmem(r, n->ty, s->off, RBP);
        return;
    }
    s->used = 1;
    emit("LA %s, %s", xr(r), s->asmname);
    if (!x_is_aggr(n->ty)) x_ldmem(r, n->ty, 0, r);
}

void x_addr(struct node *n)
{
    switch (n->kind) {
    case N_VAR:
        if (n->sym->reg) error("internal: address of a register variable", n->sym->name);
        if (n->sym->kind == S_LOCAL) x_lea(RAX, RBP, n->sym->off);
        else { n->sym->used = 1; emit("LA %s, %s", xr(RAX), n->sym->asmname); }
        return;
    case N_DEREF: x_expr(n->a); return;
    case N_MEMBER:
        x_addr(n->a);
        if (n->val) x_lea(RAX, RAX, n->val);
        return;
    case N_STR: emit("LA %s, .S%d", xr(RAX), n->strid); return;
    }
    if (n->ty->kind == TY_STRUCT) { x_expr(n); return; }
    error("cannot take the address of this expression", 0);
}

static void load(struct type *t, long off)
{
    if (!x_is_aggr(t)) x_ldmem(RAX, t, off, RAX);
    else if (off) x_lea(RAX, RAX, off);
}

static void bin(struct node *n)
{
    struct type *ot = n->ty;
    int uns;
    if (n->op >= 100) { error("ternary builtin on a binary target (use <tern.h>)", 0); return; }
    if (is_flt(n->a->ty) || is_flt(n->b->ty)) {
        x_expr(n->a);
        x_fbin(n->op, decay(n->a->ty), n->b);
        return;
    }
    if (n->op >= OP_EQ && n->op <= OP_GE) x_cmp_operands(n, &ot);
    else if (n->op == OP_SHL || n->op == OP_SHR) ot = n->ty;
    uns = x_uns(ot);
    x_expr(n->a);
    x_conv(RAX, ot, decay(n->a->ty));
    x_binop(n->op, ot, uns, n->b);
}

/* branch to label when n is true (jump_if) or false */
void x_cond(struct node *n, int target, int jump_if)
{
    if (ir_on) { ir_cond(n, target, jump_if); return; }
    int skip;
    struct cval c;
    switch (n->kind) {
    case N_NUM:
        num_cval(n, &c);
        if ((!cv_iszero(&c)) == jump_if) emit_jump(target);
        return;
    case N_NOT: x_cond(n->a, target, !jump_if); return;
    case N_LAND:
        if (!jump_if) { x_cond(n->a, target, 0); x_cond(n->b, target, 0); return; }
        skip = new_label();
        x_cond(n->a, skip, 0);
        x_cond(n->b, target, 1);
        label(skip);
        return;
    case N_LOR:
        if (jump_if) { x_cond(n->a, target, 1); x_cond(n->b, target, 1); return; }
        skip = new_label();
        x_cond(n->a, skip, 1);
        x_cond(n->b, target, 0);
        label(skip);
        return;
    case N_BIN:
        if (n->op >= OP_EQ && n->op <= OP_GE && !is_flt(n->a->ty) && !is_flt(n->b->ty)) {
            struct type *ot;
            long v;
            int op = n->op;
            x_cmp_operands(n, &ot);
            x_expr(n->a);
            x_conv(RAX, ot, decay(n->a->ty));
            if (n->b->kind == N_NUM && x_const_rep(n->b, ot, &v) && v >= -2147483648L && v <= 2147483647L)
                emit("CMPQ %s, %ld", xr(RAX), v);
            else if (x_simple(n->b)) {
                x_simple_into(n->b, RCX);
                x_conv(RCX, ot, decay(n->b->ty));
                emit("CMPQ %s, %s", xr(RAX), xr(RCX));
            } else {
                x_push(RAX);
                x_expr(n->b);
                x_conv(RAX, ot, decay(n->b->ty));
                emit("MOVQ %s, %s", xr(RCX), xr(RAX));
                x_pop(RAX);
                emit("CMPQ %s, %s", xr(RAX), xr(RCX));
            }
            if (!jump_if)
                op = op == OP_EQ ? OP_NE : op == OP_NE ? OP_EQ : op == OP_LT ? OP_GE :
                     op == OP_GE ? OP_LT : op == OP_GT ? OP_LE : OP_GT;
            int uns = x_uns(ot);
            emit("J%s .L%d", op == OP_EQ ? "E" : op == OP_NE ? "NE" :
                 op == OP_LT ? (uns ? "B" : "L") : op == OP_LE ? (uns ? "BE" : "LE") :
                 op == OP_GT ? (uns ? "A" : "G") : (uns ? "AE" : "GE"), target);
            return;
        }
        break;
    }
    if (is_flt(n->ty)) {                            /* x != 0.0: -0.0 false, NaN true */
        x_expr(n);
        x_ftruth(RAX, n->ty, 1);
        emit("TESTQ %s, %s", xr(RAX), xr(RAX));
        emit("%s .L%d", jump_if ? "JE" : "JNE", target);
        return;
    }
    if (x_regof(n)) {
        emit("TESTQ %s, %s", xr(x_regof(n)), xr(x_regof(n)));
        emit("%s .L%d", jump_if ? "JNE" : "JE", target);
        return;
    }
    x_expr(n);
    emit("TESTQ %s, %s", xr(RAX), xr(RAX));
    emit("%s .L%d", jump_if ? "JNE" : "JE", target);
}

void x_expr(struct node *n)
{
    if (ir_on) { ir_expr(n); return; }
    int l1, l2;
    switch (n->kind) {
    case N_NUM: case N_STR: case N_VAR:
        x_simple_into(n, RAX);
        return;
    case N_DEREF:
        if (n->a->kind == N_BIN && n->a->op == OP_ADD && n->a->b->kind == N_NUM && !n->a->b->big && is_ptr(n->a->ty)) {
            x_expr(n->a->a);                     /* p + c: the offset in the load */
            load(n->ty, n->a->b->val);
            return;
        }
        x_expr(n->a);
        load(n->ty, 0);
        return;
    case N_MEMBER:
        x_addr(n->a);
        load(n->ty, n->val);
        return;
    case N_ADDR:
        if (n->a->kind == N_VAR && n->a->ty->kind == TY_FUNC) { x_simple_into(n->a, RAX); return; }
        x_addr(n->a);
        return;
    case N_CAST:
        x_expr(n->a);
        x_conv(RAX, n->ty, decay(n->a->ty));
        return;
    case N_FNUM: x_fconst(n, RAX); return;
    case N_NEG:
        x_expr(n->a);
        if (is_flt(n->ty)) {
            x_conv(RAX, n->ty, n->a->ty);
            x_fneg(RAX, n->ty);
            return;
        }
        x_conv(RAX, n->ty, n->a->ty);
        emit("NEG%s %s", x_size(n->ty) == 4 ? "L" : "Q", xr(RAX));
        if (x_size(n->ty) == 4) emit("MOVSLQ %s, %s", xr(RAX), xr(RAX));
        return;
    case N_TNOT:
        x_expr(n->a);
        x_conv(RAX, n->ty, n->a->ty);
        emit("NOTQ %s", xr(RAX));
        return;
    case N_NOT:
        x_expr(n->a);
        if (is_flt(n->a->ty)) { x_ftruth(RAX, n->a->ty, 1); return; }
        emit("TESTQ %s, %s", xr(RAX), xr(RAX));
        x_setcc(RAX, "E");
        return;
    case N_LAND: case N_LOR:
        l1 = new_label();
        l2 = new_label();
        x_cond(n, l1, 0);
        emit("LI %s, 1", xr(RAX));
        emit_jump(l2);
        label(l1);
        emit("LI %s, 0", xr(RAX));
        label(l2);
        return;
    case N_BIN: bin(n); return;
    case N_COND:
        l1 = new_label();
        l2 = new_label();
        x_cond(n->a, l1, 0);
        x_expr(n->b);
        x_conv(RAX, n->ty, decay(n->b->ty));
        emit_jump(l2);
        label(l1);
        x_expr(n->c);
        x_conv(RAX, n->ty, decay(n->c->ty));
        label(l2);
        return;
    case N_ASSIGN: x_assign(n); return;
    case N_OPASSIGN: x_opassign(n); return;
    case N_PREINC: x_incdec(n, 0, 1); return;
    case N_POSTINC: x_incdec(n, 1, 1); return;
    case N_CALL: x_call(n); return;
    case N_COMMA:
        x_void(n->a);
        x_expr(n->b);
        return;
    }
    error("internal: unknown node", 0);
}

/* an expression whose value is not used */
void x_void(struct node *n)
{
    if (ir_on) { ir_void(n); return; }
    switch (n->kind) {
    case N_PREINC: case N_POSTINC: x_incdec(n, 0, 0); return;
    case N_COMMA: x_void(n->a); x_void(n->b); return;
    case N_CAST:
        if (n->ty->kind == TY_VOID) { x_void(n->a); return; }
        break;
    }
    x_expr(n);
}
