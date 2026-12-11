/* posixtest - the cases of the posix suite (tests/posix/run.sh):
 * memory mappings, signal masks and timers, posix_spawn, ftw/nftw,
 * wordexp, semaphores.
 *
 *   posixtest mmap | mshare | mfile | mleak | sig | timer | spawn |
 *             ftw | wordexp | sem | semproc | semname | all
 *
 * Each case prints "<case> ok" when it holds, or "<case> FAILED: why".
 * The other words are its helpers, run by the cases themselves. */
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/resource.h>
#include <signal.h>
#include <sched.h>
#include <spawn.h>
#include <ftw.h>
#include <wordexp.h>
#include <semaphore.h>
#include <pthread.h>
#include <stdio.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

#define SELF "/bin/posixtest"
long _itimer(long which, long *nv, long *ov);   /* libc's call 95 (time.c) */
static long pg;                         /* the page size */
static char *what = "?";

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

/* run f in a child: how it ended */
static int in_child(void (*f)(char *), char *p)
{
    int pid = fork();
    if (pid == 0) {
        struct rlimit no = { 0, 0 };
        setrlimit(RLIMIT_CORE, &no);    /* the faults are expected: no core files */
        f(p);
        _exit(0);
    }
    return child_end(pid);
}

static void touch_write(char *p) { p[0] = 1; }
static void touch_read(char *p) { if (p[0] == 123) _exit(9); }

static long frames_free(void)
{
    char line[128];
    long v = -1;
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return -1;
    while (fgets(line, sizeof line, f))
        if (!strncmp(line, "FramesFree:", 11)) v = atol(line + 11);
    fclose(f);
    return v;
}

/* ---- mmap: anonymous private mappings, munmap, mprotect, MAP_FIXED ---- */
static void t_mmap(void)
{
    what = "mmap";
    char *p = mmap(0, 5 * pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(p != MAP_FAILED, "mmap");
    CHECK((long)p % pg == 0, "aligned");
    for (long i = 0; i < 5 * pg; i++) CHECK(p[i] == 0, "zero");
    for (long i = 0; i < 5 * pg; i++) p[i] = (char)(i % 101);
    for (long i = 0; i < 5 * pg; i++) CHECK(p[i] == (char)(i % 101), "pattern");
    /* the kernel writes into a mapping (read) and reads from one (write) */
    int fd[2];
    CHECK(pipe(fd) == 0, "pipe");
    CHECK(write(fd[1], p + 10, 50) == 50, "write from a mapping");
    CHECK(read(fd[0], p + 3 * pg, 50) == 50, "read into a mapping");
    close(fd[0]);
    close(fd[1]);
    CHECK(p[3 * pg + 49] == (char)(59 % 101), "kernel copy");
    /* a hole in the middle: faults there, not around it */
    CHECK(munmap(p + 2 * pg, pg) == 0, "munmap middle");
    CHECK(in_child(touch_read, p + 2 * pg) == 1000 + SIGSEGV, "unmapped page readable");
    CHECK(in_child(touch_read, p + pg) == 0, "neighbour gone");
    CHECK(p[4 * pg] == (char)(4 * pg % 101), "tail kept");
    /* read-only, then nothing, then writable again: the contents stay */
    CHECK(mprotect(p, 2 * pg, PROT_READ) == 0, "mprotect r");
    CHECK(in_child(touch_write, p) == 1000 + SIGSEGV, "write to PROT_READ");
    CHECK(in_child(touch_read, p) == 0, "read PROT_READ");
    CHECK(mprotect(p, 2 * pg, PROT_NONE) == 0, "mprotect none");
    CHECK(in_child(touch_read, p + pg) == 1000 + SIGSEGV, "read PROT_NONE");
    CHECK(mprotect(p, 2 * pg, PROT_READ | PROT_WRITE) == 0, "mprotect rw");
    CHECK(p[pg + 7] == (char)((pg + 7) % 101), "contents after PROT_NONE");
    p[pg + 7] = 5;
    CHECK(mprotect(p + 2 * pg, pg, PROT_READ) < 0 && errno == ENOMEM, "mprotect of a hole");
    /* MAP_FIXED into the hole replaces nothing; over a page replaces it */
    char *q = mmap(p + 2 * pg, pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    CHECK(q == p + 2 * pg && q[5] == 0, "MAP_FIXED");
    q = mmap(p + 4 * pg, pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    CHECK(q == p + 4 * pg && q[0] == 0, "MAP_FIXED over a page");
    CHECK(munmap(p, 5 * pg) == 0, "munmap all");
    CHECK(munmap(p, 5 * pg) == 0, "munmap nothing");
    CHECK(in_child(touch_read, p) == 1000 + SIGSEGV, "after munmap");
    /* errors */
    CHECK(mmap(0, 0, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) == MAP_FAILED && errno == EINVAL, "len 0");
    CHECK(mmap(0, pg, PROT_READ, MAP_ANONYMOUS, -1, 0) == MAP_FAILED && errno == EINVAL, "no type");
    CHECK(mmap(0, pg, PROT_READ, MAP_PRIVATE, 77, 0) == MAP_FAILED && errno == EBADF, "bad fd");
    CHECK(munmap(p + 1, pg) < 0 && errno == EINVAL, "munmap unaligned");
    /* a length near the largest long: refused, never a negative page count */
    CHECK(mmap(0, LONG_MAX - 1, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) == MAP_FAILED && errno == ENOMEM,
          "huge len");
    CHECK(munmap(p, LONG_MAX - 1) < 0 && errno == EINVAL, "munmap huge len");
    CHECK(mprotect(p, LONG_MAX - 1, PROT_READ) < 0 && errno == EINVAL, "mprotect huge len");
    /* below the gap (the heap): EINVAL, and the mapping the range reaches stays */
    p = mmap(0, pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(p != MAP_FAILED, "mmap again");
    p[0] = 9;
    char *h = (char *)((long)sbrk(0) / pg * pg - pg);
    CHECK(munmap(h, p + pg - h) < 0 && errno == EINVAL, "munmap below the gap");
    CHECK(mprotect(h, pg, PROT_READ) < 0 && errno == EINVAL, "mprotect below the gap");
    CHECK(p[0] == 9, "mapping removed from below the gap");
    munmap(p, pg);
    /* the heap still grows beside mappings; a mapping limit */
    char *big = malloc(200 * pg);
    CHECK(big != 0, "malloc beside a mapping");
    memset(big, 7, 200 * pg);
    free(big);
    char *m[70];
    int n = 0;
    while (n < 70 && (m[n] = mmap(0, pg, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0)) != MAP_FAILED) n++;
    CHECK(n == 64 && errno == ENOMEM, "64 mappings");
    for (int i = 0; i < n; i++) munmap(m[i], pg);
    CHECK(sched_yield() == 0, "sched_yield");
    printf("mmap ok\n");
}

/* ---- MAP_SHARED: across fork, and with threads on every hart ---- */
static long *sh;

static void *thr_add(void *a)
{
    long k = (long)a;
    for (long i = 0; i < 64; i++) sh[k * 64 + i] = k * 1000 + i;   /* each thread faults its own pages in */
    return 0;
}

static void t_mshare(void)
{
    what = "mshare";
    long n = 4 * 64 * (long)sizeof(long);
    sh = mmap(0, n, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    char *priv = mmap(0, pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(sh != MAP_FAILED && priv != MAP_FAILED, "mmap");
    priv[0] = 1;
    int pid = fork();
    if (pid == 0) {
        sh[0] = 4242;                   /* shared: the parent sees it */
        priv[0] = 2;                    /* private: it does not */
        sh[200] = priv[0];
        _exit(0);
    }
    CHECK(child_end(pid) == 0, "child");
    CHECK(sh[0] == 4242 && sh[200] == 2, "shared write lost");
    CHECK(priv[0] == 1, "private write leaked");
    pthread_t t[4];
    for (long k = 0; k < 4; k++) CHECK(pthread_create(&t[k], 0, thr_add, (void *)k) == 0, "thread");
    for (int k = 0; k < 4; k++) pthread_join(t[k], 0);
    pid = fork();
    if (pid == 0) {                     /* the child sees what the threads wrote */
        for (long k = 0; k < 4; k++)
            for (long i = 0; i < 64; i++) if (sh[k * 64 + i] != k * 1000 + i) _exit(3);
        _exit(0);
    }
    CHECK(child_end(pid) == 0, "threads' writes");
    /* /dev/zero mapped shared is anonymous */
    int z = open("/dev/zero", O_RDWR);
    int *zp = mmap(0, pg, PROT_READ | PROT_WRITE, MAP_SHARED, z, 0);
    close(z);
    CHECK(zp != MAP_FAILED && zp[3] == 0, "/dev/zero");
    if ((pid = fork()) == 0) { zp[3] = 9; _exit(0); }
    child_end(pid);
    CHECK(zp[3] == 9, "/dev/zero shared");
    printf("mshare ok\n");
}

/* ---- file mappings ---- */
static void t_mfile(void)
{
    what = "mfile";
    char *path = "/tmp/mfile";
    long n = 2 * pg + 100;
    char *buf = malloc(n);
    for (long i = 0; i < n; i++) buf[i] = (char)('a' + i % 26);
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
    CHECK(fd >= 0 && write(fd, buf, n) == n, "write file");
    close(fd);
    /* private: a copy, writable even from a read-only descriptor */
    fd = open(path, O_RDONLY);
    char *p = mmap(0, n, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
    CHECK(p != MAP_FAILED, "mmap private");
    CHECK(!memcmp(p, buf, n), "private contents");
    CHECK(p[n] == 0 && p[3 * pg - 1] == 0, "past the end");
    p[0] = 'Z';
    char *q = mmap(0, pg, PROT_READ, MAP_PRIVATE, fd, pg);      /* an offset */
    CHECK(q != MAP_FAILED && !memcmp(q, buf + pg, pg), "offset");
    CHECK(mmap(0, pg, PROT_READ, MAP_PRIVATE, fd, 1) == MAP_FAILED && errno == EINVAL, "unaligned offset");
    CHECK(mmap(0, pg, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) == MAP_FAILED && errno == EACCES,
          "shared writable from read-only");
    char *r = mmap(0, n, PROT_READ, MAP_SHARED, fd, 0);
    CHECK(r != MAP_FAILED && !memcmp(r, buf, n), "shared read-only");
    CHECK(mprotect(r, pg, PROT_READ | PROT_WRITE) < 0 && errno == EACCES, "mprotect up on a read-only file");
    munmap(r, n);
    /* offsets far past the end: MAP_SHARED would hold every page up to
     * there (more than all memory: ENOMEM, never an overflowed count);
     * MAP_PRIVATE there is zeros */
    for (long off = pg * 1048576L; off > 0 && off <= LONG_MAX / 2; off *= 2) {
        CHECK(mmap(0, pg, PROT_READ, MAP_SHARED, fd, off) == MAP_FAILED && errno == ENOMEM, "shared, huge offset");
        char *z = mmap(0, pg, PROT_READ, MAP_PRIVATE, fd, off);
        CHECK(z != MAP_FAILED && z[0] == 0 && z[pg - 1] == 0, "private, huge offset");
        munmap(z, pg);
    }
    munmap(q, pg);
    munmap(p, n);
    close(fd);
    char c;
    fd = open(path, O_RDONLY);
    CHECK(read(fd, &c, 1) == 1 && c == 'a', "private write reached the file");
    close(fd);
    /* shared writable: one set of pages for two processes, written back at the last unmap */
    fd = open(path, O_RDWR);
    p = mmap(0, n, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    CHECK(p != MAP_FAILED, "mmap shared");
    int pid = fork();
    if (pid == 0) {
        int f2 = open(path, O_RDWR);
        char *s = mmap(0, n, PROT_READ | PROT_WRITE, MAP_SHARED, f2, 0);   /* its own mapping of the file */
        if (s == MAP_FAILED) _exit(2);
        s[1] = 'Y';
        s[n - 1] = '!';
        _exit(0);
    }
    CHECK(child_end(pid) == 0, "child mapping");
    CHECK(p[1] == 'Y' && p[n - 1] == '!', "two mappings of a file differ");
    close(fd);
    CHECK(munmap(p, n) == 0, "munmap");
    fd = open(path, O_RDONLY);
    CHECK(read(fd, buf, n) == n && buf[1] == 'Y' && buf[n - 1] == '!' && buf[2] == 'c', "written back");
    close(fd);
    /* mapped PROT_READ, then mprotect'ed to write: the store goes back too */
    fd = open(path, O_RDWR);
    p = mmap(0, n, PROT_READ, MAP_SHARED, fd, 0);
    CHECK(p != MAP_FAILED && mprotect(p, pg, PROT_READ | PROT_WRITE) == 0, "mprotect up");
    p[3] = 'W';
    CHECK(munmap(p, n) == 0, "munmap after mprotect");
    CHECK(lseek(fd, 3, SEEK_SET) == 3 && read(fd, &c, 1) == 1 && c == 'W', "store after mprotect lost");
    close(fd);
    struct stat st;
    CHECK(stat(path, &st) == 0 && st.st_size == n, "size kept");
    unlink(path);
    free(buf);
    printf("mfile ok\n");
}

/* ---- no frames lost by mappings over fork, exit, exec, munmap ---- */
static void leak_round(void)
{
    for (int k = 0; k < 6; k++) {
        char *a = mmap(0, 8 * pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        char *s = mmap(0, 4 * pg, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
        for (int i = 0; i < 8; i++) a[i * pg] = 1;
        s[0] = 1;
        int pid = fork();
        if (pid == 0) {                 /* the child touches, splits, and exits or execs with them */
            for (int i = 0; i < 8; i++) a[i * pg + 1] = 2;
            mprotect(a + pg, pg, PROT_NONE);
            munmap(a + 3 * pg, pg);
            if (k % 2) execl(SELF, "posixtest", "true", (char *)0);
            _exit(0);
        }
        child_end(pid);
        munmap(a, 8 * pg);
        munmap(s, 4 * pg);
    }
}

static void t_mleak(void)
{
    what = "mleak";
    leak_round();                       /* the kernel's caches settle (page tables) */
    long f0 = frames_free();
    for (int i = 0; i < 4; i++) leak_round();
    long f1 = frames_free();
    CHECK(f0 > 0 && f1 > 0, "meminfo");
    if (f0 - f1 > 20) { printf("mleak FAILED: %ld frames lost\n", f0 - f1); exit(1); }
    printf("mleak ok\n");
}

/* ---- signal masks, sigsuspend ---- */
static volatile int got[NSIG];

static void on_sig(int s) { got[s]++; }

static void *thr_mask(void *a)
{
    sigset_t s, o;
    sigemptyset(&s);
    sigaddset(&s, SIGUSR2);
    pthread_sigmask(SIG_BLOCK, &s, 0);
    pthread_sigmask(SIG_BLOCK, 0, &o);
    return (void *)(long)(sigismember(&o, SIGUSR2) == 1 && sigismember(&o, SIGUSR1) == 1);
}

static void t_sig(void)
{
    what = "sig";
    sigset_t s, o, pend;
    signal(SIGUSR1, on_sig);
    signal(SIGALRM, on_sig);
    CHECK(sigemptyset(&s) == 0 && sigaddset(&s, SIGUSR1) == 0 && sigismember(&s, SIGUSR1) == 1, "sets");
    CHECK(sigismember(&s, SIGUSR2) == 0 && sigaddset(&s, 99) < 0 && errno == EINVAL, "sets 2");
    sigfillset(&o);
    CHECK(sigismember(&o, SIGTERM) == 1 && sigdelset(&o, SIGTERM) == 0 && sigismember(&o, SIGTERM) == 0, "fill");
    CHECK(sigprocmask(SIG_BLOCK, &s, &o) == 0 && !sigismember(&o, SIGUSR1), "block");
    raise(SIGUSR1);
    CHECK(got[SIGUSR1] == 0, "a blocked signal ran");
    CHECK(sigpending(&pend) == 0 && sigismember(&pend, SIGUSR1) == 1, "sigpending");
    CHECK(sigprocmask(SIG_UNBLOCK, &s, 0) == 0, "unblock");
    CHECK(got[SIGUSR1] == 1, "unblocked signal not taken");
    /* SIGKILL cannot be blocked: a child that blocks all is still killed */
    int pid = fork();
    if (pid == 0) {
        sigset_t all;
        sigfillset(&all);
        sigprocmask(SIG_SETMASK, &all, 0);
        for (;;) pause();
    }
    msleep(50);
    kill(pid, SIGTERM);                 /* blocked: stays */
    msleep(50);
    CHECK(waitpid(pid, 0, WNOHANG) == 0, "blocked SIGTERM killed");
    kill(pid, SIGKILL);
    CHECK(child_end(pid) == 1000 + SIGKILL, "SIGKILL");
    /* a mask is inherited by fork and exec; a blocked pending one wakes no sleeper */
    sigaddset(&s, SIGUSR2);
    sigprocmask(SIG_BLOCK, &s, 0);
    pid = fork();
    if (pid == 0) execl(SELF, "posixtest", "maskshow", (char *)0);
    CHECK(child_end(pid) == 3, "mask after exec");
    sigemptyset(&s);
    sigaddset(&s, SIGUSR1);
    sigprocmask(SIG_SETMASK, &s, 0);
    /* threads have their own mask, starting from the creator's */
    pthread_t t;
    void *r;
    pthread_create(&t, 0, thr_mask, 0);
    pthread_join(t, &r);
    CHECK(r == (void *)1, "thread mask");
    sigprocmask(SIG_SETMASK, 0, &o);
    CHECK(!sigismember(&o, SIGUSR2), "a thread's mask leaked");
    /* sigsuspend: the classic way to wait for SIGALRM without a race */
    sigemptyset(&s);
    sigaddset(&s, SIGALRM);
    sigprocmask(SIG_SETMASK, &s, 0);
    got[SIGALRM] = 0;
    alarm(1);
    msleep(1200);                       /* it comes while blocked */
    CHECK(got[SIGALRM] == 0, "blocked SIGALRM ran");
    sigemptyset(&o);
    CHECK(sigsuspend(&o) == -1 && errno == EINTR, "sigsuspend");
    CHECK(got[SIGALRM] == 1, "sigsuspend: no handler");
    sigprocmask(SIG_BLOCK, 0, &o);
    CHECK(sigismember(&o, SIGALRM) == 1, "sigsuspend: mask not back");
    sigemptyset(&s);
    sigprocmask(SIG_SETMASK, &s, 0);
    printf("sig ok\n");
}

/* exit status 3: SIGUSR1 and SIGUSR2 blocked (fork, exec) */
static int maskshow(void)
{
    sigset_t o;
    sigprocmask(SIG_BLOCK, 0, &o);
    return (sigismember(&o, SIGUSR1) == 1) + 2 * (sigismember(&o, SIGUSR2) == 1);
}

/* exit status: 1 when SIGUSR1 is ignored (spawn's SETSIGDEF) */
static int ignshow(void)
{
    struct sigaction a;
    sigaction(SIGUSR1, 0, &a);
    return a.sa_handler == SIG_IGN;
}

/* ---- interval timers ---- */
static void t_timer(void)
{
    what = "timer";
    struct itimerval v, o;
    sigset_t s, e;
    signal(SIGALRM, on_sig);
    sigemptyset(&s);
    sigaddset(&s, SIGALRM);
    sigemptyset(&e);
    sigprocmask(SIG_BLOCK, &s, 0);
    got[SIGALRM] = 0;
    memset(&v, 0, sizeof v);
    v.it_value.tv_usec = 30000;
    v.it_interval.tv_usec = 20000;
    long t0 = uptime();
    CHECK(setitimer(ITIMER_REAL, &v, 0) == 0, "setitimer");
    CHECK(getitimer(ITIMER_REAL, &o) == 0 && o.it_interval.tv_usec == 20000 && o.it_value.tv_sec == 0, "getitimer");
    while (got[SIGALRM] < 5) sigsuspend(&e);
    long dt = uptime() - t0;
    CHECK(dt >= 110, "five ticks came too soon");
    memset(&v, 0, sizeof v);
    CHECK(setitimer(ITIMER_REAL, &v, &o) == 0 && o.it_interval.tv_usec == 20000, "stop");
    sigprocmask(SIG_UNBLOCK, &s, 0);    /* one may be pending from before the stop */
    int n = got[SIGALRM];
    msleep(150);
    CHECK(got[SIGALRM] == n, "timer did not stop");
    sigprocmask(SIG_BLOCK, &s, 0);
    CHECK(getitimer(ITIMER_REAL, &o) == 0 && !o.it_value.tv_sec && !o.it_value.tv_usec, "stopped value");
    CHECK(setitimer(ITIMER_VIRTUAL, &v, 0) < 0 && errno == EINVAL, "ITIMER_VIRTUAL");
    v.it_value.tv_sec = 5;
    setitimer(ITIMER_REAL, &v, 0);
    CHECK(alarm(0) >= 4, "alarm sees setitimer");
    CHECK(getitimer(ITIMER_REAL, &o) == 0 && !o.it_value.tv_sec && !o.it_value.tv_usec, "alarm(0) stops it");
    /* the kernel's call with values near the largest long: due far in
     * the future (clamped), never wrapped round to now */
    long nv[2] = { LONG_MAX - 1, LONG_MAX - 1 }, ov[2];
    CHECK(_itimer(ITIMER_REAL, nv, 0) == 0, "huge itimer");
    msleep(100);
    CHECK(sigpending(&e) == 0 && !sigismember(&e, SIGALRM), "huge itimer fired at once");
    CHECK(_itimer(ITIMER_REAL, 0, ov) == 0 && ov[0] > 1000000000L && ov[1] > 1000000000L, "huge itimer value");
    nv[0] = nv[1] = 0;
    _itimer(ITIMER_REAL, nv, 0);
    sigprocmask(SIG_UNBLOCK, &s, 0);
    printf("timer ok\n");
}

/* ---- posix_spawn ---- */
static int file_is(char *path, char *want)
{
    char b[256];
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    long n = read(fd, b, sizeof b - 1);
    close(fd);
    b[n < 0 ? 0 : n] = 0;
    return !strcmp(b, want);
}

extern char **environ;

static void t_spawn(void)
{
    what = "spawn";
    posix_spawn_file_actions_t fa;
    posix_spawnattr_t at;
    pid_t pid;
    char *echo[] = { "echo", "hello", "spawn", 0 };
    posix_spawn_file_actions_init(&fa);
    CHECK(posix_spawn_file_actions_addopen(&fa, 1, "/tmp/sp.out", O_WRONLY | O_CREAT | O_TRUNC, 0644) == 0, "addopen");
    CHECK(posix_spawn(&pid, "/bin/echo", &fa, 0, echo, environ) == 0, "spawn echo");
    CHECK(child_end((int)pid) == 0, "echo status");
    CHECK(file_is("/tmp/sp.out", "hello spawn\n"), "addopen output");
    posix_spawn_file_actions_destroy(&fa);
    /* dup2 and close, PATH search */
    int fd = open("/tmp/sp.out", O_WRONLY | O_TRUNC);
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, fd, 1);
    posix_spawn_file_actions_addclose(&fa, fd);
    CHECK(posix_spawnp(&pid, "echo", &fa, 0, echo, environ) == 0, "spawnp");
    CHECK(child_end((int)pid) == 0, "spawnp status");
    close(fd);
    CHECK(file_is("/tmp/sp.out", "hello spawn\n"), "dup2 output");
    posix_spawn_file_actions_destroy(&fa);
    /* errors come back as the result */
    CHECK(posix_spawn(&pid, "/bin/nonesuch", 0, 0, echo, environ) == ENOENT, "missing program");
    CHECK(posix_spawnp(&pid, "nonesuch", 0, 0, echo, environ) == ENOENT, "missing in PATH");
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/nonesuch/x", O_RDONLY, 0);
    CHECK(posix_spawn(&pid, "/bin/echo", &fa, 0, echo, environ) == ENOENT, "failed open action");
    posix_spawn_file_actions_destroy(&fa);
    /* attributes: process group, mask, default dispositions */
    char *mask[] = { "posixtest", "maskshow", 0 }, *ign[] = { "posixtest", "ignshow", 0 };
    sigset_t s;
    posix_spawnattr_init(&at);
    sigemptyset(&s);
    sigaddset(&s, SIGUSR2);
    posix_spawnattr_setsigmask(&at, &s);
    posix_spawnattr_setpgroup(&at, 0);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETPGROUP);
    CHECK(posix_spawn(&pid, SELF, 0, &at, mask, environ) == 0, "spawn self");
    int pg2 = getpgid((int)pid);
    CHECK(child_end((int)pid) == 2, "setsigmask");
    CHECK(pg2 == (int)pid || pg2 < 0, "setpgroup");
    signal(SIGUSR1, SIG_IGN);
    CHECK(posix_spawn(&pid, SELF, 0, 0, ign, environ) == 0 && child_end((int)pid) == 1, "ignored inherited");
    sigemptyset(&s);
    sigaddset(&s, SIGUSR1);
    posix_spawnattr_setsigdefault(&at, &s);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSIGDEF);
    CHECK(posix_spawn(&pid, SELF, 0, &at, ign, environ) == 0 && child_end((int)pid) == 0, "setsigdef");
    signal(SIGUSR1, SIG_DFL);
    posix_spawnattr_destroy(&at);
    unlink("/tmp/sp.out");
    printf("spawn ok\n");
}

/* ---- ftw, nftw ---- */
static char seen[2048];
static int cdok;

static void note(char *s)
{
    if (strlen(seen) + strlen(s) + 2 < sizeof seen) { strcat(seen, s); strcat(seen, " "); }
}

static int fn_n(const char *p, const struct stat *st, int type, struct FTW *f)
{
    char b[300];
    (void)st;
    snprintf(b, sizeof b, "%s:%d:%d", (char *)p + f->base, type, f->level);
    note(b);
    return 0;
}

static int fn_cd(const char *p, const struct stat *st, int type, struct FTW *f)
{
    struct stat s2;
    (void)st;
    (void)type;
    if (lstat((char *)p + f->base, &s2) < 0) cdok = 0;   /* its name works from the directory it is in */
    return 0;
}

static int fn_old(const char *p, const struct stat *st, int type)
{
    (void)st;
    if (type == FTW_D || type == FTW_F) note((char *)p);
    return 0;
}

static int fn_stop(const char *p, const struct stat *st, int type, struct FTW *f)
{
    (void)p;
    (void)st;
    (void)f;
    return type == FTW_F ? 7 : 0;
}

/* the words of seen in sorted order, compared with want */
static int seen_is(char *want)
{
    static char copy[2048];
    char *w[64], *s = copy;
    int n = 0;
    strcpy(copy, seen);                 /* seen keeps the order for before() */
    while (*s && n < 64) {
        w[n++] = s;
        while (*s && *s != ' ') s++;
        if (*s) *s++ = 0;
    }
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && strcmp(w[j - 1], w[j]) > 0; j--) { char *t = w[j]; w[j] = w[j - 1]; w[j - 1] = t; }
    char out[2048];
    out[0] = 0;
    for (int i = 0; i < n; i++) { strcat(out, w[i]); if (i + 1 < n) strcat(out, " "); }
    if (strcmp(out, want)) printf("ftw: got   %s\nftw: wanted %s\n", out, want);
    return !strcmp(out, want);
}

/* the order of two notes in seen */
static int before(char *a, char *b)
{
    char *x = strstr(seen, a), *y = strstr(seen, b);
    return x && y && x < y;
}

static void t_ftw(void)
{
    what = "ftw";
    system("rm -rf /tmp/ft; mkdir -p /tmp/ft/b/c; echo x > /tmp/ft/a; echo y > /tmp/ft/b/c/d; ln -s a /tmp/ft/l; ln -s nowhere /tmp/ft/n");
    seen[0] = 0;
    CHECK(nftw("/tmp/ft", fn_n, 8, 0) == 0, "nftw");
    CHECK(seen_is("a:0:1 b:1:1 c:1:2 d:0:3 ft:1:0 l:0:1 n:6:1"), "plain walk");
    CHECK(before("ft:", "b:") && before("b:", "c:"), "preorder");
    seen[0] = 0;
    CHECK(nftw("/tmp/ft/", fn_n, 8, FTW_PHYS | FTW_DEPTH) == 0, "nftw phys depth");
    CHECK(seen_is("a:0:1 b:5:1 c:5:2 d:0:3 ft:5:0 l:4:1 n:4:1"), "FTW_PHYS|FTW_DEPTH");
    CHECK(before("d:", "c:") && before("c:", "b:"), "postorder");
    seen[0] = 0;
    CHECK(nftw("/tmp/ft", fn_n, 8, FTW_MOUNT | FTW_PHYS) == 0, "nftw mount");
    CHECK(seen_is("a:0:1 b:1:1 c:1:2 d:0:3 ft:1:0 l:4:1 n:4:1"), "FTW_MOUNT");
    char cwd[256], after[256];
    getcwd(cwd, sizeof cwd);
    cdok = 1;
    CHECK(nftw("/tmp/ft", fn_cd, 8, FTW_CHDIR | FTW_PHYS) == 0 && cdok, "FTW_CHDIR");
    chdir("/tmp");
    cdok = 1;
    CHECK(nftw("ft/b", fn_cd, 8, FTW_CHDIR) == 0 && cdok, "FTW_CHDIR relative");
    getcwd(after, sizeof after);
    CHECK(!strcmp(after, "/tmp"), "FTW_CHDIR: cwd not restored");
    chdir(cwd);
    seen[0] = 0;
    CHECK(ftw("/tmp/ft/b", fn_old, 4) == 0, "ftw");
    CHECK(seen_is("/tmp/ft/b /tmp/ft/b/c /tmp/ft/b/c/d"), "ftw names");
    CHECK(nftw("/tmp/ft", fn_stop, 8, 0) == 7, "stop value");
    CHECK(nftw("/tmp/nonesuch", fn_n, 8, 0) == -1 && errno == ENOENT, "missing root");
    system("rm -rf /tmp/ft");
    printf("ftw ok\n");
}

/* ---- wordexp ---- */
static void t_wordexp(void)
{
    what = "wordexp";
    wordexp_t we;
    setenv("WX", "one two", 1);
    unsetenv("WUNSET");
    system("rm -rf /tmp/wx; mkdir /tmp/wx; touch /tmp/wx/p.c /tmp/wx/q.c /tmp/wx/r.h");
    CHECK(wordexp("a 'b c' \"d $WX\" $WX \\e", &we, 0) == 0, "basic");
    CHECK(we.we_wordc == 6, "basic count");
    CHECK(!strcmp(we.we_wordv[0], "a") && !strcmp(we.we_wordv[1], "b c") && !strcmp(we.we_wordv[2], "d one two") &&
          !strcmp(we.we_wordv[3], "one") && !strcmp(we.we_wordv[4], "two") && !strcmp(we.we_wordv[5], "e") &&
          we.we_wordv[6] == 0, "basic words");
    CHECK(wordexp("/tmp/wx/*.c $((2+3)) ~", &we, WRDE_REUSE) == 0 && we.we_wordc == 4, "glob");
    CHECK(!strcmp(we.we_wordv[0], "/tmp/wx/p.c") && !strcmp(we.we_wordv[1], "/tmp/wx/q.c") &&
          !strcmp(we.we_wordv[2], "5") && we.we_wordv[3][0] == '/', "glob words");
    CHECK(wordexp("$(echo x y)", &we, WRDE_REUSE) == 0 && we.we_wordc == 2 && !strcmp(we.we_wordv[1], "y"), "cmdsub");
    wordfree(&we);
    we.we_offs = 2;
    CHECK(wordexp("x", &we, WRDE_DOOFFS) == 0 && we.we_wordv[0] == 0 && we.we_wordv[1] == 0 && !strcmp(we.we_wordv[2], "x"),
          "DOOFFS");
    CHECK(wordexp("y z", &we, WRDE_DOOFFS | WRDE_APPEND) == 0 && we.we_wordc == 3 && !strcmp(we.we_wordv[4], "z") &&
          we.we_wordv[5] == 0, "APPEND");
    wordfree(&we);
    CHECK(wordexp("a $(echo b)", &we, WRDE_NOCMD) == WRDE_CMDSUB, "NOCMD");
    CHECK(wordexp("a `b`", &we, WRDE_NOCMD) == WRDE_CMDSUB, "NOCMD backquote");
    CHECK(wordexp("'$(b)' $((1+1))", &we, WRDE_NOCMD) == 0 && we.we_wordc == 2 && !strcmp(we.we_wordv[0], "$(b)"),
          "NOCMD quoted, arithmetic");
    wordfree(&we);
    CHECK(wordexp("a | b", &we, 0) == WRDE_BADCHAR, "BADCHAR |");
    CHECK(wordexp("a;b", &we, 0) == WRDE_BADCHAR, "BADCHAR ;");
    CHECK(wordexp("'a;b' \"<\" \\>", &we, 0) == 0 && we.we_wordc == 3, "quoted specials");
    wordfree(&we);
    CHECK(wordexp("'abc", &we, 0) == WRDE_SYNTAX, "SYNTAX");
    CHECK(wordexp("$WUNSET", &we, WRDE_UNDEF) == WRDE_BADVAL, "UNDEF");
    CHECK(wordexp("x$WUNSET", &we, 0) == 0 && we.we_wordc == 1 && !strcmp(we.we_wordv[0], "x"), "unset is empty");
    wordfree(&we);
    system("rm -rf /tmp/wx");
    printf("wordexp ok\n");
}

/* ---- semaphores ---- */
static sem_t full, empty;
static long ring[4], eaten;

static void *producer(void *a)
{
    for (long i = 1; i <= 300; i++) {
        sem_wait(&empty);
        ring[i % 4] = i;
        sem_post(&full);
    }
    return a;
}

static void *consumer(void *a)
{
    for (long i = 1; i <= 300; i++) {
        sem_wait(&full);
        eaten += ring[i % 4];
        sem_post(&empty);
    }
    return a;
}

static void t_sem(void)
{
    what = "sem";
    sem_t s;
    int v;
    CHECK(sem_init(&s, 0, 2) == 0 && sem_getvalue(&s, &v) == 0 && v == 2, "init");
    CHECK(sem_trywait(&s) == 0 && sem_trywait(&s) == 0, "trywait");
    CHECK(sem_trywait(&s) < 0 && errno == EAGAIN, "trywait EAGAIN");
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += 2;
    long t0 = uptime();
    CHECK(sem_timedwait(&s, &ts) < 0 && errno == ETIMEDOUT, "timedwait");
    CHECK(uptime() - t0 >= 500, "timedwait came back too soon");
    CHECK(sem_post(&s) == 0 && sem_wait(&s) == 0, "post/wait");
    sem_destroy(&s);
    /* producer and consumer threads through a ring of 4 */
    sem_init(&full, 0, 0);
    sem_init(&empty, 0, 4);
    pthread_t a, b;
    pthread_create(&a, 0, producer, 0);
    pthread_create(&b, 0, consumer, 0);
    pthread_join(a, 0);
    pthread_join(b, 0);
    CHECK(eaten == 300 * 301 / 2, "producer/consumer");
    printf("sem ok\n");
}

/* processes: a semaphore as a lock over a shared counter in a MAP_SHARED mapping */
struct shared { sem_t lock, done; long count; };

static void t_semproc(void)
{
    what = "semproc";
    struct shared *s = mmap(0, sizeof *s, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    CHECK(s != MAP_FAILED, "mmap");
    sem_init(&s->lock, 1, 1);
    sem_init(&s->done, 1, 0);
    int pid[4];
    for (int k = 0; k < 4; k++)
        if ((pid[k] = fork()) == 0) {
            for (int i = 0; i < 500; i++) {
                sem_wait(&s->lock);
                long c = s->count;
                if (i % 50 == 0) sched_yield();     /* a window for the others */
                s->count = c + 1;
                sem_post(&s->lock);
            }
            sem_post(&s->done);
            _exit(0);
        }
    for (int k = 0; k < 4; k++) CHECK(sem_wait(&s->done) == 0, "done");
    for (int k = 0; k < 4; k++) CHECK(child_end(pid[k]) == 0, "child");
    if (s->count != 2000) { printf("semproc FAILED: count %ld\n", s->count); exit(1); }
    printf("semproc ok\n");
}

/* named: another program opens it by name */
static void t_semname(void)
{
    what = "semname";
    sem_unlink("/pt");
    sem_t *s = sem_open("/pt", O_CREAT | O_EXCL, 0600, 0);
    CHECK(s != SEM_FAILED, "sem_open create");
    CHECK(sem_open("/pt", O_CREAT | O_EXCL, 0600, 0) == SEM_FAILED && errno == EEXIST, "O_EXCL");
    CHECK(sem_open("bad", 0) == SEM_FAILED && errno == EINVAL, "bad name");
    int pid = fork();
    if (pid == 0) execl(SELF, "posixtest", "sempost", (char *)0);
    CHECK(sem_wait(s) == 0 && sem_wait(s) == 0, "posts from another program");
    CHECK(child_end(pid) == 0, "sempost");
    int v;
    CHECK(sem_getvalue(s, &v) == 0 && v == 0, "value");
    sem_post(s);
    CHECK(sem_close(s) == 0, "close");
    s = sem_open("/pt", 0);
    CHECK(s != SEM_FAILED && sem_getvalue(s, &v) == 0 && v == 1, "value after reopen");
    sem_close(s);
    CHECK(sem_unlink("/pt") == 0, "unlink");
    CHECK(sem_open("/pt", 0) == SEM_FAILED && errno == ENOENT, "after unlink");
    printf("semname ok\n");
}

static int sempost(void)
{
    sem_t *s = sem_open("/pt", O_CREAT, 0600, 5);   /* exists: the value is not used */
    if (s == SEM_FAILED) return 2;
    sem_post(s);
    sem_post(s);
    sem_close(s);
    return 0;
}

int main(int argc, char **argv)
{
    char *c = argc > 1 ? argv[1] : "all";
    int all = !strcmp(c, "all");
    pg = sysconf(_SC_PAGESIZE);
    setvbuf(stdout, 0, _IONBF, 0);
    if (!strcmp(c, "true")) return 0;
    if (!strcmp(c, "maskshow")) return maskshow();
    if (!strcmp(c, "ignshow")) return ignshow();
    if (!strcmp(c, "sempost")) return sempost();
    if (all || !strcmp(c, "mmap")) t_mmap();
    if (all || !strcmp(c, "mshare")) t_mshare();
    if (all || !strcmp(c, "mfile")) t_mfile();
    if (all || !strcmp(c, "mleak")) t_mleak();
    if (all || !strcmp(c, "sig")) t_sig();
    if (all || !strcmp(c, "timer")) t_timer();
    if (all || !strcmp(c, "spawn")) t_spawn();
    if (all || !strcmp(c, "ftw")) t_ftw();
    if (all || !strcmp(c, "wordexp")) t_wordexp();
    if (all || !strcmp(c, "sem")) t_sem();
    if (all || !strcmp(c, "semproc")) t_semproc();
    if (all || !strcmp(c, "semname")) t_semname();
    return 0;
}
