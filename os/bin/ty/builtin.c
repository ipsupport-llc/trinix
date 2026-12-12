/* builtin.c - Tryton's builtin functions and the methods of str and
 * list. */
#include "ty.h"


Type *builtin(Node *n, char *f, Buf *o, Type *want)
{
    int nkw, na = countargs(n->b, &nkw);
    Op ops[8];
    if (!strcmp(f, "open")) return io_open(n, o);
    if (!strcmp(f, "enumerate") || !strcmp(f, "zip") || !strcmp(f, "reversed")) return iter_builtin(n, f, o);
    if (nkw) err(n->line, "keyword arguments are not in Tryton v1 (except print's sep and end)%s", "");
    if (!strcmp(f, "any") || !strcmp(f, "all")) {
        nargs(n, f, na, 1, 1);
        if (!genexp(n->b)) err(n->line, "%s() needs a generator expression in Tryton v1", f);
        return comp_call(n->b, o, want, f[0] == 'a' && f[1] == 'n' ? AG_ANY : AG_ALL);
    }
    /* the calls that take a generator expression as their one argument:
     * it is consumed at once, so it lowers to a list comprehension */
    if (na == 1 && genexp(n->b) &&
        (!strcmp(f, "sum") || !strcmp(f, "min") || !strcmp(f, "max") || !strcmp(f, "sorted") || !strcmp(f, "list") || !strcmp(f, "set")))
        n->b->n = C_LIST;
    if (!strcmp(f, "print")) err(n->line, "print() returns None; use it as a statement%s", "");
    if (!strcmp(f, "range")) err(n->line, "range() is only supported as the iterable of a for loop in Tryton v1%s", "");
    if (!strcmp(f, "int") && os_mtime(n, o)) return T_INT;
    int i = 0;
    if (strcmp(f, "min") && strcmp(f, "max")) {
        if (na > 8) nargs(n, f, na, 0, 8);
        for (Node *a = n->b; a; a = a->next) gop(&ops[i++], a, (!strcmp(f, "sorted") || !strcmp(f, "sum")) ? want : 0);
    }
    if (!strcmp(f, "dict") || !strcmp(f, "set") ||
        ((!strcmp(f, "len") || !strcmp(f, "list") || !strcmp(f, "sorted") || !strcmp(f, "sum")) && na == 1 && isdict(ops[0].t)))
        return dict_builtin(n, f, ops, na, o, want);
    if (!strcmp(f, "len")) {
        nargs(n, f, na, 1, 1);
        if (ops[0].t->k == TY_STR) callf(o, "ty_slen(%0)", ops, 1);
        else if (ops[0].t->k == TY_LIST || ops[0].t->k == TY_TUPLE) callf(o, "ty_llen(%0)", ops, 1);
        else if (ops[0].t->k == TY_BYTES) callf(o, "ty_blen(%0)", ops, 1);
        else err(n->line, "object of type '%s' has no len()", tname(ops[0].t));
        return T_INT;
    }
    if (!strcmp(f, "str") || !strcmp(f, "repr")) {
        nargs(n, f, na, f[0] == 's' ? 0 : 1, 1);
        if (!na) { bput(o, "\"\""); return T_STR; }
        if (f[0] == 's' && ops[0].t->k == TY_STR) { callf(o, "%0", ops, 1); return T_STR; }
        callf(o, f[0] == 's' ? "ty_str(%b0, %t0)" : "ty_repr(%b0, %t0)", ops, 1);
        return T_STR;
    }
    if (!strcmp(f, "format")) {
        nargs(n, f, na, 1, 2);
        need(n, ops[0].t, T_STR, f);
        if (na == 2) {
            need(n, ops[1].t, T_STR, f);
            callf(o, "ty_sformat(%0, %1)", ops, 2);
        } else callf(o, "%0", ops, 1);
        return T_STR;
    }
    if (!strcmp(f, "int")) {
        nargs(n, f, na, 0, 1);
        if (!na) { bput(o, "0"); return T_INT; }
        if (ops[0].t->k == TY_STR) callf(o, "ty_int(%0)", ops, 1);
        else if (intlike(ops[0].t)) callf(o, "%0", ops, 1);
        else err(n->line, "int() of a %s", tname(ops[0].t));
        return T_INT;
    }
    if (!strcmp(f, "bool")) {
        nargs(n, f, na, 0, 1);
        if (!na) { bput(o, "0"); return T_BOOL; }
        truth(o, bstr(ops[0].b), ops[0].t);
        return T_BOOL;
    }
    if (!strcmp(f, "bytes")) {
        nargs(n, f, na, 0, 2);
        if (!na) { bput(o, "ty_bnew(0)"); return T_BYTES; }
        Type *t = ops[0].t;
        if (na == 2) {
            if (t->k != TY_STR || ops[1].t->k != TY_STR) err(n->line, "bytes(s, encoding) needs two str%s", "");
            callf(o, "ty_sencode(%0, %1)", ops, 2);
        } else if (t->k == TY_LIST && intlike(t->e)) callf(o, "ty_bfromlist(%0)", ops, 1);
        else if (intlike(t)) callf(o, "ty_bzeros(%0)", ops, 1);
        else if (t->k == TY_BYTES) callf(o, "%0", ops, 1);
        else if (t->k == TY_STR) err(n->line, "bytes() of a str needs an encoding: s.encode() or bytes(s, \"utf-8\")%s", "");
        else err(n->line, "bytes() of a %s", tname(t));
        return T_BYTES;
    }
    if (!strcmp(f, "list")) {
        nargs(n, f, na, 0, 1);
        if (!na) {
            if (!want || want->k != TY_LIST) err(n->line, "an empty list needs a type: write e.g. xs: list[int] = []%s", "");
            bput(o, "ty_lnew(0)");
            return want;
        }
        Type *t = ops[0].t;
        if (t->k == TY_STR) { callf(o, "ty_slist(%0)", ops, 1); return mklist(T_STR); }
        if (t->k == TY_BYTES) { callf(o, "ty_btolist(%0)", ops, 1); return mklist(T_INT); }
        if (t->k == TY_LIST) { callf(o, "ty_lslice(%0, 0, 0, 1, 0)", ops, 1); return t; }
        if (t->k == TY_ITER) { callf(o, "ty_itlist(%0)", ops, 1); return mklist(t->e); }
        err(n->line, "list() of a %s is not in Tryton v1", tname(t));
    }
    if (!strcmp(f, "type")) err(n->line, "type() is only supported as type(e).__name__ for an exception in Tryton v1%s", "");
    if (!strcmp(f, "abs")) {
        nargs(n, f, na, 1, 1);
        needint(n, ops[0].t, "abs()");
        callf(o, "ty_abs(%0)", ops, 1);
        return T_INT;
    }
    if (!strcmp(f, "input")) {
        nargs(n, f, na, 0, 1);
        if (!na) { bput(o, "ty_input(\"\")"); return T_STR; }
        need(n, ops[0].t, T_STR, "input()");
        callf(o, "ty_input(%0)", ops, 1);
        return T_STR;
    }
    if (!strcmp(f, "ord")) {
        nargs(n, f, na, 1, 1);
        need(n, ops[0].t, T_STR, "ord()");
        callf(o, "ty_ord(%0)", ops, 1);
        return T_INT;
    }
    if (!strcmp(f, "chr")) {
        nargs(n, f, na, 1, 1);
        needint(n, ops[0].t, "chr()");
        callf(o, "ty_chr(%0)", ops, 1);
        return T_STR;
    }
    if (!strcmp(f, "sum")) {
        nargs(n, f, na, 1, 1);
        if (ops[0].t->k == TY_ITER) {
            if (!intlike(ops[0].t->e)) err(n->line, "sum() needs ints%s", "");
            callf(o, "ty_isum(%0)", ops, 1);
            return T_INT;
        }
        if (ops[0].t->k != TY_LIST || !intlike(ops[0].t->e)) err(n->line, "sum() needs a list of ints%s", "");
        callf(o, "ty_lsum(%0)", ops, 1);
        return T_INT;
    }
    if (!strcmp(f, "sorted")) {
        nargs(n, f, na, 1, 1);
        if (ops[0].t->k == TY_ITER) {
            if (!ordered(ops[0].t->e)) err(n->line, "sorted(): %s elements cannot be ordered", tname(ops[0].t->e));
            callf(o, "ty_isorted(%0, %e0)", ops, 1);
            return mklist(ops[0].t->e);
        }
        if (ops[0].t->k != TY_LIST) err(n->line, "sorted() needs a list%s", "");
        if (!ordered(ops[0].t->e)) err(n->line, "sorted(): %s elements cannot be ordered", tname(ops[0].t->e));
        callf(o, "ty_lsorted(%0, %e0)", ops, 1);
        return ops[0].t;
    }
    if (!strcmp(f, "min") || !strcmp(f, "max")) {
        int mx = f[1] == 'a';
        if (na < 1) nargs(n, f, na, 1, 99);
        if (na == 1) {
            gop(&ops[0], n->b, 0);
            if (ops[0].t->k != TY_LIST && ops[0].t->k != TY_ITER) err(n->line, "%s() of one argument needs a list or an iterator", f);
            if (!ordered(ops[0].t->e)) err(n->line, "%s(): these elements cannot be ordered", f);
            unbox_open(o, ops[0].t->e);
            if (ops[0].t->k == TY_ITER) callf(o, mx ? "ty_iext(%0, 1, %e0)" : "ty_iext(%0, 0, %e0)", ops, 1);
            else callf(o, mx ? "ty_lext(%0, 1, %e0)" : "ty_lext(%0, 0, %e0)", ops, 1);
            bput(o, ")");
            return ops[0].t->e;
        }
        /* min(a, b, c) = ty_minmax(ty_minmax(a, b), c): operands in temporaries if needed */
        int cnt = na;
        Op *all = xalloc(cnt * sizeof(Op));
        i = 0;
        for (Node *a = n->b; a; a = a->next) gop(&all[i++], a, 0);
        for (i = 1; i < cnt; i++) if (!teq(all[i].t, all[0].t)) err(n->line, "%s() arguments of different types", f);
        if (all[0].t->k == TY_LIST) err(n->line, "%s() of lists is not in Tryton v1", f);
        if (!ordered(all[0].t)) err(n->line, "%s(): these values cannot be ordered", f);
        Buf *pre = newbuf();
        hoist(all, cnt, pre);
        Type *t = all[0].t;
        bput(o, "(");
        bput(o, bstr(pre));
        Buf *acc = newbuf();
        boxed(acc, &all[0]);
        for (i = 1; i < cnt; i++) {
            Buf *nb = newbuf();
            bput(nb, "ty_minmax(");
            bput(nb, bstr(acc));
            bput(nb, ", ");
            boxed(nb, &all[i]);
            bput(nb, ", ");
            bput(nb, tcode(t));
            bput(nb, mx ? ", 1)" : ", 0)");
            acc = nb;
        }
        unbox_open(o, t);
        bput(o, bstr(acc));
        bput(o, "))");
        return t;
    }
    /* ternary builtins */
    if (!strcmp(f, "tsum")) {
        nargs(n, f, na, 1, 1);
        needint(n, ops[0].t, "tsum()");
        callf(o, "ty_tsum(%0)", ops, 1);
        return T_INT;
    }
    if (!strcmp(f, "tdot") || !strcmp(f, "tmul") || !strcmp(f, "tmin") || !strcmp(f, "tmax") || !strcmp(f, "tshl")) {
        nargs(n, f, na, 2, 2);
        needint(n, ops[0].t, f);
        needint(n, ops[1].t, f);
        Buf *fmt = newbuf();
        bput(fmt, "ty_");
        bput(fmt, f);
        bput(fmt, "(%0, %1)");
        callf(o, bstr(fmt), ops, 2);
        return T_INT;
    }
    err(n->line, "name '%s' is not defined", f);
    return 0;
}

/* the methods of bytes; ops[0] is the object, then the arguments */
static Type *bytes_method(Node *n, char *m, Op *ops, int na, Buf *o)
{
    for (int i = 1; i <= na; i++)
        if (strcmp(m, "decode") && strcmp(m, "join") && !(i == 2 && !strcmp(m, "split")) && ops[i].t->k != TY_BYTES)
            err(n->line, "bytes.%s() needs bytes arguments in Tryton v1", m);
    if (!strcmp(m, "decode")) {
        nargs(n, m, na, 0, 2);
        for (int i = 1; i <= na; i++) need(n, ops[i].t, T_STR, "decode()");
        if (na == 2) callf(o, "ty_bdecode2(%0, %1, %2)", ops, 3);
        else if (na) callf(o, "ty_bdecode(%0, %1)", ops, 2);
        else callf(o, "ty_bdecode(%0, \"utf-8\")", ops, 1);
        return T_STR;
    }
    if (!strcmp(m, "hex")) { nargs(n, m, na, 0, 0); callf(o, "ty_bhex(%0)", ops, 1); return T_STR; }
    if (!strcmp(m, "find") || !strcmp(m, "index")) {
        nargs(n, m, na, 1, 1);
        callf(o, m[0] == 'f' ? "ty_bfind(%0, %1, 0)" : "ty_bfind(%0, %1, 1)", ops, 2);
        return T_INT;
    }
    if (!strcmp(m, "count")) { nargs(n, m, na, 1, 1); callf(o, "ty_bcount(%0, %1)", ops, 2); return T_INT; }
    if (!strcmp(m, "split")) {
        nargs(n, m, na, 0, 2);
        if (na == 2) { need(n, ops[2].t, T_INT, "split()"); callf(o, "ty_bsplitn(%0, %1, %2)", ops, 3); }
        else if (na) callf(o, "ty_bsplit(%0, %1)", ops, 2);
        else callf(o, "ty_bsplit(%0, 0)", ops, 1);
        return mklist(T_BYTES);
    }
    if (!strcmp(m, "join")) {
        nargs(n, m, na, 1, 1);
        if (ops[1].t->k != TY_LIST || ops[1].t->e->k != TY_BYTES) err(n->line, "bytes.join() needs a list[bytes]%s", "");
        callf(o, "ty_bjoin(%0, %1)", ops, 2);
        return T_BYTES;
    }
    if (!strcmp(m, "strip") || !strcmp(m, "lstrip") || !strcmp(m, "rstrip")) {
        nargs(n, m, na, 0, 0);
        callf(o, m[0] == 's' ? "ty_bstrip(%0, 3)" : m[0] == 'l' ? "ty_bstrip(%0, 1)" : "ty_bstrip(%0, 2)", ops, 1);
        return T_BYTES;
    }
    if (!strcmp(m, "upper") || !strcmp(m, "lower")) {
        nargs(n, m, na, 0, 0);
        callf(o, m[0] == 'u' ? "ty_bcase(%0, 1)" : "ty_bcase(%0, 0)", ops, 1);
        return T_BYTES;
    }
    if (!strcmp(m, "replace")) { nargs(n, m, na, 2, 2); callf(o, "ty_breplace(%0, %1, %2)", ops, 3); return T_BYTES; }
    if (!strcmp(m, "startswith") || !strcmp(m, "endswith")) {
        nargs(n, m, na, 1, 1);
        callf(o, m[0] == 's' ? "ty_bstarts(%0, %1)" : "ty_bends(%0, %1)", ops, 2);
        return T_BOOL;
    }
    if (!strcmp(m, "isdigit") || !strcmp(m, "isalpha") || !strcmp(m, "isspace")) {
        nargs(n, m, na, 0, 0);
        callf(o, m[2] == 'd' ? "ty_bis(%0, 0)" : m[2] == 'a' ? "ty_bis(%0, 1)" : "ty_bis(%0, 2)", ops, 1);
        return T_BOOL;
    }
    err(n->line, "bytes has no method '%s' in Tryton v1", m);
    return 0;
}

Type *method(Node *n, Buf *o, Type *want)
{
    Node *obj = n->a->a;
    char *m = n->a->s;
    int nkw, na = countargs(n->b, &nkw);
    Op ops[4];
    Type *mt = mod_method(n, o);
    if (mt) return mt;
    if (na + nkw > 3) err(n->line, "too many arguments to %s()", m);
    gop(&ops[0], obj, 0);
    Type *t = ops[0].t;
    call_want = want;                   /* compiling obj may have changed it (fetchone) */
    if (netobj(t)) return net_method(n, &ops[0], o);    /* sockets, files, responses, ssl */
    if (isdict(t)) return dict_method(n, ops, o);
    if (nkw) err(n->line, "keyword arguments are not in Tryton v1%s", "");
    if (t->k == TY_STR && !strcmp(m, "join") && na == 1 && genexp(n->b))
        n->b->n = C_LIST;             /* join() consumes it at once: lower it to a list */
    int i = 1;
    for (Node *a = n->b; a; a = a->next, i++) {
        Type *w = 0;
        if (t->k == TY_LIST && (!strcmp(m, "append") || !strcmp(m, "index") || (!strcmp(m, "insert") && i == 2))) w = t->e;
        if (t->k == TY_LIST && !strcmp(m, "extend")) w = t;
        gop(&ops[i], a, w);
    }
    if (t->k == TY_LIST) {
        Type *e = t->e;
        if (!strcmp(m, "append")) {
            nargs(n, m, na, 1, 1);
            need(n, ops[1].t, e, "append()");
            callf(o, "ty_lappend(%0, %b1)", ops, 2);
            return T_NONE;
        }
        if (!strcmp(m, "extend")) {
            nargs(n, m, na, 1, 1);
            need(n, ops[1].t, t, "extend()");
            callf(o, "ty_lextend(%0, %1)", ops, 2);
            return T_NONE;
        }
        if (!strcmp(m, "pop")) {
            nargs(n, m, na, 0, 1);
            unbox_open(o, e);
            if (na) { needint(n, ops[1].t, "pop()"); callf(o, "ty_lpop(%0, %1, 1)", ops, 2); }
            else callf(o, "ty_lpop(%0, 0, 0)", ops, 1);
            bput(o, ")");
            return e;
        }
        if (!strcmp(m, "insert")) {
            nargs(n, m, na, 2, 2);
            needint(n, ops[1].t, "insert()");
            need(n, ops[2].t, e, "insert()");
            callf(o, "ty_linsert(%0, %1, %b2)", ops, 3);
            return T_NONE;
        }
        if (!strcmp(m, "index")) {
            nargs(n, m, na, 1, 1);
            need(n, ops[1].t, e, "index()");
            callf(o, "ty_lindex(%0, %b1, %e0)", ops, 2);
            return T_INT;
        }
        if (!strcmp(m, "reverse")) { nargs(n, m, na, 0, 0); callf(o, "ty_lreverse(%0)", ops, 1); return T_NONE; }
        if (!strcmp(m, "sort")) {
            nargs(n, m, na, 0, 0);
            if (!ordered(e)) err(n->line, "sort(): %s elements cannot be ordered", tname(e));
            callf(o, "ty_lsort(%0, %e0)", ops, 1);
            return T_NONE;
        }
        if (!strcmp(m, "copy")) { nargs(n, m, na, 0, 0); callf(o, "ty_lslice(%0, 0, 0, 1, 0)", ops, 1); return t; }
        err(n->line, "list has no method '%s' in Tryton v1", m);
    }
    if (t->k == TY_BYTES) return bytes_method(n, m, ops, na, o);
    if (t->k == TY_STR) {
        if (!strcmp(m, "format")) {
            for (int i = 1; i <= na; i++) need(n, ops[i].t, T_STR, m);
            Buf *fmt = newbuf();
            bput(fmt, "ty_sfields(%0, ty_lit(");
            bputn(fmt, na);
            for (int i = 1; i <= na; i++) {
                bput(fmt, ", %b");
                bputn(fmt, i);
            }
            bput(fmt, "))");
            callf(o, bstr(fmt), ops, na + 1);
            return T_STR;
        }
        if (!strcmp(m, "encode")) {
            nargs(n, m, na, 0, 2);
            for (int i = 1; i <= na; i++) need(n, ops[i].t, T_STR, "encode()");
            if (na == 2) callf(o, "ty_sencode2(%0, %1, %2)", ops, 3);
            else if (na) callf(o, "ty_sencode(%0, %1)", ops, 2);
            else callf(o, "ty_sencode(%0, \"utf-8\")", ops, 1);
            return T_BYTES;
        }
        if (!strcmp(m, "find") || !strcmp(m, "index") || !strcmp(m, "count")) {
            nargs(n, m, na, 1, 3);
            need(n, ops[1].t, T_STR, m);
            for (int i = 2; i <= na; i++) needint(n, ops[i].t, m);
            Buf *fmt = newbuf();
            bput(fmt, "ty_ssearch(%0, %1, ");
            bput(fmt, na >= 2 ? "%2, " : "0, ");
            bput(fmt, na == 3 ? "%3, " : "0, ");
            bputn(fmt, na == 3 ? 3 : na - 1);
            bput(fmt, ", ");
            bputn(fmt, m[0] == 'f' ? 0 : m[0] == 'i' ? 1 : 2);
            bput(fmt, ")");
            callf(o, bstr(fmt), ops, na + 1);
            return T_INT;
        }
        if (!strcmp(m, "join")) {
            nargs(n, m, na, 1, 1);
            if (ops[1].t->k != TY_LIST || ops[1].t->e->k != TY_STR) err(n->line, "join() needs a list[str]%s", "");
            callf(o, "ty_sjoin(%0, %1)", ops, 2);
            return T_STR;
        }
        if (!strcmp(m, "split")) {
            nargs(n, m, na, 0, 2);
            if (na == 2) {                       /* split(sep, maxsplit) */
                need(n, ops[1].t, T_STR, "split()");
                need(n, ops[2].t, T_INT, "split()");
                callf(o, "ty_ssplitn(%0, %1, %2)", ops, 3);
            } else if (na) { need(n, ops[1].t, T_STR, "split()"); callf(o, "ty_ssplit(%0, %1)", ops, 2); }
            else callf(o, "ty_ssplit(%0, 0)", ops, 1);
            return mklist(T_STR);
        }
        if (!strcmp(m, "strip") || !strcmp(m, "lstrip") || !strcmp(m, "rstrip")) {
            nargs(n, m, na, 0, 0);
            callf(o, m[0] == 's' ? "ty_sstrip(%0, 3)" : m[0] == 'l' ? "ty_sstrip(%0, 1)" : "ty_sstrip(%0, 2)", ops, 1);
            return T_STR;
        }
        if (!strcmp(m, "upper") || !strcmp(m, "lower")) {
            nargs(n, m, na, 0, 0);
            callf(o, m[0] == 'u' ? "ty_scase(%0, 1)" : "ty_scase(%0, 0)", ops, 1);
            return T_STR;
        }
        if (!strcmp(m, "startswith") || !strcmp(m, "endswith")) {
            nargs(n, m, na, 1, 1);
            need(n, ops[1].t, T_STR, m);
            callf(o, m[0] == 's' ? "ty_sstarts(%0, %1)" : "ty_sends(%0, %1)", ops, 2);
            return T_BOOL;
        }
        if (!strcmp(m, "replace")) {
            nargs(n, m, na, 2, 2);
            need(n, ops[1].t, T_STR, m);
            need(n, ops[2].t, T_STR, m);
            callf(o, "ty_sreplace(%0, %1, %2)", ops, 3);
            return T_STR;
        }
        if (!strcmp(m, "isdigit") || !strcmp(m, "isalpha") || !strcmp(m, "isspace")) {
            nargs(n, m, na, 0, 0);
            callf(o, m[2] == 'd' ? "ty_sis(%0, 0)" : m[2] == 'a' ? "ty_sis(%0, 1)" : "ty_sis(%0, 2)", ops, 1);
            return T_BOOL;
        }
        if (!strcmp(m, "ljust") || !strcmp(m, "rjust") || !strcmp(m, "center")) {
            nargs(n, m, na, 1, 2);
            needint(n, ops[1].t, m);
            if (na == 2) need(n, ops[2].t, T_STR, m);
            Buf *fmt = newbuf();
            bput(fmt, "ty_sjustify(%0, %1, ");
            bput(fmt, na == 2 ? "%2" : "\" \"");
            bput(fmt, ", ");
            bputn(fmt, m[0] == 'l' ? 0 : m[0] == 'r' ? 1 : 2);
            bput(fmt, ")");
            callf(o, bstr(fmt), ops, na + 1);
            return T_STR;
        }
        if (!strcmp(m, "zfill")) {
            nargs(n, m, na, 1, 1);
            needint(n, ops[1].t, m);
            callf(o, "ty_szfill(%0, %1)", ops, 2);
            return T_STR;
        }
        if (!strcmp(m, "title") || !strcmp(m, "capitalize") || !strcmp(m, "swapcase")) {
            nargs(n, m, na, 0, 0);
            callf(o, m[0] == 't' ? "ty_stitle(%0)" : m[0] == 'c' ? "ty_scapitalize(%0)" : "ty_sswapcase(%0)", ops, 1);
            return T_STR;
        }
        if (!strcmp(m, "isupper") || !strcmp(m, "islower") || !strcmp(m, "isalnum")) {
            nargs(n, m, na, 0, 0);
            callf(o, m[2] == 'u' ? "ty_siscase(%0, 3)" : m[2] == 'l' ? "ty_siscase(%0, 4)" : "ty_siscase(%0, 5)", ops, 1);
            return T_BOOL;
        }
        if (!strcmp(m, "partition") || !strcmp(m, "rpartition")) {
            nargs(n, m, na, 1, 1);
            need(n, ops[1].t, T_STR, m);
            callf(o, m[0] == 'p' ? "ty_spartition(%0, %1, 0)" : "ty_spartition(%0, %1, 1)", ops, 2);
            Type **el = xalloc(3 * sizeof(Type *));
            el[0] = el[1] = el[2] = T_STR;
            return mktuple(el, 3);
        }
        if (!strcmp(m, "splitlines")) {
            nargs(n, m, na, 0, 1);
            if (na) needint(n, ops[1].t, m);
            callf(o, na ? "ty_ssplitlines(%0, %1)" : "ty_ssplitlines(%0, 0)", ops, na + 1);
            return mklist(T_STR);
        }
        if (!strcmp(m, "removeprefix") || !strcmp(m, "removesuffix")) {
            nargs(n, m, na, 1, 1);
            need(n, ops[1].t, T_STR, m);
            callf(o, m[6] == 'p' ? "ty_sremoveprefix(%0, %1)" : "ty_sremovesuffix(%0, %1)", ops, 2);
            return T_STR;
        }
        err(n->line, "str has no method '%s' in Tryton v1", m);
    }
    err(n->line, "%s has no methods", tname(t));
    return 0;
}
