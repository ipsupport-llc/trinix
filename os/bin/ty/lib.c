/* lib.c - Tryton's hashlib, json and tryton modules (docs/TRYTON-LIB.md).
 * hashlib's runtime is ports/tls/tyhash.c (libtomcrypt, in libtls.a,
 * which ty links when a program imports hashlib); json's is
 * os/lib/tyjson.c; tryton's own functions (base 27, the byte view) are
 * os/lib/tybytes.c and tyfile.c, ed25519_verify is ports/tls/tyhash.c,
 * with tests/ty/tryton.py for CPython. */
#include "ty.h"

Type t_hash = { TY_HASH, 0 };
Type t_zobj = { TY_ZOBJ, 0 };
int uses_crypto;
int uses_zlib;
Type *call_want;

char *hashlib_names[] = { "sha256", "sha512", "sha1", 0 };
char *json_names[] = { "loads", "dumps", "load", "dump", "JSONDecodeError", 0 };
char *tryton_names[] = { "tsum", "tdot", "tmul", "tmin", "tmax", "tshl", "b27encode", "b27decode", "tbytes_read",
    "tbytes_write", "ed25519_verify", "monotonic_ms", "sleep_ms", 0 };
char *zlib_names[] = { "compress", "decompress", "decompressobj", "error", 0 };

static int args(Node *n, Op *ops, int lo, int hi, char *f)
{
    int nkw, na = countargs(n->b, &nkw), i = 0;
    if (nkw) err(n->line, "%s() takes no keyword arguments in Tryton v1", f);
    nargs(n, f, na, lo, hi);
    for (Node *a = n->b; a; a = a->next) gop(&ops[i++], a, 0);
    return na;
}

/* hashlib.sha256(data=b""), sha512, sha1 */
Type *hash_call(char *f, Node *n, Buf *o)
{
    Op ops[1];
    int alg = !strcmp(f, "sha256") ? 0 : !strcmp(f, "sha512") ? 1 : 2;
    int na = args(n, ops, 0, 1, f);
    Buf *fmt = newbuf();
    bput(fmt, "ty_hnew(");
    bputn(fmt, alg);
    if (na) need(n, ops[0].t, T_BYTES, f);
    bput(fmt, na ? ", %0)" : ", 0)");
    callf(o, bstr(fmt), ops, na);
    return T_HASH;
}

Type *hash_method(Node *n, Op *ops, Buf *o)
{
    char *m = n->a->s;
    if (!strcmp(m, "update")) {
        args(n, ops + 1, 1, 1, m);
        need(n, ops[1].t, T_BYTES, "update()");
        callf(o, "ty_hupdate(%0, %1)", ops, 2);
        return T_NONE;
    }
    if (!strcmp(m, "digest") || !strcmp(m, "hexdigest") || !strcmp(m, "copy")) {
        args(n, ops + 1, 0, 0, m);
        callf(o, m[0] == 'd' ? "ty_hdigest(%0)" : m[0] == 'h' ? "ty_hhex(%0)" : "ty_hcopy(%0)", ops, 1);
        return m[0] == 'd' ? T_BYTES : m[0] == 'h' ? T_STR : T_HASH;
    }
    err(n->line, "a hash has update(), digest(), hexdigest() and copy() in Tryton v1, not %s()", m);
    return 0;
}

Type *hash_attr(Node *n, Op *ops, Buf *o)
{
    if (!strcmp(n->s, "name")) { callf(o, "ty_hname(%0)", ops, 1); return T_STR; }
    if (!strcmp(n->s, "digest_size")) { callf(o, "ty_hsize(%0)", ops, 1); return T_INT; }
    if (!strcmp(n->s, "block_size")) { callf(o, "ty_hblock(%0)", ops, 1); return T_INT; }
    err(n->line, "a hash has name, digest_size and block_size in Tryton v1, not '%s'", n->s);
    return 0;
}

/* zlib.compress(data, level), zlib.decompress(data), zlib.decompressobj():
 * the gzip port's zlib (ports/gzip/tyzlib.c, in libz.a) */
Type *z_call(char *f, Node *n, Buf *o)
{
    Op ops[2];
    if (!strcmp(f, "compress")) {
        int na = args(n, ops, 1, 2, f);
        need(n, ops[0].t, T_BYTES, f);
        if (na == 2) need(n, ops[1].t, T_INT, f);
        callf(o, na == 2 ? "ty_zcomp(%0, %1)" : "ty_zcomp(%0, -1)", ops, na);
        return T_BYTES;
    }
    if (!strcmp(f, "decompress")) {
        args(n, ops, 1, 1, f);
        need(n, ops[0].t, T_BYTES, f);
        callf(o, "ty_zdecomp(%0)", ops, 1);
        return T_BYTES;
    }
    args(n, ops, 0, 0, f);
    bput(o, "ty_znew()");
    return T_ZOBJ;
}

Type *z_method(Node *n, Op *ops, Buf *o)
{
    char *m = n->a->s;
    if (!strcmp(m, "decompress")) {
        args(n, ops + 1, 1, 1, m);
        need(n, ops[1].t, T_BYTES, m);
        callf(o, "ty_zdo(%0, %1)", ops, 2);
        return T_BYTES;
    }
    err(n->line, "a zlib decompressor has decompress() in Tryton v1, not %s()", m);
    return 0;
}

Type *z_attr(Node *n, Op *ops, Buf *o)
{
    if (!strcmp(n->s, "unused_data")) { callf(o, "ty_zunused(%0)", ops, 1); return T_BYTES; }
    if (!strcmp(n->s, "eof")) { callf(o, "ty_zeof(%0)", ops, 1); return T_BOOL; }
    err(n->line, "a zlib decompressor has unused_data and eof in Tryton v1, not '%s'", n->s);
    return 0;
}

/* tryton.f(...): the ternary builtins, base 27, the byte view */
Type *tryton_call(char *f, Node *n, Buf *o)
{
    Op ops[2];
    if (f[0] == 't' && strncmp(f, "tbytes", 6)) return builtin(n, f, o, 0);
    if (!strcmp(f, "monotonic_ms")) {
        args(n, ops, 0, 0, f);
        bput(o, "ty_monotonic_ms()");
        return T_INT;
    }
    if (!strcmp(f, "sleep_ms")) {
        args(n, ops, 1, 1, f);
        need(n, ops[0].t, T_INT, f);
        callf(o, "ty_sleep_ms(%0)", ops, 1);
        return T_NONE;
    }
    if (!strcmp(f, "b27encode")) {
        args(n, ops, 1, 1, f);
        need(n, ops[0].t, T_BYTES, f);
        callf(o, "ty_b27enc(%0)", ops, 1);
        return T_STR;
    }
    if (!strcmp(f, "b27decode")) {
        args(n, ops, 1, 1, f);
        need(n, ops[0].t, T_STR, f);
        callf(o, "ty_b27dec(%0)", ops, 1);
        return T_BYTES;
    }
    if (!strcmp(f, "tbytes_read")) {
        args(n, ops, 1, 1, f);
        need(n, ops[0].t, T_STR, f);
        callf(o, "ty_tbread(%0)", ops, 1);
        return T_BYTES;
    }
    if (!strcmp(f, "ed25519_verify")) {        /* (key, signature, message): the crypto port's */
        Op e3[3];
        args(n, e3, 3, 3, f);
        for (int i = 0; i < 3; i++) need(n, e3[i].t, T_BYTES, f);
        uses_crypto = 1;
        callf(o, "ty_edverify(%0, %1, %2)", e3, 3);
        return T_BOOL;
    }
    args(n, ops, 2, 2, f);
    need(n, ops[0].t, T_STR, f);
    need(n, ops[1].t, T_BYTES, f);
    callf(o, "ty_tbwrite(%0, %1)", ops, 2);
    return T_NONE;
}

/* can json hold values of type t? load: as json.loads gives them back */
static void jsonable(Node *n, Type *t, int load)
{
    if (t->k == TY_INT || t->k == TY_BOOL || t->k == TY_STR) return;
    if (t->k == TY_LIST) { jsonable(n, t->e, load); return; }
    if (t->k == TY_TUPLE && !load) {
        for (int i = 0; i < t->n; i++) jsonable(n, t->el[i], load);
        return;
    }
    if (t->k == TY_DICT && t->n != 1) {
        if (t->key->k != TY_STR && (load || !intlike(t->key)))
            err(n->line, "json: object keys are str (json.loads gives str keys back)%s", "");
        jsonable(n, t->e, load);
        return;
    }
    if (t->k == TY_TUPLE) err(n->line, "json.loads() gives a list, not a tuple: use list[...]%s", "");
    err(n->line, "json cannot hold a %s (Tryton v1: int, bool, str, list, tuple, dict with str keys)", tname(t));
}

static char *dumps_names[] = { "obj", "indent", "sort_keys", "ensure_ascii", "separators", 0 };
static char *dump_names[] = { "obj", "fp", "indent", "sort_keys", "ensure_ascii", "separators", 0 };

static Type *seps_t(void)
{
    Type **el = xalloc(2 * sizeof(Type *));
    el[0] = el[1] = T_STR;
    return mktuple(el, 2);
}

Type *json_call(char *f, Node *n, Buf *o)
{
    Type *want = call_want;
    if (!strcmp(f, "loads") || !strcmp(f, "load")) {
        Op ops[1];
        if (!want) err(n->line, "json.%s() needs the type of its result: write e.g. d: dict[str, int] = json.loads(s)", f);
        jsonable(n, want, 1);
        args(n, ops, 1, 1, f);
        need(n, ops[0].t, f[4] ? T_STR : T_TFILE, f);
        unbox_open(o, want);
        Buf *fmt = newbuf();
        bput(fmt, f[4] ? "ty_jloads(%0, " : "ty_jloads(ty_iotread(%0, -1), ");
        tc_eqonly = 1;
        bput(fmt, tcode(want));
        tc_eqonly = 0;
        bput(fmt, ")");
        callf(o, bstr(fmt), ops, 1);
        bput(o, ")");
        return want;
    }
    /* dumps(obj, ...), dump(obj, fp, ...) */
    int file = !strcmp(f, "dump"), slot[7];
    char **pn = file ? dump_names : dumps_names;
    Op ops[6];
    Type *w[6];
    for (int i = 0; i < 6; i++) w[i] = 0;
    w[file ? 5 : 4] = seps_t();
    int pos = 0;
    for (Node *a = n->b; a; a = a->next) if (a->k != N_KW) pos++;
    if (pos > 1 + file) err(n->line, "json.%s(): the arguments after the value (and fp) are keyword-only, as in CPython", f);
    kwargs(n, f, pn, file ? 2 : 1, ops, slot, w);
    if (slot[0] < 0) err(n->line, "json.%s() needs a value", f);
    Type *t = ops[slot[0]].t;
    jsonable(n, t, 0);
    int b = file;                       /* parameters after fp */
    if (file) need(n, ops[slot[1]].t, T_TFILE, "json.dump() fp");
    if (slot[b + 1] >= 0) needint(n, ops[slot[b + 1]].t, "json indent (an int or None in Tryton v1)");
    if (slot[b + 2] >= 0) needint(n, ops[slot[b + 2]].t, "json sort_keys");
    if (slot[b + 3] >= 0) needint(n, ops[slot[b + 3]].t, "json ensure_ascii");
    if (slot[b + 4] >= 0) need(n, ops[slot[b + 4]].t, seps_t(), "json separators");
    Buf *fmt = newbuf();
    char p[4];
    p[0] = '%'; p[2] = 0;
    if (file) bput(fmt, "ty_iotwrite(%1, ");
    bput(fmt, "ty_jdumps(%b0, ");
    tc_eqonly = 1;
    bput(fmt, tcode(t));
    tc_eqonly = 0;
    p[1] = (char)('0' + b + 1);
    bput(fmt, slot[b + 1] >= 0 ? ", 1, " : ", 0, 0");
    if (slot[b + 1] >= 0) bput(fmt, p);
    p[1] = (char)('0' + b + 2);
    bput(fmt, ", ");
    bput(fmt, slot[b + 2] >= 0 ? p : "0");
    p[1] = (char)('0' + b + 3);
    bput(fmt, ", ");
    bput(fmt, slot[b + 3] >= 0 ? p : "1");
    p[1] = (char)('0' + b + 4);
    bput(fmt, ", ");
    bput(fmt, slot[b + 4] >= 0 ? p : "0");
    bput(fmt, file ? "))" : ")");
    int cnt = 0;
    for (int i = 0; pn[i]; i++) if (slot[i] >= 0) cnt++;
    callf(o, pfmt(bstr(fmt), slot), ops, cnt);
    return file ? T_NONE : T_STR;
}
