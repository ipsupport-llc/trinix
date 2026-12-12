/* decl.c - declarations, declarators, initializers for trc. */
#include "trc.h"

static int static_count;

static int iskw(char *s) { return tok->kind == T_ID && !strcmp(tok->s, s); }

static struct type *struct_decl(int is_union)
{
    char *tag = 0;
    struct tagsym *ts;
    struct type *t;
    if (tok->kind == T_ID) { tag = tok->s; next(); }
    if (!is("{")) {
        if (!tag) { error("struct needs a tag or a body", 0); return ty_int; }
        ts = find_tag(tag, 0);
        if (ts) return ts->ty;
        t = new_type(TY_STRUCT, 0);
        t->tag = tag;
        t->complete = 0;
        t->is_union = is_union;
        add_tag(tag, t);
        return t;
    }
    next();
    ts = tag ? find_tag(tag, 1) : 0;
    if (ts && !ts->ty->complete) t = ts->ty;
    else {
        t = new_type(TY_STRUCT, 0);
        t->tag = tag;
        if (tag) add_tag(tag, t);
    }
    t->is_union = is_union;
    struct member *tail = 0;
    while (!is("}") && tok->kind != T_EOF) {
        int td, st, ex;
        struct type *base = declspec(&td, &st, &ex);
        for (;;) {
            char *name = 0;
            struct type *mt = is(":") ? base : declarator(base, &name);
            if (accept(":")) { const_expr(); if (!name) { if (!accept(",")) break; continue; } }
            if (!name) error("member needs a name", 0);
            if (mt->kind == TY_STRUCT && !mt->complete) error("member of incomplete type", name);
            struct member *m = xalloc(sizeof(struct member));
            m->name = name;
            m->ty = mt;
            if (tail) tail->next = m; else t->members = m;
            tail = m;
            if (!accept(",")) break;
        }
        expect(";");
    }
    expect("}");
    layout_struct(t);
    return t;
}

static struct type *enum_decl(void)
{
    if (tok->kind == T_ID) next();          /* tag ignored: enums are int */
    if (!accept("{")) return ty_int;
    long v = 0;
    while (!is("}") && tok->kind != T_EOF) {
        if (tok->kind != T_ID) { error("expected enumerator", 0); break; }
        char *name = tok->s;
        next();
        if (accept("=")) v = const_expr();
        struct sym *s = add_sym(name, S_ENUMC, ty_int);
        s->val = v++;
        if (!accept(",")) break;
    }
    expect("}");
    return ty_int;
}

struct type *declspec(int *is_typedef, int *is_static, int *is_extern)
{
    struct type *t = 0;
    int seen_char = 0, seen_void = 0, seen_int = 0, uns = 0, sgn = 0, longs = 0, shrt = 0;
    *is_typedef = 0;
    *is_static = 0;
    *is_extern = 0;
    for (;;) {
        if (tok->kind != T_ID) break;
        char *s = tok->s;
        if (!strcmp(s, "typedef")) { *is_typedef = 1; next(); continue; }
        if (!strcmp(s, "static")) { *is_static = 1; next(); continue; }
        if (!strcmp(s, "extern")) { *is_extern = 1; next(); continue; }
        if (!strcmp(s, "const") || !strcmp(s, "volatile") || !strcmp(s, "register") ||
            !strcmp(s, "auto") || !strcmp(s, "inline") || !strcmp(s, "__inline") ||
            !strcmp(s, "restrict") || !strcmp(s, "__restrict") || !strcmp(s, "_Noreturn")) { next(); continue; }
        if (!strcmp(s, "signed")) { sgn = 1; next(); continue; }
        if (!strcmp(s, "unsigned")) { uns = 1; next(); continue; }
        if (!strcmp(s, "char")) { seen_char = 1; next(); continue; }
        if (!strcmp(s, "void")) { seen_void = 1; next(); continue; }
        if (!strcmp(s, "int")) { seen_int = 1; next(); continue; }
        if (!strcmp(s, "long")) { longs++; seen_int = 1; next(); continue; }
        if (!strcmp(s, "short")) { shrt = 1; seen_int = 1; next(); continue; }
        if (!strcmp(s, "_Bool")) { t = tgt_ctype(CT_BOOL); next(); continue; }
        if (!strcmp(s, "float")) { t = ty_float; next(); continue; }
        if (!strcmp(s, "double")) { t = ty_double; next(); continue; }
        if (!strcmp(s, "__uint8")) { t = ty_byte; next(); continue; }
        if (!strcmp(s, "__uint16")) { t = ty_ushort; next(); continue; }
        if (!strcmp(s, "struct")) { next(); t = struct_decl(0); continue; }
        if (!strcmp(s, "union")) { next(); t = struct_decl(1); continue; }
        if (!strcmp(s, "enum")) { next(); t = enum_decl(); continue; }
        if (!t && !seen_char && !seen_void && !seen_int && !uns && !sgn) {
            struct sym *y = find_sym(s);
            if (y && y->kind == S_TYPEDEF) { t = y->ty; next(); continue; }
        }
        break;
    }
    if (t == ty_float || t == ty_double) return t;   /* long double = double */
    if (t) return t;
    if (seen_char) return tgt_ctype(uns ? CT_UCHAR : sgn ? CT_SCHAR : CT_CHAR);
    if (seen_void) return ty_void;
    int ct = shrt ? CT_SHORT : longs >= 2 ? CT_LLONG : longs ? CT_LONG : CT_INT;
    return tgt_ctype(uns ? ct + 1 : ct);      /* the target's object: trivm's long is int */
}

static struct param *param_list(int *variadic, int *oldstyle)
{
    struct param *head = 0, *tail = 0;
    int idl = 0;                    /* a bare identifier list (old style) */
    *variadic = 0;
    *oldstyle = 0;
    if (is(")")) { *oldstyle = 1; return 0; }
    if (iskw("void") && peek()->kind == T_PUNCT && !strcmp(peek()->s, ")")) { next(); return 0; }
    for (;;) {
        if (accept("...")) { *variadic = 1; break; }
        if (tok->kind == T_ID && !is_typename() && (idl || !head) &&
            peek()->kind == T_PUNCT && (!strcmp(peek()->s, ",") || !strcmp(peek()->s, ")"))) {
            /* an identifier-list member; its type comes from the
             * declarations between ')' and '{' of an old-style
             * definition (kr_params) */
            struct param *p = xalloc(sizeof(struct param));
            p->name = tok->s;
            p->ty = ty_int;
            next();
            if (tail) tail->next = p; else head = p;
            tail = p;
            idl = 1;
            if (!accept(",")) break;
            continue;
        }
        if (idl) { error("identifier list mixed with declarations", 0); break; }
        int td, st, ex;
        struct type *base = declspec(&td, &st, &ex);
        char *name = 0;
        struct type *t = declarator(base, &name);
        if (t->kind == TY_ARRAY) t = ptr_to(t->base);
        if (t->kind == TY_FUNC) t = ptr_to(t);
        struct param *p = xalloc(sizeof(struct param));
        p->name = name;
        p->ty = t;
        if (tail) tail->next = p; else head = p;
        tail = p;
        if (!accept(",")) break;
    }
    if (idl) *oldstyle = 2;
    return head;
}

static struct type *suffix(struct type *base)
{
    if (accept("[")) {
        long n = -1;                    /* -1: no size given (int a[]) */
        if (!is("]")) {
            n = const_expr();
            /* a static assertion's trick (char x[cond ? 1 : -1]) must stop the build */
            if (n < 0) error("array size is negative", 0);
        }
        expect("]");
        struct type *inner = suffix(base);
        return array_of(inner, n);
    }
    if (accept("(")) {
        int va, old;
        struct param *ps = param_list(&va, &old);
        expect(")");
        struct type *f = func_type(base);
        f->params = ps;
        f->variadic = va;
        f->oldstyle = old;
        return f;
    }
    return base;
}

struct type *declarator(struct type *base, char **name)
{
    while (accept("*")) {
        base = ptr_to(base);
        while (iskw("const") || iskw("volatile") || iskw("restrict") || iskw("__restrict")) next();
    }
    if (is("(")) {
        struct tok *p = peek();
        int nested = p->kind == T_PUNCT && (!strcmp(p->s, "*") || !strcmp(p->s, "("));
        if (!nested && p->kind == T_ID) {
            struct tok *save = tok;
            tok = p;
            nested = !is_typename();
            tok = save;
        }
        if (nested) {
            next();                                    /* '(' */
            struct type *hole = new_type(TY_VOID, 0);
            struct type *inner = declarator(hole, name);
            expect(")");
            struct type *outer = suffix(base);
            memcpy(hole, outer, sizeof(struct type));
            return inner;
        }
    }
    if (tok->kind == T_ID && (!is_typename() || is_typedef_name())) { *name = tok->s; next(); }
    return suffix(base);
}

/* an identifier that names a typedef (not a keyword): in declarator
 * position it is the name being declared, e.g. a repeated typedef */
int is_typedef_name(void)
{
    struct sym *y = tok->kind == T_ID ? find_sym(tok->s) : 0;
    if (!y || y->kind != S_TYPEDEF) return 0;
    struct tok *p = peek();
    return !(p->kind == T_PUNCT && (!strcmp(p->s, ")") || !strcmp(p->s, ",")));
}

struct type *abstract_type(void)
{
    int td, st, ex;
    char *name = 0;
    struct type *base = declspec(&td, &st, &ex);
    return declarator(base, &name);
}

void local_decl(void)
{
    int td, st, ex;
    struct type *base = declspec(&td, &st, &ex);
    if (accept(";")) return;
    for (;;) {
        char *name = 0;
        struct type *t = declarator(base, &name);
        if (!name) { error("declaration needs a name", 0); break; }
        if (td) { add_sym(name, S_TYPEDEF, t); }
        else if (ex || t->kind == TY_FUNC) {
            struct sym *g = find_global(name);
            if (!g) { g = add_global(name, t->kind == TY_FUNC ? S_FUNC : S_GLOBAL, t); g->isextern = 1; }
            struct sym *l = add_sym(name, g->kind, t);
            l->asmname = g->asmname;
            l->isextern = 1;
            l->used = 1;
            g->used = 1;
        } else if (st) {
            char buf[80];
            snprintf(buf, sizeof buf, ".V%d_%s", static_count++, name);
            struct sym *s = add_sym(name, S_GLOBAL, t);
            s->asmname = intern(buf);
            s->isstatic = 1;
            s->defined = 1;
            if (accept("=")) global_init(s);
            else emit_bss(s);
        } else {
            if (t->kind == TY_VOID) error("variable of type void", name);
            if (accept("=")) {
                /* in scope inside its own initializer (sizeof *p) */
                struct sym *s = add_sym(name, S_LOCAL, t);
                long off;
                regs_assign(s);
                s->ty = local_init_decl(t, &off, s->reg);
                s->off = off;
            } else {
                if (!t->complete) error("variable of incomplete type", name);
                long off = be_frame_slot(t->size);
                struct sym *s = add_sym(name, S_LOCAL, t);
                s->off = off;
                regs_assign(s);
            }
        }
        if (!accept(",")) break;
    }
    expect(";");
}

/* the declarations between ')' and '{' of an old-style definition
 * ("int f(a, b)\nint a;\nchar *b;\n{ ... }"): each gives a parameter's
 * type; an identifier not declared is an int (C11 6.9.1.6). Arguments
 * arrive after the default promotions, so a float parameter is a
 * double in the frame. */
static void kr_params(struct type *f)
{
    struct { char *name; struct type *ty; } d[128];
    int nd = 0;
    while (is_typename()) {
        int td, st, ex;
        struct type *base = declspec(&td, &st, &ex);
        for (;;) {
            char *name = 0;
            struct type *t = declarator(base, &name);
            if (t->kind == TY_ARRAY) t = ptr_to(t->base);
            if (t->kind == TY_FUNC) t = ptr_to(t);
            if (!name) error("declaration in a parameter list needs a name", 0);
            else if (nd < 128) { d[nd].name = name; d[nd].ty = t; nd++; }
            if (!accept(",")) break;
        }
        expect(";");
    }
    for (struct param *p = f->params; p; p = p->next) {
        struct type *t = ty_int;
        for (int i = 0; i < nd; i++)
            if (!strcmp(d[i].name, p->name)) t = d[i].ty;
        p->ty = t == ty_float ? ty_double : t;
    }
}

/* ---- top level ---- */

void toplevel(void)
{
    int td, st, ex;
    struct type *base = declspec(&td, &st, &ex);
    if (accept(";")) return;
    for (;;) {
        char *name = 0;
        struct type *t = declarator(base, &name);
        if (!name) { error("declaration needs a name", 0); }
        else if (td) {
            add_sym(name, S_TYPEDEF, t);
        } else if (t->kind == TY_FUNC) {
            struct sym *s = find_global(name);
            if (!s) s = add_global(name, S_FUNC, t);
            else if (s->kind == S_FUNC && (!s->defined || is(";"))) {
                if (!t->oldstyle || s->ty->oldstyle) s->ty = t;
            } else if (s->kind != S_FUNC) error("redeclared as a function", name);
            if (st) s->isstatic = 1;
            if (t->oldstyle == 2 && is_typename()) kr_params(t);
            if (is("{")) {
                if (s->defined) error("function redefined", name);
                s->defined = 1;
                s->ty = t;
                function_body(s, t->params);
                return;
            }
        } else {
            struct sym *s = find_global(name);
            if (s && s->kind != S_GLOBAL) { error("redeclared", name); s = 0; }
            if (!s) s = add_global(name, S_GLOBAL, t);
            else if (t->kind == TY_ARRAY && t->len >= 0) s->ty = t;
            if (st) s->isstatic = 1;
            if (ex && !is("=")) s->isextern = 1;
            else if (accept("=")) {
                if (s->defined && !s->tentative) error("variable redefined", name);
                s->defined = 1;
                s->tentative = 0;
                s->isextern = 0;
                global_init(s);
            } else if (!s->defined) {
                /* a tentative definition (C11 6.9.2): a later one with an
                 * initializer wins; otherwise it is zero at the end */
                s->defined = 1;
                s->tentative = 1;
                s->isextern = 0;
            }
        }
        if (!accept(",")) break;
    }
    expect(";");
}
