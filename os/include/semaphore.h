#ifndef _SEMAPHORE_H
#define _SEMAPHORE_H
/* <semaphore.h> - counting semaphores over the kernel's futex
 * (os/lib/sem.c, docs/OS.md "Threads").
 *
 * The futex is keyed by the physical address of the count, so a
 * semaphore in a MAP_SHARED mapping works between processes: sem_init's
 * pshared needs nothing more. sem_wait and sem_timedwait return -1 with
 * EINTR when a signal is taken while they sleep.
 *
 * Named semaphores are files /tmp/sem.NAME (NAME: the name without its
 * leading '/', no other '/'), mapped MAP_SHARED by every process that
 * opens them; they last until sem_unlink and a reboot keeps the count
 * the last close left. sem_open with O_CREAT takes a mode and a value
 * after oflag. */
#include <time.h>
typedef struct { int value, waiters, pshared; } sem_t;
#define SEM_FAILED ((sem_t *)0)
#define SEM_VALUE_MAX 2147483647
int sem_init(sem_t *s, int pshared, unsigned value);
int sem_destroy(sem_t *s);
int sem_wait(sem_t *s);
int sem_trywait(sem_t *s);
int sem_timedwait(sem_t *s, struct timespec *abstime);
int sem_post(sem_t *s);
int sem_getvalue(sem_t *s, int *value);
sem_t *sem_open(const char *name, int oflag, ...);
int sem_close(sem_t *s);
int sem_unlink(const char *name);
#endif
