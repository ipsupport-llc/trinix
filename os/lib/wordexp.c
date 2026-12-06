/* wordexp.c - <wordexp.h>: the shell expands, libc checks first.
 *
 * The words are the argument of `sh -c 'eval "set -- $1"; ...'`, and
 * the shell prints each resulting word followed by a separator (code
 * 1, from the environment: its printf has no \0) into a pipe. Before
 * that, scan() walks the words as the shell's lexer would (quotes,
 * backslashes, $( ), $(( )), ${ }, backquotes) to refuse what wordexp
 * must refuse without running anything.
 */
#include <wordexp.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/wait.h>

#define SEP 1

static int scan(const char *s, long *i, int nocmd, int close);

/* s[*i] is the '$' of $( $(( or ${: on return *i is at its end */
static int subst(const char *s, long *i, int nocmd)
{
    int brace = s[*i + 1] == '{';
    if (!brace && s[*i + 2] != '(' && nocmd) return WRDE_CMDSUB;
    *i += 2;
    return scan(s, i, nocmd, brace ? '}' : ')');
}

/* from s[*i] to the close character at depth 0 (0: the end of the
 * words); unquoted specials are refused only at the top. Inside ${ }
 * a ' quotes nothing, as in the shell's lexer (lex_nested): the first
 * } ends it there, and what follows is checked as the shell will see
 * it ("${x:-'}$(cmd)'}" runs cmd) */
static int scan(const char *s, long *i, int nocmd, int close)
{
    int q = 0, depth = 0;
    for (; s[*i]; (*i)++) {
        char c = s[*i];
        if (q == '\'') { if (c == '\'') q = 0; continue; }
        if (c == '\\') {
            if (!s[*i + 1]) return WRDE_SYNTAX;
            (*i)++;
            continue;
        }
        if (c == '`') {
            if (nocmd) return WRDE_CMDSUB;
            for ((*i)++; s[*i] && s[*i] != '`'; (*i)++) if (s[*i] == '\\' && s[*i + 1]) (*i)++;
            if (!s[*i]) return WRDE_SYNTAX;
            continue;
        }
        if (c == '$' && (s[*i + 1] == '(' || s[*i + 1] == '{')) {
            int r = subst(s, i, nocmd);
            if (r) return r;
            continue;
        }
        if (q == '"') { if (c == '"') q = 0; continue; }
        if ((c == '\'' && close != '}') || c == '"') { q = c; continue; }
        if (close) {                    /* inside $( ), ${ }: their own parentheses nest */
            if (c == (close == ')' ? '(' : '{')) depth++;
            else if (c == close && depth-- == 0) return 0;
            continue;
        }
        if (strchr("\n|&;<>(){}", c)) return WRDE_BADCHAR;
    }
    return WRDE_SYNTAX * (q || close);
}

/* the words as the shell expands them, each followed by SEP; 0 and
 * *err when it failed */
static char *expand(const char *words, int flags, int *err, long *len)
{
    static char *script = "eval \"set -- $1\" || exit 1; for w in \"$@\"; do printf %s%s \"$w\" \"$WRDE_SEP\"; done";
    static char *uscript = "set -u; eval \"set -- $1\" || exit 1; for w in \"$@\"; do printf %s%s \"$w\" \"$WRDE_SEP\"; done";
    int p[2], st;
    if (pipe(p) < 0) { *err = WRDE_NOSPACE; return 0; }
    int c = fork();
    if (c < 0) {
        close(p[0]);
        close(p[1]);
        *err = WRDE_NOSPACE;
        return 0;
    }
    if (c == 0) {
        char sep[2];
        close(p[0]);
        dup2(p[1], 1);
        close(p[1]);
        if (!(flags & WRDE_SHOWERR)) {
            int n = open("/dev/null", O_WRONLY);
            if (n >= 0) { dup2(n, 2); close(n); }
        }
        sep[0] = SEP;
        sep[1] = 0;
        setenv("WRDE_SEP", sep, 1);
        execl("/bin/sh", "sh", "-c", flags & WRDE_UNDEF ? uscript : script, "sh", (char *)words, (char *)0);
        _exit(127);
    }
    close(p[1]);
    long n = 0, cap = 256, k;
    char *b = malloc(cap + 1);
    while (b && (k = read(p[0], b + n, cap - n)) > 0) {
        n += k;
        if (n == cap) {
            char *nb = realloc(b, cap * 2 + 1);
            if (!nb) { free(b); b = 0; break; }
            b = nb;
            cap *= 2;
        }
    }
    close(p[0]);
    waitpid(c, &st, 0);
    if (!b) { *err = WRDE_NOSPACE; return 0; }
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
        free(b);
        *err = flags & WRDE_UNDEF ? WRDE_BADVAL : WRDE_SYNTAX;
        return 0;
    }
    b[n] = 0;
    *len = n;
    return b;
}

void wordfree(wordexp_t *we)
{
    if (!we->we_wordv) return;
    for (size_t i = 0; i < we->we_wordc; i++) free(we->we_wordv[we->we_offs + i]);
    free(we->we_wordv);
    we->we_wordv = 0;
    we->we_wordc = 0;
}

int wordexp(const char *words, wordexp_t *we, int flags)
{
    long i = 0, n = 0, k = 0;
    int err;
    if (flags & WRDE_REUSE) wordfree(we);
    if (!(flags & WRDE_APPEND)) {
        we->we_wordc = 0;
        we->we_wordv = 0;
        if (!(flags & WRDE_DOOFFS)) we->we_offs = 0;
    }
    if ((err = scan(words, &i, flags & WRDE_NOCMD, 0)) != 0) return err;
    char *out = expand(words, flags, &err, &n);
    if (!out) return err;
    for (i = 0; i < n; i++) if (out[i] == SEP) k++;
    size_t offs = we->we_offs, old = we->we_wordc;
    char **v = realloc(we->we_wordv, (offs + old + k + 1) * sizeof(char *));
    if (!v) { free(out); return WRDE_NOSPACE; }
    if (!we->we_wordv) for (size_t j = 0; j < offs; j++) v[j] = 0;
    we->we_wordv = v;
    char *w = out;
    for (i = 0; i < n; i++) {
        if (out[i] != SEP) continue;
        out[i] = 0;
        if (!(v[offs + we->we_wordc] = strdup(w))) {   /* no words of this call stay */
            while (we->we_wordc > old) free(v[offs + --we->we_wordc]);
            v[offs + old] = 0;
            free(out);
            return WRDE_NOSPACE;
        }
        we->we_wordc++;
        w = out + i + 1;
    }
    v[offs + we->we_wordc] = 0;
    free(out);
    return 0;
}
