# SEM_INIT(3)

## NAME

sem_init, sem_destroy, sem_wait, sem_trywait, sem_timedwait, sem_post, sem_getvalue - counting semaphores

## SYNOPSIS

    #include <semaphore.h>

    typedef struct { int value, waiters, pshared; } sem_t;
    int sem_init(sem_t *s, int pshared, unsigned value);
    int sem_destroy(sem_t *s);
    int sem_wait(sem_t *s);
    int sem_trywait(sem_t *s);
    int sem_timedwait(sem_t *s, struct timespec *abstime);
    int sem_post(sem_t *s);
    int sem_getvalue(sem_t *s, int *value);

    SEM_VALUE_MAX 2147483647

## DESCRIPTION

A semaphore is a count that threads take from and give back to: a
thread that wants one when the count is 0 waits until another gives
one back.

**sem_init** sets up the semaphore *s* with the count *value*.
*pshared* says whether processes share it; nothing more is needed for
that than putting *s* in memory they share (a MAP_SHARED mapping,
mmap(2)), so the value is only kept. **sem_destroy** does nothing; the
memory of *s* is the caller's.

**sem_wait** takes one: it lowers the count by one when the count is
above 0, and otherwise sleeps until it can. **sem_trywait** does not
sleep: it fails with EAGAIN when the count is 0. **sem_timedwait**
sleeps at most until the time *abstime* of CLOCK_REALTIME
(clock_gettime), then fails with ETIMEDOUT; a count above 0 is taken
even when that time has passed.

**sem_post** gives one back, raising the count by one, and wakes a
thread that sleeps in sem_wait if there is one. It may be called from
a signal handler.

**sem_getvalue** stores the count in *value*. It is never negative:
waiting threads are not counted in it.

The count is a futex word (futex(2)): the common case, a count above
0, takes no system call, and the kernel finds a sleeper by the
physical address of the count, so threads of different processes that
map the same page meet. A thread that sleeps in sem_wait or
sem_timedwait and takes a signal gets EINTR after the handler, rather
than sleeping on.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EINVAL**: (sem_init) *value* is above SEM_VALUE_MAX;
  (sem_timedwait) `abstime->tv_nsec` is below 0 or 1000000000 and
  above.
- **EAGAIN**: (sem_trywait) the count is 0.
- **ETIMEDOUT**: (sem_timedwait) *abstime* has passed.
- **EINTR**: (sem_wait, sem_timedwait) a signal handler ran.
- **EOVERFLOW**: (sem_post) the count is SEM_VALUE_MAX.

## EXAMPLES

    sem_t *s = mmap(0, sizeof *s, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    sem_init(s, 1, 0);
    if (fork() == 0) { /* work */ sem_post(s); _exit(0); }
    sem_wait(s);                             /* until the child posts */

## STANDARDS

POSIX.1, with these differences: sem_destroy does not check for
waiters, and a semaphore needs no sem_init to be shared between
processes beyond being in shared memory. sem_timedwait's deadline
is looked at in whole milliseconds.

## SEE ALSO

sem_open(3), futex(2), mmap(2), thread_create(2), fork(2)
