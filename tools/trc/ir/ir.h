/* ir.h - trc's middle end for the byte machines (docs/TOOLCHAIN-RV64.md).
 *
 * A function is a list of blocks; a block a list of instructions on
 * virtual registers and ends in one terminator (jump, branch, return).
 * Registers 0..IR_PHYS-1 are the machine's own, in the target's
 * numbering (riscv64's x0..x31, x86-64's encodings rax=0..r15=15),
 * used where the calling convention fixes one (arguments, results,
 * the frame base, sp); IR_VAR and up are virtual: a variable regs.c
 * gave a home (IR_VAR + its number) or a temporary (IR_TMP and up).
 * The instructions are the byte machines' integer operations in a
 * uniform three-address form; what is machine in them (the registers
 * and their classes, the calling convention, the frame, the
 * immediate range, emission) is the target's, behind struct
 * ir_target (mach.c). Floating point keeps the text back ends'
 * convention: a value's bits in an integer register, the arithmetic
 * through the FP registers at emission (ft0/ft1, xmm0/xmm1).
 *
 * This part of trc is plain C (two schemes, trc.h): bit sets are
 * unsigned words. A trc built for trivm leaves it out.
 */
#ifndef IR_H
#define IR_H

#define IR_PHYS 32                      /* machine registers are 0..IR_PHYS-1 */
#define IR_VAR 64                       /* regs.c's homes: IR_VAR + its number */
#define IR_TMP 1024                     /* temporaries */
#define IR_XZERO 63                     /* x86-64's zero register: a pseudo the
                                         * allocator colours like a virtual
                                         * register, defined once at entry
                                         * (the machine has no zero register) */

enum {
    I_NOP,
    I_LI,       /* d = cv */
    I_LA,       /* d = &sym */
    I_MOV,      /* d = a */
    I_BIN,      /* d = a op b (sub OP_ADD..OP_XOR; w: 32-bit form; uns) */
    I_BINI,     /* d = a op imm */
    I_SET,      /* d = a cmp b (sub OP_EQ..OP_GE; uns) */
    I_SETI,     /* d = a cmp imm */
    I_EXT,      /* d = a extended from sub bits (uns: zero), sub 1: a != 0 */
    I_NEG,      /* d = -a (w) */
    I_NOT,      /* d = ~a */
    I_LOAD,     /* d = mem[a + imm], sub bytes, uns */
    I_STORE,    /* mem[a + imm] = b, sub bytes */
    I_FBIN,     /* d = a fop b (sub OP_ADD..OP_DIV), fd: double */
    I_FCMP,     /* d = a fcmp b (sub OP_EQ..OP_GE), fd */
    I_FNEG,     /* d = -a, fd */
    I_FTRUTH,   /* d = (a != 0.0), fd; sub 1: (a == 0.0) */
    I_FCVT,     /* d = a converted: from/to kinds (IRK_*) in sub (to) and imm (from) */
    I_CALL,     /* call sym, or the address in a; uses: the argument registers */
    I_JMP,      /* to block t1 */
    I_BR,       /* a cmp b (sub OP_EQ..OP_GE, uns) ? t1 : t2 */
    I_RET,      /* uses: a0 (and a1) */
    I_PHI       /* d = phi(args[k] from pred k) */
};

/* value kinds for I_FCVT */
enum { IRK_I32, IRK_U32, IRK_I64, IRK_U64, IRK_F, IRK_D };

struct ins {
    int op, sub;
    int w, uns, fd;
    int d, a, b;
    long imm;
    struct cval cv;
    char *sym;
    int *uses, nuses;                   /* I_CALL, I_RET: fixed registers read; I_PHI: args */
    int t1, t2;                         /* I_JMP, I_BR: target blocks */
};

struct block {
    struct ins *ins;
    int n, cap;
    int placed;                         /* in the function's order (a label defines it there) */
    int succ[2], nsucc;
    int *pred, npred, cpred;
    int idom, depth, rpo;               /* dominator, loop depth, reverse postorder number */
    unsigned long *in, *out;            /* live sets (ra.c) */
};

struct irfn {
    struct block *b;
    int nb, cb;
    int *order, norder, corder;         /* blocks in layout order */
    int cur;                            /* the block instructions go to */
    int ntmp;                           /* next temporary */
    int calls;                          /* the function calls something */
    int ret_two;                        /* the result is two words (a0:a1) */
    long out_max;                       /* bytes of stack arguments a call passes */
};

extern struct irfn F;
extern int ir_on;

/* mach.c: what is machine in the IR, one table per byte-machine
 * target. ir_begin picks the table of T (ir_mach_init); the passes
 * and lowering read it through IRT and name no machine register,
 * set or frame fact of their own. */
struct ir_target {
    int zero;                           /* a register reading 0 (riscv64 x0; x86-64 IR_XZERO) */
    int sp, fp;                         /* the stack pointer, the frame base */
    int scratch;                        /* kept from the allocator for emission */
    int argregs[8], nargregs;           /* argument registers, in order */
    int retregs[2];                     /* the result's two words */
    const int *colours;                 /* the allocatable registers, caller-saved first */
    int ncolours;
    const int *clobbered;               /* what a call defines (the caller-saved set) */
    int nclobbered;
    const int *csaved;                  /* the callee-saved allocatable registers */
    int ncsaved;
    long imm_lo, imm_hi;                /* the immediate/displacement range folding uses */
    int fext;                           /* a float's bits are zero-extended (x86-64) */
    /* the text back end's value facts and frame */
    int (*size)(struct type *t);
    int (*uns)(struct type *t);
    int (*is_aggr)(struct type *t);
    long (*align)(struct type *t);
    int (*const_rep)(struct node *n, struct type *ot, long *v);
    void (*cmp_operands)(struct node *n, struct type **ot);
    long (*temp)(long size);
    void (*note_out)(long bytes);
    long (*sret_home)(void);
    long (*frame_sa)(void);
    long (*frame_out)(void);
    int (*frame_variadic)(void);
    int (*frame_bigp)(int k, long *from, long *to, long *size, long *align);
    struct type *(*frame_ptype)(long home);
    /* extra machine registers an instruction defines beyond its
     * operands (x86-64: division's rax:rdx, a variable shift's rcx);
     * into d, the count back (0 on riscv64) */
    int (*extra_defs)(struct ins *p, int *d);
    void (*emit)(struct sym *fn, int *saved, int nsaved);
};

extern const struct ir_target *IRT;
void ir_mach_init(void);
int ir_fits_imm(long v);

/* build.c */
void *ir_malloc(long n);
void *ir_calloc(long n, long size);
void *ir_realloc(void *q, long n);
void ir_begin(void);
int ir_tmp(void);
struct ins *ir_add(int op);
int ir_block(void);
int ir_label_block(int label);
void ir_place(int b);
void ir_label(int label);
void ir_jump_label(int label);
void ir_jump(int b);
void ir_br(int cmp, int uns, int a, int b, int to, int other);
int ir_terminated(void);
long ir_mark(void);
int ir_since(long mark);
void ir_cut(long mark);
void ir_named(char *name);
int ir_named_block(char *name);
void ir_dump(char *title);
int ir_li(long v);
int ir_licv(struct cval *c);
int ir_mov(int a);
void ir_mov_to(int d, int a);
int ir_bin(int op, int w, int uns, int a, int b);
int ir_bini(int op, int w, int uns, int a, long imm);
int ir_load(int bytes, int uns, int base, long off);
void ir_store(int bytes, int val, int base, long off);
int ir_ext(int bits, int uns, int a);

/* lower.c: the byte machines' be_* hooks under the IR */
void ir_func_begin(struct sym *fn);
long ir_param_home(struct type *t);
void ir_func_end(struct sym *fn, int ret_label, struct sym **pregs, int npregs);
void ir_expr(struct node *n);
void ir_void(struct node *n);
void ir_cond(struct node *n, int label, int jump_if);
void ir_return(struct node *e, struct type *rettype);
long ir_switch_value(struct node *v);
void ir_switch(long slot, long *vals, int *labels, int n, int deflabel);
void ir_switch_lt(long slot, long val, int label);
void ir_goto(char *name);
int ir_jump_line(char *buf, int size, int l);
void ir_local_init(long off, struct type *t, struct item *items, int n, int reg);
int ir_nregs(void);
int ir_regnum(int i);

/* cfg.c: edges, order, dominators, loops; ssa.c and opt.c: SSA and its passes */
void ir_cfg(void);
void ir_ssa(void);
void ir_opt(void);
void ir_unssa(void);

/* ra.c: registers; emit_rv.c / emit_x86.c: the targets' text */
void ir_regalloc(int *saved, int *nsaved);
void ir_emit_rv(struct sym *fn, int *saved, int nsaved);
void ir_emit_x86(struct sym *fn, int *saved, int nsaved);
int ir_ins_uses(struct ins *p, int *u);
int ir_ins_defs(struct ins *p, int *d);
#endif
