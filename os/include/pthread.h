/* pthread.h - POSIX threads over the kernel's threads and futexes
 * (os/lib/pthread.c, docs/OS.md "Threads"). */
#ifndef _PTHREAD_H
#define _PTHREAD_H
#include <time.h>

typedef struct __pthread *pthread_t;
typedef struct { int detach; long stacksize; } pthread_attr_t;
/* a mutex: lock word 0 free, 1 taken, 2 taken with waiters */
typedef struct { int lock, type, owner, count; } pthread_mutex_t;
typedef struct { int type; } pthread_mutexattr_t;
/* a condition: a sequence word the waiters sleep on */
typedef struct { int seq; } pthread_cond_t;
typedef struct { int unused; } pthread_condattr_t;
typedef struct { int lock, count, n, phase; } pthread_barrier_t;
typedef struct { int unused; } pthread_barrierattr_t;
typedef int pthread_once_t;
typedef int pthread_key_t;

#define PTHREAD_MUTEX_INITIALIZER { 0, 0, 0, 0 }
#define PTHREAD_COND_INITIALIZER { 0 }
#define PTHREAD_ONCE_INIT 0
#define PTHREAD_CREATE_JOINABLE 0
#define PTHREAD_CREATE_DETACHED 1
#define PTHREAD_MUTEX_NORMAL 0
#define PTHREAD_MUTEX_DEFAULT 0
#define PTHREAD_MUTEX_RECURSIVE 1
#define PTHREAD_MUTEX_ERRORCHECK 2
#define PTHREAD_BARRIER_SERIAL_THREAD -1
#define PTHREAD_KEYS_MAX 16
#define PTHREAD_STACK_MIN 6561
#define PTHREAD_CANCELED ((void *)-1)
#define PTHREAD_CANCEL_ENABLE 0
#define PTHREAD_CANCEL_DISABLE 1
#define PTHREAD_CANCEL_DEFERRED 0
#define PTHREAD_CANCEL_ASYNCHRONOUS 1

/* cancellation (POSIX): deferred, at the cancellation points (blocking
 * calls, pthread_join, pthread_cond_wait, sem_wait, pthread_testcancel);
 * an asynchronous thread is cancelled at its next system call. The
 * cleanup handlers run newest first, then the key destructors, and the
 * thread ends with PTHREAD_CANCELED. */
int pthread_cancel(struct __pthread *t);
int pthread_setcancelstate(int state, int *old);
int pthread_setcanceltype(int type, int *old);
void pthread_testcancel(void);
struct __ptcleanup { void (*fn)(void *); void *arg; struct __ptcleanup *next; };
void __pthread_cleanup_push(struct __ptcleanup *c, void (*fn)(void *), void *arg);
void __pthread_cleanup_pop(struct __ptcleanup *c, int run);
#define pthread_cleanup_push(fn, arg) { struct __ptcleanup __ptc; __pthread_cleanup_push(&__ptc, (fn), (arg));
#define pthread_cleanup_pop(run) __pthread_cleanup_pop(&__ptc, (run)); }

int pthread_create(pthread_t *t, pthread_attr_t *attr, void *(*fn)(void *), void *arg);
int pthread_join(pthread_t t, void **ret);
void pthread_exit(void *ret);
int pthread_detach(pthread_t t);
pthread_t pthread_self(void);
int pthread_equal(pthread_t a, pthread_t b);
int pthread_attr_init(pthread_attr_t *a);
int pthread_attr_destroy(pthread_attr_t *a);
int pthread_attr_setdetachstate(pthread_attr_t *a, int d);
int pthread_attr_getdetachstate(pthread_attr_t *a, int *d);
int pthread_attr_setstacksize(pthread_attr_t *a, long n);
int pthread_attr_getstacksize(pthread_attr_t *a, long *n);

int pthread_mutex_init(pthread_mutex_t *m, pthread_mutexattr_t *a);
int pthread_mutex_destroy(pthread_mutex_t *m);
int pthread_mutex_lock(pthread_mutex_t *m);
int pthread_mutex_trylock(pthread_mutex_t *m);
int pthread_mutex_unlock(pthread_mutex_t *m);
int pthread_mutexattr_init(pthread_mutexattr_t *a);
int pthread_mutexattr_destroy(pthread_mutexattr_t *a);
int pthread_mutexattr_settype(pthread_mutexattr_t *a, int type);

int pthread_cond_init(pthread_cond_t *c, pthread_condattr_t *a);
int pthread_cond_destroy(pthread_cond_t *c);
int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m);
int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, struct timespec *abstime);
int pthread_cond_signal(pthread_cond_t *c);
int pthread_cond_broadcast(pthread_cond_t *c);

int pthread_barrier_init(pthread_barrier_t *b, pthread_barrierattr_t *a, unsigned n);
int pthread_barrier_destroy(pthread_barrier_t *b);
int pthread_barrier_wait(pthread_barrier_t *b);

int pthread_once(pthread_once_t *o, void (*fn)(void));
int pthread_atfork(void (*prepare)(void), void (*parent)(void), void (*child)(void));
int pthread_key_create(pthread_key_t *k, void (*dtor)(void *));
int pthread_key_delete(pthread_key_t k);
void *pthread_getspecific(pthread_key_t k);
int pthread_setspecific(pthread_key_t k, void *v);

/* trinix: the atomic compare-and-swap (CAS): the old value of *p, and
 * *p = nw when it was old. It also orders memory between harts. */
long __cas(long *p, long old, long nw);
int __casi(int *p, int old, int nw);           /* the same on an int (futex words, locks) */
/* futex(addr, op, val, timeout_ms): op 0 waits while *addr == val, 1
 * wakes up to val waiters; -errno on failure (no errno) */
#define FUTEX_WAIT 0
#define FUTEX_WAKE 1
#define FUTEX_CANCEL 128               /* or'ed into WAIT: a cancellation point */
long _futex(int *addr, long op, long val, long timeout_ms);
int gettid(void);

/* ---- libc inside (os/lib/stdlib.c, pthread.c) ----
 * A thread's stack is a region of __TSTACK units aligned to its size;
 * the thread's block (struct __pthread) sits at its top, so a thread
 * finds its block from sp; its lowest page (__TGUARD) is a guard. The
 * main thread runs on the process stack (at or above __MAIN_LO) and has
 * a static block. The sizes follow the machine's page and stack
 * (os/kernel/arch/MACHINE/machine.h). */
#ifdef __trivm__
#define __TSTACK 177147                /* 3^11 trytes */
#define __TGUARD 2187                  /* a page */
#define __MAIN_LO 42486849L            /* 3^16 - 256 pages: the process stack */
#else
#define __TSTACK 262144L               /* 256 KiB, a power of two: aligned stacks */
#define __TGUARD 4096                  /* a page */
#define __MAIN_LO 0xF800000L           /* USTACK_TOP - USTACK_MAX: the process stack */
#endif
struct __pthread {
    int tid;                           /* cleared by the kernel when the thread ends */
    int err;                           /* errno */
    void *(*fn)(void *);
    void *arg, *ret;
    int detached, exited;              /* exited: pthread_exit has looked at detached */
    void *spec[PTHREAD_KEYS_MAX];
    struct __pthread *next;            /* lists of stacks to reuse */
    struct __ptcleanup *cleanup;       /* pthread_cleanup_push's, newest first */
    int canceltype;                    /* PTHREAD_CANCEL_DEFERRED or _ASYNCHRONOUS */
};
void __pthread_cancelled(void);        /* a cancellation point said ECANCELED: never returns */
extern int __threaded;                 /* a second thread was ever made: libc locks */
struct __pthread *__self(void);
void __lockw(int *l);                  /* a lock word: 0 free, 1 taken, 2 with waiters */
void __unlockw(int *l);
void __malloc_lock(void);
void __malloc_unlock(void);
void __malloc_give(void *p, long trytes);   /* a region of the heap becomes free memory */
void __stdio_fork_prepare(void);       /* the stream table's lock, for fork */
void __stdio_fork_parent(void);
void __stdio_threaded(void);
void __stdio_atfork(void);
extern void (*__fork_hooks[3])(void);  /* prepare, parent, child: set with threads */
#endif
