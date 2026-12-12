/* target.h - the machines trc compiles for (docs/TOOLCHAIN-TARGETS.md §2).
 *
 * A target is a table of facts (the data model, predefined macros) and
 * a back end. The front end asks the target through T and the tgt_*
 * functions, and the back end through the be_* hooks of trc.h; target.c
 * dispatches both on T->id. --target=NAME picks it (default trivm).
 */
#ifndef TARGET_H
#define TARGET_H

enum { TGT_TRIVM = 1, TGT_RV64 = 2, TGT_X86_64 = 3 };

struct target {
    char *name;                 /* --target=NAME, the ARCH.md directory name */
    int id;
    int unit_trytes;            /* 1: sizes count trytes; 0: bytes */
    long word;                  /* a register, in units */
    long ptr_size;              /* pointers and size_t */
    char **predef;              /* NAME, VALUE pairs; the machine's macros */
};

extern struct target *T;
struct target *target_find(char *name);
char *target_names(void);
void target_init(void);                 /* the types and macros of T */

/* constants, exact, in the target's arithmetic (TOOLCHAIN-TARGETS.md §2.3) */
int tgt_fold(int op, struct cval *a, struct cval *b, struct type *t, struct cval *r);
void tgt_convert(struct cval *v, struct type *from, struct type *to);
struct type *tgt_lit_type(struct node *n, int uns, int longs, int dec);
int tgt_str_units(long *s, int n, int cap);
/* floating constants: the target's format, as raw words in lo, hi */
void tgt_fconst(char *digits, int nd, long dexp, int sign, struct type *t, long *lo, long *hi);
int tgt_farith(int op, struct node *a, struct node *b, struct type *t, long *lo, long *hi);
void tgt_fconv(struct node *n, struct type *t, long *lo, long *hi);
long tgt_fto_long(struct node *n);
void tgt_fneg(struct node *n, long *lo, long *hi);
void tgt_fto_int(struct node *n, struct type *t, struct cval *v);         /* binary targets */
int tgt_fcmp(int op, struct node *a, struct node *b);
int tgt_ffrom_int(struct cval *v, int uns, struct type *t, long *lo, long *hi);
int tgt_fiszero(struct node *n);

/* the data model: the object for each C integer type (CT_*), layout */
struct type *tgt_ctype(int ct);
long tgt_array_size(struct type *elem, long len);
void tgt_layout(struct type *t);        /* a struct's or union's members and size */
long tgt_align(struct type *t);         /* binary targets: natural alignment */
long tgt_va_first(void);                /* __builtin_va_first's frame offset */
#endif
