# SIGSUSPEND(2)

## NAME

sigsuspend - wait for a signal with a given mask

## SYNOPSIS

    #include <signal.h>

    int sigsuspend(sigset_t *mask);

    long _sigsuspend(long mask);     /* the call, 94 */

## DESCRIPTION

**sigsuspend** sets the calling thread's signal mask to *mask* and
sleeps, as pause(2) does, until a handler is to run for a signal that
the mask does not block. Then the mask that was set before the call
comes back, so the handler runs with the old mask; after the handler
returns, sigsuspend returns -1 with EINTR. A signal that ends the
process ends it in the sleep, and sigsuspend does not return. A
signal that stops the process stops it in the sleep; after SIGCONT the
wait goes on.

A signal already pending that *mask* lets through is taken at once.
The usual pattern blocks a signal with sigprocmask(2), looks at what
the handler sets, and waits with a mask that lets the signal through:
the signal cannot come between the look and the wait.

SIGKILL and SIGSTOP in *mask* are left out, as sigprocmask does. A
signal that is ignored, or whose default action is to ignore it, does
not end the wait: it is dropped when it is sent, or, when it was
pending while blocked, taken without ending the wait.

## EXIT STATUS

-1 with `errno` EINTR, always. Unlike other calls that wait,
sigsuspend is not made again after the handler (intro(2)).

## EXAMPLES

    static volatile sig_atomic_t done;
    static void on_chld(int s) { done = 1; }

    sigset_t s, old;
    signal(SIGCHLD, on_chld);
    sigemptyset(&s);
    sigaddset(&s, SIGCHLD);
    sigprocmask(SIG_BLOCK, &s, &old);
    /* start the child */
    while (!done) sigsuspend(&old);         /* SIGCHLD only here */
    sigprocmask(SIG_SETMASK, &old, 0);

## STANDARDS

POSIX.1. The mask is the calling thread's.

## SEE ALSO

sigprocmask(2), sigaction(2), pause(2), kill(2)
