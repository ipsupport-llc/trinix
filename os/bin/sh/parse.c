/* parse.c - shell grammar (a POSIX sh subset):
 *
 *   complete := list NL
 *   list     := and_or { (';' | '&' | NL) and_or }
 *   and_or   := pipeline { ('&&' | '||') NL* pipeline }
 *   pipeline := ['!'] command { '|' NL* command }
 *   command  := simple | if | while | until | for | case | '{' list '}'
 *             | '(' list ')' | name '(' ')' command      [redirections]
 */
#include "sh.h"

static struct lexer *L;
static int perr;                 /* P_OK, P_INCOMPLETE, P_ERROR */

void *xmalloc(long n)
{
    void *p = malloc(n);
    if (!p) { fprintf(stderr, "sh: out of memory\n"); exit(2); }
    memset(p, 0, n);
    return p;
}

char *xstrdup_(char *s)
{
    char *p = xmalloc(strlen(s) + 1);
    strcpy(p, s);
    return p;
}

static struct node *mk(int kind)
{
    struct node *n = xmalloc(sizeof(struct node));
    n->kind = kind;
    n->line = L->line;
    return n;
}

static char *tokname(void)
{
    switch (L->tok) {
    case T_WORD: return L->text;
    case T_NL: return "newline";
    case T_SEMI: return ";";
    case T_DSEMI: return ";;";
    case T_AMP: return "&";
    case T_AND: return "&&";
    case T_OR: return "||";
    case T_PIPE: return "|";
    case T_LPAR: return "(";
    case T_RPAR: return ")";
    case T_REDIR: return L->text;
    }
    return "end of input";
}

static void syntax(void)
{
    if (perr) return;
    if (L->tok == T_EOF || L->incomplete) { perr = P_INCOMPLETE; return; }
    char line[16];
    snprintf(line, sizeof line, "%d", L->line);
    fprintf(stderr, "sh: line %s: syntax error near '%s'\n", line, tokname());
    perr = P_ERROR;
}

static int word_is(char *kw) { return L->tok == T_WORD && !strcmp(L->text, kw); }

static void skip_nl(void) { while (L->tok == T_NL) lex_next(L); }

static int expect_word(char *kw)
{
    skip_nl();
    if (word_is(kw)) { lex_next(L); return 1; }
    syntax();
    return 0;
}

static int terminator(void)
{
    if (L->tok == T_EOF || L->tok == T_RPAR || L->tok == T_DSEMI) return 1;
    if (L->tok != T_WORD) return 0;
    char *t = L->text;
    return !strcmp(t, "then") || !strcmp(t, "else") || !strcmp(t, "elif") || !strcmp(t, "fi") ||
           !strcmp(t, "do") || !strcmp(t, "done") || !strcmp(t, "esac") || !strcmp(t, "}");
}

static struct node *list(int top);
static struct node *command(void);

static void add_word(char ***v, int *n, char *w)
{
    char **nv = xmalloc((*n + 2) * sizeof(char *));
    for (int i = 0; i < *n; i++) nv[i] = (*v)[i];
    nv[*n] = w;
    nv[*n + 1] = 0;
    free(*v);
    *v = nv;
    (*n)++;
}

static int redirection(struct redir **list_)
{
    char *op = xstrdup_(L->text);
    int fd = L->rfd;
    lex_next(L);
    if (L->tok != T_WORD) { free(op); syntax(); return 0; }
    struct redir *r = xmalloc(sizeof(struct redir));
    if (!strcmp(op, "<")) r->kind = R_IN;
    else if (!strcmp(op, ">")) r->kind = R_OUT;
    else if (!strcmp(op, ">>")) r->kind = R_APPEND;
    else if (!strcmp(op, ">&")) r->kind = R_DUPOUT;
    else if (!strcmp(op, "<&")) r->kind = R_DUPIN;
    else if (!strcmp(op, "<>")) r->kind = R_INOUT;
    else r->kind = R_HEREDOC;
    r->fd = fd >= 0 ? fd : (r->kind == R_IN || r->kind == R_DUPIN || r->kind == R_HEREDOC || r->kind == R_INOUT) ? 0 : 1;
    if (r->kind == R_HEREDOC) {
        /* the delimiter, quotes removed; quoting turns off expansion */
        r->strip_tabs = !strcmp(op, "<<-");
        char *w = L->text, *d = xmalloc(strlen(w) + 1);
        int k = 0, quote = 0;
        for (int i = 0; w[i]; i++) {
            int ch = w[i];
            if (ch == quote) { quote = 0; continue; }
            if (!quote && (ch == '\'' || ch == '"')) { quote = ch; r->quoted = 1; continue; }
            if (ch == '\\' && w[i + 1] &&
                (!quote || (quote == '"' && strchr("$`\"\\", w[i + 1])))) {
                ch = w[++i];
                r->quoted = 1;
            }
            d[k++] = ch;
        }
        d[k] = 0;
        r->word = d;
        if (L->npending == L->pending_cap) {
            int cap = L->pending_cap ? L->pending_cap * 2 : 8;
            struct redir **v = xmalloc(cap * sizeof *v);
            if (L->npending) memcpy(v, L->pending_heredoc, L->npending * sizeof *v);
            free(L->pending_heredoc);
            L->pending_heredoc = v;
            L->pending_cap = cap;
        }
        L->pending_heredoc[L->npending++] = r;
    } else r->word = xstrdup_(L->text);
    free(op);
    lex_next(L);
    struct redir **pp = list_;
    while (*pp) pp = &(*pp)->next;
    *pp = r;
    return 1;
}

static void redirections(struct node *n)
{
    while (L->tok == T_REDIR && !perr) redirection(&n->redir);
}

static struct node *simple(void)
{
    struct node *n = mk(N_SIMPLE);
    while (!perr) {
        if (L->tok == T_WORD) {
            add_word(&n->words, &n->nwords, xstrdup_(L->text));
            lex_next(L);
            if (n->nwords == 1 && L->tok == T_LPAR && !n->redir) {
                /* name () command : function definition */
                lex_next(L);
                if (L->tok != T_RPAR) { syntax(); break; }
                lex_next(L);
                skip_nl();
                struct node *f = mk(N_FUNC);
                f->name = n->words[0];
                free(n->words);
                free(n);
                f->a = command();
                return f;
            }
        } else if (L->tok == T_REDIR) redirection(&n->redir);
        else break;
    }
    if (!n->nwords && !n->redir) { free(n); syntax(); return 0; }
    return n;
}

static struct node *if_clause(void)
{
    struct node *n = mk(N_IF);
    lex_next(L);
    n->a = list(0);
    if (!expect_word("then")) return n;
    n->b = list(0);
    skip_nl();
    if (word_is("elif")) {
        n->c = if_clause();            /* consumes through 'fi' */
        return n;
    }
    if (word_is("else")) { lex_next(L); n->c = list(0); }
    expect_word("fi");
    return n;
}

static struct node *loop_clause(int kind)
{
    struct node *n = mk(kind);
    lex_next(L);
    n->a = list(0);
    if (!expect_word("do")) return n;
    n->b = list(0);
    expect_word("done");
    return n;
}

static struct node *for_clause(void)
{
    struct node *n = mk(N_FOR);
    lex_next(L);
    if (L->tok != T_WORD) { syntax(); return n; }
    n->name = xstrdup_(L->text);
    lex_next(L);
    skip_nl();
    if (word_is("in")) {
        n->haslist = 1;
        lex_next(L);
        while (L->tok == T_WORD) { add_word(&n->words, &n->nwords, xstrdup_(L->text)); lex_next(L); }
        if (L->tok == T_SEMI || L->tok == T_NL) lex_next(L);
        else { syntax(); return n; }
    } else if (L->tok == T_SEMI) lex_next(L);
    if (!expect_word("do")) return n;
    n->b = list(0);
    expect_word("done");
    return n;
}

static struct node *case_clause(void)
{
    struct node *n = mk(N_CASE);
    lex_next(L);
    if (L->tok != T_WORD) { syntax(); return n; }
    n->name = xstrdup_(L->text);
    lex_next(L);
    if (!expect_word("in")) return n;
    struct caseitem **tail = &n->cases;
    for (;;) {
        skip_nl();
        if (word_is("esac") || perr) break;
        if (L->tok == T_LPAR) lex_next(L);
        struct caseitem *ci = xmalloc(sizeof(struct caseitem));
        for (;;) {
            if (L->tok != T_WORD) { syntax(); return n; }
            add_word(&ci->pats, &ci->npats, xstrdup_(L->text));
            lex_next(L);
            if (L->tok == T_PIPE) { lex_next(L); continue; }
            break;
        }
        if (L->tok != T_RPAR) { syntax(); return n; }
        lex_next(L);
        skip_nl();
        /* an empty item ("pat) ;;", POSIX's compound_list is optional there) */
        ci->body = L->tok == T_DSEMI || word_is("esac") ? 0 : list(0);
        *tail = ci;
        tail = &ci->next;
        skip_nl();
        if (L->tok == T_DSEMI) { lex_next(L); continue; }
        if (word_is("esac")) break;
        syntax();
        return n;
    }
    expect_word("esac");
    return n;
}

static struct node *command(void)
{
    struct node *n;
    if (perr) return 0;
    if (L->tok == T_LPAR) {
        n = mk(N_SUB);
        lex_next(L);
        n->a = list(0);
        skip_nl();
        if (L->tok != T_RPAR) { syntax(); return n; }
        lex_next(L);
    } else if (word_is("{")) {
        n = mk(N_BRACE);
        lex_next(L);
        n->a = list(0);
        expect_word("}");
    } else if (word_is("if")) n = if_clause();
    else if (word_is("while")) n = loop_clause(N_WHILE);
    else if (word_is("until")) n = loop_clause(N_UNTIL);
    else if (word_is("for")) n = for_clause();
    else if (word_is("case")) n = case_clause();
    else if (L->tok == T_WORD || L->tok == T_REDIR) return simple();
    else { syntax(); return 0; }
    redirections(n);
    return n;
}

static struct node *pipeline(void)
{
    int bang = 0;
    if (word_is("!")) { bang = 1; lex_next(L); }
    struct node *n = command();
    while (!perr && L->tok == T_PIPE) {
        lex_next(L);
        skip_nl();
        struct node *p = mk(N_PIPE);
        p->a = n;
        p->b = command();
        n = p;
    }
    if (bang) { struct node *x = mk(N_NOT); x->a = n; n = x; }
    return n;
}

static struct node *and_or(void)
{
    struct node *n = pipeline();
    while (!perr && (L->tok == T_AND || L->tok == T_OR)) {
        struct node *x = mk(L->tok == T_AND ? N_AND : N_OR);
        lex_next(L);
        skip_nl();
        x->a = n;
        x->b = pipeline();
        n = x;
    }
    return n;
}

/* top: a newline ends the list (one complete command) */
static struct node *list(int top)
{
    struct node *n = 0;
    if (!top) skip_nl();
    while (!perr && !terminator() && !(top && L->tok == T_NL)) {
        struct node *c = and_or();
        if (perr) break;
        if (L->tok == T_AMP) { struct node *b = mk(N_BG); b->a = c; c = b; }
        if (n) { struct node *s = mk(N_SEQ); s->a = n; s->b = c; n = s; } else n = c;
        if (L->tok == T_SEMI || L->tok == T_AMP) {
            lex_next(L);
            if (!top) skip_nl();                   /* "cmd &" or "cmd;" ends a line in a body */
        } else if (L->tok == T_NL) { if (top) break; skip_nl(); }
        else break;
    }
    if (!n && !perr && !top && terminator()) syntax();     /* empty body */
    return n;
}

struct node *parse_complete(struct lexer *lx, int *status)
{
    L = lx;
    perr = 0;
    skip_nl();
    if (L->error) {
        sh_error("invalid redirection descriptor", 0, 0);
        *status = P_ERROR;
        return 0;
    }
    if (L->tok == T_EOF) { *status = L->incomplete ? P_INCOMPLETE : P_EOF; return 0; }
    struct node *n = list(1);
    if (L->error && !perr) {
        sh_error("invalid redirection descriptor", 0, 0);
        perr = P_ERROR;
    }
    if (!perr && L->tok == T_NL) { if (L->incomplete) perr = P_INCOMPLETE; }
    else if (!perr && L->tok != T_EOF) syntax();
    if (!perr && L->incomplete) perr = P_INCOMPLETE;
    if (!perr && L->npending) perr = P_INCOMPLETE;
    *status = perr;
    if (perr) { free_node(n); return 0; }
    return n;
}

void free_node(struct node *n)
{
    if (!n) return;
    for (int i = 0; i < n->nwords; i++) free(n->words[i]);
    free(n->words);
    for (struct redir *r = n->redir, *nx; r; r = nx) { nx = r->next; free(r->word); free(r); }
    free_node(n->a);
    free_node(n->b);
    free_node(n->c);
    free(n->name);
    for (struct caseitem *c = n->cases, *nx; c; c = nx) {
        nx = c->next;
        for (int i = 0; i < c->npats; i++) free(c->pats[i]);
        free(c->pats);
        free_node(c->body);
        free(c);
    }
    free(n);
}
