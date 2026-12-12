/* ty.h - Tryton compiler (docs/TRYTON.md): Python-like source -> C,
 * which trc compiles. Written in the C subset trc accepts, so it builds
 * both inside trinix and on the host. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- tokens (lex.c) ---- */
enum { K_EOF, K_NL, K_INDENT, K_DEDENT, K_NAME, K_NUM, K_STR, K_FSTR, K_OP, K_BYTES };

typedef struct Tok {
    int k, line;
    char *s;        /* name, operator, string contents (escapes done; f-strings raw) */
    long n;         /* number value; f-strings: 1 if raw; bytes: the length */
} Tok;

extern char *srcname;
extern Tok *toks;
extern int ntoks;
void lex(char *src, int line0);
void err(int line, char *msg, char *arg);
char *xstrdup(char *s);
void *xalloc(long n);
long unescape(char *s, long n, char *out, int mode, int line);  /* mode: 1 raw, 2 bytes */

/* ---- syntax tree (parse.c) ---- */
enum {
    /* expressions */
    N_INT, N_STR, N_BOOL, N_NAME, N_FSTR, N_LIST, N_BIN, N_UN, N_CMP, N_AND, N_OR, N_NOT,
    N_IFEXP, N_CALL, N_ATTR, N_INDEX, N_SLICE, N_KW, N_TUPLE, N_NONE, N_BYTES,
    /* statements */
    N_EXPR, N_ASSIGN, N_ANN, N_AUG, N_IF, N_WHILE, N_FOR, N_BREAK, N_CONT, N_PASS,
    N_RETURN, N_GLOBAL, N_NONLOCAL, N_ASSERT, N_DEF, N_PARAM, N_IMPORT,
    N_RAISE, N_TRY, N_EXCEPT, N_WITH, N_CLASS,
    N_RAW,              /* generated C code of a known type (s, ty) */
    N_DICT, N_SET,      /* {k: v, ...} (a: N_PAIR entries, a key and b value), {a, b} */
    N_PAIR, N_DEL,      /* del targets (a) */
    N_COMP,             /* a comprehension: a the element, b the clauses, n the kind */
    N_CFOR, N_CIF,      /* its for and if clauses, linked by next */
    N_COMPREST          /* inside one: the clauses still to emit (comp.c) */
};

/* N_COMP's n: the syntactic kind (a generator expression is lowered to
 * a list where one of the calls of docs/TRYTON.md takes it) */
enum { C_LIST = 1, C_DICT, C_SET, C_GEN };
/* comp_call's agg: materialize, or any()/all() (short-circuiting) */
enum { AG_NONE, AG_ANY, AG_ALL };

typedef struct Type Type;
typedef struct Node Node;
struct Node {
    int k, line;
    char *s;            /* name, operator, string value */
    char *op;           /* comparison chains: the operator before this operand */
    long n;             /* int value; slice: which parts are present; f-string field: 1 = !r */
    Node *a, *b, *c, *d;
    Node *next;         /* next in a list (statements, arguments, elements) */
    Node *ann;          /* annotation (N_ANN, N_PARAM, N_DEF result) */
    Type *ty;           /* N_RAW: the type of the code */
};

Node *parse_file(void);
Node *parse_expr_src(char *src, int line);
Node *mknode(int k, int line);
/* parse.c for pstmt.c: the token at p_pos, and the expressions */
extern int p_pos;
Tok *p_cur(void);
int p_line(void);
int p_isop(char *s);
int p_iskw(char *s);
int p_accept(char *s);
void p_expect(char *s);
char *p_tokdesc(void);
char *p_name(void);
Node *p_test(void);
Node *p_testlist(void);
Node *p_expr_bor(void);

/* ---- types and code (gen.c) ---- */
enum { TY_INT, TY_BOOL, TY_STR, TY_LIST, TY_NONE, TY_MODEL, TY_BYTES, TY_TUPLE, TY_EXC, TY_SOCK, TY_RESP,
       TY_FILE, TY_TFILE, TY_CTX,     /* makefile() in bytes / str; ssl.SSLContext */
       TY_DICT, TY_SET, TY_VIEW,      /* dict[K, V], set[K], d.keys()/values()/items() */
       TY_STAT,                       /* os.stat_result */
       TY_PROC,                       /* subprocess.CompletedProcess */
       TY_HASH,                       /* hashlib's hash objects */
       TY_QCON, TY_QCUR,             /* sqlite3.Connection, sqlite3.Cursor */
       TY_ZOBJ,                      /* what zlib.decompressobj() gives */
       TY_ITER };                    /* enumerate(), zip() or reversed(): e the element type */
struct Type {
    int k;
    Type *e;            /* list, set: the element type; dict: the value type; view: the dict */
    Type **el;          /* tuple: the element types */
    int n;              /* tuple: the count; view: 0 keys, 1 values, 2 items; dict: 1 for os.environ */
    Type *key;          /* dict: the key type */
};
extern Type t_int, t_bool, t_str, t_none, t_model, t_bytes, t_exc, t_sock, t_resp, t_file, t_tfile, t_ctx;
extern int tc_eqonly;
#define T_BYTES (&t_bytes)
#define T_EXC (&t_exc)
#define T_SOCK (&t_sock)
#define T_RESP (&t_resp)
#define T_FILE (&t_file)
#define T_TFILE (&t_tfile)
#define T_CTX (&t_ctx)
#define T_INT (&t_int)
#define T_BOOL (&t_bool)
#define T_STR (&t_str)
#define T_NONE (&t_none)
#define T_MODEL (&t_model)
extern Type t_stat;
#define T_STAT (&t_stat)

/* a growing string */
typedef struct Buf { char *s; long n, cap; } Buf;
void bput(Buf *b, char *s);
void bputn(Buf *b, long v);
void bputc(Buf *b, long c);
char *bstr(Buf *b);

typedef struct Op { Buf *b; Type *t; Node *n; } Op;   /* an operand: C code, type, node */
extern int curline;                     /* the line being compiled */
Buf *newbuf(void);

/* gen.c: types, names, annotations */
typedef struct Var {
    char *name, *cname;
    Type *t;
    struct Var *next;
    int cell;           /* >= 0: the slot of an environment cell */
    int compcap;        /* a comprehension parameter: a loop target shadows it */
    char *env;          /* the C expression of its TyEnv when cell >= 0 */
} Var;
typedef struct Cap { char *name; Type *t; int index; struct Cap *next; } Cap;
typedef struct Fn {
    char *name, *cname;
    Node *def;
    Type *ret;
    Type **pt;
    int np;
    struct Fn *next;            /* every function, parents before children */
    struct Fn *parent, *child, *sibling;
    struct Cap *caps;
    int envslots;
    char **lnames, **gnames, **nonlocs;
    int nlnames, ngnames, nnonlocs;
} Fn;

/* a built-in module (mod.c), and a source module of the program (umod.c) */
typedef struct Mod { char *name; char **names; int imported; } Mod;
enum { UM_SMOD = 1, UM_BMOD, UM_VAR, UM_FN, UM_EXC, UM_BNAME };
typedef struct UMSym {
    char *name;                 /* the name in this module's namespace */
    int kind, imported;         /* imported: an import binding, not a definition */
    struct UMod *mod;           /* UM_SMOD: the module; otherwise its owner */
    Var *var;
    Fn *fn;
    char *exc;
    Mod *bmod;
    char *bname;                /* UM_BNAME: the member's own name */
    char *orig;                 /* an import binding: the member's name in its module */
    struct UMod *origmod;       /* an import binding: the member's source module */
    struct UMSym *next;
} UMSym;
typedef struct UMod {
    char *name, *path, *dir;
    Node *prog;
    Var *globals;
    Fn *fns;
    UMSym *syms;
    Buf *data, *protos, *funcs, *initdecls, *initbody;
    int id, main, loading, compiled;
    char *initfn, *guard, *gpre;
    struct UMod *next;
} UMod;
extern UMod *curmod, *mainmod;

extern Var *globals, *locals;
extern Fn *fns, *curfn;                 /* curfn 0: module level */
extern char **lnames, **gnames, **nonlocs;  /* a function's assigned, global and nonlocal names */
extern int nlnames, ngnames, nnonlocs;
extern Buf *decls;                      /* declarations of the current C function */
extern int ntemp, loopdepth, depth;
extern char *loopends[100];
extern char *varpre;                    /* the C prefix target() gives a local */
void nomodel(Type *t);
int opaque(Type *t);
Type *mklist(Type *e);
Type *mkiter(Type *e);
Type *mktuple(Type **el, int n);
int teq(Type *a, Type *b);
int intlike(Type *t);
int isptr(Type *t);
char *tname(Type *t);
char *tn2(char *fmt, Type *a, Type *b);
char *tcode(Type *t);
char *ctype(Type *t);
char *czero(Type *t);
int inlist(char **l, int n, char *s);
Var *findvar(Var *l, char *s);
Fn *findfn(char *s);
char *defcname(Fn *f, int i);
char *defcapname(Fn *f, int i);
char *mangle(char *pre, char *s);
int isglobal(char *s);
Var *lookup(char *s, int line);
char *newtemp(Type *t);
Var *target(char *s, Type *t, int line);
Fn *capture_owner(char *s, int *depth, Cap **cap);
Var *capture_var(Fn *owner, Cap *cap, int depth);
Var *capture_lookup(char *s, int line);
Cap *findcap(Fn *f, char *s);
void fn_caps(Fn *f);
Type *annot(Node *n);
int netobj(Type *t);                    /* a socket, file, response or SSLContext */

/* umod.c: the program's own modules */
char *readfile(char *path);
UMod *umod_prepare(char *path);
void umod_gen(Buf *out);
UMod *umod_find(char *name);
UMSym *umod_sym(UMod *m, char *name);
UMSym *umod_add(UMod *m, char *name, int kind, int imported);
void umod_add_builtin(UMod *m, char *name, Mod *bmod, char *bname, int line);
int umod_imported_name(char *s);
int mod_builtin_exists(char *s);
void umod_import(Node *n, UMod *m);
void umod_import_code(Node *n, Buf *o);
UMod *umod_attrmodule(Node *n);
UMSym *umod_attrsym(Node *n, UMod **owner);
char **umod_exports(UMod *m, int line, int *count);

/* ops.c: operands and operators */
int isbuiltin(Node *callee, char *name);
int impure(Node *n);
int mayraise(Node *n);
void cbytes(Buf *o, char *s, long n);
int literal(Node *n);
int emptylist(Node *n);
void gop(Op *op, Node *n, Type *want);
void hoist(Op *ops, int cnt, Buf *pre);
void boxed(Buf *o, Op *op);
void unbox_open(Buf *o, Type *t);
void callf(Buf *o, char *fmt, Op *ops, int cnt);
void cstr(Buf *o, char *s);
void need(Node *n, Type *t, Type *want, char *what);
void needint(Node *n, Type *t, char *what);
void truth(Buf *o, char *code, Type *t);
void cond(Node *n, Buf *o);
Type *binary(Node *n, char *op, Op *ops, Buf *o);
Type *cmpchain(Node *n, Buf *o);
Type *andor(Node *n, Buf *o, Type *want);
int countargs(Node *a, int *nkw);
void nargs(Node *call, char *name, int got, int lo, int hi);

/* builtin.c, expr.c */
Type *builtin(Node *n, char *f, Buf *o, Type *want);
Type *iter_builtin(Node *n, char *f, Buf *o);
Type *method(Node *n, Buf *o, Type *want);
Type *usercall(Node *n, Fn *f, Buf *o);
Type *call(Node *n, Buf *o, Type *want);
Type *subscript(Node *n, Buf *o);
Type *fstring(Node *n, Buf *o);
Type *listlit(Node *n, Buf *o, Type *want);
Type *ex(Node *n, Buf *o, Type *want);

/* ---- built-in and source modules (mod.c, umod.c) ---- */
void mod_begin_unit(void);              /* reset the per-module import state */
void mod_imports(Node *prog);           /* the imports at the top of the module */
void mod_import_stmt(Node *n, Buf *o);  /* an import statement where gen meets it */
int mod_isname(char *s);                /* imported unqualified, or a module name */
Type *mod_annot(Node *n);               /* Model / tnn.Model, or 0 */
Type *mod_call(Node *n, Buf *o);        /* a call of a module function, or 0 */
Type *mod_method(Node *n, Buf *o);      /* open(p).read(), or 0 */
Type *mod_attr(Node *n, Buf *o);        /* M.value, or an attribute of an object */
Type *mod_value(Node *n, Buf *o);       /* M.value or an imported value (AF_INET), or 0 */
char *mod_class(Node *n);               /* socket.timeout and the like: the class, or 0 */

/* ---- the modules tnn (tnn.c) and sys, socket, select, urllib (net.c) ---- */
Type *tnn_call(char *f, Node *n, Buf *o);
Type *tnn_attr(Node *n, Op *ops, Buf *o);
Type *net_call(char *mod, char *f, Node *n, Buf *o);
Type *net_value(char *mod, char *name, Node *n, Buf *o);
Type *net_attr(Node *n, Op *ops, Buf *o);
Type *net_method(Node *n, Op *ops, Buf *o);
int kwargs(Node *n, char *f, char **pn, int lo, Op *ops, int *slot, Type **want);
char *pfmt(char *tmpl, int *slot);

/* ---- makefile() files and urlopen() responses (io.c) ---- */
Type *io_method(Node *n, Op *ops, Buf *o);
Type *io_urlopen(Node *n, Buf *o);
Type *io_makefile(Node *n, Op *ops, Buf *o);
int io_iterable(Type *t);
char *io_next(Type *t);                 /* the readline function for 'for' */

/* ---- open() (io.c), os, os.path and shutil (osmod.c) ---- */
Type *io_open(Node *n, Buf *o);
extern char *os_names[], *ospath_names[], *shutil_names[];
Type *os_call(char *mod, char *f, Node *n, Buf *o);
Type *os_value(char *mod, char *name, Buf *o);
Type *os_attr(Node *n, Op *ops, Buf *o);
int os_mtime(Node *n, Buf *o);
Type *envtype(void);
extern char *subprocess_names[];
Type *proc_run(Node *n, Buf *o);
Type *proc_attr(Node *n, Op *ops, Buf *o);
Type *proc_method(Node *n, Op *ops, Buf *o);

/* ---- hashlib, json, tryton (lib.c) ---- */
extern Type t_hash;
#define T_HASH (&t_hash)
extern int uses_crypto;                 /* hashlib imported: link libtls.a */
extern Type *call_want;                 /* the type a call's result should have (json.loads) */
extern char *hashlib_names[], *json_names[], *tryton_names[], *zlib_names[];
Type *hash_call(char *f, Node *n, Buf *o);
Type *hash_method(Node *n, Op *ops, Buf *o);
Type *hash_attr(Node *n, Op *ops, Buf *o);
Type *tryton_call(char *f, Node *n, Buf *o);
Type *json_call(char *f, Node *n, Buf *o);
extern Type t_zobj;
#define T_ZOBJ (&t_zobj)
extern int uses_zlib;                   /* zlib imported: link libz.a */
Type *z_call(char *f, Node *n, Buf *o);
Type *z_method(Node *n, Op *ops, Buf *o);
Type *z_attr(Node *n, Op *ops, Buf *o);

/* ---- sqlite3 (sql.c) ---- */
extern Type t_qcon, t_qcur;
#define T_QCON (&t_qcon)
#define T_QCUR (&t_qcur)
extern int uses_sqlite;                 /* sqlite3 imported: link libsqlite3.a */
extern char *sqlite3_names[];
Type *sql_call(char *f, Node *n, Buf *o);
Type *sql_method(Node *n, Op *ops, Buf *o);
Type *sql_attr(Node *n, Op *ops, Buf *o);

/* ---- the ssl module (ssl.c) ---- */
extern int uses_tls;                    /* ssl or urllib.request imported: link the TLS library */
Type *ssl_call(char *f, Node *n, Buf *o);
Type *ssl_method(Node *n, Op *ops, Buf *o);

/* ---- exceptions (exc.c) ---- */
extern int exc_strict;
char *exc_class(char *s);               /* a known exception class, or 0 */
char *exc_ref(Node *n);                 /* the class a node names, or 0 */
int exc_sub(char *a, char *b);
void exc_classes(Node *prog, Buf *init);
void exc_defined(Node *n);
Type *exc_call(Node *n, Buf *o);
Type *exc_isinstance(Node *n, Buf *o);
Type *exc_attr(Node *n, Buf *o);
void exc_reset(void);
int exc_active(void);
void exc_unwind_return(Buf *o);
void exc_unwind_loop(Buf *o);
void raise_stmt(Node *n, Buf *o);
void try_stmt(Node *n, Buf *o);
void with_stmt(Node *n, Buf *o);

/* dict.c: dict and set */
Type *mkdict(Type *k, Type *v);
Type *mkset(Type *e);
int isdict(Type *t);                    /* a dict, set or view: a TyDict * */
int ordered(Type *t);                   /* can be sorted (<, min, sorted) */
Type *velem(Type *t);                   /* what iterating a dict or view gives */
Type *dictlit(Node *n, Buf *o, Type *want);
Type *setlit(Node *n, Buf *o, Type *want);
Type *dict_index(Node *n, Op *ops, Buf *o);
Type *dict_method(Node *n, Op *ops, Buf *o);
Type *dict_builtin(Node *n, char *f, Op *ops, int na, Buf *o, Type *want);
void dict_in(Node *n, int neg, Op *x, Op *y, Buf *o);
void dict_set(Node *tg, Op *ops, Op *v, Buf *o);
void dict_aug(Node *n, char *op, Op *d, Buf *o);
void dict_for(Node *n, Op *it, Buf *o);
void del_stmt(Node *n, Buf *o);

/* comp.c: comprehensions and the generator expressions v1 takes */
extern Buf *compprotos, *compdefs;
Type *comp_call(Node *n, Buf *o, Type *want, int agg);
void comp_rest(Node *n, Buf *o);
int genexp(Node *n);

/* stmt.c and assign.c */
void gen_module(UMod *m);
void indent(Buf *o);
void emit(Buf *o, char *a, char *b, char *c);
char *settemp(Buf *o, char *code, Type *t);
void gen_stmt(Node *n, Buf *o);
void gen_block(Node *s, Buf *o);
void assign_to(Node *tg, Op *v, Buf *o);
void assign_stmt(Node *n, Buf *o);
void aug_stmt(Node *n, Buf *o);
void aug_value(Node *n, char *op, char *g, Type *e, Op *v, Buf *o);
void for_stmt(Node *n, Buf *o);
char *newloopend(void);

Type *term_call(char *f, Node *n, Buf *o);
Type *time_call(char *f, Node *n, Buf *o);
Type *random_call(char *f, Node *n, Buf *o);
