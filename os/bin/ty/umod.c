/* umod.c - the program's own Tryton modules: finding and parsing them,
 * their namespaces, and the one C program they are linked into. The
 * built-in modules are mod.c; this file is the source-module half of
 * the import machinery (docs/TRYTON.md). */
#include "ty.h"

UMod *curmod, *mainmod;
static UMod *allmods;
static int nmods;
static UMod **order;
static int norder, ordercap;

char *readfile(char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "ty: cannot open %s\n", path); exit(2); }
    long cap = 4096, n = 0;
    char *s = xalloc(cap);
    int c;
    while ((c = getc(f)) != EOF) {
        if (n + 2 > cap) {
            char *t = xalloc(cap * 2);
            memcpy(t, s, n);
            s = t;
            cap *= 2;
        }
        s[n++] = (char)c;
    }
    s[n] = 0;
    fclose(f);
    return s;
}

/* ---- files ---- */
static char *dir_of(char *path)
{
    char *slash = strrchr(path, '/');
    if (!slash) return ".";
    if (slash == path) return "/";
    long n = slash - path;
    char *d = xalloc(n + 1);
    memcpy(d, path, n);
    d[n] = 0;
    return d;
}

static char *pathjoin(char *dir, char *name, char *ext)
{
    Buf *b = newbuf();
    bput(b, dir);
    if (strcmp(dir, "/")) bput(b, "/");
    bput(b, name);
    bput(b, ext);
    return bstr(b);
}

static int isfile(char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    fclose(f);
    return 1;
}

/* The directories a module is searched in, in order: the importing
 * file's, the main program's, each directory of TRYTONPATH (like
 * PYTHONPATH) and the system directory /usr/share/tryton, where the
 * world build installs the modules of os/share/tryton. */
static int moddirs(UMod *importer, char **dirs, int max)
{
    int n = 0;
    dirs[n++] = importer ? importer->dir : mainmod->dir;
    dirs[n++] = mainmod->dir;
    char *tp = getenv("TRYTONPATH");
    while (tp && *tp && n < max - 1) {
        char *c = strchr(tp, ':');
        long len = c ? c - tp : (long)strlen(tp);
        if (len > 0) {
            char *d = xalloc(len + 1);
            memcpy(d, tp, len);
            d[len] = 0;
            dirs[n++] = d;
        }
        tp = c ? c + 1 : tp + len;
    }
    dirs[n++] = "/usr/share/tryton";
    return n;
}

/* name.ty, then name.py, in each directory of moddirs. *seen lists the
 * paths for the error. */
static char *find_source(char *name, UMod *importer, Buf *seen)
{
    char *dirs[16];
    int nd = moddirs(importer, dirs, 16);
    for (int di = 0; di < nd; di++) {
        if (di && !strcmp(dirs[0], dirs[di])) continue;
        for (int ei = 0; ei < 2; ei++) {
            char *p = pathjoin(dirs[di], name, ei ? ".py" : ".ty");
            if (seen->n) bput(seen, ", ");
            bput(seen, p);
            if (isfile(p)) return p;
        }
    }
    return 0;
}

static int package_exists(char *name, UMod *importer)
{
    char *dirs[16];
    int nd = moddirs(importer, dirs, 16);
    for (int di = 0; di < nd; di++) {
        if (di && !strcmp(dirs[0], dirs[di])) continue;
        char *d = pathjoin(dirs[di], name, "");
        for (int ei = 0; ei < 2; ei++)
            if (isfile(pathjoin(d, "__init__", ei ? ".py" : ".ty"))) return 1;
    }
    return 0;
}

/* ---- loading ---- */
static UMod *newmod(char *name, char *path, int main)
{
    UMod *m = xalloc(sizeof(UMod));
    m->name = xstrdup(name);
    m->path = xstrdup(path);
    m->dir = dir_of(path);
    m->main = main;
    m->id = nmods++;
    Buf *b = newbuf();
    bput(b, "ty_m");
    bputn(b, m->id);
    bput(b, "_init");
    m->initfn = xstrdup(bstr(b));
    b = newbuf();
    bput(b, "ty_m");
    bputn(b, m->id);
    bput(b, "_done");
    m->guard = xstrdup(bstr(b));
    b = newbuf();
    bput(b, "g");
    bputn(b, m->id);
    bput(b, "_");
    m->gpre = xstrdup(bstr(b));
    m->next = allmods;
    allmods = m;
    return m;
}

UMod *umod_find(char *name)
{
    for (UMod *m = allmods; m; m = m->next)
        if (!m->main && !strcmp(m->name, name)) return m;
    return 0;
}

static Node *parsepath(char *path)
{
    srcname = path;
    lex(readfile(path), 1);
    return parse_file();
}

static UMod *loadstack[128];
static int nload;

static void circular(UMod *again, int line)
{
    Buf *b = newbuf();
    int at = 0;
    while (at < nload && loadstack[at] != again) at++;
    for (int i = at; i < nload; i++) {
        if (b->n) bput(b, " -> ");
        bput(b, loadstack[i]->name);
    }
    if (b->n) bput(b, " -> ");
    bput(b, again->name);
    err(line, "circular import: %s", bstr(b));
}

/* The import list of m: only the leading imports are in Tryton. Others
 * are diagnosed when the module is compiled, so they need no files here. */
static void scan_imports(UMod *m)
{
    Node *s = m->prog;
    if (s && s->k == N_EXPR && s->a->k == N_STR) s = s->next;
    for (; s && s->k == N_IMPORT; s = s->next) {
        srcname = m->path;
        if (mod_builtin_exists(s->s)) continue;
        if (strchr(s->s, '.'))
            err(s->line, "import of dotted module '%s': packages are not in Tryton v1", s->s);
        if (package_exists(s->s, m))
            err(s->line, "import of package '%s': packages are not in Tryton v1", s->s);
        Buf *seen = newbuf();
        char *path = find_source(s->s, m, seen);
        if (!path) {
            Buf *msg = newbuf();
            bput(msg, "No module named '");
            bput(msg, s->s);
            bput(msg, "' (searched: ");
            bput(msg, bstr(seen));
            bput(msg, ")");
            err(s->line, "%s", bstr(msg));
        }
        UMod *old = umod_find(s->s);
        if (old) {
            if (old->loading) circular(old, s->line);
            continue;
        }
        UMod *d = newmod(s->s, path, 0);
        if (nload == 128) err(s->line, "too many nested imports%s", "");
        loadstack[nload++] = d;
        d->loading = 1;
        d->prog = parsepath(path);
        scan_imports(d);
        d->loading = 0;
        nload--;
        srcname = m->path;
    }
}

/* parse the main program and every source module it imports */
UMod *umod_prepare(char *path)
{
    mainmod = newmod("__main__", path, 1);
    mainmod->prog = parsepath(path);
    scan_imports(mainmod);
    srcname = path;
    return mainmod;
}

/* ---- namespaces ---- */
UMSym *umod_sym(UMod *m, char *name)
{
    if (!m) return 0;
    for (UMSym *s = m->syms; s; s = s->next)
        if (!strcmp(s->name, name)) return s;
    return 0;
}

UMSym *umod_add(UMod *m, char *name, int kind, int imported)
{
    if (umod_sym(m, name))
        err(curline, "'%s' is imported from two modules", name);
    UMSym *s = xalloc(sizeof(UMSym));
    s->name = name;
    s->kind = kind;
    s->imported = imported;
    s->mod = m;
    s->next = m->syms;
    m->syms = s;
    return s;
}

void umod_add_builtin(UMod *m, char *name, Mod *bmod, char *bname, int line)
{
    curline = line;
    UMSym *old = umod_sym(m, name);
    if (old) {
        if (old->kind == (bname ? UM_BNAME : UM_BMOD) && old->bmod == bmod &&
            (!bname || !strcmp(old->bname, bname))) return;
        err(line, "'%s' is imported from two modules", name);
    }
    UMSym *s = umod_add(m, name, bname ? UM_BNAME : UM_BMOD, 1);
    s->bmod = bmod;
    s->bname = bname;
    s->orig = bname;
}

int umod_imported_name(char *s)
{
    UMSym *x = umod_sym(curmod, s);
    return x && x->imported;
}

/* the source module named by the base of m.x, or 0 */
UMod *umod_attrmodule(Node *n)
{
    if (n->k != N_ATTR || n->a->k != N_NAME) return 0;
    UMSym *s = umod_sym(curmod, n->a->s);
    return s && s->kind == UM_SMOD ? s->mod : 0;
}

/* the symbol m.x names; *owner is the module even when it is missing */
UMSym *umod_attrsym(Node *n, UMod **owner)
{
    UMod *m = umod_attrmodule(n);
    if (!m) return 0;
    *owner = m;
    return umod_sym(m, n->s);
}

/* a variable of the importing module, initialized from ms at run time */
static Var *copyvar(UMod *m, char *name, Var *src)
{
    Var *v = xalloc(sizeof(Var));
    v->name = name;
    v->t = src->t;
    v->cell = -1;
    v->cname = mangle(m->gpre, name);
    v->next = globals;
    globals = v;
    return v;
}

static void missing_name(UMod *m, char *name, int line)
{
    Buf *b = newbuf();
    bput(b, "cannot import name '");
    bput(b, name);
    bput(b, "' from '");
    bput(b, m->name);
    bput(b, "' (");
    bput(b, m->path);
    bput(b, ")");
    err(line, "%s", bstr(b));
}

static void bind_member(UMod *m, char *name, char *alias, int line)
{
    UMSym *ms = umod_sym(m, name);
    if (!ms) missing_name(m, name, line);
    UMSym *old = umod_sym(curmod, alias);
    if (old) {
        if (old->kind == ms->kind && old->origmod == m && old->orig && !strcmp(old->orig, name) && old->imported) return;
        err(line, "'%s' is imported from two modules", alias);
    }
    curline = line;
    UMSym *s = umod_add(curmod, alias, ms->kind, 1);
    s->mod = ms->mod;
    s->origmod = m;
    s->var = ms->var;
    s->fn = ms->fn;
    s->exc = ms->exc;
    s->bmod = ms->bmod;
    s->bname = ms->bname;
    s->orig = name;
    if (ms->kind == UM_VAR) {
        s->var = copyvar(curmod, alias, ms->var);
        s->mod = curmod;
    }
}

/* __all__ as a module-level list of string literals, or 0. Another
 * form cannot be evaluated faithfully at compile time. */
static Node *all_list(UMod *m, int line)
{
    Node *found = 0;
    for (Node *s = m->prog; s; s = s->next) {
        Node *v = 0;
        if (s->k == N_ASSIGN && s->a && !s->a->next && s->a->k == N_NAME && !strcmp(s->a->s, "__all__")) v = s->b;
        if (s->k == N_ANN && s->a->k == N_NAME && !strcmp(s->a->s, "__all__")) v = s->b;
        if (!v) continue;
        if (v->k != N_LIST) err(line, "__all__ must be a list of string literals in Tryton v1%s", "");
        for (Node *x = v->a; x; x = x->next)
            if (x->k != N_STR) err(line, "__all__ must be a list of string literals in Tryton v1%s", "");
        found = v;
    }
    return found;
}

/* the names 'from m import *' binds */
char **umod_exports(UMod *m, int line, int *count)
{
    Node *all = all_list(m, line);
    int n = 0;
    if (all) for (Node *x = all->a; x; x = x->next) n++;
    else for (UMSym *s = m->syms; s; s = s->next)
        if (s->name[0] != '_') n++;
    char **names = xalloc((n + 1) * sizeof(char *));
    n = 0;
    if (all) for (Node *x = all->a; x; x = x->next) names[n++] = x->s;
    else for (UMSym *s = m->syms; s; s = s->next)
        if (s->name[0] != '_') names[n++] = s->name;
    names[n] = 0;
    *count = n;
    return names;
}

/* the compile-time bindings of one import statement */
void umod_import(Node *n, UMod *m)
{
    int form = n->n % 10;
    if (!form) {
        char *alias = n->op ? n->op : n->s;
        UMSym *old = umod_sym(curmod, alias);
        if (old) {
            if (old->kind == UM_SMOD && old->mod == m && old->imported) return;
            err(n->line, "'%s' is imported from two modules", alias);
        }
        curline = n->line;
        UMSym *s = umod_add(curmod, alias, UM_SMOD, 1);
        s->mod = m;
        s->orig = n->s;
        return;
    }
    if (form == 1) {
        int cnt;
        char **names = umod_exports(m, n->line, &cnt);
        for (int i = 0; i < cnt; i++) bind_member(m, names[i], names[i], n->line);
        return;
    }
    for (Node *x = n->a; x; x = x->next)
        bind_member(m, x->s, x->op ? x->op : x->s, x->line);
}

static void copy_member(UMod *m, char *name, char *alias, Buf *o)
{
    UMSym *ms = umod_sym(m, name);
    UMSym *cs = umod_sym(curmod, alias);
    if (!ms || ms->kind != UM_VAR || !cs || cs->kind != UM_VAR) return;
    indent(o);
    bput(o, cs->var->cname);
    bput(o, " = ");
    bput(o, ms->var->cname);
    bput(o, ";\n");
}

/* the run-time part: enter the module once, then copy the variables a
 * from-import binds. Functions and classes are immutable compile-time
 * bindings in Tryton, so they need no copy. */
void umod_import_code(Node *n, Buf *o)
{
    UMod *m = umod_find(n->s);
    if (!m) return;
    emit(o, m->initfn, "();", 0);
    int form = n->n % 10;
    if (form == 1) {
        int cnt;
        char **names = umod_exports(m, n->line, &cnt);
        for (int i = 0; i < cnt; i++) copy_member(m, names[i], names[i], o);
        return;
    }
    if (form == 2)
        for (Node *x = n->a; x; x = x->next)
            copy_member(m, x->s, x->op ? x->op : x->s, o);
}

/* ---- compiling and linking the modules ---- */
static void compile_walk(UMod *m)
{
    if (m->compiled) return;
    Node *s = m->prog;
    if (s && s->k == N_EXPR && s->a->k == N_STR) s = s->next;
    for (; s && s->k == N_IMPORT; s = s->next) {
        UMod *d = umod_find(s->s);
        if (d) compile_walk(d);
    }
    srcname = m->path;
    curmod = m;
    gen_module(m);
    m->compiled = 1;
    if (norder == ordercap) {
        ordercap = ordercap ? ordercap * 2 : 16;
        UMod **no = xalloc(ordercap * sizeof(UMod *));
        for (int i = 0; i < norder; i++) no[i] = order[i];
        order = no;
    }
    order[norder++] = m;
}

/* one C file: data, prototypes and functions of every module, then one
 * initialization function a module. A guard makes the first import run
 * the top-level code and later imports no-ops, as sys.modules does. */
void umod_gen(Buf *out)
{
    compile_walk(mainmod);
    bput(out, "/* generated by ty from ");
    bput(out, mainmod->path);
    bput(out, " */\n#include <tryton.h>\n\n");
    for (int i = 0; i < norder; i++) bput(out, bstr(order[i]->data));
    for (int i = 0; i < norder; i++) {
        bput(out, "long ");
        bput(out, order[i]->guard);
        bput(out, " = 0;\n");
    }
    bput(out, "\n");
    for (int i = 0; i < norder; i++) bput(out, bstr(order[i]->protos));
    if (compprotos) {
        bput(out, bstr(compprotos));
        bput(out, "\n");
        bput(out, bstr(compdefs));
    }
    bput(out, "\n");
    for (int i = 0; i < norder; i++) bput(out, bstr(order[i]->funcs));
    for (int i = 0; i < norder; i++) {
        bput(out, "void ");
        bput(out, order[i]->initfn);
        bput(out, "(void);\n");
    }
    bput(out, "\n");
    for (int i = 0; i < norder; i++) {
        UMod *m = order[i];
        bput(out, "void ");
        bput(out, m->initfn);
        bput(out, "(void)\n{\n");
        bput(out, bstr(m->initdecls));
        bput(out, "    if (");
        bput(out, m->guard);
        bput(out, ") return;\n");
        bput(out, "    ");
        bput(out, m->guard);
        bput(out, " = 1;\n");
        bput(out, bstr(m->initbody));
        bput(out, "}\n\n");
    }
    bput(out, "int main(int argc, char **argv)\n{\n");
    bput(out, "    ty_init(argc, argv);\n");
    if (uses_tls) bput(out, "    ty_ssl_init();\n");
    bput(out, "    ");
    bput(out, mainmod->initfn);
    bput(out, "();\n");
    bput(out, "    return 0;\n}\n");
}
