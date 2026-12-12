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

int opaque(Type *t) { return t->k == TY_MODEL || t->k == TY_ITER || netobj(t); }

Type *mklist(Type *e)
{
    nomodel(e);
    Type *t = xalloc(sizeof(Type));
    t->k = TY_LIST;
    t->e = e;
    return t;
}

Type *mkiter(Type *e)
{
    Type *t = xalloc(sizeof(Type));
    t->k = TY_ITER;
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
    if (a->k == TY_LIST || a->k == TY_SET || a->k == TY_ITER) return teq(a->e, b->e);
    if (a->k == TY_DICT) return teq(a->key, b->key) && teq(a->e, b->e);
    if (a->k == TY_VIEW) return a->n == b->n && teq(a->e, b->e);
    if (a->k == TY_PROC) return a->n == b->n;                     /* CompletedProcess kinds */
    if (a->k == TY_SOCK) return 1;        /* socket.socket names either family */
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
    else if (t->k == TY_ITER) { bput(b, "iterator["); tname_to(b, t->e); bput(b, "]"); }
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
    else if (netobj(t) || t->k == TY_ITER) {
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
    if (t->k == TY_ITER) return "TyIter *";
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
char **lnames, **gnames, **nonlocs;
int nlnames, ngnames, nnonlocs;
Buf *decls;              /* declarations of the current C function */
int ntemp, loopdepth, depth;
char *loopends[100];
char *varpre = "v_";     /* target()'s prefix for a local (a comprehension's is cN_) */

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

/* the function called by this name in the current lexical scope. v1
 * has no function values: a nested function is visible in the function
 * that encloses it, and inside itself for recursion; module functions
 * are visible everywhere. */
Fn *findfn(char *s)
{
    if (curfn) {
        for (Fn *f = curfn->child; f; f = f->sibling) if (!strcmp(f->name, s)) return f;
        if (!strcmp(curfn->name, s)) return curfn;
        for (Fn *a = curfn->parent; a; a = a->parent)
            for (Fn *f = a->child; f; f = f->sibling)
                if (!strcmp(f->name, s)) return f;
    }
    for (Fn *f = fns; f; f = f->next) if (!f->parent && !strcmp(f->name, s)) return f;
    return 0;
}

/* the global that holds parameter i's default once the def statement runs */
char *defcname(Fn *f, int i)
{
    Buf *b = newbuf();
    bput(b, "d_");
    bput(b, f->cname);
    bput(b, "_");
    bputn(b, i);
    return bstr(b);
}

/* the environment cell holding a nested function's default value */
char *defcapname(Fn *f, int i)
{
    Buf *b = newbuf();
    bput(b, "$default_");
    bput(b, f->cname);
    bput(b, "_");
    bputn(b, i);
    return bstr(b);
}

char *mangle(char *pre, char *s)
{
    char *c = xalloc(strlen(pre) + strlen(s) + 1);
    strcpy(c, pre);
    strcat(c, s);
    return c;
}

int isglobal(char *s) { return !curfn || inlist(gnames, ngnames, s); }

/* ---- closure cells ---- */
static char *cmember(Type *t)
{
    if (intlike(t)) return "i";
    if (t->k == TY_STR) return "s";
    if (t->k == TY_LIST || t->k == TY_TUPLE) return "l";
    if (t->k == TY_BYTES) return "y";
    if (t->k == TY_EXC) return "x";
    if (t->k == TY_MODEL) return "m";
    if (t->k == TY_SOCK) return "so";
    if (t->k == TY_RESP) return "r";
    if (t->k == TY_FILE || t->k == TY_TFILE) return "f";
    if (t->k == TY_CTX) return "c";
    if (t->k == TY_STAT) return "st";
    if (t->k == TY_PROC) return "p";
    if (t->k == TY_HASH) return "h";
    if (t->k == TY_QCON) return "qc";
    if (t->k == TY_QCUR) return "qr";
    if (t->k == TY_ZOBJ) return "z";
    if (t->k == TY_ITER) return "it";
    return "d";
}

Cap *findcap(Fn *f, char *s)
{
    if (!f) return 0;
    for (Cap *c = f->caps; c; c = c->next) if (!strcmp(c->name, s)) return c;
    return 0;
}

static Cap *addcap(Fn *f, char *s)
{
    Cap *c = findcap(f, s);
    if (c) return c;
    c = xalloc(sizeof(Cap));
    c->name = s;
    c->t = 0;
    c->index = f->envslots++;
    c->next = f->caps;
    f->caps = c;
    return c;
}

static int isparam(Fn *f, char *s)
{
    if (!f || !f->def) return 0;
    for (Node *p = f->def->a; p; p = p->next) if (!strcmp(p->s, s)) return 1;
    return 0;
}

/* does this function have a local binding of s? global and nonlocal
 * declarations are bindings of another scope; nested def names are not
 * values in v1 and scan() does not put them in lnames. */
static int scope_binds(Fn *f, char *s)
{
    if (!f) return 0;
    if (inlist(f->gnames, f->ngnames, s) || inlist(f->nonlocs, f->nnonlocs, s)) return 0;
    return isparam(f, s) || inlist(f->lnames, f->nlnames, s);
}

/* the nearest enclosing function that binds s, and the number of
 * environment links from curfn to it (1: the parent). curfn's own
 * local bindings and global declarations shadow it; a nonlocal
 * declaration deliberately bypasses a local assignment of the name. */
Fn *capture_owner(char *s, int *depth, Cap **cap)
{
    if (!curfn) return 0;
    int nonl = inlist(nonlocs, nnonlocs, s);
    if (!nonl) {
        if (inlist(gnames, ngnames, s)) return 0;
        if (isparam(curfn, s) || inlist(lnames, nlnames, s)) return 0;
    }
    int d = 1;
    for (Fn *f = curfn->parent; f; f = f->parent, d++) {
        if (!scope_binds(f, s)) continue;
        Cap *c = findcap(f, s);
        if (!c) return 0;
        *depth = d;
        *cap = c;
        return f;
    }
    return 0;
}

/* a Var whose cname is the typed lvalue of one environment cell */
Var *capture_var(Fn *owner, Cap *cap, int depth)
{
    if (!cap->t) err(curline, "captured variable '%s' is used before its first assignment", cap->name);
    Buf *e = newbuf();
    if (!depth) bput(e, "_e");
    else if (depth == 1) bput(e, "_pe");
    else {
        bput(e, "ty_envup(_pe, ");
        bputn(e, depth - 1);
        bput(e, ")");
    }
    Buf *c = newbuf();
    bput(c, bstr(e));
    bput(c, "->v[");
    bputn(c, cap->index);
    bput(c, "].");
    bput(c, cmember(cap->t));
    Var *v = xalloc(sizeof(Var));
    v->name = cap->name;
    v->t = cap->t;
    v->cell = cap->index;
    v->env = xstrdup(bstr(e));
    v->cname = bstr(c);
    (void)owner;
    return v;
}

/* resolve a read of an enclosing function's variable */
Var *capture_lookup(char *s, int line)
{
    int depth = 0;
    Cap *c = 0;
    Fn *owner = capture_owner(s, &depth, &c);
    if (!owner) err(line, "no binding for nonlocal '%s' found", s);
    return capture_var(owner, c, depth);
}

Var *lookup(char *s, int line)
{
    Var *v;
    if (curfn && !inlist(gnames, ngnames, s)) {
        v = findvar(locals, s);
        if (v) return v;
        if (inlist(nonlocs, nnonlocs, s)) return capture_lookup(s, line);
        if (inlist(lnames, nlnames, s))
            err(line, "local variable '%s' is used before its first assignment (give it a value or a type first)", s);
        int depth = 0;
        Cap *c = 0;
        Fn *owner = capture_owner(s, &depth, &c);
        if (owner) return capture_var(owner, c, depth);
    }
    v = findvar(globals, s);
    if (v) return v;
    if (findfn(s) || mod_isname(s)) err(line, "function or module '%s' used as a value: Tryton v1 has no function values", s);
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
    if (curfn && inlist(nonlocs, nnonlocs, s)) {
        Var *v = capture_lookup(s, line);
        if (!teq(v->t, t)) {
            char *m = tn2("'%%s' has type %s; it cannot be assigned a %s", v->t, t);
            err(line, m, s);
        }
        return v;
    }
    Var *v = findvar(g ? globals : locals, s);
    /* in a comprehension a target shadows even a captured name; a new
     * target of the same comprehension reuses its cN_ variable */
    if (v && v->compcap) v = 0;
    if (v) {
        if (!teq(v->t, t)) {
            char *m = tn2("'%%s' has type %s; it cannot be assigned a %s", v->t, t);
            err(line, m, s);
        }
        return v;
    }
    if (t->k == TY_NONE) err(line, "cannot assign the result of a function that returns None to '%s'", s);
    Cap *cap = !g && curfn ? findcap(curfn, s) : 0;
    if (cap) {
        if (!cap->t) cap->t = t;
        else if (!teq(cap->t, t)) {
            char *m = tn2("'%%s' has type %s; it cannot be assigned a %s", cap->t, t);
            err(line, m, s);
        }
        v = capture_var(curfn, cap, 0);
        v->next = locals;
        locals = v;
        return v;
    }
    v = xalloc(sizeof(Var));
    v->name = s;
    v->t = t;
    v->cell = -1;
    if (g) {
        v->cname = mangle(curmod ? curmod->gpre : "g_", s);
        v->next = globals;
        globals = v;
        if (!umod_imported_name(s)) {
            UMSym *sym = umod_add(curmod, s, UM_VAR, 0);
            sym->var = v;
        }
    } else {
        v->cname = mangle(varpre, s);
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

/* used while a function is generated: give every local binding of a
 * function with nested functions a cell. Conservative but simple, and
 * only such functions pay for it. */
void fn_caps(Fn *f)
{
    if (!f->child) return;
    for (Node *p = f->def->a; p; p = p->next) {
        Cap *c = addcap(f, p->s);
        int i = 0;
        for (Node *q = f->def->a; q != p; q = q->next) i++;
        c->t = f->pt[i];
    }
    for (int i = 0; i < nlnames; i++)
        if (!inlist(gnames, ngnames, lnames[i]) && !inlist(nonlocs, nnonlocs, lnames[i])) addcap(f, lnames[i]);
    /* defaults of directly nested functions belong to this activation:
     * evaluating inner's def in a recursive call must not overwrite
     * the default an outer activation's inner uses. */
    for (Fn *ch = f->child; ch; ch = ch->sibling) {
        int i = 0;
        for (Node *p = ch->def->a; p; p = p->next, i++) {
            if (!p->b) continue;
            Cap *c = addcap(f, defcapname(ch, i));
            if (!c->t) c->t = ch->pt[i];
        }
    }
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
