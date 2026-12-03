# KILL(2)

## NAME

kill, killpg, raise - send a signal

## SYNOPSIS

    #include <signal.h>

    int kill(int pid, int sig);
    int killpg(int pgrp, int sig);
    int raise(int sig);

## DESCRIPTION

**kill** sends the signal *sig* (1 to 31) to processes:

- *pid* > 0: the process *pid*;
- *pid* = 0: every process in the caller's process group;
- *pid* = -1: every process except init and the caller;
- *pid* < -1: every process in the group -*pid*.

A process that is not root may signal only processes whose real uid
is its own real uid; for a group, the others are skipped. Init
(pid 1) never gets SIGKILL, and a signal init has no handler for is
dropped. Zombies are skipped.

A *sig* of 0 sends nothing: it checks that the process exists and may
be signalled.

What the target does with the signal is up to its handlers
(sigaction(2)) and its mask (sigprocmask(2)). A signal it ignores, or
one whose default action is to ignore it (SIGCHLD, SIGWINCH, and
SIGCONT once it has continued the process, see below), is dropped
when sent. Any other signal is marked pending, a sleeping
target is woken, and the signal is acted on when the target next
leaves the kernel; a blocked signal stays pending, without waking the
target, until it is unblocked. A pending signal is not counted: two
before the target runs count as one. SIGKILL cannot be caught, blocked
or ignored and ends the process.

The stop signals SIGSTOP, SIGTSTP, SIGTTIN and SIGTTOU, with their
default action, stop the process when they are sent (a blocked one:
when it is unblocked and taken): all its threads stand still, a
sleeping one in its sleep, and its parent gets SIGCHLD (waitpid(2)
with WUNTRACED reports the stop). SIGTSTP, SIGTTIN and SIGTTOU do
nothing to a process in an orphaned process group (setpgid(2)).
SIGSTOP cannot be caught, blocked or ignored.

**SIGCONT** continues a stopped process when it is sent, even when the
process ignores or catches it (a handler then runs too); its parent
gets SIGCHLD. Sending SIGCONT discards the target's pending stop
signals, and a stop signal discards a pending SIGCONT. Other signals
sent to a stopped process wait until it continues, except SIGKILL,
which ends it at once.

In a process with threads, the signal goes to the main thread while
it runs and does not block it, else to the first thread that remains
and does not block it.

**killpg** is `kill(-pgrp, sig)`; **raise** is `kill(getpid(), sig)`.

## EXIT STATUS

0; -1 and `errno` on failure.

### Errors

- **EINVAL**: *sig* is not between 0 and 31.
- **ESRCH**: no such process, or a group with no process the caller
  could signal.
- **EPERM**: the target's real uid is not the caller's real uid and
  the caller is not root, or SIGKILL to init.

## STANDARDS

POSIX.1, with these differences. The permission check compares real
uids only, where POSIX also accepts the effective uid of the sender
and the saved uid of the target, and SIGCONT gets no exception for a
process of the same session. A zombie is reported as ESRCH. There are
no queued real-time signals. The default action of a signal not named
above is to end the process; SIGQUIT, SIGILL, SIGABRT, SIGFPE and
SIGSEGV also leave a core file. init (pid 1) is never stopped.

## SEE ALSO

sigaction(2), sigprocmask(2), waitpid(2), pause(2), alarm(2), setpgid(2), getpid(2), kill(1), sh(1)
