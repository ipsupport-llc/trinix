/* parse.c - recursive descent over Python's grammar, the v1 subset:
 * tokens and expressions (pstmt.c: statements). Constructs outside v1
 * are rejected here with their name. */
#include "ty.h"

int p_pos;

Node *mknode(int k, int line)
{
    Node *n = xalloc(sizeof(Node));
    n->k = k;
    n->line = line;
    return n;
}

Tok *p_cur(void) { return &toks[p_pos]; }
int p_line(void) { return toks[p_pos].line; }
int p_isop(char *s) { return p_cur()->k == K_OP && !strcmp(p_cur()->s, s); }
int p_iskw(char *s) { return p_cur()->k == K_NAME && !strcmp(p_cur()->s, s); }
int p_accept(char *s) { if (p_isop(s) || p_iskw(s)) { p_pos++; return 1; } return 0; }

char *p_tokdesc(void)
{
    Tok *t = p_cur();
    if (t->k == K_EOF) return "end of file";
    if (t->k == K_NL) return "end of line";
    if (t->k == K_INDENT) return "indent";
    if (t->k == K_DEDENT) return "dedent";
    if (t->k == K_NUM) return "number";
    if (t->k == K_STR || t->k == K_FSTR || t->k == K_BYTES) return "string";
    return t->s;
}

void p_expect(char *s)
{
    if (!p_accept(s)) {
        char *m = xalloc(strlen(s) + strlen(p_tokdesc()) + 40);
        sprintf(m, "expected '%s', found '%s'", s, p_tokdesc());
        err(p_line(), "%s", m);
    }
}

static char *kwords[] = { "False", "None", "True", "and", "as", "assert", "async", "await", "break", "class",
    "continue", "def", "del", "elif", "else", "except", "finally", "for", "from", "global", "if", "import",
    "in", "is", "lambda", "nonlocal", "not", "or", "pass", "raise", "return", "try", "while", "with", "yield", 0 };

static int iskeyword(char *s)
{
    for (int i = 0; kwords[i]; i++) if (!strcmp(kwords[i], s)) return 1;
    return 0;
}

char *p_name(void)
{
    if (p_cur()->k != K_NAME || iskeyword(p_cur()->s)) err(p_line(), "expected a name, found '%s'", p_tokdesc());
    return toks[p_pos++].s;
}


/* ---- f-strings ---- */
static Node *fstr_parts(char *s, int raw, int ln, Node **tail)
{
    Node *head = 0;
    long n = strlen(s), i = 0;
    char *lit = xalloc(n + 1);
    long nl = 0;
    *tail = 0;
    while (i <= n) {
        int c = i < n ? s[i] : 0;
        if (i == n || (c == '{' && s[i + 1] != '{')) {
            if (nl) {
                char *out = xalloc(nl + 1);
                long m = unescape(lit, nl, out, raw, ln);
                out[m] = 0;
                Node *p = mknode(N_STR, ln);
                p->s = out;
                if (*tail) (*tail)->next = p; else head = p;
                *tail = p;
                nl = 0;
            }
            if (i == n) break;
            /* a field: the expression ends at } ! or : outside brackets and quotes */
            long j = i + 1, depth = 0;
            int q = 0;
            for (; j < n; j++) {
                int d = s[j];
                if (q) { if (d == q) q = 0; continue; }
                if (d == '\'' || d == '"') { q = d; continue; }
                if (d == '(' || d == '[' || d == '{') depth++;
                else if (d == ')' || d == ']' || d == '}') { if (!depth && d == '}') break; depth--; }
                else if (!depth && d == '!' && s[j + 1] != '=') break;
                else if (!depth && d == ':') break;
            }
            if (j >= n) err(ln, "f-string: expecting '}'%s", "");
            char *e = xalloc(j - i);
            memcpy(e, s + i + 1, j - i - 1);
            Node *f = mknode(N_KW, ln);     /* an f-string field: a = expression, n = 1 for !r */
            long k = j - i - 1;
            while (k > 0 && (e[k - 1] == ' ' || e[k - 1] == '\t')) k--;
            if (k > 0 && e[k - 1] == '=' && (k < 2 || !strchr("=!<>", e[k - 2]))) err(ln, "f-string '=' fields are not in Tryton v1%s", "");
            f->a = parse_expr_src(e, ln);
            if (s[j] == '!') {
                if (s[j + 1] == 'r') f->n = 1;
                else if (s[j + 1] == 's') f->n = 2;
                else err(ln, "f-string conversions are !s and !r%s", "");
                j += 2;
            }
            if (s[j] == ':') {
                long start = ++j;
                while (j < n && s[j] != '}' && s[j] != '{') j++;
                if (j == n || s[j] != '}') err(ln, "f-string needs a literal format specification%s", "");
                f->s = xalloc(j - start + 1);
                unescape(s + start, j - start, f->s, raw, ln);
            }
            if (s[j] != '}') err(ln, "f-string: expecting '}'%s", "");
            if (*tail) (*tail)->next = f; else head = f;
            *tail = f;
            i = j + 1;
            continue;
        }
        if (c == '{') { lit[nl++] = '{'; i += 2; continue; }
        if (c == '}') {
            if (s[i + 1] != '}') err(ln, "f-string: single '}' is not allowed%s", "");
            lit[nl++] = '}'; i += 2; continue;
        }
        lit[nl++] = (char)c;
        i++;
    }
    return head;
}

Node *parse_expr_src(char *src, int ln)
{
    Tok *st = toks;
    int sn = ntoks, sp = p_pos;
    while (*src == ' ' || *src == '\t') src++;
    if (!*src) err(ln, "f-string: empty expression not allowed%s", "");
    lex(src, ln);
    p_pos = 0;
    Node *e = p_test();
    if (p_cur()->k != K_NL && p_cur()->k != K_EOF) err(ln, "f-string: bad expression%s", "");
    toks = st;
    ntoks = sn;
    p_pos = sp;
    return e;
}

/* ---- expressions ---- */
static Node *or_test(void);
static Node *comprehension(Node *e, int ln, int kind);

static Node *atom(void)
{
    Tok *t = p_cur();
    int ln = t->line;
    Node *n;
    if (t->k == K_NUM) { p_pos++; n = mknode(N_INT, ln); n->n = t->n; return n; }
    if (t->k == K_BYTES) {
        /* adjacent bytes literals concatenate; s holds n bytes (NULs too) */
        long len = 0;
        for (int i = p_pos; toks[i].k == K_BYTES; i++) len += toks[i].n;
        n = mknode(N_BYTES, ln);
        n->s = xalloc(len + 1);
        while (p_cur()->k == K_BYTES) {
            memcpy(n->s + n->n, p_cur()->s, p_cur()->n);
            n->n += p_cur()->n;
            p_pos++;
        }
        if (p_cur()->k == K_STR || p_cur()->k == K_FSTR) err(ln, "cannot mix bytes and nonbytes literals%s", "");
        return n;
    }
    if (t->k == K_STR || t->k == K_FSTR) {
        /* adjacent literals concatenate; any f-string makes the whole an f-string */
        Node *head = 0, *tail = 0;
        int isf = 0;
        while (p_cur()->k == K_STR || p_cur()->k == K_FSTR) {
            Tok *s = &toks[p_pos++];
            Node *p, *pt;
            if (s->k == K_FSTR) { isf = 1; p = fstr_parts(s->s, (int)s->n, s->line, &pt); }
            else { p = mknode(N_STR, s->line); p->s = s->s; pt = p; }
            if (p_cur()->k == K_BYTES) err(ln, "cannot mix bytes and nonbytes literals%s", "");
            if (!p) continue;
            if (tail) tail->next = p; else head = p;
            tail = pt;
        }
        if (!isf) {
            /* join plain literals */
            long len = 0;
            for (Node *p = head; p; p = p->next) len += strlen(p->s);
            n = mknode(N_STR, ln);
            n->s = xalloc(len + 1);
            for (Node *p = head; p; p = p->next) strcat(n->s, p->s);
            return n;
        }
        n = mknode(N_FSTR, ln);
        n->a = head;
        return n;
    }
    if (t->k == K_NAME) {
        if (p_accept("True")) { n = mknode(N_BOOL, ln); n->n = 1; return n; }
        if (p_accept("False")) { n = mknode(N_BOOL, ln); return n; }
        if (p_accept("None")) return mknode(N_NONE, ln);
        if (p_iskw("lambda")) err(ln, "lambda is not in Tryton v1%s", "");
        if (p_iskw("yield") || p_iskw("await")) err(ln, "%s is not in Tryton v1", t->s);
        n = mknode(N_NAME, ln);
        n->s = p_name();
        return n;
    }
    if (p_accept("(")) {
        if (p_accept(")")) err(ln, "empty tuples are not in Tryton v1%s", "");
        Node *e = p_test();
        if (p_iskw("for")) {
            n = comprehension(e, ln, C_GEN);
            p_expect(")");
            return n;
        }
        if (p_isop(",")) {
            Node *tl = e;
            n = mknode(N_TUPLE, ln);
            n->a = e;
            while (p_accept(",")) {
                if (p_isop(")")) break;
                tl->next = p_test();
                tl = tl->next;
            }
            p_expect(")");
            return n;
        }
        p_expect(")");
        return e;
    }
    if (p_accept("[")) {
        n = mknode(N_LIST, ln);
        Node *tl = 0;
        while (!p_isop("]")) {
            Node *e = p_test();
            if (p_iskw("for")) {
                if (tl) err(ln, "bad list comprehension%s", "");
                n = comprehension(e, ln, C_LIST);
                p_expect("]");
                return n;
            }
            if (tl) tl->next = e; else n->a = e;
            tl = e;
            if (!p_accept(",")) break;
        }
        p_expect("]");
        return n;
    }
    if (p_accept("{")) {
        /* {} and {k: v, ...} are dicts (N_PAIR entries), {a, b} a set */
        Node *tl = 0;
        n = mknode(N_DICT, ln);
        while (!p_isop("}")) {
            if (p_isop("**") || p_isop("*")) err(ln, "unpacking in a dict or set display is not in Tryton v1%s", "");
            Node *e = p_test();
            if (!tl && !p_isop(":")) n->k = N_SET;
            if (n->k == N_DICT) {
                Node *pr = mknode(N_PAIR, e->line);
                p_expect(":");
                pr->a = e;
                pr->b = p_test();
                e = pr;
            }
            if (p_iskw("for")) {
                if (tl) err(ln, "bad dict or set comprehension%s", "");
                n = comprehension(e, ln, n->k == N_SET ? C_SET : C_DICT);
                p_expect("}");
                return n;
            }
            if (tl) tl->next = e; else n->a = e;
            tl = e;
            if (!p_accept(",")) break;
        }
        p_expect("}");
        return n;
    }
    if (p_isop("...")) err(ln, "Ellipsis is not in Tryton v1%s", "");
    err(ln, "unexpected '%s'", p_tokdesc());
    return 0;
}

static Node *primary(void)
{
    Node *n = atom();
    for (;;) {
        int ln = p_line();
        if (p_accept("(")) {
            Node *c = mknode(N_CALL, ln), *tl = 0;
            c->a = n;
            while (!p_isop(")")) {
                Node *e;
                if (p_isop("*") || p_isop("**")) err(ln, "*args and **kwargs are not in Tryton v1%s", "");
                if (p_cur()->k == K_NAME && toks[p_pos + 1].k == K_OP && !strcmp(toks[p_pos + 1].s, "=")) {
                    e = mknode(N_KW, p_line());
                    e->s = p_name();
                    p_pos++;
                    e->a = p_test();
                } else {
                    e = p_test();
                    if (p_iskw("for")) e = comprehension(e, ln, C_GEN);
                }
                if (tl) tl->next = e; else c->b = e;
                tl = e;
                if (!p_accept(",")) break;
            }
            p_expect(")");
            n = c;
        } else if (p_accept("[")) {
            Node *lo = 0, *hi = 0, *st = 0;
            long has = 0;
            if (!p_isop(":")) { lo = p_test(); has |= 1; }
            if (p_accept(":")) {
                Node *s = mknode(N_SLICE, ln);
                if (!p_isop("]") && !p_isop(":")) { hi = p_test(); has |= 2; }
                if (p_accept(":") && !p_isop("]")) { st = p_test(); has |= 4; }
                s->a = n; s->b = lo; s->c = hi; s->d = st; s->n = has;
                n = s;
            } else {
                Node *x = mknode(N_INDEX, ln);
                x->a = n;
                x->b = lo;
                if (p_isop(",")) {
                    /* tuple[str, int]: the index is a tuple */
                    Node *t = mknode(N_TUPLE, ln), *tl = lo;
                    t->a = lo;
                    while (p_accept(",") && !p_isop("]")) { tl->next = p_test(); tl = tl->next; }
                    x->b = t;
                }
                n = x;
            }
            p_expect("]");
        } else if (p_accept(".")) {
            Node *a = mknode(N_ATTR, ln);
            a->a = n;
            a->s = p_name();
            n = a;
        } else return n;
    }
}

static Node *factor(void);

static Node *power(void)
{
    Node *n = primary();
    int ln = p_line();
    if (p_accept("**")) {
        Node *b = mknode(N_BIN, ln);
        b->s = "**"; b->a = n; b->b = factor();
        return b;
    }
    return n;
}

static Node *factor(void)
{
    int ln = p_line();
    if (p_isop("-") || p_isop("+") || p_isop("~")) {
        char *op = toks[p_pos++].s;
        Node *n = mknode(N_UN, ln);
        n->s = op;
        n->a = factor();
        /* fold -literal so that the most negative word is a literal too */
        if (n->a->k == N_INT && op[0] != '~') { n->a->n = op[0] == '-' ? -n->a->n : n->a->n; return n->a; }
        return n;
    }
    return power();
}

static Node *binl(Node *(*sub)(void), char **ops)
{
    Node *n = sub();
    for (;;) {
        int i, ln = p_line();
        for (i = 0; ops[i]; i++) if (p_isop(ops[i])) break;
        if (!ops[i]) return n;
        p_pos++;
        Node *b = mknode(N_BIN, ln);
        b->s = ops[i];
        b->a = n;
        b->b = sub();
        n = b;
    }
}

static char *o_term[] = { "*", "/", "//", "%", "@", 0 };
static char *o_arith[] = { "+", "-", 0 };
static char *o_shift[] = { "<<", ">>", 0 };
static char *o_band[] = { "&", 0 };
static char *o_bxor[] = { "^", 0 };
static char *o_bor[] = { "|", 0 };
static Node *term(void) { return binl(factor, o_term); }
static Node *arith(void) { return binl(term, o_arith); }
static Node *shift(void) { return binl(arith, o_shift); }
static Node *band(void) { return binl(shift, o_band); }
static Node *bxor(void) { return binl(band, o_bxor); }
Node *p_expr_bor(void) { return binl(bxor, o_bor); }

static char *cmpop(void)
{
    static char *ops[] = { "<", ">", "==", ">=", "<=", "!=", 0 };
    for (int i = 0; ops[i]; i++) if (p_isop(ops[i])) { p_pos++; return ops[i]; }
    if (p_iskw("in")) { p_pos++; return "in"; }
    if (p_iskw("not") && toks[p_pos + 1].k == K_NAME && !strcmp(toks[p_pos + 1].s, "in")) { p_pos += 2; return "not in"; }
    if (p_iskw("is")) err(p_line(), "'is' is not in Tryton v1 (use ==)%s", "");
    return 0;
}

static Node *comparison(void)
{
    int ln = p_line();
    Node *first = p_expr_bor(), *tl = first;
    char *op = cmpop();
    if (!op) return first;
    Node *n = mknode(N_CMP, ln);
    n->a = first;
    while (op) {
        Node *e = p_expr_bor();
        e->op = op;
        tl->next = e;
        tl = e;
        op = cmpop();
    }
    return n;
}

static Node *not_test(void)
{
    int ln = p_line();
    if (p_accept("not")) {
        Node *n = mknode(N_NOT, ln);
        n->a = not_test();
        return n;
    }
    return comparison();
}

static Node *and_test(void)
{
    Node *n = not_test();
    while (p_iskw("and")) {
        Node *b = mknode(N_AND, p_line());
        p_pos++;
        b->a = n;
        b->b = not_test();
        n = b;
    }
    return n;
}

static Node *or_test(void)
{
    Node *n = and_test();
    while (p_iskw("or")) {
        Node *b = mknode(N_OR, p_line());
        p_pos++;
        b->a = n;
        b->b = and_test();
        n = b;
    }
    return n;
}

/* the target of a comprehension's for: a name, or names as a tuple */
static Node *comp_target(int ln)
{
    Node *e = p_expr_bor();
    if (!p_isop(",")) return e;
    Node *t = mknode(N_TUPLE, ln), *tl = e;
    t->a = e;
    while (p_accept(",") && !p_iskw("in")) {
        tl->next = p_expr_bor();
        tl = tl->next;
    }
    return t;
}

/* e for x in xs if c for y in ys ...: the clauses are a linked list.
 * Their expressions are test_nocond in Python's grammar (or_test here):
 * a conditional expression needs parentheses, so the 'if' that starts a
 * filter is never taken for one. */
static Node *comprehension(Node *e, int ln, int kind)
{
    Node *n = mknode(N_COMP, ln), *tl = 0;
    int nf = 0;
    n->a = e;
    n->n = kind;
    while (p_iskw("for") || p_iskw("if")) {
        Node *c;
        if (p_accept("for")) {
            c = mknode(N_CFOR, p_line());
            c->a = comp_target(c->line);
            p_expect("in");
            c->b = or_test();
            nf++;
        } else {
            p_pos++;
            c = mknode(N_CIF, p_line());
            c->a = or_test();
        }
        if (tl) tl->next = c; else n->b = c;
        tl = c;
    }
    if (!nf) err(ln, "a comprehension needs a 'for' clause%s", "");
    return n;
}

Node *p_test(void)
{
    Node *n = or_test();
    if (p_iskw("if")) {
        Node *c = mknode(N_IFEXP, p_line());
        p_pos++;
        c->b = n;
        c->a = or_test();
        p_expect("else");
        c->c = p_test();
        return c;
    }
    if (p_isop(":=")) err(p_line(), "':=' is not in Tryton v1%s", "");
    return n;
}

/* a, b, c  (a tuple only when there is a comma) */
Node *p_testlist(void)
{
    int ln = p_line();
    Node *e = p_test();
    if (!p_isop(",")) return e;
    Node *t = mknode(N_TUPLE, ln), *tl = e;
    t->a = e;
    while (p_accept(",")) {
        if (p_cur()->k == K_NL || p_isop("=") || p_isop(")")) break;
        tl->next = p_test();
        tl = tl->next;
    }
    return t;
}
