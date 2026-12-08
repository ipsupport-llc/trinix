/* init.c - initializers for trc.
 *
 * An initializer is parsed into a flat list of items (offset within the
 * object, type, expression or string). For global and static objects
 * the items are evaluated here and the back end writes the data
 * (be_data); for locals the back end zeroes and stores (be_local_init).
 * Supports nested braces, brace elision, designators (.member = and
 * [index] =), unsized arrays and compound literals ((type){...}).
 */
#include "trc.h"

struct ilist {
    struct item *v;
    int n, cap;
    struct node *pending;              /* first expression in an elided aggregate */
};

static void add(struct ilist *L, long off, struct type *ty, struct node *e)
{
    if (L->n == L->cap) {
        int nc = L->cap ? L->cap * 2 : 32;
        struct item *nv = xalloc(nc * sizeof(struct item));
        if (L->v) memcpy(nv, L->v, L->n * sizeof(struct item));
        free(L->v);
        L->v = nv;
        L->cap = nc;
    }
    struct item *it = &L->v[L->n++];
    memset(it, 0, sizeof(struct item));
    it->off = off;
    it->ty = ty;
    it->expr = e;
}

static void add_str(struct ilist *L, long off, long cap)
{
    long buf[8192];
    int len = 0;
    while (tok->kind == T_STR) {
        if (len + tok->slen >= 8192) fatal("string initializer too long", 0);
        memcpy(buf + len, tok->str, tok->slen * sizeof(long));
        len += tok->slen;
        next();
    }
    len = tgt_str_units(buf, len, 8192);
    add(L, off, ty_char, 0);
    struct item *it = &L->v[L->n - 1];
    it->str = xalloc((len + 1) * sizeof(long));
    memcpy(it->str, buf, len * sizeof(long));
    it->slen = len;
    it->cap = cap;
}

static void elem(struct type *t, long off, struct ilist *L);

/* after a first designator: more .member / [index] steps, then '=' */
static void designated(struct type *t, long off, struct ilist *L)
{
    for (;;) {
        if (accept(".")) {
            if (t->kind != TY_STRUCT || tok->kind != T_ID) { error("bad designator", 0); return; }
            struct member *m = find_member(t, tok->s);
            if (!m) { error("no such member", tok->s); return; }
            next();
            t = m->ty;
            off += m->off;
        } else if (accept("[")) {
            if (t->kind != TY_ARRAY) { error("bad designator", 0); return; }
            long i = const_expr();
            expect("]");
            off += i * t->base->size;
            t = t->base;
        } else break;
    }
    expect("=");
    elem(t, off, L);
}

static long array_body(struct type *t, long off, struct ilist *L, int brace)
{
    long idx = 0, max = 0, es = t->base->size;
    while (L->pending || (!is("}") && tok->kind != T_EOF)) {
        if (!L->pending && brace && is("[")) {
            next();
            idx = const_expr();
            expect("]");
            if (is(".") || is("[")) {               /* [i].x = ... */
                if (t->len >= 0 && idx >= t->len) { error("too many initializers", 0); break; }
                designated(t->base, off + idx * es, L);
                idx++;
                if (idx > max) max = idx;
                if (!accept(",")) break;
                continue;
            }
            expect("=");
        } else if (!L->pending && !brace && (is(".") || is("["))) break;
        if (t->len >= 0 && idx >= t->len) { error("too many initializers", 0); break; }
        elem(t->base, off + idx * es, L);
        idx++;
        if (idx > max) max = idx;
        if (!brace && t->len >= 0 && idx >= t->len) break;
        if (!is(",")) break;
        if (!brace) {                       /* elided braces end at a designator or '}' */
            struct tok *p = peek();
            if (p->kind == T_PUNCT && (!strcmp(p->s, "}") || !strcmp(p->s, ".") || !strcmp(p->s, "["))) break;
        }
        next();
    }
    return max;
}

static void struct_body(struct type *t, long off, struct ilist *L, int brace)
{
    struct member *m = t->members;
    while (L->pending || (!is("}") && tok->kind != T_EOF)) {
        if (!L->pending && brace && is(".")) {
            next();
            if (tok->kind != T_ID) { error("expected member name", 0); return; }
            m = find_member(t, tok->s);
            if (!m) { error("no such member", tok->s); return; }
            next();
            if (is(".") || is("[")) {               /* .a.b = ... */
                designated(m->ty, off + m->off, L);
                m = t->is_union ? 0 : m->next;
                if (!accept(",")) return;
                continue;
            }
            expect("=");
        } else if (!L->pending && !brace && (is(".") || is("["))) return;
        if (!m) { error("too many initializers", 0); return; }
        elem(m->ty, off + m->off, L);
        m = t->is_union ? 0 : m->next;
        if (!brace && !m) return;
        if (!is(",")) return;
        if (!brace) {
            struct tok *p = peek();
            if (p->kind == T_PUNCT && (!strcmp(p->s, "}") || !strcmp(p->s, ".") || !strcmp(p->s, "["))) return;
        }
        next();
    }
}

static void scalar(struct type *t, long off, struct ilist *L)
{
    if (L->pending) {
        add(L, off, t, L->pending);
        L->pending = 0;
        return;
    }
    if (accept("{")) {
        add(L, off, t, assign_expr());
        accept(",");
        expect("}");
        return;
    }
    add(L, off, t, assign_expr());
}

/* an element inside an aggregate: braces may be elided */
static void elem(struct type *t, long off, struct ilist *L)
{
    if (t->kind == TY_ARRAY) {
        if (!L->pending && t->base->kind == TY_CHAR && tok->kind == T_STR) { add_str(L, off, t->len); return; }
        if (!L->pending && t->base->kind == TY_CHAR && is("{")) {
            struct tok *p = peek();
            if (p->kind == T_STR) { next(); add_str(L, off, t->len); accept(","); expect("}"); return; }
        }
        if (!L->pending && accept("{")) { array_body(t, off, L, 1); expect("}"); return; }
        array_body(t, off, L, 0);
        return;
    }
    if (t->kind == TY_STRUCT) {
        if (!L->pending && accept("{")) {
            struct_body(t, off, L, 1);
            expect("}");
            return;
        }
        if (!L->pending) L->pending = assign_expr();
        if (L->pending->ty == t) {
            add(L, off, t, L->pending);
            L->pending = 0;
            return;
        }
        struct_body(t, off, L, 0);
        return;
    }
    scalar(t, off, L);
}

/* the whole initializer of an object of type t; returns the element
 * count for arrays (the length of an unsized array) */
static long initializer(struct type *t, struct ilist *L)
{
    if (t->kind == TY_ARRAY) {
        if (t->base->kind == TY_CHAR && tok->kind == T_STR) {
            add_str(L, 0, t->len);
            return L->v[L->n - 1].slen + 1;
        }
        if (t->base->kind == TY_CHAR && is("{") && peek()->kind == T_STR) {
            next();
            add_str(L, 0, t->len);
            accept(",");
            expect("}");
            return L->v[L->n - 1].slen + 1;
        }
        expect("{");
        long n = array_body(t, 0, L, 1);
        expect("}");
        return n;
    }
    if (t->kind == TY_STRUCT) {
        if (accept("{")) { struct_body(t, 0, L, 1); expect("}"); return 1; }
        add(L, 0, t, assign_expr());       /* copy from a struct expression */
        return 1;
    }
    scalar(t, 0, L);
    return 1;
}

static struct type *sized(struct type *t, long n)
{
    if (t->kind == TY_ARRAY && t->len < 0) return array_of(t->base, n);
    return t;
}

/* ---- static data ---- */

static int addr_const(struct node *n, char **sym, long *add)
{
    int ok;
    long v;
    if (n->kind == N_CAST) return addr_const(n->a, sym, add);
    if (n->kind == N_STR) {
        char buf[32];
        snprintf(buf, sizeof buf, ".S%d", n->strid);
        *sym = intern(buf);
        *add = 0;
        return 1;
    }
    if (n->kind == N_VAR && n->sym->kind != S_LOCAL &&
        (n->ty->kind == TY_ARRAY || n->ty->kind == TY_FUNC)) {
        *sym = n->sym->asmname;
        *add = 0;
        return 1;
    }
    if (n->kind == N_ADDR && n->a->kind == N_DEREF) return addr_const(n->a->a, sym, add);
    if (n->kind == N_ADDR && n->a->kind == N_MEMBER) {
        struct node tmp;
        memset(&tmp, 0, sizeof tmp);
        tmp.kind = N_ADDR;
        tmp.a = n->a->a;
        if (!addr_const(&tmp, sym, add)) return 0;
        *add = *add + n->a->val;
        return 1;
    }
    if (n->kind == N_ADDR && n->a->kind == N_VAR && n->a->sym->kind != S_LOCAL) {
        *sym = n->a->sym->asmname;
        *add = 0;
        return 1;
    }
    if (n->kind == N_BIN && (n->op == OP_ADD || n->op == OP_SUB) && addr_const(n->a, sym, add)) {
        v = eval_const(n->b, &ok);
        if (!ok) return 0;
        *add = n->op == OP_ADD ? *add + v : *add - v;
        return 1;
    }
    return 0;
}

/* evaluate the items of a static object and hand them to the back end */
static void emit_static(char *label, struct type *t, struct ilist *L, int isstatic)
{
    struct ditem *d = xalloc((L->n + 1) * sizeof(struct ditem));
    int nd = 0;
    for (int i = 0; i < L->n; i++) {
        struct item *it = &L->v[i];
        struct ditem *o = &d[nd];
        o->off = it->off;
        o->ty = it->ty;
        if (it->str) {
            long cap = it->cap >= 0 ? it->cap : it->slen + 1;
            o->kind = D_STR;
            o->str = it->str;
            o->v = it->slen < cap ? it->slen : cap;
            nd++;
            continue;
        }
        struct node *n = it->expr;
        struct type *ty = it->ty;
        int ok;
        if (n->kind == N_FNUM && !is_flt(ty)) n = mk_cast(n, ty);   /* int x = 2.5 */
        if (is_flt(ty)) {
            struct node *c = mk_cast(n, ty);
            if (c->kind != N_FNUM) { error("initializer is not constant", 0); continue; }
            o->kind = D_FLT;
            o->v = c->w_lo;
            o->v2 = c->w_hi;
            nd++;
            continue;
        }
        if (is_wide(ty)) {
            struct node *c = n;
            if (n->kind == N_CAST && n->a->kind == N_NUM) c = mk_cast(n->a, ty);
            else if (n->kind == N_NEG && n->a->kind == N_NUM) { c = mk_num(-n->a->val); c->ty = ty; }
            else if (n->kind != N_NUM) {
                long v = eval_const(n, &ok);
                if (!ok) { error("initializer is not constant", 0); continue; }
                c = mk_num(v);
                c->ty = ty;
            }
            o->kind = D_INT;
            num_cval(c, &o->cv);
            nd++;
            continue;
        }
        if (ty->kind == TY_STRUCT) { error("struct initializer must be constant", 0); continue; }
        if (T->id != TGT_TRIVM && eval_cval(n, &o->cv)) {     /* binary targets: exactly */
            tgt_convert(&o->cv, n->ty, ty);
            o->kind = D_INT;
            nd++;
            continue;
        }
        long v = eval_const(n, &ok);
        if (ok) {
            o->kind = D_INT;
            cv_set(&o->cv, wrap_const(v, ty));
            nd++;
            continue;
        }
        if (ty->kind != TY_CHAR && addr_const(n, &o->sym, &o->v)) {
            o->kind = D_ADDR;
            nd++;
            continue;
        }
        error("initializer is not constant", 0);
    }
    be_data(label, t, d, nd, isstatic);
    free(d);
}

void global_init(struct sym *s)
{
    struct ilist L;
    memset(&L, 0, sizeof L);
    long n = initializer(s->ty, &L);
    s->ty = sized(s->ty, n);
    emit_static(s->asmname, s->ty, &L, s->isstatic);
}

void emit_bss(struct sym *s)
{
    be_bss(s->asmname, s->ty->size, s->isstatic);
}

/* the tentative definitions nothing defined later: zero, in bss */
void emit_tentative(void)
{
    for (struct sym *s = globals_list; s; s = s->gnext) {
        if (s->kind != S_GLOBAL || !s->tentative) continue;
        if (!s->ty->complete && !(s->ty->kind == TY_ARRAY && s->ty->len < 0)) {
            error("variable of incomplete type", s->name);
            continue;
        }
        if (s->ty->kind == TY_ARRAY && s->ty->len < 0) s->ty = array_of(s->ty->base, 1);
        emit_bss(s);
    }
}

/* ---- locals ---- */

/* parse "= initializer" for a local; returns the (possibly sized) type
 * and allocates the frame slot */
struct type *local_init_decl(struct type *t, long *off, int reg)
{
    struct ilist L;
    memset(&L, 0, sizeof L);
    long n = initializer(t, &L);
    t = sized(t, n);
    *off = be_frame_slot(t->size);
    be_local_init(*off, t, L.v, L.n, reg);
    return t;
}

static int literal_no;

/* (type){ ... } */
struct node *compound_literal(struct type *t)
{
    struct ilist L;
    memset(&L, 0, sizeof L);
    long n = initializer(t, &L);
    t = sized(t, n);
    struct node *v = nalloc(sizeof(struct node));
    v->kind = N_VAR;
    v->ty = t;
    char name[32];
    snprintf(name, sizeof name, ".C%d", literal_no++);
    if (scope_depth > 0) {
        long off = be_frame_slot(t->size);
        struct sym *s = add_sym(intern(name), S_LOCAL, t);
        s->off = off;
        be_local_init(s->off, t, L.v, L.n, 0);
        v->sym = s;
    } else {
        struct sym *s = add_global(intern(name), S_GLOBAL, t);
        s->isstatic = 1;
        s->defined = 1;
        emit_static(s->asmname, t, &L, 1);
        v->sym = s;
    }
    return v;
}
