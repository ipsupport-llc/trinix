#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <errno.h>
#include <unistd.h>
#include <signal.h>
#include <sys/time.h>
#include <sys/wait.h>

static volatile sig_atomic_t expired, forwarded;
static int terminal;

static void restore(void)
{
    if (terminal) tcsetpgrp(0, terminal);
}

static void caught(int sig)
{
    if (sig == SIGALRM) expired = 1;
    else if (sig != SIGCHLD) forwarded = sig;
}

static int duration(const char *s, long *ms)
{
    long whole = 0, frac = 0, scale = 100000000, unit = 1, tail;
    int digits = 0, extra = 0;
    while (*s >= '0' && *s <= '9') {
        if (whole > (LONG_MAX / 1000 - (*s - '0')) / 10) return -1;
        whole = whole * 10 + *s++ - '0';
        digits = 1;
    }
    if (*s == '.') {
        s++;
        while (*s >= '0' && *s <= '9') {
            if (scale) { frac += (*s - '0') * scale; scale /= 10; }
            else if (*s != '0') extra = 1;
            s++;
            digits = 1;
        }
    }
    if (*s == 's') s++;
    else if (*s == 'm') { unit = 60; s++; }
    else if (*s == 'h') { unit = 3600; s++; }
    if (!digits || *s) return -1;
    tail = ((frac + extra) * unit + 999999) / 1000000;
    if (whole > (LONG_MAX - tail) / (1000 * unit)) return -1;
    *ms = whole * 1000 * unit + tail;
    return 0;
}

static int signum(const char *s)
{
    static const char *names[] = {
        "HUP", "INT", "QUIT", "ILL", "TRAP", "ABRT", "BUS", "FPE",
        "KILL", "USR1", "SEGV", "USR2", "PIPE", "ALRM", "TERM", "CHLD",
        "CONT", "STOP", "TSTP", "TTIN", "TTOU", "WINCH", "URG", "XCPU",
        "XFSZ", "VTALRM", "PROF", "SYS"
    };
    static int numbers[] = {
        SIGHUP, SIGINT, SIGQUIT, SIGILL, SIGTRAP, SIGABRT, SIGBUS, SIGFPE,
        SIGKILL, SIGUSR1, SIGSEGV, SIGUSR2, SIGPIPE, SIGALRM, SIGTERM, SIGCHLD,
        SIGCONT, SIGSTOP, SIGTSTP, SIGTTIN, SIGTTOU, SIGWINCH, SIGURG, SIGXCPU,
        SIGXFSZ, SIGVTALRM, SIGPROF, SIGSYS
    };
    char *end;
    long n;
    int i;
    if (!strncmp(s, "SIG", 3)) s += 3;
    if (*s >= '0' && *s <= '9') {
        n = strtol(s, &end, 10);
        return !*end && n > 0 && n < NSIG ? (int)n : -1;
    }
    for (i = 0; i < 28; i++) if (!strcmp(s, names[i])) return numbers[i];
    return -1;
}

static int timer(long ms)
{
    struct itimerval t;
    memset(&t, 0, sizeof t);
    t.it_value.tv_sec = ms / 1000;
    t.it_value.tv_usec = ms % 1000 * 1000;
    return setitimer(ITIMER_REAL, &t, NULL);
}

int main(int argc, char **argv)
{
    long ms, after = 0;
    int i = 1, sig = SIGTERM, child, status, r, timed = 0;
    int watched[] = { SIGALRM, SIGCHLD, SIGHUP, SIGINT, SIGQUIT, SIGTERM };
    sigset_t mask, old;
    struct sigaction act, previous[6];
    while (i < argc && argv[i][0] == '-') {
        if (!strcmp(argv[i], "--")) { i++; break; }
        if ((!strcmp(argv[i], "-s") || !strcmp(argv[i], "-k")) && i + 1 < argc) {
            if (argv[i][1] == 's') {
                sig = signum(argv[i + 1]);
                if (sig < 0) goto usage;
            } else if (duration(argv[i + 1], &after)) goto usage;
            i += 2;
        } else goto usage;
    }
    if (i + 1 >= argc || duration(argv[i], &ms)) goto usage;
    i++;
    sigemptyset(&mask);
    memset(&act, 0, sizeof act);
    act.sa_handler = caught;
    sigemptyset(&act.sa_mask);
    for (r = 0; r < 6; r++) {
        sigaddset(&mask, watched[r]);
        if (sigaction(watched[r], &act, &previous[r])) { perror("timeout: sigaction"); return 125; }
    }
    if (sigprocmask(SIG_BLOCK, &mask, &old)) { perror("timeout: sigprocmask"); return 125; }
    child = fork();
    if (child < 0) { perror("timeout: fork"); return 125; }
    if (!child) {
        if (setpgid(0, 0)) { perror("timeout: setpgid"); _exit(125); }
        for (r = 0; r < 6; r++) sigaction(watched[r], &previous[r], NULL);
        sigprocmask(SIG_SETMASK, &old, NULL);
        execvp(argv[i], argv + i);
        r = errno == ENOENT ? 127 : 126;
        perror(argv[i]);
        _exit(r);
    }
    setpgid(child, child);
    r = tcgetpgrp(0);
    if (r > 0 && r == getpgrp()) {
        act.sa_handler = SIG_IGN;
        sigaction(SIGTTOU, &act, NULL);
        if (!tcsetpgrp(0, child)) {
            terminal = r;
            atexit(restore);
            kill(-child, SIGCONT);
        }
    }
    if (timer(ms)) {
        perror("timeout: timer");
        kill(-child, SIGKILL);
        waitpid(child, &status, 0);
        return 125;
    }
    for (;;) {
        r = waitpid(child, &status, WNOHANG);
        if (r == child) break;
        if (r < 0 && errno != EINTR) { perror("timeout: waitpid"); return 125; }
        if (forwarded) {
            r = (int)forwarded;
            forwarded = 0;
            kill(-child, r);
            kill(-child, SIGCONT);
        }
        if (expired) {
            expired = 0;
            r = timed ? SIGKILL : sig;
            timed = 1;
            kill(-child, r);
            if (r != SIGKILL && r != SIGSTOP) kill(-child, SIGCONT);
            if (timer(after)) { perror("timeout: timer"); kill(-child, SIGKILL); }
            after = 0;
        }
        sigsuspend(&old);
    }
    timer(0);
    if (timed) return WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL ? 137 : 124;
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
usage:
    fprintf(stderr, "usage: timeout [-s SIG] [-k KILLAFTER] DURATION CMD [ARG...]\n");
    return 125;
}
