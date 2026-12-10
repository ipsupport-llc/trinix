/* iter.c - enumerate(), zip() and reversed(): construction of their
 * one-shot iterators and the range/materialization operands they take. */
#include "ty.h"

/* an int operand made here (a flag or a default bound) */
static void constint(Op *op, long v)
{
    Node *n = mknode(N_INT, 0);
    n->n = v;
    op->n = n;
    op->t = T_INT;
    op->b = newbuf();
    bputn(op->b, v);
}

/* range(...) as a TyList operand, where one of enumerate, zip or
 * reversed takes it. A plain for loop over range still counts without
 * building one. */
static void range_operand(Node *n, Op *r)
{
    int nkw, na = countargs(n->b, &nkw);
    if (nkw || na < 1 || na > 3) err(n->line, "range() takes 1 to 3 arguments%s", "");
    Op args[3], c[3];
    int i = 0;
    for (Node *a = n->b; a; a = a->next, i++) {
        gop(&args[i], a, 0);
        needint(a, args[i].t, "range()");
    }
    if (na == 1) {
        constint(&c[0], 0);
        c[1] = args[0];
        constint(&c[2], 1);
    } else {
        c[0] = args[0];
        c[1] = args[1];
        if (na == 3) c[2] = args[2];
        else constint(&c[2], 1);
    }
    Buf *pre = newbuf();
    hoist(args, na, pre);
    r->n = n;
    r->t = mklist(T_INT);
    r->b = newbuf();
    bput(r->b, "(");
    bput(r->b, bstr(pre));
    callf(r->b, "ty_range(%0, %1, %2)", c, 3);
    bput(r->b, ")");
}

static int is_range_call(Node *n)
{
    return n->k == N_CALL && isbuiltin(n->a, "range");
}

/* an iterable input of enumerate() or zip(), as a TyList or (with
 * isiter) as a one-shot iterator itself */
static void iter_input(Node *n, Op *out, int *isiter, Type **elem)
{
    *isiter = 0;
    if (is_range_call(n)) range_operand(n, out);
    else {
        gop(out, n, 0);
        if (out->t->k == TY_STR) {
            Op one = *out;
            out->b = newbuf();
            callf(out->b, "ty_slist(%0)", &one, 1);
            out->t = mklist(T_STR);
        } else if (out->t->k == TY_BYTES) {
            Op one = *out;
            out->b = newbuf();
            callf(out->b, "ty_btolist(%0)", &one, 1);
            out->t = mklist(T_INT);
        }
    }
    if (out->t->k == TY_ITER) {
        *isiter = 1;
        *elem = out->t->e;
        return;
    }
    if (out->t->k != TY_LIST) err(n->line, "'%s' object is not iterable", tname(out->t));
    *elem = out->t->e;
}

static Type *pairtype(Type *a, Type *b)
{
    Type **el = xalloc(2 * sizeof(Type *));
    el[0] = a;
    el[1] = b;
    return mktuple(el, 2);
}

/* emit f(args) after comma expressions that evaluated the inputs left to right */
static void iter_call(Buf *o, Buf *pre, char *fmt, Op *ops, int n)
{
    if (!bstr(pre)[0]) { callf(o, fmt, ops, n); return; }
    bput(o, "(");
    bput(o, bstr(pre));
    callf(o, fmt, ops, n);
    bput(o, ")");
}

/* enumerate(), zip() and reversed(): one-shot iterators, consumed by
 * for and by the builtins below without ever becoming a list first. */
Type *iter_builtin(Node *n, char *f, Buf *o)
{
    int nkw, na = countargs(n->b, &nkw);
    if (!strcmp(f, "enumerate")) {
        if (nkw) {
            /* start is the one keyword CPython takes here */
            int seen = 0;
            Node *extra = 0;
            for (Node *a = n->b; a; a = a->next) {
                if (a->k != N_KW) continue;
                if (strcmp(a->s, "start")) err(a->line, "'%s' is an invalid keyword argument for enumerate()", a->s);
                else if (seen) err(a->line, "keyword argument repeated: start%s", "");
                else seen = 1;
            }
            if (na != 1 || seen != nkw) err(n->line, "enumerate() takes an iterable and optional start%s", "");
            Node *it = 0, *st = 0;
            for (Node *a = n->b; a; a = a->next) {
                if (a->k == N_KW) st = a->a;
                else it = a;
            }
            Op x, stv, flag;
            Type *elem;
            int isiter;
            iter_input(it, &x, &isiter, &elem);
            gop(&stv, st, 0);
            needint(st, stv.t, "enumerate() start");
            constint(&flag, isiter);
            Op ops[3], hs[2];
            ops[0] = x; ops[1] = flag; ops[2] = stv;
            hs[0] = x; hs[1] = stv;
            Buf *pre = newbuf();
            hoist(hs, 2, pre);
            ops[0] = hs[0]; ops[2] = hs[1];
            iter_call(o, pre, "ty_enumerate(%b0, %1, %2)", ops, 3);
            return mkiter(pairtype(T_INT, elem));
        }
        if (!na) err(n->line, "enumerate() missing required argument 'iterable'%s", "");
        if (na > 2) {
            Buf *m = newbuf();
            bput(m, "enumerate() takes at most 2 arguments (");
            bputn(m, na);
            bput(m, " given)");
            err(n->line, "%s", bstr(m));
        }
        Node *it = n->b, *st = na == 2 ? n->b->next : 0;
        Op x, stv, flag;
        Type *elem;
        int isiter;
        iter_input(it, &x, &isiter, &elem);
        if (st) {
            gop(&stv, st, 0);
            needint(st, stv.t, "enumerate() start");
        } else constint(&stv, 0);
        constint(&flag, isiter);
        Op ops[3], hs[2];
        ops[0] = x; ops[1] = flag; ops[2] = stv;
        hs[0] = x; hs[1] = stv;
        Buf *pre = newbuf();
        hoist(hs, 2, pre);
        ops[0] = hs[0]; ops[2] = hs[1];
        iter_call(o, pre, "ty_enumerate(%b0, %1, %2)", ops, 3);
        return mkiter(pairtype(T_INT, elem));
    }
    if (!strcmp(f, "zip")) {
        if (nkw || na < 2 || na > 3) err(n->line, "zip() takes 2 or 3 iterables in Tryton v1%s", "");
        Op x[3], flags[3], ops[6];
        Type *el[3];
        int i = 0;
        for (Node *a = n->b; a; a = a->next, i++) {
            int isiter;
            iter_input(a, &x[i], &isiter, &el[i]);
            constint(&flags[i], isiter);
        }
        Buf *pre = newbuf();
        hoist(x, na, pre);
        if (na == 2) {
            ops[0] = x[0]; ops[1] = flags[0]; ops[2] = x[1]; ops[3] = flags[1];
            iter_call(o, pre, "ty_zip2(%b0, %1, %b2, %3)", ops, 4);
            return mkiter(pairtype(el[0], el[1]));
        }
        ops[0] = x[0]; ops[1] = flags[0]; ops[2] = x[1]; ops[3] = flags[1]; ops[4] = x[2]; ops[5] = flags[2];
        iter_call(o, pre, "ty_zip3(%b0, %1, %b2, %3, %b4, %5)", ops, 6);
        Type **te = xalloc(3 * sizeof(Type *));
        te[0] = el[0]; te[1] = el[1]; te[2] = el[2];
        return mkiter(mktuple(te, 3));
    }
    /* reversed() */
    if (nkw) err(n->line, "reversed() takes no keyword arguments%s", "");
    if (na != 1) {
        Buf *m = newbuf();
        bput(m, "reversed expected 1 argument, got ");
        bputn(m, na);
        err(n->line, "%s", bstr(m));
    }
    if (is_range_call(n->b)) {
        Op r;
        range_operand(n->b, &r);
        callf(o, "ty_revlist(%0)", &r, 1);
        return mkiter(T_INT);
    }
    Op x;
    gop(&x, n->b, 0);
    Type *t = x.t;
    if (t->k == TY_STR) {
        Op one = x;
        x.b = newbuf();
        callf(x.b, "ty_slist(%0)", &one, 1);
        x.t = mklist(T_STR);
    } else if (t->k == TY_BYTES) {
        Op one = x;
        x.b = newbuf();
        callf(x.b, "ty_btolist(%0)", &one, 1);
        x.t = mklist(T_INT);
    }
    if (x.t->k != TY_LIST) err(n->line, "'%s' object is not reversible", tname(x.t));
    Type *elem = x.t->e;
    callf(o, "ty_revlist(%0)", &x, 1);
    return mkiter(elem);
}

