/* stmt.c - Tryton statements, functions and the whole program. */
#include "ty.h"

/* ---- statements ---- */


void indent(Buf *o) { for (int i = 0; i < depth; i++) bput(o, "    "); }

void emit(Buf *o, char *a, char *b, char *c)
{
    indent(o);
    bput(o, a);
    if (b) bput(o, b);
    if (c) bput(o, c);
    bput(o, "\n");
}

/* code (of type t) into a new temporary, as a statement; returns the temp */
char *settemp(Buf *o, char *code, Type *t)
{
    char *tm = newtemp(t);
    indent(o);
    bput(o, tm);
    bput(o, " = ");
    bput(o, code);
    bput(o, ";\n");
    return tm;
}

/* one piece of print's output: to stdout, or with file= to a file */
static void pout(Buf *o, char *file, char *code)
{
    if (!file) { emit(o, "ty_puts(", code, ");"); return; }
    indent(o);
    bput(o, "ty_iotwrite(");
    bput(o, file);
    bput(o, ", ");
    bput(o, code);
    bput(o, ");\n");
}

static void print_stmt(Node *n, Buf *o)
{
    Node *sep = 0, *end = 0, *file = 0;
    int cnt = 0, any = 0;
    for (Node *a = n->b; a; a = a->next) {
        if (a->k == N_KW) {
            Node *v = a->a->k == N_NONE ? 0 : a->a;
            if (!strcmp(a->s, "sep")) sep = v;
            else if (!strcmp(a->s, "end")) end = v;
            else if (!strcmp(a->s, "file")) file = v;
            else err(a->line, "print() keyword '%s' is not in Tryton v1", a->s);
        } else cnt++;
        if (impure(a)) any = 1;
    }
    Op *ops = xalloc((cnt + 2) * sizeof(Op));
    int i = 0;
    for (Node *a = n->b; a; a = a->next) if (a->k != N_KW) gop(&ops[i++], a, 0);
    char *sepc = "\" \"", *endc = "\"\\n\"", *filec = 0;
    Op so, eo, fo;
    if (sep) { gop(&so, sep, 0); need(sep, so.t, T_STR, "print() sep"); sepc = bstr(so.b); }
    if (end) { gop(&eo, end, 0); need(end, eo.t, T_STR, "print() end"); endc = bstr(eo.b); }
    if (file) {
        gop(&fo, file, 0);
        if (fo.t->k != TY_TFILE) err(file->line, "print() file must be a text file (open(path, \"w\"), sys.stderr), not %s", tname(fo.t));
        any = 1;
    }
    if (any || cnt > 1) {
        /* Python evaluates every argument before printing anything (an
         * argument may raise, or print) */
        for (i = 0; i < cnt; i++) {
            if (literal(ops[i].n) || (!any && ops[i].n->k == N_NAME)) continue;
            char *t = settemp(o, bstr(ops[i].b), ops[i].t);
            ops[i].b = newbuf();
            bput(ops[i].b, t);
        }
        if (sep && !literal(sep)) sepc = settemp(o, sepc, T_STR);
        if (end && !literal(end)) endc = settemp(o, endc, T_STR);
        if (file) filec = settemp(o, bstr(fo.b), T_TFILE);
    } else if (cnt > 1 && sep && !literal(sep)) sepc = settemp(o, sepc, T_STR);
    for (i = 0; i < cnt; i++) {
        if (i) pout(o, filec, sepc);
        if (ops[i].t->k == TY_STR) pout(o, filec, bstr(ops[i].b));
        else {
            Buf *b = newbuf();
            if (filec) bput(b, "ty_str(");
            boxed(b, &ops[i]);
            bput(b, ", ");
            bput(b, tcode(ops[i].t));
            if (filec) { bput(b, ")"); pout(o, filec, bstr(b)); }
            else emit(o, "ty_print(", bstr(b), ");");
        }
    }
    pout(o, filec, endc);
}

/* a label after a loop's else block: break jumps there, while normal
 * completion falls into the block. The label names are unique in the
 * whole generated file (ntemp is never reset). */
static Fn *deffn(Node *n)
{
    for (Fn *f = fns; f; f = f->next) if (f->def == n) return f;
    return 0;
}

char *newloopend(void)
{
    Buf *b = newbuf();
    bput(b, "_brk");
    bputn(b, ++ntemp);
    return bstr(b);
}

void gen_stmt(Node *n, Buf *o)
{
    curline = n->line;
    switch (n->k) {
    case N_EXPR: {
        Node *e = n->a;
        if (e->k == N_STR) return;          /* a docstring */
        if (e->k == N_CALL && isbuiltin(e->a, "print")) { print_stmt(e, o); return; }
        Buf *b = newbuf();
        Type *t = ex(e, b, 0);
        if (t->k == TY_NONE || e->k == N_CALL) emit(o, bstr(b), ";", 0);
        else emit(o, "(void)", bstr(b), ";");
        return;
    }
    case N_ASSIGN:
        assign_stmt(n, o);
        return;
    case N_ANN: {
        Type *t = annot(n->ann);
        if (t->k == TY_NONE) err(n->line, "a variable cannot have type None%s", "");
        Var *v = target(n->a->s, t, n->line);
        if (n->b) {
            Op val;
            gop(&val, n->b, t);
            need(n->b, val.t, t, "assignment");
            indent(o);
            bput(o, v->cname);
            bput(o, " = ");
            bput(o, bstr(val.b));
            bput(o, ";\n");
        }
        return;
    }
    case N_AUG:
        aug_stmt(n, o);
        return;
    case N_IF: {
        Buf *c = newbuf();
        cond(n->a, c);
        emit(o, "if (", bstr(c), ") {");
        depth++;
        gen_block(n->b, o);
        depth--;
        if (n->d) {
            emit(o, "} else {", 0, 0);
            depth++;
            gen_stmt(n->d, o);
            depth--;
        } else if (n->c) {
            emit(o, "} else {", 0, 0);
            depth++;
            gen_block(n->c, o);
            depth--;
        }
        emit(o, "}", 0, 0);
        return;
    }
    case N_WHILE: {
        Buf *c = newbuf();
        cond(n->a, c);
        char *end = 0;
        if (n->d) {
            end = newloopend();
            if (loopdepth + 1 >= 100) err(n->line, "loops nested too deeply%s", "");
            loopends[loopdepth + 1] = end;
        }
        emit(o, "while (", bstr(c), ") {");
        depth++;
        loopdepth++;
        gen_block(n->b, o);
        loopdepth--;
        depth--;
        emit(o, "}", 0, 0);
        if (end) {
            loopends[loopdepth + 1] = 0;
            gen_block(n->d, o);
            emit(o, end, ": ;", 0);
        }
        return;
    }
    case N_FOR:
        for_stmt(n, o);
        return;
    case N_BREAK:
    case N_CONT:
        if (!loopdepth) err(n->line, "'%s' outside loop", n->k == N_BREAK ? "break" : "continue");
        exc_unwind_loop(o);
        if (n->k == N_BREAK && loopends[loopdepth]) {
            emit(o, "goto ", loopends[loopdepth], ";");
            return;
        }
        emit(o, n->k == N_BREAK ? "break;" : "continue;", 0, 0);
        return;
    case N_PASS:
        return;
    case N_IMPORT:
        mod_import_stmt(n, o);
        return;
    case N_DEL:
        del_stmt(n, o);
        return;
    case N_GLOBAL:
        return;                         /* collected by scan() */
    case N_NONLOCAL:
        if (!curfn) err(n->line, "nonlocal declaration not allowed at module level%s", "");
        return;                         /* collected by scan() */
    case N_RETURN: {
        if (!curfn) err(n->line, "'return' outside function%s", "");
        if (curfn->ret->k == TY_NONE) {
            if (n->a && n->a->k != N_NONE) err(n->line, "%s() is declared to return None", curfn->name);
            exc_unwind_return(o);
            emit(o, "return;", 0, 0);
            return;
        }
        if (!n->a || n->a->k == N_NONE) err(n->line, "%s() must return a value", curfn->name);
        Op v;
        gop(&v, n->a, curfn->ret);
        need(n->a, v.t, curfn->ret, "return value");
        if (exc_active()) {
            /* the value first, then the handlers and finally bodies */
            char *t = settemp(o, bstr(v.b), v.t);
            exc_unwind_return(o);
            emit(o, "return ", t, ";");
        } else emit(o, "return ", bstr(v.b), ";");
        return;
    }
    case N_RAISE:
        raise_stmt(n, o);
        return;
    case N_TRY:
        try_stmt(n, o);
        return;
    case N_WITH:
        with_stmt(n, o);
        return;
    case N_CLASS:
        if (curfn || depth > 1) err(n->line, "a class statement must be at the top level of the module in Tryton v1%s", "");
        exc_defined(n);
        return;
    case N_ASSERT: {
        Buf *c = newbuf();
        cond(n->a, c);
        Buf *m = newbuf();
        if (n->b) {
            Op mv;
            gop(&mv, n->b, 0);
            if (opaque(mv.t)) err(n->line, "an assert message must be printable in Tryton v1%s", "");
            bput(m, "ty_exarg(\"AssertionError\", ");
            boxed(m, &mv);
            bput(m, ", ");
            bput(m, tcode(mv.t));
            bput(m, ")");
        } else bput(m, "ty_exnew(\"AssertionError\", \"\", \"\")");
        emit(o, "if (!", bstr(c), ")");
        depth++;
        emit(o, "ty_raise(", bstr(m), ");");
        depth--;
        return;
    }
    case N_DEF: {
        /* The function itself is compile-time bound; executing its def
         * statement evaluates the defaults, once per execution as in
         * CPython. They live in globals so every call sees them (and
         * the collector scans them). */
        Fn *f = deffn(n);
        int i = 0;
        for (Node *p = n->a; p; p = p->next, i++) {
            if (!p->b) continue;
            curline = p->line;
            Op v;
            gop(&v, p->b, f->pt[i]);
            need(p->b, v.t, f->pt[i], "default value");
            indent(o);
            if (curfn) {
                Cap *c = findcap(curfn, defcapname(f, i));
                Var *cell = capture_var(curfn, c, 0);
                bput(o, cell->cname);
            } else bput(o, defcname(f, i));
            bput(o, " = ");
            bput(o, bstr(v.b));
            bput(o, ";\n");
        }
        return;
    }
    case N_COMPREST:
        comp_rest(n, o);
        return;
    }
    err(n->line, "unsupported statement%s", "");
}

void gen_block(Node *s, Buf *o)
{
    for (; s; s = s->next) gen_stmt(s, o);
}

/* names a function assigns (its locals) and declares global */
static void addname(char ***l, int *n, char *s)
{
    if (inlist(*l, *n, s)) return;
    char **nl = xalloc((*n + 1) * sizeof(char *));
    for (int i = 0; i < *n; i++) nl[i] = (*l)[i];
    nl[*n] = s;
    *l = nl;
    (*n)++;
}

static void scan_target(Node *t)
{
    if (t->k == N_NAME) addname(&lnames, &nlnames, t->s);
    if (t->k == N_TUPLE) for (Node *e = t->a; e; e = e->next) scan_target(e);
}

static void scan(Node *s)
{
    for (; s; s = s->next) {
        if (s->k == N_FOR) scan_target(s->a);
        if (s->k == N_TRY) {
            scan(s->a);
            for (Node *h = s->b; h; h = h->next) {
                if (h->s) addname(&lnames, &nlnames, h->s);
                scan(h->b);
            }
            scan(s->c);
            scan(s->d);
        }
        if (s->k == N_WITH) {
            if (s->b) addname(&lnames, &nlnames, s->b->s);
            scan(s->c);
        }
        if (s->k == N_ASSIGN) {
            for (Node *t = s->a; t; t = t->next) scan_target(t);
        }
        if ((s->k == N_ANN || s->k == N_AUG || s->k == N_FOR) && s->a->k == N_NAME) addname(&lnames, &nlnames, s->a->s);
        if (s->k == N_GLOBAL)
            for (Node *e = s->a; e; e = e->next) addname(&gnames, &ngnames, e->s);
        if (s->k == N_NONLOCAL)
            for (Node *e = s->a; e; e = e->next) {
                if (inlist(lnames, nlnames, e->s))
                    err(s->line, "name '%s' is assigned to before nonlocal declaration", e->s);
                addname(&nonlocs, &nnonlocs, e->s);
            }
        if (s->k == N_IF) { scan(s->b); scan(s->c); scan(s->d); }   /* d: an elif, a lone N_IF */
        if (s->k == N_WHILE) { scan(s->b); scan(s->d); }
        if (s->k == N_FOR) { scan(s->c); scan(s->d); }
    }
}

/* does every path through the statements end in a return? */
static int returns(Node *s)
{
    if (!s) return 0;
    while (s->next) s = s->next;
    if (s->k == N_RETURN || s->k == N_RAISE) return 1;
    if (s->k == N_WITH) return returns(s->c);
    if (s->k == N_TRY) {
        if (returns(s->d)) return 1;
        if (!returns(s->a) && !returns(s->c)) return 0;
        for (Node *h = s->b; h; h = h->next) if (!returns(h->b)) return 0;
        return 1;
    }
    if (s->k == N_IF) return returns(s->b) && (s->d ? returns(s->d) : returns(s->c));
    return 0;
}

static void putsig(Buf *out, Fn *f)
{
    bput(out, ctype(f->ret));
    bput(out, f->cname);
    bput(out, "(");
    int count = 0;
    if (f->parent) { bput(out, "TyEnv *_pe"); count = 1; }
    int i = 0;
    for (Node *p = f->def->a; p; p = p->next, i++) {
        if (count++) bput(out, ", ");
        bput(out, ctype(f->pt[i]));
        bput(out, "v_");
        bput(out, p->s);
    }
    if (!count) bput(out, "void");
    bput(out, ")");
}

/* check the nonlocal declarations after scan(): a parent already
 * generated has its bindings and cells. */
static void check_nonlocal(Fn *f)
{
    for (int i = 0; i < nnonlocs; i++) {
        char *s = nonlocs[i];
        if (inlist(gnames, ngnames, s)) err(f->def->line, "name '%s' is nonlocal and global", s);
        for (Node *p = f->def->a; p; p = p->next)
            if (!strcmp(p->s, s)) err(f->def->line, "name '%s' is parameter and nonlocal", s);
        int depth = 0;
        Cap *c = 0;
        if (!capture_owner(s, &depth, &c)) err(f->def->line, "no binding for nonlocal '%s' found", s);
    }
}

static void gen_fn(Fn *f, Buf *out)
{
    Node *d = f->def;
    Buf *body = newbuf();
    curfn = f;
    locals = 0;
    lnames = gnames = nonlocs = 0;
    nlnames = ngnames = nnonlocs = 0;
    decls = newbuf();
    loopdepth = 0;
    depth = 1;
    exc_reset();
    scan(d->b);
    f->lnames = lnames;
    f->gnames = gnames;
    f->nonlocs = nonlocs;
    f->nlnames = nlnames;
    f->ngnames = ngnames;
    f->nnonlocs = nnonlocs;
    check_nonlocal(f);
    fn_caps(f);
    int i = 0;
    for (Node *p = d->a; p; p = p->next, i++) {
        Var *v;
        Cap *c = findcap(f, p->s);
        if (c) v = capture_var(f, c, 0);
        else {
            v = xalloc(sizeof(Var));
            v->name = p->s;
            v->cname = mangle("v_", p->s);
            v->t = f->pt[i];
            v->cell = -1;
        }
        v->next = locals;
        locals = v;
    }
    gen_block(d->b, body);
    putsig(out, f);
    bput(out, "\n{\n");
    if (f->child) bput(decls, "    TyEnv *_e;\n");
    bput(out, bstr(decls));
    if (f->child) {
        bput(out, "    _e = ty_envnew(");
        bputn(out, f->envslots);
        bput(out, f->parent ? ", _pe);\n" : ", 0);\n");
        i = 0;
        for (Node *p = d->a; p; p = p->next, i++) {
            Cap *c = findcap(f, p->s);
            if (!c) continue;
            Var *v = capture_var(f, c, 0);
            bput(out, "    ");
            bput(out, v->cname);
            bput(out, " = v_");
            bput(out, p->s);
            bput(out, ";\n");
        }
    }
    bput(out, bstr(body));
    if (f->ret->k != TY_NONE && !returns(d->b)) {
        bput(out, "    ty_fatal(\"TypeError\", \"");
        bput(out, f->name);
        bput(out, "() ended without a return (it would return None)\");\n    return ");
        bput(out, czero(f->ret));
        bput(out, ";\n");
    }
    bput(out, "}\n\n");
}

static int fnid;

/* Python's shared-default trap is not emulated: a mutable object is
 * not a valid default in Tryton. Tuples are immutable themselves, but
 * one that holds a mutable object shares it too. */
static int mutable_type(Type *t)
{
    if (t->k == TY_LIST || t->k == TY_DICT || t->k == TY_SET) return 1;
    if (t->k == TY_TUPLE) for (int i = 0; i < t->n; i++) if (mutable_type(t->el[i])) return 1;
    return 0;
}

static Fn *one_def(Node *s, Fn *parent)
{
    curline = s->line;
    for (Fn *x = fns; x; x = x->next)
        if (x->parent == parent && !strcmp(x->name, s->s)) err(s->line, "function '%s' is defined twice", s->s);
    if (mod_isname(s->s)) err(s->line, "function '%s' has the name of an imported one", s->s);
    Fn *f = xalloc(sizeof(Fn));
    f->name = s->s;
    f->def = s;
    f->parent = parent;
    f->ret = annot(s->ann);
    for (Node *p = s->a; p; p = p->next) f->np++;
    f->pt = xalloc((f->np + 1) * sizeof(Type *));
    int i = 0;
    for (Node *p = s->a; p; p = p->next) {
        curline = p->line;
        f->pt[i] = annot(p->ann);
        if (f->pt[i]->k == TY_NONE) err(p->line, "parameter '%s' cannot have type None", p->s);
        if (p->b && mutable_type(f->pt[i])) {
            Buf *m = newbuf();
            bput(m, "mutable default for parameter '");
            bput(m, p->s);
            bput(m, "' is not in Tryton v1: CPython would share one object between calls");
            err(p->line, "%s", bstr(m));
        }
        if (mod_isname(p->s)) err(p->line, "parameter '%s' has the name of an imported function or module", p->s);
        for (Node *q = s->a; q != p; q = q->next) if (!strcmp(q->s, p->s)) err(p->line, "duplicate parameter '%s'", p->s);
        i++;
    }
    char num[24];
    sprintf(num, "f%d_", ++fnid);
    f->cname = mangle(num, s->s);
    if (!parent) {
        UMSym *sym = umod_add(curmod, s->s, UM_FN, 0);
        sym->fn = f;
    }
    return f;
}

static void collect_defs(Node *s, Fn *parent, Fn **last);

static void collect_one(Node *s, Fn *parent, Fn **last)
{
    if (!s) return;
    if (s->k == N_DEF) {
        Fn *f = one_def(s, parent);
        if (*last) (*last)->next = f; else fns = f;
        *last = f;
        if (parent) {
            f->sibling = parent->child;
            parent->child = f;
        }
        collect_defs(s->b, f, last);
        return;
    }
    if (s->k == N_IF) { collect_defs(s->b, parent, last); collect_defs(s->c, parent, last); collect_one(s->d, parent, last); }
    if (s->k == N_WHILE) { collect_defs(s->b, parent, last); collect_defs(s->d, parent, last); }
    if (s->k == N_FOR) { collect_defs(s->c, parent, last); collect_defs(s->d, parent, last); }
    if (s->k == N_WITH) collect_defs(s->c, parent, last);
    if (s->k == N_TRY) {
        collect_defs(s->a, parent, last);
        for (Node *h = s->b; h; h = h->next) collect_defs(h->b, parent, last);
        collect_defs(s->c, parent, last);
        collect_defs(s->d, parent, last);
    }
}

/* collect every def, parents before the functions nested in them */
static void collect_defs(Node *s, Fn *parent, Fn **last)
{
    for (; s; s = s->next) collect_one(s, parent, last);
}

/* compile one module into its pieces; umod.c links the pieces of every
 * module into one generated C file */
void gen_module(UMod *m)
{
    Node *prog = m->prog;
    Fn *last = 0;
    Buf *init = newbuf();
    curmod = m;
    srcname = m->path;
    globals = 0;
    fns = 0;
    locals = 0;
    curfn = 0;
    mod_begin_unit();
    mod_imports(prog);
    exc_classes(prog, init);
    collect_defs(prog, 0, &last);
    /* module code: the globals get their types here */
    Buf *mainb = newbuf();
    curfn = 0;
    decls = newbuf();
    loopdepth = 0;
    depth = 1;
    exc_reset();
    exc_strict = 1;
    for (Node *s = prog; s; s = s->next) gen_stmt(s, mainb);
    exc_strict = 0;
    m->initdecls = decls;
    /* functions, parents before children so the captured cells are typed */
    Buf *fnb = newbuf();
    for (Fn *f = fns; f; f = f->next) gen_fn(f, fnb);
    m->globals = globals;
    m->fns = fns;
    m->funcs = fnb;
    Buf *body = newbuf();
    bput(body, bstr(init));
    bput(body, bstr(mainb));
    m->initbody = body;
    /* data and prototypes of this module */
    m->data = newbuf();
    for (Var *v = globals; v; v = v->next) {
        bput(m->data, ctype(v->t));
        bput(m->data, v->cname);
        bput(m->data, " = ");
        bput(m->data, czero(v->t));
        bput(m->data, ";\n");
    }
    for (Fn *f = fns; f; f = f->next) {
        int i = 0;
        for (Node *p = f->def->a; p; p = p->next, i++) {
            if (!p->b || f->parent) continue;
            bput(m->data, ctype(f->pt[i]));
            bput(m->data, defcname(f, i));
            bput(m->data, " = ");
            bput(m->data, czero(f->pt[i]));
            bput(m->data, ";\n");
        }
    }
    m->protos = newbuf();
    for (Fn *f = fns; f; f = f->next) {
        putsig(m->protos, f);
        bput(m->protos, ";\n");
    }
}
