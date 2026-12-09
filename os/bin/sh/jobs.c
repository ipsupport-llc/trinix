/* jobs.c - job control: jobs, fg, bg, kill and wait with %job.
 *
 * On when the shell is interactive or after set -m (jobctl). Every
 * pipeline the shell itself starts is a job: its processes form one
 * process group, and a foreground job is given the terminal while it
 * runs. The shell waits for any child (waitpid -1 with WUNTRACED and
 * WCONTINUED) and keeps each process's state, so a job that stops
 * (^Z, SIGTTIN) comes back to the prompt as "Stopped", and background
 * jobs that end are reported before the next prompt. The shell itself
 * ignores SIGTSTP, SIGTTIN and SIGTTOU; its children get them back.
 * A job's terminal modes are saved when it stops and set again by fg;
 * the shell then restores its own (edit.c).
 *
 * A foreground job stops as a whole: when one of its processes stops
 * and others still run, the shell sends SIGSTOP to the job's group.
 * ^Z can come while a pipeline is still starting (its first command
 * already reads the terminal): a later one is then not forked yet, not
 * in the group yet, or still ignores SIGTSTP as the shell does, and
 * misses it. It would run on (or wait on a stopped neighbour's pipe)
 * and the shell would wait for it forever.
 *
 * A forked child keeps a copy of the table, without its own job: jobs
 * in a pipeline or a subshell (`jobs -p | xargs kill`) lists the
 * shell's jobs; fg and bg there have no job control. A child that is
 * no job's (started before set -m) and that a wait for any child
 * reaps keeps its status for a later `wait PID`.
 */
#include "sh.h"
#include <sys/wait.h>
#include <signal.h>
#include <termios.h>

int jobctl;                       /* job control is on */
static int term_ok;               /* the shell manages fd 0's terminal */
static int shell_pgid;

#define MAXJOBS 32
enum { PS_RUN, PS_STOP, PS_DONE };
struct job {
    int used, id, pgid, fg, n, cap;
    int *pids, *st, *ps;          /* per process: pid, last status, PS_* */
    int told;                     /* the stop was reported */
    int stopsig;                  /* what stopped it: the first member's stop signal */
    char cmd[160];
    struct termios tmodes;        /* saved when it stopped */
    int have_tmodes;
};
static struct job jobs[MAXJOBS];
static int curj = -1, prevj = -1; /* %+ and %-: indexes into jobs[] */

/* the statuses of children that were no job's, reaped by waitpid(-1):
 * the newest NSTASH, for wait PID */
#define NSTASH 32
static struct { int pid, st; } stash[NSTASH];
static int nstash;                /* entries ever put: the next slot is nstash % NSTASH */

static void stash_put(int pid, int st)
{
    stash[nstash % NSTASH].pid = pid;
    stash[nstash % NSTASH].st = st;
    nstash++;
}

/* the kept status of pid, taken out; 0 if none */
static int stash_take(int pid, int *st)
{
    for (int i = 0; i < NSTASH; i++)
        if (stash[i].pid == pid && pid > 0) { *st = stash[i].st; stash[i].pid = 0; return 1; }
    return 0;
}

/* ---- the command's text, for the listings ---- */

static void put(char *b, int cap, char *s)
{
    int n = (int)strlen(b);
    snprintf(b + n, cap - n, "%s", s);
}

static void text(struct node *n, char *b, int cap)
{
    if (!n) return;
    switch (n->kind) {
    case N_SIMPLE:
        for (int i = 0; i < n->nwords; i++) { if (i) put(b, cap, " "); put(b, cap, n->words[i]); }
        break;
    case N_PIPE: text(n->a, b, cap); put(b, cap, " | "); text(n->b, b, cap); break;
    case N_AND: text(n->a, b, cap); put(b, cap, " && "); text(n->b, b, cap); break;
    case N_OR: text(n->a, b, cap); put(b, cap, " || "); text(n->b, b, cap); break;
    case N_SEQ: text(n->a, b, cap); put(b, cap, "; "); text(n->b, b, cap); break;
    case N_BG: text(n->a, b, cap); put(b, cap, " &"); break;
    case N_NOT: put(b, cap, "! "); text(n->a, b, cap); break;
    case N_SUB: put(b, cap, "("); text(n->a, b, cap); put(b, cap, ")"); break;
    case N_BRACE: put(b, cap, "{ "); text(n->a, b, cap); put(b, cap, "; }"); break;
    case N_IF: put(b, cap, "if "); text(n->a, b, cap); put(b, cap, "; then ...; fi"); break;
    case N_WHILE: case N_UNTIL:
        put(b, cap, n->kind == N_WHILE ? "while " : "until ");
        text(n->a, b, cap);
        put(b, cap, "; do ...; done");
        break;
    case N_FOR: put(b, cap, "for "); put(b, cap, n->name); put(b, cap, " ...; done"); break;
    case N_CASE: put(b, cap, "case "); put(b, cap, n->name); put(b, cap, " in ...; esac"); break;
    default: put(b, cap, "..."); break;
    }
}

/* ---- the table ---- */

struct job *job_new(struct node *n, char **words, int nwords)
{
    int k = 0;
    while (k < MAXJOBS && jobs[k].used) k++;
    if (k == MAXJOBS) { sh_error("too many jobs", 0, 0); return 0; }
    struct job *j = &jobs[k];
    int id = 1;
    for (int i = 0; i < MAXJOBS; i++) if (jobs[i].used && jobs[i].id >= id) id = jobs[i].id + 1;
    memset(j, 0, sizeof *j);
    j->used = 1;
    j->id = id;
    j->cmd[0] = 0;
    if (words) for (int i = 0; i < nwords; i++) { if (i) put(j->cmd, sizeof j->cmd, " "); put(j->cmd, sizeof j->cmd, words[i]); }
    else text(n, j->cmd, sizeof j->cmd);
    return j;
}

void job_add(struct job *j, int pid)
{
    if (!j) return;
    if (!j->pgid) j->pgid = pid;
    if (j->n == j->cap) {
        int cap = j->cap ? j->cap * 2 : 4;
        int *p = xmalloc(cap * sizeof(int)), *s = xmalloc(cap * sizeof(int)), *q = xmalloc(cap * sizeof(int));
        for (int i = 0; i < j->n; i++) { p[i] = j->pids[i]; s[i] = j->st[i]; q[i] = j->ps[i]; }
        free(j->pids); free(j->st); free(j->ps);
        j->pids = p; j->st = s; j->ps = q;
        j->cap = cap;
    }
    j->pids[j->n] = pid;
    j->st[j->n] = 0;
    j->ps[j->n++] = PS_RUN;
}

static int has(struct job *j, int state)
{
    for (int i = 0; i < j->n; i++) if (j->ps[i] == state) return 1;
    return 0;
}
static int running(struct job *j) { return has(j, PS_RUN); }
static int stopped(struct job *j) { return !running(j) && has(j, PS_STOP); }

static void make_current(int k)
{
    if (curj == k) return;
    prevj = curj;
    curj = k;
}

void job_free(struct job *j)
{
    int k = (int)(j - jobs);
    free(j->pids); free(j->st); free(j->ps);
    j->used = 0;
    j->pids = j->st = j->ps = 0;
    if (prevj == k) prevj = -1;
    if (curj == k) { curj = prevj; prevj = -1; }
    if (prevj < 0)                    /* the newest other job */
        for (int i = 0; i < MAXJOBS; i++)
            if (jobs[i].used && i != curj && (prevj < 0 || jobs[i].id > jobs[prevj].id)) prevj = i;
    if (curj < 0 && prevj >= 0) { curj = prevj; prevj = -1; }
}

/* one wait: block or not; 1 when a child changed */
static int reap(int block)
{
    int st, pid = waitpid(-1, &st, WUNTRACED | WCONTINUED | (block ? 0 : WNOHANG));
    if (pid <= 0) return 0;
    for (int k = 0; k < MAXJOBS; k++) {
        struct job *j = &jobs[k];
        for (int i = 0; j->used && i < j->n; i++) {
            if (j->pids[i] != pid) continue;
            if (WIFSTOPPED(st)) {
                if (!has(j, PS_STOP)) j->stopsig = WSTOPSIG(st);   /* the first: not job_wait's SIGSTOP */
                j->ps[i] = PS_STOP;
                j->st[i] = st;
                j->told = 0;
            }
            else if (WIFCONTINUED(st)) j->ps[i] = PS_RUN;
            else { j->ps[i] = PS_DONE; j->st[i] = st; }
            return 1;
        }
    }
    if (!WIFSTOPPED(st) && !WIFCONTINUED(st)) stash_put(pid, st);   /* not a job's: for wait PID */
    return 1;
}

static char *sig_word(int sig)
{
    switch (sig) {
    case SIGKILL: return "Killed";
    case SIGSEGV: return "Segmentation fault";
    case SIGFPE: return "Arithmetic exception";
    case SIGILL: return "Illegal instruction";
    case SIGTERM: return "Terminated";
    case SIGQUIT: return "Quit";
    case SIGABRT: return "Aborted";
    case SIGINT: return "Interrupt";
    case SIGHUP: return "Hangup";
    case SIGPIPE: return "Broken pipe";
    case SIGTSTP: case SIGSTOP: case SIGTTIN: case SIGTTOU: return "Stopped";
    }
    return "Signal";
}

/* the job's state as jobs shows it */
static void state_word(struct job *j, char *b, int cap)
{
    if (running(j) || !j->n) { snprintf(b, cap, "Running"); return; }
    int last = j->st[j->n - 1];
    if (stopped(j)) {
        int s = j->stopsig;
        snprintf(b, cap, "Stopped%s", s == SIGTTIN ? " (tty input)" : s == SIGTTOU ? " (tty output)" : "");
        return;
    }
    if (WIFSIGNALED(last)) snprintf(b, cap, "%s%s", sig_word(WTERMSIG(last)), WCOREDUMP(last) ? " (core dumped)" : "");
    else if (WEXITSTATUS(last)) snprintf(b, cap, "Exit %d", WEXITSTATUS(last));
    else snprintf(b, cap, "Done");
}

static void show(struct job *j, int pids)
{
    char w[48];
    int k = (int)(j - jobs);
    state_word(j, w, sizeof w);
    printf("[%d]%c  ", j->id, k == curj ? '+' : k == prevj ? '-' : ' ');
    if (pids) printf("%d ", j->pgid);
    printf("%-24s%s\n", w, j->cmd);
}

/* before a prompt: report jobs that stopped or ended in the background */
void jobs_notify(void)
{
    if (!jobctl) return;
    while (reap(0)) ;
    fflush(stdout);
    for (int k = 0; k < MAXJOBS; k++) {
        struct job *j = &jobs[k];
        if (!j->used || j->fg || running(j)) continue;
        if (stopped(j)) {
            if (!j->told) { show(j, 0); j->told = 1; }
            continue;
        }
        show(j, 0);
        job_free(j);
    }
    fflush(stdout);
}

/* ---- starting and waiting ---- */

static void sigs(sighandler_t h)
{
    signal(SIGTSTP, h);
    signal(SIGTTIN, h);
    signal(SIGTTOU, h);
}

/* the interactive shell (or set -m): leads its own group, holds the
 * terminal. Started in the background (another live group has the
 * terminal: `sh &`), it stops itself with SIGTTIN until it is brought
 * to the foreground, as POSIX shells do, rather than take the terminal
 * away; a few tries, for an orphaned group, where SIGTTIN does nothing.
 * A login shell (still in init's group 1, where kill(0) would reach
 * others) takes the terminal at once. A gone foreground group alone
 * does not make the terminal free: the shell that started us may not
 * have taken it back yet from a job that just ended. */
void jobs_init(int interactive_start)
{
    int fg;
    if (interactive_start) signal(SIGTTIN, SIG_DFL);   /* `sh -m` ignored it already */
    for (int i = 0; interactive_start && isatty(0) && i < 5; i++) {
        fg = tcgetpgrp(0);
        if (fg <= 1 || fg == getpgrp() || getpgrp() <= 1) break;   /* init's group: a login shell */
        kill(0, SIGTTIN);
    }
    jobctl = 1;
    sigs(SIG_IGN);
    if (interactive_start) setpgid(0, 0);
    shell_pgid = getpgrp();
    term_ok = isatty(0) && (interactive_start || tcgetpgrp(0) == shell_pgid);
    if (term_ok) tcsetpgrp(0, shell_pgid);
}

void jobs_off(void)
{
    jobctl = 0;
    sigs(SIG_DFL);
}

/* in a forked process of a job: its group, the terminal (before the
 * parent may have given it, so a fast first read is not a background
 * one), the signals back to their defaults; its own job, half made,
 * leaves its copy of the table */
void job_child(struct job *j, int fg)
{
    int pg = j && j->pgid ? j->pgid : getpid();
    setpgid(0, pg);
    if (fg && term_ok) tcsetpgrp(0, pg);
    sigs(SIG_DFL);
    signal(SIGINT, SIG_DFL);
    signal(SIGQUIT, SIG_DFL);
    if (j) job_free(j);
}

/* in the shell, after a fork */
void job_parent(struct job *j, int pid)
{
    int pg = j && j->pgid ? j->pgid : pid;
    setpgid(pid, pg);
    job_add(j, pid);
}

static void take_terminal(void)
{
    if (term_ok) tcsetpgrp(0, shell_pgid);
}

/* the shell's read of the terminal failed: with EIO another group has
 * the terminal (the shell ignores SIGTTIN). A job's process stopped
 * before job_child's tcsetpgrp (job_wait's SIGSTOP) makes that call when
 * bg continues it, and SIGTTOU is still ignored there. Take the
 * terminal back; 1: read again. */
int jobs_retake(void)
{
    if (!term_ok || errno != EIO || tcgetpgrp(0) == shell_pgid) return 0;
    take_terminal();
    return tcgetpgrp(0) == shell_pgid;
}

/* a process of the foreground job j stopped for terminal input or
 * output, but the terminal is not j's: a process of a job that bg
 * continued made its late tcsetpgrp (jobs_retake). Give the terminal
 * back to j and continue it; 1 if done */
static int retake_for(struct job *j)
{
    int ttystop = 0;
    for (int i = 0; i < j->n; i++)
        if (j->ps[i] == PS_STOP && (WSTOPSIG(j->st[i]) == SIGTTIN || WSTOPSIG(j->st[i]) == SIGTTOU)) ttystop = 1;
    if (!term_ok || !ttystop || j->pgid <= 1 || tcgetpgrp(0) == j->pgid) return 0;
    if (tcsetpgrp(0, j->pgid) < 0 || tcgetpgrp(0) != j->pgid) return 0;
    for (int i = 0; i < j->n; i++) if (j->ps[i] == PS_STOP) j->ps[i] = PS_RUN;
    kill(-j->pgid, SIGCONT);
    return 1;
}

/* wait for a foreground job: its status, as $? has it */
int job_wait(struct job *j)
{
    if (!j) return 0;
    j->fg = 1;
    if (term_ok) tcsetpgrp(0, j->pgid);
    while (running(j) || retake_for(j)) {
        if (!reap(1) && errno != EINTR) break;
        if (retake_for(j)) continue;
        if (running(j) && has(j, PS_STOP) && j->pgid > 1) kill(-j->pgid, SIGSTOP);   /* the rest too (see the top) */
    }
    take_terminal();
    j->fg = 0;
    if (stopped(j)) {
        if (term_ok) { tcgetattr(0, &j->tmodes); j->have_tmodes = 1; }
        edit_tmodes();
        make_current((int)(j - jobs));
        fflush(stdout);
        show(j, 0);                              /* the terminal echoed ^Z and a newline */
        j->told = 1;
        fflush(stdout);
        return 128 + j->stopsig;
    }
    int st = 0, sig = 0;
    for (int i = 0; i < j->n; i++) {
        st = j->st[i];
        int s = WIFSIGNALED(st) ? WTERMSIG(st) : 0;
        if (s == SIGKILL || s == SIGSEGV || s == SIGFPE || s == SIGILL || s == SIGTERM || s == SIGQUIT ||
            s == SIGABRT) {                      /* as exec.c's report() */
            fprintf(stderr, "%s%s\n", sig_word(s), WCOREDUMP(st) ? " (core dumped)" : "");
            sig = 1;
        }
    }
    if (sig) edit_tmodes();
    job_free(j);
    return status_of(st);
}

/* a background job has started */
void job_background(struct job *j)
{
    if (!j) return;
    make_current((int)(j - jobs));
    if (interactive) fprintf(stderr, "[%d] %d\n", j->id, j->pids[j->n - 1]);
}

/* ---- %job ---- */

static struct job *find_job(char *spec, char *who)
{
    int k = -1;
    char *s = spec + 1;
    if (spec[0] != '%') {                        /* a pid: the job it is in */
        int pid = atoi(spec);
        for (int i = 0; i < MAXJOBS && k < 0; i++)
            for (int p = 0; jobs[i].used && p < jobs[i].n; p++) if (jobs[i].pids[p] == pid) k = i;
        return k < 0 ? 0 : &jobs[k];
    }
    if (!*s || !strcmp(s, "%") || !strcmp(s, "+")) k = curj;
    else if (!strcmp(s, "-")) k = prevj;
    else if (*s >= '0' && *s <= '9') {
        for (int i = 0; i < MAXJOBS; i++) if (jobs[i].used && jobs[i].id == atoi(s)) k = i;
    } else {
        int sub = *s == '?', n = 0;
        if (sub) s++;
        for (int i = 0; i < MAXJOBS; i++) {
            if (!jobs[i].used) continue;
            if (sub ? strstr(jobs[i].cmd, s) != 0 : !strncmp(jobs[i].cmd, s, strlen(s))) { k = i; n++; }
        }
        if (n > 1) { sh_error("%s: %s: ambiguous job", who, spec); return 0; }
    }
    if (k < 0 || !jobs[k].used) { sh_error("%s: %s: no such job", who, spec); return 0; }
    return &jobs[k];
}

/* ---- builtins ---- */

int b_jobs(int argc, char **argv)
{
    int i = 1, l = 0, p = 0, rc = 0;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        if (!strcmp(argv[i], "--")) { i++; break; }
        for (char *o = argv[i] + 1; *o; o++)
            if (*o == 'l') l = 1;
            else if (*o == 'p') p = 1;
            else { sh_error("jobs: -%s: unknown option", o, 0); return 2; }
    }
    while (reap(0)) ;
    for (int k = 0; k < MAXJOBS; k++) {
        struct job *j = &jobs[k];
        if (!j->used || j->fg) continue;
        if (i < argc) {
            int want = 0;
            for (int a = i; a < argc; a++) if (find_job(argv[a], "jobs") == j) want = 1;
            if (!want) continue;
        }
        if (p) printf("%d\n", j->pgid);
        else show(j, l);
        if (!running(j) && !stopped(j)) job_free(j);
        else if (stopped(j)) j->told = 1;
    }
    for (int a = i; a < argc; a++) if (!find_job(argv[a], "jobs")) rc = 1;
    return rc;
}

static void resume(struct job *j)
{
    for (int i = 0; i < j->n; i++) if (j->ps[i] == PS_STOP) j->ps[i] = PS_RUN;
    j->told = 0;
    kill(-j->pgid, SIGCONT);
}

int b_fg(int argc, char **argv)
{
    if (!jobctl || getpid() != shell_pid) { sh_error("fg: no job control", 0, 0); return 1; }
    struct job *j = find_job(argc > 1 ? argv[1] : "%+", "fg");
    if (!j) return 1;
    printf("%s\n", j->cmd);
    fflush(stdout);
    if (term_ok && j->have_tmodes) tcsetattr(0, TCSADRAIN, &j->tmodes);
    if (term_ok) tcsetpgrp(0, j->pgid);
    resume(j);
    return job_wait(j);
}

int b_bg(int argc, char **argv)
{
    int rc = 0, n = argc > 1 ? argc - 1 : 1;
    if (!jobctl || getpid() != shell_pid) { sh_error("bg: no job control", 0, 0); return 1; }
    for (int a = 0; a < n; a++) {
        struct job *j = find_job(argc > 1 ? argv[a + 1] : "%+", "bg");
        if (!j) { rc = 1; continue; }
        if (stopped(j)) resume(j);
        int k = (int)(j - jobs);
        printf("[%d]%c %s &\n", j->id, k == curj ? '+' : k == prevj ? '-' : ' ', j->cmd);
    }
    return rc;
}

/* wait [pid|%job...]: with job control the table has the statuses */
int b_wait(int argc, char **argv)
{
    int st, pid, rc = 0;
    int mine = getpid() == shell_pid;           /* the stash is a subshell's copy otherwise */
    if (!jobctl || !mine) {                     /* a subshell's children are no jobs */
        if (argc == 1) {
            do pid = wait(&st);
            while (pid > 0 || errno == EINTR);
            if (mine) for (int k = 0; k < NSTASH; k++) stash[k].pid = 0;
            return 0;
        }
        for (int i = 1; i < argc; i++) {
            int want = fd_number(argv[i]);
            if (want <= 0) { rc = 127; continue; }
            if (mine && stash_take(want, &st)) { rc = status_of(st); continue; }
            do pid = waitpid(want, &st, 0);
            while (pid < 0 && errno == EINTR);
            rc = pid < 0 ? 127 : status_of(st);
        }
        return rc;
    }
    if (argc == 1) {
        for (;;) {        /* the jobs and children that are none, until only stopped jobs are left */
            int busy = 0, stop = 0;
            for (int k = 0; k < MAXJOBS; k++) {
                if (jobs[k].used && running(&jobs[k])) busy = 1;
                if (jobs[k].used && has(&jobs[k], PS_STOP)) stop = 1;
            }
            if ((stop && !busy) || !reap(1)) break;
        }
        for (int k = 0; k < NSTASH; k++) stash[k].pid = 0;
        for (int k = 0; k < MAXJOBS; k++) if (jobs[k].used && !running(&jobs[k]) && !stopped(&jobs[k])) job_free(&jobs[k]);
        return 0;
    }
    for (int i = 1; i < argc; i++) {
        struct job *j = find_job(argv[i], "wait");
        if (!j) {
            int want = argv[i][0] == '%' ? 0 : fd_number(argv[i]);
            if (want <= 0) { rc = 127; continue; }
            if (stash_take(want, &st)) { rc = status_of(st); continue; }
            do pid = waitpid(want, &st, 0);
            while (pid < 0 && errno == EINTR);
            rc = pid < 0 ? 127 : status_of(st);
            continue;
        }
        while (running(j) && reap(1)) ;
        if (stopped(j)) { rc = 128 + j->stopsig; continue; }
        rc = status_of(j->st[j->n - 1]);
        job_free(j);
    }
    return rc;
}

/* is an argument of kill a %job? (only then is kill the builtin) */
int kill_has_job(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) if (argv[i][0] == '%') return 1;
    return 0;
}

/* kill [-s NAME | -NAME | -N] pid|%job... (kill -l is /bin/kill's) */
static struct { char *name; int sig; } signames[] = {
    { "HUP", 1 }, { "INT", 2 }, { "QUIT", 3 }, { "ILL", 4 }, { "TRAP", 5 }, { "ABRT", 6 },
    { "BUS", 7 }, { "FPE", 8 }, { "KILL", 9 }, { "USR1", 10 }, { "SEGV", 11 }, { "USR2", 12 },
    { "PIPE", 13 }, { "ALRM", 14 }, { "TERM", 15 }, { "CHLD", 17 }, { "CONT", 18 }, { "STOP", 19 },
    { "TSTP", 20 }, { "TTIN", 21 }, { "TTOU", 22 }, { "URG", 23 }, { "WINCH", 28 }, { 0, 0 }
};

static int sig_number(char *s)
{
    if (*s >= '0' && *s <= '9') { int n = atoi(s); return n < NSIG ? n : -1; }
    if (!strncmp(s, "SIG", 3)) s += 3;
    if (!strcmp(s, "0")) return 0;
    for (int i = 0; signames[i].name; i++) if (!strcasecmp(signames[i].name, s)) return signames[i].sig;
    return -1;
}

int b_kill(int argc, char **argv)
{
    int sig = SIGTERM, i = 1, rc = 0;
    if (i < argc && !strcmp(argv[i], "-s")) {
        if (i + 1 >= argc) { sh_error("kill: -s needs a signal", 0, 0); return 2; }
        sig = sig_number(argv[i + 1]);
        i += 2;
    } else if (i < argc && argv[i][0] == '-' && argv[i][1] && strcmp(argv[i], "--")) {
        sig = sig_number(argv[i] + 1);
        i++;
    }
    if (sig < 0) { sh_error("kill: %s: bad signal", argv[i - 1], 0); return 2; }
    if (i < argc && !strcmp(argv[i], "--")) i++;
    if (i >= argc) { sh_error("usage: kill [-s signal | -signal] pid|%%job ...", 0, 0); return 2; }
    for (; i < argc; i++) {
        int pid;
        if (argv[i][0] == '%') {
            struct job *j = find_job(argv[i], "kill");
            if (!j) { rc = 1; continue; }
            pid = -j->pgid;
            /* a stopped job takes SIGTERM, SIGHUP... only when it goes on, as in bash */
            if (stopped(j) && sig && sig != SIGKILL && sig != SIGCONT && sig != SIGSTOP && sig != SIGTSTP &&
                sig != SIGTTIN && sig != SIGTTOU) {
                if (kill(pid, sig) == 0) { resume(j); continue; }
            }
            if (sig == SIGKILL)               /* a stopped process runs to die: wait for it */
                for (int k = 0; k < j->n; k++) if (j->ps[k] == PS_STOP) j->ps[k] = PS_RUN;
        } else {
            char *e;
            pid = (int)strtol(argv[i], &e, 10);
            if (!argv[i][0] || *e) { sh_error("kill: %s: arguments must be process or job IDs", argv[i], 0); rc = 1; continue; }
        }
        if (kill(pid, sig) < 0) {
            char num[16];
            snprintf(num, sizeof num, "%d", pid);
            sh_error("kill: %s: %s", num, strerror(errno));
            rc = 1;
        }
    }
    return rc;
}
