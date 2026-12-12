/* rv64_expr.c - the riscv64 back end: expressions and conditions.
 *
 * rv_expr leaves an expression's value in a0 (a struct's address for a
 * struct); rv_cond branches on one with a compare-and-branch. Operands
 * of a binary operator are converted to the operation's type first
 * (rv64_ops.c has the representation).
 */
#include "../trc.h"
#include "rv64.h"
#include "../ir/ir.h"

int rv_regof(struct node *n) { return n->kind == N_VAR && n->sym->kind == S_LOCAL ? n->sym->reg : 0; }

/* loadable into any register without touching another */
int rv_simple(struct node *n) { return n->kind == N_NUM || n->kind == N_FNUM || n->kind == N_STR || n->kind == N_VAR; }

static void cnum(struct node *n, int r)
{
    struct cval c;
    long v;
    num_cval(n, &c);
    if (rv_size(n->ty) == 4) cv_wrap(&c, &c, 32, 0);   /* int and unsigned int: sign-extended */
    if (cv_get(&c, &v) && v >= -2048 && v <= 2047) emit("ADDI %s, zero, %ld", rn(r), v);
    else rv_li(r, &c);
}

void rv_simple_into(struct node *n, int r)
{
    if (n->kind == N_NUM) { cnum(n, r); return; }
    if (n->kind == N_FNUM) { rv_fconst(n, r); return; }
    if (n->kind == N_STR) { emit("LA %s, .S%d", rn(r), n->strid); return; }
    struct sym *s = n->sym;
    if (s->kind == S_LOCAL) {
        if (s->reg) emit("MV %s, %s", rn(r), rn(s->reg));
        else if (rv_is_aggr(n->ty)) rv_addi(r, RS0, s->off);
        else rv_mem(rv_ld(n->ty), r, s->off, RS0);
        return;
    }
    s->used = 1;
    emit("LA %s, %s", rn(r), s->asmname);
    if (!rv_is_aggr(n->ty)) emit("%s %s, 0(%s)", rv_ld(n->ty), rn(r), rn(r));
}

void rv_addr(struct node *n)
{
    switch (n->kind) {
    case N_VAR:
        if (n->sym->reg) error("internal: address of a register variable", n->sym->name);
        if (n->sym->kind == S_LOCAL) rv_addi(RA0, RS0, n->sym->off);
        else { n->sym->used = 1; emit("LA a0, %s", n->sym->asmname); }
        return;
    case N_DEREF: rv_expr(n->a); return;
    case N_MEMBER:
        rv_addr(n->a);
        if (n->val) rv_addi(RA0, RA0, n->val);
        return;
    case N_STR: emit("LA a0, .S%d", n->strid); return;
    }
    if (n->ty->kind == TY_STRUCT) { rv_expr(n); return; }
    error("cannot take the address of this expression", 0);
}

static void load(struct type *t, long off)
{
    if (!rv_is_aggr(t)) rv_mem(rv_ld(t), RA0, off, RA0);
    else if (off) rv_addi(RA0, RA0, off);
}

static void bin(struct node *n)
{
    struct type *ot = n->ty;
    int uns;
    if (n->op >= 100) { error("ternary builtin on a binary target (use <tern.h>)", 0); return; }
    if (is_flt(n->a->ty) || is_flt(n->b->ty)) {      /* mk_bin made both the same type */
        rv_expr(n->a);
        rv_fbin(n->op, decay(n->a->ty), n->b);
        return;
    }
    if (n->op >= OP_EQ && n->op <= OP_GE) rv_cmp_operands(n, &ot);
    else if (n->op == OP_SHL || n->op == OP_SHR) ot = n->ty;
    uns = rv_uns(ot);
    if (rv_regof(n->a) && !rv_simple(n->b)) {
        /* a variable in a register on the left: the right side first (C
         * leaves the order open, and nothing it can do changes a register
         * variable defined), so the variable needs no temporary */
        rv_expr(n->b);
        if (n->op != OP_SHL && n->op != OP_SHR) rv_conv(RA0, ot, decay(n->b->ty));
        emit("MV a1, a0");
        rv_simple_into(n->a, RA0);
        rv_conv(RA0, ot, decay(n->a->ty));
        rv_binop_ab(n->op, ot, uns);
        return;
    }
    rv_expr(n->a);
    rv_conv(RA0, ot, decay(n->a->ty));
    rv_binop(n->op, ot, uns, n->b);
}

/* branch to label when n is true (jump_if) or false */
void rv_cond(struct node *n, int target, int jump_if)
{
    if (ir_on) { ir_cond(n, target, jump_if); return; }
    int skip;
    struct cval c;
    switch (n->kind) {
    case N_NUM:
        num_cval(n, &c);
        if ((!cv_iszero(&c)) == jump_if) emit_jump(target);
        return;
    case N_NOT: rv_cond(n->a, target, !jump_if); return;
    case N_LAND:
        if (!jump_if) { rv_cond(n->a, target, 0); rv_cond(n->b, target, 0); return; }
        skip = new_label();
        rv_cond(n->a, skip, 0);
        rv_cond(n->b, target, 1);
        label(skip);
        return;
    case N_LOR:
        if (jump_if) { rv_cond(n->a, target, 1); rv_cond(n->b, target, 1); return; }
        skip = new_label();
        rv_cond(n->a, skip, 1);
        rv_cond(n->b, target, 0);
        label(skip);
        return;
    case N_BIN:
        if (n->op >= OP_EQ && n->op <= OP_GE && !is_flt(n->a->ty) && !is_flt(n->b->ty)) {
            struct type *ot;
            long v;
            int op = n->op, rb = RA1;
            rv_cmp_operands(n, &ot);
            rv_expr(n->a);
            rv_conv(RA0, ot, decay(n->a->ty));
            if (n->b->kind == N_NUM && rv_const_rep(n->b, ot, &v) && v == 0) rb = RZERO;
            else if (rv_simple(n->b)) {
                rv_simple_into(n->b, RA1);
                rv_conv(RA1, ot, decay(n->b->ty));
            } else {
                rv_push(RA0);
                rv_expr(n->b);
                rv_conv(RA0, ot, decay(n->b->ty));
                emit("MV a1, a0");
                rv_pop(RA0);
            }
            if (!jump_if)
                op = op == OP_EQ ? OP_NE : op == OP_NE ? OP_EQ : op == OP_LT ? OP_GE :
                     op == OP_GE ? OP_LT : op == OP_GT ? OP_LE : OP_GT;
            char *u = rv_uns(ot) ? "U" : "";
            switch (op) {
            case OP_EQ: emit("BEQ a0, %s, .L%d", rn(rb), target); return;
            case OP_NE: emit("BNE a0, %s, .L%d", rn(rb), target); return;
            case OP_LT: emit("BLT%s a0, %s, .L%d", u, rn(rb), target); return;
            case OP_GE: emit("BGE%s a0, %s, .L%d", u, rn(rb), target); return;
            case OP_GT: emit("BLT%s %s, a0, .L%d", u, rn(rb), target); return;
            }
            emit("BGE%s %s, a0, .L%d", u, rn(rb), target);
            return;
        }
        break;
    }
    if (is_flt(n->ty)) {                            /* x != 0.0: -0.0 false, NaN true */
        rv_expr(n);
        rv_ftruth(RA0, n->ty, 1);
        emit("%s a0, .L%d", jump_if ? "BEQZ" : "BNEZ", target);
        return;
    }
    if (rv_regof(n)) {
        emit("%s %s, .L%d", jump_if ? "BNEZ" : "BEQZ", rn(rv_regof(n)), target);
        return;
    }
    rv_expr(n);
    emit("%s a0, .L%d", jump_if ? "BNEZ" : "BEQZ", target);
}

void rv_expr(struct node *n)
{
    if (ir_on) { ir_expr(n); return; }
    int l1, l2;
    switch (n->kind) {
    case N_NUM: case N_STR: case N_VAR:
        rv_simple_into(n, RA0);
        return;
    case N_DEREF:
        if (n->a->kind == N_BIN && n->a->op == OP_ADD && n->a->b->kind == N_NUM && !n->a->b->big &&
            n->a->b->val >= -2048 && n->a->b->val <= 2047 && is_ptr(n->a->ty)) {
            rv_expr(n->a->a);                     /* p + c: the offset in the load */
            load(n->ty, n->a->b->val);
            return;
        }
        rv_expr(n->a);
        load(n->ty, 0);
        return;
    case N_MEMBER:
        rv_addr(n->a);
        load(n->ty, n->val);
        return;
    case N_ADDR:
        if (n->a->kind == N_VAR && n->a->ty->kind == TY_FUNC) { rv_simple_into(n->a, RA0); return; }
        rv_addr(n->a);
        return;
    case N_CAST:
        rv_expr(n->a);
        rv_conv(RA0, n->ty, decay(n->a->ty));
        return;
    case N_FNUM: rv_fconst(n, RA0); return;
    case N_NEG:
        rv_expr(n->a);
        if (is_flt(n->ty)) {
            rv_conv(RA0, n->ty, n->a->ty);
            rv_fneg(RA0, n->ty);
            return;
        }
        rv_conv(RA0, n->ty, n->a->ty);
        emit("%s a0, a0", rv_size(n->ty) == 4 ? "NEGW" : "NEG");
        return;
    case N_TNOT:
        rv_expr(n->a);
        rv_conv(RA0, n->ty, n->a->ty);
        emit("NOT a0, a0");
        return;
    case N_NOT:
        rv_expr(n->a);
        if (is_flt(n->a->ty)) { rv_ftruth(RA0, n->a->ty, 1); return; }
        emit("SEQZ a0, a0");
        return;
    case N_LAND: case N_LOR:
        l1 = new_label();
        l2 = new_label();
        rv_cond(n, l1, 0);
        emit("ADDI a0, zero, 1");
        emit_jump(l2);
        label(l1);
        emit("ADDI a0, zero, 0");
        label(l2);
        return;
    case N_BIN: bin(n); return;
    case N_COND:
        l1 = new_label();
        l2 = new_label();
        rv_cond(n->a, l1, 0);
        rv_expr(n->b);
        rv_conv(RA0, n->ty, decay(n->b->ty));
        emit_jump(l2);
        label(l1);
        rv_expr(n->c);
        rv_conv(RA0, n->ty, decay(n->c->ty));
        label(l2);
        return;
    case N_ASSIGN: rv_assign(n); return;
    case N_OPASSIGN: rv_opassign(n); return;
    case N_PREINC: rv_incdec(n, 0, 1); return;
    case N_POSTINC: rv_incdec(n, 1, 1); return;
    case N_CALL: rv_call(n); return;
    case N_COMMA:
        rv_void(n->a);
        rv_expr(n->b);
        return;
    }
    error("internal: unknown node", 0);
}

/* an expression whose value is not used */
void rv_void(struct node *n)
{
    if (ir_on) { ir_void(n); return; }
    switch (n->kind) {
    case N_PREINC: case N_POSTINC: rv_incdec(n, 0, 0); return;
    case N_COMMA: rv_void(n->a); rv_void(n->b); return;
    case N_CAST:
        if (n->ty->kind == TY_VOID) { rv_void(n->a); return; }
        break;
    }
    rv_expr(n);
}
