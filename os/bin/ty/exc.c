/* exc.c - exceptions in Tryton (docs/TRYTON.md): exception classes,
 * raise, try/except/else/finally and with.
 *
 * The runtime (os/lib/tyexc.c) keeps a stack of handlers. A try pushes
 * one and calls setjmp in the function itself, so trc keeps that
 * function's variables in memory and they survive the longjmp:
 *
 *     ty_push(&_h1);
 *     if (!setjmp(_h1.jb)) { body; ty_pop(&_h1); else-body }
 *     else { _t2 = ty_cur; if (ty_isa(_t2, "ValueError")) {...} else ty_raise(_t2); }
 *
 * ty_raise pops the handler it jumps to. A finally is a second handler
 * around all of that, and its body is written out on each way out: the
 * normal end, the exception (then raised again), and every return,
 * break and continue that leaves the try, which first pop the handlers
 * and run the finally bodies between them and their target (the
 * stack below). */
#include "ty.h"

/* the builtin classes and their bases, as in os/lib/tyexc.c */
static char *exctab[] = {
    "BaseException", 0,
    "SystemExit", "BaseException",
    "KeyboardInterrupt", "BaseException",
    "Exception", "BaseException",
    "ArithmeticError", "Exception",
    "ZeroDivisionError", "ArithmeticError",
    "OverflowError", "ArithmeticError",
    "AssertionError", "Exception",
    "AttributeError", "Exception",
    "LookupError", "Exception",
    "IndexError", "LookupError",
    "KeyError", "LookupError",
    "NameError", "Exception",
    "UnboundLocalError", "NameError",
    "RuntimeError", "Exception",
    "NotImplementedError", "RuntimeError",
    "RecursionError", "RuntimeError",
    "TypeError", "Exception",
    "ValueError", "Exception",
    "UnicodeError", "ValueError",
    "UnicodeDecodeError", "UnicodeError",
    "UnicodeEncodeError", "UnicodeError",
    "MemoryError", "Exception",
    "EOFError", "Exception",
    "OSError", "Exception",
    "BlockingIOError", "OSError",
    "ChildProcessError", "OSError",
    "FileExistsError", "OSError",
    "FileNotFoundError", "OSError",
    "InterruptedError", "OSError",
    "IsADirectoryError", "OSError",
    "NotADirectoryError", "OSError",
    "PermissionError", "OSError",
    "ProcessLookupError", "OSError",
    "TimeoutError", "OSError",
    "ConnectionError", "OSError",
    "BrokenPipeError", "ConnectionError",
    "ConnectionAbortedError", "ConnectionError",
    "ConnectionRefusedError", "ConnectionError",
    "ConnectionResetError", "ConnectionError",
    0
};

/* the classes of modules (socket.gaierror, urllib.error.HTTPError):
 * not builtin names */
static char *modtab[] = {
    "gaierror", "OSError",
    "herror", "OSError",
    "URLError", "OSError",
    "HTTPError", "URLError",
    "SSLError", "OSError",
    "SSLCertVerificationError", "SSLError",
    "SSLZeroReturnError", "SSLError",
    "SSLEOFError", "SSLError",
    "SubprocessError", "Exception",
    "CalledProcessError", "SubprocessError",
    "JSONDecodeError", "ValueError",
    "Error", "Exception",                   /* sqlite3's (PEP 249) */
    "InterfaceError", "Error",
    "DatabaseError", "Error",
    "DataError", "DatabaseError",
    "OperationalError", "DatabaseError",
    "IntegrityError", "DatabaseError",
    "InternalError", "DatabaseError",
    "ProgrammingError", "DatabaseError",
    "NotSupportedError", "DatabaseError",
    "error", "Exception",                   /* zlib's */
    0
};

/* the program's own: class E(Exception): pass */
typedef struct Cls { char *name, *base; int defined; struct Cls *next; } Cls;
static Cls *uclasses;
int exc_strict;                 /* compiling module code: classes must be defined first */

static Cls *ufind(char *s)
{
    for (Cls *c = uclasses; c; c = c->next) if (!strcmp(c->name, s)) return c;
    return 0;
}

static char *bfind(char *s)
{
    for (int i = 0; exctab[i]; i += 2) if (!strcmp(exctab[i], s)) return exctab[i];
    return 0;
}

static char *mfind(char *s)
{
    for (int i = 0; modtab[i]; i += 2) if (!strcmp(modtab[i], s)) return modtab[i];
    return 0;
}

char *exc_class(char *s)
{
    UMSym *sym = curmod ? umod_sym(curmod, s) : 0;
    if (sym && sym->kind == UM_EXC) {
        Cls *c = ufind(sym->exc);
        if (c && exc_strict && !curfn && !c->defined) err(curline, "class '%s' is used before its class statement", s);
        return sym->exc;
    }
    return bfind(s);
}

/* the class a node names (ValueError, socket.timeout), or 0 */
char *exc_ref(Node *n)
{
    char *m = mod_class(n);
    if (m) return m;
    if (n->k == N_NAME) {
        if (findfn(n->s) || findvar(locals, n->s) || findvar(globals, n->s)) return 0;
        return exc_class(n->s);
    }
    return 0;
}

/* class statements, before anything is compiled; ty_defclass calls for
 * main */
void exc_classes(Node *prog, Buf *init)
{
    for (Node *s = prog; s; s = s->next) {
        if (s->k != N_CLASS) continue;
        curline = s->line;
        if (!s->a) err(s->line, "class '%s': Tryton v1 has only exception classes, class E(Exception): pass", s->s);
        char *base = 0;
        if (s->a->k == N_NAME) {
            UMSym *bs = umod_sym(curmod, s->a->s);
            base = bs && bs->kind == UM_EXC ? bs->exc : s->a->s;
        }
        if (s->a->k == N_ATTR) base = mod_class(s->a);
        if (!base || (!bfind(base) && !ufind(base) && !mfind(base)))
            err(s->line, "class '%s': Tryton v1 has only exception classes, class E(Exception): pass", s->s);
        if (bfind(s->s) || ufind(s->s)) err(s->line, "class '%s' is defined twice or shadows a builtin class", s->s);
        if (uses_zlib && !strcmp(s->s, "error"))
            err(s->line, "class '%s' would be zlib's class of that name in Tryton v1 (class names are global)", s->s);
        if (uses_sqlite && mfind(s->s))
            for (int i = 3; sqlite3_names[i]; i++)
                if (!strcmp(sqlite3_names[i], s->s)) err(s->line, "class '%s' would be sqlite3's class of that name in Tryton v1 (class names are global)", s->s);
        for (Node *b = s->b; b; b = b->next)
            if (b->k != N_PASS && !(b->k == N_EXPR && b->a->k == N_STR))
                err(b->line, "a class body can only be pass or a docstring in Tryton v1%s", "");
        Cls *c = xalloc(sizeof(Cls));
        c->name = s->s;
        c->base = ufind(base) ? ufind(base)->name : bfind(base) ? bfind(base) : mfind(base);
        c->next = uclasses;
        uclasses = c;
        UMSym *sym = umod_add(curmod, s->s, UM_EXC, 0);
        sym->exc = c->name;
        bput(init, "    ty_defclass(\"");
        bput(init, c->name);
        bput(init, "\", \"");
        bput(init, c->base);
        bput(init, "\");\n");
    }
}

static char *base_of(char *s)
{
    Cls *c = ufind(s);
    if (c) return c->base;
    for (int i = 0; exctab[i]; i += 2) if (!strcmp(exctab[i], s)) return exctab[i + 1];
    for (int i = 0; modtab[i]; i += 2) if (!strcmp(modtab[i], s)) return modtab[i + 1];
    return 0;
}

/* is class a b or a subclass of b? */
int exc_sub(char *a, char *b)
{
    for (; a; a = base_of(a)) if (!strcmp(a, b)) return 1;
    return 0;
}

void exc_defined(Node *n) { ufind(n->s)->defined = 1; }

/* C code that tests the exception in x against a class or a tuple of
 * classes */
static void match(Buf *o, Node *cls, char *x)
{
    Node *one = cls->k == N_TUPLE ? cls->a : cls;
    for (Node *c = one; c; c = cls->k == N_TUPLE ? c->next : 0) {
        char *name = exc_ref(c);
        if (!name) err(c->line, "except needs an exception class or a tuple of them%s", "");
        if (c != one) bput(o, " || ");
        bput(o, "ty_isa(");
        bput(o, x);
        bput(o, ", \"");
        bput(o, name);
        bput(o, "\")");
    }
}

/* Cls(...): a new exception */
Type *exc_call(Node *n, Buf *o)
{
    char *cls = exc_ref(n->a);
    if (!cls) return 0;
    int nkw, na = countargs(n->b, &nkw);
    Op ops[2];
    if (nkw) err(n->line, "keyword arguments are not in Tryton v1%s", "");
    if (na > 2) nargs(n, cls, na, 0, 2);
    int i = 0;
    for (Node *a = n->b; a; a = a->next) gop(&ops[i++], a, 0);
    Buf *fmt = newbuf();
    if (!strcmp(cls, "SystemExit") && na == 1) {
        if (intlike(ops[0].t)) callf(o, "ty_exitcode(%0)", ops, 1);
        else if (ops[0].t->k == TY_STR) callf(o, "ty_exitmsg(%0)", ops, 1);
        else err(n->line, "SystemExit takes an int or a str in Tryton v1%s", "");
        return T_EXC;
    }
    if (na == 0) {
        bput(o, "ty_exnew(\"");
        bput(o, cls);
        bput(o, "\", \"\", \"\")");
        return T_EXC;
    }
    bput(fmt, na == 1 ? "ty_exarg(\"" : "ty_exos(\"");
    bput(fmt, cls);
    if (na == 1) {
        if (opaque(ops[0].t)) err(n->line, "an exception's argument must be printable in Tryton v1%s", "");
        bput(fmt, "\", %b0, %t0)");
        callf(o, bstr(fmt), ops, 1);
        return T_EXC;
    }
    /* OSError(errno, strerror) and its subclasses */
    if (!exc_sub(cls, "OSError") || !intlike(ops[0].t) || ops[1].t->k != TY_STR)
        err(n->line, "an exception takes one argument in Tryton v1 (two only for OSError(errno, strerror))%s", "");
    bput(fmt, "\", %0, %1, 0)");
    callf(o, bstr(fmt), ops, 2);
    return T_EXC;
}

/* isinstance(e, Cls) and type(e).__name__ */
Type *exc_isinstance(Node *n, Buf *o)
{
    int nkw, na = countargs(n->b, &nkw);
    Op ops[1];
    if (nkw || na != 2) err(n->line, "isinstance() takes 2 arguments%s", "");
    gop(&ops[0], n->b, 0);
    if (ops[0].t->k != TY_EXC) err(n->line, "isinstance() is only for exceptions in Tryton v1 (other types are known when compiling)%s", "");
    char *x = newtemp(T_EXC);
    bput(o, "(");
    bput(o, x);
    bput(o, " = ");
    bput(o, bstr(ops[0].b));
    bput(o, ", ");
    match(o, n->b->next, x);
    bput(o, ")");
    return T_BOOL;
}

Type *exc_attr(Node *n, Buf *o)
{
    Node *a = n->a;
    if (strcmp(n->s, "__name__") || a->k != N_CALL || !isbuiltin(a->a, "type")) return 0;
    int nkw, na = countargs(a->b, &nkw);
    Op ops[1];
    if (nkw || na != 1) err(n->line, "type() takes 1 argument%s", "");
    gop(&ops[0], a->b, 0);
    if (ops[0].t->k != TY_EXC) err(n->line, "type(x).__name__ is only for exceptions in Tryton v1%s", "");
    callf(o, "ty_clsname(%0)", ops, 1);
    return T_STR;
}

/* ---- the stack of handlers and finally bodies, while compiling ---- */
typedef struct Unw {
    char *h;            /* a handler to pop, or 0 */
    Node *fin;          /* a finally body to run */
    int loop;           /* loopdepth where it was pushed */
} Unw;
static Unw unw[100];
static int nunw;
static char *caught;    /* the exception the enclosing except block handles */

void exc_reset(void)
{
    nunw = 0;
    caught = 0;
}

static void push(char *h, Node *fin)
{
    if (nunw == 100) err(curline, "try statements nested too deeply%s", "");
    unw[nunw].h = h;
    unw[nunw].fin = fin;
    unw[nunw].loop = loopdepth;
    nunw++;
}

/* pop the handlers and run the finally bodies down to level */
static void unwind_to(Buf *o, int level)
{
    int saved = nunw;
    for (int i = saved - 1; i >= level; i--) {
        nunw = i;
        if (unw[i].h) emit(o, "ty_pop(&", unw[i].h, ");");
        else gen_block(unw[i].fin, o);
    }
    nunw = saved;
}

int exc_active(void) { return nunw; }

/* before a return: everything */
void exc_unwind_return(Buf *o) { unwind_to(o, 0); }

/* before break or continue: what was pushed inside the innermost loop */
void exc_unwind_loop(Buf *o)
{
    int level = nunw;
    while (level > 0 && unw[level - 1].loop >= loopdepth) level--;
    unwind_to(o, level);
}

static char *newhandler(void)
{
    Buf *b = newbuf();
    bput(b, "_h");
    bputn(b, ++ntemp);
    bput(decls, "    TyTry ");
    bput(decls, bstr(b));
    bput(decls, ";\n");
    return bstr(b);
}

void raise_stmt(Node *n, Buf *o)
{
    if (!n->a) {
        if (!caught) err(n->line, "a bare 'raise' outside an except block is not in Tryton v1%s", "");
        emit(o, "ty_raise(", caught, ");");
        return;
    }
    char *cls = exc_ref(n->a);
    if (cls) {
        emit(o, "ty_raise(ty_exnew(\"", cls, "\", \"\", \"\"));");
        return;
    }
    Op v;
    gop(&v, n->a, 0);
    if (v.t->k != TY_EXC) err(n->line, "raise needs an exception, got %s", tname(v.t));
    emit(o, "ty_raise(", bstr(v.b), ");");
}

/* try/except/else, without the finally */
static void try_except(Node *n, Buf *o)
{
    if (!n->b) { gen_block(n->a, o); return; }
    char *h = newhandler(), *x = newtemp(T_EXC);
    emit(o, "ty_push(&", h, ");");
    emit(o, "if (!setjmp(", h, ".jb)) {");
    depth++;
    push(h, 0);
    gen_block(n->a, o);
    nunw--;
    emit(o, "ty_pop(&", h, ");");
    gen_block(n->c, o);
    depth--;
    emit(o, "} else {", 0, 0);
    depth++;
    emit(o, x, " = ty_cur;", 0);
    char *saved = caught;
    caught = x;
    int bare = 0;
    for (Node *e = n->b; e; e = e->next) {
        curline = e->line;
        if (!e->a) {
            emit(o, e == n->b ? "{" : "} else {", 0, 0);
            bare = 1;
        } else {
            Buf *c = newbuf();
            match(c, e->a, x);
            emit(o, e == n->b ? "if (" : "} else if (", bstr(c), ") {");
        }
        depth++;
        if (e->s) {
            Buf *a = newbuf();
            bput(a, target(e->s, T_EXC, e->line)->cname);
            bput(a, " = ");
            emit(o, bstr(a), x, ";");
        }
        gen_block(e->b, o);
        depth--;
    }
    caught = saved;
    if (!bare) {
        emit(o, "} else {", 0, 0);
        depth++;
        emit(o, "ty_raise(", x, ");");
        depth--;
    }
    emit(o, "}", 0, 0);
    depth--;
    emit(o, "}", 0, 0);
}

/* the try (or with body) t inside a handler that runs fin on every way
 * out */
static void with_finally2(Node *t, Node *body, Node *fin, Node *efin, Buf *o);
static void with_finally(Node *t, Node *body, Node *fin, Buf *o) { with_finally2(t, body, fin, fin, o); }

/* efin: what runs instead of fin when the body raises */
static void with_finally2(Node *t, Node *body, Node *fin, Node *efin, Buf *o)
{
    char *h = newhandler(), *x = newtemp(T_EXC);
    emit(o, "ty_push(&", h, ");");
    emit(o, "if (!setjmp(", h, ".jb)) {");
    depth++;
    push(0, fin);
    push(h, 0);
    if (t) try_except(t, o);
    else gen_block(body, o);
    nunw -= 2;
    emit(o, "ty_pop(&", h, ");");
    gen_block(fin, o);
    depth--;
    emit(o, "} else {", 0, 0);
    depth++;
    emit(o, x, " = ty_cur;", 0);
    gen_block(efin, o);
    emit(o, "ty_raise(", x, ");");
    depth--;
    emit(o, "}", 0, 0);
}

void try_stmt(Node *n, Buf *o)
{
    if (n->d) with_finally(n, 0, n->d, o);
    else try_except(n, o);
}

/* with EXPR as NAME: body  ->  NAME = EXPR, then the body in a try
 * whose finally closes it (sockets and urlopen responses) */
void with_stmt(Node *n, Buf *o)
{
    Op v;
    gop(&v, n->a, 0);
    char *close = v.t->k == TY_SOCK ? "ty_sclose(" : v.t->k == TY_RESP ? "ty_rclose(" :
                  v.t->k == TY_FILE || v.t->k == TY_TFILE ? "ty_ioclose(" : 0;
    if (v.t->k == TY_QCON) close = "ty_qexit(";      /* commits, or rolls back; does not close */
    if (!close) err(n->line, "with: Tryton v1 has it for sockets, their files, urlopen() responses and sqlite3 connections, not %s", tname(v.t));
    char *var;
    if (n->b) {
        Var *t = target(n->b->s, v.t, n->line);
        indent(o);
        bput(o, t->cname);
        bput(o, " = ");
        bput(o, bstr(v.b));
        bput(o, ";\n");
        var = t->cname;
    } else var = settemp(o, bstr(v.b), v.t);
    Node *fin = mknode(N_EXPR, n->line), *raw = mknode(N_RAW, n->line);
    Buf *c = newbuf();
    bput(c, close);
    bput(c, var);
    if (v.t->k != TY_QCON) {
        bput(c, ")");
        raw->s = bstr(c);
        raw->ty = T_NONE;
        fin->a = raw;
        with_finally(0, n->c, fin, o);
        return;
    }
    Node *efin = mknode(N_EXPR, n->line), *eraw = mknode(N_RAW, n->line);
    Buf *e = newbuf();
    bput(e, bstr(c));
    bput(c, ", 1)");
    bput(e, ", 0)");
    raw->s = bstr(c);
    eraw->s = bstr(e);
    raw->ty = eraw->ty = T_NONE;
    fin->a = raw;
    efin->a = eraw;
    with_finally2(0, n->c, fin, efin, o);
}
