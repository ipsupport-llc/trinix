/* x86_64.h - the x86-64 back end's declarations (docs/PORT-X86-64.md §2).
 *
 * target.c dispatches the be_* hooks and the tgt_* rules of x86_64 to
 * the x_* entry points below. Inside the back end (riscv64's shape,
 * tools/trc/rv64/): every expression is computed into rax (the
 * accumulator); rcx is the second operand (and the shift count), r10
 * and r11 scratch; a value that must survive a subexpression goes to
 * a spill slot in the frame chosen by depth (rsp never moves after
 * the prologue); register homes are rbx and r12..r15 (regs.c); rbp
 * is the address of the first stack argument. A struct-typed
 * expression yields its address, as on trivm. Arguments follow the
 * System V AMD64 order rdi, rsi, rdx, rcx, r8, r9, then the stack; a
 * float or double travels as its bit pattern in those registers and
 * only its arithmetic goes through xmm0 and xmm1.
 */
#ifndef X86_64_H
#define X86_64_H

/* registers by their encoding number */
enum { RAX = 0, RCX = 1, RDX = 2, RBX = 3, XRSP = 4, RBP = 5, RSI = 6, RDI = 7,
       R8R = 8, R9R = 9, XT0 = 10, XT1 = 11 };

/* types.c: the data model and constants */
void x_types(void);
struct type *x_ctype(int ct);
int x_fold(int op, struct cval *a, struct cval *b, struct type *t, struct cval *r);
void x_convert_cv(struct cval *v, struct type *to);
struct type *x_lit_type(struct node *n, int uns, int longs, int dec);
int x_str_units(long *s, int n, int cap);
long x_align(struct type *t);
void x_layout(struct type *t);

/* frame.c: functions, statements, data (the be_* hooks) */
void x_file_begin(char *src);
void x_file_end(void);
void x_func_begin(struct sym *fn);
long x_param_home(struct type *t);
void x_func_end(struct sym *fn, int ret_label, struct sym **pregs, int npregs);
void x_return(struct node *e, struct type *rettype);
long x_switch_value(struct node *v);
void x_switch(long slot, long *vals, int *labels, int n, int deflabel);
void x_switch_lt(long slot, long val, int label);
void x_goto(char *name);
int x_jump_line(char *buf, int size, int l);
long x_frame_slot(long size);
struct pline;
int x_pk_kind(struct pline *p);
int x_pk_acc_use(struct pline *p);
int x_pk_writes_first(struct pline *p);
int x_pk_is_move(struct pline *p);
int x_pk_is_acc(char *a);
int x_pk_plain_reg(char *a);
int x_pk_reg_use(struct pline *p, char *r);
int x_pk_scratch(char *r);
int x_pk_live_at_end(char *r);
int x_pk_reads_only(struct pline *p);
int x_pk_add_kind(struct pline *p);
int x_nregs(void);
int x_regnum(int i);
int x_reg_ok(struct type *t);
void x_data(char *label, struct type *t, struct ditem *d, int n, int isstatic);
void x_bss(char *label, long size, int isstatic);
void x_local_init(long off, struct type *t, struct item *items, int n, int reg);
void x_strings(void);
void x_spill_reset(void);
long x_temp(long size);                /* a frame slot for the expression generator */
long x_sret_home(void);                /* where the hidden result pointer is kept */
void x_note_out(long bytes);           /* a call's stack arguments */
/* the frame as x_func_begin and x_param_home laid it out, for the IR */
long x_frame_sa(void);
long x_frame_out(void);
int x_frame_variadic(void);
int x_frame_bigp(int k, long *from, long *to, long *size, long *align);
struct type *x_frame_ptype(long home);

/* ops.c: registers, memory, constants, conversions, operators */
char *xr(int r);                       /* a register's name (rv64's is rn) */
void x_ldmem(int r, struct type *t, long off, int base);
void x_stmem(int r, struct type *t, long off, int base);
void x_ldq(int r, long off, int base);
void x_stq(int r, long off, int base);
void x_lea(int rd, int base, long off);
void x_mov(int rd, int rs);
void x_li(int r, struct cval *c);
void x_push(int r);
void x_pop(int r);
long x_spill_slot(int depth);
extern int x_depth;
int x_is_aggr(struct type *t);
int x_size(struct type *t);
int x_uns(struct type *t);
void x_conv(int r, struct type *dst, struct type *src);
void x_copy(long size, long align);
void x_setcc(int r, char *cc);         /* r = the flags' answer, 0 or 1 */
int x_const_rep(struct node *n, struct type *ot, long *v);
void x_binop(int op, struct type *ot, int uns, struct node *b);
void x_cmp_operands(struct node *n, struct type **ot);

/* expr.c */
void x_expr(struct node *n);
void x_void(struct node *n);
void x_cond(struct node *n, int label, int jump_if);
void x_addr(struct node *n);
int x_simple(struct node *n);
void x_simple_into(struct node *n, int r);
int x_regof(struct node *n);

/* float.c: float and double (bits in integer registers, SSE arithmetic) */
void x_fconst(struct node *n, int r);
void x_ftruth(int r, struct type *t, int eq);
void x_fneg(int r, struct type *t);
void x_fconv(int r, struct type *dst, struct type *src);
void x_fbin(int op, struct type *ot, struct node *b);
void x_fstep(struct type *t, long step);

/* call.c: calls, assignments, ++ and -- */
void x_call(struct node *n);
void x_assign(struct node *n);
void x_opassign(struct node *n);
void x_incdec(struct node *n, int post, int want);
#endif
