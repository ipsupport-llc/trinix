/* peep.c - x86-64's mnemonic table for the peephole engine (peep.c;
 * target.c's pk_* reach these), as rv64/peep.c is riscv64's.
 *
 * The accumulator is rax. The two-address machine makes most ALU
 * instructions read their first operand, so "writes first" is only
 * the moves, loads, LEA, LI/LA and the float-to-integer conversion
 * (a store is the same MOV with memory first). DIV, IDIV and CQO
 * read and write rax and rdx without naming them, a variable shift
 * reads cl, and SETcc writes one byte: each is told apart below,
 * and anything not understood counts as a read, so the pass leaves
 * a sequence alone when in doubt. The IR's emission does not pass
 * through the peephole (riscv64's does not either); this table
 * serves the text back end.
 */
#include "../trc.h"
#include "../peep.h"
#include "x86_64.h"

static int mnem(struct pline *p, char *m) { return !strcmp(p->op, m); }

static int is_regname(char *a)
{
    static char *g[] = { "rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi",
                         "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15", 0 };
    for (int k = 0; g[k]; k++) if (!strcmp(a, g[k])) return 1;
    return 0;
}

static int is_branch(struct pline *p) { return p->op[0] == 'J' && !mnem(p, "JMP"); }

static int is_store(struct pline *p)
{
    return p->narg > 0 && strchr(p->arg[0], '(') &&
           (mnem(p, "MOVB") || mnem(p, "MOVW") || mnem(p, "MOVL") || mnem(p, "MOVQ"));
}

int x_pk_kind(struct pline *p)
{
    if (mnem(p, "JMP")) return PK_JUMP;         /* the body's jumps are to labels */
    if (is_branch(p)) return PK_BRANCH;
    return PK_OTHER;
}

/* the first operand is a register the instruction only writes (a
 * store's first operand is memory; MOVW and MOVB to a register
 * would write only part of it and are never emitted) */
int x_pk_writes_first(struct pline *p)
{
    static char *ok[] = { "MOVQ", "MOVL", "MOVD", "MOVZBQ", "MOVSBQ", "MOVZWQ", "MOVSWQ", "MOVSLQ",
                          "LEA", "LI", "LA", "CVTTSD2SI", "CVTTSS2SI", 0 };
    if (!p->narg || !is_regname(p->arg[0])) return 0;
    for (int k = 0; ok[k]; k++) if (mnem(p, ok[k])) return 1;
    return 0;
}

/* the operand is register r, or an address based on it */
static int names(char *a, char *r)
{
    int n = (int)strlen(a), m = (int)strlen(r);
    if (!strcmp(a, r)) return 1;
    if (!strcmp(r, "rcx") && !strcmp(a, "cl")) return 1;    /* a shift's count */
    return n > m + 2 && a[n - 1] == ')' && a[n - m - 2] == '(' && !strncmp(a + n - m - 1, r, m);
}

/* the instruction uses rax:rdx (division) or writes one byte of a
 * register (SETcc): the register is both read and written */
static int implicit(struct pline *p)
{
    return mnem(p, "DIVQ") || mnem(p, "IDIVQ") || mnem(p, "DIVL") || mnem(p, "IDIVL") ||
           mnem(p, "CQO") || !strncmp(p->op, "SET", 3);
}

static int caller_saved(char *r)
{
    static char *c[] = { "rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11", 0 };
    for (int k = 0; c[k]; k++) if (!strcmp(r, c[k])) return 1;
    return 0;
}

static int arg_reg(char *r)
{
    static char *c[] = { "rdi", "rsi", "rdx", "rcx", "r8", "r9", 0 };
    for (int k = 0; c[k]; k++) if (!strcmp(r, c[k])) return 1;
    return 0;
}

/* register r on this line: 1 read (or not understood), 2 written
 * without being read, 0 neither. A call reads the argument
 * registers and leaves the caller-saved ones undefined. */
int x_pk_reg_use(struct pline *p, char *r)
{
    if (p->op[0] == '?' || p->op[0] == 0) return 1;
    if (mnem(p, "CALL")) {
        if (arg_reg(r)) return 1;
        for (int k = 0; k < p->narg; k++) if (names(p->arg[k], r)) return 1;
        return caller_saved(r) ? 2 : 1;
    }
    if (x_pk_kind(p) != PK_OTHER) {             /* jumps and branches read no register */
        for (int k = 0; k < p->narg; k++) if (is_regname(p->arg[k]) && names(p->arg[k], r)) return 1;
        return 0;
    }
    if (implicit(p) && (!strcmp(r, "rax") || !strcmp(r, "rdx"))) return 1;
    if (!strncmp(p->op, "SET", 3) && p->narg && names(p->arg[0], r)) return 1;
    if (is_store(p) || !x_pk_writes_first(p)) {
        for (int k = 0; k < p->narg; k++) if (names(p->arg[k], r)) return 1;
        return 0;
    }
    for (int k = 1; k < p->narg; k++) if (names(p->arg[k], r)) return 1;
    if (p->narg > 0 && names(p->arg[0], r)) return strcmp(p->arg[0], r) ? 1 : 2;
    return 0;
}

/* every general register the line names is only read: stores,
 * comparisons, and the SSE lines whose destination is an xmm
 * register (their register operand, if any, is a source) */
int x_pk_reads_only(struct pline *p)
{
    if (p->op[0] == '?' || p->op[0] == 0) return 0;
    if (is_store(p) || is_branch(p)) return 1;
    if (mnem(p, "CMPQ") || mnem(p, "CMPL") || mnem(p, "TESTQ") || mnem(p, "TESTL") ||
        mnem(p, "UCOMISD") || mnem(p, "UCOMISS")) return 1;
    return p->narg > 0 && !strncmp(p->arg[0], "xmm", 3);
}

/* the add forms are two-address (or LEA): the engine's address
 * folding has no shape here */
int x_pk_add_kind(struct pline *p) { (void)p; return 0; }

/* the epilogue reads rax (the result) and rdx (its second word,
 * kept always), and no caller-saved register */
int x_pk_live_at_end(char *r)
{
    if (!strcmp(r, "rax") || !strcmp(r, "rdx")) return 1;
    return !caller_saved(r);
}

/* registers expressions use and variables never live in */
int x_pk_scratch(char *r)
{
    return !strcmp(r, "rax") || !strcmp(r, "rcx") || !strcmp(r, "r10") || !strcmp(r, "r11");
}

int x_pk_acc_use(struct pline *p)
{
    if (p->op[0] == '?' || p->op[0] == 0) return 1;
    if (mnem(p, "CALL") || implicit(p)) return 1;
    if (x_pk_kind(p) != PK_OTHER) return 0;
    if (is_store(p) || !x_pk_writes_first(p)) {
        for (int k = 0; k < p->narg; k++) if (names(p->arg[k], "rax")) return 1;
        return 0;
    }
    for (int k = 1; k < p->narg; k++) if (names(p->arg[k], "rax")) return 1;
    if (p->narg > 0 && names(p->arg[0], "rax")) return strcmp(p->arg[0], "rax") ? 1 : 2;
    return 0;
}

/* a register-to-register move (MOVL is a conversion: it zeroes
 * the top half, so it is not one) */
int x_pk_is_move(struct pline *p)
{
    return mnem(p, "MOVQ") && p->narg == 2 && is_regname(p->arg[0]) && is_regname(p->arg[1]);
}

int x_pk_is_acc(char *a) { return !strcmp(a, "rax"); }

/* a register an instruction may write: any but rax, rsp and rbp */
int x_pk_plain_reg(char *a)
{
    return is_regname(a) && strcmp(a, "rax") && strcmp(a, "rsp") && strcmp(a, "rbp");
}
