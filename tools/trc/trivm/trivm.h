/* trivm.h - the trivm back end's own declarations (trivm_*.c).
 *
 * The front end reaches the back end only through the be_* hooks in
 * trc.h, which target.c dispatches to the tv_* entry points below; the
 * rest is shared by the trivm files alone: the expression generator,
 * its operators and its helpers.
 */
#ifndef TRIVM_H
#define TRIVM_H

/* the entry points (trivm_frame.c, trivm_peep.c): be_* and pk_* of trivm */
void tv_file_begin(char *src);
void tv_file_end(void);
void tv_func_begin(struct sym *fn);
long tv_param_home(struct type *t);
void tv_func_end(struct sym *fn, int ret_label, struct sym **pregs, int npregs);
void tv_expr(struct node *n);
void tv_void(struct node *n);
void tv_branch(struct node *n, int label, int jump_if);
void tv_return(struct node *e, struct type *rettype);
long tv_switch_value(struct node *v);
void tv_switch(long slot, long *vals, int *labels, int n, int deflabel);
void tv_switch_lt(long slot, long val, int label);
void tv_goto(char *name);
int tv_jump_line(char *buf, int size, int l);
long tv_frame_slot(long size);
int tv_nregs(void);
int tv_regnum(int i);
int tv_reg_ok(struct type *t);
void tv_data(char *label, struct type *t, struct ditem *d, int n, int isstatic);
void tv_bss(char *label, long size, int isstatic);
void tv_local_init(long off, struct type *t, struct item *items, int n, int reg);
void tv_strings(void);
struct pline;
int tv_pk_kind(struct pline *p);
int tv_pk_acc_use(struct pline *p);
int tv_pk_writes_first(struct pline *p);
int tv_pk_is_move(struct pline *p);
int tv_pk_is_acc(char *a);
int tv_pk_plain_reg(char *a);
int tv_pk_reg_use(struct pline *p, char *r);
int tv_reg_operand(struct pline *p, int k);
int tv_pk_reads_only(struct pline *p);
int tv_pk_add_kind(struct pline *p);
void tv_pk_ret_wide(int wide);
int tv_pk_live_at_end(char *r);
int tv_pk_scratch(char *r);

/* alloc.c: registers by liveness over a finished body */
struct tv_obj { long off, size; };     /* a frame object: offset off fp, size in trytes */
char *tv_alloc(char *body, long *n, struct tv_obj *objs, int nobj, int *saved, int *nsaved);

#define LIM12 265720L                   /* a 12-trit immediate */
#define LIM17 64570080L                 /* a 17-trit immediate */

/* trivm_expr.c */
void gen_expr(struct node *n);
void gen_void(struct node *n);
void gen_cond(struct node *n, int false_label, int jump_if);
void gen_addr(struct node *n);
void gen_simple(struct node *n, int r);
void gen_copy(long size);
void gen_store_local(long off, struct type *t);
int is_char(struct type *t);
char *tv_ld(struct type *t);
char *tv_st(struct type *t);
int is_aggr(struct type *t);
int is_local_scalar(struct node *n);
int is_global_scalar(struct node *n);
struct node *tv_bare(struct node *n);
int tv_simple(struct node *n);
int regof(struct node *n);
int indexed(struct node *addr, struct type *t, struct node **base, struct node **idx, long *d);
int reg_lvalue(struct node *lv, int *r, long *o, long *inc);
int right_first(int op, struct node *a, struct node *b, long um);

/* trivm_ops.c */
extern long umod_ctx;
void note_helper(char *h);
void emit_helper_externs(void);
int tv_unsigned(struct type *t);
int fits12(long v);
void tv_li(int r, long v);
char *cond_name(int op, int negate);
int is_cmp(int op);
char *tname(int op);
void binop(int op, int ra, struct node *b);
void binop_r1(int op, struct node *b);
void wrap_r1(long m);
void gen_convert(struct type *dst, struct type *src);

/* trivm_assign.c */
void gen_assign(struct node *n);
void gen_opassign(struct node *n, int want);
void gen_incdec(struct node *n, int post, int want);
void gen_call(struct node *n);
void gen_call_value(struct node *n);

/* trivm_wide.c */
void gen_wide(struct node *n);
void gen_wide_test(struct node *n);
void gen_wide_cmp(struct node *n);
void gen_dbl(struct node *n);
void gen_fp_test(struct node *n);
void gen_fp_cmp(struct node *n, int *op);
long new_temp(long size);

/* trivm_frame.c */
void emit_strings(void);

#endif
