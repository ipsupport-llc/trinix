/* trivm_peep.c - trivm's mnemonic table for the peephole engine (peep.c;
 * target.c's pk_* reach these).
 *
 * The accumulator is r1. CALL writes it (arguments are on the stack,
 * r1 = the result); RET reads it. Double-precision ops use register
 * pairs, so they count as reading everything.
 */
#include "../trc.h"
#include "../peep.h"

static int mnem(struct pline *p, char *m) { return !strcmp(p->op, m); }

static int is_r1(char *a)
{
    int n = (int)strlen(a);
    if (!strcmp(a, "r1")) return 1;
    return n >= 4 && !strcmp(a + n - 4, "(r1)");
}

int tv_pk_kind(struct pline *p)
{
    if (mnem(p, "J")) return PK_JUMP;
    if (mnem(p, "B")) return PK_BRANCH;
    return PK_OTHER;
}

int tv_pk_acc_use(struct pline *p)
{
    if (p->op[0] == '?' || p->op[0] == 0) return 1;
    if (mnem(p, "RET")) return 1;
    if (mnem(p, "CALL")) return 2;          /* arguments are on the stack; r1 = the result */
    if (p->op[0] == 'D' && strcmp(p->op, "DIV") && strcmp(p->op, "DIVI")) return 1;   /* pairs */
    if (mnem(p, "J") || mnem(p, "B")) return 0;
    int all_read = mnem(p, "STW") || mnem(p, "STT") || mnem(p, "STWX") || mnem(p, "STTX") ||
                   mnem(p, "CMP") || mnem(p, "CMPI") ||
                   mnem(p, "FCMP") || mnem(p, "PUSH") || mnem(p, "TINS");
    for (int k = all_read ? 0 : 1; k < p->narg; k++) if (is_r1(p->arg[k])) return 1;
    if (!all_read && p->narg > 0) {
        if (is_r1(p->arg[0])) return strcmp(p->arg[0], "r1") ? 1 : 2;
    }
    if (mnem(p, "TINS") && p->narg > 0 && !strcmp(p->arg[0], "r1")) return 1;
    return 0;
}

int tv_pk_writes_first(struct pline *p)
{
    static char *ok[] = { "ADD", "SUB", "MUL", "DIV", "MOD", "ADDI", "MULI", "DIVI", "MODI", "SHLI",
                          "SHL", "TMUL", "TMIN", "TMAX", "TDOT", "TSUM", "TEXT", "MOV", "MOVI", "LI",
                          "LDW", "LDT", "LDWX", "LDTX", "POP", "FADD", "FSUB", "FMUL", "FDIV", "FNEG", "FCVTIF",
                          "FCVTFI", 0 };
    for (int k = 0; ok[k]; k++) if (mnem(p, ok[k])) return 1;
    return 0;
}

int tv_pk_is_move(struct pline *p) { return mnem(p, "MOV"); }
int tv_pk_is_acc(char *a) { return !strcmp(a, "r1"); }

int tv_pk_plain_reg(char *a)
{
    if (a[0] != 'r' || !a[1]) return 0;
    for (char *c = a + 1; *c; c++) if (*c < '0' || *c > '9') return 0;
    return 1;
}

/* ---- registers by name: propagation and address folding (peep.c),
 * the liveness allocator (alloc.c) ----
 *
 * What the engine may assume of code this generator writes: every B
 * follows the CMP, CMPI or FCMP (or a named flag setter) it tests, never
 * a MOV, so deleting a MOV (an ADDI: it sets nz) between them does not
 * change a branch. A pass that turns a load or store into a MOV adds a
 * flag setter and has to check nz itself (alloc.c does). */

static int names(char *a, char *r)
{
    int n = (int)strlen(a), m = (int)strlen(r);
    if (!strcmp(a, r)) return 1;
    return n > m + 2 && a[n - 1] == ')' && a[n - m - 2] == '(' && !strncmp(a + n - m - 1, r, m);
}

/* operand k of p is in a register position (not a label, a symbol or
 * an immediate: a function may be called r16) */
int tv_reg_operand(struct pline *p, int k)
{
    if (mnem(p, "CALL") || mnem(p, "J") || mnem(p, "B") || mnem(p, "TRAP")) return 0;
    if (mnem(p, "MOVI") || mnem(p, "LUI") || mnem(p, "LI") || mnem(p, "CMPI")) return k == 0;
    if (mnem(p, "ADDI") || mnem(p, "MULI") || mnem(p, "DIVI") || mnem(p, "MODI") || mnem(p, "SHLI") ||
        mnem(p, "TEXT") || mnem(p, "TINS") || mnem(p, "JALR"))
        return k <= 1;
    if (mnem(p, "LDWX") || mnem(p, "LDTX") || mnem(p, "STWX") || mnem(p, "STTX")) return k <= 2;
    return 1;
}

static int is_store(struct pline *p)
{
    return mnem(p, "STW") || mnem(p, "STT") || mnem(p, "STWX") || mnem(p, "STTX");
}

/* the first operand is written and only written; the rest are read */
static int writes_only_first(struct pline *p)
{
    static char *ok[] = { "ADD", "SUB", "MUL", "DIV", "MOD", "SHL", "TMIN", "TMAX", "TMUL", "TSUM", "TDOT",
                          "ADDI", "MULI", "DIVI", "MODI", "SHLI", "TEXT", "LUI", "MOVI", "LI", "MOV",
                          "LDT", "LDW", "LDTX", "LDWX", "POP", "FADD", "FSUB", "FMUL", "FDIV", "FNEG",
                          "FSQRT", "FCVTIF", "FCVTFI", 0 };
    for (int k = 0; ok[k]; k++) if (mnem(p, ok[k])) return 1;
    return 0;
}

/* register r on this line: 1 read (or not understood), 2 written
 * without being read, 0 neither. A call reads its arguments from the
 * stack and returns in r1; it counts as reading every other register
 * (a value kept in a scratch register over a call is the generator's
 * business, not the peephole's). The pair instructions (D*: rN and
 * rN+1), CAS and anything unknown read everything. */
int tv_pk_reg_use(struct pline *p, char *r)
{
    static int off = -1;
    if (off < 0) off = getenv("TRC_NOREGTAB") != 0;   /* to tell the table's passes from the rest */
    if (off) return -1;
    if (p->op[0] == '?' || p->op[0] == 0) return 1;
    if (mnem(p, "CALL")) return !strcmp(r, "r1") ? 2 : 1;
    if (mnem(p, "JALR")) return 1;
    if (mnem(p, "J") || mnem(p, "B")) return 0;
    if (p->op[0] == 'D' && !mnem(p, "DIV") && !mnem(p, "DIVI")) return 1;
    if (mnem(p, "PUSH") || mnem(p, "POP")) {
        if (!strcmp(r, "sp")) return 1;
    }
    if (!writes_only_first(p)) {
        for (int k = 0; k < p->narg; k++) if (tv_reg_operand(p, k) && names(p->arg[k], r)) return 1;
        if (mnem(p, "CAS") || mnem(p, "TINS") || mnem(p, "CMP") || mnem(p, "CMPI") || mnem(p, "FCMP") ||
            mnem(p, "PUSH") || mnem(p, "NOP") || is_store(p))
            return 0;
        return 1;                       /* an instruction this table does not know */
    }
    for (int k = 1; k < p->narg; k++) if (tv_reg_operand(p, k) && names(p->arg[k], r)) return 1;
    if (p->narg > 0 && names(p->arg[0], r)) return strcmp(p->arg[0], r) ? 1 : 2;
    return 0;
}

/* the registers the line names are only read */
int tv_pk_reads_only(struct pline *p)
{
    if (p->op[0] == '?' || p->op[0] == 0) return 0;
    return is_store(p) || mnem(p, "CMP") || mnem(p, "CMPI") || mnem(p, "FCMP") || mnem(p, "PUSH") || mnem(p, "B");
}

int tv_pk_add_kind(struct pline *p)
{
    if (p->narg != 3) return 0;
    return mnem(p, "ADDI") ? 1 : mnem(p, "ADD") ? 2 : 0;
}

/* the epilogue reads r1 (the result) and r2 when the result is two
 * words; it restores the callee-saved registers itself */
static int ret_wide;
int tv_pk_scratch(char *r);
void tv_pk_ret_wide(int wide) { ret_wide = wide; }
int tv_pk_live_at_end(char *r)
{
    if (!strcmp(r, "r1")) return 1;
    if (!strcmp(r, "r2")) return ret_wide;
    return !tv_pk_scratch(r);
}

/* registers expressions use and variables never live in */
int tv_pk_scratch(char *r)
{
    if (r[0] != 'r' || !r[1]) return 0;
    if (r[1] >= '1' && r[1] <= '8' && !r[2]) return 1;
    return r[1] == '1' && r[2] == '5' && !r[3];
}
