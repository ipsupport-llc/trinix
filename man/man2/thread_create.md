# THREAD_CREATE(2)

## NAME

thread_create, thread_exit - start and end a thread

## SYNOPSIS

    /* no header declares them; libc's pthreads use them */
    long _thread_create(long pc, long sp, long ctid);     /* the call, 71 */
    void _thread_exit(void);                              /* the call, 72 */

    #include <pthread.h>

    int pthread_create(pthread_t *t, pthread_attr_t *attr, void *(*fn)(void *), void *arg);
    void pthread_exit(void *ret);
    int pthread_join(pthread_t t, void **ret);

## DESCRIPTION

A process has one or more threads. They share the address space, the
open descriptors and their close-on-exec flags, the descriptor limit,
the working directory and the signal handlers; ids, process group,
session, terminal and umask are per process too, copied to every
thread when one changes them. Each thread has its own registers, tid,
pending signals and alarm. A thread takes a slot of the process
table, which has 64.

**thread_create** starts a thread of the calling process at the
address *pc* with its stack pointer at *sp*; its other registers are
the caller's, except that the result register is 0 and the frame
pointer and return address are 0. If *ctid* is not 0, the new tid is
stored there (an int) before the thread runs; when the thread ends,
the kernel sets that int to 0 and wakes it as a futex(2), so another
thread can wait for the end (that is how pthread_join works).

**thread_exit** ends the calling thread. The last thread to end ends
the process with status 0. A leader that ends before the others stays
a zombie that wait(2) does not take until the whole process is over.
_exit(2), or a signal that kills, ends all the threads.

execve(2) in a threaded process makes the other threads leave first;
fork(2) copies only the calling thread. A signal sent to the process
goes to one of its threads (see kill(2)).

### The pthread layer

libc's `<pthread.h>` builds POSIX threads on these calls: each thread
gets a stack of 177147 trytes (3^11) on trivm from sbrk(2), with a
guard page at its bottom (guard(2)) and its block (tid, errno,
start routine, keys) at its top. Mutexes, conditions, barriers and
once are words changed by the machine's compare-and-swap, with
futex(2) for sleeping. Also: pthread_detach, pthread_self,
pthread_equal, attributes for the detach state and stack size, keys,
pthread_atfork, and `sysconf(_SC_NPROCESSORS_ONLN)` for the harts.

## EXIT STATUS

thread_create returns the new tid; -1 and `errno` on failure.
thread_exit does not return.

### Errors

- **EINVAL**: *pc* is not a positive, aligned instruction address, or
  *sp* is not a positive, word-aligned stack address below the top of
  the user space.
- **EAGAIN**: no free process slot, or the process is ending.
- **EFAULT**: *ctid* is outside the process.

## STANDARDS

thread_create and thread_exit are trinix's own, close to Linux's
clone with CLONE_THREAD and CLONE_CHILD_CLEARTID. The pthread layer
is POSIX.1 threads without cancellation, scheduling attributes,
read-write locks or spin locks.

## SEE ALSO

futex(2), guard(2), getpid(2), sbrk(2), fork(2), execve(2), kill(2)
