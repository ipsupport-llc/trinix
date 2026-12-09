/* rv64.h - the riscv64 back end's declarations (rv64_*.c;
 * docs/TOOLCHAIN-RV64.md §3).
 *
 * target.c dispatches the be_* hooks and the tgt_* rules of riscv64 to
 * the rv_* entry points below. Inside the back end: every expression is
 * computed into a0 (the accumulator); a1 is the second operand, t0..t2
 * scratch, t6 builds addresses whose offset does not fit 12 bits; a
 * value that must survive a subexpression goes to a spill slot in the
 * frame chosen by depth (sp never moves after the prologue); register
 * homes are s1..s11 (regs.c); s0 is the frame pointer (the entry sp).
 * A struct-typed expression yields its address, as on trivm.
 */
#ifndef RV64_H
#define RV64_H

/* registers by number (x0..x31) */
enum { RZERO = 0, RRA = 1, RSP = 2, RT0 = 5, RT1 = 6, RT2 = 7, RS0 = 8, RS1 = 9,
       RA0 = 10, RA1 = 11, RT3 = 28, RT6 = 31 };

/* rv64_types.c: the data model and constants */
void rv_types(void);
struct type *rv_ctype(int ct);
int rv_fold(int op, struct cval *a, struct cval *b, struct type *t, struct cval *r);
void rv_convert_cv(struct cval *v, struct type *to);
struct type *rv_lit_type(struct node *n, int uns, int longs, int dec);
int rv_str_units(long *s, int n, int cap);
long rv_align(struct type *t);
void rv_layout(struct type *t);

/* rv64_frame.c: functions, statements, data (the be_* hooks) */
void rv_file_begin(char *src);
void rv_file_end(void);
void rv_func_begin(struct sym *fn);
long rv_param_home(struct type *t);
void rv_func_end(struct sym *fn, int ret_label, struct sym **pregs, int npregs);
void rv_return(struct node *e, struct type *rettype);
long rv_switch_value(struct node *v);
void rv_switch(long slot, long *vals, int *labels, int n, int deflabel);
void rv_switch_lt(long slot, long val, int label);
void rv_goto(char *name);
int rv_jump_line(char *buf, int size, int l);
long rv_frame_slot(long size);
int rv_nregs(void);
struct pline;
int rv_pk_kind(struct pline *p);
int rv_pk_acc_use(struct pline *p);
int rv_pk_writes_first(struct pline *p);
int rv_pk_is_move(struct pline *p);
int rv_pk_is_acc(char *a);
int rv_pk_plain_reg(char *a);
int rv_pk_reg_use(struct pline *p, char *r);
int rv_pk_scratch(char *r);
int rv_pk_live_at_end(char *r);
int rv_pk_reads_only(struct pline *p);
int rv_pk_add_kind(struct pline *p);
void rv_pk_ret_two(int two);

/* alloc.c: registers by liveness over a finished function */
struct rv_obj { long off, size; };     /* a frame object off s0 */
char *rv_alloc(char *body, long *n, struct rv_obj *objs, int nobj, int *saved, int *nsaved);
int rv_regnum(int i);
int rv_reg_ok(struct type *t);
void rv_data(char *label, struct type *t, struct ditem *d, int n, int isstatic);
void rv_bss(char *label, long size, int isstatic);
void rv_local_init(long off, struct type *t, struct item *items, int n, int reg);
void rv_strings(void);
void rv_spill_reset(void);
long rv_temp(long size);                /* a frame slot for the expression generator */
long rv_sret_home(void);                /* where the hidden result pointer is kept */
long rv_va_first(void);                 /* the first unnamed argument's slot */
void rv_note_out(long bytes);           /* a call's stack arguments */
long rv_frame_sa(void);
long rv_frame_out(void);
int rv_frame_variadic(void);
int rv_frame_bigp(int k, long *from, long *to, long *size, long *align);
struct type *rv_frame_ptype(long home);

/* rv64_ops.c: registers, memory, constants, conversions, operators */
char *rn(int r);
void rv_mem(char *op, int r, long off, int base);
void rv_addi(int rd, int rs, long v);
void rv_li(int r, struct cval *c);
void rv_push(int r);
void rv_pop(int r);
void rv_push_mem(int r);
void rv_call_saves(void);
void rv_call_restores(void);
long rv_spill_slot(int depth);
extern int rv_depth;
int rv_is_aggr(struct type *t);
int rv_size(struct type *t);
int rv_uns(struct type *t);
char *rv_ld(struct type *t);
char *rv_st(struct type *t);
void rv_conv(int r, struct type *dst, struct type *src);
void rv_copy(long size, long align);
int rv_const_rep(struct node *n, struct type *ot, long *v);
void rv_binop(int op, struct type *ot, int uns, struct node *b);
void rv_binop_ab(int op, struct type *ot, int uns);
void rv_cmp_operands(struct node *n, struct type **ot);

/* rv64_expr.c */
void rv_expr(struct node *n);
void rv_void(struct node *n);
void rv_cond(struct node *n, int label, int jump_if);
void rv_addr(struct node *n);
int rv_simple(struct node *n);
void rv_simple_into(struct node *n, int r);
int rv_regof(struct node *n);

/* rv64_float.c: float and double (bits in integer registers) */
void rv_fconst(struct node *n, int r);
void rv_ftruth(int r, struct type *t, int eq);
void rv_fneg(int r, struct type *t);
void rv_fconv(int r, struct type *dst, struct type *src);
void rv_fbin(int op, struct type *ot, struct node *b);
void rv_fstep(struct type *t, long step);

/* rv64_call.c: calls, assignments, ++ and -- */
void rv_call(struct node *n);
void rv_assign(struct node *n);
void rv_opassign(struct node *n);
void rv_incdec(struct node *n, int post, int want);
#endif
