/* pstmt.c - Tryton's statements: recursive descent over Python's
 * grammar, the v1 subset (parse.c: tokens and expressions). */
#include "ty.h"

/* ---- statements ---- */
static Node *block(void);
static Node *stmt(void);

static void end_simple(void)
{
    if (p_cur()->k == K_EOF) return;
    if (p_cur()->k != K_NL) err(p_line(), "expected end of line, found '%s'", p_tokdesc());
    p_pos++;
}

static char *augops[] = { "+=", "-=", "*=", "//=", "%=", "**=", "&=", "|=", "^=", "<<=", ">>=", "/=", "@=", 0 };

static Node *small_stmt(void)
{
    int ln = p_line();
    Node *n;
    if (p_accept("pass")) return mknode(N_PASS, ln);
    if (p_accept("break")) return mknode(N_BREAK, ln);
    if (p_accept("continue")) return mknode(N_CONT, ln);
    if (p_accept("return")) {
        n = mknode(N_RETURN, ln);
        if (p_cur()->k != K_NL && !p_isop(";")) n->a = p_testlist();
        return n;
    }
    if (p_accept("global")) {
        n = mknode(N_GLOBAL, ln);
        Node *tl = 0;
        do {
            Node *x = mknode(N_NAME, p_line());
            x->s = p_name();
            if (tl) tl->next = x; else n->a = x;
            tl = x;
        } while (p_accept(","));
        return n;
    }
    if (p_accept("assert")) {
        n = mknode(N_ASSERT, ln);
        n->a = p_test();
        if (p_accept(",")) n->b = p_test();
        return n;
    }
    if (p_iskw("from") || p_iskw("import")) {
        /* the host shim (tryton) and the built-in modules (mod.c):
         * import M / from M import * / from M import a, b.
         * s: the module; n: 0, 1 (*) or 2 (names in a) */
        int from = p_iskw("from");
        p_pos++;
        n = mknode(N_IMPORT, ln);
        n->s = p_name();
        while (p_accept(".")) {                   /* urllib.request */
            char *part = p_name();
            char *d = xalloc(strlen(n->s) + strlen(part) + 2);
            strcpy(d, n->s);
            strcat(d, ".");
            strcat(d, part);
            n->s = d;
        }
        if (p_iskw("as")) err(ln, "only plain 'import %s' is in Tryton v1", n->s);
        if (!from && p_isop(",")) err(ln, "import one module per line in Tryton v1%s", "");
        if (from) {
            p_expect("import");
            if (p_accept("*")) n->n = 1;
            else {
                Node *tl = 0;
                n->n = 2;
                do {
                    Node *x = mknode(N_NAME, p_line());
                    x->s = p_name();
                    if (p_iskw("as")) err(ln, "'import ... as' is not in Tryton v1%s", "");
                    if (tl) tl->next = x; else n->a = x;
                    tl = x;
                } while (p_accept(","));
            }
        }
        return n;
    }
    if (p_accept("raise")) {
        n = mknode(N_RAISE, ln);
        if (p_cur()->k != K_NL && !p_isop(";")) n->a = p_test();
        if (p_iskw("from")) err(ln, "'raise ... from' is not in Tryton v1%s", "");
        return n;
    }
    if (p_accept("del")) {
        n = mknode(N_DEL, ln);
        n->a = p_testlist();
        return n;
    }
    if (p_accept("nonlocal")) {
        n = mknode(N_NONLOCAL, ln);
        Node *tl = 0;
        do {
            Node *x = mknode(N_NAME, p_line());
            x->s = p_name();
            if (tl) tl->next = x; else n->a = x;
            tl = x;
        } while (p_accept(","));
        return n;
    }
    if (p_iskw("yield"))
        err(ln, "'%s' is not in Tryton v1", p_cur()->s);
    Node *e = p_testlist();
    if (p_isop(":")) {
        p_pos++;
        if (e->k != N_NAME) err(ln, "annotations are only allowed on plain names%s", "");
        n = mknode(N_ANN, ln);
        n->a = e;
        n->ann = p_expr_bor();
        if (p_accept("=")) n->b = p_test();
        return n;
    }
    for (int i = 0; augops[i]; i++)
        if (p_isop(augops[i])) {
            p_pos++;
            n = mknode(N_AUG, ln);
            n->s = augops[i];
            n->a = e;
            n->b = p_test();
            return n;
        }
    if (p_isop("=")) {
        /* a = b = value: targets are a list in n->a */
        n = mknode(N_ASSIGN, ln);
        Node *tl = e;
        n->a = e;
        Node *v = 0;
        while (p_accept("=")) {
            v = p_testlist();
            if (p_isop("=")) { tl->next = v; tl = v; }
        }
        n->b = v;
        return n;
    }
    n = mknode(N_EXPR, ln);
    n->a = e;
    return n;
}

static Node *simple_stmts(void)
{
    Node *head = small_stmt(), *tl = head;
    while (p_accept(";")) {
        if (p_cur()->k == K_NL) break;
        tl->next = small_stmt();
        tl = tl->next;
    }
    end_simple();
    return head;
}

static Node *block(void)
{
    p_expect(":");
    if (p_cur()->k != K_NL) return simple_stmts();
    p_pos++;
    if (p_cur()->k != K_INDENT) err(p_line(), "expected an indented block%s", "");
    p_pos++;
    Node *head = 0, *tl = 0;
    while (p_cur()->k != K_DEDENT && p_cur()->k != K_EOF) {
        Node *s = stmt();
        if (tl) tl->next = s; else head = s;
        tl = s;
        while (tl->next) tl = tl->next;
    }
    if (p_cur()->k == K_DEDENT) p_pos++;
    return head;
}

static Node *if_rest(int ln)
{
    Node *n = mknode(N_IF, ln);
    n->a = p_test();
    n->b = block();
    if (p_iskw("elif")) { int l2 = p_line(); p_pos++; n->d = if_rest(l2); }   /* d: elif, c: else block */
    else if (p_accept("else")) n->c = block();
    return n;
}

/* try: ... except E as e: ... else: ... finally: ...
 * a body, b handlers (N_EXCEPT: a the class or tuple of classes, s the
 * name, b the body), c else, d finally */
static Node *parse_try(int ln)
{
    Node *n = mknode(N_TRY, ln), *tl = 0;
    n->a = block();
    while (p_iskw("except")) {
        Node *h = mknode(N_EXCEPT, p_line());
        p_pos++;
        if (p_isop("*")) err(h->line, "except* is not in Tryton v1%s", "");
        if (!p_isop(":")) {
            h->a = p_test();
            if (p_isop(",")) err(h->line, "write several classes as except (A, B):%s", "");
            if (p_accept("as")) h->s = p_name();
        }
        h->b = block();
        if (tl) tl->next = h; else n->b = h;
        tl = h;
    }
    for (Node *h = n->b; h; h = h->next)
        if (!h->a && h->next) err(h->line, "default 'except:' must be last%s", "");
    if (p_iskw("else")) {
        if (!n->b) err(p_line(), "'else' needs an 'except' before it%s", "");
        p_pos++;
        n->c = block();
    }
    if (p_accept("finally")) n->d = block();
    if (!n->b && !n->d) err(ln, "expected 'except' or 'finally' block%s", "");
    return n;
}

/* with a as x, b as y: body  ->  nested N_WITH: a expr, b target, c body */
static Node *parse_with(int ln)
{
    Node *n = mknode(N_WITH, ln);
    if (p_isop("(")) err(ln, "parenthesized with items are not in Tryton v1%s", "");
    n->a = p_test();
    if (p_accept("as")) {
        n->b = mknode(N_NAME, p_line());
        n->b->s = p_name();
    }
    if (p_accept(",")) n->c = parse_with(p_line());
    else n->c = block();
    return n;
}

static Node *stmt(void)
{
    int ln = p_line();
    Node *n;
    if (p_cur()->k == K_INDENT) err(ln, "unexpected indent%s", "");
    if (p_accept("if")) {
        n = if_rest(ln);
        return n;
    }
    if (p_accept("while")) {
        n = mknode(N_WHILE, ln);
        n->a = p_test();
        n->b = block();
        if (p_accept("else")) n->d = block();
        return n;
    }
    if (p_accept("for")) {
        n = mknode(N_FOR, ln);
        n->a = p_expr_bor();
        if (p_isop(",")) {
            Node *t = mknode(N_TUPLE, ln), *tl = n->a;
            t->a = n->a;
            while (p_accept(",") && !p_iskw("in")) { tl->next = p_expr_bor(); tl = tl->next; }
            n->a = t;
        }
        p_expect("in");
        n->b = p_testlist();
        n->c = block();
        if (p_accept("else")) n->d = block();
        return n;
    }
    if (p_accept("def")) {
        n = mknode(N_DEF, ln);
        n->s = p_name();
        p_expect("(");
        Node *tl = 0;
        int sawdef = 0;
        while (!p_isop(")")) {
            if (p_isop("*") || p_isop("**") || p_isop("/")) err(p_line(), "*args, **kwargs and / are not in Tryton v1%s", "");
            Node *p = mknode(N_PARAM, p_line());
            p->s = p_name();
            if (!p_accept(":")) err(p->line, "parameter '%s' needs a type annotation (e.g. x: int)", p->s);
            p->ann = p_expr_bor();
            if (p_accept("=")) { p->b = p_test(); sawdef = 1; }
            else if (sawdef) err(p->line, "parameter without a default follows parameter with a default%s", "");
            if (tl) tl->next = p; else n->a = p;
            tl = p;
            if (!p_accept(",")) break;
        }
        p_expect(")");
        if (!p_accept("->")) err(n->line, "function '%s' needs a return annotation (-> int, or -> None)", n->s);
        n->ann = p_test();
        n->b = block();
        return n;
    }
    if (p_accept("try")) return parse_try(ln);
    if (p_accept("with")) return parse_with(ln);
    if (p_accept("class")) {
        n = mknode(N_CLASS, ln);
        n->s = p_name();
        if (p_accept("(")) {
            if (!p_isop(")")) n->a = p_test();
            if (p_isop(",")) err(ln, "a class with several bases is not in Tryton v1%s", "");
            p_expect(")");
        }
        n->b = block();
        return n;
    }
    if (p_iskw("async") || p_iskw("match"))
        if (!(p_iskw("match") && toks[p_pos + 1].k == K_OP))
            err(ln, "'%s' is not in Tryton v1", p_cur()->s);
    if (p_isop("@")) err(ln, "decorators are not in Tryton v1%s", "");
    return simple_stmts();
}

Node *parse_file(void)
{
    Node *head = 0, *tl = 0;
    p_pos = 0;
    while (p_cur()->k != K_EOF) {
        if (p_cur()->k == K_NL) { p_pos++; continue; }
        Node *s = stmt();
        if (tl) tl->next = s; else head = s;
        tl = s;
        while (tl->next) tl = tl->next;
    }
    return head;
}
