/* cpp.c - trc's preprocessor (split from lex.c): #include #define
 * #undef #if #ifdef #ifndef #elif #else #endif #error #pragma, and the
 * expansion of object-like and function-like macros. It reads raw
 * tokens from lex.c (raw_next, raw_peek, line_tokens) and hands
 * expanded ones to the parser through pp_next(), which lex.c's
 * next()/peek() call. Expanded text is pushed back onto the pending
 * list and rescanned; a T_ENDMAC marker re-enables the macro once its
 * expansion is consumed. */
#include "trc.h"

static struct macro *macros;
static int cond_stack[64], cond_done[64], cond_skip[64];
static int ncond;

static struct macro *find_macro(char *name)
{
    for (struct macro *m = macros; m; m = m->next)
        if (m->name == name) return m;
    return 0;
}

static void undef(char *name)
{
    struct macro **pp = &macros;
    while (*pp) {
        if ((*pp)->name == name) { *pp = (*pp)->next; return; }
        pp = &(*pp)->next;
    }
}

static int skipping(void) { return ncond > 0 && cond_skip[ncond - 1]; }

/* ---- #if expressions ---- */

/* The line is macro-expanded first (C 6.10.1): `defined X` and
 * `defined(X)` become 0 or 1 before that, names left after it are 0;
 * cppif.c evaluates what is left. */

static int if_noskip;                   /* pp_next: expanding an #if/#elif line */
static struct tok *expand_arg(struct tok *a);

/* evaluate the rest of an #if or #elif line */
static long if_value(struct tok *rest)
{
    struct tok *head = 0, *tail = 0;
    for (struct tok *t = rest; t; t = t->next) {
        struct tok *c;
        if (t->kind == T_ID && !strcmp(t->s, "defined")) {
            int paren = 0;
            struct tok *n = t->next;
            if (n && n->kind == T_PUNCT && !strcmp(n->s, "(")) { paren = 1; n = n->next; }
            c = mktok(T_NUM);
            c->val = n && n->kind == T_ID && find_macro(n->s) != 0;
            if (n) t = n;
            if (paren && t->next) t = t->next;
        } else {
            c = mktok(t->kind);
            *c = *t;
            c->bol = 0;
        }
        c->next = 0;
        if (tail) tail->next = c; else head = c;
        tail = c;
    }
    if_noskip = 1;
    struct tok *line = head ? expand_arg(head) : 0;
    if_noskip = 0;
    return pp_if_eval(line);
}

/* ---- directives ---- */

static void do_include(struct tok *t)
{
    char path[512], name[256];
    int n = 0, quoted = 0;
    if (!t) { error("#include expects a file", 0); return; }
    if (t->kind == T_STR) {
        for (int i = 0; i < t->slen && n < 255; i++) name[n++] = (char)t->str[i];
        quoted = 1;
    } else if (t->kind == T_PUNCT && !strcmp(t->s, "<")) {
        for (t = t->next; t && !(t->kind == T_PUNCT && !strcmp(t->s, ">")); t = t->next) {
            char *s = t->s;
            if (t->kind == T_NUM) { n += snprintf(name + n, 256 - n, "%ld", t->val); continue; }
            while (s && *s && n < 255) name[n++] = *s++;
        }
    } else { error("bad #include", 0); return; }
    name[n] = 0;
    FILE *f;
    if (quoted) {
        /* relative to the including file; take its directory from the
         * directive itself (at the end of a file the source is already
         * closed) */
        char dir[256];
        int dl = 0;
        if (t->file) {
            for (int i = 0; t->file[i] && i < 255; i++) if (t->file[i] == '/') dl = i + 1;
            memcpy(dir, t->file, dl);
        }
        dir[dl] = 0;
        snprintf(path, sizeof path, "%s%s", dir, name);
        f = fopen(path, "r");
        if (f) { fclose(f); lex_open(path); return; }
    }
    for (int i = 0; i < nincdirs; i++) {
        snprintf(path, sizeof path, "%s/%s", incdirs[i], name);
        f = fopen(path, "r");
        if (f) { fclose(f); lex_open(path); return; }
    }
    fatal("include file not found", name);
}

static void do_define(struct tok *t)
{
    if (!t || t->kind != T_ID) { error("bad #define", 0); return; }
    struct macro *m = xalloc(sizeof(struct macro));
    memset(m, 0, sizeof(struct macro));
    m->name = t->s;
    struct tok *b = t->next;
    /* function-like when '(' follows the name directly (directive()) */
    if (b && b->kind == T_PUNCT && !strcmp(b->s, "(") && b->line == t->line &&
        t->val == 0) {
        char *params[MAXMPARAMS];
        m->funclike = 1;
        b = b->next;
        while (b && !(b->kind == T_PUNCT && !strcmp(b->s, ")"))) {
            char *p = 0;
            if (b->kind == T_PUNCT && !strcmp(b->s, "...")) {
                /* C99 "...", or GNU "name..." which names the rest */
                struct tok *prev = t->next;
                while (prev && prev->next != b) prev = prev->next;
                if (!(prev && prev->kind == T_ID)) p = intern("__VA_ARGS__");
                m->variadic = 1;
            } else if (b->kind == T_ID) p = b->s;
            if (p && m->nparams == MAXMPARAMS) fatal("too many macro parameters", m->name);
            if (p) params[m->nparams++] = p;
            b = b->next;
        }
        if (b) b = b->next;
        m->params = xalloc((m->nparams ? m->nparams : 1) * sizeof(char *));
        memcpy(m->params, params, m->nparams * sizeof(char *));
    }
    m->body = b;
    undef(m->name);
    m->next = macros;
    macros = m;
}

static void int_text(struct tok *t, char *a);

void define_macro_str(char *name, char *val)
{
    struct macro *m = xalloc(sizeof(struct macro));
    memset(m, 0, sizeof(struct macro));
    m->name = intern(name);
    if (val) {
        struct tok *t = xalloc(sizeof(struct tok));
        memset(t, 0, sizeof(struct tok));
        if (val[0] == '_' || (val[0] >= 'a' && val[0] <= 'z') || (val[0] >= 'A' && val[0] <= 'Z')) {
            t->kind = T_ID;               /* another macro: __BYTE_ORDER__ is __ORDER_LITTLE_ENDIAN__ */
            t->s = intern(val);
        } else {
            t->kind = T_NUM;
            t->val = strtol(val, 0, 10);
            /* the exact value too: #if reads it (-DX=1 was 0 there) */
            if (isdigit_(val[0])) int_text(t, val);
        }
        m->body = t;
    }
    m->next = macros;
    macros = m;
}

static void directive(void)
{
    struct tok *d = raw_next();      /* name after '#' */
    if (d->kind == T_EOF || d->bol) { rawpeek = d; return; }   /* null directive */
    char *name = d->kind == T_ID ? d->s : "";
    struct tok *rest = line_tokens();
    if (!strcmp(name, "ifdef") || !strcmp(name, "ifndef") || !strcmp(name, "if")) {
        long v;
        if (ncond >= 64) fatal("#if nesting too deep", 0);
        if (skipping()) v = 0;
        else if (!strcmp(name, "if")) v = if_value(rest);
        else {
            v = rest && rest->kind == T_ID && find_macro(rest->s) != 0;
            if (name[2] == 'n') v = !v;
        }
        cond_stack[ncond] = skipping();          /* parent skipping */
        cond_done[ncond] = v != 0;
        cond_skip[ncond] = cond_stack[ncond] || !v;
        ncond++;
        return;
    }
    if (!strcmp(name, "elif")) {
        if (!ncond) { error("#elif without #if", 0); return; }
        int i = ncond - 1;
        if (cond_stack[i] || cond_done[i]) { cond_skip[i] = 1; return; }
        long v = if_value(rest);
        cond_done[i] = v != 0;
        cond_skip[i] = !v;
        return;
    }
    if (!strcmp(name, "else")) {
        if (!ncond) { error("#else without #if", 0); return; }
        int i = ncond - 1;
        cond_skip[i] = cond_stack[i] || cond_done[i];
        cond_done[i] = 1;
        return;
    }
    if (!strcmp(name, "endif")) {
        if (!ncond) { error("#endif without #if", 0); return; }
        ncond--;
        return;
    }
    if (skipping()) return;
    if (!strcmp(name, "define")) {
        /* function-like exactly when '(' touches the name (C 6.10.3) */
        if (rest) rest->val = !(rest->next && rest->next->kind == T_PUNCT &&
                                !strcmp(rest->next->s, "(") && !rest->next->space);
        do_define(rest);
        return;
    }
    if (!strcmp(name, "undef")) { if (rest && rest->kind == T_ID) undef(rest->s); return; }
    if (!strcmp(name, "include")) { do_include(rest); return; }
    if (!strcmp(name, "error") || !strcmp(name, "warning")) {
        /* the directive's text, its tokens as written (C23 #warning) */
        static char text[256];
        int n = 0;
        for (struct tok *t = rest; t && t->kind != T_EOF && n < (int)sizeof text - 2; t = t->next) {
            if (n && t->space) text[n++] = ' ';
            if (t->kind == T_STR) {             /* its characters, ASCII as written, others '?' */
                text[n++] = '"';
                for (int i = 0; i < t->slen && n < (int)sizeof text - 2; i++)
                    text[n++] = t->str[i] >= 32 && t->str[i] < 127 ? (char)t->str[i] : '?';
                if (n < (int)sizeof text - 1) text[n++] = '"';
            } else if (t->kind == T_NUM && !t->s) n += snprintf(text + n, sizeof text - n, "%ld", t->val);
            else for (char *c = t->s; c && *c && n < (int)sizeof text - 1; c++) text[n++] = *c;
        }
        text[n] = 0;
        if (name[0] == 'e') fatal("#error", n ? text : 0);
        else warning_at(d->file, d->line, "#warning", n ? text : 0);
        return;
    }
    if (!strcmp(name, "pragma")) {
        /* #pragma trc byte_char: unsigned char is a byte (0..255) for the
         * rest of the file, for ports that count on 8-bit wrap-around */
        if (rest && rest->kind == T_ID && !strcmp(rest->s, "trc") && rest->next &&
            rest->next->kind == T_ID && !strcmp(rest->next->s, "byte_char")) byte_char = 1;
        /* #pragma trc int32: an unsigned 32-bit value converted to a
         * signed int wraps into -2^31..2^31-1, as with a 32-bit int */
        if (rest && rest->kind == T_ID && !strcmp(rest->s, "trc") && rest->next &&
            rest->next->kind == T_ID && !strcmp(rest->next->s, "int32")) int32_conv = 1;
        return;
    }
    if (!strcmp(name, "line")) return;
    error("unknown directive", name);
}

/* ---- macro expansion ---- */

struct tok *copy_tok(struct tok *t)
{
    struct tok *c = xalloc(sizeof(struct tok));
    memcpy(c, t, sizeof(struct tok));
    c->bol = 0;
    c->next = 0;
    return c;
}

static struct tok *pp_raw(void)
{
    if (pending) { struct tok *t = pending; pending = t->next; t->next = 0; return t; }
    return raw_next();
}

void push_list(struct tok *head, struct tok *tail)
{
    if (!head) return;
    tail->next = pending;
    pending = head;
}


/* fully macro-expand one argument (C expands arguments before they are
 * substituted, except next to # and ##) */
static struct tok *expand_arg(struct tok *a)
{
    struct tok *head = 0, *tail = 0, *end = mktok(T_ARGEND);
    for (struct tok *t = a; t; t = t->next) {
        struct tok *c = copy_tok(t);
        if (tail) tail->next = c; else head = c;
        tail = c;
    }
    if (tail) tail->next = end; else head = end;
    tail = end;
    push_list(head, tail);
    struct tok *rh = 0, *rt = 0;
    for (;;) {
        struct tok *t = pp_next();
        if (t->kind == T_ARGEND || t->kind == T_EOF) break;
        t->next = 0;
        if (rt) rt->next = t; else rh = t;
        rt = t;
    }
    return rh;
}

/* an integer literal made by ## (CONST64(n) as n ## ULL): the same
 * value, limbs and flags as the lexer gives one read from the source */
static void int_text(struct tok *t, char *a)
{
    int base = 10, uns = 0, longs = 0;
    long v = 0;
    struct cval w;
    w.lo = 0;
    w.hi = 0;
    if (a[0] == '0' && (a[1] == 'x' || a[1] == 'X')) { base = 16; a += 2; }
    else if (a[0] == '0') base = 8;
    for (;; a++) {
        int d = *a, dv;
        if (isdigit_(d)) dv = d - '0';
        else if (base == 16 && d >= 'a' && d <= 'f') dv = d - 'a' + 10;
        else if (base == 16 && d >= 'A' && d <= 'F') dv = d - 'A' + 10;
        else break;
        v = v * base + dv;
        cv_digit(&w, base, dv);
    }
    for (; *a; a++) {
        if (*a == 'u' || *a == 'U') uns = 1;
        else if (*a == 'l' || *a == 'L') longs++;
    }
    t->kind = T_NUM;
    t->s = 0;
    t->val = v;
    t->w_lo = w.lo;
    t->w_hi = w.hi;
    t->slen = uns + ((w.hi > 887 || (w.hi == 887 && w.lo > 3162750941L)) ? 2 : 0) +
              (longs >= 2 ? 4 : longs ? 32 : 0);
}

static void expand(struct macro *m, struct tok *at)
{
    struct tok *args[MAXMPARAMS];
    struct tok *argt[MAXMPARAMS];
    int nargs = 0;
    for (int i = 0; i < MAXMPARAMS; i++) { args[i] = 0; argt[i] = 0; }
    if (m->funclike) {
        struct tok *t = pp_raw();      /* '(' */
        int depth = 0;
        for (;;) {
            int fromraw = pending == 0;
            t = pp_raw();
            if (t->kind == T_EOF) fatal("unterminated macro call", m->name);
            /* directives inside the arguments, as gcc and clang take them
             * (#ifdef in a long macro call: GNU screen) */
            if (fromraw && t->bol && t->kind == T_PUNCT && !strcmp(t->s, "#")) { directive(); continue; }
            if (fromraw && skipping() && !if_noskip) continue;
            if (t->kind == T_PUNCT && !strcmp(t->s, "(")) depth++;
            if (t->kind == T_PUNCT && !strcmp(t->s, ")")) {
                if (depth == 0) break;
                depth--;
            }
            if (t->kind == T_PUNCT && !strcmp(t->s, ",") && depth == 0 &&
                !(m->variadic && nargs >= m->nparams)) {      /* commas in ... stay */
                if (nargs == 0) nargs = 1;
                nargs++;
                continue;
            }
            if (nargs == 0) nargs = 1;
            if (nargs > MAXMPARAMS) fatal("too many macro arguments", m->name);
            t->next = 0;
            if (argt[nargs - 1]) argt[nargs - 1]->next = t; else args[nargs - 1] = t;
            argt[nargs - 1] = t;
        }
    }
    struct tok *head = 0, *tail = 0;
    for (struct tok *b = m->body; b; b = b->next) {
        int pi = -1;
        /* GNU ", ## __VA_ARGS__": the comma goes when the rest is empty */
        if (m->variadic && b->kind == T_PUNCT && !strcmp(b->s, ",") && b->next &&
            b->next->kind == T_PUNCT && !strcmp(b->next->s, "##") && b->next->next &&
            b->next->next->kind == T_ID && b->next->next->s == m->params[m->nparams - 1]) {
            if (!args[m->nparams - 1]) { b = b->next; continue; }   /* drop ", ##" */
            struct tok *c = copy_tok(b);                  /* keep ",", skip "##" */
            c->line = at->line;
            c->file = at->file;
            if (tail) tail->next = c; else head = c;
            tail = c;
            b = b->next;
            continue;
        }
        /* #param: stringify the argument's spelling */
        if (b->kind == T_PUNCT && !strcmp(b->s, "#") && b->next && b->next->kind == T_ID) {
            for (int i = 0; i < m->nparams; i++) if (m->params[i] == b->next->s) pi = i;
            if (pi >= 0) {
                long buf[512];
                int n = 0;
                for (struct tok *a = args[pi]; a && n < 400; a = a->next) {
                    char num[32], *sp = a->s;
                    if (a->kind == T_NUM && !a->s) { snprintf(num, sizeof num, "%ld", a->val); sp = num; }
                    if (a->kind == T_STR) {
                        buf[n++] = '"';
                        for (int k = 0; k < a->slen && n < 500; k++) buf[n++] = a->str[k];
                        buf[n++] = '"';
                    } else
                        while (sp && *sp && n < 500) buf[n++] = *sp++;
                    if (a->next && a->next->space && n < 500) buf[n++] = ' ';
                }
                struct tok *c = mktok(T_STR);
                c->str = xalloc((n + 1) * sizeof(long));
                memcpy(c->str, buf, n * sizeof(long));
                c->slen = n;
                c->line = at->line;
                c->file = at->file;
                if (tail) tail->next = c; else head = c;
                tail = c;
                b = b->next;
                continue;
            }
        }
        if (b->kind == T_ID)
            for (int i = 0; i < m->nparams; i++) if (m->params[i] == b->s) pi = i;
        if (pi >= 0) {
            int paste = (b->next && b->next->kind == T_PUNCT && !strcmp(b->next->s, "##")) ||
                        (tail && tail->kind == T_PUNCT && !strcmp(tail->s, "##"));
            struct tok *src = paste ? args[pi] : expand_arg(args[pi]);
            for (struct tok *a = src; a; a = a->next) {
                struct tok *c = copy_tok(a);
                c->line = at->line;
                c->file = at->file;
                if (tail) tail->next = c; else head = c;
                tail = c;
            }
            continue;
        }
        struct tok *c = copy_tok(b);
        c->line = at->line;
        c->file = at->file;
        if (tail) tail->next = c; else head = c;
        tail = c;
    }
    /* a ## b: glue the spellings and lex the result as one token */
    for (struct tok *t = head; t && t->next; ) {
        struct tok *op = t->next;
        if (!(op->kind == T_PUNCT && !strcmp(op->s, "##") && op->next)) { t = t->next; continue; }
        struct tok *r = op->next;
        char a[256], b[128];
        if (t->kind == T_NUM && !t->s) snprintf(a, sizeof a, "%ld", t->val); else snprintf(a, sizeof a, "%s", t->s ? t->s : "");
        if (r->kind == T_NUM && !r->s) snprintf(b, sizeof b, "%ld", r->val); else snprintf(b, sizeof b, "%s", r->s ? r->s : "");
        strncat(a, b, sizeof a - strlen(a) - 1);
        if (a[0] >= '0' && a[0] <= '9') int_text(t, a);
        else { t->kind = isalpha_(a[0]) ? T_ID : T_PUNCT; t->s = intern(a); }
        t->next = r->next;
        if (tail == r) tail = t;
    }
    struct tok *end = mktok(T_ENDMAC);
    end->mac = m;
    if (tail) tail->next = end; else head = end;
    tail = end;
    m->disabled = 1;
    push_list(head, tail);
}

struct tok *pp_next(void)
{
    for (;;) {
        int fromraw = pending == 0;
        struct tok *t = pp_raw();
        if (t->noexp) return t;
        if (t->kind == T_ENDMAC) { t->mac->disabled = 0; continue; }
        if (fromraw && t->bol && t->kind == T_PUNCT && !strcmp(t->s, "#")) {
            directive();
            continue;
        }
        if (t->kind == T_EOF) {
            if (ncond) error("unterminated #if", 0);
            return t;
        }
        if (skipping() && !if_noskip) continue;
        if (t->kind == T_ID && (!strcmp(t->s, "__attribute__") || !strcmp(t->s, "__extension__") ||
                                !strcmp(t->s, "__asm__"))) {
            if (!strcmp(t->s, "__extension__")) continue;
            int depth = 0;                       /* drop __attribute__((...)) */
            for (;;) {
                struct tok *u = pp_raw();
                if (u->kind == T_EOF) return u;
                if (u->kind == T_PUNCT && !strcmp(u->s, "(")) depth++;
                else if (u->kind == T_PUNCT && !strcmp(u->s, ")") && --depth <= 0) break;
            }
            continue;
        }
        if (t->kind == T_ID && !strcmp(t->s, "__LINE__")) { t->kind = T_NUM; t->s = 0; t->val = t->line; return t; }
        if (t->kind == T_ID && !strcmp(t->s, "__FILE__")) {
            long n = (long)strlen(t->file);
            t->kind = T_STR;
            t->str = xalloc((n + 1) * sizeof(long));
            for (long i = 0; i < n; i++) t->str[i] = t->file[i];
            t->slen = (int)n;
            return t;
        }
        if (t->kind == T_ID) {
            struct macro *m = find_macro(t->s);
            if (m && !m->disabled) {
                if (m->funclike) {
                    /* the name may end an expansion (#define A B, then
                     * A(x)): close those first, the '(' comes after */
                    while (pending && pending->kind == T_ENDMAC) {
                        struct tok *e = pending;
                        pending = e->next;
                        e->mac->disabled = 0;
                    }
                    struct tok *n = pending ? pending : raw_peek();
                    if (!(n->kind == T_PUNCT && !strcmp(n->s, "("))) return t;
                }
                expand(m, t);
                continue;
            }
        }
        return t;
    }
}
