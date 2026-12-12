/* peep.h - the peephole engine (peep.c) and the table a target gives it.
 *
 * The engine knows labels, operands split at commas, jumps and
 * branches, and "the accumulator": the register every expression is
 * computed into. What each mnemonic does to the accumulator is the
 * target's table (trivm_peep.c for trivm).
 */
#ifndef PEEP_H
#define PEEP_H

struct pline {
    char *s;                    /* the line, without its newline */
    int len;
    int label;                  /* a label line ".L12:" */
    char op[12];                /* the mnemonic; "?" when not understood */
    char *arg[4];               /* operands (pointers into buf) */
    int narg;
    char buf[160];
    int target;                 /* jump/branch: index of the label line, or -1 */
    int dead;                   /* removed by the pass */
    char *repl;                 /* a rewritten line */
};

void peep_parse(struct pline *p);       /* split a line into mnemonic and operands */

/* the target's table */
enum { PK_OTHER, PK_JUMP, PK_BRANCH };   /* PK_JUMP/PK_BRANCH: the label is the last operand */
int pk_kind(struct pline *p);
int pk_acc_use(struct pline *p);        /* 1 reads the accumulator (or not understood),
                                         * 2 writes it without reading, 0 neither */
int pk_writes_first(struct pline *p);   /* the first operand is only written */
int pk_is_move(struct pline *p);        /* a register-to-register move */
int pk_is_acc(char *a);                 /* the operand is the accumulator register */
int pk_plain_reg(char *a);              /* the operand is a register */
int pk_reg_use(struct pline *p, char *r);   /* register r, as pk_acc_use for the accumulator;
                                            * -1: the target does not tell */
int pk_scratch(char *r);                /* a register only expressions use, not variables */
int pk_live_at_end(char *r);            /* the body ends (its epilogue follows): r is read */
int pk_add_kind(struct pline *p);       /* 1 add immediate "rd, rs, imm", 2 add registers
                                         * "rd, rs1, rs2", 0 neither (or not told) */
int pk_reads_only(struct pline *p);     /* every register operand of the propagated kind is
                                         * only read (stores, branches) */
#endif
