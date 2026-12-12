/* sigacttest - sigaction's mask, flags and siginfo, for the posix suite
 * (tests/posix/run.sh; sigaction(2)):
 *
 *   sigacttest query | defer | nodefer | reset | info | chld | segv | fpe |
 *           eintr | restart | sleep | jmp | legacy | lock | nested | all
 *
 * query    reading an action changes nothing: it comes back whole, and
 *          a process reading it while a child sends that signal over
 *          and over is never ended by the default action
 * defer    while a handler runs, its signal and its sa_mask are
 *          blocked; afterwards the mask is as before
 * nodefer  SA_NODEFER leaves the signal unblocked in its handler
 * reset    SA_RESETHAND: the action is SIG_DFL once the handler is taken
 * info     SA_SIGINFO: kill(2) gives SI_USER, the sender's pid and uid
 * chld     SIGCHLD's siginfo for an exit and a kill (CLD_EXITED and its
 *          status, CLD_KILLED and the signal); a stop sends it with
 *          CLD_STOPPED, and not at all under SA_NOCLDSTOP
 * segv     a fault goes to the handler, with SEGV_MAPERR or SEGV_ACCERR
 *          and the address; siglongjmp leaves it with the signal
 *          unblocked; a blocked SIGSEGV ends the process
 * fpe      (trivm) division by zero: SIGFPE, FPE_INTDIV, the pc
 * eintr    a read waiting on a pipe returns -1, EINTR for a handler
 *          without SA_RESTART
 * restart  with SA_RESTART it goes on and reads what comes later
 * sleep    nanosleep and sleep end early for a handler (SA_RESTART or
 *          not) and tell what was left when it came (not counting the
 *          handler's own time)
 * lock     an F_SETLKW ended by EINTR leaves no wait behind: a later
 *          lock that waits for this process is not taken for a deadlock
 * nested   a second signal that comes while a SA_RESTART handler runs
 *          (with no system call yet) leaves that handler's registers
 *          alone, and the read it interrupted still goes on
 * jmp      sigsetjmp(env, 1) puts the mask back at siglongjmp; with 0
 *          the handler's blocked signal stays blocked
 * legacy   the old call (35), which programs linked before 97 make:
 *          the handler runs, unblocked, and calls restart
 *
 * Each case prints "<case> ok" when it holds, or "<case> FAILED: why". */
#include <sys/wait.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <signal.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <sys/time.h>

static char *what = "?";
static volatile int got, inmask, gotsig;
static volatile long gaddr;
static volatile int gcode, gpid, guid, gstatus, gsigno;

static void fail(char *why)
{
    printf("%s FAILED: %s (errno %d)\n", what, why, errno);
    exit(1);
}

#define CHECK(c, why) do { if (!(c)) fail(why); } while (0)

static int blocked(int sig)
{
    sigset_t o;
    sigprocmask(SIG_BLOCK, 0, &o);
    return sigismember(&o, sig) == 1;
}

static void on_count(int s) { (void)s; got++; }

/* records which of USR1 (1) and USR2 (2) are blocked while it runs */
static void on_mask(int s)
{
    (void)s;
    got++;
    inmask = blocked(SIGUSR1) + 2 * blocked(SIGUSR2);
}

static void on_info(int s, siginfo_t *si, void *ctx)
{
    (void)ctx;
    got++;
    gsigno = si->si_signo;
    gcode = si->si_code;
    gpid = (int)si->si_pid;
    guid = (int)si->si_uid;
    gstatus = si->si_status;
    gaddr = (long)si->si_addr;
    gotsig = s;
}

static int set(int sig, void (*h)(int), int flags, sigset_t mask)
{
    struct sigaction a;
    memset(&a, 0, sizeof a);
    a.sa_handler = h;
    a.sa_mask = mask;
    a.sa_flags = flags;
    return sigaction(sig, &a, 0);
}

static int setinfo(int sig, int flags)
{
    struct sigaction a;
    memset(&a, 0, sizeof a);
    a.sa_sigaction = on_info;
    sigemptyset(&a.sa_mask);
    a.sa_flags = SA_SIGINFO | flags;
    return sigaction(sig, &a, 0);
}

static sigset_t none(void)
{
    sigset_t s;
    sigemptyset(&s);
    return s;
}

/* how a child ended: the exit status, or 1000 + the signal */
static int child_end(int pid)
{
    int st;
    if (waitpid(pid, &st, 0) != pid) fail("waitpid");
    return WIFSIGNALED(st) ? 1000 + WTERMSIG(st) : WEXITSTATUS(st);
}

/* wait (sigsuspend, all unblocked) until got reaches n */
static void await(int n)
{
    sigset_t e = none();
    while (got < n) sigsuspend(&e);
}

static void t_query(void)
{
    what = "query";
    sigset_t m = none();
    sigaddset(&m, SIGUSR2);
    CHECK(set(SIGUSR1, on_count, SA_RESTART, m) == 0, "sigaction");
    struct sigaction o;
    memset(&o, 0, sizeof o);
    CHECK(sigaction(SIGUSR1, 0, &o) == 0, "read");
    CHECK(o.sa_handler == on_count, "the handler read back");
    CHECK(o.sa_flags & SA_RESTART, "the flags read back");
    CHECK(sigismember(&o.sa_mask, SIGUSR2) == 1 && sigismember(&o.sa_mask, SIGINT) == 0, "the mask read back");
    CHECK(sigaction(SIGKILL, 0, &o) == 0 && o.sa_handler == SIG_DFL, "reading SIGKILL's action");
    CHECK(sigaction(SIGKILL, &o, 0) == -1 && errno == EINVAL, "setting SIGKILL's action");
    /* a child sends SIGUSR1 while the parent reads its action: with the
     * old read (SIG_DFL for a moment) one of them ended the parent */
    got = 0;
    int parent = getpid(), pid = fork();
    if (pid == 0) {
        for (int i = 0; i < 300; i++) kill(parent, SIGUSR1);
        _exit(0);
    }
    for (int i = 0; i < 3000; i++) sigaction(SIGUSR1, 0, &o);
    CHECK(child_end(pid) == 0, "the sender");
    CHECK(got > 0, "no SIGUSR1 came");
    signal(SIGUSR1, SIG_DFL);
}

static void t_defer(int nodefer)
{
    what = nodefer ? "nodefer" : "defer";
    sigset_t m = none();
    sigaddset(&m, SIGUSR2);
    CHECK(set(SIGUSR1, on_mask, nodefer ? SA_NODEFER : 0, m) == 0, "sigaction");
    got = 0;
    inmask = -1;
    raise(SIGUSR1);
    CHECK(got == 1, "the handler did not run");
    CHECK(inmask == (nodefer ? 2 : 3), nodefer ? "SA_NODEFER: want only SIGUSR2 blocked" : "want SIGUSR1 and SIGUSR2 blocked");
    CHECK(!blocked(SIGUSR1) && !blocked(SIGUSR2), "the mask did not come back");
    signal(SIGUSR1, SIG_DFL);
}

static void t_reset(void)
{
    what = "reset";
    CHECK(set(SIGUSR1, on_count, SA_RESETHAND, none()) == 0, "sigaction");
    got = 0;
    raise(SIGUSR1);
    CHECK(got == 1, "the handler did not run");
    struct sigaction o;
    CHECK(sigaction(SIGUSR1, 0, &o) == 0 && o.sa_handler == SIG_DFL, "the action is not SIG_DFL after");
}

static void t_info(void)
{
    what = "info";
    sigset_t b = none();
    sigaddset(&b, SIGUSR1);
    sigprocmask(SIG_BLOCK, &b, 0);
    CHECK(setinfo(SIGUSR1, 0) == 0, "sigaction");
    got = 0;
    int parent = getpid(), pid = fork();
    if (pid == 0) { kill(parent, SIGUSR1); _exit(0); }
    await(1);
    CHECK(child_end(pid) == 0, "the sender");
    CHECK(gsigno == SIGUSR1 && gotsig == SIGUSR1, "si_signo");
    CHECK(gcode == SI_USER, "si_code is not SI_USER");
    CHECK(gpid == pid, "si_pid is not the sender's");
    CHECK(guid == (int)getuid(), "si_uid is not the sender's");
    sigprocmask(SIG_UNBLOCK, &b, 0);
    signal(SIGUSR1, SIG_DFL);
}

static void t_chld(void)
{
    what = "chld";
    sigset_t b = none();
    sigaddset(&b, SIGCHLD);
    sigprocmask(SIG_BLOCK, &b, 0);
    CHECK(setinfo(SIGCHLD, 0) == 0, "sigaction");
    got = 0;
    int pid = fork();
    if (pid == 0) _exit(7);
    await(1);
    CHECK(gcode == CLD_EXITED && gpid == pid && gstatus == 7, "an exit: want CLD_EXITED, the pid, status 7");
    CHECK(child_end(pid) == 7, "exit status");
    got = 0;
    pid = fork();
    if (pid == 0) { pause(); _exit(0); }
    kill(pid, SIGTERM);
    await(1);
    CHECK(gcode == CLD_KILLED && gpid == pid && gstatus == SIGTERM, "a kill: want CLD_KILLED, the pid, SIGTERM");
    CHECK(child_end(pid) == 1000 + SIGTERM, "killed");
    /* a stop: CLD_STOPPED, unless SA_NOCLDSTOP */
    for (int nostop = 0; nostop < 2; nostop++) {
        CHECK(setinfo(SIGCHLD, nostop ? SA_NOCLDSTOP : 0) == 0, "sigaction");
        sigprocmask(SIG_UNBLOCK, &b, 0);        /* take what the last child left pending */
        sigprocmask(SIG_BLOCK, &b, 0);
        got = 0;
        pid = fork();
        if (pid == 0) { raise(SIGSTOP); _exit(0); }
        int st;
        CHECK(waitpid(pid, &st, WUNTRACED) == pid && WIFSTOPPED(st), "the child did not stop");
        sigset_t e = none();
        if (!nostop) while (got < 1) sigsuspend(&e);
        else {
            sigprocmask(SIG_UNBLOCK, &b, 0);    /* anything pending is taken now */
            sigprocmask(SIG_BLOCK, &b, 0);
        }
        CHECK(nostop ? got == 0 : gcode == CLD_STOPPED && gstatus == SIGSTOP,
              nostop ? "SA_NOCLDSTOP: a stop sent SIGCHLD" : "a stop: want CLD_STOPPED and SIGSTOP");
        kill(pid, SIGCONT);
        CHECK(child_end(pid) == 0, "the stopped child");
    }
    sigprocmask(SIG_UNBLOCK, &b, 0);
    signal(SIGCHLD, SIG_DFL);
}

static sigjmp_buf env;

static void on_fault(int s, siginfo_t *si, void *ctx)
{
    on_info(s, si, ctx);
    siglongjmp(env, 1);
}

static int setfault(int sig)
{
    struct sigaction a;
    memset(&a, 0, sizeof a);
    a.sa_sigaction = on_fault;
    sigemptyset(&a.sa_mask);
    a.sa_flags = SA_SIGINFO;
    return sigaction(sig, &a, 0);
}

static void t_segv(void)
{
    what = "segv";
    long pg = sysconf(_SC_PAGESIZE);
    char *p = mmap(0, pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(p != MAP_FAILED, "mmap");
    CHECK(setfault(SIGSEGV) == 0, "sigaction");
    /* a page that allows reading only: ACCERR */
    CHECK(mprotect(p, pg, PROT_READ) == 0, "mprotect");
    got = 0;
    if (sigsetjmp(env, 1) == 0) {
        p[5] = 1;
        fail("the write did not fault");
    }
    CHECK(got == 1 && gsigno == SIGSEGV, "the handler did not run");
    CHECK(gcode == SEGV_ACCERR, "want SEGV_ACCERR");
    CHECK(gaddr == (long)(p + 5), "si_addr is not the address written");
    CHECK(!blocked(SIGSEGV), "SIGSEGV stayed blocked after siglongjmp");
    /* no mapping: MAPERR */
    CHECK(munmap(p, pg) == 0, "munmap");
    got = 0;
    if (sigsetjmp(env, 1) == 0) {
        volatile char c = p[7];
        (void)c;
        fail("the read did not fault");
    }
    CHECK(got == 1 && gcode == SEGV_MAPERR, "want SEGV_MAPERR");
    CHECK(gaddr == (long)(p + 7), "si_addr is not the address read");
    /* blocked, it ends the process (as with no handler) */
    int pid = fork();
    if (pid == 0) {
        sigset_t b = none();
        sigaddset(&b, SIGSEGV);
        sigprocmask(SIG_BLOCK, &b, 0);
        volatile char c = p[7];
        (void)c;
        _exit(0);
    }
    CHECK(child_end(pid) == 1000 + SIGSEGV, "a blocked SIGSEGV did not end the process");
    signal(SIGSEGV, SIG_DFL);
}

static void t_fpe(void)
{
    what = "fpe";
#ifdef __trivm__
    CHECK(setfault(SIGFPE) == 0, "sigaction");
    got = 0;
    volatile long zero = 0, x = 7;
    if (sigsetjmp(env, 1) == 0) {
        x = x / zero;
        fail("the division did not fault");
    }
    CHECK(got == 1 && gsigno == SIGFPE && gcode == FPE_INTDIV, "want SIGFPE, FPE_INTDIV");
    CHECK(gaddr != 0, "si_addr (the pc) is 0");
    signal(SIGFPE, SIG_DFL);
#endif
}

/* a read waiting on a pipe, SIGALRM after 100 ms; a child writes at 400 ms */
static void t_read(int restart)
{
    what = restart ? "restart" : "eintr";
    int fd[2];
    char c;
    CHECK(pipe(fd) == 0, "pipe");
    CHECK(set(SIGALRM, on_count, restart ? SA_RESTART : 0, none()) == 0, "sigaction");
    int pid = fork();
    if (pid == 0) { msleep(400); write(fd[1], "x", 1); _exit(0); }
    close(fd[1]);
    got = 0;
    struct itimerval v;
    memset(&v, 0, sizeof v);
    v.it_value.tv_usec = 100000;
    setitimer(ITIMER_REAL, &v, 0);
    errno = 0;
    long n = read(fd[0], &c, 1);
    CHECK(got == 1, "SIGALRM's handler did not run");
    if (restart) CHECK(n == 1 && c == 'x', "SA_RESTART: the read did not go on");
    else CHECK(n == -1 && errno == EINTR, "no SA_RESTART: want -1, EINTR");
    CHECK(child_end(pid) == 0, "the writer");
    close(fd[0]);
    signal(SIGALRM, SIG_DFL);
}

static void on_slow(int s) { (void)s; got++; msleep(500); }

static void t_sleep(void)
{
    what = "sleep";
    struct itimerval v;
    CHECK(set(SIGALRM, on_count, SA_RESTART, none()) == 0, "sigaction");
    memset(&v, 0, sizeof v);
    v.it_value.tv_usec = 200000;
    got = 0;
    setitimer(ITIMER_REAL, &v, 0);
    struct timespec t = { 2, 0 }, rem = { 0, 0 };
    long t0 = uptime();
    int r = nanosleep(&t, &rem);
    long dt = uptime() - t0;
    CHECK(got == 1, "the handler did not run");
    CHECK(r == -1 && errno == EINTR, "nanosleep: want -1, EINTR");
    CHECK(dt < 1500, "nanosleep went on after the signal");
    CHECK(rem.tv_sec >= 1 || rem.tv_nsec > 0, "nanosleep's rem is empty");
    CHECK(rem.tv_sec < 2, "nanosleep's rem is too long");
    setitimer(ITIMER_REAL, &v, 0);
    unsigned left = sleep(3);
    CHECK(got == 2, "the second handler did not run");
    CHECK(left >= 2 && left <= 3, "sleep did not return what was left");
    /* a handler that takes 500 ms: rem is what was left when it came */
    CHECK(set(SIGALRM, on_slow, 0, none()) == 0, "sigaction");
    setitimer(ITIMER_REAL, &v, 0);
    rem.tv_sec = rem.tv_nsec = 0;
    r = nanosleep(&t, &rem);
    CHECK(got == 3 && r == -1 && errno == EINTR, "nanosleep with a slow handler: want -1, EINTR");
    CHECK(rem.tv_sec * 1000 + rem.tv_nsec / 1000000 >= 1500, "rem counts the handler's time as slept");
    signal(SIGALRM, SIG_DFL);
}

/* lock bytes [at, at+1) of fd: F_SETLK, or F_SETLKW when wait */
static int lockat(int fd, long at, int wait)
{
    struct flock l;
    memset(&l, 0, sizeof l);
    l.l_type = F_WRLCK;
    l.l_whence = SEEK_SET;
    l.l_start = at;
    l.l_len = 1;
    return fcntl(fd, wait ? F_SETLKW : F_SETLK, &l);
}

static void t_lock(void)
{
    what = "lock";
    char path[] = "/tmp/sigacttest.lock";
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600), sync[2], go[2];
    CHECK(fd >= 0 && pipe(sync) == 0 && pipe(go) == 0, "open, pipe");
    CHECK(lockat(fd, 0, 0) == 0, "the parent's lock on byte 0");
    struct itimerval v;
    memset(&v, 0, sizeof v);
    v.it_value.tv_usec = 100000;
    int pid = fork();
    if (pid == 0) {                     /* holds byte 1, waits for byte 0 until SIGALRM */
        int cfd = open(path, O_RDWR);
        char c;
        if (cfd < 0 || lockat(cfd, 1, 0) != 0) _exit(10);
        set(SIGALRM, on_count, 0, none());
        setitimer(ITIMER_REAL, &v, 0);
        if (lockat(cfd, 0, 1) != -1 || errno != EINTR) _exit(11);
        write(sync[1], "r", 1);
        read(go[0], &c, 1);             /* asleep here, holding byte 1 */
        _exit(0);
    }
    char c;
    CHECK(read(sync[0], &c, 1) == 1, "the child did not get EINTR");
    msleep(100);                        /* the child is in its read */
    /* byte 1: the child holds it and waits for nothing; this waits, until SIGALRM */
    CHECK(set(SIGALRM, on_count, 0, none()) == 0, "sigaction");
    got = 0;
    setitimer(ITIMER_REAL, &v, 0);
    errno = 0;
    int r = lockat(fd, 1, 1);
    CHECK(r == -1 && errno == EINTR, errno == EDEADLK ? "a deadlock was seen: the child's old wait stayed" : "want -1, EINTR");
    write(go[1], "g", 1);
    CHECK(child_end(pid) == 0, "the child");
    close(fd);
    unlink(path);
    signal(SIGALRM, SIG_DFL);
}

static volatile long nested_sum;
static int busy_fd = -1;                /* on_busy says it has started (the sender waits for it) */

/* a SA_RESTART handler that computes without a system call, long
 * enough for a second signal to come meanwhile; it first tells the
 * sender it runs, so the second signal comes inside it whatever the
 * machine's speed or load (it came after it on a loaded host) */
static void on_busy(int s)
{
    (void)s;
    if (busy_fd >= 0) write(busy_fd, "b", 1);
    long sum = 0;
    for (long i = 0; i < 3000000; i++) sum += i % 7;
    nested_sum = sum;
    got++;
}

static void t_nested(void)
{
    what = "nested";
    long want = 0;
    for (long i = 0; i < 3000000; i++) want += i % 7;
    int fd[2], started[2];
    char c;
    CHECK(pipe(fd) == 0 && pipe(started) == 0, "pipe");
    busy_fd = started[1];
    CHECK(set(SIGUSR1, on_busy, SA_RESTART, none()) == 0, "sigaction USR1");
    CHECK(set(SIGUSR2, on_count, 0, none()) == 0, "sigaction USR2");
    got = 0;
    nested_sum = -1;
    int parent = getpid(), pid = fork();
    if (pid == 0) {
        char b;
        msleep(200);
        kill(parent, SIGUSR1);          /* the read is asleep: on_busy runs */
        read(started[0], &b, 1);        /* on_busy has begun */
        kill(parent, SIGUSR2);          /* while on_busy computes */
        msleep(1500);
        write(fd[1], "x", 1);
        _exit(0);
    }
    close(fd[1]);
    close(started[0]);
    long n = read(fd[0], &c, 1);
    busy_fd = -1;
    close(started[1]);
    CHECK(got == 2, "both handlers did not run");
    CHECK(nested_sum == want, "the first handler's registers were changed under it");
    CHECK(n == 1 && c == 'x', "the read did not go on after the handlers");
    CHECK(child_end(pid) == 0, "the sender");
    close(fd[0]);
    signal(SIGUSR1, SIG_DFL);
    signal(SIGUSR2, SIG_DFL);
}

static void on_jump(int s) { (void)s; got++; siglongjmp(env, 1); }

static void t_jmp(void)
{
    what = "jmp";
    signal(SIGUSR1, on_jump);
    for (int save = 1; save >= 0; save--) {
        got = 0;
        if (sigsetjmp(env, save) == 0) {
            raise(SIGUSR1);
            fail("the handler did not jump");
        }
        CHECK(got == 1, "the handler did not run");
        if (save) CHECK(!blocked(SIGUSR1), "sigsetjmp(env, 1): SIGUSR1 stayed blocked");
        else CHECK(blocked(SIGUSR1), "sigsetjmp(env, 0): the mask changed");
    }
    sigset_t b = none();
    sigaddset(&b, SIGUSR1);
    sigprocmask(SIG_UNBLOCK, &b, 0);
    signal(SIGUSR1, SIG_DFL);
}

long _sigaction(long sig, long handler, long tramp);
void __sigtramp(void);

static void t_legacy(void)
{
    what = "legacy";
    got = 0;
    inmask = -1;
    CHECK(_sigaction(SIGUSR1, (long)on_mask, (long)__sigtramp) == 0, "the old call");
    raise(SIGUSR1);
    CHECK(got == 1, "the handler did not run");
    CHECK(inmask == 0, "the old call's handler ran with its signal blocked");
    struct sigaction o;
    CHECK(sigaction(SIGUSR1, 0, &o) == 0 && o.sa_handler == on_mask, "read back");
    CHECK((o.sa_flags & SA_RESTART) && (o.sa_flags & SA_NODEFER), "the old call's flags");
    signal(SIGUSR1, SIG_DFL);
}

int main(int argc, char **argv)
{
    char *c = argc > 1 ? argv[1] : "all";
    int all = !strcmp(c, "all");
    setvbuf(stdout, 0, _IONBF, 0);
    if (all || !strcmp(c, "query")) { t_query(); printf("query ok\n"); }
    if (all || !strcmp(c, "defer")) { t_defer(0); printf("defer ok\n"); }
    if (all || !strcmp(c, "nodefer")) { t_defer(1); printf("nodefer ok\n"); }
    if (all || !strcmp(c, "reset")) { t_reset(); printf("reset ok\n"); }
    if (all || !strcmp(c, "info")) { t_info(); printf("info ok\n"); }
    if (all || !strcmp(c, "chld")) { t_chld(); printf("chld ok\n"); }
    if (all || !strcmp(c, "segv")) { t_segv(); printf("segv ok\n"); }
    if (all || !strcmp(c, "fpe")) { t_fpe(); printf("fpe ok\n"); }
    if (all || !strcmp(c, "eintr")) { t_read(0); printf("eintr ok\n"); }
    if (all || !strcmp(c, "restart")) { t_read(1); printf("restart ok\n"); }
    if (all || !strcmp(c, "sleep")) { t_sleep(); printf("sleep ok\n"); }
    if (all || !strcmp(c, "jmp")) { t_jmp(); printf("jmp ok\n"); }
    if (all || !strcmp(c, "legacy")) { t_legacy(); printf("legacy ok\n"); }
    if (all || !strcmp(c, "lock")) { t_lock(); printf("lock ok\n"); }
    if (all || !strcmp(c, "nested")) { t_nested(); printf("nested ok\n"); }
    return 0;
}
