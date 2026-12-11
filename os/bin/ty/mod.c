/* mod.c - Tryton's built-in modules (docs/TRYTON.md): imports, and the
 * names they bring. The modules themselves are tnn.c (tnn), net.c
 * (sys, os.urandom, gc, socket, select, urllib.request, urllib.error)
 * and osmod.c (os, os.path, shutil); the program's own modules are
 * umod.c. open(path).read() is here.
 *
 * import M [as A]         M.f(...), M.Type; import urllib.request
 * from M import *         f(...), Type
 * from M import a, b as c only those names
 *
 * Imports come first in the file (after a docstring), so the names are
 * known before any function is compiled. */
#include "ty.h"

extern char *tnn_names[];
static char *sys_names[] = { "argv", "exit", "stdin", "stdout", "stderr", 0 };
static char *gc_names[] = { "collect", 0 };
static char *socket_names[] = { "socket", "socketpair", "AF_UNIX", "AF_INET", "SOCK_STREAM", "SOCK_DGRAM", "SOL_SOCKET", "SO_REUSEADDR",
    "SHUT_RD", "SHUT_WR", "SHUT_RDWR", "gethostbyname", "create_connection", "timeout", "error", "gaierror",
    "herror", 0 };
static char *select_names[] = { "select", 0 };
static char *request_names[] = { "urlopen", 0 };
static char *error_names[] = { "URLError", "HTTPError", 0 };
static char *typing_names[] = { "BinaryIO", "TextIO", 0 };
static char *ssl_names[] = { "create_default_context", "SSLContext", "SSLSocket", "PROTOCOL_TLS_CLIENT", "SSLError",
    "SSLCertVerificationError", "CertificateError", "SSLZeroReturnError", "SSLEOFError", 0 };
static char *no_names[] = { 0 };

extern char *term_names[];
extern char *time_names[];
extern char *random_names[];
static Mod mods[] = {
    { "tnn", 0, 0 },
    { "term", term_names, 0 },
    { "time", time_names, 0 },
    { "random", random_names, 0 },
    { "sys", sys_names, 0 },
    { "os", os_names, 0 },
    { "os.path", ospath_names, 0 },
    { "shutil", shutil_names, 0 },
    { "subprocess", subprocess_names, 0 },
    { "hashlib", hashlib_names, 0 },
    { "json", json_names, 0 },
    { "tryton", tryton_names, 0 },
    { "gc", gc_names, 0 },
    { "socket", socket_names, 0 },
    { "select", select_names, 0 },
    { "urllib.request", request_names, 0 },
    { "urllib.error", error_names, 0 },
    { "urllib", no_names, 0 },
    { "typing", typing_names, 0 },
    { "ssl", ssl_names, 0 },
    { "sqlite3", sqlite3_names, 0 },
    { "zlib", zlib_names, 0 },
    { 0, 0, 0 }
};

static Mod *findmod(char *s)
{
    if (!mods[0].names) mods[0].names = tnn_names;
    for (int i = 0; mods[i].name; i++) if (!strcmp(mods[i].name, s)) return &mods[i];
    return 0;
}

int mod_builtin_exists(char *s) { return findmod(s) != 0; }

void mod_begin_unit(void)
{
    for (int i = 0; mods[i].name; i++) mods[i].imported = 0;
}

static int has(Mod *m, char *s)
{
    for (int i = 0; m->names[i]; i++) if (!strcmp(m->names[i], s)) return 1;
    return 0;
}

static void add_name(Mod *m, char *s, char *alias, int line)
{
    if (!has(m, s)) {
        char *msg = xalloc(strlen(m->name) + 40);
        sprintf(msg, "cannot import name '%%s' from '%s'", m->name);
        err(line, msg, s);
    }
    umod_add_builtin(curmod, alias, m, s, line);
}

/* the module binding of import M: the first component binds the package
 * (import urllib.request binds urllib), an alias binds M itself */
static void bind_module(Node *n, Mod *m)
{
    char *alias = n->op;
    Mod *bind = m;
    if (!alias) {
        if (!strchr(n->s, '.')) alias = n->s;
        else {
            char *dot = strchr(n->s, '.');
            long len = dot - n->s;
            alias = xalloc(len + 1);
            memcpy(alias, n->s, len);
            alias[len] = 0;
            bind = findmod(alias);
        }
    }
    if (bind) umod_add_builtin(curmod, alias, bind, 0, n->line);
}

static void do_import(Node *n)
{
    UMod *sm = umod_find(n->s);
    if (sm) {
        umod_import(n, sm);
        n->n += 10;
        return;
    }
    Mod *m = findmod(n->s);
    if (!m) err(n->line, "import of '%s': Tryton v1 has the modules tnn, sys, os, os.path, shutil, subprocess, hashlib, json, tryton, gc, socket, select, urllib.request, urllib.error, ssl, sqlite3, zlib, term, time, random and typing, and the program's own modules", n->s);
    if (!strcmp(n->s, "ssl") || !strcmp(n->s, "urllib.request")) uses_tls = 1;
    if (!strcmp(n->s, "hashlib")) uses_crypto = 1;
    if (!strcmp(n->s, "sqlite3")) uses_sqlite = 1;
    if (!strcmp(n->s, "zlib")) uses_zlib = 1;
    if (n->n == 0) {
        m->imported = 1;
        if (!strncmp(n->s, "urllib.", 7)) findmod("urllib")->imported = 1;
        if (!strcmp(n->s, "os") || !strcmp(n->s, "os.path")) findmod("os")->imported = findmod("os.path")->imported = 1;
        bind_module(n, m);
    } else if (n->n == 1) for (int i = 0; m->names[i] && *m->names[i]; i++) add_name(m, m->names[i], m->names[i], n->line);
    else for (Node *x = n->a; x; x = x->next) add_name(m, x->s, x->op ? x->op : x->s, x->line);
    n->n += 10;                                 /* done */
}

void mod_imports(Node *prog)
{
    Node *s = prog;
    if (s && s->k == N_EXPR && s->a->k == N_STR) s = s->next;      /* docstring */
    for (; s && s->k == N_IMPORT; s = s->next) do_import(s);
}

void mod_import_stmt(Node *n, Buf *o)
{
    if (n->n < 10)
        err(n->line, "import %s: imports must come first in the file in Tryton v1", n->s);
    umod_import_code(n, o);
}

int mod_isname(char *s) { return umod_imported_name(s); }

/* the dotted name of a chain of names (urllib.request), or 0 */
static char *dotted(Node *n)
{
    if (n->k == N_NAME) return n->s;
    if (n->k != N_ATTR) return 0;
    char *a = dotted(n->a);
    if (!a) return 0;
    char *d = xalloc(strlen(a) + strlen(n->s) + 2);
    strcpy(d, a);
    strcat(d, ".");
    strcat(d, n->s);
    return d;
}

static Mod *boundmod(char *s)
{
    UMSym *x = umod_sym(curmod, s);
    return x && x->kind == UM_BMOD ? x->bmod : 0;
}

/* Resolve the dotted base of an attribute to the module it names. The
 * first component must be bound by an import; an alias can name a
 * submodule directly (import os.path as path), or the package whose
 * canonical name continues the path (import os as o; o.path.join). */
static Mod *module_named(char *d)
{
    Mod *b = boundmod(d);
    if (b) return b;
    char *dot = strchr(d, '.');
    if (!dot) return 0;
    long len = dot - d;
    char *first = xalloc(len + 1);
    memcpy(first, d, len);
    first[len] = 0;
    b = boundmod(first);
    if (!b) return 0;
    Buf *path = newbuf();
    bput(path, b->name);
    bput(path, dot);
    Mod *m = findmod(bstr(path));
    return m && m->imported ? m : 0;
}

/* does n name something of a built-in module (M.name, or a name
 * imported from it)? Then *name is that name. Unknown names of an
 * imported module are an error. */
static Mod *modref(Node *n, char **name)
{
    if (n->k == N_NAME) {
        if (findvar(locals, n->s) || findvar(globals, n->s) || findfn(n->s)) return 0;
        UMSym *s = umod_sym(curmod, n->s);
        if (s && s->kind == UM_BNAME) {
            *name = s->bname;
            return s->bmod;
        }
        return 0;
    }
    if (n->k != N_ATTR) return 0;
    char *d = dotted(n->a);
    if (!d) return 0;
    Mod *m = module_named(d);
    if (!m) return 0;
    if (!has(m, n->s)) {
        char *msg = xalloc(strlen(m->name) + 40);
        sprintf(msg, "module '%s' has no attribute '%%s' in Tryton v1", m->name);
        err(n->line, msg, n->s);
    }
    *name = n->s;
    return m;
}

/* the symbol of a source module's m.name; missing names are errors here
 * because a module attribute can never be an object attribute */
static int user_member(Node *n, UMSym **sp, UMod **mp)
{
    UMod *m = umod_attrmodule(n);
    if (!m) return 0;
    UMSym *s = umod_sym(m, n->s);
    if (!s) {
        Buf *b = newbuf();
        bput(b, "module '");
        bput(b, m->name);
        bput(b, "' has no attribute '%s'");
        err(n->line, bstr(b), n->s);
    }
    *sp = s;
    *mp = m;
    return 1;
}

static int is(Mod *m, char *s) { return !strcmp(m->name, s); }

Type *mod_annot(Node *n)
{
    UMSym *us;
    UMod *um;
    if (user_member(n, &us, &um)) {
        if (us->kind == UM_EXC) return T_EXC;
        err(n->line, "%s is not a type", n->s);
    }
    char *name;
    Mod *m = modref(n, &name);
    if (!m) return 0;
    if (is(m, "tnn") && !strcmp(name, "Model")) return T_MODEL;
    if (is(m, "socket") && !strcmp(name, "socket")) return T_SOCK;
    if (is(m, "ssl") && !strcmp(name, "SSLContext")) return T_CTX;
    if (is(m, "ssl") && !strcmp(name, "SSLSocket")) return T_SOCK;
    if (is(m, "typing")) return !strcmp(name, "BinaryIO") ? T_FILE : T_TFILE;
    if (is(m, "os") && !strcmp(name, "stat_result")) return T_STAT;
    if (is(m, "sqlite3") && !strcmp(name, "Connection")) return T_QCON;
    if (is(m, "sqlite3") && !strcmp(name, "Cursor")) return T_QCUR;
    if (is(m, "subprocess") && !strcmp(name, "CompletedProcess"))
        err(n->line, "a CompletedProcess's type depends on capture_output and text: it cannot be named in Tryton v1%s", "");
    if (mod_class(n)) return T_EXC;
    err(n->line, "%s is not a type", name);
    return 0;
}

/* the class a built-in member names, or 0 */
static char *builtin_class(Mod *m, char *name)
{
    if (is(m, "socket")) {
        if (!strcmp(name, "timeout")) return "TimeoutError";
        if (!strcmp(name, "error")) return "OSError";
        if (!strcmp(name, "gaierror") || !strcmp(name, "herror")) return name;
    }
    if (is(m, "urllib.error")) return name;
    if (is(m, "json") && !strcmp(name, "JSONDecodeError")) return name;
    if (is(m, "subprocess") && (!strcmp(name, "CalledProcessError") || !strcmp(name, "SubprocessError"))) return name;
    if (is(m, "ssl") && !strncmp(name, "SSL", 3) && strcmp(name, "SSLContext") && strcmp(name, "SSLSocket")) return name;
    if (is(m, "ssl") && !strcmp(name, "CertificateError")) return "SSLCertVerificationError";
    if (is(m, "sqlite3") && strcmp(name, "connect") && strcmp(name, "Connection") && strcmp(name, "Cursor")) return name;
    if (is(m, "zlib") && !strcmp(name, "error")) return name;
    return 0;
}

/* socket.timeout, a program's own exception class, and the aliases of
 * either: the class the node names, or 0 */
char *mod_class(Node *n)
{
    if (n->k == N_NAME) {
        UMSym *s = umod_sym(curmod, n->s);
        if (s && s->kind == UM_EXC) return exc_class(n->s);
        if (s && s->kind == UM_BNAME) return builtin_class(s->bmod, s->bname);
    }
    UMSym *us;
    UMod *um;
    if (user_member(n, &us, &um)) {
        if (us->kind == UM_EXC) return us->exc;
        if (us->kind == UM_BNAME) return builtin_class(us->bmod, us->bname);
        return 0;
    }
    char *name;
    Mod *m = modref(n, &name);
    return m ? builtin_class(m, name) : 0;
}

Type *mod_call(Node *n, Buf *o)
{
    if (n->a->k == N_NAME) {
        UMSym *s = umod_sym(curmod, n->a->s);
        if (s && s->kind == UM_FN && s->imported) return usercall(n, s->fn, o);
    }
    UMSym *us;
    UMod *um;
    if (user_member(n->a, &us, &um)) {
        if (us->kind == UM_FN) return usercall(n, us->fn, o);
        err(n->line, "%s is not a function", n->a->s);
    }
    char *f;
    Mod *m = modref(n->a, &f);
    if (!m) return 0;
    if (is(m, "term")) return term_call(f, n, o);
    if (is(m, "time")) return time_call(f, n, o);
    if (is(m, "random")) return random_call(f, n, o);
    if (is(m, "tnn")) return tnn_call(f, n, o);
    if ((is(m, "os") && strcmp(f, "urandom")) || is(m, "os.path") || is(m, "shutil")) return os_call(m->name, f, n, o);
    if (is(m, "subprocess")) {
        if (strcmp(f, "run")) err(n->line, "subprocess.%s is not a function", f);
        return proc_run(n, o);
    }
    if (is(m, "hashlib")) return hash_call(f, n, o);
    if (is(m, "json")) return json_call(f, n, o);
    if (is(m, "tryton")) return tryton_call(f, n, o);
    if (is(m, "sqlite3")) return sql_call(f, n, o);
    if (is(m, "zlib")) return z_call(f, n, o);
    return net_call(m->name, f, n, o);
}

/* open(path).read(), or open(path, "r").read(); sys.stdin.read() and
 * sys.stdin.isatty() */
Type *mod_method(Node *n, Buf *o)
{
    Node *obj = n->a->a;
    char *name;
    Mod *m = modref(obj, &name);
    if (m && is(m, "sys") && !strcmp(name, "stdin")) {
        if (n->b) err(n->line, "sys.stdin.%s() takes no arguments in Tryton v1", n->a->s);
        if (!strcmp(n->a->s, "read")) { bput(o, "ty_stdin_read()"); return T_STR; }
        if (!strcmp(n->a->s, "isatty")) { bput(o, "ty_stdin_isatty()"); return T_BOOL; }
        err(n->line, "sys.stdin has read() and isatty() in Tryton v1, not %s()", n->a->s);
    }
    /* open(path).read(): read at once and closed (open() itself is io.c) */
    if (obj->k != N_CALL || !isbuiltin(obj->a, "open")) return 0;
    int nkw, na = countargs(obj->b, &nkw);
    if (strcmp(n->a->s, "read") || n->b || nkw || na < 1 || na > 2) return 0;
    Node *mode = obj->b->next;
    if (mode && (mode->k != N_STR || (strcmp(mode->s, "r") && strcmp(mode->s, "rt")))) return 0;
    Op ops[1];
    gop(&ops[0], obj->b, 0);
    need(n, ops[0].t, T_STR, "open()");
    callf(o, "ty_fread(%0)", ops, 1);
    return T_STR;
}

/* the value of a built-in member */
static Type *builtin_value(Mod *m, char *name, Node *n, Buf *o)
{
    Type *t = is(m, "tnn") ? 0 : os_value(m->name, name, o);
    if (!t && !is(m, "tnn")) t = net_value(m->name, name, n, o);
    if (t) return t;
    err(n->line, "%s used as a value: functions and classes are not values in Tryton v1", name);
    return 0;
}

/* a value of a module: sys.argv, socket.AF_INET, AF_INET imported from
 * it, or a variable of one of the program's modules */
Type *mod_value(Node *n, Buf *o)
{
    if (n->k == N_NAME) {
        UMSym *s = umod_sym(curmod, n->s);
        if (s && s->imported && s->kind == UM_VAR) {
            bput(o, s->var->cname);
            return s->var->t;
        }
        if (s && s->kind == UM_BNAME) return builtin_value(s->bmod, s->bname, n, o);
    }
    UMSym *us;
    UMod *um;
    if (user_member(n, &us, &um)) {
        if (us->kind == UM_VAR) {
            bput(o, us->var->cname);
            return us->var->t;
        }
        if (us->kind == UM_BNAME) return builtin_value(us->bmod, us->bname, n, o);
        if (us->kind == UM_FN)
            err(n->line, "%s used as a value: functions are not values in Tryton v1", n->s);
        if (us->kind == UM_EXC)
            err(n->line, "class '%s' used as a value: classes are not values in Tryton v1 (call it, raise it or catch it)", n->s);
        err(n->line, "module '%s' used as a value: modules are not values in Tryton v1", n->s);
    }
    char *name;
    Mod *m = modref(n, &name);
    if (!m) return 0;
    return builtin_value(m, name, n, o);
}

/* a value of a module, or an attribute of an object (m.levels,
 * r.status) */
Type *mod_attr(Node *n, Buf *o)
{
    Op ops[1];
    Type *t = mod_value(n, o);
    if (t) return t;
    gop(&ops[0], n->a, 0);
    if (ops[0].t->k == TY_MODEL) return tnn_attr(n, ops, o);
    if (ops[0].t->k == TY_RESP || ops[0].t->k == TY_EXC) return net_attr(n, ops, o);
    if (ops[0].t->k == TY_STAT) return os_attr(n, ops, o);
    if (ops[0].t->k == TY_PROC) return proc_attr(n, ops, o);
    if (ops[0].t->k == TY_HASH) return hash_attr(n, ops, o);
    if (ops[0].t->k == TY_QCON || ops[0].t->k == TY_QCUR) return sql_attr(n, ops, o);
    if (ops[0].t->k == TY_ZOBJ) return z_attr(n, ops, o);
    err(n->line, "attribute '%s' is not in Tryton v1 (methods must be called)", n->s);
    return 0;
}
