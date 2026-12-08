/* rv64_peep.c - riscv64's mnemonic table for the peephole engine (peep.c;
 * target.c's pk_* reach these).
 *
 * The accumulator is a0. Unlike trivm's r1 it also carries the first
 * argument and the result of a call, so CALL, JALR, ECALL, TAIL and RET
 * read it. Stores and branches read every operand; the integer
 * instructions in the list below write their first operand and read
 * the rest; anything else that names a0 counts as reading it, so the
 * pass leaves it alone when in doubt.
 */
#include "../trc.h"
#include "../peep.h"
#include "rv64.h"

static int mnem(struct pline *p, char *m) { return !strcmp(p->op, m); }

/* the operand is a0, or an address based on it: "8(a0)" */
static int names_a0(char *a)
{
    int n = (int)strlen(a);
    if (!strcmp(a, "a0")) return 1;
    return n >= 4 && !strcmp(a + n - 4, "(a0)");
}

static int is_branch(struct pline *p)
{
    static char *b[] = { "BEQ", "BNE", "BLT", "BGE", "BLTU", "BGEU", "BEQZ", "BNEZ", "BLTZ", "BGEZ",
                         "BGTZ", "BLEZ", "BGT", "BLE", "BGTU", "BLEU", 0 };
    for (int k = 0; b[k]; k++) if (mnem(p, b[k])) return 1;
    return 0;
}

static int is_store(struct pline *p)
{
    return mnem(p, "SB") || mnem(p, "SH") || mnem(p, "SW") || mnem(p, "SD") || mnem(p, "FSW") || mnem(p, "FSD");
}

int rv_pk_kind(struct pline *p)
{
    if (mnem(p, "J")) return PK_JUMP;
    if (is_branch(p)) return PK_BRANCH;
    return PK_OTHER;
}

int rv_pk_writes_first(struct pline *p)
{
    static char *ok[] = { "ADD", "ADDI", "ADDW", "ADDIW", "SUB", "SUBW", "MUL", "MULW", "MULH", "MULHU",
                          "DIV", "DIVU", "DIVW", "DIVUW", "REM", "REMU", "REMW", "REMUW",
                          "AND", "ANDI", "OR", "ORI", "XOR", "XORI", "SLL", "SLLI", "SLLW", "SLLIW",
                          "SRL", "SRLI", "SRLW", "SRLIW", "SRA", "SRAI", "SRAW", "SRAIW",
                          "SLT", "SLTI", "SLTU", "SLTIU", "LI", "LA", "MV", "NEG", "NEGW", "NOT",
                          "SEQZ", "SNEZ", "SEXT.W", "LB", "LBU", "LH", "LHU", "LW", "LWU", "LD",
                          /* floating point with an integer destination */
                          "FMV.X.W", "FMV.X.D", "FCVT.W.S", "FCVT.WU.S", "FCVT.L.S", "FCVT.LU.S",
                          "FCVT.W.D", "FCVT.WU.D", "FCVT.L.D", "FCVT.LU.D", "FEQ.S", "FLT.S", "FLE.S",
                          "FEQ.D", "FLT.D", "FLE.D", "FCLASS.S", "FCLASS.D", 0 };
    for (int k = 0; ok[k]; k++) if (mnem(p, ok[k])) return 1;
    return 0;
}

/* the operand is register r, or an address based on it */
static int names(char *a, char *r)
{
    int n = (int)strlen(a), m = (int)strlen(r);
    if (!strcmp(a, r)) return 1;
    return n > m + 2 && a[n - 1] == ')' && a[n - m - 2] == '(' && !strncmp(a + n - m - 1, r, m);
}

/* register r on this line: 1 read (or not understood), 2 written
 * without being read, 0 neither. A call reads the argument registers
 * and leaves the temporaries undefined; a return reads a0 and a1 */
int rv_pk_reg_use(struct pline *p, char *r)
{
    if (p->op[0] == '?' || p->op[0] == 0) return 1;
    if (mnem(p, "CALL") || mnem(p, "JALR") || mnem(p, "TAIL") || mnem(p, "ECALL")) return r[0] == 'a' ? 1 : r[0] == 't' ? 2 : 1;
    if (mnem(p, "RET") || mnem(p, "JR"))           /* the path ends: only a0 and a1 go on, as the result */
        return r[0] == 'a' && (r[1] == '0' || r[1] == '1') ? 1 : r[0] == 't' || r[0] == 'a' ? 2 : 1;
    if (mnem(p, "J")) return 0;
    if (is_branch(p) || is_store(p) || !rv_pk_writes_first(p)) {
        for (int k = 0; k < p->narg; k++) if (names(p->arg[k], r)) return 1;
        return 0;
    }
    for (int k = 1; k < p->narg; k++) if (names(p->arg[k], r)) return 1;
    if (p->narg > 0 && names(p->arg[0], r)) return strcmp(p->arg[0], r) ? 1 : 2;
    return 0;
}

/* the integer registers the line names are only read: stores,
 * branches, and floating point that writes no integer register (an
 * integer destination is in rv_pk_writes_first's list) */
int rv_pk_reads_only(struct pline *p)
{
    if (p->op[0] == '?' || p->op[0] == 0) return 0;
    if (is_store(p) || is_branch(p)) return 1;
    return p->op[0] == 'F' && !rv_pk_writes_first(p);
}

int rv_pk_add_kind(struct pline *p)
{
    if (p->narg != 3) return 0;
    return mnem(p, "ADDI") ? 1 : mnem(p, "ADD") ? 2 : 0;
}

/* the epilogue reads a0 (the result), a1 only when the result is two
 * words (a struct of 9 to 16 bytes), and no temporary */
static int ret_two;
void rv_pk_ret_two(int two) { ret_two = two; }
int rv_pk_live_at_end(char *r)
{
    if (r[0] == 'a' && r[1] == '1' && !r[2]) return ret_two;
    return !(r[0] == 't' || (r[0] == 'a' && r[1] >= '2'));
}

/* registers expressions use and variables never live in */
int rv_pk_scratch(char *r)
{
    if (r[0] == 'a') return r[1] >= '0' && r[1] <= '1' && !r[2];
    if (r[0] == 't') return r[1] >= '0' && r[1] <= '5' && !r[2];
    return 0;
}

int rv_pk_acc_use(struct pline *p)
{
    if (p->op[0] == '?' || p->op[0] == 0) return 1;
    if (mnem(p, "CALL") || mnem(p, "JALR") || mnem(p, "ECALL") || mnem(p, "TAIL") || mnem(p, "RET") ||
        mnem(p, "JR"))
        return 1;
    if (mnem(p, "J")) return 0;
    if (is_branch(p) || is_store(p) || !rv_pk_writes_first(p)) {
        for (int k = 0; k < p->narg; k++) if (names_a0(p->arg[k])) return 1;
        return 0;
    }
    for (int k = 1; k < p->narg; k++) if (names_a0(p->arg[k])) return 1;
    if (p->narg > 0 && names_a0(p->arg[0])) return strcmp(p->arg[0], "a0") ? 1 : 2;
    return 0;
}

int rv_pk_is_move(struct pline *p) { return mnem(p, "MV"); }
int rv_pk_is_acc(char *a) { return !strcmp(a, "a0"); }

/* a register an instruction may write: a1..a7, t0..t6, s1..s11 */
int rv_pk_plain_reg(char *a)
{
    if (a[0] == 'a') return a[1] >= '1' && a[1] <= '7' && !a[2];
    if (a[0] == 't') return a[1] >= '0' && a[1] <= '6' && !a[2];
    if (a[0] == 's') {
        if (a[1] >= '1' && a[1] <= '9' && !a[2]) return 1;
        return a[1] == '1' && (a[2] == '0' || a[2] == '1') && !a[3];
    }
    return 0;
}
