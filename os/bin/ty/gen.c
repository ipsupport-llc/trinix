/* gen.c - Tryton types, names and annotations (docs/TRYTON.md). The C
 * code is made by ops.c and expr.c (expressions), builtin.c (builtins and
 * methods) and stmt.c (statements and the program). */
#include "ty.h"

/* ---- strings ---- */
void bput(Buf *b, char *s)
{
    long n = strlen(s);
    if (b->n + n + 1 > b->cap) {
        long c = b->cap ? b->cap * 2 : 64;
        while (c < b->n + n + 1) c *= 2;
        char *p = xalloc(c);
        if (b->n) memcpy(p, b->s, b->n);
        b->s = p;
        b->cap = c;
    }
    memcpy(b->s + b->n, s, n + 1);
    b->n += n;
}

void bputc(Buf *b, long c) { char t[2]; t[0] = (char)c; t[1] = 0; bput(b, t); }

void bputn(Buf *b, long v)
{
    char t[32];
    int i = 31;
    long u = v < 0 ? -v : v;
    t[i] = 0;
    do { t[--i] = (char)('0' + u % 10); u /= 10; } while (u);
    if (v < 0) t[--i] = '-';
    bput(b, t + i);
}

char *bstr(Buf *b) { return b->s ? b->s : ""; }

Buf *newbuf(void) { return xalloc(sizeof(Buf)); }

int curline;

/* ---- types ---- */
Type t_int = { TY_INT, 0 }, t_bool = { TY_BOOL, 0 }, t_str = { TY_STR, 0 }, t_none = { TY_NONE, 0 };
Type t_model = { TY_MODEL, 0 }, t_bytes = { TY_BYTES, 0 }, t_exc = { TY_EXC, 0 }, t_sock = { TY_SOCK, 0 };
Type t_resp = { TY_RESP, 0 }, t_file = { TY_FILE, 0 }, t_tfile = { TY_TFILE, 0 }, t_ctx = { TY_CTX, 0 };
int tc_eqonly;                  /* tcode for == and in: objects compare by identity */

/* a Model (tnn) prints as its address in Python: nothing that prints,
 * compares or holds values by type code may take one */
void nomodel(Type *t)
{
    if (t->k == TY_MODEL)
        err(curline, "a tnn Model cannot be printed, compared or put in a list in Tryton v1 (Python shows its address)%s", "");
}

int netobj(Type *t)
{
    return t->k == TY_SOCK || t->k == TY_RESP || t->k == TY_FILE || t->k == TY_TFILE || t->k == TY_CTX || t->k == TY_STAT || t->k == TY_PROC || t->k == TY_HASH ||
           t->k == TY_QCON || t->k == TY_QCUR || t->k == TY_ZOBJ;
}

int opaque(Type *t) { return t->k == TY_MODEL || netobj(t); }

Type *mklist(Type *e)
{
    nomodel(e);
    Type *t = xalloc(sizeof(Type));
    t->k = TY_LIST;
    t->e = e;
    return t;
}

Type *mktuple(Type **el, int n)
{
    Type *t = xalloc(sizeof(Type));
    t->k = TY_TUPLE;
    t->el = el;
    t->n = n;
    for (int i = 0; i < n; i++) nomodel(el[i]);
    return t;
}

int teq(Type *a, Type *b)
{
    if (a->k != b->k) return 0;
    if (a->k == TY_LIST || a->k == TY_SET) return teq(a->e, b->e);
    if (a->k == TY_DICT) return teq(a->key, b->key) && teq(a->e, b->e);
    if (a->k == TY_VIEW) return a->n == b->n && teq(a->e, b->e);
    if (a->k == TY_PROC || a->k == TY_SOCK) return a->n == b->n;   /* CompletedProcess kinds; AF_UNIX sockets */
    if (a->k == TY_TUPLE) {
        if (a->n != b->n) return 0;
        for (int i = 0; i < a->n; i++) if (!teq(a->el[i], b->el[i])) return 0;
    }
    return 1;
}

int intlike(Type *t) { return t->k == TY_INT || t->k == TY_BOOL; }
int isptr(Type *t) { return t->k != TY_INT && t->k != TY_BOOL && t->k != TY_NONE; }

static void tname_to(Buf *b, Type *t)
{
    if (t->k == TY_INT) bput(b, "int");
    else if (t->k == TY_BOOL) bput(b, "bool");
    else if (t->k == TY_STR) bput(b, "str");
    else if (t->k == TY_NONE) bput(b, "None");
    else if (t->k == TY_MODEL) bput(b, "Model");
    else if (t->k == TY_BYTES) bput(b, "bytes");
    else if (t->k == TY_EXC) bput(b, "exception");
    else if (t->k == TY_SOCK) bput(b, t->n ? "socket (AF_UNIX)" : "socket");
    else if (t->k == TY_RESP) bput(b, "HTTPResponse");
    else if (t->k == TY_FILE) bput(b, "BinaryIO");
    else if (t->k == TY_TFILE) bput(b, "TextIO");
    else if (t->k == TY_CTX) bput(b, "SSLContext");
    else if (t->k == TY_STAT) bput(b, "stat_result");
    else if (t->k == TY_PROC) bput(b, "CompletedProcess");
    else if (t->k == TY_HASH) bput(b, "HASH");
    else if (t->k == TY_QCON) bput(b, "sqlite3.Connection");
    else if (t->k == TY_QCUR) bput(b, "sqlite3.Cursor");
    else if (t->k == TY_ZOBJ) bput(b, "zlib.Decompress");
    else if (t->k == TY_DICT) { bput(b, "dict["); tname_to(b, t->key); bput(b, ", "); tname_to(b, t->e); bput(b, "]"); }
    else if (t->k == TY_SET) { bput(b, "set["); tname_to(b, t->e); bput(b, "]"); }
    else if (t->k == TY_VIEW) bput(b, t->n == 0 ? "dict_keys" : t->n == 1 ? "dict_values" : "dict_items");
    else if (t->k == TY_TUPLE) {
        bput(b, "tuple[");
        for (int i = 0; i < t->n; i++) { if (i) bput(b, ", "); tname_to(b, t->el[i]); }
        bput(b, "]");
    } else { bput(b, "list["); tname_to(b, t->e); bput(b, "]"); }
}

char *tname(Type *t) { Buf *b = newbuf(); tname_to(b, t); return bstr(b); }

char *tn2(char *fmt, Type *a, Type *b)
{
    /* fmt has two %s: the names of a and b */
    char *x = tname(a), *y = tname(b);
    char *m = xalloc(strlen(fmt) + strlen(x) + strlen(y) + 1);
    sprintf(m, fmt, x, y);
    return m;
}

static void tcode_to(Buf *b, Type *t)
{
    if (t->k == TY_INT) bput(b, "i");
    else if (t->k == TY_BOOL) bput(b, "b");
    else if (t->k == TY_STR) bput(b, "s");
    else if (t->k == TY_BYTES) bput(b, "y");
    else if (t->k == TY_EXC) bput(b, "x");
    else if (netobj(t)) {
        if (!tc_eqonly) err(curline, "a %s cannot be printed or ordered in Tryton v1 (Python shows its address)", tname(t));
        bput(b, "o");
    } else if (t->k == TY_TUPLE) {
        bput(b, "(");
        for (int i = 0; i < t->n; i++) tcode_to(b, t->el[i]);
        bput(b, ")");
    } else if (t->k == TY_DICT) {
        if (t->n == 1 && !tc_eqonly) err(curline, "os.environ cannot be printed in Tryton v1 (CPython shows environ({...}))%s", "");
        bput(b, "D");
        tcode_to(b, t->key);
        tcode_to(b, t->e);
    }
    else if (t->k == TY_SET) {
        if (!tc_eqonly) err(curline, "a set cannot be printed in Tryton v1 (CPython shows its elements in hash order): print sorted(s)%s", "");
        bput(b, "S");
        tcode_to(b, t->e);
    } else if (t->k == TY_VIEW) { bput(b, t->n == 0 ? "K" : t->n == 1 ? "V" : "I"); tcode_to(b, t->e); }
    else { nomodel(t); bput(b, "L"); tcode_to(b, t->e); }
}

char *tcode(Type *t) { Buf *b = newbuf(); bput(b, "\""); tcode_to(b, t); bput(b, "\""); return bstr(b); }

char *ctype(Type *t)
{
    if (t->k == TY_STR) return "char *";
    if (t->k == TY_LIST || t->k == TY_TUPLE) return "TyList *";
    if (t->k == TY_NONE) return "void ";
    if (t->k == TY_MODEL) return "TyModel *";
    if (t->k == TY_BYTES) return "TyBytes *";
    if (t->k == TY_EXC) return "TyExc *";
    if (t->k == TY_SOCK) return "TySock *";
    if (t->k == TY_RESP) return "TyResp *";
    if (t->k == TY_FILE || t->k == TY_TFILE) return "TyFile *";
    if (t->k == TY_CTX) return "TyCtx *";
    if (t->k == TY_STAT) return "TyStat *";
    if (t->k == TY_PROC) return "TyProc *";
    if (t->k == TY_HASH) return "TyHash *";
    if (t->k == TY_QCON) return "TyQCon *";
    if (t->k == TY_QCUR) return "TyQCur *";
    if (t->k == TY_ZOBJ) return "TyZobj *";
    if (isdict(t)) return "TyDict *";
    return "long ";
}

char *czero(Type *t)
{
    if (t->k == TY_STR) return "\"\"";
    return "0";
}

/* ---- names ---- */
Var *globals;
Fn *fns;
Fn *curfn;               /* 0: module level */
Var *locals;
char **lnames, **gnames;
int nlnames, ngnames;
Buf *decls;              /* declarations of the current C function */
int ntemp, loopdepth, depth;

int inlist(char **l, int n, char *s)
{
    for (int i = 0; i < n; i++) if (!strcmp(l[i], s)) return 1;
    return 0;
}

Var *findvar(Var *l, char *s)
{
    for (; l; l = l->next) if (!strcmp(l->name, s)) return l;
    return 0;
}

Fn *findfn(char *s)
{
    for (Fn *f = fns; f; f = f->next) if (!strcmp(f->name, s)) return f;
    return 0;
}

char *mangle(char *pre, char *s)
{
    char *c = xalloc(strlen(pre) + strlen(s) + 1);
    strcpy(c, pre);
    strcat(c, s);
    return c;
}

int isglobal(char *s) { return !curfn || inlist(gnames, ngnames, s); }

Var *lookup(char *s, int line)
{
    Var *v;
    if (!isglobal(s)) {
        v = findvar(locals, s);
        if (v) return v;
        if (inlist(lnames, nlnames, s))
            err(line, "local variable '%s' is used before its first assignment (give it a value or a type first)", s);
    }
    v = findvar(globals, s);
    if (v) return v;
    if (findfn(s) || mod_isname(s)) err(line, "function or module '%s' used as a value: they are not values in Tryton v1", s);
    err(line, "name '%s' is not defined", s);
    return 0;
}

char *newtemp(Type *t)
{
    Buf *b = newbuf();
    bput(b, "_t");
    bputn(b, ++ntemp);
    char *nm = bstr(b);
    bput(decls, "    ");
    bput(decls, ctype(t));
    bput(decls, nm);
    bput(decls, ";\n");
    return nm;
}

/* the variable that an assignment of type t to s writes */
Var *target(char *s, Type *t, int line)
{
    int g = isglobal(s);
    if (mod_isname(s)) err(line, "'%s' is imported from a module; Tryton v1 cannot assign to it", s);
    Var *v = findvar(g ? globals : locals, s);
    if (v) {
        if (!teq(v->t, t)) {
            char *m = tn2("'%%s' has type %s; it cannot be assigned a %s", v->t, t);
            err(line, m, s);
        }
        return v;
    }
    if (t->k == TY_NONE) err(line, "cannot assign the result of a function that returns None to '%s'", s);
    v = xalloc(sizeof(Var));
    v->name = s;
    v->t = t;
    if (g) {
        v->cname = mangle("g_", s);
        v->next = globals;
        globals = v;
    } else {
        v->cname = mangle("v_", s);
        v->next = locals;
        locals = v;
        bput(decls, "    ");
        bput(decls, ctype(t));
        bput(decls, v->cname);
        bput(decls, " = ");
        bput(decls, czero(t));
        bput(decls, ";\n");
    }
    return v;
}

/* ---- annotations ---- */
Type *annot(Node *n)
{
    if (!n) return T_NONE;
    if (n->k == N_NONE) return T_NONE;
    Type *mt = mod_annot(n);
    if (mt) return mt;
    if (n->k == N_NAME) {
        if (!strcmp(n->s, "int")) return T_INT;
        if (!strcmp(n->s, "bool")) return T_BOOL;
        if (!strcmp(n->s, "str")) return T_STR;
        if (!strcmp(n->s, "bytes")) return T_BYTES;
        if (exc_class(n->s)) return T_EXC;
        if (!strcmp(n->s, "tuple") || !strcmp(n->s, "Tuple")) err(n->line, "tuple needs its element types, e.g. tuple[str, int]%s", "");
        if (!strcmp(n->s, "list") || !strcmp(n->s, "List")) err(n->line, "list needs an element type, e.g. list[int]%s", "");
        if (!strcmp(n->s, "dict") || !strcmp(n->s, "Dict")) err(n->line, "dict needs a key and a value type, e.g. dict[str, int]%s", "");
        if (!strcmp(n->s, "set") || !strcmp(n->s, "Set")) err(n->line, "set needs an element type, e.g. set[str]%s", "");
        if (!strcmp(n->s, "float")) err(n->line, "floats are not in Tryton v1%s", "");
        err(n->line, "unknown type '%s' (v1 has int, bool, str, bytes, list[T], tuple[...], dict[K, V], set[T], exception classes)", n->s);
    }
    if (n->k == N_INDEX && n->a->k == N_NAME && (!strcmp(n->a->s, "list") || !strcmp(n->a->s, "List")))
        return mklist(annot(n->b));
    if (n->k == N_INDEX && n->a->k == N_NAME && (!strcmp(n->a->s, "set") || !strcmp(n->a->s, "Set")))
        return mkset(annot(n->b));
    if (n->k == N_INDEX && n->a->k == N_NAME && (!strcmp(n->a->s, "dict") || !strcmp(n->a->s, "Dict"))) {
        if (n->b->k != N_TUPLE || !n->b->a->next || n->b->a->next->next)
            err(n->line, "dict needs a key and a value type, e.g. dict[str, int]%s", "");
        return mkdict(annot(n->b->a), annot(n->b->a->next));
    }
    if (n->k == N_INDEX && n->a->k == N_NAME && (!strcmp(n->a->s, "tuple") || !strcmp(n->a->s, "Tuple"))) {
        Node *e = n->b->k == N_TUPLE ? n->b->a : n->b;
        int cnt = 0;
        for (Node *p = e; p; p = p->next) cnt++;
        Type **el = xalloc(cnt * sizeof(Type *));
        cnt = 0;
        for (Node *p = e; p; p = p->next) {
            el[cnt] = annot(p);
            if (el[cnt]->k == TY_NONE) err(n->line, "a tuple cannot hold None in Tryton v1%s", "");
            cnt++;
        }
        return mktuple(el, cnt);
    }
    err(n->line, "unsupported type annotation%s", "");
    return 0;
}
