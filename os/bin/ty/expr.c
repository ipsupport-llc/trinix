/* expr.c - Tryton expressions: calls, subscripts, f-strings, list
 * literals, and ex(), which dispatches on the node. */
#include "ty.h"


/* CPython's wording for a call with too many positional arguments */
static void positional_error(Node *n, Fn *f, int got)
{
    int nd = 0;
    for (Node *p = f->def->a; p; p = p->next) if (p->b) nd++;
    int need = f->np - nd;
    Buf *m = newbuf();
    bput(m, f->name);
    bput(m, "() takes ");
    if (nd) {
        bput(m, "from ");
        bputn(m, need);
        bput(m, " to ");
        bputn(m, f->np);
    } else bputn(m, f->np);
    bput(m, " positional argument");
    if (f->np != 1 || nd) bput(m, "s");
    bput(m, " but ");
    bputn(m, got);
    bput(m, got == 1 ? " was given" : " were given");
    err(n->line, "%s", bstr(m));
}

static void missing_error(Node *n, Fn *f, int *slot)
{
    int nd = 0;
    for (Node *p = f->def->a; p; p = p->next) if (p->b) nd++;
    int need = f->np - nd, miss = 0;
    for (int i = 0; i < need; i++) if (slot[i] < 0) miss++;
    if (!miss) return;
    Buf *m = newbuf();
    bput(m, f->name);
    bput(m, "() missing ");
    bputn(m, miss);
    bput(m, " required positional argument");
    if (miss != 1) bput(m, "s");
    bput(m, ": ");
    int shown = 0, i = 0, k = 0;
    for (Node *p = f->def->a; p && i < need; p = p->next, i++) {
        if (slot[i] >= 0) continue;
        if (shown) {
            if (shown + 1 == miss) bput(m, miss == 2 ? " and " : ", and ");
            else bput(m, ", ");
        }
        bput(m, "'");
        bput(m, p->s);
        bput(m, "'");
        shown++;
        k++;
    }
    err(n->line, "%s", bstr(m));
}

/* a call of a function the program defines. Keywords are bound to
 * parameters here; every argument expression is evaluated once, in
 * source order, before the call. */
Type *usercall(Node *n, Fn *f, Buf *o)
{
    int nkw, na = countargs(n->b, &nkw);
    if (na > f->np) positional_error(n, f, na);
    if (f->np > 10) err(n->line, "more than 10 arguments are not supported in Tryton v1%s", "");
    int total = na + nkw;
    int *slot = xalloc((f->np + 1) * sizeof(int));
    int *argat = xalloc((f->np + 1) * sizeof(int));
    Node **an = xalloc((total + 1) * sizeof(Node *));
    int *aslot = xalloc((total + 1) * sizeof(int));
    for (int i = 0; i < f->np; i++) slot[i] = argat[i] = -1;
    int pos = 0, ac = 0, seenkw = 0;
    for (Node *a = n->b; a; a = a->next) {
        if (a->k == N_KW) {
            seenkw = 1;
            for (Node *q = n->b; q != a; q = q->next)
                if (q->k == N_KW && !strcmp(q->s, a->s)) {
                    Buf *m = newbuf();
                    bput(m, "keyword argument repeated: ");
                    bput(m, a->s);
                    err(a->line, "%s", bstr(m));
                }
            int pi = -1, i = 0;
            for (Node *p = f->def->a; p; p = p->next, i++) if (!strcmp(p->s, a->s)) pi = i;
            if (pi < 0) {
                Buf *m = newbuf();
                bput(m, f->name);
                bput(m, "() got an unexpected keyword argument '");
                bput(m, a->s);
                bput(m, "'");
                err(a->line, "%s", bstr(m));
            }
            if (slot[pi] >= 0) {
                Buf *m = newbuf();
                bput(m, f->name);
                bput(m, "() got multiple values for argument '");
                bput(m, a->s);
                bput(m, "'");
                err(a->line, "%s", bstr(m));
            }
            slot[pi] = 1;
            argat[pi] = ac;
            an[ac] = a->a;
            aslot[ac++] = pi;
        } else {
            if (seenkw) err(a->line, "positional argument follows keyword argument%s", "");
            slot[pos] = 1;
            argat[pos] = ac;
            an[ac] = a;
            aslot[ac++] = pos++;
        }
    }
    missing_error(n, f, slot);

    Op *given = xalloc((total + 1) * sizeof(Op));
    for (int i = 0; i < total; i++) {
        Type *pt = f->pt[aslot[i]];
        gop(&given[i], an[i], pt);
        if (!teq(given[i].t, pt)) {
            Buf *w = newbuf();
            bput(w, "argument ");
            bputn(w, aslot[i] + 1);
            bput(w, " of ");
            bput(w, f->name);
            bput(w, "()");
            need(an[i], given[i].t, pt, bstr(w));
        }
    }
    Buf *pre = newbuf();
    for (int i = 0; i < total; i++) {
        if (literal(an[i])) continue;
        char *t = newtemp(given[i].t);
        bput(pre, t);
        bput(pre, " = ");
        bput(pre, bstr(given[i].b));
        bput(pre, ", ");
        given[i].b = newbuf();
        bput(given[i].b, t);
        given[i].n = 0;
    }
    Op *ops = xalloc((f->np + 1) * sizeof(Op));
    for (int i = 0; i < f->np; i++) {
        if (argat[i] >= 0) ops[i] = given[argat[i]];
        else if (!f->parent) {
            Node *raw = mknode(N_RAW, n->line);
            raw->s = defcname(f, i);
            raw->ty = f->pt[i];
            ops[i].n = raw;
            ops[i].t = f->pt[i];
            ops[i].b = newbuf();
            bput(ops[i].b, raw->s);
        } else {
            int d = 0;
            for (Fn *a = curfn; a && a != f->parent; a = a->parent) d++;
            Cap *c = findcap(f->parent, defcapname(f, i));
            Var *cell = capture_var(f->parent, c, d);
            ops[i].n = 0;
            ops[i].t = f->pt[i];
            ops[i].b = newbuf();
            bput(ops[i].b, cell->cname);
        }
    }
    Buf *fmt = newbuf();
    bput(fmt, f->cname);
    bput(fmt, "(");
    int hidden = f->parent != 0;
    if (hidden) {
        if (f == curfn) bput(fmt, "_pe");
        else {
            int d = 0;
            for (Fn *a = curfn; a && a != f->parent; a = a->parent) d++;
            if (!d) bput(fmt, "_e");
            else if (d == 1) bput(fmt, "_pe");
            else {
                bput(fmt, "ty_envup(_pe, ");
                bputn(fmt, d - 1);
                bput(fmt, ")");
            }
        }
    }
    for (int i = 0; i < f->np; i++) {
        if (i || hidden) bput(fmt, ", ");
        bputc(fmt, '%');
        bputc(fmt, '0' + i);
    }
    bput(fmt, ")");
    if (bstr(pre)[0]) {
        bput(o, "(");
        bput(o, bstr(pre));
        callf(o, bstr(fmt), ops, f->np);
        bput(o, ")");
    } else callf(o, bstr(fmt), ops, f->np);
    return f->ret;
}

Type *call(Node *n, Buf *o, Type *want)
{
    Node *c = n->a;
    Type *mt;
    if (exc_ref(c)) return exc_call(n, o);     /* ValueError("..."), socket.timeout() */
    if (c->k == N_ATTR) {
        if (c->a->k == N_NAME && !strcmp(c->a->s, "bytes") && !strcmp(c->s, "fromhex") && !findvar(locals, "bytes") && !findvar(globals, "bytes")) {
            Op ops[1];
            int nkw, na = countargs(n->b, &nkw);
            if (nkw || na != 1) err(n->line, "bytes.fromhex() takes one str%s", "");
            gop(&ops[0], n->b, 0);
            need(n, ops[0].t, T_STR, "bytes.fromhex()");
            callf(o, "ty_bfromhex(%0)", ops, 1);
            return T_BYTES;
        }
        call_want = want;
        mt = mod_call(n, o);            /* tnn.f(...) */
        return mt ? mt : method(n, o, want);
    }
    if (c->k != N_NAME) err(n->line, "only named functions can be called in Tryton v1%s", "");
    Fn *f = findfn(c->s);
    if (!f) {
        if (!strcmp(c->s, "isinstance")) return exc_isinstance(n, o);
        call_want = want;
        mt = mod_call(n, o);
        return mt ? mt : builtin(n, c->s, o, want);
    }
    return usercall(n, f, o);
}

Type *subscript(Node *n, Buf *o)
{
    Op ops[4];
    gop(&ops[0], n->a, 0);
    Type *t = ops[0].t;
    if (n->k == N_INDEX && isdict(t)) return dict_index(n, ops, o);
    if (n->k == N_INDEX && t->k == TY_TUPLE) {
        /* a constant index: the element's type is known */
        Node *k = n->b;
        if (k->k != N_INT) err(n->line, "a tuple index must be a constant int in Tryton v1 (the element types differ)%s", "");
        long i = k->n < 0 ? k->n + t->n : k->n;
        if (i < 0 || i >= t->n) err(n->line, "tuple index out of range%s", "");
        unbox_open(o, t->el[i]);
        bput(o, "(");
        bput(o, bstr(ops[0].b));
        bput(o, ")->v[");
        bputn(o, i);
        bput(o, "])");
        return t->el[i];
    }
    if (n->k == N_INDEX) {
        if (n->b->k == N_TUPLE) err(n->line, "tuple subscripts are only types (tuple[str, int]) in Tryton v1%s", "");
        gop(&ops[1], n->b, 0);
        needint(n, ops[1].t, "an index");
        if (t->k == TY_BYTES) { callf(o, "ty_bget(%0, %1)", ops, 2); return T_INT; }
        if (t->k == TY_STR) { callf(o, "ty_sindex(%0, %1)", ops, 2); return T_STR; }
        if (t->k == TY_LIST) {
            unbox_open(o, t->e);
            callf(o, "ty_lget(%0, %1)", ops, 2);
            bput(o, ")");
            return t->e;
        }
        err(n->line, "'%s' object is not subscriptable", tname(t));
    }
    /* slice */
    Node *parts[3];
    parts[0] = n->b; parts[1] = n->c; parts[2] = n->d;
    for (int i = 0; i < 3; i++) {
        if (parts[i]) { gop(&ops[i + 1], parts[i], 0); needint(n, ops[i + 1].t, "a slice index"); }
        else { ops[i + 1].b = newbuf(); bput(ops[i + 1].b, "0"); ops[i + 1].t = T_INT; ops[i + 1].n = 0; }
    }
    Buf *fmt = newbuf();
    if (t->k == TY_STR) bput(fmt, "ty_sslice(%0, %1, %2, %3, ");
    else if (t->k == TY_LIST) bput(fmt, "ty_lslice(%0, %1, %2, %3, ");
    else if (t->k == TY_BYTES) bput(fmt, "ty_bslice(%0, %1, %2, %3, ");
    else if (t->k == TY_TUPLE) err(n->line, "tuple slices are not in Tryton v1%s", "");
    else err(n->line, "'%s' object is not subscriptable", tname(t));
    bputn(fmt, n->n);
    bput(fmt, ")");
    callf(o, bstr(fmt), ops, 4);
    return t;
}

Type *fstring(Node *n, Buf *o)
{
    int cnt = 0;
    for (Node *p = n->a; p; p = p->next) cnt++;
    if (!cnt) { bput(o, "\"\""); return T_STR; }
    if (cnt > 10) {
        /* callf numbers operands 0..9: concatenate in groups */
        Node *head = n->a, *p = head;
        for (int k = 1; k < 9; k++) p = p->next;
        Node *rest = mknode(N_FSTR, n->line);
        rest->a = p->next;
        p->next = 0;
        Node *left = mknode(N_FSTR, n->line);
        left->a = head;
        Op two[2];
        gop(&two[0], left, 0);
        gop(&two[1], rest, 0);
        p->next = rest->a;
        callf(o, "ty_scat(%0, %1)", two, 2);
        return T_STR;
    }
    Op *ops = xalloc(cnt * sizeof(Op));
    int i = 0;
    for (Node *p = n->a; p; p = p->next, i++) {
        if (p->k == N_STR) { gop(&ops[i], p, 0); continue; }
        Op v;
        gop(&v, p->a, 0);
        ops[i].n = p->a;
        ops[i].t = T_STR;
        ops[i].b = newbuf();
        if (p->s && *p->s) {
            if (v.t->k != TY_STR && !p->n) err(n->line, "format specs need a string or an explicit !s or !r conversion%s", "");
            bput(ops[i].b, "ty_sformat(");
        }
        if (v.t->k == TY_STR && p->n != 1) bput(ops[i].b, bstr(v.b));
        else {
            bput(ops[i].b, p->n == 1 ? "ty_repr(" : "ty_str(");
            boxed(ops[i].b, &v);
            bput(ops[i].b, ", ");
            bput(ops[i].b, tcode(v.t));
            bput(ops[i].b, ")");
        }
        if (p->s && *p->s) {
            bput(ops[i].b, ", ");
            cstr(ops[i].b, p->s);
            bput(ops[i].b, ")");
        }
    }
    if (cnt == 1) { callf(o, "%0", ops, 1); return T_STR; }
    Buf *fmt = newbuf();
    bput(fmt, "ty_scatn(");
    bputn(fmt, cnt);
    for (i = 0; i < cnt; i++) { bput(fmt, ", %"); bputc(fmt, '0' + i); }
    bput(fmt, ")");
    callf(o, bstr(fmt), ops, cnt);
    return T_STR;
}

Type *listlit(Node *n, Buf *o, Type *want)
{
    int cnt = 0;
    for (Node *p = n->a; p; p = p->next) cnt++;
    if (!cnt) {
        if (!want || want->k != TY_LIST) err(n->line, "an empty list needs a type: write e.g. xs: list[int] = []%s", "");
        bput(o, "ty_lnew(0)");
        return want;
    }
    Type *et = want && want->k == TY_LIST ? want->e : 0;
    Op *ops = xalloc(cnt * sizeof(Op));
    int i = 0;
    for (Node *p = n->a; p; p = p->next, i++) {
        gop(&ops[i], p, et);
        if (!et) et = ops[i].t;
        else need(p, ops[i].t, et, "list element");
    }
    Buf *pre = newbuf();
    hoist(ops, cnt, pre);
    bput(o, "(");
    bput(o, bstr(pre));
    bput(o, "ty_lit(");
    bputn(o, cnt);
    for (i = 0; i < cnt; i++) { bput(o, ", "); boxed(o, &ops[i]); }
    bput(o, "))");
    return mklist(et);
}

/* (a, b): a TyList of fixed length; want gives [] elements a type */
static Type *tuplelit(Node *n, Buf *o, Type *want)
{
    int cnt = 0;
    for (Node *p = n->a; p; p = p->next) cnt++;
    if (want && (want->k != TY_TUPLE || want->n != cnt)) want = 0;
    Op *ops = xalloc(cnt * sizeof(Op));
    Type **el = xalloc(cnt * sizeof(Type *));
    int i = 0;
    for (Node *p = n->a; p; p = p->next, i++) {
        gop(&ops[i], p, want ? want->el[i] : 0);
        el[i] = ops[i].t;
    }
    Buf *pre = newbuf();
    hoist(ops, cnt, pre);
    bput(o, "(");
    bput(o, bstr(pre));
    bput(o, "ty_lit(");
    bputn(o, cnt);
    for (i = 0; i < cnt; i++) { bput(o, ", "); boxed(o, &ops[i]); }
    bput(o, "))");
    return mktuple(el, cnt);
}

Type *ex(Node *n, Buf *o, Type *want)
{
    curline = n->line;
    switch (n->k) {
    case N_INT:
        if (n->n > 3000000000000L || n->n < -3000000000000L) {
            /* trc takes literals above 3812728930269 for 64-bit ones
             * (tools/trc/lex.c): give it two halves */
            bput(o, "(");
            bputn(o, n->n / 2);
            bput(o, "L + ");
            bputn(o, n->n - n->n / 2);
            bput(o, "L)");
            return T_INT;
        }
        bput(o, n->n < 0 ? "(" : "");
        bputn(o, n->n);
        bput(o, n->n < 0 ? "L)" : "L");
        return T_INT;
    case N_BOOL:
        bput(o, n->n ? "1" : "0");
        return T_BOOL;
    case N_STR:
        cstr(o, n->s);
        return T_STR;
    case N_BYTES:
        bput(o, "ty_blit(");
        cbytes(o, n->s, n->n);
        bput(o, ", ");
        bputn(o, n->n);
        bput(o, ")");
        return T_BYTES;
    case N_RAW:
        bput(o, n->s);
        return n->ty;
    case N_NONE:
        err(n->line, "None as a value is not in Tryton v1%s", "");
    case N_NAME: {
        if (!strcmp(n->s, "__name__")) { cstr(o, curmod && !curmod->main ? curmod->name : "__main__"); return T_STR; }
        if (exc_ref(n)) err(n->line, "class '%s' used as a value: classes are not values in Tryton v1 (call it, raise it or catch it)", n->s);
        Type *mt = mod_value(n, o);     /* from socket import AF_INET */
        if (mt) return mt;
        Var *v = lookup(n->s, n->line);
        bput(o, v->cname);
        return v->t;
    }
    case N_FSTR:
        return fstring(n, o);
    case N_LIST:
        return listlit(n, o, want);
    case N_COMP:
        return comp_call(n, o, want, AG_NONE);
    case N_DICT:
        return dictlit(n, o, want);
    case N_SET:
        return setlit(n, o, want);
    case N_BIN: {
        Op ops[2];
        if (emptylist(n->a) && !(want && want->k == TY_LIST)) {
            gop(&ops[1], n->b, 0);
            gop(&ops[0], n->a, ops[1].t);
        } else {
            gop(&ops[0], n->a, want && want->k == TY_LIST ? want : 0);
            gop(&ops[1], n->b, ops[0].t->k == TY_LIST ? ops[0].t : 0);
        }
        return binary(n, n->s, ops, o);
    }
    case N_UN: {
        Op ops[1];
        gop(&ops[0], n->a, 0);
        needint(n, ops[0].t, n->s[0] == '-' ? "unary '-'" : n->s[0] == '+' ? "unary '+'" : "'~'");
        if (n->s[0] == '-') callf(o, "-%0", ops, 1);
        else if (n->s[0] == '~') callf(o, "~%0", ops, 1);
        else callf(o, "%0", ops, 1);
        return T_INT;
    }
    case N_NOT:
        bput(o, "(");
        cond(n, o);
        bput(o, ")");
        return T_BOOL;
    case N_AND:
    case N_OR:
        return andor(n, o, want);
    case N_CMP:
        return cmpchain(n, o);
    case N_IFEXP: {
        Op x, y;
        Buf *c = newbuf();
        cond(n->a, c);
        gop(&x, n->b, want);
        gop(&y, n->c, want ? want : x.t);
        if (!teq(x.t, y.t)) err(n->line, "%s", tn2("both branches of 'if ... else' need one type, got %s and %s", x.t, y.t));
        bput(o, "(");
        bput(o, bstr(c));
        bput(o, " ? ");
        bput(o, bstr(x.b));
        bput(o, " : ");
        bput(o, bstr(y.b));
        bput(o, ")");
        return x.t;
    }
    case N_CALL:
        return call(n, o, want);
    case N_INDEX:
    case N_SLICE:
        return subscript(n, o);
    case N_ATTR: {
        Type *t = exc_attr(n, o);
        if (t) return t;
        if (exc_ref(n)) err(n->line, "class '%s' used as a value: classes are not values in Tryton v1 (call it, raise it or catch it)", n->s);
        return mod_attr(n, o);
    }
    case N_TUPLE:
        return tuplelit(n, o, want);
    case N_KW:
        err(n->line, "unexpected keyword argument '%s'", n->s);
    }
    err(n->line, "unsupported expression%s", "");
    return 0;
}
