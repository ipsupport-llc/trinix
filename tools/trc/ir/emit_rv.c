/* ir/emit_rv.c - riscv64 assembly from an allocated IR function: the
 * prologue and epilogue (rv64/frame.c's layout), the blocks in their
 * order (unreached ones left out), each instruction as one or a few
 * machine instructions. Moves between one register and itself go;
 * a jump to the next block goes.
 */
#include "../trc.h"
#include "../rv64/rv64.h"
#include "ir.h"

extern int *ir_rpo, ir_nrpo;

static int fno;                         /* functions emitted: labels .I<fno>_<block> */
static char *R(int r) { return rn(r); }
static int fits12(long v) { return v >= -2048 && v <= 2047; }

static void lab(char *buf, int b) { sprintf(buf, ".I%d_%d", fno, b); }

static char *aluname(int op, int w, int uns)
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
    fatal("internal: no such operation", 0);
    return 0;
}

static char *memname(int load, int bytes, int uns)
{
    if (load) {
        switch (bytes) {
        case 1: return uns ? "LBU" : "LB";
        case 2: return uns ? "LHU" : "LH";
        case 4: return "LW";
        }
        return "LD";
    }
    return bytes == 1 ? "SB" : bytes == 2 ? "SH" : bytes == 4 ? "SW" : "SD";
}

static void mem(char *op, int r, long off, int base)
{
    if (fits12(off)) { emit("%s %s, %ld(%s)", op, R(r), off, R(base)); return; }
    emit("LI t6, %ld", off);
    emit("ADD t6, t6, %s", R(base));
    emit("%s %s, 0(t6)", op, R(r));
}

static char *fx(int fd) { return fd ? "D" : "S"; }
static char *mx(int fd) { return fd ? "D" : "W"; }

static char *kname(int k)
{
    static char *n[] = { "W", "WU", "L", "LU", "S", "D" };
    return n[k];
}

static void ins(struct ins *p, int next, char *retlab)
{
    char l1[32], l2[32];
    switch (p->op) {
    case I_NOP: return;
    case I_LI: {
        long v;
        if (cv_get(&p->cv, &v)) {
            if (fits12(v)) emit("ADDI %s, zero, %ld", R(p->d), v);
            else emit("LI %s, %ld", R(p->d), v);
        } else {
            char buf[32];
            cv_text(buf, &p->cv, 0);
            emit("LI %s, %s", R(p->d), buf);
        }
        return;
    }
    case I_LA: emit("LA %s, %s", R(p->d), p->sym); return;
    case I_MOV: if (p->d != p->a) emit("MV %s, %s", R(p->d), R(p->a)); return;
    case I_BIN: emit("%s %s, %s, %s", aluname(p->sub, p->w, p->uns), R(p->d), R(p->a), R(p->b)); return;
    case I_BINI:
        switch (p->sub) {
        case OP_ADD:
            if (!p->imm && !p->w) { if (p->d != p->a) emit("MV %s, %s", R(p->d), R(p->a)); return; }
            emit("ADDI%s %s, %s, %ld", p->w ? "W" : "", R(p->d), R(p->a), p->imm); return;
        case OP_AND: emit("ANDI %s, %s, %ld", R(p->d), R(p->a), p->imm); return;
        case OP_OR: emit("ORI %s, %s, %ld", R(p->d), R(p->a), p->imm); return;
        case OP_XOR: emit("XORI %s, %s, %ld", R(p->d), R(p->a), p->imm); return;
        case OP_SHL: emit("SLLI%s %s, %s, %ld", p->w ? "W" : "", R(p->d), R(p->a), p->imm); return;
        case OP_SHR: emit("%s%s %s, %s, %ld", p->uns ? "SRLI" : "SRAI", p->w ? "W" : "", R(p->d), R(p->a), p->imm); return;
        }
        fatal("internal: no such immediate operation", 0);
        return;
    case I_SET: {
        char *sl = p->uns ? "SLTU" : "SLT";
        switch (p->sub) {
        case OP_EQ: emit("XOR %s, %s, %s", R(p->d), R(p->a), R(p->b)); emit("SEQZ %s, %s", R(p->d), R(p->d)); return;
        case OP_NE: emit("XOR %s, %s, %s", R(p->d), R(p->a), R(p->b)); emit("SNEZ %s, %s", R(p->d), R(p->d)); return;
        case OP_LT: emit("%s %s, %s, %s", sl, R(p->d), R(p->a), R(p->b)); return;
        case OP_GT: emit("%s %s, %s, %s", sl, R(p->d), R(p->b), R(p->a)); return;
        case OP_LE: emit("%s %s, %s, %s", sl, R(p->d), R(p->b), R(p->a)); emit("XORI %s, %s, 1", R(p->d), R(p->d)); return;
        case OP_GE: emit("%s %s, %s, %s", sl, R(p->d), R(p->a), R(p->b)); emit("XORI %s, %s, 1", R(p->d), R(p->d)); return;
        }
        return;
    }
    case I_SETI:
        switch (p->sub) {
        case OP_EQ: case OP_NE:
            if (p->imm) { emit("XORI %s, %s, %ld", R(p->d), R(p->a), p->imm); emit("%s %s, %s", p->sub == OP_EQ ? "SEQZ" : "SNEZ", R(p->d), R(p->d)); }
            else emit("%s %s, %s", p->sub == OP_EQ ? "SEQZ" : "SNEZ", R(p->d), R(p->a));
            return;
        case OP_LT: emit("SLTI%s %s, %s, %ld", p->uns ? "U" : "", R(p->d), R(p->a), p->imm); return;
        }
        fatal("internal: no such immediate comparison", 0);
        return;
    case I_EXT:
        if (p->sub == 32 && !p->uns) { emit("ADDIW %s, %s, 0", R(p->d), R(p->a)); return; }
        if (p->sub == 8 && p->uns) { emit("ANDI %s, %s, 255", R(p->d), R(p->a)); return; }
        emit("SLLI %s, %s, %d", R(p->d), R(p->a), 64 - p->sub);
        emit("%s %s, %s, %d", p->uns ? "SRLI" : "SRAI", R(p->d), R(p->d), 64 - p->sub);
        return;
    case I_NEG: emit("%s %s, %s", p->w ? "NEGW" : "NEG", R(p->d), R(p->a)); return;
    case I_NOT: emit("NOT %s, %s", R(p->d), R(p->a)); return;
    case I_LOAD: mem(memname(1, p->sub, p->uns), p->d, p->imm, p->a); return;
    case I_STORE: mem(memname(0, p->sub, 0), p->b, p->imm, p->a); return;
    case I_FBIN: {
        static char *f[] = { 0, "FADD", "FSUB", "FMUL", "FDIV" };
        emit("FMV.%s.X ft0, %s", mx(p->fd), R(p->a));
        emit("FMV.%s.X ft1, %s", mx(p->fd), R(p->b));
        emit("%s.%s ft0, ft0, ft1", f[p->sub], fx(p->fd));
        emit("FMV.X.%s %s, ft0", mx(p->fd), R(p->d));
        return;
    }
    case I_FCMP: {
        char *s = fx(p->fd);
        emit("FMV.%s.X ft0, %s", mx(p->fd), R(p->a));
        emit("FMV.%s.X ft1, %s", mx(p->fd), R(p->b));
        switch (p->sub) {
        case OP_EQ: emit("FEQ.%s %s, ft0, ft1", s, R(p->d)); return;
        case OP_NE: emit("FEQ.%s %s, ft0, ft1", s, R(p->d)); emit("XORI %s, %s, 1", R(p->d), R(p->d)); return;
        case OP_LT: emit("FLT.%s %s, ft0, ft1", s, R(p->d)); return;
        case OP_LE: emit("FLE.%s %s, ft0, ft1", s, R(p->d)); return;
        case OP_GT: emit("FLT.%s %s, ft1, ft0", s, R(p->d)); return;
        case OP_GE: emit("FLE.%s %s, ft1, ft0", s, R(p->d)); return;
        }
        return;
    }
    case I_FNEG:
        emit("FMV.%s.X ft0, %s", mx(p->fd), R(p->a));
        emit("FNEG.%s ft0, ft0", fx(p->fd));
        emit("FMV.X.%s %s, ft0", mx(p->fd), R(p->d));
        return;
    case I_FTRUTH:
        emit("FMV.%s.X ft0, %s", mx(p->fd), R(p->a));
        emit("FMV.%s.X ft1, zero", mx(p->fd));
        emit("FEQ.%s %s, ft0, ft1", fx(p->fd), R(p->d));
        if (!p->sub) emit("XORI %s, %s, 1", R(p->d), R(p->d));
        return;
    case I_FCVT: {
        int to = p->sub, from = (int)p->imm;
        if (from >= IRK_F && to >= IRK_F) {
            emit("FMV.%s.X ft0, %s", from == IRK_D ? "D" : "W", R(p->a));
            emit("FCVT.%s.%s ft0, ft0", kname(to), kname(from));
            emit("FMV.X.%s %s, ft0", to == IRK_D ? "D" : "W", R(p->d));
        } else if (to >= IRK_F) {
            emit("FCVT.%s.%s ft0, %s", kname(to), kname(from), R(p->a));
            emit("FMV.X.%s %s, ft0", to == IRK_D ? "D" : "W", R(p->d));
        } else {
            emit("FMV.%s.X ft0, %s", from == IRK_D ? "D" : "W", R(p->a));
            emit("FCVT.%s.%s %s, ft0, rtz", kname(to), kname(from), R(p->d));
        }
        return;
    }
    case I_CALL:
        if (p->sym) emit("CALL %s", p->sym);
        else emit("JALR ra, 0(%s)", R(p->a));
        return;
    case I_JMP:
        if (p->t1 != next) { lab(l1, p->t1); emit("J %s", l1); }
        return;
    case I_BR: {
        static char *b[] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "BEQ", "BNE", "BLT", "BLE", "BGT", "BGE" };
        int op = p->sub, a = p->a, c = p->b, t = p->t1, f = p->t2;
        char *u = p->uns && op != OP_EQ && op != OP_NE ? "U" : "";
        if (t == next && f != next) {               /* branch on the opposite to the other block */
            int nop = op == OP_EQ ? OP_NE : op == OP_NE ? OP_EQ : op == OP_LT ? OP_GE :
                      op == OP_GE ? OP_LT : op == OP_GT ? OP_LE : OP_GT;
            op = nop;
            t = f;
            f = next;
        }
        lab(l1, t);
        if (op == OP_GT) emit("BLT%s %s, %s, %s", u, R(c), R(a), l1);
        else if (op == OP_LE) emit("BGE%s %s, %s, %s", u, R(c), R(a), l1);
        else emit("%s%s %s, %s, %s", b[op], u, R(a), R(c), l1);
        if (f != next) { lab(l2, f); emit("J %s", l2); }
        return;
    }
    case I_RET:
        if (next >= 0) emit("J %s", retlab);
        return;
    }
    fatal("internal: an instruction emission does not know", 0);
}

static int names_frame(void)
{
    for (int k = 0; k < ir_nrpo; k++) {
        struct block *b = &F.b[ir_rpo[k]];
        for (int i = 0; i < b->n; i++) {
            struct ins *p = &b->ins[i];
            if (p->d == 8 || p->a == 8 || p->b == 8 || p->d == 2 || p->a == 2 || p->b == 2) return 1;
        }
    }
    return 0;
}

void ir_emit_rv(struct sym *fn, int *saved, int nsaved)
{
    fno++;
    long sa = rv_frame_sa(), out_max = rv_frame_out();
    int frameless = !F.calls && !nsaved && !out_max && !names_frame();
    long fixed = sa + 16, frame = (fixed + frame_size + 8 * nsaved + out_max + 15) / 16 * 16;
    long rest = frame - fixed;
    char retlab[32];
    sprintf(retlab, ".I%d_ret", fno);
    out_flush();
    fprintf(out, "%s:\n", fn->asmname);
    if (!frameless) {
        emit("ADDI sp, sp, %ld", -fixed);
        emit("SD ra, 8(sp)");
        emit("SD s0, 0(sp)");
        emit("ADDI s0, sp, %ld", fixed);
        if (rest) rv_addi(RSP, RSP, -rest);
        for (int k = 0; k < nsaved; k++) rv_mem("SD", saved[k], -fixed - frame_size - 8 * (k + 1), RS0);
    }
    /* the blocks in layout order, those reached only */
    int *ord = ir_malloc((F.norder + 1) * sizeof(int)), no = 0;
    if (!ord) fatal("out of memory", 0);
    for (int o = 0; o < F.norder; o++) if (F.b[F.order[o]].rpo >= 0) ord[no++] = F.order[o];
    for (int o = 0; o < no; o++) {
        int bi = ord[o], next = o + 1 < no ? ord[o + 1] : -1;
        char l[32];
        lab(l, bi);
        outf("%s:", l);
        struct block *b = &F.b[bi];
        for (int i = 0; i < b->n; i++) ins(&b->ins[i], next, retlab);
    }
    free(ord);
    outf("%s:", retlab);
    if (!frameless) {
        for (int k = 0; k < nsaved; k++) rv_mem("LD", saved[k], -fixed - frame_size - 8 * (k + 1), RS0);
        emit("ADDI sp, s0, %ld", -fixed);
        emit("LD ra, 8(sp)");
        emit("LD s0, 0(sp)");
        emit("ADDI sp, sp, %ld", fixed);
    }
    emit("RET");
    out_flush();
    rv_strings();
}

/* the SSA passes, filled in by ssa.c and opt.c */
