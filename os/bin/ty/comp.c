/* comp.c - comprehensions and the generator expressions Tryton v1
 * takes. One comprehension becomes one generated C function: its loop
 * variables are locals there, so they do not touch the enclosing scope;
 * the names it reads are parameters when they are locals of the
 * enclosing function (globals and functions need no parameter). */
#include "ty.h"

Buf *compprotos, *compdefs;
static int ncomp;

int genexp(Node *n) { return n && n->k == N_COMP && n->n == C_GEN; }

/* does name occur anywhere in this tree? Overapproximating is fine for
 * a capture: passing one more variable cannot change the program. */
static int namein(Node *n, char *s)
{
    for (; n; n = n->next) {
        if (n->k == N_NAME && !strcmp(n->s, s)) return 1;
        if (namein(n->a, s) || namein(n->b, s) || namein(n->c, s) || namein(n->d, s) || namein(n->ann, s)) return 1;
    }
    return 0;
}

static int compuses(Node *n, char *s)
{
    if (namein(n->a, s)) return 1;
    for (Node *c = n->b; c; c = c->next)
        if (namein(c->a, s) || namein(c->b, s)) return 1;
    return 0;
}

/* the visible locals the comprehension mentions, nearest first */
static Var **captures(Node *n, int *pn)
{
    int cnt = 0;
    for (Var *v = locals; v; v = v->next) cnt++;
    Var **cap = xalloc((cnt + 1) * sizeof(Var *));
    int nc = 0;
    for (Var *v = locals; v; v = v->next)
        if (compuses(n, v->name)) cap[nc++] = v;
    *pn = nc;
    return cap;
}

/* a type code for a table: objects compare by identity in it */
static char *comp_tc(Type *t)
{
    tc_eqonly = 1;
    char *c = tcode(t);
    tc_eqonly = 0;
    return c;
}

/* the element (or the decisive test of any/all), inside every clause */
static void comp_leaf(Node *co, int agg, Type *want, Buf *o)
{
    if (agg) {
        Op v;
        gop(&v, co->a, 0);
        Buf *c = newbuf();
        truth(c, bstr(v.b), v.t);
        indent(o);
        bput(o, "if (");
        if (agg == AG_ALL) bput(o, "!");
        bput(o, "(");
        bput(o, bstr(c));
        bput(o, ")) return ");
        bput(o, agg == AG_ALL ? "0" : "1");
        bput(o, ";\n");
        return;
    }
    if (co->n == C_LIST) {
        Op v;
        gop(&v, co->a, want && want->k == TY_LIST ? want->e : 0);
        co->ty = mklist(v.t);
        indent(o);
        bput(o, "ty_lappend(_out, ");
        boxed(o, &v);
        bput(o, ");\n");
        return;
    }
    if (co->n == C_SET) {
        Op v;
        gop(&v, co->a, want && want->k == TY_SET ? want->e : 0);
        co->ty = mkset(v.t);
        indent(o);
        bput(o, "ty_dset(_out, ");
        boxed(o, &v);
        bput(o, ", 0);\n");
        return;
    }
    /* a dict comprehension: the element is an N_PAIR, key then value */
    Node *pr = co->a;
    Op k, v, ops[3];
    gop(&k, pr->a, want && want->k == TY_DICT ? want->key : 0);
    gop(&v, pr->b, want && want->k == TY_DICT ? want->e : 0);
    co->ty = mkdict(k.t, v.t);
    Node *raw = mknode(N_RAW, co->line);
    raw->s = "_out";
    raw->ty = T_STR;
    ops[0].b = newbuf();
    bput(ops[0].b, "_out");
    ops[0].t = T_STR;
    ops[0].n = raw;
    ops[1] = k;
    ops[2] = v;
    Buf *call = newbuf();
    callf(call, "ty_dset(%0, %b1, %b2)", ops, 3);
    emit(o, bstr(call), ";", 0);
}

static Node *restof(Node *co, Node *cl, int agg, Type *want)
{
    Node *r = mknode(N_COMPREST, co->line);
    r->a = co;
    r->b = cl;
    r->n = agg;
    r->ty = want;
    return r;
}

/* one clause, with the rest nested in it. The for loops are the same
 * code as a for statement's; an if is a C if. */
void comp_rest(Node *n, Buf *o)
{
    Node *co = n->a, *cl = n->b;
    if (!cl) {
        comp_leaf(co, (int)n->n, n->ty, o);
        return;
    }
    if (cl->k == N_CIF) {
        Buf *c = newbuf();
        cond(cl->a, c);
        emit(o, "if (", bstr(c), ") {");
        depth++;
        comp_rest(restof(co, cl->next, (int)n->n, n->ty), o);
        depth--;
        emit(o, "}", 0, 0);
        return;
    }
    if (cl->k != N_CFOR) err(cl->line, "bad comprehension clause%s", "");
    Node *f = mknode(N_FOR, cl->line);
    f->a = cl->a;
    f->b = cl->b;
    f->c = restof(co, cl->next, (int)n->n, n->ty);
    for_stmt(f, o);
}

static void putparams(Buf *b, Var **cap, int nc)
{
    int count = 0;
    if (curfn && curfn->child) { bput(b, "TyEnv *_e"); count++; }
    if (curfn && curfn->parent) { if (count++) bput(b, ", "); bput(b, "TyEnv *_pe"); }
    for (int i = 0; i < nc; i++) {
        if (cap[i]->cell >= 0) continue;       /* reached through the environment */
        if (count++) bput(b, ", ");
        bput(b, ctype(cap[i]->t));
        bput(b, cap[i]->cname);
    }
    if (!count) bput(b, "void");
}

static void putargs(Buf *b, Var **cap, int nc)
{
    int count = 0;
    if (curfn && curfn->child) { bput(b, "_e"); count++; }
    if (curfn && curfn->parent) { if (count++) bput(b, ", "); bput(b, "_pe"); }
    for (int i = 0; i < nc; i++) {
        if (cap[i]->cell >= 0) continue;
        if (count++) bput(b, ", ");
        bput(b, cap[i]->cname);
    }
}

/* compile n as a helper function and write the call of it in o. agg is
 * AG_NONE for a value, AG_ANY/AG_ALL for the short-circuiting builtins. */
Type *comp_call(Node *n, Buf *o, Type *want, int agg)
{
    if (genexp(n) && agg == AG_NONE)
        err(n->line, "a generator expression is only supported as the sole argument of sum, any, all, min, max, sorted, list, set and str.join in Tryton v1%s", "");
    if (!genexp(n) && agg != AG_NONE)
        err(n->line, "any() and all() need a generator expression here in Tryton v1%s", "");
    int id = ++ncomp;
    int nc = 0;
    Var **cap = captures(n, &nc);

    /* the helper has a scope of its own. Its parameters are copies of
     * the visible locals it reads; its loop targets get a per-helper C
     * prefix, so they can shadow those parameters. */
    Var *slocals = locals;
    Fn *scurfn = curfn;
    Fn dummy;
    if (!scurfn) {
        /* at module level the helper is still a function scope: a
         * comprehension target is never a module global */
        memset(&dummy, 0, sizeof dummy);
        dummy.name = "comprehension";
        dummy.ret = T_BOOL;
        curfn = &dummy;
    }
    char **slnames = lnames, **sgnames = gnames;
    int snln = nlnames, sngn = ngnames;
    Buf *sdecls = decls;
    int sdepth = depth, sloop = loopdepth;
    char *svarpre = varpre;
    locals = 0;
    for (int i = nc - 1; i >= 0; i--) {
        Var *v = xalloc(sizeof(Var));
        *v = *cap[i];
        v->compcap = 1;
        v->next = locals;
        locals = v;
    }
    lnames = slnames;
    nlnames = snln;
    gnames = 0;                         /* no global declarations inside a comprehension */
    ngnames = 0;
    decls = newbuf();
    depth = 1;
    loopdepth = 0;
    Buf *vp = newbuf();
    bput(vp, "c");
    bputn(vp, id);
    bput(vp, "_");
    varpre = bstr(vp);

    Buf *body = newbuf();
    gen_stmt(restof(n, n->b, agg, want), body);
    Type *rt = agg ? T_BOOL : n->ty;
    if (!rt) err(n->line, "could not type the comprehension%s", "");

    if (!compprotos) { compprotos = newbuf(); compdefs = newbuf(); }
    Buf *head = newbuf();
    bput(head, ctype(rt));
    bput(head, "tycomp");
    bputn(head, id);
    bput(head, "(");
    putparams(head, cap, nc);
    bput(head, ")");
    bput(compprotos, bstr(head));
    bput(compprotos, ";\n");
    bput(compdefs, bstr(head));
    bput(compdefs, "\n{\n");
    bput(compdefs, bstr(decls));
    if (!agg) {
        bput(compdefs, "    ");
        bput(compdefs, ctype(rt));
        bput(compdefs, "_out = ");
        if (n->n == C_LIST) bput(compdefs, "ty_lnew(0)");
        else {
            bput(compdefs, "ty_dnew(");
            bput(compdefs, comp_tc(rt));
            bput(compdefs, ")");
        }
        bput(compdefs, ";\n");
    }
    bput(compdefs, bstr(body));
    bput(compdefs, "    return ");
    bput(compdefs, agg ? (agg == AG_ALL ? "1" : "0") : "_out");
    bput(compdefs, ";\n}\n\n");

    locals = slocals;
    curfn = scurfn;
    lnames = slnames;
    gnames = sgnames;
    nlnames = snln;
    ngnames = sngn;
    decls = sdecls;
    depth = sdepth;
    loopdepth = sloop;
    varpre = svarpre;

    bput(o, "tycomp");
    bputn(o, id);
    bput(o, "(");
    putargs(o, cap, nc);
    bput(o, ")");
    return rt;
}
