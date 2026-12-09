/* ops.c - operands and operators of Tryton expressions.
 *
 * Every Tryton expression becomes one C expression. Python evaluates
 * operands left to right, while trc pushes call arguments right to
 * left, so when a later operand has a side effect (a call), the
 * operands are first stored in temporaries with the comma operator:
 * (_t1 = a, _t2 = f(), g(_t1, _t2)). Locals and temporaries are
 * declared at the top of the C function (Python scoping). */
#include "ty.h"

static char *pure_builtins[] = { "len", "str", "int", "bool", "repr", "abs", "min", "max", "sum", "sorted", "any", "all",
    "ord", "chr", "tsum", "tdot", "tmul", "tmin", "tmax", "tshl", 0 };

int isbuiltin(Node *callee, char *name)
{
    return callee->k == N_NAME && !strcmp(callee->s, name) && !findfn(name);
}

/* does evaluating n call something that may have a side effect? */
int impure(Node *n)
{
    if (!n) return 0;
    if (n->k == N_CALL) {
        if (n->a->k != N_NAME || findfn(n->a->s)) return 1;
        int pure = 0;
        for (int i = 0; pure_builtins[i]; i++) if (!strcmp(pure_builtins[i], n->a->s)) pure = 1;
        if (!pure) return 1;
        for (Node *a = n->b; a; a = a->next) if (impure(a)) return 1;
        return 0;
    }
    if (n->k == N_COMP) return 1;    /* iteration itself can have an effect (a file) or raise */
    if (n->k == N_LIST || n->k == N_FSTR || n->k == N_CMP || n->k == N_TUPLE || n->k == N_DICT || n->k == N_SET) {
        for (Node *k = n->a; k; k = k->next) if (impure(k)) return 1;
        return 0;
    }
    return impure(n->a) || impure(n->b) || impure(n->c) || impure(n->d);
}

/* can evaluating n raise an exception? Two operands that can must be
 * evaluated in Python's order too, or the wrong one would be raised */
static char *safe_builtins[] = { "len", "str", "bool", "repr", "abs", "tsum", "tdot", "tmul", "tmin", "tmax", "tshl", 0 };

int mayraise(Node *n)
{
    if (!n) return 0;
    if (n->k == N_INDEX || n->k == N_SLICE) return 1;
    if (n->k == N_BIN && (!strcmp(n->s, "//") || !strcmp(n->s, "%") || !strcmp(n->s, "**")) &&
        !(n->b->k == N_INT && n->b->n > 0)) return 1;
    if (n->k == N_CALL) {
        int safe = 0;
        if (n->a->k == N_NAME && !findfn(n->a->s))
            for (int i = 0; safe_builtins[i]; i++) if (!strcmp(safe_builtins[i], n->a->s)) safe = 1;
        if (!safe) return 1;
        for (Node *a = n->b; a; a = a->next) if (mayraise(a)) return 1;
        return 0;
    }
    if (n->k == N_COMP) return 1;
    if (n->k == N_LIST || n->k == N_FSTR || n->k == N_CMP || n->k == N_TUPLE || n->k == N_DICT || n->k == N_SET) {
        for (Node *k = n->a; k; k = k->next) if (mayraise(k)) return 1;
        return 0;
    }
    if (n->k == N_KW) return mayraise(n->a);
    return mayraise(n->a) || mayraise(n->b) || mayraise(n->c) || mayraise(n->d);
}

int literal(Node *n) { return n && (n->k == N_INT || n->k == N_STR || n->k == N_BOOL || n->k == N_BYTES); }
int emptylist(Node *n) { return n->k == N_LIST && !n->a; }

void gop(Op *op, Node *n, Type *want)
{
    op->b = newbuf();
    op->n = n;
    op->t = ex(n, op->b, want);
    if (op->t->k == TY_NONE) err(n->line, "a function that returns None used as a value%s", "");
}

/* store operands in temporaries when one of them has a side effect, or
 * two can raise: trc evaluates C arguments right to left, so even
 * f(g(), x) must read x after g() runs */
void hoist(Op *ops, int cnt, Buf *pre)
{
    int need = 0, raise = 0;
    if (cnt < 2) return;
    for (int i = 0; i < cnt; i++) {
        if (impure(ops[i].n)) need = 1;
        if (mayraise(ops[i].n)) raise++;
    }
    if (!need && raise < 2) return;
    for (int i = 0; i < cnt; i++) {
        if (literal(ops[i].n) || (ops[i].n && ops[i].n->k == N_RAW)) continue;
        char *t = newtemp(ops[i].t);
        bput(pre, t);
        bput(pre, " = ");
        bput(pre, bstr(ops[i].b));
        bput(pre, ", ");
        ops[i].b = newbuf();
        bput(ops[i].b, t);
    }
}

void boxed(Buf *o, Op *op)
{
    bput(o, isptr(op->t) ? "(long)(" : "(");
    bput(o, bstr(op->b));
    bput(o, ")");
}

void unbox_open(Buf *o, Type *t)
{
    if (isptr(t)) {
        char *c = ctype(t);
        bput(o, "(");
        bput(o, c);
        if (c[strlen(c) - 1] == ' ') o->n--;       /* "long " */
        bput(o, ")(");
    } else bput(o, "(");
}

/* emit a C call from a template: %N operand N, %bN boxed, %tN its type
 * code, %eN the type code of its elements */
void callf(Buf *o, char *fmt, Op *ops, int cnt)
{
    Buf *pre = newbuf();
    hoist(ops, cnt, pre);
    bput(o, "(");
    bput(o, bstr(pre));
    for (char *p = fmt; *p; p++) {
        if (*p != '%') { bputc(o, *p); continue; }
        p++;
        int mode = 0;
        if (*p == 'b' || *p == 't' || *p == 'e') mode = *p++;
        Op *op = &ops[*p - '0'];
        if (mode == 'b') boxed(o, op);
        else if (mode == 't') bput(o, tcode(op->t));
        else if (mode == 'e') bput(o, tcode(op->t->e));
        else { bput(o, "("); bput(o, bstr(op->b)); bput(o, ")"); }
    }
    bput(o, ")");
}

void cstr(Buf *o, char *s)
{
    bputc(o, '"');
    for (; *s; s++) {
        long c = (unsigned char)*s;
        if (c == '"' || c == '\\') { bputc(o, '\\'); bputc(o, c); }
        else if (c >= 32 && c < 127 && c != '?') bputc(o, c);
#ifndef __trivm__
        else if (c >= 128) bputc(o, c);   /* trc translates UTF-8 to the target's text */
#endif
        else if (c < 512) {
            /* octal: trc inside trinix would read a raw 128..247 as UTF-8 */
            bputc(o, '\\');
            bputc(o, '0' + c / 64);
            bputc(o, '0' + c / 8 % 8);
            bputc(o, '0' + c % 8);
        } else {
            bput(o, "\\x");
            char h[8];
            int i = 7;
            h[i] = 0;
            while (c) { h[--i] = "0123456789abcdef"[c % 16]; c /= 16; }
            bput(o, h + i);
            bput(o, "\" \"");
        }
    }
    bputc(o, '"');
}

/* bytes as a C string literal of n chars 0..255 (NULs too) */
void cbytes(Buf *o, char *s, long n)
{
    bputc(o, '"');
    for (long i = 0; i < n; i++) {
        long c = (unsigned char)s[i];
        if (c == '"' || c == '\\') { bputc(o, '\\'); bputc(o, c); }
        else if (c >= 32 && c < 127 && c != '?') bputc(o, c);
        else {
            bputc(o, '\\');
            bputc(o, '0' + c / 64);
            bputc(o, '0' + c / 8 % 8);
            bputc(o, '0' + c % 8);
        }
    }
    bputc(o, '"');
}

void need(Node *n, Type *t, Type *want, char *what)
{
    if (!teq(t, want)) {
        char *m = tn2("%%s: expected %s, got %s", want, t);
        err(n->line, m, what);
    }
}

void needint(Node *n, Type *t, char *what)
{
    if (intlike(t)) return;
    Buf *b = newbuf();
    bput(b, what);
    bput(b, " needs an int, got ");
    bput(b, tname(t));
    err(n->line, "%s", bstr(b));
}

/* truth value of code of type t */
void truth(Buf *o, char *code, Type *t)
{
    if (t->k == TY_STR) { bput(o, "ty_strue("); bput(o, code); bput(o, ")"); }
    else if (t->k == TY_LIST) { bput(o, "(ty_llen("); bput(o, code); bput(o, ") != 0)"); }
    else if (t->k == TY_BYTES) { bput(o, "(ty_blen("); bput(o, code); bput(o, ") != 0)"); }
    else if (isdict(t)) { bput(o, "(ty_dlen("); bput(o, code); bput(o, ") != 0)"); }
    else if (isptr(t)) { bput(o, "((void)("); bput(o, code); bput(o, "), 1)"); }   /* tuples and objects are true */
    else { bput(o, "("); bput(o, code); bput(o, ")"); }
}

void cond(Node *n, Buf *o)
{
    if (n->k == N_AND || n->k == N_OR) {
        bput(o, "(");
        cond(n->a, o);
        bput(o, n->k == N_AND ? " && " : " || ");
        cond(n->b, o);
        bput(o, ")");
        return;
    }
    if (n->k == N_NOT) { bput(o, "!"); cond(n->a, o); return; }
    Buf *b = newbuf();
    Type *t = ex(n, b, 0);
    if (t->k == TY_NONE) err(n->line, "a function that returns None used as a condition%s", "");
    truth(o, bstr(b), t);
}

static char *binop_name(char *op)
{
    if (!strcmp(op, "//")) return "ty_floordiv";
    if (!strcmp(op, "%")) return "ty_mod";
    if (!strcmp(op, "**")) return "ty_pow";
    return 0;
}

Type *binary(Node *n, char *op, Op *ops, Buf *o)
{
    Type *a = ops[0].t, *b = ops[1].t;
    if (!strcmp(op, "/")) err(n->line, "'/' gives a float, and Tryton v1 has no floats: use '//'%s", "");
    if (!strcmp(op, "@")) err(n->line, "'@' is not in Tryton v1%s", "");
    if (intlike(a) && intlike(b)) {
        char *f = binop_name(op);
        if (f) {
            Buf *fmt = newbuf();
            bput(fmt, f);
            bput(fmt, "(%0, %1)");
            callf(o, bstr(fmt), ops, 2);
            return T_INT;
        }
        Buf *fmt = newbuf();
        bput(fmt, "%0 ");
        bput(fmt, op);
        bput(fmt, " %1");
        callf(o, bstr(fmt), ops, 2);
        /* bool & bool, bool | bool, bool ^ bool stay bool */
        if (a->k == TY_BOOL && b->k == TY_BOOL && (!strcmp(op, "&") || !strcmp(op, "|") || !strcmp(op, "^"))) return T_BOOL;
        return T_INT;
    }
    if (!strcmp(op, "+") && a->k == TY_STR && b->k == TY_STR) { callf(o, "ty_scat(%0, %1)", ops, 2); return T_STR; }
    if (!strcmp(op, "+") && a->k == TY_LIST && teq(a, b)) { callf(o, "ty_lcat(%0, %1)", ops, 2); return a; }
    if (!strcmp(op, "+") && a->k == TY_BYTES && b->k == TY_BYTES) { callf(o, "ty_bcat(%0, %1)", ops, 2); return a; }
    if (a->k == TY_SET && teq(a, b) && strchr("|&-^", op[0]) && !op[1]) {
        Buf *fmt = newbuf();
        bput(fmt, "ty_sop(%0, %1, '");
        bput(fmt, op);
        bput(fmt, "', 0)");
        callf(o, bstr(fmt), ops, 2);
        return a;
    }
    if (!strcmp(op, "*")) {
        if (a->k == TY_STR && intlike(b)) { callf(o, "ty_srep(%0, %1)", ops, 2); return T_STR; }
        if (intlike(a) && b->k == TY_STR) { callf(o, "ty_srep(%1, %0)", ops, 2); return T_STR; }
        if (a->k == TY_LIST && intlike(b)) { callf(o, "ty_lrep(%0, %1)", ops, 2); return a; }
        if (intlike(a) && b->k == TY_LIST) { callf(o, "ty_lrep(%1, %0)", ops, 2); return b; }
        if (a->k == TY_BYTES && intlike(b)) { callf(o, "ty_brep(%0, %1)", ops, 2); return a; }
        if (intlike(a) && b->k == TY_BYTES) { callf(o, "ty_brep(%1, %0)", ops, 2); return b; }
    }
    if (!strcmp(op, "%") && a->k == TY_STR) {
        callf(o, "ty_spercent(%0, %b1, %t1)", ops, 2);
        return T_STR;
    }
    {
        Buf *m = newbuf();
        bput(m, "unsupported operand types for ");
        bput(m, op);
        bput(m, ": %s and %s");
        err(n->line, "%s", tn2(bstr(m), a, b));
    }
    return 0;
}

/* one comparison of operands already evaluated (code in a, b) */
static void compare(Node *n, char *op, Op *x, Op *y, Buf *o)
{
    Type *a = x->t, *b = y->t;
    if (!strcmp(op, "in") || !strcmp(op, "not in")) {
        int neg = op[0] == 'n';
        if (b->k == TY_STR && a->k == TY_STR) {
            bput(o, neg ? "(!ty_scontains(" : "(ty_scontains(");
            bput(o, bstr(y->b));
            bput(o, ", ");
            bput(o, bstr(x->b));
            bput(o, "))");
            return;
        }
        if (b->k == TY_BYTES && (a->k == TY_BYTES || intlike(a))) {
            bput(o, neg ? "!" : "");
            bput(o, a->k == TY_BYTES ? "(ty_bfind(" : "(ty_bhas(");
            bput(o, bstr(y->b));
            bput(o, ", ");
            bput(o, bstr(x->b));
            bput(o, a->k == TY_BYTES ? ", 0) >= 0)" : "))");
            return;
        }
        if (isdict(b)) { dict_in(n, neg, x, y, o); return; }
        if (b->k == TY_LIST) {
            if (!teq(b->e, a)) err(n->line, "%s", tn2("'in': looking for %s in %s", a, b));
            bput(o, "(ty_lfind(");
            bput(o, bstr(y->b));
            bput(o, ", ");
            boxed(o, x);
            bput(o, ", ");
            tc_eqonly = 1;
            bput(o, tcode(a));
            tc_eqonly = 0;
            bput(o, neg ? ") < 0)" : ") >= 0)");
            return;
        }
        err(n->line, "%s", tn2("'in': looking for %s in %s", a, b));
    }
    if (intlike(a) && intlike(b)) {
        bput(o, "(");
        bput(o, bstr(x->b));
        bput(o, " ");
        bput(o, op);
        bput(o, " ");
        bput(o, bstr(y->b));
        bput(o, ")");
        return;
    }
    if (isptr(a) && teq(a, b)) {
        int eq = !strcmp(op, "==") || !strcmp(op, "!=");
        if (a->k == TY_VIEW) err(n->line, "comparing dict views is not in Tryton v1%s", "");
        if (!eq && !ordered(a)) err(n->line, "'%s' is not supported between these objects (exceptions, sockets, dicts, sets) in Tryton v1", op);
        nomodel(a);
        bput(o, "(ty_cmp(");
        boxed(o, x);
        bput(o, ", ");
        boxed(o, y);
        bput(o, ", ");
        tc_eqonly = eq;
        bput(o, tcode(a));
        tc_eqonly = 0;
        bput(o, ") ");
        bput(o, op);
        bput(o, " 0)");
        return;
    }
    err(n->line, "%s", tn2("cannot compare %s with %s", a, b));
}

Type *cmpchain(Node *n, Buf *o)
{
    Node *first = n->a;
    if (!first->next->next) {
        /* a single comparison: a op b */
        Op ops[2];
        if (emptylist(first)) {         /* [] == xs: the type comes from xs */
            gop(&ops[1], first->next, 0);
            gop(&ops[0], first, ops[1].t);
        } else {
            gop(&ops[0], first, 0);
            gop(&ops[1], first->next, ops[0].t->k == TY_LIST ? ops[0].t : 0);
        }
        Buf *pre = newbuf();
        hoist(ops, 2, pre);
        bput(o, "(");
        bput(o, bstr(pre));
        compare(n, first->next->op, &ops[0], &ops[1], o);
        bput(o, ")");
        return T_BOOL;
    }
    /* a < b < c: (_t1 = a, _t2 = b, (_t1 < _t2) && (_t3 = c, (_t2 < _t3))) */
    Op prev;
    gop(&prev, first, 0);
    char *t = newtemp(prev.t);
    bput(o, "(");
    bput(o, t);
    bput(o, " = ");
    bput(o, bstr(prev.b));
    prev.b = newbuf();
    bput(prev.b, t);
    int opens = 1;
    for (Node *e = first->next; e; e = e->next) {
        Op cur;
        gop(&cur, e, 0);
        char *u = newtemp(cur.t);
        if (e == first->next) bput(o, ", ");
        bput(o, u);
        bput(o, " = ");
        bput(o, bstr(cur.b));
        bput(o, ", ");
        cur.b = newbuf();
        bput(cur.b, u);
        compare(n, e->op, &prev, &cur, o);
        if (e->next) { bput(o, " && ("); opens++; }
        prev = cur;
    }
    while (opens--) bput(o, ")");
    return T_BOOL;
}

Type *andor(Node *n, Buf *o, Type *want)
{
    Op x, y;
    gop(&x, n->a, want);
    gop(&y, n->b, want ? want : x.t);
    if (x.t->k == TY_BOOL && y.t->k == TY_BOOL) { cond(n, o); return T_BOOL; }
    if (!teq(x.t, y.t)) err(n->line, "%s", tn2("'and'/'or' as a value needs operands of one type, got %s and %s (fine in a condition)", x.t, y.t));
    char *t = newtemp(x.t);
    Buf *tb = newbuf();
    bput(tb, t);
    bput(o, "(");
    bput(o, t);
    bput(o, " = ");
    bput(o, bstr(x.b));
    bput(o, ", ");
    truth(o, t, x.t);
    bput(o, " ? ");
    bput(o, n->k == N_AND ? bstr(y.b) : t);
    bput(o, " : ");
    bput(o, n->k == N_AND ? t : bstr(y.b));
    bput(o, ")");
    return x.t;
}

int countargs(Node *a, int *nkw)
{
    int n = 0;
    *nkw = 0;
    for (; a; a = a->next) { if (a->k == N_KW) (*nkw)++; else n++; }
    return n;
}

void nargs(Node *call, char *name, int got, int lo, int hi)
{
    if (got < lo || got > hi) {
        char *m = xalloc(strlen(name) + 80);
        if (lo == hi) sprintf(m, "%s() takes %d argument%s (%d given)", name, lo, lo == 1 ? "" : "s", got);
        else sprintf(m, "%s() takes %d to %d arguments (%d given)", name, lo, hi, got);
        err(call->line, "%s", m);
    }
}
