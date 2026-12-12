/* masktest - signal masks around handlers and waits, for the posix
 * suite (tests/posix/run.sh; docs/OS.md "Signal masks and timers"):
 *
 *   masktest handler | ignore | stop | purge | thread | exec | all
 *
 * handler  sigreturn puts back the mask from before the handler, even
 *          when the handler changed it
 * ignore   sigsuspend does not end for a pending signal whose action is
 *          to ignore it; it ends for the handler that comes later
 * stop     sigsuspend does not end for a stop signal it let through:
 *          after SIGCONT it waits on, until a handler runs
 * purge    setting SIG_IGN discards the signal where it is pending
 * thread   a signal pending, blocked, on a thread that ends goes to one
 *          that stays, which takes it in sigsuspend
 * exec     a blocked pending signal stays pending over execve
 *
 * Each case prints "<case> ok" when it holds, or "<case> FAILED: why".
 * A child that waits is seen in procinfo as sleeping: nothing else makes
 * these children sleep. */
#include <sys/wait.h>
#include <signal.h>
#include <sched.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <trinix.h>

#define SELF "/bin/masktest"
static char *what = "?";
static volatile int got[NSIG];

static void on_sig(int s) { got[s]++; }

static void fail(char *why)
{
    printf("%s FAILED: %s (errno %d)\n", what, why, errno);
    exit(1);
}

#define CHECK(c, why) do { if (!(c)) fail(why); } while (0)

/* how a child ended: the exit status, or 1000 + the signal */
static int child_end(int pid)
{
    int st;
    if (waitpid(pid, &st, 0) != pid) fail("waitpid");
    return WIFSIGNALED(st) ? 1000 + WTERMSIG(st) : WEXITSTATUS(st);
}

static void child_ok(int pid, char *why)
{
    int r = child_end(pid);
    if (r) { printf("%s: the child ended with %d\n", what, r); fail(why); }
}

/* the state of process pid in procinfo (3 sleeping, 5 stopped), -1 gone */
static long state(int pid)
{
    struct procinfo pi;
    for (int s = 0; procinfo(s, &pi) == 0; s++)   /* -1 past the last slot */
        if (pi.pid == pid) return pi.state;
    return -1;
}

/* wait until pid sleeps; 0 when it ended (or became a zombie) first */
static int sleeps(int pid)
{
    long s;
    while ((s = state(pid)) != 3) {
        if (s < 0 || s == 4) return 0;
        msleep(1);
    }
    return 1;
}

static int blocked(int sig)
{
    sigset_t o;
    sigprocmask(SIG_BLOCK, 0, &o);
    return sigismember(&o, sig) == 1;
}

static void block(int sig, int how)
{
    sigset_t s;
    sigemptyset(&s);
    sigaddset(&s, sig);
    sigprocmask(how, &s, 0);
}

/* ---- the mask comes back after a handler ---- */
static void h_change(int s)
{
    got[s]++;
    block(SIGUSR2, SIG_BLOCK);          /* both stay for the handler's own run only */
    block(SIGHUP, SIG_UNBLOCK);
}

static void t_handler(void)
{
    what = "handler";
    signal(SIGUSR1, h_change);
    block(SIGHUP, SIG_BLOCK);
    raise(SIGUSR1);
    CHECK(got[SIGUSR1] == 1, "no handler");
    CHECK(!blocked(SIGUSR2), "a block made in the handler stayed");
    CHECK(blocked(SIGHUP), "an unblock made in the handler stayed");
    block(SIGHUP, SIG_UNBLOCK);
    signal(SIGUSR1, SIG_DFL);
    printf("handler ok\n");
}

/* ---- sigsuspend and a pending signal that is ignored ---- */
static void t_ignore(void)
{
    what = "ignore";
    int pid = fork();
    if (pid == 0) {
        sigset_t none;
        signal(SIGCHLD, on_sig);        /* caught, blocked: it stays pending ... */
        signal(SIGUSR1, on_sig);
        block(SIGCHLD, SIG_BLOCK);
        block(SIGUSR1, SIG_BLOCK);
        int c = fork();
        if (c == 0) _exit(0);
        while (state(c) != 4) sched_yield();   /* no sleep before sigsuspend's */
        signal(SIGCHLD, SIG_DFL);       /* ... and then its action is to ignore it */
        sigemptyset(&none);
        int r = sigsuspend(&none);
        _exit(r == -1 && errno == EINTR && got[SIGUSR1] == 1 && !got[SIGCHLD] ? 0 : 2);
    }
    if (sleeps(pid)) kill(pid, SIGUSR1);  /* not when sigsuspend returned at once */
    child_ok(pid, "sigsuspend ended for an ignored signal");
    printf("ignore ok\n");
}

/* ---- sigsuspend and a stop signal it lets through ---- */
static void t_stop(void)
{
    what = "stop";
    int st, pid = fork();
    if (pid == 0) {
        sigset_t none;
        setpgid(0, 0);                  /* a group with its parent outside it: not orphaned */
        signal(SIGUSR1, on_sig);
        block(SIGUSR1, SIG_BLOCK);
        block(SIGTSTP, SIG_BLOCK);
        raise(SIGTSTP);                 /* pending; sigsuspend lets it through */
        sigemptyset(&none);
        int r = sigsuspend(&none);
        _exit(r == -1 && errno == EINTR && got[SIGUSR1] == 1 ? 0 : 2);
    }
    CHECK(waitpid(pid, &st, WUNTRACED) == pid && WIFSTOPPED(st) && WSTOPSIG(st) == SIGTSTP, "no stop");
    kill(pid, SIGCONT);
    if (sleeps(pid)) kill(pid, SIGUSR1);
    child_ok(pid, "sigsuspend ended for a stop");
    printf("stop ok\n");
}

/* ---- SIG_IGN discards a pending signal ---- */
static void t_purge(void)
{
    what = "purge";
    sigset_t p;
    got[SIGUSR2] = 0;
    block(SIGUSR2, SIG_BLOCK);
    raise(SIGUSR2);
    CHECK(sigpending(&p) == 0 && sigismember(&p, SIGUSR2) == 1, "not pending");
    signal(SIGUSR2, SIG_DFL);           /* a default that ends the process: kept */
    CHECK(sigpending(&p) == 0 && sigismember(&p, SIGUSR2) == 1, "SIG_DFL discarded it");
    signal(SIGUSR2, SIG_IGN);
    CHECK(sigpending(&p) == 0 && sigismember(&p, SIGUSR2) == 0, "SIG_IGN kept it pending");
    signal(SIGUSR2, on_sig);
    block(SIGUSR2, SIG_UNBLOCK);
    CHECK(got[SIGUSR2] == 0, "a discarded signal ran");
    signal(SIGUSR2, SIG_DFL);
    printf("purge ok\n");
}

/* ---- a pending signal outlives the thread that had it ---- */
static void *waiter(void *a)
{
    sigset_t none;
    (void)a;
    sigemptyset(&none);
    sigsuspend(&none);                  /* SIGUSR1 comes when the main thread is gone */
    _exit(got[SIGUSR1] == 1 ? 0 : 2);
    return 0;
}

static void t_thread(void)
{
    what = "thread";
    int pid = fork();
    if (pid == 0) {
        pthread_t t;
        signal(SIGUSR1, on_sig);
        block(SIGUSR1, SIG_BLOCK);      /* in every thread */
        kill(getpid(), SIGUSR1);        /* pending on the main thread, which blocks it */
        if (pthread_create(&t, 0, waiter, 0)) _exit(3);
        pthread_exit(0);
    }
    /* before the fix the waiter slept for ever: give it 10 s */
    int st = 0, r = 0;
    for (int i = 0; i < 1000 && (r = waitpid(pid, &st, WNOHANG)) == 0; i++) msleep(10);
    if (r == 0) {
        kill(pid, SIGKILL);
        waitpid(pid, &st, 0);
        fail("the signal was lost with its thread");
    }
    CHECK(r == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0, "the waiter");
    printf("thread ok\n");
}

/* ---- pending over exec ---- */
static void t_exec(void)
{
    what = "exec";
    int pid = fork();
    if (pid == 0) {
        block(SIGUSR1, SIG_BLOCK);
        raise(SIGUSR1);
        execl(SELF, "masktest", "pendshow", (char *)0);
        _exit(3);
    }
    child_ok(pid, "the pending signal did not survive exec");
    printf("exec ok\n");
}

/* exit status 0 when SIGUSR1 is blocked and pending */
static int pendshow(void)
{
    sigset_t p;
    sigpending(&p);
    return blocked(SIGUSR1) && sigismember(&p, SIGUSR1) == 1 ? 0 : 1;
}

int main(int argc, char **argv)
{
    char *c = argc > 1 ? argv[1] : "all";
    int all = !strcmp(c, "all");
    setvbuf(stdout, 0, _IONBF, 0);
    if (!strcmp(c, "pendshow")) return pendshow();
    if (all || !strcmp(c, "handler")) t_handler();
    if (all || !strcmp(c, "ignore")) t_ignore();
    if (all || !strcmp(c, "stop")) t_stop();
    if (all || !strcmp(c, "purge")) t_purge();
    if (all || !strcmp(c, "thread")) t_thread();
    if (all || !strcmp(c, "exec")) t_exec();
    return 0;
}
