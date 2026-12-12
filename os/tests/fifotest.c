/* fifotest - the open of a named pipe as POSIX has it, for the posix
 * suite (tests/posix/run.sh, at 4 harts; docs/OS.md "Named pipes"):
 *
 *   fifotest order | nonblock | meet | gone | emfile | intr | kill | stop | harts | all
 *
 * order     a reader that opens first waits for the writer, and a writer
 *           that opens first for the reader; more data than a pipe holds
 * nonblock  O_NONBLOCK: a reader opens at once (end of file, no hangup
 *           in poll yet), a writer without a reader gets ENXIO; O_RDWR
 *           never waits and counts as a reader
 * meet      two readers waiting, then one writer: both opens end, the
 *           data is read once, then end of file
 * gone      a writer that opened and closed while the reader slept still
 *           ends the reader's wait (end of file)
 * emfile    a writer whose open fails with EMFILE does not end it
 * intr      an open interrupted by a handler (alarm, a signal) returns
 *           EINTR and is not counted any more: a non-blocking writer
 *           then gets ENXIO, a non-blocking reader end of file
 * kill      a killed opener is not counted any more
 * stop      a stopped opener stays counted and opens when continued
 * harts     pairs of openers racing on fresh FIFOs, on every hart
 *
 * Each case prints "<case> ok" when it holds, or "<case> FAILED: why".
 * A child that waits in open is seen in procinfo as sleeping (or
 * stopped): nothing else makes these children sleep. */
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/resource.h>
#include <signal.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <trinix.h>

static char *what = "?";
static char *F = "/tmp/fifotest";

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
    if (r) { printf("%s: the child stopped at step %d\n", what, r); fail(why); }
}

/* the state of process pid in procinfo (3 sleeping, 5 stopped), -1 gone */
static long state(int pid)
{
    struct procinfo pi;
    for (int s = 0; procinfo(s, &pi) == 0; s++)   /* -1 past the last slot */
        if (pi.pid == pid) return pi.state;
    return -1;
}

/* wait until pid sleeps (in its open) */
static void sleeping(int pid)
{
    long s;
    while ((s = state(pid)) != 3) {
        if (s < 0 || s == 4) fail("the child ended instead of waiting in open");
        msleep(1);
    }
}

static void fresh(char *f)
{
    unlink(f);
    CHECK(mkfifo(f, 0600) == 0, "mkfifo");
}

/* read fd to its end: how many characters, all c (else -1) */
static long drain(int fd, int c)
{
    char buf[512];
    long n = 0, k;
    while ((k = read(fd, buf, sizeof buf)) > 0)
        for (long i = 0; i < k; i++, n++) if (buf[i] != c) return -1;
    return k == 0 ? n : -1;
}

/* write n characters c */
static int fill(int fd, int c, long n)
{
    char buf[512];
    memset(buf, c, sizeof buf);
    while (n > 0) {
        long k = n < 512 ? n : 512;
        if (write(fd, buf, k) != k) return -1;
        n -= k;
    }
    return 0;
}

static void t_order(void)
{
    what = "order";
    fresh(F);
    int pid = fork();                   /* the reader first */
    if (pid == 0) {
        int r = open(F, O_RDONLY);
        if (r < 0) _exit(10);
        _exit(drain(r, 'a') == 5000 ? 0 : 11);
    }
    sleeping(pid);
    int w = open(F, O_WRONLY);          /* the reader is there: no wait */
    CHECK(w >= 0 && fill(w, 'a', 5000) == 0, "the writer after a waiting reader");
    close(w);
    child_ok(pid, "the reader that opened first");
    pid = fork();                       /* the writer first */
    if (pid == 0) {
        int w2 = open(F, O_WRONLY);
        if (w2 < 0) _exit(10);
        _exit(fill(w2, 'b', 5000) == 0 ? 0 : 11);
    }
    sleeping(pid);
    int r = open(F, O_RDONLY);
    CHECK(r >= 0, "the reader after a waiting writer");
    CHECK(drain(r, 'b') == 5000, "5000 characters, then end of file");
    close(r);
    child_ok(pid, "the writer that opened first");
    unlink(F);
    printf("%s ok\n", what);
}

static void t_nonblock(void)
{
    char c;
    struct pollfd pf;
    what = "nonblock";
    fresh(F);
    CHECK(open(F, O_WRONLY | O_NONBLOCK) < 0 && errno == ENXIO, "a writer, nonblocking, no reader: ENXIO");
    int r = open(F, O_RDONLY | O_NONBLOCK);
    CHECK(r >= 0 && read(r, &c, 1) == 0, "a reader, nonblocking, no writer: opens, end of file");
    pf.fd = r;
    pf.events = POLLIN;
    pf.revents = 0;
    CHECK(poll(&pf, 1, 0) == 0, "poll: no hangup before a writer came");
    int w = open(F, O_WRONLY | O_NONBLOCK);
    CHECK(w >= 0 && write(w, "x", 1) == 1, "a writer, nonblocking, with a reader");
    CHECK(read(r, &c, 1) == 1 && c == 'x', "the data");
    CHECK(read(r, &c, 1) < 0 && errno == EAGAIN, "empty, a writer: EAGAIN");
    close(w);
    CHECK(read(r, &c, 1) == 0, "the writer gone: end of file");
    CHECK(poll(&pf, 1, 0) == 1 && (pf.revents & POLLHUP), "poll: a hangup once the writer has gone");
    close(r);
    int rw = open(F, O_RDWR);           /* nobody else: no wait */
    CHECK(rw >= 0, "O_RDWR opens at once");
    w = open(F, O_WRONLY);              /* O_RDWR is a reader: no wait */
    CHECK(w >= 0 && write(w, "yz", 2) == 2, "a writer after O_RDWR");
    char b[2];
    CHECK(read(rw, b, 2) == 2 && b[0] == 'y' && b[1] == 'z', "read through O_RDWR");
    close(w);
    close(rw);
    unlink(F);
    printf("%s ok\n", what);
}

static void t_meet(void)
{
    int pid[2];
    what = "meet";
    fresh(F);
    for (int i = 0; i < 2; i++) {
        pid[i] = fork();
        if (pid[i] == 0) {
            int r = open(F, O_RDONLY);
            if (r < 0) _exit(255);
            long n = drain(r, 'm');
            _exit(n < 0 || n > 200 ? 255 : (int)n);
        }
    }
    sleeping(pid[0]);
    sleeping(pid[1]);
    int w = open(F, O_WRONLY);
    CHECK(w >= 0 && fill(w, 'm', 200) == 0, "the writer");
    close(w);
    int a = child_end(pid[0]), b = child_end(pid[1]);
    if (a + b != 200) printf("meet: the readers read %d and %d\n", a, b);
    CHECK(a + b == 200, "two readers read the 200 characters between them");
    unlink(F);
    printf("%s ok\n", what);
}

static void t_gone(void)
{
    what = "gone";
    fresh(F);
    int pid = fork();
    if (pid == 0) {
        int r = open(F, O_RDONLY);
        if (r < 0) _exit(10);
        char c;
        _exit(read(r, &c, 1) == 0 ? 0 : 11);
    }
    sleeping(pid);
    int w = open(F, O_WRONLY | O_NONBLOCK);  /* the waiting reader counts */
    CHECK(w >= 0, "a nonblocking writer with a reader waiting in open");
    close(w);                                /* gone before the reader ran */
    child_ok(pid, "the reader's open ends, then end of file");
    unlink(F);
    printf("%s ok\n", what);
}

/* a writer whose open fails for want of a descriptor (EMFILE) never
 * was an opener: the reader waiting in open waits on, and opens with the
 * writer that comes next */
static void t_emfile(void)
{
    what = "emfile";
    fresh(F);
    int pid = fork();
    if (pid == 0) {
        int r = open(F, O_RDONLY);
        if (r < 0) _exit(10);
        char c;
        _exit(read(r, &c, 1) == 1 && c == 'x' ? 0 : 11);
    }
    sleeping(pid);
    int w = fork();
    if (w == 0) {
        struct rlimit lim = { 3, 3 };    /* fds 0 to 2 are open: no other */
        if (setrlimit(RLIMIT_NOFILE, &lim) < 0) _exit(10);
        _exit(open(F, O_WRONLY) < 0 && errno == EMFILE ? 0 : 11);
    }
    child_ok(w, "the writer's open without a descriptor");
    msleep(100);                             /* time a wrongly woken reader needs to see end of file */
    CHECK(state(pid) == 3, "the reader's open ended with a writer that never opened");
    w = open(F, O_WRONLY);
    CHECK(w >= 0 && write(w, "x", 1) == 1, "the writer after it");
    close(w);
    child_ok(pid, "the reader's open, then the data");
    unlink(F);
    printf("%s ok\n", what);
}

static void on_sig(int s) { (void)s; }

static void t_intr(void)
{
    char c;
    what = "intr";
    fresh(F);
    int pid = fork();                   /* a reader, interrupted by alarm */
    if (pid == 0) {
        signal(SIGALRM, on_sig);
        alarm(1);
        if (open(F, O_RDONLY) >= 0) _exit(10);
        if (errno != EINTR) _exit(11);
        if (open(F, O_WRONLY | O_NONBLOCK) >= 0 || errno != ENXIO) _exit(12);
        _exit(0);
    }
    child_ok(pid, "a reader's open interrupted by alarm: EINTR, then no reader");
    CHECK(open(F, O_WRONLY | O_NONBLOCK) < 0 && errno == ENXIO, "no reader left behind");
    pid = fork();                       /* a writer, interrupted by a signal */
    if (pid == 0) {
        signal(SIGUSR1, on_sig);
        if (open(F, O_WRONLY) >= 0) _exit(10);
        _exit(errno == EINTR ? 0 : 11);
    }
    sleeping(pid);
    kill(pid, SIGUSR1);
    child_ok(pid, "a writer's open interrupted by a handler: EINTR");
    int r = open(F, O_RDONLY | O_NONBLOCK);
    CHECK(r >= 0 && read(r, &c, 1) == 0, "no writer left behind: end of file, not EAGAIN");
    close(r);
    pid = fork();                       /* a signal with no handler does not end the wait */
    if (pid == 0) {
        signal(SIGUSR1, on_sig);
        signal(SIGUSR2, SIG_IGN);
        int r2 = open(F, O_RDONLY);
        if (r2 < 0) _exit(10);
        _exit(read(r2, &c, 1) == 1 && c == 'i' ? 0 : 11);
    }
    sleeping(pid);
    kill(pid, SIGUSR2);
    kill(pid, SIGCHLD);
    sleeping(pid);
    int w = open(F, O_WRONLY);
    CHECK(w >= 0 && write(w, "i", 1) == 1, "the writer");
    close(w);
    child_ok(pid, "ignored signals leave the open waiting");
    unlink(F);
    printf("%s ok\n", what);
}

static void t_kill(void)
{
    char c;
    what = "kill";
    fresh(F);
    int pid = fork();
    if (pid == 0) { open(F, O_RDONLY); _exit(10); }
    sleeping(pid);
    kill(pid, SIGKILL);
    CHECK(child_end(pid) == 1000 + SIGKILL, "killed");
    CHECK(open(F, O_WRONLY | O_NONBLOCK) < 0 && errno == ENXIO, "a killed reader left behind");
    pid = fork();
    if (pid == 0) { open(F, O_WRONLY); _exit(10); }
    sleeping(pid);
    kill(pid, SIGTERM);                 /* a default action that ends it */
    CHECK(child_end(pid) == 1000 + SIGTERM, "terminated");
    int r = open(F, O_RDONLY | O_NONBLOCK);
    CHECK(r >= 0 && read(r, &c, 1) == 0, "a terminated writer left behind");
    close(r);
    unlink(F);
    printf("%s ok\n", what);
}

static void t_stop(void)
{
    int st;
    what = "stop";
    fresh(F);
    int pid = fork();
    if (pid == 0) {
        int r = open(F, O_RDONLY);
        if (r < 0) _exit(10);
        char c;
        if (read(r, &c, 1) != 1 || c != 's') _exit(11);
        _exit(read(r, &c, 1) == 0 ? 0 : 12);
    }
    sleeping(pid);
    kill(pid, SIGSTOP);
    CHECK(waitpid(pid, &st, WUNTRACED) == pid && WIFSTOPPED(st), "stopped");
    int w = open(F, O_WRONLY | O_NONBLOCK);  /* still counted while stopped */
    CHECK(w >= 0 && write(w, "s", 1) == 1, "a writer while the reader is stopped");
    close(w);
    kill(pid, SIGCONT);
    child_ok(pid, "the stopped reader opens when it continues");
    unlink(F);
    printf("%s ok\n", what);
}

/* pairs of a reader and a writer started together on a fresh FIFO each
 * round, so either may open first, on whichever harts they land */
#define PAIRS 4
#define ROUNDS 12
static void t_harts(void)
{
    char name[32];
    int pid[PAIRS * 2];
    what = "harts";
    for (int round = 0; round < ROUNDS; round++) {
        for (int i = 0; i < PAIRS; i++) {
            snprintf(name, sizeof name, "/tmp/fifoh%d", i);
            fresh(name);
        }
        for (int k = 0; k < PAIRS * 2; k++) {
            pid[k] = fork();
            if (pid[k] == 0) {
                snprintf(name, sizeof name, "/tmp/fifoh%d", k / 2);
                int c = 'a' + (k / 2 + round) % 26;
                if (k % 2) {
                    int w = open(name, O_WRONLY);
                    _exit(w >= 0 && fill(w, c, 3000) == 0 ? 0 : 10);
                }
                int r = open(name, O_RDONLY);
                _exit(r >= 0 && drain(r, c) == 3000 ? 0 : 11);
            }
        }
        for (int k = 0; k < PAIRS * 2; k++) child_ok(pid[k], k % 2 ? "a writer" : "a reader");
    }
    for (int i = 0; i < PAIRS; i++) {
        snprintf(name, sizeof name, "/tmp/fifoh%d", i);
        unlink(name);
    }
    printf("%s ok\n", what);
}

int main(int argc, char **argv)
{
    char *c = argc > 1 ? argv[1] : "all";
    int all = !strcmp(c, "all");
    setvbuf(stdout, 0, _IONBF, 0);
    if (all || !strcmp(c, "order")) t_order();
    if (all || !strcmp(c, "nonblock")) t_nonblock();
    if (all || !strcmp(c, "meet")) t_meet();
    if (all || !strcmp(c, "gone")) t_gone();
    if (all || !strcmp(c, "emfile")) t_emfile();
    if (all || !strcmp(c, "intr")) t_intr();
    if (all || !strcmp(c, "kill")) t_kill();
    if (all || !strcmp(c, "stop")) t_stop();
    if (all || !strcmp(c, "harts")) t_harts();
    return 0;
}
