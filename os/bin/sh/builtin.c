/* builtin.c - built-in commands and the shell's main loop. */
#include <limits.h>
#include "sh.h"
#include <sys/stat.h>
#include <sys/wait.h>
#include <signal.h>
#include <sys/resource.h>

static char *builtins[] = {
    ":", "true", "false", "cd", "pwd", "exit", "export", "readonly", "unset", "set", "shift", "read",
    "test", "[", "echo", "printf", "source", ".", "eval", "exec", "wait", "type", "help", "alias", "unalias", "command",
    "break", "continue", "return", "history", "umask", "ulimit", "jobs", "fg", "bg", "kill", 0
};

/* ---- ulimit [-HS] [-a | -c | -f | -n] [N | unlimited], as bash ---- */

static struct ulim { char opt; int res; char *what; } ulims[] = {
    { 'c', RLIMIT_CORE, "core file size          (blocks, -c)" },
    { 'f', RLIMIT_FSIZE, "file size               (blocks, -f)" },
    { 'n', RLIMIT_NOFILE, "open files                      (-n)" },
    { 0, 0, 0 }
};

static void ulim_show(long v)
{
    if (v == RLIM_INFINITY) printf("unlimited\n");
    else printf("%ld\n", v);
}

static int b_ulimit(int argc, char **argv)
{
    int hard = 0, soft = 0, all = 0, i = 1;
    struct ulim *u = &ulims[1];                   /* -f when none is named, as POSIX says */
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++)
        for (char *o = argv[i] + 1; *o; o++) {
            struct ulim *k = ulims;
            while (k->opt && k->opt != *o) k++;
            if (*o == 'H') hard = 1;
            else if (*o == 'S') soft = 1;
            else if (*o == 'a') all = 1;
            else if (k->opt) u = k;
            else { sh_error("ulimit: -%s: invalid option", o, 0); return 2; }
        }
    struct rlimit r;
    if (all) {
        for (struct ulim *k = ulims; k->opt; k++) {
            if (getrlimit(k->res, &r) < 0) continue;
            printf("%s ", k->what);
            ulim_show(hard ? r.rlim_max : r.rlim_cur);
        }
        return 0;
    }
    if (getrlimit(u->res, &r) < 0) { sh_error("ulimit: %s", strerror(errno), 0); return 1; }
    if (i >= argc) { ulim_show(hard ? r.rlim_max : r.rlim_cur); return 0; }
    long v;
    char *e;
    if (!strcmp(argv[i], "unlimited")) v = RLIM_INFINITY;
    else if (!strcmp(argv[i], "hard")) v = r.rlim_max;
    else if (!strcmp(argv[i], "soft")) v = r.rlim_cur;
    else {
        v = strtol(argv[i], &e, 10);
        if (*e || v < 0) { sh_error("ulimit: %s: invalid number", argv[i], 0); return 1; }
    }
    if (!hard && !soft) hard = soft = 1;          /* both, as bash */
    if (hard) r.rlim_max = v;
    if (soft) r.rlim_cur = v;
    if (u->res == RLIMIT_FSIZE && v != RLIM_INFINITY) errno = EINVAL;   /* trinix has no file size limit */
    else if (setrlimit(u->res, &r) == 0) return 0;
    char what[64];
    snprintf(what, sizeof what, "%s", u->what);
    char *sp = strstr(what, "  ");
    if (sp) *sp = 0;
    fprintf(stderr, "%s: ulimit: %s: cannot modify limit: %s\n", script_name, what, strerror(errno));
    return 1;
}

int is_builtin(char *name)
{
    for (int i = 0; builtins[i]; i++) if (!strcmp(builtins[i], name)) return 1;
    return 0;
}

/* ---- test / [ ---- */

static int targc, tpos;
static char **targv;

static int t_or(void);

static int t_prim(void)
{
    if (tpos >= targc) return 0;
    char *a = targv[tpos];
    if (!strcmp(a, "!")) { tpos++; return !t_prim(); }
    if (!strcmp(a, "(")) {
        tpos++;
        int v = t_or();
        if (tpos < targc && !strcmp(targv[tpos], ")")) tpos++;
        return v;
    }
    if (a[0] == '-' && a[1] && !a[2] && tpos + 1 < targc &&
        !(tpos + 2 < targc && targv[tpos + 2][0] == '-' && strlen(targv[tpos + 2]) == 3)) {
        char *s = targv[tpos + 1];
        struct stat st;
        int c = a[1], known = 1, v = 0;
        switch (c) {
        case 'n': v = s[0] != 0; break;
        case 'z': v = s[0] == 0; break;
        case 'e': v = stat(s, &st) == 0; break;
        case 'f': v = stat(s, &st) == 0 && st.st_type == T_FILE; break;
        case 'd': v = stat(s, &st) == 0 && st.st_type == T_DIR; break;
        case 'c': v = stat(s, &st) == 0 && st.st_type == T_DEV; break;
        case 'h': case 'L': v = lstat(s, &st) == 0 && st.st_type == T_SYMLINK; break;
        case 's': v = stat(s, &st) == 0 && st.st_size > 0; break;
        case 'r': case 'w': case 'x': v = access(s, 0) == 0; break;
        case 't': v = isatty(atoi(s)); break;
        default: known = 0;
        }
        if (known) { tpos += 2; return v; }
    }
    if (tpos + 2 < targc + 0 && tpos + 2 <= targc - 1 + 1) {
        char *op = targv[tpos + 1], *b = targv[tpos + 2];
        int r = -1;
        long x = atol(a), y = atol(b);
        if (!strcmp(op, "=") || !strcmp(op, "==")) r = !strcmp(a, b);
        else if (!strcmp(op, "!=")) r = strcmp(a, b) != 0;
        else if (!strcmp(op, "-eq")) r = x == y;
        else if (!strcmp(op, "-ne")) r = x != y;
        else if (!strcmp(op, "-lt")) r = x < y;
        else if (!strcmp(op, "-le")) r = x <= y;
        else if (!strcmp(op, "-gt")) r = x > y;
        else if (!strcmp(op, "-ge")) r = x >= y;
        if (r >= 0) { tpos += 3; return r; }
    }
    tpos++;
    return a[0] != 0;
}

static int t_and(void)
{
    int v = t_prim();
    while (tpos < targc && !strcmp(targv[tpos], "-a")) { tpos++; int w = t_prim(); v = v && w; }
    return v;
}

static int t_or(void)
{
    int v = t_and();
    while (tpos < targc && !strcmp(targv[tpos], "-o")) { tpos++; int w = t_and(); v = v || w; }
    return v;
}

int test_main(int argc, char **argv)
{
    if (!strcmp(argv[0], "[")) {
        if (strcmp(argv[argc - 1], "]")) { sh_error("[: missing ]", 0, 0); return 2; }
        argc--;
    }
    targv = argv + 1;
    targc = argc - 1;
    tpos = 0;
    if (!targc) return 1;
    return t_or() ? 0 : 1;
}

int is_special_builtin(char *s)
{
    static char *names[] = { ":", ".", "break", "continue", "eval", "exec", "exit",
        "export", "readonly", "return", "set", "shift", "unset", 0 };
    for (int i = 0; names[i]; i++) if (!strcmp(names[i], s)) return 1;
    return 0;
}

static int set_options(char *s, int on)
{
    for (char *p = s; *p; p++) {
        if (*p == 'e') opt_e = on;
        else if (*p == 'x') opt_x = on;
        else if (*p == 'u') opt_u = on;
        else if (*p == 'f') opt_f = on;
        else if (*p == 'n') opt_n = on;
        else if (*p == 'm') { if (on && !jobctl) jobs_init(0); else if (!on && jobctl) jobs_off(); }
        else { char op[2] = { *p, 0 }; sh_error("unknown option -%s", op, 0); return 2; }
    }
    return 0;
}

/* ---- read ---- */

static int b_read(int argc, char **argv)
{
    int i = 1, raw = 0;
    char line[2048];
    for (; i < argc && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "-r")) raw = 1;
        else if (!strcmp(argv[i], "-p") && i + 1 < argc) { fputs(argv[++i], stderr); }
    }
    int n = 0, got = 0;
    char c;
    while (n < 2047 && read(0, &c, 1) == 1) {
        got = 1;
        if (c == '\n') break;
        if (c == '\\' && !raw) { if (read(0, &c, 1) != 1) break; if (c == '\n') continue; }
        line[n++] = c;
    }
    line[n] = 0;
    if (i >= argc) { set_var("REPLY", line); return got ? 0 : 1; }
    char *p = line;
    for (; i < argc; i++) {
        while (*p == ' ' || *p == '\t') p++;
        char *s = p;
        if (i < argc - 1) {
            while (*p && *p != ' ' && *p != '\t') p++;
            if (*p) *p++ = 0;
        } else {
            int e = (int)strlen(s);
            while (e > 0 && (s[e - 1] == ' ' || s[e - 1] == '\t')) s[--e] = 0;
        }
        set_var(argv[i], s);
    }
    return got ? 0 : 1;
}

/* ---- printf: %s %b %d %c %x %o %e %f %g %% with widths; the escapes
 * \\ \a \b \e \f \n \r \t \v and \ddd (octal) in the format ---- */

/* the escape after a backslash at *pp; *pp is left on its last character.
 * in_b: %b's argument, where octal is \0ddd and \c ends the output */
static int esc(char **pp, int in_b, int *stop)
{
    char *p = *pp;
    int c = *p, v = 0, n = 0;
    switch (c) {
    case 0: (*pp)--; return '\\';           /* a backslash at the end */
    case 'a': return 7;
    case 'b': return 8;
    case 'e': return 27;
    case 'f': return 12;
    case 'n': return '\n';
    case 'r': return '\r';
    case 't': return '\t';
    case 'v': return 11;
    case 'c': if (in_b) *stop = 1; return c;
    }
    if (c >= '0' && c <= '7') {
        if (in_b && c == '0') p++;            /* \0ddd */
        while (n < 3 && *p >= '0' && *p <= '7') { v = v * 8 + (*p++ - '0'); n++; }
        *pp = p - 1;
        return v;
    }
    return c;                                 /* \\ and any other: itself */
}

static int b_printf(int argc, char **argv)
{
    if (argc < 2) { sh_error("printf: usage: printf format [args]", 0, 0); return 2; }
    char *f = argv[1];
    int a = 2, stop = 0;
    do {
        for (char *p = f; *p && !stop; p++) {
            if (*p == '\\') {
                p++;
                putchar(esc(&p, 0, &stop));
                continue;
            }
            if (*p != '%') { putchar(*p); continue; }
            char spec[32];
            int k = 0;
            spec[k++] = '%';
            p++;
            while (*p && strchr("-+ 0#123456789.", *p) && k < 28) spec[k++] = *p++;
            if (*p == '%') { putchar('%'); continue; }
            if (!*p) { p--; continue; }
            char *arg = a < argc ? argv[a++] : "";
            if (*p == 'd' || *p == 'i') { spec[k++] = 'l'; spec[k++] = 'd'; spec[k] = 0; printf(spec, atol(arg)); }
            else if (*p == 'x' || *p == 'o' || *p == 'X') { spec[k++] = 'l'; spec[k++] = *p; spec[k] = 0; printf(spec, atol(arg)); }
            else if (strchr("eEfFgG", *p)) { spec[k++] = *p; spec[k] = 0; printf(spec, strtod(arg, 0)); }
            else if (*p == 'c') { if (arg[0]) putchar(arg[0]); }
            else if (*p == 'b') {
                char *out = xmalloc(strlen(arg) + 1), *o = out;
                for (char *q = arg; *q && !stop; q++) {
                    if (*q != '\\') { *o++ = *q; continue; }
                    q++;
                    int c = esc(&q, 1, &stop);
                    if (!stop) *o++ = (char)c;
                }
                *o = 0;
                spec[k++] = 's'; spec[k] = 0;
                printf(spec, out);
                free(out);
            }
            else { spec[k++] = 's'; spec[k] = 0; printf(spec, arg); }
        }
    } while (!stop && a < argc && a > 2);
    return 0;
}

static int read_file(char *path, char **out)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    long cap = 2187, n = 0;
    char *buf = xmalloc(cap + 1);
    for (;;) {
        if (n + 729 > cap) {
            char *nb = xmalloc(cap * 2 + 1);
            memcpy(nb, buf, n);
            free(buf);
            buf = nb;
            cap *= 2;
        }
        long r = read(fd, buf + n, 729);
        if (r <= 0) break;
        n += r;
    }
    close(fd);
    buf[n] = 0;
    *out = buf;
    return 0;
}

int run_builtin(int argc, char **argv)
{
    char *c = argv[0];
    if (!strcmp(c, ":") || !strcmp(c, "true")) return 0;
    if (!strcmp(c, "false")) return 1;
    if (!strcmp(c, "test") || !strcmp(c, "[")) return test_main(argc, argv);
    if (!strcmp(c, "read")) return b_read(argc, argv);
    if (!strcmp(c, "alias")) return b_alias(argc, argv);
    if (!strcmp(c, "unalias")) return b_unalias(argc, argv);
    if (!strcmp(c, "printf")) return b_printf(argc, argv);
    if (!strcmp(c, "echo")) {
        int i = 1, nl = 1;
        if (argc > 1 && !strcmp(argv[1], "-n")) { nl = 0; i = 2; }
        for (; i < argc; i++) { fputs(argv[i], stdout); if (i < argc - 1) putchar(' '); }
        if (nl) putchar('\n');
        return 0;
    }
    if (!strcmp(c, "cd")) {
        char *dir = argc > 1 ? argv[1] : get_var("HOME") ? get_var("HOME") : "/";
        if (!strcmp(dir, "-")) dir = get_var("OLDPWD") ? get_var("OLDPWD") : ".";
        char old[PATH_MAX];
        if (!getcwd(old, sizeof old)) old[0] = 0;
        if (chdir(dir) < 0) { sh_error("cd: %s: %s", dir, strerror(errno)); return 1; }
        char now[PATH_MAX];
        set_var("OLDPWD", old);
        if (getcwd(now, sizeof now)) set_var("PWD", now);
        return 0;
    }
    if (!strcmp(c, "pwd")) {
        char buf[PATH_MAX];
        if (!getcwd(buf, sizeof buf)) { sh_error("pwd: %s", strerror(errno), 0); return 1; }
        printf("%s\n", buf);
        return 0;
    }
    if (!strcmp(c, "exit")) {
        fflush(stdout);
        exit(argc > 1 ? atoi(argv[1]) : last_status);
    }
    if (!strcmp(c, "export") || !strcmp(c, "readonly")) return vars_attribute(argc, argv);
    if (!strcmp(c, "unset")) {
        int st = 0;
        int i = argc > 1 && (!strcmp(argv[1], "-v") || !strcmp(argv[1], "--")) ? 2 : 1;
        for (; i < argc; i++) if (unset_var(argv[i])) st = 1;
        return st;
    }
    if (!strcmp(c, "set")) {
        if (argc == 1) { vars_print(); return 0; }
        int i = 1, reset = 0;
        for (; i < argc && (argv[i][0] == '-' || argv[i][0] == '+'); i++) {
            if (!strcmp(argv[i], "--")) { i++; reset = 1; break; }
            if (set_options(argv[i] + 1, argv[i][0] == '-')) return 2;
        }
        if (reset || i < argc) pos_set(argc - i, argv + i);
        return 0;
    }
    if (!strcmp(c, "shift")) {
        int k = argc > 1 ? fd_number(argv[1]) : 1;
        if (k < 0 || k > posc - 1 || argc > 2) {
            sh_error("shift: invalid count", 0, 0);
            return 1;
        }
        pos_set(posc - 1 - k, posv + k + 1);
        return 0;
    }
    if (!strcmp(c, "source") || !strcmp(c, ".")) {
        char *src;
        if (argc < 2) { sh_error("%s: file name required", c, 0); return 2; }
        if (read_file(argv[1], &src) < 0) { sh_error("%s: %s", argv[1], strerror(errno)); return 1; }
        int st = run_string(src);
        free(src);
        return st;
    }
    if (!strcmp(c, "eval")) {
        long n = 1;
        for (int i = 1; i < argc; i++) n += strlen(argv[i]) + (i > 1);
        char *buf = xmalloc(n), *p = buf;
        for (int i = 1; i < argc; i++) {
            if (i > 1) *p++ = ' ';
            long len = strlen(argv[i]);
            memcpy(p, argv[i], len);
            p += len;
        }
        int st = argc == 1 ? 0 : run_string(buf);
        free(buf);
        return st;
    }
    if (!strcmp(c, "exec")) {
        int i = argc > 1 && !strcmp(argv[1], "--") ? 2 : 1;
        if (argc <= i) return 0;
        fflush(stdout);
        execvp(argv[i], argv + i);
        int e = errno;
        sh_error("exec: %s: %s", argv[i], strerror(e));
        int st = e == ENOENT ? 127 : 126;
        if (!interactive) exit(st);
        return st;
    }
    if (!strcmp(c, "wait")) return b_wait(argc, argv);
    if (!strcmp(c, "jobs")) return b_jobs(argc, argv);
    if (!strcmp(c, "fg")) return b_fg(argc, argv);
    if (!strcmp(c, "bg")) return b_bg(argc, argv);
    if (!strcmp(c, "kill")) return b_kill(argc, argv);
    if (!strcmp(c, "type")) {
        int rc = 0;
        for (int i = 1; i < argc; i++) {
            if (is_builtin(argv[i])) { printf("%s is a shell builtin\n", argv[i]); continue; }
            char path[PATH_MAX];
            char *p = get_var("PATH") ? get_var("PATH") : "/bin";
            int found = 0;
            while (*p && !found) {
                int n = 0;
                while (p[n] && p[n] != ':') n++;
                snprintf(path, sizeof path, "%.*s/%s", n, p, argv[i]);
                if (access(path, 0) == 0) { printf("%s is %s\n", argv[i], path); found = 1; }
                p += n;
                if (*p == ':') p++;
            }
            if (!found) { printf("%s: not found\n", argv[i]); rc = 1; }
        }
        return rc;
    }
    if (!strcmp(c, "break") || !strcmp(c, "continue")) {
        int k = argc > 1 ? atoi(argv[1]) : 1;
        if (!loop_depth) { sh_error("%s: only meaningful in a loop", c, 0); return 1; }
        if (k > loop_depth) k = loop_depth;
        if (c[0] == 'b') break_n = k; else cont_n = k;
        return 0;
    }
    if (!strcmp(c, "return")) {
        if (!in_func) { sh_error("return: not in a function", 0, 0); return 1; }
        returning = 1;
        return argc > 1 ? atoi(argv[1]) : last_status;
    }
    if (!strcmp(c, "history")) return hist_list();
    if (!strcmp(c, "ulimit")) return b_ulimit(argc, argv);
    if (!strcmp(c, "umask")) {                    /* umask [octal] */
        if (argc < 2) { int m = umask(0); umask(m); printf("%04o\n", m); return 0; }
        char *e;
        long m = strtol(argv[1], &e, 8);
        if (*e || m < 0 || m > 0777) { sh_error("umask: %s: invalid mode", argv[1], 0); return 1; }
        umask((int)m);
        return 0;
    }
    if (!strcmp(c, "help")) {
        printf("trinix sh - a POSIX-style shell\n");
        printf("  syntax:   a | b   a && b   a || b   a; b   a &   ( list )   { list; }\n");
        printf("            if/elif/else/fi  while/until/do/done  for x in ...; do ...; done\n");
        printf("            case w in p1|p2) ...;; esac   name() { ...; }\n");
        printf("  words:    $VAR ${VAR:-def} ${#VAR} $(cmd) `cmd` $((1+2)) ~ * ? [a-z] '..' \"..\"\n");
        printf("  redirect: < > >> <> 2> 2>&1 <<EOF <<-EOF (strips tabs)\n");
        printf("  builtins: cd pwd echo printf read test [ export readonly unset set shift source .\n");
        printf("            alias unalias (alias ll='ls -l'; unalias -a)\n");
        printf("            eval exec wait type exit break continue return true false : history\n");
        printf("  jobs:     ^Z stops the job; jobs, fg [%%n], bg [%%n], kill %%n, wait %%n (%%+ %%- %%name)\n");
        printf("            umask ulimit (-a; -n open files, -c core; -H hard, -S soft)\n");
        printf("  editing:  Tab completes (twice: lists), Up/Down history, Left/Right, ^A ^E\n");
        printf("            ^U ^K ^W ^L ^C; history is kept in ~/.sh_history\n");
        printf("  prompt:   PS1 with \\u \\h \\w \\W \\$ \\t \\n \\e \\[ \\]; set in /etc/profile\n");
        printf("  programs: ls /bin; less/more [FILE...] page files or piped input (h for keys)\n");
        printf("  manual:   man sh (all of the shell), man CMD, man -k WORD, man intro\n");
        printf("  trinix:   cat /usr/share/doc/welcome (what this is, why, what to try)\n");
        printf("  docs:     mdv /usr/share/doc/handbook/README.md; the reference in /usr/share/doc/reference\n");
        return 0;
    }
    return 127;
}

/* ---- main loop ---- */

static int check_complete(char *src)
{
    struct lexer L;
    int status;
    lex_init(&L, src);
    lex_next(&L);
    for (;;) {
        struct node *n = parse_complete(&L, &status);
        if (status != P_OK) break;
        free_node(n);
    }
    lex_free(&L);
    return status == P_EOF ? P_OK : status;
}

/* ^C in the interactive shell: end the command line it runs (exec.c) */
static void on_intr(int sig)
{
    (void)sig;
    sh_intr = 1;
}

int main(int argc, char **argv)
{
    char line[2048];
    char *command = 0;
    int i = 1, stdin_mode = 0, force_interactive = 0;
    shell_pid = getpid();
    vars_init();
    for (; i < argc && (argv[i][0] == '-' || argv[i][0] == '+') && argv[i][1]; i++) {
        if (!strcmp(argv[i], "--")) { i++; break; }
        int on = argv[i][0] == '-';
        for (char *p = argv[i] + 1; *p; p++) {
            if (on && *p == 'c' && !p[1]) {
                if (++i >= argc) { sh_error("-c needs a command", 0, 0); return 2; }
                command = argv[i];
                break;
            }
            if (on && *p == 's') stdin_mode = 1;
            else if (on && *p == 'i') force_interactive = 1;
            else {
                char op[2] = { *p, 0 };
                if (set_options(op, on)) return 2;
            }
        }
        if (command) { i++; break; }
    }
    shell_zero = argv[0];
    if (command) {
        if (i < argc) shell_zero = argv[i++];
        pos_set(argc - i, argv + i);
        interactive = force_interactive;
        return run_string(command);
    }
    if (i < argc && !stdin_mode && strcmp(argv[i], "-")) {
        char *src;
        script_name = shell_zero = argv[i++];
        pos_set(argc - i, argv + i);
        if (read_file(script_name, &src) < 0) {
            fprintf(stderr, "sh: %s: %s\n", script_name, strerror(errno));
            return 127;
        }
        int st = run_string(src);
        free(src);
        return st;
    }
    if (!stdin_mode && i < argc) i++;
    pos_set(argc - i, argv + i);
    interactive = force_interactive || isatty(0);
    if (interactive) opt_n = 0;
    if (interactive) {
        signal(SIGINT, on_intr);        /* a loop of builtins stops; a job gets ^C itself */
        signal(SIGQUIT, SIG_IGN);       /* ^\ at the prompt: no core of the login shell */
        jobs_init(1);
        if (argv[0][0] == '-') {         /* a login shell */
            char *src, path[300];
            if (read_file("/etc/profile", &src) == 0) { run_string(src); free(src); }
            snprintf(path, sizeof path, "%s/.profile", get_var("HOME") ? get_var("HOME") : "/");
            if (read_file(path, &src) == 0) { run_string(src); free(src); }
            if (read_file("/etc/motd", &src) == 0) { fputs(src, stdout); free(src); }
            else printf("\ntrinix. Type 'help'.\n");
            /* a newer base, or one waiting for a reboot (sysupdate(8)) */
            if (read_file("/var/db/sysupdate/notice", &src) == 0) { fputs(src, stdout); free(src); }
        }
        edit_init();
    }
    long cap = 4096, n = 0;
    char *buf = xmalloc(cap);
    for (;;) {
        if (interactive) {
            char ps[512];
            if (n == 0) jobs_notify();
            fflush(stdout);
            make_prompt(n > 0, ps, sizeof ps);
            long got = edit_line(ps, line, sizeof line);
            if (got == 0) {
                if (n) { sh_error("unexpected end of input", 0, 0); }
                break;
            }
            if (got == EDIT_INTR) {      /* ^C: the command typed so far goes, as in other shells */
                n = 0;
                buf[0] = 0;
                last_status = 130;
                continue;
            }
        } else if (!fgets(line, sizeof line, stdin)) {
            if (n) { sh_error("unexpected end of input", 0, 0); }
            break;
        }
        long l = (long)strlen(line);
        while (n + l + 2 > cap) {
            char *nb = xmalloc(cap * 2);
            memcpy(nb, buf, n);
            free(buf);
            buf = nb;
            cap *= 2;
        }
        memcpy(buf + n, line, l + 1);
        n += l;
        int st = check_complete(buf);
        if (st == P_INCOMPLETE) continue;
        sh_intr = 0;
        if (st == P_OK) run_string(buf);
        else last_status = 2;
        if (sh_intr) { sh_intr = 0; last_status = 130; fputs("\n", stderr); }
        n = 0;
        buf[0] = 0;
    }
    if (interactive) printf("\n");
    return last_status;
}
