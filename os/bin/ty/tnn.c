/* tnn.c - the tnn module of Tryton (docs/TRYTON-TNN.md): the libtnn
 * bindings. The calls become functions of the runtime (os/lib/tylib.c);
 * a Model is a C pointer (TyModel *). */
#include "ty.h"

/* the tnn names: functions, then the type; after "" the functions of
 * language models (os/lib/tylm.c), which `from tnn import *` leaves
 * out, as tnn.py's __all__ does (programs use names like head and
 * logits for their own variables) */
char *tnn_names[] = { "load", "forward", "argmax", "planes", "dense", "requant", "shape", "Model", "",
                      "encode", "piece", "embed", "attn", "mlp", "head", "logit", "sample", "set_logit",
                      "slots", "use_slot", "cdf", "findcdf", "totalfreq", "modelid", 0 };

/* the language-model functions; their result type, or 0 if f is not one */
static Type *lm_call(char *f, Node *n, Op *ops, int na, Buf *o, Type *lt)
{
    static char *fs[] = { "encode", "piece", "embed", "attn", "mlp", "head", "logit", "sample", "set_logit",
                          "slots", "use_slot", "cdf", "findcdf", "totalfreq", "modelid", 0 };
    static int args[] = { 2, 2, 2, 3, 2, 1, 2, 3, 3, 3, 2, 2, 2, 1, 1 };
    static char *calls[] = { "ty_lencode(%0, %1)", "ty_lpiece(%0, %1)", "ty_lembed(%0, %1)",
                             "ty_lattn(%0, %1, %2)", "ty_lmlp(%0, %1)", "ty_lhead(%0)",
                             "ty_llogit(%0, %1)", "ty_lsample(%0, %1, %2)", "ty_lsetlogit(%0, %1, %2)",
                             "ty_lslots(%0, %1, %2)", "ty_luseslot(%0, %1)",
                             "ty_lcdf(%0, %1)", "ty_lfindcdf(%0, %1)", "ty_ltotalfreq(%0)", "ty_lmodelid(%0)" };
    int i = 0;
    while (fs[i] && strcmp(fs[i], f)) i++;
    if (!fs[i]) return 0;
    nargs(n, f, na, args[i], args[i]);
    char *what = xalloc(strlen(f) + 3);
    sprintf(what, "%s()", f);
    need(n, ops[0].t, T_MODEL, what);
    if (i == 0) need(n, ops[1].t, T_STR, what);
    else for (int a = 1; a < args[i]; a++) needint(n, ops[a].t, what);
    callf(o, calls[i], ops, args[i]);
    return i == 0 || i == 11 || i == 12 ? lt : i == 1 ? T_STR :
           i <= 4 || (i >= 8 && i <= 10) ? T_NONE : T_INT;
}

static void needlist(Node *n, Type *t, char *what)
{
    if (t->k != TY_LIST || t->e->k != TY_INT) {
        char *m = xalloc(strlen(what) + 64);
        sprintf(m, "%s needs a list[int], got %%s", what);
        err(n->line, m, tname(t));
    }
}

Type *tnn_call(char *f, Node *n, Buf *o)
{
    if (!strcmp(f, "Model")) err(n->line, "a Model is made by load(path), not Model()%s", "");
    int nkw, na = countargs(n->b, &nkw), i = 0;
    Op ops[3];
    if (nkw) err(n->line, "keyword arguments are not in Tryton v1%s", "");
    if (na > 3) nargs(n, f, na, 0, 3);
    /* which argument is a list[int] (so that [] gets its type) */
    int li = !strcmp(f, "forward") ? 1 : !strcmp(f, "dense") ? 2 :
             (!strcmp(f, "argmax") || !strcmp(f, "planes") || !strcmp(f, "requant")) ? 0 : -1;
    Type *lt = xalloc(sizeof(Type));
    lt->k = TY_LIST;
    lt->e = T_INT;
    for (Node *a = n->b; a; a = a->next, i++) gop(&ops[i], a, i == li ? lt : 0);
    if (!strcmp(f, "load")) {
        nargs(n, f, na, 1, 1);
        need(n, ops[0].t, T_STR, "load()");
        callf(o, "ty_nload(%0)", ops, 1);
        return T_MODEL;
    }
    if (!strcmp(f, "forward")) {
        nargs(n, f, na, 2, 2);
        need(n, ops[0].t, T_MODEL, "forward()");
        needlist(n, ops[1].t, "forward()");
        callf(o, "ty_nforward(%0, %1)", ops, 2);
        return ops[1].t;
    }
    if (!strcmp(f, "argmax")) {
        nargs(n, f, na, 1, 1);
        needlist(n, ops[0].t, "argmax()");
        callf(o, "ty_nargmax(%0)", ops, 1);
        return T_INT;
    }
    if (!strcmp(f, "planes")) {
        nargs(n, f, na, 2, 2);
        needlist(n, ops[0].t, "planes()");
        needint(n, ops[1].t, "planes()");
        callf(o, "ty_nplanes(%0, %1)", ops, 2);
        return ops[0].t;
    }
    if (!strcmp(f, "dense")) {
        nargs(n, f, na, 3, 3);
        need(n, ops[0].t, T_MODEL, "dense()");
        needint(n, ops[1].t, "dense()");
        needlist(n, ops[2].t, "dense()");
        callf(o, "ty_ndense(%0, %1, %2)", ops, 3);
        return ops[2].t;
    }
    if (!strcmp(f, "requant")) {
        nargs(n, f, na, 2, 2);
        needlist(n, ops[0].t, "requant()");
        needint(n, ops[1].t, "requant()");
        callf(o, "ty_nrequant(%0, %1)", ops, 2);
        return ops[0].t;
    }
    Type *rt = lm_call(f, n, ops, na, o, lt);
    if (rt) return rt;
    /* shape */
    nargs(n, f, na, 2, 2);
    need(n, ops[0].t, T_MODEL, "shape()");
    needint(n, ops[1].t, "shape()");
    callf(o, "ty_nshape(%0, %1)", ops, 2);
    return lt;
}

/* m.name, m.levels, m.planes, m.nlayers; ctx, dim, vocab, eos */
Type *tnn_attr(Node *n, Op *ops, Buf *o)
{
    if (!strcmp(n->s, "name")) { callf(o, "ty_nname(%0)", ops, 1); return T_STR; }
    if (!strcmp(n->s, "levels")) { callf(o, "ty_nattr(%0, 0)", ops, 1); return T_INT; }
    if (!strcmp(n->s, "planes")) { callf(o, "ty_nattr(%0, 1)", ops, 1); return T_INT; }
    if (!strcmp(n->s, "nlayers")) { callf(o, "ty_nattr(%0, 2)", ops, 1); return T_INT; }
    if (!strcmp(n->s, "ctx")) { callf(o, "ty_lattr(%0, 0)", ops, 1); return T_INT; }
    if (!strcmp(n->s, "dim")) { callf(o, "ty_lattr(%0, 1)", ops, 1); return T_INT; }
    if (!strcmp(n->s, "vocab")) { callf(o, "ty_lattr(%0, 2)", ops, 1); return T_INT; }
    if (!strcmp(n->s, "eos")) { callf(o, "ty_lattr(%0, 3)", ops, 1); return T_INT; }
    err(n->line, "'Model' object has no attribute '%s' (it has name, levels, planes, nlayers; "
        "a language model also ctx, dim, vocab, eos)", n->s);
    return 0;
}
