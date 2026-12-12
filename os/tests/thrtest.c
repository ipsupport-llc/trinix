/* thrtest - threads: the cases of the threads suite (tests/threads/run.sh).
 *
 *   thrtest create N | mutex | cond | barrier | futex | errno | malloc |
 *           exit | spin | fork | shrink | exec | guard | stdio | misc | tcpshare | all [N]
 *
 * Each case prints "<case> ok ..." when it holds; exit, spin, shrink,
 * exec and guard end the process in their own way (see the suite). */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sched.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <time.h>

#define NT 4

static void die(char *what)
{
    printf("%s FAILED\n", what);
    exit(1);
}

static void *twice(void *a) { return (void *)((long)a * 2); }

/* many threads, created and joined in batches */
static void t_create(long n)
{
    pthread_t t[NT];
    long sum = 0;
    for (long i = 0; i < n; i += NT) {
        for (int k = 0; k < NT; k++)
            if (pthread_create(&t[k], 0, twice, (void *)(i + k))) die("create");
        for (int k = 0; k < NT; k++) {
            void *r;
            if (pthread_join(t[k], &r)) die("join");
            sum += (long)r;
        }
    }
    long m = n / NT * NT;
    if (sum != m * (m - 1)) die("create");
    printf("create ok %ld\n", m);
}

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static long counter;

static void *count(void *a)
{
    for (int i = 0; i < 20000; i++) {
        pthread_mutex_lock(&mu);
        counter++;
        pthread_mutex_unlock(&mu);
    }
    return a;
}

static void t_mutex(void)
{
    pthread_t t[NT];
    counter = 0;
    for (int k = 0; k < NT; k++) pthread_create(&t[k], 0, count, 0);
    for (int k = 0; k < NT; k++) pthread_join(t[k], 0);
    if (counter != NT * 20000) die("mutex");
    printf("mutex ok %ld\n", counter);
}

/* producers and consumers over a small queue */
#define QN 8
static pthread_cond_t notfull = PTHREAD_COND_INITIALIZER, notempty = PTHREAD_COND_INITIALIZER;
static long q[QN], qh, qt, consumed;

static void *producer(void *a)
{
    for (long i = 1; i <= 500; i++) {
        pthread_mutex_lock(&mu);
        while (qt - qh == QN) pthread_cond_wait(&notfull, &mu);
        q[qt++ % QN] = i;
        pthread_cond_signal(&notempty);
        pthread_mutex_unlock(&mu);
    }
    return a;
}

static void *consumer(void *a)
{
    long got = 0;
    for (int i = 0; i < 500; i++) {
        pthread_mutex_lock(&mu);
        while (qt == qh) pthread_cond_wait(&notempty, &mu);
        got += q[qh++ % QN];
        pthread_cond_signal(&notfull);
        pthread_mutex_unlock(&mu);
    }
    return (void *)got;
}

static void t_cond(void)
{
    pthread_t p[2], c[2];
    long sum = 0;
    qh = qt = 0;
    for (int k = 0; k < 2; k++) { pthread_create(&p[k], 0, producer, 0); pthread_create(&c[k], 0, consumer, 0); }
    for (int k = 0; k < 2; k++) {
        void *r;
        pthread_join(p[k], 0);
        pthread_join(c[k], &r);
        sum += (long)r;
    }
    if (sum != 2 * 500 * 501 / 2) die("cond");
    /* a timed wait that times out */
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_nsec += 50000000;
    if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; }
    pthread_mutex_lock(&mu);
    int r = pthread_cond_timedwait(&notempty, &mu, &ts);
    pthread_mutex_unlock(&mu);
    if (r != ETIMEDOUT) die("cond timedwait");
    printf("cond ok %ld\n", sum);
}

static pthread_barrier_t bar;
static long slot[NT];

static void *rounds(void *a)
{
    long me = (long)a, bad = 0;
    for (long r = 1; r <= 50; r++) {
        slot[me] = r * 10 + me;
        pthread_barrier_wait(&bar);
        for (int k = 0; k < NT; k++) if (slot[k] != r * 10 + k) bad++;
        pthread_barrier_wait(&bar);
    }
    return (void *)bad;
}

static void t_barrier(void)
{
    pthread_t t[NT];
    long bad = 0;
    pthread_barrier_init(&bar, 0, NT);
    for (long k = 0; k < NT; k++) pthread_create(&t[k], 0, rounds, (void *)k);
    for (int k = 0; k < NT; k++) { void *r; pthread_join(t[k], &r); bad += (long)r; }
    if (bad) die("barrier");
    printf("barrier ok 50 rounds\n");
}

static int fword;

static void *fwaiter(void *a)
{
    while (__casi(&fword, 0, 0) == 0) _futex(&fword, FUTEX_WAIT, 0, 0);
    return a;
}

static void t_futex(void)
{
    pthread_t t;
    __casi(&fword, 1, 0);       /* from the round before */
    if (_futex(&fword, FUTEX_WAIT, 5, 0) != -EAGAIN) die("futex EAGAIN");
    if (_futex(&fword, FUTEX_WAIT, 0, 30) != -ETIMEDOUT) die("futex timeout");
    pthread_create(&t, 0, fwaiter, 0);
    msleep(50);                        /* let it sleep (a test of the wake, not needed for it) */
    __casi(&fword, 0, 1);
    long woke = _futex(&fword, FUTEX_WAKE, 10, 0);
    pthread_join(t, 0);
    if (woke < 0 || woke > 1) die("futex wake");
    printf("futex ok\n");
}

/* every thread fails its own way and must see its own errno */
static void *errs(void *a)
{
    long me = (long)a, bad = 0;
    for (int i = 0; i < 300; i++) {
        if (me == 0) { close(-1); if (errno != EBADF) bad++; }
        if (me == 1) { open("/nonexistent/x", O_RDONLY); if (errno != ENOENT) bad++; }
        if (me == 2) { kill(999999, 0); if (errno != ESRCH) bad++; }
        if (me == 3) { chdir("/etc/passwd"); if (errno != ENOTDIR) bad++; }
    }
    return (void *)bad;
}

static void t_errno(void)
{
    pthread_t t[NT];
    long bad = 0;
    errno = 0;
    for (long k = 0; k < NT; k++) pthread_create(&t[k], 0, errs, (void *)k);
    for (int k = 0; k < NT; k++) { void *r; pthread_join(t[k], &r); bad += (long)r; }
    if (bad || errno != 0) die("errno");
    printf("errno ok\n");
}

static void *mstress(void *a)
{
    long seed = (long)a + 1, bad = 0;
    char *p[32];
    memset(p, 0, sizeof p);
    for (int i = 0; i < 3000; i++) {
        seed = seed * 1103515245 % 2147483647 + 12345;
        int k = (int)(seed % 32 + 32) % 32;
        if (p[k]) {
            long n = (unsigned char)p[k][0] + 1;
            for (long j = 1; j < n; j++) if (p[k][j] != (char)(k + j)) bad++;
            free(p[k]);
            p[k] = 0;
        } else {
            long n = (seed / 32 % 200 + 200) % 200 + 2;
            p[k] = malloc(n);
            p[k][0] = (char)(n - 1);
            for (long j = 1; j < n; j++) p[k][j] = (char)(k + j);
        }
    }
    for (int k = 0; k < 32; k++) free(p[k]);
    return (void *)bad;
}

static void t_malloc(void)
{
    pthread_t t[NT];
    long bad = 0;
    for (long k = 0; k < NT; k++) pthread_create(&t[k], 0, mstress, (void *)k);
    for (int k = 0; k < NT; k++) { void *r; pthread_join(t[k], &r); bad += (long)r; }
    if (bad) die("malloc");
    printf("malloc ok\n");
}

static void *spinner(void *a) { for (;;) ; return a; }

static void *exiter(void *a) { msleep(20); exit(7); return a; }

/* exit() in a thread ends the process, spinning threads included */
static void t_exit(void)
{
    pthread_t t[3];
    pthread_create(&t[0], 0, spinner, 0);
    pthread_create(&t[1], 0, spinner, 0);
    pthread_create(&t[2], 0, exiter, 0);
    pthread_join(t[0], 0);             /* never returns */
    die("exit");
}

static void t_spin(void)
{
    pthread_t t[NT];
    for (int k = 0; k < NT; k++) pthread_create(&t[k], 0, spinner, 0);
    printf("spinning\n");
    fflush(stdout);
    pthread_join(t[0], 0);
}

static void *forker(void *a)
{
    int pid = fork();
    if (pid == 0) {
        char *m = malloc(1000);         /* malloc and stdio work in the child */
        strcpy(m, "fork child ok");
        printf("%s\n", m);
        exit(5);
    }
    int st = 0;
    if (pid < 0 || waitpid(pid, &st, 0) != pid || WEXITSTATUS(st) != 5) return (void *)1;
    return a;
}

static void *busy(void *a)
{
    for (int i = 0; i < 200; i++) free(malloc(100));
    return a;
}

static void t_fork(void)
{
    pthread_t t[3];
    void *r;
    pthread_create(&t[0], 0, busy, 0);
    pthread_create(&t[1], 0, forker, 0);
    pthread_create(&t[2], 0, busy, 0);
    pthread_join(t[0], 0);
    pthread_join(t[1], &r);
    pthread_join(t[2], 0);
    if (r) die("fork");
    printf("fork ok\n");
}

/* fork while another thread is inside stdio and malloc together
 * (fopen's calloc, printf's %f buffer): fork's hooks must take the two
 * locks in stdio's order, or the forker and the printer wait on each
 * other for ever */
static volatile int stdio_stop;
static void *stdio_busy(void *a)
{
    while (!stdio_stop) {
        FILE *f = fopen("/dev/null", "w");
        if (f) { fprintf(f, "%.3f %e\n", 3.14159, 2.5e10); fclose(f); }
    }
    return a;
}

static void t_forkstdio(void)
{
    pthread_t t;
    stdio_stop = 0;
    pthread_create(&t, 0, stdio_busy, 0);
    for (int i = 0; i < 30; i++) {
        int pid = fork(), st = 0;
        if (pid == 0) { printf("%s", ""); _exit(7); }
        if (pid < 0 || waitpid(pid, &st, 0) != pid || WEXITSTATUS(st) != 7) die("forkstdio");
    }
    stdio_stop = 1;
    pthread_join(t, 0);
    printf("forkstdio ok\n");
}

/* a thread blocked in a read on one stream must not stop output on
 * another (each stream has its own lock), nor exit() */
static FILE *blockr;
static volatile int blocked_in;
static void *reader_blocked(void *a)
{
    char buf[16];
    blocked_in = 1;
    if (!fgets(buf, sizeof buf, blockr)) return (void *)1;
    return a;
}

static void t_stdioblock(int do_exit)
{
    int p[2];
    pthread_t t;
    if (pipe(p) < 0 || !(blockr = fdopen(p[0], "r"))) die("stdioblock pipe");
    pthread_create(&t, 0, reader_blocked, 0);
    while (!blocked_in) sched_yield();
    msleep(100);                         /* it is in read(2) now, holding blockr */
    printf("printed while a reader waits\n");
    fflush(stdout);
    if (do_exit) exit(3);                /* must not wait for the reader */
    if (write(p[1], "x\n", 2) != 2) die("stdioblock write");
    void *r;
    pthread_join(t, &r);
    if (r) die("stdioblock read");
    printf("stdioblock ok\n");
}

/* signals for one thread: raise() runs the handler in the thread that
 * raised, pthread_kill in the thread named, and a SIGPIPE a thread's
 * write brings goes by that thread's mask, not the leader's */
static volatile pthread_t got_in;
static void on_usr(int s) { (void)s; got_in = pthread_self(); }
static volatile int sig_go;
static void *raiser(void *a)
{
    raise(SIGUSR1);
    return got_in == pthread_self() ? a : (void *)1;
}
static void *waits_for_kill(void *a)
{
    while (!sig_go) sched_yield();
    while (got_in != pthread_self()) sched_yield();   /* the handler ran here */
    return a;
}
static void *piper(void *a)
{
    sigset_t m;
    sigemptyset(&m);
    sigaddset(&m, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &m, 0);
    int p[2];
    if (pipe(p) < 0) return (void *)1;
    close(p[0]);
    return write(p[1], "x", 1) == -1 && errno == EPIPE ? a : (void *)1;   /* alive: SIGPIPE was ours, blocked */
}

static void t_sigthread(void)
{
    pthread_t t;
    void *r;
    signal(SIGUSR1, on_usr);
    got_in = 0;
    pthread_create(&t, 0, raiser, 0);
    pthread_join(t, &r);
    if (r) die("raise in a thread");
    got_in = 0;
    sig_go = 0;
    pthread_create(&t, 0, waits_for_kill, 0);
    if (pthread_kill(t, SIGUSR1) != 0) die("pthread_kill");
    sig_go = 1;
    pthread_join(t, &r);
    if (r) die("pthread_kill target");
    signal(SIGPIPE, SIG_DFL);            /* the leader leaves it at the default: death if it went there */
    pthread_create(&t, 0, piper, 0);
    pthread_join(t, &r);
    if (r) die("SIGPIPE to the writer");
    printf("sigthread ok\n");
}

/* cancellation: in a read, in cond_wait (the mutex held again for the
 * cleanup handler), in a sleep, disabled until testcancel, asynchronous
 * at any system call; and pthread_exit runs the cleanup handlers too */
static volatile int cleaned;
static int cpipe[2];
static pthread_mutex_t cm = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cc = PTHREAD_COND_INITIALIZER;
static volatile int cstarted;
static void note(void *a) { cleaned += (int)(long)a; }
static void unlock_cm(void *a) { (void)a; cleaned += 10; pthread_mutex_unlock(&cm); }

static void *c_read(void *a)
{
    char b;
    pthread_cleanup_push(note, (void *)1);
    cstarted = 1;
    read(cpipe[0], &b, 1);
    pthread_cleanup_pop(0);
    return a;
}
static void *c_cond(void *a)
{
    pthread_mutex_lock(&cm);
    pthread_cleanup_push(unlock_cm, 0);
    cstarted = 1;
    for (;;) pthread_cond_wait(&cc, &cm);
    pthread_cleanup_pop(1);
    return a;
}
static void *c_sleep(void *a) { cstarted = 1; msleep(60000); return a; }
static void *c_disabled(void *a)
{
    int old;
    pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &old);
    cstarted = 1;
    msleep(300);                         /* not cut short: cancellation is off */
    cleaned = 100;
    pthread_setcancelstate(PTHREAD_CANCEL_ENABLE, &old);
    pthread_testcancel();
    cleaned = 0;                         /* not reached */
    return a;
}
static void *c_async(void *a)
{
    pthread_setcanceltype(PTHREAD_CANCEL_ASYNCHRONOUS, 0);
    cstarted = 1;
    for (;;) getpid();                   /* a system call, not a cancellation point */
    return a;
}
static void *c_exit(void *a)
{
    pthread_cleanup_push(note, (void *)7);
    pthread_exit(a);
    pthread_cleanup_pop(0);
    return 0;
}

static void cancel_one(void *(*fn)(void *), const char *what)
{
    pthread_t t;
    void *r = 0;
    cstarted = 0;
    if (pthread_create(&t, 0, fn, 0)) die(what);
    while (!cstarted) sched_yield();
    msleep(50);
    if (pthread_cancel(t)) die(what);
    pthread_join(t, &r);
    if (r != PTHREAD_CANCELED) die(what);
}

static void t_cancel(void)
{
    if (pipe(cpipe) < 0) die("cancel pipe");
    cleaned = 0;
    cancel_one(c_read, "cancel in read");
    if (cleaned != 1) die("cancel cleanup handler");
    cleaned = 0;
    cancel_one(c_cond, "cancel in cond_wait");
    if (cleaned != 10 || pthread_mutex_trylock(&cm) != 0) die("cancel in cond_wait: the mutex");
    pthread_mutex_unlock(&cm);
    long t0 = uptime();
    cancel_one(c_sleep, "cancel in a sleep");
    if (uptime() - t0 > 30000) die("cancel in a sleep: it slept on");
    cleaned = 0;
    cancel_one(c_disabled, "cancel disabled");
    if (cleaned != 100) die("cancel disabled: cut short");
    cancel_one(c_async, "cancel asynchronous");
    pthread_t t;
    void *r;
    cleaned = 0;
    pthread_create(&t, 0, c_exit, (void *)5);
    pthread_join(t, &r);
    if (r != (void *)5 || cleaned != 7) die("pthread_exit cleanup handlers");
    if (pthread_cancel(t) != ESRCH) die("cancel of an ended thread");
    printf("cancel ok\n");
}

/* sbrk shrinks while another thread reads the pages: its next read
 * must fault (TLB shootdown), not see the old frame. The thread is
 * made first, so the region is at the top of the heap. */
static long *region;
static int phase;

static void *reader(void *a)
{
    long s = 0;
    while (__casi(&phase, 0, 0) != 1) ;
    __casi(&phase, 1, 2);
    while (__casi(&phase, 0, 0) == 2) s += region[0];   /* keeps the TLB warm */
    s += region[0];                     /* the page is gone now */
    printf("shrink FAILED: read %ld after sbrk shrank\n", region[0]);
    exit(1);
    return (void *)s;
}

static void t_shrink(void)
{
    pthread_t t;
    long n = 3 * sysconf(_SC_PAGESIZE);    /* three pages: their mappings go */
    pthread_create(&t, 0, reader, 0);
    region = sbrk(n);
    region[0] = 42;
    __casi(&phase, 0, 1);
    while (__casi(&phase, 0, 0) != 2) ;
    msleep(20);
    sbrk(-n);
    __casi(&phase, 2, 3);
    pthread_join(t, 0);
}

static void *execer(void *a)
{
    msleep(20);
    execl("/bin/echo", "echo", "exec ok", (char *)0);
    printf("exec FAILED\n");
    return a;
}

static void t_exec(void)
{
    pthread_t t[3];
    pthread_create(&t[0], 0, spinner, 0);
    pthread_create(&t[1], 0, spinner, 0);
    pthread_create(&t[2], 0, execer, 0);
    pthread_join(t[0], 0);
}

static long deep(long n) { char b[1000]; b[n % 1000] = (char)n; return n ? deep(n - 1) + b[n % 1000] : 0; }

static void *overflow(void *a) { printf("guard: %ld\n", deep(1000000)); return a; }

/* a thread overflowing its stack hits the guard page */
static void t_guard(void)
{
    pthread_t t;
    pthread_create(&t, 0, overflow, 0);
    pthread_join(t, 0);
}

/* detached threads reuse their stacks; once runs once; key destructors;
 * a recursive mutex; pthread_atfork */
static int det_done, once_runs, dtor_runs, atf_child;
static pthread_once_t once = PTHREAD_ONCE_INIT;
static pthread_key_t key;

static void once_fn(void) { msleep(10); __casi(&once_runs, once_runs, once_runs + 1); }
static void dtor(void *v) { if ((long)v == 42) for (;;) { long o = __casi(&dtor_runs, 0, 0); if (__casi(&dtor_runs, o, o + 1) == o) break; } }

static void *detached(void *a)
{
    for (;;) { long o = __casi(&det_done, 0, 0); if (__casi(&det_done, o, o + 1) == o) break; }
    return a;
}

static void *oncer(void *a)
{
    pthread_once(&once, once_fn);
    pthread_setspecific(key, (void *)42);
    return a;
}

static void atf_c(void) { atf_child = 1; }

static void t_misc(void)
{
    pthread_t t[NT];
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    det_done = 0;
    long before = (long)sbrk(0);
    for (int i = 0; i < 200; i++) {
        while (pthread_create(&t[0], &at, detached, 0) != 0) msleep(1);
        if (i % 8 == 7) while (__casi(&det_done, 0, 0) < i + 1) msleep(1);
    }
    while (__casi(&det_done, 0, 0) < 200) msleep(1);
    long grew = ((long)sbrk(0) - before) / __TSTACK;      /* stack regions taken */
    if (grew > 16) die("detach (stacks not reused)");
    pthread_key_create(&key, dtor);
    for (int k = 0; k < NT; k++) pthread_create(&t[k], 0, oncer, 0);
    for (int k = 0; k < NT; k++) pthread_join(t[k], 0);
    if (__casi(&once_runs, 0, 0) != 1) die("once");
    if (__casi(&dtor_runs, 0, 0) != NT) die("key destructor");
    pthread_key_delete(key);
    pthread_mutex_t m;
    pthread_mutexattr_t ma;
    pthread_mutexattr_init(&ma);
    pthread_mutexattr_settype(&ma, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&m, &ma);
    pthread_mutex_lock(&m);
    pthread_mutex_lock(&m);
    if (pthread_mutex_unlock(&m) || pthread_mutex_unlock(&m) || pthread_mutex_trylock(&m)) die("recursive mutex");
    pthread_mutex_unlock(&m);
    pthread_atfork(0, 0, atf_c);
    int pid = fork(), st = 0;
    if (pid == 0) exit(atf_child ? 3 : 4);
    if (waitpid(pid, &st, 0) != pid || WEXITSTATUS(st) != 3 || atf_child) die("atfork");
    printf("misc ok\n");
}

static void *lines(void *a)
{
    for (int i = 0; i < 100; i++) printf("line %ld %d of thread %ld\n", (long)a, i, (long)a);
    return a;
}

/* printf from four threads: no line is torn */
static void t_stdio(void)
{
    pthread_t t[NT];
    for (long k = 0; k < NT; k++) pthread_create(&t[k], 0, lines, (void *)k);
    for (int k = 0; k < NT; k++) pthread_join(t[k], 0);
    printf("stdio done\n");
}

/* ---- tcpshare: one TCP socket over lo, several threads at it. The
 * kernel copies to and from the caller without its lock (netio.c's
 * sock_ring_copy): two readers of one socket must not both take the
 * same bytes, nor two writers write over each other; a shutdown
 * meanwhile must not put the FIN before bytes write() took; a close
 * (with another reader waiting), a reset or an munmap of the buffer
 * from another thread meanwhile must end the read, not the machine,
 * and soon. */
#define SHARE_BYTES (2L << 20)
static int sh_fd;
static long sh_got[2], sh_sum[2];

static int sh_val(long o) { return (int)((o * 7 + o / 251) & 255); }

/* a connected pair over 127.0.0.1: *c the client, *s the server's end */
static void sh_pair(int *c, int *s)
{
    struct sockaddr_in a;
    socklen_t n = sizeof a;
    int l = socket(AF_INET, SOCK_STREAM, 0);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl((in_addr_t)2130706433L);
    if (l < 0 || bind(l, (struct sockaddr *)&a, sizeof a) < 0 || listen(l, 1) < 0 ||
        getsockname(l, (struct sockaddr *)&a, &n) < 0) die("tcpshare listen");
    *c = socket(AF_INET, SOCK_STREAM, 0);
    if (*c < 0 || connect(*c, (struct sockaddr *)&a, sizeof a) < 0) die("tcpshare connect");
    *s = accept(l, 0, 0);
    if (*s < 0) die("tcpshare accept");
    close(l);
}

static void sh_timeout(int fd)            /* no read or write waits for ever if a case goes wrong */
{
    struct timeval tv;
    tv.tv_sec = 10;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
}

static unsigned char sh_out[65536];

/* the pattern, SHARE_BYTES of it (count 0), or until a write fails */
static void *sh_writer(void *x)
{
    int fd = (int)(long)x;
    long off = 0, total = SHARE_BYTES;
    for (long i = 0; i < (long)sizeof sh_out; i++) sh_out[i] = (unsigned char)sh_val(i);
    for (;;) {
        if (off >= total) break;
        long k = total - off < (long)sizeof sh_out ? total - off : (long)sizeof sh_out;
        for (long i = 0; i < k; i++) sh_out[i] = (unsigned char)sh_val(off + i);
        long w = write(fd, sh_out, k);
        if (w <= 0) break;
        off += w;
    }
    shutdown(fd, SHUT_WR);
    return 0;
}

/* without end (until a write fails): the close, reset and munmap cases */
static void *sh_flood(void *x)
{
    int fd = (int)(long)x;
    while (write(fd, sh_out, sizeof sh_out) > 0) ;
    return 0;
}

static unsigned char sh_in[2][100000];
static long sh_sent[2];                   /* bytes write() took, per writer */

/* writer x / 2 of two: SHARE_BYTES / 2 of the byte 1 + 2 * (x % 2) */
static void *sh_half(void *x)
{
    long me = (long)x;
    static unsigned char b[2][40000];
    memset(b[me], 1 + 2 * (int)me, sizeof b[me]);
    for (long off = 0; off < SHARE_BYTES / 2; ) {
        long k = SHARE_BYTES / 2 - off < (long)sizeof b[me] ? SHARE_BYTES / 2 - off : (long)sizeof b[me];
        long w = write(sh_fd, b[me], k);
        if (w <= 0) die("tcpshare two writers");
        off += w;
    }
    return 0;
}

/* the pattern until a write fails (a shutdown from another thread):
 * sh_sent[0] counts what write() took */
static void *sh_until(void *x)
{
    (void)x;
    static unsigned char b[100000];
    long off = 0;
    for (;;) {
        for (long i = 0; i < (long)sizeof b; i++) b[i] = (unsigned char)sh_val(off + i);
        long w = write(sh_fd, b, sizeof b);
        if (w <= 0) break;
        off += w;
        sh_sent[0] = off;
    }
    return 0;
}

static void *sh_reader(void *x)
{
    long me = (long)x;
    for (;;) {
        long r = read(sh_fd, sh_in[me], sizeof sh_in[me]);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        sh_got[me] += r;
        for (long i = 0; i < r; i++) sh_sum[me] += sh_in[me][i] & 255;
    }
    return 0;
}

static void *sh_drain(void *x)            /* reads into x (an mmap the test may take away) until it fails */
{
    char *b = x;
    while (read(sh_fd, b ? b : (char *)sh_in[0], b ? 1 << 20 : (long)sizeof sh_in[0]) > 0) ;
    return 0;
}

static void t_tcpshare(void)
{
    pthread_t w, r[2];
    int c, s;
    signal(SIGPIPE, SIG_IGN);
    /* two readers: every byte once between them */
    sh_pair(&c, &s);
    sh_timeout(c);
    sh_timeout(s);
    sh_fd = s;
    sh_got[0] = sh_got[1] = sh_sum[0] = sh_sum[1] = 0;
    if (pthread_create(&w, 0, sh_writer, (void *)(long)c) || pthread_create(&r[0], 0, sh_reader, (void *)0) ||
        pthread_create(&r[1], 0, sh_reader, (void *)1)) die("tcpshare threads");
    pthread_join(w, 0);
    pthread_join(r[0], 0);
    pthread_join(r[1], 0);
    long want = 0;
    for (long o = 0; o < SHARE_BYTES; o++) want += sh_val(o);
    if (sh_got[0] + sh_got[1] != SHARE_BYTES || sh_sum[0] + sh_sum[1] != want) {
        printf("tcpshare: %ld + %ld bytes, sum %ld, not %ld and %ld\n", sh_got[0], sh_got[1],
               sh_sum[0] + sh_sum[1], SHARE_BYTES, want);
        die("tcpshare readers");
    }
    close(c);
    close(s);
    /* two writers: every byte of both once, none over another's */
    sh_pair(&c, &s);
    sh_timeout(c);
    sh_timeout(s);
    sh_fd = c;
    if (pthread_create(&w, 0, sh_half, (void *)0) || pthread_create(&r[1], 0, sh_half, (void *)1))
        die("tcpshare threads");
    long got = 0, sum = 0;
    while (got < SHARE_BYTES) {
        long k = read(s, sh_in[0], sizeof sh_in[0]);
        if (k <= 0) break;
        got += k;
        for (long i = 0; i < k; i++) sum += sh_in[0][i] & 255;
    }
    pthread_join(w, 0);
    pthread_join(r[1], 0);
    if (got != SHARE_BYTES || sum != SHARE_BYTES / 2 * 4) {
        printf("tcpshare: two writers gave %ld bytes, sum %ld\n", got, sum);
        die("tcpshare writers");
    }
    close(c);
    close(s);
    /* a shutdown while a writer copies in: what write() took arrives
     * whole and in order, then the end (no FIN before those bytes) */
    for (int round = 0; round < 10; round++) {
        sh_pair(&c, &s);
        sh_timeout(c);
        sh_timeout(s);
        sh_fd = c;
        sh_sent[0] = 0;
        if (pthread_create(&w, 0, sh_until, 0)) die("tcpshare threads");
        long off = 0;
        int bad = 0;
        while (off < 300000 + round * 40000) {         /* some way in, then shut it */
            long k = read(s, sh_in[0], sizeof sh_in[0]);
            if (k <= 0) break;
            for (long i = 0; i < k; i++) if ((sh_in[0][i] & 255) != sh_val(off + i)) bad = 1;
            off += k;
        }
        shutdown(c, SHUT_WR);
        for (;;) {
            long k = read(s, sh_in[0], sizeof sh_in[0]);
            if (k <= 0) break;
            for (long i = 0; i < k; i++) if ((sh_in[0][i] & 255) != sh_val(off + i)) bad = 1;
            off += k;
        }
        pthread_join(w, 0);
        if (bad || off != sh_sent[0]) {
            printf("tcpshare: shutdown round %d: %ld bytes read, write() took %ld%s\n", round, off, sh_sent[0],
                   bad ? ", not the pattern" : "");
            die("tcpshare shutdown");
        }
        close(c);
        close(s);
    }
    /* a close of the socket, a reset by the peer, the buffer unmapped:
     * each while a reader copies, at a few different moments */
    for (int k = 0; k < 3; k++)
        for (int round = 0; round < 10; round++) {
            char *m = 0;
            sh_pair(&c, &s);
            sh_timeout(c);
            sh_timeout(s);
            sh_fd = s;
            if (k == 2) {
                m = mmap(0, 1 << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
                if (m == MAP_FAILED) die("tcpshare mmap");
            }
            if (pthread_create(&w, 0, sh_flood, (void *)(long)c) || pthread_create(&r[0], 0, sh_drain, m) ||
                (k == 0 && pthread_create(&r[1], 0, sh_drain, 0)))   /* one may wait for the other's copy */
                die("tcpshare threads");
            usleep(1000 + round * 700);
            if (k == 0) close(s);                              /* the reader's socket goes */
            else if (k == 1) {                                 /* the peer resets it */
                struct linger lg;
                lg.l_onoff = 1;
                lg.l_linger = 0;
                setsockopt(c, SOL_SOCKET, SO_LINGER, &lg, sizeof lg);
                close(c);
            } else munmap(m, 1 << 20);                         /* the reader's buffer goes */
            time_t t0 = time(0);
            pthread_join(r[0], 0);
            if (k == 0) pthread_join(r[1], 0);
            if (time(0) - t0 > 5) {                          /* a reader slept to its timeout: a lost wakeup */
                printf("tcpshare: case %d round %d: the readers took %ld s to end\n", k, round, (long)(time(0) - t0));
                die("tcpshare wakeup");
            }
            if (k != 0) close(s);
            if (k != 1) close(c);
            pthread_join(w, 0);
        }
    printf("tcpshare ok\n");
}

int main(int argc, char **argv)
{
    char *c = argc > 1 ? argv[1] : "all";
    long n = argc > 2 ? atol(argv[2]) : 1;
    if (!strcmp(c, "create")) t_create(argc > 2 ? n : 200);
    else if (!strcmp(c, "mutex")) t_mutex();
    else if (!strcmp(c, "cond")) t_cond();
    else if (!strcmp(c, "barrier")) t_barrier();
    else if (!strcmp(c, "futex")) t_futex();
    else if (!strcmp(c, "errno")) t_errno();
    else if (!strcmp(c, "malloc")) t_malloc();
    else if (!strcmp(c, "exit")) t_exit();
    else if (!strcmp(c, "spin")) t_spin();
    else if (!strcmp(c, "fork")) t_fork();
    else if (!strcmp(c, "forkstdio")) t_forkstdio();
    else if (!strcmp(c, "stdioblock")) t_stdioblock(0);
    else if (!strcmp(c, "sigthread")) t_sigthread();
    else if (!strcmp(c, "cancel")) t_cancel();
    else if (!strcmp(c, "exitblock")) t_stdioblock(1);
    else if (!strcmp(c, "shrink")) t_shrink();
    else if (!strcmp(c, "exec")) t_exec();
    else if (!strcmp(c, "guard")) t_guard();
    else if (!strcmp(c, "stdio")) t_stdio();
    else if (!strcmp(c, "misc")) t_misc();
    else if (!strcmp(c, "tcpshare")) t_tcpshare();
    else if (!strcmp(c, "all"))       /* the cases that return, n times: a stress loop */
        for (long i = 0; i < n; i++) {
            t_create(40); t_mutex(); t_cond(); t_barrier(); t_futex(); t_errno(); t_malloc(); t_fork();
        }
    else { fprintf(stderr, "thrtest: unknown case %s\n", c); return 2; }
    printf("nharts %ld\n", sysconf(_SC_NPROCESSORS_ONLN));
    return 0;
}
