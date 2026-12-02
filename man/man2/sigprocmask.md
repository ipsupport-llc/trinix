# SIGPROCMASK(2)

## NAME

sigprocmask, pthread_sigmask, sigpending, sigemptyset, sigfillset, sigaddset, sigdelset, sigismember - block signals, and signal sets

## SYNOPSIS

    #include <signal.h>

    typedef long sigset_t;          /* bit s for signal s */
    int sigprocmask(int how, sigset_t *set, sigset_t *old);
    int pthread_sigmask(int how, sigset_t *set, sigset_t *old);
    int sigpending(sigset_t *set);

    int sigemptyset(sigset_t *s);
    int sigfillset(sigset_t *s);
    int sigaddset(sigset_t *s, int sig);
    int sigdelset(sigset_t *s, int sig);
    int sigismember(sigset_t *s, int sig);

    SIG_BLOCK 0  SIG_UNBLOCK 1  SIG_SETMASK 2

    long _sigmask(long how, long set);   /* the call, 93; how 3: the pending set */

## DESCRIPTION

Each thread has a signal mask, the set of signals it blocks. A signal
that a thread blocks is not acted on while it is blocked: it stays
pending, it does not wake the thread from a sleep, and a blocking call
sleeps on. When the mask lets it through, it is taken at the next
return to user mode, as any pending signal is (sigaction(2)). A signal
sent to a process goes to its main thread, or, when that one blocks
it, to the first thread that does not (kill(2)).

**sigprocmask** changes the calling thread's mask. With *how*
SIG_BLOCK the signals of *set* are added to it, with SIG_UNBLOCK they
are taken out, and with SIG_SETMASK the mask becomes *set*. When *old*
is not null, the mask as it was before is stored there. With a null
*set*, *how* is not looked at and the mask is only read.

SIGKILL and SIGSTOP are never blocked: they are left out of any mask
that names them, without an error. A blocked stop signal (SIGTSTP,
SIGTTIN, SIGTTOU) stops the process when it is unblocked and taken.

**pthread_sigmask** is the same, returning the error number instead of
setting `errno`.

**sigpending** stores the signals pending for the calling thread,
blocked ones among them.

The mask is inherited by the threads a thread creates (thread_create(2)),
by fork(2) and by execve(2). sigsuspend(2) sets a mask for the length
of a wait.

The **sigset** functions work on a `sigset_t`, a word with bit *s* set
for signal *s* (1 to 31). sigemptyset empties the set, sigfillset puts
every signal in it, sigaddset and sigdelset add and remove *sig*, and
sigismember tells whether *sig* is in it.

The kernel's call is `_sigmask(how, set)` (93), with the set as a word
(a negative one read as two's complement); it returns the old mask, or
the pending set for *how* 3.

## EXIT STATUS

sigprocmask, sigpending and the sigset functions return 0, sigismember
1 or 0; on failure -1 and `errno`. pthread_sigmask returns 0 or the
error number.

### Errors

- **EINVAL**: *how* is not one of the three (with a *set*); *sig* is
  not between 1 and 31 (the sigset functions).

## EXAMPLES

    sigset_t s, old;
    sigemptyset(&s);
    sigaddset(&s, SIGINT);
    sigprocmask(SIG_BLOCK, &s, &old);       /* ^C waits */
    /* ... */
    sigprocmask(SIG_SETMASK, &old, 0);      /* a pending SIGINT is taken here */

## STANDARDS

POSIX.1, with these differences: `sigset_t` is a word, not a
structure, so there are 31 signals and no real-time ones. The mask is
per thread for both calls, so sigprocmask in a process with threads
does what pthread_sigmask does. sigpending reports the calling
thread's pending signals only, not those pending for the process at
another thread. sigaction's `sa_mask` is not used: no signals are
blocked while a handler runs.

## SEE ALSO

sigsuspend(2), sigaction(2), kill(2), pause(2), thread_create(2), fork(2)
