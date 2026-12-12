/* trc.h - trivm C compiler: shared declarations.
 *
 * trc compiles a C subset to tas assembly. It compiles itself inside
 * trinix. Two schemes (owner, 2026-12-07): the shared parts and the
 * trivm back end are written in the subset that means the same on the
 * ternary machine: no unions, no unsigned arithmetic, no floating
 * point, no bit tricks (& | ^ ~ << >> are tritwise on trivm), no struct
 * values (pass pointers). The binary back ends (rv64/ and what follows
 * it) are plain C and are left out of a trc built for trivm
 * (nobin/stubs.c), which then compiles for trivm only.
 *
 * Pipeline: lex.c (tokens) + cpp.c (preprocessor) -> parse.c/decl.c/stmt.c
 * (types, symbols, expression trees, statements) -> the back end's be_*
 * hooks (trivm_*.c) -> out.c (the output buffer).
 * See docs/TOOLCHAIN.md for the language and the calling convention.
 */
#ifndef TRC_H
#define TRC_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cval.h"

/* ---- tokens ---- */
enum { T_EOF, T_ID, T_NUM, T_STR, T_PUNCT, T_ENDMAC, T_ARGEND };

struct tok {
    int kind;
    char *s;            /* identifier / punctuator text (interned) */
    long val;           /* number value */
    long w_lo, w_hi;    /* exact 64-bit value as two 32-bit limbs (struct cval) */
    char *rdig;         /* real literal: its decimal digits, no leading zeros */
    long rexp;          /* ... and the power of ten they are multiplied by */
    long *str;          /* string literal codepoints */
    int slen;
    int bol;            /* first token on its line */
    int space;          /* whitespace before it (for #stringify) */
    int line;
    char *file;
    struct macro *mac;  /* T_ENDMAC: macro to re-enable */
    int noexp;          /* replayed by slurp_block: already expanded */
    struct tok *next;
};

struct macro {
    char *name;
    int funclike, nparams, disabled;
    int variadic;       /* the last parameter takes the rest (...) */
    char **params;      /* nparams of them, at most MAXMPARAMS */
    struct tok *body;
    struct macro *next;
};
#define MAXMPARAMS 127  /* a macro's parameters and a call's arguments (C11 5.2.4.1) */

/* ---- types ---- */
enum { TY_VOID, TY_CHAR, TY_INT, TY_PTR, TY_ARRAY, TY_STRUCT, TY_FUNC, TY_ENUM, TY_FLOAT };

struct member {
    char *name;
    struct type *ty;
    long off;
    struct member *next;
};

struct param {
    char *name;
    struct type *ty;
    struct param *next;
};

struct type {
    int kind;
    long size;          /* trytes */
    struct type *base;  /* PTR/ARRAY element, FUNC return */
    long len;           /* ARRAY length, -1 = unknown */
    char *tag;
    struct member *members;
    int complete;
    struct param *params;
    int variadic, oldstyle;
    long umod;          /* trivm, unsigned: values wrap modulo umod; 0 = signed */
    int wide;           /* trivm, two words: 1 int64, 2 uint64, 3 double */
    int is_union;
    /* integer types (target.c): the C type this object is, its rank
     * (C11 6.3.1.1: _Bool 1, char 2, short 3, int 4, long 5, long long 6),
     * signedness and precision (value bits). A target may give several
     * C types one object: on trivm short and long are int. */
    int ct, rank, uns, prec;
    long align;         /* binary targets: a struct's or union's alignment */
};

/* the C integer types; CT_X + 1 is unsigned X */
enum { CT_BOOL = 1, CT_CHAR, CT_SCHAR, CT_UCHAR, CT_SHORT, CT_USHORT, CT_INT, CT_UINT,
       CT_LONG, CT_ULONG, CT_LLONG, CT_ULLONG };

/* ---- symbols ---- */
enum { S_GLOBAL, S_LOCAL, S_TYPEDEF, S_ENUMC, S_FUNC };

struct sym {
    char *name;
    int kind;
    struct type *ty;
    long off;           /* S_LOCAL: fp offset */
    int reg;            /* S_LOCAL: register home (regs.c), 0 = the frame */
    long val;           /* S_ENUMC */
    char *asmname;      /* label in the output */
    int isstatic, defined, used, isextern;
    int tentative;      /* "int x;" at file scope: bss at the end unless defined later */
    int used_before;    /* stmt.c: used, before a branch that is dropped */
    struct sym *next;   /* scope chain */
    struct sym *gnext;  /* all globals, in definition order */
};

struct tagsym {
    char *name;
    struct type *ty;
    struct tagsym *next;
    int depth;
};

/* ---- expression nodes ---- */
enum {
    N_NUM, N_STR, N_VAR, N_BIN, N_ASSIGN, N_OPASSIGN, N_CALL, N_DEREF, N_ADDR,
    N_COND, N_LAND, N_LOR, N_NOT, N_NEG, N_TNOT, N_CAST, N_PREINC, N_POSTINC,
    N_COMMA, N_MEMBER, N_FNUM
};

struct node {
    int kind;
    int op;             /* N_BIN/N_OPASSIGN: operator char code (see OP_*) */
    struct type *ty;
    struct node *a, *b, *c;
    struct node *args;  /* N_CALL: linked through ->next */
    int nargs;
    struct node *next;
    long val;           /* N_NUM, N_PREINC/POSTINC step, N_MEMBER offset */
    struct sym *sym;
    int strid;          /* N_STR */
    long w_lo, w_hi;    /* N_NUM of a 64-bit type: exact limbs;
                         * N_FNUM: raw float word / double words */
    int big;            /* N_NUM: w_lo/w_hi are authoritative */
    int uns;            /* N_BIN comparison: the operands compare as unsigned */
};

/* binary operators */
enum { OP_ADD = 1, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_SHL, OP_SHR, OP_AND,
       OP_OR, OP_XOR, OP_EQ, OP_NE, OP_LT, OP_LE, OP_GT, OP_GE };

/* ---- globals ---- */
extern struct tok *tok;         /* current token */
extern FILE *out;
extern struct type *ty_void, *ty_char, *ty_int, *ty_uchar, *ty_uint, *ty_ushort, *ty_ullong, *ty_llong, *ty_byte;
extern struct type *ty_float, *ty_double;
#define UMOD32 4294967296L
#define RAW_BYTE 1114112L        /* binary targets: a \x or octal escape above 127 in a
                                  * literal is RAW_BYTE + the byte, not a code point */
#define UMOD41 2199023255552L
extern int nerrors;
extern char *cur_func;
extern long frame_size;
#define MAXINCDIRS 32
extern char *incdirs[MAXINCDIRS];
extern int nincdirs;

/* lex.c */
void lex_open(char *path);
void lex_open_text(char *name, char *text);
void next(void);
struct tok *peek(void);
struct tok *slurp_block(long *n);
extern int byte_char;            /* #pragma trc byte_char */
extern int int32_conv;           /* #pragma trc int32 */
int is(char *s);
int accept(char *s);
void expect(char *s);
char *intern(char *s);
void define_macro_str(char *name, char *val);
void error(char *msg, char *arg);
void warning(char *msg, char *arg);
void warning_at(char *file, int line, char *msg, char *arg);
void fatal(char *msg, char *arg);

/* types.c */
struct type *new_type(int kind, long size);
struct type *ptr_to(struct type *t);
struct type *array_of(struct type *t, long len);
struct type *func_type(struct type *ret);
int is_int(struct type *t);
int is_ptr(struct type *t);
int is_scalar(struct type *t);
int is_word(struct type *t);
int is_flt(struct type *t);
int is_dbl(struct type *t);
int is_arith(struct type *t);
struct type *decay(struct type *t);
long elem_size(struct type *t);
void scope_push(void);
void scope_pop(void);
struct sym *find_sym(char *name);
struct sym *add_sym(char *name, int kind, struct type *ty);
struct sym *find_global(char *name);
struct sym *add_global(char *name, int kind, struct type *ty);
struct tagsym *find_tag(char *name, int cur_only);
void add_tag(char *name, struct type *ty);
void layout_struct(struct type *t);
struct member *find_member(struct type *t, char *name);
void *xalloc(long n);
void *nalloc(long n);
void nfree_all(void);
char *xstrdup(char *s);
extern int scope_depth;
extern struct sym *globals_list;

/* parse.c: expressions; conv.c: the type rules and constants */
struct node *mk_node(int kind, struct type *ty);
struct node *mk_bin(int op, struct node *a, struct node *b);
struct node *index_int(struct node *b);
struct type *promote(struct type *t);
struct node *expr(void);
struct node *assign_expr(void);
struct node *cond_expr(void);
long const_expr(void);
int is_typename(void);
struct node *mk_num(long v);
struct node *mk_cast(struct node *n, struct type *t);
int is_unsigned(struct type *t);
long wrap_const(long v, struct type *t);
int new_string(long *s, int len);
long eval_const(struct node *n, int *ok);
int eval_cval(struct node *n, struct cval *r);
struct node *mk_numcv(struct cval *c, struct type *t);
struct type *arith_conv(struct type *a, struct type *b);

/* decl.c */
struct type *declspec(int *is_typedef, int *is_static, int *is_extern);
struct type *declarator(struct type *base, char **name);
struct type *abstract_type(void);
int is_typedef_name(void);
void toplevel(void);
void local_decl(void);

/* init.c */
void global_init(struct sym *s);
void emit_bss(struct sym *s);
void emit_tentative(void);
struct type *local_init_decl(struct type *t, long *off, int reg);
void regs_prescan(void);
int regs_taken(char *name);
void regs_assign(struct sym *s);
void regs_param(char *name);
int regs_mark(void);
void regs_release(int mark);
int regs_saved(int *list);
int regs_off(void);
struct node *compound_literal(struct type *t);

/* stmt.c */
void stmt(void);
void function_body(struct sym *fn, struct param *params);

/* out.c: the output buffer */
void emit(char *fmt, ...);
void outf(char *fmt, ...);
void label(int n);
void emit_jump(int l);
int new_label(void);
void out_flush(void);
long out_mark(void);
int out_since(long mark);
void out_cut(long mark);
char *out_take(long *n);
void named_label(char *name);
struct out_hooks {
    void (*label)(int l);
    void (*jump)(int l);
    void (*named)(char *name);
    long (*mark)(void);
    int (*since)(long mark);
    void (*cut)(long mark);
};
extern struct out_hooks *out_hook;      /* set while a function goes to an IR */
char *peephole(char *body, long *n);      /* peep.c */

/* types.c: two-word types (trivm's long long and double) */
int is_wide(struct type *t);
int wide_compat(struct type *a, struct type *b);
void num_cval(struct node *n, struct cval *c);
struct node *mk_fnum(long lo, long hi, struct type *t);
extern int nstrings;
extern long *str_data[];
extern int str_len[];

/* ---- initializers: init.c parses them into items ---- */
struct item {
    long off;
    struct type *ty;
    struct node *expr;          /* scalar, or a struct-valued expression */
    long *str;                  /* char array from a string literal */
    int slen;
    long cap;                   /* room in that array (-1 = unknown) */
};

/* a static object's contents, evaluated (init.c), for be_data */
enum { D_STR, D_INT, D_FLT, D_ADDR };
struct ditem {
    int kind;
    long off;
    struct type *ty;
    struct cval cv;             /* D_INT: the value */
    long v, v2;                 /* D_FLT: the float's words; D_ADDR: the addend;
                                 * D_STR: the count */
    long *str;                  /* D_STR: code points, v of them */
    char *sym;                  /* D_ADDR */
};

/* ---- the back end: everything the front end asks of it. target.c
 * dispatches each hook to the target's back end (trivm_*.c: tv_*) ---- */
void be_file_begin(char *src);
void be_file_end(void);
void be_func_begin(struct sym *fn);
long be_param_home(struct type *t);       /* the next parameter's frame offset */
void be_func_end(struct sym *fn, int ret_label, struct sym **pregs, int npregs);
void be_expr(struct node *n);
void be_void(struct node *n);
void be_branch(struct node *n, int label, int jump_if);
void be_return(struct node *e, struct type *rettype);
long be_switch_value(struct node *v);
void be_switch(long slot, long *vals, int *labels, int n, int deflabel);
void be_switch_lt(long slot, long val, int label);   /* to label when the switch value < val (signed) */
void be_goto(char *name);
int be_jump_line(char *buf, int size, int l);
long be_frame_slot(long size);
int be_nregs(void);
int be_regnum(int i);
int be_reg_ok(struct type *t);
void be_data(char *label, struct type *t, struct ditem *d, int n, int isstatic);
void be_bss(char *label, long size, int isstatic);
void be_local_init(long off, struct type *t, struct item *items, int n, int reg);
void be_strings(void);

/* lex.c and cpp.c: raw tokens for the preprocessor, expanded ones back */
extern struct tok *pending, *rawpeek;
struct tok *mktok(int kind);
struct tok *raw_next(void);
struct tok *raw_peek(void);
struct tok *line_tokens(void);
int isalpha_(int c);
int isdigit_(int c);
struct tok *pp_next(void);
int pp_if_eval(struct tok *line);         /* cppif.c */
struct tok *copy_tok(struct tok *t);
void push_list(struct tok *head, struct tok *tail);
#include "target.h"
#endif
