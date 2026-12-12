/* float.c - the x86-64 back end: float and double (riscv64's
 * float.c translated; docs/PORT-X86-64.md §2).
 *
 * A float or double value is its bit pattern in an integer register,
 * like any other scalar: a double all 64 bits, a float its 32 bits
 * zero-extended. Only the arithmetic goes through xmm0 and xmm1
 * (MOVQ/MOVD in and out, the SSE scalar instruction between), never
 * live across anything else. Comparisons are UCOMISD/UCOMISS:
 * unordered (a NaN) reads as below-and-equal with PF set, so the
 * ordered answers combine two SETcc. A value's truth is "not equal
 * to zero, or unordered", so -0.0 is false and NaN true. Conversions
 * to an integer truncate (CVTT); an out-of-range one gives the
 * indefinite value, as the machine does. An unsigned 64-bit
 * conversion goes through the signed one with the top half split
 * off. Everything rounds to nearest, as MXCSR starts.
 */
#include "../trc.h"
#include "x86_64.h"

static char *sfx(struct type *t) { return is_dbl(t) ? "SD" : "SS"; }

/* xmmf = the value of type t in integer register r, and back */
static void tof(int f, int r, struct type *t)
{
    emit("%s xmm%d, %s", is_dbl(t) ? "MOVQ" : "MOVD", f, xr(r));
}

static void fromf(int r, int f, struct type *t)
{
    emit("%s %s, xmm%d", is_dbl(t) ? "MOVQ" : "MOVD", xr(r), f);
}

/* register r = a floating constant's bits */
void x_fconst(struct node *n, int r)
{
    struct cval c;
    if (is_dbl(n->ty)) { c.lo = n->w_lo; c.hi = n->w_hi; }
    else {
        cv_set(&c, n->w_lo);
        cv_wrap(&c, &c, 32, 1);                    /* zero-extended, as MOVD leaves it */
    }
    x_li(r, &c);
}

/* r = a first SETcc, combined with a second by AND or OR: the flags
 * survive SETcc and MOVZBQ, so both read the same comparison */
static void set2(int r, char *cc1, char *cc2, int and_)
{
    emit("SET%s %s", cc1, xr(XT0));
    emit("MOVZBQ %s, %s", xr(r), xr(XT0));
    emit("SET%s %s", cc2, xr(XT0));
    emit("MOVZBQ %s, %s", xr(XT0), xr(XT0));
    emit("%s %s, %s", and_ ? "ANDQ" : "ORQ", xr(r), xr(XT0));
}

/* r = (r == 0.0) for a value of type t; with eq 0: (r != 0.0) */
void x_ftruth(int r, struct type *t, int eq)
{
    tof(0, r, t);
    emit("%s xmm1, xmm1", is_dbl(t) ? "XORPD" : "XORPS");
    emit("UCOMI%s xmm0, xmm1", sfx(t));
    if (eq) set2(r, "E", "NP", 1);
    else set2(r, "NE", "P", 0);
}

/* negation is the sign bit, in the integer register itself */
void x_fneg(int r, struct type *t)
{
    struct cval c;
    if (!is_dbl(t)) { emit("XORL %s, -2147483648", xr(r)); return; }
    c.lo = 0;
    c.hi = 2147483648L;
    x_li(XT0, &c);
    emit("XORQ %s, %s", xr(r), xr(XT0));
}

/* xmm0 = the integer in r, of type src, as float type dst */
static void int_to_f(int r, struct type *dst, struct type *src)
{
    char *cv = is_dbl(dst) ? "CVTSI2SD" : "CVTSI2SS";
    if (x_uns(src) && x_size(src) == 8) {
        int lpos = new_label(), ldone = new_label();
        emit("CMPQ %s, 0", xr(r));
        emit("JGE .L%d", lpos);
        emit("MOVQ %s, %s", xr(XT0), xr(r));
        emit("SHRQ %s, 1", xr(XT0));
        emit("ANDQ %s, 1", xr(r));
        emit("ORQ %s, %s", xr(XT0), xr(r));
        emit("%s xmm0, %s", cv, xr(XT0));
        emit("ADD%s xmm0, xmm0", sfx(dst));
        emit_jump(ldone);
        label(lpos);
        emit("%s xmm0, %s", cv, xr(r));
        label(ldone);
        return;
    }
    if (x_uns(src) && x_size(src) == 4) emit("MOVL %s, %s", xr(r), xr(r));
    emit("%s xmm0, %s", cv, xr(r));
}

/* convert register r from src to dst, one of them floating */
void x_fconv(int r, struct type *dst, struct type *src)
{
    if (dst->kind == TY_VOID) return;
    if (is_flt(dst) && is_flt(src)) {
        if (is_dbl(dst) == is_dbl(src)) return;
        tof(0, r, src);
        emit("%s xmm0, xmm0", is_dbl(dst) ? "CVTSS2SD" : "CVTSD2SS");
        fromf(r, 0, dst);
        return;
    }
    if (is_flt(dst)) {                              /* from an integer */
        int_to_f(r, dst, src);
        fromf(r, 0, dst);
        return;
    }
    if (dst->kind == TY_INT && dst->ct == CT_BOOL) { x_ftruth(r, src, 0); return; }
    if (!is_int(dst)) { error("cannot convert a floating-point value to this type", 0); return; }
    tof(0, r, src);
    if (x_uns(dst) && x_size(dst) == 8) {
        /* through the signed conversion, with 2^63 split off */
        struct cval c;
        int lsmall = new_label(), ldone = new_label();
        if (!is_dbl(src)) emit("CVTSS2SD xmm0, xmm0");
        c.lo = 0;
        c.hi = 1138753536L;                          /* 9223372036854775808.0 */
        x_li(XT0, &c);
        emit("MOVQ xmm1, %s", xr(XT0));
        emit("UCOMISD xmm0, xmm1");
        emit("JB .L%d", lsmall);                     /* below, or unordered */
        emit("SUBSD xmm0, xmm1");
        emit("CVTTSD2SI %s, xmm0", xr(r));
        c.hi = 2147483648L;                          /* 2^63 */
        x_li(XT0, &c);
        emit("ADDQ %s, %s", xr(r), xr(XT0));
        emit_jump(ldone);
        label(lsmall);
        emit("CVTTSD2SI %s, xmm0", xr(r));
        label(ldone);
        return;
    }
    emit("%s %s, xmm0", is_dbl(src) ? "CVTTSD2SI" : "CVTTSS2SI", xr(r));
    if (x_size(dst) < 8) x_conv(r, dst, tgt_ctype(CT_LLONG));
}

/* rax = rax op b, both of type ot (floating); a comparison gives 0 or 1 */
void x_fbin(int op, struct type *ot, struct node *b)
{
    if (x_simple(b)) x_simple_into(b, RCX);
    else {
        x_push(RAX);
        x_expr(b);
        emit("MOVQ %s, %s", xr(RCX), xr(RAX));
        x_pop(RAX);
    }
    x_conv(RCX, ot, decay(b->ty));
    tof(0, RAX, ot);
    tof(1, RCX, ot);
    char *s = sfx(ot);
    switch (op) {
    case OP_ADD: emit("ADD%s xmm0, xmm1", s); break;
    case OP_SUB: emit("SUB%s xmm0, xmm1", s); break;
    case OP_MUL: emit("MUL%s xmm0, xmm1", s); break;
    case OP_DIV: emit("DIV%s xmm0, xmm1", s); break;
    case OP_EQ: emit("UCOMI%s xmm0, xmm1", s); set2(RAX, "E", "NP", 1); return;
    case OP_NE: emit("UCOMI%s xmm0, xmm1", s); set2(RAX, "NE", "P", 0); return;
    case OP_LT: emit("UCOMI%s xmm0, xmm1", s); set2(RAX, "B", "NP", 1); return;
    case OP_LE: emit("UCOMI%s xmm0, xmm1", s); set2(RAX, "BE", "NP", 1); return;
    case OP_GT: emit("UCOMI%s xmm0, xmm1", s); x_setcc(RAX, "A"); return;
    case OP_GE: emit("UCOMI%s xmm0, xmm1", s); x_setcc(RAX, "AE"); return;
    default: error("invalid floating-point operator", 0); return;
    }
    fromf(RAX, 0, ot);
}

/* rax = rax + step (1.0 or -1.0) for ++ and -- on type t */
void x_fstep(struct type *t, long step)
{
    tof(0, RAX, t);
    emit("LI %s, %ld", xr(XT0), step > 0 ? 1L : -1L);
    emit("%s xmm1, %s", is_dbl(t) ? "CVTSI2SD" : "CVTSI2SS", xr(XT0));
    emit("ADD%s xmm0, xmm1", sfx(t));
    fromf(RAX, 0, t);
}
