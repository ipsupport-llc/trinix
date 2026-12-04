/* io.c - open(), the files of socket.makefile() and the responses of
 * urllib.request.urlopen (docs/TRYTON-NET.md, TRYTON-LIB.md); the
 * runtime is os/lib/tyfile.c, tyio.c and tyhttp.c. A file in "rb", "wb" or "rwb" mode
 * is a BinaryIO (bytes), in "r", "w" or "rw" a TextIO (str); the mode
 * must be a literal so the type is known. */
#include "ty.h"

/* kwargs() for a method: the arguments go to ops[1..], ops[0] is the
 * object */
static void mkwargs(Node *n, char *f, char **pn, int lo, Op *ops, int *slot)
{
    kwargs(n, f, pn, lo, ops + 1, slot, 0);
    for (int i = 0; pn[i]; i++) if (slot[i] >= 0) slot[i]++;
}

static char *mf_names[] = { "mode", 0 };

/* sock.makefile(mode) */
Type *io_makefile(Node *n, Op *ops, Buf *o)
{
    int slot[2];
    char *mode = "r";
    long r = 0, w = 0, b = 0;
    for (Node *a = n->b; a; a = a->next) {
        Node *v = a->k == N_KW ? a->a : a;
        if (v->k != N_STR) err(n->line, "makefile(): the mode must be a string literal in Tryton v1%s", "");
    }
    mkwargs(n, "makefile", mf_names, 0, ops, slot);
    if (slot[0] >= 0) mode = ops[slot[0]].n->s;
    for (char *p = mode; *p; p++) {
        if (*p == 'r') r = 1;
        else if (*p == 'w') w = 1;
        else if (*p == 'b') b = 1;
        else err(n->line, "makefile(): invalid mode '%s' (only r, w, b allowed)", mode);
    }
    if (!r && !w) r = 1;
    Buf *f = newbuf();
    bput(f, "ty_makefile(%0, ");
    bputn(f, r * 1 + w * 2 + (b ? 0 : 4));
    bput(f, ")");
    callf(o, bstr(f), ops, 1);
    return b ? T_FILE : T_TFILE;
}

static void none(Node *n, char *m) { if (n->b) err(n->line, "%s() takes no arguments here in Tryton v1", m); }

/* read(), read(n), read(-1) */
static int readn(Node *n, Op *ops, char *m)
{
    int nkw, na = countargs(n->b, &nkw);
    if (nkw) err(n->line, "keyword arguments are not in Tryton v1%s", "");
    nargs(n, m, na, 0, 1);
    if (!na) return 0;
    if (n->b->k == N_NONE) return 0;
    gop(&ops[1], n->b, 0);
    needint(n, ops[1].t, m);
    return 1;
}

static Type *file_method(Node *n, Op *ops, Buf *o, int text)
{
    char *m = n->a->s;
    if (!strcmp(m, "read")) {
        int k = readn(n, ops, m);
        if (k) callf(o, text ? "ty_iotread(%0, %1)" : "ty_ioread(%0, %1)", ops, 2);
        else callf(o, text ? "ty_iotread(%0, -1)" : "ty_ioread(%0, -1)", ops, 1);
        return text ? T_STR : T_BYTES;
    }
    if (!strcmp(m, "readline")) {
        none(n, m);
        callf(o, text ? "ty_iotreadline(%0)" : "ty_ioreadline(%0)", ops, 1);
        return text ? T_STR : T_BYTES;
    }
    if (!strcmp(m, "write")) {
        int nkw, na = countargs(n->b, &nkw);
        if (nkw) err(n->line, "keyword arguments are not in Tryton v1%s", "");
        nargs(n, m, na, 1, 1);
        gop(&ops[1], n->b, 0);
        need(n, ops[1].t, text ? T_STR : T_BYTES, "write()");
        callf(o, text ? "ty_iotwrite(%0, %1)" : "ty_iowrite(%0, %1)", ops, 2);
        return T_INT;
    }
    if (!strcmp(m, "flush") || !strcmp(m, "close")) {
        none(n, m);
        callf(o, m[0] == 'f' ? "ty_ioflush(%0)" : "ty_ioclose(%0)", ops, 1);
        return T_NONE;
    }
    if (!strcmp(m, "readlines")) {
        none(n, m);
        callf(o, "ty_ioreadlines(%0)", ops, 1);
        return mklist(text ? T_STR : T_BYTES);
    }
    err(n->line, "a file has read(), readline(), readlines(), write(), flush() and close() in Tryton v1, not %s()", m);
    return 0;
}

static char *open_names[] = { "file", "mode", "encoding", 0 };

/* open(file, mode="r", encoding=None): the mode is a literal, so the
 * type is known (TextIO or BinaryIO); os/lib/tyfile.c */
Type *io_open(Node *n, Buf *o)
{
    Op ops[3];
    int slot[4];
    char *mode = "r";
    int r = 0, w = 0, a = 0, b = 0;
    int pos = 0;
    for (Node *a = n->b; a; a = a->next) if (a->k != N_KW) pos++;
    if (pos > 2) err(n->line, "open(): give encoding by keyword (the third positional is buffering, not in Tryton v1)%s", "");
    kwargs(n, "open", open_names, 1, ops, slot, 0);
    if (slot[0] < 0) err(n->line, "open() needs a path%s", "");
    need(n, ops[slot[0]].t, T_STR, "open()");
    if (slot[1] >= 0) {
        if (ops[slot[1]].n->k != N_STR) err(n->line, "open(): the mode must be a string literal in Tryton v1%s", "");
        mode = ops[slot[1]].n->s;
    }
    for (char *p = mode; *p; p++) {
        if (*p == 'r') r++;
        else if (*p == 'w') w++;
        else if (*p == 'a') a++;
        else if (*p == 'b') b++;
        else if (*p != 't') err(n->line, "open(): mode '%s' is not in Tryton v1 (r, w, a, with b or t)", mode);
    }
    if (r + w + a != 1 || b > 1 || (b && strchr(mode, 't'))) err(n->line, "open(): invalid mode '%s'", mode);
    if (slot[2] >= 0) {
        Node *e = ops[slot[2]].n;
        if (b) err(n->line, "open(): binary mode doesn't take an encoding argument%s", "");
        if (e->k != N_STR || (strcmp(e->s, "utf-8") && strcmp(e->s, "utf8") && strcmp(e->s, "UTF-8")))
            err(n->line, "open(): Tryton v1 has the encoding \"utf-8\" only%s", "");
    }
    Buf *f = newbuf();
    bput(f, "ty_open(%0, \"");
    bput(f, r ? "r" : w ? "w" : "a");
    bput(f, "\", ");
    bputn(f, (r ? 1 : 2) + (b ? 0 : 4));
    bput(f, ")");
    callf(o, pfmt(bstr(f), slot), ops, 1 + (slot[1] >= 0) + (slot[2] >= 0));
    return b ? T_FILE : T_TFILE;
}

static char *gh_names[] = { "name", "default", 0 };

static Type *resp_method(Node *n, Op *ops, Buf *o)
{
    char *m = n->a->s;
    if (!strcmp(m, "read")) {
        if (readn(n, ops, m)) callf(o, "ty_rread(%0, %1)", ops, 2);
        else callf(o, "ty_rread(%0, -1)", ops, 1);
        return T_BYTES;
    }
    if (!strcmp(m, "readline")) { none(n, m); callf(o, "ty_rreadline(%0)", ops, 1); return T_BYTES; }
    if (!strcmp(m, "getcode")) { none(n, m); callf(o, "ty_rstatus(%0)", ops, 1); return T_INT; }
    if (!strcmp(m, "close")) { none(n, m); callf(o, "ty_rclose(%0)", ops, 1); return T_NONE; }
    if (!strcmp(m, "getheader")) {
        int slot[3];
        mkwargs(n, m, gh_names, 1, ops, slot);
        need(n, ops[slot[0]].t, T_STR, "getheader()");
        if (slot[1] < 0) callf(o, pfmt("ty_rheader(%o, %0, 0)", slot), ops, 2);
        else {
            need(n, ops[slot[1]].t, T_STR, "getheader() default (Tryton v1 has no None)");
            callf(o, pfmt("ty_rheader(%o, %0, %1)", slot), ops, 3);
        }
        return T_STR;
    }
    err(n->line, "a response has read(), readline(), getheader(), getcode() and close() in Tryton v1, not %s()", m);
    return 0;
}

Type *io_method(Node *n, Op *ops, Buf *o)
{
    int k = ops[0].t->k;
    if (k == TY_FILE || k == TY_TFILE) return file_method(n, ops, o, k == TY_TFILE);
    if (k == TY_RESP) return resp_method(n, ops, o);
    if (k == TY_CTX) return ssl_method(n, ops, o);
    if (k == TY_PROC) return proc_method(n, ops, o);
    if (k == TY_HASH) return hash_method(n, ops, o);
    if (k == TY_QCON || k == TY_QCUR) return sql_method(n, ops, o);
    if (k == TY_ZOBJ) return z_method(n, ops, o);
    err(n->line, "%s has no methods in Tryton v1", tname(ops[0].t));
    return 0;
}

static char *uo_names[] = { "url", "data", "timeout", "context", 0 };

/* urllib.request.urlopen(url, timeout=None, context=None) */
Type *io_urlopen(Node *n, Buf *o)
{
    Op ops[4];
    int slot[5];
    kwargs(n, "urlopen", uo_names, 1, ops, slot, 0);
    need(n, ops[slot[0]].t, T_STR, "urlopen()");
    if (slot[1] != -1 && slot[1] != -2) err(n->line, "urlopen(): Tryton v1 has GET only (no data)%s", "");
    if (slot[2] >= 0) needint(n, ops[slot[2]].t, "urlopen() timeout (whole seconds or None in Tryton v1)");
    if (slot[3] >= 0) need(n, ops[slot[3]].t, T_CTX, "urlopen() context");
    Buf *f = newbuf();
    int cnt = 0;
    for (int i = 0; i < 4; i++) if (slot[i] >= 0) cnt++;
    bput(f, "ty_urlopen(%0, ");
    bput(f, slot[2] >= 0 ? "%2" : "-1");
    bput(f, ", ");
    bput(f, slot[3] >= 0 ? "%3" : "0");
    bput(f, ")");
    callf(o, pfmt(bstr(f), slot), ops, cnt);
    return T_RESP;
}

int io_iterable(Type *t) { return t->k == TY_FILE || t->k == TY_TFILE || t->k == TY_RESP; }

char *io_next(Type *t)
{
    return t->k == TY_FILE ? "ty_ioreadline(" : t->k == TY_TFILE ? "ty_iotreadline(" : "ty_rreadline(";
}
