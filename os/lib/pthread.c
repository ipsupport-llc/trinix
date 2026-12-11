/* pthread.c - POSIX threads over the kernel's threads and futexes
 * (docs/OS.md "Threads", <pthread.h>).
 *
 * A thread runs on a stack region of __TSTACK trytes aligned to its
 * size, taken from the heap with sbrk; its lowest page is a guard (an
 * overflow faults) and its block (struct __pthread: tid, errno, the
 * start routine, keys) sits at the top. __self() finds the block from
 * sp, which is how errno is per thread. Regions are reused, never given
 * back. The kernel stores the tid in the block before the thread runs
 * and clears it (and wakes it as a futex) when the thread has ended:
 * join waits for that, and only then is the region free again.
 */
#include <pthread.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>

long _thread_create(long pc, long sp, long ctid);
void _thread_exit(void);
long _guard(long va, long on);
void __thread_start(void);             /* sys.tas: calls __pthread_main */
void __rt_threads(void);               /* rt.c: no lazy tables from now on */

static struct __pthread *freestk;      /* joined: free to reuse */
static struct __pthread *deadstk;      /* detached, ended or ending: free once tid is 0 */
static int nlive = 1;                  /* threads that have not called pthread_exit */

static long add(int *p, long d)        /* atomic *p += d: the new value */
{
    for (;;) {
        long o = __casi(p, 0, 0);
        if (__casi(p, o, o + d) == o) return o + d;
    }
}

static long get(int *p) { return __casi(p, 0, 0); }

/* a stack region and its block; 0 when the address space is full */
static struct __pthread *stack_get(void)
{
    struct __pthread *t, **pp;
    __malloc_lock();
    if ((t = freestk) != 0) freestk = t->next;
    else
        for (pp = &deadstk; (t = *pp) != 0; pp = &t->next)
            if (get(&t->tid) == 0) { *pp = t->next; break; }
    if (!t) {
        long cur = (long)sbrk(0), base = (cur + __TSTACK - 1) / __TSTACK * __TSTACK;
        if (cur != -1 && base + __TSTACK <= __MAIN_LO && (long)sbrk(base + __TSTACK - cur) == cur) {
            __malloc_give((void *)cur, base - cur);
            _guard(base, 1);
            t = (struct __pthread *)(base + __TSTACK - sizeof(struct __pthread));
        }
    }
    __malloc_unlock();
    return t;
}

static void stack_put(struct __pthread *t, int detached)
{
    __malloc_lock();
    if (detached) { t->next = deadstk; deadstk = t; }
    else { t->next = freestk; freestk = t; }
    __malloc_unlock();
}

/* fork (stdlib.c) calls these. With threads, malloc and stdio are taken
 * around it, so the child, which has only the calling thread, gets them
 * consistent and free; pthread_atfork's handlers run around that too */
#define NATFORK 8
static void (*atf[NATFORK][3])(void);
static int natf;

static void fork_prepare(void)
{
    for (int i = natf - 1; i >= 0; i--) if (atf[i][0]) atf[i][0]();
    /* the stream table's lock before malloc's: fopen grows the table
     * with calloc under it, so the other order could deadlock. Each
     * stream's own lock is not taken: the child starts with them all
     * free (a thread blocked in a read must not hold fork up) */
    if (__threaded) { __stdio_fork_prepare(); __malloc_lock(); }
}

static void fork_parent(void)
{
    if (__threaded) { __malloc_unlock(); __stdio_fork_parent(); }
    for (int i = 0; i < natf; i++) if (atf[i][1]) atf[i][1]();
}

static void fork_child(void)
{
    if (__threaded) {
        __self()->tid = gettid();
        nlive = 1;
        __stdio_atfork();
        __malloc_unlock();
    }
    for (int i = 0; i < natf; i++) if (atf[i][2]) atf[i][2]();
}

static void fork_hooks(void)
{
    __fork_hooks[0] = fork_prepare;
    __fork_hooks[1] = fork_parent;
    __fork_hooks[2] = fork_child;
}

int pthread_atfork(void (*prepare)(void), void (*parent)(void), void (*child)(void))
{
    if (natf >= NATFORK) return ENOMEM;
    atf[natf][0] = prepare;
    atf[natf][1] = parent;
    atf[natf][2] = child;
    natf++;
    fork_hooks();
    return 0;
}

/* the first pthread_create: from now on libc locks */
static void go_threaded(void)
{
    __rt_threads();
    __self()->tid = gettid();
    __stdio_threaded();
    fork_hooks();
    __threaded = 1;
}

int pthread_create(pthread_t *tp, pthread_attr_t *attr, void *(*fn)(void *), void *arg)
{
    if (!__threaded) go_threaded();
    struct __pthread *t = stack_get();
    if (!t) return EAGAIN;
    memset(t, 0, sizeof *t);
    t->fn = fn;
    t->arg = arg;
    t->detached = attr ? attr->detach : 0;
    add(&nlive, 1);
    if (_thread_create((long)__thread_start, (long)t, (long)&t->tid) < 0) {
        int e = errno;
        add(&nlive, -1);
        stack_put(t, 0);
        return e;
    }
    *tp = t;
    return 0;
}

/* where a new thread starts (from __thread_start, sp at its block) */
void __pthread_main(void)
{
    struct __pthread *t = __self();
    pthread_exit(t->fn(t->arg));
}

static void (*dtors[PTHREAD_KEYS_MAX])(void *);
static int keys[PTHREAD_KEYS_MAX];

long _thread_cancel(long tid);          /* sys.tas: calls 106 and 107 (thread.c) */
long _cancel_ctl(long op, long arg);

int pthread_cancel(pthread_t t)
{
    if (!t || !t->tid) return ESRCH;
    int e = errno;
    int r = _thread_cancel(t->tid) < 0 ? errno : 0;
    errno = e;
    return r;
}

int pthread_setcancelstate(int state, int *old)
{
    if (state != PTHREAD_CANCEL_ENABLE && state != PTHREAD_CANCEL_DISABLE) return EINVAL;
    long o = _cancel_ctl(0, state == PTHREAD_CANCEL_DISABLE);
    if (old) *old = o ? PTHREAD_CANCEL_DISABLE : PTHREAD_CANCEL_ENABLE;
    return 0;
}

/* asynchronous: the kernel cancels at the thread's next system call of
 * any kind, not only at the cancellation points */
int pthread_setcanceltype(int type, int *old)
{
    if (type != PTHREAD_CANCEL_DEFERRED && type != PTHREAD_CANCEL_ASYNCHRONOUS) return EINVAL;
    struct __pthread *t = __self();
    if (old) *old = t->canceltype;
    t->canceltype = type;
    _cancel_ctl(2, type == PTHREAD_CANCEL_ASYNCHRONOUS);
    return 0;
}

void pthread_testcancel(void) { _cancel_ctl(1, 0); }   /* ECANCELED there ends the thread (sysret) */

void __pthread_cleanup_push(struct __ptcleanup *c, void (*fn)(void *), void *arg)
{
    struct __pthread *t = __self();
    c->fn = fn;
    c->arg = arg;
    c->next = t->cleanup;
    t->cleanup = c;
}

void __pthread_cleanup_pop(struct __ptcleanup *c, int run)
{
    __self()->cleanup = c->next;
    if (run) c->fn(c->arg);
}

/* a cancellation point said ECANCELED: no more cancellation (its
 * cleanup handlers may call such points), then pthread_exit's way */
void __pthread_cancelled(void)
{
    _cancel_ctl(0, 1);
    pthread_exit(PTHREAD_CANCELED);
}

void pthread_exit(void *ret)
{
    struct __pthread *t = __self();
    while (t->cleanup) {                           /* the cleanup handlers, newest first, as POSIX */
        struct __ptcleanup *c = t->cleanup;
        t->cleanup = c->next;
        c->fn(c->arg);
    }
    for (int round = 0; round < 4; round++)        /* key destructors, as POSIX */
        for (int k = 0; k < PTHREAD_KEYS_MAX; k++) {
            void *v = t->spec[k];
            if (v && keys[k] && dtors[k]) { t->spec[k] = 0; dtors[k](v); }
        }
    t->ret = ret;
    if (add(&nlive, -1) == 0) exit(0);             /* the last thread: the process ends */
    __malloc_lock();                               /* against pthread_detach */
    t->exited = 1;
    if (t->detached) { t->next = deadstk; deadstk = t; }   /* reused when the kernel cleared tid */
    __malloc_unlock();
    _thread_exit();
}

int pthread_join(pthread_t t, void **ret)
{
    long id;
    if (t == __self()) return EDEADLK;
    if (t->detached) return EINVAL;
    while ((id = get(&t->tid)) != 0)
        if (_futex(&t->tid, FUTEX_WAIT | FUTEX_CANCEL, id, 0) == -ECANCELED) __pthread_cancelled();
    if (ret) *ret = t->ret;
    stack_put(t, 0);
    return 0;
}

int pthread_detach(pthread_t t)
{
    if (t->detached) return EINVAL;
    __malloc_lock();
    t->detached = 1;
    if (t->exited) { t->next = deadstk; deadstk = t; }    /* it saw joinable: put it back here */
    __malloc_unlock();
    return 0;
}

pthread_t pthread_self(void) { return __self(); }
int pthread_equal(pthread_t a, pthread_t b) { return a == b; }

int pthread_attr_init(pthread_attr_t *a) { a->detach = 0; a->stacksize = __TSTACK - __TGUARD; return 0; }
int pthread_attr_destroy(pthread_attr_t *a) { (void)a; return 0; }
int pthread_attr_setdetachstate(pthread_attr_t *a, int d) { a->detach = d; return 0; }
int pthread_attr_getdetachstate(pthread_attr_t *a, int *d) { *d = a->detach; return 0; }
/* every stack has the same size: a smaller one is fine, a larger one is not */
int pthread_attr_setstacksize(pthread_attr_t *a, long n) { return n > __TSTACK - __TGUARD ? EINVAL : (a->stacksize = n, 0); }
int pthread_attr_getstacksize(pthread_attr_t *a, long *n) { *n = a->stacksize; return 0; }

/* ---- mutexes ---- */
int pthread_mutex_init(pthread_mutex_t *m, pthread_mutexattr_t *a)
{
    m->lock = m->owner = m->count = 0;
    m->type = a ? a->type : PTHREAD_MUTEX_NORMAL;
    return 0;
}

int pthread_mutex_destroy(pthread_mutex_t *m) { return get(&m->lock) ? EBUSY : 0; }

static int me(void) { return (int)(long)__self(); }

int pthread_mutex_lock(pthread_mutex_t *m)
{
    if (m->type != PTHREAD_MUTEX_NORMAL && m->owner == me()) {
        if (m->type == PTHREAD_MUTEX_ERRORCHECK) return EDEADLK;
        m->count++;
        return 0;
    }
    __lockw(&m->lock);
    m->owner = me();
    m->count = 1;
    return 0;
}

int pthread_mutex_trylock(pthread_mutex_t *m)
{
    if (m->type == PTHREAD_MUTEX_RECURSIVE && m->owner == me()) { m->count++; return 0; }
    if (__casi(&m->lock, 0, 1) != 0) return EBUSY;
    m->owner = me();
    m->count = 1;
    return 0;
}

int pthread_mutex_unlock(pthread_mutex_t *m)
{
    if (m->type != PTHREAD_MUTEX_NORMAL) {
        if (m->owner != me()) return EPERM;
        if (--m->count > 0) return 0;
    }
    m->owner = 0;
    __unlockw(&m->lock);
    return 0;
}

int pthread_mutexattr_init(pthread_mutexattr_t *a) { a->type = PTHREAD_MUTEX_NORMAL; return 0; }
int pthread_mutexattr_destroy(pthread_mutexattr_t *a) { (void)a; return 0; }
int pthread_mutexattr_settype(pthread_mutexattr_t *a, int type) { a->type = type; return 0; }

/* ---- conditions: waiters sleep while the sequence word is unchanged;
 * signal and broadcast change it before they wake ---- */
int pthread_cond_init(pthread_cond_t *c, pthread_condattr_t *a) { (void)a; c->seq = 0; return 0; }
int pthread_cond_destroy(pthread_cond_t *c) { (void)c; return 0; }

static long ms_until(struct timespec *t)
{
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    return (t->tv_sec - now.tv_sec) * 1000 + (t->tv_nsec - now.tv_nsec) / 1000000;
}

static int cond_wait(pthread_cond_t *c, pthread_mutex_t *m, struct timespec *abs)
{
    long seq = get(&c->seq), r = 0, ms = 0;
    int count = m->count;
    if (abs && (ms = ms_until(abs)) <= 0) return ETIMEDOUT;
    m->count = 1;
    pthread_mutex_unlock(m);
    r = _futex(&c->seq, FUTEX_WAIT | FUTEX_CANCEL, seq, abs ? ms : 0);
    pthread_mutex_lock(m);
    m->count = count;
    if (r == -ECANCELED) __pthread_cancelled();   /* with the mutex held again, as POSIX says */
    return r == -ETIMEDOUT ? ETIMEDOUT : 0;
}

int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) { return cond_wait(c, m, 0); }
int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, struct timespec *t) { return cond_wait(c, m, t); }

int pthread_cond_signal(pthread_cond_t *c)
{
    add(&c->seq, 1);
    _futex(&c->seq, FUTEX_WAKE, 1, 0);
    return 0;
}

int pthread_cond_broadcast(pthread_cond_t *c)
{
    add(&c->seq, 1);
    _futex(&c->seq, FUTEX_WAKE, 1000000, 0);
    return 0;
}

/* ---- barriers: the last to arrive starts the next phase ---- */
int pthread_barrier_init(pthread_barrier_t *b, pthread_barrierattr_t *a, unsigned n)
{
    (void)a;
    if (n == 0) return EINVAL;
    b->lock = b->count = b->phase = 0;
    b->n = (int)n;
    return 0;
}

int pthread_barrier_destroy(pthread_barrier_t *b) { (void)b; return 0; }

int pthread_barrier_wait(pthread_barrier_t *b)
{
    __lockw(&b->lock);
    long phase = get(&b->phase);
    if (++b->count == b->n) {
        b->count = 0;
        add(&b->phase, 1);
        __unlockw(&b->lock);
        _futex(&b->phase, FUTEX_WAKE, 1000000, 0);
        return PTHREAD_BARRIER_SERIAL_THREAD;
    }
    __unlockw(&b->lock);
    for (int i = 0; i < 200 && get(&b->phase) == phase; i++) ;      /* a short spin */
    while (get(&b->phase) == phase) _futex(&b->phase, FUTEX_WAIT, phase, 0);
    return 0;
}

/* ---- once: 0 not run, 1 running, 2 done ---- */
int pthread_once(pthread_once_t *o, void (*fn)(void))
{
    if (get(o) == 2) return 0;
    if (__casi(o, 0, 1) == 0) {
        fn();
        __casi(o, 1, 2);
        _futex(o, FUTEX_WAKE, 1000000, 0);
        return 0;
    }
    while (get(o) != 2) _futex(o, FUTEX_WAIT, 1, 0);
    return 0;
}

/* ---- keys ---- */
int pthread_key_create(pthread_key_t *k, void (*dtor)(void *))
{
    for (int i = 0; i < PTHREAD_KEYS_MAX; i++)
        if (__casi(&keys[i], 0, 1) == 0) { dtors[i] = dtor; *k = i; return 0; }
    return EAGAIN;
}

int pthread_key_delete(pthread_key_t k) { if (k < 0 || k >= PTHREAD_KEYS_MAX) return EINVAL; keys[k] = 0; return 0; }
void *pthread_getspecific(pthread_key_t k) { return k >= 0 && k < PTHREAD_KEYS_MAX ? __self()->spec[k] : 0; }
int pthread_setspecific(pthread_key_t k, void *v)
{
    if (k < 0 || k >= PTHREAD_KEYS_MAX) return EINVAL;
    __self()->spec[k] = v;
    return 0;
}
