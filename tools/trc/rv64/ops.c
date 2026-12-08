/* rv64_ops.c - the riscv64 back end: registers, memory operands,
 * constants, spills, conversions and the binary operators.
 *
 * Representation of a value in a register (the psABI's): int and
 * unsigned int sign-extended from 32 bits, both of them; unsigned char
 * and unsigned short zero-extended; signed char and short
 * sign-extended; long, long long and pointers as they are. An operation
 * on int or unsigned int uses the W forms (ADDW, DIVUW, SRLW, ...),
 * which keep that form; one on a 64-bit type the plain ones.
 */
#include "../trc.h"
#include "rv64.h"

static char *names[32] = {
    "zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0", "a1", "a2", "a3", "a4", "a5",
    "a6", "a7", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"
};

char *rn(int r) { return names[r]; }

static int fits12(long v) { return v >= -2048 && v <= 2047; }

/* OP r, off(base); an offset beyond 12 bits goes through t6 */
void rv_mem(char *op, int r, long off, int base)
{
    if (fits12(off)) { emit("%s %s, %ld(%s)", op, rn(r), off, rn(base)); return; }
    emit("LI t6, %ld", off);
    emit("ADD t6, t6, %s", rn(base));
    emit("%s %s, 0(t6)", op, rn(r));
}

/* rd = rs + v */
void rv_addi(int rd, int rs, long v)
{
    if (fits12(v)) { emit("ADDI %s, %s, %ld", rn(rd), rn(rs), v); return; }
    emit("LI t6, %ld", v);
    emit("ADD %s, %s, t6", rn(rd), rn(rs));
}

/* r = the 64-bit value c */
void rv_li(int r, struct cval *c)
{
    char buf[32];
    long v;
    if (cv_get(c, &v)) { emit("LI %s, %ld", rn(r), v); return; }
    cv_text(buf, c, 0);
    emit("LI %s, %s", rn(r), buf);
}

/* ---- temporaries: an operand waiting while the other is computed ----
 *
 * The first RV_TREGS of them wait in t3..t5, the rest in the frame's
 * spill slots, one per nesting depth, allocated as first used. A call
 * keeps the waiting registers in slots of their own around its CALL
 * (rv_call_saves/rv_call_restores): t registers are the callee's to
 * clobber. Before, every one went through memory, a store and a load
 * per binary operator whose right side was no variable or constant. */

#define RV_TREGS 3
int rv_depth;                       /* spill slots in use */
static long slots[256], tsave[RV_TREGS];
static int nslots, ntsave, treg;    /* treg: temporaries held in t3.. */
static char inreg[512];             /* each pending push: in a register? */
static int npush;

void rv_spill_reset(void) { rv_depth = 0; nslots = 0; ntsave = 0; treg = 0; npush = 0; }

long rv_spill_slot(int depth)
{
    if (depth >= 256) fatal("expression nested too deep", 0);
    while (nslots <= depth) slots[nslots++] = rv_temp(8);
    return slots[depth];
}

void rv_push(int r)
{
    if (npush >= 512) fatal("expression nested too deep", 0);
    if (treg < RV_TREGS) {
        emit("MV %s, %s", rn(RT3 + treg++), rn(r));
        inreg[npush++] = 1;
        return;
    }
    rv_mem("SD", r, rv_spill_slot(rv_depth++), RS0);
    inreg[npush++] = 0;
}

void rv_pop(int r)
{
    if (inreg[--npush]) { treg--; emit("MV %s, %s", rn(r), rn(RT3 + treg)); return; }
    rv_mem("LD", r, rv_spill_slot(--rv_depth), RS0);
}

/* a call's own arguments: always in spill slots, which rv_call reads
 * by depth and releases by resetting rv_depth */
void rv_push_mem(int r) { rv_mem("SD", r, rv_spill_slot(rv_depth++), RS0); }

void rv_call_saves(void)
{
    while (ntsave < treg) tsave[ntsave++] = rv_temp(8);
    for (int i = 0; i < treg; i++) rv_mem("SD", RT3 + i, tsave[i], RS0);
}

void rv_call_restores(void)
{
    for (int i = 0; i < treg; i++) rv_mem("LD", RT3 + i, tsave[i], RS0);
}

/* ---- types ---- */

int rv_is_aggr(struct type *t) { return t->kind == TY_ARRAY || t->kind == TY_STRUCT || t->kind == TY_FUNC; }

/* the size and signedness a value of type t has in a register */
int rv_size(struct type *t)
{
    if (t->kind == TY_PTR || rv_is_aggr(t)) return 8;
    if (t->kind == TY_ENUM) return 4;
    return (int)t->size;
}

int rv_uns(struct type *t) { return t->kind == TY_PTR || rv_is_aggr(t) || ((t->kind == TY_INT || t->kind == TY_CHAR) && t->uns); }

char *rv_ld(struct type *t)
{
    switch (rv_size(t)) {
    case 1: return rv_uns(t) ? "LBU" : "LB";
    case 2: return rv_uns(t) ? "LHU" : "LH";
    case 4: return "LW";
    }
    return "LD";
}

char *rv_st(struct type *t)
{
    switch (rv_size(t)) {
    case 1: return "SB";
    case 2: return "SH";
    case 4: return "SW";
    }
    return "SD";
}

static void ext(int r, int shift, int uns)
{
    emit("SLLI %s, %s, %d", rn(r), rn(r), shift);
    emit("%s %s, %s, %d", uns ? "SRLI" : "SRAI", rn(r), rn(r), shift);
}

/* convert the value in register r from type src to type dst */
void rv_conv(int r, struct type *dst, struct type *src)
{
    if (!dst || !src) return;
    if (is_flt(dst) || is_flt(src)) { rv_fconv(r, dst, src); return; }
    if (dst->kind == TY_VOID || dst->kind == TY_STRUCT || dst->kind == TY_ARRAY || dst->kind == TY_FUNC) return;
    int ds = rv_size(dst), du = rv_uns(dst), ss = rv_size(src), su = rv_uns(src);
    if (dst->kind == TY_INT && dst->ct == CT_BOOL) {
        if (!(src->kind == TY_INT && src->ct == CT_BOOL)) emit("SNEZ %s, %s", rn(r), rn(r));
        return;
    }
    if (ds == 8) {
        if (ss == 4 && su) ext(r, 32, 1);
        return;
    }
    if (ds == 4) {
        if (ss == 8) emit("ADDIW %s, %s, 0", rn(r), rn(r));
        return;
    }
    if (ds == 2) {
        if (ss > 2 || (ss == 2 && du != su) || (du && !su)) ext(r, 48, du);
        return;
    }
    if (ss > 1 || du != su) {
        if (du) emit("ANDI %s, %s, 255", rn(r), rn(r));
        else ext(r, 56, 0);
    }
}

/* copy size bytes from the address in a0 to the one in a1, in units the
 * alignment allows; a0 = a1 after it */
void rv_copy(long size, long align)
{
    long u = 8;
    while (u > 1 && (align % u || size % u)) u = u / 2;
    char *ld = u == 8 ? "LD" : u == 4 ? "LW" : u == 2 ? "LH" : "LB";
    char *st = u == 8 ? "SD" : u == 4 ? "SW" : u == 2 ? "SH" : "SB";
    if (size / u <= 16) {
        for (long i = 0; i + u <= size && i < 2047; i += u) {
            emit("%s t0, %ld(a0)", ld, i);
            emit("%s t0, %ld(a1)", st, i);
        }
    } else {
        int l = new_label();
        emit("MV t1, a0");
        emit("MV t2, a1");
        emit("LI t6, %ld", size);                 /* t3..t5 may hold an expression's temporaries */
        emit("ADD t6, t6, a0");
        label(l);
        emit("%s t0, 0(t1)", ld);
        emit("%s t0, 0(t2)", st);
        emit("ADDI t1, t1, %ld", u);
        emit("ADDI t2, t2, %ld", u);
        emit("BLTU t1, t6, .L%d", l);
    }
    emit("MV a0, a1");
}

/* ---- operators ---- */

/* the value of constant n converted to type ot, as a register holds
 * it; 0 when it is no constant or does not fit a host long */
int rv_const_rep(struct node *n, struct type *ot, long *v)
{
    struct cval c;
    if (n->kind != N_NUM || !is_int(n->ty)) return 0;
    num_cval(n, &c);
    cv_wrap(&c, &c, rv_size(ot) * 8, rv_uns(ot));
    if (rv_size(ot) == 4) cv_wrap(&c, &c, 32, 0);      /* sign-extended */
    return cv_get(&c, v);
}

/* the type both operands of comparison n convert to: 64 bits when
 * either is, else they compare as they are */
void rv_cmp_operands(struct node *n, struct type **ot)
{
    struct type *a = decay(n->a->ty), *b = decay(n->b->ty);
    int wide = rv_size(a) == 8 || rv_size(b) == 8;
    int uns = n->uns || a->kind == TY_PTR || b->kind == TY_PTR;
    *ot = wide ? tgt_ctype(uns ? CT_ULONG : CT_LONG) : tgt_ctype(uns ? CT_UINT : CT_INT);
}

static char *opname(int op, int w, int uns)
{
    switch (op) {
    case OP_ADD: return w ? "ADDW" : "ADD";
    case OP_SUB: return w ? "SUBW" : "SUB";
    case OP_MUL: return w ? "MULW" : "MUL";
    case OP_DIV: return uns ? (w ? "DIVUW" : "DIVU") : (w ? "DIVW" : "DIV");
    case OP_MOD: return uns ? (w ? "REMUW" : "REMU") : (w ? "REMW" : "REM");
    case OP_SHL: return w ? "SLLW" : "SLL";
    case OP_SHR: return uns ? (w ? "SRLW" : "SRL") : (w ? "SRAW" : "SRA");
    case OP_AND: return "AND";
    case OP_OR: return "OR";
    case OP_XOR: return "XOR";
    }
    return 0;
}

/* a0 = a0 op b: a0 holds the left operand in type ot already; for a
 * comparison the result is 0 or 1 (uns: unsigned order) */
/* a0 = a0 op v, v = 2^k: a shift or a mask, not MUL, DIV or REM. A
 * signed quotient rounds toward zero: a negative dividend first gets
 * v - 1 added (its sign spread to k ones, t0); a signed remainder is
 * what the quotient times v leaves */
/* k when v is 2^k (k < 63), else -1; by multiplication, as trc's own
 * source has no bit operations (tritwise on trivm) */
static int log2_exact(long v)
{
    long p = 1;
    int k = 0;
    while (p < v && k < 62) { p = p * 2; k++; }
    return p == v ? k : -1;
}

static void pow2(int op, int w, int uns, long v)
{
    int k = log2_exact(v), bits = w ? 32 : 64;
    char *W = w ? "W" : "";
    if (op == OP_MUL) { emit("SLLI%s a0, a0, %d", W, k); return; }
    if (uns) {
        if (op == OP_DIV) { emit("SRLI%s a0, a0, %d", W, k); return; }
        if (fits12(v - 1)) { emit("ANDI a0, a0, %ld", v - 1); return; }
        emit("SLLI a0, a0, %d", 64 - k);                         /* the low k bits, zero-extended */
        emit("SRLI a0, a0, %d", 64 - k);
        return;
    }
    emit("SRAI%s t0, a0, %d", W, bits - 1);
    emit("SRLI%s t0, t0, %d", W, bits - k);
    if (op == OP_DIV) {
        emit("ADD%s a0, a0, t0", W);
        emit("SRAI%s a0, a0, %d", W, k);
        return;
    }
    emit("ADD%s t0, a0, t0", W);
    emit("SRAI%s t0, t0, %d", W, k);
    emit("SLLI%s t0, t0, %d", W, k);
    emit("SUB%s a0, a0, t0", W);
}

void rv_binop(int op, struct type *ot, int uns, struct node *b)
{
    int w = rv_size(ot) == 4;
    long v;
    struct type *bt = decay(b->ty);
    if (b->kind == N_NUM && rv_const_rep(b, op == OP_SHL || op == OP_SHR ? bt : ot, &v)) {
        if (op == OP_SHL || op == OP_SHR) {
            if (v >= 0 && v < (w ? 32 : 64)) {
                emit("%s%s a0, a0, %ld", op == OP_SHL ? "SLLI" : uns ? "SRLI" : "SRAI", w ? "W" : "", v);
                return;
            }
        } else if ((op == OP_ADD || op == OP_AND || op == OP_OR || op == OP_XOR) && fits12(v)) {
            static char *in[] = {0, "ADDI", 0, 0, 0, 0, 0, 0, "ANDI", "ORI", "XORI"};
            emit("%s%s a0, a0, %ld", in[op], op == OP_ADD && w ? "W" : "", v);
            return;
        } else if (op == OP_SUB && fits12(-v)) {
            emit("ADDI%s a0, a0, %ld", w ? "W" : "", -v);
            return;
        } else if ((op == OP_EQ || op == OP_NE) && fits12(-v)) {
            if (v) emit("ADDI a0, a0, %ld", -v);
            emit("%s a0, a0", op == OP_EQ ? "SEQZ" : "SNEZ");
            return;
        } else if (op == OP_LT && fits12(v)) {
            emit("SLTI%s a0, a0, %ld", uns ? "U" : "", v);
            return;
        } else if ((op == OP_MUL || op == OP_DIV || op == OP_MOD) && v > 1 && log2_exact(v) > 0 &&
                   log2_exact(v) < (w ? 31 : 62)) {
            pow2(op, w, uns, v);
            return;
        }
    }
    if (rv_simple(b)) {
        rv_simple_into(b, RA1);
        if (op != OP_SHL && op != OP_SHR) rv_conv(RA1, ot, bt);
    } else {
        rv_push(RA0);
        rv_expr(b);
        if (op != OP_SHL && op != OP_SHR) rv_conv(RA0, ot, bt);
        emit("MV a1, a0");
        rv_pop(RA0);
    }
    rv_binop_ab(op, ot, uns);
}

/* a0 = a0 op a1, both already of type ot */
void rv_binop_ab(int op, struct type *ot, int uns)
{
    int w = rv_size(ot) == 4;
    char *sl = uns ? "SLTU" : "SLT";
    switch (op) {
    case OP_EQ: emit("XOR a0, a0, a1"); emit("SEQZ a0, a0"); return;
    case OP_NE: emit("XOR a0, a0, a1"); emit("SNEZ a0, a0"); return;
    case OP_LT: emit("%s a0, a0, a1", sl); return;
    case OP_GT: emit("%s a0, a1, a0", sl); return;
    case OP_LE: emit("%s a0, a1, a0", sl); emit("XORI a0, a0, 1"); return;
    case OP_GE: emit("%s a0, a0, a1", sl); emit("XORI a0, a0, 1"); return;
    }
    emit("%s a0, a0, a1", opname(op, w, uns));
}
