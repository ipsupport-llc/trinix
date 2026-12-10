/* ir/emit_x86.c - x86-64 assembly from an allocated IR function: the
 * prologue and epilogue (x86_64/frame.c's layout), the blocks in
 * their order (unreached ones left out), each IR instruction as one
 * or a few machine instructions.
 *
 * The machine is two-address, the IR three: most operations are
 * MOVQ d, a then OP d, b (through a scratch when d is b itself);
 * a 32-bit form is followed by MOVSLQ, restoring the representation
 * (x86_64/ops.c), except the bitwise ones, which keep the Q form.
 * Division goes through rax:rdx and a variable shift through cl -
 * the allocator knows (mach.c's extra defs), so nothing else lives
 * in those registers across them. Comparisons are CMPQ then Jcc or
 * SETcc. r10 and r11 are not allocated: the scratch pair here and
 * the frame code's own, as in the text back end. A float's bits
 * move through xmm0 and xmm1, as in x86_64/float.c. Displacements
 * are 32-bit (tas has no index form, so an address is a register
 * plus a displacement, as the text back end computes it).
 *
 * A function that calls nothing, saves no register and never names
 * rbp or rsp (no frame slot, no spill, no stack argument) is a
 * frameless leaf, as on riscv64: no prologue, and RET with the return
 * address where the call left it. Every other function takes the
 * frame x_func_end lays it out: the return address copied below the
 * argument slots and the return a jump through it.
 */
#include "../trc.h"
#include "../x86_64/x86_64.h"
#include "ir.h"

extern int *ir_rpo, ir_nrpo;

static int fno;                         /* functions emitted: labels .I<fno>_<block> */
static int cn;                          /* conversion labels .I<fno>c<cn> */

static char *R(int r) { return xr(r); }
static void lab(char *buf, int b) { sprintf(buf, ".I%d_%d", fno, b); }
static void mov(int d, int s) { if (d != s) emit("MOVQ %s, %s", R(d), R(s)); }

static int fits32(long v) { return v >= -2147483648L && v <= 2147483647L; }

/* a load or store of bytes at off(base) (r the value register) */
static void mem(int load, int bytes, int uns, int r, long off, int base)
{
    char *op;
    if (!fits32(off)) {                 /* r11 is never a value register */
        struct cval c;
        cv_set(&c, off);
        x_li(XT1, &c);
        emit("ADDQ %s, %s", R(XT1), R(base));
        base = XT1;
        off = 0;
    }
    if (load) {
        op = bytes == 1 ? (uns ? "MOVZBQ" : "MOVSBQ") : bytes == 2 ? (uns ? "MOVZWQ" : "MOVSWQ") :
             bytes == 4 ? (uns ? "MOVL" : "MOVSLQ") : "MOVQ";
        emit("%s %s, %ld(%s)", op, R(r), off, R(base));
    } else {
        op = bytes == 1 ? "MOVB" : bytes == 2 ? "MOVW" : bytes == 4 ? "MOVL" : "MOVQ";
        emit("%s %ld(%s), %s", op, off, R(base), R(r));
    }
}

/* d = the flags' answer to cc, 0 or 1 (x86_64/ops.c's x_setcc) */
static void setcc(int d, char *cc)
{
    emit("SET%s %s", cc, R(XT0));
    emit("MOVZBQ %s, %s", R(d), R(XT0));
}

static char *ccname(int op, int uns)
{
    switch (op) {
    case OP_EQ: return "E";
    case OP_NE: return "NE";
    case OP_LT: return uns ? "B" : "L";
    case OP_LE: return uns ? "BE" : "LE";
    case OP_GT: return uns ? "A" : "G";
    case OP_GE: return uns ? "AE" : "GE";
    }
    fatal("internal: no such comparison", 0);
    return 0;
}

/* d = a op b, two-address, through r10 when d is b and not a; the
 * caller restores the representation of a 32-bit result */
static void bin2(char *op, int d, int a, int b)
{
    if (d == b && d != a) {
        emit("MOVQ %s, %s", R(XT0), R(a));
        emit("%s %s, %s", op, R(XT0), R(b));
        emit("MOVQ %s, %s", R(d), R(XT0));
        return;
    }
    mov(d, a);
    emit("%s %s, %s", op, R(d), R(b));
}

static void bin(struct ins *p)
{
    char nm[16];
    char *sfx = p->w ? "L" : "Q";
    int d = p->d, a = p->a, b = p->b;
    switch (p->sub) {
    case OP_ADD: case OP_SUB: {
        sprintf(nm, "%s%s", p->sub == OP_ADD ? "ADD" : "SUB", sfx);
        bin2(nm, d, a, b);
        break;
    }
    case OP_MUL:
        sprintf(nm, "IMUL%s", sfx);
        bin2(nm, d, a, b);
        break;
    case OP_AND: case OP_OR: case OP_XOR:      /* commute with sign extension: Q */
        sprintf(nm, "%sQ", p->sub == OP_AND ? "AND" : p->sub == OP_OR ? "OR" : "XOR");
        bin2(nm, d, a, b);
        return;
    case OP_SHL: case OP_SHR: {
        sprintf(nm, "%s%s", p->sub == OP_SHL ? "SHL" : p->uns ? "SHR" : "SAR", sfx);
        int src = a;
        if (b != RCX) {
            if (a == RCX) { emit("MOVQ %s, %s", R(XT0), R(a)); src = XT0; }
            emit("MOVQ %s, %s", R(RCX), R(b));
        }
        if (d == RCX && (src != RCX || b != RCX)) {
            emit("MOVQ %s, %s", R(XT1), R(src));
            emit("%s %s, cl", nm, R(XT1));
            emit("MOVQ %s, %s", R(d), R(XT1));
        } else {
            mov(d, src);
            emit("%s %s, cl", nm, R(d));
        }
        break;
    }
    case OP_DIV: case OP_MOD: {
        int dv = b;
        if (b == RAX || b == RDX) { emit("MOVQ %s, %s", R(XT0), R(b)); dv = XT0; }
        mov(RAX, a);
        if (p->w && p->uns) {                   /* the operands as 32-bit values */
            emit("MOVL %s, %s", R(RAX), R(RAX));
            emit("MOVL %s, %s", R(dv), R(dv));
        }
        if (p->uns) { emit("XORL %s, %s", R(RDX), R(RDX)); emit("DIVQ %s", R(dv)); }
        else { emit("CQO"); emit("IDIVQ %s", R(dv)); }
        mov(d, p->sub == OP_MOD ? RDX : RAX);
        break;
    }
    default:
        fatal("internal: no such operation", 0);
    }
    if (p->w) emit("MOVSLQ %s, %s", R(d), R(d));
}

static void bini(struct ins *p)
{
    char nm[16];
    int d = p->d;
    mov(d, p->a);
    switch (p->sub) {
    case OP_ADD:
        if (!p->imm && !p->w) return;
        emit("ADD%s %s, %ld", p->w ? "L" : "Q", R(d), p->imm);
        break;
    case OP_AND: case OP_OR: case OP_XOR:
        emit("%sQ %s, %ld", p->sub == OP_AND ? "AND" : p->sub == OP_OR ? "OR" : "XOR", R(d), p->imm);
        return;
    case OP_SHL: case OP_SHR:
        sprintf(nm, "%s%s", p->sub == OP_SHL ? "SHL" : p->uns ? "SHR" : "SAR", p->w ? "L" : "Q");
        emit("%s %s, %ld", nm, R(d), p->imm);
        break;
    default:
        fatal("internal: no such immediate operation", 0);
    }
    if (p->w) emit("MOVSLQ %s, %s", R(d), R(d));
}

/* ---- floating point (x86_64/float.c, any registers) ---- */

static void tof(int f, int r, int fd) { emit("%s xmm%d, %s", fd ? "MOVQ" : "MOVD", f, R(r)); }
static void fromf(int r, int f, int fd) { emit("%s %s, xmm%d", fd ? "MOVQ" : "MOVD", R(r), f); }
static char *fsfx(int fd) { return fd ? "SD" : "SS"; }

/* d = a first SETcc combined with a second by AND or OR: the flags
 * survive SETcc and MOVZBQ, so both read the same comparison */
static void set2(int d, char *cc1, char *cc2, int and_)
{
    emit("SET%s %s", cc1, R(XT0));
    emit("MOVZBQ %s, %s", R(d), R(XT0));
    emit("SET%s %s", cc2, R(XT0));
    emit("MOVZBQ %s, %s", R(XT0), R(XT0));
    emit("%s %s, %s", and_ ? "ANDQ" : "ORQ", R(d), R(XT0));
}

/* xmm0 = the integer in r, of kind src, as float kind dst (fd). r is
 * a scratch: the unsigned paths rewrite it (r10 is theirs too). */
static void int_to_f(int r, int fd, int src)
{
    char *cv = fd ? "CVTSI2SD" : "CVTSI2SS";
    if (src == IRK_U64) {
        char lp[32], ld[32];
        sprintf(lp, ".I%dc%d", fno, cn++);
        sprintf(ld, ".I%dc%d", fno, cn++);
        emit("CMPQ %s, 0", R(r));
        emit("JGE %s", lp);
        emit("MOVQ %s, %s", R(XT0), R(r));
        emit("SHRQ %s, 1", R(XT0));
        emit("ANDQ %s, 1", R(r));
        emit("ORQ %s, %s", R(XT0), R(r));
        emit("%s xmm0, %s", cv, R(XT0));
        emit("ADD%s xmm0, xmm0", fsfx(fd));
        emit("JMP %s", ld);
        outf("%s:", lp);
        emit("%s xmm0, %s", cv, R(r));
        outf("%s:", ld);
        return;
    }
    if (src == IRK_U32) emit("MOVL %s, %s", R(r), R(r));
    emit("%s xmm0, %s", cv, R(r));
}

static void fcvt_ins(struct ins *p)
{
    int to = p->sub, from = (int)p->imm, d = p->d, a = p->a;
    if (from >= IRK_F && to >= IRK_F) {
        tof(0, a, from == IRK_D);
        emit("%s xmm0, xmm0", to == IRK_D ? "CVTSS2SD" : "CVTSD2SS");
        fromf(d, 0, to == IRK_D);
        return;
    }
    if (to >= IRK_F) {
        emit("MOVQ %s, %s", R(XT1), R(a));       /* a copy: a itself may live on */
        int_to_f(XT1, to == IRK_D, from);
        fromf(d, 0, to == IRK_D);
        return;
    }
    tof(0, a, from == IRK_D);
    if (to == IRK_U64) {                        /* through the signed conversion, 2^63 split off */
        struct cval c;
        char ls[32], ld[32];
        sprintf(ls, ".I%dc%d", fno, cn++);
        sprintf(ld, ".I%dc%d", fno, cn++);
        if (from == IRK_F) emit("CVTSS2SD xmm0, xmm0");
        c.lo = 0;
        c.hi = 1138753536L;                     /* 9223372036854775808.0 */
        x_li(XT0, &c);
        emit("MOVQ xmm1, %s", R(XT0));
        emit("UCOMISD xmm0, xmm1");
        emit("JB %s", ls);                      /* below, or unordered */
        emit("SUBSD xmm0, xmm1");
        emit("CVTTSD2SI %s, xmm0", R(d));
        c.hi = 2147483648L;                     /* 2^63 */
        x_li(XT0, &c);
        emit("ADDQ %s, %s", R(d), R(XT0));
        emit("JMP %s", ld);
        outf("%s:", ls);
        emit("CVTTSD2SI %s, xmm0", R(d));
        outf("%s:", ld);
        return;
    }
    emit("%s %s, xmm0", from == IRK_D ? "CVTTSD2SI" : "CVTTSS2SI", R(d));
    if (to == IRK_I32 || to == IRK_U32) emit("MOVSLQ %s, %s", R(d), R(d));
}

static void ins(struct ins *p, int next, char *retlab)
{
    char l1[32], l2[32];
    int d = p->d, a = p->a, b = p->b;
    switch (p->op) {
    case I_NOP: return;
    case I_LI: x_li(d, &p->cv); return;
    case I_LA: emit("LA %s, %s", R(d), p->sym); return;
    case I_MOV: mov(d, a); return;
    case I_BIN: bin(p); return;
    case I_BINI: bini(p); return;
    case I_SET:
        emit("CMPQ %s, %s", R(a), R(b));
        setcc(d, ccname(p->sub, p->uns));
        return;
    case I_SETI:
        emit("CMPQ %s, %ld", R(a), p->imm);
        setcc(d, ccname(p->sub, p->uns));
        return;
    case I_EXT:
        if (p->sub == 32) { emit("%s %s, %s", p->uns ? "MOVL" : "MOVSLQ", R(d), R(a)); return; }
        if (p->sub == 16) { emit("%s %s, %s", p->uns ? "MOVZWQ" : "MOVSWQ", R(d), R(a)); return; }
        if (p->sub == 8) { emit("%s %s, %s", p->uns ? "MOVZBQ" : "MOVSBQ", R(d), R(a)); return; }
        if (p->sub == 64) { mov(d, a); return; }
        mov(d, a);
        emit("SHLQ %s, %d", R(d), 64 - p->sub);
        emit("%s %s, %d", p->uns ? "SHRQ" : "SARQ", R(d), 64 - p->sub);
        return;
    case I_NEG:
        mov(d, a);
        emit("NEG%s %s", p->w ? "L" : "Q", R(d));
        if (p->w) emit("MOVSLQ %s, %s", R(d), R(d));
        return;
    case I_NOT:
        mov(d, a);
        emit("NOTQ %s", R(d));
        return;
    case I_LOAD: mem(1, p->sub, p->uns, d, p->imm, a); return;
    case I_STORE: mem(0, p->sub, 0, b, p->imm, a); return;
    case I_FBIN: {
        tof(0, a, p->fd);
        tof(1, b, p->fd);
        emit("%s%s xmm0, xmm1", p->sub == OP_ADD ? "ADD" : p->sub == OP_SUB ? "SUB" :
             p->sub == OP_MUL ? "MUL" : "DIV", fsfx(p->fd));
        fromf(d, 0, p->fd);
        return;
    }
    case I_FCMP:
        tof(0, a, p->fd);
        tof(1, b, p->fd);
        emit("UCOMI%s xmm0, xmm1", fsfx(p->fd));
        switch (p->sub) {                       /* unordered reads as below-and-equal, PF set */
        case OP_EQ: set2(d, "E", "NP", 1); return;
        case OP_NE: set2(d, "NE", "P", 0); return;
        case OP_LT: set2(d, "B", "NP", 1); return;
        case OP_LE: set2(d, "BE", "NP", 1); return;
        case OP_GT: setcc(d, "A"); return;
        case OP_GE: setcc(d, "AE"); return;
        }
        return;
    case I_FNEG:                                /* the sign bit, in the register itself */
        mov(d, a);
        if (!p->fd) { emit("XORL %s, -2147483648", R(d)); return; }
        { struct cval c; c.lo = 0; c.hi = 2147483648L; x_li(XT0, &c); }
        emit("XORQ %s, %s", R(d), R(XT0));
        return;
    case I_FTRUTH:
        tof(0, a, p->fd);
        emit("%s xmm1, xmm1", p->fd ? "XORPD" : "XORPS");
        emit("UCOMI%s xmm0, xmm1", fsfx(p->fd));
        if (p->sub) set2(d, "E", "NP", 1);      /* (a == 0.0); else (a != 0.0) */
        else set2(d, "NE", "P", 0);
        return;
    case I_FCVT: fcvt_ins(p); return;
    case I_CALL:
        if (p->sym) emit("CALL %s", p->sym);
        else emit("CALL %s", R(a));
        return;
    case I_JMP:
        if (p->t1 != next) { lab(l1, p->t1); emit("JMP %s", l1); }
        return;
    case I_BR: {
        int op = p->sub, t = p->t1, f = p->t2;
        if (t == next && f != next) {           /* branch on the opposite to the other block */
            op = op == OP_EQ ? OP_NE : op == OP_NE ? OP_EQ : op == OP_LT ? OP_GE :
                 op == OP_GE ? OP_LT : op == OP_GT ? OP_LE : OP_GT;
            t = f;
            f = next;
        }
        emit("CMPQ %s, %s", R(a), R(b));
        lab(l1, t);
        emit("J%s %s", ccname(op, p->uns), l1);
        if (f != next) { lab(l2, f); emit("JMP %s", l2); }
        return;
    }
    case I_RET:
        if (next >= 0) emit("JMP %s", retlab);
        return;
    }
    fatal("internal: an instruction emission does not know", 0);
}

/* does any instruction name rbp or rsp: a frame slot, a spill, a
 * stack argument (the frame is then needed) */
static int names_frame(void)
{
    for (int k = 0; k < ir_nrpo; k++) {
        struct block *b = &F.b[ir_rpo[k]];
        for (int i = 0; i < b->n; i++) {
            struct ins *p = &b->ins[i];
            if (p->d == RBP || p->a == RBP || p->b == RBP || p->d == XRSP || p->a == XRSP || p->b == XRSP) return 1;
        }
    }
    return 0;
}

void ir_emit_x86(struct sym *fn, int *saved, int nsaved)
{
    fno++;
    cn = 0;
    long sa = x_frame_sa(), out_max = x_frame_out();
    long fixed = sa + 16, frame = (fixed + frame_size + 8 * nsaved + out_max + 15) / 16 * 16;
    int frameless = !F.calls && !nsaved && !out_max && !frame_size && !names_frame() && !getenv("TRC_NOLEAF");
    char retlab[32];
    sprintf(retlab, ".I%d_ret", fno);
    out_flush();
    fprintf(out, "%s:\n", fn->asmname);
    if (frameless) {
        int *ord = ir_malloc((F.norder + 1) * sizeof(int)), no = 0;
        if (!ord) fatal("out of memory", 0);
        for (int o = 0; o < F.norder; o++) if (F.b[F.order[o]].rpo >= 0) ord[no++] = F.order[o];
        for (int o = 0; o < no; o++) {
            int bi = ord[o], next = o + 1 < no ? ord[o + 1] : -1;
            char l[32];
            lab(l, bi);
            outf("%s:", l);
            struct block *bk = &F.b[bi];
            for (int i = 0; i < bk->n; i++) ins(&bk->ins[i], next, retlab);
        }
        free(ord);
        outf("%s:", retlab);
        emit("RET");
        out_flush();
        x_strings();
        return;
    }
    emit("MOVQ %s, 0(%s)", R(XT0), R(XRSP));    /* the return address */
    emit("MOVQ %s, %s", R(XT1), R(RBP));        /* the caller's rbp */
    emit("LEA %s, 8(%s)", R(RBP), R(XRSP));
    emit("SUBQ %s, %ld", R(XRSP), frame - 8);
    x_stq(XT0, -sa - 8, RBP);
    x_stq(XT1, -sa - 16, RBP);
    for (int k = 0; k < nsaved; k++) x_stq(saved[k], -fixed - frame_size - 8 * (k + 1), RBP);
    /* the blocks in layout order, those reached only */
    int *ord = ir_malloc((F.norder + 1) * sizeof(int)), no = 0;
    if (!ord) fatal("out of memory", 0);
    for (int o = 0; o < F.norder; o++) if (F.b[F.order[o]].rpo >= 0) ord[no++] = F.order[o];
    for (int o = 0; o < no; o++) {
        int bi = ord[o], next = o + 1 < no ? ord[o + 1] : -1;
        char l[32];
        lab(l, bi);
        outf("%s:", l);
        struct block *bk = &F.b[bi];
        for (int i = 0; i < bk->n; i++) ins(&bk->ins[i], next, retlab);
    }
    free(ord);
    outf("%s:", retlab);
    for (int k = 0; k < nsaved; k++) x_ldq(saved[k], -fixed - frame_size - 8 * (k + 1), RBP);
    x_ldq(XT0, -sa - 8, RBP);
    x_ldq(XT1, -sa - 16, RBP);
    emit("MOVQ %s, %s", R(XRSP), R(RBP));
    emit("MOVQ %s, %s", R(RBP), R(XT1));
    emit("JMP %s", R(XT0));
    out_flush();
    x_strings();
}
