/* assign.c - Tryton's assignments (plain, parallel, unpacking,
 * augmented) and for loops. */
#include "ty.h"

/* assign code of type t (already evaluated, or pure) to a target */
void assign_to(Node *tg, Op *v, Buf *o)
{
    if (tg->k == N_NAME) {
        if (!strcmp(tg->s, "__name__")) err(tg->line, "cannot assign to __name__%s", "");
        Var *var = target(tg->s, v->t, tg->line);
        indent(o);
        bput(o, var->cname);
        bput(o, " = ");
        bput(o, bstr(v->b));
        bput(o, ";\n");
        return;
    }
    if (tg->k == N_INDEX) {
        Op ops[3];
        gop(&ops[0], tg->a, 0);
        if (ops[0].t->k == TY_DICT) { dict_set(tg, ops, v, o); return; }
        gop(&ops[1], tg->b, 0);
        if (ops[0].t->k == TY_STR) err(tg->line, "'str' object does not support item assignment%s", "");
        if (ops[0].t->k != TY_LIST) err(tg->line, "'%s' object does not support item assignment", tname(ops[0].t));
        needint(tg, ops[1].t, "a list index");
        need(tg, v->t, ops[0].t->e, "list item");
        if (impure(tg->a) || impure(tg->b)) {
            for (int i = 0; i < 2; i++) {
                char *t = settemp(o, bstr(ops[i].b), ops[i].t);
                ops[i].b = newbuf();
                bput(ops[i].b, t);
            }
        }
        ops[2] = *v;
        ops[2].n = 0;
        Buf *b = newbuf();
        callf(b, "ty_lset(%0, %1, %b2)", ops, 3);
        emit(o, bstr(b), ";", 0);
        return;
    }
    if (tg->k == N_TUPLE) {
        /* a, b = t: the elements of a tuple */
        int cnt = 0;
        for (Node *p = tg->a; p; p = p->next) cnt++;
        if (v->t->k != TY_TUPLE) err(tg->line, "unpacking needs a tuple in Tryton v1, got %s", tname(v->t));
        if (v->t->n != cnt) err(tg->line, "unpacking %s values into a different number of targets", v->t->n < cnt ? "too few" : "too many");
        char *t = settemp(o, bstr(v->b), v->t);
        int i = 0;
        for (Node *p = tg->a; p; p = p->next, i++) {
            Op e;
            e.n = 0;
            e.t = v->t->el[i];
            e.b = newbuf();
            unbox_open(e.b, e.t);
            bput(e.b, t);
            bput(e.b, "->v[");
            bputn(e.b, i);
            bput(e.b, "])");
            assign_to(p, &e, o);
        }
        return;
    }
    if (tg->k == N_SLICE) err(tg->line, "slice assignment is not in Tryton v1%s", "");
    if (tg->k == N_ATTR) {
        UMod *m = umod_attrmodule(tg);
        if (m) {
            UMSym *s = umod_sym(m, tg->s);
            if (!s) {
                Buf *b = newbuf();
                bput(b, "module '");
                bput(b, m->name);
                bput(b, "' has no attribute '%s'");
                err(tg->line, bstr(b), tg->s);
            }
            if (s->kind != UM_VAR) err(tg->line, "cannot assign to module attribute '%s' in Tryton v1", tg->s);
            if (!teq(s->var->t, v->t)) {
                char *msg = tn2("'%%s' has type %s; it cannot be assigned a %s", s->var->t, v->t);
                err(tg->line, msg, tg->s);
            }
            indent(o);
            bput(o, s->var->cname);
            bput(o, " = ");
            bput(o, bstr(v->b));
            bput(o, ";\n");
            return;
        }
        err(tg->line, "attribute assignment is not in Tryton v1%s", "");
    }
    err(tg->line, "cannot assign to this expression%s", "");
}

static Type *target_type(Node *tg)
{
    /* the type a target already has, to type [] on the right */
    if (tg->k == N_NAME) {
        Var *v = findvar(isglobal(tg->s) ? globals : locals, tg->s);
        return v ? v->t : 0;
    }
    if (tg->k == N_INDEX) {                     /* xs[i] = [], d[k] = {} */
        Type *c = target_type(tg->a);
        if (c && (c->k == TY_LIST || c->k == TY_DICT)) return c->e;
    }
    if (tg->k == N_ATTR) {
        UMod *m = umod_attrmodule(tg);
        UMSym *s = m ? umod_sym(m, tg->s) : 0;
        if (s && s->kind == UM_VAR) return s->var->t;
    }
    return 0;
}

void assign_stmt(Node *n, Buf *o)
{
    Node *val = n->b;
    if (val->k == N_TUPLE && n->a->k == N_TUPLE && !n->a->next) {
        /* a, b = b, a: no tuple is made */
        int cnt = 0, ct = 0;
        for (Node *p = val->a; p; p = p->next) cnt++;
        for (Node *p = n->a->a; p; p = p->next) ct++;
        if (cnt != ct) err(n->line, "unpacking %s values into a different number of targets", cnt < ct ? "too few" : "too many");
        Op *ops = xalloc(cnt * sizeof(Op));
        int i = 0;
        Node *tg = n->a->a;
        for (Node *p = val->a; p; p = p->next, i++, tg = tg->next) {
            gop(&ops[i], p, target_type(tg));
            char *t = settemp(o, bstr(ops[i].b), ops[i].t);
            ops[i].b = newbuf();
            bput(ops[i].b, t);
            ops[i].n = 0;
        }
        i = 0;
        for (tg = n->a->a; tg; tg = tg->next, i++) assign_to(tg, &ops[i], o);
        return;
    }
    Op v;
    gop(&v, val, target_type(n->a));
    int several = n->a->next != 0;
    if (several || (n->a->k == N_INDEX && (impure(val) || impure(n->a) || mayraise(val) || mayraise(n->a)))) {
        char *t = settemp(o, bstr(v.b), v.t);
        v.b = newbuf();
        bput(v.b, t);
    }
    v.n = 0;
    for (Node *tg = n->a; tg; tg = tg->next) assign_to(tg, &v, o);
}

/* is x op= y on a value of type t done in place? A list's += and *=
 * and a set's |= &= -= ^= change the object, so other names for it
 * see the change, as in CPython */
static int inplace(Type *t, char *op)
{
    if (op[1]) return 0;
    if (t->k == TY_LIST) return op[0] == '+' || op[0] == '*';
    return t->k == TY_SET && strchr("|&-^", op[0]);
}

/* the value of x op= rhs, where x's value is the C expression g (of
 * type e, evaluated once): in v, or changed in place (then v is g) */
void aug_value(Node *n, char *op, char *g, Type *e, Op *v, Buf *o)
{
    v->n = 0;
    v->t = e;
    v->b = newbuf();
    bput(v->b, g);
    if (inplace(e, op)) {
        Op ops[2];
        ops[0] = *v;
        gop(&ops[1], n->b, op[0] == '*' ? 0 : e);
        Buf *f = newbuf();
        if (e->k == TY_SET) {
            need(n->b, ops[1].t, e, n->s);
            bput(f, "ty_sop(%0, %1, '");
            bput(f, op);
            bput(f, "', 1)");
        } else if (op[0] == '+') {
            need(n->b, ops[1].t, e, "+=");
            bput(f, "ty_lextend(%0, %1)");
        } else {
            needint(n->b, ops[1].t, "*=");
            bput(f, "ty_limul(%0, %1)");
        }
        Buf *c = newbuf();
        callf(c, bstr(f), ops, 2);
        emit(o, bstr(c), ";", 0);
        return;
    }
    Node *raw = mknode(N_RAW, n->line);
    raw->s = g;
    raw->ty = e;
    Node *bin = mknode(N_BIN, n->line);
    bin->s = xstrdup(op);
    bin->a = raw;
    bin->b = n->b;
    gop(v, bin, 0);
    v->n = 0;
}

void aug_stmt(Node *n, Buf *o)
{
    char op[4];
    strcpy(op, n->s);
    op[strlen(op) - 1] = 0;
    Node *tg = n->a;
    Op v;
    if (tg->k == N_NAME) {
        Var *var = lookup(tg->s, tg->line);
        if (inplace(var->t, op)) { aug_value(n, op, var->cname, var->t, &v, o); return; }
        Node *bin = mknode(N_BIN, n->line);
        bin->s = xstrdup(op);
        bin->a = tg;
        bin->b = n->b;
        gop(&v, bin, 0);
        v.n = 0;
        assign_to(tg, &v, o);
        return;
    }
    if (tg->k == N_INDEX) {
        Op ops[2];
        gop(&ops[0], tg->a, 0);
        if (ops[0].t->k == TY_DICT) { dict_aug(n, op, &ops[0], o); return; }
        gop(&ops[1], tg->b, 0);
        if (ops[0].t->k != TY_LIST) err(tg->line, "'%s' object does not support item assignment", tname(ops[0].t));
        needint(tg, ops[1].t, "a list index");
        char *l = settemp(o, bstr(ops[0].b), ops[0].t);
        char *i = settemp(o, bstr(ops[1].b), ops[1].t);
        Type *e = ops[0].t->e;
        Buf *rb = newbuf();
        unbox_open(rb, e);
        bput(rb, "ty_lget(");
        bput(rb, l);
        bput(rb, ", ");
        bput(rb, i);
        bput(rb, "))");
        aug_value(n, op, settemp(o, bstr(rb), e), e, &v, o);
        need(n, v.t, e, "list item");
        Buf *b = newbuf();
        bput(b, "ty_lset(");
        bput(b, l);
        bput(b, ", ");
        bput(b, i);
        bput(b, ", ");
        boxed(b, &v);
        bput(b, ")");
        emit(o, bstr(b), ";", 0);
        return;
    }
    if (tg->k == N_ATTR) {
        UMod *m = umod_attrmodule(tg);
        UMSym *s = m ? umod_sym(m, tg->s) : 0;
        if (s && s->kind == UM_VAR) {
            if (inplace(s->var->t, op)) { aug_value(n, op, s->var->cname, s->var->t, &v, o); return; }
            Node *bin = mknode(N_BIN, n->line);
            bin->s = xstrdup(op);
            bin->a = tg;
            bin->b = n->b;
            gop(&v, bin, 0);
            v.n = 0;
            assign_to(tg, &v, o);
            return;
        }
    }
    err(n->line, "augmented assignment to this target is not in Tryton v1%s", "");
}

void for_stmt(Node *n, Buf *o)
{
    Node *tg = n->a, *it = n->b;
    if (tg->k != N_NAME && tg->k != N_TUPLE) err(n->line, "the target of 'for' must be a name or names in Tryton v1%s", "");
    char *end = 0;
    int outer = loopdepth;
    if (n->d) {
        end = newloopend();
        if (outer + 1 >= 100) err(n->line, "loops nested too deeply%s", "");
        loopends[outer + 1] = end;
    }
    if (it->k == N_CALL && isbuiltin(it->a, "range")) {
        if (tg->k != N_NAME) err(n->line, "range() gives ints: one name only%s", "");
        int nkw, na = countargs(it->b, &nkw);
        if (nkw || na < 1 || na > 3) err(n->line, "range() takes 1 to 3 arguments%s", "");
        Op ops[3];
        int i = 0;
        for (Node *a = it->b; a; a = a->next) { gop(&ops[i], a, 0); needint(a, ops[i].t, "range()"); i++; }
        char *k = newtemp(T_INT), *e = newtemp(T_INT), *st = 0;
        long step = 1;
        int conststep = 1;
        if (na == 3) {
            Node *s = it->b->next->next;
            if (s->k == N_INT) {
                step = s->n;
                if (!step) err(n->line, "range() arg 3 must not be zero%s", "");
            } else conststep = 0;
        }
        /* start, stop, step: evaluated once, in order */
        if (na == 1) {
            emit(o, k, " = 0;", 0);
            indent(o); bput(o, e); bput(o, " = "); bput(o, bstr(ops[0].b)); bput(o, ";\n");
        }
        else {
            indent(o); bput(o, k); bput(o, " = "); bput(o, bstr(ops[0].b)); bput(o, ";\n");
            indent(o); bput(o, e); bput(o, " = "); bput(o, bstr(ops[1].b)); bput(o, ";\n");
            if (!conststep) {
                st = newtemp(T_INT);
                indent(o); bput(o, st); bput(o, " = ty_checkstep("); bput(o, bstr(ops[2].b)); bput(o, ");\n");
            }
        }
        Var *v = target(tg->s, T_INT, n->line);
        indent(o);
        bput(o, "for (; ");
        if (!conststep) { bput(o, "("); bput(o, st); bput(o, " > 0 ? "); }
        bput(o, k);
        bput(o, conststep && step < 0 ? " > " : " < ");
        bput(o, e);
        if (!conststep) { bput(o, " : "); bput(o, k); bput(o, " > "); bput(o, e); bput(o, ")"); }
        bput(o, "; ");
        bput(o, k);
        bput(o, " += ");
        if (conststep) bputn(o, step); else bput(o, st);
        bput(o, ") {\n");
        depth++;
        indent(o);
        bput(o, v->cname);
        bput(o, " = ");
        bput(o, k);
        bput(o, ";\n");
        loopdepth++;
        gen_block(n->c, o);
        loopdepth--;
        depth--;
        emit(o, "}", 0, 0);
    } else {
        Op it_op;
        gop(&it_op, it, 0);
        Type *t = it_op.t;
        if (t->k == TY_ITER) {
            /* enumerate(), zip() or reversed(): one element at a time,
             * without materializing the iterator */
            char *c = settemp(o, bstr(it_op.b), t);
            char *slot = newtemp(T_INT);
            Op e;
            e.n = 0;
            e.t = t->e;
            e.b = newbuf();
            unbox_open(e.b, e.t);
            bput(e.b, slot);
            bput(e.b, ")");
            Var *v = tg->k == N_NAME ? target(tg->s, e.t, n->line) : 0;
            emit(o, "for (;;) {", 0, 0);
            depth++;
            indent(o);
            bput(o, "if (!ty_itnext(");
            bput(o, c);
            bput(o, ", &");
            bput(o, slot);
            bput(o, ")) break;\n");
            if (v) {
                indent(o);
                bput(o, v->cname);
                bput(o, " = ");
                bput(o, bstr(e.b));
                bput(o, ";\n");
            } else assign_to(tg, &e, o);
            loopdepth++;
            gen_block(n->c, o);
            loopdepth--;
            depth--;
            emit(o, "}", 0, 0);
        } else if (io_iterable(t)) {
            /* lines of a file or a response: readline() until it is empty */
            if (tg->k != N_NAME) err(n->line, "a file gives lines: one name only%s", "");
            char *c = settemp(o, bstr(it_op.b), t);
            Var *v = target(tg->s, t->k == TY_TFILE ? T_STR : T_BYTES, n->line);
            emit(o, "for (;;) {", 0, 0);
            depth++;
            indent(o);
            bput(o, v->cname);
            bput(o, " = ");
            bput(o, io_next(t));
            bput(o, c);
            bput(o, ");\n");
            emit(o, t->k == TY_TFILE ? "if (!*" : "if (!", v->cname, t->k == TY_TFILE ? ") break;" : "->len) break;");
            loopdepth++;
            gen_block(n->c, o);
            loopdepth--;
            depth--;
            emit(o, "}", 0, 0);
        } else if (isdict(t)) {
            dict_for(n, &it_op, o);
        } else {
            if (t->k == TY_QCUR) err(n->line, "a sqlite3 cursor's rows need a type in Tryton v1: rows: list[tuple[int, str]] = cur.fetchall(), then for over rows%s", "");
            /* a tuple is a TyList of fixed shape: when its elements are all
             * of one type it iterates as a list of that type */
            Type *et = 0;
            if (t->k == TY_TUPLE) {
                for (int i = 1; i < t->n; i++)
                    if (!teq(t->el[i], t->el[0]))
                        err(n->line, "'%s' object is not iterable in Tryton v1: its elements' types differ", tname(t));
                et = t->el[0];
            }
            if (!et && t->k != TY_LIST && t->k != TY_STR && t->k != TY_BYTES) err(n->line, "'%s' object is not iterable in Tryton v1", tname(t));
            char *c = settemp(o, bstr(it_op.b), t);
            char *k = newtemp(T_INT);
            Op e;                           /* the element */
            e.n = 0;
            e.b = newbuf();
            e.t = t->k == TY_STR ? T_STR : t->k == TY_BYTES ? T_INT : et ? et : t->e;
            Var *v = tg->k == N_NAME ? target(tg->s, e.t, n->line) : 0;
            indent(o);
            bput(o, "for (");
            bput(o, k);
            bput(o, " = 0; ");
            if (t->k == TY_STR) { bput(o, c); bput(o, "["); bput(o, k); bput(o, "]"); }
            else { bput(o, k); bput(o, " < "); bput(o, c); bput(o, "->len"); }
            bput(o, "; ");
            bput(o, k);
            bput(o, t->k == TY_STR ? ") {\n" : "++) {\n");
            depth++;
            if (t->k == TY_STR) {
                bput(e.b, "ty_snext(");
                bput(e.b, c);
                bput(e.b, ", &");
                bput(e.b, k);
                bput(e.b, ")");
            }
            else {
                unbox_open(e.b, e.t);
                bput(e.b, c);
                bput(e.b, "->v[");
                bput(e.b, k);
                bput(e.b, "])");
            }
            if (v) {
                indent(o);
                bput(o, v->cname);
                bput(o, " = ");
                bput(o, bstr(e.b));
                bput(o, ";\n");
            } else assign_to(tg, &e, o);
            loopdepth++;
            gen_block(n->c, o);
            loopdepth--;
            depth--;
            emit(o, "}", 0, 0);
        }
    }
    if (end) {
        loopends[outer + 1] = 0;
        gen_block(n->d, o);
        emit(o, end, ": ;", 0);
    }
}
