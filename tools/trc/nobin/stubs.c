/* nobin/stubs.c - the binary back ends' entry points in a trc built for
 * the ternary machine.
 *
 * trc's shared parts (lexer, preprocessor, parser, types, cval, the
 * peephole engine, the trivm back end) are written in the subset of C
 * that means the same on trivm and on a binary machine: no unsigned
 * arithmetic, no bit operations (tritwise on trivm), no floating point,
 * no unions. The binary back ends (tools/trc/rv64/, and what follows it)
 * are plain C (owner, 2026-12-07) and are left out of a trc that runs
 * on trivm: such a trc compiles for trivm only, and these stubs only
 * satisfy target.c's dispatch, which never reaches them there (the
 * riscv64 entry of its target table is left out as well).
 */
#include "../trc.h"
#include "../rv64/rv64.h"
#include "../x86_64/x86_64.h"

static void nobin(void) { fatal("internal: this trc runs on trivm and has no binary back end", 0); }

long rv_align(struct type *t) { nobin(); return 0; }
void rv_bss(char *label, long size, int isstatic) { nobin(); }
void rv_cond(struct node *n, int label, int jump_if) { nobin(); }
void rv_convert_cv(struct cval *v, struct type *to) { nobin(); }
struct type *rv_ctype(int ct) { nobin(); return 0; }
void rv_data(char *label, struct type *t, struct ditem *d, int n, int isstatic) { nobin(); }
void rv_expr(struct node *n) { nobin(); }
void rv_file_begin(char *src) { nobin(); }
void rv_file_end(void) { nobin(); }
int rv_fold(int op, struct cval *a, struct cval *b, struct type *t, struct cval *r) { nobin(); return 0; }
long rv_frame_slot(long size) { nobin(); return 0; }
void rv_func_begin(struct sym *fn) { nobin(); }
void rv_func_end(struct sym *fn, int ret_label, struct sym **pregs, int npregs) { nobin(); }
void rv_goto(char *name) { nobin(); }
int rv_jump_line(char *buf, int size, int l) { nobin(); return 0; }
void rv_layout(struct type *t) { nobin(); }
struct type *rv_lit_type(struct node *n, int uns, int longs, int dec) { nobin(); return 0; }
void rv_local_init(long off, struct type *t, struct item *items, int n, int reg) { nobin(); }
int rv_nregs(void) { nobin(); return 0; }
long rv_param_home(struct type *t) { nobin(); return 0; }
int rv_pk_acc_use(struct pline *p) { nobin(); return 0; }
int rv_pk_add_kind(struct pline *p) { nobin(); return 0; }
int rv_pk_is_acc(char *a) { nobin(); return 0; }
int rv_pk_is_move(struct pline *p) { nobin(); return 0; }
int rv_pk_kind(struct pline *p) { nobin(); return 0; }
int rv_pk_live_at_end(char *r) { nobin(); return 0; }
int rv_pk_plain_reg(char *a) { nobin(); return 0; }
int rv_pk_reads_only(struct pline *p) { nobin(); return 0; }
int rv_pk_reg_use(struct pline *p, char *r) { nobin(); return 0; }
int rv_pk_scratch(char *r) { nobin(); return 0; }
int rv_pk_writes_first(struct pline *p) { nobin(); return 0; }
int rv_reg_ok(struct type *t) { nobin(); return 0; }
int rv_regnum(int i) { nobin(); return 0; }
void rv_return(struct node *e, struct type *rettype) { nobin(); }
int rv_str_units(long *s, int n, int cap) { nobin(); return 0; }
void rv_strings(void) { nobin(); }
void rv_switch(long slot, long *vals, int *labels, int n, int deflabel) { nobin(); }
void rv_switch_lt(long slot, long val, int label) { nobin(); }
long rv_switch_value(struct node *v) { nobin(); return 0; }
void rv_types(void) { nobin(); }
void rv_void(struct node *n) { nobin(); }
long rv_va_first(void) { nobin(); return 0; }

/* x86_64 (tools/trc/x86_64/) */
long x_align(struct type *t) { nobin(); return 0; }
void x_bss(char *label, long size, int isstatic) { nobin(); }
void x_cond(struct node *n, int label, int jump_if) { nobin(); }
void x_convert_cv(struct cval *v, struct type *to) { nobin(); }
struct type * x_ctype(int ct) { nobin(); return 0; }
void x_data(char *label, struct type *t, struct ditem *d, int n, int isstatic) { nobin(); }
void x_expr(struct node *n) { nobin(); }
void x_file_begin(char *src) { nobin(); }
void x_file_end(void) { nobin(); }
int x_fold(int op, struct cval *a, struct cval *b, struct type *t, struct cval *r) { nobin(); return 0; }
long x_frame_slot(long size) { nobin(); return 0; }
void x_func_begin(struct sym *fn) { nobin(); }
void x_func_end(struct sym *fn, int ret_label, struct sym **pregs, int npregs) { nobin(); }
void x_goto(char *name) { nobin(); }
int x_jump_line(char *buf, int size, int l) { nobin(); return 0; }
void x_layout(struct type *t) { nobin(); }
struct type * x_lit_type(struct node *n, int uns, int longs, int dec) { nobin(); return 0; }
void x_local_init(long off, struct type *t, struct item *items, int n, int reg) { nobin(); }
int x_nregs(void) { nobin(); return 0; }
long x_param_home(struct type *t) { nobin(); return 0; }
int x_pk_acc_use(struct pline *p) { nobin(); return 0; }
int x_pk_add_kind(struct pline *p) { nobin(); return 0; }
int x_pk_is_acc(char *a) { nobin(); return 0; }
int x_pk_is_move(struct pline *p) { nobin(); return 0; }
int x_pk_kind(struct pline *p) { nobin(); return 0; }
int x_pk_live_at_end(char *r) { nobin(); return 0; }
int x_pk_plain_reg(char *a) { nobin(); return 0; }
int x_pk_reads_only(struct pline *p) { nobin(); return 0; }
int x_pk_reg_use(struct pline *p, char *r) { nobin(); return 0; }
int x_pk_scratch(char *r) { nobin(); return 0; }
int x_pk_writes_first(struct pline *p) { nobin(); return 0; }
int x_reg_ok(struct type *t) { nobin(); return 0; }
int x_regnum(int i) { nobin(); return 0; }
void x_return(struct node *e, struct type *rettype) { nobin(); }
int x_str_units(long *s, int n, int cap) { nobin(); return 0; }
void x_strings(void) { nobin(); }
void x_switch(long slot, long *vals, int *labels, int n, int deflabel) { nobin(); }
void x_switch_lt(long slot, long val, int label) { nobin(); }
long x_switch_value(struct node *v) { nobin(); return 0; }
void x_types(void) { nobin(); }
void x_void(struct node *n) { nobin(); }
