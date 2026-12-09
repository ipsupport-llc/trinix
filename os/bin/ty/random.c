/* random.c - the random module: CPython's MT19937 and integer draws
 * (os/lib/tyrandom.c, docs/TRYTON-LIB.md). The float distributions are
 * compile-time errors: v1 has no floats. */
#include "ty.h"

char *random_names[] = { "seed", "getrandbits", "randrange", "randint", "choice", "shuffle", "sample",
    "random", "uniform", "triangular", "betavariate", "expovariate", "gammavariate", "gauss",
    "lognormvariate", "normalvariate", "vonmisesvariate", "paretovariate", "weibullvariate", 0 };

static int floatfn(char *f)
{
    char *fs[] = { "random", "uniform", "triangular", "betavariate", "expovariate", "gammavariate", "gauss",
        "lognormvariate", "normalvariate", "vonmisesvariate", "paretovariate", "weibullvariate", 0 };
    for (int i = 0; fs[i]; i++) if (!strcmp(f, fs[i])) return 1;
    return 0;
}

static int rargs(Node *n, Op *ops, int lo, int hi, char *f)
{
    int nkw, na = countargs(n->b, &nkw), i = 0;
    if (nkw) err(n->line, "random.%s takes positional arguments in Tryton v1", f);
    nargs(n, f, na, lo, hi);
    for (Node *a = n->b; a; a = a->next) gop(&ops[i++], a, 0);
    return na;
}

Type *random_call(char *f, Node *n, Buf *o)
{
    Op ops[3];
    if (floatfn(f)) err(n->line, "random.%s returns a float, and Tryton v1 has no floats", f);
    if (!strcmp(f, "seed")) {
        int na = rargs(n, ops, 0, 1, f);
        if (na) needint(n, ops[0].t, "random.seed()");
        callf(o, na ? "ty_rseed(%0)" : "ty_rseed0()", ops, na);
        return T_NONE;
    }
    if (!strcmp(f, "getrandbits")) {
        rargs(n, ops, 1, 1, f);
        needint(n, ops[0].t, "random.getrandbits()");
        callf(o, "ty_rbits(%0)", ops, 1);
        return T_INT;
    }
    if (!strcmp(f, "randrange")) {
        int na = rargs(n, ops, 1, 3, f);
        for (int i = 0; i < na; i++) needint(n, ops[i].t, "random.randrange()");
        if (na == 1) callf(o, "ty_rrange1(%0)", ops, 1);
        else if (na == 2) callf(o, "ty_rrange(%0, %1, 1, 0)", ops, 2);
        else callf(o, "ty_rrange(%0, %1, %2, 1)", ops, 3);
        return T_INT;
    }
    if (!strcmp(f, "randint")) {
        rargs(n, ops, 2, 2, f);
        needint(n, ops[0].t, "random.randint()");
        needint(n, ops[1].t, "random.randint()");
        callf(o, "ty_rint(%0, %1)", ops, 2);
        return T_INT;
    }
    if (!strcmp(f, "choice")) {
        rargs(n, ops, 1, 1, f);
        if (ops[0].t->k == TY_STR) { callf(o, "ty_rchoices(%0)", ops, 1); return T_STR; }
        if (ops[0].t->k != TY_LIST) err(n->line, "random.choice() needs a list or str, got %s", tname(ops[0].t));
        unbox_open(o, ops[0].t->e);
        callf(o, "ty_rchoicel(%0)", ops, 1);
        bput(o, ")");
        return ops[0].t->e;
    }
    if (!strcmp(f, "shuffle")) {
        rargs(n, ops, 1, 1, f);
        if (ops[0].t->k != TY_LIST) err(n->line, "random.shuffle() needs a list, got %s", tname(ops[0].t));
        callf(o, "ty_rshuffle(%0)", ops, 1);
        return T_NONE;
    }
    rargs(n, ops, 2, 2, f);
    if (ops[0].t->k != TY_LIST) err(n->line, "random.sample() needs a list, got %s", tname(ops[0].t));
    needint(n, ops[1].t, "random.sample()");
    callf(o, "ty_rsample(%0, %1)", ops, 2);
    return ops[0].t;
}
