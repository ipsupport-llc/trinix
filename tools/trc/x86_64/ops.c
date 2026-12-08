/* ops.c - the x86-64 back end: registers, memory operands, constants,
 * spills, conversions and the binary operators (riscv64's ops.c
 * translated; docs/PORT-X86-64.md §2).
 *
 * Representation of a value in a register (riscv64's): int and
 * unsigned int sign-extended from 32 bits, both of them; unsigned
 * char and unsigned short zero-extended; signed char and short
 * sign-extended; long, long long and pointers as they are; a float
 * its 32 bits zero-extended, a double all 64. A 32-bit operation
 * (the L forms) is followed by MOVSLQ to restore the representation;
 * the bitwise operations need none, as they commute with sign
 * extension. Comparisons are 64-bit CMPQ of the representations
 * (sign extension preserves both orders).
 */
#include "../trc.h"
#include "x86_64.h"

static char *names[16] = {
    "rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi",
    "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15"
};

char *xr(int r) { return names[r]; }

/* ---- types ---- */

int x_is_aggr(struct type *t) { return t->kind == TY_ARRAY || t->kind == TY_STRUCT || t->kind == TY_FUNC; }

/* the size and signedness a value of type t has in a register */
int x_size(struct type *t)
{
    if (t->kind == TY_PTR || x_is_aggr(t)) return 8;
    if (t->kind == TY_ENUM) return 4;
    return (int)t->size;
}

int x_uns(struct type *t) { return t->kind == TY_PTR || x_is_aggr(t) || ((t->kind == TY_INT || t->kind == TY_CHAR) && t->uns); }

/* ---- memory, moves, constants ---- */

/* load the value of type t at off(base) into r, extended as the
 * representation wants (a float's bits without extension) */
void x_ldmem(int r, struct type *t, long off, int base)
{
    char *op;
    if (is_flt(t)) op = t->size >= 8 ? "MOVQ" : "MOVL";
    else switch (x_size(t)) {
        case 1: op = x_uns(t) ? "MOVZBQ" : "MOVSBQ"; break;
        case 2: op = x_uns(t) ? "MOVZWQ" : "MOVSWQ"; break;
        case 4: op = "MOVSLQ"; break;
        default: op = "MOVQ";
        }
    emit("%s %s, %ld(%s)", op, xr(r), off, xr(base));
}

void x_stmem(int r, struct type *t, long off, int base)
{
    char *op;
    switch (x_size(t)) {
    case 1: op = "MOVB"; break;
    case 2: op = "MOVW"; break;
    case 4: op = "MOVL"; break;
    default: op = "MOVQ";
    }
    emit("%s %ld(%s), %s", op, off, xr(base), xr(r));
}

void x_ldq(int r, long off, int base) { emit("MOVQ %s, %ld(%s)", xr(r), off, xr(base)); }
void x_stq(int r, long off, int base) { emit("MOVQ %ld(%s), %s", off, xr(base), xr(r)); }

void x_lea(int rd, int base, long off) { emit("LEA %s, %ld(%s)", xr(rd), off, xr(base)); }
void x_mov(int rd, int rs) { if (rd != rs) emit("MOVQ %s, %s", xr(rd), xr(rs)); }

/* r = the 64-bit value c (tas's LI picks the encoding) */
void x_li(int r, struct cval *c)
{
    char buf[32];
    long v;
    if (cv_get(c, &v)) { emit("LI %s, %ld", xr(r), v); return; }
    cv_text(buf, c, 0);
    emit("LI %s, %s", xr(r), buf);
}

/* ---- spills: a slot per nesting depth, allocated as first used ---- */

int x_depth;
static long slots[256];
static int nslots;

void x_spill_reset(void) { x_depth = 0; nslots = 0; }

long x_spill_slot(int depth)
{
    if (depth >= 256) fatal("expression nested too deep", 0);
    while (nslots <= depth) slots[nslots++] = x_temp(8);
    return slots[depth];
}

void x_push(int r) { x_stq(r, x_spill_slot(x_depth++), RBP); }
void x_pop(int r) { x_ldq(r, x_spill_slot(--x_depth), RBP); }

/* ---- conversions ---- */

static void ext(int r, int shift, int uns)
{
    emit("SHLQ %s, %d", xr(r), shift);
    emit("%s %s, %d", uns ? "SHRQ" : "SARQ", xr(r), shift);
}

/* r = the flags' answer to cc, 0 or 1 */
void x_setcc(int r, char *ccname)
{
    emit("SET%s %s", ccname, xr(XT0));
    emit("MOVZBQ %s, %s", xr(r), xr(XT0));
}

/* convert the value in register r from type src to type dst */
void x_conv(int r, struct type *dst, struct type *src)
{
    if (!dst || !src) return;
    if (is_flt(dst) || is_flt(src)) { x_fconv(r, dst, src); return; }
    if (dst->kind == TY_VOID || dst->kind == TY_STRUCT || dst->kind == TY_ARRAY || dst->kind == TY_FUNC) return;
    int ds = x_size(dst), du = x_uns(dst), ss = x_size(src), su = x_uns(src);
    if (dst->kind == TY_INT && dst->ct == CT_BOOL) {
        if (!(src->kind == TY_INT && src->ct == CT_BOOL)) {
            emit("TESTQ %s, %s", xr(r), xr(r));
            x_setcc(r, "NE");
        }
        return;
    }
    if (ds == 8) {
        if (ss == 4 && su) emit("MOVL %s, %s", xr(r), xr(r));   /* zero the top half */
        return;
    }
    if (ds == 4) {
        if (ss == 8) emit("MOVSLQ %s, %s", xr(r), xr(r));
        return;
    }
    if (ds == 2) {
        if (ss > 2 || (ss == 2 && du != su) || (du && !su)) ext(r, 48, du);
        return;
    }
    if (ss > 1 || du != su) {
        if (du) emit("ANDQ %s, 255", xr(r));
        else ext(r, 56, 0);
    }
}

/* copy size bytes from the address in rax to the one in rcx, in
 * units the alignment allows; rax = rcx after it */
void x_copy(long size, long align)
{
    long u = 8;
    while (u > 1 && (align % u || size % u)) u = u / 2;
    char *op = u == 8 ? "MOVQ" : u == 4 ? "MOVL" : u == 2 ? "MOVW" : "MOVB";
    if (size / u <= 16) {
        for (long i = 0; i + u <= size; i += u) {
            emit("%s %s, %ld(%s)", op, xr(XT0), i, xr(RAX));
            emit("%s %ld(%s), %s", op, i, xr(RCX), xr(XT0));
        }
    } else {
        int l = new_label();
        emit("MOVQ %s, %s", xr(XT0), xr(RAX));
        emit("MOVQ %s, %s", xr(XT1), xr(RCX));
        emit("LEA %s, %ld(%s)", xr(RSI), size, xr(RAX));
        label(l);
        emit("%s %s, 0(%s)", op, xr(RDX), xr(XT0));
        emit("%s 0(%s), %s", op, xr(XT1), xr(RDX));
        emit("ADDQ %s, %ld", xr(XT0), u);
        emit("ADDQ %s, %ld", xr(XT1), u);
        emit("CMPQ %s, %s", xr(XT0), xr(RSI));
        emit("JB .L%d", l);
    }
    emit("MOVQ %s, %s", xr(RAX), xr(RCX));
}

/* ---- operators ---- */

/* the value of constant n converted to type ot, as a register holds
 * it; 0 when it is no constant or does not fit a host long */
int x_const_rep(struct node *n, struct type *ot, long *v)
{
    struct cval c;
    if (n->kind != N_NUM || !is_int(n->ty)) return 0;
    num_cval(n, &c);
    cv_wrap(&c, &c, x_size(ot) * 8, x_uns(ot));
    if (x_size(ot) == 4) cv_wrap(&c, &c, 32, 0);      /* sign-extended */
    return cv_get(&c, v);
}

/* the type both operands of comparison n convert to */
void x_cmp_operands(struct node *n, struct type **ot)
{
    struct type *a = decay(n->a->ty), *b = decay(n->b->ty);
    int wide = x_size(a) == 8 || x_size(b) == 8;
    int uns = n->uns || a->kind == TY_PTR || b->kind == TY_PTR;
    *ot = wide ? tgt_ctype(uns ? CT_ULONG : CT_LONG) : tgt_ctype(uns ? CT_UINT : CT_INT);
}

static int fits32(long v) { return v >= -2147483648L && v <= 2147483647L; }

/* rax = rax op b: rax holds the left operand in type ot already; for
 * a comparison the result is 0 or 1 (uns: unsigned order) */
void x_binop(int op, struct type *ot, int uns, struct node *b)
{
    int w = x_size(ot) == 4;
    long v;
    struct type *bt = decay(b->ty);
    char *sfx = w ? "L" : "Q";
    if (b->kind == N_NUM && x_const_rep(b, op == OP_SHL || op == OP_SHR ? bt : ot, &v)) {
        if (op == OP_SHL || op == OP_SHR) {
            if (v >= 0 && v < (w ? 32 : 64)) {
                emit("%s%s %s, %ld", op == OP_SHL ? "SHL" : uns ? "SHR" : "SAR", sfx, xr(RAX), v);
                if (w) emit("MOVSLQ %s, %s", xr(RAX), xr(RAX));
                return;
            }
        } else if (fits32(v) && (op == OP_ADD || op == OP_SUB || op == OP_AND || op == OP_OR || op == OP_XOR)) {
            char *nm = op == OP_ADD ? "ADD" : op == OP_SUB ? "SUB" : op == OP_AND ? "AND" : op == OP_OR ? "OR" : "XOR";
            if (op == OP_AND || op == OP_OR || op == OP_XOR) emit("%sQ %s, %ld", nm, xr(RAX), v);
            else {
                emit("%s%s %s, %ld", nm, sfx, xr(RAX), v);
                if (w) emit("MOVSLQ %s, %s", xr(RAX), xr(RAX));
            }
            return;
        } else if (op >= OP_EQ && op <= OP_GE && fits32(v)) {
            emit("CMPQ %s, %ld", xr(RAX), v);
            x_setcc(RAX, op == OP_EQ ? "E" : op == OP_NE ? "NE" :
                    op == OP_LT ? (uns ? "B" : "L") : op == OP_LE ? (uns ? "BE" : "LE") :
                    op == OP_GT ? (uns ? "A" : "G") : (uns ? "AE" : "GE"));
            return;
        }
    }
    if (x_simple(b)) {
        x_simple_into(b, RCX);
        if (op != OP_SHL && op != OP_SHR) x_conv(RCX, ot, bt);
    } else {
        x_push(RAX);
        x_expr(b);
        if (op != OP_SHL && op != OP_SHR) x_conv(RAX, ot, bt);
        emit("MOVQ %s, %s", xr(RCX), xr(RAX));
        x_pop(RAX);
    }
    switch (op) {
    case OP_EQ: case OP_NE: case OP_LT: case OP_LE: case OP_GT: case OP_GE:
        emit("CMPQ %s, %s", xr(RAX), xr(RCX));
        x_setcc(RAX, op == OP_EQ ? "E" : op == OP_NE ? "NE" :
                op == OP_LT ? (uns ? "B" : "L") : op == OP_LE ? (uns ? "BE" : "LE") :
                op == OP_GT ? (uns ? "A" : "G") : (uns ? "AE" : "GE"));
        return;
    case OP_ADD: emit("ADD%s %s, %s", sfx, xr(RAX), xr(RCX)); break;
    case OP_SUB: emit("SUB%s %s, %s", sfx, xr(RAX), xr(RCX)); break;
    case OP_MUL: emit("IMUL%s %s, %s", sfx, xr(RAX), xr(RCX)); break;
    case OP_DIV: case OP_MOD:
        if (w && uns) {                     /* the operands as 32-bit values */
            emit("MOVL %s, %s", xr(RAX), xr(RAX));
            emit("MOVL %s, %s", xr(RCX), xr(RCX));
        }
        if (uns) { emit("XORL %s, %s", xr(RDX), xr(RDX)); emit("DIVQ %s", xr(RCX)); }
        else { emit("CQO"); emit("IDIVQ %s", xr(RCX)); }
        if (op == OP_MOD) emit("MOVQ %s, %s", xr(RAX), xr(RDX));
        break;
    case OP_SHL: emit("SHL%s %s, cl", sfx, xr(RAX)); break;
    case OP_SHR: emit("%s%s %s, cl", uns ? "SHR" : "SAR", sfx, xr(RAX)); break;
    case OP_AND: emit("ANDQ %s, %s", xr(RAX), xr(RCX)); return;
    case OP_OR: emit("ORQ %s, %s", xr(RAX), xr(RCX)); return;
    case OP_XOR: emit("XORQ %s, %s", xr(RAX), xr(RCX)); return;
    }
    if (w) emit("MOVSLQ %s, %s", xr(RAX), xr(RAX));
}
