/* exec.c - running command trees. */
#include "sh.h"
#include <sys/wait.h>
#include <sys/stat.h>
#include <limits.h>
#include <signal.h>

int last_status, interactive, opt_e, opt_x, opt_u, opt_n, opt_f, lineno;
int last_bg, shell_pid, sub_status;
char *shell_zero = "sh";
char *script_name = "sh";
char **posv, **pos_owned;
int posc;
int loop_depth, break_n, cont_n, returning, in_func;
static int in_child;              /* running inside a forked subshell */
static int no_errexit;            /* inside an if/while condition, && or || */

struct func { char *name; struct node *body; struct func *next; };
static struct func *funcs;

void sh_error(char *fmt, char *a, char *b)
{
    fprintf(stderr, "%s: ", script_name);
    if (!interactive && lineno) fprintf(stderr, "line %d: ", lineno);
    fprintf(stderr, fmt, a, b);
    fputc('\n', stderr);
}

void expansion_error(void)
{
    if (!interactive || in_child) exit(2);
}

void pos_free(void)
{
    if (!pos_owned) return;
    for (int i = 1; i < posc; i++) free(pos_owned[i]);
    free(pos_owned);
    pos_owned = 0;
}

void pos_set(int n, char **values)
{
    char **v = xmalloc((n + 2) * sizeof *v);
    v[0] = shell_zero;
    for (int i = 0; i < n; i++) v[i + 1] = xstrdup_(values[i]);
    pos_free();
    posv = pos_owned = v;
    posc = n + 1;
}

static struct func *find_func(char *name)
{
    for (struct func *f = funcs; f; f = f->next) if (!strcmp(f->name, name)) return f;
    return 0;
}

/* the file PATH finds for name (an executable regular file), or 0 */
static char *path_of(char *name, char *buf, int size)
{
    struct stat st;
    if (strchr(name, '/')) return access(name, X_OK) == 0 ? name : 0;
    char *p = get_var("PATH") ? get_var("PATH") : "/bin";
    for (;;) {
        int n = 0;
        while (p[n] && p[n] != ':') n++;
        snprintf(buf, size, "%.*s%s%s", n, p, n ? "/" : "", name);
        if (stat(buf, &st) == 0 && S_ISREG(st.st_mode) && access(buf, X_OK) == 0) return buf;
        if (!p[n]) return 0;
        p += n + 1;
    }
}

/* command -v / -V NAME...: how each would run (POSIX); 1 if one is unknown */
static int command_v(int argc, char **argv, int verbose)
{
    int rc = 0;
    char buf[PATH_MAX];
    for (int i = 0; i < argc; i++) {
        char *name = argv[i], *path;
        if (!verbose && alias_show(name)) continue;
        if (find_func(name)) printf(verbose ? "%s is a function\n" : "%s\n", name);
        else if (is_builtin(name)) printf(verbose ? "%s is a shell builtin\n" : "%s\n", name);
        else if ((path = path_of(name, buf, sizeof buf)) != 0) {
            if (verbose) printf("%s is %s\n", name, path);
            else puts(path);
        } else {
            if (verbose) fprintf(stderr, "%s: not found\n", name);
            rc = 1;
        }
    }
    fflush(stdout);
    return rc;
}

static void child_exit(int st)
{
    fflush(stdout);
    fflush(stderr);
    _exit(st & 255 ? st : (st ? 1 : 0));
}

/* ---- waiting and reporting ---- */

static void report(int st)
{
    int sig = WTERMSIG(st);
    char *what = sig == 9 ? "Killed" : sig == 11 ? "Segmentation fault" : sig == 8 ? "Arithmetic exception" :
                 sig == 4 ? "Illegal instruction" : sig == 15 ? "Terminated" : sig == 3 ? "Quit" :
                 sig == 6 ? "Aborted" : 0;
    if (what) fprintf(stderr, "%s%s\n", what, WCOREDUMP(st) ? " (core dumped)" : "");
}

int status_of(int st) { return WIFSIGNALED(st) ? 128 + WTERMSIG(st) : WEXITSTATUS(st); }

static int wait_pid(int pid)
{
    int st = 0;
    int r;
    do r = waitpid(pid, &st, 0);
    while (r < 0 && errno == EINTR);
    if (r < 0) return 127;
    if (WIFSIGNALED(st) && WTERMSIG(st) != 2) report(st);
    return status_of(st);
}

/* ---- simple commands ---- */

static int is_assign(char *w)
{
    if (!(w[0] == '_' || (w[0] >= 'a' && w[0] <= 'z') || (w[0] >= 'A' && w[0] <= 'Z'))) return 0;
    for (int i = 1; w[i]; i++) {
        if (w[i] == '=') return 1;
        if (!(w[i] == '_' || (w[i] >= 'a' && w[i] <= 'z') || (w[i] >= 'A' && w[i] <= 'Z') ||
              (w[i] >= '0' && w[i] <= '9'))) return 0;
    }
    return 0;
}

static int run_function(struct func *f, struct fields *args)
{
    char **sv_posv = posv;
    int sv_posc = posc;
    char **sv_owned = pos_owned;
    pos_owned = 0;
    pos_set(args->n - 1, args->v + 1);
    in_func++;
    int st = exec_node(f->body);
    in_func--;
    returning = 0;
    pos_free();
    pos_owned = sv_owned;
    posv = sv_posv;
    posc = sv_posc;
    return st;
}

static void exec_external(char **argv)
{
    execvp(argv[0], argv);
    int e = errno;
    if (e == ENOENT) { sh_error("%s: command not found", argv[0], 0); child_exit(127); }
    sh_error("%s: %s", argv[0], strerror(e));
    child_exit(126);
}

static int simple(struct node *n, int forked)
{
    struct fields f;
    memset(&f, 0, sizeof f);
    sub_status = 0;
    int first = 0;
    while (first < n->nwords && is_assign(n->words[first])) first++;
    int slot;
    char *as = alias_text(n->words + first, n->nwords - first, &slot);
    if (as) {
        struct redir_scope rs;
        struct var_save *vs = 0;
        int st = 1;
        if (redir_begin(&rs, n->redir) == 0 &&
            !apply_assignments(n->words, first, 1, &vs))
            st = run_string(as);
        restore_vars(vs);
        redir_end(&rs, 0);
        alias_done(slot);
        free(as);
        return st;
    }
    if (expand_words(n->words + first, n->nwords - first, &f) < 0) {
        fields_free(&f);
        return 2;
    }
    if (opt_x && (f.n || first)) {
        fprintf(stderr, "+");
        for (int i = 0; i < first; i++) fprintf(stderr, " %s", n->words[i]);
        for (int i = 0; i < f.n; i++) fprintf(stderr, " %s", f.v[i]);
        fprintf(stderr, "\n");
    }
    if (!f.n) {
        struct redir_scope rs;
        int st = redir_begin(&rs, n->redir) < 0 ? 1 : 0;
        if (!st) {
            /* a failed assignment is fatal in a non-interactive shell */
            if (apply_assignments(n->words, first, 0, 0)) {
                st = 2;
                if (!interactive || in_child) {
                    redir_end(&rs, 0);
                    fields_free(&f);
                    exit(st);
                }
            } else st = sub_status;            /* assignment-only substitution */
        }
        redir_end(&rs, 0);
        fields_free(&f);
        return st;
    }
    /* command [-p] [-v|-V] NAME [ARG...]: -v/-V say how NAME would run;
     * else NAME runs as a builtin or a program, never a function */
    int nofunc = 0;
    if (!strcmp(f.v[0], "command")) {
        int i = 1, mode = 0;
        for (; i < f.n && f.v[i][0] == '-' && f.v[i][1]; i++) {
            if (!strcmp(f.v[i], "--")) { i++; break; }
            if (!strcmp(f.v[i], "-v")) mode = 1;
            else if (!strcmp(f.v[i], "-V")) mode = 2;
            else if (strcmp(f.v[i], "-p")) { sh_error("command: %s: unknown option", f.v[i], 0); fields_free(&f); return 2; }
        }
        if (mode || i >= f.n) {
            struct redir_scope rs;
            int st = redir_begin(&rs, n->redir) == 0 ? (mode ? command_v(f.n - i, f.v + i, mode == 2) : 0) : 1;
            redir_end(&rs, 0);
            fields_free(&f);
            return st;
        }
        for (int k = 0; k < i; k++) free(f.v[k]);
        memmove(f.v, f.v + i, (f.n - i) * sizeof *f.v);
        f.n -= i;
        f.v[f.n] = 0;
        nofunc = 1;
    }
    struct func *fn = nofunc ? 0 : find_func(f.v[0]);
    int special = is_special_builtin(f.v[0]);
    /* kill is the shell's only with a %job; else /bin/kill runs, as before job control */
    int builtin = is_builtin(f.v[0]) && (strcmp(f.v[0], "kill") || kill_has_job(f.n, f.v));
    if (special || fn || builtin) {
        struct redir_scope rs;
        struct var_save *vs = 0;
        int st = 1, keep = 0;
        int redir_ok = redir_begin(&rs, n->redir) == 0;
        /* VAR=x before a special builtin stays in the shell, unexported;
         * before exec PROG it is PROG's environment, as in dash */
        int exported = !special || (!strcmp(f.v[0], "exec") && f.n > 1);
        if (redir_ok && !apply_assignments(n->words, first, exported, special ? 0 : &vs)) {
            st = fn && !special ? run_function(fn, &f) : run_builtin(f.n, f.v);
            keep = st == 0 && !strcmp(f.v[0], "exec") && f.n == 1;
        } else if ((special || redir_ok) && (!interactive || in_child))
            exit(2);   /* POSIX 2.8.1, as dash: a failed assignment ends a script; a failed redirection only before a special builtin */
        restore_vars(vs);
        redir_end(&rs, keep);
        fields_free(&f);
        return st;
    }
    fflush(stdout);
    struct job *j = 0;
    if (!forked && jobctl && !in_child && !(j = job_new(0, f.v, f.n))) { fields_free(&f); return 1; }
    int pid = forked ? 0 : fork();
    if (pid < 0) { sh_error("fork: %s", strerror(errno), 0); if (j) job_free(j); fields_free(&f); return 1; }
    if (pid == 0) {
        if (j) job_child(j, 1);
        if (redir_child(n->redir) < 0 || apply_assignments(n->words, first, 1, 0))
            child_exit(1);
        exec_external(f.v);
    }
    int st;
    if (j) { job_parent(j, pid); st = job_wait(j); }
    else st = wait_pid(pid);
    fields_free(&f);
    return st;
}

/* ---- pipelines ---- */

static int stages(struct node *n)
{
    return n->kind == N_PIPE ? stages(n->a) + stages(n->b) : 1;
}

static void flatten(struct node *n, struct node **v, int *k)
{
    if (n->kind == N_PIPE) { flatten(n->a, v, k); flatten(n->b, v, k); }
    else v[(*k)++] = n;
}

static int pipeline(struct node *n)
{
    int count = stages(n), k = 0, fdin = -1, started = 0, st = 0;
    struct job *j = 0;
    if (jobctl && !in_child && !(j = job_new(n, 0, 0))) return 1;
    struct node **cmds = xmalloc(count * sizeof *cmds);
    int *pids = xmalloc(count * sizeof *pids);
    flatten(n, cmds, &k);
    fflush(stdout);
    for (int i = 0; i < k; i++) {
        int pfd[2];
        int more = i + 1 < k;
        if (more && pipe(pfd) < 0) {
            sh_error("pipe: %s", strerror(errno), 0);
            break;
        }
        int pid = fork();
        if (pid < 0) {
            sh_error("fork: %s", strerror(errno), 0);
            if (more) { close(pfd[0]); close(pfd[1]); }
            break;
        }
        if (!pid) {
            if (j) job_child(j, 1);
            in_child = 1;
            if (more) close(pfd[0]);
            if (fdin >= 0 && fdin != 0) { dup2(fdin, 0); close(fdin); }
            if (more && pfd[1] != 1) { dup2(pfd[1], 1); close(pfd[1]); }
            if (cmds[i]->kind == N_SIMPLE) child_exit(simple(cmds[i], 1));
            child_exit(exec_node(cmds[i]));
        }
        if (j) job_parent(j, pid);
        pids[started++] = pid;
        if (fdin >= 0) close(fdin);
        fdin = more ? pfd[0] : -1;
        if (more) close(pfd[1]);
    }
    if (fdin >= 0) close(fdin);
    if (started != k)
        for (int i = 0; i < started; i++) kill(pids[i], SIGTERM);
    if (j && started) st = job_wait(j);
    else if (j) job_free(j);
    else for (int i = 0; i < started; i++) st = wait_pid(pids[i]);
    free(pids);
    free(cmds);
    return started == k ? st : 1;
}

/* ---- compound commands ---- */

static int loop_control(void)
{
    if (break_n > 0) { break_n--; return 1; }
    if (cont_n > 0) { cont_n--; return cont_n > 0 ? 1 : 2; }
    return 0;
}

static int cond(struct node *n)
{
    no_errexit++;
    int st = exec_node(n);
    no_errexit--;
    return st;
}

static int compound(struct node *n)
{
    int st = 0;
    switch (n->kind) {
    case N_IF:
        if (cond(n->a) == 0) return exec_node(n->b);
        return n->c ? exec_node(n->c) : 0;
    case N_WHILE: case N_UNTIL:
        loop_depth++;
        for (;;) {
            int c = cond(n->a);
            if (sh_intr || returning || (n->kind == N_WHILE ? c != 0 : c == 0)) break;
            st = exec_node(n->b);
            int lc = loop_control();
            if (lc == 1 || returning) break;
        }
        loop_depth--;
        return st;
    case N_FOR: {
        struct fields f;
        memset(&f, 0, sizeof f);
        if (n->haslist) {
            if (expand_words(n->words, n->nwords, &f) < 0) { fields_free(&f); return 2; }
        } else for (int i = 1; i < posc; i++) fields_add(&f, xstrdup_(posv[i]));
        loop_depth++;
        for (int i = 0; i < f.n && !sh_intr; i++) {
            if (set_var(n->name, f.v[i])) { st = 1; break; }
            st = exec_node(n->b);
            int lc = loop_control();
            if (lc == 1 || returning) break;
        }
        loop_depth--;
        fields_free(&f);
        return st;
    }
    case N_CASE: {
        char *w = expand_one(n->name);
        if (!w) return 2;
        for (struct caseitem *c = n->cases; c; c = c->next)
            for (int i = 0; i < c->npats; i++) {
                char *p = expand_pattern(c->pats[i]);
                if (!p) { free(w); return 2; }
                int m = glob_match(p, w);
                free(p);
                if (m) { free(w); return c->body ? exec_node(c->body) : 0; }
            }
        free(w);
        return 0;
    }
    case N_BRACE:
        return exec_node(n->a);
    case N_SUB: {
        fflush(stdout);
        struct job *j = 0;
        if (jobctl && !in_child && !(j = job_new(n, 0, 0))) return 1;
        int pid = fork();
        if (pid == 0) {
            if (j) job_child(j, 1);
            in_child = 1;
            child_exit(exec_node(n->a));
        }
        if (pid < 0) { sh_error("fork: %s", strerror(errno), 0); if (j) job_free(j); return 1; }
        if (!j) return wait_pid(pid);
        job_parent(j, pid);
        return job_wait(j);
    }
    }
    return 0;
}

volatile int sh_intr;

int exec_node(struct node *n)
{
    int st = 0, check_e = 0;
    if (!n) return 0;
    if (sh_intr) return last_status = 130;
    if (break_n || cont_n || returning) return last_status;
    if (n->line) lineno = n->line;
    switch (n->kind) {
    case N_SIMPLE: st = simple(n, 0); check_e = 1; break;
    case N_PIPE: st = pipeline(n); check_e = 1; break;
    case N_NOT: no_errexit++; st = !exec_node(n->a); no_errexit--; break;
    case N_AND:
        no_errexit++;
        st = exec_node(n->a);
        no_errexit--;
        if (st == 0) st = exec_node(n->b);
        break;
    case N_OR:
        no_errexit++;
        st = exec_node(n->a);
        no_errexit--;
        if (st != 0) st = exec_node(n->b);
        break;
    case N_SEQ: exec_node(n->a); st = exec_node(n->b); break;
    case N_BG: {
        fflush(stdout);
        struct job *j = 0;
        if (jobctl && !in_child && !(j = job_new(n->a, 0, 0))) { st = 1; check_e = 1; break; }
        int pid = fork();
        if (pid == 0) {
            int fd = -1;
            if (j) job_child(j, 0);        /* job control: the terminal stays its input (SIGTTIN) */
            else {
                if (interactive) setpgid(0, 0);
                fd = open("/dev/null", O_RDONLY);
            }
            in_child = 1;
            if (fd >= 0 && fd != 0) { dup2(fd, 0); close(fd); }
            /* a simple command runs in this child itself, so $! is its pid
             * (a service's pid file names the program, not a shell) */
            if (n->a->kind == N_SIMPLE) child_exit(simple(n->a, 1));
            child_exit(exec_node(n->a));
        }
        if (pid < 0) { sh_error("fork: %s", strerror(errno), 0); if (j) job_free(j); st = 1; check_e = 1; break; }
        last_bg = pid;
        if (j) { job_parent(j, pid); job_background(j); }
        else if (interactive) fprintf(stderr, "[%d]\n", pid);
        st = 0;
        break;
    }
    case N_FUNC: {
        struct func *f = find_func(n->name);
        if (!f) { f = xmalloc(sizeof(struct func)); f->name = xstrdup_(n->name); f->next = funcs; funcs = f; }
        else free_node(f->body);
        f->body = n->a;
        n->a = 0;                                   /* the function keeps the tree */
        st = 0;
        break;
    }
    default:
        if (n->redir) {
            struct redir_scope rs;
            if (redir_begin(&rs, n->redir) < 0) { st = 1; check_e = 1; }
            else st = compound(n);
            redir_end(&rs, 0);
        } else st = compound(n);
        if (n->kind == N_SUB) check_e = 1;
        break;
    }
    last_status = st;
    if (opt_e && st != 0 && !no_errexit && check_e) {
        fflush(stdout);
        exit(st);
    }
    return st;
}

/* run source text: parse and execute one complete command at a time */
int run_string(char *src)
{
    struct lexer L;
    int status;
    lex_init(&L, src);
    lex_next(&L);
    for (;;) {
        struct node *n = parse_complete(&L, &status);
        if (status == P_EOF) break;
        if (status != P_OK) {
            if (status == P_INCOMPLETE) sh_error("unexpected end of input", 0, 0);
            last_status = 2;
            break;
        }
        if (!opt_n) exec_node(n);
        free_node(n);
        if (break_n || cont_n || returning) break;
    }
    lex_free(&L);
    return last_status;
}

/* $(cmd): run in a subshell, return its output minus trailing newlines */
char *capture(char *cmd)
{
    int p[2];
    if (pipe(p) < 0) { sh_error("pipe: %s", strerror(errno), 0); return 0; }
    fflush(stdout);
    int pid = fork();
    if (pid == 0) {
        in_child = 1;
        close(p[0]);
        dup2(p[1], 1);
        if (p[1] != 1) close(p[1]);
        child_exit(run_string(cmd));                /* set -e holds inside, as in dash */
    }
    close(p[1]);
    if (pid < 0) { close(p[0]); sh_error("fork: %s", strerror(errno), 0); return 0; }
    long cap = 256, n = 0;
    char *buf = xmalloc(cap);
    for (;;) {
        if (n + 243 > cap) {
            char *nb = xmalloc(cap * 2);
            memcpy(nb, buf, n);
            free(buf);
            buf = nb;
            cap *= 2;
        }
        long r = read(p[0], buf + n, 243);
        if (r <= 0) break;
        n += r;
    }
    close(p[0]);
    sub_status = wait_pid(pid);
    while (n > 0 && buf[n - 1] == '\n') n--;
    buf[n] = 0;
    return buf;
}
